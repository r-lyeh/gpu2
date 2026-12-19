// leaf.c: the leaf map (part of gpu.c): how much of the sky, and from which side, reaches every place between the trees around the camera. Off unless asked for (r_set_leaf_map, --leafmap): then a wood is lighter toward
// its edge and under its gaps, and a trunk on the side where the open is. A grid of 1.6 m cells, 102 x 51 x 102 m, holds how thick the leaves are; the light of 17 directions of the sky is carried through it cell by
// cell (each plane takes what the one before let through), and what arrives is kept as a mean and a direction (4 bytes a cell). A thread of its own does that when the camera has gone some metres, the plants
// changed or the season did: the GPU only reads one texel a pixel. canopy.glsl's flat map (how much sky the crowns leave open straight above) stands in where this one ends.
#define LM_X 64
#define LM_Y 32
#define LM_C 1.6f
#define LM_N (LM_X * LM_Y * LM_X)
#define LM_MOST 4096
typedef struct LmCrown { float x, y, z, r, h, thick; } LmCrown;
struct Leaf {
    SDL_GPUTexture *tex; SDL_GPUTransferBuffer *tb; SDL_GPUSampler *smp; SDL_Thread *th; SDL_AtomicInt done; bool busy, ready; float org[3], shown[3], key[6]; int n; float ms;
    LmCrown c[LM_MOST]; float sun[3]; float d[LM_N], t[LM_N], g[LM_N], s[LM_N], sum[LM_N][5]; uint8_t out[LM_N * 8];      // d: how thick the leaves are; t: what gets through; s: the sun's share there; g: what sunlit leaves send on
};
typedef struct Leaf Leaf;
// the light that comes from (dx, dy, dz), plane after plane. Every cell looks the same way back, so the eight cells it looks between and their shares are the same for all. sun: only the shade is wanted
static void lm_sweep(Leaf *l, float dx, float dy, float dz, float weight, bool sun) {
    const float a = fabsf(dx), b = fabsf(dy), c = fabsf(dz), m = fmaxf(a, fmaxf(b, c)), ds = LM_C / m, st[3] = { dx / m, dy / m, dz / m }; const int ax = m == b ? 1 : m == a ? 0 : 2, u = (ax + 1) % 3, w = (ax + 2) % 3, N[3] = { LM_X, LM_Y, LM_X }, S[3] = { 1, LM_X, LM_X * LM_Y };
    const int fu = (int)floorf(st[u]), fw = (int)floorf(st[w]), back = st[ax] > 0.0f ? 1 : -1; const float pu = st[u] - (float)fu, pw = st[w] - (float)fw, q[4] = { (1.0f - pu) * (1.0f - pw), pu * (1.0f - pw), (1.0f - pu) * pw, pu * pw };
    for (int p = 0; p < N[ax]; p++) { const int P = back < 0 ? p : N[ax] - 1 - p; for (int k = 0; k < N[w]; k++) for (int r = 0; r < N[u]; r++) {
        const int i = P * S[ax] + r * S[u] + k * S[w]; float t = 0.0f, g = 0.0f;
        if (!p) t = 1.0f; else for (int e = 0; e < 4; e++) { const int R = r + fu + (e & 1), K = k + fw + (e >> 1); if (R < 0 || K < 0 || R >= N[u] || K >= N[w]) { t += q[e]; continue; } const int o = (P + back) * S[ax] + R * S[u] + K * S[w]; t += q[e] * l->t[o]; g += q[e] * l->g[o]; }
        const float d = l->d[i] * ds, x = d < 1e-4f ? 1.0f : 1.0f / (1.0f + d * (1.0f + d * (0.5f + d * 0.1667f))), h = d < 1e-4f ? 1.0f : 1.0f / (1.0f + 0.5f * d * (1.0f + 0.25f * d));      // (about exp(-d), exp(-d / 2))
        l->t[i] = t * x; if (sun) { l->s[i] = t * h; continue; }
        g = g * x + l->s[i] * (1.0f - x); l->g[i] = g; const float e = weight * t * h; float *o = l->sum[i]; o[0] += e; o[1] += e * dx; o[2] += e * dy; o[3] += e * dz; o[4] += weight * g;
    } }
}
static int SDLCALL lm_work(void *arg) {
    Leaf *l = (Leaf *)arg; const Uint64 t0 = SDL_GetTicksNS(); memset(l->d, 0, sizeof l->d); memset(l->sum, 0, sizeof l->sum);
    for (int i = 0; i < l->n; i++) {                    // the crowns: thicker in their outer half, with gaps
        const LmCrown *c = &l->c[i]; const float x = (c->x - l->org[0]) / LM_C - 0.5f, y = (c->y - l->org[1]) / LM_C - 0.5f, z = (c->z - l->org[2]) / LM_C - 0.5f, r = c->r / LM_C, h = c->h / LM_C, small = fminf(1.0f, r * r * h * 4.19f);
        const int x0 = (int)floorf(x - r - 0.5f), x1 = (int)ceilf(x + r + 0.5f), y0 = (int)floorf(y - h - 0.5f), y1 = (int)ceilf(y + h + 0.5f), z0 = (int)floorf(z - r - 0.5f), z1 = (int)ceilf(z + r + 0.5f); const float R = fmaxf(r, 0.7f), H = fmaxf(h, 0.7f);
        for (int k = z0 < 0 ? 0 : z0; k <= z1 && k < LM_X; k++) for (int j = y0 < 0 ? 0 : y0; j <= y1 && j < LM_Y; j++) for (int e = x0 < 0 ? 0 : x0; e <= x1 && e < LM_X; e++) {
            const float a = ((float)e - x) / R, b = ((float)j - y) / H, q = ((float)k - z) / R, d = sqrtf(a * a + b * b + q * q); if (d > 1.25f) continue;
            l->d[(k * LM_Y + j) * LM_X + e] += c->thick * small * vg_smooth(1.25f, 0.75f, d) * (0.55f + 0.45f * d) * (0.35f + 1.3f * vg_h01(vg_ih(e + j * 131 + (int)(l->org[0] / LM_C), k + (int)(l->org[2] / LM_C), 501u)));
        }
    }
    if (l->sun[1] > 0.06f) lm_sweep(l, l->sun[0], l->sun[1], l->sun[2], 0.0f, true); else memset(l->s, 0, sizeof l->s);
    float w = 0.0f; static const float E[2] = { 0.32f, 0.88f }; const float W[2] = { 0.080f, 0.043f };      // (17 directions: straight up, eight at 50 degrees, eight at 18; the weights: their share of the half sphere)
    w += 0.10f; lm_sweep(l, 0.0f, 1.0f, 0.0f, 0.10f, false); for (int k = 0; k < 2; k++) for (int i = 0; i < 8; i++) { const float a = 0.785398f * ((float)i + 0.5f * (float)k) + 0.2f; w += W[k]; lm_sweep(l, cosf(E[k]) * cosf(a), sinf(E[k]), cosf(E[k]) * sinf(a), W[k], false); }
    float u = 0.10f; for (int k = 0; k < 2; k++) u += 8.0f * W[k] * sinf(E[k]);      // (an open sky must come out as one: the mean 1, the direction (0, 0.5, 0))
    const float s0 = 1.0f / w, sy = 0.5f / u, sx = 0.5f / u;
    for (int i = 0; i < LM_N; i++) { const float v[4] = { l->sum[i][1] * sx, l->sum[i][2] * sy, l->sum[i][3] * sx, l->sum[i][0] * s0 }; uint8_t *o = l->out + ((i / LM_X) * LM_X * 2 + i % LM_X) * 4, *o2 = o + LM_X * 4; o2[0] = o2[1] = o2[2] = o2[3] = (uint8_t)(255.0f * fminf(l->sum[i][4] * s0, 1.0f) + 0.5f);      // (beside it, the glow of the leaves)
        for (int e = 0; e < 4; e++) o[e] = (uint8_t)(255.0f * fminf(fmaxf(e < 3 ? 0.5f + 0.5f * v[e] * 2.0f * 0.98f : v[3], 0.0f), 1.0f) + 0.5f); }
    l->ms = (float)(SDL_GetTicksNS() - t0) * 1e-6f; SDL_SetAtomicInt(&l->done, 1); return 0;
}
static void lm_free(R *r) { Leaf *l = r->leaf; if (!l) return; if (l->th) SDL_WaitThread(l->th, NULL); if (l->tex) SDL_ReleaseGPUTexture(r->dev, l->tex); if (l->tb) SDL_ReleaseGPUTransferBuffer(r->dev, l->tb); if (l->smp) SDL_ReleaseGPUSampler(r->dev, l->smp); SDL_free(l); r->leaf = NULL; }
static void lm_make(R *r) {                             // (its texture has to be there for the shaders, whether it is used or not: then it is one texel)
    Leaf *l = r->leaf = (Leaf *)SDL_calloc(1, sizeof *l); if (!l) return;
    SDL_GPUTextureCreateInfo ti; SDL_zero(ti); ti.type = SDL_GPU_TEXTURETYPE_3D; ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER; ti.width = LM_X * 2; ti.height = LM_Y; ti.layer_count_or_depth = LM_X; ti.num_levels = 1; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    l->tex = SDL_CreateGPUTexture(r->dev, &ti); SDL_GPUTransferBufferCreateInfo bi; SDL_zero(bi); bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; bi.size = LM_N * 8; l->tb = SDL_CreateGPUTransferBuffer(r->dev, &bi);
    SDL_GPUSamplerCreateInfo si; SDL_zero(si); si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR; si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE; l->smp = SDL_CreateGPUSampler(r->dev, &si);
    if (!l->tex || !l->tb || !l->smp) SDL_Log("gpu2: no leaf map (%s)", SDL_GetError());
}
// once a frame, after the plants have been listed: takes what the thread has made, and gives it more to do. lm: where the map lies, for the light block
static void lm_step(R *r, SDL_GPUCommandBuffer *cmd, const r_view *v, float lm0[4], float lm1[4]) {
    Leaf *l = r->leaf; Flora *f = r->flora; memset(lm0, 0, 16); memset(lm1, 0, 16); if (!l || !l->tex || !l->tb || !l->smp) return;
    if (l->busy && (r->wait_ground || SDL_GetAtomicInt(&l->done))) {
        SDL_WaitThread(l->th, NULL); l->th = NULL; l->busy = false; uint8_t *m = (uint8_t *)SDL_MapGPUTransferBuffer(r->dev, l->tb, true);
        if (m) { memcpy(m, l->out, sizeof l->out); SDL_UnmapGPUTransferBuffer(r->dev, l->tb); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd); SDL_GPUTextureTransferInfo s; SDL_zero(s); s.transfer_buffer = l->tb; s.pixels_per_row = LM_X * 2; s.rows_per_layer = LM_Y; SDL_GPUTextureRegion d; SDL_zero(d); d.texture = l->tex; d.w = LM_X * 2; d.h = LM_Y; d.d = LM_X; SDL_UploadToGPUTexture(cp, &s, &d, true); SDL_EndGPUCopyPass(cp); memcpy(l->shown, l->org, sizeof l->org); if (!l->ready) SDL_Log("gpu2: the leaf map: %d crowns in %.1f ms", l->n, (double)l->ms); l->ready = true; }
    }
    if (!r->leaf_on || !f || !v || f->nall < 1) return;
    const float S = LM_C * 4.0f, sl = sqrtf(r->sun[0] * r->sun[0] + r->sun[1] * r->sun[1] + r->sun[2] * r->sun[2]) + 1e-9f, key[6] = { floorf(v->cam_pos[0] / S), floorf((v->cam_pos[1] - 8.0f) / S), floorf(v->cam_pos[2] / S), (float)f->nall + 0.13f * f->key[0] + 0.0177f * f->key[1] + floorf(r->weather.bare * 8.0f) * 1000.0f, floorf(r->sun[0] / sl * 24.0f), floorf(r->sun[1] / sl * 24.0f) * 100.0f + floorf(r->sun[2] / sl * 24.0f) };
    if (!l->busy && memcmp(key, l->key, sizeof key)) {
        memcpy(l->key, key, sizeof key); for (int e = 0; e < 3; e++) l->sun[e] = -r->sun[e] / sl; l->org[0] = (key[0] + 0.5f) * S - 0.5f * LM_X * LM_C; l->org[1] = key[1] * S - 0.25f * LM_Y * LM_C; l->org[2] = (key[2] + 0.5f) * S - 0.5f * LM_X * LM_C; l->n = 0; const float R = 0.5f * LM_X * LM_C;
        for (int i = 0; i < f->nall && l->n < LM_MOST; i++) {
            const FlInst *q = &f->all[i]; const FlPlant *p = &f->p[(int)q->id]; if (p->kind > 2) continue; if (fabsf(q->x - l->org[0] - R) > R + 6.0f || fabsf(q->z - l->org[2] - R) > R + 6.0f) continue;
            const bool bare = !strncmp(p->name, "winter", 6); LmCrown *c = &l->c[l->n++]; c->x = q->x; c->z = q->z; c->y = q->y + p->cy * q->scale; c->r = p->rr * q->scale; c->h = p->ry * q->scale; c->thick = bare ? 0.05f : p->kind == 1 ? 0.38f : p->kind == 2 ? 0.45f : 0.30f;
        }
        SDL_SetAtomicInt(&l->done, 0); l->th = SDL_CreateThread(lm_work, "leaves", l); if (l->th) l->busy = true; else { lm_work(l); l->busy = false; }
    }
    if (l->ready) { memcpy(lm0, l->shown, 12); lm0[3] = 1.0f; lm1[0] = lm1[2] = 1.0f / (LM_X * LM_C); lm1[1] = 1.0f / (LM_Y * LM_C); }
}
void r_set_leaf_map(R *r, bool on) { if (r->leaf_on == on) return; r->leaf_on = on; r->hist_valid = false; }
bool r_get_leaf_map(const R *r) { return r->leaf_on; }
static SDL_GPUTextureSamplerBinding lm_bind(const R *r) { SDL_GPUTextureSamplerBinding b = { r->leaf->tex, r->leaf->smp }; return b; }
