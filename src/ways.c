// ways.c: where people and animals have been (part of gpu.c). Looks at the land's shape once at the start (8 m cells of the height map) and works out: how damp each place is (the land that drains through it),
// where a cart road and the trodden trails run (the cheapest way there: round a hill sooner than over it, across a stream only where it must, and along a way that is there already), and where a barn, its walls and fences stand.
// The ways themselves are kept by terrain.c (geo_way_dist); the ground's paint reads the map made here (vt_bake.frag); the things are drawn like plants (flora.c, "wall a", "barn", ..: library/farm).
#define WY 512                          // cells a side
#define WY_C (GEO_WORLD / (float)WY)
static uint8_t *wy_damp;                // geo_damp reads it
typedef struct WyQ { float f; int c; } WyQ;
typedef struct Wy { float *h, *g; int *from; uint8_t *way, *shut; float *soil; int soil_of, hole; WyQ *q; int nq, cap; } Wy;
static void wy_push(Wy *w, float f, int c) { if (w->nq >= w->cap) return; int i = w->nq++; while (i && w->q[(i - 1) / 2].f > f) { w->q[i] = w->q[(i - 1) / 2]; i = (i - 1) / 2; } w->q[i] = (WyQ){ f, c }; }
static WyQ wy_pop(Wy *w) { const WyQ r = w->q[0], e = w->q[--w->nq]; int i = 0; for (;;) { int a = 2 * i + 1; if (a >= w->nq) break; if (a + 1 < w->nq && w->q[a + 1].f < w->q[a].f) a++; if (w->q[a].f >= e.f) break; w->q[i] = w->q[a]; i = a; } w->q[i] = e; return r; }
static float wy_x(int c) { return ((float)(c % WY) + 0.5f) * WY_C - GEO_WORLD * 0.5f; }
static float wy_z(int c) { return ((float)(c / WY) + 0.5f) * WY_C - GEO_WORLD * 0.5f; }
static int wy_at(float x, float z) { int i = (int)((x + GEO_WORLD * 0.5f) / WY_C), k = (int)((z + GEO_WORLD * 0.5f) / WY_C); i = i < 2 ? 2 : i > WY - 3 ? WY - 3 : i; k = k < 2 ? 2 : k > WY - 3 ? WY - 3 : k; return k * WY + i; }
static const int WY_D[16][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 }, { 2, 1 }, { 2, -1 }, { -2, 1 }, { -2, -1 }, { 1, 2 }, { 1, -2 }, { -1, 2 }, { -1, -2 } };

// rain runs from every cell to the lowest one beside it, hollows overflow at their lowest edge (the flood from the sea upward gives the order); how much passes through each says how damp it is
static void wy_rain(Wy *w) {
    const int F = WY * WY; int *ord = (int *)SDL_malloc((size_t)F * sizeof(int)), n = 0; float *a = w->g; if (!ord) return;
    memset(w->shut, 0, (size_t)F); w->nq = 0;
    for (int c = 0; c < F; c++) { const int i = c % WY, k = c / WY; a[c] = WY_C * WY_C; if (w->h[c] < -1.9f || !i || !k || i == WY - 1 || k == WY - 1) { wy_push(w, w->h[c], c); w->shut[c] = 1; w->from[c] = c; } }
    while (w->nq) {
        const WyQ q = wy_pop(w); ord[n++] = q.c; const int i = q.c % WY, k = q.c / WY;
        for (int d = 0; d < 8; d++) { const int I = i + WY_D[d][0], K = k + WY_D[d][1], c = K * WY + I; if (I < 0 || K < 0 || I >= WY || K >= WY || w->shut[c]) continue; w->shut[c] = 1; w->from[c] = q.c; wy_push(w, fmaxf(w->h[c], q.f + 1e-4f), c); }
    }
    for (int j = 0; j < n; j++) {
        const int c = ord[j], i = c % WY, k = c / WY; if (w->from[c] == c) continue; float best = 0.0f;
        for (int d = 0; d < 8; d++) { const int I = i + WY_D[d][0], K = k + WY_D[d][1], e = K * WY + I; if (I < 0 || K < 0 || I >= WY || K >= WY) continue; const float s = (w->h[c] - w->h[e]) / (d > 3 ? 1.4142f : 1.0f); if (s > best) { best = s; w->from[c] = e; } }
    }
    SDL_free(ord);
    ord = (int *)SDL_calloc((size_t)F, sizeof(int)); if (!ord) return;      // (the steepest way down may go against the flood's order: count what each cell waits for)
    for (int c = 0; c < F; c++) if (w->from[c] != c) ord[w->from[c]]++;
    int *st = (int *)SDL_malloc((size_t)F * sizeof(int)); n = 0; if (!st) { SDL_free(ord); return; }
    for (int c = 0; c < F; c++) if (!ord[c]) st[n++] = c;
    while (n) { const int c = st[--n], t = w->from[c]; if (t == c) continue; a[t] += a[c]; if (--ord[t] == 0) st[n++] = t; }
    SDL_free(st); SDL_free(ord);
    if (!wy_damp) wy_damp = (uint8_t *)SDL_malloc((size_t)F); uint8_t *t = (uint8_t *)SDL_malloc((size_t)F); if (!wy_damp || !t) { SDL_free(t); return; }
    for (int c = 0; c < F; c++) { const float v = (log2f(a[c]) - 5.5f) / 13.0f; wy_damp[c] = (uint8_t)(255.0f * fminf(fmaxf(v, 0.0f), 1.0f)); }
    for (int q = 0; q < 2; q++) { memcpy(t, wy_damp, (size_t)F); for (int k = 1; k < WY - 1; k++) for (int i = 1; i < WY - 1; i++) { const int c = k * WY + i; wy_damp[c] = (uint8_t)((4 * t[c] + 2 * (t[c - 1] + t[c + 1] + t[c - WY] + t[c + WY]) + t[c - WY - 1] + t[c - WY + 1] + t[c + WY - 1] + t[c + WY + 1]) / 16); } }
    SDL_free(t); geo_set_damp(wy_damp, WY);
}
#define WY_FORT_H 18.2f                 // half the side of a castle's yard, from the middle of one tower to the next
// the cheapest way from a to b; out: its cells, in order. 0: there is none
static int wy_find(Wy *w, int a, int b, int kind, int *out, int room) {
    const int F = WY * WY; const bool road = kind == GEO_ROAD; for (int c = 0; c < F; c++) w->g[c] = 1e18f;
    if (w->soil_of != kind) { w->soil_of = kind; for (int c = 0; c < F; c++) w->soil[c] = -1.0f; }
    memset(w->shut, 0, (size_t)F); w->nq = 0; w->g[a] = 0.0f; w->from[a] = a; wy_push(w, 0.0f, a); const float bx = (float)(b % WY), bz = (float)(b / WY), H = road ? 0.9f : 0.42f; int seen = 0;
    while (w->nq) {
        const int c = wy_pop(w).c, i = c % WY, k = c / WY; if (w->shut[c]) continue; w->shut[c] = 1; if (c == b || ++seen > 120000) break;
        for (int d = 0; d < 16; d++) {
            const int I = i + WY_D[d][0], K = k + WY_D[d][1], e = K * WY + I; if (I < 2 || K < 2 || I >= WY - 2 || K >= WY - 2 || w->shut[e] || w->h[e] < (road ? 0.8f : 0.0f) || (w->hole >= 0 && abs(I - w->hole % WY) < 2 && abs(K - w->hole / WY) < 2)) continue;      // (hole: where the barn stands)
            const float len = WY_C * (d < 4 ? 1.0f : d < 8 ? 1.41421f : 2.23607f), up = fabsf(w->h[e] - w->h[c]) / len; if (up > (road ? 0.24f : 0.75f)) continue;
            float s = 1.0f + (road ? up * up * 260.0f : up * up * 28.0f), side = fabsf(w->h[e - WY] - w->h[e + WY]) + fabsf(w->h[e - 1] - w->h[e + 1]); s += (road ? 2.2f : 0.5f) * (side / (4.0f * WY_C)) * 4.0f;
            if (w->soil[e] < 0.0f && road) { bool in = false; for (int q = 0; q < wy_nfort; q++) { const float x = wy_x(e) - wy_fort[q][0], z = wy_z(e) - wy_fort[q][1], C = cosf(wy_fort[q][2]), S = sinf(wy_fort[q][2]); in |= fabsf(x * C + z * S) < WY_FORT_H + 7.0f && fabsf(-x * S + z * C) < WY_FORT_H + 5.0f; } if (in) w->soil[e] = 40.0f; }      // (nor through a castle)
            if (w->soil[e] < 0.0f) { const float x = wy_x(e), z = wy_z(e); w->soil[e] = (road ? 1.0f + 0.7f * vg_smooth(0.48f, 0.58f, fl_wood(x, z)) : 1.0f) * (0.85f + 0.35f * vg_vnoise(x * 0.021f, z * 0.021f, 131u + (uint32_t)kind)); if (geo_river_dist(x, z, NULL) < 5.0f) w->soil[e] += 100.0f; }      // (worked out once a cell; over 100: a river)
            const bool ford = w->soil[e] > 50.0f; s *= ford ? w->soil[e] - 100.0f : w->soil[e]; if (w->way[e]) s *= 0.45f;
            float cost = len * s; if (ford) cost += road ? 90.0f : 14.0f;
            if (w->g[c] + cost < w->g[e]) { w->g[e] = w->g[c] + cost; w->from[e] = c; const float dx = (float)I - bx, dz = (float)K - bz; wy_push(w, w->g[e] + H * WY_C * sqrtf(dx * dx + dz * dz), e); }
        }
    }
    if (!w->shut[b]) return 0;
    int n = 0; for (int c = b; n < room; c = w->from[c]) { out[n++] = c; if (c == a) break; }
    for (int i = 0; i < n / 2; i++) { const int t = out[i]; out[i] = out[n - 1 - i]; out[n - 1 - i] = t; }
    return n;
}
// lays a way: the stretches that are not trodden yet
static void wy_lay(Wy *w, int a, int b, int kind) {
    enum { MOST = 1500 }; static int c[MOST]; static float p[MOST][2], q[MOST][2]; const int n = wy_find(w, a, b, kind, c, MOST); if (n < 4) { SDL_Log("gpu2: no way for a %s from %.0f %.0f to %.0f %.0f", kind == GEO_ROAD ? "road" : "trail", wy_x(a), wy_z(a), wy_x(b), wy_z(b)); return; }
    for (int i = 0; i < n; i++) { p[i][0] = wy_x(c[i]); p[i][1] = wy_z(c[i]); }
    for (int s = 0; s < (kind == GEO_ROAD ? 4 : 2); s++) { memcpy(q, p, sizeof q); for (int i = 1; i + 1 < n; i++) if (!w->way[c[i]] || kind == GEO_ROAD) for (int m = 0; m < 2; m++) p[i][m] = 0.25f * q[i - 1][m] + 0.5f * q[i][m] + 0.25f * q[i + 1][m]; }
    for (int i = 0; i < n;) {
        while (i < n && w->way[c[i]]) i++;
        int e = i; while (e < n && !w->way[c[e]]) e++;
        const int i0 = i > 0 ? i - 1 : i, e1 = e < n ? e + 1 : e;      // (on to the way it meets)
        if (e - i >= 3) geo_way_add(kind, (const float (*)[2])&p[i0], e1 - i0);
        i = e;
    }
    for (int i = 0; i < n; i++) w->way[c[i]] = 1;
}
static float wy_mesh(float x, float z); static float gd_rock_at(float x, float z, float gx, float gz);
static void wy_put(int name, float x, float z, float yaw, float len, float scale, float far_) {      // a thing `len` long along its yaw, on the ground's slope
    if (wy_nthing >= WY_THINGS) return;
    const float c = cosf(yaw), s = sinf(yaw), a = wy_mesh(x - 0.5f * len * c, z - 0.5f * len * s), b = wy_mesh(x + 0.5f * len * c, z + 0.5f * len * s); WyThing *t = &wy_thing[wy_nthing++];
    t->x = x; t->z = z; t->y = 0.5f * (a + b); t->yaw = yaw; t->tilt = len > 0.0f ? (b - a) / len : 0.0f; t->scale = scale; t->far_ = far_; t->name = name;
}
static float wy_mesh(float x, float z) {                // the ground as its mesh has it: flat triangles with corners 2 m apart
    const float cx = floorf(x * 0.5f) * 2.0f, cz = floorf(z * 0.5f) * 2.0f, fx = (x - cx) * 0.5f, fz = (z - cz) * 0.5f, a = geo_terrain_height(cx, cz), b = geo_terrain_height(cx + 2.0f, cz), d = geo_terrain_height(cx, cz + 2.0f), e = geo_terrain_height(cx + 2.0f, cz + 2.0f);
    return fx + fz < 1.0f ? a + (b - a) * fx + (d - a) * fz : e + (d - e) * (1.0f - fx) + (b - e) * (1.0f - fz);
}
static float wy_flat(const Wy *w, int c, int R) {       // how uneven the ground is around a cell (the most it rises or falls, m)
    float lo = 1e9f, hi = -1e9f; for (int b = -R; b <= R; b++) for (int a = -R; a <= R; a++) { if (a * a + b * b > R * R + 1) continue; const float h = w->h[c + b * WY + a]; lo = fminf(lo, h); hi = fmaxf(hi, h); } return hi - lo;
}
static float wy_steep(float x, float z) { const float gx = 0.25f * (geo_terrain_height(x + 2.0f, z) - geo_terrain_height(x - 2.0f, z)), gz = 0.25f * (geo_terrain_height(x, z + 2.0f) - geo_terrain_height(x, z - 2.0f)); return sqrtf(gx * gx + gz * gz); }
static float wy_wall[WY_WALL][3]; static int wy_nwall;     // the paddock's wall: its corners, some 2 m apart, all the way round
// The paddock is worked land: the hill was cut and filled to an even slope, the stones carted off, and only then the wall went up, in one clean line. Where: on that side of the barn where it
// takes the least digging. f: its middle x, z, height there, slope in x and z. Returns how much work it is
// (how much work: metres of cutting and filling, in the mean; the river and the road count as well)
typedef struct WySite { GeoWork w; float work; } WySite;
static WySite wy_site(float x, float z, float yaw, float hx, float hz, float out, float steepest) {
    WySite o = { { x, z, yaw, hx, hz, out, 0.0f, 0.0f, 0.0f }, 0.0f }; float h[49], P[49][2], m = 0.0f, a = 0.0f, b = 0.0f, qx = 0.0f, qz = 0.0f; const float c = cosf(yaw), s = sinf(yaw);
    for (int i = 0; i < 49; i++) { const float u = (hx + 0.3f * out) * (float)(i % 7 - 3) / 3.0f, v = (hz + 0.3f * out) * (float)(i / 7 - 3) / 3.0f; P[i][0] = u; P[i][1] = v; h[i] = geo_terrain_height(x + u * c - v * s, z + u * s + v * c); m += h[i] / 49.0f; a += h[i] * u; b += h[i] * v; qx += u * u; qz += v * v; }
    a /= qx; b /= qz; const float g = sqrtf(a * a + b * b), k = g > steepest ? steepest / g : 1.0f; a *= k; b *= k;
    for (int i = 0; i < 49; i++) { const float e = fabsf(h[i] - m - a * P[i][0] - b * P[i][1]), X = x + P[i][0] * c - P[i][1] * s, Z = z + P[i][0] * s + P[i][1] * c; o.work += (e + 0.25f * e * e) / 49.0f + (h[i] < 0.6f ? 0.5f : 0.0f) + (geo_river_dist(X, Z, NULL) < 5.0f ? 0.6f : 0.0f) + (fabsf(geo_way_dist(X, Z, GEO_ROAD, NULL)) < 3.4f ? 0.6f : 0.0f); }
    o.w.y = m; o.w.gx = a * c - b * s; o.w.gz = a * s + b * c; return o;
}
static WySite wy_fold_site(float X, float Z) {
    WySite best = { { 0 }, 1e9f }; for (int k = 0; k < 16; k++) { const float a = 6.2831853f * (float)k / 16.0f; const WySite s = wy_site(X + 40.0f * cosf(a), Z + 40.0f * sinf(a), a, 19.5f, 17.5f, 13.0f, 0.20f); if (s.work < best.work) best = s; } return best;
}
static void wy_fold(void) {
    const WySite f = wy_fold_site(wy_farm[0], wy_farm[1]); GeoWork w = f.w; const float c = cosf(w.yaw), s = sinf(w.yaw); float lx = 0.0f, lz = 0.0f; wy_nwall = 0; enum { A = 720 };
    geo_work_add(&w); SDL_Log("gpu2: a paddock at %.0f %.0f (%.1f m of digging)", w.x, w.z, f.work); wy_field_add(w.x, w.z, 16.9f, 15.1f, w.yaw, WF_HAY);
    for (int i = 0; i < A && wy_nwall < WY_WALL; i++) {
        const float a = 6.2831853f * (float)i / (float)A, q = 6.0f, r = 15.5f / powf(powf(fabsf(cosf(a)), q) + powf(fabsf(sinf(a)), q), 1.0f / q), u = 1.12f * r * cosf(a), v = r * sinf(a), x = w.x + u * c - v * s, z = w.z + u * s + v * c;      // (a rectangle with round corners)
        if (wy_nwall) { const float d = (x - lx) * (x - lx) + (z - lz) * (z - lz), e = (x - wy_wall[0][0]) * (x - wy_wall[0][0]) + (z - wy_wall[0][2]) * (z - wy_wall[0][2]); if (d < 4.2f || (i > A / 2 && e < 1.0f)) continue; }
        wy_wall[wy_nwall][0] = lx = x; wy_wall[wy_nwall][1] = 0.0f; wy_wall[wy_nwall++][2] = lz = z;
    }
    wy_paddock[0] = w.x; wy_paddock[1] = w.z; wy_paddock[2] = 17.0f;
}
// a bridge where a road crosses a river: the road is lifted to it, its banks filled up
static void wy_bridges(void) {
    GeoWayPt *p = (GeoWayPt *)geo_way_points(GEO_ROAD); const int n = geo_way_count(GEO_ROAD);
    for (int i = 6; i < n - 6; i++) {
        GeoRiverPt r; if (geo_river_dist(p[i].x, p[i].z, &r) > -0.55f * r.w) continue; int a = i, b = i;
        while (a > 0 && !p[a].start && geo_river_dist(p[a].x, p[a].z, NULL) < 0.0f) a--; while (b < n - 1 && !p[b].end && geo_river_dist(p[b].x, p[b].z, NULL) < 0.0f) b++;
        const int m = (a + b) / 2, m0 = m - 4 < 0 ? 0 : m - 4, m1 = m + 4 > n - 1 ? n - 1 : m + 4; const float yaw = atan2f(p[m1].z - p[m0].z, p[m1].x - p[m0].x), c = cosf(yaw), s = sinf(yaw); geo_river_dist(p[m].x, p[m].z, &r);
        float y = 0.0f; for (int e = -1; e <= 1; e += 2) y += 0.5f * geo_terrain_height(p[m].x + 9.5f * (float)e * c, p[m].z + 9.5f * (float)e * s); y = fmaxf(y, r.y + 0.85f);
        for (int k = m - 22; k <= m + 22; k++) if (k >= 0 && k < n && (p[k].x - p[m].x) * (p[k].x - p[m].x) + (p[k].z - p[m].z) * (p[k].z - p[m].z) < 50.0f * 50.0f) { const float d = fabsf((float)(k - m)) * 2.0f, w = vg_smooth(40.0f, 9.0f, d); p[k].y += (y - p[k].y) * w; if (d < 12.0f) { const float t = (p[k].x - p[m].x) * c + (p[k].z - p[m].z) * s; p[k].x = p[m].x + t * c; p[k].z = p[m].z + t * s; p[k].dx = c; p[k].dz = s; } }      // (straight over it)
        if (wy_nthing < WY_THINGS) { wy_thing[wy_nthing++] = (WyThing){ p[m].x, p[m].z, y + 0.03f, yaw, 0.0f, 1.0f, 900.0f, WT_BRIDGE }; if (wy_bridge[3] < 0.5f) { wy_bridge[0] = p[m].x; wy_bridge[1] = p[m].z; wy_bridge[2] = yaw; wy_bridge[3] = 1.0f; } }
        i = b + 12;
    }
}
static void wy_house(const WySite *s, int name, float yaw, float far_) {      // on its own level ground
    geo_work_add(&s->w); if (wy_nthing < WY_THINGS) wy_thing[wy_nthing++] = (WyThing){ s->w.x, s->w.z, s->w.y + 0.06f, yaw, 0.0f, 1.0f, far_, name };
}
static float wy_garden[24][4]; static int wy_ngarden;
// the hamlet: cottages on both sides of the road, their doors toward it, each on a level strip; a well where the road is widest; the chapel on the best place a little way off
static void wy_village(void) {
    const float X = wo.hamlet[0], Z = wo.hamlet[1]; const int want = (int)wo.hamlet[2], n = geo_way_count(GEO_ROAD); GeoWayPt *w = (GeoWayPt *)geo_way_points(GEO_ROAD); if (want < 1 || !n) return;
    int mid = 0; float best = 1e18f; for (int i = 0; i < n; i++) { const float d = (w[i].x - X) * (w[i].x - X) + (w[i].z - Z) * (w[i].z - Z); if (d < best) { best = d; mid = i; } } if (best > 60.0f * 60.0f) { SDL_Log("gpu2: no road comes by the hamlet"); return; }
    const float yaw0 = atan2f(w[mid].dz, w[mid].dx); wy_hamlet[2] = yaw0; float at[24][3]; int have = 0;
    { const float x = w[mid].x - w[mid].dz * 5.0f, z = w[mid].z + w[mid].dx * 5.0f; wy_hamlet[0] = x; wy_hamlet[1] = z; wy_hamlet[3] = 1.0f; const WySite s = wy_site(x, z, yaw0, 2.4f, 2.0f, 3.0f, 0.06f); wy_house(&s, WT_WELL, yaw0, 260.0f); at[have][0] = x; at[have][1] = z; at[have++][2] = 2.0f; }
    static const float LEN[4] = { 9.5f, 11.0f, 7.2f, 12.0f }, WID[4] = { 5.6f, 5.6f, 5.0f, 5.6f };
    for (int k = 0, built = 0; k < 90 && built < want; k++) {      // outward from the well, this side and that
        const int side = k & 1 ? 1 : -1, step = (k / 2 + 1) / 2 * (k / 2 & 1 ? 1 : -1) * 3, i = mid + step; if (i < 3 || i >= n - 3) continue; const uint32_t q = vg_hash(7100u + (uint32_t)(k * 13)); const int kind = (built + (int)(q & 1u)) & 3;
        const float dx = w[i].dx, dz = w[i].dz, off = 0.5f * WID[kind] + 4.6f + 3.4f * vg_h01(q + 1u) * vg_h01(q + 2u), x = w[i].x - (float)side * dz * off, z = w[i].z + (float)side * dx * off, yaw = atan2f(dz, dx) + 0.16f * (vg_h01(q + 3u) - 0.5f) + (side > 0 ? 3.14159265f : 0.0f);
        bool free_ = true; for (int j = 0; j < have && free_; j++) free_ = hypotf(at[j][0] - x, at[j][1] - z) > at[j][2] + 0.5f * LEN[kind] + 3.0f + 5.0f * vg_h01(q + 5u);
        if (!free_ || geo_river_dist(x, z, NULL) < 8.5f || fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) < 0.5f * WID[kind] + 3.2f) continue;
        WySite s = wy_site(x, z, yaw, 0.5f * LEN[kind] + 0.9f, 0.5f * WID[kind] + 1.4f, 5.0f, 0.0f); if (s.work > 2.2f) continue;
        s.w.y = fmaxf(s.w.y, w[i].y - 0.35f); wy_house(&s, WT_COTTAGE_A + kind, yaw, 900.0f); at[have][0] = x; at[have][1] = z; at[have++][2] = 0.5f * LEN[kind]; built++;
        if (wy_ngarden < 24) { const float c = cosf(yaw), g = sinf(yaw), b = 0.5f * WID[kind] + 7.6f, gx = x + b * g, gz = z - b * c; const WySite p = wy_site(gx, gz, yaw, 5.4f, 4.4f, 4.0f, 0.12f); bool ok = p.work < 1.6f; for (int j = 0; j < have && ok; j++) ok = hypotf(at[j][0] - gx, at[j][1] - gz) > at[j][2] + 5.0f || j == have - 1;      // (a garden behind it, where there is room)
            if (ok && geo_work_add(&p.w)) { float *f = wy_garden[wy_ngarden++]; f[0] = gx; f[1] = gz; f[2] = yaw; f[3] = 1.0f; wy_field_add(gx, gz, 5.0f, 4.0f, yaw, WF_GARDEN); at[have][0] = gx; at[have][1] = gz; at[have++][2] = 5.0f; } }
        if (have > 22) break;
    }
    WySite c = { { 0 }, 1e9f }; float score = 1e9f; for (int k = 0; k < 64; k++) { const float a = 6.2831853f * (float)(k % 32) / 32.0f, r = k < 32 ? 42.0f : 62.0f, x = X + r * cosf(a), z = Z + r * sinf(a); WySite s = wy_site(x, z, 0.0f, 9.0f, 4.6f, 7.0f, 0.0f); bool free_ = fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) > 7.5f && geo_river_dist(x, z, NULL) > 9.0f; for (int j = 0; j < have && free_; j++) free_ = hypotf(at[j][0] - x, at[j][1] - z) > at[j][2] + 12.0f; const float v = s.work - 0.25f * s.w.y; if (free_ && v < score) { score = v; c = s; } }
    if (score < 1e8f) { wy_house(&c, WT_CHAPEL, 0.0f, 1400.0f); if (wy_nthing) wy_thing[wy_nthing - 1].x += 1.4f; }
}
static void wy_line(float x0, float z0, float x1, float z1, int kind, uint32_t seed) {      // 0: a dry stone wall, 1: a hedge, 2: rails
    const float dx = x1 - x0, dz = z1 - z0, l = sqrtf(dx * dx + dz * dz), step = kind == 1 ? 1.35f : kind ? 3.1f : 2.1f; const int n = (int)(l / step + 0.5f); const float yaw = atan2f(dz, dx);
    for (int i = 0; i < n; i++) {
        const float t = ((float)i + 0.5f) / (float)n, x = x0 + dx * t, z = z0 + dz * t, q = vg_h01(vg_hash(seed * 977u + (uint32_t)i)); if (fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) < 3.2f || geo_river_dist(x, z, NULL) < 1.5f || geo_terrain_height(x, z) < 0.4f || wy_steep(x, z) > 0.8f) continue;
        if (kind == 1) wy_put(q < 0.45f ? WT_HEDGE_A : q < 0.80f ? WT_HEDGE_B : WT_HEDGE_C, x + 0.5f * (vg_h01(vg_hash(seed + (uint32_t)i * 31u)) - 0.5f), z + 0.5f * (vg_h01(vg_hash(seed + (uint32_t)i * 57u)) - 0.5f), 6.28f * q, 0.0f, 0.50f + 0.28f * vg_h01(vg_hash(seed + (uint32_t)i)), 700.0f);
        else wy_put(kind ? (q < 0.12f ? WT_FENCE_B : WT_FENCE_A) : i % 3 == 1 ? WT_WALL_B : WT_WALL_A, x, z, yaw + (!kind && i % 2 ? 3.14159265f : 0.0f), l / (float)n, 1.0f, kind ? 330.0f : 520.0f);
    }
}
// the fields round the hamlet: parcels on one grid, turned as the road runs there; each takes the slope the land has, a little evened out
enum { WY_PG = 11 }; static uint8_t wy_parcel[WY_PG][WY_PG];
static float wy_pc[4];                                  // the grid: x, z, cos, sin
#define WY_PX 46.0f
#define WY_PZ 34.0f
static void wy_parcels(void) {
    memset(wy_parcel, 0, sizeof wy_parcel); const int want = (int)wo.fields[3]; if (want < 1) return; const float yaw = wy_hamlet[3] > 0.5f ? wy_hamlet[2] : 0.0f, c = cosf(yaw), s = sinf(yaw); wy_pc[0] = wo.fields[0]; wy_pc[1] = wo.fields[1]; wy_pc[2] = c; wy_pc[3] = s;
    for (int m = 0; m < want; m++) {
        WySite b = { { 0 }, 1e9f }; int at = -1; float least = 1e9f;
        for (int e = 0; e < WY_PG * WY_PG; e++) {
            const int i = e % WY_PG, k = e / WY_PG; if (wy_parcel[k][i]) continue; const float u = (float)(i - WY_PG / 2) * WY_PX, v = (float)(k - WY_PG / 2) * WY_PZ, x = wy_pc[0] + u * c - v * s, z = wy_pc[1] + u * s + v * c, d = hypotf(u, v); if (d > wo.fields[2]) continue;
            bool free_ = true; for (int q = 0; q < 35 && free_; q++) { const float a = (0.5f * WY_PX - 1.0f) * (float)(q % 7 - 3) / 3.0f, f = (0.5f * WY_PZ - 1.0f) * (float)(q / 7 - 2) / 2.0f, X = x + a * c - f * s, Z = z + a * s + f * c; free_ = geo_way_dist(X, Z, GEO_ROAD, NULL) > 1e8f ? true : fabsf(geo_way_dist(X, Z, GEO_ROAD, NULL)) > 3.4f; free_ = free_ && geo_river_dist(X, Z, NULL) > 4.5f && geo_work_dist(X, Z) > -0.5f && geo_terrain_height(X, Z) > 0.8f; }
            if (!free_) continue; const WySite p = wy_site(x, z, yaw, 0.5f * WY_PX - 1.5f, 0.5f * WY_PZ - 1.5f, 6.0f, 0.16f); if (p.work > 2.6f) continue;
            const float score = p.work + 0.008f * d; if (score < least) { least = score; b = p; at = e; }
        }
        if (at < 0) break; const int i = at % WY_PG, k = at / WY_PG; static const uint8_t K[5] = { WF_GRAIN, WF_HAY, WF_PLOUGHED, WF_GREEN, WF_GRAIN }; const int kind = K[(i * 2 + k * 3 + 20) % 5]; if (!geo_work_add(&b.w)) break; wy_parcel[k][i] = (uint8_t)(1 + kind); wy_field_add(b.w.x, b.w.z, b.w.hx, b.w.hz, yaw, kind);
    }
}
static void wy_hedges(void) {                           // along the edges of the parcels: once each, with a gap to get in
    const float c = wy_pc[2], s = wy_pc[3];
    for (int k = 0; k <= WY_PG; k++) for (int i = 0; i <= WY_PG; i++) for (int d = 0; d < 2; d++) {
        #define PARCEL(K, I) ((K) >= 0 && (I) >= 0 && (K) < WY_PG && (I) < WY_PG ? wy_parcel[K][I] : 0)
        const int a = PARCEL(k, i), b = d ? PARCEL(k, i - 1) : PARCEL(k - 1, i); if (!a && !b) continue; const uint32_t q = vg_hash(3300u + (uint32_t)(k * 64 + i * 2 + d)); const float r = vg_h01(q); if (a && b && r < 0.30f) continue;      // (some have no border but a change of colour)
        const float u0 = ((float)(i - WY_PG / 2) - 0.5f) * WY_PX, v0 = ((float)(k - WY_PG / 2) - 0.5f) * WY_PZ, u1 = u0 + (d ? 0.0f : WY_PX), v1 = v0 + (d ? WY_PZ : 0.0f), g = 0.35f + 0.3f * vg_h01(q + 1u), gap = d ? 2.0f / WY_PZ : 2.0f / WY_PX; const int kind = r < 0.68f ? 1 : 0;
        const float U0 = u0 + (u1 - u0) * (g - gap), V0 = v0 + (v1 - v0) * (g - gap), U1 = u0 + (u1 - u0) * (g + gap), V1 = v0 + (v1 - v0) * (g + gap);
        wy_line(wy_pc[0] + u0 * c - v0 * s, wy_pc[1] + u0 * s + v0 * c, wy_pc[0] + U0 * c - V0 * s, wy_pc[1] + U0 * s + V0 * c, kind, q); wy_line(wy_pc[0] + U1 * c - V1 * s, wy_pc[1] + U1 * s + V1 * c, wy_pc[0] + u1 * c - v1 * s, wy_pc[1] + u1 * s + v1 * c, kind, q + 7u);
        #undef PARCEL
    }
    for (int i = 0; i < wy_nfield; i++) if (wy_field[i][6] == (float)WF_HAY && i) for (int k = 0; k < 6; k++) { const float *f = wy_field[i], u = f[2] * 0.72f * (float)(k % 3 - 1), v = f[3] * (k / 3 ? 0.42f : -0.42f), j = vg_h01(vg_hash((uint32_t)(i * 9 + k))); if (j < 0.25f) continue; wy_put(WT_HAY, f[0] + (u + 3.0f * j) * f[4] - v * f[5], f[1] + (u + 3.0f * j) * f[5] + v * f[4], 6.28f * j, 0.0f, 0.8f + 0.3f * j, 420.0f); }
    for (int i = 0; i < wy_ngarden; i++) {              // a garden: rails on three sides, an apple tree or two
        const float *f = wy_garden[i], C = cosf(f[2]), S = sinf(f[2]), a = 5.2f, b = 4.3f; const uint32_t q = vg_hash(4400u + (uint32_t)i); 
        #define GX(U, V) f[0] + (U) * C - (V) * S, f[1] + (U) * S + (V) * C
        const int kind = vg_h01(q) < 0.4f ? 1 : 2; wy_line(GX(-a, b), GX(-a, -b), kind, q); wy_line(GX(-a, -b), GX(a, -b), kind, q + 1u); wy_line(GX(a, -b), GX(a, b), kind, q + 2u);
        for (int e = 0; e < 2; e++) if (vg_h01(q + 5u + (uint32_t)e) < 0.7f) { const float u = e ? 3.0f : -2.6f, v = e ? -1.8f : 1.0f; wy_put(WT_APPLE, f[0] + u * C - v * S, f[1] + u * S + v * C, 6.28f * vg_h01(q + 9u), 0.0f, 0.42f + 0.14f * vg_h01(q + 11u + (uint32_t)e), 900.0f); }
        #undef GX
    }
}
static void wy_farmyard(void) {                         // the barn, a paddock with a dry stone wall round it, a fence along the road
    const float X = wy_farm[0], Z = wy_farm[1], yaw = wy_farm[2], c = cosf(yaw), s = sinf(yaw);
    wy_put(WT_BARN, X, Z, yaw, 0.0f, 1.0f, 1400.0f);
    { float lo = 1e9f; for (int i = 0; i < 9; i++) { const float a = 5.0f * (float)(i % 3 - 1), b = 3.5f * (float)(i / 3 - 1); lo = fminf(lo, wy_mesh(X + a * c - b * s, Z + a * s + b * c)); } wy_thing[wy_nthing - 1].y = lo + 0.10f; }
    const float px = wy_paddock[0], pz = wy_paddock[1]; int gate = 0; float near_ = 1e9f;
    for (int i = 0; i < wy_nwall; i++) { const float *a = wy_wall[i], *b = wy_wall[(i + 1) % wy_nwall], mx = 0.5f * (a[0] + b[0]) - X, mz = 0.5f * (a[2] + b[2]) - Z, d = mx * mx + mz * mz; if (d < near_) { near_ = d; gate = i; } }      // (the gate is where one comes from the barn)
    for (int i = 0; i < wy_nwall; i++) {
        const float *a = wy_wall[i], *b = wy_wall[(i + 1) % wy_nwall], dx = b[0] - a[0], dz = b[2] - a[2], l = sqrtf(dx * dx + dz * dz), mx = 0.5f * (a[0] + b[0]), mz = 0.5f * (a[2] + b[2]);
        if (fabsf(geo_way_dist(mx, mz, GEO_ROAD, NULL)) > 2.6f && geo_river_dist(mx, mz, NULL) > 1.0f) wy_put(i == gate ? WT_GATE : i % 3 == 1 ? WT_WALL_B : WT_WALL_A, mx, mz, atan2f(dz, dx) + (i % 2 && i != gate ? 3.14159265f : 0.0f), l, 1.0f, 520.0f);
    }
    for (int i = 0; i < 7; i++) { const float a = 2.4f * (float)i + 0.7f, r = 5.0f + 2.5f * (float)i; const float x = px + r * cosf(a), z = pz + r * sinf(a); if (wy_steep(x, z) > 0.30f || r > 0.75f * wy_paddock[2]) continue; wy_put(WT_HAY, x, z, a, 0.0f, 0.85f + 0.3f * vg_h01(vg_hash((uint32_t)i)), 420.0f); }
    const GeoWayPt *w = geo_way_points(GEO_ROAD); const int n = geo_way_count(GEO_ROAD); float lx = 1e9f, lz = 0.0f;
    for (int i = 0; i < n; i++) {                       // rails along the road, on one side, where the farm's land is; some have fallen
        const float x = w[i].x + 3.3f * w[i].dz, z = w[i].z - 3.3f * w[i].dx, d = (x - X) * (x - X) + (z - Z) * (z - Z);
        if (w[i].start || lx > 1e8f || d > 330.0f * 330.0f || d < 19.0f * 19.0f || geo_river_dist(x, z, NULL) < 1.5f || geo_work_dist(x, z) < 1.0f || (wy_hamlet[3] > 0.5f && hypotf(x - wy_hamlet[0], z - wy_hamlet[1]) < 75.0f) || fl_wood(x, z) > 0.56f) { lx = x; lz = z; if (d > 330.0f * 330.0f) lx = 1e9f; continue; }
        const float dx = x - lx, dz = z - lz, l = sqrtf(dx * dx + dz * dz); if (l < 2.95f) continue;
        const float r = vg_h01(vg_hash((uint32_t)i + 900u)), mx = 0.5f * (x + lx), mz = 0.5f * (z + lz);
        if (l < 4.2f && r > 0.05f && ((mx - px) * (mx - px) + (mz - pz) * (mz - pz) > 40.0f * 40.0f)) { if (wy_steep(mx, mz) < 0.75f) wy_put(r < 0.20f ? WT_FENCE_B : WT_FENCE_A, mx, mz, atan2f(dz, dx), l, 1.0f, 330.0f); }
        lx = x; lz = z;
    }
}
// ---- time: what people left long ago, and what has grown there since (world.c: castle, croft, stones)
static WySite wy_oldw[4];
static float wy_above(float x, float z, float r) { float m = 0.0f; for (int i = 0; i < 12; i++) { const float a = 6.2831853f * (float)i / 12.0f; m += geo_terrain_height(x + r * cosf(a), z + r * sinf(a)) / 12.0f; } return geo_terrain_height(x, z) - m; }      // how far a place stands over the land around it
static void wy_old_sites(void) {                        // where: before the land is finished, because the yards are levelled ground
    const float *P[4] = { wo.castle, wo.croft, wo.stones, wo.abbey };
    for (int k = 0; k < 4; k++) {
        wy_old[k][3] = 0.0f; const float R = P[k][2]; if (R <= 0.0f) continue; const int n = (int)(R / 8.0f); float best = 1e9f;
        for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
            const float x = P[k][0] + 8.0f * (float)a, z = P[k][1] + 8.0f * (float)b, h = geo_terrain_height(x, z), wood = fl_wood(x, z); if (a * a + b * b > n * n || h < 2.5f || h > 52.0f) continue;
            const float r = k == 0 ? 20.0f : k == 3 ? 17.0f : 13.0f; if (geo_work_dist(x, z) < r + 4.0f || geo_river_dist(x, z, NULL) < r + 2.0f || fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) < r + 3.0f) continue;
            const float yaw = 6.2831853f * vg_h01(vg_hash(8100u + (uint32_t)k)); const WySite s = k == 0 ? wy_site(x, z, yaw, 13.0f, 13.0f, 10.0f, 0.10f) : k == 3 ? wy_site(x, z, yaw, 13.0f, 8.0f, 9.0f, 0.03f) : k == 1 ? wy_site(x, z, yaw, 5.6f, 3.8f, 6.0f, 0.0f) : wy_site(x, z, yaw, 9.0f, 9.0f, 8.0f, 0.14f);
            const float v = k == 3 ? 1.6f * s.work + 14.0f * fabsf(wood - 0.47f) - 0.3f * fminf(wy_above(x, z, 60.0f), 8.0f) : k == 0 ? 1.1f * s.work - 0.55f * fminf(wy_above(x, z, 60.0f), 14.0f) + 8.0f * fabsf(wood - 0.50f) : k == 1 ? s.work + 22.0f * fabsf(wood - 0.53f) : 2.0f * s.work - 0.4f * fminf(wy_above(x, z, 45.0f), 5.0f) + 20.0f * fmaxf(wood - 0.46f, 0.0f);
            if (v < best) { best = v; wy_oldw[k] = s; }
        }
        if (best > 1e8f || (k != 2 && !geo_work_add(&wy_oldw[k].w))) { SDL_Log("gpu2: no place for %s", k == 0 ? "the castle" : k == 1 ? "the croft" : k == 3 ? "the church" : "the stones"); continue; }
        wy_old[k][0] = wy_oldw[k].w.x; wy_old[k][1] = wy_oldw[k].w.z; wy_old[k][2] = k == 0 ? 36.0f : 24.0f; wy_old[k][3] = 1.0f;
        SDL_Log("gpu2: %s at %.0f %.0f (%.1f m of digging, %.0f m over the land)", k == 0 ? "a ruined castle" : k == 1 ? "an old croft" : k == 3 ? "a ruined church" : "standing stones", (double)wy_old[k][0], (double)wy_old[k][1], (double)wy_oldw[k].work, (double)wy_above(wy_old[k][0], wy_old[k][1], 50.0f));
    }
}
static void wy_stand(int name, float x, float z, float yaw, float r, float scale, float far_) {      // upright, its foot on the lowest ground under it
    float lo = 1e9f; for (int i = 0; i < 5; i++) lo = fminf(lo, wy_mesh(x + (i == 1 ? r : i == 2 ? -r : 0.0f) * cosf(yaw) - (i == 3 ? 0.4f : i == 4 ? -0.4f : 0.0f) * sinf(yaw), z + (i == 1 ? r : i == 2 ? -r : 0.0f) * sinf(yaw) + (i == 3 ? 0.4f : i == 4 ? -0.4f : 0.0f) * cosf(yaw)));
    if (wy_nthing < WY_THINGS) wy_thing[wy_nthing++] = (WyThing){ x, z, lo + 0.04f, yaw, 0.0f, scale, far_, name };
}
static void wy_grown(float X, float Z, float r0, float r1, int n, uint32_t seed) {      // what has come back by itself: brambles and ferns against the walls, thorn and birch where there is room
    const int first = wy_nthing;
    for (int i = 0, t = 0; i < n && t < n * 8; t++) {
        const uint32_t q = vg_hash(seed * 131u + (uint32_t)t); const float a = 6.2831853f * vg_h01(q), r = r0 + (r1 - r0) * sqrtf(vg_h01(q + 1u)), x = X + r * cosf(a), z = Z + r * sinf(a), u = vg_h01(q + 2u); float d = 1e9f, e = 1e9f;
        for (int k = 0; k < wy_nthing; k++) if (fabsf(wy_thing[k].x - x) < 14.0f && fabsf(wy_thing[k].z - z) < 14.0f) { if (k < first) d = fminf(d, wy_from(&wy_thing[k], x, z)); else e = fminf(e, hypotf(wy_thing[k].x - x, wy_thing[k].z - z)); }
        const int name = d < 1.3f ? (u < 0.5f ? WT_HEDGE_C : WT_FERN) : d < 3.0f ? (u < 0.45f ? WT_FERN : u < 0.75f ? WT_HEDGE_C : WT_HEDGE_B) : u < 0.42f ? WT_BIRCH : u < 0.70f ? WT_HEDGE_B : WT_HEDGE_A;
        if (d < 0.35f || e < (name == WT_BIRCH ? 4.0f : 1.6f) || wy_steep(x, z) > 0.8f) continue;
        const float s = vg_h01(q + 3u); wy_put(name, x, z, 6.28f * vg_h01(q + 4u), 0.0f, name == WT_BIRCH ? 0.55f + 0.45f * s : name == WT_FERN ? 1.5f + 0.8f * s : name == WT_HEDGE_C ? 0.7f + 0.5f * s : 0.55f + 0.4f * s, name == WT_FERN ? 160.0f : 900.0f); wy_thing[wy_nthing - 1].y -= 0.05f; i++;
    }
}
#define WY_WATER -2.0f                  // where the lakes stand (R_WATER0 in gpu.c)
static void wy_jetty(void) {                            // by the lake: where the shore is gentle, the water soon deep enough for a boat, and open
    wy_pier[3] = 0.0f; const float R = wo.jetty[2]; if (R <= 0.0f) return; const int n = (int)(R / 3.0f); float best = 1e9f;
    for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
        const float x = wo.jetty[0] + 3.0f * (float)a, z = wo.jetty[1] + 3.0f * (float)b, h = geo_terrain_height(x, z) - WY_WATER; if (a * a + b * b > n * n || h < 0.25f || h > 0.75f || geo_river_dist(x, z, NULL) < 9.0f) continue;
        for (int i = 0; i < 16; i++) {
            const float an = 0.3927f * (float)i, c = cosf(an), s = sinf(an), h4 = geo_terrain_height(x + 5.0f * c, z + 5.0f * s) - WY_WATER, h9 = geo_terrain_height(x + 10.0f * c, z + 10.0f * s) - WY_WATER, h15 = geo_terrain_height(x + 16.0f * c, z + 16.0f * s) - WY_WATER, h30 = geo_terrain_height(x + 34.0f * c, z + 34.0f * s) - WY_WATER, in = geo_terrain_height(x - 8.0f * c, z - 8.0f * s) - WY_WATER;
            if (h9 > -0.4f || h15 > -0.8f || h15 < -3.2f || h30 > -1.0f || in > 3.0f || in < 0.4f) continue;
            const float v = 0.03f * hypotf(x - wo.jetty[0], z - wo.jetty[1]) + fabsf(h15 + 1.6f) + fmaxf(h4, 0.0f) * 2.0f + 0.5f * in + 0.2f * vg_h01(vg_hash((uint32_t)(i * 977 + a * 31 + b * 1009)));
            if (v < best) { best = v; wy_pier[0] = x; wy_pier[1] = z; wy_pier[2] = an; }
        }
    }
    if (best > 1e8f) { SDL_Log("gpu2: no shore for the jetty"); return; }
    wy_pier[3] = 1.0f; const float X = wy_pier[0], Z = wy_pier[1], c = cosf(wy_pier[2]), s = sinf(wy_pier[2]); const int many = (int)wo.jetty[3];
    if (wy_nthing < WY_THINGS) wy_thing[wy_nthing++] = (WyThing){ X - 0.6f * c, Z - 0.6f * s, WY_WATER, wy_pier[2], 0.0f, 1.0f, 1200.0f, WT_JETTY };
    for (int i = 0; i < many && wy_nthing + 2 < WY_THINGS; i++) {
        const uint32_t q = vg_hash(8900u + (uint32_t)i); const bool up = i % 3 == 2; const float side = i & 1 ? 1.0f : -1.0f;
        if (!up) { const float l = 12.6f - 2.6f * (float)(i % 3) - 5.0f * (float)(i / 3), w = side * (1.75f + 0.25f * vg_h01(q)), x = X + l * c - w * s, z = Z + l * s + w * c; if (geo_terrain_height(x, z) > WY_WATER - 0.35f) continue; wy_thing[wy_nthing++] = (WyThing){ x, z, WY_WATER + 0.03f, wy_pier[2] + 0.12f * (vg_h01(q + 1u) - 0.5f) + (vg_h01(q + 2u) < 0.5f ? 3.14159f : 0.0f), 0.0f, 0.94f + 0.1f * vg_h01(q + 3u), 800.0f, WT_BOAT }; }
        else {                                          // drawn up on the shore
            const float w = side * (5.5f + 1.5f * (float)(i / 3)), l = -1.6f, x = X + l * c - w * s, z = Z + l * s + w * c, yaw = wy_pier[2] + 3.14159f + 0.5f * (vg_h01(q) - 0.5f), e = 1.6f, y0 = wy_mesh(x - e * cosf(yaw), z - e * sinf(yaw)), y1 = wy_mesh(x + e * cosf(yaw), z + e * sinf(yaw)); if (fminf(y0, y1) < WY_WATER - 0.1f) continue;
            wy_thing[wy_nthing++] = (WyThing){ x, z, 0.5f * (y0 + y1) + 0.14f, yaw, (y1 - y0) / (2.0f * e), 1.0f, 800.0f, WT_BOAT };
        }
    }
    { const float l = -7.0f, w = -6.0f, x = X + l * c - w * s, z = Z + l * s + w * c; if (wy_steep(x, z) < 0.35f && geo_way_dist(x, z, GEO_ROAD, NULL) > 3.0f && geo_work_dist(x, z) > 2.0f && wy_nthing < WY_THINGS) wy_thing[wy_nthing++] = (WyThing){ x, z, wy_mesh(x, z), wy_pier[2] + 1.35f, 0.0f, 1.0f, 300.0f, WT_NETS }; }
    SDL_Log("gpu2: a jetty at %.0f %.0f", (double)X, (double)Z);
}
// stones that have come down round a building: n heaps between r0 and r1 from its middle, not in its doors, on the road or in the water
static void wy_debris(float X, float Z, float r0, float r1, int n, uint32_t seed) {
    for (int i = 0, t = 0; i < n && t < n * 10; t++) {
        const uint32_t q = vg_hash(seed * 137u + (uint32_t)t); const float a = 6.2831853f * vg_h01(q), r = r0 + (r1 - r0) * vg_h01(q + 1u), x = X + r * cosf(a), z = Z + r * sinf(a), u = vg_h01(q + 2u); float d = 1e9f;
        if (wy_steep(x, z) > 0.55f || geo_terrain_height(x, z) < 0.4f || geo_river_dist(x, z, NULL) < 3.0f || fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) < 3.6f) continue;
        for (int k = 0; k < wy_nthing; k++) if (fabsf(wy_thing[k].x - x) < 14.0f && fabsf(wy_thing[k].z - z) < 14.0f) d = fminf(d, wy_from(&wy_thing[k], x, z)); if (d < 1.1f) continue;
        const float s = 0.55f + 0.5f * vg_h01(q + 3u); wy_stand(u < 0.52f ? WT_BLOCKS_A : u < 0.72f ? WT_BLOCKS_B : WT_RUBBLE, x, z, 6.28f * vg_h01(q + 4u), 1.2f, s, 420.0f); if (wy_nthing) wy_thing[wy_nthing - 1].y -= 0.10f; i++;
    }
}
// the small ruins (world.c: ruins): what is left of a tower, a corner of a house, a row of pillars, one wall of a chapel, a cottage; each where the land is level enough, away from the others and from what is in use
static void wy_small_ruins(void) {
    const float *R = wo.ruins; int want = (int)R[3], have = 0; if (want > WY_OLD - 4) want = WY_OLD - 4;
    for (int t = 0; t < 16000 && have < want; t++) {
        const uint32_t q = vg_hash(8900u + (uint32_t)t * 7u); const float a = 6.2831853f * vg_h01(q), r = R[2] * sqrtf(vg_h01(q + 1u)), x = R[0] + r * cosf(a), z = R[1] + r * sinf(a), h = geo_terrain_height(x, z); if (h < 2.5f || h > 48.0f) continue;
        float lo = h, hi = h; for (int i = 0; i < 12; i++) { const float e = geo_terrain_height(x + 7.0f * cosf(0.5236f * (float)i), z + 7.0f * sinf(0.5236f * (float)i)); lo = fminf(lo, e); hi = fmaxf(hi, e); } if (hi - lo > (t < 5000 ? 1.8f : t < 10000 ? 2.6f : 3.4f)) continue;
        if (geo_work_dist(x, z) < 16.0f || geo_river_dist(x, z, NULL) < 12.0f || fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) < 9.0f || geo_burnt(x, z) > 0.05f || geo_coast(x, z) < 0.9f || fl_wood(x, z) > 0.62f) continue; { GeoCavePt cp; if (geo_cave_dist(x, z, &cp) < 12.0f) continue; }
        bool free_ = true; for (int k = 0; k < WY_OLD && free_; k++) if (wy_old[k][3] > 0.5f) free_ = hypotf(wy_old[k][0] - x, wy_old[k][1] - z) > (k < 4 ? 60.0f : (t < 6000 ? 0.45f : 0.22f) * R[2] / sqrtf((float)want + 1.0f) + 26.0f); for (int i = 0; i < wy_nfield && free_; i++) free_ = hypotf(wy_field[i][0] - x, wy_field[i][1] - z) > fmaxf(wy_field[i][2], wy_field[i][3]) + 12.0f; if (!free_) continue;
        const float yaw = 6.2831853f * vg_h01(q + 2u), c = cosf(yaw), s = sinf(yaw); const int kind = have % 5; float *o = wy_old[4 + have]; o[0] = x; o[1] = z; o[2] = 15.0f; o[3] = 1.0f; have++;
        #define OX(U, V) x + (U) * c - (V) * s, z + (U) * s + (V) * c
        if (kind == 0) { wy_stand(WT_STUMP, x, z, yaw, 3.0f, 1.0f, 1500.0f); wy_stand(WT_STUB, OX(-0.6f, 6.6f), yaw + 1.65f, 2.6f, 1.0f, 900.0f); }
        else if (kind == 1) { wy_stand(WT_ABBEY_C, x, z, yaw, 5.0f, 0.9f, 1600.0f); wy_stand(WT_STUB, OX(5.6f, -3.6f), yaw - 1.5707963f, 2.6f, 1.0f, 900.0f); }
        else if (kind == 2) { for (int i = 0; i < 6; i++) for (int e = -1; e <= 1; e += 2) { const float p = vg_h01(q + 20u + (uint32_t)(i * 2 + (e > 0))); if (p < 0.22f) continue; wy_stand(p > 0.70f ? WT_PILLAR_B : p > 0.36f ? WT_PILLAR_A : WT_BLOCKS_B, OX(3.1f * ((float)i - 2.5f), 2.9f * (float)e), 6.0f * p, 0.6f, p > 0.36f ? 0.92f + 0.14f * p : 0.6f, 900.0f); } }
        else if (kind == 3) { wy_stand(WT_STUB, x, z, yaw, 2.6f, 1.0f, 900.0f); wy_stand(WT_STUB, OX(3.2f, -3.0f), yaw - 1.5707963f, 2.6f, 1.05f, 900.0f); wy_stand(WT_CURTAIN_B, OX(-6.6f, -0.1f), yaw, 3.4f, 0.8f, 1200.0f); }
        else wy_stand(WT_CROFT, x, z, yaw, 4.2f, 0.95f, 900.0f);
        #undef OX
        wy_debris(x, z, 2.0f, 11.0f, 6, 9100u + (uint32_t)have); wy_grown(x, z, 1.5f, 12.0f, 14, 9200u + (uint32_t)have);
    }
    if (R[3] > 0.5f) SDL_Log("gpu2: %d small ruins", have);
}
static void wy_old_things(void) {
    if (wy_old[3][3] > 0.5f) {                          // the church: its front, its east end, what stands of its sides, the pillars of its nave, and the graves beside it
        const GeoWork *w = &wy_oldw[3].w; const float c = cosf(w->yaw), s = sinf(w->yaw), HP = 1.5707963f;
        #define OX(U, V) w->x + (U) * c - (V) * s, w->z + (U) * s + (V) * c
        wy_stand(WT_ABBEY_A, OX(-11.6f, 0.0f), w->yaw + HP, 5.0f, 1.0f, 2200.0f); wy_stand(WT_ABBEY_B, OX(11.6f, 0.0f), w->yaw - HP, 5.0f, 1.0f, 2200.0f);
        wy_stand(WT_ABBEY_C, OX(5.7f, 5.0f), w->yaw, 5.2f, 1.0f, 1800.0f); wy_stand(WT_ABBEY_C, OX(-5.6f, -5.0f), w->yaw + 3.1415927f, 5.2f, 1.0f, 1800.0f); wy_stand(WT_STUB, OX(-7.6f, 5.0f), w->yaw + 3.1415927f, 2.8f, 1.0f, 900.0f); wy_stand(WT_STUB, OX(7.2f, -5.0f), w->yaw, 2.8f, 1.0f, 900.0f);
        for (int i = 0; i < 5; i++) for (int e = -1; e <= 1; e += 2) { const float p = vg_h01(vg_hash(8950u + (uint32_t)(i * 2 + (e > 0)))); wy_stand(p > 0.55f ? WT_PILLAR_B : p > 0.20f ? WT_PILLAR_A : WT_BLOCKS_B, OX(-7.6f + 3.7f * (float)i, 2.3f * (float)e), 0.0f, 0.6f, p > 0.20f ? 0.85f + 0.2f * p : 0.55f, 900.0f); }
        for (int i = 0; i < 9; i++) { const uint32_t q = vg_hash(8970u + (uint32_t)i); if (vg_h01(q) < 0.2f) continue; wy_stand(WT_MENHIR, OX(-7.0f + 3.0f * (float)(i % 5) + 0.6f * vg_h01(q + 1u), 9.4f + 2.9f * (float)(i / 5) + 0.5f * vg_h01(q + 2u)), w->yaw + HP + 0.3f * (vg_h01(q + 3u) - 0.5f), 0.2f, 0.36f + 0.12f * vg_h01(q + 4u), 260.0f); }
        #undef OX
        wy_debris(w->x, w->z, 1.0f, 19.0f, 16, 9000u); wy_grown(w->x, w->z, 2.0f, 18.0f, 34, 9010u);
    }
    if (wy_old[0][3] > 0.5f) {                          // the castle: a yard of 26 m, the keep in the corner that stands highest, what is left of the wall around it
        const GeoWork *w = &wy_oldw[0].w; const float c = cosf(w->yaw), s = sinf(w->yaw), H = 12.2f; int kc = 0; float top = -1e9f;
        for (int i = 0; i < 4; i++) { const float u = i == 0 || i == 3 ? 20.0f : -20.0f, v = i < 2 ? 20.0f : -20.0f, h = geo_terrain_height(w->x + u * c - v * s, w->z + u * s + v * c); if (h > top) { top = h; kc = i; } }
        #define OX(U, V) w->x + (U) * c - (V) * s, w->z + (U) * s + (V) * c
        { const float u = kc == 0 || kc == 3 ? H - 1.6f : -H + 1.6f, v = kc < 2 ? H - 1.6f : -H + 1.6f; wy_stand(WT_KEEP, OX(u, v), w->yaw + atan2f(-v, -u) + 0.5f, 4.0f, 1.0f, 2200.0f); }
        for (int e = 0; e < 4; e++) for (int i = 0; i < 3; i++) {      // (four sides of three pieces, 7 m each; corners and the middle of one side are open)
            const float a = 1.5707963f * (float)e, t = 7.5f * (float)(i - 1), nx = cosf(a), nz = sinf(a), u = H * nx - t * nz, v = H * nz + t * nx, r = vg_h01(vg_hash(8300u + (uint32_t)(e * 3 + i))); const float ku = kc == 0 || kc == 3 ? H - 1.6f : -H + 1.6f, kv = kc < 2 ? H - 1.6f : -H + 1.6f; if (hypotf(u - ku, v - kv) < 7.8f) continue;
            const float yaw = w->yaw + a - 1.5707963f; if (r < 0.16f) { wy_stand(WT_RUBBLE, OX(u, v), yaw + r * 9.0f, 1.0f, 1.0f, 500.0f); continue; }
            wy_stand(i == 1 && e != (kc + 1) % 4 && r > 0.45f ? WT_CURTAIN_B : WT_CURTAIN_A, OX(u, v), yaw, 3.4f, 1.0f, 1600.0f);
        }
        for (int i = 0; i < 5; i++) { const uint32_t q = vg_hash(8400u + (uint32_t)i); wy_stand(WT_RUBBLE, OX(18.0f * (vg_h01(q) - 0.5f), 18.0f * (vg_h01(q + 1u) - 0.5f)), 6.0f * vg_h01(q + 2u), 1.0f, 0.6f + 0.5f * vg_h01(q + 3u), 400.0f); }
        #undef OX
        wy_debris(w->x, w->z, 4.0f, 26.0f, 20, 8450u); wy_grown(w->x, w->z, 2.0f, 21.0f, 46, 8500u);
    }
    if (wy_old[1][3] > 0.5f) {                          // the croft: its walls, and the ring of its garden wall with more gaps than stones
        const GeoWork *w = &wy_oldw[1].w; wy_stand(WT_CROFT, w->x, w->z, w->yaw, 4.2f, 1.0f, 900.0f);
        for (int i = 0; i < 46; i++) { const float a = 6.2831853f * (float)i / 46.0f, x = w->x + 15.6f * cosf(a), z = w->z + 15.0f * sinf(a), r = vg_h01(vg_hash(8600u + (uint32_t)(i / 3))); if (r < 0.42f || wy_steep(x, z) > 0.8f || geo_river_dist(x, z, NULL) < 1.5f) continue; wy_put(i % 3 == 1 ? WT_WALL_B : WT_WALL_A, x, z, a + 1.5707963f, 2.1f, 1.0f, 520.0f); if (r < 0.62f) wy_thing[wy_nthing - 1].y -= 0.35f; }
        wy_debris(w->x, w->z, 2.0f, 12.0f, 6, 8650u); wy_grown(w->x, w->z, 0.5f, 15.0f, 26, 8700u);
    }
    if (wy_old[2][3] > 0.5f) {                          // the stones: older than all of it; one is missing
        const GeoWork *w = &wy_oldw[2].w; const int n = (int)wo.stones[3] < 5 ? 5 : (int)wo.stones[3] > 24 ? 24 : (int)wo.stones[3]; const float R = 1.15f * (float)n / 1.7f + 1.5f;
        for (int i = 0; i < n; i++) { const uint32_t q = vg_hash(8800u + (uint32_t)i); if (i == n / 3) continue; const float a = 6.2831853f * ((float)i + 0.18f * (vg_h01(q) - 0.5f)) / (float)n; wy_stand(WT_MENHIR, w->x + R * cosf(a), w->z + R * sinf(a), a + 1.5707963f + 0.4f * (vg_h01(q + 1u) - 0.5f), 0.4f, 0.62f + 0.5f * vg_h01(q + 2u), 900.0f); }
    }
}
// ---- castles that are lived in, watchtowers, a lighthouse (world.c: fort, tower, light)
static void wy_fort_sites(const float door[2]) {        // before the roads: one of them goes to the gate. Level ground, a little over the land around it, the gate toward the farm
    wy_nfort = 0; const float H = WY_FORT_H;
    for (int k = 0; k < wo.nfort; k++) {
        const float *P = wo.fort[k], R = P[2]; const int n = (int)(R / 10.0f); float best = 1e9f; WySite o = { { 0 }, 0.0f };
        for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
            const float x = P[0] + 10.0f * (float)a, z = P[1] + 10.0f * (float)b, h = geo_terrain_height(x, z); if (a * a + b * b > n * n || h < 3.0f || h > 58.0f || geo_coast(x, z) < 0.6f || geo_work_dist(x, z) < 42.0f || geo_river_dist(x, z, NULL) < 34.0f) continue;
            bool near_ = false; for (int q = 0; q < wy_nfort; q++) near_ |= hypotf(x - wy_fort[q][0], z - wy_fort[q][1]) < 140.0f;
            if (near_ || (wo.hamlet[2] > 0.0f && hypotf(x - wo.hamlet[0], z - wo.hamlet[1]) < 95.0f) || (fl_oldw[3] > 0.5f && hypotf(x - fl_oldw[0], z - fl_oldw[1]) < fl_oldw[2] + 40.0f)) continue;
            const float up = wy_above(x, z, 60.0f), wood = fl_wood(x, z), w0 = wy_site(x, z, 0.0f, H + 2.5f, H + 2.5f, 13.0f, 0.03f).work, v0 = 1.6f * w0 - 0.35f * fminf(up, 12.0f) + 8.0f * fmaxf(wood - 0.46f, 0.0f) + 0.006f * hypotf(x - P[0], z - P[1]); if (v0 > best + 1.0f) continue;
            for (int q = 0; q < 8; q++) {
                const float yaw = 0.785398f * (float)q + 0.3f, gx = -sinf(yaw), gz = cosf(yaw), l = hypotf(door[0] - x, door[1] - z) + 1.0f, front = fabsf(geo_terrain_height(x + 34.0f * gx, z + 34.0f * gz) - h) + 0.6f * fabsf(geo_terrain_height(x + 46.0f * gx, z + 46.0f * gz) - h); const WySite s = wy_site(x, z, yaw, H + 2.5f, H + 2.5f, 13.0f, 0.03f);
                const float v = v0 + 1.6f * (s.work - w0) + 0.45f * front - 1.2f * (gx * (door[0] - x) + gz * (door[1] - z)) / l; if (v < best) { best = v; o = s; }
            }
        }
        if (best > 1e8f || o.work > 4.5f || !geo_work_add(&o.w)) { SDL_Log("gpu2: no place for a castle near %.0f %.0f", (double)P[0], (double)P[1]); continue; }
        float *f = wy_fort[wy_nfort++]; f[0] = o.w.x; f[1] = o.w.z; f[2] = o.w.yaw; f[3] = 30.0f; wy_field_add(f[0], f[1], H - 1.2f, H - 1.2f, f[2], WF_COURT); { const float g = H + 8.0f; wy_field_add(f[0] - g * sinf(f[2]), f[1] + g * cosf(f[2]), 2.6f, 8.0f, f[2], WF_COURT); } SDL_Log("gpu2: a castle at %.0f %.0f (%.1f m of digging, %.0f m over the land)", (double)f[0], (double)f[1], (double)o.work, (double)wy_above(f[0], f[1], 60.0f));
    }
}
static float wy_burg[24][4]; static int wy_nburg;       // the houses along the road to a gate: x, z, yaw, which one
static void wy_burg_sites(void) {                       // (their yards are levelled, so before the land is finished)
    wy_nburg = 0; const GeoWayPt *w = geo_way_points(GEO_ROAD); const int n = geo_way_count(GEO_ROAD);
    for (int k = 0; k < wy_nfort; k++) { int had = 0; for (int i = 0; i < n && had < 9 && wy_nburg < 24; i += 2) for (int e = -1; e <= 1 && had < 9 && wy_nburg < 24; e += 2) {
        const float d = hypotf(w[i].x - wy_fort[k][0], w[i].z - wy_fort[k][1]); if (d < 34.0f || d > 105.0f) continue; const float x = w[i].x + (float)e * 9.4f * w[i].dz, z = w[i].z - (float)e * 9.4f * w[i].dx, yaw = atan2f(w[i].dz, w[i].dx) + (e < 0 ? 3.14159265f : 0.0f);      // (its front, +z, to the road)
        if (hypotf(x - wy_fort[k][0], z - wy_fort[k][1]) < 33.0f || geo_river_dist(x, z, NULL) < 9.0f || geo_work_dist(x, z) < 5.4f || fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) < 8.6f) continue;
        WySite s = wy_site(x, z, yaw, 4.8f, 3.8f, 5.0f, 0.02f); if (s.work > 1.9f || !geo_work_add(&s.w)) continue; float *b = wy_burg[wy_nburg]; b[0] = x; b[1] = z; b[2] = yaw; b[3] = (float)(vg_hash(9300u + (uint32_t)wy_nburg) % 3u); wy_nburg++; had++;
    } }
}
static void wy_look_out(void) {                         // the watchtowers and the lighthouse: they stand on the land as it is
    wy_ntower = 0; wy_light[3] = 0.0f;
    for (int k = 0; k < wo.ntower; k++) {
        const float *P = wo.tower[k]; const int n = (int)(P[2] / 8.0f); float best = -1e9f, X = 0.0f, Z = 0.0f;
        for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
            const float x = P[0] + 8.0f * (float)a, z = P[1] + 8.0f * (float)b, h = geo_terrain_height(x, z); if (a * a + b * b > n * n || h < 4.0f || h > 90.0f || geo_work_dist(x, z) < 9.0f || geo_river_dist(x, z, NULL) < 9.0f || fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) < 7.0f) continue;
            const float v = wy_above(x, z, 40.0f) + 0.6f * wy_above(x, z, 110.0f) - 14.0f * wy_steep(x, z) - 6.0f * vg_smooth(0.47f, 0.54f, fl_wood(x, z)); if (v > best) { best = v; X = x; Z = z; }
        }
        if (best < -1e8f) continue; float *t = wy_tower[wy_ntower++]; t[0] = X; t[1] = Z; t[2] = (float)(vg_hash(9400u + (uint32_t)k) & 1u);
    }
    if (wo.light[2] > 0.0f) {
        const float *P = wo.light; const int n = (int)(P[2] / 8.0f); float best = -1e9f;
        for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
            const float x = P[0] + 8.0f * (float)a, z = P[1] + 8.0f * (float)b, k = geo_coast(x, z), h = geo_terrain_height(x, z); if (a * a + b * b > n * n || k >= 1.0f || k < 0.3f || h < 2.5f || h > 40.0f || wy_steep(x, z) > 0.5f || geo_work_dist(x, z) < 12.0f) continue;
            float sea = 0.0f; for (int i = 0; i < 16; i++) { const float an = 0.392699f * (float)i; if (geo_terrain_height(x + 60.0f * cosf(an), z + 60.0f * sinf(an)) < -2.5f) sea += 1.0f; }
            const float v = sea + 0.16f * h - 5.0f * wy_steep(x, z); if (sea > 4.0f && v > best) { best = v; wy_light[0] = x; wy_light[1] = z; wy_light[2] = 20.3f; wy_light[3] = 1.0f; }
        }
        if (wy_light[3] < 0.5f) SDL_Log("gpu2: no head of land for the lighthouse"); else SDL_Log("gpu2: a lighthouse at %.0f %.0f", (double)wy_light[0], (double)wy_light[1]);
    }
}
static void wy_fort_things(void) {
    const float H = WY_FORT_H;
    for (int k = 0; k < wy_nfort; k++) {
        const float *f = wy_fort[k], c = cosf(f[2]), s = sinf(f[2]); const uint32_t q = vg_hash(9100u + (uint32_t)k); const bool roofed = vg_h01(q) < 0.6f;
        #define FX(U, V) f[0] + (U) * c - (V) * s, f[1] + (U) * s + (V) * c
        for (int i = 0; i < 4; i++) wy_stand(roofed && (i & 1) == (int)(q & 1u) ? WT_TOWER_B : WT_TOWER_A, FX(i & 1 ? H : -H, i & 2 ? H : -H), f[2] + 1.57f * (float)i, 3.4f, 1.0f, 2600.0f);
        for (int e = 0; e < 4; e++) for (int i = 0; i < 4; i++) {      // (e: which side; its outside is the wall's +z)
            const float a = 1.5707963f * (float)e, t = 8.0f * ((float)i - 1.5f), nx = -sinf(a), nz = cosf(a); if (e == 0 && (i == 1 || i == 2)) continue; const float T = e == 0 ? (i ? 10.85f : -10.85f) : t;
            wy_stand((i + e) & 1 ? WT_RAMPART_B : WT_RAMPART_A, FX(H * nx + T * nz, H * nz - T * nx), f[2] + a, 3.6f, 1.0f, 2200.0f);
        }
        wy_stand(WT_GATEHOUSE, FX(0.0f, H + 0.6f), f[2], 5.0f, 1.0f, 2600.0f);
        const float m = q >> 8 & 1u ? 1.0f : -1.0f; wy_stand(WT_DONJON, FX(m * (H - 9.2f), -H + 9.0f), f[2], 5.5f, 1.0f, 2800.0f);      // the great tower in a far corner, the hall along the other side, houses against the wall by the gate
        wy_stand(WT_HALL, FX(-m * (H - 6.2f), -4.5f), f[2] + (m > 0.0f ? -1.5707963f : 1.5707963f), 7.0f, 0.95f, 2000.0f);
        for (int i = 0; i < 2; i++) wy_stand(i ? WT_TIMBER_B : WT_TIMBER_A, FX(m * (H - 5.4f), 8.6f - 8.8f * (float)i), f[2] + (m > 0.0f ? 1.5707963f : -1.5707963f), 3.0f, 0.92f, 1500.0f);
        for (int e = -1; e <= 1; e += 2) { wy_stand(WT_BRAZIER, FX(2.9f * (float)e, H + 5.6f), 0.0f, 0.2f, 1.0f, 300.0f); wy_stand(WT_BRAZIER, FX(2.7f * (float)e, H - 5.6f), 1.0f, 0.2f, 1.0f, 300.0f); }
        wy_stand(WT_FIRE, FX(m * 1.5f, 7.0f), 0.0f, 0.5f, 1.0f, 300.0f);
        wy_stand(WT_WELL, FX(-m * 2.0f, 1.5f), f[2], 0.8f, 1.0f, 500.0f); wy_stand(WT_HAY, FX(-m * (H - 5.0f), 10.0f), 0.7f, 0.6f, 0.9f, 400.0f);
        #undef FX
    }
    for (int i = 0; i < wy_nburg; i++) { const float *b = wy_burg[i]; wy_stand(WT_TIMBER_A + (int)b[3], b[0], b[1], b[2], 3.4f, 1.0f, 1500.0f); }
    for (int i = 0; i < wy_ntower; i++) { const float *t = wy_tower[i]; wy_stand(t[2] > 0.5f ? WT_WATCH : WT_TOWER_B, t[0], t[1], vg_h01(vg_hash(9500u + (uint32_t)i)) * 6.28f, t[2] > 0.5f ? 1.5f : 3.3f, t[2] > 0.5f ? 1.0f : 0.9f, 2600.0f); }
    if (wy_light[3] > 0.5f) { wy_stand(wo.light[3] > 0.5f ? WT_LIGHT : WT_BEACON, wy_light[0], wy_light[1], 0.0f, 3.4f, 1.0f, 4000.0f); if (wo.light[3] < 0.5f) { wy_light[2] = 14.35f; wy_debris(wy_light[0], wy_light[1], 6.0f, 15.0f, 5, 9400u); for (int i = wy_nthing - 1; i >= 0; i--) if (wy_thing[i].name == WT_BEACON) { wy_light[2] += wy_thing[i].y; break; } } else wy_light[2] += wy_thing[wy_nthing - 1].y; }
}
// where the farm could stand: how good each place is, by rows on a few threads; then the fields of the best 64
typedef struct WyFarm { const Wy *w; float *s; const int *ci; float work[64]; SDL_AtomicInt row, fold; } WyFarm;
static int SDLCALL wy_farm_rows(void *arg) {
    WyFarm *f = (WyFarm *)arg; const Wy *w = f->w; int k;
    while ((k = SDL_AddAtomicInt(&f->row, 1)) < WY) for (int i = 0; i < WY; i++) {
        const int c = k * WY + i; f->s[c] = 1e9f; if (k < 12 || i < 12 || k >= WY - 12 || i >= WY - 12) continue;
        const float h = w->h[c], x = wy_x(c), z = wy_z(c), d = hypotf(x + 140.0f, z + 60.0f); if (h < 2.0f || h > 60.0f || d < 170.0f || d > 1500.0f || (d >= 900.0f && d <= 950.0f)) continue;
        const float up = d < 900.0f ? 2.2f * wy_flat(w, c, 2) + 0.5f * wy_flat(w, c, 6) : wy_flat(w, c, 3); if (up > 40.0f) continue; const float wood = vg_smooth(0.46f, 0.56f, fl_wood(x, z)), r = geo_river_dist(x, z, NULL);
        if (r < 12.0f) continue;
        if (wo.farm[2] > 0.0f && d < 900.0f && hypotf(x - wo.farm[0], z - wo.farm[1]) > wo.farm[2]) continue;
        f->s[c] = d < 900.0f ? up + 1.2f * fmaxf(9.0f - h, 0.0f) + 14.0f * wood + 0.012f * fabsf(d - 300.0f) + (geo_river_dist(x, z - 40.0f, NULL) < 40.0f ? 5.0f : 0.0f) : up + 6.0f * wood;
    }
    return 0;
}
static int SDLCALL wy_farm_folds(void *arg) { WyFarm *f = (WyFarm *)arg; int i; while ((i = SDL_AddAtomicInt(&f->fold, 1)) < 64) if (f->ci[i] >= 0) f->work[i] = wy_fold_site(wy_x(f->ci[i]), wy_z(f->ci[i])).work; return 0; }
static void wy_crew(int (SDLCALL *run)(void *), void *arg) {
    SDL_Thread *th[8] = { NULL }; int n = SDL_GetNumLogicalCPUCores(); n = n < 1 ? 1 : n > 8 ? 8 : n;
    for (int i = 1; i < n; i++) th[i] = SDL_CreateThread(run, "ways", arg);
    run(arg); for (int i = 1; i < n; i++) if (th[i]) SDL_WaitThread(th[i], NULL);
}
// px: the height map (GEO_HM a side) without the road; what the road changes is written back into it
static void wy_make(uint16_t *px) {
    memset(wy_old, 0, sizeof wy_old); geo_way_clear(); geo_work_clear(); wy_nthing = wy_nfield = wy_ngarden = wy_nwall = 0; wy_farm[3] = wy_paddock[2] = wy_hamlet[3] = wy_bridge[3] = wy_pier[3] = wy_light[3] = 0.0f; wy_nfort = wy_ntower = wy_nburg = 0; geo_set_damp(NULL, 0);
    if (geo_terrain_has_heightmap()) return;
    const Uint64 t0 = SDL_GetTicks(); const int F = WY * WY, S = GEO_HM / WY; Wy w = { 0 };
    w.cap = F * 3; w.h = (float *)SDL_malloc((size_t)F * 4); w.g = (float *)SDL_malloc((size_t)F * 4); w.from = (int *)SDL_malloc((size_t)F * 4); w.way = (uint8_t *)SDL_calloc((size_t)F, 1); w.shut = (uint8_t *)SDL_malloc((size_t)F); w.soil = (float *)SDL_malloc((size_t)F * 4); w.soil_of = -1; w.hole = -1; w.q = (WyQ *)SDL_malloc((size_t)w.cap * sizeof(WyQ));
    if (w.h && w.g && w.from && w.way && w.shut && w.soil && w.q) {
        for (int k = 0; k < WY; k++) for (int i = 0; i < WY; i++) { float s = 0.0f; for (int b = 1; b < 3; b++) for (int a = 1; a < 3; a++) s += (float)px[(size_t)(k * S + b) * GEO_HM + (size_t)(i * S + a)]; w.h[k * WY + i] = GEO_HMIN + s * (GEO_HRANGE / (4.0f * 65535.0f)); }
        wy_rain(&w);
        int farm = -1, there = -1, ci[64]; float b0 = 1e9f, b1 = 1e9f, cs[64]; for (int i = 0; i < 64; i++) { cs[i] = 1e9f; ci[i] = -1; }      // the farm: a level meadow not far from the middle of things (the box); and where its road goes: another one, a long way off
        WyFarm fm = { &w, (float *)SDL_malloc((size_t)F * 4), ci, { 0 }, { 0 }, { 0 } };
        if (fm.s) {
            wy_crew(wy_farm_rows, &fm);
            for (int k = 12; k < WY - 12; k++) for (int i = 12; i < WY - 12; i++) {
                const int c = k * WY + i; const float v = fm.s[c]; if (v >= 1e9f) continue;
                if (hypotf(wy_x(c) + 140.0f, wy_z(c) + 60.0f) < 900.0f) { if (v < cs[63]) { int q = 63; while (q && cs[q - 1] > v) { cs[q] = cs[q - 1]; ci[q] = ci[q - 1]; q--; } cs[q] = v; ci[q] = c; } }
                else if (v < b1) { b1 = v; there = c; }
            }
            wy_crew(wy_farm_folds, &fm);
            for (int i = 0; i < 64; i++) if (ci[i] >= 0) { const float u = cs[i] + 14.0f * fm.work[i]; if (u < b0) { b0 = u; farm = ci[i]; } }      // (of the best 64 places for a barn the one with the best field)
            SDL_free(fm.s);
        }
        if (farm >= 0) {
            const float X = wy_x(farm), Z = wy_z(farm);
            { WySite p = wy_site(X, Z, 0.0f, 7.5f, 7.5f, 11.0f, 0.0f); geo_work_add(&p.w); }
            w.hole = farm; const int door = wy_at(X + 18.0f, Z + 18.0f);
            { const float d[2] = { X, Z }; wy_fort_sites(d); }
            for (int q = 0; q < wo.nroad; q++) for (int k = 0; k + 1 < wo.road[q].n; k++) {
                int e[2]; for (int m = 0; m < 2; m++) { const float *p = wo.road[q].p[k + m]; e[m] = p[0] == WO_FARM ? door : p[0] == WO_HAMLET ? wy_at(wo.hamlet[0], wo.hamlet[1]) : p[0] == WO_FAR ? there : wy_at(p[0], p[1]); }
                if (e[0] >= 0 && e[1] >= 0) wy_lay(&w, e[0], e[1], GEO_ROAD);
            }
            if (!wo.nroad && there >= 0) wy_lay(&w, door, there, GEO_ROAD);
            for (int q = 0; q < wy_nfort; q++) wy_lay(&w, door, wy_at(wy_fort[q][0] - 31.0f * sinf(wy_fort[q][2]), wy_fort[q][1] + 31.0f * cosf(wy_fort[q][2])), GEO_ROAD);
            wy_bridges();
            { const GeoWayPt *p = geo_way_points(GEO_ROAD); wy_farm[0] = X; wy_farm[1] = Z; wy_farm[2] = geo_way_count(GEO_ROAD) > 4 ? atan2f(p[4].dz, p[4].dx) : 0.6f; wy_farm[3] = 1.0f; }
            const GeoRiverPt *rv = geo_river_points(); const int rn = geo_river_count();
            if (rn > 200) { wy_lay(&w, wy_at(X + 18.0f, Z + 18.0f), wy_at(rv[rn - 60].x + 9.0f, rv[rn - 60].z), GEO_TRAIL); }
            for (int k = 0, tries = 0; k < 34 && tries < 700; tries++) {      // animals: from the edge of a wood, where they lie by day, to where they drink; and from wood to wood
                const uint32_t q = vg_hash(5000u + (uint32_t)tries); const float x = (vg_h01(q) - 0.5f) * 3000.0f, z = (vg_h01(vg_hash(q + 1u)) - 0.5f) * 3000.0f, e = fl_wood(x, z); const int a = wy_at(x, z);
                if (e < 0.50f || e > 0.57f || w.h[a] < 1.5f || w.h[a] > 60.0f) continue;
                int b = -1; float best = 1e9f;
                for (int j = 0; j < 40; j++) {
                    const uint32_t u = vg_hash(q + 77u + (uint32_t)j); const float an = 6.2831853f * vg_h01(u), l = 110.0f + 330.0f * vg_h01(vg_hash(u + 3u)), X2 = x + l * cosf(an), Z2 = z + l * sinf(an); if (fabsf(X2) > 1900.0f || fabsf(Z2) > 1900.0f) continue; const int c = wy_at(X2, Z2); const float h = w.h[c]; if (h < 0.1f || h > 60.0f) continue;
                    float s = l * 0.002f + (k % 3 == 2 ? fabsf(fl_wood(X2, Z2) - 0.53f) * 12.0f : fminf(fabsf(h - 0.6f), 2.0f + 0.1f * h)); const float r = geo_river_dist(X2, Z2, NULL); if (k % 3 != 2 && r < 9.0f && r > 1.0f) s = 0.0f;
                    if (s < best) { best = s; b = c; }
                }
                if (b >= 0 && best < 1.6f) { wy_lay(&w, a, b, GEO_TRAIL); k++; }
            }
            wy_fold(); wy_village(); wy_parcels(); wy_burg_sites(); wy_old_sites(); wy_look_out();
            {                                           // all that has been cut and filled goes into the height map: the roads, and the ground that was worked
                const GeoWayPt *p = geo_way_points(GEO_ROAD); const int n = geo_way_count(GEO_ROAD); const float t = GEO_WORLD / (float)GEO_HM, half = GEO_WORLD * 0.5f; uint8_t *done = (uint8_t *)SDL_calloc((size_t)GEO_HM * GEO_HM / 8, 1);
                for (int i = 0; done && i < n + geo_work_count(); i++) {
                    float x = 0.0f, z = 0.0f, R = 10.0f; if (i < n) { if (i & 1) continue; x = p[i].x; z = p[i].z; } else { const GeoWork *g = geo_work_get(i - n); x = g->x; z = g->z; R = sqrtf(g->hx * g->hx + g->hz * g->hz) + g->out + 2.0f; }
                    for (int b = (int)((z - R + half) / t); b <= (int)((z + R + half) / t); b++) for (int a = (int)((x - R + half) / t); a <= (int)((x + R + half) / t); a++) {
                        if (a < 0 || b < 0 || a >= GEO_HM || b >= GEO_HM) continue; const size_t c = (size_t)b * GEO_HM + (size_t)a; if (done[c >> 3] >> (c & 7) & 1) continue; done[c >> 3] |= (uint8_t)(1u << (c & 7));
                        const float h = (geo_terrain_height(-half + ((float)a + 0.5f) * t, -half + ((float)b + 0.5f) * t) - GEO_HMIN) / GEO_HRANGE; px[c] = (uint16_t)(fminf(fmaxf(h, 0.0f), 1.0f) * 65535.0f + 0.5f); } }
                SDL_free(done);
            }
            wy_hedges();
            wy_farmyard();
            wy_old_things();
            wy_fort_things(); wy_small_ruins(); for (int i = 0; i < wy_nfort; i++) wy_debris(wy_fort[i][0], wy_fort[i][1], WY_FORT_H + 7.0f, WY_FORT_H + 24.0f, 11, 9300u + (uint32_t)i);      // (a castle that has stood for so long has lost some of its stones too)
            wy_jetty();
        }
    }
    if (SDL_getenv("WY_LOG2")) { for (int i = 0; i < wy_nthing; i++) { const WyThing *t = &wy_thing[i]; const float gx = (wy_mesh(t->x + 2, t->z) - wy_mesh(t->x - 2, t->z)) / 4, gz = (wy_mesh(t->x, t->z + 2) - wy_mesh(t->x, t->z - 2)) / 4; SDL_Log("THING %s %.1f %.1f %.1f yaw %.2f tilt %.2f slope %.2f rock %.2f", WT_NAME[t->name], t->x, t->y, t->z, t->yaw, t->tilt, sqrtf(gx * gx + gz * gz), gd_rock_at(t->x, t->z, gx, gz)); } }
    if (SDL_getenv("WY_LOG")) { FILE *f = fopen("/tmp/ways.txt", "w"); if (f) { for (int k = 0; k < GEO_WAYS; k++) for (int i = 0; i < geo_way_count(k); i++) fprintf(f, "%d %.1f %.1f %.1f\n", k, geo_way_points(k)[i].x, geo_way_points(k)[i].z, geo_way_points(k)[i].y); for (int i = 0; i < wy_nthing; i++) fprintf(f, "%d %.1f %.1f %.1f\n", 10 + wy_thing[i].name, wy_thing[i].x, wy_thing[i].z, wy_thing[i].y); fclose(f); } }
    SDL_free(w.h); SDL_free(w.g); SDL_free(w.from); SDL_free(w.way); SDL_free(w.shut); SDL_free(w.soil); SDL_free(w.q);
    SDL_Log("gpu2: ways: %d m of road, %d m of trails, a farm at %.0f %.0f, %d things, in %llu ms", geo_way_count(GEO_ROAD) * 2, (int)((float)geo_way_count(GEO_TRAIL) * 1.5f), (double)wy_farm[0], (double)wy_farm[1], wy_nthing, (unsigned long long)(SDL_GetTicks() - t0));
}
typedef struct WyBand { const uint16_t *px; uint8_t *p; int z0, z1; } WyBand;
static int SDLCALL wy_land_band(void *arg) {             // some rows of it (four million places: a thread each)
    const WyBand *w = (const WyBand *)arg; const uint16_t *px = w->px; uint8_t *p = w->p; const int n = GEO_HM;
        const float k = GEO_HRANGE / 65535.0f / (2.0f * GEO_WORLD / (float)n);
        for (int z = w->z0; z < w->z1; z++) for (int x = 0; x < n; x++) {
            const int x0 = x ? x - 1 : 0, x1 = x < n - 1 ? x + 1 : x, z0 = z ? z - 1 : 0, z1 = z < n - 1 ? z + 1 : z; const size_t c = (size_t)z * (size_t)n + (size_t)x;
            const float a = -((float)px[(size_t)z * n + x1] - (float)px[(size_t)z * n + x0]) * k, b = -((float)px[(size_t)z1 * n + x] - (float)px[(size_t)z0 * n + x]) * k, l = 1.0f / sqrtf(1.0f + a * a + b * b), wx = ((float)x + 0.5f) * 2.0f - 2048.0f, wz = ((float)z + 0.5f) * 2.0f - 2048.0f;
            p[c * 4] = (uint8_t)(a * l * 127.0f + 128.0f); p[c * 4 + 1] = (uint8_t)(b * l * 127.0f + 128.0f); p[c * 4 + 2] = (uint8_t)(fmaxf(geo_damp(wx, wz), 0.0f) * 255.0f); p[c * 4 + 3] = (uint8_t)(fminf(fmaxf(geo_laid(wx, wz) * 12.0f, -127.0f), 127.0f) + 128.0f);
        }
    return 0;
}
// the map for the ground's paint, GEO_HM a side. land: rg the ground's normal (x, z), b how damp it is, a what water has laid down there (over half) or taken away; with mips, so a far hill keeps the light
// and shade of its gullies. way: how far to the middle of a trail (r) and of the road (g), signed, and to what people have built (b), 1 is 8 m
static uint8_t *wy_paint;                                // both maps, before the GPU has them
static void wy_maps_cpu(const uint16_t *px) {           // (beside the making of the device: src/gpu.c r__land)
    SDL_free(wy_paint); wy_paint = NULL; if (geo_terrain_has_heightmap()) return;
    const int n = GEO_HM; int mips = 1; while ((n >> mips) >= 8) mips++; size_t total = 0; for (int m = 0; m < mips; m++) total += (size_t)(n >> m) * (size_t)(n >> m) * 4;
    uint8_t *p = wy_paint = (uint8_t *)SDL_malloc(total + (size_t)n * (size_t)n * 4);
    if (p) {
        int nt = SDL_GetNumLogicalCPUCores(); nt = nt < 1 ? 1 : nt > 8 ? 8 : nt; WyBand band[8]; SDL_Thread *th[8] = { NULL };
        for (int q = 0; q < nt; q++) { band[q] = (WyBand){ px, p, n * q / nt, n * (q + 1) / nt }; if (q) th[q] = SDL_CreateThread(wy_land_band, "land", &band[q]); }
        wy_land_band(&band[0]); for (int q = 1; q < nt; q++) { if (th[q]) SDL_WaitThread(th[q], NULL); else wy_land_band(&band[q]); }
        size_t at = 0; for (int m = 1, s = n / 2; m < mips; m++, s /= 2) { const uint8_t *q = p + at; at += (size_t)s * 2 * s * 2 * 4; uint8_t *o = p + at; for (int z = 0; z < s; z++) for (int x = 0; x < s; x++) for (int e = 0; e < 4; e++) { const size_t c = ((size_t)z * 2 * (size_t)s * 2 + (size_t)x * 2) * 4 + (size_t)e, w = (size_t)s * 2 * 4; o[((size_t)z * (size_t)s + (size_t)x) * 4 + (size_t)e] = (uint8_t)((q[c] + q[c + 4] + q[c + w] + q[c + w + 4] + 2) / 4); } }
        int8_t *w = (int8_t *)(p + total); memset(w, 127, (size_t)n * (size_t)n * 4);
        for (int kind = 0; kind < GEO_WAYS; kind++) { const GeoWayPt *q = geo_way_points(kind); for (int i = 0; i < geo_way_count(kind); i++) { const int cx = (int)((q[i].x + 2048.0f) * 0.5f), cz = (int)((q[i].z + 2048.0f) * 0.5f); for (int b = -4; b <= 4; b++) for (int a = -4; a <= 4; a++) {
            const int x = cx + a, z = cz + b; if (x < 0 || z < 0 || x >= n || z >= n) continue; int8_t *o = &w[((size_t)z * (size_t)n + (size_t)x) * 4 + (size_t)kind]; if (*o != 127) continue; const float d = geo_way_dist(((float)x + 0.5f) * 2.0f - 2048.0f, ((float)z + 0.5f) * 2.0f - 2048.0f, kind, NULL); *o = (int8_t)lrintf(fminf(fmaxf(d / 8.0f, -1.0f), 126.0f / 127.0f) * 127.0f); } } }
        if (wy_farm[3] > 0.5f) for (int b = -5; b <= 5; b++) for (int a = -5; a <= 5; a++) {      // (the barn's floor and what is trodden before its doors is bare)
            const int x = (int)((wy_farm[0] + 2048.0f) * 0.5f) + a, z = (int)((wy_farm[1] + 2048.0f) * 0.5f) + b; const float X = ((float)x + 0.5f) * 2.0f - 2048.0f - wy_farm[0], Z = ((float)z + 0.5f) * 2.0f - 2048.0f - wy_farm[1], c = cosf(wy_farm[2]), s = sinf(wy_farm[2]), u = fabsf(X * c + Z * s) - 5.0f, v = fabsf(-X * s + Z * c) - 4.4f, d = fmaxf(u, v);
            int8_t *o = &w[((size_t)z * (size_t)n + (size_t)x) * 4 + 1]; if (d < 2.5f && abs(*o) > 12) *o = (int8_t)(127.0f * (0.78f + fmaxf(d, 0.0f) * 0.6f) / 8.0f);
        }
        for (int i = 0; i < wy_nthing; i++) for (int b = -5; b <= 5; b++) for (int a = -5; a <= 5; a++) {
            const int x = (int)((wy_thing[i].x + 2048.0f) * 0.5f) + a, z = (int)((wy_thing[i].z + 2048.0f) * 0.5f) + b; if (x < 0 || z < 0 || x >= n || z >= n) continue;
            int8_t *o = &w[((size_t)z * (size_t)n + (size_t)x) * 4 + 2]; const int d = (int)(fminf(fmaxf(wy_from(&wy_thing[i], ((float)x + 0.5f) * 2.0f - 2048.0f, ((float)z + 0.5f) * 2.0f - 2048.0f) / 8.0f, 0.0f), 1.0f) * 127.0f); if (d < *o) *o = (int8_t)d;
        }
    }
}
static void wy_maps(R *r) {
    if (geo_terrain_has_heightmap()) return;
    const int n = GEO_HM; int mips = 1; while ((n >> mips) >= 8) mips++; size_t total = 0; for (int m = 0; m < mips; m++) total += (size_t)(n >> m) * (size_t)(n >> m) * 4;
    SDL_GPUTextureCreateInfo ti; SDL_zero(ti); ti.type = SDL_GPU_TEXTURETYPE_2D; ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER; ti.width = ti.height = (Uint32)n; ti.layer_count_or_depth = 1; ti.num_levels = (Uint32)mips; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    r->land = SDL_CreateGPUTexture(r->dev, &ti); ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM; ti.num_levels = 1; r->way = SDL_CreateGPUTexture(r->dev, &ti);
    SDL_GPUTransferBufferCreateInfo bi; SDL_zero(bi); bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; bi.size = (Uint32)(total + (size_t)n * (size_t)n * 4);
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(r->dev, &bi); uint8_t *map = tb ? (uint8_t *)SDL_MapGPUTransferBuffer(r->dev, tb, false) : NULL, *p = wy_paint;
    if (map && p && r->land && r->way) {
        memcpy(map, p, total + (size_t)n * (size_t)n * 4);
        SDL_UnmapGPUTransferBuffer(r->dev, tb);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->dev); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd); size_t at = 0;
        for (int m = 0, s = n; m < mips; m++, s /= 2) { SDL_GPUTextureTransferInfo q; SDL_zero(q); q.transfer_buffer = tb; q.offset = (Uint32)at; q.pixels_per_row = q.rows_per_layer = (Uint32)s; SDL_GPUTextureRegion g; SDL_zero(g); g.texture = r->land; g.mip_level = (Uint32)m; g.w = g.h = (Uint32)s; g.d = 1; SDL_UploadToGPUTexture(cp, &q, &g, false); at += (size_t)s * (size_t)s * 4; }
        { SDL_GPUTextureTransferInfo q; SDL_zero(q); q.transfer_buffer = tb; q.offset = (Uint32)total; q.pixels_per_row = q.rows_per_layer = (Uint32)n; SDL_GPUTextureRegion g; SDL_zero(g); g.texture = r->way; g.w = g.h = (Uint32)n; g.d = 1; SDL_UploadToGPUTexture(cp, &q, &g, false); }
        SDL_EndGPUCopyPass(cp); SDL_SubmitGPUCommandBuffer(cmd);
    } else { SDL_Log("gpu2: no map of the land (%s)", SDL_GetError()); }
    SDL_free(p); wy_paint = NULL; if (tb) SDL_ReleaseGPUTransferBuffer(r->dev, tb);
}
