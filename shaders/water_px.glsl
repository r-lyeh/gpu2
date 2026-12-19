#include "film.glsl"
#include "air.glsl"
#include "water.glsl"
// water_px.glsl: water.frag draws it on a mesh of waves; sea.frag (#define SEA) finds the surface by walking along the ray, with waves that know the shore (src/shore.c).
// water's pixel: waves as a sum of a few moving ripples (only the normal), the depth under the surface from the height texture (so the shore is soft without reading the depth buffer:
// the water takes the colour of the bottom where it is shallow and its own deep colour where it is not, red going first), foam on the shore, the sky and the sun in the surface by Fresnel, the fog.
#ifdef SEA
layout(location = 0) in vec3 v_top;                     // on the flat lid over the highest crests: the walk starts there
layout(depth_greater) out float gl_FragDepth;           // (so what stands before the lid still hides it before any of this runs)
vec3 v_wp; vec2 v_p0;
layout(set = 2, binding = 1) uniform sampler2D s_shore; // r: distance to the edge, g: the waves' delay (s), b: open water upwind 0..1, a: depth
layout(set = 2, binding = 2) uniform sampler3D s_sdf;   // the ground near the camera (src/ground.c)
layout(set = 2, binding = 3) uniform sampler2D s_base;
#else
layout(location = 0) in vec3 v_wp;
layout(location = 1) in vec2 v_p0;
#endif
#ifdef RIVER
#include "canopy.glsl"
layout(location = 2) in vec4 v_r;
layout(location = 3) in vec3 v_d;
layout(set = 2, binding = 1) uniform sampler2D s_can;
#endif
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;
layout(set = 2, binding = 0) uniform sampler2D s_hm;
#ifdef SEA
layout(set = 2, binding = 4) uniform sampler2D s_kind;  // what kind of water (src/shore.c, sh_kinds): r: the sea, g: cyan, b: mud, a: dark green
#define LAST 5
#elif defined(RIVER)
#define LAST 2
#else
#define LAST 1
#endif
layout(set = 2, binding = LAST) uniform sampler2D s_last;       // last frame's picture, and how far away each of its pixels was (the resolve's history): what the water mirrors
layout(set = 2, binding = LAST + 1) uniform sampler2D s_far;
layout(set = 3, binding = 0) uniform L {                // = LtFrame in src/common.h
    vec4 sun_dir;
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
    vec4 sh[9];             // [1].w: the eye adaptation's exposure
} l;
layout(set = 3, binding = 1) uniform U {
    vec4 cam;               // xyz, w: the fog's density
    vec4 hp;                // hmin, hrange, the height window's size, the fog's falloff with altitude
    vec4 wt;                // x: time (s), y: wave steepness, z: clarity, w: ice (0..1: from the shore outward)
    vec4 wind;              // xy: the direction the waves travel (unit), z: wind strength
    vec4 deep;              // rgb: the water's own colour (linear)
    vec4 sea;               // x: the big waves' omega, y: their speed over deep water, z: the lid's height over the level, w: the level
    vec4 grid;              // the ground's grid: 1 / side, lowest layer, 1 / height, its reach (0: none)
    mat4 vp;
    mat4 pvp;               // last frame's view-projection
    vec4 last;              // z: the tide (m). x: 1 when there is a last frame, y: 1 / the exposure its picture was made with
} u;
#include "mirror.glsl"
vec3 sky_to(vec3 d) { return sky_radiance(d, -l.sun_dir.xyz, l.sun_rgb.rgb, l.ambient_rgb.w, l.sky_h, l.sky_z, l.sky_g, l.air0, l.air1); }      // the sky's light from the direction d
float fog_amount(vec3 eye, vec3 p, float dens, float k) {
    float len = length(p - eye), a = k * (p.y - eye.y);
    float f = abs(a) < 1e-3 ? exp(-k * eye.y) : exp(-k * eye.y) * (1.0 - exp(-a)) / a;
    return 1.0 - exp(-len * dens * f);
}
float h01(vec2 p) {                                              // an integer hash (a sine of a big number is not precise on every GPU: it shows as blocks)
    uvec2 q = uvec2(ivec2(floor(p + 0.5)));
    uint h = q.x * 374761393u + q.y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffffffu) / 16777216.0;
}
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(h01(i), h01(i + vec2(1.0, 0.0)), f.x), mix(h01(i + vec2(0.0, 1.0)), h01(i + vec2(1.0, 1.0)), f.x), f.y);
}

float land(vec2 p) {                                    // (past the edge of the world: the deep sea)
    vec2 uv = (p + 0.5 * u.hp.z) / u.hp.z; float o = max(max(abs(p.x), abs(p.y)) - 0.5 * u.hp.z, 0.0);
#ifndef SEA
    o = 0.0;                                                    // (a world that is streamed has its window of heights here, which wraps)
#endif
    return u.hp.x + u.hp.y * textureLod(s_hm, uv, 0.0).r - 0.10 * min(o, 900.0);
}
float depth_at(vec2 p) { return u.sea.w - land(p); }
#include "weather.glsl"
uint whash(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
float wh01(uint x) { return float(whash(x) & 0xffffffu) / 16777216.0; }
uint wih(ivec2 c, uint salt) { return whash(uint(c.x) * 0x9E3779B1u ^ whash(uint(c.y) + salt * 0x85ebca6bu)); }
float wnoise(vec2 p, uint s) {                                  // = vg_vnoise in src/gpu.c
    vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f); ivec2 c = ivec2(i);
    return mix(mix(wh01(wih(c, s)), wh01(wih(c + ivec2(1, 0), s)), f.x), mix(wh01(wih(c + ivec2(0, 1), s)), wh01(wih(c + ivec2(1, 1), s)), f.x), f.y);
}
float woods(vec2 p, float y) { return y < 0.2 || y > 48.0 || l.sky_h.w > 300.0 ? 0.0 : smoothstep(0.52, 0.57, 0.7 * wnoise(p * 0.0065, 7u) + 0.3 * wnoise(p * 0.021, 17u)); }

#ifdef RIVER
// a river's surface, in its own frame (along, across): a pattern that runs with the water, slower by the banks. It would be torn apart after a while by that, so two copies take turns, each starting anew while the other shows
float rv_h(vec2 q) { return vnoise(q * vec2(0.8, 2.0)) * 0.55 + vnoise(q * vec2(1.9, 4.3) + 9.0) * 0.30 + vnoise(q * vec2(4.6, 8.0) + 3.0) * 0.15; }
vec3 rv_flow(vec2 st, float vel, float t, out float streak) {      // xy: the slope along and across, z: the height
    vec3 o = vec3(0.0); streak = 0.0;
    for (int k = 0; k < 2; k++) {
        float f = fract(t / 2.6 + 0.5 * float(k)), w = 1.0 - abs(2.0 * f - 1.0); vec2 q = st - vec2(vel * (f - 0.5) * 2.6, 0.0) + float(k) * 37.0 + floor(t / 2.6 + 0.5 * float(k)) * 5.7;
        float h = rv_h(q), e = 0.12; o += w * vec3((rv_h(q + vec2(e, 0.0)) - h) / e, (rv_h(q + vec2(0.0, e)) - h) / e, h);
        streak += w * (vnoise(q * vec2(0.55, 3.4) + 20.0) * 0.6 + vnoise(q * vec2(1.7, 7.0)) * 0.4);
    }
    return o;
}
#endif

#ifdef SEA
// the surface over p, as seen at the height y (a breaking crest leans forward: the higher, the further ahead of its foot). foam: what the breakers leave
vec4 g_roll; float g_age, g_surf; vec2 g_dir;           // the last crest that went over this place: x: how near it is, y: its number, z: how high it was; how long ago (s); how much it broke here; the way it ran
vec4 shore_at(vec2 p) {                                 // (past the edge of the world: open sea. The map's last row went on out there for ever, as a beach with breakers)
    vec4 m = textureLod(s_shore, p / u.hp.z + 0.5, 0.0); float o = smoothstep(-15.0, 45.0, max(abs(p.x), abs(p.y)) - 0.5 * u.hp.z);
    return o > 0.0 ? mix(m, vec4(500.0, m.y, 1.0, 40.0), o) : m;
}
float sea_h(vec2 p, float y, float far, bool last) {
    vec4 m = shore_at(p); float tide = u.last.z == 0.0 ? 0.0 : u.last.z * textureLod(s_kind, clamp(p / u.hp.z + 0.5, 0.002, 0.998), 0.0).r; m.w += tide; m.x += tide * 12.0;      // (the sea's own height: the lakes' level stays)
    float ww = clamp(u.wt.y, 0.0, 2.5), t = u.wt.x, near = 1.0 - smoothstep(50.0, 170.0, m.x);
    // offshore: the sum of waves that the mesh has, as big as the wind could make them here
    float amp = max(mix(0.03, 1.0, m.z) - 0.25 * min(1.2 * u.wt.w, 1.0), 0.0), h = 0.0;      // (nothing moves under a lake's ice)
    if (near < 1.0) { Waves w = waves(p, t, u.wt.y, u.wind.xy, far); h = w.d.y * amp * (1.0 - near); }
    if (near > 0.0) {
        // by the shore: one train of waves that arrive when the map says. It gets shorter, higher and sharper on the way in, and breaks where it is higher than 0.8 of the depth
        float d = m.w, group = 0.55 + 0.75 * vnoise(p * 0.028 + vec2(t * 0.045, 3.0)), H0 = 1.5 * ww * amp * group;
        float grow = H0 * (1.0 + 0.45 * exp(-max(d, 0.0) * 0.6)), lim = 0.8 * max(d, 0.0) + 0.05 * min(H0 * 4.0, 1.0), br = smoothstep(0.75, 1.3, grow / max(lim, 1e-3)), H = min(grow, lim), sharp = exp(-max(d, 0.0) * 0.35);
        float th = u.sea.x * (t - m.y) - dot(p, u.wind.xy) * u.sea.x / u.sea.y + (vnoise(p * 0.06) - 0.5) * 1.6;
        float up = clamp((y - u.sea.w) / max(H, 0.05), 0.0, 1.2);
        th += br * up * up * 0.9;
        th += 0.35 * sharp * sin(th);                           // (the front is steeper than the back)
        float c = 0.5 + 0.5 * cos(th), k = pow(c, 1.0 + 3.0 * sharp);
        float swash = 0.16 * min(H0, 1.2) * smoothstep(1.2, 0.0, d) * (0.5 + 0.5 * cos(th - 0.9));     // the last of it runs up the sand and back
        h += near * (H * (k - 0.32) + swash);
        if (last) {
            float turns = th / 6.2831853;
            g_surf = near * br * smoothstep(-0.3, 0.1, d) * smoothstep(0.03, 0.25, H0); g_age = fract(turns) * 6.2831853 / u.sea.x; g_roll = vec4(smoothstep(0.55, 0.97, c), floor(turns), H0, 0.0);
            vec2 gt = vec2(shore_at(p + vec2(5.0, 0.0)).g - shore_at(p - vec2(5.0, 0.0)).g, shore_at(p + vec2(0.0, 5.0)).g - shore_at(p - vec2(0.0, 5.0)).g) / 10.0 + u.wind.xy / u.sea.y; g_dir = gt / max(length(gt), 1e-4);
        }
    }
    return h + tide;
}
float web(vec2 p) {                                             // a net of straight threads (the cracks in the ice)
    vec2 i = floor(p), f = p - i; float a = 9.0, b = 9.0;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { vec2 g = vec2(x, y); vec2 d = g + vec2(h01(i + g), h01(i + g + 57.0)) - f; float q = dot(d, d); if (q < a) { b = a; a = q; } else b = min(b, q); }
    return sqrt(b) - sqrt(a);
}
#endif
#if defined(SEA) || defined(RIVER)
// foam. It is thick where it was made and wears through from the thin places: round holes of all sizes open and grow until islands are left, and those shrink. So one field says how thick the foam is
// at a place of the water, and what is left of it is the part above a level that rises with its age. q: the place on the water, not on the ground: whoever calls moves it with the current
float bubbles(vec2 p) {                                         // 0 in the middle of a hole, 1 between holes
    vec2 i = floor(p), f = p - i; float m = 9.0;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { vec2 g = vec2(x, y), o = vec2(h01(i + g), h01(i + g + 57.0)); float r = 0.45 + 0.75 * h01(i + g + 113.0); m = min(m, length(g + o - f) / r); }
    return clamp(m, 0.0, 1.0);
}
float foam_left(vec2 q, float left, float px) {                 // left: 1 all of it .. 0 none; px: a pixel's width (m)
    if (left <= 0.01) return 0.0;
    vec2 w = q + (vec2(vnoise(q * 0.7 + 5.0), vnoise(q * 0.7 + 61.0)) - 0.5) * 1.5 + (vec2(vnoise(q * 2.6), vnoise(q * 2.6 + 23.0)) - 0.5) * 0.45;
    float big = vnoise(w * 0.55) * 0.6 + vnoise(w * 1.35 + 7.0) * 0.4, f1 = 1.0 - smoothstep(0.15, 0.6, px), f2 = 1.0 - smoothstep(0.05, 0.2, px);
    float thick = big * 0.60 + mix(0.62, bubbles(w * 1.15 + 3.0), f1) * 0.26 + mix(0.62, bubbles(w * 3.4), f2) * 0.14;
    float level = mix(0.80, 0.16, left), soft = 0.035 + 0.10 * left + px * 0.25;
    return smoothstep(level - soft, level + soft, thick) * (0.55 + 0.45 * smoothstep(level, level + 0.35, thick));      // (thin at its edges)
}
#endif
#ifdef SEA
// how far the nearest ground or rock is, from the grid near the camera
float rock_dist(vec3 p) {
    if (length(p.xz - u.cam.xz) > u.grid.w * 0.9) return 3.0;
    vec2 c = p.xz * u.grid.x, b = textureLod(s_base, c, 0.0).rg;
    if ((b.x == 0.0 && b.y == 0.0) || abs(b.x + b.y - land(p.xz)) > 1.6) return 3.0;      // (a tile that is not made yet, or still holds another place: flying over a lake, patches of foam lay on open water)
    return textureLod(s_sdf, vec3(c.x, (p.y - b.x - b.y - u.grid.y) * u.grid.z, c.y), 0.0).r;
}
#endif

#if defined(SEA) || defined(RIVER)
// k: how cyan, muddy and green. T: what comes up from the bed, murk: 1 - how much of the water's own colour there is
void pond_tone(vec3 k, float depth, inout vec3 deep_, inout vec3 sand, inout vec3 T, inout vec3 murk) {
    float s = clamp(k.x + k.y + k.z, 0.0, 1.0); k /= max(k.x + k.y + k.z, 1e-3);
    vec3 c = k.x * vec3(0.022, 0.175, 0.205) + k.y * vec3(0.128, 0.092, 0.056) + k.z * vec3(0.0075, 0.0165, 0.0055), a = k.x * vec3(1.10, 0.42, 0.36) + k.y * vec3(5.0, 6.5, 9.0) + k.z * vec3(1.5, 1.1, 2.6);
    vec3 b = k.x * vec3(0.165, 0.305, 0.290) + k.y * vec3(0.105, 0.078, 0.052) + k.z * vec3(0.040, 0.036, 0.020), t = exp(-depth * a);
    deep_ = mix(deep_, c, s); sand = mix(sand, b, s); T = mix(T, t, s); murk = mix(murk, t, s);
}
#endif
void main() {
#ifdef SEA
    vec3 rd = normalize(v_top - u.cam.xyz);
    float t0 = length(v_top - u.cam.xyz), tl = (u.sea.w - u.cam.y) / rd.y, tw = mix(t0, tl, smoothstep(200.0, 420.0, tl));        // (far away the waves are only in the normal: straight to the level)
    float lo = tw;
    for (int i = 0; i < 48; i++) {
        vec3 q = u.cam.xyz + rd * tw;
        float fl = 1.0 - smoothstep(90.0, 400.0, tw), dy = q.y - u.sea.w - fl * sea_h(q.xz, q.y, tw, false);
        if (dy < 0.002 * tw * -rd.y + 0.003) { if (dy < -0.02) { tw = mix(lo, tw, 0.5); continue; } break; }
        lo = tw;
        tw += dy * 0.92 / (-rd.y + 0.75 * fl);
    }
    v_wp = u.cam.xyz + rd * tw;
    v_p0 = v_wp.xz;
    vec4 cp = u.vp * vec4(v_wp, 1.0); gl_FragDepth = max(cp.z / cp.w, gl_FragCoord.z);
#endif
#ifdef RIVER
    // a high waterfall: threads and clots of white water that fall past, thin at its edges, where the rock shows between them
    float drop_ = smoothstep(1.2, 1.9, v_r.w), dense = 0.0, clot = 0.0;
    if (drop_ > 0.0) {
        float Y = v_wp.y, t = u.wt.x, x = v_r.y + 0.35 * sin(Y * 0.11) + 0.15 * sin(Y * 0.31 + 2.0), px = length(u.cam.xyz - v_wp) / 290.0, e = abs(x) / (v_r.z * 0.92);
        float a = vnoise(vec2(x * 0.9 + 3.0, (Y + 8.5 * t) * 0.16)) * 0.42 + mix(0.5, vnoise(vec2(x * 2.6, (Y + 10.0 * t) * 0.34) + 17.0), 1.0 - smoothstep(0.15, 0.5, px)) * 0.33 + mix(0.5, vnoise(vec2(x * 7.0, (Y + 12.0 * t) * 0.7) + 41.0), 1.0 - smoothstep(0.05, 0.18, px)) * 0.25;
        float ledge = vnoise(vec2(x * 1.3, Y * 0.13) + 60.0), side = x > 0.0 ? 9.0 : 0.0, lim = 0.50 + 0.42 * vnoise(vec2(side, Y * 0.17)) + 0.30 * vnoise(vec2(side + 4.0, (Y + 7.0 * t) * 0.30));      // (ledges part it; its edges come and go)
        clot = a; dense = smoothstep(0.30, 0.60, a + 0.45 * (ledge - 0.42) + 0.10 * (1.0 - e)) * (1.0 - smoothstep(lim - 0.22, lim, e));
        float n = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715))) + floor(t * 60.0) * 0.6180340);
        if (min(dense * 1.15, 0.97) < n * drop_) discard;
    }
#endif
    vec2 p = v_wp.xz;
    vec3 V = u.cam.xyz - v_wp;
    float dist = length(V);
    V /= dist;
    // the waves: the big ones are the Gerstner waves of water.glsl (the same as the geometry's), the small ripples are added to the normal
    float t = u.wt.x;
    vec2 d0 = u.wind.xy, dp = vec2(-d0.y, d0.x);
#ifdef RIVER
    Waves wv = waves(v_p0, t, 0.0, d0, dist); wv.g = vec2(0.0); wv.sy = wv.jac = 0.0; wv.h = -1.0;
    if (v_r.w > 0.35 && abs(v_r.y) > v_r.z * (1.0 + 0.25 * vnoise(vec2(v_r.x * 0.9, v_r.y)))) discard;      // (over a lip the strip is wider than its water)
    float s_ = v_r.x, ac = v_r.y, hw = v_r.z, steep = v_r.w, edge_ = clamp(abs(ac) / hw, 0.0, 1.3), rough = smoothstep(0.03, 0.40, steep), streak, pond = max(-hw - 1.0, 0.0);      // (pond: a still water, the number of its kind: src/river.c rv_ponds)
    if (pond > 0.0) { if (ac > (abs(pond - 2.0) < 0.5 ? 0.30 * (vnoise(v_wp.xz * 2.1) - 0.5) + 0.12 * (vnoise(v_wp.xz * 6.0) - 0.5) : 0.6)) discard; edge_ = 0.0; }
    if (v_d.z < -0.5 || abs(pond - 4.0) < 0.5) {                // lava: plates of black crust that drift, the melt that glows between them; the middle of a stream stays open, and the further it has run the more of it is crust
        bool lake = pond > 0.0; float in_ = lake ? smoothstep(0.0, 7.0, -ac) : 1.0 - smoothstep(0.45, 1.0, edge_), cool = lake ? 0.0 : smoothstep(20.0, 330.0, s_), heat = 0.0, fine = vnoise(v_wp.xz * 2.7) * 0.6 + vnoise(v_wp.xz * 6.5 + 4.0) * 0.4;
        // the middle runs faster than the sides. Followed for long that would draw every plate out into a thread: two patterns take turns, each is carried along for 14 s only and is unseen when it starts again
        for (int ph = 0; ph < (lake ? 1 : 2); ph++) {
            float cyc = t / 14.0 + 0.5 * float(ph), f = fract(cyc), share = lake ? 1.0 : 1.0 - abs(2.0 * f - 1.0); vec2 q = lake ? v_wp.xz * 0.33 : vec2((s_ - t * 0.32 + (f - 0.5) * 14.0 * 0.32 * (edge_ * edge_ * 1.5 - 0.6)) * 0.50 + 37.0 * mod(floor(cyc), 53.0) + 19.0 * float(ph), ac * 0.62);
            if (lake) q += 1.1 * (vec2(vnoise(q * 0.35 + vec2(t * 0.020, 3.0)), vnoise(q * 0.35 + vec2(9.0, -t * 0.024))) - 0.5) + vec2(t * 0.012, t * 0.007);
            q += (vec2(vnoise(q * 1.7), vnoise(q * 1.7 + 31.0)) - 0.5) * 0.55; vec2 i = floor(q); float d1 = 9.0, d2 = 9.0, id = 0.0;
            for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { vec2 n = i + vec2(x, y), e = n + 0.5 + 0.8 * (vec2(h01(n), h01(n + 57.0)) - 0.5) - q; float d = length(e); if (d < d1) { d2 = d1; d1 = d; id = h01(n + 11.0); } else d2 = min(d2, d); }
            float px = clamp(dist * 0.004, 0.0, 0.6), gap = 1.0 - smoothstep(0.02, 0.16 + 0.22 * in_ * (1.0 - cool) + px, d2 - d1);
            float open2 = lake ? smoothstep(0.60, 0.74, vnoise(v_wp.xz * 0.085 + vec2(t * 0.016, 0.0))) : in_ * (1.0 - cool) * 0.55 * smoothstep(0.45, 0.75, vnoise(q * 0.45 + 50.0));
            heat += share * clamp(max(gap * (0.55 + 0.45 * in_), open2 * (0.65 + 0.5 * fine)) + 0.16 * (id - 0.4) * (1.0 - cool), 0.0, 1.0) * (0.85 + 0.15 * sin(t * 0.7 + id * 20.0));
        }
        vec3 glow = vec3(1.0, 0.17, 0.022) * heat * heat * 5.5 + vec3(1.0, 0.55, 0.12) * pow(heat, 6.0) * 5.0, crust = vec3(0.022, 0.020, 0.020) * (0.5 + 1.1 * fine);
        vec3 c = crust * (l.sun_rgb.rgb * max(-l.sun_dir.y, 0.0) * 0.8 + l.ambient_rgb.rgb * 1.2) + glow; c *= l.sh[1].w; float fg = fog_amount(u.cam.xyz, v_wp, u.cam.w, u.hp.w);
        o_col = vec4(hdr_enc(mix(sky_to(normalize(vec3(-V.x, 0.0, -V.z) + vec3(1e-6))) * l.sh[1].w, c, 1.0 - fg)), 1.0); o_alb = vec4(1.0); return;
    }
    float vel = pond > 0.0 ? 0.0 : (0.55 + 2.4 * rough + 1.2 * v_d.z) * (1.05 - 0.75 * edge_ * edge_), fine_ = 1.0 - smoothstep(25.0, 110.0, dist), shade_ = canopy_sun(s_can, v_wp, l.can0, l.can1), roof = canopy_sky(s_can, v_wp, l.can0, l.can1);
    vec3 fl = rv_flow(vec2(s_, ac), vel, t, streak);
#else
    Waves wv = waves(v_p0, t, u.wt.y, d0, dist);
#endif
#ifdef SEA
    vec4 sm = shore_at(p), kind = max(abs(p.x), abs(p.y)) > 0.5 * u.hp.z - 6.0 ? vec4(1.0, 0.0, 0.0, 0.0) : textureLod(s_kind, p / u.hp.z + 0.5, 0.0);
    float open_ = mix(0.03, 1.0, sm.z), off = smoothstep(50.0, 170.0, sm.x) * open_;
    wv.g *= off; wv.sy *= off; wv.jac *= off; wv.h = mix(-1.0, wv.h, off);
    {
        float e = max(0.06, dist * 0.004), fl = 1.0 - smoothstep(90.0, 400.0, dist);
        g_surf = 0.0; g_age = 0.0; g_roll = vec4(0.0); g_dir = u.wind.xy;
        float h0 = sea_h(p, v_wp.y, dist, true);
        if (off < 1.0 && fl > 0.0) wv.g += fl * (vec2(sea_h(p + vec2(e, 0.0), v_wp.y, dist, false), sea_h(p + vec2(0.0, e), v_wp.y, dist, false)) - h0) / e * (1.0 - smoothstep(50.0, 170.0, sm.x));
    }
#endif
    const vec4 len = vec4(9.0, 4.1, 1.9, 0.9), sl = vec4(0.05, 0.05, 0.045, 0.04), turn = vec4(0.3, -0.5, 0.9, -1.2);
    vec2 g = vec2(0.0);
    for (int i = 0; i < 4; i++) {
        float a = turn[i];
        vec2 dir = d0 * cos(a) + dp * sin(a);
        float k = 6.2831853 / len[i];
        float ph = dot(p, dir) * k - t * sqrt(9.81 * k) + vnoise(p * 0.05 + float(i) * 7.0) * 3.0;
        g += dir * (sl[i] * cos(ph));
    }
    g *= (0.5 + 0.35 * clamp(u.wind.z, 0.0, 2.0)) * (1.0 - smoothstep(40.0, 500.0, dist));
#ifdef RIVER
    {   // the ripples that run with it, and the ones that stand over the stones of the bed
        float still = vnoise(vec2(s_ * 1.1, ac * 1.6) + 70.0), a = (0.055 + 0.55 * rough + 0.22 * v_d.z) * fine_; vec2 q = vec2(0.15, 0.0), st = vec2(s_ * 1.1, ac * 1.6) + 70.0;
        vec2 sg = vec2(vnoise(st + q.xy) - still, vnoise(st + q.yx) - still) / 0.15 * vec2(1.1, 1.6) * 0.10;
        vec2 f = fl.xy * a * 0.55 + sg * (0.14 + rough);
        if (pond > 0.0) g *= 0.45 * smoothstep(0.0, 3.0, -ac); else
        g = v_d.xy * f.x + vec2(-v_d.y, v_d.x) * f.y + v_d.xy * steep * 0.7;
    }
#endif
    float ice = 0.0;                                            // the ice: how much of this place is frozen
    if (u.wt.w > 0.0) {
        ice = 1.0;
#ifdef SEA
        if (u.wt.w < 0.999) ice = smoothstep(-2.0, 2.0, u.wt.w * 330.0 - sm.x + (vnoise(p * 0.045) - 0.5) * 60.0 * u.wt.w + (vnoise(p * 0.4) - 0.5) * 6.0);
        ice *= 1.0 - smoothstep(0.02, 0.35, kind.r);                // (the sea does not freeze)
#else
#ifdef RIVER
        ice = smoothstep(1.02 - 0.80 * u.wt.w, 1.12 - 0.80 * u.wt.w, edge_ + (vnoise(p * 0.5) - 0.5) * 0.5 - 0.5 * rough - 0.4 * v_d.z);      // (it freezes from the banks; the current keeps the middle open)
        if (abs(pond - 5.0) < 0.5) ice = 0.0; else if (pond > 0.0) ice = smoothstep(0.35, 0.65, u.wt.w + (vnoise(p * 0.5) - 0.5) * 0.2);
#else
        ice = u.wt.w;
#endif
#endif
        g = mix(g, (vec2(vnoise(p * 0.7), vnoise(p * 0.7 + 31.0)) - 0.5) * 0.035, ice);
    }
    if (l.sun_dir.w > 0.0 && ice < 0.5) g += rain_rings(p, t, l.sun_dir.w) * 0.5 * smoothstep(40.0, 8.0, dist);
#ifdef SEA
    if (u.wind.w > 0.0 && dist < 90.0 && ice < 0.5 && kind.r < 0.3 && kind.b < 0.5) {           // here and there a fish comes up: a ring that spreads
        for (int k = 0; k < 2; k++) {
            vec2 q = p / 13.0 + float(k) * 7.3, c = floor(q); float ph = t / 17.0 + h01(c + float(k) * 50.0), n_ = floor(ph), a = (ph - n_) * 17.0; if (a > 5.0 || h01(c + n_ * 3.0 + 90.0) > 0.55 * u.wind.w) continue;
            vec2 o = (c + 0.25 + 0.5 * vec2(h01(c + n_ * 5.0), h01(c + n_ * 7.0 + 31.0)) - float(k) * 7.3) * 13.0, d = p - o; float r = length(d), w = r - a * 0.55; if (depth_at(o) < 0.6) continue;
            g += d / max(r, 0.05) * sin(w * 17.0) * exp(-w * w * 9.0) * 0.34 * pow(1.0 - a / 5.0, 1.5) * smoothstep(90.0, 50.0, dist);
        }
    }
#endif
    vec3 n = normalize(vec3(-(wv.g.x + g.x), 1.0 - wv.sy, -(wv.g.y + g.y)));
    // (how much of the waves' slope a pixel still sees: far out one pixel holds many of them, and what it mirrors is their mean. One wave's slope alone, another one each frame, made the far water boil)
    float foot = dist * 0.0035 / max(V.y, 0.012), calm = 1.0 / (1.0 + foot * foot * 0.10);
    float F = 0.02 + 0.98 * pow(1.0 - clamp(dot(normalize(vec3(n.x * calm, n.y, n.z * calm)), V), 0.0, 1.0), 5.0);
    F = min(F + 0.04, 0.72);

    // the depth under this spot
    vec2 huv = (p + 0.5 * u.hp.z) / u.hp.z;
    float bottom = land(p);
#ifdef SEA
    const bool inside = true;
#else
    bool inside = all(greaterThan(huv, vec2(0.0))) && all(lessThan(huv, vec2(1.0)));
#endif
    float depth = inside ? max(v_wp.y - bottom, 0.0) : 1e3;

    vec3 L = -l.sun_dir.xyz;
    float day = clamp(L.y * 3.0, 0.0, 1.0);
    vec3 light = l.sun_rgb.rgb * max(L.y, 0.0) * 0.8 + l.ambient_rgb.rgb * 1.2;
#ifdef RIVER
    light = l.sun_rgb.rgb * max(L.y, 0.0) * 0.8 * shade_ + l.ambient_rgb.rgb * 1.2 * mix(vec3(0.20, 0.24, 0.12), vec3(1.0), roof);
#endif
    vec3 absorb = vec3(0.42, 0.14, 0.11) / max(u.wt.z, 0.05);
    vec3 T = exp(-depth * absorb);
    vec3 sand = vec3(0.22, 0.19, 0.12);
#ifdef RIVER
    {   // stones on the bed, a little displaced by the ripples they are seen through
        vec2 q = p + g * 0.25; float a = vnoise(q * 2.3), b = vnoise(q * 5.9 + 4.0); sand = mix(vec3(0.052, 0.053, 0.042), vec3(0.120, 0.116, 0.096), smoothstep(0.25, 0.8, a * 0.55 + b * 0.45)) * (1.0 + 0.5 * (fl.z - 0.5)); sand = mix(sand, vec3(0.040, 0.056, 0.020), 0.75 * smoothstep(0.42, 0.68, vnoise(q * 0.7 + 21.0)) * smoothstep(0.35, 0.65, b)); }      // (weed on some of them)
        // the pebbles themselves, near by: round cells in two sizes, each its own grey or brown, dark between them
        float near_ = 1.0 - smoothstep(6.0, 22.0, dist);
        if (near_ > 0.0 && pond < 0.5) {
            vec2 r = p - V.xz / max(V.y, 0.25) * depth * 0.72 + g * depth * 0.35; vec3 c = vec3(0.0); float lit = 0.0;
            for (int k = 0; k < 2; k++) {
                float f = k == 0 ? 6.5 : 15.0, d1 = 9.0, id = 0.0; vec2 q = r * f + float(k) * 17.0, i = floor(q), o = vec2(0.0);
                for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { vec2 n = i + vec2(x, y), e = n + 0.5 + 0.7 * (vec2(h01(n), h01(n + 57.0)) - 0.5) - q; float d = dot(e, e) * mix(0.8, 1.9, h01(n + 11.0)); if (d < d1) { d1 = d; id = h01(n + 23.0); o = e; } }
                float px = clamp(dist * 0.004 * f / max(V.y, 0.15), 0.02, 1.0), round_ = 1.0 - smoothstep(0.30 - px * 0.3, 0.42 + px * 0.5, d1);
                vec3 st = mix(mix(vec3(0.060, 0.062, 0.058), vec3(0.200, 0.190, 0.165), id * id), vec3(0.112, 0.088, 0.062), step(0.86, id)) * (1.0 - 0.8 * o.y * 0.5 - 0.5 * d1);
                c = k == 0 ? mix(vec3(0.0), st, step(0.45, fract(id * 7.7)) * round_) : mix(st * mix(0.35, 1.0, round_), c, lit); lit = k == 0 ? step(0.45, fract(id * 7.7)) * round_ : 1.0;
            }
            sand = mix(sand, c * mix(vec3(1.0), vec3(0.62, 0.80, 0.45), smoothstep(0.45, 0.75, vnoise(p * 0.9 + 21.0))), near_ * (1.0 - smoothstep(0.5, 1.4, depth)));
        }
#endif
    // the light that the ripples gather on the bed: bright lines that wander, sharpest a little under the surface, gone in the deep
    vec3 bed = light; float lines = exp(-depth * 0.45) * smoothstep(0.04, 0.35, depth) * (1.0 - smoothstep(14.0, 45.0, dist)) * smoothstep(0.05, 0.3, L.y) * (1.0 - ice);
    if (lines > 0.01) {
        vec2 q = p - V.xz / max(V.y, 0.25) * depth * 0.72 + g * depth * 0.5; float sp = 0.35 + 0.25 * min(u.wt.y, 1.5);
        q += (vec2(vnoise(q * 1.3 + vec2(t * sp, 0.0)), vnoise(q * 1.3 + vec2(40.0, -t * sp))) - 0.5) * 0.9;
        float a = 1.0 - abs(2.0 * vnoise(q * 2.1 + vec2(t * sp, t * 0.13)) - 1.0), b = 1.0 - abs(2.0 * vnoise(q.yx * 3.3 - vec2(t * 0.21, t * sp * 1.3) + 9.0) - 1.0);
        float c = pow(a, 7.0) * 1.9 + pow(b, 7.0) * 1.1 + pow(a * b, 3.0) * 1.2;
        bed += l.sun_rgb.rgb * max(L.y, 0.0) * 0.8 * (c - 0.72) * lines * 0.52
#ifdef RIVER
            * shade_ * 0.38
#endif
            ;
    }
    vec3 deep_ = u.deep.rgb, murk = T;
#ifdef SEA
    // the sea is blue and clear, green only over the sand; lakes are the colour that is set. The small ones: cyan with rock flour, brown with mud, dark green with leaves and algae
    deep_ = mix(deep_, vec3(0.0022, 0.0105, 0.0300), kind.r);
    sand = mix(sand, vec3(0.30, 0.27, 0.19), kind.r);
    T = exp(-depth * mix(absorb, vec3(0.42, 0.115, 0.075) / max(u.wt.z, 0.05), kind.r)); murk = T;
    if (kind.g + kind.b + kind.a > 0.01) pond_tone(kind.gba, depth, deep_, sand, T, murk);
#elif defined(RIVER)
    if (abs(pond - 5.0) < 0.5) {                                // a hot spring: too hot for life in its deep blue middle, then turquoise, green, yellow and orange where it cools towards its edge
        float a = -ac + 0.9 * (vnoise(p * 0.45 + 3.0) - 0.5); vec3 c = mix(vec3(0.36, 0.130, 0.020), vec3(0.40, 0.300, 0.045), smoothstep(0.0, 1.0, a)); c = mix(c, vec3(0.110, 0.260, 0.090), smoothstep(1.0, 2.1, a)); c = mix(c, vec3(0.020, 0.190, 0.220), smoothstep(2.0, 3.6, a)); c = mix(c, vec3(0.004, 0.055, 0.170), smoothstep(3.6, 7.5, a));
        deep_ = sand = c; T = murk = vec3(0.35);
    } else if (pond > 5.5) { pond_tone(vec3(0.0, 0.0, 1.0), depth * 2.5, deep_, sand, T, murk); deep_ = vec3(0.0075, 0.0048, 0.0026); } else
    if (pond > 0.0) pond_tone(vec3(1.0 - step(1.5, pond), step(1.5, pond) * (1.0 - step(2.5, pond)), step(2.5, pond)), depth, deep_, sand, T, murk);
#endif
    vec3 under = sand * max(bed, vec3(0.0)) * T + deep_ * light * (1.0 - murk);
    // foam: a band of it along the shore, broken up by moving noise
    float fn = vnoise(p * 1.3 + vec2(t * 0.3, -t * 0.2)) * 0.6 + vnoise(p * 4.1 - vec2(t * 0.5, t * 0.1)) * 0.4;
    float shore = (1.0 - smoothstep(0.0, 0.10 + 0.10 * sin(t * 0.8 + p.x * 0.2) + 0.10 * clamp(u.wt.y, 0.0, 2.0), depth + (fn - 0.5) * 0.22)) * smoothstep(0.35, 0.75, fn + 0.15) * 0.8;
    float fold = smoothstep(0.22, 0.55, wv.jac) + smoothstep(0.7, 1.0, wv.h) * 0.6 * clamp(u.wt.y - 0.5, 0.0, 1.0);     // whitecaps: where the crests fold (and the highest crests of a rough sea)
    float cap = clamp(fold, 0.0, 1.0) * smoothstep(0.25, 0.65, fn + 0.2) * (1.0 - smoothstep(60.0, 350.0, dist)) * smoothstep(0.2, 0.55, vnoise(p * 0.045 + 3.0));      // (the far crests are long straight lines from above: they fade out, and large patches break them up)
    float foam = max(shore, cap);
#ifdef SEA
    shore *= mix(0.12, 1.0, kind.r); g_surf *= kind.r;               // (surf belongs to the sea: a lake laps at its shore)
    {
        float rk = rock_dist(vec3(p.x, u.sea.w, p.y)), wash = (0.35 + 0.65 * clamp(u.wt.y * open_ * 1.5, 0.0, 1.0)), px = dist * 0.004;
        float ring = (1.0 - smoothstep(0.05, 0.30 + 0.75 * wash * (0.6 + 0.4 * sin(t * 1.4 - sm.y * 1.4 + p.x * 0.4)), rk)) * wash * step(0.02, depth) * kind.r;
        // a crest throws the water forward and lets it run back: the foam rides on that, so it is looked up where its water was. Each crest makes its own; the one before it lies there still, older by a period
        const float period = 6.2831853 / u.sea.x; float push = min(g_roll.z, 1.6) * 1.5, fw = push * ((1.0 - exp(-g_age * 1.8)) - 0.86 * smoothstep(0.9, period, g_age)), rest = push * 0.14, amount = 0.0;
        if (g_surf > 0.01) {
            float n = mod(g_roll.y, 64.0);
            vec2 q1 = p - g_dir * fw + vec2(n * 13.7, n * 5.3), q2 = p - g_dir * (fw + rest) + vec2((n - 1.0) * 13.7, (n - 1.0) * 5.3);
            float a1 = g_surf * exp(-g_age * 0.42), a2 = g_surf * exp(-(g_age + period) * 0.42) * smoothstep(0.0, 0.5, g_age);
            float roll = g_roll.x * g_surf, back = g_age > period * 0.5 ? g_age - period : g_age; vec2 rc = vec2(dot(p, vec2(-g_dir.y, g_dir.x)), back * 3.4 + t * 1.1);      // (the crest itself: nearly all white, tumbling, torn at its front and back. Its pattern goes with it)
            float churn = 0.70 + 0.30 * vnoise(rc * 2.6); roll = foam_left(rc * vec2(1.0, 0.8) + n * 7.7, min(roll * 1.25, 1.0), px) * smoothstep(0.02, 0.35, roll);
            amount = max(max(foam_left(q1, a1, px), foam_left(q2, a2, px) * 0.9), roll * churn);
        }
        if (ring > 0.01) amount = max(amount, foam_left(p + vec2(sin(t * 0.9 + p.y * 0.3), cos(t * 0.7 + p.x * 0.3)) * 0.18 + 31.0, ring * 0.75, px));
        if (shore > 0.01) amount = max(amount, shore * 0.45 * smoothstep(0.35, 0.65, vnoise(p * 2.3 + vec2(t * 0.15, 0.0))));
        foam = max(cap * open_ * kind.r, amount);
    }
#endif
#ifdef RIVER
    {   // white water: in the falls all of it, below them torn into streaks; a thin line where it laps at the bank
        float amount = clamp(v_d.z * 1.05 + 0.10 * rough, 0.0, 1.0) * (1.0 - 0.35 * edge_ * edge_), k = streak + 0.25 * (fl.z - 0.5);
        float torn = smoothstep(0.30, 0.72, k), run = vnoise(vec2(s_ * 0.8 - t * vel * 1.3, ac * 6.0)) * 0.6 + vnoise(vec2(s_ * 2.2 - t * vel * 1.6, ac * 11.0)) * 0.4;      // (in a fall: threads of water, dark between them)
        foam = smoothstep(1.0 - amount, 1.35 - amount, k + 0.12) * mix(torn, 0.50 + 0.62 * run, smoothstep(0.12, 0.6, steep)) * mix(0.55, 0.90, amount);
        // what the falls whipped up drifts on: rafts of it that turn thin and come apart, and gather by the banks
        float raft = 0.80 * smoothstep(0.10, 0.45, v_d.z) * pow(clamp(v_d.z, 0.0, 1.0), 0.55) * (0.55 + 0.45 * edge_ * edge_) * (1.0 - smoothstep(0.10, 0.4, steep)), drift = 0.0;
        if (raft > 0.06) {
            for (int k = 0; k < 2; k++) { float f = fract(t / 5.0 + 0.5 * float(k)), n = floor(t / 5.0 + 0.5 * float(k)); drift += (1.0 - abs(2.0 * f - 1.0)) * foam_left(vec2(s_ - vel * 0.8 * (f - 0.5) * 5.0, ac * 1.15) + vec2(n * 3.7, float(k) * 23.0), raft, dist * 0.004); }
            foam = max(foam, drift * 0.62);
        }
        foam = max(foam, 0.30 * (1.0 - smoothstep(0.004, 0.025, depth)) * smoothstep(0.45, 0.7, k) * smoothstep(0.35, 0.65, vnoise(p * 7.0)) * fine_);
        if (pond > 0.0) foam = 0.0;
    }
#endif
    float white = 0.0;
    if (ice > 0.0) {
        // clear dark ice over the water, milky where it froze with snow in it, with cracks through its depth; and the snow that the wind left lying on it
        float milk = smoothstep(0.40, 0.75, vnoise(p * 0.035 + 7.0) * 0.6 + vnoise(p * 0.16) * 0.4), rim = 1.0 - smoothstep(0.05, 0.8, depth), px = max(dist * 0.004 / max(V.y, 0.08), 0.004), crack = 0.0;
#ifdef SEA
        {
            vec2 q = p + (vec2(vnoise(p * 0.12), vnoise(p * 0.12 + 40.0)) - 0.5) * 9.0 + (vec2(vnoise(p * 0.9), vnoise(p * 0.9 + 11.0)) - 0.5) * 0.7;
            float w1 = 0.05, w2 = 0.02, e1 = web(q * 0.045) / 0.045, e2 = web(q * 0.19 + 5.0) / 0.19;
            vec2 par = -V.xz / max(V.y, 0.15) * 0.12;          // (and the wall of a crack, seen down through the ice)
            float e3 = web((q + par) * 0.045) / 0.045;
            crack = (1.0 - smoothstep(0.0, max(w1, px), e1)) * min(1.0, w1 / px * 2.0) + 0.55 * (1.0 - smoothstep(0.0, max(w2, px), e2)) * min(1.0, w2 / px * 2.0) + 0.30 * (1.0 - smoothstep(0.0, max(0.12, px), e3)) * min(1.0, 0.24 / px);
            crack = min(crack, 1.0);
        }
#endif
        vec3 body = mix(under * 0.45 + vec3(0.012, 0.030, 0.036) * light, vec3(0.20, 0.27, 0.29) * light, 0.25 * milk + 0.45 * rim);
        body = mix(body, vec3(0.55, 0.62, 0.64) * light, crack * 0.75);
        under = mix(under, body, ice);
        float drift = vnoise(p * vec2(0.022, 0.05) + 3.0) * 0.5 + vnoise(p * 0.11 + 8.0) * 0.3 + vnoise(p * 0.6) * 0.2;
        white = ice * smoothstep(0.80 - 0.44 * LYING, 0.90 - 0.44 * LYING, drift + 0.25 * rim) * step(0.01, LYING);
        foam *= 1.0 - ice;
    }
#if defined(RIVER) || defined(SEA)
    // duckweed on a dark pond: a skin of small leaves that the wind has pushed together, thin and torn at its edge
    float weed = 0.0; vec3 weed_c = vec3(0.0);
#ifdef SEA
    float weedy = kind.a, by = sm.x;
#else
    float weedy = step(2.5, pond) * (1.0 - step(3.5, pond)), by = -ac;
#endif
    if (weedy > 0.3 && ice < 0.5) {
        float px = dist * 0.004 / max(V.y, 0.1), big = vnoise(p * 0.16 + 5.0) * 0.6 + vnoise(p * 0.5 + 9.0) * 0.28 + vnoise(p * 1.7) * 0.12, a = big + 0.22 * (1.0 - smoothstep(0.0, 4.0, by)) - 0.04;
        float dots = mix(0.5, 1.0 - bubbles(p * 9.0), 1.0 - smoothstep(0.05, 0.16, px)); weed = smoothstep(0.50, 0.60, a + 0.16 * (dots - 0.5)) * smoothstep(0.3, 0.6, weedy) * (1.0 - LYING);
        weed_c = mix(vec3(0.034, 0.058, 0.012), vec3(0.078, 0.104, 0.026), mix(0.5, vnoise(p * 6.0), 1.0 - smoothstep(0.1, 0.4, px)) * 0.6 + 0.4 * dots);
    }
#endif
    // what the surface shows: the sky, and the sun's glint
    vec3 R = reflect(-V, n);
    R.y = abs(R.y);
    vec3 refl = sky_to(R);
    // what stands around it: found in last frame's picture
    vec4 mir = vec4(0.0);
    // (near: whatever stands there, trees and houses too, by a walk through the picture. Far out, where a ray nearly level crosses hundreds of metres of it in a few pixels, that walk hits or misses by chance: there
    // the walk over the height map below says where the land is, the same every frame, and the picture only what colour it has)
    float far_w = smoothstep(110.0, 200.0, dist);
    if (u.last.x > 0.5 && F > 0.03 && far_w < 1.0) { mir = mirror(v_wp, reflect(-V, normalize(vec3(n.x * MIRROR_WAVE * calm, 1.0, n.z * MIRROR_WAVE * calm))), dist); mir.a *= 1.0 - far_w; }
    bool hit_ = false;
    if (mir.a < 1.0)
    // and where that knows nothing, the land: a walk over the height map along the reflected ray, the woods standing on it (src/flora.c's noise says where)
    {
        float t = 3.0, tp = 0.0, dh0 = 1.0;
        vec3 R0 = R, R = reflect(-V, normalize(vec3(n.x * 0.30 * calm, 1.0, n.z * 0.30 * calm)));      // (the small waves break the picture up less than they turn the sky: a pixel holds many of them)
        R.y = max(R.y, 0.01);
        for (int i = 0; i < 26; i++) {
            vec3 q = v_wp + R * t;
            float gh = land(q.xz), wd = woods(q.xz, gh);
            float dh = q.y - gh - wd * 9.0;
            if (dh < 0.0) {
                hit_ = true; float tt = mix(tp, t, clamp(dh0 / (dh0 - dh), 0.0, 1.0));
                vec3 h = v_wp + R * tt;
                gh = land(h.xz); wd = woods(h.xz, gh);
                vec2 e = vec2(6.0, 0.0);
                vec3 hn = normalize(vec3(land(h.xz - e.xy) - land(h.xz + e.xy), 12.0, land(h.xz - e.yx) - land(h.xz + e.yx)));
                vec3 a = mix(vec3(0.28, 0.235, 0.15), vec3(0.085, 0.095, 0.035), smoothstep(-4.0, 6.0, gh));
                a = mix(a, vec3(0.20, 0.18, 0.15), smoothstep(0.17, 0.35, 1.0 - hn.y));
                a = mix(a, vec3(0.8), smoothstep(l.sky_h.w, l.sky_h.w + 20.0, gh));
                a = mix(a, vec3(0.030, 0.046, 0.016), wd);
                float lit = 1.0;                                 // (is it in the shade of a hill?)
                for (int j = 0; j < 4; j++) { vec3 g = h + L * (10.0 * pow(2.7, float(j))); lit = min(lit, clamp((g.y - land(g.xz)) * 0.5 + 0.5, 0.0, 1.0)); }
                vec3 lc = a * (l.sun_rgb.rgb * max(dot(hn, L), 0.0) * 0.85 * lit + l.ambient_rgb.rgb * 1.3);
                // (the colours above are this valley's guess. Last frame's picture knows better: if it shows this place, or shows ground as far away where it ends at that side, that is the colour)
                if (u.last.x > 0.5) {
                    vec4 c = u.pvp * vec4(h, 1.0); h.y = max(h.y, v_wp.y + 0.007 * c.w); c = u.pvp * vec4(h, 1.0); vec2 uv = clamp(vec2(c.x, -c.y) / max(c.w, 0.1) * 0.5 + 0.5, vec2(0.012), vec2(0.988)); float s = far_at(uv);
                    if (c.w > 1.0 && s < 5e4 && seen_y(h, c.w, s) > v_wp.y + 0.0035 * s) lc = mix(lc, hdr_dec(textureLod(s_last, uv, 0.0).rgb) * u.last.y, mix(0.9, 1.0, far_w) * (1.0 - smoothstep(0.25, 0.8, abs(s - c.w) / c.w)));
                }
                refl = mix(refl, lc, exp(-tt * u.cam.w) * smoothstep(0.0, 0.5, tt / 6.0));
                break;
            }
            tp = t; dh0 = dh; t *= 1.27;
        }
        if (!hit_ && far_w > 0.0 && u.last.x > 0.5) { vec4 c = mirror_sky(u.pvp * vec4(R, 0.0)); refl = mix(refl, c.rgb, c.a); }
    }
#ifdef RIVER
    refl *= mix(vec3(0.16, 0.20, 0.09), vec3(1.0), roof) * (1.0 - 0.55 * smoothstep(0.15, 0.6, steep));      // (under the trees it shows their leaves, not the sky)
#endif
    refl = mix(refl, mir.rgb, mir.a);
    vec3 glint = l.sun_rgb.rgb * (pow(max(dot(R, L), 0.0), mix(900.0, 260.0, ice)) * mix(12.0, 4.0, ice) + pow(max(dot(R, L), 0.0), 60.0) * 0.25) * step(0.0, L.y);
    // light through the thin crests: turquoise on the faces that look toward the sun's side
    float sss = pow(clamp(dot(V, -normalize(L + n * 0.35)), 0.0, 1.0), 3.0) * smoothstep(-0.2, 1.0, wv.h) * clamp(u.wt.y, 0.0, 1.5) * max(L.y, 0.0);
#ifdef RIVER
    glint *= shade_; sss = 0.0;
#endif
    vec3 col = mix(under, refl, F) + glint * F + deep_ * vec3(0.5, 4.5, 3.5) * l.sun_rgb.rgb * sss + foam * light * 0.9;
#ifdef RIVER
    if (drop_ > 0.0) {
        float lit = shade_; for (int j = 0; j < 5; j++) { vec3 h = v_wp + vec3(v_d.x, 0.7, v_d.y) + L * (4.0 * pow(2.5, float(j))); lit = min(lit, clamp((h.y - land(h.xz)) * 0.35 + 0.5, 0.0, 1.0)); }
        float face = dot(normalize(vec3(v_d.x, 0.35, v_d.y)), L); vec3 w = vec3(0.80, 0.83, 0.86) * (l.sun_rgb.rgb * lit * step(0.0, L.y) * (0.26 + 0.62 * max(face, 0.0) + 0.5 * pow(max(-dot(V, L), 0.0), 4.0)) + l.ambient_rgb.rgb * 0.95) * (0.38 + 0.40 * dense + 0.55 * smoothstep(0.35, 0.65, clot));
        if (ice > 0.0) w = mix(w, w * vec3(0.72, 0.90, 1.0), ice);
        col = mix(col, w, drop_);
    }
#endif
#if defined(RIVER) || defined(SEA)
    if (weed > 0.0) col = mix(col, weed_c * light * 1.1 + refl * 0.03, weed);
#endif
    if (white > 0.0) col = mix(col, vec3(0.80, 0.83, 0.88) * light * 1.22, white);
    col *= l.sh[1].w;                                           // the eye adaptation (src/gpu.c r__adapt): 1 outdoors, more in the dark
    vec3 SKY = sky_to(normalize(vec3(-V.x, 0.0, -V.z) + vec3(1e-6))) * l.sh[1].w;      // (the haze is the sky at the horizon in this direction: far terrain meets the sky with no seam)
    float v_fog = fog_amount(u.cam.xyz, v_wp, u.cam.w, u.hp.w);
    vec3 fog_t = pow(vec3(1.0 - v_fog), vec3(1.0 - 0.45 * l.sky_g.z, 1.0, 1.0 + 0.9 * l.sky_g.z));      // the transmittance per channel: blue goes first (the look's haze_tint), so near haze is blue and far haze pale
    o_col = vec4(hdr_enc(mix(SKY, col, fog_t)), 1.0);              // (light, exposed: the film curve comes last, in grade.frag)
    o_alb = vec4(1.0);                                         // (all of it is light: the temporal filter blends it as colour)
}
