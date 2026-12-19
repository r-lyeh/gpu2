// ground.c: the rocky ground near the camera as a distance field (part of gpu.c). The terrain's mesh is a height map: it cannot have ledges, overhangs or cracks.
// Within ~40 m the rocky places are drawn from a grid of distances instead (shaders/terrain.glsl, SDF_MARCH), and the mesh leaves them out (SDF_HOLE).
//   The grid follows the camera in tiles of 8 m, a tile's place in the texture is its number modulo the grid's side, so walking replaces only what comes into reach.
//   Its columns stand on the ground's own height (a second texture), so 13 m of height are enough on any slope.
//   One thread makes the tiles, the nearest first (~50 ms for one with rock, 1 ms for one without). A tile with no rock stays the mesh's: a meadow pays nothing.
//   What rock there is depends on the place alone: the same rocks after walking away and back.
#define GD_T 25                         // cells a tile
#define GD_N 12                         // tiles a side
#define GD_NU 48                        // ... with no limit on the time a frame takes (r_set_ultra): the same rocks out to 187 m
#define GD_HELP 15                      // threads beside the first that make tiles then
#define GD_Y 40                         // cells in height
#define GD_C 0.32f                      // a cell (m): 8 m / 25. Usually; a grid may have cells of 0.64 or 1.28 m (r_set_rock_cell), and with no limit on the time two such grids lie around the finest one (r->gd_out): its reach is 187 m, theirs 374 and 750
#define GD_LOW (-4.0f)                  // the lowest layer against the ground (all of this grows with the cell)
#define GD_M 9                          // cells around a tile that count for its distances (they are right up to ~3 m, and that is the most they say)
#define GD_W (GD_T + 2 * GD_M)
#define GD_HAND0 0.80f                  // where a grid hands over to the next one, as a share of its reach
#define GD_HAND1 0.91f
typedef struct GdRock { float p[3], r, n[12][3], q[12]; } GdRock;
typedef struct GdCave { float a[5], b[5]; } GdCave;             // a stretch of a gallery (GeoCavePt: x, z, the floor, half the width, the height), from a to b
typedef struct GdHollow { float p[3], gx, gz; } GdHollow;
typedef struct Ground {
    bool cellar;                                                // the caves' own grid: its columns stand on their floors, not on the hill (see gd_cellar)
    bool ok; float c, t, s, inner;                             // a cell and a tile (m), how many times the usual cell it is; what lies nearer than `inner` is another grid's
    float ms, ms_rock, ms_plain; int n_rock, n_plain;         // the time the last tile took; all with rock and all without, and how many of each
    SDL_GPUTexture *tex, *base; SDL_GPUSampler *smp, *smp2; SDL_GPUGraphicsPipeline *pipe, *hole; SDL_GPUTransferBuffer *tb;
    int n;                                                      // tiles a side
    struct GdTile { int x, z; char state; } *tile;             // n * n of them.         // 0: not made, 1: plain ground, 2: with rock
    SDL_Thread *th; SDL_Semaphore *go, *done; SDL_AtomicInt quit; bool busy;
    int jx, jz; bool rocky;                                     // the thread's tile, and what it found
    float *f, *rk, *d, *e, *h, *sh; uint16_t *out, *out_h;      // sh: how much lower than the ground a column stands: where a gallery runs under it
    struct Ground *help[GD_HELP]; int nhelp;                    // more threads, each a Ground with nothing but its own work in it
    int left, made;                                             // tiles still to make, tiles with rock in reach
} Ground;

// = vg_hash, vg_h01, vg_ih, vg_smooth (gpu.c), here once more so that the line above counts for them
static inline uint32_t gd_hash(uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
static inline float gd_h01(uint32_t x) { return (float)(gd_hash(x) & 0xffffffu) / 16777216.0f; }
static inline uint32_t gd_ih(int cx, int cz, uint32_t salt) { return gd_hash((uint32_t)cx * 0x9E3779B1u ^ gd_hash((uint32_t)cz + salt * 0x85ebca6bu)); }
static inline float gd_smooth(float a, float b, float x) { x = (x - a) / (b - a); x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; return x * x * (3.0f - 2.0f * x); }
static float gd_h3(int x, int y, int z, uint32_t s) { return gd_h01(gd_ih(x + 911 * y, z - 577 * y, s)); }
static float gd_noise(float x, float y, float z, uint32_t s) {
    int i = (int)floorf(x), j = (int)floorf(y), k = (int)floorf(z);
    float fx = x - (float)i, fy = y - (float)j, fz = z - (float)k, r[2][2];
    fx = fx * fx * (3.0f - 2.0f * fx); fy = fy * fy * (3.0f - 2.0f * fy); fz = fz * fz * (3.0f - 2.0f * fz);
    for (int b = 0; b < 2; b++) for (int c = 0; c < 2; c++) { float p = gd_h3(i, j + b, k + c, s), q = gd_h3(i + 1, j + b, k + c, s); r[b][c] = p + (q - p) * fx; }
    float a = r[0][0] + (r[1][0] - r[0][0]) * fy, b = r[0][1] + (r[1][1] - r[0][1]) * fy;
    return a + (b - a) * fz;
}
// blocks of rock: the two nearest cell points; returns the block's own number, and how near the crack to the next one is
static float gd_block(float x, float y, float z, uint32_t s, float *crack) {
    int i = (int)floorf(x), j = (int)floorf(y), k = (int)floorf(z);
    float d1 = 9.0f, d2 = 9.0f; uint32_t best = 0;
    for (int c = -1; c <= 1; c++) for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) {
        int X = i + a, Y = j + b, Z = k + c;
        uint32_t h = gd_ih(X + 911 * Y, Z - 577 * Y, s);
        float px = (float)X + (float)(h & 1023u) * (1.0f / 1024.0f) - x, py = (float)Y + (float)(h >> 10 & 1023u) * (1.0f / 1024.0f) - y, pz = (float)Z + (float)(h >> 20 & 1023u) * (1.0f / 1024.0f) - z, d = px * px + py * py + pz * pz;
        if (d < d1) { d2 = d1; d1 = d; best = h; } else if (d < d2) d2 = d;
    }
    *crack = sqrtf(d2) - sqrtf(d1);
    return gd_h01(best ^ 0x2545f491u);
}
static float gd_smin(float a, float b, float k, float *w) { float h = 0.5f + 0.5f * (a - b) / k; h = h < 0.0f ? 0.0f : h > 1.0f ? 1.0f : h; *w = h; return a + (b - a) * h - k * h * (1.0f - h); }
static float gd_boulder(const GdRock *k, float x, float y, float z) {
    x -= k->p[0]; y -= k->p[1]; z -= k->p[2];
    float m = sqrtf(x * x + y * y + z * z) - k->r * 1.06f, s = 0.045f * k->r, w;
    for (int i = 0; i < 12; i++) m = -gd_smin(-m, -(x * k->n[i][0] + y * k->n[i][1] + z * k->n[i][2] - k->r * k->q[i]), s, &w);
    return m + (gd_noise(x * 0.9f / k->r + 7.0f, y * 0.9f / k->r, z * 0.9f / k->r, 5) - 0.5f) * 0.14f * k->r;
}
// the ground as the mesh has it: corners every 2 m, each the mean of the four texels round it, straight in between. (With the terrain's own finer height the field and the mesh met in a crease)
#define GD_V 34
typedef struct GdLand { int i0, k0, n; float v[GD_V][GD_V]; } GdLand;
static float gd_corner(int i, int k) { float x = (float)i * 2.0f, z = (float)k * 2.0f; return 0.25f * (geo_terrain_height(x - 1.0f, z - 1.0f) + geo_terrain_height(x + 1.0f, z - 1.0f) + geo_terrain_height(x - 1.0f, z + 1.0f) + geo_terrain_height(x + 1.0f, z + 1.0f)); }
static void gd_land(GdLand *l, float ox, float oz, float side) { l->i0 = (int)floorf(ox * 0.5f) - 2; l->k0 = (int)floorf(oz * 0.5f) - 2; l->n = (int)(side * 0.5f) + 6; if (l->n > GD_V) l->n = GD_V; for (int k = 0; k < l->n; k++) for (int i = 0; i < l->n; i++) l->v[k][i] = gd_corner(l->i0 + i, l->k0 + k); }
static float gd_height(const GdLand *l, float x, float z) {
    float u = x * 0.5f, w = z * 0.5f; int i = (int)floorf(u), k = (int)floorf(w), a = i - l->i0, b = k - l->k0; float fx = u - (float)i, fz = w - (float)k, c[4];
    if (a >= 0 && b >= 0 && a < l->n - 1 && b < l->n - 1) { c[0] = l->v[b][a]; c[1] = l->v[b][a + 1]; c[2] = l->v[b + 1][a]; c[3] = l->v[b + 1][a + 1]; }
    else { c[0] = gd_corner(i, k); c[1] = gd_corner(i + 1, k); c[2] = gd_corner(i, k + 1); c[3] = gd_corner(i + 1, k + 1); }
    float p = c[0] + (c[1] - c[0]) * fx, q = c[2] + (c[3] - c[2]) * fx; return p + (q - p) * fz;
}
static void gd_slope(const GdLand *l, float x, float z, float *gx, float *gz) {
    const float e = 2.0f;
    *gx = (gd_height(l, x + e, z) - gd_height(l, x - e, z)) / (2.0f * e); *gz = (gd_height(l, x, z + e) - gd_height(l, x, z - e)) / (2.0f * e);
}
// how much of the ground is rock there: by its slope, as terrain.glsl and grass.comp have it (0 above a slope where grass grows)
static float gd_rock_at(float x, float z, float gx, float gz) {
    float ny = 1.0f / sqrtf(1.0f + gx * gx + gz * gz);      // (a river's bed is its own)
    return gd_smooth(0.2f, 2.4f, geo_river_dist(x, z, NULL)) * gd_smooth(0.17f, 0.36f, 1.0f - ny + (gd_noise(x * 0.16f, 3.0f, z * 0.16f, 9) - 0.5f) * 0.14f);
}
// ... less what people have cleared: near a wall, a fence, the barn and the road the ground is as smooth as they left it. t: the things near this tile
typedef struct GdBuilt { const WyThing *t[400]; int n; bool road; } GdBuilt;
static void gd_built(GdBuilt *b, float x0, float z0, float x1, float z1) {
    b->n = 0; b->road = false;
    for (int i = 0; i < wy_nthing && b->n < 400; i++) { const WyThing *t = &wy_thing[i]; if (t->x > x0 - 14.0f && t->z > z0 - 14.0f && t->x < x1 + 14.0f && t->z < z1 + 14.0f) b->t[b->n++] = t; }
    for (int i = 0; i < 9 && !b->road; i++) b->road = geo_way_dist(x0 + (x1 - x0) * 0.5f * (float)(i % 3), z0 + (z1 - z0) * 0.5f * (float)(i / 3), GEO_ROAD, NULL) < 1e8f;
}
static float gd_wild(const GdBuilt *b, float x, float z, float r) {      // 0: cleared .. 1: as nature has it; r: how far the rock in question reaches
    float w = gd_smooth(2.0f, 8.0f, 0.5f * geo_terrain_world() - fmaxf(fabsf(x), fabsf(z)) - r);      // (nor is there any past the edge of the world)
    for (int i = 0; i < b->n && w > 0.0f; i++) { const float d = wy_from(b->t[i], x, z) - r; w = fminf(w, b->t[i]->name == WT_BARN ? gd_smooth(1.5f, 7.0f, d) : gd_smooth(0.7f, 3.6f, d)); }
    if (b->road && w > 0.0f) w = fminf(w, gd_smooth(2.4f, 5.6f, fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) - r));
    return w;
}
static float gd_rock_here(const GdLand *l, float x, float z) { float gx, gz; gd_slope(l, x, z, &gx, &gz); return gd_rock_at(x, z, gx, gz); }

// how far a point is from the air of the galleries (< 0: in it): a vault on a floor that is nearly flat, with bulges in its walls, and stones that hang from it and stand under them
static float gd_cave(const GdCave *q, int n, float x, float y, float z) {
    float v = 1e9f;
    for (int i = 0; i < n; i++) {
        const float *a = q[i].a, *b = q[i].b, dx = b[0] - a[0], dz = b[1] - a[1]; float t = ((x - a[0]) * dx + (z - a[1]) * dz) / (dx * dx + dz * dz + 1e-6f); t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
        const float ex = x - a[0] - dx * t, ez = z - a[1] - dz * t, y0 = a[2] + (b[2] - a[2]) * t, r = a[3] + (b[3] - a[3]) * t, h = a[4] + (b[4] - a[4]) * t, w = sqrtf(ex * ex + ez * ez) / r, u = (y - y0 - 0.35f * h) / (y - y0 > 0.35f * h ? 0.65f * h : 0.9f * h);
        const float c = fmaxf((sqrtf(w * w + u * u) - 1.0f) * fminf(r, 0.65f * h), y0 - y); if (c < v) v = c;
    }
    if (v > 3.0f) return v;
    return v + (gd_noise(x * 0.45f, y * 0.6f, z * 0.45f, 71) - 0.5f) * 1.1f + (gd_noise(x * 1.3f, y * 1.6f, z * 1.3f, 72) - 0.5f) * 0.45f;
}
// a hole in the roof of a hall (wo_shaft: x, z, half its width, the hall's floor): how far from its air
static float gd_shaft(float x, float y, float z) {
    float v = 1e9f; for (int i = 0; i < wo_nshaft; i++) { const float *s = wo_shaft[i], X = x - s[0], Z = z - s[1], r = s[2] * (1.0f + 0.5f * (gd_noise(x * 0.35f, y * 0.25f, z * 0.35f, 73) - 0.5f)); v = fminf(v, fmaxf(sqrtf(X * X + Z * Z) - r, (s[3] + 6.0f - y))); }
    return v;
}
#define GD_CELL_UP 5.0f                 // a cellar's column: how far its zero stands over the caves' floor (so 3 m of rock are under that, and 22 m over it)
#define GD_UNDER 5.8f                   // the hill's own columns go down no further than this after a gallery; what lies deeper is the cellar's
// the stones that drops of water have made in a deep cave: c, the distance to its air, with them in it. cd, cp: geo_cave_dist's
static float gd_stones(float c, float x, float y, float z, float cd, const GeoCavePt *cp) {
    if (c >= 3.0f || cd > 0.5f) return c;
    const float fl = cp->y, big = gd_smooth(4.0f, 8.0f, cp->h), sp = 2.4f + 1.9f * big; float w;
    for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) {      // the stones that drops of water have made; in a hall some have met and carry the roof
        const int px = (int)floorf(x / sp) + a, pz = (int)floorf(z / sp) + b; const uint32_t q = gd_ih(px, pz, 79u); if (gd_h01(q) > 0.52f) continue;
        const float CX = ((float)px + 0.2f + 0.6f * gd_h01(q ^ 1u)) * sp, CZ = ((float)pz + 0.2f + 0.6f * gd_h01(q ^ 2u)) * sp; if (gd_shaft(CX, 1e4f, CZ) < 1.8f) continue;
            const float X = x - CX, Z = z - CZ, up = y - fl, u = gd_h01(q ^ 3u), R = sqrtf(X * X + Z * Z) + (gd_noise(x * 0.9f, y * 1.4f, z * 0.9f, 74) - 0.5f) * 0.5f * big, H = cp->h * (0.75f + 0.25f * gd_smooth(0.0f, -0.6f * cp->r, cd));
        const float L = H * (0.20f + 0.45f * u), S_ = 0.45f * L, wide = 0.22f + (0.35f + 0.75f * u) * big; const bool met = big > 0.5f && gd_h01(q ^ 5u) > 0.80f;
        const float hang = R - wide * fmaxf((up - (H - L)) / L, 0.0f) - 0.10f, stand = R - wide * 1.25f * fmaxf(1.0f - up / S_, 0.0f) - 0.10f, pil = R - wide * (0.55f + 0.9f * powf(fabsf(2.0f * up / H - 1.0f), 3.0f)), one = met ? pil : fminf(up > H - L ? hang : 1e9f, up < S_ ? stand : 1e9f);
        if (one < 1.5f) c = -gd_smin(-c, one * 0.8f, 0.25f, &w);
    }
    return c;
}
static void gd_cellar_column(const GdCave *cave, int nc, Ground *g, int i, int k, float x, float z, float h) {
    GeoCavePt cp; memset(&cp, 0, sizeof cp); const float cd = geo_cave_dist(x, z, &cp), fl = cd < 1e8f ? cp.y : cave[0].a[2], hh = fl + GD_CELL_UP, C = g->c; g->h[k * GD_W + i] = hh; g->sh[k * GD_W + i] = h - hh;
    for (int j = 0; j < GD_Y; j++) {
        const float y = hh + GD_LOW * g->s + ((float)j + 0.5f) * C; float c = gd_cave(cave, nc, x, y, z);
        c = gd_stones(c, x, y, z, cd, &cp);
        c = fminf(c, gd_shaft(x, y, z)); g->f[(k * GD_Y + j) * GD_W + i] = -fminf(c, 3.0f * g->s); g->rk[(k * GD_Y + j) * GD_W + i] = 1.0f;
    }
}
static void gd_make(Ground *g) {
    const float C = g->c, S = g->s, LOW = GD_LOW * S, ox = (float)g->jx * g->t - GD_M * C, oz = (float)g->jz * g->t - GD_M * C, side = GD_W * C;
    const float fine = S > 3.0f ? 0.30f : S > 1.5f ? 0.75f : 1.0f, crack = S > 1.5f ? 16.0f / (0.80f * S) : 16.0f, open_ = S > 1.5f ? 1.25f : 1.0f;      // (a coarse grid cannot hold the thin beds and the narrow joints: the beds fade; a joint gets wider, and deeper, or the filter would close it)
    const int PROBE = S > 1.5f ? (int)(8.0f * S) : 8;
    GdLand land; gd_land(&land, ox, oz, side);
    enum { NR = 160 };
    GdRock rock[NR]; int nr = 0; GdBuilt bt; gd_built(&bt, ox, oz, ox + side, oz + side);
    GdHollow hol[16]; int nh = 0;
    bool any = false; GdCave cave[96]; int nc = 0;
    { const GeoCavePt *q = geo_cave_points(); for (int i = 1; i < geo_cave_count() && nc < 96; i++) { const float m = 6.0f + fmaxf(q[i].r, q[i - 1].r); if (q[i].start || fmaxf(q[i].x, q[i - 1].x) < ox - m || fminf(q[i].x, q[i - 1].x) > ox + side + m || fmaxf(q[i].z, q[i - 1].z) < oz - m || fminf(q[i].z, q[i - 1].z) > oz + side + m) continue; memcpy(cave[nc].a, &q[i - 1], 20); memcpy(cave[nc++].b, &q[i], 20); } any = nc > 0 && (S < 1.5f || g->cellar); if (!any) nc = 0; for (int i = 0; i < wo_nshaft && !g->cellar && S < 1.5f; i++) if (wo_shaft[i][0] > ox - 6.0f && wo_shaft[i][0] < ox + side + 6.0f && wo_shaft[i][1] > oz - 6.0f && wo_shaft[i][1] < oz + side + 6.0f) any = true; }      // (a coarse grid has none: from that far a mouth is a pixel)
    for (int k = 0; k <= PROBE && !any && !g->cellar; k++) for (int i = 0; i <= PROBE; i++) if (gd_rock_here(&land, ox + side * (float)i / (float)PROBE, oz + side * (float)k / (float)PROBE) > 0.0f) { any = true; break; }
    if (fmaxf(fabsf(ox + 0.5f * side), fabsf(oz + 0.5f * side)) > 0.5f * geo_terrain_world() + side) any = false;
    // boulders, on and under the rocky slopes
    if (!g->cellar) for (int cz = (int)floorf((oz - 4.0f) / 4.0f); cz <= (int)floorf((oz + side + 4.0f) / 4.0f); cz++) for (int cx = (int)floorf((ox - 4.0f) / 4.0f); cx <= (int)floorf((ox + side + 4.0f) / 4.0f); cx++) {
        uint32_t h = gd_ih(cx, cz, 77u);
        if (gd_h01(h) > 0.42f || nr >= NR) continue;
        GdRock *q = &rock[nr]; float u = gd_h01(h ^ 0x5bd1e995u);
        q->p[0] = ((float)cx + 0.2f + 0.6f * gd_h01(h ^ 1u)) * 4.0f; q->p[2] = ((float)cz + 0.2f + 0.6f * gd_h01(h ^ 2u)) * 4.0f;
        q->r = 0.45f + 1.9f * u * u * u;
        float rr = q->r + 1.6f;
        if (q->p[0] < ox - rr || q->p[0] > ox + side + rr || q->p[2] < oz - rr || q->p[2] > oz + side + rr || gd_rock_here(&land, q->p[0], q->p[2]) < 0.15f || gd_wild(&bt, q->p[0], q->p[2], q->r) < 0.5f || wy_yard(q->p[0], q->p[2])) continue;
        q->p[1] = gd_height(&land, q->p[0], q->p[2]) + q->r * 0.25f;
        for (int e = 0; e < 12; e++) { float z = 2.0f * gd_h01(h ^ (uint32_t)(e * 7 + 11)) - 1.0f, a = 6.2832f * gd_h01(h ^ (uint32_t)(e * 13 + 100)), s = sqrtf(1.0f - z * z); q->n[e][0] = s * cosf(a); q->n[e][1] = z; q->n[e][2] = s * sinf(a); q->q[e] = 0.58f + 0.40f * gd_h01(h ^ (uint32_t)(e * 17 + 300)); }
        nr++; any = true;
    }
    // hollows under the ledges
    if (!g->cellar) for (int cz = (int)floorf((oz - 7.0f) / 26.0f); cz <= (int)floorf((oz + side + 7.0f) / 26.0f); cz++) for (int cx = (int)floorf((ox - 7.0f) / 26.0f); cx <= (int)floorf((ox + side + 7.0f) / 26.0f); cx++) {
        uint32_t h = gd_ih(cx, cz, 78u);
        if (gd_h01(h) > 0.6f || nh >= 16) continue;
        float x = ((float)cx + gd_h01(h ^ 1u)) * 26.0f, z = ((float)cz + gd_h01(h ^ 2u)) * 26.0f, gx, gz;
        gd_slope(&land, x, z, &gx, &gz);
        float gl = sqrtf(gx * gx + gz * gz);
        if (gl < 0.75f || gd_rock_at(x, z, gx, gz) < 0.9f || gd_wild(&bt, x, z, 5.0f) < 1.0f) continue;
        GdHollow *q = &hol[nh++]; q->gx = gx / gl; q->gz = gz / gl; q->p[0] = x; q->p[2] = z; q->p[1] = gd_height(&land, x, z) + 0.7f;
    }
    #define AT(a, i, j, k) a[((k) * GD_Y + (j)) * GD_W + (i)]
    const int lo = any ? 0 : GD_M, hi = any ? GD_W : GD_M + GD_T;
    for (int k = lo; k < hi; k++) for (int i = lo; i < hi; i++) {
        float x = ox + ((float)i + 0.5f) * C, z = oz + ((float)k + 0.5f) * C, h = gd_height(&land, x, z), gx, gz; if (g->cellar) { if (any) gd_cellar_column(cave, nc, g, i, k, x, z, h); else { g->h[k * GD_W + i] = h; g->sh[k * GD_W + i] = 0.0f; for (int j = 0; j < GD_Y; j++) { AT(g->f, i, j, k) = -3.0f * S; AT(g->rk, i, j, k) = 1.0f; } } continue; }
        gd_slope(&land, x, z, &gx, &gz);
        float ny = 1.0f / sqrtf(1.0f + gx * gx + gz * gz), st = any ? gd_rock_at(x, z, gx, gz) * gd_wild(&bt, x, z, 0.0f) : 0.0f, hh = h;
        float cfl = 0.0f, under = 0.0f, ccd = 1e9f; GeoCavePt ccp; memset(&ccp, 0, sizeof ccp);                         // under a gallery's roof the column stands lower, so that the floor is in it too
        if (nc) { GeoCavePt cp; const float cd = geo_cave_dist(x, z, &cp); if (cd < 10.0f) { cfl = cp.y; ccd = cd; ccp = cp; under = fminf(fmaxf(h - cp.y - 2.4f, 0.0f), GD_UNDER) * (1.0f - (h - cp.y > 9.0f ? gd_smooth(4.5f, 10.0f, cd) : gd_smooth(2.2f, 6.0f, cd))); } }
        hh -= under; g->sh[k * GD_W + i] = under; g->h[k * GD_W + i] = hh; const bool hall = nc && (under > 0.0f || geo_cave_dist(x, z, NULL) < 4.0f);
        const GdRock *near_[NR]; int nn = 0;
        for (int q = 0; q < nr; q++) { float dx = x - rock[q].p[0], dz = z - rock[q].p[2], rr = rock[q].r + 1.6f; if (dx * dx + dz * dz < rr * rr) near_[nn++] = &rock[q]; }
        for (int j = 0; j < GD_Y; j++) {
            float y = hh + LOW + ((float)j + 0.5f) * C, v = (y - h) * ny, rk = 0.0f, w;
            if (st > 0.0f && fabsf(v) < 3.6f) {                 // beds of rock, each a little further out or in than the next, cut by upright joints into blocks; thin beds in between
                float wx = (gd_noise(x * 0.35f, y * 0.35f, z * 0.35f, 21) - 0.5f) * 1.3f, wz = (gd_noise(x * 0.35f + 9.0f, y * 0.35f, z * 0.35f, 22) - 0.5f) * 1.3f;
                float bed = y + 0.20f * x + 0.09f * z + (gd_noise(x * 0.09f, y * 0.09f, z * 0.09f, 23) - 0.5f) * 3.0f + (gd_noise(x * 0.5f, y * 0.5f, z * 0.5f, 24) - 0.5f) * 0.35f, l1 = bed / 1.7f, l2 = bed / 0.55f;
                int i1 = (int)floorf(l1), i2 = (int)floorf(l2);
                float c1, c2, b1 = gd_block((x + wx) / 3.8f + (float)i1 * 0.37f, (float)i1 + 0.5f, (z + wz) / 3.8f + (float)i1 * 0.61f, 31, &c1), b2 = gd_block((x + wx) / 1.3f + (float)i2 * 0.4f, (float)i2 + 0.5f, (z + wz) / 1.3f, 41, &c2);
                float e1 = fminf(l1 - (float)i1, (float)i1 + 1.0f - l1) * 1.7f;
                // (on a cliff two columns side by side stand metres apart in height: what is smaller than that came out as upright streaks, so there it is left to the pixels, terrain.glsl's fine())
                const float small = 1.0f - 0.85f * gd_smooth(1.1f, 2.2f, sqrtf(gx * gx + gz * gz)), big = 0.55f + 0.45f * small;
                float disp = ((gd_h01(gd_ih(i1, 5, 61u)) - 0.45f) * 1.3f * small + (b1 - 0.4f) * 1.5f) * big + ((gd_h01(gd_ih(i2, 6, 62u)) - 0.5f) * 0.45f + (b2 - 0.5f) * 0.35f) * small * fine - 0.55f * open_ * expf(-c1 * crack) * big - (0.25f * open_ * expf(-e1 * 10.0f * fine) + 0.12f * fine * expf(-c2 * 14.0f)) * small;
                v -= disp * st;
            }
            rk = st;
            for (int q = 0; q < nn; q++) {
                float dy = y - near_[q]->p[1], rr = near_[q]->r + 1.6f;
                if (fabsf(dy) > rr) continue;
                v = gd_smin(v, gd_boulder(near_[q], x, y, z), 0.12f + 0.22f * near_[q]->r, &w);
                rk += (1.0f - rk) * gd_smooth(0.45f, 0.75f, w);
            }
            for (int q = 0; q < nh; q++) {
                float X = x - hol[q].p[0], Y = y - hol[q].p[1], Z = z - hol[q].p[2], u = (X * hol[q].gx + Z * hol[q].gz - 2.0f) / 5.0f, t = (X * hol[q].gz - Z * hol[q].gx) / 4.4f, yy = Y / (Y > 0.0f ? 2.3f : 1.1f), rr = u * u + t * t + yy * yy;
                if (rr > 6.0f) continue;
                float c = (sqrtf(rr) - 1.0f) * 2.0f + (gd_noise(X * 0.8f + 40.0f, Y * 0.8f + 40.0f, Z * 0.8f + 40.0f, 3) - 0.5f) * 0.9f;
                v = -gd_smin(-v, c * 1.0f, 0.5f, &w); if (w > 0.3f) rk = 1.0f;
            }
            if (hall) {
                float c = gd_cave(cave, nc, x, y, z);
                if (c < 3.0f) {
                    if (ccp.h > 5.5f || (cfl > 0.0f && h - cfl > 9.0f)) c = gd_stones(c, x, y, z, ccd, &ccp);
                    else if (y < h - 1.2f && cfl > 0.0f) for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) {      // the stones that drops of water have made
                        const int px = (int)floorf(x / 2.1f) + a, pz = (int)floorf(z / 2.1f) + b; const uint32_t q = gd_ih(px, pz, 79u); if (gd_h01(q) > 0.40f) continue;
                        const float X = x - ((float)px + 0.2f + 0.6f * gd_h01(q ^ 1u)) * 2.1f, Z = z - ((float)pz + 0.2f + 0.6f * gd_h01(q ^ 2u)) * 2.1f, up = y - cfl, big = 0.55f + 0.75f * gd_h01(q ^ 3u), R = sqrtf(X * X + Z * Z);
                        const float hang = R - (0.10f + 0.20f * big * fmaxf(up - (3.6f - 1.9f * big), 0.0f)), stand = R - (0.16f + 0.30f * big) * (1.0f - up / (1.5f * big)), one = fminf(up > 3.6f - 2.0f * big ? hang : 1e9f, up < 1.5f * big ? stand : 1e9f);
                        if (one < 1.0f) c = -gd_smin(-c, one * 0.8f, 0.15f, &w);
                    }
                    v = -gd_smin(-v, c, 0.35f, &w); if (c < 1.2f) rk = fmaxf(rk, gd_smooth(1.2f, 0.4f, c));
                }
            }
            if (wo_nshaft) { const float c = gd_shaft(x, y, z); if (c < 3.0f) { v = -gd_smin(-v, c, 0.5f, &w); if (c < 2.0f) rk = fmaxf(rk, gd_smooth(2.0f, 0.8f, c)); } }
            AT(g->f, i, j, k) = v; AT(g->rk, i, j, k) = rk;
        }
    }
    if (any) {
        // the true distances. Next to the surface: the value over its slope; then outward from cell to cell, there and back
        for (int k = 0; k < GD_W; k++) for (int j = 0; j < GD_Y; j++) for (int i = 0; i < GD_W; i++) {
            float c = AT(g->f, i, j, k); bool n = false;
            const int a[6][3] = { { i > 0 ? i - 1 : i, j, k }, { i < GD_W - 1 ? i + 1 : i, j, k }, { i, j > 0 ? j - 1 : j, k }, { i, j < GD_Y - 1 ? j + 1 : j, k }, { i, j, k > 0 ? k - 1 : k }, { i, j, k < GD_W - 1 ? k + 1 : k } };
            float s[6]; for (int q = 0; q < 6; q++) { s[q] = AT(g->f, a[q][0], a[q][1], a[q][2]); if ((s[q] < 0.0f) != (c < 0.0f)) n = true; }
            if (!n && fabsf(c) > 1.2f * S) { AT(g->d, i, j, k) = AT(g->e, i, j, k) = 1e6f; continue; }
            float gy = (s[3] - s[2]) / (2.0f * C), hx = (g->h[k * GD_W + a[1][0]] - g->h[k * GD_W + a[0][0]]) / (2.0f * C), hz = (g->h[a[5][2] * GD_W + i] - g->h[a[4][2] * GD_W + i]) / (2.0f * C);
            float gx = (s[1] - s[0]) / (2.0f * C) - gy * hx, gz = (s[5] - s[4]) / (2.0f * C) - gy * hz;      // (the columns stand at different heights)
            float e = fabsf(c) / fmaxf(sqrtf(gx * gx + gy * gy + gz * gz), 0.6f);
            AT(g->e, i, j, k) = e; AT(g->d, i, j, k) = n ? fminf(e, C * 1.5f) : 1e6f;
        }
        for (int pass = 0; pass < 2; pass++) for (int kk = 0; kk < GD_W; kk++) for (int ii = 0; ii < GD_W; ii++) {
            int k = pass ? GD_W - 1 - kk : kk, i = pass ? GD_W - 1 - ii : ii, sg = pass ? 1 : -1;
            for (int nb = 0; nb < 4; nb++) {                    // the four columns that came before, and the column itself last
                static const int N[4][2] = { { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 } };
                int i2 = i + N[nb][0] * sg, k2 = k + N[nb][1] * sg;
                if (i2 < 0 || i2 >= GD_W || k2 < 0 || k2 >= GD_W) continue;
                float dh = g->h[k2 * GD_W + i2] - g->h[k * GD_W + i], hz2 = C * C * (nb & 1 ? 2.0f : 1.0f);
                int dj = (int)floorf(-dh / C + 0.5f);        // the cells at about the same height over there
                for (int b = dj - 1; b <= dj + 1; b++) {
                    float dy = dh + (float)b * C, len = sqrtf(hz2 + dy * dy);
                    for (int j = b < 0 ? -b : 0; j < GD_Y && j + b < GD_Y; j++) { float t = AT(g->d, i2, j + b, k2) + len; if (t < AT(g->d, i, j, k)) AT(g->d, i, j, k) = t; }
                }
            }
            for (int j = 1; j < GD_Y; j++) { float t = AT(g->d, i, j - 1, k) + C; if (t < AT(g->d, i, j, k)) AT(g->d, i, j, k) = t; }
            for (int j = GD_Y - 2; j >= 0; j--) { float t = AT(g->d, i, j + 1, k) + C; if (t < AT(g->d, i, j, k)) AT(g->d, i, j, k) = t; }
        }
    }
    for (int k = 0; k < GD_T; k++) for (int i = 0; i < GD_T; i++) {
        float hh = g->h[(k + GD_M) * GD_W + i + GD_M];          // (at 140 m up half a float knows only every 12 cm, and that showed as contour lines: the rest in a second one)
        uint16_t hi = geo_f16_pack(hh);
        g->out_h[(k * GD_T + i) * 4] = hi; g->out_h[(k * GD_T + i) * 4 + 1] = geo_f16_pack(hh - geo_f16_unpack(hi));
        float lift = 0.0f, bare = wo_nshaft && gd_shaft(((float)(g->jx * GD_T + i) + 0.5f) * C, 1e4f, ((float)(g->jz * GD_T + k) + 0.5f) * C) < 1.5f ? 1.0f : 0.0f;                         // how high the surface really is over that (seen from above), and how much of it is rock there: what the grass and the trees stand on
        if (any) for (int j = GD_Y - 2; j >= 0; j--) {
            const float a = AT(g->f, i + GD_M, j, k + GD_M), b = AT(g->f, i + GD_M, j + 1, k + GD_M);
            if (a < 0.0f) { lift = LOW + ((float)j + 0.5f + (b > a ? a / (a - b) : 0.0f)) * C; bare = AT(g->rk, i + GD_M, j, k + GD_M); break; }
        }
        g->out_h[(k * GD_T + i) * 4 + 2] = geo_f16_pack(lift - g->sh[(k + GD_M) * GD_W + i + GD_M]); g->out_h[(k * GD_T + i) * 4 + 3] = geo_f16_pack(bare + 64.0f * g->sh[(k + GD_M) * GD_W + i + GD_M]);
        for (int j = 0; j < GD_Y; j++) {
            float v = AT(g->f, i + GD_M, j, k + GD_M), d = fabsf(v);
            if (any) {                                          // from cell to cell a slanted way is up to a tenth too long. Close to the surface the value over its slope is better, where the two agree: a low sun shows every bump in the normals
                float e = AT(g->e, i + GD_M, j, k + GD_M), w;
                d = AT(g->d, i + GD_M, j, k + GD_M) * 0.95f;
                w = e < S ? gd_smooth(0.70f, 0.85f, d / fmaxf(e, 1e-3f)) * (1.0f - gd_smooth(0.6f, 1.0f, e * fine)) : 0.0f;
                if (e < 0.02f * S) w = 1.0f;
                d += (e - d) * w;
            }
            uint16_t *o = &g->out[((k * GD_Y + j) * GD_T + i) * 2];
            o[0] = geo_f16_pack(v < 0.0f ? -fminf(d, 3.0f * S) : fminf(d, 3.0f * S)); o[1] = geo_f16_pack(any ? AT(g->rk, i + GD_M, j, k + GD_M) : 0.0f);
        }
    }
    #undef AT
    g->rocky = false;                                           // (what lies around it does not count)
    for (int q = 1; q < GD_T * GD_T * GD_Y * 2 && !g->rocky; q += 2) g->rocky = g->out[q] > 0x2e66;        // 0.1
    if (g->cellar) { g->rocky = false; for (int k = GD_M - 1; k <= GD_M + GD_T && !g->rocky; k++) for (int i = GD_M - 1; i <= GD_M + GD_T && any; i++) for (int j = 0; j < GD_Y; j++) if (g->f[(k * GD_Y + j) * GD_W + i] > 0.0f) { g->rocky = true; break; } }      // (solid rock all through: nothing to see there)
}
static int gd_thread(void *user) {
    Ground *g = (Ground *)user;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    for (;;) {
        SDL_WaitSemaphore(g->go);
        if (SDL_GetAtomicInt(&g->quit)) return 0;
        const Uint64 t0 = SDL_GetPerformanceCounter(); gd_make(g); g->ms = (float)((double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency());
        SDL_SignalSemaphore(g->done);
    }
}

static SDL_GPUGraphicsPipeline *gd_pipe(SDL_GPUDevice *dev, SDL_GPUTextureFormat depth) {
    SDL_GPUGraphicsPipeline *p = NULL;
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, sdf_vert_spv, sizeof sdf_vert_spv, sdf_vert_msl, sizeof sdf_vert_msl, 1, 0);
    SDL_GPUShader *fs = r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, sdf_frag_spv, sizeof sdf_frag_spv, sdf_frag_msl, sizeof sdf_frag_msl, 4, 8);
    SDL_GPUColorTargetDescription ct[2]; SDL_zero(ct);
    ct[0].format = R_SCENE_FMT; ct[1].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_GPUGraphicsPipelineCreateInfo pi; SDL_zero(pi);
    pi.vertex_shader = vs; pi.fragment_shader = fs; pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.depth_stencil_state.enable_depth_test = pi.depth_stencil_state.enable_depth_write = true; pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    pi.target_info.color_target_descriptions = ct; pi.target_info.num_color_targets = 2; pi.target_info.has_depth_stencil_target = true; pi.target_info.depth_stencil_format = depth;
    if (vs && fs) p = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
#endif
    if (!p) SDL_Log("gpu2: no distance field for the ground (%s)", SDL_GetError());
    return p;
}
static void gd_work_free(Ground *g) {
    if (g->th) { SDL_SetAtomicInt(&g->quit, 1); SDL_SignalSemaphore(g->go); SDL_WaitThread(g->th, NULL); }
    if (g->go) SDL_DestroySemaphore(g->go);
    if (g->done) SDL_DestroySemaphore(g->done);
    SDL_free(g->f); SDL_free(g->rk); SDL_free(g->d); SDL_free(g->e); SDL_free(g->h); SDL_free(g->sh); SDL_free(g->out); SDL_free(g->out_h);
}
static bool gd_work_init(Ground *g, float cell) {
    g->c = cell; g->t = cell * GD_T; g->s = cell / GD_C;
    const size_t n = GD_W * GD_W * GD_Y;
    g->f = (float *)SDL_malloc(n * sizeof(float)); g->rk = (float *)SDL_malloc(n * sizeof(float)); g->d = (float *)SDL_malloc(n * sizeof(float)); g->e = (float *)SDL_malloc(n * sizeof(float)); g->h = (float *)SDL_malloc(GD_W * GD_W * sizeof(float)); g->sh = (float *)SDL_calloc(GD_W * GD_W, sizeof(float));
    g->out = (uint16_t *)SDL_malloc(GD_T * GD_T * GD_Y * 4); g->out_h = (uint16_t *)SDL_malloc(GD_T * GD_T * 8);
    g->go = SDL_CreateSemaphore(0); g->done = SDL_CreateSemaphore(0);
    if (g->f && g->rk && g->d && g->e && g->h && g->sh && g->out && g->out_h && g->go && g->done) g->th = SDL_CreateThread(gd_thread, "ground", g);
    return g->th != NULL;
}
static void gd_destroy(R *r, Ground *g) {
    if (!g) return;
    for (int i = 0; i < g->nhelp; i++) { gd_work_free(g->help[i]); SDL_free(g->help[i]); }
    gd_work_free(g);
    if (g->tex) SDL_ReleaseGPUTexture(r->dev, g->tex);
    if (g->base) SDL_ReleaseGPUTexture(r->dev, g->base);
    if (g->smp) SDL_ReleaseGPUSampler(r->dev, g->smp);
    if (g->smp2) SDL_ReleaseGPUSampler(r->dev, g->smp2);
    if (g->tb) SDL_ReleaseGPUTransferBuffer(r->dev, g->tb);
    if (g->pipe) SDL_ReleaseGPUGraphicsPipeline(r->dev, g->pipe);
    if (g->hole) SDL_ReleaseGPUGraphicsPipeline(r->dev, g->hole);
    SDL_free(g->tile);
    SDL_free(g);
}
static void gd_free(R *r) { gd_destroy(r, r->gd_cellar); r->gd_cellar = NULL; for (int i = 0; i < 2; i++) { gd_destroy(r, r->gd_out[i]); r->gd_out[i] = NULL; } gd_destroy(r, r->gd); if (r->gd_kept != r->gd) gd_destroy(r, r->gd_kept); r->gd = r->gd_kept = NULL; }
static int gd_side(float reach, float cell) { const int n = (int)ceilf(2.0f * reach / (cell * GD_T) + 1.0f - 1e-3f); return n + (n & 1); }      // the tiles a side that a reach needs, the camera anywhere in the middle ones
static Ground *gd_create(R *r, int side, float cell, int helpers) {
    Ground *g = (Ground *)SDL_calloc(1, sizeof *g);
    if (!g) return NULL;
    g->n = side; g->tile = (struct GdTile *)SDL_calloc((size_t)(side * side), sizeof *g->tile);
    SDL_GPUTextureCreateInfo ti; SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_3D; ti.format = SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT; ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER; ti.width = (Uint32)(side * GD_T); ti.height = GD_Y; ti.layer_count_or_depth = (Uint32)(side * GD_T); ti.num_levels = 1; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    g->tex = SDL_CreateGPUTexture(r->dev, &ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D; ti.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT; ti.height = (Uint32)(side * GD_T); ti.layer_count_or_depth = 1;
    g->base = SDL_CreateGPUTexture(r->dev, &ti);
    SDL_GPUSamplerCreateInfo si; SDL_zero(si); si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR; si.address_mode_u = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT; si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    g->smp = SDL_CreateGPUSampler(r->dev, &si);
    si.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    g->smp2 = SDL_CreateGPUSampler(r->dev, &si);                // (the heights lie flat: both ways round)
    SDL_GPUTransferBufferCreateInfo bi; SDL_zero(bi); bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; bi.size = GD_T * GD_T * GD_Y * 4 + GD_T * GD_T * 8 + 256;
    g->tb = SDL_CreateGPUTransferBuffer(r->dev, &bi);
    g->ok = g->tile && g->tex && g->base && g->smp && g->smp2 && g->tb && gd_work_init(g, cell);      // (its two pipelines: gd_pipes. A grid around another one uses that one's)
    for (int i = 0; g->ok && i < helpers && i < GD_HELP; i++) {
        Ground *h = (Ground *)SDL_calloc(1, sizeof *h);
        if (!h) break;
        g->help[g->nhelp++] = h;
        if (!gd_work_init(h, cell)) { gd_work_free(h); SDL_free(h); g->nhelp--; break; }
    }
    return g;
}
static Ground *gd_pipes(R *r, Ground *g) { if (g && g->ok) { g->pipe = r__pipe(r, P_GROUND); g->hole = r__pipe(r, P_HOLE); g->ok = g->pipe && g->hole; } return g; }
static void gd_init(R *r) { r->gd = gd_pipes(r, gd_create(r, gd_side(GD_REACH, r->gd_cell), r->gd_cell, 0)); }
static int gd_mod(const Ground *g, int a) { a %= g->n; return a < 0 ? a + g->n : a; }
static int gd_first(const Ground *g, float x) { return (int)floorf(x / g->t + 0.5f) - g->n / 2; }
static bool gd_needed(const Ground *g, const float cam[3], int X, int Z, float reach, float *near_) {      // a tile in reach, and not one that lies all in the finer grid's part
    const float h = 0.5f * g->t, ax = fabsf((float)X * g->t + h - cam[0]), az = fabsf((float)Z * g->t + h - cam[2]), dx = fmaxf(ax - h, 0.0f), dz = fmaxf(az - h, 0.0f), fx = ax + h, fz = az + h;
    *near_ = sqrtf(dx * dx + dz * dz); return *near_ < reach && fx * fx + fz * fz > g->inner * g->inner;
}
// takes the finished tiles, gives the threads the next ones: the nearest that are missing. all: until none is missing (tickets: a picture must not depend on how fast the machine is), but no more than 160 a frame
static void gd_step(R *r, Ground *g, SDL_GPUCommandBuffer *cmd, const r_view *v, float reach, bool all) {
    if (!g || !g->ok || !v) return;
    const int x0 = gd_first(g, v->cam_pos[0]), z0 = gd_first(g, v->cam_pos[2]); int made = 0;
    SDL_GPUCopyPass *cp = NULL;
    for (;;) {
        bool any = false;
        for (int wi = 0; wi <= g->nhelp; wi++) {
            Ground *w = wi ? g->help[wi - 1] : g;
            if (w->busy && (all ? (SDL_WaitSemaphore(w->done), true) : SDL_TryWaitSemaphore(w->done))) {
                w->busy = false; made++;
                int tx = gd_mod(g, w->jx), tz = gd_mod(g, w->jz);
                uint8_t *m = (uint8_t *)SDL_MapGPUTransferBuffer(r->dev, g->tb, true);
                if (m) {
                    const Uint32 n = GD_T * GD_T * GD_Y * 4;
                    memcpy(m, w->out, n); memcpy(m + n, w->out_h, GD_T * GD_T * 8);
                    SDL_UnmapGPUTransferBuffer(r->dev, g->tb);
                    if (!cp) cp = SDL_BeginGPUCopyPass(cmd);
                    SDL_GPUTextureTransferInfo s; SDL_zero(s); s.transfer_buffer = g->tb; s.pixels_per_row = GD_T; s.rows_per_layer = GD_Y;
                    SDL_GPUTextureRegion d; SDL_zero(d); d.texture = g->tex; d.x = (Uint32)(tx * GD_T); d.z = (Uint32)(tz * GD_T); d.w = d.d = GD_T; d.h = GD_Y;
                    SDL_UploadToGPUTexture(cp, &s, &d, false);
                    s.offset = n; s.rows_per_layer = GD_T; d.texture = g->base; d.y = d.z; d.z = 0; d.h = GD_T; d.d = 1;
                    SDL_UploadToGPUTexture(cp, &s, &d, false);
                    struct GdTile *t = &g->tile[tz * g->n + tx];
                    t->x = w->jx; t->z = w->jz; t->state = w->rocky ? 2 : 1; if (w->rocky) { g->ms_rock += w->ms; g->n_rock++; } else { g->ms_plain += w->ms; g->n_plain++; }
                }
            }
            if (w->busy) { any = true; continue; }
            if (made > 160) continue;
            float best = 1e9f; g->left = 0;
            for (int k = 0; k < g->n; k++) for (int i = 0; i < g->n; i++) {
                int X = x0 + i, Z = z0 + k; const struct GdTile *t = &g->tile[gd_mod(g, Z) * g->n + gd_mod(g, X)];
                if (t->state && t->x == X && t->z == Z) continue;
                float d; if (!gd_needed(g, v->cam_pos, X, Z, reach + 1.0f, &d)) continue;      // (the fade is over there)
                g->left++;
                if (d >= best) continue;
                bool taken = false;
                for (int q = 0; q <= g->nhelp && !taken; q++) { const Ground *o = q ? g->help[q - 1] : g; taken = o->busy && o->jx == X && o->jz == Z; }
                if (!taken) { best = d; w->jx = X; w->jz = Z; }
            }
            if (best > 1e8f) continue;
            w->busy = any = true;
            SDL_SignalSemaphore(w->go);
        }
        if (!any || !all) break;
    }
    if (cp) SDL_EndGPUCopyPass(cp);
}

typedef struct GdBlock { float vp[16], cam[4], grid[3][4], size[3][4], reach[4], ring[4]; Sint32 win[3][4]; Uint32 on[3][72]; float cl[4], cl2[4]; } GdBlock;      // = S in terrain.glsl; per grid, the finest first
static bool gd_block_(R *r, const r_view *v, const float *vp, const float *reach, int rings, float fog, GdBlock *b) {       // false: no rock in reach, the frame does without
    if (!r->gd || !r->gd->ok || !v || reach[0] < 4.0f) return false;
    memset(b, 0, sizeof *b);
    memcpy(b->vp, vp, sizeof b->vp);
    b->cam[0] = v->cam_pos[0]; b->cam[1] = v->cam_pos[1]; b->cam[2] = v->cam_pos[2]; b->cam[3] = (float)(r->nframe % 64);
    const float last = reach[rings - 1]; b->reach[0] = last * (!r->ultra ? 0.70f : rings > 1 ? 0.88f : 0.70f); b->reach[1] = last; b->reach[2] = fog; b->reach[3] = r->look.fog_falloff;
    b->ring[1] = (float)rings; b->ring[2] = (float)r->gd_debug; b->ring[3] = rings > 1 || r->gd->n * r->gd->t > 100.0f ? 600.0f : 110.0f;
    memcpy(b->cl, r->cl, sizeof b->cl); memcpy(b->cl2, r->cl2, sizeof b->cl2);
    int made = 0;
    for (int e = 0; e < rings; e++) {
        Ground *g = e ? r->gd_out[e - 1] : r->gd; const float R_ = reach[e];
        b->grid[e][0] = 1.0f / (g->t * (float)g->n); b->grid[e][1] = GD_LOW * g->s; b->grid[e][2] = 1.0f / (GD_Y * g->c); b->grid[e][3] = g->c;
        b->size[e][0] = g->t; b->size[e][1] = g->s; b->size[e][2] = GD_HAND0 * R_; b->size[e][3] = GD_HAND1 * R_;      // (each pixel goes over to the next grid somewhere between these two)
        b->win[e][0] = gd_first(g, v->cam_pos[0]); b->win[e][1] = gd_first(g, v->cam_pos[2]); b->win[e][2] = g->n;
        g->made = 0;
        for (int k = 0; k < g->n; k++) for (int i = 0; i < g->n; i++) {
            int X = b->win[e][0] + i, Z = b->win[e][1] + k, q = gd_mod(g, Z) * g->n + gd_mod(g, X); float d;
            if (g->tile[q].state != 2 || g->tile[q].x != X || g->tile[q].z != Z || !gd_needed(g, v->cam_pos, X, Z, R_, &d)) continue;
            bool all = true;                                    // its neighbours in reach must be there too: the filter and the light's walks read over the edge
            for (int c = -1; c <= 1; c++) for (int a = -1; a <= 1; a++) {
                if (i + a < 0 || i + a >= g->n || k + c < 0 || k + c >= g->n) continue;
                int p = gd_mod(g, Z + c) * g->n + gd_mod(g, X + a);
                if (gd_needed(g, v->cam_pos, X + a, Z + c, R_, &d) && (!g->tile[p].state || g->tile[p].x != X + a || g->tile[p].z != Z + c)) all = false;
            }
            if (!all) continue;
            int bit = k * g->n + i;
            b->on[e][bit >> 5] |= 1u << (bit & 31);
            g->made++;
        }
        made += g->made;
    }
    return made > 0;
}
// the grids around the finest one: as many as there is memory for. (Each has cells twice as wide as the one before and as many of them, so it costs as much as that one, and reaches twice as far)
static void gd_rings(R *r, int helpers) {
    float hand = GD_HAND0 * GD_FAR, c = GD_C;
    for (int i = 0; i < 2; i++) {
        c *= 2.0f; Ground *g = gd_create(r, GD_NU, c, helpers); if (!g || !g->ok) { gd_destroy(r, g); SDL_Log("gpu2: no room for the rock past %.0f m", (double)(GD_FAR * c * 0.5f / GD_C)); return; }
        g->inner = hand - 2.0f * g->t; r->gd_out[i] = g; hand = GD_HAND0 * GD_FAR * c / GD_C;
    }
}
// the cellar: a second grid for what lies deeper than the hill's own columns reach. The same tiles, thread and shader; its columns stand on the caves' floors and are twice as large, so a hall may be 20 m high. It is only there near such a cave.
// Where both grids know a gallery the hill's is nearer to the eye by a hand's breadth (terrain.glsl), so the change from one to the other shows no gap
#define GD_CELLAR 84.0f                 // how far it reaches (m)
static bool gd_deep(const float cam[3], float reach) {
    for (int i = 0; i < wo_nhall; i++) if (hypotf(wo_hall[i][0] - cam[0], wo_hall[i][1] - cam[2]) < reach + wo_hall[i][3]) return true;
    return false;
}
static void gd_cellar_step(R *r, SDL_GPUCommandBuffer *cmd, const r_view *v, bool all) {
    r->gd_cellar_on = false; if (!v || !r->gd || !r->gd->ok || !gd_deep(v->cam_pos, GD_CELLAR)) return;
    if (!r->gd_cellar) { r->gd_cellar = gd_create(r, 12, 2.0f * GD_C, 0); if (!r->gd_cellar || !r->gd_cellar->ok) { SDL_Log("gpu2: no room for the deep caves"); return; } r->gd_cellar->cellar = true; }
    if (!r->gd_cellar->ok) return;
    gd_step(r, r->gd_cellar, cmd, v, GD_CELLAR, all); r->gd_cellar_on = true;
}
static bool gd_cellar_block(R *r, const r_view *v, const GdBlock *near_, GdBlock *b) {
    const Ground *g = r->gd_cellar; if (!r->gd_cellar_on || !g || !g->ok) return false;
    *b = *near_; memset(b->on, 0, sizeof b->on); int made = 0;
    b->reach[0] = GD_CELLAR - 0.2f; b->reach[1] = GD_CELLAR; b->ring[0] = 0.0f; b->ring[1] = 1.0f; b->ring[3] = 150.0f;
    b->grid[0][0] = 1.0f / (g->t * (float)g->n); b->grid[0][1] = GD_LOW * g->s; b->grid[0][2] = 1.0f / (GD_Y * g->c); b->grid[0][3] = g->c; b->size[0][0] = g->t; b->size[0][1] = g->s; b->size[0][2] = 0.68f * near_->reach[1];      // (as far as the hill's own grid is as it should be)
    b->win[0][0] = gd_first(g, v->cam_pos[0]); b->win[0][1] = gd_first(g, v->cam_pos[2]); b->win[0][2] = g->n; b->win[0][3] = 1;
    for (int k = 0; k < g->n; k++) for (int i = 0; i < g->n; i++) {
        const int X = b->win[0][0] + i, Z = b->win[0][1] + k; const struct GdTile *t = &g->tile[gd_mod(g, Z) * g->n + gd_mod(g, X)]; if (t->state != 2 || t->x != X || t->z != Z) continue;
        bool all = true; for (int c = -1; c <= 1; c++) for (int a = -1; a <= 1; a++) { float d; if (i + a < 0 || i + a >= g->n || k + c < 0 || k + c >= g->n || !gd_needed(g, v->cam_pos, X + a, Z + c, GD_CELLAR, &d)) continue; const struct GdTile *p = &g->tile[gd_mod(g, Z + c) * g->n + gd_mod(g, X + a)]; if (!p->state || p->x != X + a || p->z != Z + c) all = false; }
        if (all) { const int bit = k * g->n + i; b->on[0][bit >> 5] |= 1u << (bit & 31); made++; }
    }
    return made > 0;
}
