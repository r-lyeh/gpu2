// gpu.c: the SDL3 GPU layer: device, swapchain, the internal-resolution target, the frame loop and its timing.
//
// A frame: the planner's plan -> (re)size the internal target -> render pass(es) into it -> blit it to the window (nearest,
// letterboxed) -> submit with a fence -> wait for it. With SDL 3.5.2+ (the 3.6 preview) every render pass writes a start and an end GPU
// timestamp and the planner sees the span from the first pass's start to the last one's end: the GPU's own time, with no queue latency.
// Without them (older SDL, or a driver with no timestamps) the planner sees the submit-to-fence wait, which includes the latency. The
// frame still waits for its fence either way: that costs the CPU/GPU overlap, which at 320x240 is the cheaper mistake.
#include "common.h"

#define TS_PASSES 32                // timestamp slots: render passes stamped per frame (the rest of a busy frame is not timed)
#define VT_LEVELS 6                 // the terrain's material clipmap: levels of VT_SIZE^2, texels of VT_TEXEL0 m doubling per level
#define VT_SIZE   512
#define GROUND_N  256
#define GROUND_LAYERS 4
#define SM_SIZE   1024              // the props' sun shadow map
#define PG_X 8                      // the probe volume over the model: 8 x 6 x 8 probes, an ambient cube (6 texels) each
#define PG_Y 6
#define PG_Z 8
#define PG_N (PG_X * PG_Y * PG_Z)
#define PG_BATCH 8                  // at most this many probes captured in a frame
#define SKY_SIZE  32                // the sky cube's face
#define SKY_MIPS  5                 // ... and its levels (32, 16, 8, 4, 2)
#define PL_SIZE   512               // each face of a point light's shadow
#define PL_SLOTS  4                 // lights with a shadow at a time (a slot is 6 faces: the pages; they are drawn when a light takes the slot and cached after)
#define VT_TEXEL0 0.5f
#define HM_TILES  (GEO_HM / GEO_TILE)     // the height texture is HM_TILES x HM_TILES tiles
#define PW_TILES  8                       // streamed paint: a window of PW_TILES^2 tiles ...
#define PW_PX     256                     // ... of PW_PX^2 texels (2 m): 4 km
#define PW_PER_FRAME 4
#define HM_PER_FRAME 256                  // tiles uploaded per frame at most (2 MB)

struct R {
    SDL_Window *win;
    SDL_GPUDevice *dev;
    SDL_GPUTexture *rt;                 // the internal target (RGBA8): sampled by the blit, drawn into by the passes
    int rt_w, rt_h;
    SDL_GPUTexture *depth;              // the internal target's depth
    SDL_GPUTextureFormat depth_fmt;
    SDL_GPUTexture *alb;                // the albedo the scene was drawn with (second target of the main pass: the demodulated TAA divides by it)
    SDL_GPUTexture *ill[2];             // TAA history: the light (colour / albedo), float, ping-pong
    SDL_GPUTexture *now, *sup[2], *blm, *len; struct Leaf *leaf; bool leaf_on;      // src/leaf.c
    SDL_GPUTexture *land, *way;      // the maps of the land and its ways (src/ways.c)
    float range, range_at; Uint64 range_t;      // r_set_range; what the near ground's grid was made for; when it was last moved
    SDL_GPUGraphicsPipeline *supp, *bloomp, *lensp; float focus; Uint64 focus_t; int out_w, out_h, sup_cur; bool sup_valid; double sway_t; float frame_dt;      // the larger picture (super.frag): this frame alone, its history, what blooms (small); its size (= rt_w, rt_h when it is off); when the plants last moved, and how long that is ago
    SDL_GPUTexture *fin;                // the graded copy of the resolved frame (what is shown, when the grade is on)
    SDL_GPUTexture *hist[2];            // TAA: the resolved frames, ping-pong (the one just resolved is what the blit shows)
    int hist_cur;
    SDL_GPUGraphicsPipeline *plume; bool plume_bad;     // smoke, fire, steam (src/fire.c)
    bool ultra; struct Ground *gd_kept; int acc_n;     // r_set_ultra: no limit on the time a frame takes, and the near rock's grid as it was before; r_set_accumulate: frames averaged so far (-9: off, below 0: still settling)
    int gr_tufts, gr_cards; double clock_kept;
    int force_w, force_h; Planner pl_kept;      // r_set_size: the internal size asked for (0: the planner's), and the planner as it was before
    bool no_mirror;                     // r_set_mirror: the water mirrors the height map alone
    bool hist_valid;
    SDL_GPUTexture *vt;                 // the virtual texture: a 2D array, one layer per level (RGBA8 sRGB: albedo, the sun's shadow in alpha)
    SDL_GPUTexture *vtsky;              // ... and beside it (R8, the same levels, baked in the same pass): how much of the sky the ground sees (the outdoor ambient)
    SDL_GPUGraphicsPipeline *bake;      // fills a level from the height texture and the material rules
    float vt_c[VT_LEVELS][2];           // each level's center (snapped), world x, z
    bool vt_ok[VT_LEVELS];
    int  vt_n;                                          // its texels a side: VT_SIZE, or up to four times as many for a big picture (r__vt_make)
    bool gs_ok;
    bool sm_ok;                         // the props' sun map is up to date (it is drawn again only when the sun, the model or the debug mask changed)
    int sm_dbg;                         // the debug mask it was drawn with
    SDL_GPUBuffer *ts_buf;              // GPU timestamps: a start and an end per render pass of the frame (TS_PASSES), 8 bytes each
    SDL_GPUTransferBuffer *ts_tb;       // ... downloaded here after the fence
    float ts_ns;                        // nanoseconds per tick (0: no timestamps)
    unsigned char ts_tag[TS_PASSES];    // what each stamped pass was (r_stats.pass_ms order)
    int ts_n;                           // passes stamped so far this frame
    int vt_dbg;                         // debug mask 32768 (the ground shadow map painted as the material) as the material was last painted
    float gs_lvp[16];                   // the props' sun map's matrix, kept for the material's bake
    SDL_GPUGraphicsPipeline *taa, *aop, *vegp, *waterp, *seap, *gradep;      // (vegp: the grass)
    r_veg veg;
    r_clouds clouds;
    r_water water;
    r_weather weather; float fog_drift;
    struct River *river;                                                // src/river.c
    r_life life; SDL_GPUGraphicsPipeline *smallp, *sockp, *webp;                       // the small things that move (src/small.c)
    r_night night; float sky_sun[3], moon_k;                            // sky_sun: where the sun's light goes; r->sun is the light that casts the shadows: the sun, or at night the moon (moon_k: its share of the sun's light)
    r_grade grade;
    float cl_drift[2], cl[4], cl2[4];   // the clouds' drift (m), and their uniforms for this frame (shaders/cloud.glsl)
    Uint64 cl_t;
    struct Shore *shore; bool sea_off;                                  // what the waves know about the land (src/shore.c)
    struct Ground *gd, *gd_cellar; bool gd_cellar_on; struct Ground *gd_out[2]; float gd_cell, gd_now, gd_outer, gd_far1; bool gd_one; int gd_debug; bool gd_off, wait_ground;       // the rocky ground near the camera (src/ground.c)
    struct Flora *flora;                // the trees and bushes (src/flora.c)
    SDL_GPUComputePipeline *grassp;     // the grass: grass.comp lists the tufts in view, veg.vert draws them
    SDL_GPUBuffer *grass_b, *grass_args; SDL_GPUTransferBuffer *grass_tb; bool grass_on;
    SDL_GPUTexture *tex_a, *tex_d;      // the model's material textures (2D arrays, GEO_TEXN^2, mipmapped): base color / normal + roughness + metallic
    SDL_GPUTexture *paint;              // the painted map (RGBA8 sRGB, covers the world) or a 1 x 1 clear one
    float paint_world;                  // metres it covers (0: none)
    SDL_GPUTexture *pwin;               // streamed paint: PW_TILES^2 tiles of PW_PX^2 texels (2 m), wrapping, around the camera; NULL when the paint is one image
    SDL_GPUTransferBuffer *pw_tb;
    char pdir[160];                     // the tile folder
    int pw_t[PW_TILES * PW_TILES][2];   // the world tile each slot holds now (-9999: none yet)
    int pw_ph[2];                       // the slot the window's corner tile sits in (its tile index mod PW_TILES)
    float pw_org[2];                    // the window's corner in the world, as of the last frame it moved
    float decal[16][12];                // the decals (see r_add_decal), 3 vec4 each
    int ndecal;
    SDL_GPUTexture *ground;             // the terrain's detail textures (2D array, GROUND_N^2, 4 layers: grass, rock, sand, snow; rgb: albedo modulation, a: height), mipmapped
    SDL_GPUSampler *smp_rep;            // linear, mipmapped, repeating, anisotropic: for them
    SDL_GPUSampler *smp_vt;             // linear, clamped, anisotropic: the virtual texture (one mip per level: the level is picked by hand from the pixel's narrow side)
    SDL_GPUGraphicsPipeline *uip; SDL_GPUTexture *ovt; int ovtw, ovth, ovw, ovh; float ovp[3];      // the picture over the window (r_set_overlay): its place and how solid
    SDL_GPUGraphicsPipeline *up;        // the sharp-bilinear upscale to the window (NULL: a plain nearest blit)
    SDL_GPUTexture *aotex;              // ambient occlusion, R8, at 1/ao_div of the internal size
    int ao_w, ao_h;
    SDL_GPUSampler *smp_lin, *smp_near;
    SDL_GPUTexture *skycube;            // the sky as a specular environment: a cube map of SKY_SIZE, SKY_MIPS levels (mip m: roughness m / (SKY_MIPS - 1), prefiltered), float; and the clouds' noise volume
    SDL_GPUTexture *noise;
    SDL_GPUGraphicsPipeline *skyp;
    SDL_GPUSampler *smp_cube;
    float sky_key[32];                  // what the cube was drawn for: the sun, the look, the clouds (their drift and the eye in coarse steps)
    int sky_age;                        // frames since it was drawn
    float prev_vp[16];                  // last frame's view-projection, without the jitter
    uint32_t nframe;
    SDL_GPUGraphicsPipeline *prop, *prop2;      // glTF props, lit (NULL until shaders.h has been generated)
    SDL_GPUComputePipeline *gc_cull, *gc_hizp;  // GPU culling of the props' clusters (cull.comp, hiz.comp; r__gc_*)
    SDL_GPUBuffer *gc_cl, *gc_vis, *gc_args;    // every cluster of every LOD of every prop (48 bytes each), its visible bit, two indirect draws each (mode 1, mode 2)
    SDL_GPUTexture *gc_hz[10];                  // the depth pyramid, one R32F texture per level (level 0: half the target)
    int gc_hz_w[10], gc_hz_h[10], gc_levels, gc_for_w, gc_for_h;
    int *gc_base;                               // per prop and LOD: its first cluster in gc_cl (-1: none)
    int gc_total;                               // clusters in gc_cl (0: GPU culling unavailable)
    SDL_GPUBuffer *gc_cnt;                      // this frame's triangles and clusters drawn by the GPU path (cull.comp counts them)
    SDL_GPUTransferBuffer *gc_zero, *gc_down;   // zeros to reset it, and where it is read back after the fence
    bool gc_counted;                            // the GPU path drew this frame: add its count to the stats
    bool gc_on;                                 // GPU culling wanted (ticket gpucull, --cpucull)
    int ao_mode;                                // 1 GTAO (default), 0 the hemisphere samples (ticket aomode, --simpleao)
    GeoProp rock;                               // rocks scattered over the terrain by the GPU (src/rock.c, scatter.comp, rock.vert; r__rk_*)
    SDL_GPUComputePipeline *rk_scat;
    SDL_GPUGraphicsPipeline *rockp, *rkshp;     // the rocks, and their shadow patches on the ground (rkshadow.vert + vshadow.frag, a multiply)
    SDL_GPUBuffer *rk_inst, *rk_args;           // the per-LOD lists (2 vec4 a rock) and the per-LOD indirect draws (their instance count filled by the GPU)
    SDL_GPUTransferBuffer *rk_init, *rk_down;   // the draws with 0 instances (copied in every frame), and their read-back (the stats)
    int rk_n, rk_max;                           // cells across the grid; the most rocks a LOD's list holds (all the cells)
    float rk_cell, rk_radius, rk_density;       // m, m, 1 the default (ticket rocks, --norocks)
    float rk_mlo[2], rk_mhi[2], rk_mly[2];                 // the model's footprint in the world (no rocks in it)
    bool rk_ready, rk_counted;
    SDL_GPUGraphicsPipeline *shadow;    // the sun's depth pass over the props
    SDL_GPUTexture *sm;                 // its depth target, SM_SIZE^2, sampled by the prop shader
    SDL_GPUSampler *smp_sm;
    SDL_GPUTexture *prb;                // the probes: (6 * PG_X) x (PG_Y * PG_Z) RGBA16F, row = z * PG_Y + y
    SDL_GPUTexture *patlas, *pdepth;    // a capture batch: PG_BATCH probes' 6 faces of 8 x 8 each
    SDL_GPUTexture *prbo;               // per probe: where it really is, as an offset from its cell's center (RGBA16F, PG_X x PG_Y PG_Z): probes inside the geometry are moved out (r__probe_relocate)
    float pr_off[PG_N][3];
    SDL_GPUTexture *patlasd, *prbv;     // the capture's distances (R16F), and per probe and axis the mean distance seen and its square (RG16F, the layout of prb): the visibility test
    SDL_GPUGraphicsPipeline *pcap, *pint;
    float pv_org[3], pv_sp[3];          // the volume's corner and the spacing
    int props_hidden_frames;            // frames in a row that drew no prop (the sun shadow is not redrawn after a while: nothing shows it)
    float lod_cam[3], lod_px, lod_tol;  // this frame's camera, the pixels per radian of the view, and the error the planner lets a prop show (px)
    float tint[2][3];                   // the colour of the model's west half and east half (area-weighted material colours): the terrain beside it takes a little of it
    int pr_cursor, pr_sweeps;           // the next probe to capture, and how many full sweeps are still due (each adds a bounce)
    bool pr_cleared;
    uint32_t pr_hash;                   // what the lights that reach the probe volume were like at the last sweep (position, colour, radius, shape)
    bool pr_ok;
    int dbg;                            // r_set_debug
    char shot[260];                     // r_screenshot: the file to write after this frame (empty: none)
    char shot_meta[1400];               // r_screenshot_meta: the text hidden in that file (empty: none)
    SDL_GPUTexture *pls;                // the point light's shadow: a 2D array of 6 depth faces (+x -x +y -y +z -z)
    int pl_light[PL_SLOTS];             // which light each slot holds (-1: none) ...
    float pl_key[PL_SLOTS][6];          // ... and the position (and, for a spot or an area light, the direction) it was drawn for
    bool pl_ok;
    GeoModel model;                     // the loaded props (r_desc.model)
    float place[16];                    // model space -> world
    float model_pos[3];
    bool has_model;
    LtList lights;                      // the point lights (emissive materials of the model)
    SDL_GPUGraphicsPipeline *terrz;     // ... their depth alone, before the plants
    SDL_GPUGraphicsPipeline *terr;      // terrain chunks: the same lighting, heights from the texture
    GeoMesh *chunk;                     // the one grid every terrain chunk is drawn with
    SDL_GPUTexture *hm;                 // the height texture
    SDL_GPUTexture *hm_far;             // streamed worlds: the whole world at 1/2048 a texel (NULL: the height texture is the whole world)
    SDL_GPUSampler *smp_hm;
    bool hm_stream;                     // the height texture is a window (wrapping) that follows the camera, refilled from a big heightmap in tiles
    int  hm_t[HM_TILES * HM_TILES][2];  // the window tile each slot of the texture holds now (tile coordinates: texel / GEO_TILE)
    SDL_GPUTransferBuffer *hm_tb;
    GeoChunk *chunks;                   // this frame's visible chunks (a vec)
    Planner pl;
    FramePlan plan;
    r_stats st;
    uint64_t t_last;                    // frame starts, for fps
    float fps_ema;
    float sun[3];                       // where the sun's light goes
    r_look look;                        // the art direction of the sky
    double clock, clock_step;           // milliseconds: a clock that moves this much a frame instead of the wall's (r_set_clock; 0: the wall's)
    float fl_decor;                     // the planner's dial for the small things, as fl__prepare had it
    float fl_k0;                        // how tall a plant is in pixels when its near mesh is drawn (fl__prepare)
    bool near_shadows;                  // the plants' own meshes in the canopy map near the camera
    float grass_reach;                  // how far the grass goes this frame (m)
    float shade_lift;                   // how much the darks are opened up (1: not; r__adapt)
    float adapt;                        // the eye adaptation: the exposure on top of the look's (1 outdoors; r__adapt)
    int adapt_cut; float adapt_cam[3]; Uint64 adapt_t; bool adapt_ok;     // frames left to jump instead of easing (a cut), the last camera, the last frame's time, the small image holds this frame
    SDL_GPUTexture *adapt_tex; SDL_GPUTransferBuffer *adapt_tb;           // the small copy of the image it is measured on
    float ref_cells[4], ref_blades[4]; int ref_grass;   // the last frame's grass rings (src/ref.c reads its tufts back from grass_b)
    LtFrame ref_lf; r_view ref_view; bool ref_ok;      // the last frame's light and camera, and the last screenshot (its pixels, camera and debug mask): what src/ref.c traces and compares with
    uint8_t *ref_shot; int ref_shot_w, ref_shot_h, ref_shot_dbg; float ref_shot_vp[16];
    float sun_key[3];                   // ... as the lighting, the shadows and the probes were last made for it
    bool sun_ok;
};

#define GD_REACH 43.0f                  // how far the near rock has its own shape (m): usually, and at most (ground.c)
#define GD_FAR 187.0f
static const r_veg R_VEG0 = { true, true, true, 90.0f, 110.0f, 480.0f, 0.9f, 0.8f, 0.85f, 1.0f, 1.0f, 50.0f, { { 0.06f, 0.20f, 0.04f }, { 0.12f, 0.26f, 0.05f } }, 3, { 100.0f, 26.0f, 7.0f }, { 16.0f, 45.0f, 90.0f }, 2, 0, 40.0f, 0.6f, 1.0f };
#define R_SCENE_FMT SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM     // the scene's light, exposed and encoded (shaders/film.glsl): 10 bits hold it up to several hundred times white
static const r_grade R_GRADE0 = { true, 2.0f, 0.0f, 1.04f, 0.5f, 0.22f, 0.04f, 12.0f, 1.0f, 0.009f, 1.0f, 0.4f, 1.0f };
static const r_grade R_GRADE_OFF = { true, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };     // (no grade: the plain ACES curve)
static const r_weather R_WEATHER0 = { 0.0f, 9.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
static const r_life R_LIFE0 = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f , 1.0f, 1.0f };
static const r_night R_NIGHT0 = { true, 10.0f, 1.0f, 1.0f, 3.0f, 3.5f, 1.0f };
static float wo_box[3] = { -140.0f, -60.0f, 0.0f };        // about where the model stands (world.c: box)
static const r_water R_WATER0 = { true, -2.0f, { 0.011f, 0.019f, 0.019f }, 1.0f, 0.55f };
static const r_clouds R_CLOUDS0 = { true, 0.38f, 1900.0f, 1300.0f, 6.0f, 0.55f };
static const r_look R_LOOK0 = { { 0.816f, 0.849f, 0.888f }, { 0.50f, 0.64f, 0.86f }, 0.55f, 0.10f, 5.0f,
                                  { 1.45f, 0.55f, 0.25f }, { 1.10f, 0.98f, 0.82f }, { 0.18f, 0.22f, 0.30f },
                                  4000.0f, { -0.03f, 0.18f }, { 0.05f, 0.55f }, { -0.15f, 0.35f }, 0.22f, { -0.2f, 0.3f }, 0.10f, 0.0008f, 0.5f, 2.5f, 55.0f, 1.0f, 0.05f, { 1.38f, 1.36f, 1.40f }, 0.004f };
static const float R_SUN0[3] = { -0.45f, -0.65f, -0.35f };       // where the sun's light goes, at the start (r_set_sun moves it: the shadow clipmap is painted for it)

struct Flora;
static uint8_t *fl_file(const char *path, size_t *size);
static size_t r__ero_n; static uint8_t *r__ero;                  // assets/erosion.bin, as long as the terrain reads it
static struct Flora *fl__load(R *r, SDL_GPUDevice *dev, const char *path);
static void fl__free(SDL_GPUDevice *dev, struct Flora *f);
static float r__sstep(float a, float b, float x) { float t = (x - a) / (b - a); t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t; return t * t * (3.0f - 2.0f * t); }

static Uint64 r__ticks(const R *r) { return r->clock_step > 0.0 ? (Uint64)r->clock : SDL_GetTicks(); }      // the time that the wind, the water, the clouds and the eye go by
static bool r__dived(const R *r, const r_view *v) { return v && r->water.on && v->cam_pos[1] < r->water.level - 0.05f && !geo_terrain_has_heightmap() && geo_terrain_height(v->cam_pos[0], v->cam_pos[2]) < r->water.level; }      // the eye is under water
static float r__ms(uint64_t from, uint64_t to) { return (float)((double)(to - from) * 1000.0 / (double)SDL_GetPerformanceFrequency()); }

static const char *volatile r__at = "start";                                       // where the frame is just now: for the watchdog of the window (demo.c)
#if R_HAVE_SHADERS
// how long the driver takes to make each pipeline: that is where it compiles the shaders (their number and time go to the log, and each that takes long)
static double r__pipe_ms; static int r__pipe_n; static SDL_SpinLock r__pipe_lock;
static void r__pipe_took(const char *fn, int line, uint64_t t0) {
    const double ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    SDL_LockSpinlock(&r__pipe_lock); r__pipe_ms += ms; r__pipe_n++; SDL_UnlockSpinlock(&r__pipe_lock);
    if (ms > 300.0) SDL_Log("gpu2: the driver took %.0f ms for a pipeline (%s, line %d)", ms, fn, line);
}
static SDL_GPUGraphicsPipeline *r__pipe_g(SDL_GPUDevice *d, const SDL_GPUGraphicsPipelineCreateInfo *ci, const char *fn, int line) { const uint64_t t0 = SDL_GetPerformanceCounter(); SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(d, ci); r__pipe_took(fn, line, t0); return p; }
static SDL_GPUComputePipeline *r__pipe_c(SDL_GPUDevice *d, const SDL_GPUComputePipelineCreateInfo *ci, const char *fn, int line) { const uint64_t t0 = SDL_GetPerformanceCounter(); SDL_GPUComputePipeline *p = SDL_CreateGPUComputePipeline(d, ci); r__pipe_took(fn, line, t0); return p; }
#define SDL_CreateGPUGraphicsPipeline(d, ci) r__pipe_g(d, ci, __func__, __LINE__)
#define SDL_CreateGPUComputePipeline(d, ci) r__pipe_c(d, ci, __func__, __LINE__)
static void (*r__busy)(void);                                                      // called now and then while r_create is at work, so that a window can answer (demo.c)
static SDL_GPUShader *r__shader(SDL_GPUDevice *dev, SDL_GPUShaderStage stage, const unsigned char *spv, size_t spv_n,
                                const unsigned char *msl, size_t msl_n, Uint32 num_uniform_buffers, Uint32 num_samplers) {
    SDL_GPUShaderFormat have = SDL_GetGPUShaderFormats(dev);
    SDL_GPUShaderCreateInfo ci;
    SDL_zero(ci);
    ci.stage = stage;
    ci.num_uniform_buffers = num_uniform_buffers;
    ci.num_samplers = num_samplers;
    if (have & SDL_GPU_SHADERFORMAT_SPIRV) { ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.code = spv; ci.code_size = spv_n; ci.entrypoint = "main"; }
    else if (have & SDL_GPU_SHADERFORMAT_MSL) { ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.code = msl; ci.code_size = msl_n; ci.entrypoint = "main0"; }
    else return NULL;
    return SDL_CreateGPUShader(dev, &ci);
}
static SDL_GPUShader *r__shader_buf(SDL_GPUDevice *dev, const unsigned char *spv, size_t spv_n, const unsigned char *msl, size_t msl_n, Uint32 num_uniform_buffers, Uint32 num_storage_buffers) {      // a vertex shader that reads storage buffers
    SDL_GPUShaderFormat have = SDL_GetGPUShaderFormats(dev);
    SDL_GPUShaderCreateInfo ci;
    SDL_zero(ci);
    ci.stage = SDL_GPU_SHADERSTAGE_VERTEX; ci.num_uniform_buffers = num_uniform_buffers; ci.num_storage_buffers = num_storage_buffers;
    if (have & SDL_GPU_SHADERFORMAT_SPIRV) { ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.code = spv; ci.code_size = spv_n; ci.entrypoint = "main"; }
    else if (have & SDL_GPU_SHADERFORMAT_MSL) { ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.code = msl; ci.code_size = msl_n; ci.entrypoint = "main0"; }
    else return NULL;
    return SDL_CreateGPUShader(dev, &ci);
}
#endif
static char r__stages[600]; static Uint64 r__stage_t;                              // what the start is spent on: one line in the log, the parts that take over 50 ms
static void r__stage(const char *what) { const Uint64 t = SDL_GetTicks(), d = t - r__stage_t; if (what && d >= 50) { const size_t n = strlen(r__stages); snprintf(r__stages + n, sizeof r__stages - n, "%s%s %llu", n ? ", " : "", what, (unsigned long long)d); } r__stage_t = t; }
static void r__alive(void) { if (r__busy) r__busy(); }                               // (r_create calls it between its parts: Windows takes a window that has not answered for 5 s for dead)
// the pipelines. The driver compiles their shaders when they are made (56 s, one after the other, the first time on an integrated GPU: it keeps them by the program's name), so r__pipes_start has all of
// them made on a few threads, the slowest first, and r__pipe(r, which) takes one: it waits for it, or makes it if nobody has (r__pipe_make, at the end of the parts below, says how)
enum { P_GROUND, P_SEA, P_TERRAIN, P_FINAL, P_HOLE, P_RIVER, P_ROCK, P_PROP, P_FLORA, P_LEAFFALL, P_WATER, P_SCATTER, P_SKYCUBE, P_ACCUM, P_PROP2, P_PCAP, P_PINT, P_TERRZ, P_BLOOM, P_LENS, P_VEG, P_SOCK, P_WEB, P_AO, P_GRADE,
       P_BAKE, P_UP, P_WORDS, P_CANOPY, P_CANOPY_NEAR, P_FLORAZ, P_ROCKSHADOW, P_SHADOW, P_CULL, P_HIZ, P_GRASS, P_SPRAY, P_PLUME, P_COUNT };
#define R_PIPE_THREADS 6
static struct { SDL_Thread *th[R_PIPE_THREADS]; int n; void *p[P_COUNT]; SDL_AtomicInt ready[P_COUNT], next, made; Uint64 t0; SDL_GPUDevice *dev; R *r; } r__pp;      // (one renderer at a time makes them so)
static void *r__pipe(R *r, int which);
static void r__pipes_start(R *r), r__pipes_end(R *r);

static SDL_GPUTextureFormat r__pick_depth(SDL_GPUDevice *dev) {
    static const SDL_GPUTextureFormat f[] = { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTUREFORMAT_D16_UNORM };
    for (int i = 0; i < 3; i++)
        if (SDL_GPUTextureSupportsFormat(dev, f[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) return f[i];
    return SDL_GPU_TEXTUREFORMAT_D16_UNORM;
}

// every render pass of the frame starts here: with timestamps it is SDL_BeginGPURenderPass2 with a start and an end stamp, else the plain call
static SDL_GPURenderPass *r__begin(R *r, SDL_GPUCommandBuffer *cmd, int tag, const SDL_GPUColorTargetInfo *ct, Uint32 nct, const SDL_GPUDepthStencilTargetInfo *ds) {
#if SDL_VERSION_ATLEAST(3, 5, 2)
    if (r->ts_buf && r->ts_n < TS_PASSES) {
        SDL_GPUDepthStencilTargetInfo2 d2;
        SDL_GPUTimestampInfo ti;
        SDL_GPURenderPassInfo pi;
        SDL_zero(pi); SDL_zero(ti);
        if (ds) {
            SDL_zero(d2);
            d2.texture = ds->texture; d2.clear_depth = ds->clear_depth; d2.load_op = ds->load_op; d2.store_op = ds->store_op;
            d2.stencil_load_op = ds->stencil_load_op; d2.stencil_store_op = ds->stencil_store_op; d2.cycle = ds->cycle;
            d2.clear_stencil = ds->clear_stencil; d2.mip_level = ds->mip_level; d2.layer = ds->layer;
            pi.depth_stencil_target_info = &d2;
        }
        ti.timestamp_buffer = r->ts_buf;
        ti.pass_start_timestamp_offset = (Uint32)(r->ts_n * 16);
        ti.pass_end_timestamp_offset = (Uint32)(r->ts_n * 16 + 8);
        pi.color_target_infos = ct; pi.num_color_targets = nct; pi.timestamp_info = &ti;
        SDL_GPURenderPass *p = SDL_BeginGPURenderPass2(cmd, &pi);
        if (p) { r->ts_tag[r->ts_n++] = (unsigned char)tag; return p; }
    }
#endif
    (void)r;
    return SDL_BeginGPURenderPass(cmd, ct, nct, ds);
}

// the packed vertex (src/pack.h, 24 B) as the vertex stage sees it
// vs_in: a vertex shader of the caller's instead (the rocks': rock.vert), with prop.frag (mode 0)
static SDL_GPUGraphicsPipeline *r__make_mesh_ex(SDL_GPUDevice *dev, SDL_GPUTextureFormat depth_fmt, int mode, SDL_GPUShader *vs_in) {      // 0: props, 1: terrain, 2: probe capture, 3: props with both faces drawn (glTF doubleSided)
    bool terrain = mode == 1 || mode == 4 || mode == 5;                              // (4: the terrain without the rocky places near the camera, src/ground.c)
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = vs_in ? vs_in : terrain ? r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, terrain_vert_spv, sizeof terrain_vert_spv, terrain_vert_msl, sizeof terrain_vert_msl, 2, 3)
                                : r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, prop_vert_spv, sizeof prop_vert_spv, prop_vert_msl, sizeof prop_vert_msl, 2, 0);
    SDL_GPUShader *fs = mode == 2 ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, probe_frag_spv, sizeof probe_frag_spv, probe_frag_msl, sizeof probe_frag_msl, 4, 5)
                      : mode == 4 ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, terrain_hole_frag_spv, sizeof terrain_hole_frag_spv, terrain_hole_frag_msl, sizeof terrain_hole_frag_msl, 4, 7)
                      : mode == 5 ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, none_frag_spv, sizeof none_frag_spv, none_frag_msl, sizeof none_frag_msl, 0, 0)      // (5: its depth alone)
                      : terrain ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, terrain_frag_spv, sizeof terrain_frag_spv, terrain_frag_msl, sizeof terrain_frag_msl, 4, 7)
                                : r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, prop_frag_spv, sizeof prop_frag_spv, prop_frag_msl, sizeof prop_frag_msl, 4, 9);
    SDL_GPUGraphicsPipeline *pipe = NULL;
    if (vs && fs) {
        SDL_GPUVertexBufferDescription vb;
        SDL_zero(vb);
        vb.slot = 0;
        vb.pitch = sizeof(GeoVertex);
        vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
        SDL_GPUVertexAttribute at[4];
        SDL_zero(at);
        at[0].location = 0; at[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;      at[0].offset = (Uint32)offsetof(GeoVertex, p);
        at[1].location = 1; at[1].format = SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM; at[1].offset = (Uint32)offsetof(GeoVertex, n);
        at[2].location = 2; at[2].format = SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM; at[2].offset = (Uint32)offsetof(GeoVertex, t);
        at[3].location = 3; at[3].format = SDL_GPU_VERTEXELEMENTFORMAT_HALF2;       at[3].offset = (Uint32)offsetof(GeoVertex, uv);
        SDL_GPUColorTargetDescription ct[2];
        SDL_zero(ct);
        ct[1].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;                     // (the albedo, not in the probe capture)
        ct[0].format = mode == 2 ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT : R_SCENE_FMT;
        if (mode == 2) ct[1].format = SDL_GPU_TEXTUREFORMAT_R16_FLOAT;      // (the capture's second target: the distances)
        if (mode == 5) ct[0].blend_state.enable_color_write_mask = ct[1].blend_state.enable_color_write_mask = true;      // (a mask of none)
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_shader = vs;
        pi.fragment_shader = fs;
        pi.vertex_input_state.vertex_buffer_descriptions = &vb;
        pi.vertex_input_state.num_vertex_buffers = 1;
        pi.vertex_input_state.vertex_attributes = at;
        pi.vertex_input_state.num_vertex_attributes = terrain ? 1 : 4;       // (the terrain's grid vertex only uses the position)
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = mode == 0 ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_NONE;      // props: back faces are not drawn (counter-clockwise is the front). the terrain keeps both: its skirts hang down on the outside of the grid, and it is cheap anyway
        pi.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        pi.depth_stencil_state.enable_depth_test = true;
        pi.depth_stencil_state.enable_depth_write = true;
        pi.depth_stencil_state.compare_op = terrain ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL : SDL_GPU_COMPAREOP_LESS;
        pi.target_info.color_target_descriptions = ct;
        pi.target_info.num_color_targets = 2;
        pi.target_info.has_depth_stencil_target = true;
        pi.target_info.depth_stencil_format = depth_fmt;
        pipe = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    }
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
    if (!pipe) SDL_Log("gpu2: could not make the %s pipeline: %s", terrain ? "terrain" : mode == 2 ? "probe capture" : "prop", SDL_GetError());
    return pipe;
#else
    (void)dev; (void)depth_fmt; (void)mode; (void)vs_in;
    return NULL;
#endif
}
#define RV_FALLS 160
#define RV_SEGS 160
typedef struct River { SDL_GPUBuffer *vb; SDL_GPUTexture *map; SDL_GPUGraphicsPipeline *pipe, *spray; Uint32 n; int nseg; struct { Uint32 first, n; float x, y, z, r; } seg[RV_SEGS]; bool spray_bad; int nfall; float fall[RV_FALLS][8]; } River;      // fall: the foot and the height, the way it runs, half the width, how far the top is behind
static void gd_free(R *r); static void lm_free(R *r); static void lm_make(R *r); static void rv_free(R *r); static void rv_courses(void); static void rv_init(R *r); static void rv_draw(const R *r, SDL_GPURenderPass *pass, const r_view *v); static void sh_free(R *r); static SDL_GPUGraphicsPipeline *sm_pipe(R *r, int sock); static float sm_flowers(const R *r, float decor);
static SDL_GPUGraphicsPipeline *r__make_mesh(SDL_GPUDevice *dev, SDL_GPUTextureFormat depth_fmt, int mode) { return r__make_mesh_ex(dev, depth_fmt, mode, NULL); }
static SDL_GPUGraphicsPipeline *r__make_mesh_vs(SDL_GPUDevice *dev, SDL_GPUTextureFormat depth_fmt, SDL_GPUShader *vs) { return r__make_mesh_ex(dev, depth_fmt, 0, vs); }

// vegetation: the vertex stage makes every vertex from the instance and vertex numbers (and, for trees and bushes, the cell in an instance-rate buffer), two targets like the other main-pass pipelines
// vs_in: the caller's vertex shader instead, with no vertex buffer (the rocks' shadow patches: rkshadow.vert, with shadow true)
static SDL_GPUGraphicsPipeline *r__make_veg_ex(SDL_GPUDevice *dev, SDL_GPUTextureFormat depth_fmt, bool shadow, SDL_GPUShader *vs_in) {
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = vs_in ? vs_in : r__shader_buf(dev, veg_vert_spv, sizeof veg_vert_spv, veg_vert_msl, sizeof veg_vert_msl, 1, 1);
    SDL_GPUShader *fs = r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, shadow ? vshadow_frag_spv : veg_frag_spv, shadow ? sizeof vshadow_frag_spv : sizeof veg_frag_spv, shadow ? vshadow_frag_msl : veg_frag_msl, shadow ? sizeof vshadow_frag_msl : sizeof veg_frag_msl, shadow ? 0 : 3, shadow ? 0 : 3);
    SDL_GPUGraphicsPipeline *pipe = NULL;
    if (vs && fs) {
        SDL_GPUColorTargetDescription ct[2];
        SDL_zero(ct);
        ct[0].format = R_SCENE_FMT; ct[1].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_shader = vs;
        pi.fragment_shader = fs;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;               // (blades and leaves are seen from both sides)
        pi.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        if (shadow) {                                                        // the shadow patches lie on the ground, and the ground is a coarser mesh than the height they were taken from: pulled nearer by a little
            pi.rasterizer_state.enable_depth_bias = true;
            pi.rasterizer_state.depth_bias_constant_factor = -4.0f;
            pi.rasterizer_state.depth_bias_slope_factor = -6.0f;
        }
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        pi.depth_stencil_state.enable_depth_test = true;
        pi.depth_stencil_state.enable_depth_write = !shadow;
        pi.depth_stencil_state.compare_op = shadow ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL : SDL_GPU_COMPAREOP_LESS;
        if (shadow) {                                                        // the shadow patches multiply the colour (dst * src) and leave the albedo target alone
            ct[0].blend_state.enable_blend = true;
            ct[0].blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            ct[0].blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_COLOR;
            ct[0].blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            ct[0].blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            ct[0].blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            ct[0].blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            ct[1].blend_state.enable_color_write_mask = true;
            ct[1].blend_state.color_write_mask = 0;
        }
        pi.target_info.color_target_descriptions = ct;
        pi.target_info.num_color_targets = 2;
        pi.target_info.has_depth_stencil_target = true;
        pi.target_info.depth_stencil_format = depth_fmt;
        pipe = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    }
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
    if (!pipe) SDL_Log("gpu2: could not make the vegetation pipeline: %s", SDL_GetError());
    return pipe;
#else
    (void)dev; (void)depth_fmt; (void)shadow; (void)vs_in;
    return NULL;
#endif
}
static SDL_GPUGraphicsPipeline *r__make_veg(SDL_GPUDevice *dev, SDL_GPUTextureFormat depth_fmt, bool shadow) { return r__make_veg_ex(dev, depth_fmt, shadow, NULL); }

// water: one square made from the vertex number alone, two targets like the other main-pass pipelines, the height texture read in the pixel stage
static SDL_GPUGraphicsPipeline *r__make_water(SDL_GPUDevice *dev, SDL_GPUTextureFormat depth_fmt, bool sea) {     // sea: the surface is found in the pixel stage (sea.frag)
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = sea ? r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, sea_vert_spv, sizeof sea_vert_spv, sea_vert_msl, sizeof sea_vert_msl, 1, 0) : r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, water_vert_spv, sizeof water_vert_spv, water_vert_msl, sizeof water_vert_msl, 1, 0);
    SDL_GPUShader *fs = sea ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, sea_frag_spv, sizeof sea_frag_spv, sea_frag_msl, sizeof sea_frag_msl, 2, 7) : r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, water_frag_spv, sizeof water_frag_spv, water_frag_msl, sizeof water_frag_msl, 2, 3);
    SDL_GPUGraphicsPipeline *pipe = NULL;
    if (vs && fs) {
        SDL_GPUColorTargetDescription ct[2];
        SDL_zero(ct);
        ct[0].format = R_SCENE_FMT; ct[1].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_shader = vs;
        pi.fragment_shader = fs;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pi.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        pi.depth_stencil_state.enable_depth_test = true;
        pi.depth_stencil_state.enable_depth_write = true;
        pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        pi.target_info.color_target_descriptions = ct;
        pi.target_info.num_color_targets = 2;
        pi.target_info.has_depth_stencil_target = true;
        pi.target_info.depth_stencil_format = depth_fmt;
        pipe = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    }
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
    if (!pipe) SDL_Log("gpu2: could not make the water pipeline: %s", SDL_GetError());
    return pipe;
#else
    (void)dev; (void)depth_fmt;
    return NULL;
#endif
}

static SDL_GPUGraphicsPipeline *r__make_post(SDL_GPUDevice *dev, int kind) {      // 0: TAA resolve, 1: AO, 2: virtual texture bake, 3: probe integration
    bool ao = kind == 1, bake = kind == 2, integ = kind == 3, grade = kind == 4, sup = kind == 5, bloom = kind == 6, lens = kind == 7;
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, taa_vert_spv, sizeof taa_vert_spv, taa_vert_msl, sizeof taa_vert_msl, 0, 0);
    SDL_GPUShader *fs = grade ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, grade_frag_spv, sizeof grade_frag_spv, grade_frag_msl, sizeof grade_frag_msl, 1, 2)
                           : sup ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, super_frag_spv, sizeof super_frag_spv, super_frag_msl, sizeof super_frag_msl, 1, 5)
                           : lens ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, lens_frag_spv, sizeof lens_frag_spv, lens_frag_msl, sizeof lens_frag_msl, 1, 3)
                           : bloom ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, bloom_frag_spv, sizeof bloom_frag_spv, bloom_frag_msl, sizeof bloom_frag_msl, 1, 1)
                           : integ ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, integrate_frag_spv, sizeof integrate_frag_spv, integrate_frag_msl, sizeof integrate_frag_msl, 1, 2)
                           : bake ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, vt_bake_frag_spv, sizeof vt_bake_frag_spv, vt_bake_frag_msl, sizeof vt_bake_frag_msl, 1, 7)
                           : ao ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, ao_frag_spv, sizeof ao_frag_spv, ao_frag_msl, sizeof ao_frag_msl, 1, 1)
                           : r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, taa_frag_spv, sizeof taa_frag_spv, taa_frag_msl, sizeof taa_frag_msl, 2, 8);
    SDL_GPUGraphicsPipeline *pipe = NULL;
    if (vs && fs) {
        SDL_GPUColorTargetDescription ct[3];
        SDL_zero(ct);
        ct[2].format = R_SCENE_FMT;
        ct[0].format = integ || sup || bloom ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT : bake ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : ao ? SDL_GPU_TEXTUREFORMAT_R8_UNORM : grade ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : R_SCENE_FMT;
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_shader = vs;
        pi.fragment_shader = fs;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        ct[1].format = bake ? SDL_GPU_TEXTUREFORMAT_R8_UNORM : integ ? SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT : SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;      // (the TAA resolve's second output: the light history; the bake's: the sky the ground sees)
        pi.target_info.color_target_descriptions = ct;
        pi.target_info.num_color_targets = kind == 0 ? 3 : (!ao && !grade && !sup && !bloom && !lens) ? 2 : 1;
        pipe = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    }
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
    if (!pipe) SDL_Log("gpu2: could not make the %s pipeline: %s", grade ? "grade" : integ ? "probe integration" : bake ? "VT bake" : ao ? "AO" : "TAA", SDL_GetError());
    return pipe;
#else
    (void)dev;
    return NULL;
#endif
}

// the upscale to the window: one fullscreen triangle with the swapchain's format as the target. ui: the picture over it
static SDL_GPUGraphicsPipeline *r__make_upscale(SDL_GPUDevice *dev, SDL_GPUTextureFormat fmt, bool ui) {
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, taa_vert_spv, sizeof taa_vert_spv, taa_vert_msl, sizeof taa_vert_msl, 0, 0);
    SDL_GPUShader *fs = ui ? r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, ui_frag_spv, sizeof ui_frag_spv, ui_frag_msl, sizeof ui_frag_msl, 1, 1) : r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, upscale_frag_spv, sizeof upscale_frag_spv, upscale_frag_msl, sizeof upscale_frag_msl, 1, 1);
    SDL_GPUGraphicsPipeline *pipe = NULL;
    if (vs && fs) {
        SDL_GPUColorTargetDescription ct;
        SDL_zero(ct);
        ct.format = fmt;
        if (ui) {
            ct.blend_state.enable_blend = true; ct.blend_state.color_blend_op = ct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            ct.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA; ct.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            ct.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO; ct.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        }
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_shader = vs;
        pi.fragment_shader = fs;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        pi.target_info.color_target_descriptions = &ct;
        pi.target_info.num_color_targets = 1;
        pipe = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    }
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
    if (!pipe) SDL_Log("gpu2: could not make the upscale pipeline (a nearest blit is used): %s", SDL_GetError());
    return pipe;
#else
    (void)dev; (void)fmt;
    return NULL;
#endif
}

static SDL_GPUSampler *r__sampler(SDL_GPUDevice *dev, SDL_GPUFilter f) {
    SDL_GPUSamplerCreateInfo si;
    SDL_zero(si);
    si.min_filter = si.mag_filter = f;
    si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    return SDL_CreateGPUSampler(dev, &si);
}

// the clouds' billows: a small tileable volume, 1 - the distance to the nearest of a cell's scattered points (Worley), in three octaves. What eats into the clouds' edges (shaders/clouds.glsl)
#define NOISE_N 64
static float r__billow(int x, int y, int z, int cells) {
    const float s = (float)NOISE_N / (float)cells;
    float fx = ((float)x + 0.5f) / s, fy = ((float)y + 0.5f) / s, fz = ((float)z + 0.5f) / s, best = 9.0f;
    int cx = (int)fx, cy = (int)fy, cz = (int)fz;
    for (int k = cz - 1; k <= cz + 1; k++) for (int j = cy - 1; j <= cy + 1; j++) for (int i = cx - 1; i <= cx + 1; i++) {
        uint32_t h = (uint32_t)((i + cells) % cells) * 0x9E3779B1u ^ (uint32_t)((j + cells) % cells) * 0xC2B2AE35u ^ (uint32_t)((k + cells) % cells + cells * 131) * 0x85EBCA77u;
        h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
        float dx = (float)i + (float)(h & 1023) / 1023.0f - fx, dy = (float)j + (float)(h >> 10 & 1023) / 1023.0f - fy, dz = (float)k + (float)(h >> 20 & 1023) / 1023.0f - fz, d = dx * dx + dy * dy + dz * dz;
        if (d < best) best = d;
    }
    best = 1.0f - sqrtf(best);
    return best < 0.0f ? 0.0f : best;
}
static SDL_GPUTexture *r__make_noise(SDL_GPUDevice *dev) {
    const Uint32 n = NOISE_N, size = n * n * n;
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_3D; ti.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM; ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = ti.height = ti.layer_count_or_depth = n; ti.num_levels = 1; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(dev, &ti);
    SDL_GPUTransferBufferCreateInfo bi;
    SDL_zero(bi);
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; bi.size = size;
    SDL_GPUTransferBuffer *tb = t ? SDL_CreateGPUTransferBuffer(dev, &bi) : NULL;
    uint8_t *px = tb ? (uint8_t *)SDL_MapGPUTransferBuffer(dev, tb, false) : NULL;
    if (px) {
        for (int z = 0; z < NOISE_N; z++) for (int y = 0; y < NOISE_N; y++) for (int x = 0; x < NOISE_N; x++) {
            float v = 0.55f * r__billow(x, y, z, 4) + 0.30f * r__billow(x, y, z, 9) + 0.15f * r__billow(x, y, z, 17);
            v = (v - 0.12f) / 0.62f;
            px[(z * NOISE_N + y) * NOISE_N + x] = (uint8_t)((v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v) * 255.0f + 0.5f);
        }
        SDL_UnmapGPUTransferBuffer(dev, tb);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo src;
        SDL_GPUTextureRegion dst;
        SDL_zero(src); SDL_zero(dst);
        src.transfer_buffer = tb; src.pixels_per_row = n; src.rows_per_layer = n;
        dst.texture = t; dst.w = dst.h = dst.d = n;
        SDL_UploadToGPUTexture(cp, &src, &dst, false);
        SDL_EndGPUCopyPass(cp);
        SDL_SubmitGPUCommandBuffer(cmd);
    }
    if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb);
    if (!t) SDL_Log("gpu2: no cloud noise: %s", SDL_GetError());
    return t;
}

// the sky cube's pipeline: a fullscreen triangle into one face and level of the cube (src/shaders/skycube.frag)
static SDL_GPUGraphicsPipeline *r__make_skycube(SDL_GPUDevice *dev) {
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, taa_vert_spv, sizeof taa_vert_spv, taa_vert_msl, sizeof taa_vert_msl, 0, 0);
    SDL_GPUShader *fs = r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, skycube_frag_spv, sizeof skycube_frag_spv, skycube_frag_msl, sizeof skycube_frag_msl, 1, 1);
    SDL_GPUGraphicsPipeline *pipe = NULL;
    if (vs && fs) {
        SDL_GPUColorTargetDescription ct;
        SDL_zero(ct);
        ct.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_shader = vs;
        pi.fragment_shader = fs;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        pi.target_info.color_target_descriptions = &ct;
        pi.target_info.num_color_targets = 1;
        pipe = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    }
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
    if (!pipe) SDL_Log("gpu2: could not make the sky cube pipeline: %s", SDL_GetError());
    return pipe;
#else
    (void)dev;
    return NULL;
#endif
}

// the sun's depth pass: the props' vertices into a depth-only target (with a slope bias: the shader adds its own on top)
static SDL_GPUGraphicsPipeline *r__make_shadow(SDL_GPUDevice *dev, SDL_GPUTextureFormat depth_fmt) {
#if R_HAVE_SHADERS
    SDL_GPUShader *vs = r__shader(dev, SDL_GPU_SHADERSTAGE_VERTEX, shadow_vert_spv, sizeof shadow_vert_spv, shadow_vert_msl, sizeof shadow_vert_msl, 2, 0);
    SDL_GPUShader *fs = r__shader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, shadow_frag_spv, sizeof shadow_frag_spv, shadow_frag_msl, sizeof shadow_frag_msl, 1, 1);
    SDL_GPUGraphicsPipeline *pipe = NULL;
    if (vs && fs) {
        SDL_GPUVertexBufferDescription vb;
        SDL_zero(vb);
        vb.pitch = sizeof(GeoVertex);
        vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
        SDL_GPUVertexAttribute at[4];
        SDL_zero(at);
        at[0].location = 0; at[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;      at[0].offset = (Uint32)offsetof(GeoVertex, p);
        at[1].location = 1; at[1].format = SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM; at[1].offset = (Uint32)offsetof(GeoVertex, n);
        at[2].location = 2; at[2].format = SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM; at[2].offset = (Uint32)offsetof(GeoVertex, t);
        at[3].location = 3; at[3].format = SDL_GPU_VERTEXELEMENTFORMAT_HALF2;       at[3].offset = (Uint32)offsetof(GeoVertex, uv);
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_shader = vs;
        pi.fragment_shader = fs;
        pi.vertex_input_state.vertex_buffer_descriptions = &vb;
        pi.vertex_input_state.num_vertex_buffers = 1;
        pi.vertex_input_state.vertex_attributes = at;
        pi.vertex_input_state.num_vertex_attributes = 4;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pi.rasterizer_state.enable_depth_bias = true;
        pi.rasterizer_state.depth_bias_constant_factor = 2.0f;
        pi.rasterizer_state.depth_bias_slope_factor = 2.0f;
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        pi.depth_stencil_state.enable_depth_test = true;
        pi.depth_stencil_state.enable_depth_write = true;
        pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        pi.target_info.has_depth_stencil_target = true;
        pi.target_info.depth_stencil_format = depth_fmt;
        pipe = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    }
    if (vs) SDL_ReleaseGPUShader(dev, vs);
    if (fs) SDL_ReleaseGPUShader(dev, fs);
    if (!pipe) SDL_Log("gpu2: could not make the shadow pipeline: %s", SDL_GetError());
    return pipe;
#else
    (void)dev; (void)depth_fmt;
    return NULL;
#endif
}

// load the model and put it on the flattest ground within 400 m of the origin, 14 m per model unit
// the model's material textures: 2D arrays with a layer per textured material (GEO_TEXMAX of them), with a mip chain
static void r__make_material_arrays(R *r) {
    Uint32 levels = 1;
    for (int sz = GEO_TEXN; sz > 1; sz >>= 1) levels++;
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;       // (color target: for the mip generation)
    ti.width = ti.height = GEO_TEXN;
    ti.layer_count_or_depth = (Uint32)(r->model.ntex + 4 < 8 ? 8 : r->model.ntex + 4 > GEO_TEXMAX ? GEO_TEXMAX : r->model.ntex + 4);      // (a few spare layers for r_set_material)
    ti.num_levels = levels;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    r->tex_a = SDL_CreateGPUTexture(r->dev, &ti);
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    r->tex_d = SDL_CreateGPUTexture(r->dev, &ti);
}

// layers [first, first + n) of the CPU copy go to the arrays (and the mip chains are made again)
static void r__upload_layers(R *r, int first, int n) {
    const GeoModel *m = &r->model;
    if (n <= 0 || !r->tex_a || !r->tex_d || first < 0 || first + n > m->ntex) return;
    const size_t lb = (size_t)GEO_TEXN * GEO_TEXN * 4, nl = (size_t)n;
    SDL_GPUTransferBufferCreateInfo tbi;
    SDL_zero(tbi);
    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbi.size = (Uint32)(lb * nl * 2);
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(r->dev, &tbi);
    uint8_t *map = tb ? (uint8_t *)SDL_MapGPUTransferBuffer(r->dev, tb, false) : NULL;
    if (!map) { if (tb) SDL_ReleaseGPUTransferBuffer(r->dev, tb); return; }
    memcpy(map, m->tex_a + lb * (size_t)first, lb * nl);
    memcpy(map + lb * nl, m->tex_d + lb * (size_t)first, lb * nl);
    SDL_UnmapGPUTransferBuffer(r->dev, tb);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    for (int t = 0; t < 2; t++)
        for (size_t l = 0; l < nl; l++) {
            SDL_GPUTextureTransferInfo src;
            SDL_GPUTextureRegion dst;
            SDL_zero(src); SDL_zero(dst);
            src.transfer_buffer = tb; src.offset = (Uint32)((size_t)t * lb * nl + l * lb); src.pixels_per_row = GEO_TEXN; src.rows_per_layer = GEO_TEXN;
            dst.texture = t ? r->tex_d : r->tex_a; dst.layer = (Uint32)((size_t)first + l); dst.w = dst.h = GEO_TEXN; dst.d = 1;
            SDL_UploadToGPUTexture(cp, &src, &dst, false);
        }
    SDL_EndGPUCopyPass(cp);
    SDL_GenerateMipmapsForGPUTexture(cmd, r->tex_a);
    SDL_GenerateMipmapsForGPUTexture(cmd, r->tex_d);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence) { SDL_WaitForGPUFences(r->dev, true, &fence, 1); SDL_ReleaseGPUFence(r->dev, fence); }
    SDL_ReleaseGPUTransferBuffer(r->dev, tb);
}

// the painted map: an RGBA8 image over the whole world (rgb: albedo, a: how much of it replaces the rules); NULL pixels make the 1 x 1 clear one
static void r__set_paint_pixels(R *r, const uint8_t *px, int w, int h) {
    static const uint8_t clear_px[4] = { 0, 0, 0, 0 };
    if (!px) { px = clear_px; w = h = 1; }
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    ti.width = (Uint32)w; ti.height = (Uint32)h;
    ti.layer_count_or_depth = 1; ti.num_levels = 1;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(r->dev, &ti);
    if (!t) { SDL_Log("gpu2: could not make the paint texture: %s", SDL_GetError()); return; }
    size_t bytes = (size_t)w * (size_t)h * 4;
    SDL_GPUTransferBufferCreateInfo tbi;
    SDL_zero(tbi);
    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbi.size = (Uint32)bytes;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(r->dev, &tbi);
    uint8_t *map = tb ? (uint8_t *)SDL_MapGPUTransferBuffer(r->dev, tb, false) : NULL;
    if (!map) { if (tb) SDL_ReleaseGPUTransferBuffer(r->dev, tb); SDL_ReleaseGPUTexture(r->dev, t); return; }
    memcpy(map, px, bytes);
    SDL_UnmapGPUTransferBuffer(r->dev, tb);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src;
    SDL_GPUTextureRegion dst;
    SDL_zero(src); SDL_zero(dst);
    src.transfer_buffer = tb; src.pixels_per_row = (Uint32)w; src.rows_per_layer = (Uint32)h;
    dst.texture = t; dst.w = (Uint32)w; dst.h = (Uint32)h; dst.d = 1;
    SDL_UploadToGPUTexture(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence) { SDL_WaitForGPUFences(r->dev, true, &fence, 1); SDL_ReleaseGPUFence(r->dev, fence); }
    SDL_ReleaseGPUTransferBuffer(r->dev, tb);
    if (r->paint) SDL_ReleaseGPUTexture(r->dev, r->paint);
    r->paint = t;
}

// the terrain's detail textures: assets/tex/ground_{grass,rock,sand,snow}.png (tools/textures.py). A missing or wrong-sized file leaves its layer neutral (0.5 modulation, flat).
// The mip chain is made here on the CPU (2 x 2 box) and uploaded level by level: sampler-only texture, no mip generation on the GPU
static void r__make_ground(R *r) {
    static const char *const names[GROUND_LAYERS] = { "grass", "rock", "sand", "snow" };
    Uint32 levels = 1;
    for (int sz = GROUND_N; sz > 1; sz >>= 1) levels++;
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ti.width = ti.height = GROUND_N;
    ti.layer_count_or_depth = GROUND_LAYERS;
    ti.num_levels = levels;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    r->ground = SDL_CreateGPUTexture(r->dev, &ti);
    if (!r->ground) { SDL_Log("gpu2: could not make the ground texture: %s", SDL_GetError()); return; }
    // the chain: level l, layer i at off[l] + i * (size >> l)^2 * 4
    size_t off[16], total = 0;
    for (Uint32 l = 0; l < levels; l++) {
        size_t sz = (size_t)(GROUND_N >> l);
        off[l] = total;
        total += sz * sz * 4 * GROUND_LAYERS;
    }
    SDL_GPUTransferBufferCreateInfo tbi;
    SDL_zero(tbi);
    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbi.size = (Uint32)total;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(r->dev, &tbi);
    uint8_t *map = tb ? (uint8_t *)SDL_MapGPUTransferBuffer(r->dev, tb, false) : NULL;
    if (!map) { if (tb) SDL_ReleaseGPUTransferBuffer(r->dev, tb); return; }
    memset(map, 128, total);
    const size_t lb = (size_t)GROUND_N * GROUND_N * 4;
    for (int i = 0; i < GROUND_LAYERS; i++) {
        char path[96];
        int w = 0, h = 0;
        snprintf(path, sizeof path, "assets/tex/ground_%s.png", names[i]);
        uint8_t *px = geo_load_image(path, &w, &h);
        if (px && w == GROUND_N && h == GROUND_N) memcpy(map + off[0] + lb * (size_t)i, px, lb);
        else SDL_Log("gpu2: %s missing or not %dx%d: that layer stays neutral", path, GROUND_N, GROUND_N);
        SDL_free(px);
    }
    for (Uint32 l = 1; l < levels; l++) {
        size_t sz = (size_t)(GROUND_N >> l), pz = sz * 2;
        for (int i = 0; i < GROUND_LAYERS; i++) {
            const uint8_t *s0 = map + off[l - 1] + pz * pz * 4 * (size_t)i;
            uint8_t *d0 = map + off[l] + sz * sz * 4 * (size_t)i;
            for (size_t y = 0; y < sz; y++)
                for (size_t x = 0; x < sz; x++)
                    for (int c = 0; c < 4; c++) {
                        const uint8_t *q = s0 + ((2 * y) * pz + 2 * x) * 4 + c;
                        d0[(y * sz + x) * 4 + c] = (uint8_t)((q[0] + q[4] + q[pz * 4] + q[pz * 4 + 4] + 2) >> 2);
                    }
        }
    }
    SDL_UnmapGPUTransferBuffer(r->dev, tb);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    for (Uint32 l = 0; l < levels; l++) {
        Uint32 sz = (Uint32)(GROUND_N >> l);
        for (int i = 0; i < GROUND_LAYERS; i++) {
            SDL_GPUTextureTransferInfo src;
            SDL_GPUTextureRegion dst;
            SDL_zero(src); SDL_zero(dst);
            src.transfer_buffer = tb; src.offset = (Uint32)(off[l] + (size_t)sz * sz * 4 * (size_t)i); src.pixels_per_row = sz; src.rows_per_layer = sz;
            dst.texture = r->ground; dst.mip_level = l; dst.layer = (Uint32)i; dst.w = dst.h = sz; dst.d = 1;
            SDL_UploadToGPUTexture(cp, &src, &dst, false);
        }
    }
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence) { SDL_WaitForGPUFences(r->dev, true, &fence, 1); SDL_ReleaseGPUFence(r->dev, fence); }
    SDL_ReleaseGPUTransferBuffer(r->dev, tb);
}

static void r__load_model(R *r, const char *path) {
    size_t pl = path ? strlen(path) : 0;
    bool is_obj = pl > 4 && !strcmp(path + pl - 4, ".obj");
    if (!path || !(is_obj ? geo_obj_load(&r->model, r->dev, path) : geo_gltf_load(&r->model, r->dev, path))) return;
    const float scale = 14.0f;
    float best = 1e30f, bx = 0.0f, bz = 0.0f, by = 0.0f, best_lo = 0.0f;
    float mlo[3] = { 1e30f, 1e30f, 1e30f }, mhi[3] = { -1e30f, -1e30f, -1e30f };      // the model's own bounds (model space): the footprint to be found a place for is the real one, not a fixed 2 units
    for (int i = 0; i < vec_len(r->model.v); i++) {
        const GeoProp *p = &r->model.v[i];
        for (int c = 0; c < 3; c++) { if (p->bmin[c] < mlo[c]) mlo[c] = p->bmin[c]; if (p->bmax[c] > mhi[c]) mhi[c] = p->bmax[c]; }
    }
    if (mlo[0] > mhi[0]) { for (int c = 0; c < 3; c++) { mlo[c] = -1.0f; mhi[c] = 1.0f; } }
    float fcx = 0.5f * (mlo[0] + mhi[0]) * scale, fcz = 0.5f * (mlo[2] + mhi[2]) * scale;
    float fex = 0.5f * (mhi[0] - mlo[0]) * scale, fez = 0.5f * (mhi[2] - mlo[2]) * scale;
    if (fex < 1.0f) fex = 1.0f;
    if (fez < 1.0f) fez = 1.0f;
    for (float z = -400.0f; z <= 400.0f; z += 20.0f)
        for (float x = -400.0f; x <= 400.0f; x += 20.0f) {
            float lo = 1e30f, hi = -1e30f;
            for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) {
                float h = geo_terrain_height(x + fcx + (float)i * fex * 0.5f, z + fcz + (float)j * fez * 0.5f);
                lo = h < lo ? h : lo; hi = h > hi ? h : hi;
            }
            float cost = (hi - lo) + 0.002f * (x * x + z * z) * 0.01f; if (!geo_terrain_has_heightmap()) cost += (wo_box[2] > 0.5f ? 0.05f : 0.012f) * hypotf(x - wo_box[0], z - wo_box[1]) + 0.2f * fmaxf(hi - 40.0f, 0.0f) + (geo_work_dist(x + fcx, z + fcz) < 14.0f || fabsf(geo_way_dist(x + fcx, z + fcz, GEO_ROAD, NULL)) < 14.0f ? 50.0f : 0.0f);      // (in the built-in land at the same place, whatever the rain has done to it)
                 // flat first, near the origin second
            if (lo > 1.0f && cost < best) { best = cost; bx = x; bz = z; by = hi + 0.05f; best_lo = lo; }   // (it sits on the highest ground under it: the uphill ground never shows inside a room; the skirt below fills the slope's downhill side)
        }
    mat4 pm = m4_trs(v3(bx, by, bz), v3(0, 0, 0), v3(scale, scale, scale));
    memcpy(r->place, pm.m, sizeof r->place);
    r->model_pos[0] = bx; r->model_pos[1] = by; r->model_pos[2] = bz;
    r->has_model = true;
    r->pl_ok = false;                                                   // (the lights' shadow pages are the old model's)
    r->gs_ok = false;                                                   // (the ground shadow and the material that has it painted in are the old model's)
    r->sm_ok = false;
    for (int l = 0; l < VT_LEVELS; l++) r->vt_ok[l] = false;
    {   // the probe volume: the model's bounds in the world, split into PG_X x PG_Y x PG_Z cells (a probe at each cell's center)
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (int i = 0; i < vec_len(r->model.v); i++)
            for (int k = 0; k < 8; k++) {
                const GeoProp *p = &r->model.v[i];
                vec3 w = m4_point(pm, v3((k & 1) ? p->bmax[0] : p->bmin[0], (k & 2) ? p->bmax[1] : p->bmin[1], (k & 4) ? p->bmax[2] : p->bmin[2]));
                float a[3] = { w.x, w.y, w.z };
                for (int c = 0; c < 3; c++) { if (a[c] < lo[c]) lo[c] = a[c]; if (a[c] > hi[c]) hi[c] = a[c]; }
            }
        const int dn[3] = { PG_X, PG_Y, PG_Z };
        for (int c = 0; c < 3; c++) { r->pv_org[c] = lo[c]; r->pv_sp[c] = (hi[c] - lo[c]) / (float)dn[c]; }
        float sum[2][3] = { { 0, 0, 0 }, { 0, 0, 0 } }, wt[2] = { 0, 0 }, mid = 0.5f * (lo[0] + hi[0]);
        for (int i = 0; i < vec_len(r->model.v); i++) {                 // the colour bleeding off each side: the primitives' colour factors, weighted by their size
            const GeoProp *p = &r->model.v[i];
            vec3 a = m4_point(pm, v3(p->bmin[0], p->bmin[1], p->bmin[2])), b = m4_point(pm, v3(p->bmax[0], p->bmax[1], p->bmax[2]));
            float ex = fabsf(b.x - a.x), ey = fabsf(b.y - a.y), ez = fabsf(b.z - a.z);
            float w = ex * ey + ey * ez + ex * ez + 1e-3f;
            int side = 0.5f * (a.x + b.x) < mid ? 0 : 1;
            for (int c = 0; c < 3; c++) sum[side][c] += p->color[c] * w;
            wt[side] += w;
        }
        for (int s = 0; s < 2; s++) for (int c = 0; c < 3; c++) r->tint[s][c] = wt[s] > 0.0f ? sum[s][c] / wt[s] : 0.5f;
    }
    if (by + mlo[1] * scale - (best_lo - 1.5f) > 1.0f) {                 // a model on a slope: a skirt, four walls from its floor down to below the lowest ground under it, so the downhill side does not stand on air
        const float drop = (by + mlo[1] * scale - (best_lo - 1.5f)) / scale;
        const float in = 0.15f / scale;                              // (15 cm inside the model's own outer faces: in the same plane they flicker)
        const float x0 = mlo[0] + in, x1 = mhi[0] - in, z0 = mlo[2] + in, z1 = mhi[2] - in, y1 = mlo[1] + 0.02f, y0 = mlo[1] - drop;
        const float cn[4][2] = { { x0, z0 }, { x1, z0 }, { x1, z1 }, { x0, z1 } };      // (counter-clockwise seen from above)
        GeoVertex sv[16];
        uint32_t si_[24];
        for (int e = 0; e < 4; e++) {
            const float *a = cn[e], *b = cn[(e + 1) % 4];
            float ex = b[0] - a[0], ez = b[1] - a[1], el = sqrtf(ex * ex + ez * ez);
            float nrm[3] = { ez / el, 0.0f, -ex / el }, tg[4] = { ex / el, 0.0f, ez / el, 1.0f };       // (outward)
            float uv[4][2] = { { 0, 0 }, { el * scale / 4.0f, 0 }, { el * scale / 4.0f, (y1 - y0) * scale / 4.0f }, { 0, (y1 - y0) * scale / 4.0f } };
            float ps[4][3] = { { a[0], y1, a[1] }, { b[0], y1, b[1] }, { b[0], y0, b[1] }, { a[0], y0, a[1] } };
            for (int c = 0; c < 4; c++) geo_vertex_pack(&sv[e * 4 + c], ps[c], nrm, tg, uv[c]);
            static const uint32_t qi[6] = { 0, 2, 1, 0, 3, 2 };
            for (int c = 0; c < 6; c++) si_[e * 6 + c] = (uint32_t)(e * 4) + qi[c];
        }
        SDL_Log("gpu2: skirt under the model: %.1f m deep (ground %.1f to %.1f under it)", drop * scale, best_lo, by + mlo[1] * scale);
        GeoProp sp;
        memset(&sp, 0, sizeof sp);
        for (int i = 0; i < 16; i += 5) sp.model[i] = 1.0f;
        sp.color[0] = 0.36f; sp.color[1] = 0.33f; sp.color[2] = 0.29f; sp.color[3] = 1.0f;
        sp.rough = 0.95f; sp.layer = -1; sp.lscale = 1.0f; sp.two_sided = true;
        snprintf(sp.mat, sizeof sp.mat, "skirt");
        sp.bmin[0] = x0; sp.bmin[1] = y0; sp.bmin[2] = z0; sp.bmax[0] = x1; sp.bmax[1] = y1; sp.bmax[2] = z1;
        sp.mesh = geo_mesh_create(r->dev, sv, 16, si_, 24);
        if (sp.mesh) vec_push(r->model.v, sp);
    }
    for (int i = 0; i < vec_len(r->model.v); i++) {                     // an emissive material is a point light, at its bounds' center
        const GeoProp *p = &r->model.v[i];
        if (p->emissive[0] + p->emissive[1] + p->emissive[2] <= 0.0f) continue;
        vec3 c = m4_point(pm, v3((p->bmin[0] + p->bmax[0]) * 0.5f, (p->bmin[1] + p->bmax[1]) * 0.5f, (p->bmin[2] + p->bmax[2]) * 0.5f));
        float m = p->emissive[0] > p->emissive[1] ? (p->emissive[0] > p->emissive[2] ? p->emissive[0] : p->emissive[2]) : (p->emissive[1] > p->emissive[2] ? p->emissive[1] : p->emissive[2]);
        LtLight L = { { c.x, c.y - 0.5f, c.z }, 70.0f, { p->emissive[0] / m, p->emissive[1] / m, p->emissive[2] / m }, m, { 0, 0, 0 }, 0.0f, { 0, 0 }, 0, 0.0f, 0.0f };
        lt_list_add(&r->lights, L);
    }
    r__make_material_arrays(r);
    r__upload_layers(r, 0, r->model.ntex);
    SDL_Log("gpu2: model %s: %d primitives at (%.0f, %.0f, %.0f), %d lights", path, vec_len(r->model.v), bx, by, bz, vec_len(r->lights.v));
}

// ---- probe relocation (DDGI's): a probe at its cell's center may sit inside the geometry (in a wall's slab, in a box), where it sees only back faces and is useless;
// the cells around it then have no probe to give their light, and the shading falls back to the sky's (a pale patch on a face). At load, each probe casts 26 rays at
// the model (its coarsest LOD, on the CPU); if many first hits are back faces it is inside, and it moves to the nearest of 26 spots within its cell (up to 0.45 of a
// cell) that is outside and at least a fifth of a cell from any surface. The offsets go to a small texture: the capture puts the eye there, the lookup measures from there.
static float r__ray_tri(const float o[3], const float d[3], const float *a, const float *b, const float *c, bool *back) {
    float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    float pv[3] = { d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0] };
    float det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
    if (fabsf(det) < 1e-12f) return -1.0f;
    float inv = 1.0f / det, tv[3] = { o[0] - a[0], o[1] - a[1], o[2] - a[2] };
    float u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) * inv;
    if (u < 0.0f || u > 1.0f) return -1.0f;
    float qv[3] = { tv[1] * e1[2] - tv[2] * e1[1], tv[2] * e1[0] - tv[0] * e1[2], tv[0] * e1[1] - tv[1] * e1[0] };
    float v = (d[0] * qv[0] + d[1] * qv[1] + d[2] * qv[2]) * inv;
    if (v < 0.0f || u + v > 1.0f) return -1.0f;
    float t = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * inv;
    *back = det < 0.0f;                                                 // (counter-clockwise is the front: a ray that meets it from behind sees det < 0)
    return t;
}

typedef struct RTri { float a[3], b[3], c[3]; bool two; } RTri;
typedef struct RBox { float lo[3], hi[3]; int t0, t1; } RBox;          // a prop's triangles [t0, t1) and their bounds: a ray that misses the box skips them
static bool r__ray_box(const float o[3], const float inv[3], const RBox *b, float tmax) {
    float t0 = 0.0f, t1 = tmax;
    for (int c = 0; c < 3; c++) {
        float a = (b->lo[c] - o[c]) * inv[c], d = (b->hi[c] - o[c]) * inv[c];
        if (a > d) { float s = a; a = d; d = s; }
        if (a > t0) t0 = a;
        if (d < t1) t1 = d;
        if (t0 > t1) return false;
    }
    return true;
}
// 14 rays from p (the 6 axes and the 8 diagonals): the number whose first hit is a back face, and the nearest hit. With stop > 0 it gives up as soon as the spot is
// clearly no good (a back face seen, or a surface nearer than stop): what the search for a free spot needs
static int r__probe_inside(const RTri *tri, const RBox *box, int nbox, const float p[3], float *nearest, float stop) {
    static const float D[14][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 },
                                    { .577f, .577f, .577f }, { -.577f, .577f, .577f }, { .577f, -.577f, .577f }, { -.577f, -.577f, .577f },
                                    { .577f, .577f, -.577f }, { -.577f, .577f, -.577f }, { .577f, -.577f, -.577f }, { -.577f, -.577f, -.577f } };
    int backs = 0;
    *nearest = 1e30f;
    for (int k = 0; k < 14; k++) {
        const float *d = D[k];
        float inv[3] = { 1.0f / (fabsf(d[0]) > 1e-6f ? d[0] : 1e-6f), 1.0f / (fabsf(d[1]) > 1e-6f ? d[1] : 1e-6f), 1.0f / (fabsf(d[2]) > 1e-6f ? d[2] : 1e-6f) };
        float best = 1e30f;
        bool bb = false;
        for (int b = 0; b < nbox; b++) {
            if (!r__ray_box(p, inv, &box[b], best)) continue;
            for (int i = box[b].t0; i < box[b].t1; i++) {
                bool bk;
                float t = r__ray_tri(p, d, tri[i].a, tri[i].b, tri[i].c, &bk);
                if (t > 0.0f && t < best) { best = t; bb = bk && !tri[i].two; }
            }
        }
        if (best < 1e29f) { if (bb) backs++; if (best < *nearest) *nearest = best; }
        if (stop > 0.0f && (backs > 0 || *nearest < stop)) return backs + 100;     // (rejected early)
    }
    return backs;
}

static void r__probe_relocate(R *r) {
    memset(r->pr_off, 0, sizeof r->pr_off);
    if (!r->has_model || !r->prbo) return;
    mat4 pm;
    memcpy(pm.m, r->place, sizeof pm.m);
    int nt = 0, np = vec_len(r->model.v);
    for (int i = 0; i < np; i++) { const GeoProp *p = &r->model.v[i]; const GeoMesh *m = p->nlod ? p->lod[p->nlod - 1].mesh : p->mesh; if (m && m->cpu_v && m->cpu_i) nt += (int)(m->ni / 3); }
    RTri *tri = (RTri *)SDL_malloc(sizeof *tri * (size_t)(nt ? nt : 1));
    RBox *box = (RBox *)SDL_malloc(sizeof *box * (size_t)(np ? np : 1));
    if (!tri || !box) { SDL_free(tri); SDL_free(box); return; }
    nt = 0;
    int nbox = 0;
    for (int i = 0; i < np; i++) {
        const GeoProp *p = &r->model.v[i];
        const GeoMesh *m = p->nlod ? p->lod[p->nlod - 1].mesh : p->mesh;
        if (!m || !m->cpu_v || !m->cpu_i) continue;
        mat4 pmod, mm;
        memcpy(pmod.m, p->model, sizeof pmod.m);
        mm = m4_mul(pm, pmod);
        RBox *bx = &box[nbox++];
        bx->t0 = nt;
        for (int c = 0; c < 3; c++) { bx->lo[c] = 1e30f; bx->hi[c] = -1e30f; }
        for (uint32_t k = 0; k + 2 < m->ni; k += 3) {
            RTri *t = &tri[nt++];
            float *dst[3] = { t->a, t->b, t->c };
            for (int q = 0; q < 3; q++) {
                const float *s = m->cpu_v[m->cpu_i[k + q]].p;
                vec3 w = m4_point(mm, v3(s[0], s[1], s[2]));
                dst[q][0] = w.x; dst[q][1] = w.y; dst[q][2] = w.z;
                for (int c = 0; c < 3; c++) { if (dst[q][c] < bx->lo[c]) bx->lo[c] = dst[q][c]; if (dst[q][c] > bx->hi[c]) bx->hi[c] = dst[q][c]; }
            }
            t->two = p->two_sided;
        }
        bx->t1 = nt;
        for (int c = 0; c < 3; c++) { bx->lo[c] -= 1e-3f; bx->hi[c] += 1e-3f; }
    }
    float cell = SDL_max(r->pv_sp[0], SDL_max(r->pv_sp[1], r->pv_sp[2]));
    int moved = 0, stuck = 0;
    uint64_t t0 = SDL_GetPerformanceCounter();
    for (int idx = 0; idx < PG_N; idx++) {
        int px = idx % PG_X, py = (idx / PG_X) % PG_Y, pz = idx / (PG_X * PG_Y);
        float c0[3] = { r->pv_org[0] + ((float)px + 0.5f) * r->pv_sp[0], r->pv_org[1] + ((float)py + 0.5f) * r->pv_sp[1], r->pv_org[2] + ((float)pz + 0.5f) * r->pv_sp[2] }, nearest;
        int in0 = r__probe_inside(tri, box, nbox, c0, &nearest, 0.0f);
        if (in0 < 3 && nearest > 0.2f * cell) continue;                  // (outside, with room: it stays where it is)
        float best_d = 1e30f, best[3] = { 0, 0, 0 };
        bool found = false;
        for (int s = 1; s <= 2 && !found; s++)                             // the spots at 0.225 and 0.45 of a cell, nearest first
            for (int dz = -1; dz <= 1; dz++) for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                if (!dx && !dy && !dz) continue;
                float o[3] = { dx * 0.225f * (float)s * r->pv_sp[0], dy * 0.225f * (float)s * r->pv_sp[1], dz * 0.225f * (float)s * r->pv_sp[2] };
                float dd = o[0] * o[0] + o[1] * o[1] + o[2] * o[2];
                if (dd >= best_d) continue;
                float q[3] = { c0[0] + o[0], c0[1] + o[1], c0[2] + o[2] }, nq;
                if (r__probe_inside(tri, box, nbox, q, &nq, 0.2f * cell) == 0) { best_d = dd; memcpy(best, o, sizeof best); found = true; }
            }
        if (found) { memcpy(r->pr_off[idx], best, sizeof best); moved++; } else stuck++;
    }
    SDL_free(tri);
    SDL_free(box);
    // the offsets to the GPU (RGBA16F: x, y, z, 0), the probes' own layout: x = the probe's x, y = z * PG_Y + y
    uint16_t px16[PG_N * 4];
    for (int idx = 0; idx < PG_N; idx++) {
        int px = idx % PG_X, py = (idx / PG_X) % PG_Y, pz = idx / (PG_X * PG_Y), o = ((pz * PG_Y + py) * PG_X + px) * 4;
        for (int c = 0; c < 3; c++) px16[o + c] = geo_f16_pack(r->pr_off[idx][c]);
        px16[o + 3] = 0;
    }
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; ti.size = sizeof px16;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(r->dev, &ti);
    void *mp = tb ? SDL_MapGPUTransferBuffer(r->dev, tb, false) : NULL;
    if (mp) {
        memcpy(mp, px16, sizeof px16);
        SDL_UnmapGPUTransferBuffer(r->dev, tb);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->dev);
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo src;
        SDL_GPUTextureRegion dst;
        SDL_zero(src); SDL_zero(dst);
        src.transfer_buffer = tb; src.pixels_per_row = PG_X; src.rows_per_layer = PG_Y * PG_Z;
        dst.texture = r->prbo; dst.w = PG_X; dst.h = PG_Y * PG_Z; dst.d = 1;
        SDL_UploadToGPUTexture(cp, &src, &dst, false);
        SDL_EndGPUCopyPass(cp);
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (fence) { SDL_WaitForGPUFences(r->dev, true, &fence, 1); SDL_ReleaseGPUFence(r->dev, fence); }
    }
    if (tb) SDL_ReleaseGPUTransferBuffer(r->dev, tb);
    SDL_Log("gpu2: probes: %d moved out of the geometry, %d left inside (%d triangles, %.0f ms)", moved, stuck, nt, r__ms(t0, SDL_GetPerformanceCounter()));
}

// ---- GPU culling of the props' clusters, with occlusion (Hi-Z), in two phases like Nanite's: the clusters visible last frame are drawn first (cull.comp mode 1),
// the depth pyramid is made from that depth (hiz.comp), then every other cluster in view is tested against it (mode 2) and the ones that turned visible are drawn too.
// The visible bits stay on the GPU for the next frame. The CPU still picks each prop's LOD; the shadow, probe and light passes keep the CPU path.
#if R_HAVE_SHADERS
static SDL_GPUComputePipeline *r__compute(SDL_GPUDevice *dev, const unsigned char *spv, size_t spv_n, const unsigned char *msl, size_t msl_n,
                                          Uint32 samplers, Uint32 ro_buffers, Uint32 rw_textures, Uint32 rw_buffers, Uint32 tx, Uint32 ty) {
    SDL_GPUShaderFormat have = SDL_GetGPUShaderFormats(dev);
    SDL_GPUComputePipelineCreateInfo ci;
    SDL_zero(ci);
    ci.num_samplers = samplers; ci.num_readonly_storage_buffers = ro_buffers; ci.num_readwrite_storage_textures = rw_textures; ci.num_readwrite_storage_buffers = rw_buffers;
    ci.num_uniform_buffers = 1; ci.threadcount_x = tx; ci.threadcount_y = ty; ci.threadcount_z = 1;
    if (have & SDL_GPU_SHADERFORMAT_SPIRV) { ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.code = spv; ci.code_size = spv_n; ci.entrypoint = "main"; }
    else if (have & SDL_GPU_SHADERFORMAT_MSL) { ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.code = msl; ci.code_size = msl_n; ci.entrypoint = "main0"; }
    else return NULL;
    return SDL_CreateGPUComputePipeline(dev, &ci);
}
#endif

static void r__gc_init(R *r) {
    r->gc_on = true;
    r->ao_mode = 1;
#if R_HAVE_SHADERS
    if (!SDL_GPUTextureSupportsFormat(r->dev, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE)) {
        SDL_Log("gpu2: no R32F storage textures: the props are culled on the CPU, no rocks");
        return;
    }
    r->gc_hizp = r__pipe(r, P_HIZ);     // (the depth pyramid: the rocks use it too)
    int np = vec_len(r->model.v);
    if (np == 0) return;
    r->gc_base = (int *)SDL_malloc(sizeof(int) * (size_t)np * GEO_LODS);
    if (!r->gc_base) return;
    int total = 0;
    for (int i = 0; i < np; i++)
        for (int l = 0; l < GEO_LODS; l++) {
            const GeoProp *p = &r->model.v[i];
            bool has = p->nlod && l < p->nlod && p->lod[l].cl && p->lod[l].ncl > 0;
            r->gc_base[i * GEO_LODS + l] = has ? total : -1;
            if (has) total += p->lod[l].ncl;
        }
    if (total == 0) return;
    r->gc_cull = r__pipe(r, P_CULL);
    SDL_GPUBufferCreateInfo bi;
    SDL_zero(bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ; bi.size = (Uint32)total * 48;
    r->gc_cl = SDL_CreateGPUBuffer(r->dev, &bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE; bi.size = (Uint32)total * 4;
    r->gc_vis = SDL_CreateGPUBuffer(r->dev, &bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_INDIRECT | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE; bi.size = (Uint32)total * 2 * 20;
    r->gc_args = SDL_CreateGPUBuffer(r->dev, &bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE; bi.size = 16;
    r->gc_cnt = SDL_CreateGPUBuffer(r->dev, &bi);
    SDL_GPUTransferBufferCreateInfo ci2;
    SDL_zero(ci2);
    ci2.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; ci2.size = 16;
    r->gc_zero = SDL_CreateGPUTransferBuffer(r->dev, &ci2);
    ci2.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    r->gc_down = SDL_CreateGPUTransferBuffer(r->dev, &ci2);
    if (r->gc_zero) { void *z = SDL_MapGPUTransferBuffer(r->dev, r->gc_zero, false); if (z) { memset(z, 0, 16); SDL_UnmapGPUTransferBuffer(r->dev, r->gc_zero); } }
    if (!r->gc_cull || !r->gc_hizp || !r->gc_cl || !r->gc_vis || !r->gc_args || !r->gc_cnt || !r->gc_zero || !r->gc_down) { SDL_Log("gpu2: GPU culling unavailable (%s): the props are culled on the CPU", SDL_GetError()); return; }
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; ti.size = (Uint32)total * 52;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(r->dev, &ti);
    if (!tb) return;
    uint8_t *m = (uint8_t *)SDL_MapGPUTransferBuffer(r->dev, tb, false);
    if (!m) { SDL_ReleaseGPUTransferBuffer(r->dev, tb); return; }
    float *f = (float *)m;
    for (int i = 0; i < np; i++)
        for (int l = 0; l < GEO_LODS; l++) {
            int b = r->gc_base[i * GEO_LODS + l];
            if (b < 0) continue;
            const GeoLod *L = &r->model.v[i].lod[l];
            for (int k = 0; k < L->ncl; k++) {
                const GeoCluster *c = &L->cl[k];
                float *o = f + (size_t)(b + k) * 12;
                o[0] = c->c[0]; o[1] = c->c[1]; o[2] = c->c[2]; o[3] = c->r;
                o[4] = c->axis[0]; o[5] = c->axis[1]; o[6] = c->axis[2]; o[7] = c->cut;
                uint32_t u4[4] = { c->first, c->count, 0, 0 };
                memcpy(o + 8, u4, sizeof u4);
            }
        }
    memset(m + (size_t)total * 48, 0, (size_t)total * 4);           // (nothing was visible before the first frame)
    SDL_UnmapGPUTransferBuffer(r->dev, tb);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation src = { tb, 0 };
    SDL_GPUBufferRegion dst = { r->gc_cl, 0, (Uint32)total * 48 };
    SDL_UploadToGPUBuffer(cp, &src, &dst, false);
    src.offset = (Uint32)total * 48;
    dst.buffer = r->gc_vis; dst.size = (Uint32)total * 4;
    SDL_UploadToGPUBuffer(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence) { SDL_WaitForGPUFences(r->dev, true, &fence, 1); SDL_ReleaseGPUFence(r->dev, fence); }
    SDL_ReleaseGPUTransferBuffer(r->dev, tb);
    r->gc_total = total;
    SDL_Log("gpu2: GPU culling of %d clusters", total);
#endif
}

static void r__gc_free(R *r) {
    for (int k = 0; k < 10; k++) if (r->gc_hz[k]) { SDL_ReleaseGPUTexture(r->dev, r->gc_hz[k]); r->gc_hz[k] = NULL; }
    if (r->gc_cull) SDL_ReleaseGPUComputePipeline(r->dev, r->gc_cull);
    if (r->gc_hizp) SDL_ReleaseGPUComputePipeline(r->dev, r->gc_hizp);
    if (r->gc_cl) SDL_ReleaseGPUBuffer(r->dev, r->gc_cl);
    if (r->gc_vis) SDL_ReleaseGPUBuffer(r->dev, r->gc_vis);
    if (r->gc_args) SDL_ReleaseGPUBuffer(r->dev, r->gc_args);
    if (r->gc_cnt) SDL_ReleaseGPUBuffer(r->dev, r->gc_cnt);
    if (r->gc_zero) SDL_ReleaseGPUTransferBuffer(r->dev, r->gc_zero);
    if (r->gc_down) SDL_ReleaseGPUTransferBuffer(r->dev, r->gc_down);
    r->gc_cnt = NULL; r->gc_zero = r->gc_down = NULL;
    SDL_free(r->gc_base);
    r->gc_cull = r->gc_hizp = NULL; r->gc_cl = r->gc_vis = r->gc_args = NULL; r->gc_base = NULL; r->gc_total = 0; r->gc_levels = 0;
}

#define RK_ARGS_SIZE (GEO_LODS * 20 + GEO_LODS * 16)          // the rocks' indirect draws: one indexed per LOD, then one plain per LOD (the shadow patches)
#if R_HAVE_SHADERS
static SDL_GPUGraphicsPipeline *r__rk_pipe(R *r, bool shadow) {
    SDL_GPUShaderFormat have = SDL_GetGPUShaderFormats(r->dev);
    SDL_GPUShaderCreateInfo ci;
    SDL_zero(ci);
    ci.stage = SDL_GPU_SHADERSTAGE_VERTEX; ci.num_uniform_buffers = 2; ci.num_storage_buffers = 1;
    if (have & SDL_GPU_SHADERFORMAT_SPIRV) { ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.code = rock_vert_spv; ci.code_size = sizeof rock_vert_spv; ci.entrypoint = "main"; }
    else { ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.code = rock_vert_msl; ci.code_size = sizeof rock_vert_msl; ci.entrypoint = "main0"; }
    if (!shadow) { SDL_GPUShader *vs = SDL_CreateGPUShader(r->dev, &ci); return vs ? r__make_mesh_vs(r->dev, r->depth_fmt, vs) : NULL; }
    ci.num_samplers = 1;
    if (ci.format == SDL_GPU_SHADERFORMAT_SPIRV) { ci.code = rkshadow_vert_spv; ci.code_size = sizeof rkshadow_vert_spv; }
    else { ci.code = rkshadow_vert_msl; ci.code_size = sizeof rkshadow_vert_msl; }
    SDL_GPUShader *svs = SDL_CreateGPUShader(r->dev, &ci);
    return svs ? r__make_veg_ex(r->dev, r->depth_fmt, true, svs) : NULL;
}
#endif
// rocks: the mesh (made in code), the scatter pass and the pipeline. Needs compute (the GPU culling's) and storage buffers in the vertex stage.
static void r__rk_init(R *r) {
    r->rk_density = 1.0f; r->rk_cell = 6.0f; r->rk_radius = 360.0f;
#if R_HAVE_SHADERS
    if (!r->gc_hizp) return;                                            // (no compute: no rocks)
    if (!geo_rock_build(&r->rock, r->dev, 7u)) { SDL_Log("gpu2: could not make the rock mesh"); return; }
    r->rk_n = 2 * (int)(r->rk_radius / r->rk_cell) + 2;
    r->rk_max = r->rk_n * r->rk_n;
    r->rk_scat = r__pipe(r, P_SCATTER);
    r->rockp = r__pipe(r, P_ROCK); r->rkshp = r__pipe(r, P_ROCKSHADOW);
    SDL_GPUBufferCreateInfo bi;
    SDL_zero(bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ; bi.size = (Uint32)(GEO_LODS * r->rk_max * 48);
    r->rk_inst = SDL_CreateGPUBuffer(r->dev, &bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_INDIRECT | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE; bi.size = RK_ARGS_SIZE;
    r->rk_args = SDL_CreateGPUBuffer(r->dev, &bi);
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; ti.size = RK_ARGS_SIZE;
    r->rk_init = SDL_CreateGPUTransferBuffer(r->dev, &ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    r->rk_down = SDL_CreateGPUTransferBuffer(r->dev, &ti);
    if (!r->rk_scat || !r->rockp || !r->rk_inst || !r->rk_args || !r->rk_init || !r->rk_down) { SDL_Log("gpu2: no rocks (%s)", SDL_GetError()); return; }
    uint32_t *a = (uint32_t *)SDL_MapGPUTransferBuffer(r->dev, r->rk_init, false);
    if (!a) return;
    memset(a, 0, RK_ARGS_SIZE);
    for (int l = 0; l < r->rock.nlod; l++) { a[l * 5] = r->rock.lod[l].mesh->ni; a[30 + l * 4] = 96; }       // (the indexed draws, then the shadow patches' plain draws: 4 x 4 quads)
    SDL_UnmapGPUTransferBuffer(r->dev, r->rk_init);
    // the model's footprint in the world
    mat4 pm;
    memcpy(pm.m, r->place, sizeof pm.m);
    r->rk_mlo[0] = r->rk_mlo[1] = 1e30f; r->rk_mhi[0] = r->rk_mhi[1] = -1e30f; r->rk_mly[0] = 1e30f; r->rk_mly[1] = -1e30f;
    for (int i = 0; i < vec_len(r->model.v); i++)
        for (int k = 0; k < 8; k++) {
            const GeoProp *p = &r->model.v[i];
            vec3 w = m4_point(pm, v3((k & 1) ? p->bmax[0] : p->bmin[0], (k & 2) ? p->bmax[1] : p->bmin[1], (k & 4) ? p->bmax[2] : p->bmin[2]));
            r->rk_mlo[0] = SDL_min(r->rk_mlo[0], w.x); r->rk_mhi[0] = SDL_max(r->rk_mhi[0], w.x);
            r->rk_mly[0] = SDL_min(r->rk_mly[0], w.y); r->rk_mly[1] = SDL_max(r->rk_mly[1], w.y);
            r->rk_mlo[1] = SDL_min(r->rk_mlo[1], w.z); r->rk_mhi[1] = SDL_max(r->rk_mhi[1], w.z);
        }
    r->rk_ready = true;
    SDL_Log("gpu2: rocks: %d x %d cells of %.0f m, %d LODs (%u triangles at full detail)", r->rk_n, r->rk_n, r->rk_cell, r->rock.nlod, r->rock.lod[0].tris);
#endif
}

#define GR_TUFTS 90000                 // the most tufts and cards in view (gr_tufts, gr_cards: these, or six times as many: r_set_ultra)
#define GR_CARDS 60000
static void r__grass_init(R *r) {
#if R_HAVE_SHADERS
    r->grassp = r__pipe(r, P_GRASS);
    SDL_GPUBufferCreateInfo bi;
    SDL_zero(bi);
    r->gr_tufts = GR_TUFTS; r->gr_cards = GR_CARDS;
    bi.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ; bi.size = (GR_TUFTS + GR_CARDS) * 32;
    r->grass_b = SDL_CreateGPUBuffer(r->dev, &bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_INDIRECT | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE; bi.size = 32;
    r->grass_args = SDL_CreateGPUBuffer(r->dev, &bi);
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; ti.size = 32;
    r->grass_tb = SDL_CreateGPUTransferBuffer(r->dev, &ti);
    uint32_t *a = r->grass_tb ? (uint32_t *)SDL_MapGPUTransferBuffer(r->dev, r->grass_tb, false) : NULL;
    if (a) { static const uint32_t A0[8] = { 9, 0, 0, 0, 12, 0, 0, 0 }; memcpy(a, A0, sizeof A0); SDL_UnmapGPUTransferBuffer(r->dev, r->grass_tb); }
    if (!r->grassp || !r->grass_b || !r->grass_args || !a) SDL_Log("gpu2: no grass (%s)", SDL_GetError());
    else r->grass_on = true;
#endif
}
static void r__rk_free(R *r) {
    if (r->rk_scat) SDL_ReleaseGPUComputePipeline(r->dev, r->rk_scat);
    if (r->rockp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->rockp);
    if (r->rkshp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->rkshp);
    if (r->rk_inst) SDL_ReleaseGPUBuffer(r->dev, r->rk_inst);
    if (r->rk_args) SDL_ReleaseGPUBuffer(r->dev, r->rk_args);
    if (r->rk_init) SDL_ReleaseGPUTransferBuffer(r->dev, r->rk_init);
    if (r->rk_down) SDL_ReleaseGPUTransferBuffer(r->dev, r->rk_down);
    for (int l = 0; l < r->rock.nlod; l++) { if (r->rock.lod[l].mesh) geo_mesh_destroy(r->dev, r->rock.lod[l].mesh); free(r->rock.lod[l].cl); }
    memset(&r->rock, 0, sizeof r->rock);
    r->rk_ready = false;
}

// the pyramid's textures for the target's size; false: none (GPU culling off this frame)
static bool r__gc_targets(R *r) {
    if (r->gc_for_w == r->rt_w && r->gc_for_h == r->rt_h) return r->gc_levels > 0;
    for (int k = 0; k < 10; k++) if (r->gc_hz[k]) { SDL_ReleaseGPUTexture(r->dev, r->gc_hz[k]); r->gc_hz[k] = NULL; }
    r->gc_levels = 0;
    r->gc_for_w = r->rt_w; r->gc_for_h = r->rt_h;
    int w = (r->rt_w + 1) / 2, h = (r->rt_h + 1) / 2;
    while (r->gc_levels < 10) {
        SDL_GPUTextureCreateInfo ti;
        SDL_zero(ti);
        ti.type = SDL_GPU_TEXTURETYPE_2D; ti.format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
        ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
        ti.width = (Uint32)w; ti.height = (Uint32)h; ti.layer_count_or_depth = 1; ti.num_levels = 1; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SDL_GPUTexture *t = SDL_CreateGPUTexture(r->dev, &ti);
        if (!t) break;
        r->gc_hz[r->gc_levels] = t; r->gc_hz_w[r->gc_levels] = w; r->gc_hz_h[r->gc_levels] = h; r->gc_levels++;
        if (w == 1 && h == 1) break;
        w = (w + 1) / 2; h = (h + 1) / 2;
    }
    return r->gc_levels > 0;
}

// the heightfield is 4M independent samples: one band of rows per thread
typedef struct HBand { uint16_t *px; int j0, j1; } HBand;
static int SDLCALL r__bake_band(void *arg) { const HBand *b = (const HBand *)arg; geo_terrain_bake_rows(b->px, b->j0, b->j1); return 0; }

static uint32_t vg_hash(uint32_t x); static float vg_h01(uint32_t x);
#include "world.c"
// bake the heightfield and upload it as an R16_UNORM texture
static void wy_make(uint16_t *px); static void wy_maps_cpu(const uint16_t *px); static void wy_maps(R *r);
static uint16_t *r__land_px(void) {                    // (no GPU in here: it runs beside the making of the device, see r__land)
    const Uint32 n = GEO_HM, bytes = n * n * 2;
    uint16_t *px = (uint16_t *)SDL_malloc(bytes);
    if (!px) return NULL;
    Uint64 t_bake = SDL_GetTicks();
    int nt = 1;
    if (geo_terrain_streamed()) {                       // a big file: the window around the origin (tile (i, j) of the window is the texture's slot (i, j) there)
        uint16_t tile[GEO_TILE * GEO_TILE];
        for (int tj = 0; tj < HM_TILES; tj++)
            for (int ti_ = 0; ti_ < HM_TILES; ti_++) {
                geo_terrain_tile(ti_ * GEO_TILE, tj * GEO_TILE, tile);
                for (int j = 0; j < GEO_TILE; j++) memcpy(px + (size_t)(tj * GEO_TILE + j) * n + (size_t)ti_ * GEO_TILE, tile + j * GEO_TILE, GEO_TILE * 2);
            }
    } else {
        nt = SDL_GetNumLogicalCPUCores();
        nt = nt < 1 ? 1 : nt > 8 ? 8 : nt;
        HBand band[8];
        SDL_Thread *th[8] = { NULL };
        for (int k = 0; k < nt; k++) { band[k].px = px; band[k].j0 = (int)n * k / nt; band[k].j1 = (int)n * (k + 1) / nt; }
        for (int k = 1; k < nt; k++) th[k] = SDL_CreateThread(r__bake_band, "heights", &band[k]);
        r__bake_band(&band[0]);                         // (this thread takes the first band; a band whose thread did not start is done here too)
        for (int k = 1; k < nt; k++) { if (th[k]) SDL_WaitThread(th[k], NULL); else r__bake_band(&band[k]); }
    }
    SDL_Log("gpu2: heightfield baked in %llu ms on %d threads", (unsigned long long)(SDL_GetTicks() - t_bake), nt);
    wy_make(px);                                        // the ways of people and animals; the road is cut into these heights
    geo_terrain_occluder(px, (int)n);
    wy_maps_cpu(px);
    return px;
}
// the land is worked out on the CPU alone (the courses of the rivers, the heights, the ways and all that people have built), so it starts at once and runs while the driver opens the device and the plants are read
static struct { SDL_Thread *th; SDL_AtomicInt done; uint16_t *px; } r__land;
static void r__land_make(void) { if (!geo_terrain_has_heightmap()) rv_courses(); else geo_river_clear(); r__land.px = r__land_px(); SDL_SetAtomicInt(&r__land.done, 1); }
static int SDLCALL r__land_run(void *arg) { (void)arg; r__land_make(); return 0; }
static void r__land_start(void) {
    SDL_zero(r__land); if (geo_terrain_streamed()) return;      // (a big file is read tile by tile: that stays where it was)
    const SDL_PropertiesID q = SDL_CreateProperties(); SDL_SetPointerProperty(q, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)r__land_run); SDL_SetStringProperty(q, SDL_PROP_THREAD_CREATE_NAME_STRING, "land");
    SDL_SetNumberProperty(q, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 8 << 20); r__land.th = SDL_CreateThreadWithProperties(q); SDL_DestroyProperties(q);
}
static void r__land_wait(void) {                        // from here on the land is there
    if (!r__land.th) { if (!SDL_GetAtomicInt(&r__land.done)) r__land_make(); return; }
    while (!SDL_GetAtomicInt(&r__land.done)) { r__alive(); SDL_Delay(1); }
    SDL_WaitThread(r__land.th, NULL); r__land.th = NULL;
}
static void r__land_drop(void) { if (r__land.th) SDL_WaitThread(r__land.th, NULL); r__land.th = NULL; SDL_free(r__land.px); r__land.px = NULL; }      // (no renderer came of it)
static SDL_GPUTexture *r__make_heights(R *r) {
    SDL_GPUDevice *dev = r->dev;
    const Uint32 n = GEO_HM, bytes = n * n * 2;
    uint16_t *px = r__land.px; r__land.px = NULL;
    if (!px) return NULL;
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = SDL_GPU_TEXTUREFORMAT_R16_UNORM;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = n;
    ti.height = n;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *tex = SDL_CreateGPUTexture(dev, &ti);
    SDL_GPUTransferBufferCreateInfo tbi;
    SDL_zero(tbi);
    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbi.size = bytes;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(dev, &tbi);
    void *map = tb ? SDL_MapGPUTransferBuffer(dev, tb, false) : NULL;
    if (!tex || !map) {
        if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb);
        if (tex) SDL_ReleaseGPUTexture(dev, tex);
        SDL_free(px);
        return NULL;
    }
    memcpy(map, px, bytes);
    SDL_UnmapGPUTransferBuffer(dev, tb);
    wy_maps(r);
    SDL_free(px);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src;
    SDL_zero(src);
    src.transfer_buffer = tb;
    src.pixels_per_row = n;
    src.rows_per_layer = n;
    SDL_GPUTextureRegion dst;
    SDL_zero(dst);
    dst.texture = tex;
    dst.w = n;
    dst.h = n;
    dst.d = 1;
    SDL_UploadToGPUTexture(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence) { SDL_WaitForGPUFences(dev, true, &fence, 1); SDL_ReleaseGPUFence(dev, fence); }
    SDL_ReleaseGPUTransferBuffer(dev, tb);
    return tex;
}

static bool r__vt_make(R *r, int n) {                                       // the material clipmap with n texels a side: it covers the same land, only finer. False: no room, it stays as it was
    SDL_GPUTextureCreateInfo vi;
    SDL_zero(vi);
    vi.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    vi.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    vi.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    vi.width = vi.height = (Uint32)n;
    vi.layer_count_or_depth = VT_LEVELS;
    vi.num_levels = 1;
    vi.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *a = SDL_CreateGPUTexture(r->dev, &vi);
    vi.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    SDL_GPUTexture *b = SDL_CreateGPUTexture(r->dev, &vi);
    if (!a || !b) { if (a) SDL_ReleaseGPUTexture(r->dev, a); if (b) SDL_ReleaseGPUTexture(r->dev, b); return false; }
    if (r->vt) SDL_ReleaseGPUTexture(r->dev, r->vt);
    if (r->vtsky) SDL_ReleaseGPUTexture(r->dev, r->vtsky);
    r->vt = a; r->vtsky = b; r->vt_n = n;
    for (int l = 0; l < VT_LEVELS; l++) r->vt_ok[l] = false;
    return true;
}
R *r_create(const r_desc *d) {
    r__stage(NULL);
    if (!d->heightmap || strcmp(d->heightmap, "none")) geo_terrain_load_heightmap(d->heightmap ? d->heightmap : "assets/heightmap.png");      // optional: without a file the terrain is the procedural one
    const bool described = !geo_terrain_has_heightmap() && wo_load(d->world ? d->world : "assets/world.txt"); const char *erosion = d->erosion ? d->erosion : described && wo.nrain ? "assets/erosion.bin" : NULL; if (d->erosion) geo_set_rain(NULL, -1);
    if (erosion && !geo_terrain_has_heightmap()) {
        size_t n = 0; uint8_t *e = fl_file(erosion, &n); uint32_t side = 0;
        if (e && n > 8 && !memcmp(e, "ERO1", 4)) { memcpy(&side, e + 4, 4); if (side < 2 || side > 8192 || n < 8 + (size_t)side * side * 3) side = 0; }
        if (side) { r__ero = e; r__ero_n = n; geo_terrain_set_erosion((const int16_t *)(const void *)(e + 8), e + 8 + (size_t)side * side * 2, (int)side); SDL_Log("gpu2: the land after the rain (%s)", erosion); }
        else { SDL_Log("gpu2: cannot read %s: the land stays as it was", erosion); SDL_free(e); }
    }
    r__land_start();
    SDL_Window *win = (SDL_Window *)d->window;
    SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, d->debug, NULL);
    if (!dev) { r__land_drop(); return NULL; }
    if (win) {                                          // no window: headless, everything is drawn into the internal image (screenshots read that back)
        if (!SDL_ClaimWindowForGPUDevice(dev, win)) { r__land_drop(); SDL_DestroyGPUDevice(dev); return NULL; }
        SDL_GPUPresentMode pm = d->vsync ? SDL_GPU_PRESENTMODE_VSYNC : SDL_GPU_PRESENTMODE_IMMEDIATE;
        if (!SDL_WindowSupportsGPUPresentMode(dev, win, pm)) pm = SDL_GPU_PRESENTMODE_VSYNC;   // always available
        SDL_SetGPUSwapchainParameters(dev, win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, pm);
    }

    R *r = (R *)SDL_calloc(1, sizeof *r);
    if (r) { memcpy(r->sun, R_SUN0, sizeof r->sun); memcpy(r->sky_sun, R_SUN0, sizeof r->sky_sun); r->night = R_NIGHT0; r->weather = R_WEATHER0; r->life = R_LIFE0; r->near_shadows = true; r->range = r->range_at = GD_REACH; r->gd_cell = 0.32f; r->acc_n = -9; r->look = R_LOOK0; r->veg = R_VEG0; r->clouds = R_CLOUDS0; r->water = R_WATER0; r->grade = R_GRADE0; }
    if (!r) { r__land_drop(); if (win) SDL_ReleaseWindowFromGPUDevice(dev, win); SDL_DestroyGPUDevice(dev); return NULL; }
    r->win = win;
    r->dev = dev;
    Scalability ceiling;
    sc_defaults(&ceiling);
    sc_load(&ceiling, "scalability.ini");               // optional: the user's ceiling (see sc_save for what it holds)
    if (d->fixed_res) ceiling.sc_render_res_boost = 0.0f;
    pl_init(&r->pl, &ceiling, d->base_w, d->base_h, d->budget_ms);
    pl_plan(&r->pl, &r->plan);
    r->depth_fmt = r__pick_depth(dev);
    r__stage("device and window"); r__pipes_start(r);
    r->prop = r__pipe(r, P_PROP);
    r->prop2 = r__pipe(r, P_PROP2);
    r->shadow = r__pipe(r, P_SHADOW);
    r->pcap = r__pipe(r, P_PCAP);
    r->pint = r__pipe(r, P_PINT);
    {
        SDL_GPUTextureCreateInfo qi;
        SDL_zero(qi);
        qi.type = SDL_GPU_TEXTURETYPE_2D;
        qi.num_levels = 1;
        qi.layer_count_or_depth = 1;
        qi.sample_count = SDL_GPU_SAMPLECOUNT_1;
        qi.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        qi.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        qi.width = 6 * PG_X; qi.height = PG_Y * PG_Z;
        r->prb = SDL_CreateGPUTexture(dev, &qi);
        qi.width = 48; qi.height = 8 * PG_BATCH;
        r->patlas = SDL_CreateGPUTexture(dev, &qi);
        qi.format = SDL_GPU_TEXTUREFORMAT_R16_FLOAT;
        r->patlasd = SDL_CreateGPUTexture(dev, &qi);
        qi.format = SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT; qi.width = 6 * PG_X; qi.height = PG_Y * PG_Z;
        r->prbv = SDL_CreateGPUTexture(dev, &qi);
        qi.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT; qi.width = PG_X; qi.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        r->prbo = SDL_CreateGPUTexture(dev, &qi);
        qi.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        qi.width = 48; qi.height = 8 * PG_BATCH;
        qi.format = r->depth_fmt;
        qi.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        r->pdepth = SDL_CreateGPUTexture(dev, &qi);
    }
    SDL_GPUTextureCreateInfo si;
    SDL_zero(si);
    si.type = SDL_GPU_TEXTURETYPE_2D;
    si.format = r->depth_fmt;
    si.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    si.width = si.height = SM_SIZE;
    si.layer_count_or_depth = 1;
    si.num_levels = 1;
    si.sample_count = SDL_GPU_SAMPLECOUNT_1;
    r->sm = SDL_CreateGPUTexture(dev, &si);
    si.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    si.width = si.height = PL_SIZE;
    si.layer_count_or_depth = 6 * PL_SLOTS;
    r->pls = SDL_CreateGPUTexture(dev, &si);
    r->smp_sm = r__sampler(dev, SDL_GPU_FILTER_NEAREST);
    r->terr = r__pipe(r, P_TERRAIN); r->terrz = r__pipe(r, P_TERRZ);
    r->taa = r__pipe(r, P_ACCUM); r->supp = r__pipe(r, P_FINAL); r->bloomp = r__pipe(r, P_BLOOM); r->lensp = r__pipe(r, P_LENS);
    r->vegp = r__pipe(r, P_VEG);
    r__stage("shaders of the model and the ground"); r->flora = r->vegp ? fl__load(r, dev, "assets/flora.bin") : NULL;
    r__stage("plants"); r__alive();
    r->waterp = r__pipe(r, P_WATER); r->seap = r__pipe(r, P_SEA); r->smallp = r__pipe(r, P_LEAFFALL); r->sockp = r__pipe(r, P_SOCK); r->webp = r__pipe(r, P_WEB);
    r->aop = r__pipe(r, P_AO);
    r->gradep = r__pipe(r, P_GRADE);
    r->up = r__pipe(r, P_UP);
    r->uip = r__pipe(r, P_WORDS);
    r->bake = r__pipe(r, P_BAKE);
    r->smp_lin = r__sampler(dev, SDL_GPU_FILTER_LINEAR);
    {
        SDL_GPUSamplerCreateInfo ci;
        SDL_zero(ci);
        ci.min_filter = ci.mag_filter = SDL_GPU_FILTER_LINEAR;
        ci.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
        ci.address_mode_u = ci.address_mode_v = ci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        ci.max_lod = (float)(SKY_MIPS - 1);
        r->smp_cube = SDL_CreateGPUSampler(dev, &ci);
        SDL_GPUTextureCreateInfo ti;
        SDL_zero(ti);
        ti.type = SDL_GPU_TEXTURETYPE_CUBE;
        ti.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ti.width = ti.height = SKY_SIZE;
        ti.layer_count_or_depth = 6;
        ti.num_levels = SKY_MIPS;
        ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
        r->skycube = SDL_CreateGPUTexture(dev, &ti);
        if (!r->skycube) SDL_Log("gpu2: no sky cube: %s", SDL_GetError());
        r->skyp = r__pipe(r, P_SKYCUBE);
        r->noise = r__make_noise(dev);
        r->sky_key[0] = 1e30f;
    }
#if SDL_VERSION_ATLEAST(3, 5, 2)
    if (SDL_GetVersion() >= SDL_VERSIONNUM(3, 5, 2)) {              // GPU timestamps (SDL 3.6 preview): the runtime must be the new one too
        r->ts_ns = SDL_GetGPUTimestampFrequency(dev);
        if (r->ts_ns > 0.0f) {
            SDL_GPUBufferCreateInfo bi;
            SDL_GPUTransferBufferCreateInfo ti;
            SDL_zero(bi); SDL_zero(ti);
            bi.usage = SDL_GPU_BUFFERUSAGE_QUERY;
            bi.size = TS_PASSES * 16;
            r->ts_buf = SDL_CreateGPUBuffer(dev, &bi);
            ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
            ti.size = TS_PASSES * 16;
            r->ts_tb = SDL_CreateGPUTransferBuffer(dev, &ti);
            if (!r->ts_buf || !r->ts_tb) { r->ts_ns = 0.0f; SDL_Log("gpu2: timestamps unavailable: %s", SDL_GetError()); }
            else SDL_Log("gpu2: GPU timestamps on (%.3f ns per tick)", r->ts_ns);
        } else SDL_Log("gpu2: this GPU has no timestamp queries: the planner uses the fence time");
    }
    if (!r->ts_ns) { if (r->ts_buf) SDL_ReleaseGPUBuffer(dev, r->ts_buf); if (r->ts_tb) SDL_ReleaseGPUTransferBuffer(dev, r->ts_tb); r->ts_buf = NULL; r->ts_tb = NULL; }
#endif
    r->smp_near = r__sampler(dev, SDL_GPU_FILTER_NEAREST);
    {
        SDL_GPUSamplerCreateInfo si;
        SDL_zero(si);
        si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR;
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
        si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        si.enable_anisotropy = true;
        si.max_anisotropy = 4.0f;                               // (16 looked the same and cost 2-3 ms on the meadow)
        si.max_lod = 16.0f;
        r->smp_rep = SDL_CreateGPUSampler(dev, &si);
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.max_anisotropy = 4.0f;
        si.max_lod = 0.0f;
        r->smp_vt = SDL_CreateGPUSampler(dev, &si);
    }
    r->smp_hm = r->smp_lin;
    GeoVertex *tv = NULL;
    uint32_t *ti = NULL;
    geo_gen_chunk(&tv, &ti, GEO_CHUNK_CELLS);
    r->chunk = geo_mesh_create(dev, tv, (uint32_t)vec_len(tv), ti, (uint32_t)vec_len(ti));
    vec_free(tv);
    vec_free(ti);
    r__stage("the rest up to the land"); r__land_wait();
    r__stage("waiting for the land"); r__alive();
    lm_make(r);
    r__stage("leaf map"); r__alive();
    r->hm = r__make_heights(r);
    rv_init(r);
    r__stage("rivers"); r__alive();
    r->hm_stream = geo_terrain_streamed() != 0;
    for (int i = 0; i < HM_TILES * HM_TILES; i++) { r->hm_t[i][0] = i % HM_TILES; r->hm_t[i][1] = i / HM_TILES; }       // (what r__make_heights filled)
    if (geo_terrain_streamed()) {                          // the whole world, coarse
        static uint16_t coarse[GEO_HM * GEO_HM];
        geo_terrain_coarse(coarse);
        SDL_GPUTextureCreateInfo ci;
        SDL_zero(ci);
        ci.type = SDL_GPU_TEXTURETYPE_2D; ci.format = SDL_GPU_TEXTUREFORMAT_R16_UNORM; ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ci.width = ci.height = GEO_HM; ci.layer_count_or_depth = 1; ci.num_levels = 1; ci.sample_count = SDL_GPU_SAMPLECOUNT_1;
        r->hm_far = SDL_CreateGPUTexture(dev, &ci);
        SDL_GPUTransferBufferCreateInfo cb;
        SDL_zero(cb);
        cb.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; cb.size = sizeof coarse;
        SDL_GPUTransferBuffer *ctb = SDL_CreateGPUTransferBuffer(dev, &cb);
        void *cm = ctb ? SDL_MapGPUTransferBuffer(dev, ctb, false) : NULL;
        if (r->hm_far && cm) {
            memcpy(cm, coarse, sizeof coarse);
            SDL_UnmapGPUTransferBuffer(dev, ctb);
            SDL_GPUCommandBuffer *ccmd = SDL_AcquireGPUCommandBuffer(dev);
            SDL_GPUCopyPass *ccp = SDL_BeginGPUCopyPass(ccmd);
            SDL_GPUTextureTransferInfo cs;
            SDL_zero(cs);
            cs.transfer_buffer = ctb; cs.pixels_per_row = GEO_HM; cs.rows_per_layer = GEO_HM;
            SDL_GPUTextureRegion cd;
            SDL_zero(cd);
            cd.texture = r->hm_far; cd.w = cd.h = GEO_HM; cd.d = 1;
            SDL_UploadToGPUTexture(ccp, &cs, &cd, false);
            SDL_EndGPUCopyPass(ccp);
            SDL_GPUFence *cf = SDL_SubmitGPUCommandBufferAndAcquireFence(ccmd);
            if (cf) { SDL_WaitForGPUFences(dev, true, &cf, 1); SDL_ReleaseGPUFence(dev, cf); }
        } else SDL_Log("gpu2: could not make the coarse heights: %s", SDL_GetError());
        if (ctb) SDL_ReleaseGPUTransferBuffer(dev, ctb);
    }
    if (r->hm_stream) {
        SDL_GPUSamplerCreateInfo wi;
        SDL_zero(wi);
        wi.min_filter = wi.mag_filter = SDL_GPU_FILTER_LINEAR;
        wi.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        wi.address_mode_u = wi.address_mode_v = wi.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;       // (the window wraps: a texel's slot is its coordinate modulo the texture)
        r->smp_hm = SDL_CreateGPUSampler(dev, &wi);
        SDL_GPUTransferBufferCreateInfo tbi;
        SDL_zero(tbi);
        tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tbi.size = HM_PER_FRAME * GEO_TILE * GEO_TILE * 2;
        r->hm_tb = SDL_CreateGPUTransferBuffer(dev, &tbi);
        if (!r->smp_hm || !r->hm_tb) { SDL_Log("gpu2: could not set up the height window: %s", SDL_GetError()); r->hm_stream = false; r->smp_hm = r->smp_lin; }
    }
    if (!r__vt_make(r, VT_SIZE)) SDL_Log("gpu2: could not make the virtual texture: %s", SDL_GetError());
    r__make_ground(r);
    r__set_paint_pixels(r, NULL, 0, 0);
    r__stage("ground textures"); r__load_model(r, d->model);
    r__stage("model");
    r__alive();
    if (!r->tex_a) r__make_material_arrays(r);              // (no model: the rocks still bind them)
    r__probe_relocate(r);
    r__gc_init(r);
    r__alive();
    r__rk_init(r);
    r__stage("rocks"); r__alive();
    r__grass_init(r);
    if (!r->chunk || !r->hm) SDL_Log("gpu2: could not make the terrain: %s", SDL_GetError());
    r->t_last = SDL_GetPerformanceCounter();
    SDL_Log("gpu2: driver %s, internal %dx%d, shaders %s", SDL_GetGPUDeviceDriver(dev), r->plan.internal_w, r->plan.internal_h,
            R_HAVE_SHADERS ? "ready" : "not generated yet (clear only: run `make shaders`)");
    r__stage("the rest"); SDL_Log("gpu2: the start (ms): %s", r__stages);
    SDL_Log("gpu2: %d of %d pipelines after %llu ms, %.0f ms of the driver's work on %d threads (it compiles the shaders, or takes what it has kept)", r__pipe_n, (int)P_COUNT, (unsigned long long)(SDL_GetTicks() - r__pp.t0), r__pipe_ms, r__pp.n);
    return r;
}

void r_destroy(R *r) {
    if (!r) return;
    r__pipes_end(r);
    SDL_WaitForGPUIdle(r->dev);
    geo_mesh_destroy(r->dev, r->chunk);
    if (r->hm) SDL_ReleaseGPUTexture(r->dev, r->hm);
    if (r->hm_far) SDL_ReleaseGPUTexture(r->dev, r->hm_far);
    if (r->hm_tb) SDL_ReleaseGPUTransferBuffer(r->dev, r->hm_tb);
    if (r->hm_stream && r->smp_hm) SDL_ReleaseGPUSampler(r->dev, r->smp_hm);
    if (r->vt) SDL_ReleaseGPUTexture(r->dev, r->vt);
    if (r->vtsky) SDL_ReleaseGPUTexture(r->dev, r->vtsky);
    lm_free(r);
    if (r->land) SDL_ReleaseGPUTexture(r->dev, r->land);
    if (r->way) SDL_ReleaseGPUTexture(r->dev, r->way);
    if (r->bake) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->bake);
    if (r->up) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->up);
    if (r->uip) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->uip);
    if (r->ovt) SDL_ReleaseGPUTexture(r->dev, r->ovt);
    if (r->terr) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->terr);
    if (r->terrz) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->terrz);
    gd_free(r); rv_free(r);
    vec_free(r->chunks);
    if (r->prop) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->prop);
    if (r->prop2) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->prop2);
    if (r->shadow) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->shadow);
    if (r->sm) SDL_ReleaseGPUTexture(r->dev, r->sm);
    if (r->prb) SDL_ReleaseGPUTexture(r->dev, r->prb);
    if (r->patlas) SDL_ReleaseGPUTexture(r->dev, r->patlas);
    if (r->patlasd) SDL_ReleaseGPUTexture(r->dev, r->patlasd);
    if (r->prbv) SDL_ReleaseGPUTexture(r->dev, r->prbv);
    if (r->prbo) SDL_ReleaseGPUTexture(r->dev, r->prbo);
    if (r->pdepth) SDL_ReleaseGPUTexture(r->dev, r->pdepth);
    if (r->pcap) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->pcap);
    if (r->pint) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->pint);
    if (r->pls) SDL_ReleaseGPUTexture(r->dev, r->pls);
    if (r->smp_sm) SDL_ReleaseGPUSampler(r->dev, r->smp_sm);
    r__rk_free(r);
    r__gc_free(r);
    geo_model_free(r->dev, &r->model);
    lt_list_free(&r->lights);
    if (r->taa) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->taa);
    if (r->vegp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->vegp);
    if (r->waterp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->waterp);
    if (r->seap) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->seap);
    if (r->webp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->webp);
    if (r->sockp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->sockp);
    if (r->smallp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->smallp);
    sh_free(r);
    if (r->gradep) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->gradep);
    if (r->fin) SDL_ReleaseGPUTexture(r->dev, r->fin);
    if (r->now) SDL_ReleaseGPUTexture(r->dev, r->now);
    if (r->blm) SDL_ReleaseGPUTexture(r->dev, r->blm);
    for (int i = 0; i < 2; i++) if (r->sup[i]) SDL_ReleaseGPUTexture(r->dev, r->sup[i]);
    if (r->supp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->supp);
    if (r->lensp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->lensp);
    if (r->len) SDL_ReleaseGPUTexture(r->dev, r->len);
    if (r->bloomp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->bloomp);
    fl__free(r->dev, r->flora);
    if (r->grassp) SDL_ReleaseGPUComputePipeline(r->dev, r->grassp);
    if (r->grass_b) SDL_ReleaseGPUBuffer(r->dev, r->grass_b);
    if (r->grass_args) SDL_ReleaseGPUBuffer(r->dev, r->grass_args);
    if (r->grass_tb) SDL_ReleaseGPUTransferBuffer(r->dev, r->grass_tb);
    if (r->aop) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->aop);
    if (r->aotex) SDL_ReleaseGPUTexture(r->dev, r->aotex);
    if (r->smp_rep) SDL_ReleaseGPUSampler(r->dev, r->smp_rep);
    if (r->smp_vt) SDL_ReleaseGPUSampler(r->dev, r->smp_vt);
    if (r->smp_cube) SDL_ReleaseGPUSampler(r->dev, r->smp_cube);
    if (r->skycube) SDL_ReleaseGPUTexture(r->dev, r->skycube);
    if (r->noise) SDL_ReleaseGPUTexture(r->dev, r->noise);
    if (r->skyp) SDL_ReleaseGPUGraphicsPipeline(r->dev, r->skyp);
    if (r->ground) SDL_ReleaseGPUTexture(r->dev, r->ground);
    if (r->paint) SDL_ReleaseGPUTexture(r->dev, r->paint);
    if (r->pwin) SDL_ReleaseGPUTexture(r->dev, r->pwin);
    if (r->pw_tb) SDL_ReleaseGPUTransferBuffer(r->dev, r->pw_tb);
    if (r->tex_a) SDL_ReleaseGPUTexture(r->dev, r->tex_a);
    if (r->tex_d) SDL_ReleaseGPUTexture(r->dev, r->tex_d);
    if (r->smp_lin) SDL_ReleaseGPUSampler(r->dev, r->smp_lin);
    if (r->smp_near) SDL_ReleaseGPUSampler(r->dev, r->smp_near);
    for (int i = 0; i < 2; i++) { if (r->hist[i]) SDL_ReleaseGPUTexture(r->dev, r->hist[i]); if (r->ill[i]) SDL_ReleaseGPUTexture(r->dev, r->ill[i]); }
    if (r->alb) SDL_ReleaseGPUTexture(r->dev, r->alb);
    if (r->depth) SDL_ReleaseGPUTexture(r->dev, r->depth);
    if (r->rt) SDL_ReleaseGPUTexture(r->dev, r->rt);
    if (r->win) SDL_ReleaseWindowFromGPUDevice(r->dev, r->win);
    if (r->ts_buf) SDL_ReleaseGPUBuffer(r->dev, r->ts_buf);
    if (r->ts_tb) SDL_ReleaseGPUTransferBuffer(r->dev, r->ts_tb);
    if (r->adapt_tex) SDL_ReleaseGPUTexture(r->dev, r->adapt_tex);
    if (r->adapt_tb) SDL_ReleaseGPUTransferBuffer(r->dev, r->adapt_tb);
    SDL_free(r->ref_shot);
    if (r__ero) { geo_terrain_set_erosion(NULL, NULL, 0); SDL_free(r__ero); r__ero = NULL; }
    SDL_DestroyGPUDevice(r->dev);
    SDL_free(r);
}

static bool r__ensure_target(R *r, int w, int h, bool twice) {      // twice: the picture that is shown is made twice as wide and high (super.frag)
    if (r->rt && r->rt_w == w && r->rt_h == h && (r->out_w > w) == twice) return true;
    if (r->rt) { SDL_WaitForGPUIdle(r->dev); SDL_ReleaseGPUTexture(r->dev, r->rt); r->rt = NULL; }
    if (r->depth) { SDL_ReleaseGPUTexture(r->dev, r->depth); r->depth = NULL; }
    for (int i = 0; i < 2; i++) { if (r->hist[i]) { SDL_ReleaseGPUTexture(r->dev, r->hist[i]); r->hist[i] = NULL; } if (r->ill[i]) { SDL_ReleaseGPUTexture(r->dev, r->ill[i]); r->ill[i] = NULL; } }
    if (r->alb) { SDL_ReleaseGPUTexture(r->dev, r->alb); r->alb = NULL; }
    if (r->fin) { SDL_ReleaseGPUTexture(r->dev, r->fin); r->fin = NULL; }
    if (r->now) { SDL_ReleaseGPUTexture(r->dev, r->now); r->now = NULL; }
    if (r->blm) { SDL_ReleaseGPUTexture(r->dev, r->blm); r->blm = NULL; }
    if (r->len) { SDL_ReleaseGPUTexture(r->dev, r->len); r->len = NULL; }
    for (int i = 0; i < 2; i++) if (r->sup[i]) { SDL_ReleaseGPUTexture(r->dev, r->sup[i]); r->sup[i] = NULL; }
    r->out_w = twice ? w * 2 : w; r->out_h = twice ? h * 2 : h; r->sup_valid = false;
    r->hist_valid = false;
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = R_SCENE_FMT;
    ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = (Uint32)w;
    ti.height = (Uint32)h;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    r->rt = SDL_CreateGPUTexture(r->dev, &ti);
    r->rt_w = w;
    r->rt_h = h;
    SDL_GPUTextureCreateInfo hi = ti;                   // (the history: same format and size as the target)
    r->hist[0] = SDL_CreateGPUTexture(r->dev, &hi);
    r->hist[1] = SDL_CreateGPUTexture(r->dev, &hi);
    r->now = SDL_CreateGPUTexture(r->dev, &hi);
    hi.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    r->alb = SDL_CreateGPUTexture(r->dev, &hi);
    hi.width = (Uint32)r->out_w; hi.height = (Uint32)r->out_h;
    r->fin = SDL_CreateGPUTexture(r->dev, &hi);
    hi.format = R_SCENE_FMT;
    r->len = SDL_CreateGPUTexture(r->dev, &hi);
    hi.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    if (twice) for (int i = 0; i < 2; i++) r->sup[i] = SDL_CreateGPUTexture(r->dev, &hi);
    hi.width = (Uint32)w; hi.height = (Uint32)h;
    r->blm = SDL_CreateGPUTexture(r->dev, &hi);
    r->ill[0] = SDL_CreateGPUTexture(r->dev, &hi);
    r->ill[1] = SDL_CreateGPUTexture(r->dev, &hi);
    ti.format = r->depth_fmt;
    ti.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    r->depth = SDL_CreateGPUTexture(r->dev, &ti);
    return r->rt && r->depth && r->hist[0] && r->hist[1] && r->alb && r->ill[0] && r->ill[1] && r->now && r->blm && r->fin && (!twice || (r->sup[0] && r->sup[1]));
}

#include "ways.h"
// a level's texel size: 0.5 m doubling per level, but the last level is the whole world (4 km, or the streamed file's)
static float r__vt_texel(int l) { return l == VT_LEVELS - 1 ? geo_terrain_world() / (float)VT_SIZE : VT_TEXEL0 * (float)(1 << l); }

// repaint one level of the virtual texture around (cx, cz): the center snaps to 16 texels, so a level's content only ever moves in whole steps
static void r__vt_bake(R *r, SDL_GPUCommandBuffer *cmd, int l, float cx, float cz) {
    float texel = r__vt_texel(l), extent = (float)VT_SIZE * texel, snap = 16.0f * texel;
    bool whole = l == VT_LEVELS - 1;                                    // the last level: the whole world, painted once, from the coarse heights
    bool fixed = whole || (l == VT_LEVELS - 2 && !r->hm_stream);          // (the level below it covers the whole 4 km world too, unless that is bigger than the height window: then it follows the camera)                  // (the coarsest level covers the whole 4 km world, unless the world is bigger than the height window: then it follows the camera too)
    float c[2] = { fixed ? 0.0f : floorf(cx / snap + 0.5f) * snap, fixed ? 0.0f : floorf(cz / snap + 0.5f) * snap };
    float u[32 + 48 * 4 + 4 + WY_FIELDS * 8 + 56] = { c[0], c[1], texel * (float)VT_SIZE / (float)r->vt_n, extent, GEO_HMIN, GEO_HRANGE, whole ? geo_terrain_world() : GEO_WINDOW, (r->dbg & 32768) ? 1.0f : 0.0f, r->sun[0], r->sun[1], r->sun[2], r->land ? 1.0f + (float)wy_nfield : 0.0f,
                    (float)r->ndecal, r->paint_world, r->river && r->river->map ? 1.0f : 0.0f, r->gs_ok ? 1.0f : 0.0f };
    memcpy(u + 16, r->gs_lvp, sizeof r->gs_lvp);
    memcpy(u + 32, r->decal, sizeof r->decal); memcpy(u + 32 + 48 * 4 + 4, wy_field, sizeof wy_field);
    { float *q = u + 32 + 48 * 4 + 4 + WY_FIELDS * 8; int n = 0; for (int i = 0; i < geo_pond_count() && n < 12; i++) { const GeoPond *p = geo_pond_get(i); if (p->kind == GEO_POND_CYAN || p->kind == GEO_POND_LAVA) continue; q[n * 4] = p->x; q[n * 4 + 1] = p->z; q[n * 4 + 2] = p->r * 1.7f + 14.0f; q[n++ * 4 + 3] = (float)p->kind; } q += 48; memcpy(q, geo_volcano(), 24); q[6] = wo.moor; }
    if (r->pwin) { float *pw = u + 32 + 48 * 4; pw[0] = r->pw_org[0]; pw[1] = r->pw_org[1]; pw[2] = (float)(PW_TILES * PW_PX) * 2.0f; pw[3] = 1.0f + (float)r->pw_ph[0] + (float)(PW_TILES * r->pw_ph[1]); }
    SDL_GPUColorTargetInfo ct[2];
    SDL_zero(ct);
    ct[0].texture = r->vt;
    ct[1].texture = r->vtsky;
    for (int i = 0; i < 2; i++) {
        ct[i].layer_or_depth_plane = (Uint32)l;
        ct[i].load_op = SDL_GPU_LOADOP_DONT_CARE;
        ct[i].store_op = SDL_GPU_STOREOP_STORE;
    }
    SDL_GPURenderPass *bp = r__begin(r, cmd, 0, ct, 2, NULL);
    SDL_GPUTextureSamplerBinding hb = { whole && r->hm_far ? r->hm_far : r->hm, whole && r->hm_far ? r->smp_lin : r->smp_hm };
    SDL_BindGPUGraphicsPipeline(bp, r->bake);
    SDL_GPUTextureSamplerBinding hb2[7] = { hb, { r->sm ? r->sm : r->hm, r->smp_sm }, { r->paint ? r->paint : r->hm, r->smp_lin }, { r->pwin ? r->pwin : r->hm, r->smp_rep }, { r->river && r->river->map ? r->river->map : r->hm, r->smp_lin }, { r->land ? r->land : r->hm, r->smp_rep }, { r->way ? r->way : r->hm, r->smp_lin } };
    SDL_BindGPUFragmentSamplers(bp, 0, hb2, 7);
    SDL_PushGPUFragmentUniformData(cmd, 0, u, sizeof u);
    SDL_DrawGPUPrimitives(bp, 3, 1, 0, 0);
    SDL_EndGPURenderPass(bp);
    r->vt_c[l][0] = c[0];
    r->vt_c[l][1] = c[1];
    r->vt_ok[l] = true;
}

// the height window: the tiles around the camera that the texture does not hold yet are uploaded (nearest the camera first would be nicer; the budget covers a jump in a few frames)
static bool r__hm_stream(R *r, SDL_GPUCommandBuffer *cmd, const float cam[3]) {      // false: tiles are still missing (the virtual texture waits: it would paint from stale heights)
    if (!r->hm_stream) return true;
    int w0[2] = { (int)floorf((cam[0] + 2048.0f) / (2.0f * GEO_TILE)) - HM_TILES / 2, (int)floorf((cam[2] + 2048.0f) / (2.0f * GEO_TILE)) - HM_TILES / 2 };    // the window's first tile
    int todo[HM_PER_FRAME][3], n = 0;                                   // (slot, tile x, tile z)
    for (int sz = 0; sz < HM_TILES && n < HM_PER_FRAME; sz++)
        for (int sx = 0; sx < HM_TILES && n < HM_PER_FRAME; sx++) {
            int tx = w0[0] + (((sx - w0[0]) % HM_TILES) + HM_TILES) % HM_TILES, tz = w0[1] + (((sz - w0[1]) % HM_TILES) + HM_TILES) % HM_TILES;
            int *have = r->hm_t[sz * HM_TILES + sx];
            if (have[0] == tx && have[1] == tz) continue;
            todo[n][0] = sz * HM_TILES + sx; todo[n][1] = tx; todo[n][2] = tz; n++;
        }
    if (!n) return true;
    uint16_t *map = (uint16_t *)SDL_MapGPUTransferBuffer(r->dev, r->hm_tb, true);
    if (!map) return false;
    for (int i = 0; i < n; i++) geo_terrain_tile(todo[i][1] * GEO_TILE, todo[i][2] * GEO_TILE, map + (size_t)i * GEO_TILE * GEO_TILE);
    SDL_UnmapGPUTransferBuffer(r->dev, r->hm_tb);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    for (int i = 0; i < n; i++) {
        SDL_GPUTextureTransferInfo src;
        SDL_zero(src);
        src.transfer_buffer = r->hm_tb;
        src.offset = (Uint32)((size_t)i * GEO_TILE * GEO_TILE * 2);
        src.pixels_per_row = GEO_TILE;
        src.rows_per_layer = GEO_TILE;
        SDL_GPUTextureRegion dst;
        SDL_zero(dst);
        dst.texture = r->hm;
        dst.x = (Uint32)((todo[i][0] % HM_TILES) * GEO_TILE);
        dst.y = (Uint32)((todo[i][0] / HM_TILES) * GEO_TILE);
        dst.w = dst.h = GEO_TILE;
        dst.d = 1;
        SDL_UploadToGPUTexture(cp, &src, &dst, false);
        r->hm_t[todo[i][0]][0] = todo[i][1];
        r->hm_t[todo[i][0]][1] = todo[i][2];
    }
    SDL_EndGPUCopyPass(cp);
    return n < HM_PER_FRAME;
}

// vegetation, the CPU's half: the hash and the noise that shaders/veg.vert has too
static uint32_t vg_hash(uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
static float vg_h01(uint32_t x) { return (float)(vg_hash(x) & 0xffffffu) / 16777216.0f; }
static uint32_t vg_ih(int cx, int cz, uint32_t salt) { return vg_hash((uint32_t)cx * 0x9E3779B1u ^ vg_hash((uint32_t)cz + salt * 0x85ebca6bu)); }
static float vg_vnoise(float px, float pz, uint32_t salt) {
    float ix = floorf(px), iz = floorf(pz), fx = px - ix, fz = pz - iz;
    fx = fx * fx * (3.0f - 2.0f * fx); fz = fz * fz * (3.0f - 2.0f * fz);
    int cx = (int)ix, cz = (int)iz;
    float a = vg_h01(vg_ih(cx, cz, salt)), b = vg_h01(vg_ih(cx + 1, cz, salt)), c = vg_h01(vg_ih(cx, cz + 1, salt)), d = vg_h01(vg_ih(cx + 1, cz + 1, salt));
    float t0 = a + (b - a) * fx, t1 = c + (d - c) * fx;
    return t0 + (t1 - t0) * fz;
}
static float vg_smooth(float a, float b, float x) { float t = (x - a) / (b - a); t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3.0f - 2.0f * t); }

static void r__vt_block(const R *r, float vtu[VT_LEVELS + 2][4]) {      // the virtual texture's levels, then the model's bounds (the terrain shades its shadow and occlusion from them)
    memset(vtu, 0, sizeof(float) * 4 * (VT_LEVELS + 2));
    for (int l = 0; l < VT_LEVELS; l++) {
        vtu[l][0] = r->vt_c[l][0]; vtu[l][1] = r->vt_c[l][1];
        vtu[l][2] = 1.0f / ((float)VT_SIZE * r__vt_texel(l)); vtu[l][3] = 0.0f;
    }
    vtu[0][3] = r->land ? 1.0f : 0.0f;                    // (there is a map of the land: src/ways.c)
    vtu[VT_LEVELS - 1][3] = (r->hm_stream ? 1.0f : 0.0f) + (r->gs_ok ? 2.0f : 0.0f);               // (the shader: level 4 follows the camera and fades at its edge)
    if (r->has_model) {
        const int dn[3] = { PG_X, PG_Y, PG_Z };
        for (int c = 0; c < 3; c++) { vtu[VT_LEVELS][c] = r->pv_org[c]; vtu[VT_LEVELS + 1][c] = r->pv_org[c] + r->pv_sp[c] * (float)dn[c]; }
        // the two side colours ride in the spare w of the bounds, as whole numbers (6 bits a channel: a float holds 24 bits exactly); [5].w is 1 + the east one
        float pk[2];
        for (int s = 0; s < 2; s++) {
            int q[3];
            for (int c = 0; c < 3; c++) { float t = r->tint[s][c]; q[c] = (int)(63.0f * (t < 0 ? 0 : t > 1 ? 1 : t) + 0.5f); }
            pk[s] = (float)(q[0] | (q[1] << 6) | (q[2] << 12));
        }
        vtu[VT_LEVELS][3] = 1.0f + pk[1];
        vtu[VT_LEVELS + 1][3] = pk[0];
    }
}
// the plants' and the grass's uniform block (veg.vert, grass.comp, tree.vert)
typedef struct { float view_proj[16]; float cam[4]; float hp[4]; float wd[4]; float wind[4]; float k[4]; float lv[8][4]; float cells[4]; float blades[4]; float cl[4]; float cl2[4]; float sunv[4]; float rk[4]; float ring[4]; float ring_dt[4]; float outer[4]; } VegBlock;
static float r__gd_side(const R *r), r__gd_side2(const R *r);
static void r__veg_block(const R *r, const r_view *v, const FramePlan *plan, const float *vp, float vtu[VT_LEVELS + 2][4], VegBlock *g) {
    memset(g, 0, sizeof *g);
    memcpy(g->view_proj, vp, sizeof g->view_proj);
    g->cam[0] = v->cam_pos[0]; g->cam[1] = v->cam_pos[1]; g->cam[2] = v->cam_pos[2]; g->cam[3] = 1.0f / r->look.fog_distance;
    memcpy(g->lv, vtu, sizeof g->lv); g->lv[1][3] = 0.5f * geo_terrain_world();      // (grass.comp: past the edge there is no ground)
    float dir = r->veg.wind_deg * 0.0174532925f;
    g->hp[0] = GEO_HMIN; g->hp[1] = GEO_HRANGE; g->hp[2] = GEO_WINDOW; g->hp[3] = (1.0f + 1.5f * r->weather.bloom) * (1.0f - 0.8f * fminf(r->weather.autumn, 1.0f)) * (1.0f - fminf(2.0f * r->weather.lying, 1.0f)) * (1.0f - r->weather.bare);      // (how many flowers)
    g->wd[0] = (float)(r__ticks(r) % 3600000u) / 1000.0f; g->wd[1] = 1.0f - (plan->veg_error - 1.0f) / 3.0f * 0.7f; g->wd[2] = r->veg.treeline; g->wd[3] = 1.0f;
    g->wind[0] = cosf(dir); g->wind[1] = sinf(dir); g->wind[2] = r->veg.wind_strength; g->wind[3] = r->look.fog_falloff;
    memcpy(g->cl, r->cl, sizeof g->cl); memcpy(g->cl2, r->cl2, sizeof g->cl2);
    g->sunv[0] = r->sun[0]; g->sunv[1] = r->sun[1]; g->sunv[2] = r->sun[2]; g->sunv[3] = r->veg.grass_cull_off == 1 ? 0.0f : r->veg.grass_cull_off == 2 ? 2.0f : 1.0f;
    g->ring_dt[0] = r->frame_dt;                    // (how far the plants have moved since then: motion.glsl)
    if (r__gd_side(r) > 0.0f && r->gd_now > 4.0f) { g->ring_dt[1] = 1.0f / r__gd_side(r); g->ring_dt[2] = r->gd_now; if (r->gd_far1 > 0.0f && r__gd_side2(r) > 0.0f) { g->outer[0] = 1.0f / r__gd_side2(r); g->outer[1] = r->gd_far1; } }
    g->rk[0] = r->rk_ready ? r->rk_density : 0.0f; g->rk[1] = r->rk_cell;      // (the rocks: no grass under them)
}

static float r__wide(const R *r) { return r->ultra ? 0.0f : (r->range - GD_REACH) / (GD_FAR - GD_REACH); }      // 0: the usual distances .. 1: as far as the slider goes (r_set_range)
static void r__range_step(R *r);
static float r__grass_radius(const R *r, const FramePlan *plan) {         // (the grass reaches far at full geometry, and only about half as far at the lowest: the cheapest setting keeps the old small radius)
    float sc = 1.0f - (plan->veg_error - 1.0f) / 3.0f * 0.7f;       // 1 at full geometry, 0.3 at the coarsest
    return r->veg.grass_distance * (0.3f + 0.7f * sc);
}

#include "river.c"
#include "flora.c"
#include "ways.c"
#include "leaf.c"
#include "ground.c"
#include "shore.c"
#include "small.c"
#include "fire.c"

// ---- the pipelines, made on a few threads (see the list P_ at the top)
static void *r__pipe_make(R *r, int which) {
#if R_HAVE_SHADERS
    SDL_GPUDevice *dev = r->dev; const SDL_GPUTextureFormat z = r->depth_fmt;
    switch (which) {
    case P_PROP: return r__make_mesh(dev, z, 0);            case P_TERRAIN: return r__make_mesh(dev, z, 1);         case P_PCAP: return r__make_mesh(dev, z, 2);
    case P_PROP2: return r__make_mesh(dev, z, 3);           case P_HOLE: return r__make_mesh(dev, z, 4);            case P_TERRZ: return r__make_mesh(dev, z, 5);
    case P_ACCUM: return r__make_post(dev, 0);              case P_AO: return r__make_post(dev, 1);                 case P_BAKE: return r__make_post(dev, 2);
    case P_PINT: return r__make_post(dev, 3);               case P_GRADE: return r__make_post(dev, 4);              case P_FINAL: return r__make_post(dev, 5);
    case P_BLOOM: return r__make_post(dev, 6);              case P_LENS: return r__make_post(dev, 7);
    case P_WATER: return r__make_water(dev, z, false);      case P_SEA: return r__make_water(dev, z, true);         case P_RIVER: return rv_pipe(r);
    case P_LEAFFALL: return sm_pipe(r, 0);                  case P_SOCK: return sm_pipe(r, 1);                      case P_WEB: return sm_pipe(r, 2);
    case P_PLUME: return fr_pipe(r);
    case P_SPRAY: return sm_spray_pipe(r);                  case P_GROUND: return gd_pipe(dev, z);                  case P_SHADOW: return r__make_shadow(dev, z);
    case P_VEG: return r__make_veg(dev, z, false);          case P_FLORA: return fl__pipe(dev, z, false);           case P_FLORAZ: return fl__pipe(dev, z, true);           case P_CANOPY: return fl__canpipe(dev, false);
    case P_CANOPY_NEAR: return fl__canpipe(dev, true);      case P_ROCK: return r__rk_pipe(r, false);               case P_ROCKSHADOW: return r__rk_pipe(r, true);
    case P_SKYCUBE: return r__make_skycube(dev);
    case P_UP: return r->win ? r__make_upscale(dev, SDL_GetGPUSwapchainTextureFormat(dev, r->win), false) : NULL;
    case P_WORDS: return r->win ? r__make_upscale(dev, SDL_GetGPUSwapchainTextureFormat(dev, r->win), true) : NULL;
    case P_HIZ: return r__compute(dev, hiz_comp_spv, sizeof hiz_comp_spv, hiz_comp_msl, sizeof hiz_comp_msl, 1, 0, 1, 0, 8, 8);
    case P_CULL: return r__compute(dev, cull_comp_spv, sizeof cull_comp_spv, cull_comp_msl, sizeof cull_comp_msl, 10, 1, 0, 3, 64, 1);
    case P_SCATTER: return r__compute(dev, scatter_comp_spv, sizeof scatter_comp_spv, scatter_comp_msl, sizeof scatter_comp_msl, 13, 0, 0, 2, 64, 1);
    case P_GRASS: return r__compute(dev, grass_comp_spv, sizeof grass_comp_spv, grass_comp_msl, sizeof grass_comp_msl, 5, 0, 0, 2, 64, 1);
    }
#endif
    (void)r; (void)which;
    return NULL;
}
static bool r__pipe_is_compute(int which) { return which == P_HIZ || which == P_CULL || which == P_SCATTER || which == P_GRASS; }
static int SDLCALL r__pipes_run(void *arg) {
    R *r = (R *)arg; int k;
    while ((k = SDL_AddAtomicInt(&r__pp.next, 1)) < P_COUNT) { if (SDL_getenv("GPU2_SLOW_START")) SDL_Delay((Uint32)SDL_atoi(SDL_getenv("GPU2_SLOW_START"))); r__pp.p[k] = r__pipe_make(r, k); SDL_SetAtomicInt(&r__pp.ready[k], 1); SDL_AddAtomicInt(&r__pp.made, 1); }
    return 0;
}
static void r__pipes_start(R *r) {
    SDL_zero(r__pp); r__pp.t0 = SDL_GetTicks(); r__pp.dev = r->dev; r__pp.r = r;
    int n = SDL_GetNumLogicalCPUCores() - 1; n = n < 1 ? 1 : n > R_PIPE_THREADS ? R_PIPE_THREADS : n;
    for (int i = 0; i < n; i++) {        // (a compiler wants more stack than a thread's usual megabyte)
        const SDL_PropertiesID q = SDL_CreateProperties(); SDL_SetPointerProperty(q, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)r__pipes_run); SDL_SetStringProperty(q, SDL_PROP_THREAD_CREATE_NAME_STRING, "pipelines");
        SDL_SetPointerProperty(q, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, r); SDL_SetNumberProperty(q, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 8 << 20);
        if ((r__pp.th[r__pp.n] = SDL_CreateThreadWithProperties(q)) != NULL) r__pp.n++;
        SDL_DestroyProperties(q);
    }
}
static void *r__pipe(R *r, int which) {
    if (r__pp.r != r || !r__pp.n || SDL_GetAtomicInt(&r__pp.ready[which]) == 2) return r__pipe_make(r, which);      // (2: the one from the start is gone already: a second one, for another range)
    r__alive();
    const char *was = r__at; if (!SDL_GetAtomicInt(&r__pp.ready[which])) r__at = "the driver compiles the shaders";
    while (!SDL_GetAtomicInt(&r__pp.ready[which])) { if (r__busy) r__busy(); SDL_Delay(2); }
    r__at = was; void *p = r__pp.p[which]; r__pp.p[which] = NULL; SDL_SetAtomicInt(&r__pp.ready[which], 2); return p;                 // (taken: it is the caller's from now on)
}
static void r__pipes_end(R *r) {                        // what nobody has taken goes
    if (r__pp.r != r) return;
    for (int i = 0; i < r__pp.n; i++) SDL_WaitThread(r__pp.th[i], NULL);
    for (int k = 0; k < P_COUNT; k++) if (r__pp.p[k]) { if (r__pipe_is_compute(k)) SDL_ReleaseGPUComputePipeline(r->dev, r__pp.p[k]); else SDL_ReleaseGPUGraphicsPipeline(r->dev, r__pp.p[k]); }
    SDL_zero(r__pp);
}

// before the main pass: the tufts in view are listed (grass.comp), up to 3 rings around the camera, each its own grid (its cell from its blades per m2: 3 blades a tuft, 9 in 10 cells hold one) with a
// square hole where the ring inside takes over. Fills each ring's cell and blades across a card (0: tufts); returns how many cells were looked at
static float r__gd_side2(const R *r) { const struct Ground *g = r->gd_out[0]; return g && g->ok ? g->t * (float)g->n : 0.0f; }
static float r__gd_side(const R *r) { return r->gd && r->gd->ok ? r->gd->t * (float)r->gd->n : 0.0f; }
static SDL_GPUTextureSamplerBinding r__ledge(const R *r) { SDL_GPUTextureSamplerBinding b = { r->gd && r->gd->ok ? r->gd->base : r->hm, r->gd && r->gd->ok ? r->gd->smp2 : r->smp_hm }; return b; }      // (the near ground's real height: grass.comp, tree.vert)
static SDL_GPUTextureSamplerBinding r__ledge2(const R *r) { const Ground *g = r->gd_out[0]; if (!g || !g->ok) return r__ledge(r); SDL_GPUTextureSamplerBinding b = { g->base, g->smp2 }; return b; }
static int r__grass(R *r, SDL_GPUCommandBuffer *cmd, const r_view *v, const FramePlan *plan, float cells[4], float blades[4]) {
    memset(cells, 0, 4 * sizeof(float)); memset(blades, 0, 4 * sizeof(float));
    const float wide = r__wide(r), R = r__grass_radius(r, plan) * (r->ultra ? 4.6f : 1.0f + 3.6f * wide);
    r_veg uv = r->veg; const r_veg *gv = &uv;
    if (r->ultra) { static const float B[3] = { 1.0f, 2.2f, 3.6f }, D[3] = { 5.0f, 5.0f, 4.6f }; for (int q = 0; q < 3; q++) { uv.ring_blades[q] *= B[q]; uv.ring_radius[q] *= D[q]; } }      // (80 m of single blades, then two rings of cards, out to 415 m)
    if (wide > 0.0f) for (int q = 0; q < 3; q++) { static const float B[3] = { 0.0f, 0.3f, 0.8f }, D[3] = { 1.2f, 2.2f, 3.6f }; uv.ring_blades[q] *= 1.0f + B[q] * wide; uv.ring_radius[q] *= 1.0f + D[q] * wide; }      // (the single blades reach less far than without limits: they cost most)
    r->ref_grass = 0;
    if (!r->grass_on || !gv->grass || R < 1.0f) return 0;
    int nr = gv->grass_rings < 1 ? 1 : gv->grass_rings > 3 ? 3 : gv->grass_rings, total = 0;
    float last = gv->ring_radius[nr - 1] > 1.0f ? gv->ring_radius[nr - 1] : 1.0f, prev = 0.0f, rad[3] = { 0 }, vtu[VT_LEVELS + 2][4];
    for (int q = 0; q < nr; q++) {
        float bl = gv->ring_blades[q] * gv->grass_density / 0.9f;
        rad[q] = gv->ring_radius[q] * R / last;
        if (rad[q] < 0.5f || bl < 0.05f) { rad[q] = 0.0f; continue; }
        cells[q] = sqrtf(2.7f / bl);
        if (gv->grass_card_ring > 0 && q + 1 >= gv->grass_card_ring) {          // (a card: two crossed quads, that many blades across each, about bl blades in the cell)
            cells[q] = bl >= 8.0f ? 0.8f : 1.2f;
            float k = floorf(bl * cells[q] * cells[q] / 1.8f + 0.5f);
            blades[q] = k < 2.0f ? 2.0f : k > 20.0f ? 20.0f : k;
        }
        if (cells[q] < 0.06f) cells[q] = 0.06f;
    }
    r__vt_block(r, vtu);
    VegBlock g;
    r__veg_block(r, v, plan, v->view_proj, vtu, &g);
    memcpy(g.cells, cells, sizeof g.cells); memcpy(g.blades, blades, sizeof g.blades);
    SDL_GPUCopyPass *zp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation zs = { r->grass_tb, 0 };
    SDL_GPUBufferRegion zd = { r->grass_args, 0, 32 };
    SDL_UploadToGPUBuffer(zp, &zs, &zd, false);
    SDL_EndGPUCopyPass(zp);
    SDL_GPUStorageBufferReadWriteBinding rw[2];
    SDL_zero(rw);
    rw[0].buffer = r->grass_b; rw[1].buffer = r->grass_args;
    SDL_GPUComputePass *cp = SDL_BeginGPUComputePass(cmd, NULL, 0, rw, 2);
    if (!cp) return 0;
    SDL_BindGPUComputePipeline(cp, r->grassp);
    SDL_GPUTextureSamplerBinding sb[5] = { { r->hm, r->smp_hm }, { r->vt, r->smp_vt ? r->smp_vt : r->smp_lin }, { r->vtsky, r->smp_vt ? r->smp_vt : r->smp_lin }, r__ledge(r), r__ledge2(r) };
    SDL_BindGPUComputeSamplers(cp, 0, sb, 5);
    for (int q = 0; q < nr; q++) {
        if (rad[q] <= 0.0f) continue;
        float cq = cells[q], rin = 0.8f * prev;
        int nq = 0, hc = 0, n = 0;
        for (;; cq *= 1.1f) {                                                   // (a cap on the cells of a ring: a coarser grid beyond it)
            nq = 2 * (int)(rad[q] / cq); hc = (int)(rin * 0.7071f / cq);
            if (hc > nq / 2 - 1) hc = nq / 2 - 1;
            if (hc < 0) hc = 0;
            n = nq * nq - 4 * hc * hc;
            if (n <= (r->ultra ? 4000000 : 400000 + (int)(1200000.0f * wide))) break;
        }
        if (nq < 2 || n < 1) continue;
        cells[q] = cq;
        g.rk[2] = (float)r->gr_tufts; g.rk[3] = fminf(fmaxf(r->weather.lying, 0.0f), 1.0f);
        g.k[0] = rad[q]; g.k[1] = cq; g.k[2] = 0.9f; g.k[3] = r->has_model ? 1.0f : 0.0f;
        g.ring[0] = rin; g.ring[1] = prev; g.ring[2] = R; g.ring[3] = (float)q;
        SDL_PushGPUComputeUniformData(cmd, 0, &g, sizeof g);
        SDL_DispatchGPUCompute(cp, (Uint32)(n + 63) / 64, 1, 1);
        total += n;
        prev = rad[q];
    }
    r->grass_reach = R;
    memcpy(r->ref_cells, cells, sizeof r->ref_cells); memcpy(r->ref_blades, blades, sizeof r->ref_blades); r->ref_grass = total;
    SDL_EndGPUComputePass(cp);
    return total;
}

// before the main pass: the trees and bushes in view are listed and uploaded (src/flora.c)
static void r__veg_prepare(R *r, SDL_GPUCommandBuffer *cmd, const r_view *v, const FramePlan *plan) {
    if (!r->vegp || !v) return;
    fl__prepare(r, cmd, v, plan);
}

// streamed paint: the window of tiles around the camera. A tile is `<dir>/t_<i>_<j>.png` (PW_PX^2 RGBA, 512 m, i and j counted from the world's corner); a missing file is
// clear paint. A tile that arrives repaints the levels of the virtual texture that reach it (the far ones: the window is 2 km each way, the near levels are inside it).
// false while tiles are still missing (the virtual texture waits, as it does for the height window)
static bool r__paint_stream(R *r, SDL_GPUCommandBuffer *cmd, const float cam[3]) {
    if (!r->pwin) return true;
    const float tile_m = (float)PW_PX * 2.0f, half = geo_terrain_world() * 0.5f;
    int w0[2] = { (int)floorf((cam[0] + half) / tile_m) - PW_TILES / 2, (int)floorf((cam[2] + half) / tile_m) - PW_TILES / 2 };
    r->pw_ph[0] = ((w0[0] % PW_TILES) + PW_TILES) % PW_TILES; r->pw_ph[1] = ((w0[1] % PW_TILES) + PW_TILES) % PW_TILES;
    r->pw_org[0] = (float)w0[0] * tile_m - half; r->pw_org[1] = (float)w0[1] * tile_m - half;
    int todo[PW_PER_FRAME][3], n = 0;
    for (int sz = 0; sz < PW_TILES && n < PW_PER_FRAME; sz++)
        for (int sx = 0; sx < PW_TILES && n < PW_PER_FRAME; sx++) {
            int tx = w0[0] + (((sx - w0[0]) % PW_TILES) + PW_TILES) % PW_TILES, tz = w0[1] + (((sz - w0[1]) % PW_TILES) + PW_TILES) % PW_TILES;
            int *have = r->pw_t[sz * PW_TILES + sx];
            if (have[0] == tx && have[1] == tz) continue;
            todo[n][0] = sz * PW_TILES + sx; todo[n][1] = tx; todo[n][2] = tz; n++;
        }
    if (!n) return true;
    const size_t tb = (size_t)PW_PX * PW_PX * 4;
    uint8_t *map = (uint8_t *)SDL_MapGPUTransferBuffer(r->dev, r->pw_tb, true);
    if (!map) return false;
    const int ntw = (int)(geo_terrain_world() / tile_m);
    for (int i = 0; i < n; i++) {
        uint8_t *px = NULL;
        int w = 0, h = 0;
        if (todo[i][1] >= 0 && todo[i][1] < ntw && todo[i][2] >= 0 && todo[i][2] < ntw) {
            char path[220];
            snprintf(path, sizeof path, "%s/t_%d_%d.png", r->pdir, todo[i][1], todo[i][2]);
            px = geo_load_image(path, &w, &h);
        }
        if (px && w == PW_PX && h == PW_PX) memcpy(map + (size_t)i * tb, px, tb);
        else memset(map + (size_t)i * tb, 0, tb);
        SDL_free(px);
    }
    SDL_UnmapGPUTransferBuffer(r->dev, r->pw_tb);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    for (int i = 0; i < n; i++) {
        SDL_GPUTextureTransferInfo src;
        SDL_zero(src);
        src.transfer_buffer = r->pw_tb; src.offset = (Uint32)((size_t)i * tb); src.pixels_per_row = PW_PX; src.rows_per_layer = PW_PX;
        SDL_GPUTextureRegion dst;
        SDL_zero(dst);
        dst.texture = r->pwin; dst.x = (Uint32)((todo[i][0] % PW_TILES) * PW_PX); dst.y = (Uint32)((todo[i][0] / PW_TILES) * PW_PX); dst.w = dst.h = PW_PX; dst.d = 1;
        SDL_UploadToGPUTexture(cp, &src, &dst, false);
        r->pw_t[todo[i][0]][0] = todo[i][1]; r->pw_t[todo[i][0]][1] = todo[i][2];
        float tx0 = (float)todo[i][1] * tile_m - half, tz0 = (float)todo[i][2] * tile_m - half;      // the levels that reach this tile are painted again
        for (int l = 0; l < VT_LEVELS; l++) {
            float ext = (float)VT_SIZE * r__vt_texel(l) * 0.5f;
            if (r->vt_c[l][0] + ext > tx0 && r->vt_c[l][0] - ext < tx0 + tile_m && r->vt_c[l][1] + ext > tz0 && r->vt_c[l][1] - ext < tz0 + tile_m) r->vt_ok[l] = false;
        }
    }
    SDL_EndGPUCopyPass(cp);
    return n < PW_PER_FRAME;
}

// which levels to repaint this frame: all that were never painted, else the one the camera has left furthest behind (one a frame)
static void r__vt_update(R *r, SDL_GPUCommandBuffer *cmd, const float cam[3]) {
    int painted = 0;
    if ((r->dbg & 32768) != r->vt_dbg) { r->vt_dbg = r->dbg & 32768; for (int l = 0; l < VT_LEVELS; l++) r->vt_ok[l] = false; }
    for (int l = 0; l < VT_LEVELS; l++) if (!r->vt_ok[l] && (r->vt_n == VT_SIZE || painted < 2)) { r__vt_bake(r, cmd, l, cam[0], cam[2]); painted++; }      // (a fine one: two levels a frame)
    if (painted) return;
    unsigned done = 0;
    for (int pass = 0; pass < 2; pass++) {                              // up to two levels a frame, the most overdue first (one a frame starved the coarser levels while flying fast: the fine level was always the most overdue, the others fell behind the camera and their edges showed as stripes)
        int best = -1;
        float best_k = 1.0f;
        for (int l = 0; l < VT_LEVELS - 1; l++) {
            if (l == VT_LEVELS - 2 && !r->hm_stream) continue;             // (fixed)
            if (done & (1u << l)) continue;
            float extent = (float)VT_SIZE * r__vt_texel(l);
            float dx = fabsf(cam[0] - r->vt_c[l][0]), dz = fabsf(cam[2] - r->vt_c[l][1]);
            float k = (dx > dz ? dx : dz) / (extent * (r->hm_stream && l == VT_LEVELS - 2 ? 0.03f : 0.125f));        // 1: the camera is an eighth of the level's extent off its center (streamed: the coarsest level must cover the height window, so it follows closely)
            if (k >= best_k) { best_k = k; best = l; }
        }
        if (best < 0) break;
        r__vt_bake(r, cmd, best, cam[0], cam[2]);
        done |= 1u << best;
    }
}

// the AO target: R8, at 1/div of the internal size (rebuilt when either changes; always exists so the resolve can bind it)
static bool r__ensure_ao(R *r, int w, int h) {
    if (r->aotex && r->ao_w == w && r->ao_h == h) return true;
    if (r->aotex) { SDL_WaitForGPUIdle(r->dev); SDL_ReleaseGPUTexture(r->dev, r->aotex); r->aotex = NULL; }
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = (Uint32)w;
    ti.height = (Uint32)h;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    r->aotex = SDL_CreateGPUTexture(r->dev, &ti);
    r->ao_w = w;
    r->ao_h = h;
    return r->aotex != NULL;
}

// ---- screenshots: a PNG from stb_image_write (deflate-compressed, a few hundred KB instead of ~900), plus the hidden text (below)
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "../3rd/stb/stb_image_write.h"

static uint32_t r__crc_upd(uint32_t c, const uint8_t *p, size_t n) {          // (start with 0xFFFFFFFF, finish with ~)
    static uint32_t tab[256];
    if (!tab[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t x = i; for (int k = 0; k < 8; k++) x = (x & 1) ? 0xEDB88320u ^ (x >> 1) : x >> 1; tab[i] = x; }
    for (size_t i = 0; i < n; i++) c = tab[(c ^ p[i]) & 255] ^ (c >> 8);
    return c;
}
static uint32_t r__crc(const uint8_t *p, size_t n) { return ~r__crc_upd(0xFFFFFFFFu, p, n); }
static void r__be32(uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 24); o[1] = (uint8_t)(v >> 16); o[2] = (uint8_t)(v >> 8); o[3] = (uint8_t)v; }
static void r__chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n) {
    uint8_t *t = (uint8_t *)malloc((size_t)n + 4), b[4];
    if (!t) return;
    memcpy(t, type, 4); if (n) memcpy(t + 4, d, n);
    r__be32(b, n); fwrite(b, 1, 4, f);
    fwrite(t, 1, (size_t)n + 4, f);
    r__be32(b, r__crc(t, (size_t)n + 4)); fwrite(b, 1, 4, f);
    free(t);
}
// the text rides in the pixels too (the lowest bit of R, G, B of the first WM_ROWS rows, 1 bit per channel): a PNG chunk is lost when the image is re-saved, these bits survive
// any lossless copy and are scrambled by any lossy one. Record: "G2S1", u16 text length, u32 crc32 of every RGB byte below those rows, u32 crc32 of the text, the text.
// A reader that finds the record intact (both checksums) knows the picture reached it bit for bit; tools/shotinfo.py reads it.
#define WM_ROWS 5
static void r__watermark(uint8_t *img, int ow, int oh, const char *meta) {         // img: ow x oh RGB, no row padding
    size_t rowb = (size_t)ow * 3, cap = (size_t)WM_ROWS * rowb / 8;
    if (oh <= WM_ROWS || cap <= 14) return;
    size_t ml = strlen(meta);
    if (ml > cap - 14) ml = cap - 14;
    uint32_t ci = r__crc_upd(0xFFFFFFFFu, img + (size_t)WM_ROWS * rowb, (size_t)(oh - WM_ROWS) * rowb);
    ci = ~ci;
    uint8_t *msg = (uint8_t *)malloc(14 + ml);
    if (!msg) return;
    memcpy(msg, "G2S1", 4);
    msg[4] = (uint8_t)(ml >> 8); msg[5] = (uint8_t)ml;
    r__be32(msg + 6, ci);
    r__be32(msg + 10, r__crc((const uint8_t *)meta, ml));
    memcpy(msg + 14, meta, ml);
    for (size_t k = 0; k < (14 + ml) * 8; k++) {
        uint8_t *b = img + k;                               // (bit k is in the lowest bit of byte k: R, G, B of the first pixel, then the next)
        *b = (uint8_t)((*b & 0xFE) | ((msg[k >> 3] >> (7 - (k & 7))) & 1));
    }
    free(msg);
}
static bool r__write_png(const char *path, const uint8_t *rgba, int w, int h, int sc, const char *meta) {
    int ow = w * sc, oh = h * sc;
    uint8_t *img = (uint8_t *)malloc((size_t)ow * (size_t)oh * 3);
    if (!img) return false;
    uint8_t *o = img;
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++) { const uint8_t *s = rgba + ((size_t)(y / sc) * (size_t)w + (size_t)(x / sc)) * 4; *o++ = s[0]; *o++ = s[1]; *o++ = s[2]; }
    if (meta && meta[0]) r__watermark(img, ow, oh, meta);
    stbi_write_png_compression_level = 9;
    int n = 0;
    unsigned char *png = stbi_write_png_to_mem(img, ow * 3, ow, oh, 3, &n);
    free(img);
    if (!png || n < 33) { free(png); return false; }
    FILE *f = fopen(path, "wb");
    bool ok = f != NULL;
    if (f) {
        fwrite(png, 1, 33, f);                              // the signature and IHDR
        if (meta && meta[0]) {                              // (the same text as a tEXt chunk, for the readers that keep it)
            size_t ml = strlen(meta);
            uint8_t *tx = (uint8_t *)malloc(ml + 6);
            if (tx) { memcpy(tx, "gpu2", 5); memcpy(tx + 5, meta, ml); r__chunk(f, "tEXt", tx, (uint32_t)(ml + 5)); free(tx); }
        }
        fwrite(png + 33, 1, (size_t)n - 33, f);
        fclose(f);
    }
    free(png);                                              // (stb's own allocator is malloc)
    return ok;
}

// ---- props: the LOD for this view, and the clusters that show. A prop with clusters picks the coarsest copy whose error stays under the planner's pixel tolerance, and (in the
// main pass) leaves out the clusters outside the view or facing away; the visible ones are drawn as a few runs of the index buffer.
static int r__pick_lod(const R *r, const GeoProp *p) {
    if (p->nlod < 2 || (r->dbg & 16384)) return 0;
    mat4 pm;
    memcpy(pm.m, r->place, sizeof pm.m);
    vec3 a = m4_point(pm, v3(p->bmin[0], p->bmin[1], p->bmin[2])), b = m4_point(pm, v3(p->bmax[0], p->bmax[1], p->bmax[2]));
    float d[3] = { 0, 0, 0 }, lo[3] = { a.x, a.y, a.z }, hi[3] = { b.x, b.y, b.z };
    for (int c = 0; c < 3; c++) { float x = r->lod_cam[c]; d[c] = x < lo[c] ? lo[c] - x : x > hi[c] ? x - hi[c] : 0.0f; }
    float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (dist < 0.5f) dist = 0.5f;
    float ws = p->lscale * sqrtf(r->place[0] * r->place[0] + r->place[1] * r->place[1] + r->place[2] * r->place[2]);
    for (int l = p->nlod - 1; l >= 1; l--)
        if (p->lod[l].err * ws * r->lod_px / dist <= r->lod_tol) return l;
    return 0;
}

// gph: 0 the CPU culls, 1 and 2 the GPU's two phases (r__gc_cull wrote the draws; in phase 2 only those)
// texel > 0: the LOD for a view of that size in the world everywhere (the sun's map), not by the camera
static int r__pick_lod_texel(const R *r, const GeoProp *p, float texel) {
    if (p->nlod < 2 || (r->dbg & 16384)) return 0;
    float ws = p->lscale * sqrtf(r->place[0] * r->place[0] + r->place[1] * r->place[1] + r->place[2] * r->place[2]);
    for (int l = p->nlod - 1; l >= 1; l--)
        if (p->lod[l].err * ws <= texel) return l;                       // (an error under a texel of the map does not show in it)
    return 0;
}

static void r__draw_prop(R *r, SDL_GPURenderPass *rp, const GeoProp *p, mat4 mm, const mat4 *vp, bool count, int gph, float texel) {
    int l = texel > 0.0f ? r__pick_lod_texel(r, p, texel) : r__pick_lod(r, p);
    int gbase = gph && p->nlod && vp && r->gc_base ? r->gc_base[(p - r->model.v) * GEO_LODS + l] : -1;
    if (gph == 2 && gbase < 0) return;
    const GeoMesh *m = p->nlod ? p->lod[l].mesh : p->mesh;
    SDL_GPUBufferBinding vb = { m->vb, 0 }, ib = { m->ib, 0 };
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    SDL_BindGPUIndexBuffer(rp, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    if (gbase >= 0) {
        SDL_DrawGPUIndexedPrimitivesIndirect(rp, r->gc_args, (Uint32)((gph == 1 ? gbase : r->gc_total + gbase) * 20), (Uint32)p->lod[l].ncl);
        if (count && gph == 1) r->st.prop_tris_full += (int)p->lod[0].tris;      // (the drawn ones are counted on the GPU, added after the fence)
        return;
    }
    if (!p->nlod && vp) {                                               // a small mesh is one cluster of its own: out of view, it is not drawn
        mat4 pl;
        memcpy(pl.m, r->place, sizeof pl.m);
        mat4 clip0 = m4_mul(*vp, pl);                                   // (bmin / bmax are already in the placement's space)
        GeoCluster one;
        memset(&one, 0, sizeof one);
        float rr = 0.0f;
        for (int c = 0; c < 3; c++) { one.c[c] = 0.5f * (p->bmin[c] + p->bmax[c]); float h = 0.5f * (p->bmax[c] - p->bmin[c]); rr += h * h; }
        one.r = sqrtf(rr); one.count = m->ni; one.cut = 2.0f;
        GeoRun run;
        uint32_t t0 = 0;
        if (geo_cluster_cull(&one, 1, clip0.m, NULL, &run, 1, &t0) == 0) return;
    }
    if (!p->nlod || !vp) {
        SDL_DrawGPUIndexedPrimitives(rp, m->ni, 1, 0, 0, 0);
        if (count) { r->st.prop_tris += (int)(m->ni / 3); r->st.prop_tris_full += (int)((p->nlod ? p->lod[0].tris : m->ni / 3)); }
        return;
    }
    const GeoLod *L = &p->lod[l];
    mat4 clip = m4_mul(*vp, mm), inv = m4_inverse(mm);
    vec3 cl = m4_point(inv, v3(r->lod_cam[0], r->lod_cam[1], r->lod_cam[2]));
    float camv[3] = { cl.x, cl.y, cl.z };
    GeoRun runs[512];
    uint32_t tris = 0;
    int n = geo_cluster_cull(L->cl, L->ncl, clip.m, camv, runs, 512, &tris);
    for (int k = 0; k < n; k++) SDL_DrawGPUIndexedPrimitives(rp, runs[k].count, 1, runs[k].first, 0, 0);
    if (count) { r->st.prop_tris += (int)tris; r->st.prop_tris_full += (int)p->lod[0].tris; }
}

// the depth pyramid from the main pass's depth (phase 1's props are in it)
static void r__gc_hiz(R *r, SDL_GPUCommandBuffer *cmd) {
    for (int k = 0; k < r->gc_levels; k++) {
        SDL_GPUStorageTextureReadWriteBinding ob;
        SDL_zero(ob);
        ob.texture = r->gc_hz[k];
        SDL_GPUComputePass *cp = SDL_BeginGPUComputePass(cmd, &ob, 1, NULL, 0);
        if (!cp) return;
        SDL_BindGPUComputePipeline(cp, r->gc_hizp);
        SDL_GPUTextureSamplerBinding sb = { k ? r->gc_hz[k - 1] : r->depth, r->smp_near };
        SDL_BindGPUComputeSamplers(cp, 0, &sb, 1);
        int32_t sz[4] = { k ? r->gc_hz_w[k - 1] : r->rt_w, k ? r->gc_hz_h[k - 1] : r->rt_h, r->gc_hz_w[k], r->gc_hz_h[k] };
        SDL_PushGPUComputeUniformData(cmd, 0, sz, sizeof sz);
        SDL_DispatchGPUCompute(cp, (Uint32)(sz[2] + 7) / 8, (Uint32)(sz[3] + 7) / 8, 1);
        SDL_EndGPUComputePass(cp);
    }
}

// mode 1 (before the main pass) or 2 (after the pyramid): the draws of every prop with clusters, for the view vp
static void r__gc_cull(R *r, SDL_GPUCommandBuffer *cmd, int mode, const mat4 *vp) {
    if (mode == 1) {                                                    // the counters start the frame at 0
        SDL_GPUCopyPass *zp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTransferBufferLocation zs = { r->gc_zero, 0 };
        SDL_GPUBufferRegion zd = { r->gc_cnt, 0, 16 };
        SDL_UploadToGPUBuffer(zp, &zs, &zd, false);
        SDL_EndGPUCopyPass(zp);
    }
    SDL_GPUStorageBufferReadWriteBinding rw[3];
    SDL_zero(rw);
    rw[0].buffer = r->gc_vis; rw[1].buffer = r->gc_args; rw[2].buffer = r->gc_cnt;
    SDL_GPUComputePass *cp = SDL_BeginGPUComputePass(cmd, NULL, 0, rw, 3);
    if (!cp) return;
    SDL_BindGPUComputePipeline(cp, r->gc_cull);
    SDL_GPUTextureSamplerBinding hb[10];
    for (int k = 0; k < 10; k++) { hb[k].texture = r->gc_hz[k < r->gc_levels ? k : r->gc_levels - 1]; hb[k].sampler = r->smp_near; }
    SDL_BindGPUComputeSamplers(cp, 0, hb, 10);
    SDL_BindGPUComputeStorageBuffers(cp, 0, &r->gc_cl, 1);
    mat4 pm;
    memcpy(pm.m, r->place, sizeof pm.m);
    struct { float pl[6][4]; float clip[16]; float cam[4]; uint32_t n[4]; float scr[4]; } u;
    for (int i = 0; i < vec_len(r->model.v); i++) {
        const GeoProp *p = &r->model.v[i];
        if (!p->nlod) continue;
        int l = r__pick_lod(r, p), b = r->gc_base[i * GEO_LODS + l];
        if (b < 0) continue;
        mat4 pmod, mm;
        memcpy(pmod.m, p->model, sizeof pmod.m);
        mm = m4_mul(pm, pmod);
        mat4 clip = m4_mul(*vp, mm), inv = m4_inverse(mm);
        vec3 cl = m4_point(inv, v3(r->lod_cam[0], r->lod_cam[1], r->lod_cam[2]));
        geo_clip_planes(clip.m, u.pl);
        memcpy(u.clip, clip.m, sizeof u.clip);
        u.cam[0] = cl.x; u.cam[1] = cl.y; u.cam[2] = cl.z; u.cam[3] = 0.0f;
        u.n[0] = (uint32_t)b; u.n[1] = (uint32_t)p->lod[l].ncl; u.n[2] = (uint32_t)mode; u.n[3] = (uint32_t)r->gc_total;
        u.scr[0] = (float)r->rt_w; u.scr[1] = (float)r->rt_h; u.scr[2] = (float)r->gc_levels; u.scr[3] = 0.0f;
        SDL_PushGPUComputeUniformData(cmd, 0, &u, sizeof u);
        SDL_DispatchGPUCompute(cp, (Uint32)(p->lod[l].ncl + 63) / 64, 1, 1);
    }
    SDL_EndGPUComputePass(cp);
}

// the rocks of this frame: the draws reset to 0 instances, then scatter.comp makes, culls (against the pyramid made from this frame's depth) and lists them
static void r__rk_cull(R *r, SDL_GPUCommandBuffer *cmd, const mat4 *vp, const float cam[3]) {
    SDL_GPUCopyPass *zp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation zs = { r->rk_init, 0 };
    SDL_GPUBufferRegion zd = { r->rk_args, 0, RK_ARGS_SIZE };
    SDL_UploadToGPUBuffer(zp, &zs, &zd, false);
    SDL_EndGPUCopyPass(zp);
    SDL_GPUStorageBufferReadWriteBinding rw[2];
    SDL_zero(rw);
    rw[0].buffer = r->rk_inst; rw[1].buffer = r->rk_args;
    SDL_GPUComputePass *cp = SDL_BeginGPUComputePass(cmd, NULL, 0, rw, 2);
    if (!cp) return;
    SDL_BindGPUComputePipeline(cp, r->rk_scat);
    SDL_GPUTextureSamplerBinding sb[13];
    sb[12].texture = r->way ? r->way : r->hm; sb[12].sampler = r->smp_lin;
    sb[0].texture = r->hm; sb[0].sampler = r->smp_hm;
    for (int k = 0; k < 10; k++) { sb[k + 1].texture = r->gc_hz[k < r->gc_levels ? k : r->gc_levels - 1]; sb[k + 1].sampler = r->smp_near; }
    sb[11].texture = r->vt; sb[11].sampler = r->smp_vt ? r->smp_vt : r->smp_lin;
    SDL_BindGPUComputeSamplers(cp, 0, sb, 13);
    struct { float pl[6][4]; float vp[16]; float cam[4]; float hp[4]; float g[4]; float err[8]; float scr[4]; float mlo[4]; float mhi[4]; float lv[6][4]; } u;
    SDL_zero(u);
    geo_clip_planes(vp->m, u.pl);
    memcpy(u.vp, vp->m, sizeof u.vp);
    u.cam[0] = cam[0]; u.cam[1] = cam[1]; u.cam[2] = cam[2]; u.cam[3] = r->rk_cell;
    u.hp[0] = GEO_HMIN; u.hp[1] = GEO_HRANGE; u.hp[2] = GEO_WINDOW; u.hp[3] = r->water.on ? r->water.level : -1e9f;
    u.g[0] = (float)r->rk_n; u.g[1] = r->rk_density; u.g[2] = r->lod_tol > 0.0f ? r->lod_px / r->lod_tol : 100.0f; u.g[3] = (float)r->gc_levels;
    for (int l = 0; l < r->rock.nlod && l < 6; l++) u.err[l] = r->rock.lod[l].err;
    u.err[6] = (float)r->rock.nlod; u.err[7] = r->rk_radius;
    u.scr[0] = (float)r->rt_w; u.scr[1] = (float)r->rt_h; u.scr[2] = (float)r->rk_max;
    u.mlo[0] = r->rk_mlo[0]; u.mlo[2] = r->rk_mlo[1]; u.mlo[3] = r->has_model ? 1.0f : 0.0f;
    u.mhi[0] = r->rk_mhi[0]; u.mhi[2] = r->rk_mhi[1]; u.mhi[1] = r->way ? 1.0f : 0.0f; u.mlo[1] = 0.5f * geo_terrain_world();
    for (int l = 0; l < VT_LEVELS && l < 6; l++) { u.lv[l][0] = r->vt_c[l][0]; u.lv[l][1] = r->vt_c[l][1]; u.lv[l][2] = 1.0f / ((float)VT_SIZE * r__vt_texel(l)); }
    SDL_PushGPUComputeUniformData(cmd, 0, &u, sizeof u);
    SDL_DispatchGPUCompute(cp, (Uint32)(r->rk_n * r->rk_n + 63) / 64, 1, 1);
    SDL_EndGPUComputePass(cp);
    r->rk_counted = true;
}

// the sky cube: drawn again (5 levels x 6 faces, tiny) when the sun, the look or the clouds changed, at most every 6 frames; the clouds' drift and the eye count in coarse steps
static void r__update_skycube(R *r, SDL_GPUCommandBuffer *cmd, const r_view *v, const LtFrame *lf, const float sun_rgb[3], float sky_k, const float sun_to[3]) {
    if (!r->skycube || !r->skyp || !r->noise || !v) return;
    float key[32] = { 0 };
    int n = 0;
    for (int c = 0; c < 3; c++) key[n++] = sun_to[c];
    key[n++] = lf->air0[3] + 10.0f * lf->air1[3];
    key[n++] = sky_k;
    for (int c = 0; c < 3; c++) key[n++] = sun_rgb[c];
    for (int c = 0; c < 4; c++) { key[n++] = lf->sky_horizon[c]; key[n++] = lf->sky_zenith[c]; key[n++] = lf->sky_glow[c]; }
    for (int c = 0; c < 4; c++) key[n++] = r->cl[c];
    key[n++] = floorf(r->cl2[0] / 24.0f); key[n++] = floorf(r->cl2[1] / 24.0f);
    key[n++] = floorf(v->cam_pos[0] / 96.0f); key[n++] = floorf(v->cam_pos[2] / 96.0f);
    key[n++] = floorf(v->cam_pos[1] / 24.0f);
    r->sky_age++;
    if (!memcmp(key, r->sky_key, sizeof key) || (r->sky_key[0] < 1e29f && r->sky_age < 6)) return;
    memcpy(r->sky_key, key, sizeof key);
    r->sky_age = 0;
    struct { float sun[4]; float sunc[4]; float sky_h[4]; float sky_z[4]; float sky_g[4]; float cl[4]; float cl2[4]; float eye[4]; float par[4]; float air0[4]; float air1[4]; float amb[4]; } su;
    memset(&su, 0, sizeof su);
    su.sun[0] = sun_to[0]; su.sun[1] = sun_to[1]; su.sun[2] = sun_to[2]; su.sun[3] = sky_k;
    memcpy(su.sunc, sun_rgb, 3 * sizeof(float));
    memcpy(su.sky_h, lf->sky_horizon, sizeof su.sky_h); memcpy(su.sky_z, lf->sky_zenith, sizeof su.sky_z); memcpy(su.sky_g, lf->sky_glow, sizeof su.sky_g);
    memcpy(su.air0, lf->air0, sizeof su.air0); memcpy(su.air1, lf->air1, sizeof su.air1);
    for (int c = 0; c < 3; c++) su.amb[c] = lf->ambient_rgb[c] * 1.6f;
    memcpy(su.cl, r->cl, sizeof su.cl); memcpy(su.cl2, r->cl2, sizeof su.cl2);
    su.eye[0] = (floorf(v->cam_pos[0] / 96.0f) + 0.5f) * 96.0f; su.eye[1] = (floorf(v->cam_pos[1] / 24.0f) + 0.5f) * 24.0f; su.eye[2] = (floorf(v->cam_pos[2] / 96.0f) + 0.5f) * 96.0f;
    for (int m = 0; m < SKY_MIPS; m++)
        for (int f = 0; f < 6; f++) {
            SDL_GPUColorTargetInfo cc;
            SDL_zero(cc);
            cc.texture = r->skycube;
            cc.mip_level = (Uint32)m;
            cc.layer_or_depth_plane = (Uint32)f;
            cc.load_op = SDL_GPU_LOADOP_DONT_CARE;
            cc.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *sp = SDL_BeginGPURenderPass(cmd, &cc, 1, NULL);
            if (!sp) continue;
            su.par[0] = (float)f; su.par[1] = (float)m / (float)(SKY_MIPS - 1);
            SDL_BindGPUGraphicsPipeline(sp, r->skyp);
            SDL_GPUTextureSamplerBinding nb = { r->noise, r->smp_rep };
            SDL_BindGPUFragmentSamplers(sp, 0, &nb, 1);
            SDL_PushGPUFragmentUniformData(cmd, 0, &su, sizeof su);
            SDL_DrawGPUPrimitives(sp, 3, 1, 0, 0);
            SDL_EndGPURenderPass(sp);
        }
}

// ---- the eye adaptation: the exposure is made for the open ground, and in a place much darker than that (an arcade, a hall) a camera or an eye opens up. The shown image, made small, is read back
// after the frame; its colours are taken back to the light they stand for, and the log mean of it (the middle counts more) is compared with grey ground outdoors at this hour, so a
// night stays a night. It only ever brightens, and only part of the way (a dark room still looks darker than a street). It eases in over about half a second, and jumps when the camera is moved in a cut.
#define AD_W 64
#define AD_H 48
static void r__adapt(R *r, const uint8_t *px) {
    const LtFrame *l = &r->ref_lf;
    float e0 = l->sh[1][3] > 0.0f ? l->sh[1][3] : 1.0f, lum[256];
    for (int i = 0; i < 256; i++) { float x = powf((float)i / 255.0f, 2.2f); if (x > 0.98f) x = 0.98f; lum[i] = x / (1.0f - x); }      // (film.glsl: hdr_dec)
    double sum = 0.0, wsum = 0.0;
    for (int y = 0; y < AD_H; y++) for (int x = 0; x < AD_W; x++) {
        const uint8_t *p = px + (y * AD_W + x) * 4;
        float v = 0.2126f * lum[p[0]] + 0.7152f * lum[p[1]] + 0.0722f * lum[p[2]];
        float u = ((float)x + 0.5f) / AD_W * 2.0f - 1.0f, w = ((float)y + 0.5f) / AD_H * 2.0f - 1.0f, wt = 1.0f - 0.35f * (u * u + w * w);
        sum += wt * logf(v / e0 + 1e-3f); wsum += wt;
    }
    // the dark part of the picture: the level that a quarter of it stays under
    float low = 0.0f;
    { float hist[64] = { 0 }, acc = 0.0f; int b = 0;
      for (int i = 0; i < AD_W * AD_H; i++) { const uint8_t *p = px + i * 4; float v = (0.2126f * lum[p[0]] + 0.7152f * lum[p[1]] + 0.0722f * lum[p[2]]) / e0; int k = (int)((log2f(v + 1e-6f) + 14.0f) * 4.0f); hist[k < 0 ? 0 : k > 63 ? 63 : k] += 1.0f; }
      for (; b < 63 && acc + hist[b] < 0.25f * AD_W * AD_H; b++) acc += hist[b];
      low = exp2f(((float)b + (hist[b] > 0.0f ? (0.25f * AD_W * AD_H - acc) / hist[b] : 0.5f)) / 4.0f - 14.0f); }
    float seen = (float)exp(sum / wsum) / (1.0f + 0.45f * fminf(r->weather.lying, 1.0f)), up = l->sun_dir[1] < 0.0f ? -l->sun_dir[1] : 0.0f, open_ = 0.0f;
    static const float W[3] = { 0.2126f, 0.7152f, 0.0722f };
    for (int c = 0; c < 3; c++) open_ += W[c] * (l->sun_rgb[c] * up + l->ambient_rgb[c] * 1.6f);      // the light on level ground outdoors
    float want = powf(fmaxf(0.085f * open_ / seen, 1.0f), 0.74f), top = r->grade.adapt > 1.0f ? r->grade.adapt : 1.0f;
    if (want > top) want = top;
    // the hour: toward evening the film gets a longer exposure, as a photographer would give it, though not all of what the light has lost (dusk stays dusk), and not where lamps light the place already
    float hour = powf(0.95f / (open_ > 1e-3f ? open_ : 1e-3f), 0.48f), most = 0.28f / seen;
    if (top <= 1.0f || hour < 1.0f) hour = 1.0f;
    if (hour > 7.0f) hour = 7.0f;
    if (want * hour > most) hour = most / want > 1.0f ? most / want : 1.0f;
    want *= hour;
    Uint64 now = r__ticks(r);
    float dt = r->adapt_t ? (float)(now - r->adapt_t) * 0.001f : 0.0f;
    r->adapt_t = now;
    float k = r->adapt_cut > 0 ? 1.0f : 1.0f - expf(-fminf(dt, 0.1f) / (want > r->adapt ? 0.6f : 0.25f));      // (into the light faster than into the dark)
    if (r->adapt_cut > 0) { r->adapt_cut--; if (fabsf(want / r->adapt - 1.0f) > 0.02f) r->hist_valid = false; }
    r->adapt *= powf(want / r->adapt, k);
    // what the film then still loses in the shade of an evening is opened up, as an eye does that looks there, and a photographer's hand: the darks alone (grade.frag). By day they are bright enough by themselves
    float dark = low * want * r->grade.exposure, aim = 0.045f * fminf(powf(open_ / 0.05f, 0.45f), 1.0f), lift = top > 1.0f && dark > 1e-6f ? powf(fmaxf(aim / dark, 1.0f), 0.85f) : 1.0f;
    if (lift > 5.0f) lift = 5.0f;
    r->shade_lift *= powf(lift / r->shade_lift, k);
}

// the night: how the stars stand (their pole is 45 degrees up in the north, -z; they turn with the sun's hour), where the moon is for its age in days, and which of the two lights the land
#define NIGHT_Y (-0.139f)               // (the sun 8 degrees down: by then its last light has left the air, so nothing jumps when the moon takes over)
static void r__night(R *r, float ns[6][4]) {
    const float C = 0.70710678f; const r_night *q = &r->night;
    float l = sqrtf(r->sky_sun[0] * r->sky_sun[0] + r->sky_sun[1] * r->sky_sun[1] + r->sky_sun[2] * r->sky_sun[2]), S[3] = { -r->sky_sun[0] / l, -r->sky_sun[1] / l, -r->sky_sun[2] / l };
    // e1: where the sky's equator crosses the south, e2: east, P: the pole
    const float P[3] = { 0.0f, C, -C }, e1[3] = { 0.0f, C, C }, e2[3] = { 1.0f, 0.0f, 0.0f };
    float a = atan2f(S[0], S[1] * C + S[2] * C), dec = (S[1] - S[2]) * C, age = q->day * (6.2831853f / 29.53f), am = a + age, dm = asinf(fmaxf(fminf(dec, 1.0f), -1.0f)) * cosf(age), M[3];
    for (int c = 0; c < 3; c++) M[c] = cosf(dm) * (cosf(am) * e1[c] + sinf(am) * e2[c]) + sinf(dm) * P[c];
    memset(ns, 0, 6 * sizeof ns[0]);
    float ca = cosf(a + 1.1f), sa = sinf(a + 1.1f);
    for (int c = 0; c < 3; c++) { ns[0][c] = ca * e1[c] + sa * e2[c]; ns[1][c] = -sa * e1[c] + ca * e2[c]; ns[2][c] = P[c]; ns[3][c] = M[c]; ns[4][c] = S[c]; ns[5][c] = r->look.sun_space[c]; }
    ns[0][3] = q->stars; ns[1][3] = q->milky; ns[2][3] = q->meteors * (1.0f / 60.0f) / 0.45f; ns[3][3] = q->day >= 0.0f ? 0.00454f * q->moon_size : 0.0f; ns[4][3] = (float)(r__ticks(r) % 3600000u) * 0.001f;
    float full = 0.5f - 0.5f * (M[0] * S[0] + M[1] * S[1] + M[2] * S[2]);          // the lit share of the disc
    memcpy(r->sun, r->sky_sun, sizeof r->sun); r->moon_k = 0.0f;
    if (q->on && q->day >= 0.0f && S[1] < NIGHT_Y && M[1] > 0.04f && full > 0.03f) {
        r->moon_k = r__sstep(-NIGHT_Y, 0.28f, -S[1]) * powf(full, 1.6f) * q->moon_light;
        for (int c = 0; c < 3; c++) r->sun[c] = -M[c];
    }
}

// rain and snow come from a closed sky and stand between the eye and the hills: the look and the clouds are the user's, changed for the length of a frame
static bool r__frame(R *r, const r_view *v);
// the terrain's chunks, near to far as the quadtree gives them. light: its shader (0: the depth alone, and without the chunks that the rocks near the camera cut into: there the holes are not known yet)
static void r__chunks(R *r, SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, const r_view *v, bool light, bool rocky, float reach) {
    SDL_BindGPUGraphicsPipeline(pass, light ? r->terr : r->terrz);
    SDL_GPUTextureSamplerBinding hb[3] = { { r->hm, r->smp_hm }, { r->hm_far ? r->hm_far : r->hm, r->smp_lin }, { r->prb, r->smp_lin } };
    SDL_BindGPUVertexSamplers(pass, 0, hb, 3);
    SDL_GPUBufferBinding vb = { r->chunk->vb, 0 }, ib = { r->chunk->ib, 0 };
    SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
    SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    bool holed = false;
    for (int i = 0, n = vec_len(r->chunks); i < n; i++) {
        const GeoChunk *c = &r->chunks[i];
        float cu[12] = { c->x, c->z, c->size, c->morph, GEO_HMIN, GEO_HRANGE, GEO_WINDOW, (float)GEO_CHUNK_CELLS, r->hm_stream ? geo_terrain_world() : 0.0f, 0.0f, 0.0f, 0.0f };
        float ex = fmaxf(fmaxf(cu[0] - v->cam_pos[0], v->cam_pos[0] - cu[0] - cu[2]), 0.0f), ez = fmaxf(fmaxf(cu[1] - v->cam_pos[2], v->cam_pos[2] - cu[1] - cu[2]), 0.0f);
        const bool hole = rocky && ex * ex + ez * ez < reach * reach;          // (a shader that can throw pixels away is slower: only the chunks in reach get it)
        if (hole && !light) continue;
        SDL_PushGPUVertexUniformData(cmd, 1, cu, sizeof cu);
        if (hole != holed) { SDL_BindGPUGraphicsPipeline(pass, hole ? r->gd->hole : r->terr); holed = hole; }
        SDL_DrawGPUIndexedPrimitives(pass, r->chunk->ni, 1, 0, 0, 0);
    }
}
bool r_frame(R *r, const r_view *v) {
    r__at = "r_frame: before the window's image";
    const float w = fmaxf(r->weather.rain, r->weather.snow), k = r__sstep(0.0f, 0.6f, w);
    if (w <= 0.0f) return r__frame(r, v);
    const r_look look = r->look; const r_clouds cl = r->clouds;
    r->clouds.coverage = cl.coverage + (0.97f - cl.coverage) * k; r->clouds.shadow = cl.shadow + (0.92f - cl.shadow) * k;
    r->look.fog_distance = look.fog_distance / (1.0f + 7.0f * w); r->look.haze = look.haze + 0.12f * w; r->look.mist = look.mist * (1.0f - k); r->look.haze_tint = look.haze_tint * (1.0f - 0.85f * k);
    bool ok = r__frame(r, v);
    r->look = look; r->clouds = cl;
    return ok;
}
static bool r__frame(R *r, const r_view *v) {
    float night[6][4];
    r__night(r, night);
    r->clock += r->clock_step;
    r->ts_n = 0;
    uint64_t t0 = SDL_GetPerformanceCounter();
    float dt = r__ms(r->t_last, t0);
    r->t_last = t0;
    if (dt > 0.0f) r->fps_ema += 0.05f * (1000.0f / dt - r->fps_ema);

    const FramePlan *plan = &r->plan;
    r->st.prop_tris = r->st.prop_tris_full = 0;
    if (v) {
        for (int c = 0; c < 3; c++) r->lod_cam[c] = v->cam_pos[c];
        float f = sqrtf(v->view_proj[1] * v->view_proj[1] + v->view_proj[5] * v->view_proj[5] + v->view_proj[9] * v->view_proj[9]);       // (the focal length: the rows of the view-projection)
        r->lod_px = 0.5f * (float)plan->internal_h * f;
        r->lod_tol = 0.75f * plan->lod_error;
    }
    if (!r__ensure_target(r, plan->internal_w, plan->internal_h, plan->upscale && plan->taa && r->taa && r->supp && plan->internal_h * 2 <= 720)) return false;
    int ad = plan->ao ? plan->ao_div : 4;
    if (!r__ensure_ao(r, (plan->internal_w + ad - 1) / ad, (plan->internal_h + ad - 1) / ad)) return false;

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->dev);
    if (!cmd) return false;
    SDL_GPUTexture *sw = NULL;
    Uint32 sw_w = 0, sw_h = 0;
    if (r->win) {
        r__at = "r_frame: waiting for the window's image (the GPU still works on the frames before, or the driver)";
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, r->win, &sw, &sw_w, &sw_h)) { SDL_CancelGPUCommandBuffer(cmd); return false; }
        if (!sw) { SDL_SubmitGPUCommandBuffer(cmd); return true; }          // minimized: nothing to show
    }

    r__at = "r_frame: preparing the frame";
    uint64_t t_work = SDL_GetPerformanceCounter();                      // (the acquire above blocks on vsync: not CPU work)

    // 1. the internal-resolution pass (milestone 2: the lit terrain; the clear color is the fog's, so the horizon is seamless)
    bool vt_ready = r->bake && r->vt && r->hm && v;
    if (vt_ready) { bool hm_ok = r__hm_stream(r, cmd, v->cam_pos); bool pw_ok = r__paint_stream(r, cmd, v->cam_pos); if (hm_ok && pw_ok) r__vt_update(r, cmd, v->cam_pos); }
    if (!r->sun_ok || memcmp(r->sun, r->sun_key, sizeof r->sun)) {           // the sun moved: the material's shadows, the model's ground shadow and the probes are made again, the history is not the same light
        memcpy(r->sun_key, r->sun, sizeof r->sun);
        r->sun_ok = true;
        for (int l = 0; l < VT_LEVELS; l++) r->vt_ok[l] = false;
        r->gs_ok = false;
        r->sm_ok = false;
        r->pr_ok = false;
        r->pl_ok = false;
        r->hist_valid = false;
    }
    float sl = sqrtf(r->sun[0] * r->sun[0] + r->sun[1] * r->sun[1] + r->sun[2] * r->sun[2]);
    float sh_ = night[4][1];                        // how high the sun is: 1 overhead, 0 at the horizon, below 0 under it
    const r_look *lk_ = &r->look;
    float k_day = r__sstep(lk_->day[0], lk_->day[1], sh_), k_warm = r__sstep(lk_->warm[0], lk_->warm[1], sh_);
    float sun_rgb[3];
    for (int c = 0; c < 3; c++) sun_rgb[c] = (r->look.sun_low[c] + (r->look.sun_high[c] - r->look.sun_low[c]) * k_warm) * k_day;
    float k_amb = lk_->amb_min + (1.0f - lk_->amb_min) * r__sstep(lk_->amb[0], lk_->amb[1], sh_);
    float amb[3] = { r->look.ambient[0] * k_amb, r->look.ambient[1] * k_amb, r->look.ambient[2] * k_amb * (0.8f + 0.2f * k_amb) };
    float sky_k = lk_->sky_min + (1.0f - lk_->sky_min) * r__sstep(lk_->sky[0], lk_->sky[1], sh_);              // the sky and the fog it is made of
    {                                                                   // the clouds: they drift with the wind; the uniforms are the same for the sky and the ground's shadows
        const r_clouds *cd = &r->clouds;
        Uint64 now = r__ticks(r);
        float dt = r->cl_t ? (float)(now - r->cl_t) * 0.001f : 0.0f;
        if (dt > 0.1f) dt = 0.1f;
        r->cl_t = now;
        float wd = r->veg.wind_deg * 0.0174532925f, sp = cd->speed * (0.4f + r->veg.wind_strength);
        r->fog_drift += (0.4f + 0.8f * r->veg.wind_strength) * dt;
        r->cl_drift[0] += cosf(wd) * sp * dt; r->cl_drift[1] += sinf(wd) * sp * dt;
        memset(r->cl, 0, sizeof r->cl); memset(r->cl2, 0, sizeof r->cl2);
        float sx = -r->sun[0], sy = -r->sun[1], sz = -r->sun[2], sn = sqrtf(sx * sx + sy * sy + sz * sz);
        if (cd->on && cd->scale > 0.0f) {
            r->cl[0] = cd->coverage; r->cl[1] = cd->scale; r->cl[2] = cd->height;
            r->cl2[0] = -r->cl_drift[0]; r->cl2[1] = -r->cl_drift[1];
            if (sn > 1e-6f && sy / sn > 0.05f) { r->cl[3] = cd->shadow; r->cl2[2] = sx / sy; r->cl2[3] = sz / sy; }
        }
    }
    LtFrame lf;
    lt_frame_fill(&lf, r->sun, sun_rgb, amb, &r->lights, plan, (float)(r__ticks(r) % 3600000u) * 0.001f);
    memcpy(lf.vol, geo_volcano(), 12); lf.vol[3] = wo.moor;
    if (v) { bool used[WO_MOUTHS] = { false }; for (int k = 0; k < 4 && k < wo_nmouth; k++) { int b = -1; float bd = 1e18f; for (int i = 0; i < wo_nmouth; i++) { const float dx = wo_mouth[i][0] - v->cam_pos[0], dz = wo_mouth[i][2] - v->cam_pos[2], d = dx * dx + dz * dz; if (!used[i] && d < bd) { bd = d; b = i; } } if (b >= 0) { used[b] = true; memcpy(lf.mouth[k], wo_mouth[b], 16); } } }      // (the nearest mouths of caves, for the ground past the near rock)
    if (fr_n < 0 && r->flora) fr_collect(r);
    if (v) fr_lights(r, &lf, v->cam_pos, -r->sky_sun[1]);
    lf.ambient_rgb[3] = sky_k;
    for (int c = 0; c < 3; c++) { lf.sky_horizon[c] = r->look.horizon[c]; lf.sky_zenith[c] = r->look.zenith[c]; }
    lf.sky_horizon[3] = r->look.snow_line;                              // (the terrain's snow rule reads it: sky_h.w)
    lf.sky_zenith[3] = r->look.zenith_power; lf.sky_glow[0] = r->look.glow; lf.sky_glow[1] = r->look.glow_power; lf.sky_glow[2] = r->look.haze_tint; lf.sky_glow[3] = r->look.sun_disc;
    if (r->look.air > 0.5f) { float ss[3]; static const float MOON[3] = { 0.0210f, 0.0245f, 0.0285f };        // (far more than the real 1 / 400000: this is how a night is shown in a film. Bluer too, as the eye sees it)
        for (int c = 0; c < 3; c++) ss[c] = r->look.sun_space[c] * (night[4][1] < NIGHT_Y && r->sun[1] != r->sky_sun[1] ? MOON[c] * r->moon_k : r__sstep(-0.28f, NIGHT_Y, night[4][1]));      // (with no moon up the last of the dusk goes as well: the formula alone never lets it)
        lt_air_frame(&lf, ss, r->look.haze, r->clouds.on ? r->clouds.coverage : 0.0f); if (r->sun[1] != r->sky_sun[1]) lt_air_dusk(&lf, night[4], r->look.sun_space, r__sstep(-0.28f, NIGHT_Y, night[4][1])); memcpy(sun_rgb, lf.sun_rgb, sizeof sun_rgb); }
    lt_sky_sh(&lf);
    if (r->adapt < 1.0f || r->grade.adapt <= 1.0f) r->adapt = r->shade_lift = 1.0f;
    if (v) {                                                            // (a step longer than a run in one frame is a cut)
        float cx = v->cam_pos[0] - r->adapt_cam[0], cy = v->cam_pos[1] - r->adapt_cam[1], cz = v->cam_pos[2] - r->adapt_cam[2];
        if (cx * cx + cy * cy + cz * cz > 9.0f) r->adapt_cut = 6;
        memcpy(r->adapt_cam, v->cam_pos, sizeof r->adapt_cam);
    }
    lf.sh[1][3] = r->adapt;
    { int d_ = (int)floorf(r->veg.wind_deg + 0.5f) % 360; if (d_ < 0) d_ += 360; lf.counts[1] = d_ * 1000 + (int)(fminf(fmaxf(r->veg.wind_strength, 0.0f), 9.9f) * 100.0f + 0.5f); }      // (weather.glsl: WIND)
    lf.sh[6][3] = fminf(fmaxf(r->weather.wet, 0.0f), 0.99f) + floorf((r->water.on ? r->water.level : -900.0f) + 1000.5f); lf.sh[7][3] = fminf(fmaxf(r->weather.lying, 0.0f), 1.0f) * 0.99f + (r->weather.ice > 0.6f ? 1.0f : 0.0f) + 2.0f * floorf(fminf(fmaxf(r->weather.frost, 0.0f), 1.0f) * 15.0f + 0.5f); lf.sh[8][3] = r->weather.bloom > 0.0f ? -r->weather.bloom : fminf(fmaxf(r->weather.autumn, 0.0f), 1.0f) * 0.99f + floorf(fminf(fmaxf(r->weather.bare, 0.0f), 1.0f) * 15.0f + 0.5f); lf.sun_dir[3] = r->weather.rain; lf.sun_rgb[3] = (float)(r__ticks(r) % 3600000u) * 0.001f;
    if (v) { r->ref_lf = lf; r->ref_view = *v; r->ref_ok = true; }
    lf.counts[2] = (r->dbg & 64) ? 1 : (r->dbg & 128) ? 2 : (r->dbg & 256) ? 3 : (r->dbg & 512) ? 4 : (r->dbg & 1024) ? 5 : (r->dbg & 2048) ? 6 : (r->dbg & 4096) ? 7 : (r->dbg & 8192) ? 8 : (r->dbg & 65536) ? 9 : (r->dbg & 131072) ? 10 : (r->dbg & 262144) ? 11 : (r->dbg & 16777216) ? 12 : (r->dbg & 33554432) ? 13 : 0;           // terrain debug views: 1 albedo, 2 lighting, 3 the virtual texture alone, 4 the detail modulation alone, 5 and 6 a raw ground texel at mip 0 and its average
    // the props' sun shadow: an orthographic view from the sun that just fits the model's bounding sphere
    mat4 light_vp = m4_identity();
    bool do_props = r->prop && r->shadow && r->sm && r->pls && r->has_model && v;
    float pfaces[6 * PL_SLOTS][16] = { { 0 } };
    float pslot[LT_MAX_LIGHTS] = { 0 };                                  // per light: its shadow slot + 1 (0: none)
    float pinfo[4] = { 0.3f, 70.0f, 0.0f, 0.0f };
    if (do_props) {
        mat4 pm;
        memcpy(pm.m, r->place, sizeof pm.m);
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (int i = 0; i < vec_len(r->model.v); i++)
            for (int k = 0; k < 8; k++) {
                const GeoProp *p = &r->model.v[i];
                vec3 w = m4_point(pm, v3((k & 1) ? p->bmax[0] : p->bmin[0], (k & 2) ? p->bmax[1] : p->bmin[1], (k & 4) ? p->bmax[2] : p->bmin[2]));
                float a[3] = { w.x, w.y, w.z };
                for (int c = 0; c < 3; c++) { if (a[c] < lo[c]) lo[c] = a[c]; if (a[c] > hi[c]) hi[c] = a[c]; }
            }
        vec3 ctr = v3((lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f);
        float rad = 0.5f * sqrtf((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
        vec3 ld = v3_norm(v3(r->sun[0], r->sun[1], r->sun[2]));
        mat4 lv = m4_look_at(v3_sub(ctr, v3_scale(ld, rad * 2.0f)), ctr, v3(0, 1, 0));
        light_vp = m4_mul(m4_ortho(rad * 2.0f, rad * 2.0f, 0.1f, rad * 4.0f), lv);
        bool shadow_idle = r->props_hidden_frames > 30 && r->gs_ok;         // (no prop has been in view for a while: the map keeps what it has until one is)
        if (r->sm_ok && r->sm_dbg == r->dbg) shadow_idle = true;            // (the model and the sun stand still: the map from before is still right)
        float sm_texel = 2.0f * rad / (float)SM_SIZE;                       // the map's texel in the world: its LOD goes by that, not by the camera, so the map does not change as the camera moves
        SDL_GPUDepthStencilTargetInfo sd;
        SDL_zero(sd);
        sd.texture = r->sm;
        sd.load_op = SDL_GPU_LOADOP_CLEAR;
        sd.store_op = SDL_GPU_STOREOP_STORE;
        sd.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        sd.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        sd.clear_depth = 1.0f;
        sd.cycle = true;
        SDL_GPURenderPass *sp = shadow_idle ? NULL : r__begin(r, cmd, 1, NULL, 0, &sd);
        if (sp) {
        SDL_BindGPUGraphicsPipeline(sp, r->shadow);
        SDL_PushGPUVertexUniformData(cmd, 0, light_vp.m, sizeof light_vp.m);
        SDL_GPUTextureSamplerBinding shs = { r->tex_a, r->smp_rep };           // (the cut-outs: the alpha of the base colour image)
        SDL_BindGPUFragmentSamplers(sp, 0, &shs, 1);
        for (int i = 0; i < vec_len(r->model.v); i++) {
            const GeoProp *p = &r->model.v[i];
            mat4 pmod, mm;
            memcpy(pmod.m, p->model, sizeof pmod.m);
            mm = m4_mul(pm, pmod);
            float shp[4] = { 0, 0, (float)p->layer, 0 };
            SDL_PushGPUFragmentUniformData(cmd, 0, shp, sizeof shp);
            SDL_PushGPUVertexUniformData(cmd, 1, mm.m, sizeof mm.m);
            r__draw_prop(r, sp, p, mm, NULL, false, 0, sm_texel);
        }
        SDL_EndGPURenderPass(sp);
        r->sm_ok = true;
        r->sm_dbg = r->dbg;
        if (!r->gs_ok) {                                               // the sun map exists now: the material is repainted with the model's shadow on the ground from the next frame on
            memcpy(r->gs_lvp, light_vp.m, sizeof r->gs_lvp);
            r->gs_ok = true;
            for (int l = 0; l < VT_LEVELS; l++) r->vt_ok[l] = false;
        }
        }

        // the point lights' shadow pages: PL_SLOTS cube maps (6 faces each). The lights that matter most (brightness over squared distance to the camera) hold them; a
        // light keeps its slot until another is twice as important, and a slot is drawn only when a light takes it or the light has moved
        {
            int nl = vec_len(r->lights.v) < LT_MAX_LIGHTS ? vec_len(r->lights.v) : LT_MAX_LIGHTS;
            if (!r->pl_ok) for (int sl = 0; sl < PL_SLOTS; sl++) r->pl_light[sl] = -1;
            float score[LT_MAX_LIGHTS];
            for (int i = 0; i < nl; i++) {
                const LtLight *L = &r->lights.v[i];
                float dx = L->pos[0] - v->cam_pos[0], dy = L->pos[1] - v->cam_pos[1], dz = L->pos[2] - v->cam_pos[2];
                score[i] = L->intensity / (1.0f + dx * dx + dy * dy + dz * dz);
            }
            for (int sl = 0; sl < PL_SLOTS; sl++)                       // (a slot whose light is gone, e.g. after a model change)
                if (r->pl_light[sl] >= nl) r->pl_light[sl] = -1;
            for (;;) {                                                  // the best light without a slot takes a free one, or the worst slot if it is twice as important
                int best = -1;
                for (int i = 0; i < nl; i++) {
                    bool held = false;
                    for (int sl = 0; sl < PL_SLOTS; sl++) held = held || r->pl_light[sl] == i;
                    if (!held && (best < 0 || score[i] > score[best])) best = i;
                }
                if (best < 0) break;
                int take = -1;
                for (int sl = 0; sl < PL_SLOTS; sl++) {
                    if (r->pl_light[sl] < 0) { take = sl; break; }
                    if (take < 0 || score[r->pl_light[sl]] < score[r->pl_light[take]]) take = sl;
                }
                if (r->pl_light[take] >= 0 && score[best] < 2.0f * score[r->pl_light[take]]) break;
                r->pl_light[take] = best;
                r->pl_key[take][0] = r->pl_key[take][1] = r->pl_key[take][2] = r->pl_key[take][3] = 1e30f;      // (it has to be drawn)
            }
            static const float dir[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
            mat4 proj = m4_perspective(92.0f, 1.0f, pinfo[0], pinfo[1]);
            bool any = false;
            for (int sl = 0; sl < PL_SLOTS; sl++) {
                if (r->pl_light[sl] < 0) continue;
                any = true;
                pslot[r->pl_light[sl]] = (float)(sl + 1);
                const float *lp = r->lights.v[r->pl_light[sl]].pos;
                const LtLight *SL = &r->lights.v[r->pl_light[sl]];
                const bool single = SL->cone_deg > 0.0f || (SL->size[0] > 0.0f && SL->size[1] > 0.0f);   // a spot or an area light looks one way: one face along its direction (a wide frustum), not six
                float sd[3] = { SL->dir[0], SL->dir[1], SL->dir[2] };
                float sl_len = sqrtf(sd[0] * sd[0] + sd[1] * sd[1] + sd[2] * sd[2]);
                if (sl_len < 1e-6f) { sd[0] = 0.0f; sd[1] = -1.0f; sd[2] = 0.0f; sl_len = 1.0f; }
                for (int c = 0; c < 3; c++) sd[c] /= sl_len;
                bool redraw = lp[0] != r->pl_key[sl][0] || lp[1] != r->pl_key[sl][1] || lp[2] != r->pl_key[sl][2] || (single && (sd[0] != r->pl_key[sl][3] || sd[1] != r->pl_key[sl][4] || sd[2] != r->pl_key[sl][5]));
                for (int f = 0; f < (single ? 1 : 6); f++) {
                    vec3 eye = v3(lp[0], lp[1], lp[2]);
                    mat4 fv;
                    if (single) {
                        float fov = SL->cone_deg > 0.0f ? 2.0f * SL->cone_deg + 12.0f : 150.0f;      // (the cone and a margin for the filter; a panel's half space as far as it reaches)
                        fov = fov > 150.0f ? 150.0f : fov;
                        vec3 up = fabsf(sd[1]) > 0.95f ? v3(0, 0, 1) : v3(0, 1, 0);
                        fv = m4_mul(m4_perspective(fov, 1.0f, pinfo[0], pinfo[1]), m4_look_at(eye, v3_add(eye, v3(sd[0], sd[1], sd[2])), up));
                    } else fv = m4_mul(proj, m4_look_at(eye, v3_add(eye, v3(dir[f][0], dir[f][1], dir[f][2])), f == 2 || f == 3 ? v3(0, 0, 1) : v3(0, 1, 0)));
                    memcpy(pfaces[sl * 6 + f], fv.m, sizeof pfaces[0]);
                    if (!redraw) continue;
                    SDL_GPUDepthStencilTargetInfo pd;
                    SDL_zero(pd);
                    pd.texture = r->pls;
                    pd.layer = (Uint8)(sl * 6 + f);
                    pd.load_op = SDL_GPU_LOADOP_CLEAR;
                    pd.store_op = SDL_GPU_STOREOP_STORE;
                    pd.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
                    pd.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
                    pd.clear_depth = 1.0f;
                    SDL_GPURenderPass *pp2 = r__begin(r, cmd, 2, NULL, 0, &pd);
                    SDL_BindGPUGraphicsPipeline(pp2, r->shadow);
                    SDL_PushGPUVertexUniformData(cmd, 0, fv.m, sizeof fv.m);
                    SDL_GPUTextureSamplerBinding shs2 = { r->tex_a, r->smp_rep };
                    SDL_BindGPUFragmentSamplers(pp2, 0, &shs2, 1);
                    for (int i = 0; i < vec_len(r->model.v); i++) {
                        const GeoProp *p = &r->model.v[i];
                        if (p->emissive[0] + p->emissive[1] + p->emissive[2] > 0.0f) continue;      // (the lamp itself does not shadow its own light)
                        mat4 pmod, mm;
                        memcpy(pmod.m, p->model, sizeof pmod.m);
                        mm = m4_mul(pm, pmod);
                        float shp[4] = { 0, 0, (float)p->layer, 0 };
                        SDL_PushGPUFragmentUniformData(cmd, 0, shp, sizeof shp);
                        SDL_PushGPUVertexUniformData(cmd, 1, mm.m, sizeof mm.m);
                        r__draw_prop(r, pp2, p, mm, NULL, false, 0, 0.0f);
                    }
                    SDL_EndGPURenderPass(pp2);
                }
                if (redraw) { memcpy(r->pl_key[sl], lp, 3 * sizeof(float)); memcpy(r->pl_key[sl] + 3, sd, sizeof sd); }
            }
            r->pl_ok = true;
            for (int i = 0; i < nl; i++) lf.light_rgb[i][3] = pslot[i];
            pinfo[2] = (any && !(r->dbg & 4)) ? 1.0f : 0.0f;
        }

        // the probe volume: a few probes captured per frame while a sweep is due (4 sweeps after the light moves: each adds a bounce)
        if (r->pcap && r->pint && r->prb && r->patlas && r->pdepth && r->patlasd && r->prbv && r->prbo) {
            // the lights that reach the volume (the model's own and the runtime ones: a lamp dropped in the room) decide whether the probes are made again; a light that moves keeps them
            // refreshing (a sweep or two behind it, as the planner's probes-per-frame allows), one outside the volume costs nothing
            uint32_t hsh = 2166136261u;
            {
                float vc[3], vr = 0.0f;
                for (int a = 0; a < 3; a++) { vc[a] = r->pv_org[a] + 0.5f * r->pv_sp[a] * (float)(a == 0 ? PG_X - 1 : a == 1 ? PG_Y - 1 : PG_Z - 1); vr += (0.5f * r->pv_sp[a] * (float)(a == 0 ? PG_X : a == 1 ? PG_Y : PG_Z)) * (0.5f * r->pv_sp[a] * (float)(a == 0 ? PG_X : a == 1 ? PG_Y : PG_Z)); }
                vr = sqrtf(vr);
                int nl2 = vec_len(r->lights.v) < LT_MAX_LIGHTS ? vec_len(r->lights.v) : LT_MAX_LIGHTS;
                for (int i = 0; i < nl2; i++) {
                    const LtLight *L = &r->lights.v[i];
                    float dx = L->pos[0] - vc[0], dy = L->pos[1] - vc[1], dz = L->pos[2] - vc[2];
                    if (i > 0 && (L->intensity <= 0.0f || sqrtf(dx * dx + dy * dy + dz * dz) > L->radius + vr)) continue;
                    const unsigned char *b = (const unsigned char *)L;
                    for (size_t q = 0; q < sizeof *L; q++) hsh = (hsh ^ b[q]) * 16777619u;
                    hsh = (hsh ^ (uint32_t)i) * 16777619u;
                }
            }
            if (!r->pr_ok || hsh != r->pr_hash) {
                if (!r->pr_ok) { r->pr_sweeps = 4; r->pr_cursor = 0; }
                else if (r->pr_sweeps < 3) r->pr_sweeps = 3;               // (a sweep in progress goes on from where it is)
                r->pr_hash = hsh;
                r->pr_ok = true;
            }
            if (r->pr_sweeps > 0) {
                int nb = plan->probes_per_frame < 1 ? 1 : plan->probes_per_frame > PG_BATCH ? PG_BATCH : plan->probes_per_frame;
                if (r->pr_cursor + nb > PG_N) nb = PG_N - r->pr_cursor;
                static const float fdir[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
                mat4 pproj = m4_perspective(90.0f, 1.0f, 0.1f, 300.0f);
                float pvu[12] = { r->pv_org[0], r->pv_org[1], r->pv_org[2], r->pr_cleared ? 1.0f : 0.0f, r->pv_sp[0], r->pv_sp[1], r->pv_sp[2], 0.0f, (float)PG_X, (float)PG_Y, (float)PG_Z, 0.0f };
                struct { float face[6 * PL_SLOTS][16]; float info[4]; } plu2;
                memcpy(plu2.face, pfaces, sizeof plu2.face);
                memcpy(plu2.info, pinfo, sizeof plu2.info);
                SDL_GPUColorTargetInfo cc;
                SDL_zero(cc);
                cc.texture = r->patlas;
                cc.load_op = SDL_GPU_LOADOP_CLEAR;
                cc.store_op = SDL_GPU_STOREOP_STORE;
                float skc[3], d45[3] = { -0.7071f * lf.sun_dir[2], 0.7071f, 0.7071f * lf.sun_dir[0] };        // what a probe sees past the model: the sky halfway up, to the side of the sun (the same environment as lt_sky_sh's)
                lt_env(&lf, d45, skc);
                cc.clear_color = (SDL_FColor){ skc[0], skc[1], skc[2], 1.0f };
                SDL_GPUDepthStencilTargetInfo cd;
                SDL_zero(cd);
                cd.texture = r->pdepth;
                cd.load_op = SDL_GPU_LOADOP_CLEAR;
                cd.store_op = SDL_GPU_STOREOP_DONT_CARE;
                cd.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
                cd.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
                cd.clear_depth = 1.0f;
                cd.cycle = true;
                SDL_GPUColorTargetInfo cc2[2] = { cc, cc };
                cc2[1].texture = r->patlasd;
                cc2[1].clear_color = (SDL_FColor){ 300.0f, 300.0f, 300.0f, 300.0f };      // (past the model: far)
                SDL_GPURenderPass *cp = r__begin(r, cmd, 3, cc2, 2, &cd);
                SDL_BindGPUGraphicsPipeline(cp, r->pcap);
                SDL_GPUTextureSamplerBinding cs[5] = { { r->sm, r->smp_sm }, { r->pls, r->smp_sm }, { r->prb, r->smp_lin }, { r->prbv, r->smp_near }, { r->prbo, r->smp_near } };
                SDL_BindGPUFragmentSamplers(cp, 0, cs, 5);
                SDL_PushGPUFragmentUniformData(cmd, 0, &lf, sizeof lf);
                SDL_PushGPUFragmentUniformData(cmd, 2, &plu2, sizeof plu2);
                SDL_PushGPUFragmentUniformData(cmd, 3, pvu, sizeof pvu);
                for (int k = 0; k < nb; k++) {
                    int idx = r->pr_cursor + k, px = idx % PG_X, py = (idx / PG_X) % PG_Y, pz = idx / (PG_X * PG_Y);
                    vec3 eye = v3(r->pv_org[0] + ((float)px + 0.5f) * r->pv_sp[0] + r->pr_off[idx][0], r->pv_org[1] + ((float)py + 0.5f) * r->pv_sp[1] + r->pr_off[idx][1], r->pv_org[2] + ((float)pz + 0.5f) * r->pv_sp[2] + r->pr_off[idx][2]);      // (moved out of the geometry: r__probe_relocate)
                    for (int f = 0; f < 6; f++) {
                        mat4 fv = m4_mul(pproj, m4_look_at(eye, v3_add(eye, v3(fdir[f][0], fdir[f][1], fdir[f][2])), f == 2 || f == 3 ? v3(0, 0, 1) : v3(0, 1, 0)));
                        SDL_GPUViewport vpt = { (float)(8 * f), (float)(8 * k), 8.0f, 8.0f, 0.0f, 1.0f };
                        SDL_Rect sc = { 8 * f, 8 * k, 8, 8 };
                        SDL_SetGPUViewport(cp, &vpt);
                        SDL_SetGPUScissor(cp, &sc);
                        struct { float view_proj[16]; float cam[4]; float light_vp[16]; float atm[4]; float cl[4]; float cl2[4]; } cu;
                        memcpy(cu.view_proj, fv.m, sizeof cu.view_proj);
                        cu.cam[0] = eye.x; cu.cam[1] = eye.y; cu.cam[2] = eye.z; cu.cam[3] = 0.0f;
                        memcpy(cu.light_vp, light_vp.m, sizeof cu.light_vp);
                        cu.atm[0] = cu.atm[1] = cu.atm[2] = cu.atm[3] = 0.0f; memset(cu.cl, 0, sizeof cu.cl); memset(cu.cl2, 0, sizeof cu.cl2);
                        SDL_PushGPUVertexUniformData(cmd, 0, &cu, sizeof cu);
                        for (int i = 0; i < vec_len(r->model.v); i++) {
                            const GeoProp *p = &r->model.v[i];
                            mat4 pmod, mm;
                            memcpy(pmod.m, p->model, sizeof pmod.m);
                            mm = m4_mul(pm, pmod);
                            float mt[12] = { p->color[0], p->color[1], p->color[2], p->color[3], p->rough, p->metal, 0, 0, p->emissive[0], p->emissive[1], p->emissive[2], 0 };
                            if (p->layer >= 0) {                         // (the capture reads no textures: the layer's mean stands in, or every textured wall bounces like white paint, and one with a metallic map like bare metal)
                                float full = 1.0f - p->metal;             // (with a factor below 1 the map's metal counts only in part)
                                const float *tm = r->model.tex_mean[p->layer], *tc = r->model.tex_color[p->layer];
                                for (int c = 0; c < 3; c++) mt[c] *= tc[c] * full + tm[c] * p->metal;
                                mt[5] = 0.0f;
                            }
                            SDL_PushGPUVertexUniformData(cmd, 1, mm.m, sizeof mm.m);
                            SDL_PushGPUFragmentUniformData(cmd, 1, mt, sizeof mt);
                            r__draw_prop(r, cp, p, mm, NULL, false, 0, 0.0f);
                        }
                    }
                }
                SDL_EndGPURenderPass(cp);

                // each captured probe's 6 radiance faces -> its 6 ambient-cube texels
                SDL_GPUColorTargetInfo ic;
                SDL_zero(ic);
                ic.texture = r->prb;
                ic.load_op = r->pr_cleared ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
                ic.store_op = SDL_GPU_STOREOP_STORE;
                SDL_GPUColorTargetInfo ic2[2] = { ic, ic };
                ic2[1].texture = r->prbv;
                SDL_GPURenderPass *ip = r__begin(r, cmd, 4, ic2, 2, NULL);
                SDL_BindGPUGraphicsPipeline(ip, r->pint);
                SDL_GPUTextureSamplerBinding as[2] = { { r->patlas, r->smp_near }, { r->patlasd, r->smp_near } };
                SDL_BindGPUFragmentSamplers(ip, 0, as, 2);
                for (int k = 0; k < nb; k++) {
                    int idx = r->pr_cursor + k, px = idx % PG_X, py = (idx / PG_X) % PG_Y, pz = idx / (PG_X * PG_Y);
                    int row = pz * PG_Y + py;
                    for (int a = 0; a < 6; a++) {                       // the layout the lookup reads: one slab per axis (x = axis * PG_X + probe's x), so the sampler can filter across probes
                        SDL_GPUViewport vpt = { (float)(a * PG_X + px), (float)row, 1.0f, 1.0f, 0.0f, 1.0f };
                        SDL_Rect sc = { a * PG_X + px, row, 1, 1 };
                        SDL_SetGPUViewport(ip, &vpt);
                        SDL_SetGPUScissor(ip, &sc);
                        float iu[4] = { (float)k, (float)a, SDL_max(r->pv_sp[0], SDL_max(r->pv_sp[1], r->pv_sp[2])), 0 };
                        SDL_PushGPUFragmentUniformData(cmd, 0, iu, sizeof iu);
                        SDL_DrawGPUPrimitives(ip, 3, 1, 0, 0);
                    }
                }
                SDL_EndGPURenderPass(ip);
                r->pr_cleared = true;
                r->pr_cursor += nb;
                if (r->pr_cursor >= PG_N) { r->pr_cursor = 0; r->pr_sweeps--; }
            }
        }
    }

    bool use_taa = plan->taa && r->taa && v && !(r->dbg & 8), use_ao = plan->ao && r->aop && v && !(r->dbg & 1);
    { const double now_ = (double)(r__ticks(r) % 3600000u) * 0.001; const double d_ = now_ - r->sway_t; r->frame_dt = use_taa && d_ > 0.0 && d_ < 0.25 ? (float)d_ : 0.0f; r->sway_t = now_; }
    bool post = (use_taa || use_ao) && r->taa;             // the resolve pass runs for either
    r__veg_prepare(r, cmd, v, plan);
    fl__canopy(r, cmd, v);
    r__range_step(r);
    const float gd_want = r->gd_off ? 0.0f : r->ultra ? 187.0f * plan->ground : r->range_at > GD_REACH + 1.0f ? (r->gd_out[0] ? GD_REACH : fminf(r->range, r->range_at)) : GD_REACH * plan->ground, gd_reach = r->wait_ground || r->gd_off || r->ultra ? gd_want : r->gd_now + fmaxf(fminf(gd_want - r->gd_now, r->range_at > GD_REACH + 1.0f ? 1.5f : 0.4f), -1.5f);
    r->gd_now = gd_reach;                                               // (when the planner moves the dial the rocks sink into the hill or rise out of it, over a second)
    const bool sea = vt_ready && r->water.on && !r->sea_off && r->seap && !r->hm_stream;
    if (sea) sh_step(r, cmd, r->wait_ground);
    if (vt_ready && !r->gd) gd_init(r);
    r__at = "r_frame: the near rock";
    if (vt_ready && gd_reach > 4.0f) { gd_step(r, r->gd, cmd, v, gd_reach, r->wait_ground || r->ultra); }
    if (vt_ready && gd_reach > 4.0f) gd_cellar_step(r, cmd, v, r->wait_ground || r->ultra); else r->gd_cellar_on = false;
    float gd_far[3] = { gd_reach, 0.0f, 0.0f }; int gd_nring = 1;          // (one after the other: a frame should not take many seconds)
    if (vt_ready && r->ultra && r->gd && r->gd->ok) for (int i = 0; i < 2 && r->gd_out[i] && (i ? r->gd_out[i - 1] : r->gd)->left == 0; i++) { gd_far[i + 1] = gd_far[i] * 2.0f; gd_step(r, r->gd_out[i], cmd, v, gd_far[i + 1], true); if (r->gd_out[i]->left == 0) gd_nring = i + 2; }
    if (vt_ready && !r->ultra && r->gd_out[0] && r->gd && r->gd->ok && gd_reach > GD_REACH - 1.0f && r->range_at > GD_REACH + 1.0f) {      // the range slider: past the usual grid one with coarser cells
        const float want = fminf(r->range, r->range_at); r->gd_outer = r->wait_ground ? want : r->gd_outer + fmaxf(fminf(want - r->gd_outer, 1.5f), -1.5f);
        gd_step(r, r->gd_out[0], cmd, v, r->gd_outer, r->wait_ground);
        if (r->gd_outer > GD_REACH + 8.0f) { gd_far[1] = r->gd_outer; gd_nring = 2; }
    } else r->gd_outer = GD_REACH;
    r->gd_far1 = gd_nring > 1 ? gd_far[1] : 0.0f;
    float grass_cells[4] = { 0 }, grass_blades[4] = { 0 };
    int grass_n = vt_ready && r->vegp && !(r->dbg & 2097152) ? r__grass(r, cmd, v, plan, grass_cells, grass_blades) : 0;
    const bool grass = grass_n > 0;
    if (r->flora) { memcpy(lf.can0, r->flora->can0, sizeof lf.can0); memcpy(lf.can1, r->flora->can1, sizeof lf.can1); }
    r__at = "r_frame: recording the passes";
    lm_step(r, cmd, v, lf.lm0, lf.lm1);
    {
        float to_sun[3] = { sl > 1e-6f ? -r->sun[0] / sl : 0.0f, sl > 1e-6f ? -r->sun[1] / sl : 1.0f, sl > 1e-6f ? -r->sun[2] / sl : 0.0f };
        if (r->has_model) r__update_skycube(r, cmd, v, &lf, sun_rgb, sky_k, to_sun);
    }
    SDL_GPUColorTargetInfo cis[2], *ci = cis;
    SDL_zero(cis);
    ci->texture = r->rt;
    ci->load_op = SDL_GPU_LOADOP_CLEAR;
    ci->store_op = SDL_GPU_STOREOP_STORE;
    cis[1].texture = r->alb;                                            // (white where nothing is drawn: the sky divides by 1)
    cis[1].load_op = SDL_GPU_LOADOP_CLEAR; cis[1].store_op = post ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
    cis[1].clear_color = (SDL_FColor){ 1.0f, 1.0f, 1.0f, 1.0f };
    ci->clear_color = (SDL_FColor){ 0.0f, 0.0f, 0.0f, 1.0f };       // (never seen: the resolve draws the sky there, and adds what small things left on the black: taa.frag)
    SDL_GPUDepthStencilTargetInfo di;
    SDL_zero(di);
    di.texture = r->depth;
    di.load_op = SDL_GPU_LOADOP_CLEAR;
    di.store_op = post ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;   // (the AO and TAA passes read it)
    di.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    di.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    di.clear_depth = 1.0f;
    di.cycle = true;
    bool do_taa = use_taa;
    if (!use_taa) r->hist_valid = false;
    float jit[2] = { 0.0f, 0.0f };
    float jvp[16];                                                      // the view-projection with the jitter (Halton 2,3, 8 samples)
    if (v) {
        memcpy(jvp, v->view_proj, sizeof jvp);
        if (do_taa) {
            static const float hx[8] = { 0.5f, 0.25f, 0.75f, 0.125f, 0.625f, 0.375f, 0.875f, 0.0625f };
            static const float hy[8] = { 0.3333f, 0.6667f, 0.1111f, 0.4444f, 0.7778f, 0.2222f, 0.5556f, 0.8889f };
            float ox = hx[r->nframe & 7], oy = hy[r->nframe & 7];
            if (r->acc_n > -9 || r->out_w > r->rt_w) { ox = oy = 0.0f; const int L = r->acc_n > -9 ? 512 : 32; int i = r->nframe % L + 1; for (float k = 0.5f; i; i >>= 1, k *= 0.5f) ox += k * (float)(i & 1); i = r->nframe % L + 1; for (float k = 1.0f / 3.0f; i; i /= 3, k /= 3.0f) oy += k * (float)(i % 3); }      // (each frame of an average another place)
            jit[0] = ox - 0.5f; jit[1] = 0.5f - oy;      // (in pixels of the picture, y down)
            float jx = (ox - 0.5f) * 2.0f / (float)r->rt_w, jy = (oy - 0.5f) * 2.0f / (float)r->rt_h;
            for (int c = 0; c < 4; c++) { jvp[c * 4 + 0] += jx * jvp[c * 4 + 3]; jvp[c * 4 + 1] += jy * jvp[c * 4 + 3]; }
        }
    }
    r->nframe++;
    bool gpu_cull = do_props && r->gc_on && r->gc_total > 0 && r__gc_targets(r);       // the props' clusters culled on the GPU, with occlusion (r__gc_cull)
    mat4 main_vp;
    memcpy(main_vp.m, jvp, sizeof main_vp.m);
    bool rocks = r->rk_ready && r->rk_density > 0.0f && v && !(r->dbg & 2097152) && r__gc_targets(r);      // rocks scattered by the GPU (r__rk_cull; off with the vegetation's debug mode)
    bool rk_culled = false;
    if (gpu_cull) {
        r->gc_counted = true;
        r__gc_cull(r, cmd, 1, &main_vp);                                // phase 1: what was visible last frame
    }
    if (gpu_cull || rocks) {
        cis[1].store_op = SDL_GPU_STOREOP_STORE;                        // (the pass is cut in two around the pyramid)
        di.store_op = SDL_GPU_STOREOP_STORE;
    }
    SDL_GPURenderPass *pass = r__begin(r, cmd, 5, cis, 2, &di);
    if (r->terr && r->chunk && r->hm && vt_ready) {
        struct { float view_proj[16]; float cam[4]; float pv_org[4]; float pv_sp[4]; float pv_dim[4]; float cl[4]; float cl2[4]; } vu;
        memcpy(vu.view_proj, jvp, sizeof vu.view_proj);
        vu.cam[0] = v->cam_pos[0]; vu.cam[1] = v->cam_pos[1]; vu.cam[2] = v->cam_pos[2];
        vu.cam[3] = 1.0f / r->look.fog_distance;                        // fog density: 1/e at the look's distance
        vu.pv_org[0] = r->pv_org[0]; vu.pv_org[1] = r->pv_org[1]; vu.pv_org[2] = r->pv_org[2];
        vu.pv_org[3] = (r->has_model && r->pr_cleared && !(r->dbg & 2)) ? 1.0f : 0.0f;
        vu.pv_sp[0] = r->pv_sp[0]; vu.pv_sp[1] = r->pv_sp[1]; vu.pv_sp[2] = r->pv_sp[2]; vu.pv_sp[3] = r->look.fog_falloff;
        vu.pv_dim[0] = (float)PG_X; vu.pv_dim[1] = (float)PG_Y; vu.pv_dim[2] = (float)PG_Z; vu.pv_dim[3] = 0.0f; memcpy(vu.cl, r->cl, sizeof vu.cl); memcpy(vu.cl2, r->cl2, sizeof vu.cl2);
        float k = 3.2f / sqrtf(plan->lod_error) * (1.0f + 1.8f * r__wide(r));                        // chunk split distance, in chunk sizes: the planner's LOD dial
        geo_terrain_set_occlusion(!(r->dbg & 524288));
        geo_terrain_select(&r->chunks, v->cam_pos, v->view_proj, k);
        r->st.occluded = geo_terrain_occluded_count();
        float vtu[VT_LEVELS + 2][4];
        r__vt_block(r, vtu); vtu[0][3] = grass ? r->grass_reach : 0.0f;      // (the ground between the blades is in their shade: terrain.glsl)
        GdBlock gb;
        const bool rocky = gd_block_(r, v, jvp, gd_far, gd_nring, vu.cam[3], &gb); const float gd_all = gd_far[gd_nring - 1];
        struct { float face[6 * PL_SLOTS][16]; float info[4]; } plg;        // the lamps' shadows on the ground and the plants (lamps.glsl)
        memcpy(plg.face, pfaces, sizeof plg.face); memcpy(plg.info, pinfo, sizeof plg.info);
        // the ground's depth, then the plants, then the ground's light: most of it is under the grass or behind the trees, and its shader is the dearest of all
        if (r->terrz) { SDL_PushGPUVertexUniformData(cmd, 0, &vu, sizeof vu); r__chunks(r, cmd, pass, v, false, rocky, gd_all); }
        // vegetation: the grid cells around the camera, one instance each (shaders/veg.vert). The planner's geometry dial shortens the distances and thins the plants out
        if (r->vegp && !(r->dbg & 2097152) && (r->veg.grass || r->veg.bushes || r->veg.trees)) {
            VegBlock gu;
            r__veg_block(r, v, plan, jvp, vtu, &gu);
            SDL_GPUTextureSamplerBinding gs2[5] = { { r->hm, r->smp_hm }, { r->vt, r->smp_vt ? r->smp_vt : r->smp_lin }, { r->vtsky, r->smp_vt ? r->smp_vt : r->smp_lin }, r__ledge(r), r__ledge2(r) };
            SDL_BindGPUVertexSamplers(pass, 0, gs2, 5);
            SDL_PushGPUFragmentUniformData(cmd, 0, &lf, sizeof lf);
            float vtr[4] = { r->veg.translucency, r->weather.dew, 0.0f, 0.0f };
            SDL_PushGPUFragmentUniformData(cmd, 1, vtr, sizeof vtr);
            gu.k[3] = r->has_model ? 1.0f : 0.0f;
            SDL_PushGPUFragmentUniformData(cmd, 2, &plg, sizeof plg);
            gu.hp[3] = 0.0f;
            fl__draw(r, cmd, pass, &gu, sizeof gu, &gu.hp[3]);                   // the trees and bushes first: they hide much of the grass
            if (grass) {
                SDL_BindGPUGraphicsPipeline(pass, r->vegp);
                SDL_GPUTextureSamplerBinding cb[3] = { { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin }, { r->pls, r->smp_sm }, { r->leaf->tex, r->leaf->smp } };
                SDL_BindGPUFragmentSamplers(pass, 0, cb, 3);
                SDL_BindGPUVertexStorageBuffers(pass, 0, &r->grass_b, 1);
                gu.wd[3] = r->veg.grass_height * (1.0f - 0.65f * r->weather.lying);     // (under the snow only the tips look out)
                memcpy(gu.cells, grass_cells, sizeof gu.cells); memcpy(gu.blades, grass_blades, sizeof gu.blades);
                for (int q = 0; q < 2; q++) {                                   // the tufts, the cards (their depth first, as the trees: tried, no gain)
                    gu.ring[0] = q ? (float)r->gr_tufts : 0.0f; gu.ring[1] = (float)q; gu.ring[2] = sm_flowers(r, plan->decor);
                    SDL_PushGPUVertexUniformData(cmd, 0, &gu, sizeof gu);
                    SDL_DrawGPUPrimitivesIndirect(pass, r->grass_args, (Uint32)q * 16, 1);
                }
            }
            r->st.veg_cells = grass_n;
        }
        SDL_PushGPUVertexUniformData(cmd, 0, &vu, sizeof vu);
        SDL_PushGPUFragmentUniformData(cmd, 0, &lf, sizeof lf);
        SDL_PushGPUFragmentUniformData(cmd, 1, vtu, sizeof vtu);
        if (rocky) SDL_PushGPUFragmentUniformData(cmd, 2, &gb, sizeof gb);
        SDL_PushGPUFragmentUniformData(cmd, 3, &plg, sizeof plg);
        SDL_GPUTextureSamplerBinding vb2[7] = { { r->vt, r->smp_vt ? r->smp_vt : r->smp_lin }, { r->ground ? r->ground : r->vt, r->smp_rep }, { r->vtsky, r->smp_vt ? r->smp_vt : r->smp_lin }, { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin }, { r->pls, r->smp_sm }, { r->land ? r->land : r->hm, r->land ? r->smp_rep : r->smp_lin }, { r->leaf->tex, r->leaf->smp } };
        SDL_BindGPUFragmentSamplers(pass, 0, vb2, 7);
        r__chunks(r, cmd, pass, v, true, rocky, gd_all);
        const int nc = vec_len(r->chunks);
        r->st.chunks = nc;
        if (rocky) {
            SDL_BindGPUGraphicsPipeline(pass, r->gd->pipe);
            for (int e = 0; e < gd_nring; e++) {
                const Ground *g = e ? r->gd_out[e - 1] : r->gd; if (!g->made) continue;
                SDL_GPUTextureSamplerBinding b7[8] = { vb2[0], vb2[1], vb2[2], vb2[3], { g->tex, g->smp }, { g->base, g->smp2 }, vb2[4], vb2[6] };
                float vq[20]; memcpy(vq, gb.vp, 64); memcpy(vq + 16, gb.cam, 12); vq[19] = 0.0f;
                if (e) {                                        // the nearest depth of all that this grid can hold: its first metre, seen in the picture's corner
                    const float *m = gb.vp, fw[3] = { m[3], m[7], m[11] }, fx = m[0] * m[0] + m[4] * m[4] + m[8] * m[8], fy = m[1] * m[1] + m[5] * m[5] + m[9] * m[9], w = 0.95f * gb.size[e - 1][2] / sqrtf(1.0f + 1.0f / fmaxf(fx, 1e-3f) + 1.0f / fmaxf(fy, 1e-3f));
                    const float p[3] = { gb.cam[0] + fw[0] * w, gb.cam[1] + fw[1] * w, gb.cam[2] + fw[2] * w }; vq[19] = fminf(fmaxf((m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]) / w, 0.0f), 0.99999f);
                }
                SDL_PushGPUVertexUniformData(cmd, 0, vq, sizeof vq);
                SDL_BindGPUFragmentSamplers(pass, 0, b7, 8); gb.ring[0] = (float)e; SDL_PushGPUFragmentUniformData(cmd, 2, &gb, sizeof gb);
                SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
            }
        }
        if (r->gd_cellar_on) {
            GdBlock cb; if (gd_cellar_block(r, v, &gb, &cb)) {      // what lies deeper
                SDL_BindGPUGraphicsPipeline(pass, r->gd->pipe);
                const Ground *g = r->gd_cellar; SDL_GPUTextureSamplerBinding b7[8] = { vb2[0], vb2[1], vb2[2], vb2[3], { g->tex, g->smp }, { g->base, g->smp2 }, vb2[4], vb2[6] };
                float vq[20]; memcpy(vq, cb.vp, 64); memcpy(vq + 16, cb.cam, 12); vq[19] = 0.0f; SDL_PushGPUVertexUniformData(cmd, 0, vq, sizeof vq);
                SDL_BindGPUFragmentSamplers(pass, 0, b7, 8); SDL_PushGPUFragmentUniformData(cmd, 2, &cb, sizeof cb); SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
            }
        }
        // water: a square at the water level; the pixel stage finds the depth under it in the height texture (shaders/water.frag)
        if (r->waterp && r->water.on && !(r->dbg & 4194304) && !r__dived(r, v)) {      // (from below taa.frag draws it)
            struct { float view_proj[16]; float cam[4]; float p[4]; float wind[4]; } wv;
            memcpy(wv.view_proj, jvp, sizeof wv.view_proj);
            const float ice = fminf(fmaxf(r->weather.ice, 0.0f), 1.0f), wavy = r->water.waves * (1.0f - fminf(1.2f * ice, 1.0f));      // (nothing moves under the ice)
            wv.cam[0] = v->cam_pos[0]; wv.cam[1] = v->cam_pos[1]; wv.cam[2] = v->cam_pos[2]; wv.cam[3] = 0.0f;
            wv.p[0] = r->water.level; wv.p[1] = 0.45f * (v->zfar > 0.0f ? v->zfar : 6000.0f); wv.p[2] = (float)(r__ticks(r) % 3600000u) / 1000.0f; wv.p[3] = wavy;
            float wdir = r->veg.wind_deg * 0.0174532925f;
            struct { float cam[4]; float hp[4]; float wt[4]; float wind[4]; float deep[4]; float sea[4]; float grid[4]; float vp[16]; float pvp[16]; float last[4]; } wf;
            memcpy(wf.cam, vu.cam, sizeof wf.cam);
            wf.hp[0] = GEO_HMIN; wf.hp[1] = GEO_HRANGE; wf.hp[2] = GEO_WINDOW; wf.hp[3] = r->look.fog_falloff;
            wf.wt[0] = (float)(r__ticks(r) % 3600000u) / 1000.0f; wf.wt[1] = sea ? r->water.waves : wavy; wf.wt[2] = r->water.clarity; wf.wt[3] = ice;
            wf.wind[0] = cosf(wdir); wf.wind[1] = sinf(wdir); wf.wind[2] = r->veg.wind_strength; wf.wind[3] = r->life.pond * (1.0f - fminf(1.0f, 2.0f * r->weather.rain));
            memcpy(wf.deep, r->water.deep, 3 * sizeof(float)); wf.deep[3] = 0.0f;
            const float lid = fminf(0.35f + 1.9f * fmaxf(r->water.waves, 0.0f), v->cam_pos[1] - r->water.level - 0.25f);
            const bool walk = sea && r->shore && r->shore->have && r->gd && r->gd->ok && lid > 0.0f;       // (an eye in the waves or under them: the mesh)
            wf.sea[0] = SH_OMEGA; wf.sea[1] = SH_SPEED; wf.sea[2] = lid + fmaxf(r->water.tide, 0.0f); wf.sea[3] = r->water.level;
            wf.grid[0] = 1.0f / fmaxf(r__gd_side(r), 8.0f); wf.grid[1] = GD_LOW * (r->gd ? r->gd->s : 1.0f); wf.grid[2] = 1.0f / (GD_Y * (r->gd ? r->gd->c : GD_C)); wf.grid[3] = gd_reach > 4.0f ? gd_reach : 0.0f;
            memcpy(wf.vp, jvp, sizeof wf.vp); memcpy(wf.pvp, r->prev_vp, sizeof wf.pvp);
            wf.last[0] = r->hist_valid && r->taa && !r->no_mirror ? 1.0f : 0.0f; wf.last[1] = 1.0f / fmaxf(lf.sh[1][3], 1e-3f); wf.last[2] = r->water.tide; wf.last[3] = 0.0f;
            if (walk) wv.p[0] += lid;
            SDL_BindGPUGraphicsPipeline(pass, walk ? r->seap : r->waterp);
            const SDL_GPUTextureSamplerBinding mir[2] = { { r->hist[r->hist_cur], r->smp_lin }, { r->ill[r->hist_cur], r->smp_near } };
            if (!walk) wf.wt[1] = wavy;
            SDL_GPUTextureSamplerBinding ws[7] = { { r->hm, r->smp_hm } };
            if (walk) { ws[1].texture = r->shore->tex; ws[1].sampler = r->smp_lin; ws[2].texture = r->gd->tex; ws[2].sampler = r->gd->smp; ws[3].texture = r->gd->base; ws[3].sampler = r->gd->smp2; }
            if (walk) { ws[4].texture = r->shore->kind; ws[4].sampler = r->smp_lin; } ws[walk ? 5 : 1] = mir[0]; ws[walk ? 6 : 2] = mir[1];
            SDL_BindGPUFragmentSamplers(pass, 0, ws, walk ? 7 : 3);
            wv.wind[0] = wf.wind[0]; wv.wind[1] = wf.wind[1]; wv.wind[2] = wv.wind[3] = 0.0f;
            SDL_PushGPUVertexUniformData(cmd, 0, &wv, sizeof wv);
            SDL_PushGPUFragmentUniformData(cmd, 0, &lf, sizeof lf);
            SDL_PushGPUFragmentUniformData(cmd, 1, &wf, sizeof wf);
            SDL_DrawGPUPrimitives(pass, (walk ? 24 * 24 : 96 * 96) * 6, 1, 0, 0);
            if (r->river && r->river->pipe) {
                SDL_BindGPUGraphicsPipeline(pass, r->river->pipe);
                SDL_GPUBufferBinding rb = { r->river->vb, 0 };
                SDL_GPUTextureSamplerBinding rs[4] = { { r->hm, r->smp_hm }, { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin }, mir[0], mir[1] };
                SDL_BindGPUVertexBuffers(pass, 0, &rb, 1);
                SDL_BindGPUFragmentSamplers(pass, 0, rs, 4);
                rv_draw(r, pass, v);
            }
        }
    }
    if (do_props) {
        mat4 pm;
        memcpy(pm.m, r->place, sizeof pm.m);
        struct { float view_proj[16]; float cam[4]; float light_vp[16]; float atm[4]; float cl[4]; float cl2[4]; } pu;
        memcpy(pu.view_proj, jvp, sizeof pu.view_proj);
        pu.cam[0] = v->cam_pos[0]; pu.cam[1] = v->cam_pos[1]; pu.cam[2] = v->cam_pos[2]; pu.cam[3] = 1.0f / r->look.fog_distance;
        memcpy(pu.light_vp, light_vp.m, sizeof pu.light_vp);
        pu.atm[0] = r->look.fog_falloff; pu.atm[1] = pu.atm[2] = pu.atm[3] = 0.0f;
        memcpy(pu.cl, r->cl, sizeof pu.cl); memcpy(pu.cl2, r->cl2, sizeof pu.cl2);
        SDL_BindGPUGraphicsPipeline(pass, r->prop);
        SDL_PushGPUVertexUniformData(cmd, 0, &pu, sizeof pu);
        SDL_PushGPUFragmentUniformData(cmd, 0, &lf, sizeof lf);
        SDL_GPUTextureSamplerBinding sm[9] = { { r->sm, r->smp_sm }, { r->pls, r->smp_sm }, { r->prb, r->smp_lin }, { r->tex_a, r->smp_rep }, { r->tex_d, r->smp_rep }, { r->skycube ? r->skycube : r->tex_a, r->smp_cube ? r->smp_cube : r->smp_lin }, { r->prbv ? r->prbv : r->prb, r->smp_near }, { r->prbo ? r->prbo : r->prb, r->smp_near }, { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin } };
        SDL_BindGPUFragmentSamplers(pass, 0, sm, 9);
        float pvu[12] = { r->pv_org[0], r->pv_org[1], r->pv_org[2], (r->pr_cleared && !(r->dbg & 2)) ? 1.0f : 0.0f, r->pv_sp[0], r->pv_sp[1], r->pv_sp[2], 0.0f, (float)PG_X, (float)PG_Y, (float)PG_Z, 0.0f };
        SDL_PushGPUFragmentUniformData(cmd, 3, pvu, sizeof pvu);
        struct { float face[6 * PL_SLOTS][16]; float info[4]; } plu;
        memcpy(plu.face, pfaces, sizeof plu.face);
        memcpy(plu.info, pinfo, sizeof plu.info);
        SDL_PushGPUFragmentUniformData(cmd, 2, &plu, sizeof plu);
        SDL_GPUGraphicsPipeline *bound = r->prop;
        for (int ph = 1; ph <= (gpu_cull ? 2 : 1); ph++) {
            if (ph == 2) {                                              // phase 2: the pyramid from this depth, the rest tested against it, the pass picked up again
                SDL_EndGPURenderPass(pass);
                r__gc_hiz(r, cmd);
                r__gc_cull(r, cmd, 2, &main_vp);
                if (rocks) { r__rk_cull(r, cmd, &main_vp, v->cam_pos); rk_culled = true; }
                cis[0].load_op = SDL_GPU_LOADOP_LOAD; cis[1].load_op = SDL_GPU_LOADOP_LOAD;
                cis[1].store_op = post ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
                di.load_op = SDL_GPU_LOADOP_LOAD; di.cycle = false;
                di.store_op = post ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
                pass = r__begin(r, cmd, 5, cis, 2, &di);
                bound = r->prop;
                SDL_BindGPUGraphicsPipeline(pass, r->prop);
                SDL_PushGPUVertexUniformData(cmd, 0, &pu, sizeof pu);
                SDL_PushGPUFragmentUniformData(cmd, 0, &lf, sizeof lf);
                SDL_BindGPUFragmentSamplers(pass, 0, sm, 9);
                SDL_PushGPUFragmentUniformData(cmd, 3, pvu, sizeof pvu);
                SDL_PushGPUFragmentUniformData(cmd, 2, &plu, sizeof plu);
            }
            for (int i = 0; i < vec_len(r->model.v); i++) {
                const GeoProp *p = &r->model.v[i];
                mat4 pmod, mm;
                memcpy(pmod.m, p->model, sizeof pmod.m);
                mm = m4_mul(pm, pmod);
                SDL_GPUGraphicsPipeline *want = p->two_sided && r->prop2 ? r->prop2 : r->prop;
                if (want != bound) { SDL_BindGPUGraphicsPipeline(pass, want); bound = want; }
                float mt[12] = { p->color[0], p->color[1], p->color[2], p->color[3], p->rough, p->metal, (float)p->layer, p->foliage ? 1.0f : 0.0f, p->emissive[0], p->emissive[1], p->emissive[2], 0 };
                SDL_PushGPUVertexUniformData(cmd, 1, mm.m, sizeof mm.m);
                SDL_PushGPUFragmentUniformData(cmd, 1, mt, sizeof mt);
                r__draw_prop(r, pass, p, mm, &main_vp, ph == 1, gpu_cull ? ph : 0, 0.0f);
            }
        }
    }
    if (rocks) {                                                        // the rocks, after everything that can hide them is in the depth
        if (!rk_culled) {
            SDL_EndGPURenderPass(pass);
            r__gc_hiz(r, cmd);
            r__rk_cull(r, cmd, &main_vp, v->cam_pos);
            cis[0].load_op = SDL_GPU_LOADOP_LOAD; cis[1].load_op = SDL_GPU_LOADOP_LOAD;
            cis[1].store_op = post ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
            di.load_op = SDL_GPU_LOADOP_LOAD; di.cycle = false;
            di.store_op = post ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
            pass = r__begin(r, cmd, 5, cis, 2, &di);
        }
        struct { float view_proj[16]; float cam[4]; float light_vp[16]; float atm[4]; float cl[4]; float cl2[4]; } ru;
        memcpy(ru.view_proj, jvp, sizeof ru.view_proj);
        ru.cam[0] = v->cam_pos[0]; ru.cam[1] = v->cam_pos[1]; ru.cam[2] = v->cam_pos[2]; ru.cam[3] = 1.0f / r->look.fog_distance;
        memcpy(ru.light_vp, light_vp.m, sizeof ru.light_vp);
        ru.atm[0] = r->look.fog_falloff; ru.atm[1] = ru.atm[2] = ru.atm[3] = 0.0f;
        memcpy(ru.cl, r->cl, sizeof ru.cl); memcpy(ru.cl2, r->cl2, sizeof ru.cl2);
        SDL_BindGPUGraphicsPipeline(pass, r->rockp);
        SDL_PushGPUVertexUniformData(cmd, 0, &ru, sizeof ru);
        SDL_PushGPUFragmentUniformData(cmd, 0, &lf, sizeof lf);
        SDL_GPUTextureSamplerBinding rs[9] = { { r->sm, r->smp_sm }, { r->pls, r->smp_sm }, { r->prb, r->smp_lin }, { r->tex_a, r->smp_rep }, { r->tex_d, r->smp_rep }, { r->skycube ? r->skycube : r->tex_a, r->smp_cube ? r->smp_cube : r->smp_lin }, { r->prbv ? r->prbv : r->prb, r->smp_near }, { r->prbo ? r->prbo : r->prb, r->smp_near }, { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin } };
        SDL_BindGPUFragmentSamplers(pass, 0, rs, 9);
        const GeoProp *rp = &r->rock;
        float mt[12] = { rp->color[0], rp->color[1], rp->color[2], rp->color[3], rp->rough, rp->metal, -1.0f, -1.0f, 0, 0, 0, 0 };
        SDL_PushGPUFragmentUniformData(cmd, 1, mt, sizeof mt);
        float pvu[12] = { r->pv_org[0], r->pv_org[1], r->pv_org[2], (r->has_model && r->pr_cleared && !(r->dbg & 2)) ? 1.0f : 0.0f, r->pv_sp[0], r->pv_sp[1], r->pv_sp[2], 0.0f, (float)PG_X, (float)PG_Y, (float)PG_Z, 0.0f };
        SDL_PushGPUFragmentUniformData(cmd, 3, pvu, sizeof pvu);
        struct { float face[6 * PL_SLOTS][16]; float info[4]; } rpl;
        memcpy(rpl.face, pfaces, sizeof rpl.face);
        memcpy(rpl.info, pinfo, sizeof rpl.info);
        SDL_PushGPUFragmentUniformData(cmd, 2, &rpl, sizeof rpl);
        SDL_BindGPUVertexStorageBuffers(pass, 0, &r->rk_inst, 1);
        for (int l = 0; l < rp->nlod; l++) {
            SDL_GPUBufferBinding vb = { rp->lod[l].mesh->vb, 0 }, ib = { rp->lod[l].mesh->ib, 0 };
            SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
            SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            uint32_t base[4] = { (uint32_t)(l * r->rk_max), 0, 0, 0 };
            SDL_PushGPUVertexUniformData(cmd, 1, base, sizeof base);
            SDL_DrawGPUIndexedPrimitivesIndirect(pass, r->rk_args, (Uint32)(l * 20), 1);
        }
        if (r->rkshp) {                                                 // their shadows on the ground, after them (a rock hides the part of its patch under it)
            struct { float view_proj[16]; float cam[4]; float sun[4]; float hp[4]; } su;
            memcpy(su.view_proj, jvp, sizeof su.view_proj);
            su.cam[0] = v->cam_pos[0]; su.cam[1] = v->cam_pos[1]; su.cam[2] = v->cam_pos[2]; su.cam[3] = 1.0f / r->look.fog_distance;
            su.sun[0] = r->sun[0]; su.sun[1] = r->sun[1]; su.sun[2] = r->sun[2]; su.sun[3] = r->look.fog_falloff;
            su.hp[0] = GEO_HMIN; su.hp[1] = GEO_HRANGE; su.hp[2] = GEO_WINDOW; su.hp[3] = 0.0f;
            SDL_BindGPUGraphicsPipeline(pass, r->rkshp);
            SDL_PushGPUVertexUniformData(cmd, 0, &su, sizeof su);
            SDL_GPUTextureSamplerBinding hs = { r->hm, r->smp_hm };
            SDL_BindGPUVertexSamplers(pass, 0, &hs, 1);
            SDL_BindGPUVertexStorageBuffers(pass, 0, &r->rk_inst, 1);
            for (int l = 0; l < rp->nlod; l++) {
                uint32_t base[4] = { (uint32_t)(l * r->rk_max), 0, 0, 0 };
                SDL_PushGPUVertexUniformData(cmd, 1, base, sizeof base);
                SDL_DrawGPUPrimitivesIndirect(pass, r->rk_args, (Uint32)(GEO_LODS * 20 + l * 16), 1);
            }
        }
    }
    if (v && vt_ready && !(r->dbg & 48)) { mat4 jm; memcpy(jm.m, jvp, sizeof jm.m); jm = m4_inverse(jm); sm_draw(r, cmd, pass, v, jvp, &jm, &lf, night[4][1], plan->decor, grass_n > 0 && r->veg.grass); }
    SDL_EndGPURenderPass(pass);

    // 1b. ambient occlusion (depth only) -> aotex
    SDL_GPUTexture *shown = r->rt;
    if (post) {
        mat4 vp = { { 0 } }, inv;
        memcpy(vp.m, v->view_proj, sizeof vp.m);
        inv = m4_inverse(vp);
        if (use_ao) {
            struct { float vp[16]; float inv_vp[16]; float cam[4]; float p[4]; } au;
            memcpy(au.vp, vp.m, sizeof au.vp);
            memcpy(au.inv_vp, inv.m, sizeof au.inv_vp);
            au.cam[0] = v->cam_pos[0]; au.cam[1] = v->cam_pos[1]; au.cam[2] = v->cam_pos[2]; au.cam[3] = 0.0f;
            au.p[0] = v->znear > 0.0f ? v->znear : 0.5f; au.p[1] = v->zfar > 0.0f ? v->zfar : 6000.0f; au.p[2] = (float)r->nframe; au.p[3] = (float)r->ao_mode;
            SDL_GPUColorTargetInfo ac;
            SDL_zero(ac);
            ac.texture = r->aotex;
            ac.load_op = SDL_GPU_LOADOP_DONT_CARE;
            ac.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *ap = r__begin(r, cmd, 6, &ac, 1, NULL);
            SDL_GPUTextureSamplerBinding ab = { r->depth, r->smp_near };
            SDL_BindGPUGraphicsPipeline(ap, r->aop);
            SDL_BindGPUFragmentSamplers(ap, 0, &ab, 1);
            SDL_PushGPUFragmentUniformData(cmd, 0, &au, sizeof au);
            SDL_DrawGPUPrimitives(ap, 3, 1, 0, 0);
            SDL_EndGPURenderPass(ap);
        }

        // 1c. the resolve: AO applied, then (TAA) this frame's colour + last frame's result -> hist[cur], which is what is shown
        int prev = r->hist_cur, cur = prev ^ 1;
        mat4 pvp;
        memcpy(pvp.m, r->hist_valid ? r->prev_vp : v->view_proj, sizeof pvp.m);
        struct { float inv_vp[16]; float prev_vp[16]; float p[4]; float q[4]; float sun[4]; float sunc[4]; float sky_h[4]; float sky_z[4]; float sky_g[4]; float cl[4]; float cl2[4]; float d[4]; float air0[4]; float air1[4]; float amb[4]; float can0[4]; float can1[4]; float mist[4]; float fog[4]; float mlo[4], mhi[4], uw[4]; } tu;
        memcpy(tu.inv_vp, inv.m, sizeof tu.inv_vp);
        memcpy(tu.prev_vp, pvp.m, sizeof tu.prev_vp);
        tu.p[0] = 1.0f / (float)r->rt_w; tu.p[1] = 1.0f / (float)r->rt_h;
        tu.p[2] = use_taa ? 0.1f : 1.0f;                                // (no TAA: the current frame only)
        tu.p[3] = (use_taa && r->hist_valid) ? 1.0f : 0.0f;
        if (r->acc_n > -9 && use_taa) { tu.p[3] = 2.0f; tu.p[2] = r->acc_n > 0 && r->hist_valid ? 1.0f / (float)(r->acc_n + 1) : 1.0f; r->acc_n++; }      // (the plain average of all frames so far)
        tu.sun[0] = sl > 1e-6f ? -r->sun[0] / sl : 0.0f; tu.sun[1] = sl > 1e-6f ? -r->sun[1] / sl : 1.0f; tu.sun[2] = sl > 1e-6f ? -r->sun[2] / sl : 0.0f; tu.sun[3] = sky_k;
        memcpy(tu.sky_h, lf.sky_horizon, sizeof tu.sky_h); memcpy(tu.sky_z, lf.sky_zenith, sizeof tu.sky_z); memcpy(tu.sky_g, lf.sky_glow, sizeof tu.sky_g);
        tu.sunc[0] = sun_rgb[0]; tu.sunc[1] = sun_rgb[1]; tu.sunc[2] = sun_rgb[2]; tu.sunc[3] = r->night.on && r->moon_k > 0.0f ? 0.0f : 0.16f * fminf(fmaxf(r->weather.rainbow, 0.0f), 1.0f) * r__sstep(0.01f, 0.08f, tu.sun[1]);
        tu.q[0] = use_ao ? 1.0f : 0.0f; tu.q[1] = v->znear > 0.0f ? v->znear : 0.5f; tu.q[2] = v->zfar > 0.0f ? v->zfar : 6000.0f; tu.q[3] = (r->dbg & 32) ? 2.0f : (r->dbg & 16) ? 1.0f : 0.0f;
        memcpy(tu.cl, r->cl, sizeof tu.cl); memcpy(tu.cl2, r->cl2, sizeof tu.cl2);
        tu.d[0] = (r->dbg & 1048576) ? 0.0f : 1.0f; tu.d[1] = lf.sh[1][3]; tu.d[2] = (float)(r->nframe % 64u); tu.d[3] = (float)(plan->cloud_steps + 100 * plan->shaft_steps);
        memcpy(tu.air0, lf.air0, sizeof tu.air0); memcpy(tu.air1, lf.air1, sizeof tu.air1);
        for (int c = 0; c < 3; c++) tu.amb[c] = lf.ambient_rgb[c] * 1.6f;
        memcpy(tu.can0, lf.can0, sizeof tu.can0); memcpy(tu.can1, lf.can1, sizeof tu.can1);
        tu.fog[0] = (r->dbg & 48) ? 0.0f : r->weather.fog * 0.045f; tu.fog[1] = (r->water.on ? r->water.level : 0.0f) + r->weather.fog_top; tu.fog[2] = r->fog_drift; tu.fog[3] = (float)(plan->shaft_steps > 0 ? (plan->shaft_steps * 2 < 14 ? (plan->shaft_steps * 2 > 5 ? plan->shaft_steps * 2 : 5) : 14) : 5);
        tu.mlo[0] = r->rk_mlo[0]; tu.mlo[1] = r->rk_mly[0]; tu.mlo[2] = r->rk_mlo[1]; tu.mlo[3] = r->has_model ? 1.0f : 0.0f; tu.mhi[0] = r->rk_mhi[0]; tu.mhi[1] = r->rk_mly[1]; tu.mhi[2] = r->rk_mhi[1]; tu.mhi[3] = fminf(fmaxf(r->weather.torn, 0.0f), 1.0f);
        tu.uw[0] = r__dived(r, v) ? 0.048f : 0.0f; tu.uw[1] = r->water.level; tu.uw[2] = (float)(r__ticks(r) % 3600000u) * 0.001f; tu.uw[3] = (0.30f * (sun_rgb[0] + sun_rgb[1] + sun_rgb[2]) * fmaxf(-r->sun[1], 0.0f) + 0.5f * (amb[0] + amb[1] + amb[2])) * tu.d[1];
        tu.mist[0] = (r->dbg & 48) || tu.uw[0] > 0.0f || r->paint_world > 0.0f || r->pwin ? 0.0f :      // (a painted world's trees stand where its green is, not where the woods' noise says: no such air there)
            r->look.mist * (0.20f + 0.80f * r__sstep(0.10f, 0.50f, -lf.sun_dir[1]));      // (a low sun has been through crown after crown: less of it is left to light the air)
         tu.mist[1] = 70.0f; tu.mist[2] = geo_terrain_height(v->cam_pos[0], v->cam_pos[2]) + 6.0f; tu.mist[3] = 0.08f;
              // 1048576: the plain colour history (no demodulation)
        SDL_GPUColorTargetInfo hc[3];
        SDL_zero(hc);
        hc[2].texture = r->now;
        hc[0].texture = r->hist[cur];
        hc[1].texture = r->ill[cur];
        for (int i = 0; i < 3; i++) { hc[i].load_op = SDL_GPU_LOADOP_DONT_CARE; hc[i].store_op = SDL_GPU_STOREOP_STORE; }
        SDL_GPURenderPass *tp = r__begin(r, cmd, 7, hc, 3, NULL);
        SDL_GPUTextureSamplerBinding sb[8] = { { r->rt, r->smp_near }, { r->ill[prev], r->smp_lin }, { r->depth, r->smp_near }, { r->aotex, r->smp_lin }, { r->alb, r->smp_near }, { r->hist[prev], r->smp_lin }, { r->noise, r->smp_rep }, { fl__canopy_tex(r) ? fl__canopy_tex(r) : r->hm, r->smp_lin } };
        SDL_BindGPUGraphicsPipeline(tp, r->taa);
        SDL_BindGPUFragmentSamplers(tp, 0, sb, 8);
        if (r->night.on) {                                  // (a pixel's half width as an angle: the distance between the rays of two neighbours)
            float a[2][3];
            for (int k = 0; k < 2; k++) { float x = k ? 2.0f / (float)r->rt_w : 0.0f, h[4]; for (int c = 0; c < 4; c++) h[c] = inv.m[c] * x + inv.m[8 + c] + inv.m[12 + c]; float d[3], n = 0.0f; for (int c = 0; c < 3; c++) { d[c] = h[c] / h[3] - v->cam_pos[c]; n += d[c] * d[c]; } for (int c = 0; c < 3; c++) a[k][c] = d[c] / sqrtf(n); }
            night[5][3] = fmaxf(0.62f * sqrtf((a[0][0] - a[1][0]) * (a[0][0] - a[1][0]) + (a[0][1] - a[1][1]) * (a[0][1] - a[1][1]) + (a[0][2] - a[1][2]) * (a[0][2] - a[1][2])), 0.0003f);
        } else night[5][3] = 0.0f;
        SDL_PushGPUFragmentUniformData(cmd, 1, night, sizeof night);
        SDL_PushGPUFragmentUniformData(cmd, 0, &tu, sizeof tu);
        SDL_DrawGPUPrimitives(tp, 3, 1, 0, 0);
        SDL_EndGPURenderPass(tp);
        shown = r->hist[cur];
        if (r->out_w > r->rt_w && r->acc_n <= -9) {             // the larger picture
            struct { float inv_vp[16], prev_vp[16], p[4], q[4]; } su;
            memcpy(su.inv_vp, inv.m, sizeof su.inv_vp); memcpy(su.prev_vp, pvp.m, sizeof su.prev_vp);
            su.p[0] = (float)r->rt_w; su.p[1] = (float)r->rt_h; su.p[2] = jit[0]; su.p[3] = jit[1];
            su.q[0] = use_taa && r->hist_valid && r->sup_valid ? 1.0f : 0.0f; su.q[1] = tu.q[1]; su.q[2] = tu.q[2]; su.q[3] = 0.10f;
            const int sc = r->sup_cur ^ 1;
            SDL_GPUColorTargetInfo sn; SDL_zero(sn);
            sn.texture = r->sup[sc]; sn.load_op = SDL_GPU_LOADOP_DONT_CARE; sn.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *up_ = r__begin(r, cmd, 7, &sn, 1, NULL);
            SDL_GPUTextureSamplerBinding ub[5] = { { r->now, r->smp_near }, { r->hist[cur], r->smp_lin }, { r->depth, r->smp_near }, { r->alb, r->smp_near }, { r->sup[r->sup_cur], r->smp_lin } };
            SDL_BindGPUGraphicsPipeline(up_, r->supp);
            SDL_BindGPUFragmentSamplers(up_, 0, ub, 5);
            SDL_PushGPUFragmentUniformData(cmd, 0, &su, sizeof su);
            SDL_DrawGPUPrimitives(up_, 3, 1, 0, 0);
            SDL_EndGPURenderPass(up_);
            r->sup_cur = sc; r->sup_valid = true; shown = r->sup[sc];
        } else r->sup_valid = false;
        const bool moved_ = use_taa && r->hist_valid; r->hist_cur = cur;
        r->hist_valid = use_taa;
        // the lens and the shutter
        const r_grade *cg = &r->grade;
        const float px = (float)r->out_w / 320.0f, shut = moved_ && r->acc_n <= -9 ? cg->shutter : 0.0f, open_ = r->has_model && v->cam_pos[0] > r->rk_mlo[0] && v->cam_pos[0] < r->rk_mhi[0] && v->cam_pos[2] > r->rk_mlo[1] && v->cam_pos[2] < r->rk_mhi[1] ? 0.0f : cg->dof;      // (not in a room: what it looks at there is not the ground)
        if (r->lensp && plan->lens && cg->on && !(r->dbg & (8388608 | 16 | 32)) && (open_ > 0.0f || shut > 0.0f) && use_taa) {
            float h[4], d[3], n = 0.0f, at = 400.0f; for (int c = 0; c < 4; c++) h[c] = inv.m[8 + c] + inv.m[12 + c];
            for (int c = 0; c < 3; c++) { d[c] = h[c] / h[3] - v->cam_pos[c]; n += d[c] * d[c]; }
            n = sqrtf(n); for (int c = 0; c < 3; c++) d[c] /= n;
            for (float t = 0.6f; t < 400.0f; t *= 1.12f) { const float gx = v->cam_pos[0] + d[0] * t, gz = v->cam_pos[2] + d[2] * t, gy = geo_terrain_height(gx, gz), wy = r->water.on ? r->water.level : -1e9f; if (v->cam_pos[1] + d[1] * t < (gy > wy ? gy : wy) + 0.05f) { at = t; break; } }
            const Uint64 now_ = r__ticks(r); const float dt = (float)(now_ - r->focus_t) * 0.001f, want = 1.0f / fmaxf(at, 1.2f);
            r->focus = r->focus_t && dt < 1.0f ? r->focus + (want - r->focus) * (1.0f - expf(-dt * 4.0f)) : want; r->focus_t = now_;      // (it takes a moment)
            struct { float inv_vp[16], prev_vp[16], p[4], q[4]; } lu;
            memcpy(lu.inv_vp, inv.m, sizeof lu.inv_vp); memcpy(lu.prev_vp, pvp.m, sizeof lu.prev_vp);
            lu.p[0] = (float)r->out_w; lu.p[1] = (float)r->out_h; lu.p[2] = tu.q[1]; lu.p[3] = tu.q[2];
            lu.q[0] = open_ * px; lu.q[1] = r->focus; lu.q[2] = shut; lu.q[3] = (float)(r->nframe % 64u);
            SDL_GPUColorTargetInfo lc; SDL_zero(lc);
            lc.texture = r->len; lc.load_op = SDL_GPU_LOADOP_DONT_CARE; lc.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *lp = r__begin(r, cmd, 9, &lc, 1, NULL);
            SDL_GPUTextureSamplerBinding lb[3] = { { shown, r->smp_lin }, { r->sup_valid ? shown : r->ill[cur], r->smp_near }, { r->alb, r->smp_near } };
            SDL_BindGPUGraphicsPipeline(lp, r->lensp); SDL_BindGPUFragmentSamplers(lp, 0, lb, 3);
            SDL_PushGPUFragmentUniformData(cmd, 0, &lu, sizeof lu);
            SDL_DrawGPUPrimitives(lp, 3, 1, 0, 0);
            SDL_EndGPURenderPass(lp);
            shown = r->len;
        }
        memcpy(r->prev_vp, v->view_proj, sizeof r->prev_vp);
    }

    // 1c. a small copy for the eye adaptation, read after the fence (a debug view is not the scene: the exposure stays)
    r->adapt_ok = false;
    if (v && r->grade.adapt > 1.0f && lf.counts[2] == 0 && !(r->dbg & (16 | 32))) {
        if (!r->adapt_tex) {
            SDL_GPUTextureCreateInfo ai;
            SDL_zero(ai);
            ai.type = SDL_GPU_TEXTURETYPE_2D; ai.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; ai.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
            ai.width = AD_W; ai.height = AD_H; ai.layer_count_or_depth = 1; ai.num_levels = 1; ai.sample_count = SDL_GPU_SAMPLECOUNT_1;
            r->adapt_tex = SDL_CreateGPUTexture(r->dev, &ai);
            SDL_GPUTransferBufferCreateInfo ab;
            SDL_zero(ab);
            ab.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD; ab.size = AD_W * AD_H * 4;
            r->adapt_tb = SDL_CreateGPUTransferBuffer(r->dev, &ab);
        }
        if (r->adapt_tex && r->adapt_tb) {
            SDL_GPUBlitInfo bi;
            SDL_zero(bi);
            bi.source.texture = post ? r->hist[r->hist_cur] : r->rt; bi.source.w = (Uint32)r->rt_w; bi.source.h = (Uint32)r->rt_h;
            bi.destination.texture = r->adapt_tex; bi.destination.w = AD_W; bi.destination.h = AD_H;
            bi.load_op = SDL_GPU_LOADOP_DONT_CARE; bi.filter = SDL_GPU_FILTER_LINEAR;
            SDL_BlitGPUTexture(cmd, &bi);
            SDL_GPUCopyPass *acp = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTextureRegion as_;
            SDL_GPUTextureTransferInfo ad;
            SDL_zero(as_); SDL_zero(ad);
            as_.texture = r->adapt_tex; as_.w = AD_W; as_.h = AD_H; as_.d = 1;
            ad.transfer_buffer = r->adapt_tb; ad.pixels_per_row = AD_W; ad.rows_per_layer = AD_H;
            SDL_DownloadFromGPUTexture(acp, &as_, &ad);
            SDL_EndGPUCopyPass(acp);
            r->adapt_ok = true;
        }
    }

    // 1d. the grade: from the scene's light to the picture (the film's curve is here, so this pass always runs): bloom, exposure, curve, saturation, tint, vignette, on a copy (shaders/grade.frag)
    if (r->gradep && r->fin) {
        const r_grade *gd = r->grade.on && !(r->dbg & 8388608) ? &r->grade : &R_GRADE_OFF;
        const int vw = lf.counts[2];
        const bool plain = (r->dbg & (16 | 32)) || (vw && vw != 2 && vw != 10 && vw != 11 && vw != 12);      // (a debug view: not the scene's light)
        SDL_GPUTextureSamplerBinding gb[2] = { { shown, r->smp_lin }, { r->blm, r->smp_lin } };
        const float bu[4] = { 1.0f / (float)r->rt_w, 1.0f / (float)r->rt_h, gd->bloom > 0.0f && !plain ? 1.0f : 0.0f, r->shade_lift > 1.01f && !plain ? 1.0f : 0.0f };
        {
            SDL_GPUColorTargetInfo bc; SDL_zero(bc);
            bc.texture = r->blm; bc.load_op = SDL_GPU_LOADOP_CLEAR; bc.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *bp = r__begin(r, cmd, 9, &bc, 1, NULL);
            if (r->bloomp && (bu[2] > 0.0f || bu[3] > 0.0f)) {
                SDL_GPUTextureSamplerBinding bs = { post ? r->hist[r->hist_cur] : r->rt, r->smp_lin };
                SDL_BindGPUGraphicsPipeline(bp, r->bloomp);
                SDL_BindGPUFragmentSamplers(bp, 0, &bs, 1);
                SDL_PushGPUFragmentUniformData(cmd, 0, bu, sizeof bu);
                SDL_DrawGPUPrimitives(bp, 3, 1, 0, 0);
            }
            SDL_EndGPURenderPass(bp);
        }
        SDL_GPUColorTargetInfo gc;
        SDL_zero(gc);
        gc.texture = r->fin;
        gc.load_op = SDL_GPU_LOADOP_DONT_CARE; gc.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *gp = r__begin(r, cmd, 9, &gc, 1, NULL);
        SDL_BindGPUGraphicsPipeline(gp, r->gradep);
        SDL_BindGPUFragmentSamplers(gp, 0, gb, 2);
        float gu[16] = { 1.0f / (float)r->out_w, 1.0f / (float)r->out_h, gd->bloom, gd->vignette, gd->exposure, gd->contrast, gd->saturation, gd->warmth,
                         plain ? 1.0f : 0.0f, gd->film, gd->grain, (float)(r->nframe % 64u), r->shade_lift - 1.0f, 0.10f, r->night.on ? 0.60f * r__sstep(-0.10f, -0.26f, night[4][1]) * r__sstep(1.5f, 3.8f, r->adapt) : 0.0f, gd->noise * (r->acc_n > -9 ? 0.4f : 1.0f) * sqrtf(fmaxf(r->adapt, 1.0f)) };
        SDL_PushGPUFragmentUniformData(cmd, 0, gu, sizeof gu);
        SDL_DrawGPUPrimitives(gp, 3, 1, 0, 0);
        SDL_EndGPURenderPass(gp);
        shown = r->fin;
    }

    // 2. to the window: as large as fits, centered (the borders are cleared)
    r__at = "r_frame: drawing into the window";
    if (sw) {
    float sx = (float)sw_w / (float)r->out_w, sy = (float)sw_h / (float)r->out_h, s = sx < sy ? sx : sy;
    Uint32 dw = (Uint32)((float)r->out_w * s), dh = (Uint32)((float)r->out_h * s);
    if (r->up) {                                                        // sharp bilinear: flat pixels, soft only across one output pixel
        SDL_GPUColorTargetInfo wc;
        SDL_zero(wc);
        wc.texture = sw;
        wc.load_op = SDL_GPU_LOADOP_CLEAR;
        wc.store_op = SDL_GPU_STOREOP_STORE;
        wc.clear_color = (SDL_FColor){ 0.0f, 0.0f, 0.0f, 1.0f };
        SDL_GPURenderPass *up = r__begin(r, cmd, 8, &wc, 1, NULL);
        SDL_GPUViewport vp = { (float)((sw_w - dw) / 2), (float)((sw_h - dh) / 2), (float)dw, (float)dh, 0.0f, 1.0f };
        SDL_SetGPUViewport(up, &vp);
        SDL_BindGPUGraphicsPipeline(up, r->up);
        SDL_GPUTextureSamplerBinding ub = { shown, r->smp_lin };
        SDL_BindGPUFragmentSamplers(up, 0, &ub, 1);
        float uu[4] = { (float)r->out_w, (float)r->out_h, s, 0.0f };
        SDL_PushGPUFragmentUniformData(cmd, 0, uu, sizeof uu);
        SDL_DrawGPUPrimitives(up, 3, 1, 0, 0);
        if (r->uip && r->ovt && r->ovw > 0) {
            SDL_GPUViewport ov = { r->ovp[0], r->ovp[1], (float)r->ovw, (float)r->ovh, 0.0f, 1.0f };
            SDL_GPUTextureSamplerBinding ob = { r->ovt, r->smp_lin };
            const float ou[4] = { r->ovp[2], 0.0f, 0.0f, 0.0f };
            SDL_SetGPUViewport(up, &ov);
            SDL_BindGPUGraphicsPipeline(up, r->uip);
            SDL_BindGPUFragmentSamplers(up, 0, &ob, 1);
            SDL_PushGPUFragmentUniformData(cmd, 0, ou, sizeof ou);
            SDL_DrawGPUPrimitives(up, 3, 1, 0, 0);
        }
        SDL_EndGPURenderPass(up);
    } else {
        SDL_GPUBlitInfo bi;
        SDL_zero(bi);
        bi.source.texture = shown;
        bi.source.w = (Uint32)r->out_w;
        bi.source.h = (Uint32)r->out_h;
        bi.destination.texture = sw;
        bi.destination.x = (sw_w - dw) / 2;
        bi.destination.y = (sw_h - dh) / 2;
        bi.destination.w = dw;
        bi.destination.h = dh;
        bi.load_op = SDL_GPU_LOADOP_CLEAR;
        bi.clear_color = (SDL_FColor){ 0.0f, 0.0f, 0.0f, 1.0f };
        bi.filter = SDL_GPU_FILTER_NEAREST;
        SDL_BlitGPUTexture(cmd, &bi);

    }
    }

    // 2b. a screenshot was asked for: copy what is shown to a download buffer (written out once the GPU is done)
    SDL_GPUTransferBuffer *shot_tb = NULL;
    if (r->shot[0]) {
        SDL_GPUTransferBufferCreateInfo tbi;
        SDL_zero(tbi);
        tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        tbi.size = (Uint32)(r->out_w * r->out_h * 4);
        shot_tb = SDL_CreateGPUTransferBuffer(r->dev, &tbi);
        if (shot_tb) {
            SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTextureRegion src;
            SDL_GPUTextureTransferInfo dst;
            SDL_zero(src); SDL_zero(dst);
            src.texture = shown; src.w = (Uint32)r->out_w; src.h = (Uint32)r->out_h; src.d = 1;
            dst.transfer_buffer = shot_tb; dst.pixels_per_row = (Uint32)r->out_w; dst.rows_per_layer = (Uint32)r->out_h;
            SDL_DownloadFromGPUTexture(cp, &src, &dst);
            SDL_EndGPUCopyPass(cp);
        }
    }

    // 2c. the timestamps the passes wrote: copied to the download buffer, read after the fence (and the GPU culling's count)
    if (r->rk_counted) {
        SDL_GPUCopyPass *rcp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUBufferRegion rs2 = { r->rk_args, 0, GEO_LODS * 20 };
        SDL_GPUTransferBufferLocation rd = { r->rk_down, 0 };
        SDL_DownloadFromGPUBuffer(rcp, &rs2, &rd);
        SDL_EndGPUCopyPass(rcp);
    }
    if (r->gc_counted) {
        SDL_GPUCopyPass *gcp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUBufferRegion gs = { r->gc_cnt, 0, 16 };
        SDL_GPUTransferBufferLocation gd = { r->gc_down, 0 };
        SDL_DownloadFromGPUBuffer(gcp, &gs, &gd);
        SDL_EndGPUCopyPass(gcp);
    }
    int ts_used = r->ts_n;
    if (r->ts_buf && r->ts_tb && ts_used > 0) {
        SDL_GPUCopyPass *tcp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUBufferRegion tsrc = { r->ts_buf, 0, (Uint32)(ts_used * 16) };
        SDL_GPUTransferBufferLocation tdst = { r->ts_tb, 0 };
        SDL_DownloadFromGPUBuffer(tcp, &tsrc, &tdst);
        SDL_EndGPUCopyPass(tcp);
    }

    // 3. submit and wait (the fence time is the planner's fallback when there are no timestamps)
    uint64_t t1 = SDL_GetPerformanceCounter();
    r__at = "r_frame: handing the frame to the driver";
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    r__at = "r_frame: waiting for the GPU to finish the frame";
    if (fence) { SDL_WaitForGPUFences(r->dev, true, &fence, 1); SDL_ReleaseGPUFence(r->dev, fence); }
    uint64_t t2 = SDL_GetPerformanceCounter();
    r__at = "r_frame: after the GPU";
    if (shot_tb) {
        void *px = SDL_MapGPUTransferBuffer(r->dev, shot_tb, false);
        if (px) {
            const int ow = r->out_w, oh = r->out_h, k = ow / r->rt_w; const uint8_t *q = (const uint8_t *)px;
            if (!r__write_png(r->shot, q, ow, oh, oh >= 480 ? 1 : 2, r->shot_meta)) fprintf(stderr, "screenshot: cannot write %s\n", r->shot);
            SDL_free(r->ref_shot);
            r->ref_shot = v ? (uint8_t *)SDL_malloc((size_t)r->rt_w * r->rt_h * 4) : NULL;
            if (r->ref_shot) {                                              // (at the size it was drawn in: `ref` compares pixel by pixel)
                for (int y = 0; y < r->rt_h; y++) for (int x = 0; x < r->rt_w; x++) for (int c = 0; c < 4; c++) { int a = 0; for (int b = 0; b < k * k; b++) a += q[((y * k + b / k) * ow + x * k + b % k) * 4 + c]; r->ref_shot[(y * r->rt_w + x) * 4 + c] = (uint8_t)(a / (k * k)); }
                r->ref_shot_w = r->rt_w; r->ref_shot_h = r->rt_h; r->ref_shot_dbg = r->dbg; memcpy(r->ref_shot_vp, v->view_proj, sizeof r->ref_shot_vp);
            }
            SDL_UnmapGPUTransferBuffer(r->dev, shot_tb);
        }
        SDL_ReleaseGPUTransferBuffer(r->dev, shot_tb);
    }
    r->shot[0] = 0;
    r->shot_meta[0] = 0;
    if (r->adapt_ok) {
        const uint8_t *ap = (const uint8_t *)SDL_MapGPUTransferBuffer(r->dev, r->adapt_tb, false);
        if (ap) { r__adapt(r, ap); SDL_UnmapGPUTransferBuffer(r->dev, r->adapt_tb); }
    }

    r->st.cpu_ms = r__ms(t_work, t1);
    r->st.fence_ms = r__ms(t1, t2);
    r->st.gpu_ms = r->st.fence_ms;
    r->st.ts_valid = false;
    if (r->ts_buf && r->ts_tb && ts_used > 0 && r->ts_ns > 0.0f) {
        const Uint64 *ts = (const Uint64 *)SDL_MapGPUTransferBuffer(r->dev, r->ts_tb, false);
        if (ts) {
            Uint64 lo = 0, hi = 0;
            float pm[R_PASS_N] = { 0 };
            bool ok = true;
            for (int i = 0; i < ts_used; i++) {
                Uint64 a = ts[2 * i], b = ts[2 * i + 1];
                if (!a || !b || b < a) { ok = false; break; }              // (a pass the driver did not stamp: the span is not to be trusted)
                if (!lo || a < lo) lo = a;
                if (b > hi) hi = b;
                pm[r->ts_tag[i]] += (float)((double)(b - a) * (double)r->ts_ns * 1e-6);
            }
            if (ok && hi > lo) {
                float ms = (float)((double)(hi - lo) * (double)r->ts_ns * 1e-6);
                if (ms < 4.0f * r->st.fence_ms + 1.0f) { r->st.gpu_ms = ms; r->st.ts_valid = true; memcpy(r->st.pass_ms, pm, sizeof pm); }      // (a span longer than the fence wait is a unit mistake: ignored)
            }
            SDL_UnmapGPUTransferBuffer(r->dev, r->ts_tb);
        }
    }
    r->st.rocks = r->st.rock_tris = 0;
    if (r->rk_counted) {
        const uint32_t *ra = (const uint32_t *)SDL_MapGPUTransferBuffer(r->dev, r->rk_down, false);
        if (ra) {
            for (int l = 0; l < r->rock.nlod; l++) { r->st.rocks += (int)ra[l * 5 + 1]; r->st.rock_tris += (int)(ra[l * 5 + 1] * r->rock.lod[l].tris); }
            SDL_UnmapGPUTransferBuffer(r->dev, r->rk_down);
        }
        r->rk_counted = false;
    }
    if (r->gc_counted) {
        const uint32_t *gn = (const uint32_t *)SDL_MapGPUTransferBuffer(r->dev, r->gc_down, false);
        if (gn) { r->st.prop_tris += (int)gn[0]; SDL_UnmapGPUTransferBuffer(r->dev, r->gc_down); }
        r->gc_counted = false;
    }
    r->props_hidden_frames = r->st.prop_tris == 0 ? r->props_hidden_frames + 1 : 0;
    ViewStats vs = { r->st.prop_tris };
    if (!r->force_w && !r->ultra) pl_step(&r->pl, r->st.gpu_ms, &vs, &r->plan);                       // the plan for the next frame
    r->st.fps = r->fps_ema;
    r->st.internal_w = r->rt_w;
    r->st.internal_h = r->rt_h;
    r->st.level = r->plan.level;
    r->st.exposure = lf.sh[1][3];
    { float l = sqrtf(r->sky_sun[0] * r->sky_sun[0] + r->sky_sun[1] * r->sky_sun[1] + r->sky_sun[2] * r->sky_sun[2]); r->st.sun_az = atan2f(-r->sky_sun[0], -r->sky_sun[2]) * 57.29578f; if (r->st.sun_az < 0.0f) r->st.sun_az += 360.0f; r->st.sun_el = asinf(-r->sky_sun[1] / (l > 0.0f ? l : 1.0f)) * 57.29578f; }
    r->st.quality = r->pl.manual;
    return true;
}

const r_stats *r_get_stats(const R *r) { return &r->st; }
bool r_set_dial(R *r, const char *name, float x) {
    Scalability *s = &r->pl.cur;
    const struct { const char *n; float *v; } d[] = { { "veg", &s->sc_render_veg }, { "air", &s->sc_render_post_air }, { "upscale", &s->sc_render_post_upscale }, { "lens", &s->sc_render_post_lens }, { "geom", &s->sc_render_geom }, { "ground", &s->sc_render_ground }, { "decor", &s->sc_render_decor }, { "under", &s->sc_render_under }, { "res", &s->sc_render_res }, { "boost", &s->sc_render_res_boost },
        { "ao", &s->sc_render_post_ao_res }, { "detail", &s->sc_render_tex_detail }, { "probes", &s->sc_render_light_probes }, { "pages", &s->sc_render_shadow_pages } };
    for (int i = 0; i < (int)(sizeof d / sizeof *d); i++) if (r->pl.manual && x >= 0.0f && x <= 1.0f && !strcmp(name, d[i].n)) { *d[i].v = x; return true; }
    return false;
}
void r_set_tree_shadows(R *r, bool on) { r->near_shadows = on; }
// the plan while the planner is not asked: every dial at its best, at the size asked for, and further than any dial goes
static void r__forced(R *r, int w, int h, bool ultra) {
    const int fine = ultra || h >= 900 ? 4 : h >= 450 ? 2 : 1;             // (the ground's colours and shadows are painted for 240 lines: a hill 500 m away has texels of 2 m, four pixels of a picture of 1080)
    if (r->vt && r->vt_n != VT_SIZE * fine) { SDL_WaitForGPUIdle(r->dev); if (!r__vt_make(r, VT_SIZE * fine)) SDL_Log("gpu2: no room for a finer ground: %s", SDL_GetError()); }
    const bool was = r->force_w || r->ultra;
    if (!was && (w || ultra)) r->pl_kept = r->pl;
    r->force_w = w; r->force_h = h; r->ultra = ultra;
    if (!w && !ultra) { if (was) { r->pl = r->pl_kept; pl_plan(&r->pl, &r->plan); } return; }
    pl_set_manual(&r->pl, 9); pl_plan(&r->pl, &r->plan);
    r->plan.internal_w = w ? w : r->pl.base_w; r->plan.internal_h = h ? h : r->pl.base_h;
    if (ultra) { r->plan.veg_error = 0.10f; r->plan.lod_error = 0.15f; r->plan.cloud_steps = 40; r->plan.shaft_steps = 30; r->plan.probes_per_frame = 16; r->plan.shadow_pages = 64; }
}
void r_set_size(R *r, int w, int h) { r__forced(r, w > 0 && h > 0 ? w & ~1 : 0, w > 0 && h > 0 ? h & ~1 : 0, r->ultra); }
static void r__grass_room(R *r, int times) {                                // room for so many times the usual tufts and cards
    if (!r->grass_on || r->gr_tufts == GR_TUFTS * times) return;
    SDL_GPUBufferCreateInfo bi; SDL_zero(bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ; bi.size = (Uint32)((GR_TUFTS + GR_CARDS) * times) * 32;
    SDL_GPUBuffer *b = SDL_CreateGPUBuffer(r->dev, &bi);
    if (!b) { SDL_Log("gpu2: no room for more grass (%s)", SDL_GetError()); return; }
    SDL_ReleaseGPUBuffer(r->dev, r->grass_b); r->grass_b = b; r->gr_tufts = GR_TUFTS * times; r->gr_cards = GR_CARDS * times;
}
static int r__range_times(const R *r) { return 1 + (int)ceilf(4.0f * (r->range - GD_REACH) / (GD_FAR - GD_REACH) - 1e-3f); }
void r_set_range(R *r, float m) {
    m = fmaxf(fminf(m, GD_FAR), GD_REACH);
    if (m == r->range) return;
    r->range = m; r->range_t = SDL_GetTicks();                              // (grass and trees follow at once; the rock's grid when the slider rests: r__range_step)
}
float r_get_range(const R *r) { return r->range; }
// a wider grid for the near rock, in four sizes: made when the slider has not moved for a moment
static void r__range_step(R *r) {
    if (r->ultra || r->range_t == 0 || SDL_GetTicks() < r->range_t + 250) return;
    r->range_t = 0; r__grass_room(r, r__range_times(r));
    const float far_ = r->range < GD_REACH + 1.0f ? GD_REACH : r->range <= 91.0f ? 91.0f : r->range <= 139.0f ? 139.0f : GD_FAR;
    const bool mixed = far_ > GD_REACH && r->gd_cell < GD_C * 1.5f && !r->gd_one; const int side = gd_side(mixed ? GD_REACH : far_, r->gd_cell), side2 = mixed ? gd_side(far_, 2.0f * GD_C) : 0;      // (cells of 0.32 m for the near 43 m, of 0.64 m beyond: at 187 m a fifth of the work and a third of the memory of one fine grid)
    if (r->gd && (r->gd->n != side || r->gd->c != r->gd_cell)) {
        int n = SDL_GetNumLogicalCPUCores() / 2 - 1; if (n > 3) n = 3; if (n < 1) n = 1;      // (threads that make rock while one walks: some, not all, it goes on as long as one moves)
        Ground *g = gd_pipes(r, gd_create(r, side, r->gd_cell, far_ == GD_REACH ? 0 : n));
        if (g && g->ok) { gd_destroy(r, r->gd); r->gd = g; r->gd_now = 0.0f; } else { gd_destroy(r, g); SDL_Log("gpu2: no room for so wide a ground: it stays as it is"); r->range_at = fminf(r->range_at, r->range); return; }
    }
    if ((r->gd_out[0] ? r->gd_out[0]->n : 0) != side2) {
        SDL_WaitForGPUIdle(r->dev); gd_destroy(r, r->gd_out[0]); r->gd_out[0] = NULL; r->gd_outer = GD_REACH;
        if (side2) {
            int n = SDL_GetNumLogicalCPUCores() / 2 - 1; if (n > 3) n = 3; if (n < 1) n = 1;
            Ground *g = gd_create(r, side2, 2.0f * GD_C, n); if (!g || !g->ok) { gd_destroy(r, g); SDL_Log("gpu2: no room for so wide a ground: it stays as it is"); r->range_at = GD_REACH; return; }
            g->inner = GD_HAND0 * GD_REACH - g->t; r->gd_out[0] = g;
        }
    }
    r->range_at = far_;
}
// a frame that is not shown: may run on another thread, while nobody else touches the renderer. Some drivers only compile a shader when it is first drawn with: the first frame can take half a minute
static bool r__frame_unseen(R *r, const r_view *v) {
    SDL_Window *w = r->win; r->win = NULL; const bool ok = r_frame(r, v); r->win = w; return ok;
}
void r_set_ultra(R *r, bool on) {
    if (on == r->ultra) return;
    r__forced(r, r->force_w, r->force_h, on);
    SDL_WaitForGPUIdle(r->dev);
    r__grass_room(r, on ? 6 : r__range_times(r));                           // more grass
    if (r->flora) fl__canopy_size(r->dev, r->flora, on);                    // the trees' own shadows further out
    if (on && r->gd_out[0]) { gd_destroy(r, r->gd_out[0]); r->gd_out[0] = NULL; }      // (the range slider's: made again afterwards)
    if (!on && r->range > GD_REACH + 1.0f) r->range_t = SDL_GetTicks();
    if (on && r->gd && r->gd->ok) {                                         // the near rock's grid, four times as wide, by as many threads as there are
        int n = SDL_GetNumLogicalCPUCores() - 2; Ground *g = gd_pipes(r, gd_create(r, GD_NU, GD_C, n < 1 ? 1 : n));
        if (g && g->ok) { r->gd_kept = r->gd; r->gd = g; gd_rings(r, n < 1 ? 1 : n); } else { gd_destroy(r, g); SDL_Log("gpu2: no room for the wide ground: the near one stays"); }
    } else if (!on && r->gd_kept) { for (int i = 0; i < 2; i++) { gd_destroy(r, r->gd_out[i]); r->gd_out[i] = NULL; } gd_destroy(r, r->gd); r->gd = r->gd_kept; r->gd_kept = NULL; r->gd_now = 0.0f; }
    r->hist_valid = false;
}
bool r_get_ultra(const R *r) { return r->ultra; }
bool r_ultra_ready(const R *r) { for (int l = 0; l < VT_LEVELS; l++) if (r->vt && !r->vt_ok[l]) return false; for (int i = 0; i < 2; i++) if (r->gd_out[i] && (r->gd_out[i]->left || !(r->gd_out[i]->n_rock + r->gd_out[i]->n_plain))) return false; return !r->gd || !r->gd->ok || r->gd->left == 0; }
void r_set_rock_cell(R *r, float m, bool one) { r->gd_one = one; r->gd_cell = m > 0.9f ? 1.28f : m > 0.45f ? 0.64f : 0.32f; r->range_t = SDL_GetTicks() > 1000 ? SDL_GetTicks() - 1000 : 1; }      // (r__range_step makes the grid)
int r_rock_info(const R *r, char *out, int room) {      // what the grids took
    int n = 0; for (int i = 0; i < 3; i++) { const Ground *g = i ? r->gd_out[i - 1] : r->gd; if (!g || !g->ok) continue; const float T = (float)(g->n * GD_T);
        n += snprintf(out + n, n < room ? (size_t)(room - n) : 0, "%scells of %.2f m, %.0f m wide, %.0f MB: %d tiles with rock %.1f ms each, %d without %.1f ms, %.0f ms in all", n ? " | " : "", (double)g->c, (double)(g->t * (float)g->n), (double)(T * T * (GD_Y * 4.0f + 8.0f) / 1048576.0f), g->n_rock, (double)(g->ms_rock / fmaxf((float)g->n_rock, 1.0f)), g->n_plain, (double)(g->ms_plain / fmaxf((float)g->n_plain, 1.0f)), (double)(g->ms_rock + g->ms_plain)); }
    return n; }
void r_set_accumulate(R *r, bool on) {
    if (on == (r->acc_n > -9)) return;
    if (on) { r->clock_kept = r->clock_step; if (r->clock_step <= 0.0) r->clock = (double)SDL_GetTicks(); r->clock_step = 1e-9; r->acc_n = -4; }      // (four frames first, until the water mirrors this picture and not the one before)
    else { r->clock_step = r->clock_kept; r->acc_n = -9; }
    r->hist_valid = false;
}
void r_set_mirror(R *r, bool on) { r->no_mirror = !on; }
void r_set_ground(R *r, bool on, bool steps) { r->gd_off = !on; r->gd_debug = steps ? 1 : 0; }
void r_set_sea(R *r, bool on) { r->sea_off = !on; }
void r_wait_ground(R *r, bool on) { r->wait_ground = on; }
void r_set_clock(R *r, float fps) { if (fps > 0.0f && r->clock_step <= 0.0) r->clock = (double)SDL_GetTicks(); r->clock_step = fps > 0.0f ? 1000.0 / (double)fps : 0.0; }
void r_set_quality(R *r, int level) { pl_set_manual(&r->pl, level); r->st.quality = r->pl.manual; }

bool r_set_material(R *r, const char *name, const r_material *m) {
    if (!r || !r->has_model || !name || !m) return false;
    int layer = -1;
    int n = geo_model_set_material(&r->model, name, m, &layer);
    if (layer >= 0) r__upload_layers(r, layer, 1);
    return n > 0;
}

void r_set_debug(R *r, int mask) { r->dbg = mask; }
void r_screenshot(R *r, const char *path) { snprintf(r->shot, sizeof r->shot, "%s", path); r->shot_meta[0] = 0; }
void r_screenshot_meta(R *r, const char *path, const char *meta) { snprintf(r->shot, sizeof r->shot, "%s", path); snprintf(r->shot_meta, sizeof r->shot_meta, "%s", meta ? meta : ""); }

int r_scene_items(const R *r, r_item *out, int max) {
    if (!r->has_model) return 0;
    mat4 pm;
    memcpy(pm.m, r->place, sizeof pm.m);
    int n = 0;
    for (int i = 0; i < vec_len(r->model.v) && n < max; i++) {
        const GeoProp *p = &r->model.v[i];
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (int k = 0; k < 8; k++) {
            vec3 w = m4_point(pm, v3((k & 1) ? p->bmax[0] : p->bmin[0], (k & 2) ? p->bmax[1] : p->bmin[1], (k & 4) ? p->bmax[2] : p->bmin[2]));
            float a[3] = { w.x, w.y, w.z };
            for (int c = 0; c < 3; c++) { if (a[c] < lo[c]) lo[c] = a[c]; if (a[c] > hi[c]) hi[c] = a[c]; }
        }
        snprintf(out[n].name, sizeof out[n].name, "%s", p->mat[0] ? p->mat : "(unnamed)");
        memcpy(out[n].lo, lo, sizeof lo); memcpy(out[n].hi, hi, sizeof hi);
        n++;
    }
    return n;
}

int r_light_add(R *r, const r_light *l) {
    if (vec_len(r->lights.v) >= LT_MAX_LIGHTS) return -1;
    LtLight L = { { l->pos[0], l->pos[1], l->pos[2] }, l->radius, { l->rgb[0], l->rgb[1], l->rgb[2] }, l->intensity, { l->dir[0], l->dir[1], l->dir[2] }, l->cone_deg > 85.0f ? 85.0f : l->cone_deg, { l->size[0], l->size[1] }, l->mode, l->rate, l->depth };
    lt_list_add(&r->lights, L);
    return vec_len(r->lights.v) - 1;
}
bool r_light_set(R *r, int id, const r_light *l) {
    if (id < 0 || id >= vec_len(r->lights.v)) return false;
    LtLight L = { { l->pos[0], l->pos[1], l->pos[2] }, l->radius, { l->rgb[0], l->rgb[1], l->rgb[2] }, l->intensity, { l->dir[0], l->dir[1], l->dir[2] }, l->cone_deg > 85.0f ? 85.0f : l->cone_deg, { l->size[0], l->size[1] }, l->mode, l->rate, l->depth };
    r->lights.v[id] = L;
    return true;
}
bool r_model_pos(const R *r, float out[3]) {
    if (!r->has_model) return false;
    memcpy(out, r->model_pos, sizeof r->model_pos);
    return true;
}

const r_look *r_get_look(const R *r) { return &r->look; }
const r_grade *r_get_grade(const R *r) { return &r->grade; }
void r_set_grade(R *r, const r_grade *g) { r->grade = g ? *g : R_GRADE0; }
const r_life *r_get_life(const R *r) { return &r->life; }
void r_set_overlay(R *r, const unsigned char *rgba, int w, int h, float x, float y, float alpha) {
    r->ovw = 0;
    if (!r->uip || w < 1 || h < 1) return;
    if (r->ovt && (w != r->ovtw || h != r->ovth)) { if (!rgba) return; SDL_ReleaseGPUTexture(r->dev, r->ovt); r->ovt = NULL; }
    if (rgba) {
        SDL_GPUTextureCreateInfo ti; SDL_zero(ti);
        ti.type = SDL_GPU_TEXTURETYPE_2D; ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ti.width = (Uint32)w; ti.height = (Uint32)h; ti.layer_count_or_depth = ti.num_levels = 1; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
        if (!r->ovt) r->ovt = SDL_CreateGPUTexture(r->dev, &ti);
        SDL_GPUTransferBufferCreateInfo bi; SDL_zero(bi);
        bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; bi.size = (Uint32)(w * h * 4);
        SDL_GPUTransferBuffer *tb = r->ovt ? SDL_CreateGPUTransferBuffer(r->dev, &bi) : NULL;
        void *map = tb ? SDL_MapGPUTransferBuffer(r->dev, tb, false) : NULL;
        if (map) {
            memcpy(map, rgba, (size_t)w * (size_t)h * 4);
            SDL_UnmapGPUTransferBuffer(r->dev, tb);
            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r->dev);
            SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTextureTransferInfo src; SDL_GPUTextureRegion dst; SDL_zero(src); SDL_zero(dst);
            src.transfer_buffer = tb; src.pixels_per_row = (Uint32)w; src.rows_per_layer = (Uint32)h;
            dst.texture = r->ovt; dst.w = (Uint32)w; dst.h = (Uint32)h; dst.d = 1;
            SDL_UploadToGPUTexture(cp, &src, &dst, true);
            SDL_EndGPUCopyPass(cp);
            SDL_SubmitGPUCommandBuffer(cmd);
        }
        if (tb) SDL_ReleaseGPUTransferBuffer(r->dev, tb);
        r->ovtw = w; r->ovth = h;
        if (!map) return;
    }
    if (!r->ovt) return;
    r->ovw = w; r->ovh = h; r->ovp[0] = x; r->ovp[1] = y; r->ovp[2] = alpha;
}
void r_set_life(R *r, const r_life *q) { r->life = q ? *q : R_LIFE0; }
const r_weather *r_get_weather(const R *r) { return &r->weather; }
void r_set_weather(R *r, const r_weather *w) { r->weather = w ? *w : R_WEATHER0; }
const r_night *r_get_night(const R *r) { return &r->night; }
void r_set_night(R *r, const r_night *n) { r->night = n ? *n : R_NIGHT0; }
const r_water *r_get_water(const R *r) { return &r->water; }
void r_set_water(R *r, const r_water *w) { r->water = w ? *w : R_WATER0; }
const r_clouds *r_get_clouds(const R *r) { return &r->clouds; }
void r_set_clouds(R *r, const r_clouds *c) { r->clouds = c ? *c : R_CLOUDS0; }
const r_veg *r_get_veg(const R *r) { return &r->veg; }
void r_set_veg(R *r, const r_veg *veg) { r->veg = veg ? *veg : R_VEG0; }
void r_set_gpu_cull(R *r, bool on) { r->gc_on = on; }
void r_set_ao_mode(R *r, int mode) { r->ao_mode = mode ? 1 : 0; }
void r_set_rocks(R *r, float density) { r->rk_density = density < 0.0f ? 0.0f : density; }
bool r_gpu_culling(const R *r) { return r->gc_total > 0 && r->gc_on; }

void r_set_look(R *r, const r_look *look) {
    r->look = look ? *look : R_LOOK0;
    r->pr_ok = false;                                                   // (the probes hold the old light)
    r->hist_valid = false;                                              // (the history was painted with the old sky)
}
void r_set_paint(R *r, const char *png, float world_metres) {
    if (r->pwin) { SDL_ReleaseGPUTexture(r->dev, r->pwin); r->pwin = NULL; }      // (one image, or the tiles: not both)
    if (!png) { r__set_paint_pixels(r, NULL, 0, 0); r->paint_world = 0.0f; }
    else {
        int w = 0, h = 0;
        uint8_t *px = geo_load_image(png, &w, &h);
        if (!px) { SDL_Log("gpu2: paint map %s: could not be read", png); return; }
        r__set_paint_pixels(r, px, w, h);
        SDL_free(px);
        r->paint_world = world_metres > 0.0f ? world_metres : geo_terrain_world();
        SDL_Log("gpu2: paint map %s: %d x %d over %.0f m", png, w, h, r->paint_world);
    }
    for (int l = 0; l < VT_LEVELS; l++) r->vt_ok[l] = false;
}
bool r_set_paint_tiles(R *r, const char *dir) {                      // the overview (dir/overview.png, the whole world) plus the tiles around the camera (dir/t_<i>_<j>.png)
    if (r->pwin) { SDL_ReleaseGPUTexture(r->dev, r->pwin); r->pwin = NULL; }
    if (!dir) { r_set_paint(r, NULL, 0.0f); return true; }
    char path[220];
    snprintf(path, sizeof path, "%s/overview.png", dir);
    r_set_paint(r, path, 0.0f);
    if (r->paint_world <= 0.0f) return false;
    snprintf(r->pdir, sizeof r->pdir, "%s", dir);
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    ti.width = ti.height = PW_TILES * PW_PX;
    ti.layer_count_or_depth = 1; ti.num_levels = 1;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    r->pwin = SDL_CreateGPUTexture(r->dev, &ti);
    if (!r->pw_tb) {
        SDL_GPUTransferBufferCreateInfo tbi;
        SDL_zero(tbi);
        tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tbi.size = PW_PER_FRAME * PW_PX * PW_PX * 4;
        r->pw_tb = SDL_CreateGPUTransferBuffer(r->dev, &tbi);
    }
    if (!r->pwin || !r->pw_tb) { SDL_Log("gpu2: could not set up the paint window: %s", SDL_GetError()); if (r->pwin) SDL_ReleaseGPUTexture(r->dev, r->pwin); r->pwin = NULL; return false; }
    for (int i = 0; i < PW_TILES * PW_TILES; i++) r->pw_t[i][0] = r->pw_t[i][1] = -9999;
    SDL_Log("gpu2: paint tiles from %s: a window of %d x %d tiles (%.0f m)", dir, PW_TILES, PW_TILES, (float)(PW_TILES * PW_PX) * 2.0f);
    return true;
}
void r_clear_decals(R *r) { r->ndecal = 0; for (int l = 0; l < VT_LEVELS; l++) r->vt_ok[l] = false; }
bool r_add_decal(R *r, float x, float z, float half_w, float half_l, float angle_deg, const float rgb[3], float opacity, float soft) {
    if (r->ndecal >= 16) return false;
    float a = angle_deg * 3.14159265f / 180.0f, *d = r->decal[r->ndecal++];
    d[0] = x; d[1] = z; d[2] = half_w; d[3] = half_l;
    d[4] = cosf(a); d[5] = sinf(a); d[6] = soft; d[7] = opacity;
    d[8] = rgb[0]; d[9] = rgb[1]; d[10] = rgb[2]; d[11] = 0.0f;
    for (int l = 0; l < VT_LEVELS; l++) r->vt_ok[l] = false;
    return true;
}
void r_get_sun(const R *r, float dir[3]) { memcpy(dir, r->sky_sun, 3 * sizeof(float)); }
void r_set_sun(R *r, float azimuth_deg, float elevation_deg) {
    if (elevation_deg < -88.0f) elevation_deg = -88.0f;
    if (elevation_deg > 88.0f) elevation_deg = 88.0f;
    float az = azimuth_deg * 3.14159265f / 180.0f, el = elevation_deg * 3.14159265f / 180.0f;
    r->sky_sun[0] = -cosf(el) * sinf(az);                                   // (the direction the light goes: away from the sun)
    r->sky_sun[1] = -sinf(el);
    r->sky_sun[2] = -cosf(el) * cosf(az);
}
