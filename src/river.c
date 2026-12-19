// river.c: the rivers' water (part of gpu.c). Where they run and how the ground makes room for them is in terrain.c; here are the ribbon of water (a strip along each course, a row of vertices every
// metre, wider than the bed so that the ground cuts it off at the real edge), and a map of how far every place is from the water, for the ground's paint (vt_bake.frag).
#define RV_ROW 13
typedef struct RvVert { float p[4], r[4], d[2]; } RvVert;            // p: place, w: metres from the spring; r: metres across, half the width, how steep, white water carried along; d: the way it runs
// the courses of the noise world: found on a map of its valleys, one from the hills behind the eastern shore, one through the glade
static const float RV_EAST[][2] = { { 394, 378 }, { 416, 400 }, { 434, 432 }, { 450, 464 }, { 474, 508 }, { 510, 522 }, { 556, 518 }, { 606, 518 }, { 654, 518 }, { 700, 530 }, { 736, 518 }, { 772, 508 }, { 790, 506 } };
static const float RV_GLADE[][2] = { { 985, -300 }, { 1002, -278 }, { 1014, -258 }, { 1030, -236 }, { 1048, -216 }, { 1074, -214 }, { 1096, -208 }, { 1120, -206 }, { 1142, -194 }, { 1160, -186 }, { 1184, -180 }, { 1204, -178 } };
// over the edge of a cliff north of the box, 70 m down, and through a short meadow into the lake
static const float RV_CLIFF[][2] = { { -58, 258 }, { -52, 276 }, { -44, 295 }, { -37, 311 }, { -32, 322 }, { -26, 337 }, { -21, 350 }, { -21, 366 }, { -18, 384 }, { -8, 402 }, { -11, 420 }, { -12, 438 }, { -12, 456 }, { -11, 470 } };
static void rv_rivers(void) {
    float ox, oz; const bool moved = geo_land_moved(&ox, &oz);
    geo_river_clear();
    if (!moved) {
    geo_river_add(RV_EAST, (int)(sizeof RV_EAST / sizeof RV_EAST[0]), 1.6f, 3.2f, -2.0f);
    geo_river_add(RV_GLADE, (int)(sizeof RV_GLADE / sizeof RV_GLADE[0]), 1.0f, 1.8f, -2.0f);
    geo_river_add(RV_CLIFF, (int)(sizeof RV_CLIFF / sizeof RV_CLIFF[0]), 1.9f, 2.6f, -2.0f);
    }
    for (int i = 0; i < wo.nriver; i++) geo_river_add((const float (*)[2])wo.river[i].p, wo.river[i].n, wo.river[i].w0, wo.river[i].w1, -2.0f);      // the ones the world asks for
    if (geo_volcano()[3] > 0.0f) for (int k = 0; k < 5; k++) {      // lava: over the lip of the crater and down, each stream its own way
        const float *q = geo_volcano(); float p[16][2]; static const float LV[5][2] = { { 0.6f, 0.90f }, { 2.7f, 0.62f }, { 4.6f, 0.45f }, { 1.15f, 0.55f }, { 0.05f, 0.35f } }; const float a0 = LV[k][0], len = LV[k][1]; const int first = geo_river_count(); int n = 0;
        for (int i = 0; i < 16; i++) { const float t = (float)i / 15.0f, r = q[5] * 0.95f + (q[2] * len - q[5]) * t, a = a0 + 0.55f * t * (vg_h01(vg_hash(9900u + (uint32_t)k)) - 0.5f) + 0.10f * sinf(t * 9.0f + (float)k); p[n][0] = q[0] + r * cosf(a); p[n][1] = q[1] + r * sinf(a); n++; }
        geo_river_add((const float (*)[2])p, n, 1.9f, 3.4f - 0.4f * (float)k, fmaxf(geo_terrain_height(p[n - 1][0], p[n - 1][1]) - 0.4f, -1.5f)); geo_river_lava(first);
    }
    // the brooks that the rain has made (tools/erode.c): "RIV1", how many, and of each its points, half its width at both ends, the points
    const size_t at0 = r__ero ? 8 + (size_t)geo_erosion_side() * (size_t)geo_erosion_side() * 3 : 0; const uint8_t *q = r__ero ? r__ero + at0 : NULL, *end = r__ero ? r__ero + r__ero_n : NULL; int many = 0;
    if (!q || end - q < 8 || memcmp(q, "RIV1", 4)) return;
    memcpy(&many, q + 4, 4); q += 8;
    for (int i = 0; i < many; i++) {
        int n = 0; float w[2]; static float p[400][2]; if (end - q < 12) break;
        memcpy(&n, q, 4); memcpy(w, q + 4, 8); q += 12; if (n < 2 || n > 400 || end - q < n * 8) break;
        memcpy(p, q, (size_t)n * 8); q += n * 8; for (int k = 0; k < n; k++) { p[k][0] -= ox; p[k][1] -= oz; }
        bool free_ = true; for (int k = 0; k < n && free_; k += 2) for (int j = 0; j < geo_river_count() && free_; j += 6) { const GeoRiverPt *o = &geo_river_points()[j]; free_ = (o->x - p[k][0]) * (o->x - p[k][0]) + (o->z - p[k][1]) * (o->z - p[k][1]) > 45.0f * 45.0f; }
        for (int k = 0; k < n && free_; k++) free_ = geo_rain(p[k][0], p[k][1]) > 0.6f || geo_terrain_height(p[k][0], p[k][1]) < 0.5f;      // (where the land is not worn there is no bed for it)
        if (free_) geo_river_add((const float (*)[2])p, n, w[0], w[1], -2.0f);
    }
}
static void rv_courses(void) { geo_pond_clear(); rv_rivers(); wo_ponds(); wo_caves(); wo_halls(); }
static void rv_free(R *r) {
    River *v = r->river;
    if (!v) return;
    if (v->vb) SDL_ReleaseGPUBuffer(r->dev, v->vb);
    if (v->map) SDL_ReleaseGPUTexture(r->dev, v->map);
    if (v->spray) SDL_ReleaseGPUGraphicsPipeline(r->dev, v->spray);
    if (v->pipe) SDL_ReleaseGPUGraphicsPipeline(r->dev, v->pipe);
    SDL_free(v); r->river = NULL;
}
static SDL_GPUGraphicsPipeline *rv_pipe(R *r) {
    SDL_GPUGraphicsPipeline *p = NULL;
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = r__shader(r->dev, SDL_GPU_SHADERSTAGE_VERTEX, river_vert_spv, sizeof river_vert_spv, river_vert_msl, sizeof river_vert_msl, 1, 0);
    SDL_GPUShader *fs = r__shader(r->dev, SDL_GPU_SHADERSTAGE_FRAGMENT, river_frag_spv, sizeof river_frag_spv, river_frag_msl, sizeof river_frag_msl, 2, 4);
    SDL_GPUColorTargetDescription ct[2]; SDL_zero(ct);
    ct[0].format = R_SCENE_FMT; ct[1].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_GPUVertexBufferDescription vb; SDL_zero(vb); vb.pitch = sizeof(RvVert); vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    const SDL_GPUVertexAttribute at[3] = { { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0 }, { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16 }, { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 32 } };
    SDL_GPUGraphicsPipelineCreateInfo pi; SDL_zero(pi);
    pi.vertex_input_state.vertex_buffer_descriptions = &vb; pi.vertex_input_state.num_vertex_buffers = 1; pi.vertex_input_state.vertex_attributes = at; pi.vertex_input_state.num_vertex_attributes = 3;
    pi.vertex_shader = vs; pi.fragment_shader = fs; pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.depth_stencil_state.enable_depth_test = true; pi.depth_stencil_state.enable_depth_write = true; pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    pi.target_info.color_target_descriptions = ct; pi.target_info.num_color_targets = 2; pi.target_info.has_depth_stencil_target = true; pi.target_info.depth_stencil_format = r->depth_fmt;
    if (vs && fs) p = SDL_CreateGPUGraphicsPipeline(r->dev, &pi);
    if (vs) SDL_ReleaseGPUShader(r->dev, vs);
    if (fs) SDL_ReleaseGPUShader(r->dev, fs);
#endif
    if (!p) SDL_Log("gpu2: no rivers (%s)", SDL_GetError());
    return p;
}
// the falls: every stretch that is steep enough to be white, with its foot and its height
static void rv_falls(River *v, const GeoRiverPt *q, int n) {
    v->nfall = 0;
    for (int i = 1; i < n; i++) {
        if (q[i].start || q[i].slope < 0.22f || q[i].y < -1.9f) continue;
        int b = i; float top = q[i].slope; while (b + 1 < n && !q[b + 1].start && q[b + 1].slope >= fmaxf(0.22f, 0.36f * top) && q[b + 1].y > -1.98f) { b++; top = fmaxf(top, q[b].slope); }      // (a ledge ends it)
        const float H = q[i - 1].y - q[b].y;
        if (H > 0.45f && v->nfall < RV_FALLS) {
            float *f = v->fall[v->nfall++]; const float l = sqrtf((q[b].x - q[i].x) * (q[b].x - q[i].x) + (q[b].z - q[i].z) * (q[b].z - q[i].z)) + 1e-3f;
            f[0] = q[b].x + (H > 9.0f ? q[b].dx * 1.0f : 0.0f); f[1] = q[b].y + 0.05f; f[2] = q[b].z + (H > 9.0f ? q[b].dz * 1.0f : 0.0f); f[3] = H; f[4] = l > 1.0f ? (q[b].x - q[i].x) / l : q[b].dx; f[5] = l > 1.0f ? (q[b].z - q[i].z) / l : q[b].dz; f[6] = q[b].w; f[7] = l;
        }
        i = b;
    }
}
// how high the ground's mesh stands at a place: flat triangles with corners 2 m apart (terrain.vert)
static float rv_mesh(float x, float z) {
    const float cx = floorf(x * 0.5f) * 2.0f, cz = floorf(z * 0.5f) * 2.0f, fx = (x - cx) * 0.5f, fz = (z - cz) * 0.5f;
    const float a = geo_terrain_height(cx, cz), b = geo_terrain_height(cx + 2.0f, cz), d = geo_terrain_height(cx, cz + 2.0f), e = geo_terrain_height(cx + 2.0f, cz + 2.0f);
    const float m = fx + fz < 1.0f ? a + (b - a) * fx + (d - a) * fz : e + (d - e) * (1.0f - fx) + (b - e) * (1.0f - fz);
    // (and near the camera the ground is a softer one, src/ground.c gd_corner: the higher of the two)
    float s = 0.0f; for (int i = 0; i < 9; i++) { const float w[3] = { 0.25f, 0.5f, 0.25f }; s += w[i % 3] * w[i / 3] * geo_terrain_height(x + (float)(i % 3 - 1) * 1.6f, z + (float)(i / 3 - 1) * 1.6f); }
    return fmaxf(m, s + 0.03f);
}
static void rv_draw(const R *r, SDL_GPURenderPass *pass, const r_view *v) {      // the stretches in view
    const River *q = r->river; const float *m = v->view_proj;
    for (int i = 0; i < q->nseg; i++) {
        const float *s = &q->seg[i].x; const float dx = s[0] - v->cam_pos[0], dz = s[2] - v->cam_pos[2]; bool in = q->seg[i].n > 0 && dx * dx + dz * dz < 1300.0f * 1300.0f;
        for (int p = 0; p < 4 && in; p++) { float a[4], l = 0.0f; for (int c = 0; c < 4; c++) { a[c] = m[c * 4 + 3] + (p & 1 ? -1.0f : 1.0f) * m[c * 4 + (p >> 1)]; if (c < 3) l += a[c] * a[c]; } in = a[0] * s[0] + a[1] * s[1] + a[2] * s[2] + a[3] > -s[3] * sqrtf(l); }
        if (in) SDL_DrawGPUPrimitives(pass, q->seg[i].n, 1, q->seg[i].first, 0);
    }
}
// the ponds' water: level sheets of squares, a little wider than the hole. r: the distance to the edge, -1 - the kind in the place of the width (river.frag). w NULL: how many vertices at most
static Uint32 rv_ponds(River *v, RvVert *w, Uint32 k) {
    Uint32 most = 0;
    for (int q = 0; q < geo_pond_count(); q++) {
        const GeoPond *p = geo_pond_get(q); const float c = fmaxf(1.0f, p->r / 14.0f); const int n = (int)ceilf(p->r * 1.7f / c) + 1; most += (Uint32)(4 * n * n * 6); if (!w || v->nseg >= RV_SEGS) continue;
        v->seg[v->nseg].first = k; v->seg[v->nseg].n = 0; v->seg[v->nseg].x = p->x; v->seg[v->nseg].y = p->y; v->seg[v->nseg].z = p->z; v->seg[v->nseg].r = p->r * 1.8f; v->nseg++;
        for (int b = -n; b < n; b++) for (int a = -n; a < n; a++) {
            RvVert o[4]; bool in = false;
            for (int e = 0; e < 4; e++) {
                const float x = p->x + c * (float)(a + (e & 1)), z = p->z + c * (float)(b + (e >> 1)); int at = -1; const float d = geo_pond_dist(x, z, &at); in |= at == q && d < 0.6f;
                o[e] = (RvVert){ { x, p->y - 0.25f * fmaxf(fminf(d - 0.6f, 2.0f), 0.0f), z, (float)q }, { d, -1.0f - (float)p->kind, 0.0f, 0.0f }, { 0.0f, 0.0f } };      // (its outer edge dives into the bank)
            }
            if (in) { w[k++] = o[0]; w[k++] = o[2]; w[k++] = o[1]; w[k++] = o[1]; w[k++] = o[2]; w[k++] = o[3]; }
        }
    }
    return w ? k : most;
}
static void rv_init(R *r) {
    const int n = geo_river_count(); const GeoRiverPt *q = geo_river_points();
    if ((n < 4 && !geo_pond_count()) || geo_terrain_has_heightmap()) return;
    River *v = r->river = (River *)SDL_calloc(1, sizeof *v);
    RvVert *w = v ? (RvVert *)SDL_malloc(((size_t)n * (RV_ROW - 1) * 6 + (size_t)rv_ponds(NULL, NULL, 0)) * sizeof *w) : NULL;
    uint8_t *m = (uint8_t *)SDL_malloc((size_t)GEO_HM * GEO_HM * 2);
    if (!w || !m) { SDL_free(w); SDL_free(m); return; }
    rv_falls(v, q, n);
    float foam = 0.0f; Uint32 k = 0; RvVert row[2][RV_ROW];
    for (int i = 0; i < n; i++) {
        const GeoRiverPt *p = &q[i];
        if (p->start) foam = 0.0f;
        const float white = fminf(fmaxf((p->slope - 0.10f) / 0.45f, 0.0f), 1.0f) * fminf(fmaxf((p->y + 1.95f) / 0.8f, 0.0f), 1.0f);
        if (p->lava) foam = -1.0f; else foam = fmaxf(white, foam * expf(-GEO_RIVER_STEP / 3.2f));     // (what a fall has whipped up drifts on into the pool under it)
        for (int c = 0; c < RV_ROW; c++) {
            float t = ((float)c / (float)(RV_ROW - 1) * 2.0f - 1.0f) * (p->w + 1.6f);
            float y = p->y;                                             // (where it falls over a ledge the mesh cuts the corner: the water goes over the stone, not through it)
            const float px = p->x - p->dz * t, pz = p->z + p->dx * t, k = fminf(fmaxf((p->slope - 0.05f) / 0.15f, 0.0f), 1.0f);
            if (fabsf(t) >= p->w && k > 0.0f && p->slope < 1.5f) { const float g = rv_mesh(px, pz) - 0.10f; y += (g - y) * k; }      // (its edges go into the bank: a clean shore down a slope)
            else if (fabsf(t) < p->w && p->slope > 0.05f) { float g = -1e9f; for (int e = -1; e <= 1; e++) g = fmaxf(g, rv_mesh(px + p->dx * 0.45f * (float)e, pz + p->dz * 0.45f * (float)e)); y = fmaxf(y, fminf(g + 0.13f, y + 1.5f)); }
            if (fabsf(t) > p->w) y -= 0.5f * (fabsf(t) - p->w) / 1.6f * fminf((fabsf(t) - p->w) / 1.6f, 1.0f);      // (its outer edge dives into the bank: where the ground beside a pool lies low no sheet of water hangs in the air)
            if (p->lava && fabsf(t) > 0.8f * p->w) y -= 1.6f * (fabsf(t) - 0.8f * p->w) / (0.2f * p->w + 1.6f);      // (a tongue with round shoulders)
            RvVert a = { { px, y, pz, p->s }, { t, p->w, p->slope, foam }, { p->dx, p->dz } };
            row[0][c] = row[1][c]; row[1][c] = a;
        }
        if ((p->start || i % 48 == 0) && v->nseg < RV_SEGS) { v->seg[v->nseg].first = k; v->seg[v->nseg].n = 0; v->seg[v->nseg].x = p->x; v->seg[v->nseg].y = p->y; v->seg[v->nseg].z = p->z; v->seg[v->nseg].r = 4.0f; v->nseg++; }
        { float *s = &v->seg[v->nseg - 1].x; const float d = sqrtf((p->x - s[0]) * (p->x - s[0]) + (p->y - s[1]) * (p->y - s[1]) + (p->z - s[2]) * (p->z - s[2])) + p->w + 3.0f; if (d > s[3]) s[3] = d; }
        if (p->start || (p->y < -1.985f && q[i - 1].y < -1.985f)) continue;          // (in the lake: the lake's own water)
        for (int c = 0; c + 1 < RV_ROW; c++) { w[k++] = row[0][c]; w[k++] = row[1][c]; w[k++] = row[0][c + 1]; w[k++] = row[0][c + 1]; w[k++] = row[1][c]; w[k++] = row[1][c + 1]; }
    }
    k = rv_ponds(v, w, k);
    v->n = k; for (int i = 0; i < v->nseg; i++) v->seg[i].n = (i + 1 < v->nseg ? v->seg[i + 1].first : k) - v->seg[i].first;
    memset(m, 255, (size_t)GEO_HM * GEO_HM * 2); for (size_t i = 0; i < (size_t)GEO_HM * GEO_HM; i++) m[i * 2 + 1] = 0;      // (r: how far to the edge, g: a gravel bank)
    const float tx = GEO_WORLD / (float)GEO_HM; const int R_ = 6;
    for (int i = 0; i < n; i++) {
        int cx = (int)((q[i].x + GEO_WORLD * 0.5f) / tx), cz = (int)((q[i].z + GEO_WORLD * 0.5f) / tx);
        for (int b = -R_; b <= R_; b++) for (int a = -R_; a <= R_; a++) {
            int x = cx + a, z = cz + b; if (x < 0 || z < 0 || x >= GEO_HM || z >= GEO_HM || m[(z * GEO_HM + x) * 2] != 255) continue;
            const float wx = ((float)x + 0.5f) * tx - GEO_WORLD * 0.5f, wz = ((float)z + 0.5f) * tx - GEO_WORLD * 0.5f; float e = geo_river_dist(wx, wz, NULL), o = (e + 2.0f) / 8.0f; m[(z * GEO_HM + x) * 2 + 1] = (uint8_t)(255.0f * geo_river_bar(wx, wz));
            m[(z * GEO_HM + x) * 2] = (uint8_t)(o < 0.0f ? 0 : o > 254.0f / 255.0f ? 254 : (int)(o * 255.0f + 0.5f));
        }
    }
    for (int q = 0; q < geo_pond_count(); q++) {        // the ponds' banks: (g is a gravel bank by a river; the mud has its own paint, vt_bake.frag)
        const GeoPond *p = geo_pond_get(q); const int c = (int)((p->r * 1.7f + 10.0f) / tx), cx = (int)((p->x + GEO_WORLD * 0.5f) / tx), cz = (int)((p->z + GEO_WORLD * 0.5f) / tx);
        for (int z = cz - c; z <= cz + c; z++) for (int x = cx - c; x <= cx + c; x++) {
            if (x < 0 || z < 0 || x >= GEO_HM || z >= GEO_HM) continue;
            const float o = (geo_river_dist(((float)x + 0.5f) * tx - GEO_WORLD * 0.5f, ((float)z + 0.5f) * tx - GEO_WORLD * 0.5f, NULL) + 2.0f) / 8.0f; if (o < 1.0f) m[(z * GEO_HM + x) * 2] = (uint8_t)(o < 0.0f ? 0 : (int)(o * 254.0f));
        }
    }
    SDL_GPUBufferCreateInfo bi; SDL_zero(bi); bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX; bi.size = k * (Uint32)sizeof *w; v->vb = SDL_CreateGPUBuffer(r->dev, &bi);
    SDL_GPUTextureCreateInfo ti; SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D; ti.format = SDL_GPU_TEXTUREFORMAT_R8G8_UNORM; ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER; ti.width = ti.height = GEO_HM; ti.layer_count_or_depth = ti.num_levels = 1; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    v->map = SDL_CreateGPUTexture(r->dev, &ti);
    SDL_GPUTransferBufferCreateInfo tb; SDL_zero(tb); tb.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; tb.size = bi.size + GEO_HM * GEO_HM * 2;
    SDL_GPUTransferBuffer *t = SDL_CreateGPUTransferBuffer(r->dev, &tb);
    uint8_t *d = t ? (uint8_t *)SDL_MapGPUTransferBuffer(r->dev, t, false) : NULL;
    if (d && v->vb && v->map) {
        memcpy(d, m, (size_t)GEO_HM * GEO_HM * 2); memcpy(d + GEO_HM * GEO_HM * 2, w, bi.size);
        SDL_UnmapGPUTransferBuffer(r->dev, t);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->dev); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo s; SDL_zero(s); s.transfer_buffer = t; s.pixels_per_row = s.rows_per_layer = GEO_HM;
        SDL_GPUTextureRegion g; SDL_zero(g); g.texture = v->map; g.w = g.h = GEO_HM; g.d = 1;
        SDL_UploadToGPUTexture(cp, &s, &g, false);
        SDL_GPUTransferBufferLocation l = { t, GEO_HM * GEO_HM * 2 }; SDL_GPUBufferRegion b = { v->vb, 0, bi.size };
        SDL_UploadToGPUBuffer(cp, &l, &b, false);
        SDL_EndGPUCopyPass(cp); SDL_SubmitGPUCommandBuffer(cmd);
        v->pipe = r__pipe(r, P_RIVER);
    }
    if (t) SDL_ReleaseGPUTransferBuffer(r->dev, t);
    SDL_free(w); SDL_free(m);
    SDL_Log("gpu2: rivers: %d m, %u triangles", n, k / 3);
}
