// map.c: a drawing of the world for whoever builds it (part of demo.c)
// the ticket `map`: the land from above, north up (north: -z), lit from the north west
static bool wy_map(const char *path, float cx, float cz, float side) {
    enum { M = 1024 }; uint8_t *o = (uint8_t *)SDL_malloc(M * M * 3); if (!o) return false; const float t = side / (float)M;
    for (int k = 0; k < M; k++) for (int i = 0; i < M; i++) {
        const float x = cx + ((float)i + 0.5f - M * 0.5f) * t, z = cz + ((float)k + 0.5f - M * 0.5f) * t, e = fmaxf(t, 2.0f), h = geo_terrain_height(x, z), gx = (geo_terrain_height(x + e, z) - geo_terrain_height(x - e, z)) / (2.0f * e), gz = (geo_terrain_height(x, z + e) - geo_terrain_height(x, z - e)) / (2.0f * e), sl = sqrtf(gx * gx + gz * gz), w = vg_smooth(0.52f, 0.57f, fl_wood(x, z)) * (h > 0.4f && h < 48.0f && sl < 1.0f ? 1.0f : 0.0f);
        float c[3] = { 0.42f, 0.55f, 0.27f }; const float R[4][3] = { { 0.55f, 0.50f, 0.45f }, { 0.16f, 0.34f, 0.15f }, { 0.95f, 0.95f, 0.97f }, { 0.80f, 0.72f, 0.50f } };
        const float k4[4] = { vg_smooth(0.6f, 0.9f, sl), w, vg_smooth(55.0f, 75.0f, h) * (1.0f - vg_smooth(0.8f, 1.4f, sl)), h < 1.2f ? 1.0f : 0.0f }; for (int q = 0; q < 4; q++) for (int m = 0; m < 3; m++) c[m] += (R[q][m] - c[m]) * k4[q];
        const float l = fminf(fmaxf(0.75f + 0.55f * (gx + gz) / sqrtf(1.0f + sl * sl), 0.25f), 1.35f); for (int m = 0; m < 3; m++) c[m] *= l;
        { const float b = geo_burnt(x, z), m_ = wo.moor * (h > 1.2f && h < 60.0f ? 1.0f : 0.0f) * vg_smooth(0.40f, 0.58f, vg_vnoise(x * 0.012f, z * 0.012f, 3u)); for (int m = 0; m < 3; m++) { static const float A[3] = { 0.26f, 0.24f, 0.23f }, H[3] = { 0.48f, 0.34f, 0.40f }; c[m] += (H[m] * l - c[m]) * 0.8f * m_; c[m] += (A[m] * l - c[m]) * b; } }
        if (h < -2.0f) { const float d = fminf((-2.0f - h) / 14.0f, 1.0f); c[0] = 0.30f - 0.22f * d; c[1] = 0.58f - 0.30f * d; c[2] = 0.66f - 0.20f * d; }
        { GeoRiverPt q; if (geo_river_dist(x, z, &q) < 0.4f * t && (q.lava || q.pond == GEO_POND_LAVA)) { c[0] = 1.0f; c[1] = 0.45f; c[2] = 0.10f; } else if (geo_river_dist(x, z, NULL) < 0.4f * t) { c[0] = 0.25f; c[1] = 0.55f; c[2] = 0.75f; } }
        if (fabsf(geo_way_dist(x, z, GEO_ROAD, NULL)) < fmaxf(1.4f, 0.8f * t)) { c[0] = 0.86f; c[1] = 0.70f; c[2] = 0.40f; } else if (t < 1.6f && fabsf(geo_way_dist(x, z, GEO_TRAIL, NULL)) < 0.7f * t) { c[0] = 0.62f; c[1] = 0.52f; c[2] = 0.30f; }
        for (int m = 0; m < 3; m++) o[(k * M + i) * 3 + m] = (uint8_t)(255.0f * fminf(fmaxf(c[m], 0.0f), 1.0f));
    }
    for (int q = 0; q < wy_nthing; q++) { const WyThing *g = &wy_thing[q]; const int a = (int)((g->x - cx) / t + M * 0.5f), b = (int)((g->z - cz) / t + M * 0.5f), r = (int)(6.0f / t) + 1;
        for (int k = b - r; k <= b + r; k++) for (int i = a - r; i <= a + r; i++) if (i >= 0 && k >= 0 && i < M && k < M && wy_from(g, cx + ((float)i + 0.5f - M * 0.5f) * t, cz + ((float)k + 0.5f - M * 0.5f) * t) < 0.3f * t) { uint8_t *p = &o[(k * M + i) * 3]; const bool big = wy_big(g->name); p[0] = big ? 170 : 60; p[1] = big ? 40 : 45; p[2] = big ? 30 : 40; } }
    int n = 0; unsigned char *png = stbi_write_png_to_mem(o, M * 3, M, M, 3, &n); bool ok = false; if (png) { FILE *f = fopen(path, "wb"); if (f) { ok = fwrite(png, 1, (size_t)n, f) == (size_t)n; fclose(f); } free(png); } SDL_free(o); return ok;
}
