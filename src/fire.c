// fire.c: what burns, smokes and steams (part of gpu.c). A list of places, made once from what people have built and from the world file; shaders/plume.vert makes the puffs, flames and sparks from the time alone.
// The nearest and biggest are drawn, the far ones first; fires also give light to the ground, the plants and the model (the frame's list of lights, without shadows).
enum { FR_SMOKE, FR_FIRE, FR_STEAM, FR_GEYSER, FR_ASH, FR_LAVA, FR_BEAM, FR_FISH, FR_GLOW };      // FR_GLOW: only light, from a stream of lava
#define FR_MOST 256
#define FR_DRAWN 24
typedef struct Fire { float x, y, z, size, strong, seed; int kind; bool hearth; } Fire;      // hearth: smoke from a house: more of it in the morning, in the evening and in winter
static float fr_noise(float x, int s) { const float i = floorf(x), f = x - i; const uint32_t k = (uint32_t)(int)i; const float a = vg_h01(vg_hash(k * 31u + (uint32_t)s * 977u)), b = vg_h01(vg_hash((k + 1u) * 31u + (uint32_t)s * 977u)); return a + (b - a) * f * f * (3.0f - 2.0f * f); }
static Fire fr_all[FR_MOST]; static int fr_n = -1;
static void fr_add(int kind, float x, float y, float z, float size, float strong, bool hearth) { if (fr_n < FR_MOST) { fr_all[fr_n] = (Fire){ x, y, z, size, strong, 0.0f, kind, hearth }; fr_all[fr_n].seed = kind == FR_GEYSER ? 0.0f : vg_h01(vg_hash(9700u + (uint32_t)fr_n)) * 50.0f; fr_n++; } }
static void fr_collect(R *r) {
    fr_n = 0; const Flora *f = r->flora;
    for (int i = 0; i < wy_nthing; i++) {
        const WyThing *t = &wy_thing[i]; const float c = cosf(t->yaw), s = sinf(t->yaw), h = vg_h01(vg_hash(9600u + (uint32_t)i));
        if (t->name == WT_FIRE) { fr_add(FR_FIRE, t->x, t->y + 0.12f, t->z, 0.62f * t->scale, 1.0f, false); continue; }
        if (t->name == WT_BRAZIER) { fr_add(FR_FIRE, t->x, t->y + 1.18f * t->scale, t->z, 0.40f * t->scale, 1.0f, false); continue; }
        if (t->name == WT_BEACON) { fr_add(FR_FIRE, t->x, wy_light[2], t->z, 1.7f, 1.0f, false); fr_add(FR_SMOKE, t->x, wy_light[2] + 2.6f, t->z, 1.3f, 1.0f, false); continue; }
        if (t->name == WT_LIGHT) { fr_add(FR_BEAM, t->x, wy_light[2], t->z, 1.0f, 1.0f, false); continue; }
        const bool house = (t->name >= WT_COTTAGE_A && t->name <= WT_COTTAGE_D) || (t->name >= WT_HALL && t->name <= WT_TIMBER_C); if (!house || h > 0.80f || !f) continue;
        const int p = f->thing[t->name]; if (p < 0) continue; const float *o = f->top[p]; fr_add(FR_SMOKE, t->x + (o[0] * c - o[2] * s) * t->scale, t->y + (o[1] + 0.05f) * t->scale, t->z + (o[0] * s + o[2] * c) * t->scale, 0.85f + 0.5f * h, 0.75f + 0.35f * h, true);
    }
    for (int i = 0; i < 4; i++) if (wo_cave_at[i][3] > 0.5f) fr_add(FR_FIRE, wo_cave_at[i][0], wo_cave_at[i][2] + 0.55f, wo_cave_at[i][1], 0.55f, 1.0f, false);
    for (int i = 0; i < wo_nhall; i++) {                        // the deep caves: a fire in each hall, off the hole in the roof; torches on the way in
        const float *q = wo_hall[i], *s = wo_shaft[i / 2]; const bool big = i % 2 == 0; fr_add(FR_FIRE, big ? 1.9f * q[0] - 0.9f * s[0] : q[0], q[2] + 0.45f, big ? 1.9f * q[1] - 0.9f * s[1] : q[1], big ? 0.95f : 0.65f, 1.0f, false);
    }
    if (wo_nhall) { const GeoCavePt *q = geo_cave_points(); for (int i = 2; i + 1 < geo_cave_count(); i++) if (q[i].h < 6.0f && !q[i].start && !q[i + 1].start && i % 4 == 0 && geo_terrain_height(q[i].x, q[i].z) > q[i].y + q[i].h + 2.0f) for (int k = 0; k < wo_nhall; k++) if (hypotf(q[i].x - wo_hall[k][0], q[i].z - wo_hall[k][1]) < 70.0f && fabsf(q[i].y - wo_hall[k][2]) < 11.0f && geo_cave_dist(q[i].x, q[i].z, NULL) < 0.0f) {
        const float dx = q[i + 1].x - q[i - 1].x, dz = q[i + 1].z - q[i - 1].z, l = sqrtf(dx * dx + dz * dz) + 1e-4f, e = (i & 4 ? 1.0f : -1.0f) * 0.72f * q[i].r; fr_add(FR_FIRE, q[i].x - dz / l * e, q[i].y + 1.7f, q[i].z + dx / l * e, 0.26f, 1.0f, false); break; } }
    for (int i = 0; i < geo_vent_count(); i++) { const GeoVent *v = geo_vent_get(i); fr_add(v->kind == GEO_VENT_GEYSER ? FR_GEYSER : FR_STEAM, v->x, v->y, v->z, v->size, 1.0f, false); if (v->kind == GEO_VENT_GEYSER) fr_add(FR_STEAM, v->x, v->y, v->z, 2.6f, 0.8f, false); }
    if (wo_arch[4] > 0.5f) for (int i = 0, n = 0; i < 40 && n < 4; i++) { const float a = 2.4f * (float)i, d = 11.0f + 0.7f * (float)i, x = wo_arch[0] + d * cosf(a), z = wo_arch[1] + d * sinf(a), h = geo_terrain_height(x, z); if (h > -5.0f) continue; fr_add(FR_FISH, x, fmaxf(0.5f * (h - 2.0f), h + 1.8f), z, 3.0f, 1.0f, false); n++; SDL_Log("gpu2: a shoal at %.0f %.0f, the bed %.1f m", (double)x, (double)z, (double)h); }      // shoals round the arch
    { float last[2] = { 1e9f, 1e9f }; const GeoRiverPt *p = geo_river_points(); for (int i = 0; i < geo_river_count(); i++) if (p[i].lava && hypotf(p[i].x - last[0], p[i].z - last[1]) > 9.0f) { last[0] = p[i].x; last[1] = p[i].z; fr_add(FR_GLOW, p[i].x, p[i].y + 0.6f, p[i].z, 1.0f, 1.0f, false); } }
    const float *q = geo_volcano(); if (q[3] > 0.0f) { fr_add(FR_ASH, q[0], q[4] + 4.0f, q[1], q[5] * 1.05f, 1.0f, false); for (int i = 0; i < 2; i++) fr_add(FR_LAVA, q[0], q[4] + 1.0f, q[1], q[5] * 1.1f, 1.0f, false); }
}
// how much a place gives now. sun_y: the sun's height
static float fr_now(const R *r, const Fire *f, float sun_y) {
    const r_weather *w = &r->weather; float k = f->strong;
    if (f->hearth) k *= fminf(1.0f, 0.42f + 0.45f * (1.0f - r__sstep(0.15f, 0.55f, sun_y)) + 0.5f * w->lying + 0.35f * w->bare);
    if (f->kind == FR_BEAM) return 1.0f - r__sstep(-0.06f, 0.10f, sun_y);
    if (f->kind == FR_FIRE && geo_terrain_height(f->x, f->z) < f->y + 2.0f) k *= 1.0f - 0.75f * w->rain;      // (none under a hill)
    return k;
}
// the fires' light, after the model's own lights: the nearest ones, as long as there is room
static void fr_lights(R *r, LtFrame *lf, const float cam[3], float sun_y) {
    if (fr_n < 0) return; const float t = (float)(r__ticks(r) % 3600000u) * 0.001f; int n = lf->counts[0]; bool used[FR_MOST] = { false };
    for (int k = 0; k < 8 && n < LT_MAX_LIGHTS; k++) {
        int best = -1; float bd = 1e18f; for (int i = 0; i < fr_n; i++) { const Fire *f = &fr_all[i]; if (used[i] || (f->kind != FR_FIRE && f->kind != FR_LAVA && f->kind != FR_GLOW)) continue; const float dx = f->x - cam[0], dy = f->y - cam[1], dz = f->z - cam[2], d = (dx * dx + dy * dy + dz * dz) / (f->size * f->size); if (d < bd) { bd = d; best = i; } }
        if (best < 0 || bd > 220.0f * 220.0f) break; const Fire *f = &fr_all[best]; used[best] = true;
        const float fl = 0.80f + 0.28f * fr_noise(t * 5.0f + f->seed, best) + 0.16f * fr_noise(t * 13.0f + f->seed, best + 3) - 0.2f, k2 = fr_now(r, f, sun_y) * fl * (f->kind == FR_LAVA ? 60.0f : f->kind == FR_GLOW ? 7.0f : 9.0f * f->size / 0.6f * (0.42f - 0.14f * r__sstep(-0.05f, 0.25f, sun_y)));
        lf->light_pos[n][0] = f->x; lf->light_pos[n][1] = f->y + 0.9f * f->size + 0.3f; lf->light_pos[n][2] = f->z; lf->light_pos[n][3] = f->kind == FR_GLOW ? 15.0f : f->kind == FR_LAVA ? 12.0f * f->size : 24.0f * f->size + 4.0f;
        lf->light_rgb[n][0] = 1.0f * k2; lf->light_rgb[n][1] = 0.42f * k2; lf->light_rgb[n][2] = 0.12f * k2; lf->light_rgb[n][3] = 0.0f; memset(lf->light_dir[n], 0, 16); lf->light_dir[n][3] = -1.0f; memset(lf->light_area[n], 0, 16); n++;
    }
    lf->counts[0] = n;
}
static SDL_GPUGraphicsPipeline *fr_pipe(R *r) {
#if R_HAVE_SHADERS
    return sm_pipe_of(r, r__shader(r->dev, SDL_GPU_SHADERSTAGE_VERTEX, plume_vert_spv, sizeof plume_vert_spv, plume_vert_msl, sizeof plume_vert_msl, 2, 2), r__shader(r->dev, SDL_GPU_SHADERSTAGE_FRAGMENT, plume_frag_spv, sizeof plume_frag_spv, plume_frag_msl, sizeof plume_frag_msl, 1, 0));
#else
    return NULL;
#endif
}
static void fr_draw(R *r, SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, const SmBlock *b, float decor, float sun_y) {
    if (fr_n <= 0 || r->hm_stream) return;
    sun_y = -r->sky_sun[1];                                     // (the sun's, not the moon's when that one is the light)
    if (!r->plume && !r->plume_bad) { r->plume = r__pipe(r, P_PLUME); r->plume_bad = !r->plume; }
    if (!r->plume) return;
    int at[FR_DRAWN], n = 0; float px[FR_DRAWN], far_[FR_DRAWN];
    for (int i = 0; i < fr_n; i++) {                            // the ones that look the biggest
        const Fire *f = &fr_all[i]; if (f->kind == FR_GLOW || (f->kind == FR_FISH && b->cam[1] > r->water.level)) continue; const float dx = f->x - b->cam[0], dy = f->y - b->cam[1], dz = f->z - b->cam[2], d = sqrtf(dx * dx + dy * dy + dz * dz), S = f->size * (f->kind == FR_SMOKE ? 9.0f : f->kind == FR_BEAM ? 40.0f : f->kind == FR_ASH ? 5.0f : f->kind == FR_FIRE ? 2.5f : 1.5f), p = S / (d + 0.1f) * b->rt[3]; if (p < 1.6f || (f->kind == FR_ASH ? 0.0f : d) > 2500.0f) continue;
        const float fwd[3] = { b->rt[1] * b->up[2] - b->rt[2] * b->up[1], b->rt[2] * b->up[0] - b->rt[0] * b->up[2], b->rt[0] * b->up[1] - b->rt[1] * b->up[0] }; if (-(dx * fwd[0] + dy * fwd[1] + dz * fwd[2]) < -S * 1.6f) continue;      // (behind)
        int k; if (n < FR_DRAWN) k = n++; else { k = 0; for (int j = 1; j < n; j++) if (px[j] < px[k]) k = j; if (px[k] >= p) continue; }
        at[k] = i; px[k] = p; far_[k] = d;
    }
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && far_[j] > far_[j - 1]; j--) { const int a = at[j]; at[j] = at[j - 1]; at[j - 1] = a; const float q = far_[j]; far_[j] = far_[j - 1]; far_[j - 1] = q; const float p = px[j]; px[j] = px[j - 1]; px[j - 1] = p; }
    if (!n) return;
    static const int MOST[8] = { 40, 48, 26, 72, 72, 48, 30, 64 }; float u[FR_DRAWN][8]; int most = 0;
    for (int i = 0; i < n; i++) { const Fire *f = &fr_all[at[i]]; int m = (int)((float)MOST[f->kind] * (0.45f + 0.55f * decor) * fminf(1.0f, 0.35f + px[i] / 60.0f)); if (m < 8) m = 8; if (m > most) most = m; const float q[8] = { f->x, f->y, f->z, (float)f->kind, f->size, fr_now(r, f, sun_y), f->seed, (float)m }; memcpy(u[i], q, sizeof q); }
    SDL_GPUTextureSamplerBinding vs[2] = { { r->hm, r->smp_lin }, { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin } }; const float ft[4] = { b->cam[3], 0.0f, 0.0f, 0.0f };
    SDL_BindGPUGraphicsPipeline(pass, r->plume); SDL_BindGPUVertexSamplers(pass, 0, vs, 2); SDL_PushGPUVertexUniformData(cmd, 0, b, sizeof *b); SDL_PushGPUVertexUniformData(cmd, 1, u, sizeof u); SDL_PushGPUFragmentUniformData(cmd, 0, ft, sizeof ft);
    SDL_DrawGPUPrimitives(pass, 6, (Uint32)n * 72, 0, 0);
}
