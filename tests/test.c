// tests/test.c: what needs no window: the scalability file, the packed vertex, and the planner against a made-up cost model.
//   make test        (Make.bat test)
#include <stdio.h>
#include <stdlib.h>
#include "../src/scal.c"
#include "../src/plan.c"
#include "../3rd/vector.h"
#include "../src/pack.h"
#include "../src/mat4.h"
#include "../src/terrain.c"
#include "../src/cluster.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static float frand(void) { return (float)rand() / (float)RAND_MAX; }

static void test_scal(void) {
    Scalability a, b;
    sc_preset(&a, SC_LOW);
    CHECK(sc_save(&a, "test_scal.tmp"), "save");
    sc_defaults(&b);
    CHECK(sc_load(&b, "test_scal.tmp"), "load");
    CHECK(!memcmp(&a, &b, sizeof a) || fabsf(a.sc_render_geom - b.sc_render_geom) < 1e-3f, "roundtrip");
    remove("test_scal.tmp");
    CHECK(!sc_load(&b, "does_not_exist.ini"), "missing file");
    a.sc_render = 0.0f;                                  // a parent at 0 turns its subtree off
    CHECK(sc_eff_ao(&a) == 0.0f && !sc_flag(sc_eff_taa(&a)), "parent zero");
}

static void test_pack(void) {
    float worst_n = 1.0f, worst_t = 1.0f;
    srand(7);
    for (int i = 0; i < 20000; i++) {
        float n[3] = { frand() * 2 - 1, frand() * 2 - 1, frand() * 2 - 1 };
        float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l < 1e-3f) continue;
        for (int k = 0; k < 3; k++) n[k] /= l;
        float t[4] = { -n[1], n[0], 0.0f, (i & 1) ? -1.0f : 1.0f };
        float tl = sqrtf(t[0] * t[0] + t[1] * t[1]);
        if (tl < 1e-3f) continue;
        t[0] /= tl; t[1] /= tl;
        float p[3] = { frand() * 100, frand() * 100, frand() * 100 }, uv[2] = { frand() * 4 - 2, frand() * 4 - 2 };
        GeoVertex v; geo_vertex_pack(&v, p, n, t, uv);
        float p2[3], n2[3], t2[4], uv2[2];
        geo_vertex_unpack(&v, p2, n2, t2, uv2);
        float dn = n[0] * n2[0] + n[1] * n2[1] + n[2] * n2[2], dt = t[0] * t2[0] + t[1] * t2[1] + t[2] * t2[2];
        if (dn < worst_n) worst_n = dn;
        if (dt < worst_t) worst_t = dt;
        CHECK(t2[3] == t[3], "tangent sign");
        CHECK(fabsf(uv2[0] - uv[0]) <= fabsf(uv[0]) * 0.001f + 1e-4f, "uv.x %f vs %f", uv2[0], uv[0]);
        CHECK(p2[0] == p[0] && p2[2] == p[2], "position");
    }
    CHECK(worst_n > 0.99999f, "normal worst dot %.7f", worst_n);
    CHECK(worst_t > 0.9999f, "tangent worst dot %.7f", worst_t);
    CHECK(sizeof(GeoVertex) == 24, "vertex size %d", (int)sizeof(GeoVertex));
    CHECK(geo_f16_pack(0.0f) == 0 && geo_f16_unpack(geo_f16_pack(1.0f)) == 1.0f && geo_f16_unpack(geo_f16_pack(-2.5f)) == -2.5f, "f16 exact values");
    CHECK(geo_f16_unpack(geo_f16_pack(1e9f)) > 6e4f, "f16 overflow is inf");
    printf("pack: worst normal dot %.7f, worst tangent dot %.7f\n", worst_n, worst_t);
}

// a made-up GPU: cost in ms from the dials in use, times how heavy the scene is right now
static float cost(const Planner *p, float scene) {
    const Scalability *s = &p->cur;
    float r = (0.5f + 0.5f * sc_eff_res(s)) * (1.0f + sc_eff_boost(s));
    return scene * (4.0f + 7.0f * r * r + 2.0f * (0.4f + 0.6f * sc_eff_ao_res(s)) + 2.0f * sc_eff_shadow_pages(s)
                    + 1.0f * sc_eff_probes(s) + 0.7f * sc_eff_geom(s) + 1.0f * sc_eff_veg(s) + 0.8f * sc_eff_ground(s) + 0.4f * sc_eff_decor(s) + 0.3f * sc_eff_air(s) + (sc_flag(sc_eff_detail(s)) ? 0.8f : 0.0f));
}

static int run_sim(int verbose, int *level_end) {
    Scalability top; sc_defaults(&top); top.sc_render_res_boost = 0.0f;
    Planner p; pl_init(&p, &top, 320, 240, 16.6f);
    FramePlan fp; pl_plan(&p, &fp);
    int level_at[8] = { 0 }, phase_end[8] = { 1500, 3000, 4500, 6000, 7500, 9000, 10500, 12000 };
    float scene[8] = { 1.0f, 1.0f, 1.5f, 1.5f, 1.0f, 1.0f, 0.6f, 0.6f };   // normal, heavy, normal, light
    int f = 0;
    for (int ph = 0; ph < 8; ph++) {
        for (; f < phase_end[ph]; f++) {
            float ms = cost(&p, scene[ph]) * (1.0f + 0.03f * (frand() - 0.5f));   // 3% noise
            pl_step(&p, ms, NULL, &fp);
        }
        level_at[ph] = fp.level;
        if (verbose) printf("  phase %d (scene x%.1f): level %3d%%  cost %.1f ms  ema %.1f  moves so far %d\n", ph, scene[ph], fp.level, cost(&p, scene[ph]), p.ema_ms, p.moves);
    }
    CHECK(level_at[2] < level_at[1], "a heavier scene must lower the level (%d -> %d)", level_at[1], level_at[2]);
    // (a dial with big steps, like the detail taps, can leave the level a little under where it was: the planner will not raise a dial that its last measured cost says would not fit)
    CHECK(level_at[5] >= level_at[1] - 20, "after the heavy scene the level must come back (was %d, now %d)", level_at[1], level_at[5]);
    CHECK(level_at[7] > level_at[5], "a light scene must raise it further (%d -> %d)", level_at[5], level_at[7]);
    *level_end = fp.level;
    return p.moves;
}

static void test_planner(void) {
    srand(1);
    {   // the detail dial: two taps at the ceiling, one at its floor, and the light list carries it to the shader
        Scalability sc; sc_defaults(&sc);
        Planner pd; FramePlan fd;
        pl_init(&pd, &sc, 320, 240, 16.6f);
        pl_plan(&pd, &fd);
        CHECK(fd.detail_taps == 2, "detail taps at the ceiling: %d", fd.detail_taps);
        pd.cur.sc_render_tex_detail = 0.5f;
        pl_plan(&pd, &fd);
        CHECK(fd.detail_taps == 1, "detail taps at the floor: %d", fd.detail_taps);
    }
    int l1, l2;
    int m1 = run_sim(1, &l1);
    srand(1);
    int m2 = run_sim(0, &l2);
    CHECK(m1 == m2 && l1 == l2, "same inputs must give the same decisions (%d vs %d moves)", m1, m2);   // deterministic

    // steady state under budget: nothing moves at all
    Scalability top; sc_defaults(&top); top.sc_render_res_boost = 0.0f;
    Planner p; pl_init(&p, &top, 320, 240, 16.6f);
    FramePlan fp;
    for (int i = 0; i < 3000; i++) pl_step(&p, 9.0f, NULL, &fp);
    CHECK(p.moves == 0 && fp.level == 100, "an easy scene keeps everything on (moves %d, level %d)", p.moves, fp.level);

    // always too heavy: it drops to the floor, and no further
    for (int i = 0; i < 5000; i++) pl_step(&p, 40.0f, NULL, &fp);
    CHECK(fp.internal_w == 160 && fp.internal_h == 120, "floor is half resolution (got %dx%d)", fp.internal_w, fp.internal_h);
    CHECK(fp.level < 50, "level at the floor: %d", fp.level);

    // after a steady heavy scene, at most a handful of moves in the final 3000 frames (no flicker)
    Planner q; pl_init(&q, &top, 320, 240, 16.6f);
    for (int i = 0; i < 6000; i++) pl_step(&q, cost(&q, 1.5f), NULL, &fp);
    int before = q.moves;
    for (int i = 0; i < 3000; i++) pl_step(&q, cost(&q, 1.5f), NULL, &fp);
    CHECK(q.moves - before <= 2, "settled scene moved %d dials in 3000 frames", q.moves - before);
    // spare GPU time: the resolution climbs above the base, stays within 2x, settles, and is the first thing given back when the scene gets heavy
    Scalability tb; sc_defaults(&tb);
    Planner b; pl_init(&b, &tb, 320, 240, 16.6f);
    CHECK(b.cur.sc_render_res_boost == 0.0f, "starts at the base resolution");
    for (int i = 0; i < 6000; i++) pl_step(&b, cost(&b, 0.4f), NULL, &fp);
    int bw = fp.internal_w;
    CHECK(bw > 320 && bw <= 640 && fp.level == 100, "light scene: resolution above base (got %dx%d, level %d)", fp.internal_w, fp.internal_h, fp.level);
    int bm = b.moves;
    for (int i = 0; i < 3000; i++) pl_step(&b, cost(&b, 0.4f), NULL, &fp);
    CHECK(b.moves - bm <= 2 && cost(&b, 0.4f) < 16.6f * 1.05f, "the boosted resolution settles (%d moves, %.1f ms)", b.moves - bm, cost(&b, 0.4f));
    for (int i = 0; i < 3000; i++) pl_step(&b, cost(&b, 1.5f), NULL, &fp);
    CHECK(fp.internal_w <= 320 + 2, "a heavy scene gives the extra resolution back first (%dx%d)", fp.internal_w, fp.internal_h);
    // fixed levels: 1 is the lowest dials, 9 the ceiling (boost included), the planner does not touch them, 0 hands them back
    FramePlan f1, f5, f9;
    Planner m; pl_init(&m, &tb, 320, 240, 16.6f);
    pl_set_manual(&m, 1); for (int i = 0; i < 600; i++) pl_step(&m, 30.0f, NULL, &f1);
    pl_set_manual(&m, 5); pl_step(&m, 1.0f, NULL, &f5);
    pl_set_manual(&m, 9); for (int i = 0; i < 600; i++) pl_step(&m, 30.0f, NULL, &f9);
    CHECK(f1.internal_w == 160 && f1.level < 30, "quality 1 is the floor (%dx%d, level %d)", f1.internal_w, f1.internal_h, f1.level);
    CHECK(f1.internal_w < f5.internal_w && f5.internal_w < f9.internal_w, "quality grows the resolution (%d %d %d)", f1.internal_w, f5.internal_w, f9.internal_w);
    CHECK(f9.level == 100 && f9.internal_w == 640 && m.moves == 0, "quality 9 is the ceiling and a fixed level never moves a dial (%dx%d, %d moves)", f9.internal_w, f9.internal_h, m.moves);
    pl_set_manual(&m, 0); for (int i = 0; i < 3000; i++) pl_step(&m, cost(&m, 1.5f), NULL, &f9);
    CHECK(m.moves > 0 && f9.internal_w < 640, "auto takes over again (%d moves)", m.moves);

    // a model out of view: the shadow and probe dials cost nothing, so they stay at the ceiling while the other dials take the load (and nothing flickers)
    {
        Scalability tt; sc_defaults(&tt); tt.sc_render_res_boost = 0.0f;
        Planner h; pl_init(&h, &tt, 320, 240, 16.6f);
        FramePlan hf; ViewStats none = { 0 }, some = { 5000 };
        for (int i = 0; i < 4000; i++) { float c = 1.5f * (4.0f + 7.0f * (0.5f + 0.5f * sc_eff_res(&h.cur)) * (0.5f + 0.5f * sc_eff_res(&h.cur)) + 2.0f * sc_eff_geom(&h.cur)); pl_step(&h, c, &none, &hf); }
        CHECK(h.cur.sc_render_shadow_pages == tt.sc_render_shadow_pages && h.cur.sc_render_light_probes == tt.sc_render_light_probes, "hidden props: their dials stay at the ceiling");
        CHECK(h.cur.sc_render_geom < tt.sc_render_geom || h.cur.sc_render_res < tt.sc_render_res, "hidden props: the other dials took the load");
        for (int i = 0; i < 3000; i++) pl_step(&h, cost(&h, 1.5f), &some, &hf);
        CHECK(h.cur.sc_render_shadow_pages < tt.sc_render_shadow_pages || h.cur.sc_render_light_probes < tt.sc_render_light_probes, "props back in view: the dials are dropped as usual");
    }
    // last resort: every dial at its floor and still over budget -> AO is switched off; it returns once the load is gone
    {
        Scalability tt; sc_defaults(&tt);
        Planner h; pl_init(&h, &tt, 320, 240, 16.6f);
        FramePlan hf; pl_plan(&h, &hf);
        CHECK(hf.ao, "last resort: AO starts on");
        for (int i = 0; i < 6000; i++) pl_step(&h, 60.0f, NULL, &hf);
        CHECK(h.shed && !hf.ao, "last resort: AO is off when nothing else is left to lower");
        for (int i = 0; i < 1500; i++) pl_step(&h, 4.0f, NULL, &hf);
        CHECK(!h.shed && hf.ao, "last resort: AO is back after the load is gone");
        pl_set_manual(&h, 1); for (int i = 0; i < 10; i++) pl_step(&h, 60.0f, NULL, &hf);
        CHECK(!h.shed, "last resort: a manual level never sheds");
    }
    printf("planner: light scene settled at %dx%d, then a heavy one at %dx%d (level %d%%)\n", bw, bw * 3 / 4, fp.internal_w, fp.internal_h, fp.level);
    printf("planner: steady heavy scene settled at level %d%% (%.1f ms of 16.6), %d moves in the last 3000 frames\n",
           fp.level, cost(&q, 1.5f), q.moves - before);
}

static void test_terrain(void) {
    GeoVertex *v = NULL;
    uint32_t *idx = NULL;
    int cells = 64, n = cells + 1;
    geo_gen_terrain(&v, &idx, cells, 512.0f);
    CHECK(vec_len(v) == n * n && vec_len(idx) == cells * cells * 6, "sizes %d %d", vec_len(v), vec_len(idx));
    int bad_idx = 0, bad_wind = 0, bad_n = 0;
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < vec_len(idx); i++) if (idx[i] >= (uint32_t)vec_len(v)) bad_idx++;
    for (int i = 0; i + 2 < vec_len(idx); i += 3) {         // counter-clockwise seen from +y: the geometric normal points up
        const float *a = v[idx[i]].p, *b = v[idx[i + 1]].p, *c = v[idx[i + 2]].p;
        float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        if (u[2] * w[0] - u[0] * w[2] <= 0.0f) bad_wind++;   // the y component of u x w
    }
    for (int i = 0; i < vec_len(v); i++) {
        float p[3], nn[3], t[4], uv[2];
        geo_vertex_unpack(&v[i], p, nn, t, uv);
        if (p[1] < lo) lo = p[1];
        if (p[1] > hi) hi = p[1];
        if (nn[1] <= 0.0f || fabsf(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2] - 1.0f) > 1e-3f) bad_n++;
        if (fabsf(p[1] - geo_terrain_height(p[0], p[2])) > 1e-4f) bad_n++;
    }
    CHECK(!bad_idx && !bad_wind && !bad_n, "terrain: %d bad indices, %d wrong windings, %d bad normals/heights", bad_idx, bad_wind, bad_n);
    CHECK(hi - lo > 30.0f && hi - lo < 400.0f, "relief %.1f m", hi - lo);
    CHECK(geo_terrain_height(10.0f, 20.0f) == geo_terrain_height(10.0f, 20.0f), "deterministic");
    printf("terrain: %d verts, heights %.1f .. %.1f m\n", vec_len(v), lo, hi);
    vec_free(v);
    vec_free(idx);
}

static void test_chunks(void) {
    // the quadtree without a frustum tiles the whole world exactly, finer near the camera
    GeoChunk *c = NULL;
    float cam[3] = { 100.0f, 80.0f, -300.0f };
    geo_terrain_select(&c, cam, NULL, 3.2f);
    double area = 0.0;
    float smin = 1e9f, smax = 0.0f;
    for (int i = 0; i < vec_len(c); i++) { area += (double)c[i].size * c[i].size; if (c[i].size < smin) smin = c[i].size; if (c[i].size > smax) smax = c[i].size; }
    CHECK(fabs(area - (double)GEO_WORLD * GEO_WORLD) < 1.0, "chunks cover %.0f of %.0f m2", area, (double)GEO_WORLD * GEO_WORLD);
    CHECK(smin == GEO_LEAF && smax > smin * 8.0f, "sizes %.0f .. %.0f", smin, smax);
    CHECK(vec_len(c) > 20 && vec_len(c) < 1500, "%d chunks", vec_len(c));
    int all = vec_len(c);
    // with a frustum: fewer, and every chunk it keeps is in front of the camera
    mat4 vp = m4_mul(m4_perspective(60.0f, 4.0f / 3.0f, 0.5f, 6000.0f), m4_look_at(v3(cam[0], cam[1], cam[2]), v3(100.0f, 40.0f, -900.0f), v3(0, 1, 0)));
    geo_terrain_select(&c, cam, vp.m, 3.2f);
    CHECK(vec_len(c) < all && vec_len(c) > 4, "frustum: %d of %d chunks", vec_len(c), all);
    for (int i = 0; i < vec_len(c); i++) CHECK(c[i].z < cam[2] + c[i].size, "a chunk behind the camera is kept");
    printf("chunks: %d without a frustum, %d with, sizes %.0f..%.0f m\n", all, vec_len(c), smin, smax);
    vec_free(c);
    GeoVertex *v = NULL;
    uint32_t *idx = NULL;
    geo_gen_chunk(&v, &idx, GEO_CHUNK_CELLS);
    int n = GEO_CHUNK_CELLS + 3, skirt = 0;
    CHECK(vec_len(v) == n * n && vec_len(idx) == (n - 1) * (n - 1) * 6, "chunk sizes");
    for (int i = 0; i < vec_len(v); i++) if (v[i].p[1] > 0.5f) skirt++;
    CHECK(skirt == n * n - (n - 2) * (n - 2), "skirt vertices %d", skirt);
    for (int i = 0; i < vec_len(idx); i++) if (idx[i] >= (uint32_t)vec_len(v)) { CHECK(0, "chunk index out of range"); break; }
    vec_free(v);
    vec_free(idx);
    uint16_t *hm = (uint16_t *)malloc((size_t)GEO_HM * GEO_HM * 2);
    geo_terrain_bake(hm);
    int lo = 65535, hi = 0;
    for (int i = 0; i < GEO_HM * GEO_HM; i++) { if (hm[i] < lo) lo = hm[i]; if (hm[i] > hi) hi = hm[i]; }
    CHECK(lo > 0 && hi < 65535 && hi > lo, "height texture range %d..%d (it must fit the 16 bits without clamping)", lo, hi);
    float h = GEO_HMIN + GEO_HRANGE * (float)hm[1000 * GEO_HM + 1500] / 65535.0f;
    float x = -GEO_WORLD * 0.5f + 1500.5f * GEO_WORLD / GEO_HM, z = -GEO_WORLD * 0.5f + 1000.5f * GEO_WORLD / GEO_HM;
    CHECK(fabsf(h - geo_terrain_height(x, z)) < 0.01f, "texel height %.3f vs %.3f", h, geo_terrain_height(x, z));
    printf("heights: %.1f .. %.1f m in the %dx%d texture\n", GEO_HMIN + GEO_HRANGE * lo / 65535.0f, GEO_HMIN + GEO_HRANGE * hi / 65535.0f, GEO_HM, GEO_HM);
    free(hm);
}

static GeoVertex *grid_mesh(int n, float amp, uint32_t **idx, uint32_t *ni, uint32_t *nv) {    // an n x n grid of quads, bumpy, counter-clockwise from above
    GeoVertex *v = (GeoVertex *)malloc(sizeof *v * (size_t)(n + 1) * (size_t)(n + 1));
    *idx = (uint32_t *)malloc(sizeof **idx * (size_t)n * (size_t)n * 6);
    *nv = (uint32_t)((n + 1) * (n + 1));
    for (int j = 0; j <= n; j++)
        for (int i = 0; i <= n; i++) {
            float p[3] = { (float)i / (float)n, amp * sinf(7.0f * (float)i / (float)n) * cosf(5.0f * (float)j / (float)n), (float)j / (float)n }, nn[3] = { 0, 1, 0 }, t[4] = { 1, 0, 0, 1 }, uv[2] = { 0, 0 };
            geo_vertex_pack(&v[j * (n + 1) + i], p, nn, t, uv);
        }
    uint32_t *o = *idx;
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++) {
            uint32_t a = (uint32_t)(j * (n + 1) + i), b = a + 1, c = a + (uint32_t)n + 1, d = c + 1;
            *o++ = a; *o++ = c; *o++ = b; *o++ = b; *o++ = c; *o++ = d;
        }
    *ni = (uint32_t)(o - *idx);
    return v;
}

static void test_cluster(void) {
    uint32_t *idx, ni, nv;
    GeoVertex *v = grid_mesh(64, 0.05f, &idx, &ni, &nv);                 // 8192 triangles
    int ncl;
    uint32_t *orig = (uint32_t *)malloc(sizeof *orig * ni);
    memcpy(orig, idx, sizeof *orig * ni);
    GeoCluster *cl = geo_cluster_build(v, idx, ni, &ncl);
    CHECK(ncl == 8192 / GEO_CLUSTER_TRIS, "cluster count %d", ncl);
    uint32_t covered = 0;
    bool in_range = true;
    for (int i = 0; i < ncl; i++) { covered += cl[i].count; in_range &= cl[i].count <= GEO_CLUSTER_TRIS * 3; }
    CHECK(covered == ni && in_range, "the clusters cover every index once (%u of %u)", covered, ni);
    // the same set of triangles, only in another order
    uint64_t sum_a = 0, sum_b = 0;
    for (uint32_t t = 0; t < ni / 3; t++) {
        sum_a += (uint64_t)orig[t * 3] * 31 + orig[t * 3 + 1] * 17 + orig[t * 3 + 2];
        sum_b += (uint64_t)idx[t * 3] * 31 + idx[t * 3 + 1] * 17 + idx[t * 3 + 2];
    }
    CHECK(sum_a == sum_b, "reordering keeps the triangles");
    float rsum = 0;
    for (int i = 0; i < ncl; i++) rsum += cl[i].r;
    CHECK(rsum / (float)ncl < 0.2f, "the clusters are compact (mean radius %.2f of a 1 x 1 mesh)", rsum / (float)ncl);
    // culling: a camera far above sees the tops (all drawn); one far below sees none (a gently bumpy sheet turns its back); a view of the left quarter draws about a quarter
    GeoRun runs[512];
    uint32_t tris = 0;
    float above[3] = { 0.5f, 50.0f, 0.5f }, below[3] = { 0.5f, -50.0f, 0.5f };
    int nr = geo_cluster_cull(cl, ncl, NULL, above, runs, 512, &tris);
    CHECK(tris == ni / 3 && nr >= 1, "from above all %u triangles show (%u)", ni / 3, tris);
    nr = geo_cluster_cull(cl, ncl, NULL, below, runs, 512, &tris);
    CHECK(tris == 0 && nr == 0, "from below none shows (%u)", tris);
    // a clip matrix that is the identity: the view is the cube -1..1, so the mesh (0..1) is inside, and a shifted copy (x + 3) is not
    mat4 id = m4_identity();
    nr = geo_cluster_cull(cl, ncl, id.m, NULL, runs, 512, &tris);
    CHECK(tris == ni / 3, "inside the clip cube: all (%u)", tris);
    mat4 sh = m4_trs(v3(3.0f, 0, 0), v3(0, 0, 0), v3(1, 1, 1));
    nr = geo_cluster_cull(cl, ncl, sh.m, NULL, runs, 512, &tris);
    CHECK(tris == 0, "outside the clip cube: none (%u)", tris);
    mat4 half = m4_trs(v3(0.5f, 0, 0), v3(0, 0, 0), v3(1, 1, 1));         // x in 0.5 .. 1.5 clips to 0.5 .. 1: about half of the mesh
    nr = geo_cluster_cull(cl, ncl, half.m, NULL, runs, 512, &tris);
    CHECK(tris > ni / 3 / 3 && tris < ni / 3 * 3 / 4 + 400, "half in view: %u of %u", tris, ni / 3);
    (void)nr;
    // simplification: coarser cells, fewer triangles, never an index out of range, error under the cell
    uint32_t prev = ni / 3;
    float org[3] = { 0, -0.1f, 0 };
    for (int l = 1; l <= 4; l++) {
        GeoVertex *sv; uint32_t snv, *sidx;
        uint32_t sni = geo_simplify_grid(v, nv, idx, ni, 0.01f * (float)(1 << l), org, &sv, &snv, &sidx);
        bool ok = sni > 0 && sni / 3 < prev;
        for (uint32_t i = 0; i < sni; i++) ok &= sidx[i] < snv;
        CHECK(ok, "simplified at level %d: %u triangles (was %u)", l, sni / 3, prev);
        prev = sni / 3;
        free(sv); free(sidx);
    }
    printf("clusters: %d clusters of up to %d triangles, 8192 triangles down to %u at the coarsest of 4 steps\n", ncl, GEO_CLUSTER_TRIS, prev);
    free(cl); free(orig); free(v); free(idx);
}

static void test_streamed(void) {                                        // a 4096-texel file: the world doubles, and a window tile is the file's texels at the same place
    enum { N = 4096 };
    static uint16_t px[N * N];
    for (int j = 0; j < N; j++) for (int i = 0; i < N; i++) px[j * N + i] = (uint16_t)((i * 16) & 0xffff);          // a sawtooth along x (period 4096 texels = the whole file): the x of a texel
    geo_terrain_set_heightmap(px, N);
    CHECK(geo_terrain_streamed() && geo_terrain_world() == 8192.0f, "streamed: world %.0f m", geo_terrain_world());
    // the window texel t covers x = 2 t - 2048 .. : the CPU height at its center must be the tile's value there (the file's texel centers are the same place)
    uint16_t tile[GEO_TILE * GEO_TILE];
    int bad = 0;
    int origins[4][2] = { { 0, 0 }, { 640, 128 }, { -64, 1024 }, { 3000, -2000 } };
    for (int o = 0; o < 4; o++) {
        geo_terrain_tile(origins[o][0], origins[o][1], tile);
        for (int j = 0; j < GEO_TILE; j += 13)
            for (int i = 0; i < GEO_TILE; i += 7) {
                float x = 2.0f * (float)(origins[o][0] + i) - 2048.0f + 1.0f, z = 2.0f * (float)(origins[o][1] + j) - 2048.0f + 1.0f;
                float w = geo_terrain_height(x, z), h = GEO_HMIN + (float)tile[j * GEO_TILE + i] / 65535.0f * GEO_HRANGE;
                if (fabsf(h - w) > 0.03f) bad++;
            }
    }
    CHECK(bad == 0, "window tiles agree with the CPU heights (%d off)", bad);
    GeoChunk *ch = NULL;
    float cam[3] = { 3000.0f, 100.0f, 0.0f };
    geo_terrain_select(&ch, cam, NULL, 3.2f);
    int far_ok = 0;
    for (int i = 0; i < vec_len(ch); i++) if (ch[i].x > cam[0] + 2500.0f || ch[i].x + ch[i].size < cam[0] - 2500.0f) far_ok = 1;
    CHECK(vec_len(ch) > 0 && far_ok, "streamed: the far world is there too (%d chunks)", vec_len(ch));
    static uint16_t coarse[GEO_HM * GEO_HM];
    geo_terrain_coarse(coarse);
    CHECK(fabsf((float)coarse[100] - 3208.0f) < 2.0f, "coarse: a block mean (%d)", coarse[100]);
    vec_free(ch);
    geo_terrain_set_heightmap(NULL, 0);
    CHECK(!geo_terrain_streamed() && geo_terrain_world() == GEO_WORLD, "back to the 4 km world");
}

static void test_heightmap(void) {                                       // a file's heights stand in for the noise, and the baked texture agrees with them
    enum { N = 256 };
    static uint16_t px[N * N];
    for (int j = 0; j < N; j++) for (int i = 0; i < N; i++) px[j * N + i] = (uint16_t)(i * 256);           // a ramp along x: 0 .. 65280
    float noise = geo_terrain_height(100.0f, 100.0f);
    geo_terrain_set_heightmap(px, N);
    float west = geo_terrain_height(-GEO_WORLD * 0.49f, 0.0f), east = geo_terrain_height(GEO_WORLD * 0.49f, 0.0f), mid = geo_terrain_height(0.0f, 0.0f);
    CHECK(geo_terrain_has_heightmap() == N && west < east && fabsf(mid - (GEO_HMIN + 0.5f * GEO_HRANGE)) < 4.0f, "ramp: %.1f .. %.1f, middle %.1f", west, east, mid);
    CHECK(fabsf(geo_terrain_height(0.0f, 0.0f) - geo_terrain_height(0.0f, 1500.0f)) < 1e-3f, "the ramp is flat along z");
    static uint16_t baked[GEO_HM * GEO_HM];
    geo_terrain_bake(baked);
    float t = GEO_WORLD / (float)GEO_HM;
    int bad = 0;
    for (int i = 0; i < GEO_HM; i += 97) {
        float h = GEO_HMIN + (float)baked[1000 * GEO_HM + i] / 65535.0f * GEO_HRANGE, w = geo_terrain_height(-GEO_WORLD * 0.5f + ((float)i + 0.5f) * t, -GEO_WORLD * 0.5f + 1000.5f * t);
        if (fabsf(h - w) > 0.02f) bad++;
    }
    CHECK(bad == 0, "the baked texture matches the CPU heights (%d off)", bad);
    geo_terrain_set_heightmap(NULL, 0);
    CHECK(geo_terrain_has_heightmap() == 0 && geo_terrain_height(100.0f, 100.0f) == noise, "back to the noise");
}

// a river: its water never rises on the way down, its bed lies under it, dry land stands beside it, and without it the ground is what it was
static void test_river(void) {
    static const float C[][2] = { { 510, 522 }, { 556, 518 }, { 606, 518 }, { 654, 518 }, { 700, 530 }, { 736, 518 }, { 772, 508 }, { 790, 506 } };
    const float before = geo_terrain_height(650.0f, 516.0f), away = geo_terrain_height(0.0f, 0.0f);
    int n = geo_river_add(C, 8, 1.6f, 3.2f, -2.0f), up = 0, dry_bed = 0, wet_bank = 0;
    const GeoRiverPt *p = geo_river_points();
    CHECK(n > 200 && geo_river_count() == n, "a course of some 280 m: %d points", n);
    for (int i = 0; i < n; i++) {
        if (i && p[i].y > p[i - 1].y + 1e-3f) up++;
        if (p[i].y < -1.9f) continue;
        if (geo_terrain_height(p[i].x, p[i].z) > p[i].y - 0.05f) dry_bed++;
        for (int s = -1; s <= 1; s += 2) { float o = (float)s * (p[i].w + 2.5f), x = p[i].x - p[i].dz * o, z = p[i].z + p[i].dx * o; GeoRiverPt r; if (geo_river_dist(x, z, &r) > 2.0f && geo_terrain_height(x, z) < r.y) wet_bank++; }
    }
    CHECK(up == 0, "the water runs uphill at %d points", up);
    CHECK(dry_bed == 0, "the bed is above the water at %d points", dry_bed);
    CHECK(wet_bank < n / 25, "the banks lie under the water at %d places of %d", wet_bank, 2 * n);
    CHECK(p[n - 1].y == -2.0f, "it ends at the lake's level: %f", (double)p[n - 1].y);
    CHECK(geo_terrain_height(0.0f, 0.0f) == away, "the ground far from it changed");
    geo_river_show(0); CHECK(geo_terrain_height(650.0f, 516.0f) == before, "hidden, the ground is the old one"); geo_river_show(1);
    printf("river: %d m, from %.1f m down to %.1f\n", n, (double)p[0].y, (double)p[n - 1].y);
    geo_river_clear();
}
int main(void) {
    test_scal();
    test_pack();
    test_planner();
    test_terrain();
    test_river();
    test_chunks();
    test_cluster();
    test_heightmap();
    test_streamed();
    printf(fails ? "%d FAILED\n" : "all tests passed\n", fails);
    return fails ? 1 : 0;
}
