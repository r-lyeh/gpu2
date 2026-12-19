// terrain.glsl: the ground. terrain.frag draws it as a mesh; terrain_hole.frag as a mesh that leaves out the rocky places near the camera; sdf.frag draws those (#define SDF_HOLE, SDF_MARCH; src/ground.c)
#include "film.glsl"
#include "air.glsl"
#include "canopy.glsl"
// the terrain's pixel shader: the material comes from the virtual texture (a clipmap of 5 levels, src/gpu.c, shaders/vt_bake.frag),
// milestone 3's lighting: metal-rough PBR (GGX, Smith, Schlick) for the sun, a hemisphere ambient with a specular rim, distance fog,
// ACES tone-map. The virtual texture holds the base colour and the sun shadow (roughness comes from the material rules); the detail textures add the fine structure.
#ifdef SDF_MARCH
layout(location = 0) in vec3 v_dir;
vec3 v_n, v_wp, v_view; vec2 v_uv; float v_fog, v_cs; vec4 v_pr;
#else
layout(location = 0) in vec3 v_n;
layout(location = 1) in vec3 v_wp;
layout(location = 2) in vec2 v_uv;
layout(location = 3) in float v_fog;
layout(location = 6) in float v_cs;                                 // the sun's share under the clouds
layout(location = 5) in vec4 v_pr;                      // the probes' light here (rgb) and its weight (w), from the vertex stage
layout(location = 4) in vec3 v_view;
#endif
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;                                    // the albedo (display encoded; fogged toward 1) for the demodulated TAA: colour / this = the light

layout(set = 2, binding = 3) uniform sampler2D s_can;      // the shade of the trees
layout(set = 3, binding = 0) uniform L {                // = LtFrame in src/common.h
    vec4 sun_dir;                                       // where the light goes
    vec4 sun_rgb;
    vec4 ambient_rgb;
    ivec4 counts;
    vec4 sky_h;
    vec4 sky_z;
    vec4 sky_g;
    vec4 air0, air1;                                    // the air (air.glsl)
    vec4 can0, can1;                                    // the canopy map (canopy.glsl)
    vec4 lp[16];
    vec4 lc[16];
    vec4 sh[9];
    vec4 ld[16];
    vec4 la[16];                                         // x, y: half size of an area light, z: 1 when the light is one
    vec4 lm0, lm1;                                      // the leaf map (leaf.glsl)
    vec4 vol;                                           // the volcano: x, z, radius; how much of a moor the land is
    vec4 mouth[4];                                      // the nearest caves' mouths: the middle, half the height (0: none)
} l;

#ifndef SDF_MARCH
layout(set = 2, binding = 5) uniform sampler2D s_land;     // the land (src/ways.c): rg its normal, with mips: a far hill keeps the light and shade of its gullies, whatever its mesh is
#endif
#ifdef SDF_MARCH
#define LAMPS_TEX 6
#else
#define LAMPS_TEX 4
#endif
#define LAMPS_BLOCK 3
#include "lamps.glsl"
#ifdef SDF_MARCH
#define LEAF_TEX 7
#else
#define LEAF_TEX 6
#endif
#include "leaf.glsl"
#include "weather.glsl"
#include "wind.glsl"


// the sky's light on a surface facing n (irradiance / pi, spherical harmonics made on the CPU: lt_sky_sh in src/lightlist.c)
vec3 sh_irr(vec3 n) {
    return max(l.sh[0].rgb + l.sh[1].rgb * n.y + l.sh[2].rgb * n.z + l.sh[3].rgb * n.x + l.sh[4].rgb * (n.x * n.y) + l.sh[5].rgb * (n.y * n.z)
             + l.sh[6].rgb * (3.0 * n.z * n.z - 1.0) + l.sh[7].rgb * (n.x * n.z) + l.sh[8].rgb * (n.x * n.x - n.y * n.y), vec3(0.0));
}

layout(set = 3, binding = 1) uniform Vt { vec4 lv[8]; } vt;     // per level: xy the center, z: 1 / extent (level 5: the whole world; its w: 1 when the world is streamed (level 4 then follows the camera and fades at its edge) + 2 once the model's ground shadow is painted into the material); then the model's bounds in the world: [6] min (w: 1 + its east colour, packed), [7] max (w: its west colour, packed)
layout(set = 2, binding = 0) uniform sampler2DArray s_vt;
layout(set = 2, binding = 2) uniform sampler2DArray s_sky;    // how much of the sky the ground sees (vt_bake.frag, the same levels): the outdoor ambient
layout(set = 2, binding = 1) uniform sampler2DArray s_g;      // the detail: layers grass, rock, sand, snow (rgb: albedo modulation around 0.5, a: height)

#ifdef SDF_MARCH
vec2 g_x, g_y;                                                  // what a pixel covers on the ground (main): the sampler would ask its neighbour, who may see another place
#define PAINT(s, uv, i) textureGrad(s, vec3(uv, float(i)), g_x * vt.lv[i].z, g_y * vt.lv[i].z)
#else
#define PAINT(s, uv, i) texture(s, vec3(uv, float(i)))
#endif
// one level at this fragment: rgba, and in w how far from its edge (1: inside, 0: at the edge)
vec4 level(int i, out float inside, out float shadow) {
    vec2 uv = (v_wp.xz - vt.lv[i].xy) * vt.lv[i].z + 0.5;
    float d = max(abs(uv.x - 0.5), abs(uv.y - 0.5));
    inside = (i == 5 || (i == 4 && mod(vt.lv[5].w, 2.0) < 0.5)) ? 1.0 : 1.0 - smoothstep(0.38, 0.48, d);
    vec4 t = PAINT(s_vt, uv, i);
    shadow = t.a;                                                // (the sun's shadow rides in the alpha)
    if (v_n.y < 0.86) {                                         // (painted from above: down a steep face its texels are long, and the shadow's edge came out as the teeth of a saw. There it is softer)
        float e = 0.9 / float(textureSize(s_vt, 0).x); shadow = 0.2 * (t.a + textureLod(s_vt, vec3(uv + vec2(e, 0.4 * e), float(i)), 0.0).a + textureLod(s_vt, vec3(uv + vec2(-0.4 * e, e), float(i)), 0.0).a + textureLod(s_vt, vec3(uv - vec2(e, 0.4 * e), float(i)), 0.0).a + textureLod(s_vt, vec3(uv - vec2(-0.4 * e, e), float(i)), 0.0).a);
    }
    return t;
}

float sky_level(int i) {                                         // the sky the ground sees, from level i
    vec2 uv = (v_wp.xz - vt.lv[i].xy) * vt.lv[i].z + 0.5;
    return PAINT(s_sky, uv, i).r;
}

float h21(vec2 p) {                                              // an integer hash (a sine of a big number is not precise on every GPU: it shows as blocks)
    uvec2 q = uvec2(ivec2(floor(p + 0.5)));
    uint h = q.x * 374761393u + q.y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffffffu) / 16777216.0;
}
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(h21(i), h21(i + vec2(1, 0)), f.x), mix(h21(i + vec2(0, 1)), h21(i + vec2(1, 1)), f.x), f.y);
}
// value noise from three sides (weights tw): no direction is stretched
float tnoise(vec3 p, vec3 tw, float f) { return tw.x * vnoise(p.zy * f) + tw.y * vnoise(p.xz * f) + tw.z * vnoise(p.xy * f); }
// the same turned by 35 degrees in each plane: where creases are cut out of it (abs(2n - 1)) they follow the noise's own squares, and squares that stand upright look like masonry
float rnoise(vec3 p, vec3 tw, float f) { const mat2 R = mat2(0.819, 0.574, -0.574, 0.819) * f; return tw.x * vnoise(R * p.zy) + tw.y * vnoise(R * p.xz) + tw.z * vnoise(R * p.xy); }

float hf(float i) {                                              // an integer hash of a whole number: 0..1
    uint u = uint(int(i) + 100000) * 747796405u + 2891336453u;
    u = ((u >> ((u >> 28) + 4u)) ^ u) * 277803737u; u = (u >> 22) ^ u;
    return float(u & 0xffffu) / 65536.0;
}
// the texture without a visible repeat: a smooth noise picks, in regions of a few tiles, a random shift of the texture; two neighbouring shifts blend where the noise passes from one to the next
// (a blend of two unrelated copies loses contrast, so it is stretched back around the mid grey the detail textures are made around)
// off by default: it doubles the texture reads of the detail layers (set true to try it)
const bool STOCHASTIC_TILING = false;
vec4 detail_tap(float layer, vec2 p, vec2 dx, vec2 dy, float size, float gs) {
    vec2 uv = p / size, ddx = dx * (gs / size), ddy = dy * (gs / size);
    if (!STOCHASTIC_TILING) return textureGrad(s_g, vec3(uv, layer), ddx, ddy);
    float l = vnoise(p / (size * 4.0)) * 6.0, i = floor(l), f = l - i;
    vec4 a = textureGrad(s_g, vec3(uv + vec2(hf(i), hf(i + 17.0)), layer), ddx, ddy);
    vec4 b = textureGrad(s_g, vec3(uv + vec2(hf(i + 1.0), hf(i + 18.0)), layer), ddx, ddy);
    float w = smoothstep(0.3, 0.7, f);
    return 0.5 + (mix(a, b, w) - 0.5) * inversesqrt(w * w + (1.0 - w) * (1.0 - w));
}

// one detail layer, two taps at unrelated scales and angles so the tiling does not show: rgb: modulation around 1, a: height (0..1)
const mat2 ROT = mat2(0.8, -0.6, 0.6, 0.8);
// (the taps use explicit gradients, so a layer can be skipped where its weight is nil without breaking the mip selection at the branch's edge; gs: extra blur, as a scale of the footprint)
float moss_h_(vec2 c) { vec3 q = fract(vec3(c.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
vec4 detail(float layer, vec2 p, vec2 dx, vec2 dy, float size, float gs) {
    vec4 a = detail_tap(layer, p, dx, dy, size, gs);
    if (l.counts.z == 11 || l.counts.w == 1) return vec4(a.rgb * 2.0, a.a);                          // (one tap per layer: the planner's detail dial, or the timing switch)
    float s2 = size * 0.43;
    vec4 b = detail_tap(layer, ROT * p + 37.0, ROT * dx, ROT * dy, s2, gs);
    return vec4(a.rgb + b.rgb, (a.a + b.a) * 0.5);
}

// bump mapping from a height in metres (Mikkelsen's surface gradient): the normal tilts by the height's slope on the screen, nothing else is needed
vec3 bump(vec3 n, float hh) {
    vec3 dpx = dFdx(v_wp), dpy = dFdy(v_wp);
    float dhx = dFdx(hh), dhy = dFdy(hh);
    vec3 r1 = cross(dpy, n), r2 = cross(n, dpx);
    float det = dot(dpx, r1);
    vec3 g = sign(det) * (dhx * r1 + dhy * r2);
    g /= max(abs(det), 1e-9); float s = length(g); g *= min(1.0, 1.3 / max(s, 1e-6));      // (at the rim of a hill the pixels of a block of four lie metres apart: no slope can be read from them)
    return normalize(n - g);
}

uint whash(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
float wh01(uint x) { return float(whash(x) & 0xffffffu) / 16777216.0; }
uint wih(ivec2 c, uint salt) { return whash(uint(c.x) * 0x9E3779B1u ^ whash(uint(c.y) + salt * 0x85ebca6bu)); }
float wnoise(vec2 p, uint s) {                                  // = vg_vnoise in src/gpu.c
    vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f); ivec2 c = ivec2(i);
    return mix(mix(wh01(wih(c, s)), wh01(wih(c + ivec2(1, 0), s)), f.x), mix(wh01(wih(c + ivec2(0, 1), s)), wh01(wih(c + ivec2(1, 1), s)), f.x), f.y);
}
vec3 sky_to(vec3 d) { return sky_radiance(d, -l.sun_dir.xyz, l.sun_rgb.rgb, l.ambient_rgb.w, l.sky_h, l.sky_z, l.sky_g, l.air0, l.air1); }      // the sky's light from the direction d

#if defined(SDF_HOLE) || defined(SDF_MARCH)
layout(set = 3, binding = 2) uniform S {
    mat4 vp;
    vec4 cam;                                           // xyz, w: the frame's number (the fade's pattern)
    vec4 grid[3];                                       // per grid (src/ground.c, the finest first): x: 1 / its side in metres, y: its lowest layer against the ground, z: 1 / its height, w: a cell
    vec4 size[3];                                       // x: a tile (m), y: how many times the usual cell its cells are, zw: between these distances a pixel goes over to the next grid
    vec4 reach;                                         // where the fade to the mesh starts and ends (m), z: fog density, w: its falloff
    vec4 ring;                                          // x: the grid that is drawn, y: how many there are, z: debug, w: the most steps
    ivec4 win[3];                                       // the first tile (xy), tiles a side (z); w of the first: 1 in the grid of the deep caves (src/ground.c gd_cellar)
    uvec4 on[54];                                       // a bit per tile, 18 of these per grid: there is rock in it
    vec4 cl, cl2;
} sd;
bool tile_on(ivec2 c, int e) {
    ivec2 k = c - sd.win[e].xy;
    if (any(lessThan(k, ivec2(0))) || any(greaterThanEqual(k, ivec2(sd.win[e].z)))) return false;
    int b = k.y * sd.win[e].z + k.x;
    return (sd.on[18 * e + (b >> 7)][(b >> 5) & 3] >> uint(b & 31) & 1u) != 0u;
}
// how far a grid counts for this pixel: the next one goes on from there. Each pixel and frame has its own place for it, so no seam is seen; the mesh's holes go by the same
float hand(int e) { return e + 1 >= int(sd.ring.y) ? sd.reach.y : mix(sd.size[e].z, sd.size[e].w, fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy) + 5.588238 * sd.cam.w, vec2(0.06711056, 0.00583715))))); }
// how much the rock's shape has sunk back into the hill there (near the end of its reach, so that the mesh takes over from the same surface)
float sunk(vec3 p) { return smoothstep(sd.reach.x, sd.reach.y, length(p.xz - sd.cam.xz)); }
#endif
#ifdef SDF_MARCH
layout(set = 2, binding = 4) uniform sampler3D s_sdf;   // r: the distance to the ground (m), g: how much of it is rock. Its columns stand on the ground's own height
layout(set = 2, binding = 5) uniform sampler2D s_base;  // that height, and what 16 bits left out of it
#include "cloud.glsl"
#define RG int(sd.ring.x)
#define CS sd.size[RG].y                                    // (what goes by the size of a cell)
float shift(float a) { return a > 2.0 ? a / 64.0 : 0.0; }   // over a gallery the columns stand lower than the ground (src/ground.c)
float base(vec2 p) { vec4 h = textureLod(s_base, p * sd.grid[RG].x, 0.0); return h.x + h.y + shift(h.a); }
float top(vec2 p) { vec4 h = textureLod(s_base, p * sd.grid[RG].x, 0.0); return h.x + h.y + h.b + shift(h.a); }      // the rock's own surface, seen from above
float f_low;                                                // how far over the lowest layer the last look at the field was (below 0: under all that this grid knows)
vec2 field(vec3 p) {
    vec2 c = p.xz * sd.grid[RG].x;
    vec4 hb = textureLod(s_base, c, 0.0); float up = p.y - hb.x - hb.y, y = (up - sd.grid[RG].y) * sd.grid[RG].z, k = sunk(p); f_low = y;
    vec2 f = textureLod(s_sdf, vec3(c.x, y, c.y), 0.0).rg;
    f.x += max(y - 1.0, 0.0) / sd.grid[RG].z * 0.6;                 // (over the grid: at least that much further)
    return vec2(mix(f.x, (up - shift(hb.a)) * 0.55, k), f.y * (1.0 - k));
}
float n3(vec3 p) { vec3 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f); float k = i.y * 57.0; return mix(vnoise(p.xz + k * vec2(1.7, 2.3)), vnoise(p.xz + (k + 57.0) * vec2(1.7, 2.3)), f.y); }
// what the grid is too coarse for: chips and grain, a few centimetres deep, on the rock only
float h1(float x) { return fract(sin(x * 91.7 + 3.1) * 437.58); }
float fine(vec3 p, float rock, float fp) {
    if (rock < 0.02 || fp > 0.35) return 0.0;
    vec3 q = vec3(p.x, p.y + 0.20 * p.x + 0.09 * p.z, p.z);
    bool close = fp < 0.14;
    if (close) q += 0.22 * (vec3(vnoise(q.zy * 2.7), vnoise(q.xz * 2.7 + 5.0), vnoise(q.xy * 2.7 + 9.0)) - 0.5);      // (or the splits run in smooth loops, like agate)
    float a = n3(q * vec3(0.9, 1.7, 0.9)), c1 = smoothstep(0.0, 0.10, abs(a - 0.5));                    // splits along and across the beds: flat faces between narrow cracks
    float h = ((c1 - 1.0) * 0.10 + smoothstep(0.40, 0.60, a) * 0.07) * (1.0 - smoothstep(0.12, 0.35, fp));
    if (close) {                                                // (all of this is smaller than a pixel further away)
        float b = n3(q * vec3(2.1, 4.2, 2.1) + 9.0), c2 = smoothstep(0.0, 0.14, abs(b - 0.5));
        h += ((c2 - 1.0) * 0.035 + smoothstep(0.38, 0.62, b) * 0.03 + (n3(p * 9.0) - 0.5) * 0.035) * (1.0 - smoothstep(0.05, 0.14, fp));
        if (fp < 0.035) h += (n3(p * 31.0) - 0.5) * 0.014 * (1.0 - smoothstep(0.012, 0.035, fp));        // the grain, finer from near
    }
    return rock * h;
}
// on a cliff (k over 0) the grid holds only the biggest shapes: the beds, blocks and splits between those and the chips are added here
float fine_k(vec3 p, float rock, float fp, float k) {
    float h = fine(p, rock, fp) * (1.0 - 0.35 * k);
    if (k > 0.0 && rock > 0.02) {
        vec3 q = vec3(p.x, p.y + 0.20 * p.x + 0.09 * p.z, p.z) + 1.6 * (vec3(n3(p * 0.45), n3(p * 0.45 + 7.0), n3(p * 0.45 + 13.0)) - 0.5);
        float bed = q.y / 1.35, b0 = floor(bed), e = min(bed - b0, 1.0 - bed + b0), a = n3(vec3(q.x * 0.42 + b0 * 3.7, b0 * 1.3, q.z * 0.42 + b0 * 1.9)), sp = smoothstep(0.0, 0.05, abs(a - 0.5));
        h += rock * k * ((h1(b0) - 0.55) * 0.26 + (step(0.5, a) - 0.5) * 0.16 - 0.16 * exp(-e * 16.0) - 0.12 * (1.0 - sp));
    }
    return h;
}
#endif

float open_sky(vec3 p) { return canopy_sky(s_can, p, l.can0, l.can1); }
// loose stones that lie on the ground: one in some of the cells of a grid, flattened and half sunk. n: how much of the cells have one, f: cells a metre. xy: the slope of its top, z: how much of this pixel it covers,
// w: its colour's chance (negative: its shadow on the ground, and what gathers around its foot)
vec4 stones(vec2 p, float f, float n, float fp, vec2 sun) {
    vec2 q = p * f, i = floor(q); vec4 best = vec4(0.0); float dark = 0.0, px = fp * f;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        vec2 c = i + vec2(x, y); float h = moss_h_(c + f * 7.0); if (h > n) continue;
        float a = moss_h_(c + 31.0), b = moss_h_(c + 57.0), r = mix(0.16, 0.46, b * b) * min(1.0, 0.45 + 2.0 * (n - h) / max(n, 0.01)); vec2 e = q - (c + 0.5 + 0.55 * (vec2(a, moss_h_(c + 77.0)) - 0.5));
        float ca = cos(a * 6.28), sa = sin(a * 6.28); mat2 R = mat2(ca, -sa, sa, ca); vec2 k = R * e; k.y *= 1.0 + 0.7 * a; float an = atan(k.y, k.x), l_ = length(k) / (r * (1.0 + 0.10 * sin(an * 3.0 + b * 9.0) + 0.06 * sin(an * 5.0 + a * 20.0)));
        float cov = 1.0 - smoothstep(1.0 - 0.6 * px / r, 1.0 + 0.6 * px / r, l_);
        if (cov > best.z) best = vec4((k * vec2(1.0, 1.0 + 0.7 * a)) * R / r * smoothstep(0.35, 1.0, l_) * 0.9, cov, 0.02 + 0.98 * moss_h_(c + 91.0));
        vec2 s = R * (e + sun * r * 0.55); s.y *= 1.0 + 0.7 * a; dark = max(dark, (1.0 - smoothstep(0.75, 1.15 + px, length(s) / r)) * 0.75);
        dark = max(dark, (1.0 - smoothstep(1.0, 1.25 + px, l_)) * 0.45);
    }
    if (best.z < 0.01) return vec4(0.0, 0.0, 0.0, -dark);
    best.w = max(best.w, 0.02); return best;
}
#ifdef SDF_HOLE
// (the rocky places are left out by their depth, as far as can be, and not with `discard`: in a shader that has one, a pixel's neighbours are not to be trusted on every GPU, and the light takes differences between them. It drew dashed lines along the triangles' edges)
void ground();
void main() {
    float d = length(v_wp.xz - sd.cam.xz); int e = sd.ring.y < 1.5 || d < hand(0) ? 0 : sd.ring.y < 2.5 || d < hand(1) ? 1 : 2; bool gone = d < sd.reach.y && tile_on(ivec2(floor(v_wp.xz / sd.size[e].x)), e);
    if (gone) { o_col = vec4(0.0); o_alb = vec4(0.0, 0.0, 0.0, 1.0); }      // (alpha 1: where the sky is seen through an arch, nothing covers it)
     else ground();
    gl_FragDepth = gone ? 1.0 : gl_FragCoord.z;
}
void ground() {
#else
void main() {
#endif
    o_alb = vec4(1.0);
#ifdef SDF_MARCH
    vec3 rd = normalize(v_dir), ro = sd.cam.xyz, ir = 1.0 / (rd + vec3(equal(rd, vec3(0.0))) * 1e-6);
    vec3 rx = dFdx(rd), ry = dFdy(rd);
    const float TILE = sd.size[RG].x, flat_ = 1.0 / max(length(rd.xz), 1e-3);
    float t = RG > 0 ? max(hand(RG - 1) * flat_, 0.3) : 0.3, te = min((hand(RG) + 0.4) * flat_, 1600.0), px = length(rx) + 1e-5, rock = 0.0;
    bool hit = false, inside = RG == 0 && tile_on(ivec2(floor(ro.xz / TILE)), RG) && field(ro).x < 0.05, fresh = true, begin = RG > 0; // (inside: the camera is in a rock; fresh: the ray has just come into a tile with rock)
    int st = 0;
    const int most = int(sd.ring.w);
    for (; st < most && t < te; st++) {
        vec3 p = ro + rd * t;
        ivec2 c = ivec2(floor(p.xz / TILE));
        if (!tile_on(c, RG)) { begin = false;                                      // plain ground here, the mesh's: on to the tile's end
            if (!fresh) { vec2 q = field(p); if (q.x < 0.12 * CS && (sd.win[0].w == 0 || p.y < base(p.xz) - (length(rd.xz) * t < sd.size[0].z ? 9.4 : 0.3))) { hit = true; rock = q.y; break; } }      // (out of a tile just over its ground: the mesh next door may be a little higher)
            vec2 b = (vec2(c) + step(vec2(0.0), rd.xz)) * TILE, k = (b - ro.xz) * ir.xz;
            t = max(min(k.x, k.y), t) + 0.01;
            fresh = true;
            continue;
        }
        vec2 q = field(p);
        float d = q.x; if (f_low < 0.0 && sd.win[0].w == 0) { if (rd.y < 0.02) break; fresh = true; inside = false; t += clamp(-f_low / sd.grid[RG].z / rd.y, 0.05, 2.5); continue; }                  // (a shaft or a gallery that goes on deeper than the hill's columns: the grid of the deep caves has the rest)
        if (d < 0.0 && begin) { hit = true; rock = q.y; break; }      // (the finer grid's rock was a little lower here)
        begin = false;
        if (sd.win[0].w == 1) { float o_ = p.y - base(p.xz) + (length(rd.xz) * t < sd.size[0].z ? 9.4 : 0.3); if (o_ > 0.0) { fresh = true; t += clamp(o_ * 0.6, 0.3, 8.0); continue; } }      // (over the hill the walls that this grid has are not real; and down to 9.4 m under it the hill's own grid has the cave as well, and finer, as far as that one reaches)
        if (d < 0.0 && fresh && sd.win[0].w == 1) { t += max(-d * 0.9, 0.3); continue; }      // (the deep caves' grid knows nothing of the air outside the hill: on through the rock until there is a hollow)
        if (d < 0.0 && fresh) {
            if (!inside && d > -0.5 * CS) { hit = true; rock = q.y; break; }        // (just under the ground at the tile's edge: the mesh next door is a few centimetres lower. A gap showed there as a dark line)
            if (!inside || t > 8.0) discard;                    // (deep under it: the mesh is in front)
            t += max(-d, 0.1); continue;                        // (out of the rock first)
        }
        inside = false;
        fresh = false;
        if (d < 0.35 * px * t + 0.002 + 0.098 * min(q.y * 8.0, 1.0)) { hit = true; rock = q.y; break; }      // (the detail reaches 8 cm out of the grid's surface)
        vec2 b = (vec2(c) + step(vec2(0.0), rd.xz)) * TILE, k = (b - ro.xz) * ir.xz;      // (no further than just into the next tile: from high up a step would jump over it, into one that is not made yet and still holds another place's hill)
        t += min(max(d * 0.92, max(st * 3 > most * 2 ? 0.30 : 0.010, 0.10 * px * t)), max(min(k.x, k.y) - t, 0.0) + 0.02);
    }
    if (!hit && st >= most && t < te) { vec2 q = field(ro + rd * t); if (tile_on(ivec2(floor((ro.xz + rd.xz * t) / TILE)), RG)) { hit = true; rock = q.y; } }      // (a ray that has crept along the rock until its steps were used up: better rock than a hole)
    if (!hit && RG + 1 < int(sd.ring.y) && t >= te) {           // out of this grid just under its hill, and the next grid has no rock there: nobody else would draw it
        vec3 p = ro + rd * te; ivec2 c = ivec2(floor(p.xz / TILE));
        if (tile_on(c, RG) && !tile_on(ivec2(floor(p.xz / sd.size[RG + 1].x)), RG + 1) && p.y < base(p.xz) + 0.05) { hit = true; t = te; rock = field(p).y; }
    }
    float dt = 0.0, cliff = 0.0;                                // (a cliff's grid holds only the big shapes: the pixels add more)
    if (hit && rock > 0.02) { vec3 p = ro + rd * t; cliff = smoothstep(1.0, 2.2, length(vec2(base(p.xz + vec2(1.0, 0.0)) - base(p.xz - vec2(1.0, 0.0)), base(p.xz + vec2(0.0, 1.0)) - base(p.xz - vec2(0.0, 1.0)))) * 0.5); }
    if (hit) for (int i = 0; i < 5; i++) {                      // the last centimetres: the detail, which is worked out only here (it costs more than all the steps before), and right onto the surface
        vec3 p = ro + rd * t;                                   // (rays that stop at uneven depths tilt the bumps, which are taken from pixel to pixel: threads of light under a low sun)
        vec2 q = field(p);
        rock = q.y; dt = q.x - fine_k(p, rock, px * t, cliff);
        if (abs(dt) < 0.002) break;
        t += clamp(dt * (rock > 0.02 ? 0.9 : 1.2), -0.12, 0.15);
    }
    if (sd.ring.z > 0.5) { o_col = vec4(vec3(float(st) / 110.0), 1.0); gl_FragDepth = gl_FragCoord.z; return; }
    v_wp = ro + rd * t;
    if (!hit) discard;
    float fpx = px * t; vec2 e = vec2(1.0, -1.0) * max(fpx * 0.6, 0.012), E = vec2(1.0, -1.0) * 0.28 * CS;
    v_n = normalize(E.xyy * field(v_wp + E.xyy).x + E.yyx * field(v_wp + E.yyx).x + E.yxy * field(v_wp + E.yxy).x + E.xxx * field(v_wp + E.xxx).x);
    if (rock > 0.02 && fpx < 0.35) { vec3 g = e.xyy * fine_k(v_wp + e.xyy, rock, fpx, cliff) + e.yyx * fine_k(v_wp + e.yyx, rock, fpx, cliff) + e.yxy * fine_k(v_wp + e.yxy, rock, fpx, cliff) + e.xxx * fine_k(v_wp + e.xxx, rock, fpx, cliff); g /= 4.0 * e.x * e.x; v_n = normalize(v_n - (g - v_n * dot(g, v_n)) * mix(0.8, 0.42, smoothstep(0.8, 2.6, top(v_wp.xz) - v_wp.y - 0.5))); }
    if (rock < 0.12) {                                          // where there is no rock: the mesh's own normal (terrain.vert: the slope over 2 m to each side), so that the light does not change at a tile's edge
        vec4 h = vec4(base(v_wp.xz + vec2(2.0, 0.0)), base(v_wp.xz - vec2(2.0, 0.0)), base(v_wp.xz + vec2(0.0, 2.0)), base(v_wp.xz - vec2(0.0, 2.0)));
        v_n = normalize(mix(normalize(vec3(h.y - h.x, 4.0, h.w - h.z)), v_n, smoothstep(0.0, 0.12, rock)));
    }
    v_view = ro - v_wp; v_pr = vec4(0.0); v_uv = v_wp.xz / 32.0; v_cs = cloud_shadow(v_wp, sd.cl, sd.cl2);
    { float len = length(v_view), a = sd.reach.w * (v_wp.y - ro.y), k = exp(-sd.reach.w * ro.y); v_fog = 1.0 - exp(-len * sd.reach.z * (abs(a) < 1e-3 ? k : k * (1.0 - exp(-a)) / a)); }
    vec4 cp = sd.vp * vec4(v_wp + rd * (sd.win[0].w == 1 && v_wp.y > base(v_wp.xz) - 9.6 ? 0.2 : 0.0), 1.0); gl_FragDepth = cp.z / cp.w;      // (where the hill's own grid has the gallery too, that one is seen)
    // the sun's shadow and the hollows' shade, from the same field
    float sun = 1.0, hol = 0.0; vec3 Ls = -l.sun_dir.xyz, sp = v_wp + v_n * 0.26 * CS;
    if (dot(v_n, Ls) > 0.0) {
        float s = 0.12 * CS;
        const int far_ = sd.win[0].w == 1 ? 26 : 12;
        for (int i = 0; i < far_; i++) {
            float d = field(sp + Ls * s).x;
            sun = min(sun, 0.5 + 0.5 * d * 22.0 / s);
            if (sun <= 0.0 || s > 14.0 * CS) break;
            s += clamp(d, 0.14 * CS, 3.0 * CS);
        }
        sun = smoothstep(0.0, 1.0, clamp(sun, 0.0, 1.0));
        if (sd.win[0].w == 1) { vec3 q = sp + Ls * s; if (q.y < base(q.xz) - 1.5) sun = 0.0; }      // (its way ended under the roof)
    }
    for (int i = 1; i <= 3; i++) { float s = 0.24 * CS * float(i * i); hol += max(s - field(v_wp + v_n * s).x, 0.0) / s * 0.32; }
    hol = clamp(1.0 - hol, 0.0, 1.0); hol = 0.16 + 0.84 * hol * hol;
    float hol_ = hol, deep = smoothstep(0.8, 2.6, top(v_wp.xz) - v_wp.y - 0.5);
    if (deep > 0.0 && dot(v_n, Ls) <= 0.0) sun = mix(sun, 0.0, deep);      // (a bump may look at the sun where its wall does not)
    if (deep > 0.0) {                                           // under a roof of rock: as much of the sky as comes in through the mouths. A few feelers along the rock's inside, the ones that get out from under it count
        float seen = 0.0, all_ = 0.0;
        for (int i = 0; i < 8; i++) {
            float a = 0.785398 * float(i) + 0.3; vec3 d = normalize(vec3(cos(a), i % 2 == 0 ? 0.16 : sd.win[0].w == 1 || i % 4 == 1 ? 2.0 : 0.5, sin(a)) + 0.35 * v_n); float w = max(dot(d, v_n) * 0.8 + 0.35, 0.0), s = 0.4, wide = 1.0; all_ += w;
            for (int j = 0; j < 9; j++) { vec3 q = v_wp + v_n * 0.3 + d * s; float f = field(q).x; if (f_low < 0.0 && sd.win[0].w == 0) { wide *= 0.25; break; } wide = min(wide, max(f, 0.0) / (0.10 * s + 0.12)); if (f < 0.02) { wide = 0.0; break; } if (top(q.xz) < q.y) break; s += clamp(f, 0.35, 2.6 * CS); if (j == 8) wide *= 0.25; }
            seen += w * wide / (1.0 + 0.012 * s * s);
        }
        hol *= mix(1.0, 0.035 + 0.965 * seen / max(all_, 0.1), deep);
    }
#else
    const float rock = 0.0, sun = 1.0, hol = 1.0;
#endif
    if (l.counts.z == 9) { o_col = vec4(0.5, 0.5, 0.5, 1.0); return; }        // debug view: a flat colour (what the geometry alone costs)
    vec3 n = normalize(v_n);
#ifndef SDF_MARCH
    if (vt.lv[0].w > 0.5) { vec2 k = (texture(s_land, v_wp.xz / 4096.0 + 0.5).rg - 0.50196) * 2.0079; n = normalize(vec3(k.x, sqrt(max(1.0 - dot(k, k), 0.02)), k.y)); }
#endif
    // the level from the footprint of a pixel on the ground (0.5 m texels at level 0, doubling), blended with the next one
    // (the narrow side of the pixel's footprint picks the level, so a grazing view of the ground is not smeared: the anisotropic sampler covers the long side, up to 4 to 1)
#ifdef SDF_MARCH
    // (a pixel's neighbour may belong to another grid, or to none: what lies between the two says nothing about this one's size on the ground. The ray itself does: where the next ones meet the same plane)
    float rn = min(dot(rd, n), -0.06); vec3 WX = rx * t - rd * (dot(rx, n) * t / rn), WY = ry * t - rd * (dot(ry, n) * t / rn); g_x = WX.xz; g_y = WY.xz;
#else
    vec3 WX = dFdx(v_wp), WY = dFdy(v_wp);
#endif
    float fa = length(WX.xz), fb = length(WY.xz);
    float fp = max(min(fa, fb), max(fa, fb) * 0.25);
    float lod = clamp(log2(max(fp, 1e-3) * float(textureSize(s_vt, 0).x) / 256.0), 0.0, 5.0);
    int i0 = int(floor(lod));
    float f = lod - float(i0), in0, in1, s0, s1;
    vec4 m0 = level(i0, in0, s0), m1 = level(min(i0 + 1, 5), in1, s1);
    if (in1 < 0.999 && min(i0 + 1, 5) < 5) {                                    // the next level does not cover this point: a steep face far away picks a fine level by its narrow footprint, but its distance is past that level's window (and the next one's), and the clamped edge texel smeared down the face as stripes. Go up the levels until one covers it (the whole-world level always does)
        vec4 acc = m1 * in1;
        float rem = 1.0 - in1;
        for (int k = min(i0 + 2, 5); k <= 5 && rem > 0.001; k++) {
            float ik, sk;
            vec4 tk = level(k, ik, sk);
            float w = k == 5 ? rem : rem * ik;
            acc += tk * w;
            rem -= w;
        }
        m1 = acc;
        s1 = m1.a;
    }
    float wf = (1.0 - f) * in0;
    vec4 m = mix(m1, m0, wf);
    float skyv = mix(in1 < 0.999 ? sky_level(5) : sky_level(min(i0 + 1, 5)), sky_level(i0), wf);
    float shade = canopy_sun_fine(s_can, v_wp + shade_sway(v_wp.xz, l.sun_rgb.w, WIND.xy, WIND.z), l.can0, l.can1, true), sh = mix(s1, s0, wf) * v_cs * shade * sun;
    if (l.counts.z == 7) { o_col = vec4(vec3(clamp((sh - 0.5) * 2.0, 0.0, 1.0)), 1.0); return; }                            // debug view: the sun shadow, stretched
    vec3 alb = m.rgb;
    if (l.counts.z == 3) { o_col = vec4(pow(clamp(m.rgb, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0); return; }      // debug view: the virtual texture's albedo alone
    if (l.counts.z == 5) { o_col = vec4(texture(s_g, vec3(v_wp.xz * 0.5, 0.0)).rgb, 1.0); return; }       // debug view: the grass layer, filtered, 2 m per repeat (0.5 grey expected)
    // the fine structure: the same rules as the bake (height and slope pick the material), each material's detail texture modulates the base colour and bumps the normal.
    // rock is sampled from three sides (triplanar), the others from above
    float y = v_wp.y, slope = 1.0 - n.y;
    float s_gr = smoothstep(-4.0, 6.0, y), s_rk = max(smoothstep(0.18, 0.40, slope), rock);
    float s_sn = smoothstep(l.sky_h.w, l.sky_h.w + 20.0, y) * (1.0 - smoothstep(0.25, 0.5, slope));
    float ash = l.vol.z > 0.0 ? 1.0 - smoothstep(0.74, 0.90, distance(v_wp.xz, l.vol.xy) / l.vol.z) : 0.0; s_sn *= 1.0 - ash;      // (warm ground)
    float s_ly = 0.0;
    if (LYING > 0.0) { s_ly = (smoothstep(1.02 - LYING * 1.05, 1.22 - LYING * 1.05, 0.55 * vnoise(v_wp.xz * 0.35) + 0.45 * vnoise(v_wp.xz * 1.9) + 0.25 * open_sky(v_wp)) * (1.0 - smoothstep(0.22, 0.45, slope)) * smoothstep(0.1, 0.8, y - WATER_Y + FROZEN)); s_sn = max(s_sn, s_ly); }      // (it comes in patches, last under the trees)
    float w_rock = s_rk * (1.0 - s_sn), w_snow = s_sn;
    float w_grass = (1.0 - s_rk) * (1.0 - s_sn) * s_gr, w_sand = (1.0 - s_rk) * (1.0 - s_sn) * (1.0 - s_gr);
    vec3 tw = pow(abs(n), vec3(4.0)); tw /= tw.x + tw.y + tw.z;
    vec3 wx = WX, wy = WY;
    // steep faces: the virtual texture is painted from above, so a cliff takes one texel's colour all the way down (vertical bands). There the colour comes from the same rules as the bake, from the pixel's own normal and height,
    // with noise from three sides instead (the sizes fade with the pixel's footprint)
    // (the steepness the projection really stretches over: the geometry's own, since a coarse chunk's smooth normals say less than its triangles do)
    float slope_g = 1.0 - abs(normalize(cross(WX, WY)).y);
    float steep = max(smoothstep(0.12, 0.34, max(slope, slope_g)), rock), rock_h = 0.0;
    if (steep > 0.001) {
        float fb = 1.0 - smoothstep(0.3, 1.0, fp), fm = 1.0 - smoothstep(1.2, 4.0, fp);
        float nb = tnoise(v_wp, tw, 0.025), nm = mix(0.5, tnoise(v_wp + 11.0, tw, 0.17), fm), nf = mix(0.5, tnoise(v_wp + 29.0, tw, 0.7), fb);
        // crags: ridges and gullies of several sizes, longer down the slope than across it, with a faint lie of the beds; darker in the hollows, pale and worn on the edges
        vec3 sp = vec3(v_wp.x, v_wp.y * 0.45, v_wp.z) + (tnoise(v_wp + 3.0, tw, 0.045) - 0.5) * vec3(26.0, 8.0, 26.0);
        // (creases where the noise crosses its middle: plates of rock with dark, wandering cracks between them)
        float r1 = clamp(abs(2.0 * rnoise(sp + (nm - 0.5) * vec3(9.0, 5.0, -9.0), tw, 0.085) - 1.0) * 3.2, 0.0, 1.0), r2 = clamp(abs(2.0 * rnoise(sp + 17.0 + (vec3(nm, nf, nm) - 0.5) * vec3(11.0, 4.0, -11.0), tw, 0.24) - 1.0) * 3.0, 0.0, 1.0), r3 = clamp(abs(2.0 * rnoise(v_wp + 5.0 + (vec3(nf, nm, nf) - 0.5) * vec3(3.0, 5.0, -3.0), tw, 0.75) - 1.0) * 2.8, 0.0, 1.0);
        float crag = r1 * 0.42 + mix(0.7, r2, fm) * 0.34 + mix(0.7, r3, fb) * 0.24;
        float bed = vnoise(vec2((v_wp.y + (nb - 0.5) * 14.0 + v_wp.x * 0.10) * 0.55, nb * 3.0 + 8.0));
        float hollow = smoothstep(0.25, 0.80, crag);
        vec3 c_rock = mix(vec3(0.195, 0.182, 0.166), vec3(0.235, 0.198, 0.158), nb) * mix(0.95, 0.46 + 0.72 * hollow, 0.35 + 0.65 * smoothstep(0.35, 0.65, tnoise(v_wp + 41.0, tw, 0.06))) * (0.78 + 0.44 * nf) * (0.84 + 0.32 * bed) * (0.9 + 0.35 * smoothstep(0.86, 1.0, crag));
        c_rock = mix(c_rock, vec3(0.13, 0.14, 0.075), smoothstep(0.55, 0.75, nm * 0.5 + nb * 0.6) * 0.45 * fm * (1.0 - smoothstep(40.0, 60.0, y)));      // (lichen and moss)
        // the relief for the bump: its slope is taken from one pixel to the next, in blocks of 2 x 2, so a crack narrower than a few pixels would light up as bricks. Each size leaves before that (its colour stays)
        float f3 = max(length(wx), length(wy));
        // (measured from its own middle, and brought in by the smooth slope: or the place where rock begins is a step in it, which shows on even ground as a row of dots)
        // the same beds as the near rock has (src/ground.c), the thick ones: each leans out over the next and shades it, cut by upright joints; and gullies down the face. They are what is left of a rock wall from further off
        float far_h = 0.0, led = 1.0; {
            float bx = v_wp.y + 0.20 * v_wp.x + 0.09 * v_wp.z + (nb - 0.5) * 16.0 + (nm - 0.5) * 1.6, ax = v_wp.x * 0.8 - v_wp.z * 0.6 + (nm - 0.5) * 7.0, wb = max(abs(dFdx(bx)), abs(dFdy(bx))), wa = max(abs(dFdx(ax)), abs(dFdy(ax)));
            float fq = ax / 23.0 + (tnoise(v_wp + 90.0, tw, 0.05) - 0.5) * 1.6, fc = floor(fq); bx += (hf(fc + 5000.0) - 0.5) * 11.0 + 2.4 * sin(bx * 0.23) + 0.7 * sin(bx * 0.71 + 2.0);      // (faults: from one block to the next the beds do not go on; and no two are as thick)
            float jd = min(fract(fq), 1.0 - fract(fq)); { led *= 1.0 - 0.40 * (1.0 - smoothstep(0.0, 0.025 + wa / 23.0, jd)) * (1.0 - smoothstep(1.5, 5.0, wa)); }
            float amt = mix(0.30, 1.0, smoothstep(0.36, 0.60, tnoise(v_wp + 71.0, tw, 0.014)));
            for (int k = 0; k < 2; k++) {
                float P = k == 0 ? 10.5 : 3.3, row = floor(bx / P), w = amt * (1.0 - smoothstep(0.14, 0.42, wb / P)) * smoothstep(0.05, 0.65, hf(row + fc * 31.0 + float(k) * 77.0)) * smoothstep(0.24, 0.50, 0.5 * nm + 0.5 * tnoise(v_wp + float(k) * 50.0, tw, 0.075)), q = ax / (P * 1.7) + hf(row + float(k) * 300.0) * 3.0, jf = fract(q), lift = hf(floor(q) + row * 7.0 + 90.0);
                float f = fract(bx / P), cr = (1.0 - smoothstep(0.0, 0.05 + wa / P, min(jf, 1.0 - jf))) * (1.0 - smoothstep(0.2, 0.6, wa / P));
                led *= (1.0 - w * (0.30 + 0.45 * lift) * (1.0 - smoothstep(0.03, 0.30, f))) * (1.0 + w * 0.22 * smoothstep(0.72, 0.95, f)) * (1.0 - 0.30 * w * cr) * (1.0 + w * 0.22 * (lift - 0.5));
                far_h += w * P * 0.10 * (0.5 - 0.5 * cos(6.2832 * f * (0.35 + 0.65 * f))) * smoothstep(0.0, 0.10, jd);      // (without steps: a slope is read from one pixel to the next, and a step there is a black dot)
            }
            float gl = abs(2.0 * rnoise(vec3(v_wp.x, v_wp.y * 0.22, v_wp.z) + (nb - 0.5) * vec3(40.0, 0.0, 40.0), tw, 0.040) - 1.0), gw = 1.0 - smoothstep(1.4, 4.5, f3); gl = smoothstep(0.0, 0.42, gl);
            led *= mix(1.0, 0.78 + 0.26 * gl, gw); far_h += (gl - 0.8) * 2.6 * gw;
        }
        c_rock *= led;
        rock_h = (far_h * smoothstep(0.02, 0.10, fp) + (r1 - 0.8) * 0.62 * (1.0 - smoothstep(0.60, 1.8, f3)) + (r2 - 0.8) * 0.37 * (1.0 - smoothstep(0.20, 0.60, f3)) + (r3 - 0.8) * 0.26 * (1.0 - smoothstep(0.04, 0.16, f3)) + (nf - 0.5) * 0.25 * (1.0 - smoothstep(0.12, 0.35, f3)) + (nm - 0.5) * 0.9 * (1.0 - smoothstep(0.8, 2.2, f3))) * max(smoothstep(0.12, 0.34, slope), rock);
        vec3 c_snow = vec3(0.88, 0.90, 0.93) * (0.92 + 0.12 * nm);
        vec3 c_grass = mix(vec3(0.060, 0.098, 0.028), vec3(0.125, 0.130, 0.044), nb) * (0.78 + 0.44 * nm);
        if (l.sky_h.w > 300.0) c_grass = mix(vec3(0.17, 0.15, 0.065), vec3(0.24, 0.20, 0.08), nb) * (0.78 + 0.44 * nm);      // a painted world (its snow line is out of reach: tools/scotland.py): the steep grass is the moor's straw, not green (the painted colour itself is not used here: it is stretched down the slope, which shows as stripes)
        c_grass = mix(c_grass, m.rgb * (0.78 + 0.44 * nm), l.vol.w);
        vec3 c_sand = vec3(0.40, 0.34, 0.22) * (0.85 + 0.3 * nm);
        float mossy = smoothstep(0.80, 0.93, n.y + (nf - 0.5) * 0.35) * smoothstep(0.35, 0.6, nm + 0.1);
        float rk2 = max(smoothstep(0.16, 0.42, slope + (nm - 0.5) * 0.26 + (nf - 0.5) * 0.20), rock) * (1.0 - 0.75 * mossy * rock), wr2 = rk2 * (1.0 - s_sn), wg2 = (1.0 - rk2) * (1.0 - s_sn) * s_gr, ws2 = (1.0 - rk2) * (1.0 - s_sn) * (1.0 - s_gr);      // (grass and rock meet in ledges and tufts, not in a soft blur)
        float scrub = smoothstep(0.52, 0.70, nm * 0.6 + nf * 0.4) * fm;
        c_grass = mix(c_grass, vec3(0.046, 0.058, 0.022), scrub * 0.65);
        float sn2 = mix(s_sn, smoothstep(0.32, 0.68, s_sn + ((nf - 0.5) * 0.70 + (nm - 0.5) * 0.45 + (led - 1.0) * 0.45) * smoothstep(0.0, 0.12, s_sn) * (1.0 - smoothstep(0.88, 1.0, s_sn))), 1.0 - rock);      // (snow ends in patches and on ledges, not in a mist)
        wr2 = rk2 * (1.0 - sn2); wg2 = (1.0 - rk2) * (1.0 - sn2) * s_gr; ws2 = (1.0 - rk2) * (1.0 - sn2) * (1.0 - s_gr);
        vec3 proc = (wr2 * c_rock + sn2 * c_snow + wg2 * c_grass + ws2 * c_sand) / max(wr2 + sn2 + wg2 + ws2, 1e-3);
        if (ash > 0.0) proc = mix(proc, m.rgb * mix(1.0, led, rk2) * (0.75 + 0.5 * nf), ash);
        alb = mix(alb, proc, steep);
    }
    // old leaves and needles under the trees: flecks a few centimetres wide, some still tan, most dark (the bake's texels are half a metre)
    float lit_ = smoothstep(1.18, 1.42, m.r / max(m.g, 1e-3)) * (1.0 - s_rk) * (1.0 - smoothstep(0.05, 0.22, fp));
    if (lit_ > 0.01 && l.sky_h.w < 300.0) {
        float fl = max(fa, fb), a = mix(vnoise(v_wp.xz * 13.0), 0.5, smoothstep(0.05, 0.17, fl)), b = mix(vnoise(v_wp.xz * 6.1 + 31.7), 0.5, smoothstep(0.12, 0.36, fl)), c = mix(vnoise(v_wp.xz * 21.0 + 7.1), 0.62, smoothstep(0.035, 0.11, fl));      // (each size goes before it is finer than a pixel, by the long side of what the pixel covers)
        vec3 lf = alb * (0.42 + 1.05 * a * (0.6 + 0.8 * b));
        lf = mix(lf, vec3(0.20, 0.125, 0.060) * (0.6 + 0.7 * a), smoothstep(0.66, 0.78, c) * 0.8);
        alb = mix(alb, lf, lit_);
    }
    // the woods past the last tree that is drawn: their colour, a rough dark green, on the ground itself
    float wfar = smoothstep(l.can1.w > 0.0 ? 330.0 : 1e8, 470.0, length(v_view)) * smoothstep(0.5, 3.0, y) * (1.0 - smoothstep(42.0, 50.0, y)) * (1.0 - smoothstep(0.22, 0.34, slope));
    wfar *= 1.0 - smoothstep(0.60, 0.72, alb.b / max(alb.g, 1e-4));                  // (not on ash, nor on heather)
    if (wfar > 0.01 && l.sky_h.w < 300.0) {
        float wd = 0.7 * wnoise(v_wp.xz * 0.0065, 7u) + 0.3 * wnoise(v_wp.xz * 0.021, 17u), tr = vnoise(v_wp.xz * 0.16);
        wd = smoothstep(0.50, 0.57, wd + (tr - 0.5) * 0.05);
        alb = mix(alb, vec3(0.030, 0.044, 0.016) * (0.55 + 0.9 * tr), wd * wfar);
    }
    const vec4 NONE = vec4(1.0, 1.0, 1.0, 0.5);                                  // (no modulation, mid height)
    float dw = 1.0 - smoothstep(2.5, 3.8, lod);                                  // (past ~4 m per pixel the detail textures are averaged away by their mips anyway: no taps, and the cost goes)
    if (l.counts.z == 10) dw = 1.0;                                              // (the timing switch: the detail taps everywhere, as before the fade)
    bool dtl = dw > 0.001;
    vec4 dg = dtl && w_grass > 0.01 ? detail(0.0, v_wp.xz, wx.xz, wy.xz, 1.6, 1.0) : NONE;
    vec4 ds = dtl && w_sand > 0.01 ? detail(2.0, v_wp.xz, wx.xz, wy.xz, 1.2, 1.0) : NONE;
    vec4 dn = dtl && w_snow > 0.01 ? detail(3.0, v_wp.xz, wx.xz, wy.xz, 2.5, 1.0) : NONE;
    vec4 dr = NONE;
    if (dtl && w_rock > 0.01) {                                                         // triplanar, each side only where it counts
        dr = vec4(0.0);
        if (tw.y > 0.02) dr += tw.y * detail(1.0, v_wp.xz, wx.xz, wy.xz, 4.5, 4.0);
        if (tw.x > 0.02) dr += tw.x * detail(1.0, v_wp.zy, wx.zy, wy.zy, 4.5, 4.0);
        if (tw.z > 0.02) dr += tw.z * detail(1.0, v_wp.xy, wx.xy, wy.xy, 4.5, 4.0);
        dr /= max(tw.x * float(tw.x > 0.02) + tw.y * float(tw.y > 0.02) + tw.z * float(tw.z > 0.02), 1e-3);
    }
    // each material's own contrast (the mip chain flattens the texture with distance: a strong start leaves something at the pixel sizes of 320 x 240; rock aliases, so it gets less)
    vec3 mod3 = w_grass * (1.0 + (dg.rgb - 1.0) * 1.15) + w_sand * (1.0 + (ds.rgb - 1.0) * 2.4) + w_snow * (1.0 + (dn.rgb - 1.0) * 1.8) + w_rock * (1.0 + (dr.rgb - 1.0) * 0.7);
    mod3 /= max(w_grass + w_sand + w_snow + w_rock, 1e-3);
    mod3 = mix(vec3(1.0), mod3, dw);
    if (l.counts.z == 4) { o_col = vec4(vec3(mod3 * 0.5), 1.0); return; }                       // debug view: the detail modulation alone (0.5 grey: none)
    alb *= max(mod3, 0.15);
    float hh = w_grass * (dg.a - 0.5) * 0.007 + w_sand * (ds.a - 0.5) * 0.005 + w_snow * (dn.a - 0.5) * 0.010 + w_rock * (dr.a - 0.5) * 0.1;      // metres (from their middles, so that one can take over from another without a step)
    hh *= dw;
    float la = length(wx), lb = length(wy);
    hh += (1.0 - 0.75 * rock) * mix(1.0, smoothstep(0.16, 0.50, min(la, lb) / max(max(la, lb), 1e-6)), smoothstep(0.08, 0.25, fp)) * rock_h * smoothstep(0.17, 0.35, slope) * min(1.0, 1.2 / max(fp, 0.05)) * smoothstep(0.03, 0.15, fp) * 0.60;
    // (where the land folds sharply the noise changes from one of its three sides to the next within a few pixels: a step in the relief that is not there. It drew rows of teeth along every sharp gully)
    float turn = max(length(dFdx(tw)) / max(la, 1e-3), length(dFdy(tw)) / max(lb, 1e-3)), fold = mix(1.0, 1.0 - 0.92 * smoothstep(0.03, 0.13, turn), max(smoothstep(0.05, 0.15, fp), 1.0 - smoothstep(0.0, 0.1, rock)));
#ifdef SDF_MARCH
    fold *= 1.0 - smoothstep(3.0, 6.0, max(length(dFdx(v_wp)) / max(la, 1e-3), length(dFdy(v_wp)) / max(lb, 1e-3)));      // (nor can a slope be read across such an edge)
#endif
    n = normalize(mix(n, bump(n, hh), smoothstep(0.03, 0.16 + 0.30 * steep * smoothstep(0.1, 0.4, fp), dot(n, normalize(v_view))) * (1.0 - 0.8 * smoothstep(1.5, 5.0, max(length(wx), length(wy)))) * fold));      // (nor where the ground is seen from the side: rows of dots along ridges)
    float rg = m.r / max(m.g, 1e-3), gb = m.g / max(m.b, 1e-3), trod = s_gr * (1.0 - s_rk) * smoothstep(1.13, 1.16, rg) * (1.0 - smoothstep(1.185, 1.22, rg)) * smoothstep(1.17, 1.22, gb) * (1.0 - smoothstep(1.32, 1.42, gb));      // a path (vt_bake.frag paints it a grey that no grass takes for its own: here it gets its earth back)
    alb *= mix(vec3(1.0), vec3(1.04, 0.93, 0.74), trod);
    float clay = (1.0 - s_rk) * (1.0 - s_sn) * smoothstep(1.215, 1.227, rg) * (1.0 - smoothstep(1.245, 1.257, rg)) * smoothstep(1.150, 1.165, gb) * (1.0 - smoothstep(1.190, 1.205, gb));      // dried mud by a pond (known by its colour, as the paths are): plates that curl up a little, cracks between them
    if (clay > 0.01) {
        float dryd = smoothstep(0.10, 0.19, m.g) * clay, cr = 0.0; vec2 tilt = vec2(0.0), q0 = v_wp.xz + (vec2(vnoise(v_wp.xz * 1.7), vnoise(v_wp.xz * 1.7 + 40.0)) - 0.5) * 0.35;
        for (int k = 0; k < 2; k++) {
            float f = k == 0 ? 2.3 : 6.1; vec2 q = q0 * f + float(k) * 17.0, i = floor(q), o1 = vec2(0.0); float d1 = 9.0, d2 = 9.0;
            for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) { vec2 c = i + vec2(a, b), o = c + 0.5 + 0.8 * (vec2(vnoise(c * 7.31 + 0.5), vnoise(c * 5.77 + 31.5)) - 0.5) - q; float d = dot(o, o); if (d < d1) { d2 = d1; d1 = d; o1 = o; } else d2 = min(d2, d); }
            float wd = (sqrt(d2) - sqrt(d1)) / f, wide = k == 0 ? 0.030 : 0.010, vis = min(1.0, 1.6 * wide / max(fp, 1e-3)); cr = max(cr, (1.0 - smoothstep(wide * 0.4, wide + fp, wd)) * vis * (k == 0 ? 0.80 : 0.55)); tilt += o1 / f * vis * (k == 0 ? 0.35 : 0.5);
        }
        alb *= mix(vec3(1.0), vec3(0.97, 0.93, 0.79), clay) * (1.0 - cr * dryd); n = normalize(n + vec3(tilt.x, 0.0, tilt.y) * dryd * (1.0 - cr));
    }
    // the stones: gravel in bands along the water, more at the foot of a slope, a few on the floor of the woods and between the grass
    if (fp < 0.09 && rock < 0.3 && l.sky_h.w < 300.0) {
        float beach = (1.0 - s_gr) * smoothstep(WATER_Y - 0.3, WATER_Y + 0.1, y), band = smoothstep(0.50, 0.68, vnoise(vec2(y * 2.2, 3.0) + v_wp.xz * 0.05) * 0.55 + vnoise(v_wp.xz * 0.23 + 9.0) * 0.45), foot = smoothstep(0.035, 0.12, slope_g) * (1.0 - smoothstep(0.22, 0.34, slope_g));
        float many = (beach * (0.05 + 0.75 * band) + foot * 0.40 * smoothstep(0.35, 0.65, vnoise(v_wp.xz * 0.31 + 40.0)) + s_gr * (0.05 + 0.25 * trod)) * (1.0 - 0.95 * clay) * (1.0 - s_sn) * (1.0 - smoothstep(0.045, 0.09, fp));
        vec2 toward = -l.sun_dir.xz / max(-l.sun_dir.y, 0.35);
        for (int k = 0; k < 2; k++) {
            float f = k == 0 ? 9.0 : 2.1, d = many * (k == 0 ? 1.0 : 0.22), w = 1.0 - smoothstep(0.25, 0.60, fp * f);
            if (d * w < 0.01) continue;
            vec4 st = stones(v_wp.xz, f, d, fp, toward);
            if (st.w <= 0.0) { alb *= 1.0 + st.w * w * (0.35 + 0.65 * sh); continue; }
            vec3 sc = mix(mix(vec3(0.115, 0.115, 0.108), vec3(0.330, 0.315, 0.280), st.w), vec3(0.210, 0.155, 0.110), step(0.85, fract(st.w * 13.0))) * (0.80 + 0.40 * vnoise(v_wp.xz * 60.0 / max(1.0, fp * 60.0)));
            sc = mix(sc, vec3(0.080, 0.100, 0.035), s_gr * 0.6 * smoothstep(0.4, 0.7, fract(st.w * 5.0)));      // (moss)
            alb = mix(alb, sc, st.z * w); n = normalize(n + vec3(st.x, 0.0, st.y) * st.z * w);
        }
    }
    float rough = mix(mix(mix(0.95, 0.88, s_gr), 0.80, s_rk), 0.55, s_sn);       // from the same rules as the bake's materials
    float shore_ = (1.0 - s_sn) * (1.0 - s_rk) * (1.0 - smoothstep(0.10, 0.34, y - WATER_Y + (vnoise(v_wp.xz * 0.55 + 12.0) - 0.5) * 0.16 + (vnoise(v_wp.xz * 2.1) - 0.5) * 0.04)) * step(WATER_Y - 0.6, y);      // the sand that the waves have just been over: dark, and it shines
    if (shore_ > 0.0) { alb *= mix(1.0, 0.52, shore_); rough = mix(rough, 0.30, shore_ * shore_); n = normalize(mix(n, normalize(v_n), 0.7 * shore_)); }
    if (s_ly > 0.0) alb = mix(alb, vec3(0.84, 0.87, 0.91) * (0.94 + 0.10 * vnoise(v_wp.xz * 0.8)), s_ly);
    if (FROST > 0.0) alb = mix(alb, vec3(0.68, 0.73, 0.80), FROST * (0.30 + 0.45 * vnoise(v_wp.xz * 2.3) * vnoise(v_wp.xz * 0.6 + 4.0) * 2.0) * smoothstep(0.5, 0.95, n.y) * open_sky(v_wp) * smoothstep(0.1, 0.8, y - WATER_Y + FROZEN));
#ifdef SDF_MARCH
    if (deep > 0.0) {                                           // under a roof nothing has ever grown and no rain has washed: bare stone in warm beds, clay on the floor, moss only where daylight falls
        float up_ = smoothstep(0.55, 0.9, n.y), bed_ = 0.5 * vnoise(vec2(v_wp.y * 1.1 + 1.6 * vnoise(v_wp.xz * 0.21), 7.0)) + 0.5 * vnoise(vec2(v_wp.y * 3.7 + 2.0 * vnoise(v_wp.xz * 0.35 + 9.0), 19.0)), g_ = clamp(dot(alb, vec3(0.3, 0.5, 0.2)) * 7.0, 0.55, 1.45);
        vec3 st_ = mix(vec3(0.150, 0.132, 0.112), vec3(0.265, 0.215, 0.155), smoothstep(0.3, 0.7, bed_)); st_ = mix(st_, vec3(0.155, 0.118, 0.080), 0.8 * up_); st_ = mix(st_, vec3(0.045, 0.075, 0.020), up_ * smoothstep(0.16, 0.45, hol) * smoothstep(0.35, 0.65, vnoise(v_wp.xz * 1.1 + 3.0)));
        alb = mix(alb, st_ * g_, deep); rough = mix(rough, 0.55, deep * (1.0 - up_));
    }
#endif
    float puddle = 0.0, pool = 0.0;
    if (max(abs(v_wp.x), abs(v_wp.z)) > 1000.0 && y > WATER_Y - 0.5 && y < WATER_Y + 2.2) {      // rock that the tide covers twice a day: dark and slippery, green low down, and where it is flat the sea stays behind in its hollows
        float up_ = y - WATER_Y + 0.35 * (vnoise(v_wp.xz * 0.7 + 5.0) - 0.5), tr = s_rk * (1.0 - s_sn) * (1.0 - smoothstep(0.75, 1.30, up_));
        alb *= mix(1.0, 0.50, tr); alb = mix(alb, vec3(0.045, 0.060, 0.018), 0.65 * tr * (1.0 - smoothstep(0.10, 0.55, up_)) * smoothstep(0.35, 0.65, vnoise(v_wp.xz * 1.3 + 21.0))); rough = mix(rough, 0.38, tr);
        pool = s_rk * smoothstep(0.86, 0.95, normalize(v_n).y) * smoothstep(0.60, 0.65, 0.6 * vnoise(v_wp.xz * 0.8 + 3.0) + 0.4 * vnoise(v_wp.xz * 2.3)) * (1.0 - smoothstep(1.5, 1.9, up_)) * (1.0 - FROZEN);
        alb = mix(alb, vec3(0.030, 0.050, 0.042), 0.80 * pool); rough = mix(rough, 0.06, pool); n = normalize(mix(n, vec3(0.0, 1.0, 0.0), pool)); puddle = pool;
    }
    if (WET > 0.0) {                                            // wet: water fills the pores, so the ground is darker and shines; in the hollows of flat ground it stands
        float hollow = 0.62 * vnoise(v_wp.xz * 0.23 + 3.0) + 0.38 * vnoise(v_wp.xz * 0.9), dry_ = s_sn;
        puddle = max(puddle, smoothstep(0.86 - 0.32 * WET, 0.92 - 0.32 * WET, hollow) * smoothstep(0.045, 0.012, slope_g) * (1.0 - dry_) * (1.0 - 0.6 * w_grass) * smoothstep(0.35, 0.75, WET));
        alb *= mix(1.0, mix(0.72, 0.52, max(w_sand, 1.0 - s_gr)), WET * (1.0 - dry_)); alb = mix(alb, alb * vec3(0.55, 0.52, 0.48), puddle);
        rough = mix(rough, 0.42, WET * 0.75 * (1.0 - dry_)); rough = mix(rough, 0.08, puddle);
        n = normalize(mix(n, vec3(0.0, 1.0, 0.0), puddle));
        if (puddle > 0.0 && l.sun_dir.w > 0.0) n = normalize(n + vec3(rain_rings(v_wp.xz, l.sun_rgb.w, l.sun_dir.w), 0.0).xzy * 0.35 * puddle * smoothstep(0.10, 0.02, fp));
    }
#ifndef SDF_MARCH
    for (int i = 0; i < 4; i++) if (l.mouth[i].w > 0.0) { vec3 e = (v_wp - l.mouth[i].xyz) / (l.mouth[i].w * vec3(1.5, 1.0, 1.5)); float q = length(e) + 0.55 * (vnoise(v_wp.xz * 0.9 + v_wp.y * 0.7) - 0.5) + 0.25 * (vnoise(v_wp.zx * 2.6 - v_wp.y * 1.9) - 0.5); alb *= mix(0.10, 1.0, smoothstep(0.45, 1.10, q)); }      // (past the near rock there is no cave to look into: its mouth is a dark place)
#endif
    if (AUTUMN > 0.0) alb = mix(alb, dot(alb, vec3(0.3, 0.5, 0.2)) * vec3(1.55, 1.05, 0.42), AUTUMN * w_grass * 0.55);
    if (l.counts.z == 6) { o_col = vec4(n * 0.5 + 0.5, 1.0); return; }                       // debug view: the normal after the bump
    if (l.counts.z == 1) { o_col = vec4(pow(clamp(alb, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0); return; }      // debug view: the albedo alone
    if (l.counts.z == 2) alb = vec3(0.25);                                                                  // debug view: the lighting alone (white albedo)

    vec3 V = normalize(v_view), L = -l.sun_dir.xyz, H = normalize(V + L);
    float ndl = max(dot(n, L), 0.0), ndv = max(dot(n, V), 1e-3), ndh = max(dot(n, H), 0.0), vdh = max(dot(V, H), 0.0);
    if (l.counts.z == 8) { o_col = vec4(vec3(ndl), 1.0); return; }                            // debug view: n.l
    float a = rough * rough, a2 = a * a;
    float dd = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (3.14159265 * dd * dd);                                      // GGX
    float k = a * 0.5;
    float G = (ndl / (ndl * (1.0 - k) + k)) * (ndv / (ndv * (1.0 - k) + k));    // Smith-Schlick
    // the ground between blades of grass: they take most of the sun, more the lower it stands over the slope, and half of the sky. (Where grass grows: the same rules as in grass.comp)
    float turf = 0.0;
    if (vt.lv[0].w > 0.0) {
        float gr = smoothstep(0.05, 0.22, (m.g - max(m.r, m.b)) / (m.g + 0.02)), ym = max(m.r, m.g), dry2 = smoothstep(0.30, 0.48, (ym - m.b) / (ym + 0.02)) * smoothstep(0.03, 0.08, dot(m.rgb, vec3(0.3, 0.5, 0.2))) * smoothstep(3.0, 8.0, y);
        turf = max(gr, dry2) * smoothstep(0.68, 0.84, normalize(v_n).y) * (1.0 - 0.80 * smoothstep(1.18, 1.42, m.r / max(m.g, 1e-3))) * (1.0 - rock) * (1.0 - s_sn) * (1.0 - smoothstep(0.35 * vt.lv[0].w, 0.85 * vt.lv[0].w, length(v_view)));
        if (max(gr, dry2) < 0.55) turf *= 0.35;
        sh *= exp(-turf * (0.42 / (max(dot(normalize(v_n), L), 0.0) + 0.05) - 0.18)); skyv *= 1.0 - 0.55 * turf;
    }
    vec3 F0 = vec3(0.04);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
    vec3 spec = D * G * F / max(4.0 * ndl * ndv, 1e-3);
    vec3 direct = (alb / 3.14159265 * (1.0 - F) + spec) * l.sun_rgb.rgb * ndl * 3.14159265 * sh;

    // the model on the ground: its bounds stand in for it. The sun's shadow is a ray against the box (soft where it only grazes a corner), and the sky is
    // blocked a little near it, which grounds it. (A hollow model's shadow is the whole box's: close enough from a distance.)
    float occ = 1.0;
    vec3 bleed = vec3(0.0);
    if (vt.lv[6].w > 0.5) {
        vec3 o = v_wp + n * 0.05, inv = 1.0 / (L + vec3(1e-5));
        vec3 t0 = (vt.lv[6].xyz - o) * inv, t1 = (vt.lv[7].xyz - o) * inv;
        vec3 ta = min(t0, t1), tb = max(t0, t1);
        float tn = max(max(ta.x, ta.y), ta.z), tf = min(min(tb.x, tb.y), tb.z);
        float hit = tf > 0.0 ? smoothstep(0.0, 1.2, tf - max(tn, 0.0)) : 0.0;
        if (vt.lv[5].w < 1.5) direct *= 1.0 - hit;                     // (once the model's real shadow is in the ground's material the box stands in no more)
        float d = length(max(max(vt.lv[6].xyz - v_wp, v_wp - vt.lv[7].xyz), 0.0));
        occ = 1.0 - 0.5 * exp(-d / 3.0);
        // colour bleeding: the model's walls light the ground beside it with their own colour (west half's colour on its west side, east half's on the east)
        float pe = vt.lv[6].w - 1.0, pw = vt.lv[7].w;
        vec3 te = vec3(mod(pe, 64.0), mod(floor(pe / 64.0), 64.0), floor(pe / 4096.0)) / 63.0;
        vec3 tw = vec3(mod(pw, 64.0), mod(floor(pw / 64.0), 64.0), floor(pw / 4096.0)) / 63.0;
        vec2 ctr = 0.5 * (vt.lv[6].xz + vt.lv[7].xz), half_ext = 0.5 * (vt.lv[7].xz - vt.lv[6].xz);
        vec3 tint = mix(tw, te, smoothstep(-1.0, 1.0, (v_wp.x - ctr.x) / max(half_ext.x, 1.0)));
        bleed = tint * l.sun_rgb.rgb * 0.3 * exp(-d / 9.0) * (0.5 + 0.5 * n.y);
    }
    vec3 hemi = sh_irr(n);
    vec4 pr = v_pr;                                             // the room's light stays in the room (by the vertex it reached metres past the walls: a glow along their foot at night)
    pr.w *= smoothstep(0.3, 0.7, min(min(v_wp.x - vt.lv[6].x, vt.lv[7].x - v_wp.x), min(v_wp.z - vt.lv[6].z, vt.lv[7].z - v_wp.z)));
    hemi = mix(hemi, pr.rgb, pr.w);                                         // inside the probe volume (and its margin) the room's own light replaces the hemisphere
    bleed *= 1.0 - 0.7 * pr.w;                                                // (the probes carry the walls' colour there already)
    skyv = mix(skyv, 1.0, pr.w);                                               // (inside the probe volume the probes know better)
    float open_ = leaf_open(v_wp + n * 0.8, n, canopy_sky(s_can, v_wp, l.can0, l.can1));
    skyv *= mix(0.27 + 0.20 * BARE, 1.0, open_);                                               // (under a crown there is less sky too, and what comes through is green)
    hemi *= mix(through(vec3(0.95, 1.0, 0.62)), vec3(1.0), open_);
    skyv *= hol;
    vec3 amb = alb * (hemi * occ * skyv + bleed + leaf_glow(v_wp + n * 0.8) * l.sun_rgb.rgb * (occ * mix(s1, s0, wf) * v_cs) + through(vec3(0.85, 1.0, 0.45)) * l.sun_rgb.rgb * (0.018 * l.sun_dir.y * l.sun_dir.y * mix(s1, s0, wf) * v_cs * (1.0 - shade) * (1.0 - open_)));
    vec3 Fr = F0 + (max(vec3(1.0 - rough), F0) - F0) * pow(1.0 - ndv, 5.0);
    amb += Fr * sh_irr(reflect(-V, n)) * (1.0 - rough) * 0.5 * skyv;                   // the sky's specular, as blurred as the harmonics are (a prefiltered sky cube would sharpen it)
    if (WET > 0.0 || puddle > 0.0) { vec3 Rw = reflect(-V, n); Rw.y = abs(Rw.y); float Fw = 0.02 + 0.98 * pow(1.0 - ndv, 5.0); Fw = mix(Fw, min(Fw, 0.30), pool); amb = mix(amb, amb * (1.0 - Fw) + mix(sky_to(Rw), vec3(l.sh[3].w, l.sh[4].w, l.sh[5].w), l.sh[2].w) * Fw * skyv, max(puddle, 0.22 * WET * (1.0 - s_sn))); }      // (the sky, or the clouds that cover it, in the water)

    vec3 col = direct + amb + lamps(v_wp, n, alb);
#ifdef SDF_MARCH
    if (deep > 0.0) for (int i = 0; i < l.counts.x && i < 16; i++) { vec3 d = l.lp[i].xyz - v_wp; float r2 = dot(d, d); if (r2 < 200.0) col += alb * l.lc[i].rgb * deep * hol_ * 0.34 / (3.0 + r2) * (1.0 - r2 / 200.0); }      // (in a gallery a fire's light comes back from the walls)
#endif
    col *= l.sh[1].w;                                           // the eye adaptation (src/gpu.c r__adapt): 1 outdoors, more in the dark
    // the fog fades to the sky itself (the colour the frame is cleared to: src/gpu.c): the far terrain meets the sky with no seam
    vec3 SKY = sky_to(normalize(vec3(-v_view.x, 0.0, -v_view.z) + vec3(1e-6))) * l.sh[1].w;      // (the haze is the sky at the horizon in this direction: far terrain meets the sky with no seam)
    vec3 fog_t = pow(vec3(1.0 - v_fog), vec3(1.0 - 0.45 * l.sky_g.z, 1.0, 1.0 + 0.9 * l.sky_g.z));      // the transmittance per channel: blue goes first (the look's haze_tint), so near haze is blue and far haze pale
    o_col = vec4(hdr_enc(mix(SKY, col, fog_t)), 1.0);              // (light, exposed: the film curve comes last, in grade.frag)
    // no albedo for the TAA to divide by, as for the leaves: it blends the light over the frames and takes the albedo from this one alone, so whatever is finer than a pixel in the ground's colour (old leaves, gravel) flickered
    o_alb = vec4(1.0);
}
