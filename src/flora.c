// flora.c: the terrain's trees and bushes (part of gpu.c's unit). The plants come from assets/flora.bin (library/scene/flora.c2: recipes baked as a near mesh, a light mesh and sixteen pictures each, eight from the side and eight from above).
// The CPU decides where they stand (a cell of a grid holds one or none, by its hash and the woods' noise), of what kind (woods of their own: spruce and pine up the slopes, oak and beech lower, birches
// at the edges), and each frame which are in view and how finely each is drawn (by its height in pixels); shaders/tree.vert reads the ground under them and drops those on bare ground.
typedef struct { char name[24]; float height, radius, cy, ry, rr; uint32_t kind, first[2], num[2], base[2]; } FlPlant;       // = Plant in flora.c2
typedef struct { float x, z, scale, rad, id, yaw, y, need; } FlInst;                                                          // = tree.vert's a_i0, a_i1
#define FL_MAX 65536                    // plants listed around the camera
#define FL_CAN 1024                     // the canopy map's size, and the metres it covers (both four times that with no limit on the time: r_set_ultra)
#define FL_CAN_M 640.0f
#define FL_NEARS 16384
#define FL_PLANTS 160
#define FL_KIN 4                        // individuals of a kind besides the first ones ("oak c", "oak d", ..)
typedef struct Flora {
    SDL_GPUBuffer *vb, *ib, *inst;
    SDL_GPUTransferBuffer *tb;
    SDL_GPUTexture *tile, *pic, *picn;
    SDL_GPUSampler *smp;
    SDL_GPUGraphicsPipeline *pipe, *cpipe, *npipe; SDL_GPUGraphicsPipeline *zpipe;
    SDL_GPUBuffer *ninst; SDL_GPUTransferBuffer *ntb; FlInst *nl; int nnear;      // what stands in the near part of the canopy map
    SDL_GPUTexture *can; SDL_GPUBuffer *cinst; SDL_GPUTransferBuffer *ctb;      // the canopy map (shaders/canopy.glsl), and its crowns
    float can0[4], can1[4], ckey[9]; int ncan;
    FlPlant p[FL_PLANTS]; int np;
    FlInst *all; int nall;              // all that stand around the camera, near to far
    float key[12];
    int n[FL_PLANTS][2], first[FL_PLANTS][2], npic, fpic;       // this frame's draws: meshes per plant and level, pictures
    int tris;
    float web[32][4]; int nweb;         // the spiders' webs near the camera (web.vert)
    struct FlDeer { float ox, oz, hx, hz, x, z, yaw, phase, speed, head, clock; uint32_t seed; int seen, act; } deer[48]; int ndeer, deer_frame; float deer_key;      // the deer that have been seen lately (fl__deer)
    float top[FL_PLANTS][3];                                    // each one's highest place (a house's chimney): src/fire.c
    uint8_t big[FL_PLANTS]; int alder, thing[WT_NAMES];         // the first alder; what a thing of the farm is called here (src/ways.c)
    int pics;                           // the first of them have pictures for far away
    int kin[FL_PLANTS][FL_KIN], nkin[FL_PLANTS];      // the other individuals of the same kind (fl__kin)
    int bare[FL_PLANTS], bloom[3];      // the same plant in winter (itself: it keeps its leaves), and the three that blossom: a cherry, a crab apple, a hawthorn (-1: none)
    int csz; float cm;                  // the canopy map's size and metres now: FL_CAN, FL_CAN_M, or four times that. Its right half covers cm / 8, with the plants' own meshes (canopy.glsl)
} Flora;

static float fl__autumn(const char *n) {
    if (!strncmp(n, "winter", 6)) return 10.0f;                 // (no leaves: tree.frag lets the light through)
    if (!strncmp(n, "bloom", 5)) return 11.0f;
    if (!strncmp(n, "litter", 6) || !strcmp(n, "needles") || !strcmp(n, "shells") || !strcmp(n, "starfish") || !strcmp(n, "wrack")) return 12.0f;      // (lies on the ground, whatever its slope)
    if (!strncmp(n, "reeds", 5)) return 3.0f;
    { static const char *const F[] = { "log a", "log b", "stump", "agaric", "bolete", "foxglove", "lilies", "deer a", "driftwood a", "driftwood b" }; for (int i = 0; i < 10; i++) if (!strcmp(n, F[i])) return 13.0f; if (!strncmp(n, "deer", 4)) return 14.0f; if (!strncmp(n, "thrown", 6)) return 15.0f; if (!strncmp(n, "snag", 4) || !strcmp(n, "branches")) return 13.0f; for (int i = 0; i < WT_HEDGE_A; i++) if (!strcmp(n, WT_NAME[i])) return 15.0f; }      // (14: it moves its legs and its neck: tree.vert)
                             // the colour a plant turns (tree.frag): birch yellow, beech orange, oak brown, bramble red; needles stay
    static const struct { const char *n; float k; } K[] = { { "birch", 1 }, { "hazel", 1 }, { "broom", 1 }, { "beech", 2 }, { "sapling a", 2 }, { "great oak", 3 }, { "great beech", 2 }, { "oak", 3 }, { "fern", 3 }, { "bramble", 4 }, { "hawthorn", 4 } };
    for (int i = 0; i < (int)(sizeof K / sizeof K[0]); i++) if (!strncmp(n, K[i].n, strlen(K[i].n))) return K[i].k;
    return 0.0f;
}
static SDL_GPUGraphicsPipeline *fl__pipe(SDL_GPUDevice *dev, SDL_GPUTextureFormat depth_fmt, bool depth) {      // depth: the first of their two draws, the depth alone (treez.frag); then the light where that depth is (tree.frag). Hidden leaves cost no light: 14.1 ms before, 12.3 now (forest), 16.1 and 12.6 (old forest)
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, tree_vert_spv, sizeof tree_vert_spv, tree_vert_msl, sizeof tree_vert_msl, 2, 5);
    SDL_GPUShader *fs = depth ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, treez_frag_spv, sizeof treez_frag_spv, treez_frag_msl, sizeof treez_frag_msl, 0, 2)
                              : r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, tree_frag_spv, sizeof tree_frag_spv, tree_frag_msl, sizeof tree_frag_msl, 3, 6);
    SDL_GPUGraphicsPipeline *pipe = NULL;
    if (vs && fs) {
        SDL_GPUColorTargetDescription ct[2];
        SDL_zero(ct);
        ct[0].format = R_SCENE_FMT; ct[1].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        SDL_GPUVertexBufferDescription vb[2];
        SDL_zero(vb);
        vb[0].slot = 0; vb[0].pitch = 20; vb[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
        vb[1].slot = 1; vb[1].pitch = sizeof(FlInst); vb[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
        const SDL_GPUVertexAttribute at[6] = {
            { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_SHORT4_NORM, 0 }, { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM, 8 }, { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM, 12 },
            { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 16 }, { 4, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0 }, { 5, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16 } };
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_input_state.vertex_buffer_descriptions = vb; pi.vertex_input_state.num_vertex_buffers = 2;
        pi.vertex_input_state.vertex_attributes = at; pi.vertex_input_state.num_vertex_attributes = 6;
        pi.vertex_shader = vs; pi.fragment_shader = fs;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pi.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        pi.depth_stencil_state.enable_depth_test = true; pi.depth_stencil_state.enable_depth_write = true; pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        pi.target_info.color_target_descriptions = ct; pi.target_info.num_color_targets = 2;
        pi.target_info.has_depth_stencil_target = true; pi.target_info.depth_stencil_format = depth_fmt;
        if (depth) for (int k = 0; k < 2; k++) { ct[k].blend_state.enable_color_write_mask = true; ct[k].blend_state.color_write_mask = 0; }
        else { pi.depth_stencil_state.enable_depth_write = false; pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_EQUAL; }
        pipe = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    }
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
    if (!pipe) SDL_Log("gpu2: could not make the trees' pipeline: %s", SDL_GetError());
    return pipe;
#else
    (void)dev; (void)depth_fmt;
    return NULL;
#endif
}

// the canopy map's pipeline: each crown's shade, the darkest wins (never darker where two overlap: a leaf in the shade takes no light)
static SDL_GPUGraphicsPipeline *fl__canpipe(SDL_GPUDevice *dev, bool near_) {      // near_: the plants' meshes, for the right half
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = near_ ? r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, treeshadow_vert_spv, sizeof treeshadow_vert_spv, treeshadow_vert_msl, sizeof treeshadow_vert_msl, 1, 1) : r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, canopy_vert_spv, sizeof canopy_vert_spv, canopy_vert_msl, sizeof canopy_vert_msl, 1, 1);
    SDL_GPUShader *fs = near_ ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, treeshadow_frag_spv, sizeof treeshadow_frag_spv, treeshadow_frag_msl, sizeof treeshadow_frag_msl, 0, 1) : r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, canopy_frag_spv, sizeof canopy_frag_spv, canopy_frag_msl, sizeof canopy_frag_msl, 1, 0);
    SDL_GPUGraphicsPipeline *pipe = NULL;
    if (vs && fs) {
        SDL_GPUColorTargetDescription ct;
        SDL_zero(ct);
        ct.format = SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT;
        ct.blend_state.enable_blend = true;
        ct.blend_state.src_color_blendfactor = ct.blend_state.dst_color_blendfactor = ct.blend_state.src_alpha_blendfactor = ct.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        ct.blend_state.color_blend_op = ct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_MAX;
        SDL_GPUVertexBufferDescription vb;
        SDL_zero(vb);
        vb.pitch = 48; vb.input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
        const SDL_GPUVertexAttribute at[3] = { { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0 }, { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16 }, { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, 32 } };
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_input_state.vertex_buffer_descriptions = &vb; pi.vertex_input_state.num_vertex_buffers = 1;
        pi.vertex_input_state.vertex_attributes = at; pi.vertex_input_state.num_vertex_attributes = 3;
        SDL_GPUVertexBufferDescription nb[2]; SDL_zero(nb);
        nb[0].slot = 0; nb[0].pitch = 20; nb[1].slot = 1; nb[1].pitch = sizeof(FlInst); nb[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
        const SDL_GPUVertexAttribute na[6] = {
            { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_SHORT4_NORM, 0 }, { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM, 8 }, { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM, 12 },
            { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 16 }, { 4, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0 }, { 5, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16 } };
        if (near_) { pi.vertex_input_state.vertex_buffer_descriptions = nb; pi.vertex_input_state.num_vertex_buffers = 2; pi.vertex_input_state.vertex_attributes = na; pi.vertex_input_state.num_vertex_attributes = 6; }
        pi.vertex_shader = vs; pi.fragment_shader = fs;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        pi.target_info.color_target_descriptions = &ct; pi.target_info.num_color_targets = 1;
        pipe = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    }
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
    if (!pipe) SDL_Log("gpu2: could not make the canopy map's pipeline: %s", SDL_GetError());
    return pipe;
#else
    (void)dev;
    return NULL;
#endif
}

// a texture array with its mips made here. cut: the alpha is a cover (leaves): each mip's alpha is scaled until as much of it passes the shader's test (0.42) as in the first, or far leaves would thin out. soft: the layers of bare twigs, which are thinner than a pixel: their alpha stays what it is, and tree.frag draws as many pixels as it says
typedef struct FlMips { const uint8_t *px; uint8_t *map; int n, layers, mips; size_t total; bool cut; const uint8_t *soft; SDL_AtomicInt next; } FlMips;
static int SDLCALL fl__mips(void *arg) {                // the layers one by one, on as many threads as there are
    FlMips *f = (FlMips *)arg; const uint8_t *px = f->px, *soft = f->soft; uint8_t *map = f->map; const int n = f->n, mips = f->mips; const bool cut = f->cut; int l;
    uint8_t *a = (uint8_t *)SDL_malloc((size_t)n * n * 4); if (!a) return 1;
        while ((l = SDL_AddAtomicInt(&f->next, 1)) < f->layers) {
            size_t at = (size_t)l * f->total;
            memcpy(a, px + (size_t)l * n * n * 4, (size_t)n * n * 4);
            int pass0 = 0;
            for (int i = 0; i < n * n; i++) pass0 += a[i * 4 + 3] >= 107;
            const float want = (float)pass0 / (float)(n * n);
            for (int m = 0, s = n; m < mips; m++, s >>= 1) {
                if (m) for (int y = 0; y < s; y++) for (int x = 0; x < s; x++) {      // (in place: a texel is written after the four it is made of were read)
                    const uint8_t *q[4] = { a + ((y * 2) * s * 2 + x * 2) * 4, a + ((y * 2) * s * 2 + x * 2 + 1) * 4, a + ((y * 2 + 1) * s * 2 + x * 2) * 4, a + ((y * 2 + 1) * s * 2 + x * 2 + 1) * 4 };
                    int w = 0, c[3] = { 0, 0, 0 }, al = 0;
                    for (int k = 0; k < 4; k++) { int v = cut ? q[k][3] + 1 : 1; w += v; al += q[k][3]; for (int e = 0; e < 3; e++) c[e] += q[k][e] * v; }
                    uint8_t *o = a + (y * s + x) * 4;
                    for (int e = 0; e < 3; e++) o[e] = (uint8_t)(c[e] / w);
                    o[3] = (uint8_t)((al + 2) / 4);
                }
                uint8_t *dst = map + at;
                memcpy(dst, a, (size_t)s * s * 4);
                if (cut && !(soft && soft[l]) && m && want > 0.0f && want < 1.0f) {
                    int hist[256] = { 0 }, need = (int)(want * (float)(s * s) + 0.5f), sum = 0, th = 255;
                    for (int i = 0; i < s * s; i++) hist[a[i * 4 + 3]]++;
                    while (th > 1 && (sum += hist[th]) < need) th--;
                    for (int i = 0; i < s * s; i++) { int v = a[i * 4 + 3] * 107 / th; dst[i * 4 + 3] = (uint8_t)(v > 255 ? 255 : v); }
                }
                at += (size_t)s * s * 4;
            }
        }
    SDL_free(a); return 0;
}
static SDL_GPUTexture *fl__tex(SDL_GPUDevice *dev, const uint8_t *px, int n, int layers, bool srgb, bool cut, const uint8_t *soft) {
    int mips = 1;
    while ((n >> mips) >= 4) mips++;
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D_ARRAY; ti.format = srgb ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = ti.height = (Uint32)n; ti.layer_count_or_depth = (Uint32)layers; ti.num_levels = (Uint32)mips; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(dev, &ti);
    size_t total = 0;
    for (int m = 0; m < mips; m++) total += (size_t)(n >> m) * (n >> m) * 4;
    SDL_GPUTransferBufferCreateInfo bi;
    SDL_zero(bi);
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; bi.size = (Uint32)(total * (size_t)layers);
    SDL_GPUTransferBuffer *tb = t ? SDL_CreateGPUTransferBuffer(dev, &bi) : NULL;
    uint8_t *map = tb ? (uint8_t *)SDL_MapGPUTransferBuffer(dev, tb, false) : NULL;
    if (map) {
        FlMips w = { px, map, n, layers, mips, total, cut, soft, { 0 } }; SDL_Thread *th[8] = { NULL };
        int nt = SDL_GetNumLogicalCPUCores(); nt = nt < 1 ? 1 : nt > 8 ? 8 : nt;
        for (int k = 1; k < nt; k++) th[k] = SDL_CreateThread(fl__mips, "mips", &w);
        fl__mips(&w); for (int k = 1; k < nt; k++) if (th[k]) SDL_WaitThread(th[k], NULL);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
        size_t at = 0;
        for (int l = 0; l < layers; l++) for (int m = 0, s = n; m < mips; m++, s >>= 1) {
            SDL_GPUTextureTransferInfo src;
            SDL_GPUTextureRegion dr;
            SDL_zero(src); SDL_zero(dr);
            src.transfer_buffer = tb; src.offset = (Uint32)at; src.pixels_per_row = (Uint32)s; src.rows_per_layer = (Uint32)s;
            dr.texture = t; dr.mip_level = (Uint32)m; dr.layer = (Uint32)l; dr.w = dr.h = (Uint32)s; dr.d = 1;
            SDL_UploadToGPUTexture(cp, &src, &dr, false);
            at += (size_t)s * s * 4;
        }
        SDL_EndGPUCopyPass(cp);
        SDL_UnmapGPUTransferBuffer(dev, tb);
        SDL_SubmitGPUCommandBuffer(cmd);
    }
    if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb);
    return t;
}

static void fl__free(SDL_GPUDevice *dev, Flora *f) {
    if (!f) return;
    if (f->vb) SDL_ReleaseGPUBuffer(dev, f->vb);
    if (f->ib) SDL_ReleaseGPUBuffer(dev, f->ib);
    if (f->inst) SDL_ReleaseGPUBuffer(dev, f->inst);
    if (f->tb) SDL_ReleaseGPUTransferBuffer(dev, f->tb);
    if (f->tile) SDL_ReleaseGPUTexture(dev, f->tile);
    if (f->pic) SDL_ReleaseGPUTexture(dev, f->pic);
    if (f->picn) SDL_ReleaseGPUTexture(dev, f->picn);
    if (f->smp) SDL_ReleaseGPUSampler(dev, f->smp);
    if (f->pipe) SDL_ReleaseGPUGraphicsPipeline(dev, f->pipe);
    if (f->zpipe) SDL_ReleaseGPUGraphicsPipeline(dev, f->zpipe);
    if (f->npipe) SDL_ReleaseGPUGraphicsPipeline(dev, f->npipe);
    if (f->ninst) SDL_ReleaseGPUBuffer(dev, f->ninst);
    if (f->ntb) SDL_ReleaseGPUTransferBuffer(dev, f->ntb);
    SDL_free(f->nl);
    if (f->cpipe) SDL_ReleaseGPUGraphicsPipeline(dev, f->cpipe);
    if (f->can) SDL_ReleaseGPUTexture(dev, f->can);
    if (f->cinst) SDL_ReleaseGPUBuffer(dev, f->cinst);
    if (f->ctb) SDL_ReleaseGPUTransferBuffer(dev, f->ctb);
    SDL_free(f->all);
    SDL_free(f);
}

static void fl__canopy_size(SDL_GPUDevice *dev, Flora *f, bool ultra) {
    f->csz = ultra ? FL_CAN * 4 : FL_CAN; f->cm = ultra ? FL_CAN_M * 4.0f : FL_CAN_M;
    if (f->can) SDL_ReleaseGPUTexture(dev, f->can);
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D; ci.format = SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT; ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = (Uint32)f->csz * 2; ci.height = (Uint32)(f->csz + f->csz / 2); ci.layer_count_or_depth = ci.num_levels = 1; ci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    f->can = SDL_CreateGPUTexture(dev, &ci);
    memset(f->ckey, 0, sizeof f->ckey); f->can0[3] = 0.0f;
}

// the plants' file, as c2 wrote it ("FLR1") or packed by tools/pack.py ("FLRZ", the size, then zlib): less than half as big
extern int stbi_zlib_decode_buffer(char *out, int nout, const char *in, int nin);      // (3rd/stb/stb_image.h, in gltf.c)
static uint8_t *fl_file(const char *path, size_t *size) {
    uint8_t *d = (uint8_t *)SDL_LoadFile(path, size); uint32_t n;
    if (!d || *size < 12 || memcmp(d, "FLRZ", 4)) return d;
    memcpy(&n, d + 4, 4);
    uint8_t *o = n < 512u << 20 ? (uint8_t *)SDL_malloc(n) : NULL;
    if (!o || stbi_zlib_decode_buffer((char *)o, (int)n, (const char *)d + 8, (int)(*size - 8)) != (int)n) { SDL_Log("gpu2: %s is damaged", path); SDL_free(o); o = NULL; n = 0; }
    SDL_free(d); *size = n; return o;
}
static Flora *fl__load(R *r, SDL_GPUDevice *dev, const char *path) {
    size_t size = 0;
    uint8_t *d = fl_file(path, &size);
    uint32_t h[8];
    if (!d || size < sizeof h) { SDL_Log("gpu2: no plants (%s): the terrain grows grass only", path); SDL_free(d); return NULL; }
    memcpy(h, d, sizeof h);
    const size_t np = h[1], nv = h[2], ni = h[3], nt = h[4], tn = h[5], nw = h[6] & 0xffffu, npic = h[6] >> 16, pn = h[7], tiles = nt * tn * tn * 4, pics = npic * nw * pn * pn * 4;
    if (memcmp(d, "FLR1", 4) || np < 1 || np > FL_PLANTS || nw != 16 || npic < 1 || npic > np || size != sizeof h + np * sizeof(FlPlant) + nv * 20 + ni * 4 + tiles + pics * 2) { SDL_Log("gpu2: %s is not a plants file of this version", path); SDL_free(d); return NULL; }
    Flora *f = (Flora *)SDL_calloc(1, sizeof *f);
    f->np = (int)np; f->pics = (int)npic;
    const uint8_t *q = d + sizeof h;
    memcpy(f->p, q, np * sizeof(FlPlant)); q += np * sizeof(FlPlant);
    for (int i = 0; i < f->np; i++) { FlPlant *p = &f->p[i]; if (!(p->rr > 0.0f && p->rr < 1e3f && p->ry > 0.0f)) { p->rr = p->radius; p->cy = p->height * 0.5f; p->ry = p->height * 0.5f; } }      // (a trunk has no crown)
    for (int i = 0; i < f->np; i++) {
        f->bare[i] = i;
        for (int k = 0; k < f->np; k++) if (!strncmp(f->p[k].name, "winter ", 7) && !strcmp(f->p[k].name + 7, f->p[i].name)) f->bare[i] = k;
    }
    for (int i = 0; i < f->np; i++) {                                         // "oak a" and "oak b" have "oak c", "oak d"; the hazel "hazel b"
        const char *n = f->p[i].name; const char *sp = strchr(n, ' '); const size_t len = sp ? (size_t)(sp - n) : strlen(n);
        if (i > 12 || (sp && strlen(sp) != 2)) continue;
        for (int k = 26; k < f->np && f->nkin[i] < FL_KIN; k++) if (i == 11 && !strcmp(f->p[k].name, "hawthorn")) f->kin[i][f->nkin[i]++] = k;      // (by the woods a hawthorn as well as a hazel)
        else if (!strncmp(f->p[k].name, n, len) && f->p[k].name[len] == ' ' && strlen(f->p[k].name) == len + 2) f->kin[i][f->nkin[i]++] = k;
    }
    for (int i = 0; i < 3; i++) { f->bloom[i] = -1; for (int k = 0; k < f->np; k++) if (!strcmp(f->p[k].name, i == 0 ? "bloom white" : i == 1 ? "bloom pink" : "bloom bush")) f->bloom[i] = k; }
    f->alder = -1; for (int k = 0; k < f->np; k++) if (!strcmp(f->p[k].name, "alder a")) f->alder = k;
    for (int k = 0; k < f->np; k++) { const float c = fl__autumn(f->p[k].name); f->big[k] = !strncmp(f->p[k].name, "thrown", 6) ? 4 : c == 15.0f ? 10 : 0; }
    for (int i = 0; i < WT_NAMES; i++) { f->thing[i] = -1; for (int k = 0; k < f->np; k++) if (!strcmp(f->p[k].name, WT_NAME[i])) f->thing[i] = k; }
    for (int i = 0; i < f->np; i++) {                                         // (q: the vertices, 20 bytes each, then the indices)
        const FlPlant *p = &f->p[i]; float hi = -1e9f, sum[4] = { 0 };
        for (int pass = 0; pass < 2; pass++) for (uint32_t k = 0; k < p->num[0]; k++) { uint32_t v; memcpy(&v, q + nv * 20 + (size_t)(p->first[0] + k) * 4, 4); v += p->base[0]; if (v >= nv) continue; int16_t a[3]; memcpy(a, q + (size_t)v * 20, 6); const float y = (float)a[1] * 32.0f / 32767.0f; if (!pass) { if (y > hi) hi = y; } else if (y > hi - 0.06f) { sum[0] += (float)a[0] * 32.0f / 32767.0f; sum[2] += (float)a[2] * 32.0f / 32767.0f; sum[3] += 1.0f; } }
        if (sum[3] > 0.0f) { f->top[i][0] = sum[0] / sum[3]; f->top[i][1] = hi; f->top[i][2] = sum[2] / sum[3]; }
    }
    SDL_GPUBufferCreateInfo bi;
    SDL_zero(bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX; bi.size = (Uint32)(nv * 20); f->vb = SDL_CreateGPUBuffer(dev, &bi);
    bi.size = FL_MAX * sizeof(FlInst); f->inst = SDL_CreateGPUBuffer(dev, &bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_INDEX; bi.size = (Uint32)(ni * 4); f->ib = SDL_CreateGPUBuffer(dev, &bi);
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; ti.size = FL_MAX * sizeof(FlInst); f->tb = SDL_CreateGPUTransferBuffer(dev, &ti);
    ti.size = (Uint32)(nv * 20 + ni * 4);
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(dev, &ti);
    uint8_t *map = tb ? (uint8_t *)SDL_MapGPUTransferBuffer(dev, tb, false) : NULL;
    if (map && f->vb && f->ib) {
        memcpy(map, q, nv * 20 + ni * 4);
        SDL_UnmapGPUTransferBuffer(dev, tb);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTransferBufferLocation s0 = { tb, 0 }, s1 = { tb, (Uint32)(nv * 20) };
        SDL_GPUBufferRegion d0 = { f->vb, 0, (Uint32)(nv * 20) }, d1 = { f->ib, 0, (Uint32)(ni * 4) };
        SDL_UploadToGPUBuffer(cp, &s0, &d0, false);
        SDL_UploadToGPUBuffer(cp, &s1, &d1, false);
        SDL_EndGPUCopyPass(cp);
        SDL_SubmitGPUCommandBuffer(cmd);
    }
    if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb);
    q += nv * 20 + ni * 4;
    static uint8_t soft[FL_PLANTS * 16];
    memset(soft, 0, sizeof soft);
    for (size_t i = 0; i < nt; i++) { size_t c = 0; for (size_t k = 0; k < tn * tn; k++) c += q[(i * tn * tn + k) * 4 + 3] >= 107; soft[i] = c * 7 < tn * tn; }      // (twigs cover less of their tile than any leaves do)
    f->tile = fl__tex(dev, q, (int)tn, (int)nt, true, true, soft);
    for (size_t i = 0; i < npic * nw; i++) soft[i] = !strncmp(f->p[i / nw].name, "winter", 6);
    q += tiles;
    f->pic = fl__tex(dev, q, (int)pn, (int)(npic * nw), true, true, soft); q += pics;
    f->picn = fl__tex(dev, q, (int)pn, (int)(npic * nw), false, false, NULL);
    SDL_free(d);
    SDL_GPUSamplerCreateInfo si;
    SDL_zero(si);
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR; si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR; si.max_lod = 16.0f; si.mip_lod_bias = -0.5f;
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    f->smp = SDL_CreateGPUSampler(dev, &si);
    f->pipe = r__pipe(r, P_FLORA); f->zpipe = r__pipe(r, P_FLORAZ);
    f->cpipe = r__pipe(r, P_CANOPY); f->npipe = r__pipe(r, P_CANOPY_NEAR);
    fl__canopy_size(dev, f, false);
    bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX; bi.size = FL_MAX * 48; f->cinst = SDL_CreateGPUBuffer(dev, &bi);
    ti.size = FL_MAX * 48; f->ctb = SDL_CreateGPUTransferBuffer(dev, &ti);
    bi.size = FL_NEARS * sizeof(FlInst); f->ninst = SDL_CreateGPUBuffer(dev, &bi); ti.size = bi.size; f->ntb = SDL_CreateGPUTransferBuffer(dev, &ti); f->nl = (FlInst *)SDL_malloc(FL_NEARS * sizeof(FlInst));
    f->all = (FlInst *)SDL_malloc(FL_MAX * sizeof(FlInst));
    if (!f->vb || !f->ib || !f->inst || !f->tb || !f->tile || !f->pic || !f->picn || !f->smp || !f->pipe || !f->zpipe || !f->cpipe || !f->can || !f->cinst || !f->ctb || !f->all) { SDL_Log("gpu2: the plants: %s", SDL_GetError()); fl__free(dev, f); return NULL; }
    return f;
}

static float fl_old(float x, float z) {                                       // 1 in the wood that nobody has ever cut, 0 outside
    if (fl_oldw[3] < 0.5f) return 0.0f;
    const float dx = x - fl_oldw[0], dz = z - fl_oldw[1], d2 = dx * dx + dz * dz, R = fl_oldw[2]; if (d2 > (R + 16.0f) * (R + 16.0f)) return 0.0f;
    return vg_smooth(R, R - 14.0f, sqrtf(d2) + 26.0f * (vg_vnoise(x * 0.03f, z * 0.03f, 87u) - 0.5f));
}
static float fl__off_path(float x, float z);
#define FL_GREAT 17.0f                   // metres between its giants, about
static bool fl__gap(float x, float z) { return vg_vnoise(x * 0.034f, z * 0.034f, 83u) > 0.67f; }      // where one has fallen and the light comes in
float fl_wood(float x, float z);
static bool fl__great(int cx, int cz, float *x, float *z) {                   // the giant of a cell, if one still stands there
    const uint32_t h = vg_ih(cx, cz, 401u); *x = ((float)cx + 0.12f + 0.76f * vg_h01(h)) * FL_GREAT; *z = ((float)cz + 0.12f + 0.76f * vg_h01(h ^ 0x9e3779b9u)) * FL_GREAT;
    return vg_h01(h ^ 0x51ed270bu) < 0.88f && fl_old(*x, *z) > 0.5f && fl_wood(*x, *z) > 0.50f && !fl__gap(*x, *z) && fl__off_path(*x, *z) > 0.95f && geo_river_dist(*x, *z, NULL) > 3.0f && geo_terrain_height(*x, *z) > 0.8f && !wy_yard(*x, *z);
}
static float fl__great_near(float x, float z) {                               // metres to the nearest one
    const int cx = (int)floorf(x / FL_GREAT), cz = (int)floorf(z / FL_GREAT); float m = 1e9f;
    for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) { float gx, gz; if (fl__great(cx + a, cz + b, &gx, &gz)) m = fminf(m, hypotf(gx - x, gz - z)); }
    return m;
}
static bool fl__fallen(float x, float z, float d) {                           // one of the great fallen trunks may lie within d metres (= fl__floor's)
    const float C = 19.0f; const int cx = (int)floorf(x / C), cz = (int)floorf(z / C);
    for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) { const uint32_t h = vg_ih(cx + a, cz + b, 91u + 12u); const float px = ((float)(cx + a) + 0.1f + 0.8f * vg_h01(h)) * C, pz = ((float)(cz + b) + 0.1f + 0.8f * vg_h01(h * 747796405u + 1u)) * C; if (hypotf(px - x, pz - z) < d && vg_h01(h ^ 0x68bc21ebu) < (fl__gap(px, pz) ? 0.95f : 0.30f)) return true; }
    return false;
}
float fl_wood(float x, float z) { return 0.7f * vg_vnoise(x * 0.0065f, z * 0.0065f, 7u) + 0.3f * vg_vnoise(x * 0.021f, z * 0.021f, 17u) - 0.4f * geo_burnt(x, z) - 0.26f * wo.moor; }      // where the woods are: above about 0.54
static float fl_near_tree(float x, float z, float density) {              // metres to the nearest trunk (a camera that wants to stand among trees asks)
    const float C = 7.0f;
    float best = 99.0f;
    int c0 = (int)floorf(x / C), d0 = (int)floorf(z / C);
    for (int cz = d0 - 1; cz <= d0 + 1; cz++) for (int cx = c0 - 1; cx <= c0 + 1; cx++) {
        uint32_t h = vg_ih(cx, cz, 31u);
        float px = ((float)cx + 0.1f + 0.8f * vg_h01(h)) * C, pz = ((float)cz + 0.1f + 0.8f * vg_h01(h * 747796405u + 1u)) * C, d = hypotf(px - x, pz - z);
        if (d < best && vg_h01(h ^ 0x68bc21ebu) <= (0.95f * vg_smooth(0.50f, 0.58f, fl_wood(px, pz)) + 0.018f) * density) best = d;
    }
    return best;
}
static SDL_GPUTextureSamplerBinding lm_bind(const R *r);
static SDL_GPUTexture *fl__canopy_tex(const R *r) { return r->flora ? r->flora->can : NULL; }
static float fl__cam[2], fl_under = 1.0f;      // (fl_under: the planner's dial for the undergrowth)
static int SDLCALL fl__near(const void *a, const void *b) {
    const FlInst *p = (const FlInst *)a, *q = (const FlInst *)b;
    float dp = (p->x - fl__cam[0]) * (p->x - fl__cam[0]) + (p->z - fl__cam[1]) * (p->z - fl__cam[1]), dq = (q->x - fl__cam[0]) * (q->x - fl__cam[0]) + (q->z - fl__cam[1]) * (q->z - fl__cam[1]);
    return dp < dq ? -1 : dp > dq;
}
// the plant of a wood's place: f picks the wood, h the place's own number, y the height above the sea
static int fl__pick(const Flora *f, float wood, float h, float h2, float y, bool bush, float edge) {
    int lo = bush ? 11 : 0, hi = bush ? 13 : 10;
    if (f->np < 14) return (int)(h * (float)f->np);
    if (bush) return lo + (int)(h * 2.999f);
    float up = wood + (y - 18.0f) * 0.012f;                                  // (conifers climb higher)
    int a;
    if (edge > 0.5f && h2 < 0.45f) a = 4 + (h > 0.5f);                       // birches first, where a wood ends
    else if (up > 0.56f) a = h < 0.42f ? 6 : h < 0.74f ? 7 : h < 0.86f ? 8 : h < 0.93f ? 9 : 10;
    else if (up > 0.48f) a = h < 0.25f ? 9 : h < 0.5f ? 10 : h < 0.62f ? 6 : h < 0.75f ? 4 : h < 0.88f ? 2 : 0;
    else a = h < 0.30f ? 0 : h < 0.55f ? 1 : h < 0.74f ? 2 : h < 0.92f ? 3 : 5;
    return a > hi ? hi : a;
}
// which individual of its kind: old and leaning ones stand alone and at the edges, where they had the room; the beech with the long trunk and the spruce that is bare below in the thick of the wood; young ones
// at the edges and in gaps. in: how deep in a wood (0..1), edge: how near its edge
static int fl__kin(const Flora *f, int id, float in, float edge, float gap, float h) {
    static const struct { const char *n; float deep, edge, alone; } K[] = { { "oak c", .12f, .22f, .45f }, { "oak d", .10f, .30f, .20f }, { "beech c", .40f, .08f, .0f }, { "beech d", .10f, .30f, .20f }, { "birch c", .10f, .30f, .30f }, { "birch d", .15f, .30f, .20f },
        { "spruce d", .16f, .10f, .20f }, { "spruce e", .35f, .02f, .0f }, { "pine c", .12f, .30f, .45f }, { "hazel b", .22f, .16f, .10f }, { "bramble b", .45f, .45f, .45f }, { "hawthorn", .10f, .45f, .60f } };
    for (int k = 0; k < f->nkin[id]; k++) {
        const char *n = f->p[f->kin[id][k]].name; float w = 0.0f;
        for (int i = 0; i < (int)(sizeof K / sizeof K[0]); i++) if (!strcmp(n, K[i].n)) { const float deep = fmaxf(in - edge, 0.0f); w = K[i].deep * deep + K[i].edge * edge + K[i].alone * (1.0f - in); if (n[strlen(n) - 1] == 'd' && f->p[id].kind == 0) w += 0.35f * gap; }
        if (h < w) return f->kin[id][k];
        h -= w;
    }
    return id;
}
// how near a way is, of people or animals (src/ways.c): 0 on it, 1 well beside it
static float fl__off_path(float x, float z) {
    const float a = fabsf(geo_way_dist(x, z, GEO_TRAIL, NULL)), b = fabsf(geo_way_dist(x, z, GEO_ROAD, NULL));
    return fminf(vg_smooth(0.5f, 1.3f, a), vg_smooth(2.0f, 3.4f, b));
}
// what lies on the floor of the woods and what grows by the water. Each kind has a grid of its own; what it wants of its place is in the table below
enum { FF_LITTER, FF_LOG, FF_STUMP, FF_MUSH, FF_FOX, FF_DEER, FF_REED, FF_LILY, FF_THROWN, FF_SNAG, FF_BRANCH, FF_SAPLING, FF_GREAT, FF_HULK, FF_DRIFT, FF_SHELL, FF_WRACK, FF_MARRAM, FF_KELP, FF_BED, FF_KINDS };
static int fl__named(const Flora *f, const char *n) { for (int i = 0; i < f->np; i++) if (!strcmp(f->p[i].name, n)) return i; return -1; }
static int fl__floor(Flora *f, const r_veg *g, const r_weather *w, const float cam[3], float reach, float level, const float *clear, int n) {
    static const struct { float cell, r; const char *a, *b; } K[FF_KINDS] = { { 1.9f, 17.0f, "litter a", "litter b" }, { 14.0f, 90.0f, "log a", "log b" }, { 11.0f, 60.0f, "stump", "stump" }, { 2.6f, 14.0f, "agaric", "bolete" }, { 2.4f, 45.0f, "foxglove", "foxglove" }, { 5.0f, 130.0f, "deer a", "deer b" }, { 1.1f, 80.0f, "reeds a", "reeds b" }, { 2.2f, 60.0f, "lilies", "lilies" }, { 26.0f, 170.0f, "thrown a", "thrown b" }, { 23.0f, 150.0f, "snag a", "snag b" }, { 5.0f, 34.0f, "branches", "branches" }, { 2.7f, 55.0f, "sapling a", "sapling b" }, { 19.0f, 210.0f, "thrown great", "thrown log" }, { 27.0f, 180.0f, "snag hollow", "snag hollow" },
        { 9.0f, 130.0f, "driftwood a", "driftwood b" }, { 2.1f, 13.0f, "shells", "starfish" }, { 1.7f, 48.0f, "wrack", "wrack" }, { 1.25f, 62.0f, "marram", "marram" }, { 2.3f, 48.0f, "kelp a", "kelp b" }, { 1.6f, 24.0f, "starfish", "shells" } };
    const int needles = fl__named(f, "needles"); const bool cold = w->bare > 0.6f || w->lying > 0.4f;
    for (int k = 0; k < FF_KINDS; k++) {
        const int ida = fl__named(f, K[k].a), idb = fl__named(f, K[k].b); const float C = K[k].cell, R = K[k].r * reach;
        if (ida < 0 || idb < 0 || ((k == FF_GREAT || k == FF_HULK) && fl_oldw[3] < 0.5f)) continue;
        if ((k == FF_LITTER && (w->lying > 0.5f || SDL_getenv("FL_NOLITTER"))) || (k == FF_MUSH && (cold || (w->autumn < 0.2f && w->wet < 0.3f))) || (k == FF_FOX && (cold || w->autumn > 0.4f)) || (k == FF_LILY && (cold || w->ice > 0.1f)) || ((k == FF_REED || k == FF_LILY) && level < -900.0f)) continue;
        if (k >= FF_DRIFT && (level < -900.0f || fmaxf(fabsf(cam[0]), fabsf(cam[2])) < 900.0f || (k >= FF_KELP && cam[1] > level) || (w->lying > 0.5f && k < FF_KELP))) continue;      // (the sea is far, or one is not under it)
        for (int cz = (int)floorf((cam[2] - R) / C); cz <= (int)floorf((cam[2] + R) / C); cz++) for (int cx = (int)floorf((cam[0] - R) / C); cx <= (int)floorf((cam[0] + R) / C); cx++) {
            uint32_t h = vg_ih(cx, cz, 91u + (uint32_t)k); float px = ((float)cx + 0.1f + 0.8f * vg_h01(h)) * C, pz = ((float)cz + 0.1f + 0.8f * vg_h01(h * 747796405u + 1u)) * C, dx = px - cam[0], dz = pz - cam[2];
            if (dx * dx + dz * dz > R * R || n >= FL_MAX || fmaxf(fabsf(px), fabsf(pz)) > 0.5f * geo_terrain_world() - 2.0f) continue;      // (nothing past the edge of the world)
            if (clear && px > clear[0] && px < clear[2] && pz > clear[1] && pz < clear[3]) continue;
            const float r1 = vg_h01(h ^ 0x68bc21ebu), r2 = vg_h01(h ^ 0x2545f491u), r3 = vg_h01(h ^ 0x7a3b9c15u), r4 = vg_h01(h ^ 0x1234567u); float y, turn = r3 * 6.2831853f; int id = r2 < 0.5f ? ida : idb;
            if (k >= FF_DRIFT) {                                             // by the sea: what the last high water has left lies along one line, the dunes' grass stands behind it, the kelp on the bed
                y = geo_terrain_height(px, pz); const float u = y - level; if (k >= FF_KELP ? (u > (k == FF_BED ? -0.9f : -1.7f) || u < (k == FF_BED ? -14.0f : -10.0f)) : (u < -0.2f || u > 6.5f)) continue; if (fmaxf(fabsf(px), fabsf(pz)) < 1000.0f || geo_river_dist(px, pz, NULL) < 2.0f) continue;
                bool sea = false; for (int a = 0; a < 6 && !sea; a++) sea = geo_coast(px + 75.0f * cosf(1.0472f * (float)a), pz + 75.0f * sinf(1.0472f * (float)a)) < 0.80f; if (!sea) continue;
                const float drift = vg_vnoise(px * 0.045f, pz * 0.045f, 83u), ex = geo_terrain_height(px + 1.0f, pz) - geo_terrain_height(px - 1.0f, pz), ez = geo_terrain_height(px, pz + 1.0f) - geo_terrain_height(px, pz - 1.0f), sl = ex * ex + ez * ez;
                if (sl > (k == FF_MARRAM ? 1.0f : k == FF_KELP ? 4.0f : k == FF_BED ? 1.0f : 0.25f)) continue;
                if (k == FF_BED && r1 > 0.12f + 0.75f * drift) continue; if (k == FF_BED && r4 > 0.72f) { const int wr = fl__named(f, "wrack"); if (wr >= 0) id = wr; }      // (what lives on the bed: starfish, shells, low weed)
                if (k == FF_DRIFT && (u < 0.35f || u > 1.3f || r1 > 0.45f)) continue; if (k == FF_SHELL && (u < 0.0f || u > 0.75f || r1 > 0.55f)) continue;
                if (k == FF_WRACK && (fabsf(u - 0.52f - 0.10f * (drift - 0.5f)) > 0.075f || r1 > 0.35f + drift)) continue;
                if (k == FF_MARRAM && (u < 1.2f || r1 > 2.6f * (drift - 0.36f) * vg_smooth(1.2f, 2.2f, u) * (1.0f - vg_smooth(4.5f, 6.5f, u)))) continue;
                if (k == FF_KELP && r1 > 1.9f * (drift - 0.40f)) continue;
                if (k == FF_SHELL && r2 < 0.80f) id = ida; if (k == FF_KELP && u > -3.6f) id = idb; if (k == FF_KELP && id == ida && u > -5.0f) id = idb;
                if (k == FF_WRACK) turn = atan2f(-ex, ez) + 0.5f * (r3 - 0.5f); if (k == FF_SHELL || k == FF_BED) y += k == FF_BED ? 0.03f : 0.015f;      // (flat things: a ripple in the sand must not bury them)
            } else if (k == FF_REED || k == FF_LILY) {                                              // by the water: in stands, where the ground is flat enough
                const float drift = vg_vnoise(px * 0.035f, pz * 0.035f, 61u); GeoRiverPt q; float e = geo_river_dist(px, pz, &q); const bool riv = e < 2.0f && q.y > level + 0.3f;
                if (riv && (q.lava || (q.pond && q.pond != GEO_POND_GREEN))) continue;       // (nothing grows in mud or in melt water)
                if (drift < (k == FF_LILY ? 0.60f : 0.52f) - (riv && q.pond ? 0.10f : 0.0f)) continue;
                y = geo_terrain_height(px, pz);
                if (k == FF_REED) { if (riv ? (e < -0.35f || e > 0.55f || q.slope > 0.06f || r1 > 0.8f) : (y < level - 0.50f || y > level + 0.14f)) continue; if (r1 > 0.35f + 2.2f * (drift - 0.52f)) continue;
                } else if (riv && q.pond) { if (y > q.y - 0.35f || y < q.y - 1.6f || r1 > 0.45f) continue;
                } else if (riv || y > level - 0.35f || y < level - 1.5f || r1 > 0.25f + 2.0f * (drift - 0.60f)) continue;
                if (!riv && geo_coast(px, pz) < 1.0f) continue;               // (nor by the salt sea)
                if (!riv) {                                                  // (not in the surf: where the wind has a long way over open water, waves break)
                    int open_ = 0; for (int a = 0; a < 8; a++) { const float c = cosf(0.785398f * (float)a), s = sinf(0.785398f * (float)a); if (geo_terrain_height(px + 45.0f * c, pz + 45.0f * s) < level - 1.0f && geo_terrain_height(px + 110.0f * c, pz + 110.0f * s) < level - 1.0f) open_++; }
                    if (open_ >= (k == FF_LILY ? 2 : 3)) continue;
                }
                if (k == FF_LILY) y = (riv ? q.y : level) + 0.075f;
            } else if (k == FF_DEER) {                                       // two to five together, where a meadow meets the woods
                const float G = 62.0f; const int gx = (int)floorf(px / G), gz = (int)floorf(pz / G); const uint32_t q = vg_ih(gx, gz, 311u);
                const float mx = ((float)gx + 0.2f + 0.6f * vg_h01(q)) * G, mz = ((float)gz + 0.2f + 0.6f * vg_h01(q ^ 0x9e3779b9u)) * G, wd = fl_wood(mx, mz), far_ = (px - mx) * (px - mx) + (pz - mz) * (pz - mz);
                if (w->rain > 0.5f || vg_h01(q ^ 0x51ed270bu) > 0.7f || wd < 0.30f || wd > 0.60f || far_ > 90.0f || r1 > 0.42f || fl_wood(px, pz) > 0.54f || geo_river_dist(px, pz, NULL) < 1.5f) continue;
                y = geo_terrain_height(px, pz); const float ex = geo_terrain_height(px + 1.5f, pz) - geo_terrain_height(px - 1.5f, pz), ez = geo_terrain_height(px, pz + 1.5f) - geo_terrain_height(px, pz - 1.5f);
                if (y < 1.0f || y > g->treeline || ex * ex + ez * ez > 1.7f) continue;
                id = r2 > 0.82f ? fl__named(f, "deer c") : idb; if (id < 0) id = ida;
                turn = 6.2831853f * vg_h01(q ^ 0x2545f491u) + 2.2f * (r3 - 0.5f);      // (they face about the same way: into the wind)
            } else {
                const float wood = fl_wood(px, pz), in = vg_smooth(0.50f, 0.58f, wood), edge = in * (1.0f - vg_smooth(0.58f, 0.64f, wood)), drift = vg_vnoise(px * 0.11f, pz * 0.11f, 71u + (uint32_t)k);
                const float old = in > 0.0f ? fl_old(px, pz) : 0.0f; const bool gap = old > 0.5f && fl__gap(px, pz);
                const float want = old > 0.5f ? (k == FF_LITTER ? 0.95f : k == FF_LOG ? 0.70f : k == FF_STUMP ? 0.10f : k == FF_MUSH ? 0.60f * vg_smooth(0.40f, 0.60f, drift) : k == FF_THROWN ? 0.35f : k == FF_SNAG ? 0.50f : k == FF_BRANCH ? 0.85f : k == FF_SAPLING ? (gap ? 0.75f : 0.10f) : k == FF_GREAT ? (gap ? 0.95f : 0.30f) : k == FF_HULK ? 0.42f : (gap ? 0.5f : 0.0f)) * (k == FF_MUSH || k == FF_HULK || k == FF_GREAT ? 1.0f : in)
                    : k >= FF_GREAT ? 0.0f : k == FF_LITTER ? 0.85f * in : k == FF_LOG ? 0.42f * in : k == FF_STUMP ? 0.28f * in : k == FF_MUSH ? 0.30f * in * vg_smooth(0.45f, 0.65f, drift) : k == FF_THROWN ? 0.42f * in * vg_smooth(0.56f, 0.62f, wood) : k == FF_SNAG ? 0.38f * in : k == FF_BRANCH ? 0.55f * in : k == FF_SAPLING ? 0.62f * in * vg_smooth(0.52f, 0.68f, vg_vnoise(px * 0.045f, pz * 0.045f, 81u)) + 0.05f * in : 0.60f * edge * vg_smooth(0.50f, 0.70f, drift);      // (young trees where an old one fell: the light comes in there)
                if (r1 > want * (k == FF_GREAT || k == FF_HULK || k == FF_THROWN || k == FF_SNAG ? 1.0f : 0.35f + 0.65f * fl_under)) continue;
                y = geo_terrain_height(px, pz);
                if (old > 0.5f && k != FF_LITTER && k != FF_MUSH && k != FF_BRANCH && fl__great_near(px, pz) < (k == FF_GREAT || k == FF_HULK ? 3.4f : 1.9f)) continue;
                if (y > g->treeline - 4.0f || y < 0.4f || geo_burnt(px, pz) > 0.3f || geo_river_dist(px, pz, NULL) < 0.6f || (k != FF_LITTER && fl__off_path(px, pz) < (k == FF_THROWN ? 1.0f : 0.8f)) || wy_yard(px, pz)) continue;
                const float s = 1.2f, gx = geo_terrain_height(px + s, pz) - geo_terrain_height(px - s, pz), gz = geo_terrain_height(px, pz + s) - geo_terrain_height(px, pz - s);
                if (k == FF_SAPLING && geo_pond_count() && geo_pond_dist(px, pz, NULL) < 8.0f) continue;      // (they would hide the pond)
                if (gx * gx + gz * gz > (k == FF_LITTER || k == FF_SAPLING ? 5.0f : 2.2f)) continue;
                if (k == FF_SAPLING) id = vg_vnoise(px * 0.0032f, pz * 0.0032f, 23u) + (y - 18.0f) * 0.012f > 0.52f ? idb : cold ? -1 : ida;
                if (id < 0) continue;
                if (k == FF_LITTER && needles >= 0 && vg_vnoise(px * 0.0032f, pz * 0.0032f, 23u) + (y - 18.0f) * 0.012f > 0.56f) id = needles;      // (= fl__pick: where pine and spruce stand)
                if ((k == FF_LOG || k == FF_THROWN || k == FF_GREAT) && gx * gx + gz * gz > 0.02f) turn = atan2f(-gx, gz) + 0.5f * (r3 - 0.5f);      // (a trunk comes to rest across the slope)
            }
            FlInst *o = &f->all[n++];
            o->x = px; o->z = pz; o->scale = 0.75f + 0.5f * r4; o->rad = f->p[id].rr * o->scale; o->id = (float)id; o->yaw = turn; o->y = y + (k == FF_LILY ? 0.0f : k == FF_LITTER ? 0.025f : k == FF_LOG ? -0.10f * f->p[id].height : -0.02f);
            if (k == FF_GREAT || k == FF_HULK) o->scale = 0.85f + 0.3f * r4;
            if (k == FF_THROWN || k == FF_GREAT) { const float L = 0.42f * 2.0f * f->p[id].radius * o->scale, c = cosf(turn), s = sinf(turn), a = wy_mesh(px - 0.5f * L * c, pz - 0.5f * L * s), b = wy_mesh(px + 0.5f * L * c, pz + 0.5f * L * s); o->rad = (b - a) / L; o->y = fmaxf(0.5f * (a + b), wy_mesh(px, pz) - 0.10f) + 0.10f; }      // (it lies as the slope does)
            o->need = -1.0f;
            if (k == FF_GREAT && id == idb) {                    // young trees that have come up on the rotting trunk: there they are out of the leaves and have the first light
                const float c = cosf(turn), s = sinf(turn), L = f->p[id].radius * o->scale, tilt = o->rad, up = 1.10f * o->scale, ty = o->y; const int sp = cold ? fl__named(f, "sapling b") : r1 < 0.4f ? fl__named(f, "sapling b") : fl__named(f, "sapling a");
                for (int i = 0; i < 5 && n < FL_MAX && sp >= 0; i++) { const uint32_t q = vg_hash(h + 60u + (uint32_t)i); const float t = (vg_h01(q) - 0.5f) * 1.5f * L; if (geo_pond_count() && geo_pond_dist(px + t * c, pz + t * s, NULL) < 3.0f) continue; FlInst *b = &f->all[n++]; b->scale = 0.35f + 0.55f * vg_h01(q + 1u); b->x = px + t * c; b->z = pz + t * s; b->y = ty + tilt * t + up * (0.86f - 0.12f * t / L); b->rad = f->p[sp].rr * b->scale; b->id = (float)sp; b->yaw = 6.28f * vg_h01(q + 2u); b->need = -1.0f; }
            }
        }
    }
    if (SDL_getenv("FL_COUNT")) for (int q = 0; q < f->np; q++) { int c = 0, at = 0; for (int i = 0; i < n; i++) if ((int)f->all[i].id == q) { c++; at = i; } if (c && strchr("dskwm", f->p[q].name[0])) SDL_Log("count %s %d, last at %.1f %.1f %.1f", f->p[q].name, c, (double)f->all[at].x, (double)f->all[at].y, (double)f->all[at].z); }
    return n;
}
static void fl__list(Flora *f, const r_veg *g, const r_weather *season, float level, float decor, float far_, const float cam[3], float Rt, float Rb, float sc, bool painted, const float *clear) {      // everything that stands around the camera
    const float Ct = 7.0f, Cb = 3.2f;
    float key[12] = { floorf(cam[0] / 8.0f), floorf(cam[2] / 8.0f), Rt, Rb, g->tree_density * sc, g->bush_density * sc, g->tree_size, g->treeline, geo_terrain_world(), floorf(season->bare * 32.0f + 0.5f) / 32.0f, floorf(season->bloom * 32.0f + 0.5f) / 32.0f,
        (float)((season->autumn > 0.4f) + 2 * (season->autumn > 0.2f) + 4 * (season->wet > 0.3f) + 8 * (season->lying > 0.4f) + 16 * (season->lying > 0.5f) + 32 * (season->ice > 0.1f) + 64 * (int)(decor * 4.0f + 0.5f) + 1024 * (int)(fl_under * 2.0f + 0.5f) + 8192 * (cam[1] < level)) + level * 0.01f };
    if (f->nall >= 0 && !memcmp(key, f->key, sizeof key)) return;
    memcpy(f->key, key, sizeof key);
    int n = 0;
    for (int kd = 0; kd < 3; kd++) {                                          // trees, bushes, the undergrowth of the woods (ferns, near only)
        const float C = kd == 2 ? 1.7f : kd ? Cb : Ct, R = kd == 2 ? Rb * 0.42f : kd ? Rb : Rt, dens = kd ? key[5] : key[4];
        if (kd == 2 && f->np < 16) continue;
        if (R < C || dens <= 0.0f) continue;
        const int c0 = (int)floorf((cam[0] - R) / C), c1 = (int)floorf((cam[0] + R) / C), d0 = (int)floorf((cam[2] - R) / C), d1 = (int)floorf((cam[2] + R) / C);
        for (int cz = d0; cz <= d1; cz++) for (int cx = c0; cx <= c1; cx++) {
            uint32_t h = vg_ih(cx, cz, 31u + (uint32_t)kd);
            float px = ((float)cx + 0.1f + 0.8f * vg_h01(h)) * C, pz = ((float)cz + 0.1f + 0.8f * vg_h01(h * 747796405u + 1u)) * C, dx = px - cam[0], dz = pz - cam[2];
            if (dx * dx + dz * dz > R * R || n >= FL_MAX || fmaxf(fabsf(px), fabsf(pz)) > 0.5f * geo_terrain_world() - 2.0f) continue;      // (nothing past the edge of the world)
            if (clear && kd == 0 && px > clear[0] && px < clear[2] && pz > clear[1] && pz < clear[3]) continue;
            float r1 = vg_h01(h ^ 0x68bc21ebu), r2 = vg_h01(h ^ 0x2545f491u), r3 = vg_h01(h ^ 0x7a3b9c15u), r4 = vg_h01(h ^ 0x1234567u), r5 = vg_h01(h ^ 0x51ed270bu);
            float wood = fl_wood(px, pz);
            float in = vg_smooth(0.50f, 0.58f, wood), edge = in * (1.0f - vg_smooth(0.58f, 0.64f, wood));
            float want = kd ? 0.03f + 0.10f * vg_vnoise(px * 0.012f, pz * 0.012f, 9u) + 0.55f * edge : 0.95f * in + 0.018f;       // (a lone tree here and there; bushes along the edge of a wood)
            if (kd == 2) want = (0.75f * in + 0.10f * vg_smooth(0.42f, 0.52f, wood)) * vg_smooth(0.22f, 0.52f, vg_vnoise(px * 0.09f, pz * 0.09f, 51u));      // (in drifts)
            const float old = in > 0.2f ? fl_old(px, pz) : 0.0f; const bool ancient = old > 0.5f, gap = ancient && fl__gap(px, pz);      // (the forest that nobody has cut: few trees and old ones, dark between them; where one fell, a crowd of young ones)
            if (ancient) want = kd == 0 ? (gap ? 0.45f : 0.34f) : kd == 1 ? (gap ? 0.40f : 0.02f) : fminf(want * (gap ? 1.6f : 1.15f) + (gap ? 0.25f : 0.04f), 0.95f);
            if (kd == 2) want *= 0.35f + 0.65f * fl_under;
            const float wet = kd == 2 || ancient ? -1.0f : geo_wet(px, pz); float room = 1.0f;
            if (wet >= 0.0f) {                                                // a land that knows its water: more grows where it is damp, and in a wood each tree has to win its place
                want *= 0.55f + 1.1f * vg_smooth(0.12f, 0.45f, wet);
                if (kd == 0 && in > 0.3f) {
                    const float me = vg_h01(h ^ 0x68bc21ebu ^ 0x3c6ef372u) + 0.5f * wet; float shade = 0.0f;
                    for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) {
                        if (!a && !b) continue;
                        const uint32_t g2 = vg_ih(cx + a, cz + b, 31u); const float ox = ((float)(cx + a) + 0.1f + 0.8f * vg_h01(g2)) * C - px, oz = ((float)(cz + b) + 0.1f + 0.8f * vg_h01(g2 * 747796405u + 1u)) * C - pz, them = vg_h01(g2 ^ 0x68bc21ebu ^ 0x3c6ef372u) + 0.5f * wet - me;
                        if (them > 0.0f) shade += them * vg_smooth(9.0f, 3.5f, sqrtf(ox * ox + oz * oz)) * (vg_h01(g2 ^ 0x68bc21ebu) < 0.95f * in ? 1.0f : 0.0f);
                    }
                    if (shade > 1.05f) continue;                              // (it did not make it)
                    room = 1.18f - 0.62f * vg_smooth(0.05f, 0.95f, shade);
                }
            }
            if (r1 > want * dens) continue;
            float y = geo_terrain_height(px, pz), e = 1.5f;
            if (geo_pond_count()) { int q = 0; const float d = geo_pond_dist(px, pz, &q); if (d < (geo_pond_get(q)->kind == GEO_POND_MUD ? 6.5f : 4.0f)) continue; }
            if (geo_cave_count()) { GeoCavePt cp; if (geo_cave_dist(px, pz, &cp) < 3.0f && geo_terrain_height(px, pz) < cp.y + cp.h + 1.5f) continue; }      // (a mouth stays open)
            if (geo_burnt(px, pz) > 0.3f || (wo.moor > 0.5f && kd < 2 && r3 > 0.3f)) continue;
            if (y > g->treeline - 8.0f * r2 || y < 0.4f || geo_river_dist(px, pz, NULL) < (kd == 0 ? 1.6f : kd == 1 ? 0.8f : 0.3f)) continue;
            float gx = geo_terrain_height(px + e, pz) - geo_terrain_height(px - e, pz), gz = geo_terrain_height(px, pz + e) - geo_terrain_height(px, pz - e), ny = 2.0f * e / sqrtf(gx * gx + gz * gz + 4.0f * e * e);
            if (ancient && kd < 2 && fl__great_near(px, pz) < (kd ? 2.2f : 4.6f)) continue;
            if (wy_yard(px, pz)) continue;                                     // (the farm's: a paddock is grazed)
            if (ny < 0.70f + 0.12f * r3) continue;                            // (too steep)
            if (!painted && fl__off_path(px, pz) < (kd == 0 ? 0.5f : 0.9f)) continue;      // (nobody walks through a tree: the path was there first)
            float kindn = vg_vnoise(px * 0.0032f, pz * 0.0032f, 23u);
            const float dmp = geo_damp(px, pz), bank = kd ? 99.0f : fminf(geo_river_dist(px, pz, NULL), level > -900.0f ? (y - level) * 6.0f : 99.0f); if (dmp >= 0.0f) kindn += (wet >= 0.0f ? 0.22f : 0.16f) * (0.34f - dmp);                 // (pine and spruce on the dry ridges, oak and beech in the damp hollows)
            int id = kd == 2 ? 14 + (r3 > 0.6f) : kd == 0 && f->alder >= 0 && y < 45.0f && (bank < 16.0f || dmp > 0.60f) && r2 < (bank < 9.0f ? 0.85f : 0.60f) ? f->alder + (r3 > 0.6f) : wet > 0.52f && kd == 0 && r2 < 0.55f ? 4 + (r3 > 0.5f) : fl__pick(f, kindn, r3, r2, y, kd == 1, edge);
            if (id >= f->np) id = f->np - 1;
            const float code = kd < 2 ? fl__autumn(f->p[id].name) : 0.0f; const bool beech = code == 2.0f;
            if (kd < 2 && f->nkin[id]) id = fl__kin(f, id, in, edge, vg_smooth(0.60f, 0.75f, vg_vnoise(px * 0.045f, pz * 0.045f, 81u)), vg_h01(h ^ (kd == 1 ? 0x27d4eb2fu : 0x5bd1e995u)));      // (the young ones in patches: where an old tree fell)
            if (ancient && kd == 0) { const char *const N[4] = { "beech c", "beech d", "oak d", "birch d" }; const int w = gap ? (r2 < 0.35f ? 1 : r2 < 0.6f ? 2 : 3) : r2 < 0.62f ? 0 : 1, t = fl__named(f, N[w]); if (t >= 0) id = t; }
            // the time of the year: a tree has its own day to lose its leaves (some beeches keep theirs, brown, till spring), and some of the birches, the lone trees and the bushes at the edge of a wood are the ones that blossom
            float day = vg_h01(h ^ 0x3c6ef372u);
            if (key[9] > 0.0f && kd < 2 && day < key[9] * (beech ? 0.85f : 1.0f) + (key[9] >= 1.0f && !beech ? 1.0f : 0.0f)) id = f->bare[id];
            else if (key[10] > 0.0f && kd < 2 && (kd == 1 ? r5 < 0.62f && id != 12 : f->p[id].kind == 0 && r4 < 0.10f + 0.50f * fmaxf(edge, 1.0f - in)) && day < key[10] * 1.05f) { int b = f->bloom[kd == 1 ? 2 : r2 > 0.6f]; if (b >= 0) id = b; }
            float s = room * (0.72f + 0.45f * r4) * g->tree_size * (1.0f - 0.35f * vg_smooth(g->treeline - 22.0f, g->treeline, y)) * (!kd && in > 0.9f ? 1.12f : 1.0f);      // (smaller toward the tree line, taller in the thick of a wood)
            if (kd == 2) s *= 1.7f + 0.9f * r2;                                 // (the recipe's fern is a young one: bracken stands knee to hip high)
            FlInst *o = &f->all[n++];
            o->x = px; o->z = pz; o->scale = s; o->rad = f->p[id].rr * s; o->id = (float)id; o->yaw = r5 * 6.2831853f; o->y = y - 0.06f; o->need = painted ? r2 * 0.9f : -1.0f;      // (a painted world says itself where it is green)
        }
    }
    if (!painted && fl_oldw[3] > 0.5f && Rt > 1.0f && g->tree_density > 0.0f) {      // the giants
        const int go = fl__named(f, "great oak"), gb = fl__named(f, "great beech"), m = (int)ceilf((fl_oldw[2] + 16.0f) / FL_GREAT), x0 = (int)floorf(fl_oldw[0] / FL_GREAT), z0 = (int)floorf(fl_oldw[1] / FL_GREAT);
        if (go >= 0 && gb >= 0) for (int cz = z0 - m; cz <= z0 + m; cz++) for (int cx = x0 - m; cx <= x0 + m; cx++) {
            float x, z; if (!fl__great(cx, cz, &x, &z)) continue; const float dx = x - cam[0], dz = z - cam[2]; if (dx * dx + dz * dz > Rt * Rt || n >= FL_MAX) continue;
            const float e = 1.5f, gx = geo_terrain_height(x + e, z) - geo_terrain_height(x - e, z), gz = geo_terrain_height(x, z + e) - geo_terrain_height(x, z - e); if (gx * gx + gz * gz > 5.5f) continue;
            const uint32_t h = vg_ih(cx, cz, 409u); const bool oak = vg_h01(h) < 0.46f; int id = oak ? go : gb; if (key[9] > 0.0f && vg_h01(h + 3u) < key[9] * (oak ? 1.0f : 0.85f) + (key[9] >= 1.0f && oak ? 1.0f : 0.0f)) id = f->bare[id];
            FlInst *o = &f->all[n++]; o->x = x; o->z = z; o->scale = (oak ? 0.95f : 0.80f) + 0.25f * vg_h01(h + 1u); o->rad = f->p[id].rr * o->scale; o->id = (float)id; o->yaw = 6.2831853f * vg_h01(h + 2u); o->y = geo_terrain_height(x, z) - 0.10f - 0.12f * sqrtf(gx * gx + gz * gz); o->need = -1.0f;
        }
    }
    if (!painted && decor > 0.02f && Rb > 1.0f) n = fl__floor(f, g, season, cam, (0.5f + 0.5f * decor) * far_, level, clear, n);
    if (!painted) for (int i = 0; i < wy_nthing && n < FL_MAX; i++) {        // what people have built
        const WyThing *t = &wy_thing[i]; const float dx = t->x - cam[0], dz = t->z - cam[2], far2 = t->far_ * (0.6f + 0.4f * decor) * far_; int id = f->thing[t->name]; if (id < 0 || dx * dx + dz * dz > far2 * far2) continue;
        if (t->name >= WT_HEDGE_A) { if (season->bloom > 0.5f && (t->name == WT_HEDGE_B || t->name == WT_APPLE)) id = f->bloom[t->name == WT_APPLE] >= 0 ? f->bloom[t->name == WT_APPLE ? 1 : 2] : id; else if (season->bare > 0.5f && f->bare[id] >= 0) id = f->bare[id]; }      // (hedges and apple trees go with the seasons)
        FlInst *o = &f->all[n++]; o->x = t->x; o->z = t->z; o->scale = t->scale; o->rad = t->name >= WT_HEDGE_A ? f->p[id].rr * t->scale : t->tilt; o->id = (float)id; o->yaw = t->yaw; o->y = t->y; o->need = -1.0f;
    }
    fl__cam[0] = cam[0]; fl__cam[1] = cam[2];
    SDL_qsort(f->all, (size_t)n, sizeof(FlInst), fl__near);                 // near to far: what is behind is hidden sooner
    f->nall = n;
    if (SDL_getenv("FL_LOG")) for (int i = 0; i < n; i++) { const FlInst *q = &f->all[i]; if (f->p[(int)q->id].kind < 3 || !strncmp(f->p[(int)q->id].name, "deer", 4) || !strncmp(f->p[(int)q->id].name, "thrown", 6) || !strncmp(f->p[(int)q->id].name, "snag", 4)) SDL_Log("TREE %s %.1f %.2f %.1f s%.2f", f->p[(int)q->id].name, q->x, q->y, q->z, q->scale); }
    f->nweb = 0;                                                            // a web on some bushes, at the sunny edge of their leaves; and between a trunk and its lowest branch
    if (season->bare < 0.6f) for (int i = 0; i < n && f->nweb < 32; i++) {
        const FlInst *q = &f->all[i]; const FlPlant *p = &f->p[(int)q->id]; const float dx = q->x - cam[0], dz = q->z - cam[2]; const uint32_t h = vg_hash((uint32_t)(int)(q->x * 97.0f) ^ vg_hash((uint32_t)(int)(q->z * 89.0f)));
        if (dx * dx + dz * dz > 24.0f * 24.0f) break;
        if (p->kind == 3 || p->kind == 1) continue;
        for (int k = 0; k < (p->kind == 2 ? 3 : 1) && f->nweb < 32; k++) {
            const uint32_t g = vg_hash(h + (uint32_t)k * 77u); if (vg_h01(g) > 0.45f) continue;
            const float a = 6.2831853f * vg_h01(g + 1u), bush = p->kind == 2 ? 1.0f : 0.0f, o = bush * (0.95f * q->rad) + (1.0f - bush) * 0.28f, y = bush * (0.35f + 0.45f * vg_h01(g + 2u)) * p->height * q->scale + (1.0f - bush) * (1.3f + 0.5f * vg_h01(g + 2u)), cm = floorf(12.0f + 11.0f * vg_h01(g + 3u));
            float *w = f->web[f->nweb++]; w[0] = q->x + o * cosf(a); w[2] = q->z + o * sinf(a); w[1] = fmaxf(q->y + y, geo_terrain_height(w[0], w[2]) + 0.35f + 0.3f * vg_h01(g + 4u)); w[3] = cm * 10.0f + a; if (SDL_getenv("FL_LOG")) SDL_Log("WEB %s %.2f %.2f %.2f a%.2f cm%.0f", p->name, w[0], w[1], w[2], a, cm);
        }
    }
}
// the canopy map: drawn again when the plants around the camera were listed again or the sun moved. Called before the frame's light block is used: it needs can0 and can1
static bool slen_ok(float sy) { return sy > 0.232f; }                   // (13 degrees)
static void fl__canopy(R *r, SDL_GPUCommandBuffer *cmd, const r_view *v) {
    Flora *f = r->flora;
    if (!f || !v) return;
    float l = sqrtf(r->sun[0] * r->sun[0] + r->sun[1] * r->sun[1] + r->sun[2] * r->sun[2]), sx = -r->sun[0] / l, sy = -r->sun[1] / l, sz = -r->sun[2] / l;
    const bool shapes = r->near_shadows && r->fl_decor > 0.25f && slen_ok(sy), low = sy < 0.06f;                                            // (no sun to speak of: the woods still close off the sky)
    if (f->nall < 1 || (!r->veg.trees && !r->veg.bushes) || (r->dbg & 2097152)) { f->can0[3] = 0.0f; return; }
    float kx = low ? 0.0f : sx / sy, kz = low ? 0.0f : sz / sy, slen = sqrtf(kx * kx + kz * kz), key[9] = { shapes ? floorf(v->cam_pos[0] * 0.4f) : f->key[0], shapes ? floorf(v->cam_pos[2] * 0.4f) + f->key[0] * 0.013f + f->key[1] * 0.0017f : f->key[1], sx, sy, sz, (float)f->nall, r->veg.trees, shapes ? -1.0f : r->veg.bushes };
    if (f->nall && f->all[0].need >= 0.0f) for (int l = 0; l < VT_LEVELS; l++) key[8] = key[8] * 1.7f + r->vt_c[l][0] * 0.013f + r->vt_c[l][1] * 0.029f + (r->vt_ok[l] ? 1.0f : 0.0f);      // (what grows depends on the ground's paint: once more when that has been painted)
    if (f->can0[3] > 0.5f && !memcmp(key, f->ckey, sizeof key)) return;
    memcpy(f->ckey, key, sizeof key);
    const float tx = f->cm / (float)f->csz, gy = geo_terrain_height(v->cam_pos[0], v->cam_pos[2]);
    f->can0[0] = floorf((v->cam_pos[0] - gy * kx) / tx) * tx; f->can0[1] = floorf((v->cam_pos[2] - gy * kz) / tx) * tx; f->can0[2] = 1.0f / f->cm; f->can0[3] = gy + 200.0f;
    f->can1[0] = kx; f->can1[1] = kz; f->can1[2] = GEO_HMIN; f->can1[3] = 1.0f / (GEO_HRANGE + 40.0f);
    float (*map)[4] = (float (*)[4])SDL_MapGPUTransferBuffer(r->dev, f->ctb, true);
    if (!map) { f->can0[3] = 0.0f; return; }
    int n = 0;
    for (int i = 0; i < f->nall; i++) {
        const FlInst *q = &f->all[i];
        const FlPlant *p = &f->p[(int)q->id];
        if (p->kind == 3) continue;                                           // (a fern shades nothing that matters)
        float cy = q->y + p->cy * q->scale, ry = p->ry * q->scale, a = sqrtf(q->rad * q->rad + ry * ry * slen * slen), x = q->x - cy * kx, z = q->z - cy * kz;
        if ((low || fabsf(x - f->can0[0]) > f->cm * 0.5f + a || fabsf(z - f->can0[1]) > f->cm * 0.5f + a) &&
            (fabsf(q->x - f->can0[0] - gy * kx) > f->cm * 0.5f + q->rad * 2.6f || fabsf(q->z - f->can0[1] - gy * kz) > f->cm * 0.5f + q->rad * 2.6f)) continue;      // (in neither map)
        float *o = map[n * 3], *e = map[n * 3 + 1];
        map[n * 3 + 2][0] = q->need; map[n * 3 + 2][1] = map[n * 3 + 2][2] = map[n * 3 + 2][3] = 0.0f;
        o[0] = x; o[1] = z; o[2] = a * 1.05f; o[3] = q->rad * 1.10f;
        e[0] = cy + ry * 0.25f; e[1] = (p->kind == 2 ? 0.85f : 0.95f) * (p->name[0] == 'w' ? 0.34f : p->name[0] == 'b' && p->name[1] == 'l' ? 0.80f : 1.0f); e[2] = q->yaw; e[3] = cy;
        n++;
    }
    SDL_UnmapGPUTransferBuffer(r->dev, f->ctb);
    // the near part: whatever's shadow falls on the ground around the camera. Not under a low sun: then that is a whole wood, each tree so far off that its shadow is a blur
    int nn = 0, nk[FL_PLANTS][2] = { { 0 } }, nf[FL_PLANTS][2] = { { 0 } };
    if (shapes && f->npipe && r->veg.trees > 0.0f) {
        static uint8_t lev[FL_NEARS]; static FlInst tmp[FL_NEARS];
        for (int i = 0; i < f->nall && nn < FL_NEARS; i++) {
            const FlInst *q = &f->all[i]; const FlPlant *p = &f->p[(int)q->id];
            if (!strncmp(p->name, "litter", 6) || !strcmp(p->name, "needles") || !strcmp(p->name, "lilies")) continue;
            const float top = p->height * q->scale, wd = p->radius * q->scale, x0 = q->x - q->y * kx - f->can0[0], z0 = q->z - q->y * kz - f->can0[1], x1 = x0 - top * kx, z1 = z0 - top * kz, H = (f->cm * 0.125f) * 0.5f + wd;
            if (fminf(x0, x1) > H || fmaxf(x0, x1) < -H || fminf(z0, z1) > H || fmaxf(z0, z1) < -H) continue;
            const float dx = q->x - v->cam_pos[0], dz = q->z - v->cam_pos[2]; const int l = 1.4f * fmaxf(top, wd * 1.8f) * r->lod_px < r->fl_k0 * sqrtf(dx * dx + dz * dz + 1.0f) && p->num[1] ? 1 : 0;      // (about the mesh that is drawn)
            tmp[nn] = *q; tmp[nn].id = q->id; lev[nn] = (uint8_t)l; nk[(int)q->id][l]++; nn++;
        }
        int at = 0, w[FL_PLANTS][2]; for (int l = 0; l < 2; l++) for (int k = 0; k < f->np; k++) { nf[k][l] = w[k][l] = at; at += nk[k][l]; }
        FlInst *o = nn ? (FlInst *)SDL_MapGPUTransferBuffer(r->dev, f->ntb, true) : NULL;
        if (o) { for (int i = 0; i < nn; i++) o[w[(int)tmp[i].id][lev[i]]++] = tmp[i]; SDL_UnmapGPUTransferBuffer(r->dev, f->ntb); } else nn = 0;
    }
    f->nnear = nn;
    if (shapes && f->npipe) f->can0[2] = -f->can0[2];      // (the shaders: the near map holds something; even when that is nothing but sun)
    if (n) {
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTransferBufferLocation src = { f->ctb, 0 };
        SDL_GPUBufferRegion dst = { f->cinst, 0, (Uint32)n * 48 };
        SDL_UploadToGPUBuffer(cp, &src, &dst, true);
        if (nn) { SDL_GPUTransferBufferLocation s2 = { f->ntb, 0 }; SDL_GPUBufferRegion d2 = { f->ninst, 0, (Uint32)nn * (Uint32)sizeof(FlInst) }; SDL_UploadToGPUBuffer(cp, &s2, &d2, true); }
        SDL_EndGPUCopyPass(cp);
    }
    SDL_GPUColorTargetInfo ct;
    SDL_zero(ct);
    ct.texture = f->can; ct.load_op = SDL_GPU_LOADOP_CLEAR; ct.store_op = SDL_GPU_STOREOP_STORE; ct.cycle = true;
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &ct, 1, NULL);
    if (pass && n) {
        struct { float c0[4], c1[4], dir[4], lv[VT_LEVELS + 2][4]; } u;
        r__vt_block(r, u.lv);
        SDL_GPUTextureSamplerBinding cs = { r->vt, r->smp_vt ? r->smp_vt : r->smp_lin };
        SDL_BindGPUVertexSamplers(pass, 0, &cs, 1);
        memcpy(u.c0, f->can0, sizeof u.c0); memcpy(u.c1, f->can1, sizeof u.c1);
        u.dir[0] = slen > 1e-4f ? kx / slen : 1.0f; u.dir[1] = slen > 1e-4f ? kz / slen : 0.0f; u.dir[2] = u.dir[3] = 0.0f;
        SDL_GPUBufferBinding vb = { f->cinst, 0 };
        SDL_BindGPUGraphicsPipeline(pass, f->cpipe);
        SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
        SDL_GPUViewport vp = { 0.0f, 0.0f, (float)f->csz, (float)f->csz, 0.0f, 1.0f };
        SDL_SetGPUViewport(pass, &vp);
        SDL_PushGPUVertexUniformData(cmd, 0, &u, sizeof u);
        const float fu[4] = { slen, 0.0f, 0.0f, 0.0f };
        SDL_PushGPUFragmentUniformData(cmd, 0, fu, sizeof fu);
        if (!low) SDL_DrawGPUPrimitives(pass, 6, (Uint32)n, 0, 0);
        vp.y = (float)f->csz; vp.w = vp.h = (float)(f->csz / 2);            // below it, half as large: the crowns from straight above (canopy_sky)
        SDL_SetGPUViewport(pass, &vp);
        u.dir[2] = 1.0f;
        SDL_PushGPUVertexUniformData(cmd, 0, &u, sizeof u);
        SDL_DrawGPUPrimitives(pass, 6, (Uint32)n, 0, 0);
    }
    if (pass && nn) {
        struct { float c0[4], c1[4], dir[4], lv[VT_LEVELS + 2][4]; } u;
        r__vt_block(r, u.lv); memcpy(u.c0, f->can0, sizeof u.c0); memcpy(u.c1, f->can1, sizeof u.c1); u.dir[0] = 1.0f / (f->cm * 0.125f); u.dir[1] = u.dir[2] = u.dir[3] = 0.0f;
        SDL_GPUTextureSamplerBinding cs = { r->vt, r->smp_vt ? r->smp_vt : r->smp_lin }, ts = { f->tile, f->smp };
        SDL_GPUBufferBinding vb[2] = { { f->vb, 0 }, { f->ninst, 0 } }, ib = { f->ib, 0 };
        SDL_GPUViewport vp = { (float)f->csz, 0.0f, (float)f->csz, (float)f->csz, 0.0f, 1.0f }; SDL_Rect sc = { f->csz, 0, f->csz, f->csz };
        SDL_BindGPUGraphicsPipeline(pass, f->npipe); SDL_SetGPUViewport(pass, &vp); SDL_SetGPUScissor(pass, &sc);
        SDL_BindGPUVertexSamplers(pass, 0, &cs, 1); SDL_BindGPUFragmentSamplers(pass, 0, &ts, 1);
        SDL_BindGPUVertexBuffers(pass, 0, vb, 2); SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        SDL_PushGPUVertexUniformData(cmd, 0, &u, sizeof u);
        for (int l = 0; l < 2; l++) for (int k = 0; k < f->np; k++) if (nk[k][l]) SDL_DrawGPUIndexedPrimitives(pass, f->p[k].num[l], (Uint32)nk[k][l], f->p[k].first[l], (Sint32)f->p[k].base[l], (Uint32)nf[k][l]);
    }
    if (pass) SDL_EndGPURenderPass(pass);
}
// this frame's instances: what is in view, sorted by plant and level
// the deer: each grazes near the place where it was put, takes some steps, looks up; it watches who comes nearer than 38 m and trots off from who comes nearer than 13. Told by the clock that the wind goes by
static bool fl__trunk(const Flora *f, float x, float z) {          // a trunk, a wall or a fallen tree right there
    for (int i = 0; i < f->nall; i++) {
        const FlInst *q = &f->all[i]; const float dx = q->x - x, dz = q->z - z, d2 = dx * dx + dz * dz; if (d2 > 60.0f) continue;
        const FlPlant *p = &f->p[(int)q->id]; if (p->kind < 2 ? d2 < 1.1f : p->kind == 2 ? d2 < 0.8f : p->name[0] == 't' || p->name[0] == 'w' || !strncmp(p->name, "fen", 3) || !strcmp(p->name, "barn")) {
            if (p->kind < 3) return true; const float c = cosf(q->yaw), s = sinf(q->yaw), u = -(dx * c + dz * s), v = dx * s - dz * c, L = p->name[0] == 'b' || p->name[0] == 'c' ? 7.0f : p->radius * q->scale, W = p->name[0] == 'b' ? 4.5f : 0.8f; if (fabsf(u) < L && fabsf(v) < W) return true; }
    }
    return false;
}
static void fl__deer(R *r, Flora *f, const r_view *v) {
    const float dt = fminf(r->frame_dt, 0.1f), wl = r->water.on ? r->water.level : -1e3f; float key = 0.0f; f->deer_frame++;
    for (int i = 0; i < f->nall; i++) {
        FlInst *q = &f->all[i]; const FlPlant *p = &f->p[(int)q->id];
        if (p->kind != 3 || strncmp(p->name, "deer", 4) || p->name[5] == 'a') continue;
        struct FlDeer *d = NULL, *old = NULL;                       // (known by where it lives, which its yaw and size do not change)
        const uint32_t seed = vg_hash((uint32_t)(int)(q->scale * 65536.0f) * 31u ^ (uint32_t)(int)q->id);
        for (int k = 0; k < f->ndeer && !d; k++) { struct FlDeer *e = &f->deer[k]; if (e->seed == seed && ((e->ox - q->x) * (e->ox - q->x) + (e->oz - q->z) * (e->oz - q->z) < 0.01f || (e->x == q->x && e->z == q->z))) d = e; if (!old || e->seen < old->seen) old = e; }
        if (!d) {
            if (f->ndeer < 48) d = &f->deer[f->ndeer++]; else if (old && old->seen < f->deer_frame - 2) d = old; else continue;
            memset(d, 0, sizeof *d); d->seed = seed; d->ox = d->hx = d->x = q->x; d->oz = d->hz = d->z = q->z; d->yaw = q->yaw; d->head = 1.0f; d->clock = 20.0f * vg_h01(seed + 5u); d->act = 0;
        }
        d->seen = f->deer_frame;
        const float cx = d->x - v->cam_pos[0], cz = d->z - v->cam_pos[2], far_ = sqrtf(cx * cx + cz * cz);
        float want = 0.0f, head = 1.0f, aim = d->yaw; bool turn = false;
        if (dt > 0.0f) {
            if (far_ < 13.0f && d->act != 3) { d->act = 3; d->clock = 3.0f; }
            d->clock -= dt;
            if (d->act == 3) {                                      // off, away from who came
                want = 4.2f; head = 0.0f; aim = atan2f(cz, cx) + 0.5f * (vg_h01(d->seed) - 0.5f); turn = true;
                if (far_ > 34.0f && d->clock < 0.0f) { d->act = 2; d->clock = 5.0f + 5.0f * vg_h01(d->seed + (uint32_t)d->seen); d->hx = d->x; d->hz = d->z; }      // (that is where it lives now)
            } else if (far_ < 38.0f && d->act != 2 && far_ < 26.0f + 12.0f * vg_h01(d->seed + 3u)) { d->act = 2; d->clock = 3.0f; }
            else if (d->clock < 0.0f) { const float u = vg_h01(d->seed + (uint32_t)d->seen * 7u); d->act = d->act == 0 ? (u < 0.65f ? 1 : 2) : 0; d->clock = d->act == 0 ? 6.0f + 10.0f * u : d->act == 1 ? 1.6f + 2.2f * u : 2.0f + 3.0f * u; }
            if (d->act == 0) head = 1.0f;
            else if (d->act == 1) { want = 0.55f; head = 0.45f; const float ex = d->hx - d->x, ez = d->hz - d->z; if (ex * ex + ez * ez > 25.0f) { aim = atan2f(ez, ex); turn = true; } else { aim = d->yaw + 0.6f * sinf((float)d->seen * 0.01f + (float)(d->seed & 7u)); turn = true; } }
            else if (d->act == 2) head = 0.0f;
            if (want > 0.0f) {                                      // not into the water, nor up a cliff
                const float X = d->x + 1.6f * cosf(d->yaw), Z = d->z + 1.6f * sinf(d->yaw), h0 = geo_terrain_height(d->x, d->z), h1 = geo_terrain_height(X, Z);
                if (h1 < wl + 0.15f || fabsf(h1 - h0) > 1.5f || geo_river_dist(X, Z, NULL) < 0.5f || fl__trunk(f, X, Z)) { aim = d->yaw + (d->seed & 1u ? 1.4f : -1.4f); turn = true; if (d->act == 1) want *= 0.3f; }
            }
            if (turn) { float a = aim - d->yaw; a -= 6.2831853f * floorf(a / 6.2831853f + 0.5f); const float most = (d->act == 3 ? 3.5f : 0.8f) * dt; d->yaw += a > most ? most : a < -most ? -most : a; }
            d->speed += (want - d->speed) * (1.0f - expf(-dt * 3.0f)); if (d->speed < 0.02f && want == 0.0f) d->speed = 0.0f;
            d->head += (head - d->head) * (1.0f - expf(-dt * (d->act == 3 ? 7.0f : 2.2f)));
            d->x += cosf(d->yaw) * d->speed * dt; d->z += sinf(d->yaw) * d->speed * dt;
            d->phase += 6.2831853f * d->speed / (0.55f + 0.33f * d->speed) * dt; if (d->phase > 6.2831853f) d->phase -= 6.2831853f;
        }
        q->x = d->x; q->z = d->z; q->y = geo_terrain_height(d->x, d->z) - 0.02f; q->yaw = d->yaw; q->rad = d->phase;
        q->need = -(1.0f + floorf(fmaxf(fminf(d->head, 1.0f), 0.0f) * 60.0f + 0.5f) + 0.9f * fminf(d->speed / 4.2f, 1.0f));      // (tree.vert takes it apart)
        if (far_ < 45.0f) key += floorf(d->x * 5.0f) + 0.37f * floorf(d->z * 5.0f);
    }
    if (key != f->deer_key) { f->deer_key = key; f->ckey[2] = 1e9f; }      // (one near by has moved: its shadow too)
}
static void fl__prepare(R *r, SDL_GPUCommandBuffer *cmd, const r_view *v, const FramePlan *plan) {
    Flora *f = r->flora;
    if (!f) return;
    memset(f->n, 0, sizeof f->n);
    f->npic = f->tris = 0;
    if (!v || (!r->veg.trees && !r->veg.bushes) || (r->dbg & 2097152)) return;
    const float wide = r__wide(r), sc = 1.0f - (plan->veg_error - 1.0f) / 3.0f * 0.5f;
    const float clear[4] = { r->rk_mlo[0] - 22.0f, r->rk_mlo[1] - 22.0f, r->rk_mhi[0] + 22.0f, r->rk_mhi[1] + 30.0f };      // (no tree in front of the model)
    fl_under = plan->under;
    fl__list(f, &r->veg, &r->weather, r->water.on ? r->water.level : -1e3f, plan->decor, r->ultra ? 3.0f : 1.0f + wide, v->cam_pos, r->veg.trees ? r->veg.tree_distance * (r->ultra ? 2.6f : (0.6f + 0.4f * sc) * (1.0f + 1.3f * wide)) : 0.0f, r->veg.bushes ? r->veg.bush_distance * (r->ultra ? 4.0f : (0.6f + 0.4f * sc) * (1.0f + 3.0f * wide)) : 0.0f, 1.0f, r->paint_world > 0.0f || r->pwin != NULL, r->has_model && r->rk_ready ? clear : NULL);
    if (plan->decor > 0.02f) fl__deer(r, f, v);
    static uint8_t lod[FL_MAX];                                             // 0 near, 1 light, 2 picture, 3 out of view
    static float fade[FL_MAX];                                              // the share the next level has already (0: none; both are drawn then: tree.frag)
    const float *m = v->view_proj;
    float pl[4][4];
    for (int i = 0; i < 4; i++) {                                            // left, right, bottom, top
        float sg = (i & 1) ? -1.0f : 1.0f, len = 0.0f;
        for (int c = 0; c < 4; c++) { pl[i][c] = m[c * 4 + 3] + sg * m[c * 4 + (i >> 1)]; if (c < 3) len += pl[i][c] * pl[i][c]; }
        len = 1.0f / sqrtf(len);
        for (int c = 0; c < 4; c++) pl[i][c] *= len;
    }
    const float px = r->lod_px, kw = plan->veg_error / (1.0f + 1.5f * wide), k0 = 100.0f * kw, k1 = 40.0f * kw;
    r->fl_k0 = k0; r->fl_decor = plan->decor;
    const float band = 0.14f;                                               // the levels change over this much of the size, either side
    int npic = 0, nin = 0;
    for (int i = 0; i < f->nall; i++) {
        const FlInst *q = &f->all[i];
        const FlPlant *p = &f->p[(int)q->id];
        float H = p->height * q->scale, w = p->radius * q->scale, rad = 0.5f * sqrtf(H * H + 4.0f * w * w), in = 1e9f;
        for (int k = 0; k < 4; k++) { float d = pl[k][0] * q->x + pl[k][1] * (q->y + H * 0.5f) + pl[k][2] * q->z + pl[k][3]; if (d < in) in = d; }
        float dx = q->x - v->cam_pos[0], dy = q->y + H * 0.5f - v->cam_pos[1], dz = q->z - v->cam_pos[2], d = sqrtf(dx * dx + dy * dy + dz * dz), hp = fmaxf(H, w * 1.8f) * px / (d > 1.0f ? d : 1.0f);      // (a bush is wider than it is high)
        if (p->kind == 3 && f->big[(int)q->id]) hp *= (float)f->big[(int)q->id];                   // (a wall or a fallen tree is long, not high: it keeps its stones and roots further out)
        uint8_t l = in < -rad ? 3 : hp > k0 * (1.0f - band) ? 0 : hp > k1 * (1.0f - band) || p->kind == 3 ? 1 : 2;
        float e = l == 0 ? (k0 * (1.0f + band) - hp) / (2.0f * band * k0) : l == 1 && p->kind != 3 ? (k1 * (1.0f + band) - hp) / (2.0f * band * k1) : 0.0f;
        if (p->kind == 3 && (int)q->id >= f->pics && l < 3) {               // (no picture of these: they go when they are a few pixels)
            const float s = fmaxf(H, w * 1.3f) * px / (d > 1.0f ? d : 1.0f), least = 8.0f * plan->veg_error;
            l = s < least ? 3 : s > k0 * (1.0f - band) ? 0 : 1; e = l == 1 ? (least * 1.6f - s) / (least * 0.6f) : l == 0 ? (k0 * (1.0f + band) - s) / (2.0f * band * k0) : 0.0f; e = e > 0.02f ? (e < 0.98f ? e : 0.98f) : 0.0f;
            if (l == 1) { fade[i] = e; f->n[(int)q->id][1]++; nin++; lod[i] = 1; continue; }
        }
        fade[i] = e = e > 0.02f && nin + 2 <= FL_MAX - (f->nall - i) ? (e < 0.98f ? e : 0.98f) : 0.0f;
        if (l < 2) { f->n[(int)q->id][l]++; nin++; } else if (l == 2) { npic++; nin++; }
        if (e > 0.0f) { if (l == 0) f->n[(int)q->id][1]++; else npic++; nin++; }
        lod[i] = l;
    }
    int at = 0, w[FL_PLANTS][2];
    for (int k = 0; k < f->np; k++) for (int l = 0; l < 2; l++) { f->first[k][l] = w[k][l] = at; at += f->n[k][l]; f->tris += f->n[k][l] * (int)f->p[k].num[l] / 3; }
    if (at + npic > FL_MAX) npic = FL_MAX - at;
    f->fpic = at; f->npic = npic; at += npic; f->tris += npic * 2;
    if (!at) return;
    FlInst *map = (FlInst *)SDL_MapGPUTransferBuffer(r->dev, f->tb, true);
    if (!map) { memset(f->n, 0, sizeof f->n); f->npic = 0; return; }
    int ip = f->fpic;
    for (int i = 0; i < f->nall; i++) {
        const FlInst *q = &f->all[i];
        int id = (int)q->id, l = lod[i];
        if (l > 2) continue;
        FlInst *a = l < 2 ? &map[w[id][l]++] : ip < f->fpic + npic ? &map[ip++] : NULL;
        if (a) { *a = *q; a->id += fade[i] * 0.25f; }                       // (the fraction of the plant's number: 0 to 1/4 leaving, 1/4 to 1/2 coming)
        if (fade[i] <= 0.0f || (l == 1 && id >= f->pics)) continue;
        a = l == 0 ? &map[w[id][1]++] : ip < f->fpic + npic ? &map[ip++] : NULL;
        if (a) { *a = *q; a->id += 0.25f + fade[i] * 0.25f; }
    }
    SDL_UnmapGPUTransferBuffer(r->dev, f->tb);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation src = { f->tb, 0 };
    SDL_GPUBufferRegion dst = { f->inst, 0, (Uint32)((size_t)at * sizeof(FlInst)) };
    SDL_UploadToGPUBuffer(cp, &src, &dst, true);
    SDL_EndGPUCopyPass(cp);
}
// the draws. gu: the vertex block it shares with the grass (veg.vert), whose fourth number of hp says: 1 a picture
static void fl__draw(R *r, SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, void *gu, size_t gu_size, float *kind) {
    Flora *f = r->flora;
    if (!f) return;
    float pl[FL_PLANTS * 2][4];
    memset(pl, 0, sizeof pl);
    for (int i = 0; i < f->np; i++) { const FlPlant *p = &f->p[i]; pl[i * 2][0] = p->height; pl[i * 2][1] = p->radius; pl[i * 2][2] = p->cy; pl[i * 2][3] = p->ry; pl[i * 2 + 1][0] = p->rr; float a = fl__autumn(p->name); pl[i * 2 + 1][1] = a == 4.0f && r->weather.bare > 0.6f ? 3.0f : !strcmp(p->name, "broom") && r->weather.bare > 0.6f ? 0.0f : a; }      // (a bramble keeps its leaves, but not their red)
    for (int light = 0; light < 2; light++) {
    SDL_BindGPUGraphicsPipeline(pass, light ? f->pipe : f->zpipe);
    SDL_GPUBufferBinding vb[2] = { { f->vb, 0 }, { f->inst, 0 } }, ib = { f->ib, 0 };
    SDL_BindGPUVertexBuffers(pass, 0, vb, 2);
    SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_GPUTextureSamplerBinding fs[6] = { { f->tile, f->smp }, { f->pic, f->smp }, { f->picn, f->smp }, { f->can, r->smp_lin }, { r->pls, r->smp_sm }, lm_bind(r) };
    SDL_BindGPUFragmentSamplers(pass, 0, fs, light ? 6 : 2);
    SDL_PushGPUVertexUniformData(cmd, 1, pl, sizeof pl);
    *kind = 0.0f;
    SDL_PushGPUVertexUniformData(cmd, 0, gu, (Uint32)gu_size);
    for (int l = 0; l < 2; l++) { *kind = 0.25f * (float)l; SDL_PushGPUVertexUniformData(cmd, 0, gu, (Uint32)gu_size); for (int k = 0; k < f->np; k++)
        if (f->n[k][l]) SDL_DrawGPUIndexedPrimitives(pass, f->p[k].num[l], (Uint32)f->n[k][l], f->p[k].first[l], (Sint32)f->p[k].base[l], (Uint32)f->first[k][l]); }
    if (f->npic) {
        *kind = 1.0f;
        SDL_PushGPUVertexUniformData(cmd, 0, gu, (Uint32)gu_size);
        SDL_DrawGPUPrimitives(pass, 6, (Uint32)f->npic, 0, (Uint32)f->fpic);
    }
    }
}
