#version 450
#extension GL_GOOGLE_include_directive : require
// what sits on the grass: dew on the blades, spiders' webs between them, bees and butterflies on the flowers. The list of tufts that the grass drew from is drawn once more (grass.comp), three
// triangles to a tuft: each is a drop, a web or an insect, at the very place where that blade's tip or that flower is (veg.vert has the same numbers), so they lean with the wind and grow where the grass does.
// A drop of dew is a lens: it throws the sun forward, so the meadow glitters toward the light and is only grey away from it. Its light is worked out for its real size and spread over the pixel it falls in.
//@msl 1 0 0 0 0
//@msl 0 0 1 0 0
struct Tuft { vec4 p; uvec4 q; };                               // see grass.comp
layout(std430, set = 0, binding = 0) readonly buffer I { Tuft tuft[]; };
layout(set = 1, binding = 0) uniform S {                        // = SmBlock in src/small.c
    mat4 vp;
    vec4 cam;               // xyz, w: the time (s)
    vec4 rt, up;            // the camera's right and up; rt.w: pixels per radian
    vec4 sun, sunc, amb;    // toward the light (w: how near the flowers have petals, m), its colour (w: the exposure), the sky's light
    vec4 box;               // x: dew 0..1, y: insects 0.., z: the grass's height, w: how far they are drawn (m)
    vec4 wind;
    vec4 hp;
    vec4 can0, can1;
} u;
#include "wind.glsl"
layout(location = 0) out vec2 v_q;
layout(location = 1) out vec4 v_c;                              // its light in the shade (exposed), how solid
layout(location = 2) out vec3 v_s;                              // the light the sun adds
layout(location = 3) out vec3 v_wp;
layout(location = 4) flat out ivec2 v_k;                        // 0 a drop, 1 a web, 2 a bee, 3 a butterfly's wing, 4 a flower; a number of its own (a flower: its kind + 8 times that)
const float TAU = 6.2831853;
uint hash(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
float h01(uint x) { return float(hash(x) & 0xffffffu) / 16777216.0; }
void none() { gl_Position = vec4(0.0, 0.0, 2.0, 1.0); v_q = vec2(0.0); v_c = vec4(0.0); v_s = v_wp = vec3(0.0); v_k = ivec2(0); }
void main() {
    Tuft s = tuft[gl_InstanceIndex];
    vec2 pos = s.p.xz; float d = length(vec3(pos.x, s.p.y + 0.3, pos.y) - u.cam.xyz);
    if (d > u.box.w) { none(); return; }
    uint hh = s.q.x; vec4 a0 = unpackUnorm4x8(s.q.y), a1 = unpackUnorm4x8(s.q.z); vec2 wnd = unpackHalf2x16(s.q.w);
    float sc = u.box.z, fade = wg_share(s.p.w), t = u.cam.w, shadow = a0.a * a1.y, open_ = a1.x;
    int b = gl_VertexIndex / 3, corner = gl_VertexIndex % 3, fl = int(a1.z * 255.0 + 0.5); if (fl == 5) fl = 0;      // (5: a stalk with seeds)
    uint hb = hh + uint(b) * 0x9E3779B1u, hk = hash(hh ^ 0x2f6e2b1u);
    const vec2 TRI[3] = vec2[3](vec2(-1.7320508, -1.0), vec2(1.7320508, -1.0), vec2(0.0, 2.0));      // (the circle inside it has radius 1)
    vec2 q = TRI[corner]; v_q = q; v_k = ivec2(0, int(hash(hb) & 0xffffu));
    vec3 ax = u.rt.xyz, ay = u.up.xyz, P, col, add = vec3(0.0); float size, solid = 1.0;
    // the flower's head: what is on it?
    float who = h01(hk + 1u);
    vec3 head;
    { float a = TAU * h01(hh + 7u), H = max((0.30 + 0.55 * h01(hh + 13u) * h01(hh + 17u) + 0.15 * h01(hh + 19u)) * sc * fade, 0.42 * sc * fade), ra = TAU * h01(hh + 29u);
      vec2 top = pos + vec2(cos(ra), sin(ra)) * 0.14 * h01(hh + 31u) + vec2(-sin(a), cos(a)) * (0.5 * H * (h01(hh + 37u) - 0.5)) + wnd * H * 0.7; head = vec3(top.x, s.p.y + H * 1.02 + 0.03, top.y); }
    float dh = length(pos - u.cam.xz);
    if (fl > 0 && b == 2 && dh < u.sun.w) {                     // the flower itself: a daisy, a buttercup, a poppy open to the sky, a bluebell hanging by its stalk
        float r1 = h01(hk + 31u), r2 = h01(hk + 32u); int kind = fl == 1 ? 0 : fl == 2 ? 1 : fl == 4 ? 2 : r1 < 0.6 ? 3 : 4;
        size = kind == 0 ? 0.021 : kind == 1 ? 0.014 : kind == 2 ? 0.034 : kind == 3 ? 0.045 : 0.019; size *= 0.8 + 0.4 * r2;
        vec3 n = normalize(vec3(cos(TAU * r1), 1.5, sin(TAU * r1)) + 0.35 * u.sun.xyz), V = normalize(u.cam.xyz - head);
        if (kind == 3) { n = V; ax = normalize(cross(vec3(0, 1, 0), V)); ay = normalize(cross(V, ax)); } else { ax = normalize(cross(n, vec3(0.0, 0.3, 1.0))); ay = cross(n, ax); }
        float px = 2.0 * size / d * u.rt.w, m = max(1.6 / px, 1.0); size *= m; solid = 1.0;
        P = head + (ax * q.x + ay * q.y) * size - vec3(0.0, kind == 3 ? size * 0.6 : 0.0, 0.0); v_k = ivec2(4, kind + 8 * int(hk & 1023u) + (dot(n, V) < 0.0 ? 8192 : 0));
        float ndl = dot(n, u.sun.xyz); add = u.sunc.rgb * (max(ndl, 0.0) * 0.9 + 0.30 * max(-ndl, 0.0) + (kind == 3 ? 0.35 : 0.05)); col = u.amb.rgb * 0.95;
        v_c = vec4(col * open_ * u.sunc.w, solid); v_s = add * shadow * u.sunc.w; v_wp = P; gl_Position = u.vp * vec4(P, 1.0); return;
    }
    if (fl > 0 && who < 0.16 * u.box.y && b < 2) {
        bool fly = who < 0.055 * u.box.y;
        if (!fly && b == 1) { none(); return; }
        float yaw = TAU * h01(hk + 2u) + 0.4 * sin(t * 0.3 + float(hk & 255u)); vec3 fw = vec3(sin(yaw), 0.12, cos(yaw)), rt = normalize(cross(fw, vec3(0, 1, 0)));
        if (fly) {                                              // a butterfly that drinks: it opens and closes its wings slowly
            float open = 0.25 + 1.0 * pow(0.5 + 0.5 * sin(t * (0.9 + 0.7 * h01(hk + 3u)) + float(hk & 1023u)), 2.0), sg = b == 0 ? 1.0 : -1.0;
            size = 0.030 * (0.8 + 0.4 * h01(hk + 4u)); vec3 o = rt * sg * sin(open) + vec3(0, 1, 0) * cos(open);
            P = head + (corner == 0 ? fw * 0.45 : corner == 1 ? -fw * 0.55 : o * 1.15 + fw * 0.40) * size * 1.3; v_q = corner == 0 ? vec2(0.0, 1.0) : corner == 1 ? vec2(0.0, 0.0) : vec2(1.0, 0.5);
            int c = int(h01(hk + 5u) * 4.0); col = c == 0 ? vec3(0.75, 0.72, 0.60) : c == 1 ? vec3(0.70, 0.55, 0.06) : c == 2 ? vec3(0.62, 0.21, 0.03) : vec3(0.14, 0.24, 0.60);
            vec3 n = normalize(cross(o, fw)); add = col * u.sunc.rgb * (0.3 + 0.7 * abs(dot(n, u.sun.xyz))); col *= u.amb.rgb; v_k.x = 3;
            solid = smoothstep(0.7, 1.5, 2.0 * size / d * u.rt.w);
        } else {                                                // a bee: some seconds on the flower, then a few turns around it
            float c = t * 0.11 + h01(hk + 6u), ph = fract(c), up_ = smoothstep(0.62, 0.68, ph) * smoothstep(1.0, 0.94, ph), a = t * 5.0 + h01(hk + 7u) * 9.0; bool big = h01(hk + 8u) < 0.4;
            P = head + vec3(sin(a) * 0.22 + sin(a * 2.3) * 0.08, 0.10 + 0.07 * sin(a * 1.7), cos(a * 0.9) * 0.22 + cos(a * 2.1) * 0.08) * up_ + vec3(0.0, 0.004, 0.0);
            size = big ? 0.0105 : 0.0065; float px = 2.0 * size / d * u.rt.w, m = max(1.5 / px, 1.0); solid = 1.0 / (m * m); size *= m; if (solid < 0.05) { none(); return; }
            vec3 dv = normalize(P - u.cam.xyz); vec2 f2 = vec2(dot(fw, u.rt.xyz), dot(fw, u.up.xyz)); f2 = normalize(f2 + vec2(1e-4)); float lg = 1.0;
            ax = u.rt.xyz * f2.x + u.up.xyz * f2.y; ay = -u.rt.xyz * f2.y + u.up.xyz * f2.x;
            P += (ax * q.x + ay * q.y) * size * 1.5; v_q = q * 1.5; v_k = ivec2(2, big ? 1 : 0); col = u.amb.rgb; add = u.sunc.rgb * 0.7;
        }
    } else {
        if (u.box.x < 0.02) { none(); return; }
        float dew = u.box.x * smoothstep(0.1, 0.5, open_);      // (little under trees)
        vec3 dv; float web = h01(hk + 11u);
        if (b == 0 && fl == 0 && web < 0.010) {                 // a web, hung between the blades, a hand wide
            size = 0.085 + 0.055 * h01(hk + 12u); float a = TAU * h01(hk + 13u); ax = vec3(cos(a), 0.0, sin(a)); ay = normalize(vec3(-0.25 * sin(a), 1.0, 0.25 * cos(a)));
            P = vec3(pos.x, s.p.y + (0.26 + 0.14 * h01(hk + 14u)) * sc, pos.y) + vec3(wnd.x, 0.0, wnd.y) * 0.12;
            dv = normalize(P - u.cam.xyz); float mu = dot(dv, u.sun.xyz);
            P += (ax * q.x + ay * q.y) * size; v_k.x = 1; col = u.amb.rgb * 1.1; add = u.sunc.rgb * (0.12 + 2.4 * smoothstep(0.55, 0.95, mu) * dew);
            solid = (0.20 + 0.80 * dew) * smoothstep(5.0, 9.0, 2.0 * size / d * u.rt.w) * smoothstep(0.25, 0.6, d);
        } else {                                                // a drop: at the tip of the blade, or on its way down along it
            if (h01(hb + 71u) > 0.25 + 0.75 * dew || (fl > 0 && b == 0)) { none(); return; }
            float a = TAU * h01(hb + 7u), H = (0.30 + 0.55 * h01(hb + 13u) * h01(hb + 17u) + 0.15 * h01(hb + 19u)) * sc * fade, ra = TAU * h01(hb + 29u);
            vec2 base = pos + vec2(cos(ra), sin(ra)) * 0.14 * h01(hb + 31u), away = base - u.cam.xz; float da = length(away), push = (1.0 - smoothstep(0.6, 3.2, da)) * 0.55, k = h01(hb + 72u); k = 1.0 - 0.75 * k * k;
            vec2 tip = base + vec2(-sin(a), cos(a)) * (0.9 * H * (h01(hb + 37u) - 0.5)) + wnd * H * 0.8 + (da > 1e-3 ? away / da : vec2(0.0)) * push * H;
            P = mix(vec3(base.x, s.p.y, base.y), vec3(tip.x, s.p.y + H * 0.93 * (1.0 - 0.4 * push), tip.y), k);
            float r = (0.0009 + 0.0022 * pow(h01(hb + 73u), 3.0)) * (0.6 + 0.4 * dew), px = 2.0 * r / d * u.rt.w, m = max(1.35 / px, 1.0); solid = 1.0 / (m * m);
            dv = normalize(P - u.cam.xyz); float mu = dot(dv, u.sun.xyz), e = h01(hb + 74u);
            float F = 0.22 + 2.6 * smoothstep(0.50, 0.95, mu);      // (what a ball of water sends that way: most of it within 42 degrees of straight on)
            vec3 hue = mix(vec3(1.0), clamp(abs(fract(vec3(0.0, 0.67, 0.33) + e) * 6.0 - 3.0) - 1.0, 0.0, 1.0) * 1.7, 0.55 * smoothstep(0.35, 0.55, mu) * smoothstep(0.92, 0.70, mu));      // (toward the edge of that cone each shows one colour of the rainbow)
            float glint = 1.0 + 22.0 * pow(h01(hb + 75u + uint(t * 0.7 + 7.0 * h01(hb + 76u)) * 31u), 9.0);      // (each stands for the dozen on its blade; few are turned just right, and others from one second to the next)
            col = u.amb.rgb * 1.1; add = u.sunc.rgb * hue * F * glint * 4.0 * smoothstep(-0.02, 0.05, u.sun.y);
            float share = solid * (dot(add, vec3(0.33)) + dot(col, vec3(0.33))) * u.sunc.w; if (share < 0.012) { none(); return; }
            solid *= smoothstep(0.12, 0.4, d); size = r * m; P += (ax * q.x + ay * q.y) * size; P -= dv * 0.01;
        }
    }
    solid *= smoothstep(u.box.w, u.box.w * 0.7, d);
    v_c = vec4(col * open_ * u.sunc.w, solid); v_s = add * shadow * u.sunc.w; v_wp = P;
    gl_Position = u.vp * vec4(P, 1.0);
}
