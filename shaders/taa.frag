#version 450
#extension GL_GOOGLE_include_directive : require
#include "cloud.glsl"
#include "film.glsl"
#include "air.glsl"
#include "canopy.glsl"
#include "motion.glsl"
// post resolve (ambient occlusion applied, then the temporal part): reproject last frame's result through the depth (camera motion only: the terrain is static), clamp it to the
// neighbourhood of the current frame's colour (kills ghosts), blend. The scene was drawn with a sub-pixel jitter.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;           // what is shown
layout(location = 2) out vec4 o_now;           // this frame alone, for the larger picture (super.frag)
layout(location = 1) out vec4 o_ill;           // the history: the light (colour / albedo), float; a: the distance

layout(set = 2, binding = 0) uniform sampler2D s_cur;
layout(set = 2, binding = 1) uniform sampler2D s_hist;
layout(set = 2, binding = 2) uniform sampler2D s_depth;
layout(set = 2, binding = 3) uniform sampler2D s_ao;
layout(set = 2, binding = 5) uniform sampler2D s_chist;    // last frame's shown colour (used where the albedo jumps: edges)
layout(set = 2, binding = 4) uniform sampler2D s_alb;      // the albedo the scene was drawn with
layout(set = 2, binding = 6) uniform sampler3D s_noise;   // the clouds' billows
layout(set = 2, binding = 7) uniform sampler2D s_can;      // the shade of the trees (canopy.glsl)
layout(set = 3, binding = 0) uniform T {
    mat4 inv_vp;            // this frame's, without the jitter
    mat4 prev_vp;           // last frame's, without the jitter
    vec4 p;                 // xy: texel size, z: blend toward the current frame, w: 1 when the history is valid
    vec4 q;                 // x: 1 when the ambient occlusion applies, y: near, z: far, w: show the AO (1 blurred, 2 raw)
    vec4 sun;               // xyz: toward the sun, w: the sky's brightness
    vec4 sunc;              // the sun's colour
    vec4 sky_h;             // the look (see r_look): horizon rgb
    vec4 sky_z;             // zenith rgb, w: its power
    vec4 sky_g;             // x: the sun glow's strength, y: its tightness
    vec4 cl;                // the clouds (cloud.glsl)
    vec4 cl2;
    vec4 d;                 // x: 1 for the demodulated history (the light is blended, the albedo is this frame's own), 0: the colour is blended; y: the eye adaptation's exposure, z: the frame's number, w: the clouds' steps + 100 x the shafts'
    vec4 air0, air1;        // the air (air.glsl)
    vec4 amb;               // the sky's light on the clouds
    vec4 can0, can1;        // the canopy map
    vec4 mist;              // x: how thick the air of the woods is (1/m; 0: no shafts), y: how far it is walked through (m), z: the height it lies under (m), w: how fast it thins out above
    vec4 fog;               // the mist that lies in the valleys: x: how thick (1/m; 0: none), y: how high its top is (m), z: its drift (m), w: steps
    vec4 mlo, mhi;          // the model's box (mlo.w: 1 when there is one): no mist in a house. mhi.w: how torn the mist is
    vec4 uw;                // the eye is under water: x: how thick it is (1/m; 0: it is not), y: its level, z: the time, w: how much light goes in
} t;
layout(set = 3, binding = 1) uniform N { vec4 r0, r1, r2, moon, sun, light; } ns;     // the night (night.glsl)
#include "bow.glsl"
#include "night.glsl"
#include "clouds.glsl"

// the colour is encoded (film.glsl: hdr_enc, a power of 1/2.2 in the darks): the AO that darkens it in linear light is multiplied in as ao^(1/2.2)
float ao_enc(float ao) { return pow(max(ao, 0.0), 1.0 / 2.2); }
float ao_at(vec2 uv) { return t.q.x > 0.5 ? ao_enc(texture(s_ao, uv).r) : 1.0; }
// the demodulation: the history holds colour / albedo, so a texture's detail never goes through the history's bilinear blur or the neighbourhood clamp. (a floor keeps dark albedo from blowing up)
vec3 alb_at(vec2 uv) { vec3 a = texture(s_alb, uv).rgb; return t.d.x > 0.5 && a.r > 0.001 ? max(a, vec3(0.08)) : vec3(1.0); }      // (red 0: a plant's motion, no albedo)
// what the light is divided by: the albedo's brightness alone. (With its colour, light kept from a brown pixel times the albedo of a green one gives magenta: dots at the foot of the grass.)
vec3 alb_div(vec3 a) { return vec3(dot(a, vec3(0.30, 0.59, 0.11))); }
float lin(float d) { return t.q.z * t.q.y / (t.q.z - d * (t.q.z - t.q.y)); }

// the AO is noisy by design (8 samples, one of 16 rotations per pixel): 4 x 4 linear taps at half-texel offsets cover each rotation of the 4 x 4 pattern
// equally; the weights stop at depth edges. The noise turns into a smooth gradient
// (a surface that turns away from the eye changes depth along the 4 x 4 span: the weights compare against the plane through the centre, or the taps on its far side drop out unevenly
// and a stripe pattern is left, most of all when the AO is at half or quarter resolution)
float ao_blur(vec2 uv, float zc, vec2 slope) {
    if (t.q.x < 0.5) return 1.0;
    vec2 apx = 1.0 / vec2(textureSize(s_ao, 0));
    vec2 dsz = vec2(textureSize(s_depth, 0));
    float zl = lin(zc), sum = 0.0, wsum = 0.0;
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        vec2 o = uv + (vec2(x, y) - 1.5) * apx;
        vec2 oc = (floor(o * dsz) + 0.5) / dsz;                      // (the depth pixel this AO texel was computed for: the same one ao.frag chose)
        float pz = clamp(dot(slope, oc - uv), -0.08 * zl, 0.08 * zl);
        float dz = abs(lin(texture(s_depth, oc).r) - zl - pz);
        float w = exp(-dz / (0.02 * zl + 0.05));
        sum += texture(s_ao, o).r * w; wsum += w;
    }
    return sum / wsum;
}

// the air under the trees: damp and full of dust, it shows the sun where it comes through the crowns (shafts) and stays dark where it does not. A short walk from the eye through the canopy map.
// What it adds is light alone: the haze of the open land is in the shaders already
uint whash(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
float wh01(uint x) { return float(whash(x) & 0xffffffu) / 16777216.0; }
uint wih(ivec2 c, uint salt) { return whash(uint(c.x) * 0x9E3779B1u ^ whash(uint(c.y) + salt * 0x85ebca6bu)); }
float wnoise(vec2 p, uint s) {                                  // = vg_vnoise in src/gpu.c
    vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f); ivec2 c = ivec2(i);
    return mix(mix(wh01(wih(c, s)), wh01(wih(c + ivec2(1, 0), s)), f.x), mix(wh01(wih(c + ivec2(0, 1), s)), wh01(wih(c + ivec2(1, 1), s)), f.x), f.y);
}
bool g_air = false;                                     // the ray crosses air that glows (the woods', the mist): known by where it goes, not by how much this frame's few steps found
float in_wood(vec2 p) { return smoothstep(0.49, 0.57, 0.7 * wnoise(p * 0.0065, 7u) + 0.3 * wnoise(p * 0.021, 17u)); }      // (fl_wood in src/flora.c)
// (the model stands in a clearing that src/flora.c keeps free of trees: the woods' noise alone does not know it)
float wood_air(vec2 p) { vec2 q = max(t.mlo.xz - 22.0 - p, p - t.mhi.xz - vec2(22.0, 30.0)); return in_wood(p) * (t.mlo.w > 0.5 ? smoothstep(0.0, 12.0, max(q.x, q.y)) : 1.0); }
vec3 shafts(vec3 eye, vec3 d, float dist, float j) {
    if (t.mist.x <= 0.0 || t.can0.w < 0.5) return vec3(0.0);
    float len = min(dist, t.mist.y), sum = 0.0, air = 0.0, dt = len / float(int(t.d.w) / 100), mu = dot(d, t.sun.xyz);
    // only the woods hold such air. (The shade alone does not tell: with a low sun the shadow of one tree in a meadow is 75 m long, and stood there as a pillar of light)
    vec3 wd = vec3(wood_air(eye.xz), wood_air(eye.xz + d.xz * (len * 0.5)), wood_air(eye.xz + d.xz * len));
    if (wd.x + wd.y + wd.z <= 0.0) return vec3(0.0);
    g_air = true;
    for (int i = 0; i < int(t.d.w) / 100; i++) {
        float f = (float(i) + j) / float(int(t.d.w) / 100);
        vec3 p = eye + d * (len * f);
        float w = exp(-max(p.y - t.mist.z, 0.0) * t.mist.w);
        // only the air near crowns: a place is in the woods when some of its surroundings are in the shade
        float s = canopy_sun(s_can, p, t.can0, t.can1), a = canopy_sun(s_can, p + vec3(7.0, 0.0, 3.0), t.can0, t.can1), b = canopy_sun(s_can, p + vec3(-4.0, 0.0, -7.0), t.can0, t.can1);
        w *= f < 0.5 ? mix(wd.x, wd.y, f * 2.0) : mix(wd.y, wd.z, f * 2.0 - 1.0);
        air += w;
        sum += s * w * clamp(2.2 - s - a - b + 0.1, 0.0, 1.0);
    }
    float high = smoothstep(0.12, 0.45, t.sun.y), ph = mix(0.25, 0.13, high) + 1.6 * pow(max(mu, 0.0), 5.0) + 0.5 * max(mu, 0.0);      // (under a high sun the damp has gone: shafts toward the sun, but no grey veil over the rest)
    return t.sunc.rgb * (sum * dt * t.mist.x * ph) + t.amb.rgb * (air * dt * max(t.mist.x, 0.0015) * mix(0.55, 0.17, high));      // (and the sky's light: with the sun's alone the evening woods stood in brown smoke)
}

// the mist that lies in the valleys and on the water: cold air runs down and collects like water, so it has a level, with slow swells and torn wisps on top. rgb: its light, a: what comes through it
float ramp_in(float x) { return x <= 0.0 ? 0.0 : x < 14.0 ? x * x / 28.0 : x - 7.0; }      // the integral of clamp(x / 14, 0, 1)
vec4 valley_mist(vec3 eye, vec3 d, float dist, float j) {
    if (t.fog.x <= 0.0) return vec4(0.0, 0.0, 0.0, 1.0);
    float hi = t.fog.y + 9.0, t0 = 0.0, t1 = min(dist, 5000.0);
    if (eye.y > hi) { if (d.y > -1e-4) return vec4(0.0, 0.0, 0.0, 1.0); t0 = (hi - eye.y) / d.y; } else if (d.y > 1e-4) t1 = min(t1, (hi - eye.y) / d.y);
    if (t1 <= t0) return vec4(0.0, 0.0, 0.0, 1.0);
    g_air = true;
    float mu = dot(d, t.sun.xyz), T = 1.0, L = min(t1 - t0, 40.0 / t.fog.x); vec3 sum = vec3(0.0);      // (what lies behind that much mist is not seen)
    float ph = 0.22 + 0.9 * pow(max(mu, 0.0), 4.0) + 2.2 * pow(max(mu, 0.0), 40.0), up = max(t.sun.y, 0.05); int n = int(t.fog.w);
    float h0 = 1e9, h1 = -1e9;                          // where the ray is in the model
    if (t.mlo.w > 0.5) { vec3 id = 1.0 / (d + vec3(1e-7)), a = (t.mlo.xyz - eye) * id, b = (t.mhi.xyz - eye) * id, lo = min(a, b), up_ = max(a, b); h0 = max(max(lo.x, lo.y), max(lo.z, 0.0)); h1 = min(up_.x, min(up_.y, up_.z)); }
    for (int i = 0; i < n; i++) {
        float f0 = float(i) / float(n), f1 = float(i + 1) / float(n); f0 *= f0; f1 *= f1;      // (short steps near the eye)
        float s = t0 + L * mix(f0, f1, 0.35 + 0.3 * j); vec3 p = eye + d * s;
        float swell = textureLod(s_noise, vec3((p.x - t.fog.z) / 420.0, t.fog.z / 900.0, (p.z - t.fog.z * 0.6) / 420.0), 0.0).r;
        float wisp = s < 500.0 ? textureLod(s_noise, vec3((p.x - t.fog.z * 1.6) / 62.0, p.y / 24.0 + t.fog.z / 160.0, (p.z - t.fog.z) / 62.0), 0.0).r : 0.5;
        float top = t.fog.y + (swell - 0.5) * 16.0 * smoothstep(150.0, 40.0, L * (f1 - f0)) + (wisp - 0.62) * mix(13.0, 19.0, t.mhi.w) * smoothstep(mix(60.0, 130.0, t.mhi.w), 12.0, L * (f1 - f0)), below = top - p.y, gap = 1.0;
        if (t.mhi.w > 0.0) {                            // torn: banks that drift with the wind, long and flat, and clear air between them
            float bank = textureLod(s_noise, vec3((p.x - t.fog.z * 1.3) / 190.0, p.y / 40.0 + t.fog.z / 420.0, (p.z - t.fog.z * 0.8) / 120.0), 0.0).r;
            gap = mix(1.0, 1.7 * smoothstep(0.40, 0.66, bank * 0.62 + wisp * 0.38), t.mhi.w);
        }
        // its density grows with the depth under the top: the mean of that over the step, exactly (a ray that skims the top went through all or nothing of it with one sample a step, as dots)
        float b0 = top - (eye.y + d.y * (t0 + L * f0)), b1 = top - (eye.y + d.y * (t0 + L * f1)), k = abs(b1 - b0) < 0.05 ? clamp(below / 14.0, 0.0, 1.0) : (ramp_in(b1) - ramp_in(b0)) / (b1 - b0);
        if (h1 > h0) { float a0 = t0 + L * f0, a1 = t0 + L * f1; k *= 1.0 - max(min(a1, h1) - max(a0, h0), 0.0) / (a1 - a0); }
        k *= gap;
        if (k <= 0.0) continue;
        float a = 1.0 - exp(-t.fog.x * k * L * (f1 - f0)), in_ = max(below, 0.0) * t.fog.x * 0.5 / up;           // (how much mist the sun has crossed to get here)
        sum += (t.sunc.rgb * (ph * (0.75 * exp(-in_) + 0.25 * exp(-in_ * 0.2))) + t.amb.rgb * 0.95) * (T * a);
        T *= 1.0 - a;
        if (T < 0.02) { T = 0.0; break; }
    }
    return vec4(sum, T);
}

// the background: the sky, the sun's disc, the clouds in front of them; as light, exposed
// under water: what a ray meets, seen through it. col: what lies at the ray's end (light, exposed), dist: how far. The surface from below: straight up a round window onto the world above, past that a mirror of the deep;
// on the bed the light that the waves gather; the light fades with every metre, red first
vec3 dive(vec3 eye, vec3 d, float dist, vec3 col) {
    vec3 deep = vec3(0.010, 0.105, 0.135) * t.uw.w * exp(-0.045 * (t.uw.y - eye.y)), a = vec3(3.4, 1.0, 0.80) * t.uw.x; float up = d.y > 1e-3 ? (t.uw.y - eye.y) / d.y : 1e9;
    vec3 far_ = deep * (0.35 + 0.95 * smoothstep(-0.7, 0.9, d.y));
    if (up < dist) {
        vec2 p = (eye + d * up).xz; float w = wnoise(p * 0.55 + t.uw.z * 0.5, 91u) + 0.6 * wnoise(p * 1.7 - t.uw.z * 0.8, 92u) + 0.35 * wnoise(p * 4.3 + t.uw.z * 1.3, 93u) - 0.975, k = smoothstep(0.60, 0.72, d.y + 0.34 * w / (1.0 + 0.03 * up));
        col = mix(far_ * (1.0 + 2.6 * max(w, 0.0) - 0.5 * max(-w, 0.0)), col * 0.95 + deep * (1.4 * max(w, 0.0)), k); dist = up;
    } else {
        vec3 q = eye + d * dist; float under = max(t.uw.y - q.y, 0.0), fade = exp(-dist * 0.02) * smoothstep(0.0, 0.5, under) * exp(-under * 0.07); vec2 p = q.xz + q.y * 0.4;
        p += (vec2(wnoise(p * 1.1 + t.uw.z * 0.45, 94u), wnoise(p * 1.1 - t.uw.z * 0.45, 95u)) - 0.5) * 1.1; float c = pow(1.0 - abs(2.0 * wnoise(p * 1.5 + t.uw.z * 0.3, 96u) - 1.0), 6.0) + 0.7 * pow(1.0 - abs(2.0 * wnoise(p.yx * 2.4 - t.uw.z * 0.35, 97u) - 1.0), 6.0);
        col *= exp(-under * a * 0.8) * (1.0 + (c * 3.4 - 0.7) * fade);
    }
    vec3 T = exp(-dist * a); return col * T + far_ * (1.0 - T);
}
vec3 background(vec2 uv) {
    vec2 nd = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    vec4 a = t.inv_vp * vec4(nd, 0.0, 1.0), b = t.inv_vp * vec4(nd, 1.0, 1.0);
    vec3 eye = a.xyz / a.w, d = normalize(b.xyz / b.w - eye);
    vec3 col = sky_radiance(d, t.sun.xyz, t.sunc.rgb, t.sun.w, t.sky_h, t.sky_z, t.sky_g, t.air0, t.air1);
    if (t.sky_g.w > 0.0 && (ns.light.w <= 0.0 || dot(t.sun.xyz, ns.sun.xyz) > 0.99)) {                                              // the sun's disc (the look's sun_disc scales its size), hidden below the horizon; far brighter than the sky: the film and the bloom make the glare of it
        float r = 0.0047 * t.sky_g.w, cs = dot(d, t.sun.xyz);
        col += t.sunc.rgb * (60.0 * smoothstep(cos(r * 1.6), cos(r), cs) * smoothstep(0.0, 0.03, d.y));
    }
    col += ns.light.w > 0.0 ? night_sky(d, ns.light.rgb, ns.light.w) : vec3(0.0);
    // high ice clouds: thin, combed out by the wind, far above the others; the sun shines through them
    if (t.cl.y > 0.0 && d.y > 0.02) {
        vec2 q = (eye.xz + d.xz * (8500.0 / d.y)) * 0.00011 + t.cl2.xy * 0.00004;
        float w = cl_fbm(q * 0.55 + 3.7, 3);
        vec2 c = vec2(dot(q, vec2(0.82, 0.57)) * 0.55, dot(q, vec2(-0.57, 0.82)) * 2.4) + (w - 0.5) * 1.6;
        float ci = smoothstep(0.50, 0.86, cl_fbm(c * 1.9, 4) * 0.75 + w * 0.35) * smoothstep(0.02, 0.25, d.y);
        float mu = dot(d, t.sun.xyz);
        vec3 lc = t.sunc.rgb * (0.30 + 0.9 * pow(max(mu, 0.0), 12.0)) + t.amb.rgb * 0.7;
        col = mix(col, lc, ci * 0.42);
    }
    float j = fract(52.9829189 * fract(dot(floor(uv / t.p.xy) + 5.588238 * mod(t.d.z, 64.0), vec2(0.06711056, 0.00583715))));      // (interleaved gradient noise, another one each frame: the history averages it)
    vec4 c = clouds_march(eye, d, t.sun.xyz, t.sunc.rgb, t.amb.rgb, t.cl, t.cl2, int(t.d.w) % 100, j);
    vec4 m = valley_mist(eye, d, 1e5, j);
    if (t.sunc.w > 0.0) c.rgb += t.sunc.rgb * rainbow(d, t.sun.xyz) * t.sunc.w * smoothstep(-0.02, 0.06, d.y);
    return ((col * c.a + c.rgb) * m.a + m.rgb + shafts(eye, d, 1e6, j)) * t.d.y;
}

// the history between its pixels: a Catmull-Rom filter (4 x 4 texels in five bilinear looks, the corners left out). A plain bilinear look blurs a little, and as each frame looks at the last one's,
// a moving camera saw everything soft
#ifndef TAA_STILL
#define TAA_STILL 0.35
#define TAA_MOVE 0.12
#define TAA_LONG 0.7
#endif
vec3 sharp(sampler2D s, vec2 uv) {
    vec2 sz = 1.0 / t.p.xy, p = uv * sz, c = floor(p - 0.5) + 0.5, f = p - c;
    if (dot(abs(f), vec2(1.0)) < 0.01) return texture(s, uv).rgb;       // (nothing moves)
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w = w1 + w2;
    vec2 a = (c - 1.0) / sz, b = (c + w2 / w) / sz, d = (c + 2.0) / sz;
    vec4 r = vec4(texture(s, b).rgb, 1.0) * (w.x * w.y) + vec4(texture(s, vec2(b.x, a.y)).rgb, 1.0) * (w.x * w0.y) + vec4(texture(s, vec2(b.x, d.y)).rgb, 1.0) * (w.x * w3.y)
           + vec4(texture(s, vec2(a.x, b.y)).rgb, 1.0) * (w0.x * w.y) + vec4(texture(s, vec2(d.x, b.y)).rgb, 1.0) * (w3.x * w.y);
    return max(r.rgb / r.a, vec3(0.0));
}

// (the first frame must not touch the old picture: a new texture can hold anything, and 0 times 'not a number' is not 0)
vec3 averaged(vec3 c) { if (t.p.z >= 1.0) return c; return mix(texture(s_hist, v_uv).rgb, c, t.p.z); }
void main() {
    vec2 px = t.p.xy;
    float z0 = texture(s_depth, v_uv).r;
    float zl0 = lin(z0);                                                // (the derivatives are taken here, outside any branch)
    vec2 slope = vec2(dFdx(zl0), dFdy(zl0)) / px;                       // view distance per uv step, along the screen axes
    float aob = z0 < 1.0 ? ao_blur(v_uv, z0, slope) : 1.0;
    if (t.q.w > 1.5) { o_col = vec4(vec3(texture(s_ao, v_uv).r), 1.0); return; }
    if (t.q.w > 0.5) { o_col = vec4(vec3(aob), 1.0); return; }
    vec3 beam = vec3(0.0);
    vec3 bg = vec3(0.0);                                 // the background, where this pixel or a neighbour shows it
    bool sky0 = z0 >= 1.0 && t.sun.w > 0.0, solid = false, open_ = sky0;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { if (texture(s_depth, v_uv + vec2(x, y) * px).r >= 1.0) open_ = t.sun.w > 0.0; else solid = true; }
    if (open_) bg = hdr_enc(background(v_uv)); vec3 w_eye = vec3(0.0), w_d = vec3(0.0);
    if (t.uw.x > 0.0) { vec2 nd = vec2(v_uv.x * 2.0 - 1.0, 1.0 - v_uv.y * 2.0); vec4 a = t.inv_vp * vec4(nd, 0.0, 1.0), b = t.inv_vp * vec4(nd, 1.0, 1.0); w_eye = a.xyz / a.w; w_d = normalize(b.xyz / b.w - w_eye); if (open_) bg = hdr_enc(dive(w_eye, w_d, 1e8, hdr_dec(min(bg, vec3(0.985))))); }
    float still = texture(s_alb, v_uv).a;                // 1; less where something small and quick is in front (small.frag): last frame's picture knows nothing of it
    o_now = vec4(1.0);
    if (sky0 && !solid) {                                // open sky: last frame's, turned with the camera (it is infinitely far), smooths the clouds' steps
        vec3 col = bg;
        if (t.p.w > 1.5) {                               // an average of many frames that stand still (r_set_accumulate)
            if (still < 1.0) col = col * still + texture(s_cur, v_uv).rgb;
            o_ill = vec4(averaged(col), 6e4); o_col = vec4(o_ill.rgb, 1.0); return;
        }
        if (t.p.w > 0.5 && t.p.z < 1.0) {
            vec4 w = t.inv_vp * vec4(v_uv.x * 2.0 - 1.0, 1.0 - v_uv.y * 2.0, 1.0, 1.0), hc = t.prev_vp * (w / w.w);
            vec2 huv = vec2(hc.x / hc.w * 0.5 + 0.5, 0.5 - hc.y / hc.w * 0.5);
            if (hc.w > 0.0 && all(greaterThanEqual(huv, vec2(0.0))) && all(lessThanEqual(huv, vec2(1.0)))) {
                vec4 h = texture(s_chist, huv);
                if (h.a > 0.95) col = mix(clamp(h.rgb, bg - 0.2, bg + 0.2), bg, 0.08);      // (alpha 1: it was sky there too)
            }
        }
        if (still < 1.0) col = col * still + texture(s_cur, v_uv).rgb;      // (the target was black behind it)
        o_now = vec4(col, 1.0); o_ill = vec4(col, 6e4); o_col = vec4(col, still > 0.995 ? 1.0 : 0.5);      // (not to be taken for sky by the next frame: drops left trails)
        return;
    }
    vec3 acol = alb_at(v_uv), ac = alb_div(acol);
    vec3 cc = sky0 ? bg * still + (still < 1.0 ? texture(s_cur, v_uv).rgb : vec3(0.0)) : texture(s_cur, v_uv).rgb * ao_enc(aob);   // the colour; c is the light (colour / albedo)
    vec4 vm = vec4(0.0, 0.0, 0.0, 1.0);
    if (t.uw.x > 0.0 && !sky0) {
        vec4 b = t.inv_vp * vec4(v_uv.x * 2.0 - 1.0, 1.0 - v_uv.y * 2.0, z0, 1.0); cc = hdr_enc(dive(w_eye, w_d, length(b.xyz / b.w - w_eye), hdr_dec(min(cc, vec3(0.985))))); o_now = vec4(cc, 1.0);
        vec2 huv = v_uv; vec4 hc = t.prev_vp * (b / b.w); if (hc.w > 0.0) huv = vec2(hc.x / hc.w * 0.5 + 0.5, 0.5 - hc.y / hc.w * 0.5); bool in_ = t.p.w > 0.5 && all(greaterThanEqual(huv, vec2(0.0))) && all(lessThanEqual(huv, vec2(1.0)));
        vec3 h = in_ ? clamp(texture(s_chist, huv).rgb, cc - 0.05, cc + 0.05) : cc, o = mix(h, cc, max(t.p.z, 0.22)); if (t.p.w > 1.5) o = averaged(cc); o_ill = vec4(t.p.w > 1.5 ? o : o / ac, min(lin(z0), 6e4)); o_col = vec4(o, 0.0); return;      // (soft everywhere: a plain history does)
    }
    if (!sky0 && (t.mist.x > 0.0 || t.fog.x > 0.0 || t.sunc.w > 0.0)) {
        vec4 a = t.inv_vp * vec4(v_uv.x * 2.0 - 1.0, 1.0 - v_uv.y * 2.0, 0.0, 1.0), b = t.inv_vp * vec4(v_uv.x * 2.0 - 1.0, 1.0 - v_uv.y * 2.0, z0, 1.0);
        vec3 e = a.xyz / a.w, r = b.xyz / b.w - e;
        float dl = length(r), j = fract(52.9829189 * fract(dot(floor(v_uv / t.p.xy) + 5.588238 * mod(t.d.z, 64.0), vec2(0.06711056, 0.00583715))));
        vm = valley_mist(e, r / max(dl, 1e-3), dl, j); vm.rgb *= t.d.y;
        if (t.sunc.w > 0.0 && dl > 60.0) cc = hdr_enc(hdr_dec(cc) + t.sunc.rgb * rainbow(r / dl, t.sun.xyz) * t.sunc.w * t.d.y * (1.0 - exp(-(dl - 60.0) / 500.0)));
        if (vm.a < 1.0) cc = hdr_enc(hdr_dec(cc) * vm.a + vm.rgb);
        beam = hdr_enc(hdr_dec(cc) + shafts(e, r / max(dl, 1e-3), dl, j) * t.d.y) - cc;
        cc += beam;
    }
    if (t.p.w > 1.5) { o_ill = vec4(averaged(cc), min(z0 < 1.0 ? lin(z0) : 6e4, 6e4)); o_col = vec4(o_ill.rgb, 0.0); return; }      // (each pixel the plain mean of all it saw: every frame looks through another place in it)
    o_now = vec4(cc, 1.0);
    vec3 c = cc / ac;
    vec3 mn = c, mx = c, cmn = cc, cmx = cc, near_ = vec3(0.0); float nw = 0.0;
    float zc = z0, edge = 0.0;
    vec2 zuv = v_uv;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        vec2 o = v_uv + vec2(x, y) * px;
        float z = texture(s_depth, o).r;
        vec3 sc = z >= 1.0 && open_ ? bg : texture(s_cur, o).rgb * ao_at(o);
        vec3 an = alb_at(o);
        vec3 s = sc / alb_div(an);
        float sw = abs(lin(z) - zl0) < 0.12 * zl0 + 0.1 ? 1.0 : 0.02; near_ += sc * sw; nw += sw;      // (what lies around it at its own distance)
        mn = min(mn, s); mx = max(mx, s); cmn = min(cmn, sc); cmx = max(cmx, sc);
        edge = max(edge, max(abs(an.r - acol.r), max(abs(an.g - acol.g), abs(an.b - acol.b))));       // an edge between surfaces: the light of one is not the light of the other (a sky is another)
        if (z < zc) { zc = z; zuv = o; }                 // the closest neighbour's depth: edges follow the foreground
    }
    if (vm.a < 0.999) { vec3 a = hdr_enc(hdr_dec(cmn) * vm.a + vm.rgb), b = hdr_enc(hdr_dec(cmx) * vm.a + vm.rgb), m = 0.02 + abs(b - cmx) * 0.5; cmn = a - m; cmx = b + m; }      // (what the history may be, seen through the same mist)
    cmx += beam * 2.5;            // (the shafts are noisy, a few steps a frame: the history may be anywhere between none of them and rather more than this frame's, and so averages them)
    // (light that hangs in the air is not the surface's: kept as light / albedo, that of a dark pixel came back on a pale one many times too bright, as sparks along every edge)
    bool colour_hist = t.d.x < 0.5 || g_air || edge > 0.12;       // (no demodulation, or an edge: blend the colour itself, as before)
    float blend = mix(1.0, t.p.z, still);
    vec3 col = c;
    if (t.p.w > 0.5 && zc < 1.0) {
        vec4 w = t.inv_vp * vec4(zuv.x * 2.0 - 1.0, 1.0 - zuv.y * 2.0, zc, 1.0);
        w /= w.w;
        vec4 hc = t.prev_vp * w;
        vec2 huv = vec2(hc.x / hc.w * 0.5 + 0.5, 0.5 - hc.y / hc.w * 0.5);
        huv = v_uv + (huv - zuv) - mo_get(texture(s_alb, zuv)) * vec2(0.5, -0.5);                        // only the motion of the closest neighbour, applied to this pixel (its position is not ours: a static camera must give huv == v_uv)
        if (hc.w > 0.0 && all(greaterThanEqual(huv, vec2(0.0))) && all(lessThanEqual(huv, vec2(1.0)))) {
            // a blade's tip or a leaf thinner than a pixel is in one frame and not in the next: the neighbourhood of this frame alone would throw out what the last frames knew of it. So the bounds are taken
            // a little wider where the picture stands still, less where it moves (there the wrong history would trail)
            // what something nearer covered a frame ago has no history: the trunk that was there would trail over it
            vec4 was = textureGather(s_hist, huv, 3); float own = lin(z0) + hc.w - lin(zc), bare_ = z0 < 1.0 ? 1.0 - smoothstep(0.78, 0.90, max(max(was.x, was.y), max(was.z, was.w)) / max(own, 0.1)) : 0.0;
            if (bare_ > 0.0) {                                  // (= super.frag: what was in front may still be close by, only too thin for this frame)
                vec2 e = 1.5 * px; vec4 a_ = textureGather(s_depth, v_uv - e, 0), b_ = textureGather(s_depth, v_uv + e, 0), f_ = textureGather(s_depth, v_uv + vec2(e.x, -e.y), 0), g_ = textureGather(s_depth, v_uv + vec2(-e.x, e.y), 0), m_ = min(min(a_, b_), min(f_, g_));
                bare_ *= 1.0 - smoothstep(0.78, 0.90, max(max(was.x, was.y), max(was.z, was.w)) / max(lin(min(min(m_.x, m_.y), min(m_.z, m_.w))), 0.1));
            }
            blend = mix(blend, max(blend, 0.92), bare_); if (bare_ > 0.0) { vec3 fresh = mix(cc, clamp(near_ / nw + (cc - texture(s_cur, v_uv).rgb * ao_enc(aob)), cmn, cmx), 0.7 * bare_); c += (fresh - cc) / ac; cc = fresh; }      // (and as one frame alone is rough, its neighbours lend it theirs)
            float slow = 1.0 - smoothstep(0.0, 1.5, length((huv - v_uv) / px)); vec3 more = (cmx - cmn) * mix(TAA_MOVE, TAA_STILL, slow); cmn -= more; cmx += more; blend *= mix(1.0, TAA_LONG, slow * still);
            if (colour_hist) col = mix(clamp(sharp(s_chist, huv), cmn, cmx), cc, blend) / ac;
            else {
                // a pixel whose colour is saturated (a very bright light) has lost its light: colour / albedo then jumps with every texel of the albedo's detail and the neighbourhood is wide
                // and wrong. There the history is kept as it is (not clamped to that neighbourhood) and trusted more, so the detail does not sparkle
                vec3 hh = sharp(s_hist, huv);
                float satur = smoothstep(0.9, 1.0, max(cc.r, max(cc.g, cc.b)));
                col = mix(mix(clamp(hh, mn, mx), hh, satur), c, blend * (1.0 - 0.75 * satur));
            }
        }
    }
    o_ill = vec4(col, min(z0 < 1.0 ? lin(z0) : 6e4, 6e4));      // (a: how far away it was, to know next frame what has just been uncovered)
    o_col = vec4(col * ac, 0.0);                         // (alpha 0: not open sky)
}
