// shore.c: what the waves need to know about the land (part of gpu.c), one map of the whole world, 1024 x 1024 cells of 4 m:
//   r: the distance to the water's edge (m; negative on land)
//   g: how much later a wave gets here than it would over deep water (s). Waves slow down where it is shallow, so their crests turn toward every beach by themselves. |grad T| = 1 / speed, solved with fast sweeping
//   b: how much open water the wind has had to raise waves on the way here (0..1): a pond or the lee of a hill stays calm
//   a: the water's depth (m; negative on land), smoothed
// and sh_kinds' map: the sea and the lakes
// Made by a thread at the start, and again when the wind turns or the water's level changes (~0.3 s). shaders/sea.frag reads it.
#define SH_N 1024
#define SH_C (GEO_WINDOW / SH_N)
#define SH_OMEGA 1.396f                 // the big waves' period is 4.5 s: 32 m from crest to crest where it is deep
#define SH_SPEED (9.81f / SH_OMEGA)
typedef struct Shore {
    SDL_GPUTexture *tex, *kind; bool have;
    SDL_Thread *th; SDL_AtomicInt done;
    float dx, dz, level;                // what it was made for
    float *w; uint16_t *out; uint8_t *ko;       // w: 4 floats a cell
} Shore;
// what kind of water each place is, a second map with the same cells: r: the sea (1) or a lake (0), and of the small lakes g: cyan, b: mud, a: dark green
// The sea is what joins the deep water round the island; it ends some way into an inlet. A small lake takes after its land: dark in the woods, cyan under high rocks, the smallest are brown holes
static void sh_kinds(Shore *s) {
    const int N = SH_N; const size_t M = (size_t)N * N; const float *w = s->w; uint8_t *o = s->ko; int *q = (int *)SDL_malloc(M * sizeof *q); uint16_t *d = (uint16_t *)SDL_malloc(M * sizeof *d); memset(o, 0, M * 4); if (!q || !d) { SDL_free(q); SDL_free(d); return; }
    #define PX(i) (((float)(i) + 0.5f) * SH_C - 0.5f * GEO_WINDOW)
    size_t head = 0, tail = 0; const float in0 = 60.0f / SH_C, in1 = 230.0f / SH_C;
    for (size_t c = 0; c < M; c++) { d[c] = 65535; if (w[c * 4 + 3] > 0.0f && geo_coast(PX(c % (size_t)N), PX(c / (size_t)N)) < 0.03f) { d[c] = 0; q[tail++] = (int)c; } }
    const bool isle = tail > 0;
    while (head < tail) { const int c = q[head++], i = c % N, k = c / N; const float v = 1.0f - vg_smooth(in0, in1, (float)d[c]); o[(size_t)c * 4] = (uint8_t)(255.0f * v);
        for (int e = 0; e < 4; e++) { const int a = i + (e == 0) - (e == 1), b = k + (e == 2) - (e == 3), t = b * N + a; if (a < 0 || b < 0 || a >= N || b >= N || d[t] != 65535 || w[(size_t)t * 4 + 3] <= 0.0f) continue; d[t] = (uint16_t)(d[c] + 1); q[tail++] = t; } }
    for (size_t c0 = 0; c0 < M && isle; c0++) {         // the lakes, one after the other
        if (d[c0] != 65535 || w[c0 * 4 + 3] <= 0.0f) continue;
        head = tail = 0; d[c0] = 1; q[tail++] = (int)c0; float wood = 0.0f, up = 0.0f; int rim = 0;
        while (head < tail) { const int c = q[head++], i = c % N, k = c / N;
            for (int e = 0; e < 4; e++) { const int a = i + (e == 0) - (e == 1), b = k + (e == 2) - (e == 3), t = b * N + a; if (a < 0 || b < 0 || a >= N || b >= N) continue;
                if (w[(size_t)t * 4 + 3] <= 0.0f) { const int a8 = i + 9 * (a - i), b8 = k + 9 * (b - k), a4 = i + 20 * (a - i), b4 = k + 20 * (b - k); rim++; wood += vg_smooth(0.48f, 0.55f, fl_wood(PX(a8), PX(b8))); if (a4 >= 0 && b4 >= 0 && a4 < N && b4 < N) up += fmaxf(-w[((size_t)b4 * (size_t)N + (size_t)a4) * 4 + 3], 0.0f); continue; }
                if (d[t] == 65535) { d[t] = 1; q[tail++] = t; } } }
        const float area = (float)tail * SH_C * SH_C; wood /= (float)(rim ? rim : 1); up /= (float)(rim ? rim : 1);
        const float small_ = 1.0f - vg_smooth(9000.0f, 26000.0f, area), tiny = 1.0f - vg_smooth(500.0f, 1100.0f, area), g = vg_smooth(0.30f, 0.50f, wood), cy = (1.0f - g) * vg_smooth(12.0f, 30.0f, up);
        const uint8_t col[3] = { (uint8_t)(255.0f * small_ * cy * (1.0f - tiny)), (uint8_t)(255.0f * tiny * (1.0f - g)), (uint8_t)(255.0f * small_ * g) };
        for (size_t i = 0; i < tail; i++) memcpy(o + (size_t)q[i] * 4 + 1, col, 3);
    }
    for (int pass = 0; pass < 6; pass++) for (int kk = 0; kk < N; kk++) for (int ii = 0; ii < N; ii++) {      // what lies ashore takes after the water next to it (the map is read between its cells)
        const int i = pass & 1 ? N - 1 - ii : ii, k = pass & 1 ? N - 1 - kk : kk, t = k * N + i; if (d[t] != 65535 || w[(size_t)t * 4 + 3] > 0.0f) continue;
        for (int e = 0; e < 2; e++) { const int g = pass & 1 ? 1 : -1, a = e ? i : i + g, b = e ? k + g : k, c = b * N + a; if (a < 0 || b < 0 || a >= N || b >= N || d[c] == 65535 || (w[(size_t)c * 4 + 3] <= 0.0f && d[c] > 65000 + pass)) continue; memcpy(o + (size_t)t * 4, o + (size_t)c * 4, 4); d[t] = (uint16_t)(65001 + pass); break; }
    }
    #undef PX
    SDL_free(q); SDL_free(d);
}
static void sh_make(Shore *s) {
    const int N = SH_N; float *w = s->w;
    #define W(i, k, c) w[((size_t)(k) * SH_N + (size_t)(i)) * 4 + (c)]
    #define PX(i) (((float)(i) + 0.5f) * SH_C - 0.5f * GEO_WINDOW)
    for (int k = 0; k < N; k++) for (int i = 0; i < N; i++) { W(i, k, 3) = s->level - geo_terrain_height(PX(i), PX(k)); W(i, k, 0) = W(i, k, 1) = 1e6f; }
    sh_kinds(s);
    // the edge: next to it the depth over its slope, further out from cell to cell
    for (int k = 1; k < N - 1; k++) for (int i = 1; i < N - 1; i++) {
        float d = W(i, k, 3); bool in = d > 0.0f;
        if ((W(i - 1, k, 3) > 0.0f) == in && (W(i + 1, k, 3) > 0.0f) == in && (W(i, k - 1, 3) > 0.0f) == in && (W(i, k + 1, 3) > 0.0f) == in) continue;
        float gx = (W(i + 1, k, 3) - W(i - 1, k, 3)) / (2.0f * SH_C), gz = (W(i, k + 1, 3) - W(i, k - 1, 3)) / (2.0f * SH_C);
        W(i, k, 0) = fminf(fabsf(d) / fmaxf(sqrtf(gx * gx + gz * gz), 0.02f), SH_C);
    }
    for (int pass = 0; pass < 2; pass++) for (int kk = 0; kk < N; kk++) for (int ii = 0; ii < N; ii++) {
        static const int O[4][2] = { { -1, 0 }, { 0, -1 }, { -1, -1 }, { 1, -1 } };
        int i = pass ? N - 1 - ii : ii, k = pass ? N - 1 - kk : kk, g = pass ? -1 : 1;
        for (int q = 0; q < 4; q++) {
            int a = i + O[q][0] * g, b = k + O[q][1] * g;
            if (a < 0 || b < 0 || a >= N || b >= N) continue;
            float t = W(a, b, 0) + (q < 2 ? SH_C : SH_C * 1.41421f);
            if (t < W(i, k, 0)) W(i, k, 0) = t;
        }
    }
    // the open water upwind, in the order in which the wind crosses the cells
    const int sx = s->dx >= 0.0f ? 1 : -1, sz = s->dz >= 0.0f ? 1 : -1; const float ax = fabsf(s->dx), az = fabsf(s->dz), big = fmaxf(ax, az), sm = fminf(ax, az) / big;
    for (int pass = 0; pass < 2; pass++) for (int kk = 0; kk < N; kk++) for (int ii = 0; ii < N; ii++) {
        int i = sx > 0 ? ii : N - 1 - ii, k = sz > 0 ? kk : N - 1 - kk, i1 = ax >= az ? i - sx : i, k1 = ax >= az ? k : k - sz, i2 = i - sx, k2 = k - sz;
        float f;
        if (pass) { if (i1 < 0 || k1 < 0 || i1 >= N || k1 >= N) continue; f = W(i, k, 2) * 0.7f + W(i1, k1, 2) * 0.3f; }       // (and softer edges)
        else if (W(i, k, 3) <= 0.0f) f = 0.0f;
        else if (i2 < 0 || k2 < 0 || i2 >= N || k2 >= N) f = 900.0f;
        else f = W(i1, k1, 2) * (1.0f - sm) + W(i2, k2, 2) * sm + SH_C / big;
        W(i, k, 2) = f;
    }
    // when the waves come: straight on over deep water and off the shore where they start; everywhere else from the neighbour that they reach first
    for (int k = 0; k < N; k++) for (int i = 0; i < N; i++) {
        float T0 = (PX(i) * s->dx + PX(k) * s->dz) / SH_SPEED; int i2 = i - sx, k2 = k - sz; bool rim = i2 < 0 || k2 < 0 || i2 >= N || k2 >= N;
        if (W(i, k, 3) > 14.0f || rim || (W(i, k, 3) > 0.0f && W(i, k, 2) < 3.0f * SH_C)) W(i, k, 1) = T0;
    }
    for (int pass = 0; pass < 4; pass++) for (int kk = 0; kk < N; kk++) for (int ii = 0; ii < N; ii++) {
        int i = (pass & 1) ^ (sx < 0) ? N - 1 - ii : ii, k = (pass >> 1) ^ (sz < 0) ? N - 1 - kk : kk;
        float a = fminf(i > 0 ? W(i - 1, k, 1) : 1e6f, i < N - 1 ? W(i + 1, k, 1) : 1e6f), b = fminf(k > 0 ? W(i, k - 1, 1) : 1e6f, k < N - 1 ? W(i, k + 1, 1) : 1e6f);
        float c = SH_SPEED * sqrtf(tanhf(SH_OMEGA * SH_OMEGA * fmaxf(W(i, k, 3), 0.35f) / 9.81f)), h = SH_C / c, t;
        if (fabsf(a - b) >= h) t = fminf(a, b) + h; else { float q = 2.0f * h * h - (a - b) * (a - b); t = 0.5f * (a + b + sqrtf(q)); }
        if (t < W(i, k, 1)) W(i, k, 1) = t;
    }
    for (int k = 0; k < N; k++) for (int i = 0; i < N; i++) {
        float *c = &W(i, k, 0); uint16_t *o = &s->out[((size_t)k * SH_N + (size_t)i) * 4];
        float T = c[1] - (PX(i) * s->dx + PX(k) * s->dz) / SH_SPEED, f = sqrtf(fminf(c[2] / 900.0f, 1.0f)); f *= 0.16f + 0.84f * (float)s->ko[((size_t)k * SH_N + (size_t)i) * 4] / 255.0f;      // (a lake is too small for more than ripples)
        o[0] = geo_f16_pack(c[3] > 0.0f ? fminf(c[0], 2000.0f) : -fminf(c[0], 2000.0f)); o[1] = geo_f16_pack(fmaxf(fminf(T, 500.0f), -500.0f)); o[2] = geo_f16_pack(f); o[3] = geo_f16_pack(c[3]);
    }
    #undef W
    #undef PX
}
static int sh_thread(void *u) { Shore *s = (Shore *)u; SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW); sh_make(s); SDL_SetAtomicInt(&s->done, 1); return 0; }
static void sh_free(R *r) {
    Shore *s = r->shore;
    if (!s) return;
    if (s->th) SDL_WaitThread(s->th, NULL);
    if (s->tex) SDL_ReleaseGPUTexture(r->dev, s->tex);
    if (s->kind) SDL_ReleaseGPUTexture(r->dev, s->kind);
    SDL_free(s->w); SDL_free(s->out); SDL_free(s->ko); SDL_free(s); r->shore = NULL;
}
static void sh_step(R *r, SDL_GPUCommandBuffer *cmd, bool wait) {       // true in r->shore->have: the map can be used
    Shore *s = r->shore;
    if (!s) {
        s = r->shore = (Shore *)SDL_calloc(1, sizeof *s);
        if (!s) return;
        SDL_GPUTextureCreateInfo ti; SDL_zero(ti);
        ti.type = SDL_GPU_TEXTURETYPE_2D; ti.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT; ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER; ti.width = ti.height = SH_N; ti.layer_count_or_depth = 1; ti.num_levels = 1; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
        s->tex = SDL_CreateGPUTexture(r->dev, &ti); ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; s->kind = SDL_CreateGPUTexture(r->dev, &ti);
        s->level = -1e9f;
    }
    if (!s->tex || !s->kind) return;
    const float a = r->veg.wind_deg * 0.0174532925f, dx = cosf(a), dz = sinf(a);
    for (int turn = 0; turn < 2; turn++) {
        if (s->th && (wait || SDL_GetAtomicInt(&s->done))) {
            SDL_WaitThread(s->th, NULL); s->th = NULL;
            const Uint32 n = SH_N * SH_N * 8, n2 = SH_N * SH_N * 4;
            SDL_GPUTransferBufferCreateInfo bi; SDL_zero(bi); bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; bi.size = n + n2;
            SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(r->dev, &bi);
            void *m = tb ? SDL_MapGPUTransferBuffer(r->dev, tb, false) : NULL;
            if (m) {
                memcpy(m, s->out, n); memcpy((uint8_t *)m + n, s->ko, n2); SDL_UnmapGPUTransferBuffer(r->dev, tb);
                SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
                SDL_GPUTextureTransferInfo t; SDL_zero(t); t.transfer_buffer = tb; t.pixels_per_row = t.rows_per_layer = SH_N;
                SDL_GPUTextureRegion d; SDL_zero(d); d.texture = s->tex; d.w = d.h = SH_N; d.d = 1;
                SDL_UploadToGPUTexture(cp, &t, &d, true); t.offset = n; d.texture = s->kind; SDL_UploadToGPUTexture(cp, &t, &d, true);
                SDL_EndGPUCopyPass(cp);
                s->have = true;
            }
            if (tb) SDL_ReleaseGPUTransferBuffer(r->dev, tb);
            SDL_free(s->w); SDL_free(s->out); SDL_free(s->ko); s->w = NULL; s->out = NULL; s->ko = NULL;
        }
        if (s->th || (fabsf(s->dx - dx) + fabsf(s->dz - dz) < 0.03f && fabsf(s->level - r->water.level) < 0.05f)) break;
        s->dx = dx; s->dz = dz; s->level = r->water.level;
        s->w = (float *)SDL_malloc((size_t)SH_N * SH_N * 16); s->out = (uint16_t *)SDL_malloc((size_t)SH_N * SH_N * 8); s->ko = (uint8_t *)SDL_malloc((size_t)SH_N * SH_N * 4);
        SDL_SetAtomicInt(&s->done, 0);
        if (s->w && s->out && s->ko) s->th = SDL_CreateThread(sh_thread, "shore", s);
        if (!s->th || !wait) break;
    }
}
