// small.c: everything small that moves (part of gpu.c): falling leaves, pollen, fireflies, butterflies, birds, rain, snow. shaders/small.vert says where each one is, from its number and the time.
// What there is depends on the hour and the weather (the world's state) and on r_life (what the game wants). How many are drawn, and down to which size in pixels, is the planner's dial `decor`.
typedef struct SmBlock { float vp[16], cam[4], rt[4], up[4], sun[4], sunc[4], amb[4], box[4], wind[4], hp[4], can0[4], can1[4]; } SmBlock;
static void fr_draw(R *r, SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, const SmBlock *b, float decor, float sun_y);      // src/fire.c
enum { SM_LEAF, SM_POLLEN, SM_FIREFLY, SM_BUTTERFLY, SM_BIRD, SM_RAIN, SM_SNOW, SM_GNAT, SM_BAT, SM_DRAGONFLY, SM_DUCK, SM_KINDS };
static SDL_GPUGraphicsPipeline *sm_pipe_of(R *r, SDL_GPUShader *vs, SDL_GPUShader *fs) {
    SDL_GPUGraphicsPipeline *p = NULL;
    SDL_GPUColorTargetDescription ct[2]; SDL_zero(ct);
    ct[0].format = R_SCENE_FMT; ct[1].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    for (int i = 0; i < 2; i++) {                               // (the colours come multiplied by their alpha: one state for what covers and for what glows)
        SDL_GPUColorTargetBlendState *b = &ct[i].blend_state;
        b->enable_blend = true; b->color_blend_op = b->alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        b->src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE; b->dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        b->src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO; b->dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    }
    SDL_GPUGraphicsPipelineCreateInfo pi; SDL_zero(pi);
    pi.vertex_shader = vs; pi.fragment_shader = fs; pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.depth_stencil_state.enable_depth_test = true; pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    pi.target_info.color_target_descriptions = ct; pi.target_info.num_color_targets = 2; pi.target_info.has_depth_stencil_target = true; pi.target_info.depth_stencil_format = r->depth_fmt;
    if (vs && fs) p = SDL_CreateGPUGraphicsPipeline(r->dev, &pi);
    if (vs) SDL_ReleaseGPUShader(r->dev, vs);
    if (fs) SDL_ReleaseGPUShader(r->dev, fs);
    return p;
}

static SDL_GPUGraphicsPipeline *sm_pipe(R *r, int sock) {      // sock: 1 what sits on the grass (sock.vert), 2 the webs in the bushes (web.vert)
    SDL_GPUGraphicsPipeline *p = NULL;
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = sock == 2 ? r__shader(r->dev, SDL_GPU_SHADERSTAGE_VERTEX, web_vert_spv, sizeof web_vert_spv, web_vert_msl, sizeof web_vert_msl, 2, 0) : sock ? r__shader_buf(r->dev, sock_vert_spv, sizeof sock_vert_spv, sock_vert_msl, sizeof sock_vert_msl, 1, 1) : r__shader(r->dev, SDL_GPU_SHADERSTAGE_VERTEX, small_vert_spv, sizeof small_vert_spv, small_vert_msl, sizeof small_vert_msl, 1, 2);
    SDL_GPUShader *fs = sock ? r__shader(r->dev, SDL_GPU_SHADERSTAGE_FRAGMENT, sock_frag_spv, sizeof sock_frag_spv, sock_frag_msl, sizeof sock_frag_msl, 1, 1) : r__shader(r->dev, SDL_GPU_SHADERSTAGE_FRAGMENT, small_frag_spv, sizeof small_frag_spv, small_frag_msl, sizeof small_frag_msl, 0, 0);
    p = sm_pipe_of(r, vs, fs);
#endif
    if (!p) SDL_Log("gpu2: no small things (%s)", SDL_GetError());
    return p;
}
static SDL_GPUGraphicsPipeline *sm_spray_pipe(R *r) {
    SDL_GPUGraphicsPipeline *p = NULL;
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = r__shader(r->dev, SDL_GPU_SHADERSTAGE_VERTEX, spray_vert_spv, sizeof spray_vert_spv, spray_vert_msl, sizeof spray_vert_msl, 2, 2);
    SDL_GPUShader *fs = r__shader(r->dev, SDL_GPU_SHADERSTAGE_FRAGMENT, spray_frag_spv, sizeof spray_frag_spv, spray_frag_msl, sizeof spray_frag_msl, 1, 0);
    p = sm_pipe_of(r, vs, fs);
#endif
    return p;
}
// the nearest falls' spray, after all that is solid. b: the block of the small things
static void sm_spray(R *r, SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, const SmBlock *b) {
    River *v = r->river;
    if (!v || !v->nfall || r->weather.ice > 0.8f) return;
    if (!v->spray && !v->spray_bad) { v->spray = r__pipe(r, P_SPRAY); v->spray_bad = !v->spray; }
    if (!v->spray) return;
    float near[8][8]; float d2[8]; int n = 0;
    for (int i = 0; i < v->nfall; i++) {
        const float *f = v->fall[i], dx = f[0] - b->cam[0], dy = f[1] - b->cam[1], dz = f[2] - b->cam[2], R_ = 28.0f + 16.0f * f[3], dd = dx * dx + dy * dy + dz * dz; int k; float d = dd;
        if (d > R_ * R_) continue;
        d /= f[3] * f[3];                                        // (the ones that look the biggest)
        if (n < 8) k = n++; else { k = 0; for (int j = 1; j < 8; j++) if (d2[j] > d2[k]) k = j; if (d2[k] < d) continue; }
        d2[k] = d; memcpy(near[k], f, 32);
    }
    if (!n) return;
    SDL_GPUTextureSamplerBinding vs[2] = { { r->hm, r->smp_lin }, { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin } };
    SDL_BindGPUGraphicsPipeline(pass, v->spray);
    SDL_BindGPUVertexSamplers(pass, 0, vs, 2);
    SDL_PushGPUVertexUniformData(cmd, 0, b, sizeof *b);
    SDL_PushGPUVertexUniformData(cmd, 1, near, sizeof near);
    SDL_PushGPUFragmentUniformData(cmd, 0, b->sun, 16);
    SDL_DrawGPUPrimitives(pass, 3, (Uint32)n * 56, 0, 0);
}
static float sm_flowers(const R *r, float decor) { return r->sockp && decor > 0.02f && !(r->dbg & 48) && !r->hm_stream ? (4.0f + 8.0f * decor) * sqrtf(fmaxf((float)r->rt_h / 240.0f, 1.0f)) : 0.0f; }      // how near (m) the flowers have petals
static void sm_draw(R *r, SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, const r_view *v, const float *vp, const mat4 *inv, const LtFrame *lf, float sun_y, float decor, bool grass) {
    const r_weather *w = &r->weather; const r_life *q = &r->life;
    if (!r->smallp || r->hm_stream) return;
    SmBlock b; memset(&b, 0, sizeof b);
    memcpy(b.vp, vp, sizeof b.vp);
    float t = (float)(r__ticks(r) % 3600000u) * 0.001f, ray[3][3];
    for (int k = 0; k < 3; k++) {                               // the camera's axes, from the rays through the middle, right and up of the picture
        float x = k == 1 ? 1.0f : 0.0f, y = k == 2 ? 1.0f : 0.0f, h[4], n = 0.0f;
        for (int c = 0; c < 4; c++) h[c] = inv->m[c] * x + inv->m[4 + c] * y + inv->m[8 + c] + inv->m[12 + c];
        for (int c = 0; c < 3; c++) { ray[k][c] = h[c] / h[3] - v->cam_pos[c]; n += ray[k][c] * ray[k][c]; }
        (void)n;
    }
    vec3 f = v3(ray[0][0], ray[0][1], ray[0][2]), rt = v3_sub(v3(ray[1][0], ray[1][1], ray[1][2]), f), up = v3_sub(v3(ray[2][0], ray[2][1], ray[2][2]), f);
    float fl = v3_len(f), th = v3_len(up) / fl; rt = v3_norm(rt); up = v3_norm(up);
    b.cam[0] = v->cam_pos[0]; b.cam[1] = v->cam_pos[1]; b.cam[2] = v->cam_pos[2]; b.cam[3] = t;
    b.rt[0] = rt.x; b.rt[1] = rt.y; b.rt[2] = rt.z; b.rt[3] = 0.5f * (float)r->rt_h / th;
    b.up[0] = up.x; b.up[1] = up.y; b.up[2] = up.z; b.up[3] = decor > 0.7f ? 1.3f : decor > 0.4f ? 2.2f : 3.5f;
    for (int c = 0; c < 3; c++) { b.sun[c] = -lf->sun_dir[c]; b.sunc[c] = lf->sun_rgb[c]; b.amb[c] = lf->ambient_rgb[c] * 1.6f; }
    b.sunc[3] = lf->sh[1][3];
    const float wd = r->veg.wind_deg * 0.0174532925f; b.wind[0] = cosf(wd); b.wind[1] = sinf(wd); b.wind[2] = 0.3f + r->veg.wind_strength; b.wind[3] = w->autumn;
    b.hp[0] = GEO_HMIN; b.hp[1] = GEO_HRANGE; b.hp[2] = GEO_WINDOW; b.hp[3] = r->water.on ? r->water.level : -1e6f;
    memcpy(b.can0, lf->can0, sizeof b.can0); memcpy(b.can1, lf->can1, sizeof b.can1);
    const float dry = 1.0f - fminf(1.0f, 3.0f * fmaxf(w->rain, w->snow)), day = r__sstep(0.02f, 0.15f, sun_y), dark = 1.0f - r__sstep(-0.14f, -0.05f, sun_y), warm = 1.0f - r__sstep(0.3f, 0.6f, w->autumn);
    // the kinds: how many at most, half their size (m), the box, and how much of them there is now
    const struct { int most; float size, x, y; float now; } K[SM_KINDS] = {
        { 1600, 0.045f, 28.0f, 14.0f, q->leaves * (0.10f + 0.90f * w->autumn) * (1.0f - 0.97f * w->bare) * (0.4f + 0.6f * fminf(r->veg.wind_strength, 1.5f)) },
        { 900, 0.0030f, 12.0f, 8.0f, q->pollen * dry * warm * (day + 0.3f * dark) },
        { 700, 0.012f, 70.0f, 1.0f, q->fireflies * dry * dark * warm },
        { 60, 0.030f, 22.0f, 1.0f, q->butterflies * dry * r__sstep(0.12f, 0.3f, sun_y) * warm },
        { 42, 0.30f, 900.0f, 1.0f, q->birds * dry * day },
        { 3200, 0.004f, 12.0f, 8.0f, w->rain },
        { 3600, 0.012f, 12.0f, 9.0f, w->snow },
        { 640, 0.0022f, 60.0f, 1.0f, q->insects * dry * warm * r__sstep(-0.02f, 0.06f, sun_y) * (1.0f - r__sstep(0.35f, 0.6f, sun_y)) * (1.0f - w->bare) },
        { 9, 0.15f, 80.0f, 1.0f, q->birds * dry * warm * r__sstep(-0.32f, -0.22f, sun_y) * (1.0f - r__sstep(-0.02f, 0.05f, sun_y)) },
        { 90, 0.040f, 44.0f, 1.0f, q->pond * dry * r__sstep(0.15f, 0.3f, sun_y) * warm * (w->ice > 0.1f ? 0.0f : 1.0f) },
        { 60, 0.30f, 240.0f, 1.0f, q->pond * (w->ice > 0.1f ? 0.0f : 1.0f) },
    };
    const float reach = (float)r->rt_h / 240.0f;                // (more lines: things are seen from further, so the boxes grow)
    SDL_BindGPUGraphicsPipeline(pass, r->smallp);
    SDL_GPUTextureSamplerBinding vs[2] = { { r->hm, r->smp_lin }, { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin } };
    SDL_BindGPUVertexSamplers(pass, 0, vs, 2);
    r->st.small = 0;
    b.sun[3] = 0.0f; if (!(r->dbg & 67108864)) fr_draw(r, cmd, pass, &b, decor, sun_y);
    if (decor < 0.02f) return;
    SDL_BindGPUGraphicsPipeline(pass, r->smallp); SDL_BindGPUVertexSamplers(pass, 0, vs, 2);
    for (int k = 0; k < SM_KINDS; k++) {
        float g = k == SM_BIRD || k == SM_RAIN || k == SM_SNOW || k >= SM_BAT ? 1.0f : 1.0f + 0.6f * (fminf(reach, 4.5f) - 1.0f), n = (float)K[k].most * K[k].now * (k == SM_BIRD || k == SM_BAT || k == SM_DUCK ? 1.0f : decor) * g * g;
        int count = (int)(n + 0.5f); if (count < 1) continue;
        b.sun[3] = (float)k; b.amb[3] = (float)count;
        b.box[0] = b.box[2] = K[k].x * g; b.box[1] = K[k].y; b.box[3] = K[k].size;
        SDL_PushGPUVertexUniformData(cmd, 0, &b, sizeof b);
        SDL_DrawGPUPrimitives(pass, k == SM_BUTTERFLY || k == SM_BIRD || k == SM_BAT || k == SM_DRAGONFLY ? 12 : 6, (Uint32)count, 0, 0);
        r->st.small += count;
    }
    b.sun[3] = 0.0f; sm_spray(r, cmd, pass, &b);
    // what sits on the grass: its own list of tufts, drawn once more
    b.box[0] = fmaxf(w->dew, 0.7f * w->frost) * (1.0f - fminf(1.0f, 2.0f * w->lying)); b.box[1] = q->insects * dry * warm * r__sstep(0.08f, 0.25f, sun_y) * (1.0f - w->bare); b.box[2] = r->veg.grass_height * (1.0f - 0.65f * w->lying); b.box[3] = (3.0f + 9.0f * decor) * sqrtf(fmaxf(reach, 1.0f));
    b.sun[3] = sm_flowers(r, decor); b.amb[3] = w->lying > 0.3f || w->bare > 0.7f ? 0.0f : 1.0f; b.box[3] = fmaxf(b.box[3], b.sun[3]);
    if (grass && r->sockp) {
        SDL_GPUTextureSamplerBinding cb = { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin };
        SDL_BindGPUGraphicsPipeline(pass, r->sockp);
        SDL_BindGPUVertexStorageBuffers(pass, 0, &r->grass_b, 1);
        SDL_BindGPUFragmentSamplers(pass, 0, &cb, 1);
        SDL_PushGPUVertexUniformData(cmd, 0, &b, sizeof b);
        SDL_PushGPUFragmentUniformData(cmd, 0, b.can0, 32);
        SDL_DrawGPUPrimitivesIndirect(pass, r->grass_args, 0, 1);
    }
    if (r->webp && r->flora && r->flora->nweb && decor > 0.3f && w->lying < 0.3f) {
        SDL_GPUTextureSamplerBinding cb = { fl__canopy_tex(r), r->smp_lin };
        SDL_BindGPUGraphicsPipeline(pass, r->webp);
        SDL_BindGPUFragmentSamplers(pass, 0, &cb, 1);
        b.box[0] = fmaxf(b.box[0], 0.5f * w->wet);
        SDL_PushGPUVertexUniformData(cmd, 0, &b, sizeof b);
        SDL_PushGPUVertexUniformData(cmd, 1, r->flora->web, sizeof r->flora->web);
        SDL_PushGPUFragmentUniformData(cmd, 0, b.can0, 32);
        SDL_DrawGPUPrimitives(pass, 3, (Uint32)r->flora->nweb, 0, 0);
    }
}
