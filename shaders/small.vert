#version 450
#extension GL_GOOGLE_include_directive : require
#include "canopy.glsl"
// everything small that moves: falling leaves, pollen, fireflies, butterflies, birds, rain, snow (src/small.c). No buffer and no simulation: where the thing number i is follows from i and the time.
// The things of a kind fill a box round the camera that repeats, so walking always finds new ones; which of them exist (in the woods? over a meadow?) and how far they can be seen (their size in pixels) is decided here.
layout(set = 0, binding = 0) uniform sampler2D s_hm;
layout(set = 0, binding = 1) uniform sampler2D s_can;
layout(set = 1, binding = 0) uniform S {
    mat4 vp;
    vec4 cam;               // xyz, w: the time (s)
    vec4 rt, up;            // the camera's right and up; rt.w: pixels per radian, up.w: the least size in pixels
    vec4 sun, sunc, amb;    // toward the light (w: the kind), its colour (w: the exposure), the sky's light (w: how many there are)
    vec4 box;               // xyz: the box, w: a thing's size (m)
    vec4 wind;              // xy: where it blows, z: its strength, w: autumn 0..1
    vec4 hp;                // the height texture: lowest, range, side; w: the water's level
    vec4 can0, can1;
} u;
layout(location = 0) out vec2 v_q;                      // -1..1 across the thing
layout(location = 1) out vec4 v_c;                      // its light (exposed), how solid it is
layout(location = 2) flat out ivec2 v_k;                // the kind, a number of its own
uint sh(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
float h01(uint x) { return float(sh(x) & 0xffffffu) / 16777216.0; }
uint ih(ivec2 c, uint s) { return sh(uint(c.x) * 0x9E3779B1u ^ sh(uint(c.y) + s * 0x85ebca6bu)); }
float vn(vec2 p, uint s) { vec2 i = floor(p), f = p - i; f = f * f * (3.0 - 2.0 * f); ivec2 c = ivec2(i); return mix(mix(h01(ih(c, s)), h01(ih(c + ivec2(1, 0), s)), f.x), mix(h01(ih(c + ivec2(0, 1), s)), h01(ih(c + ivec2(1, 1), s)), f.x), f.y); }
float wood(vec2 p) { return 0.7 * vn(p * 0.0065, 7u) + 0.3 * vn(p * 0.021, 17u); }      // = fl_wood in src/flora.c
float land(vec2 p) { return u.hp.x + u.hp.y * textureLod(s_hm, p / u.hp.z + 0.5, 0.0).r; }
void none() { gl_Position = vec4(0.0, 0.0, 2.0, 1.0); v_q = vec2(0.0); v_c = vec4(0.0); }
void main() {
    int kind = int(u.sun.w + 0.5), side = gl_VertexIndex / 6; uint id = uint(gl_InstanceIndex), h = sh(id * 0x9E3779B1u + uint(kind) * 7919u);
    const vec2 Q[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));
    vec2 q = Q[gl_VertexIndex % 6]; float t = u.cam.w, r1 = h01(h + 1u), r2 = h01(h + 2u), r3 = h01(h + 3u), r4 = h01(h + 4u);
    v_k = ivec2(kind, int(h & 0xffffu)); v_q = q;
    vec3 base = vec3(r1, r2, r3) * u.box.xyz, drift = vec3(0.0), W = vec3(u.wind.x, 0.0, u.wind.y) * u.wind.z;
    if (kind == 0) drift = vec3(W.x * 0.9 * t, -(0.7 + 0.5 * r4) * t, W.z * 0.9 * t);
    else if (kind == 1) drift = W * 0.25 * t + vec3(0.0, -0.02 * t, 0.0);
    else if (kind == 5) drift = W * 2.2 * t + vec3(0.0, -(7.5 + 2.0 * r4) * t, 0.0);
    else if (kind == 6) drift = W * 1.1 * t + vec3(0.0, -(1.0 + 0.6 * r4) * t, 0.0);
    vec3 p = base + drift; 
    if (kind != 4 && kind < 7) p = p - floor((p - u.cam.xyz) / u.box.xyz + 0.5) * u.box.xyz;
    float gone = 0.0, size = u.box.w * (0.7 + 0.6 * r4), solid = 1.0; vec3 col = vec3(1.0), ax = u.rt.xyz, ay = u.up.xyz; vec2 e = abs(p.xz - u.cam.xz) / (u.box.xz * 0.5);
    float edge = smoothstep(1.0, 0.75, max(e.x, e.y));
    if (kind == 0) {                                            // a leaf: it swings and turns on its way down, only under trees
        float w = 1.3 + 1.2 * r3; p += vec3(sin(t * w + r1 * 40.0), 0.25 * cos(2.0 * t * w + r1 * 80.0), cos(t * w * 0.8 + r2 * 40.0)) * 0.45;
        float g = land(p.xz); if (p.y < g || p.y > g + 13.0 || g < u.hp.w + 0.5 || smoothstep(0.49, 0.57, wood(p.xz)) < h01(h + 9u) + 0.02 || canopy_sky(s_can, vec3(p.x, g + 1.0, p.z), u.can0, u.can1) > 0.97) { none(); return; }
        float a = t * w + r2 * 30.0, b = t * w * 1.7 + r3 * 30.0; ax = vec3(cos(a), sin(b) * 0.6, sin(a)); ay = normalize(cross(ax, vec3(sin(b), cos(b), 0.3)));
        vec3 green = vec3(0.10, 0.16, 0.03), gold = mix(vec3(0.42, 0.24, 0.03), vec3(0.34, 0.10, 0.02), h01(h + 12u)); col = mix(green, gold, max(u.wind.w, 0.35 * step(0.4, r1)));
        float s = canopy_sun(s_can, p, u.can0, u.can1); col *= u.sunc.rgb * s * (0.25 + 0.75 * abs(dot(normalize(cross(ax, ay)), u.sun.xyz))) + u.amb.rgb * 0.8;
    } else if (kind == 1) {                                     // pollen and dust: seen only where the light passes
        p += vec3(sin(t * 0.7 + r1 * 40.0), 0.6 * sin(t * 0.5 + r2 * 40.0), cos(t * 0.6 + r3 * 40.0)) * 0.25;
        float g = land(p.xz); if (p.y < g || p.y > g + 9.0) { none(); return; }
        vec3 d = normalize(p - u.cam.xyz); float mu = max(dot(d, u.sun.xyz), 0.0);
        col = u.sunc.rgb * canopy_sun(s_can, p, u.can0, u.can1) * (0.05 + 1.3 * pow(mu, 6.0)); solid = 0.8;
    } else if (kind == 2) {                                     // a firefly: a slow wander, low over the grass near a wood, with a glow that comes and goes
        float a = t * (0.25 + 0.2 * r4) + r1 * 60.0; p.xz += vec2(sin(a) + 0.5 * sin(2.3 * a + r2 * 9.0), cos(a * 0.9) + 0.5 * cos(1.9 * a + r3 * 9.0)) * 1.6;
        float g = land(p.xz), wd = wood(p.xz); p.y = g + 0.25 + 2.0 * r2 * r2 + 0.3 * sin(a * 2.7);
        if (g < u.hp.w + 0.3 || g > 60.0 || smoothstep(0.42, 0.52, wd) * smoothstep(0.66, 0.58, wd) < r3) { none(); return; }
        float b = fract(t * (0.16 + 0.10 * r4) + r1), on = smoothstep(0.0, 0.05, b) * smoothstep(0.34, 0.12, b); if (on <= 0.0) { none(); return; }
        col = vec3(0.62, 1.0, 0.16) * 0.55 * on; solid = 0.0;
    } else if (kind == 3) {                                     // a butterfly: two wings that clap, a path with sudden turns
        float a = t * 0.35 + r1 * 60.0, k = floor(t * 1.3 + r2 * 9.0), f = fract(t * 1.3 + r2 * 9.0); f = f * f * (3.0 - 2.0 * f);
        vec3 j0 = vec3(h01(h + uint(k) * 3u + 20u), h01(h + uint(k) * 3u + 21u), h01(h + uint(k) * 3u + 22u)), j1 = vec3(h01(h + uint(k) * 3u + 23u), h01(h + uint(k) * 3u + 24u), h01(h + uint(k) * 3u + 25u));
        vec3 off = mix(j0, j1, f) - 0.5; p.xz += vec2(sin(a), cos(a * 1.3)) * 2.2 + off.xz * 1.1; float g = land(p.xz); p.y = g + 0.45 + 0.9 * r3 + off.y * 0.7;
        if (g < u.hp.w + 0.6 || g > 55.0 || wood(p.xz) > 0.53) { none(); return; }
        float yaw = a * 1.7 + off.x * 5.0, fl = sin(t * 26.0 + r1 * 50.0) * 0.95 + 0.25, sg = side == 0 ? 1.0 : -1.0; vec3 fw = vec3(sin(yaw), 0.15, cos(yaw)), rt = normalize(cross(fw, vec3(0, 1, 0)));
        ax = (rt * cos(fl) * sg + vec3(0, 1, 0) * sin(fl)); ay = fw; v_q = vec2(q.x * 0.5 + 0.5, q.y); p += ax * size * (v_q.x - 0.0) * 1.0 - ax * size * q.x; 
        int c = int(h01(h + 30u) * 4.0); col = c == 0 ? vec3(0.75, 0.72, 0.60) : c == 1 ? vec3(0.70, 0.55, 0.06) : c == 2 ? vec3(0.60, 0.20, 0.03) : vec3(0.14, 0.24, 0.60);
        col *= u.sunc.rgb * canopy_sun(s_can, p, u.can0, u.can1) * (0.4 + 0.6 * abs(dot(normalize(cross(ax, ay)), u.sun.xyz))) + u.amb.rgb;
    } else if (kind == 4) {                                     // birds: a loose flock that circles high over the valley, and one or two that sail alone
        int fk = int(id) / 14; bool lone = int(id) % 14 == 13; uint fh = sh(uint(fk) * 77u + 5u); float R = (lone ? 60.0 : 130.0) + 90.0 * h01(fh), sp = lone ? 9.0 : 13.0, a = t * sp / R + h01(fh + 1u) * 6.2832 + (lone ? 2.0 : 0.0);
        vec2 c = floor(u.cam.xz / 500.0 + 0.5) * 500.0 + (vec2(h01(fh + 2u), h01(fh + 3u)) - 0.5) * 260.0;
        vec3 fo = lone ? vec3(0.0) : vec3((r1 - 0.5) * 26.0 + 3.0 * sin(t * 0.6 + r2 * 9.0), (r2 - 0.5) * 9.0 + 1.5 * sin(t * 0.8 + r3 * 9.0), (r3 - 0.5) * 26.0);
        p = vec3(c.x + cos(a) * R, 0.0, c.y + sin(a) * R) + fo; float gull = step(land(c), u.hp.w - 0.5) * step(-1e4, u.hp.w); p.y += gull > 0.5 ? u.hp.w + 9.0 + 16.0 * h01(fh + 4u) : max(u.hp.w + 48.0, land(c) + 26.0) + 40.0 * h01(fh + 4u);      // (over the water: gulls, low and white)
        vec3 fw = vec3(-sin(a), 0.0, cos(a)), rt = normalize(cross(fw, vec3(0, 1, 0)) + vec3(0, 0.25, 0)); size *= lone && gull < 0.5 ? 2.4 : 1.0 + 0.7 * gull;
        float fl = lone ? 0.18 + 0.06 * sin(t + r1) : 0.15 + 0.65 * sin(t * (9.0 + 3.0 * r4) + r1 * 40.0) * smoothstep(-0.4, 0.3, sin(t * 0.9 + r2 * 30.0)), sg = side == 0 ? 1.0 : -1.0;
        ax = rt * sg * cos(fl) + vec3(0, 1, 0) * sin(fl); ay = fw * 0.55; v_q = vec2(q.x * 0.5 + 0.5, q.y); p += ax * size * v_q.x - ax * size * q.x;
        col = mix(vec3(0.035), vec3(0.62, 0.63, 0.65) * (v_q.x > 0.86 ? 0.25 : 1.0), gull) * (u.sunc.rgb * 0.5 + u.amb.rgb * 1.5); edge = smoothstep(420.0, 330.0, length(p.xz - u.cam.xz));
    } else if (kind == 5) {                                     // a drop of rain: the line that it draws in 1/50 s
        vec3 v = normalize(W * 2.2 + vec3(0.0, -8.0, 0.0)); ay = v; ax = normalize(cross(v, p - u.cam.xyz)); float g = land(p.xz);
        if (p.y < max(g, u.hp.w) || canopy_sky(s_can, p, u.can0, u.can1) < r1 * 0.9) { none(); return; }      // (few under the trees)
        vec3 d = normalize(p - u.cam.xyz); col = u.amb.rgb * 1.25 + u.sunc.rgb * (0.05 + 0.5 * pow(max(dot(d, u.sun.xyz), 0.0), 8.0)); solid = 0.75;
    } else if (kind == 7) {                                     // gnats: a cloud of them dances over one spot in the last sun, by the water and at the edge of the woods
        int c = int(id) / 40; uint ch = sh(uint(c) * 131u + 9u); vec2 o = vec2(h01(ch), h01(ch + 1u)) * u.box.x; o -= floor((o - u.cam.xz) / u.box.xz + 0.5) * u.box.xz; float g = land(o), w = wood(o);
        if (g < u.hp.w + 0.05 || (g > u.hp.w + 2.2 && abs(w - 0.51) > 0.03)) { none(); return; }
        float a = t * (1.6 + 2.0 * r4) + r1 * 40.0; p = vec3(o.x, g + 1.7 + 0.5 * h01(ch + 2u), o.y) + vec3((r1 - 0.5) * 0.9 + 0.16 * sin(a * 1.7), (r2 - 0.5) * 1.1 + 0.30 * sin(a) + 0.12 * sin(a * 2.9 + 1.0), (r3 - 0.5) * 0.9 + 0.16 * cos(a * 1.3)) + W * 0.10 * sin(t * 0.4 + h01(ch) * 9.0);
        vec3 d = normalize(p - u.cam.xyz); col = u.sunc.rgb * canopy_sun(s_can, p, u.can0, u.can1) * (0.10 + 1.7 * pow(max(dot(d, u.sun.xyz), 0.0), 5.0)) + u.amb.rgb * 0.12; solid = 0.9; edge = smoothstep(24.0, 16.0, length(p - u.cam.xyz));
    } else if (kind == 8) {                                     // a bat: quick turns over the clearing and the shore
        float a = t * (0.42 + 0.16 * r4) + r1 * 60.0; vec2 c = floor(u.cam.xz / 60.0 + 0.5) * 60.0, q0 = vec2(sin(a) + 0.55 * sin(2.7 * a + r2 * 9.0) + 0.22 * sin(6.1 * a), cos(a * 1.2) + 0.55 * cos(2.3 * a + r3 * 9.0) + 0.22 * cos(5.3 * a)), dq = vec2(cos(a) + 1.485 * cos(2.7 * a + r2 * 9.0) + 1.342 * cos(6.1 * a), -1.2 * sin(a * 1.2) - 1.265 * sin(2.3 * a + r3 * 9.0) - 1.166 * sin(5.3 * a));
        p.xz = c + q0 * 17.0; p.y = max(land(c), u.hp.w) + 6.0 + 5.0 * r2 + 1.8 * sin(a * 3.1); p.y = max(p.y, max(land(p.xz), u.hp.w) + 2.5); vec3 fw = normalize(vec3(dq.x, 0.0, dq.y)), rt = normalize(cross(fw, vec3(0, 1, 0)));
        float fl = 0.15 + 0.85 * sin(t * (34.0 + 8.0 * r4) + r1 * 40.0), sg = side == 0 ? 1.0 : -1.0; ax = rt * sg * cos(fl) + vec3(0, 1, 0) * sin(fl); ay = fw * 0.62; v_q = vec2(q.x * 0.5 + 0.5, q.y); p += ax * size * v_q.x - ax * size * q.x;
        col = vec3(0.020, 0.017, 0.015) * (u.sunc.rgb * 0.3 + u.amb.rgb * 1.2); edge = 1.0; v_k.x = 4;
    } else if (kind == 9) {                                     // a dragonfly: it stands in the air over the water's edge, then it is somewhere else
        float k = floor(t * 0.55 + r2 * 9.0), f = smoothstep(0.80, 1.0, fract(t * 0.55 + r2 * 9.0)); vec2 o = vec2(r1, r3) * u.box.x; o -= floor((o - u.cam.xz) / u.box.xz + 0.5) * u.box.xz;
        vec2 j0 = vec2(h01(h + uint(k) * 2u + 20u), h01(h + uint(k) * 2u + 21u)), j1 = vec2(h01(h + uint(k) * 2u + 22u), h01(h + uint(k) * 2u + 23u)); p.xz = o + (mix(j0, j1, f) - 0.5) * 6.0; float g = land(p.xz);
        if (g > u.hp.w + 0.5 || g < u.hp.w - 1.6) { none(); return; }
        p.y = max(g, u.hp.w) + 0.35 + 0.9 * r4 + 0.05 * sin(t * 3.0 + r1 * 9.0); vec2 to = j1 - j0; float yaw = atan(to.x, to.y); vec3 fw = vec3(sin(yaw), 0.05, cos(yaw)), rt = normalize(cross(fw, vec3(0, 1, 0)));
        if (side == 0) { ax = normalize(cross(fw, p - u.cam.xyz)) * 0.16; ay = fw; col = mix(vec3(0.02, 0.16, 0.42), vec3(0.03, 0.30, 0.16), step(0.6, h01(h + 40u))); }      // its body
        else { ax = rt * 1.15; ay = fw * 0.42; p += fw * size * 0.35; col = vec3(0.50, 0.55, 0.58); solid = 0.42; }                      // its wings, a blur
        v_k.x = 9 + side; col *= u.sunc.rgb * canopy_sun(s_can, p, u.can0, u.can1) * 0.8 + u.amb.rgb; edge = smoothstep(22.0, 17.0, length(p.xz - u.cam.xz));
    } else if (kind == 10) {                                    // ducks: a few families on the open water, each bird with a way of its own
        int fk = int(id) / 5; uint fh = sh(uint(fk) * 313u + 3u); vec2 o = vec2(h01(fh), h01(fh + 1u)) * u.box.x; o -= floor((o - u.cam.xz) / u.box.xz + 0.5) * u.box.xz;
        float a = t * 0.022 * (1.0 + h01(fh + 2u)) + h01(fh + 3u) * 6.2832, b = t * 0.09 + r1 * 40.0; vec2 c = o + vec2(cos(a), sin(a)) * 9.0, dc = vec2(-sin(a), cos(a)) + 0.6 * vec2(cos(b), -sin(b * 0.8)); p.xz = c + (vec2(r2, r3) - 0.5) * 5.0 + vec2(sin(b), cos(b * 0.8)) * 0.8;
        if (land(o) > u.hp.w - 1.2 || land(p.xz) > u.hp.w - 0.35) { none(); return; }
        size = 0.27 * (0.92 + 0.16 * r4); p.y = u.hp.w + size * 0.50 + 0.012 * sin(t * 1.9 + r1 * 30.0); vec2 hd = normalize(dc); vec3 to = p - u.cam.xyz, rt = normalize(vec3(-to.z, 0.0, to.x)); float s = dot(vec3(hd.x, 0.0, hd.y), rt);
        ax = rt * (s < 0.0 ? -1.0 : 1.0) * (0.52 + 0.48 * abs(s)); ay = vec3(0, 1, 0); v_k.x = 11; v_k.y = h01(h + 50u) < 0.5 ? 0 : 1; edge = smoothstep(180.0, 140.0, length(to));
        col = u.sunc.rgb * canopy_sun(s_can, p, u.can0, u.can1) * (0.30 + 0.45 * max(dot(-normalize(to), u.sun.xyz), 0.0)) + u.amb.rgb * 0.8;
    } else {                                                    // a flake
        p += vec3(sin(t * 1.1 + r1 * 40.0), 0.0, cos(t * 0.9 + r2 * 40.0)) * 0.3; float g = land(p.xz);
        if (p.y < max(g, u.hp.w) || canopy_sky(s_can, p, u.can0, u.can1) < r1 * 0.8) { none(); return; }
        col = u.amb.rgb * 1.5 + u.sunc.rgb * 0.35 * canopy_sun(s_can, p, u.can0, u.can1); solid = 0.9;
    }
    float d = max(length(p - u.cam.xyz), 0.05), px = 2.0 * size / d * u.rt.w; vec2 half_ = vec2(size);
    bool glow = kind == 1 || kind == 2 || kind == 6 || kind == 7;
    if (kind == 5) { half_ = vec2(0.004, 0.085); px = 2.0 * half_.x / d * u.rt.w; float m = max(0.8 / px, 1.0); half_.x *= m; solid *= clamp(px * 2.4, 0.30, 1.0) * smoothstep(0.35, 0.9, d); }      // (thinner than a pixel: a pixel wide and as much fainter)
    else if (glow) { float m = max((kind == 2 ? 2.6 : kind == 7 ? 1.4 : 1.7) / px, 1.0), k = 1.0 / (m * m); half_ *= m; if (kind == 2) col *= min(k * 14.0, 1.0); else solid *= kind == 6 ? clamp(k * 2.5, 0.40, 1.0) : min(k * (kind == 7 ? 7.0 : 3.0), 1.0); solid *= smoothstep(0.15, 0.6, d); }
    else gone = 1.0 - smoothstep(u.up.w, u.up.w * 1.5, px);
    solid *= edge * (1.0 - gone); if (kind == 2) col *= edge;
    if (solid <= 0.004 && kind != 2) { none(); return; }
    p += ax * half_.x * q.x + ay * half_.y * q.y;
    v_c = vec4(col * u.sunc.w, solid);
    gl_Position = u.vp * vec4(p, 1.0);
}
