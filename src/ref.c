// ref.c: a path-traced picture of what the renderer shows, on the CPU: the ruler that the probes, the shadows and the AO are measured with (ticket `ref NAME [RAYS]`, r_reference).
// It reads the same things the GPU does: the model at its full detail with its material layers, the last frame's lighting block (sun, sky, lights) and camera, the props' BRDF, the curve and the
// grade. What differs is the light's transport: shadow rays instead of maps, and every bounce traced (up to REF_BOUNCES) instead of probes, AO and shadow maps.
// The sky's light is the environment that lt_sky_sh projects (src/lightlist.c). The ground is geo_terrain_height with the mean colours of the sand, grass, forest floor, rock and snow (vt_bake.frag's rules).
// The terrain's trees, bushes and ferns are in it (assets/flora.bin, where src/flora.c listed them for the frame): the baked meshes themselves, whose cards of leaves cast their own shadows and let
// light through; no wind. (On a painted world also those that the shaders drop for standing on bare ground.)
// The grass is in it too: the very tufts the GPU listed for the frame (`grasscull 1` before the shot lists those out of view as well, whose shadows and light count a little).
// Not in it: rocks, water, clouds (their shadows too: `clouds 0`), the mist of the woods (`air 1 0.05 0`: the 0.05 is the haze, keep it), bloom.
#define REF_BOUNCES 16
#define REF_LEAF    4
#define REF_GROUND  160                 // cells a side of the ground's four grids: cells of 0.75 m around the camera (60 m), of 3 m (240 m), of 12 m (960 m), of 48 m beyond

typedef struct RefTri { float a[3], e1[3], e2[3]; float n[3][3], uv[3][2]; int mat; uint8_t col[3][3]; } RefTri;       // mat: the prop, or -1 for the ground; in a plant its tile, + 256 for leaves, and col its corners' colours
typedef struct RefNode { float lo[3], hi[3]; int first, n; } RefNode;                                // n > 0: a leaf, triangles [first, first + n); 0: first is the right child, the left one is next
typedef struct RefHit { float t, u, v; int tri, inst; } RefHit;                                      // inst: the plant that was hit (tri is a triangle of its mesh), or -1
typedef struct RefSurf { vec3 p, n, ng, alb, emi; float rough, metal, leaf; } RefSurf;
typedef struct Ref {
    const R *r;
    RefTri *tri; int nt;
    RefNode *node; int nn;
    float lin[256];
    LtFrame lf;
    vec3 to_sun, sun, eye;
    float sky_scale;
    mat4 inv;
    int w, h, spp;
    // the plants: a tree of rays for each mesh (two levels a kind), and one over the boxes of all that stand around (its triangles are the boxes' diagonals, mat: which plant)
    struct Ref *kind, *boxes; const FlInst *inst; int ninst;
    const uint8_t *tiles; int tile_n;   // (in a plant's mesh)
    uint8_t *raw;
    struct Ref *grass;                  // the blades of the last frame, a tree of their own
    float *green;                       // w * h: the plants' share of the pixel
    bool ambient;                       // only the indirect light on the first surface (the view_ambient debug view)
    float *out;                         // w * h * 3: the surfaces' light, linear (before the curve)
    float *fog;                         // w * h * 2: its share of the surfaces' colour, and the sky's share of the pixel
    SDL_AtomicInt row;
    float *blade;                       // w * h: the grass's share of the pixel
} Ref;

static inline float ref__rnd(uint32_t *s) { *s = *s * 747796405u + 2891336453u; uint32_t x = ((*s >> ((*s >> 28) + 4)) ^ *s) * 277803737u; x = (x >> 22) ^ x; return (float)(x >> 8) * (1.0f / 16777216.0f); }
static inline vec3 ref__mul(vec3 a, vec3 b) { return v3(a.x * b.x, a.y * b.y, a.z * b.z); }
static inline float ref__max3(vec3 a) { return fmaxf(a.x, fmaxf(a.y, a.z)); }

// ---- the tree: a binned surface-area split over the triangles' centers
static void ref__grow(float lo[3], float hi[3], const RefTri *t) {
    for (int c = 0; c < 3; c++) {
        float p = t->a[c], q = p + t->e1[c], s = p + t->e2[c];
        lo[c] = fminf(lo[c], fminf(p, fminf(q, s))); hi[c] = fmaxf(hi[c], fmaxf(p, fmaxf(q, s)));
    }
}
static float ref__area(const float lo[3], const float hi[3]) { float x = hi[0] - lo[0], y = hi[1] - lo[1], z = hi[2] - lo[2]; return x < 0.0f ? 0.0f : x * y + y * z + z * x; }
static inline float ref__mid(const RefTri *t, int c) { return t->a[c] + (t->e1[c] + t->e2[c]) * (1.0f / 3.0f); }
static void ref__build(Ref *f, int first, int n, int depth) {
    RefNode *nd = &f->node[f->nn++];
    float clo[3] = { 1e30f, 1e30f, 1e30f }, chi[3] = { -1e30f, -1e30f, -1e30f };
    for (int c = 0; c < 3; c++) { nd->lo[c] = 1e30f; nd->hi[c] = -1e30f; }
    for (int i = first; i < first + n; i++) {
        ref__grow(nd->lo, nd->hi, &f->tri[i]);
        for (int c = 0; c < 3; c++) { float m = ref__mid(&f->tri[i], c); clo[c] = fminf(clo[c], m); chi[c] = fmaxf(chi[c], m); }
    }
    nd->first = first; nd->n = n;
    if (n <= REF_LEAF || depth > 50) return;
    enum { B = 16 };
    float best = 1e30f; int bax = -1, bcut = 0;
    for (int c = 0; c < 3; c++) {
        float ext = chi[c] - clo[c];
        if (ext < 1e-6f) continue;
        float lo[B][3], hi[B][3], ra[B]; int cnt[B] = { 0 };
        for (int b = 0; b < B; b++) for (int k = 0; k < 3; k++) { lo[b][k] = 1e30f; hi[b][k] = -1e30f; }
        for (int i = first; i < first + n; i++) {
            int b = (int)((ref__mid(&f->tri[i], c) - clo[c]) / ext * (float)B); if (b > B - 1) b = B - 1;
            cnt[b]++; ref__grow(lo[b], hi[b], &f->tri[i]);
        }
        float l[3] = { 1e30f, 1e30f, 1e30f }, h[3] = { -1e30f, -1e30f, -1e30f };
        int nr = 0;
        for (int b = B - 1; b > 0; b--) { for (int k = 0; k < 3; k++) { l[k] = fminf(l[k], lo[b][k]); h[k] = fmaxf(h[k], hi[b][k]); } nr += cnt[b]; ra[b] = ref__area(l, h) * (float)nr; }
        for (int k = 0; k < 3; k++) { l[k] = 1e30f; h[k] = -1e30f; }
        int nl = 0;
        for (int b = 0; b < B - 1; b++) {
            for (int k = 0; k < 3; k++) { l[k] = fminf(l[k], lo[b][k]); h[k] = fmaxf(h[k], hi[b][k]); }
            nl += cnt[b];
            float cost = ref__area(l, h) * (float)nl + ra[b + 1];
            if (nl && nl < n && cost < best) { best = cost; bax = c; bcut = b; }
        }
    }
    if (bax < 0) return;                                                // (all centers in one spot: a big leaf)
    int i = first, j = first + n - 1;
    float ext = chi[bax] - clo[bax];
    while (i <= j) {
        int b = (int)((ref__mid(&f->tri[i], bax) - clo[bax]) / ext * (float)B); if (b > B - 1) b = B - 1;
        if (b <= bcut) i++; else { RefTri t = f->tri[i]; f->tri[i] = f->tri[j]; f->tri[j] = t; j--; }
    }
    int nl = i - first;
    if (nl == 0 || nl == n) return;
    nd->n = 0;
    ref__build(f, first, nl, depth + 1);
    nd->first = f->nn;
    ref__build(f, first + nl, n - nl, depth + 1);
}

// ---- the materials: the same layers the GPU has, one texel (no filtering: the rays average it)
static const uint8_t *ref__texel(const uint8_t *layers, int layer, float u, float v) {
    int x = (int)((u - floorf(u)) * GEO_TEXN), y = (int)((v - floorf(v)) * GEO_TEXN);
    if (x > GEO_TEXN - 1) x = GEO_TEXN - 1;
    if (y > GEO_TEXN - 1) y = GEO_TEXN - 1;
    return layers + ((size_t)layer * GEO_TEXN * GEO_TEXN + (size_t)y * GEO_TEXN + (size_t)x) * 4;
}
static void ref__uv(const RefTri *t, const RefHit *h, float uv[2]) {
    float s = 1.0f - h->u - h->v;
    for (int c = 0; c < 2; c++) uv[c] = t->uv[0][c] * s + t->uv[1][c] * h->u + t->uv[2][c] * h->v;
}
static const uint8_t *ref__tile(const Ref *f, int tile, const float uv[2]) {
    int n = f->tile_n, x = (int)((uv[0] - floorf(uv[0])) * (float)n), y = (int)((uv[1] - floorf(uv[1])) * (float)n);
    return f->tiles + (((size_t)tile * n + (size_t)(y > n - 1 ? n - 1 : y)) * n + (size_t)(x > n - 1 ? n - 1 : x)) * 4;
}
static bool ref__walk(const Ref *f, vec3 o, vec3 d, float tmax, bool any, RefHit *h) {
    const float O[3] = { o.x, o.y, o.z }, D[3] = { d.x, d.y, d.z };
    float inv[3];
    for (int c = 0; c < 3; c++) inv[c] = 1.0f / (fabsf(D[c]) > 1e-9f ? D[c] : 1e-9f);
    int st[64], sp = 0;
    h->t = tmax; h->tri = h->inst = -1;
    if (f->nn) st[sp++] = 0;
    while (sp) {
        const RefNode *nd = &f->node[st[--sp]];
    again:;
        float t0 = 0.0f, t1 = h->t;
        for (int c = 0; c < 3; c++) {
            float a = (nd->lo[c] - O[c]) * inv[c], b = (nd->hi[c] - O[c]) * inv[c];      // (this loop and the triangle's test are written out: the everyday build inlines nothing, and a call for each would be most of the time)
            if (a > b) { float w = a; a = b; b = w; }
            if (a > t0) t0 = a;
            if (b < t1) t1 = b;
        }
        if (t0 > t1 * 1.00001f) continue;
        if (!nd->n) {                                                   // the nearer child first
            const RefNode *l = nd + 1, *q = &f->node[nd->first];
            float dl = 0.0f, dq = 0.0f;
            for (int c = 0; c < 3; c++) { dl += (l->lo[c] + l->hi[c]) * D[c]; dq += (q->lo[c] + q->hi[c]) * D[c]; }
            if (dq < dl) { const RefNode *s = l; l = q; q = s; }
            if (sp < 64) st[sp++] = (int)(q - f->node);
            nd = l;
            goto again;
        }
        for (int i = nd->first; i < nd->first + nd->n; i++) {
            const RefTri *t = &f->tri[i];
            if (f->ninst < 0) {                                         // a plant's box: the ray turned and scaled into the plant's own frame (its length counts in the same steps)
                const FlInst *q = &f->inst[t->mat];
                float c = cosf(q->yaw) / q->scale, s = sinf(q->yaw) / q->scale, x = o.x - q->x, y = o.y - q->y, z = o.z - q->z;
                RefHit g;
                if (!ref__walk(&f->kind[(int)q->id * 2 + (q->need > 0.5f)], v3(x * c + z * s, y / q->scale, z * c - x * s), v3(d.x * c + d.z * s, d.y / q->scale, d.z * c - d.x * s), h->t, any, &g)) continue;
                *h = g; h->inst = t->mat;
                if (any) return true;
                continue;
            }
            const float *A = t->e1, *B = t->e2;
            float px = D[1] * B[2] - D[2] * B[1], py = D[2] * B[0] - D[0] * B[2], pz = D[0] * B[1] - D[1] * B[0];
            float det = A[0] * px + A[1] * py + A[2] * pz;
            if (det < 1e-14f && det > -1e-14f) continue;
            float iv = 1.0f / det, sx = O[0] - t->a[0], sy = O[1] - t->a[1], sz = O[2] - t->a[2];
            float u = (sx * px + sy * py + sz * pz) * iv;
            if (u < 0.0f || u > 1.0f) continue;
            float qx = sy * A[2] - sz * A[1], qy = sz * A[0] - sx * A[2], qz = sx * A[1] - sy * A[0];
            float v = (D[0] * qx + D[1] * qy + D[2] * qz) * iv;
            if (v < 0.0f || u + v > 1.0f) continue;
            float k = (B[0] * qx + B[1] * qy + B[2] * qz) * iv;
            if (k <= 1e-4f || k >= h->t) continue;
            RefHit c = { k, u, v, i, -1 };
            if (f->tiles) {
                if (t->mat & 256) {
                    float uv[2];
                    ref__uv(t, &c, uv);
                    if (ref__tile(f, t->mat & 255, uv)[3] < 107) continue;
                }
            } else if (t->mat >= 0 && f->r->model.v[t->mat].layer >= 0) {      // a cut-out
                float uv[2];
                ref__uv(t, &c, uv);
                if (ref__texel(f->r->model.tex_a, f->r->model.v[t->mat].layer, uv[0], uv[1])[3] < 128) continue;
            }
            *h = c;
            if (any) return true;
        }
    }
    return h->tri >= 0;
}

static bool ref__trace(const Ref *f, vec3 o, vec3 d, float tmax, bool any, RefHit *h) {
    bool hit = ref__walk(f, o, d, tmax, any, h);
    RefHit g;
    if (hit && any) return true;
    if (f->grass && ref__walk(f->grass, o, d, h->t, any, &g)) { *h = g; h->inst = -2; hit = true; if (any) return true; }
    if (!f->boxes || !ref__walk(f->boxes, o, d, h->t, any, &g)) return hit;
    *h = g;
    return true;
}
static RefSurf ref__leaf(const Ref *f, vec3 o, vec3 d, const RefHit *h) {       // a plant's surface: bark, or a card of leaves that sends light back and lets light through (its colours: tree.vert|frag)
    const FlInst *q = &f->inst[h->inst];
    const Ref *k = &f->kind[(int)q->id * 2 + (q->need > 0.5f)];
    const RefTri *t = &k->tri[h->tri];
    float s = 1.0f - h->u - h->v, c = cosf(q->yaw), sn = sinf(q->yaw), uv[2], x[3];
    RefSurf r;
    memset(&r, 0, sizeof r);
    r.p = v3_add(o, v3_scale(d, h->t));
    vec3 g = v3_cross(v3(t->e1[0], t->e1[1], t->e1[2]), v3(t->e2[0], t->e2[1], t->e2[2]));
    r.ng = v3_norm(v3(g.x * c - g.z * sn, g.y, g.x * sn + g.z * c));
    if (v3_dot(r.ng, d) > 0.0f) r.ng = v3_scale(r.ng, -1.0f);
    r.n = r.ng;                                                         // (a card is as flat as it is; the bark is round)
    if (!(t->mat & 256)) {
        for (int i = 0; i < 3; i++) x[i] = t->n[0][i] * s + t->n[1][i] * h->u + t->n[2][i] * h->v;
        r.n = v3_norm(v3(x[0] * c - x[2] * sn, x[1], x[0] * sn + x[2] * c));
        if (v3_dot(r.n, r.ng) < 0.0f) r.n = v3_scale(r.n, -1.0f);
    }
    ref__uv(t, h, uv);
    const uint8_t *px = ref__tile(k, t->mat & 255, uv);
    float ph = (q->x * 0.129898f + q->z * 0.78233f) * 43.7f, tint = (ph - floorf(ph)) * 6.2831853f * 7.13f;
    tint -= floorf(tint);
    const float lo[3] = { 0.82f, 0.88f, 0.85f }, hi[3] = { 1.13f, 1.06f, 1.0f };
    for (int i = 0; i < 3; i++) { float v = ((float)t->col[0][i] * s + (float)t->col[1][i] * h->u + (float)t->col[2][i] * h->v) / 255.0f; x[i] = fminf(v * v * f->lin[px[i]] * 2.5f * (lo[i] + (hi[i] - lo[i]) * tint), 0.9f); }
    r.alb = v3(x[0], x[1], x[2]);
    r.rough = t->mat & 256 ? 0.6f : 0.95f;
    r.leaf = t->mat & 256 ? 0.75f : 0.0f;
    return r;
}
static RefSurf ref__surface(const Ref *f, vec3 o, vec3 d, const RefHit *h) {
    if (h->inst >= 0) return ref__leaf(f, o, d, h);
    if (h->inst == -2) {                                                // a blade of grass: flat, its base and its tip have their own colours, light comes through
        const RefTri *t = &f->grass->tri[h->tri];
        RefSurf b;
        memset(&b, 0, sizeof b);
        b.p = v3_add(o, v3_scale(d, h->t));
        b.ng = v3_norm(v3_cross(v3(t->e1[0], t->e1[1], t->e1[2]), v3(t->e2[0], t->e2[1], t->e2[2])));
        if (v3_dot(b.ng, d) > 0.0f) b.ng = v3_scale(b.ng, -1.0f);
        b.n = b.ng;
        float w = 1.0f - h->u - h->v, c[3];
        for (int i = 0; i < 3; i++) { float v = ((float)t->col[0][i] * w + (float)t->col[1][i] * h->u + (float)t->col[2][i] * h->v) / 255.0f; c[i] = v * v; }
        b.alb = v3(c[0], c[1], c[2]); b.rough = 0.7f; b.leaf = t->mat == -3 ? 0.2f : 0.75f;      // (-3: a flower's head)
        return b;
    }
    const RefTri *t = &f->tri[h->tri];
    float s = 1.0f - h->u - h->v, n[3];
    RefSurf q;
    memset(&q, 0, sizeof q);
    q.p = v3_add(o, v3_scale(d, h->t));
    vec3 e1 = v3(t->e1[0], t->e1[1], t->e1[2]), e2 = v3(t->e2[0], t->e2[1], t->e2[2]);
    q.ng = v3_norm(v3_cross(e1, e2));
    if (v3_dot(q.ng, d) > 0.0f) q.ng = v3_scale(q.ng, -1.0f);
    for (int c = 0; c < 3; c++) n[c] = t->n[0][c] * s + t->n[1][c] * h->u + t->n[2][c] * h->v;
    q.n = v3_norm(v3(n[0], n[1], n[2]));
    if (v3_dot(q.n, q.ng) < 0.0f) q.n = v3_scale(q.n, -1.0f);
    if (t->mat < 0) {                                                   // the ground
        // vt_bake.frag's rules with the mean of each of its colours (without its patches, streaks and mottling)
        float sl = 1.0f - q.n.y, w = vg_smooth(0.525f, 0.585f, fl_wood(q.p.x, q.p.z)) * (1.0f - vg_smooth(30.0f, 45.0f, q.p.y));
        vec3 g = v3_add(v3_scale(v3(0.095f, 0.113f, 0.041f), 1.0f - w), v3_scale(v3(0.080f, 0.070f, 0.031f), w));
        #define REF_MIX(a, b, t) v3_add(v3_scale(a, 1.0f - (t)), v3_scale(b, t))
        g = REF_MIX(v3(0.40f, 0.34f, 0.22f), g, vg_smooth(-4.0f, 6.0f, q.p.y));
        g = REF_MIX(g, v3(0.24f, 0.19f, 0.15f), vg_smooth(0.17f, 0.40f, sl));
        q.alb = f->r->paint_world > 0.0f ? v3(0.11f, 0.13f, 0.05f) : REF_MIX(g, v3(0.88f, 0.90f, 0.93f), vg_smooth(55.0f, 75.0f, q.p.y) * (1.0f - vg_smooth(0.25f, 0.5f, sl)));
        #undef REF_MIX
        q.rough = 1.0f;
        return q;
    }
    const GeoProp *p = &f->r->model.v[t->mat];
    q.alb = v3(p->color[0], p->color[1], p->color[2]);
    q.emi = v3(p->emissive[0], p->emissive[1], p->emissive[2]);
    q.rough = p->rough; q.metal = p->metal;
    q.leaf = p->foliage ? 0.75f : 0.0f;
    if (p->layer >= 0) {
        float uv[2];
        ref__uv(t, h, uv);
        const uint8_t *A = ref__texel(f->r->model.tex_a, p->layer, uv[0], uv[1]), *B = ref__texel(f->r->model.tex_d, p->layer, uv[0], uv[1]);
        q.alb = ref__mul(q.alb, v3(f->lin[A[0]], f->lin[A[1]], f->lin[A[2]]));
        q.rough *= (float)B[2] / 255.0f; q.metal *= (float)B[3] / 255.0f;
        // the normal map, in the frame of the uv's directions (what prop.frag gets from the screen derivatives)
        float du1 = t->uv[1][0] - t->uv[0][0], dv1 = t->uv[1][1] - t->uv[0][1], du2 = t->uv[2][0] - t->uv[0][0], dv2 = t->uv[2][1] - t->uv[0][1], det = du1 * dv2 - du2 * dv1;
        if (fabsf(det) > 1e-14f) {
            vec3 T = v3_scale(v3_sub(v3_scale(e1, dv2), v3_scale(e2, dv1)), 1.0f / det), Bt = v3_scale(v3_sub(v3_scale(e2, du1), v3_scale(e1, du2)), -1.0f / det);     // (glTF's +y is toward smaller v)
            T = v3_norm(v3_sub(T, v3_scale(q.n, v3_dot(T, q.n)))); Bt = v3_norm(v3_sub(Bt, v3_scale(q.n, v3_dot(Bt, q.n))));
            float x = (float)B[0] / 255.0f * 2.0f - 1.0f, y = (float)B[1] / 255.0f * 2.0f - 1.0f, z = sqrtf(fmaxf(1.0f - x * x - y * y, 0.0f));
            vec3 m = v3_norm(v3_add(v3_add(v3_scale(T, x), v3_scale(Bt, y)), v3_scale(q.n, z)));
            if (v3_dot(m, q.ng) > 0.02f) q.n = m;
        }
    }
    q.leaf *= 1.0f - q.metal;
    q.rough = q.rough < 0.05f ? 0.05f : q.rough > 1.0f ? 1.0f : q.rough;
    return q;
}

// ---- the light
static float ref__sky_light(float s) {        // = film.glsl's sky_light: the light behind a colour of the look's sky
    float q = powf(s < 0.0f ? 0.0f : s > 0.985f ? 0.985f : s, 2.2f), a = 2.51f - 2.43f * q, b = 0.03f - 0.59f * q, c = -0.14f * q;
    return (-b + sqrtf(b * b - 4.0f * a * c)) / (2.0f * a);
}
static vec3 ref__sky(const Ref *f, vec3 d) {                            // the environment of lt_sky_sh
    float e[3], q[3] = { d.x, d.y, d.z };
    lt_env(&f->lf, q, e);
    return v3(e[0], e[1], e[2]);
}
static vec3 ref__background(const Ref *f, vec3 d) {                     // the sky as it is seen (= air.glsl's sky_radiance), without its clouds
    const LtFrame *l = &f->lf;
    float q[3] = { d.x, d.y, d.z }, s[3] = { f->to_sun.x, f->to_sun.y, f->to_sun.z }, e[3];
    if (l->air1[3] > 0.5f) { lt_air(q, s, l->air0, l->air1, e); return v3(e[0], e[1], e[2]); }
    float h = d.y > 0.0f ? powf(d.y, l->sky_zenith[3]) : 0.0f, g = l->sky_glow[0] * powf(fmaxf(v3_dot(d, f->to_sun), 0.0f), l->sky_glow[1]) * (1.0f - 0.5f * fmaxf(d.y, 0.0f));
    for (int k = 0; k < 3; k++) e[k] = ref__sky_light((l->sky_horizon[k] + (l->sky_zenith[k] - l->sky_horizon[k]) * h) * l->ambient_rgb[3] + l->sun_rgb[k] * g);
    return v3(e[0], e[1], e[2]);
}
static vec3 ref__brdf(const RefSurf *s, vec3 V, vec3 L) {               // = shade() in prop.frag, BRDF * cos * pi (the lights are given as the light a white surface sends back)
    vec3 H = v3_norm(v3_add(V, L));
    float ndl = fmaxf(v3_dot(s->n, L), 0.0f), ndv = fmaxf(v3_dot(s->n, V), 1e-3f), ndh = fmaxf(v3_dot(s->n, H), 0.0f), vdh = fmaxf(v3_dot(V, H), 0.0f);
    if (ndl <= 0.0f) return v3(0, 0, 0);
    float a = s->rough * s->rough, a2 = a * a, dd = ndh * ndh * (a2 - 1.0f) + 1.0f, D = a2 / (dd * dd), k = a * 0.5f;
    float G = (ndl / (ndl * (1.0f - k) + k)) * (ndv / (ndv * (1.0f - k) + k)), sp = D * G / fmaxf(4.0f * ndl * ndv, 1e-3f), fr = powf(1.0f - vdh, 5.0f), al[3] = { s->alb.x, s->alb.y, s->alb.z }, o[3];
    for (int c = 0; c < 3; c++) { float F0 = 0.04f + (al[c] - 0.04f) * s->metal, F = F0 + (1.0f - F0) * fr; o[c] = (al[c] * (1.0f - s->metal) * (1.0f - F) + sp * F) * ndl; }
    return v3(o[0], o[1], o[2]);
}
static vec3 ref__through(const RefSurf *s) { return v3_scale(ref__mul(s->alb, v3(1.05f, 1.10f, 0.45f)), s->leaf); }        // what a leaf lets through, as prop.frag
static vec3 ref__direct(const Ref *f, const RefSurf *s, vec3 V, bool white) {        // the sun and the lights, with shadow rays; white: the light that arrives, without the surface
    vec3 sum = v3(0, 0, 0), o = v3_add(s->p, v3_scale(s->ng, 2e-3f));
    RefHit h;
    if (f->sun.x + f->sun.y + f->sun.z > 0.0f && v3_dot(s->n, f->to_sun) > 0.0f && v3_dot(s->ng, f->to_sun) > 0.0f && !ref__trace(f, o, f->to_sun, 1e5f, true, &h))
        sum = ref__mul(f->sun, white ? v3(v3_dot(s->n, f->to_sun), v3_dot(s->n, f->to_sun), v3_dot(s->n, f->to_sun)) : ref__brdf(s, V, f->to_sun));
    if (s->leaf > 0.0f && !white && v3_dot(s->ng, f->to_sun) < 0.0f && v3_dot(s->n, f->to_sun) < 0.0f && !ref__trace(f, v3_add(s->p, v3_scale(s->ng, -2e-3f)), f->to_sun, 1e5f, true, &h))
        sum = v3_scale(ref__mul(f->sun, ref__through(s)), -v3_dot(s->n, f->to_sun));
    for (int i = 0; i < f->lf.counts[0]; i++) {
        vec3 lp = v3(f->lf.light_pos[i][0], f->lf.light_pos[i][1], f->lf.light_pos[i][2]), nr = v3(f->lf.light_dir[i][0], f->lf.light_dir[i][1], f->lf.light_dir[i][2]);
        bool area = f->lf.light_area[i][2] > 0.5f;
        if (area) {                                                     // the nearest point of the rectangle, as the shaders do
            vec3 up = fabsf(nr.y) > 0.99f ? v3(1, 0, 0) : v3(0, 1, 0), rt = v3_norm(v3_cross(up, nr)), u = v3_cross(nr, rt), q = v3_sub(s->p, lp);
            float x = v3_dot(q, rt), y = v3_dot(q, u), ax = f->lf.light_area[i][0], ay = f->lf.light_area[i][1];
            x = x < -ax ? -ax : x > ax ? ax : x; y = y < -ay ? -ay : y > ay ? ay : y;
            lp = v3_add(lp, v3_add(v3_scale(rt, x), v3_scale(u, y)));
        }
        vec3 d = v3_sub(lp, s->p);
        float dist = v3_len(d), rad = f->lf.light_pos[i][3];
        if (dist >= rad || dist < 1e-4f) continue;
        d = v3_scale(d, 1.0f / dist);
        if (v3_dot(d, s->n) <= 0.0f || v3_dot(d, s->ng) <= 0.0f) continue;
        float w = 1.0f - powf(dist / rad, 4.0f), att = w * w / (1.0f + 0.1f * dist * dist), cw = f->lf.light_dir[i][3];
        if (area) att *= fmaxf(-v3_dot(d, nr), 0.0f);
        else if (cw > -0.5f) { float x = (-v3_dot(d, nr) - cw) / ((1.0f - cw) * 0.35f); x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; att *= x * x * (3.0f - 2.0f * x); }
        if (att <= 0.0f || ref__trace(f, o, d, dist - 0.35f, true, &h)) continue;       // (the shadow maps start 0.3 m from the lamp: its own shape does not shade it)
        vec3 c = v3_scale(v3(f->lf.light_rgb[i][0], f->lf.light_rgb[i][1], f->lf.light_rgb[i][2]), att);
        float nd = v3_dot(s->n, d);
        sum = v3_add(sum, ref__mul(c, white ? v3(nd, nd, nd) : ref__brdf(s, V, d)));
    }
    return sum;
}
static vec3 ref__about(vec3 n, float x, float y, float z) {
    vec3 b = v3_norm(fabsf(n.x) > 0.5f ? v3_cross(n, v3(0, 1, 0)) : v3_cross(n, v3(1, 0, 0))), c = v3_cross(n, b);
    return v3_norm(v3_add(v3_add(v3_scale(b, x), v3_scale(c, y)), v3_scale(n, z)));
}
// the light that comes back along the next ray, bounce after bounce. white: the first surface counts as white and matt (the indirect light that arrives at it)
static vec3 ref__indirect(const Ref *f, RefSurf s, vec3 V, uint32_t *rs, bool white) {
    vec3 sum = v3(0, 0, 0), th = v3(1, 1, 1);
    for (int b = 0; b < REF_BOUNCES; b++) {
        vec3 w, F0 = v3_add(v3_scale(v3(0.04f, 0.04f, 0.04f), 1.0f - s.metal), v3_scale(s.alb, s.metal)), dif = v3_scale(s.alb, 1.0f - s.metal);
        float ps = white && !b ? 0.0f : ref__max3(F0) / (ref__max3(F0) + ref__max3(dif) + 1e-6f), r0 = ref__rnd(rs), r1 = 6.2831853f * ref__rnd(rs), r2 = ref__rnd(rs);
        bool thru = false;
        if (s.leaf > 0.0f && !(white && !b) && ref__rnd(rs) < 0.4f) {     // through the leaf
            float q = sqrtf(r2);
            w = ref__about(v3_scale(s.n, -1.0f), cosf(r1) * q, sinf(r1) * q, sqrtf(1.0f - r2));
            th = v3_scale(ref__mul(th, ref__through(&s)), 1.0f / 0.4f);
            s.ng = v3_scale(s.ng, -1.0f);
            thru = true;
        } else if (s.leaf > 0.0f && !(white && !b)) th = v3_scale(th, 1.0f / 0.6f);
        if (thru) { }
        else if (r0 >= ps) {                                                 // matt: around the normal, cosine weighted
            float q = sqrtf(r2);
            w = ref__about(s.n, cosf(r1) * q, sinf(r1) * q, sqrtf(1.0f - r2));
            if (!white || b) th = v3_scale(ref__mul(th, dif), 1.0f / (1.0f - ps));
        } else {                                                        // shiny: around a half vector of the GGX lobe
            float a = s.rough * s.rough, ct = sqrtf((1.0f - r2) / (1.0f + (a * a - 1.0f) * r2)), q = sqrtf(fmaxf(1.0f - ct * ct, 0.0f));
            vec3 H = ref__about(s.n, cosf(r1) * q, sinf(r1) * q, ct);
            float vdh = v3_dot(V, H);
            if (vdh <= 0.0f) break;
            w = v3_sub(v3_scale(H, 2.0f * vdh), V);
            float ndl = v3_dot(s.n, w), ndv = fmaxf(v3_dot(s.n, V), 1e-3f), k = a * 0.5f, fr = powf(1.0f - vdh, 5.0f);
            if (ndl <= 0.0f) break;
            float g = (ndl / (ndl * (1.0f - k) + k)) * (ndv / (ndv * (1.0f - k) + k)) * vdh / (fmaxf(ct, 1e-3f) * ndv) / ps;
            th = ref__mul(th, v3_scale(v3_add(F0, v3_scale(v3_sub(v3(1, 1, 1), F0), fr)), g));
        }
        if (v3_dot(w, s.ng) <= 0.0f) break;
        RefHit h;
        vec3 o = v3_add(s.p, v3_scale(s.ng, 2e-3f));
        if (!ref__trace(f, o, w, 1e5f, false, &h)) { sum = v3_add(sum, ref__mul(th, ref__sky(f, w))); break; }
        s = ref__surface(f, o, w, &h);                                  // (a lamp's own glow is left out here: the light made from it is already in the direct light)
        V = v3_scale(w, -1.0f);
        sum = v3_add(sum, ref__mul(th, ref__direct(f, &s, V, false)));
        if (b > 2) { float p = fminf(ref__max3(th), 0.95f); if (ref__rnd(rs) >= p) break; th = v3_scale(th, 1.0f / p); }
    }
    float m = ref__max3(sum);
    return m > 20.0f ? v3_scale(sum, 20.0f / m) : sum;                  // (a rare bright path would stay as a speck)
}

static int ref__work(void *user) {
    Ref *f = (Ref *)user;
    const r_look *lk = &f->r->look;
    for (int y; (y = SDL_AddAtomicInt(&f->row, 1)) < f->h;)
        for (int x = 0; x < f->w; x++) {
            uint32_t rs = (uint32_t)(y * f->w + x) * 2654435761u + 77u;
            vec3 sum = v3(0, 0, 0);
            float fog = 0.0f;
            int hits = 0, leaves = 0, blades = 0;
            for (int k = 0; k < f->spp; k++) {
                float px = ((float)x + ref__rnd(&rs)) / (float)f->w * 2.0f - 1.0f, py = 1.0f - ((float)y + ref__rnd(&rs)) / (float)f->h * 2.0f;
                vec3 far_ = v3(0, 0, 0);
                m4_project(f->inv, v3(px, py, 0.5f), &far_);
                vec3 d = v3_norm(v3_sub(far_, f->eye));
                RefHit h;
                if (!ref__trace(f, f->eye, d, 1e5f, false, &h)) continue;
                RefSurf s = ref__surface(f, f->eye, d, &h);
                vec3 V = v3_scale(d, -1.0f);
                hits++; leaves += h.inst >= 0; blades += h.inst == -2;
                if (f->ambient) sum = v3_add(sum, ref__indirect(f, s, V, &rs, true));
                else sum = v3_add(sum, v3_add(s.emi, v3_add(ref__direct(f, &s, V, false), ref__indirect(f, s, V, &rs, false))));
                float a = lk->fog_falloff * (s.p.y - f->eye.y), e = expf(-lk->fog_falloff * f->eye.y);
                fog += 1.0f - expf(-h.t / lk->fog_distance * (fabsf(a) < 1e-3f ? e : e * (1.0f - expf(-a)) / a));
            }
            float *o = f->out + 3 * ((size_t)y * f->w + x), q = hits ? 1.0f / (float)hits : 0.0f;
            f->blade[(size_t)y * f->w + x] = (float)blades / (float)f->spp;
            f->green[(size_t)y * f->w + x] = (float)leaves / (float)f->spp;
            o[0] = sum.x * q; o[1] = sum.y * q; o[2] = sum.z * q;
            f->fog[2 * ((size_t)y * f->w + x)] = fog * q; f->fog[2 * ((size_t)y * f->w + x) + 1] = 1.0f - (float)hits / (float)f->spp;
        }
    return 0;
}

static int ref__thread(void *user) { SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW); return ref__work(user); }

static void ref__tri(Ref *f, const float p[3][3], const float n[3][3], const float uv[3][2], int mat) {
    RefTri *t = &f->tri[f->nt++];
    for (int c = 0; c < 3; c++) { t->a[c] = p[0][c]; t->e1[c] = p[1][c] - p[0][c]; t->e2[c] = p[2][c] - p[0][c]; }
    memcpy(t->n, n, sizeof t->n); memcpy(t->uv, uv, sizeof t->uv);
    t->mat = mat;
    memset(t->col, 255, sizeof t->col);
}
// the plants of the last frame: their meshes read from the file again (they live on the GPU otherwise)
static void ref__plants(Ref *f) {
    const R *r = f->r;
    const Flora *fl = r->flora;
    size_t size = 0;
    uint32_t hd[8];
    if (!fl || fl->nall < 1 || (!r->veg.trees && !r->veg.bushes) || (r->dbg & 2097152)) return;
    f->raw = fl_file("assets/flora.bin", &size);
    if (!f->raw || size < sizeof hd) return;
    memcpy(hd, f->raw, sizeof hd);
    const size_t nv = hd[2], ni = hd[3], tn = hd[5];
    const uint8_t *vb = f->raw + sizeof hd + hd[1] * sizeof(FlPlant), *ib = vb + nv * 20, *tiles = ib + ni * 4;
    if ((int)hd[1] != fl->np || size < (size_t)(tiles - f->raw) + hd[4] * tn * tn * 4) return;
    Ref *k = (Ref *)SDL_calloc((size_t)fl->np * 2 + 1, sizeof *k), *bx = k ? k + fl->np * 2 : NULL;
    FlInst *in = (FlInst *)SDL_malloc((size_t)fl->nall * sizeof *in);
    f->kind = k; f->inst = in;
    if (!k || !in) return;
    for (int i = 0; i < fl->np; i++) for (int l = 0; l < 2; l++) {
        Ref *q = &k[i * 2 + l];
        const FlPlant *p = &fl->p[i];
        q->r = r; q->tiles = tiles; q->tile_n = (int)tn;
        q->tri = (RefTri *)SDL_malloc(sizeof *q->tri * (p->num[l] / 3 + 1));
        q->node = (RefNode *)SDL_malloc(sizeof *q->node * (p->num[l] / 3 + 1) * 2);
        if (!q->tri || !q->node) return;
        for (uint32_t t = 0; t + 2 < p->num[l]; t += 3) {
            float a[3][3], b[3][3], uv[3][2];
            uint8_t col[3][4];
            for (int c = 0; c < 3; c++) {
                uint32_t ix;
                int16_t xyz[4], st[2];
                int8_t n[4];
                memcpy(&ix, ib + (p->first[l] + t + (uint32_t)c) * 4, 4);
                const uint8_t *v = vb + (size_t)(ix + p->base[l]) * 20;
                memcpy(xyz, v, 8); memcpy(n, v + 8, 4); memcpy(st, v + 12, 4); memcpy(col[c], v + 16, 4);
                for (int e = 0; e < 3; e++) { a[c][e] = (float)xyz[e] / 1024.0f; b[c][e] = (float)n[e] / 127.0f; }
                uv[c][0] = (float)st[0] / 2048.0f; uv[c][1] = (float)st[1] / 2048.0f;
            }
            bool leaf = col[0][3] >= 128;
            ref__tri(q, a, b, uv, leaf ? (col[0][3] - 128) | 256 : col[0][3]);
            for (int c = 0; c < 3; c++) memcpy(q->tri[q->nt - 1].col[c], col[c], 3);
        }
        if (q->nt) ref__build(q, 0, q->nt, 0);
    }
    bx->tri = (RefTri *)SDL_malloc(sizeof *bx->tri * (size_t)fl->nall);
    bx->node = (RefNode *)SDL_malloc(sizeof *bx->node * (size_t)fl->nall * 2);
    if (!bx->tri || !bx->node) return;
    for (int i = 0; i < fl->nall; i++) {
        FlInst q = fl->all[i];
        if (r->has_model && q.x > r->rk_mlo[0] - 4.0f && q.x < r->rk_mhi[0] + 4.0f && q.z > r->rk_mlo[1] - 4.0f && q.z < r->rk_mhi[1] + 4.0f) continue;       // (inside the model: tree.vert drops it)
        float dx = q.x - f->eye.x, dz = q.z - f->eye.z;
        q.need = dx * dx + dz * dz > 80.0f * 80.0f ? 1.0f : 0.0f;       // (here: the light mesh)
        const RefNode *root = k[(int)q.id * 2 + (q.need > 0.5f)].node;
        if (k[(int)q.id * 2 + (q.need > 0.5f)].nn < 1) continue;
        float rd = 0.0f, a[3][3], z[3][3] = { { 0 } }, uv[3][2] = { { 0 } };
        for (int c = 0; c < 4; c++) rd = fmaxf(rd, hypotf(c & 1 ? root->lo[0] : root->hi[0], c & 2 ? root->lo[2] : root->hi[2]));
        rd *= q.scale;
        a[0][0] = q.x - rd; a[0][1] = q.y + root->lo[1] * q.scale; a[0][2] = q.z - rd;
        a[1][0] = q.x + rd; a[1][1] = q.y + root->hi[1] * q.scale; a[1][2] = q.z + rd;
        memcpy(a[2], a[0], sizeof a[2]);
        in[f->ninst] = q;
        ref__tri(bx, a, z, uv, f->ninst++);
    }
    if (!bx->nt) return;
    bx->r = r; bx->kind = k; bx->inst = in; bx->ninst = -1;             // (-1: this one is the tree of the boxes)
    ref__build(bx, 0, bx->nt, 0);
    f->boxes = bx;
}
// the grass: the tufts that grass.comp listed for the last frame, read back, and veg.vert's triangles made from them. (Those out of view are not in the list, unless the ticket says `grasscull 1`)
static float ref__on(const Ref *f, float x, float y, float z) {         // the height of the traced ground there: its cells are flatter than the real one
    RefHit h;
    return ref__walk(f, v3(x, y + 30.0f, z), v3(0, -1, 0), 60.0f, false, &h) && f->tri[h.tri].mat < 0 ? y + 30.0f - h.t : y;
}
static void ref__blade(Ref *g, vec3 a, vec3 b, vec3 c, const float ca[3], const float cb[3], int mat) {
    float p[3][3] = { { a.x, a.y, a.z }, { b.x, b.y, b.z }, { c.x, c.y, c.z } }, n[3][3] = { { 0 } }, uv[3][2] = { { 0 } };
    ref__tri(g, p, n, uv, mat);
    for (int k = 0; k < 3; k++) for (int i = 0; i < 3; i++) g->tri[g->nt - 1].col[k][i] = (uint8_t)(sqrtf(fminf(k == 2 ? cb[i] : ca[i], 1.0f)) * 255.0f + 0.5f);
}
static void ref__grass(Ref *f) {
    R *r = (R *)f->r;
    if (!r->ref_grass || !r->grass_b || !r->veg.grass || (r->dbg & 2097152)) return;
    const Uint32 size = (Uint32)(r->gr_tufts + r->gr_cards) * 32;
    SDL_GPUTransferBufferCreateInfo bi;
    SDL_zero(bi);
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD; bi.size = size + 32;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(r->dev, &bi);
    SDL_GPUCommandBuffer *cmd = tb ? SDL_AcquireGPUCommandBuffer(r->dev) : NULL;
    if (!cmd) return;
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUBufferRegion a = { r->grass_b, 0, size }, b = { r->grass_args, 0, 32 };
    SDL_GPUTransferBufferLocation ta = { tb, 0 }, tz = { tb, size };
    SDL_DownloadFromGPUBuffer(cp, &a, &ta); SDL_DownloadFromGPUBuffer(cp, &b, &tz);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *fe = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fe) { SDL_WaitForGPUFences(r->dev, true, &fe, 1); SDL_ReleaseGPUFence(r->dev, fe); }
    const uint8_t *m = (const uint8_t *)SDL_MapGPUTransferBuffer(r->dev, tb, false);
    if (m) {
        const uint32_t *ar = (const uint32_t *)(m + size);
        uint32_t nt = ar[1] < (uint32_t)r->gr_tufts ? ar[1] : (uint32_t)r->gr_tufts, nc = ar[5] < (uint32_t)r->gr_cards ? ar[5] : (uint32_t)r->gr_cards;
        Ref *g = (Ref *)SDL_calloc(1, sizeof *g);
        size_t cap = (size_t)nt * 3 + (size_t)nc * 2 * 20 + 1;
        g->r = r; g->tri = (RefTri *)SDL_malloc(sizeof *g->tri * cap); g->node = (RefNode *)SDL_malloc(sizeof *g->node * cap * 2);
        const float sc = r->veg.grass_height, TAU = 6.2831853f;
        #define H01(x) vg_h01(x)
        for (uint32_t i = 0; g->tri && g->node && i < nt + nc; i++) {
            const uint8_t *q = m + (size_t)(i < nt ? i : (uint32_t)r->gr_tufts + i - nt) * 32;
            float p[4]; uint32_t u[4], hh;
            memcpy(p, q, 16); memcpy(u, q + 16, 16); hh = u[0];
            float col[3], lo[3], hi[3], wx = geo_f16_unpack((uint16_t)u[3]), wz = geo_f16_unpack((uint16_t)(u[3] >> 16)), fade = p[3], y = ref__on(f, p[0], p[1], p[2]), dx = p[0] - f->eye.x, dz = p[2] - f->eye.z, d = sqrtf(dx * dx + dz * dz);
            static const float LO[3] = { 0.72f, 0.88f, 0.70f }, HI[3] = { 1.18f, 1.14f, 0.88f };
            for (int c = 0; c < 3; c++) { float v = (float)((u[1] >> (8 * c)) & 255) / 255.0f; col[c] = v * v; lo[c] = col[c] * LO[c]; hi[c] = col[c] * HI[c]; }
            int ring = (int)(u[2] >> 24) & 3, fl0 = (int)(u[2] >> 16) & 255;
            if (i >= nt) {                                              // a card: its cut-out blades as triangles
                int nb = (int)fminf(fmaxf(r->ref_blades[ring], 2.0f), 20.0f);
                float Hc = (0.34f + 0.4f * H01(hh + 13u)) * sc * fade, W = 1.1f * r->ref_cells[ring];
                for (int k = 0; k < 2; k++) {
                    float an = TAU * H01(hh + 7u) + (1.2f + 0.7f * H01(hh + 43u)) * (float)k, bx = cosf(an), bz = sinf(an);
                    for (int e = 0; e < nb; e++) {
                        uint32_t s = vg_hash(hh + (uint32_t)(k * 97 + e * 31 + 5));
                        float c = (((float)e + 0.5f) / (float)nb - 0.5f) * W, w = W / (float)nb * 0.42f, h = Hc * (0.55f + 0.45f * H01(s)), l = (H01(s + 1u) - 0.5f) * W / (float)nb;
                        ref__blade(g, v3(p[0] + bx * (c - w), y - 0.02f, p[2] + bz * (c - w)), v3(p[0] + bx * (c + w), y - 0.02f, p[2] + bz * (c + w)), v3(p[0] + bx * (c + l) + wx * h * 0.8f, y + h, p[2] + bz * (c + l) + wz * h * 0.8f), lo, hi, -2);
                    }
                }
                continue;
            }
            for (int b2 = 0; b2 < 3; b2++) {
                uint32_t hb = hh + (uint32_t)b2 * 0x9E3779B1u;
                float an = TAU * H01(hb + 7u), H = (0.30f + 0.55f * H01(hb + 13u) * H01(hb + 17u) + 0.15f * H01(hb + 19u)) * sc * fade, w = 0.055f * (0.7f + 0.7f * H01(hb + 21u)) * (1.0f + d * 0.05f), ra = TAU * H01(hb + 29u);
                float bx = cosf(an), bz = sinf(an), ox = p[0] + cosf(ra) * 0.14f * H01(hb + 31u), oz = p[2] + sinf(ra) * 0.14f * H01(hb + 31u), bend = H01(hb + 37u) - 0.5f;
                if (b2 == 0 && fl0) {
                    static const float FC[3][3] = { { 0.60f, 0.58f, 0.50f }, { 0.62f, 0.42f, 0.03f }, { 0.24f, 0.12f, 0.40f } };
                    H = fmaxf(H, 0.42f * sc * fade);
                    float tx = ox - bz * 0.5f * H * bend + wx * H * 0.7f, tz2 = oz + bx * 0.5f * H * bend + wz * H * 0.7f, sz = (fl0 == 2 ? 0.030f : 0.040f) * (1.0f + d * 0.09f), ty = y + H * 1.02f;
                    const float *k = FC[fl0 > 3 ? 2 : fl0 - 1];
                    ref__blade(g, v3(tx - bx * sz, ty - 0.5f * sz, tz2 - bz * sz), v3(tx + bx * sz, ty - 0.5f * sz, tz2 + bz * sz), v3(tx, ty + sz, tz2), k, k, -3);
                    continue;
                }
                float ax = ox - f->eye.x, az = oz - f->eye.z, da = sqrtf(ax * ax + az * az), push = (1.0f - vg_smooth(0.6f, 3.2f, da)) * 0.55f;
                if (da < 1e-3f) da = 1.0f;
                vec3 tip = v3(ox - bz * 0.9f * H * bend + wx * H * 0.8f + ax / da * push * H, y + H * 0.93f * (1.0f - 0.4f * push), oz + bx * 0.9f * H * bend + wz * H * 0.8f + az / da * push * H);
                ref__blade(g, v3(ox - bx * 0.5f * w, y - 0.02f, oz - bz * 0.5f * w), v3(ox + bx * 0.5f * w, y - 0.02f, oz + bz * 0.5f * w), tip, lo, hi, -2);
            }
        }
        #undef H01
        if (g->tri && g->node && g->nt) ref__build(g, 0, g->nt, 0);
        f->grass = g;
        SDL_UnmapGPUTransferBuffer(r->dev, tb);
    }
    SDL_ReleaseGPUTransferBuffer(r->dev, tb);
}
static void ref__plants_free(Ref *f) {
    if (f->grass) { SDL_free(f->grass->tri); SDL_free(f->grass->node); SDL_free(f->grass); }
    if (f->kind) for (int i = 0; i < f->r->flora->np * 2 + 1; i++) { SDL_free(f->kind[i].tri); SDL_free(f->kind[i].node); }
    SDL_free(f->kind); SDL_free((void *)f->inst); SDL_free(f->raw);
}
// the ground's height as the renderer has it: straight between the texels of its height map, 2 m apart (geo_terrain_height itself has steeper banks, which would put shadows into the ruler that the picture's land does not have)
static float ref__height(float x, float z) {
    const float a = floorf(x * 0.5f) * 2.0f, b = floorf(z * 0.5f) * 2.0f, u = (x - a) * 0.5f, v = (z - b) * 0.5f;
    const float p = geo_terrain_height(a, b), q = u > 0.0f ? geo_terrain_height(a + 2.0f, b) : p, r = v > 0.0f ? geo_terrain_height(a, b + 2.0f) : p, s = u > 0.0f && v > 0.0f ? geo_terrain_height(a + 2.0f, b + 2.0f) : u > 0.0f ? q : r;
    return (p + (q - p) * u) * (1.0f - v) + (r + (s - r) * u) * v;
}
static void ref__ground(Ref *f, float cell, float hole) {               // a grid around the camera, without the cells inside `hole`
    float ox = floorf(f->eye.x / 48.0f) * 48.0f, oz = floorf(f->eye.z / 48.0f) * 48.0f, half = cell * REF_GROUND * 0.5f;
    const float uv[3][2] = { { 0 } };
    for (int j = 0; j < REF_GROUND; j++) for (int i = 0; i < REF_GROUND; i++) {
        float p[4][3], n[4][3];
        float cx = (float)i * cell - half, cz = (float)j * cell - half;
        if (cx >= -hole && cx + cell <= hole && cz >= -hole && cz + cell <= hole) continue;
        for (int k = 0; k < 4; k++) {
            float x = ox + cx + (float)(k & 1) * cell, z = oz + cz + (float)(k >> 1) * cell, e = 2.0f;
            p[k][0] = x; p[k][1] = ref__height(x, z); p[k][2] = z;
            vec3 q = v3_norm(v3(ref__height(x - e, z) - ref__height(x + e, z), 2.0f * e, ref__height(x, z - e) - ref__height(x, z + e)));      // (= terrain.vert's)
            n[k][0] = q.x; n[k][1] = q.y; n[k][2] = q.z;
        }
        static const int T[2][3] = { { 0, 2, 1 }, { 1, 2, 3 } };
        for (int t = 0; t < 2; t++) {
            float a[3][3], b[3][3];
            for (int k = 0; k < 3; k++) { memcpy(a[k], p[T[t][k]], sizeof a[k]); memcpy(b[k], n[T[t][k]], sizeof b[k]); }
            ref__tri(f, a, b, uv, -1);
        }
    }
}

static float ref__curve(float x) { x = (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f); return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }      // ACES (Narkowicz)
static void ref__agx(float c[3]) {            // = grade.frag's agx
    static const float M[3][3] = { { 0.842479062f, 0.0784336f, 0.0792237451f }, { 0.0423282422f, 0.878468636f, 0.0791661275f }, { 0.0423756549f, 0.0784336f, 0.879142974f } };
    static const float I[3][3] = { { 1.196879005f, -0.0980208811f, -0.0990297441f }, { -0.0528968518f, 1.15190313f, -0.0989611768f }, { -0.0529716355f, -0.0980434501f, 1.151073673f } };
    float x[3];
    for (int k = 0; k < 3; k++) {
        float v = M[k][0] * c[0] + M[k][1] * c[1] + M[k][2] * c[2];
        v = (log2f(v > 1e-6f ? v : 1e-6f) + 12.47393f) / (4.026069f + 12.47393f);
        v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        float v2 = v * v, v4 = v2 * v2;
        v = 15.5f * v4 * v2 - 40.14f * v4 * v + 31.96f * v4 - 6.868f * v2 * v + 0.4298f * v2 + 0.1191f * v - 0.00232f;
        x[k] = powf(v > 0.0f ? v : 0.0f, 1.38f);
    }
    float y = 0.2126f * x[0] + 0.7152f * x[1] + 0.0722f * x[2];
    for (int k = 0; k < 3; k++) x[k] = y + 1.25f * (x[k] - y);
    for (int k = 0; k < 3; k++) { float v = I[k][0] * x[0] + I[k][1] * x[1] + I[k][2] * x[2]; c[k] = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
}
static void ref__grade(const r_grade *g, float c[3], float u, float v) {        // = grade.frag without the bloom and the grain: c is light in, the picture out
    float vg = 1.0f - g->vignette * ((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f)) * 3.0f, a[3];
    for (int k = 0; k < 3; k++) { c[k] *= g->exposure * vg; a[k] = powf(ref__curve(c[k]), 1.0f / 2.2f); }
    ref__agx(c);
    for (int k = 0; k < 3; k++) { c[k] = a[k] + (c[k] - a[k]) * g->film; c[k] += (c[k] * c[k] * (3.0f - 2.0f * c[k]) - c[k]) * g->contrast; }
    float l = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2], w = 0.5f * g->warmth;
    const float cool[3] = { 1.0f - w, 1.0f, 1.0f + w }, warm[3] = { 1.0f + w, 1.0f, 1.0f - w };
    for (int k = 0; k < 3; k++) { float x = (l + (c[k] - l) * g->saturation) * (cool[k] + (warm[k] - cool[k]) * l); c[k] = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
}

bool r_reference(R *r, const char *path, const char *meta, int rays, char *report, size_t report_n) {
    if (!r || !r->ref_ok || r->rt_w < 1) return false;
    uint64_t t0 = SDL_GetPerformanceCounter();
    Ref f;
    memset(&f, 0, sizeof f);
    f.r = r; f.w = r->rt_w; f.h = r->rt_h; f.spp = rays < 1 ? 64 : rays > 4096 ? 4096 : rays;
    f.lf = r->ref_lf;
    f.ambient = (r->dbg & 33554432) != 0;
    f.eye = v3(r->ref_view.cam_pos[0], r->ref_view.cam_pos[1], r->ref_view.cam_pos[2]);
    f.to_sun = v3(-f.lf.sun_dir[0], -f.lf.sun_dir[1], -f.lf.sun_dir[2]);
    f.sun = v3(f.lf.sun_rgb[0], f.lf.sun_rgb[1], f.lf.sun_rgb[2]);
    mat4 vp;
    memcpy(vp.m, r->ref_view.view_proj, sizeof vp.m);
    f.inv = m4_inverse(vp);
    for (int i = 0; i < 256; i++) { float c = (float)i / 255.0f; f.lin[i] = c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
    f.sky_scale = f.lf.sh[0][3];
    int cap = REF_GROUND * REF_GROUND * 8;
    for (int i = 0; r->has_model && i < vec_len(r->model.v); i++) if (r->model.v[i].mesh) cap += (int)(r->model.v[i].mesh->ni / 3);
    f.tri = (RefTri *)SDL_malloc(sizeof *f.tri * (size_t)cap);
    f.node = (RefNode *)SDL_malloc(sizeof *f.node * (size_t)cap * 2);
    f.out = (float *)SDL_calloc((size_t)f.w * f.h * 3, sizeof(float));
    f.fog = (float *)SDL_calloc((size_t)f.w * f.h * 2, sizeof(float));
    f.blade = (float *)SDL_calloc((size_t)f.w * f.h, sizeof(float));
    f.green = (float *)SDL_calloc((size_t)f.w * f.h, sizeof(float));
    uint8_t *px = (uint8_t *)SDL_malloc((size_t)f.w * f.h * 4);
    bool ok = f.green && f.blade && f.tri && f.node && f.out && f.fog && px;
    if (ok) {
        mat4 place;
        memcpy(place.m, r->place, sizeof place.m);
        for (int i = 0; r->has_model && i < vec_len(r->model.v); i++) {
            const GeoProp *p = &r->model.v[i];
            const GeoMesh *m = p->mesh;
            if (!m || !m->cpu_v || !m->cpu_i) continue;
            mat4 pm;
            memcpy(pm.m, p->model, sizeof pm.m);
            mat4 mm = m4_mul(place, pm);
            for (uint32_t k = 0; k + 2 < m->ni; k += 3) {
                float a[3][3], b[3][3], uv[3][2];
                for (int q = 0; q < 3; q++) {
                    float pp[3], nn[3], tt[4];
                    geo_vertex_unpack(&m->cpu_v[m->cpu_i[k + (uint32_t)q]], pp, nn, tt, uv[q]);
                    vec3 w = m4_point(mm, v3(pp[0], pp[1], pp[2])), n = v3_norm(m4_dir(mm, v3(nn[0], nn[1], nn[2])));
                    a[q][0] = w.x; a[q][1] = w.y; a[q][2] = w.z; b[q][0] = n.x; b[q][1] = n.y; b[q][2] = n.z;
                }
                ref__tri(&f, a, b, uv, i);
            }
        }
        ref__ground(&f, 0.75f, 0.0f);                                   // (as fine as the grass needs to stand on it)
        ref__ground(&f, 3.0f, 60.0f);
        ref__ground(&f, 12.0f, 240.0f);                                  // (without it a ridge 300 m away was a few triangles, and let the evening sun through)
        ref__ground(&f, 48.0f, 960.0f);
        ref__build(&f, 0, f.nt, 0);
        ref__plants(&f);
        ref__grass(&f);
        SDL_Thread *th[64];
        int nth = SDL_GetNumLogicalCPUCores();
        nth = nth < 3 ? nth : nth > 64 ? 63 : nth - 1;                  // (one core stays free, and the threads give way to whatever else runs: a trace takes minutes)
        if (nth < 1) nth = 1;
        int made = 0;
        for (int i = 0; i < nth; i++) if ((th[made] = SDL_CreateThread(ref__thread, "reference", &f)) != NULL) made++;
        if (!made) ref__work(&f);
        while (made && SDL_GetAtomicInt(&f.row) < f.h + made) { SDL_PumpEvents(); SDL_Delay(15); }      // (each thread takes one row too many and stops; the window answers meanwhile)
        for (int i = 0; i < made; i++) SDL_WaitThread(th[i], NULL);
        // the picture: the fog into the sky, the film and the grade; and how far the last shot from this camera is from it (over the surfaces, not the sky)
        bool cmp = r->ref_shot && r->ref_shot_w == f.w && r->ref_shot_h == f.h && !memcmp(r->ref_shot_vp, r->ref_view.view_proj, sizeof r->ref_shot_vp) && r->ref_shot_dbg == r->dbg;
        const float expo = f.lf.sh[1][3] > 0.0f ? f.lf.sh[1][3] : 1.0f;     // the eye adaptation of the frame
        double sr = 0.0, ss = 0.0, err = 0.0, gr = 0.0, gs = 0.0, gc[2][3] = { { 0 } }, br = 0.0, bs = 0.0;
        size_t n = 0, gn = 0, bn = 0;
        for (int pass = 0; pass < 2; pass++) for (int y = 0; y < f.h; y++) for (int x = 0; x < f.w; x++) {      // (the light first, then the film: the shade is opened up by the light round a pixel, as grade.frag does)
            size_t i = (size_t)y * f.w + x;
            float c[3], sk[3], fg = f.fog[2 * i], cover = f.fog[2 * i + 1];
            if (!pass) {
            vec3 far_ = v3(0, 0, 0);
            m4_project(f.inv, v3(((float)x + 0.5f) / (float)f.w * 2.0f - 1.0f, 1.0f - ((float)y + 0.5f) / (float)f.h * 2.0f, 0.5f), &far_);
            vec3 d = v3_norm(v3_sub(far_, f.eye));
            vec3 bg = ref__background(&f, d), hv = ref__background(&f, v3_norm(v3(d.x, 0.0f, d.z)));
            const float bgc[3] = { bg.x, bg.y, bg.z }, hvc[3] = { hv.x, hv.y, hv.z };
            for (int k = 0; k < 3; k++) {
                float hz = hvc[k] * expo;
                sk[k] = bgc[k] * expo;
                float v = f.out[3 * i + (size_t)k];
                if (f.ambient) { c[k] = powf(fminf(v, 1.0f), 1.0f / 2.2f); continue; }
                c[k] = v * expo;
                c[k] += (hz - c[k]) * fg;
                c[k] += (sk[k] - c[k]) * cover;
            }
            memcpy(f.out + 3 * i, c, sizeof c);
            continue;
            }
            memcpy(c, f.out + 3 * i, sizeof c);
            if (!f.ambient && r->shade_lift > 1.01f && r->grade.on && !(r->dbg & 8388608)) {
                float yy = 0.0f, m = 0.0f;
                for (int b = -3; b <= 3; b++) for (int a = -3; a <= 3; a++) { int X = x + a, Y = y + b; if (X < 0 || Y < 0 || X >= f.w || Y >= f.h || a * a + b * b > 11) continue; const float *q = f.out + 3 * ((size_t)Y * f.w + X); yy += 0.2126f * q[0] + 0.7152f * q[1] + 0.0722f * q[2]; m += 1.0f; }
                yy *= r->grade.exposure / m;
                const float lift = 1.0f + (r->shade_lift - 1.0f) / (1.0f + powf(yy / 0.10f, 1.5f));
                for (int k = 0; k < 3; k++) c[k] *= lift;
            }
            if (!f.ambient) ref__grade(r->grade.on && !(r->dbg & 8388608) ? &r->grade : &R_GRADE_OFF, c, ((float)x + 0.5f) / (float)f.w, ((float)y + 0.5f) / (float)f.h);
            for (int k = 0; k < 3; k++) px[4 * i + (size_t)k] = (uint8_t)(c[k] * 255.0f + 0.5f);
            px[4 * i + 3] = 255;
            if (cmp && cover < 0.01f) {
                double A = 0.0, B = 0.0;
                static const double W[3] = { 0.2126, 0.7152, 0.0722 };
                for (int k = 0; k < 3; k++) { A += W[k] * pow(px[4 * i + (size_t)k] / 255.0, 2.2); B += W[k] * pow(r->ref_shot[4 * i + (size_t)k] / 255.0, 2.2); }
                sr += A; ss += B; err += fabs(A - B); n++;
                if (f.blade[i] > 0.5f) { br += A; bs += B; bn++; }
                if (f.green[i] > 0.95f) { gr += A; gs += B; gn++; for (int k = 0; k < 3; k++) { gc[0][k] += pow(px[4 * i + (size_t)k] / 255.0, 2.2); gc[1][k] += pow(r->ref_shot[4 * i + (size_t)k] / 255.0, 2.2); } }
            }
        }
        ok = r__write_png(path, px, f.w, f.h, 2, meta);
        double sec = (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency();
        int len = snprintf(report, report_n, "%dx%d, %d rays a pixel, %d triangles, %d threads, %.1f s", f.w, f.h, f.spp, f.nt, nth, sec);
        if (cmp && n && sr > 0.0 && len > 0 && (size_t)len < report_n)
            snprintf(report + len, report_n - (size_t)len, "; the last shot has %.0f%% of its light, and is off by %.0f%% on average", 100.0 * ss / sr, 100.0 * err / sr);
        len = (int)strlen(report);
        if (f.boxes && (size_t)len < report_n) len += snprintf(report + len, report_n - (size_t)len, "; %d plants", f.ninst);
        if (cmp && gn > 100 && gr > 0.0 && (size_t)len < report_n)
            snprintf(report + len, report_n - (size_t)len, ", %.0f%% of the light on them (red %.0f, green %.0f, blue %.0f)", 100.0 * gs / gr, 100.0 * gc[1][0] / gc[0][0], 100.0 * gc[1][1] / gc[0][1], 100.0 * gc[1][2] / gc[0][2]);
        len = (int)strlen(report);
        if (cmp && gn > 100 && n > gn + 100 && sr > gr && (size_t)len < report_n) snprintf(report + len, report_n - (size_t)len, ", %.0f%% on the rest", 100.0 * (ss - gs) / (sr - gr));
        len = (int)strlen(report);
        if (f.grass && (size_t)len < report_n) len += snprintf(report + len, report_n - (size_t)len, "; %d blades of grass", f.grass->nt);
        if (cmp && bn > 100 && br > 0.0 && (size_t)len < report_n) snprintf(report + len, report_n - (size_t)len, ", %.0f%% of the light on them", 100.0 * bs / br);
    }
    ref__plants_free(&f); SDL_free(f.green); SDL_free(f.blade);
    SDL_free(f.tri); SDL_free(f.node); SDL_free(f.out); SDL_free(f.fog); SDL_free(px);
    return ok;
}
#undef REF_BOUNCES
#undef REF_LEAF
#undef REF_GROUND
