// rock.c: a rock made in code (no asset): an icosphere (1280 triangles) pushed out by a little noise and cut by a few random planes, so it has the flat
// broken faces of stone, its base flattened (it sits sunk in the ground). Flat shaded (each triangle its own 3 vertices), radius about 1, base at y = -0.4.
// It gets the same LOD chain as a model's mesh (geo__build_lods in gltf.c). The GPU scatters copies of it over the terrain (shaders/scatter.comp).

static float rock__hash3(int x, int y, int z, uint32_t seed) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2246822519u + seed * 3266489917u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xffffffu) / 16777215.0f;
}

static float rock__noise(float x, float y, float z, uint32_t seed) {               // value noise, smooth, 0..1
    int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z);
    float fx = x - (float)ix, fy = y - (float)iy, fz = z - (float)iz;
    fx = fx * fx * (3.0f - 2.0f * fx); fy = fy * fy * (3.0f - 2.0f * fy); fz = fz * fz * (3.0f - 2.0f * fz);
    float c[8];
    for (int k = 0; k < 8; k++) c[k] = rock__hash3(ix + (k & 1), iy + ((k >> 1) & 1), iz + (k >> 2), seed);
    float x0 = c[0] + (c[1] - c[0]) * fx, x1 = c[2] + (c[3] - c[2]) * fx, x2 = c[4] + (c[5] - c[4]) * fx, x3 = c[6] + (c[7] - c[6]) * fx;
    float y0 = x0 + (x1 - x0) * fy, y1 = x2 + (x3 - x2) * fy;
    return y0 + (y1 - y0) * fz;
}

bool geo_rock_build(GeoProp *out, SDL_GPUDevice *dev, uint32_t seed) {
    memset(out, 0, sizeof *out);
    // the icosahedron, then 3 rounds of splitting each triangle in 4 (the new points pushed out to the sphere)
    const float t = 1.618034f;
    float base[12][3] = { { -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t }, { 0, -1, -t }, { 0, 1, -t }, { t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 } };
    static const int faces[20][3] = { { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 },
                                      { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 } };
    int nt = 20;
    float (*tri)[3][3] = (float (*)[3][3])malloc(sizeof *tri * 20 * 64);
    if (!tri) return false;
    for (int f = 0; f < 20; f++)
        for (int k = 0; k < 3; k++) {
            float *p = base[faces[f][k]], l = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            for (int c = 0; c < 3; c++) tri[f][k][c] = p[c] / l;
        }
    for (int round = 0; round < 3; round++) {
        for (int f = nt - 1; f >= 0; f--) {                               // (backwards: triangle f's 4 children go to 4f .. 4f + 3, never over one not split yet)
            float a[3], b[3], c[3], ab[3], bc[3], ca[3];
            memcpy(a, tri[f][0], sizeof a); memcpy(b, tri[f][1], sizeof b); memcpy(c, tri[f][2], sizeof c);
            for (int i = 0; i < 3; i++) { ab[i] = a[i] + b[i]; bc[i] = b[i] + c[i]; ca[i] = c[i] + a[i]; }
            float la = sqrtf(ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2]), lb = sqrtf(bc[0] * bc[0] + bc[1] * bc[1] + bc[2] * bc[2]), lc = sqrtf(ca[0] * ca[0] + ca[1] * ca[1] + ca[2] * ca[2]);
            for (int i = 0; i < 3; i++) { ab[i] /= la; bc[i] /= lb; ca[i] /= lc; }
            float (*o)[3][3] = &tri[f * 4];
            memcpy(o[0][0], a, sizeof a);  memcpy(o[0][1], ab, sizeof a); memcpy(o[0][2], ca, sizeof a);
            memcpy(o[1][0], ab, sizeof a); memcpy(o[1][1], b, sizeof a);  memcpy(o[1][2], bc, sizeof a);
            memcpy(o[2][0], ca, sizeof a); memcpy(o[2][1], bc, sizeof a); memcpy(o[2][2], c, sizeof a);
            memcpy(o[3][0], ab, sizeof a); memcpy(o[3][1], bc, sizeof a); memcpy(o[3][2], ca, sizeof a);
        }
        nt *= 4;
    }
    // the cutting planes: random directions (not straight down: the base is cut flat below), each at 0.6 .. 0.85 of the radius
    float pl[7][4];
    for (int k = 0; k < 7; k++) {
        float u = rock__hash3(k, 1, 2, seed) * 6.2831853f, w = rock__hash3(k, 3, 4, seed) * 1.4f - 0.5f;
        pl[k][0] = cosf(u) * cosf(w); pl[k][1] = sinf(w); pl[k][2] = sinf(u) * cosf(w);
        pl[k][3] = 0.6f + 0.25f * rock__hash3(k, 5, 6, seed);
    }
    for (int f = 0; f < nt; f++)
        for (int k = 0; k < 3; k++) {
            float *p = tri[f][k];
            float r = 0.82f + 0.3f * rock__noise(p[0] * 1.7f + 10.0f, p[1] * 1.7f + 10.0f, p[2] * 1.7f + 10.0f, seed) + 0.08f * rock__noise(p[0] * 5.0f, p[1] * 5.0f, p[2] * 5.0f, seed + 7u);
            for (int c = 0; c < 3; c++) p[c] *= r;
            for (int j = 0; j < 7; j++) {
                float d = p[0] * pl[j][0] + p[1] * pl[j][1] + p[2] * pl[j][2];
                if (d > pl[j][3]) for (int c = 0; c < 3; c++) p[c] -= pl[j][c] * (d - pl[j][3]);
            }
            p[1] *= 0.8f;                                                 // (rocks are a little lower than wide)
            if (p[1] < -0.4f) p[1] = -0.4f;
        }
    // flat shading: 3 vertices per triangle with the face's normal
    uint32_t nv = (uint32_t)nt * 3;
    GeoVertex *v = (GeoVertex *)malloc(sizeof *v * nv);
    uint32_t *idx = (uint32_t *)malloc(sizeof *idx * nv);
    if (!v || !idx) { free(tri); free(v); free(idx); return false; }
    uint32_t ni = 0;
    for (int f = 0; f < nt; f++) {
        float *a = tri[f][0], *b = tri[f][1], *c = tri[f][2];
        float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l < 1e-9f) continue;                                          // (a triangle squashed flat by two cuts)
        for (int i = 0; i < 3; i++) n[i] /= l;
        if (n[0] * a[0] + n[1] * a[1] + n[2] * a[2] < 0.0f) { float *s = b; b = c; c = s; for (int i = 0; i < 3; i++) n[i] = -n[i]; }   // (counter-clockwise outward)
        float *q[3] = { a, b, c };
        float tg[4] = { 1, 0, 0, 1 };
        if (fabsf(n[0]) > 0.9f) { tg[0] = 0; tg[2] = 1; }
        for (int k = 0; k < 3; k++) {
            float uv[2] = { q[k][0] * 0.5f + 0.5f, q[k][2] * 0.5f + 0.5f };
            geo_vertex_pack(&v[ni], q[k], n, tg, uv);
            idx[ni] = ni;
            ni++;
        }
    }
    free(tri);
    geo__build_lods(out, dev, v, ni, idx, ni);
    free(v); free(idx);
    if (!out->nlod) return false;
    out->color[0] = 0.2f; out->color[1] = 0.19f; out->color[2] = 0.17f; out->color[3] = 1.0f;       // (darker than a grey: the ground's rock is)
    out->rough = 0.9f; out->metal = 0.0f; out->layer = -1; out->lscale = 1.0f;
    float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    memcpy(out->model, id, sizeof id);
    out->bmin[0] = out->bmin[2] = -1.2f; out->bmin[1] = -0.4f; out->bmax[0] = out->bmax[1] = out->bmax[2] = 1.2f;
    return true;
}
