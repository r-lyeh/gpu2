// gpu2.h: the renderer's public interface. Plain C11, no SDL types: a host (replay2's rd backend, a demo, a c2 binding) only needs this.
//
//   R *r = r_create(&(r_desc){ .window = sdl_window, .vsync = true });
//   while (running) r_frame(r, &view);          // the planner picks this frame's passes and quality from last frames' timings
//   r_destroy(r);
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct R R;

// materials: each channel of a model's material comes from a color, a texture file, or a function that makes the texture
typedef enum { R_SRC_NONE = 0, R_SRC_COLOR, R_SRC_PATH, R_SRC_FUNC } r_src_kind;
typedef struct r_src {
    r_src_kind kind;
    float color[4];                 // R_SRC_COLOR
    const char *path;               // R_SRC_PATH: a png or jpg file, as the program finds it (not relative to the model)
    uint8_t *(*fn)(int *w, int *h, void *user);     // R_SRC_FUNC: returns w * h RGBA8 pixels allocated with SDL_malloc (the renderer frees them), NULL on failure
    void *user;
} r_src;
static inline r_src r_color(float r, float g, float b, float a) { r_src s = { R_SRC_COLOR, { r, g, b, a }, 0, 0, 0 }; return s; }
static inline r_src r_path(const char *path) { r_src s = { R_SRC_PATH, { 0, 0, 0, 0 }, path, 0, 0 }; return s; }
static inline r_src r_func(uint8_t *(*fn)(int *, int *, void *), void *user) { r_src s = { R_SRC_FUNC, { 0, 0, 0, 0 }, 0, fn, user }; return s; }
typedef struct r_material {         // a source left as { 0 } (R_SRC_NONE) means: no texture, the factor alone
    r_src albedo;                   // color: the base color (linear rgba); texture: sRGB rgb
    r_src normal;                   // texture only (a tangent space normal map, +y up as in glTF); a color is ignored: flat
    r_src mr;                       // color: g = roughness, b = metallic; texture: its green = roughness, blue = metallic (as glTF)
} r_material;

typedef struct r_desc {
    void *window;                   // SDL_Window* (NULL: headless, no swapchain; screenshots still work)
    bool vsync, debug;
    bool fixed_res;                 // never render above base_w x base_h (reproducible screenshots); otherwise the planner raises the resolution, up to 2x each side, when there is spare GPU time
    int base_w, base_h;             // internal resolution at full quality (0: 320 x 240)
    float budget_ms;                // GPU time to stay under (0: 16.6)
    const char *model;              // a .gltf to put on the terrain (NULL: none)
    const char *erosion;            // assets/erosion.bin (tools/erode.c): the built-in land as running water has left it, with woods that grow by it (NULL: as the noise has it)
    const char *heightmap;          // a square grayscale png for the terrain's heights (NULL: assets/heightmap.png when it exists; "none": the built-in noise)
    const char *world;              // what the built-in land is made into: plains, highlands worn by rain, rivers, roads, a farm, a hamlet, fields (NULL: assets/world.txt; "none": the land alone). See src/world.c
} r_desc;

typedef struct r_view {             // NULL view: only the clear
    float view_proj[16];            // column-major, y-up clip space, depth 0..1 (src/mat4.h)
    float cam_pos[3];
    float znear, zfar;              // the projection's planes (the AO pass linearizes the depth with them)
} r_view;

typedef struct r_stats {
    float gpu_ms;                   // the GPU's time for the frame: the timestamp span (SDL 3.5.2+), else submit -> fence (includes queue latency)
    float fence_ms;                 // submit -> fence, always
#define R_PASS_N 9
    float pass_ms[R_PASS_N];        // with timestamps, the GPU time of each kind of pass: VT bake, sun shadow, point shadow, probe capture, probe integrate, main (terrain + props), AO, TAA, upscale
    bool  ts_valid;                 // gpu_ms came from timestamp queries
    float cpu_ms;                   // frame start -> submit
    float fps;
    int   internal_w, internal_h;   // what the planner chose
    int   chunks;                   // terrain chunks drawn last frame
    int   veg_cells;                // vegetation grid cells drawn (instances: most are rejected by the vertex stage)
    int   occluded;                 // quadtree nodes dropped last frame for being behind the ground
    int   prop_tris, prop_tris_full; // the model's triangles drawn in the main pass last frame, and what they would be at full detail
    int   rocks, rock_tris;          // the rocks drawn last frame (scattered and culled by the GPU) and their triangles
    int   quality;                  // 0 = the planner decides, 1..9 = fixed (see r_set_quality)
    float exposure;                 // the eye adaptation's exposure (1: the open ground's, more in the dark)
    float sun_az, sun_el;           // the sun's place in degrees, as r_set_sun takes it
    int   level;                    // 0 = everything dropped .. 100 = everything at the user's ceiling
    int   small;                    // small moving things asked for (leaves, rain...)
} r_stats;

R *r_create(const r_desc *d);       // NULL on failure (SDL_GetError() says why)
void r_destroy(R *r);
bool r_frame(R *r, const r_view *v);
const r_stats *r_get_stats(const R *r);
bool r_set_dial(R *r, const char *name, float x);   // one of the planner's dials, 0..1, while the quality is fixed (tests); false: no such dial, or auto
void r_set_tree_shadows(R *r, bool on);        // the plants' own shapes in their shadow near the camera (default on; off: a soft disc for each crown, as further out)
void r_set_size(R *r, int w, int h);            // draw at w x h inside with every dial at its best, however long a frame takes, and write screenshots at that size (1x); 0, 0: back to the planner's. For pictures: hold the camera for some 40 frames, so that the TAA settles
void r_set_ultra(R *r, bool on);               // as if the GPU had no limit: single blades of grass to 80 m, cards to 400 m, the rocky ground's own shape to 187 m (43), trees as meshes as far as they are seen, their own shadows to 160 m around (40). Seconds a frame on a small GPU: for pictures
// how far the land is drawn in full detail, in metres, while it runs: 43 (what a frame of an integrated GPU affords) .. 187. The rock's own shape reaches that far; with it grow the grass (90 .. 414 m), bushes (110 .. 440),
// trees (480 .. 1100) and the distance at which hills and trees lose their detail. The planner pays for it with the other dials. The rock that is new takes some seconds to be made, the nearest first
void r_set_leaf_map(R *r, bool on);            // light between the trees by a grid of leaves (src/leaf.c): lighter toward the edge of a wood and under its gaps. Off by default
bool r_get_leaf_map(const R *r);
void r_set_range(R *r, float metres);
float r_get_range(const R *r);
bool r_get_ultra(const R *r);
bool r_ultra_ready(const R *r);                // ... once all that has been made
void r_set_accumulate(R *r, bool on);          // time stands still and the frames are averaged, each drawn through another place in its pixels: hold the camera, some 64 frames. Screenshots have edges as smooth then as a path tracer's
void r_set_mirror(R *r, bool on);              // the water shows what the last frame saw around it (default on; off: the land and the woods from the height map alone)
void r_set_ground(R *r, bool on, bool steps);   // the rocky ground near the camera as a distance field (default on; off: the mesh alone). steps: shows how many steps each pixel took
void r_set_sea(R *r, bool on);           // waves that know the shore: they turn toward it, break and leave foam (default on; off: the same waves everywhere, on a mesh)
void r_set_rock_cell(R *r, float metres, bool one);  // how coarse that ground's grid is: 0.32 (default), 0.64 or 1.28 m a cell; the same reach with a quarter or a sixteenth of the memory and the work
int  r_rock_info(const R *r, char *out, int room);   // a line about its grids: size, memory, the time their tiles took
void r_wait_ground(R *r, bool on);       // true: a frame waits until all of that ground in reach is there (tests); false: it comes in as a thread makes it
void r_set_clock(R *r, float fps);       // > 0: the wind, the water, the clouds and the eye adaptation move by 1/fps a frame however long it takes (for tests on a slow machine); 0: real time
void r_set_quality(R *r, int level);     // 0 = auto (the planner moves the dials); 1 = every dial lowest .. 9 = every dial at the user's ceiling
typedef struct r_look {                  // the art direction of the sky (more of the look will move in here): the fog is the horizon colour
    float horizon[3], zenith[3];         // sky colours at full day (the dusk and night dimming is applied on top)
    float zenith_power;                  // how fast the horizon turns into the zenith colour going up (smaller: sooner)
    float glow, glow_power;              // the sun's glow: strength and tightness
    float sun_low[3], sun_high[3];       // the sun's colour times intensity near the horizon and high up (it warms toward the horizon)
    float ambient[3];                    // the sky light on shadowed surfaces, at full day
    float fog_distance;                  // metres until the fog is 63% (1/e)
    // the day curves, over the sun's height (1 overhead, 0 on the horizon, negative below): each smoothstep goes from [0] to [1]
    float day[2];                        // the sun's light fades in
    float warm[2];                       // the sun turns from sun_low to sun_high
    float amb[2], amb_min;               // the ambient light's brightness, and what is left at night
    float sky[2], sky_min;               // the sky's and the fog's brightness, and what is left at night
    float fog_falloff;                   // 1/metres: the fog's density falls off with altitude as exp(-falloff * y) (0: the same at every height; larger: mist in the valleys)
    float haze_tint;                     // 0..1: the far world's blue is extinguished sooner than its red, so it turns bluer (0: grey fog)
    float sun_disc;                      // the sun disc's size (1: the real sun, about a quarter of a degree of radius, 1.4 pixels at 320 x 240; 0: none)
    float snow_line;                     // metres: the snow starts here on the gentler ground and is full 20 m higher (55: the default world; a painted world sets its own)
    float air;                           // 1 (the default): the physical sky (shaders/air.glsl): the sun's height gives the sky, the haze, the sun's and the sky's light their colours; 0: the painted sky of the colours and day curves above
    float haze;                          // the physical sky's haze: 0.02 crystal clear, 0.05 the default, 0.2 milky
    float sun_space[3];                  // the physical sky's sun above the air (rgb times intensity)
    float mist;                          // the air under the trees: how much it glows where the sun comes through the crowns (1/m: 0 none, 0.004 the default, 0.02 a damp morning)
} r_look;
void r_set_paint(R *r, const char *png, float world_metres);    // a painted map over the terrain: a square RGBA .png (rgb: albedo, a: how much replaces the rules) covering world_metres (0: the whole world); NULL removes it
bool r_set_paint_tiles(R *r, const char *dir);    // streamed paint: dir/overview.png (the whole world) and dir/t_<i>_<j>.png (256 x 256 texels of 2 m, counted from the world's corner), the tiles around the camera kept in a 4 km window; NULL removes
void r_clear_decals(R *r);
bool r_add_decal(R *r, float x, float z, float half_w, float half_l, float angle_deg, const float rgb[3], float opacity, float soft_edge_m);   // up to 16: soft-edged rectangles painted into the terrain's material, in order
const r_look *r_get_look(const R *r);
void r_set_look(R *r, const r_look *look);     // NULL: the default look
typedef struct r_veg {                   // vegetation: grass tufts, bushes and trees grow where the terrain's colour is green and the ground is not steep; all of it is made on the GPU around the camera
    bool grass, bushes, trees;           // on / off
    float grass_distance, bush_distance, tree_distance;     // metres: how far each is drawn (the planner shortens them when it must)
    float grass_density, bush_density, tree_density;        // 0..1: the share of the cells that may hold a plant
    float grass_height, tree_size;       // scales: 1 = grass of about half a metre, trees of 6 to 13 m
    float treeline;                      // metres: no trees and bushes above (they thin out over the 8 m below)
    float leaf[2][3];                    // the broadleaf trees' and bushes' colours (linear): each tree picks between the two
    int grass_rings;                     // the grass is made in 1 to 3 rings around the camera, each with its own density: ring i holds ring_blades[i] blades per m2 out to ring_radius[i] metres (a ring fades into the next); grass_distance scales all the radii (it is the last one)
    float ring_blades[3], ring_radius[3];
    int grass_card_ring;                 // from this ring on (1 to 3; 0: none) the grass is made of cards, patches of blades cut out in the pixel stage: far fewer vertices
    int grass_cull_off;                  // 1: no culling of the grass outside the view (to measure what it saves)
    float wind_deg, wind_strength;       // the direction the wind blows toward (degrees, 0 = +x, 90 = +z); 0 still, 1 a breeze, 2 a storm
    float translucency;                  // light through the blades and leaves (they glow against the sun): 0 none, 1 the default, 2 strong
} r_veg;
typedef struct r_clouds {                // a layer of clouds: in the sky (lit by the sun, thinner toward it brighter, hazed toward the horizon) and as moving shadows on the ground
    bool on;
    float coverage;                      // 0..1: how much of the sky (0: none, 1: overcast)
    float scale;                         // metres: the size of the biggest shapes
    float height;                        // metres: the layer's altitude
    float speed;                         // metres a second at no wind; the wind (r_veg.wind_deg and wind_strength) sets the direction and speeds it up
    float shadow;                        // 0..1: how dark the clouds' shadows are on the ground (0: none)
} r_clouds;
typedef struct r_water {                 // a flat sheet of water at one level (lakes and sea: wherever the terrain is lower): waves, Fresnel sky and sun in the surface, colour by depth, foam on the shore
    bool on;
    float level;                         // metres
    float deep[3];                       // the water's own colour (linear)
    float clarity;                       // 1: normal; more: the bottom shows through deeper; less: murky
    float waves;                         // 0 calm .. 2 choppy (the wind, r_veg.wind_deg and wind_strength, sets their direction and size)
    float tide;                          // how far the sea stands over the level just now (m; the lakes have none)
} r_water;
typedef struct r_weather {               // what the weather does now: the state of the world, which the planner never touches
    float fog;                           // 0..1: mist lying in the valleys and on the water (a clear, still night leaves it for the morning)
    float fog_top;                       // metres over the water's level: how high it stands
    float rain;                          // 0..1: rain falling (1: a downpour)
    float wet;                           // 0..1: how wet the ground is: dark, shiny, with puddles in its hollows
    float snow;                          // 0..1: snow falling
    float lying;                         // 0..1: snow lying on whatever faces up
    float autumn;                        // 0..1: 0 summer, 1 the woods in full colour and leaves in the air
    float bare;                          // 0..1: how many of the trees that lose their leaves stand bare (winter: 1, with autumn 1 for the brown grass and fern)
    float ice;                           // 0..1: ice on the lakes: it grows from the shore, 1: right across
    float dew;                           // 0..1: dew on the grass and in the spiders' webs (an early morning after a clear night)
    float frost;                         // 0..1: hoar frost on grass, twigs and leaves after a clear cold night
    float bloom;                         // 0..1: spring: wild cherries, crab apples and hawthorn in blossom, and the young leaves' light green
    float rainbow;                       // 0..1: rain falling somewhere opposite the sun: a rainbow, when the sun is out and lower than 42 degrees
    float torn;                          // 0..1: the mist: 0 a closed sheet, 1 torn banks with gaps between them
} r_weather;
typedef struct r_life {                  // the small things that move, as the game wants them: 0 none, 1 as many as the place, the hour and the weather would have. The planner decides how many of these are drawn
    float leaves, pollen, fireflies, butterflies, birds, insects, pond;      // (birds: bats too, at dusk; insects: bees and butterflies that sit on the flowers, gnats that dance in the last sun; pond: ducks, dragonflies, rings where a fish came up)
} r_life;
typedef struct r_night {                 // the night sky. North is -z; the stars turn with the sun; when the sun is 8 degrees under the horizon the moon becomes the light that casts the shadows
    bool on;
    float day;                           // the moon's age: 0 new, 7.4 first quarter, 14.8 full, 22 last quarter (its place and its phase follow from this and the sun); < 0: no moon
    float stars, milky;                  // how bright the stars and the Milky Way are (1: as from a dark place in the country)
    float meteors;                       // shooting stars a minute
    float moon_size;                     // 1: the real half degree, 2 pixels at 240 lines; the default is 3.5 so that its face can be seen
    float moon_light;                    // how much of a film's moonlight there is (1: enough to see the land)
} r_night;
typedef struct r_grade {                 // the last step, from the scene's light to the picture: a little bloom, exposure, the film's curve, an S-curve, saturation, warm lights against cool shadows, a vignette
    bool on;
    float exposure;                      // 1: as rendered
    float contrast;                      // 0..1: the S-curve's share
    float saturation;                    // 1: as rendered
    float bloom;                         // 0: none
    float vignette;                      // 0: none
    float warmth;                        // 0: neutral, 1: strongly warm lights and cool shadows
    float adapt;                         // the eye adaptation: how many times brighter a dark place may be shown than the open ground (12 the default, 1: a fixed exposure)
    float film;                          // the film: 0 the ACES curve (saturated, hard), 1 AgX (the default: bright colours go pale, as on film)
    float grain;                         // the film's grain: 0 none, 0.018 the default
    float dof;                           // the lens: pixels of blur (of 320) for something 1 m away when it is focused far: 0 none, 1 the default. It focuses by itself on the ground in the middle of the picture
    float shutter;                       // the share of a frame that the shutter is open: what moves is drawn out that much. 0 none, 0.4 the default
    float noise;                         // the sensor's noise: more in the dark, and coloured there. 0 none, 1 the default
} r_grade;
const r_grade *r_get_grade(const R *r);
void r_set_grade(R *r, const r_grade *grade);   // NULL: the defaults
const r_life *r_get_life(const R *r);
void r_set_life(R *r, const r_life *life);      // NULL: the defaults (1 each)
const r_weather *r_get_weather(const R *r);
void r_set_weather(R *r, const r_weather *weather);   // NULL: the defaults (a dry day)
const r_night *r_get_night(const R *r);
void r_set_night(R *r, const r_night *night);   // NULL: the defaults
const r_water *r_get_water(const R *r);
void r_set_water(R *r, const r_water *water);   // NULL: the defaults (off)
const r_clouds *r_get_clouds(const R *r);
void r_set_clouds(R *r, const r_clouds *clouds);   // NULL: the defaults
const r_veg *r_get_veg(const R *r);
void r_set_veg(R *r, const r_veg *veg);        // NULL: the defaults
void r_set_gpu_cull(R *r, bool on);          // the props' clusters culled on the GPU with occlusion (default, when the device has compute), or on the CPU (frustum and cone only)
bool r_gpu_culling(const R *r);             // true: the GPU culls them now
void r_set_ao_mode(R *r, int mode);         // ambient occlusion: 1 GTAO (horizons, the default), 0 the hemisphere samples (the older, the fallback)
void r_set_rocks(R *r, float density);      // rocks scattered over the terrain by the GPU: 0 none, 1 the default, more for more
void r_get_sun(const R *r, float dir[3]);   // the direction the sun's light goes (what r_set_sun made of the angles)
void r_set_sun(R *r, float azimuth_deg, float elevation_deg);   // the sun: azimuth 0 = from +z, 90 = from +x; elevation 0 = horizon, 90 = overhead (clamped to -88..88). Default: 52, 48
void r_set_debug(R *r, int mask);   // 1: AO off, 2: probes off (sky ambient), 4: point-light shadow off, 8: TAA off, 16: show the (blurred) AO, 32: show the raw AO, 64: terrain albedo only, 128: terrain lighting only, 256: the virtual texture alone, 512: the detail modulation alone, 1024: the grass detail layer, 2048: the normal after the bump, 4096: the sun shadow, 8192: n.l, 16384: props at full detail (no LOD), 32768: the model's ground shadow map as the terrain's albedo, 65536: the terrain in one flat colour (timing: what the geometry alone costs), 131072: the detail layers at every distance (timing: no fade), 262144: one detail tap per layer (timing), 524288: terrain occlusion off, 1048576: TAA history in plain colour (no demodulation), 2097152: vegetation off
void r_set_overlay(R *r, const unsigned char *rgba, int w, int h, float x, float y, float alpha);      // a picture over the window, in its own pixels, x and y from the top left; rgba NULL: the last one again; w 0: none. Not in the screenshots
void r_screenshot_meta(R *r, const char *path, const char *meta);   // the same, with the text hidden in the file twice: in the pixels' lowest bits (with checksums of the text and of the picture) and in a tEXt chunk. tools/shotinfo.py reads it
typedef struct r_item { char name[48]; float lo[3], hi[3]; } r_item;    // one piece of the model (a glTF primitive), its bounds in the world
int r_scene_items(const R *r, r_item *out, int max);                    // how many were filled
void r_screenshot(R *r, const char *path);  // the next frame's internal image (2x, nearest) is written to path as a PNG (the folder is created)
bool r_reference(R *r, const char *path, const char *meta, int rays, char *report, size_t report_n);   // a path-traced picture of the last frame's view, on the CPU (it blocks: seconds), as a PNG like r_screenshot's; rays a pixel (0: 64). report: its size and time, and how far the last screenshot from the same camera is from it
bool r_set_material(R *r, const char *name, const r_material *m);   // replaces the glTF material called name (all its primitives); false: no such material, or no room (8 textured materials)
typedef struct r_light { float pos[3], radius; float rgb[3], intensity; float dir[3], cone_deg; float size[2]; int mode; float rate, depth; } r_light;      // a point light: it reaches `radius` metres; rgb times intensity is its colour. With cone_deg > 0 (a half angle, up to 85) it is a spot light that points along dir (any length). With size[0] and size[1] > 0 (metres) it is a rectangular area light that shines along dir (soft light, a lit surface sees its nearest point). mode: 0 steady, 1 flicker (a candle or fire: noise at rate Hz, depth 0..1), 2 pulse (a sine at rate Hz), 3 blink (on and off at rate Hz, depth: how dark the off half is)
int  r_light_add(R *r, const r_light *l);           // after the model's own lights; the id, or -1 when the 16 lights are used (the 4 that matter most cast shadows)
bool r_light_set(R *r, int id, const r_light *l);   // changes a light from r_light_add
bool r_model_pos(const R *r, float out[3]);   // where the model was put (false: no model)
