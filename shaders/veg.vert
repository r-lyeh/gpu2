#version 450
#extension GL_GOOGLE_include_directive : require
// the grass: tufts of 3 blades (a triangle each, 9 vertices), or cards far out. No vertex buffer: grass.comp has listed the tufts in view with all their blades share; here the blades are bent.
// (The trees and bushes are tree.vert's.)
// Wind: a gust that travels downwind, a sway at the plant's own phase; the tip takes the push.
//@msl 1 0 0 0 0
//@msl 0 0 1 0 0
#include "wind.glsl"
struct Tuft { vec4 p; uvec4 q; };                               // see grass.comp
layout(std430, set = 0, binding = 0) readonly buffer I { Tuft tuft[]; };
layout(set = 1, binding = 0) uniform V {
    mat4 view_proj;
    vec4 cam;               // xyz, w: the fog's density
    vec4 hp;                // hmin, hrange, the height window's size, w: how many flowers (grass.comp)
    vec4 wd;                // x: time (s), y: density scale (the planner), z: tree line (m), w: the grass's height
    vec4 wind;              // xy: the direction it blows toward (unit), z: strength (0: still, 1: a breeze, 2: a storm), w: the fog's falloff with altitude
    vec4 k;                 // radius, cell, density (0..1), x: 1 when a model stands on the terrain
    vec4 lv[8];             // the virtual texture's levels (see terrain.frag; [6], [7]: the model's bounds)
    vec4 cells;             // per ring: its cell (m)
    vec4 blades;            // per ring: the blades across a card (0: tufts)
    vec4 cl;                // the clouds (cloud.glsl)
    vec4 cl2;
    vec4 sunv;              // xyz: where the sun's light goes, w: 1 to cull the grass outside the view
    vec4 rk;                // the rocks (scatter.comp): x density (0: none), y their cell (m); the grass and the bushes do not grow under one
    vec4 ring;              // the ring being made (grass.comp): x: where it starts to fade in (m), y: where it is full (the ring inside's outer radius, 0 for the first ring), z: the last ring's outer radius (the blades shrink toward it), w: the ring's number. Drawing (veg.vert): x: the list's first tuft, y: 1 for cards, z: how near the flowers' heads are sock.vert's (m)
    vec4 ring_dt;           // x: seconds since the last frame (0: nothing to tell of how things moved)
} v;

layout(location = 0) out vec3 v_wp;
layout(location = 1) out vec3 v_col;            // albedo, linear
layout(location = 2) out vec4 v_misc;           // x: shade (cheap occlusion), y: the sun's shadow, z: how high the sun stands over the slope it grows on (the sine), w: the sky the ground sees
layout(location = 3) out float v_fog;
layout(location = 4) out vec3 v_view;
layout(location = 5) out float v_cs;
layout(location = 6) out vec4 v_sh;             // a card: x across, y up, z the card's seed + 1, w the number of blades across

layout(location = 7) out vec2 v_mo;             // how far it moved since the last frame (motion.glsl)

const float TAU = 6.2831853;
uint hash(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
float h01(uint x) { return float(hash(x) & 0xffffffu) / 16777216.0; }
// the fog's share of the colour: 1 - the transmittance through a fog whose density falls off with altitude (exp(-k y), k = the look's fog_falloff), integrated along the ray from the eye to the point
float fog_amount(vec3 eye, vec3 p, float dens, float k) {
    float len = length(p - eye), a = k * (p.y - eye.y);
    float f = abs(a) < 1e-3 ? exp(-k * eye.y) : exp(-k * eye.y) * (1.0 - exp(-a)) / a;
    return 1.0 - exp(-len * dens * f);
}

void main() {
    Tuft s = tuft[uint(v.ring.x + 0.5) + uint(gl_InstanceIndex)];
    uint hh = s.q.x;
    vec4 a0 = unpackUnorm4x8(s.q.y), a1 = unpackUnorm4x8(s.q.z);
    vec2 wnd = unpackHalf2x16(s.q.w), pos = s.p.xz;
    float y = s.p.y, fade = wg_share(s.p.w), sc = v.wd.w, shade, d = length(pos - v.cam.xz);
    vec3 col = a0.rgb * a0.rgb, P; vec2 dw = wg_diff(s.p.w), mv = vec2(0.0); v_mo = vec2(0.0);
    int vi = gl_VertexIndex, rs = int(a1.w * 255.0 + 0.5), ringno = rs & 3;      // (and in the other six bits how high the sun stands over the slope)
    v_sh = vec4(0.0);
    if (v.ring.y > 0.5) {                                       // a card of blades: two crossed quads, the blades are cut out by the pixel stage
        int qd = vi / 6, q = vi % 6;
        float ci = (q == 1 || q == 3 || q == 4) ? 1.0 : 0.0, cj = (q == 2 || q == 4 || q == 5) ? 1.0 : 0.0;
        float a = TAU * h01(hh + 7u) + (1.2 + 0.7 * h01(hh + 43u)) * float(qd);
        vec2 bd = vec2(cos(a), sin(a));
        float Hc = (0.34 + 0.4 * h01(hh + 13u)) * sc * fade;
        vec2 bp = pos + bd * (ci - 0.5) * (1.1 * v.cells[ringno]);
        vec2 sway = wnd * Hc * 0.8;
        P = vec3(bp.x + sway.x * cj, y - 0.02 + Hc * cj, bp.y + sway.y * cj); mv = dw * Hc * 0.8 * cj;
        shade = mix(0.16, 1.0, cj);
        col *= mix(vec3(0.72, 0.88, 0.70), vec3(1.18, 1.14, 0.88), cj);
        v_sh = vec4(ci, cj, 1.0 + h01(hh + 41u) * 50.0 + float(qd) * 7.0, max(v.blades[ringno], 2.0));
    } else {                                                    // a tuft: 3 blades
        int b = vi / 3, corner = vi % 3;
        uint hb = hh + uint(b) * 0x9E3779B1u;
        float a = TAU * h01(hb + 7u), H = (0.30 + 0.55 * h01(hb + 13u) * h01(hb + 17u) + 0.15 * h01(hb + 19u)) * sc * fade, w = 0.055 * (0.7 + 0.7 * h01(hb + 21u)) * (1.0 + d * 0.05), ra = TAU * h01(hb + 29u);
        vec2 bd = vec2(cos(a), sin(a)), perp = vec2(-bd.y, bd.x), base = pos + vec2(cos(ra), sin(ra)) * 0.14 * h01(hb + 31u);
        int fl = b == 0 ? int(a1.z * 255.0 + 0.5) : 0;          // (a flower: this blade is only a head, a small triangle where its tip would be; the other two hide that it has no stem)
        if (fl > 0 && fl < 5 && d < v.ring.z) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); v_wp = v_col = v_view = vec3(0.0); v_misc = vec4(0.0); v_fog = v_cs = 0.0; return; }      // (near the camera the head has petals: sock.vert draws it)
        if (fl == 5) {                                          // a seed head: long and thin, over the leaves, straw to purple
            H = max(H, 0.55 * sc * fade) * (1.10 + 0.30 * h01(hb + 5u)); float up = corner == 2 ? 1.0 : 0.0, lg = 0.17 * sc * (0.8 + 0.5 * h01(hb + 6u)), sz = 0.0065 * (1.0 + d * 0.14);
            vec2 top = base + perp * (0.6 * H * (h01(hb + 37u) - 0.5)) + wnd * H * (0.75 + 0.35 * up); P = vec3(top.x, y + H * (0.98 - 0.10 * min(dot(wnd, wnd), 1.0)) + lg * up, top.y) + (corner == 2 ? vec3(0.0) : vec3(bd.x, 0.0, bd.y) * (corner == 0 ? -sz : sz));
            vec3 own = col; shade = 0.95; mv = dw * H * (0.75 + 0.35 * up); col = mix(vec3(0.42, 0.34, 0.17), vec3(0.30, 0.20, 0.19), h01(hb + 8u) * h01(hb + 8u)) * (0.8 + 0.4 * h01(hb + 9u)); { float gr = smoothstep(0.35, 0.28, own.b / max(own.r, 1e-3)) * smoothstep(0.17, 0.24, own.r); col = mix(col, own * 1.08, gr * (0.4 + 0.6 * smoothstep(5.0, 22.0, d))); }
        } else if (fl > 0) {
            H = max(H, 0.42 * sc * fade);
            vec2 top = base + perp * (0.5 * H * (h01(hb + 37u) - 0.5)) + wnd * H * 0.7;
            float sz = (fl == 2 ? 0.030 : 0.040) * (1.0 + d * 0.09);
            P = vec3(top.x, y + H * 1.02, top.y) + (corner == 2 ? vec3(0.0, sz, 0.0) : vec3(bd.x, -0.5, bd.y) * (corner == 0 ? -sz : sz) * vec3(1.0, corner == 0 ? -1.0 : 1.0, 1.0));
            shade = 0.9; mv = dw * H * 0.7;
            col = fl == 1 ? vec3(0.60, 0.58, 0.50) : fl == 2 ? vec3(0.62, 0.42, 0.03) : fl == 4 ? vec3(0.55, 0.035, 0.015) : vec3(0.24, 0.12, 0.40);
        } else if (corner == 2) {
            vec2 away = base - v.cam.xz;                        // the blades near the camera bend away from it and lower their tips (the camera stands for what moves through the grass)
            float da = length(away), push = (1.0 - smoothstep(0.6, 3.2, da)) * 0.55;
            vec2 tip = base + perp * (0.9 * H * (h01(hb + 37u) - 0.5)) + wnd * H * 0.8 + (da > 1e-3 ? away / da : vec2(0.0)) * push * H;
            P = vec3(tip.x, y + H * 0.93 * (1.0 - 0.4 * push), tip.y);
            shade = 1.0; mv = dw * H * 0.8;
            col *= vec3(1.18, 1.14, 0.88);                 // straw tips over greener bases
        } else {
            vec2 bp = base + bd * (corner == 0 ? -0.5 : 0.5) * w;
            P = vec3(bp.x, y - 0.02, bp.y);
            shade = 0.16;
            col *= vec3(0.72, 0.88, 0.70);
        }
    }
    v_wp = P; v_col = col;
    v_misc = vec4(shade, a0.a, float(rs >> 2) / 31.5 - 1.0, a1.x);
    v_cs = a1.y;
    v_view = v.cam.xyz - P;
    v_fog = fog_amount(v.cam.xyz, P, v.cam.w, v.wind.w);
    gl_Position = v.view_proj * vec4(P, 1.0);
    if (v.ring_dt.x > 0.0) { vec4 q = v.view_proj * vec4(P - vec3(mv.x, 0.0, mv.y), 1.0); if (min(q.w, gl_Position.w) > 0.1) v_mo = gl_Position.xy / gl_Position.w - q.xy / q.w; }
}
