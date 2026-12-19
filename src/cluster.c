// cluster.c: virtual geometry for props, the cheap way. A mesh is cut into clusters of up to GEO_CLUSTER_TRIS triangles that sit together in space (sorted along a
// Morton curve), each with a bounding sphere and a normal cone, so the renderer can drop the ones outside the view or turning their backs; and it gets a chain of coarser
// copies (vertex clustering on a grid: every vertex in a grid cell becomes one), chosen per mesh by the size of the error on the screen. SDL-free: tests/test.c builds it.
#include <stdint.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "cluster.h"

static uint32_t geo__part3(uint32_t x) {                          // 10 bits spread to every third bit
    x &= 0x3ff;
    x = (x | (x << 16)) & 0x030000ff;
    x = (x | (x << 8)) & 0x0300f00f;
    x = (x | (x << 4)) & 0x030c30c3;
    x = (x | (x << 2)) & 0x09249249;
    return x;
}

typedef struct GeoSortTri { uint32_t key; uint32_t tri; } GeoSortTri;
static int geo__cmp_tri(const void *a, const void *b) {
    uint32_t x = ((const GeoSortTri *)a)->key, y = ((const GeoSortTri *)b)->key;
    if (x != y) return x < y ? -1 : 1;
    uint32_t i = ((const GeoSortTri *)a)->tri, j = ((const GeoSortTri *)b)->tri;
    return i < j ? -1 : i > j;
}

// idx (ni indices, whole triangles) is put in cluster order in place. Returns the clusters (malloc'ed: free it) and their count in *n_out.
GeoCluster *geo_cluster_build(const GeoVertex *v, uint32_t *idx, uint32_t ni, int *n_out) {
    uint32_t nt = ni / 3;
    *n_out = 0;
    if (nt == 0) return NULL;
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (uint32_t i = 0; i < ni; i++)
        for (int c = 0; c < 3; c++) { float p = v[idx[i]].p[c]; if (p < lo[c]) lo[c] = p; if (p > hi[c]) hi[c] = p; }
    float ext = fmaxf(hi[0] - lo[0], fmaxf(hi[1] - lo[1], hi[2] - lo[2]));        // (one scale for the three axes: a flat mesh does not get its thin side stretched into noise)
    GeoSortTri *st = (GeoSortTri *)malloc(sizeof *st * nt);
    uint32_t *copy = (uint32_t *)malloc(sizeof *copy * ni);
    int ncl = (int)((nt + GEO_CLUSTER_TRIS - 1) / GEO_CLUSTER_TRIS);
    GeoCluster *cl = (GeoCluster *)calloc((size_t)ncl, sizeof *cl);
    if (!st || !copy || !cl) { free(st); free(copy); free(cl); return NULL; }
    for (uint32_t t = 0; t < nt; t++) {
        uint32_t q[3];
        for (int c = 0; c < 3; c++) {
            float s = 0.0f;
            for (int k = 0; k < 3; k++) s += v[idx[t * 3 + k]].p[c];
            float f = ext > 1e-12f ? (s / 3.0f - lo[c]) / ext : 0.0f;
            q[c] = (uint32_t)(f * 1023.0f);
        }
        st[t].key = geo__part3(q[0]) | (geo__part3(q[1]) << 1) | (geo__part3(q[2]) << 2);
        st[t].tri = t;
    }
    qsort(st, nt, sizeof *st, geo__cmp_tri);
    for (uint32_t t = 0; t < nt; t++) memcpy(&copy[t * 3], &idx[st[t].tri * 3], 3 * sizeof *copy);
    memcpy(idx, copy, sizeof *copy * ni);
    free(st);
    free(copy);
    for (int k = 0; k < ncl; k++) {
        GeoCluster *c = &cl[k];
        uint32_t t0 = (uint32_t)k * GEO_CLUSTER_TRIS, t1 = t0 + GEO_CLUSTER_TRIS < nt ? t0 + GEO_CLUSTER_TRIS : nt;
        c->first = t0 * 3;
        c->count = (t1 - t0) * 3;
        float bl[3] = { 1e30f, 1e30f, 1e30f }, bh[3] = { -1e30f, -1e30f, -1e30f }, sum[3] = { 0, 0, 0 };
        for (uint32_t i = c->first; i < c->first + c->count; i++)
            for (int a = 0; a < 3; a++) { float p = v[idx[i]].p[a]; if (p < bl[a]) bl[a] = p; if (p > bh[a]) bh[a] = p; }
        for (int a = 0; a < 3; a++) c->c[a] = 0.5f * (bl[a] + bh[a]);
        float r2 = 0.0f;
        for (uint32_t i = c->first; i < c->first + c->count; i++) {
            float d2 = 0.0f;
            for (int a = 0; a < 3; a++) { float d = v[idx[i]].p[a] - c->c[a]; d2 += d * d; }
            if (d2 > r2) r2 = d2;
        }
        c->r = sqrtf(r2);
        // the normal cone: the unit face normals (the winding is counter-clockwise outward), their mean, and the widest angle to it
        float nrm[GEO_CLUSTER_TRIS][3];
        int nn = 0;
        for (uint32_t t = t0; t < t1; t++) {
            const float *p0 = v[idx[t * 3]].p, *p1 = v[idx[t * 3 + 1]].p, *p2 = v[idx[t * 3 + 2]].p;
            float e1[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] }, e2[3] = { p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2] };
            float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
            float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (l < 1e-20f) continue;                                           // (a sliver has no side)
            for (int a = 0; a < 3; a++) { n[a] /= l; sum[a] += n[a]; nrm[nn][a] = n[a]; }
            nn++;
        }
        float sl = sqrtf(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
        c->cut = 2.0f;                                                          // (2: never culled by its back)
        if (nn > 0 && sl > 1e-6f) {
            for (int a = 0; a < 3; a++) c->axis[a] = sum[a] / sl;
            float mind = 1.0f;
            for (int i = 0; i < nn; i++) { float d = nrm[i][0] * c->axis[0] + nrm[i][1] * c->axis[1] + nrm[i][2] * c->axis[2]; if (d < mind) mind = d; }
            if (mind > 0.1f) c->cut = sqrtf(1.0f - mind * mind);                // sin of the widest angle: seen from straight behind the axis the whole cluster faces away
        }
    }
    *n_out = ncl;
    return cl;
}

// vertex clustering: the vertices of one grid cell (size cell) become one vertex (the mean position and normal; the uv and tangent of the first). Triangles that
// fall into fewer than 3 cells go away. Returns the new triangle indices count (the arrays are malloc'ed: the caller frees them).
uint32_t geo_simplify_grid(const GeoVertex *v, uint32_t nv, const uint32_t *idx, uint32_t ni, float cell, const float org[3], GeoVertex **ov, uint32_t *onv, uint32_t **oidx) {
    *ov = NULL; *oidx = NULL; *onv = 0;
    uint32_t cap = 1;
    while (cap < nv * 2 + 16) cap <<= 1;
    int64_t *keys = (int64_t *)malloc(sizeof *keys * cap);
    uint32_t *vals = (uint32_t *)malloc(sizeof *vals * cap);
    uint32_t *remap = (uint32_t *)malloc(sizeof *remap * nv);
    float *acc = (float *)calloc((size_t)nv * 7, sizeof *acc);          // per new vertex: position sum (3), normal sum (3), count
    uint32_t *first = (uint32_t *)malloc(sizeof *first * nv);
    uint32_t *oi = (uint32_t *)malloc(sizeof *oi * ni);
    if (!keys || !vals || !remap || !acc || !first || !oi) { free(keys); free(vals); free(remap); free(acc); free(first); free(oi); return 0; }
    for (uint32_t i = 0; i < cap; i++) keys[i] = -1;
    uint32_t nn = 0;
    for (uint32_t i = 0; i < nv; i++) {
        int64_t cx = (int64_t)floorf((v[i].p[0] - org[0]) / cell), cy = (int64_t)floorf((v[i].p[1] - org[1]) / cell), cz = (int64_t)floorf((v[i].p[2] - org[2]) / cell);
        int64_t key = (cx & 0x1fffff) | ((cy & 0x1fffff) << 21) | ((cz & 0x1fffff) << 42);
        uint32_t h = (uint32_t)((uint64_t)key * 0x9E3779B97F4A7C15ull >> 40) & (cap - 1);
        while (keys[h] >= 0 && keys[h] != key) h = (h + 1) & (cap - 1);
        if (keys[h] < 0) { keys[h] = key; vals[h] = nn; first[nn] = i; nn++; }
        uint32_t id = vals[h];
        remap[i] = id;
        float p[3], n[3], t[4], uv[2];
        geo_vertex_unpack(&v[i], p, n, t, uv);
        float *a = &acc[id * 7];
        for (int c = 0; c < 3; c++) { a[c] += p[c]; a[3 + c] += n[c]; }
        a[6] += 1.0f;
    }
    GeoVertex *nvv = (GeoVertex *)malloc(sizeof *nvv * nn);
    if (!nvv) { free(keys); free(vals); free(remap); free(acc); free(first); free(oi); return 0; }
    for (uint32_t i = 0; i < nn; i++) {
        float p[3], n[3], t[4], uv[2];
        geo_vertex_unpack(&v[first[i]], p, n, t, uv);                       // (the first one's tangent and uv)
        const float *a = &acc[i * 7];
        for (int c = 0; c < 3; c++) p[c] = a[c] / a[6];
        float l = sqrtf(a[3] * a[3] + a[4] * a[4] + a[5] * a[5]);
        if (l > 1e-8f) for (int c = 0; c < 3; c++) n[c] = a[3 + c] / l;
        geo_vertex_pack(&nvv[i], p, n, t, uv);
    }
    uint32_t no = 0;
    for (uint32_t i = 0; i + 2 < ni; i += 3) {
        uint32_t a = remap[idx[i]], b = remap[idx[i + 1]], c = remap[idx[i + 2]];
        if (a == b || b == c || a == c) continue;
        oi[no++] = a; oi[no++] = b; oi[no++] = c;
    }
    free(keys); free(vals); free(remap); free(acc); free(first);
    *ov = nvv; *onv = nn; *oidx = oi;
    return no;
}

// the 6 planes of a clip matrix (column-major, depth 0..1), normalized, pointing inside: a point p is inside plane k when dot(pl[k].xyz, p) + pl[k].w >= 0
void geo_clip_planes(const float *m, float pl[6][4]) {
    for (int k = 0; k < 6; k++) {                                           // row r of m is m[r], m[4 + r], m[8 + r], m[12 + r]
        int row = k >> 1;
        float s = (k & 1) ? -1.0f : 1.0f;
        for (int c = 0; c < 4; c++) pl[k][c] = m[c * 4 + 3] + s * m[c * 4 + row];
        if (k == 4) for (int c = 0; c < 4; c++) pl[k][c] = m[c * 4 + 2];                 // depth 0..1: the near plane is z >= 0
        if (k == 5) for (int c = 0; c < 4; c++) pl[k][c] = m[c * 4 + 3] - m[c * 4 + 2];
        float l = sqrtf(pl[k][0] * pl[k][0] + pl[k][1] * pl[k][1] + pl[k][2] * pl[k][2]);
        if (l > 1e-12f) for (int c = 0; c < 4; c++) pl[k][c] /= l;
    }
}

// which clusters draw: those whose sphere is inside the 6 planes (a clip matrix, local space in, may be NULL for none) and that do not turn their back on cam (local space,
// may be NULL). The visible ones are merged into runs: out[k] = first index, then count, at most max_runs. Returns the number of runs; *tris gets the triangles in them.
int geo_cluster_cull(const GeoCluster *cl, int ncl, const float *clip, const float cam[3], GeoRun *out, int max_runs, uint32_t *tris) {
    float pl[6][4];
    if (clip) geo_clip_planes(clip, pl);
    int n = 0;
    uint32_t total = 0;
    for (int i = 0; i < ncl; i++) {
        const GeoCluster *c = &cl[i];
        bool vis = true;
        if (clip)
            for (int k = 0; k < 6 && vis; k++)
                if (pl[k][0] * c->c[0] + pl[k][1] * c->c[1] + pl[k][2] * c->c[2] + pl[k][3] < -c->r) vis = false;
        if (vis && cam && c->cut < 1.5f) {
            float d[3] = { c->c[0] - cam[0], c->c[1] - cam[1], c->c[2] - cam[2] };
            float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dist > c->r * 1.01f && (d[0] * c->axis[0] + d[1] * c->axis[1] + d[2] * c->axis[2]) >= (c->cut + 1.05f * c->r / dist) * dist) vis = false;
        }
        if (!vis) continue;
        total += c->count;
        if (n > 0 && out[n - 1].first + out[n - 1].count == c->first) out[n - 1].count += c->count;
        else if (n < max_runs) { out[n].first = c->first; out[n].count = c->count; n++; }
        else { out[n - 1].count = c->first + c->count - out[n - 1].first; }       // (out of runs: the last one swallows the rest; draws a little more, never less)
    }
    *tris = total / 3;
    return n;
}
