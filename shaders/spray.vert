#version 450
#extension GL_GOOGLE_include_directive : require
#include "canopy.glsl"
// the spray of the falls: soft puffs that rise from the foot, veils that come off a high fall on its way down, and drops thrown out of the pool. src/river.c says where the falls are, the rest follows from the time
layout(set = 0, binding = 0) uniform sampler2D s_hm;
layout(set = 0, binding = 1) uniform sampler2D s_can;
layout(set = 1, binding = 0) uniform S { mat4 vp; vec4 cam; vec4 rt, up; vec4 sun, sunc, amb; vec4 box; vec4 wind; vec4 hp; vec4 can0, can1; } u;      // = sock.vert's
layout(set = 1, binding = 1) uniform F { vec4 f[16]; } l;      // two for each fall: its foot, how high (m) | the way it runs, half its width, how far its top is behind its foot (m)
layout(location = 0) out vec2 v_q;
layout(location = 1) out vec4 v_c;                              // the sky's light on it, how solid
layout(location = 2) out vec4 v_s;                              // the sun's; w: how much of a rainbow
layout(location = 3) out vec3 v_d;                              // from the eye to it
uint sh(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
float h01(uint x) { return float(sh(x) & 0xffffffu) / 16777216.0; }
float land(vec2 p) { return u.hp.x + u.hp.y * textureLod(s_hm, p / u.hp.z + 0.5, 0.0).r; }
void main() {
    int k = gl_InstanceIndex % 56, w = gl_InstanceIndex / 56; vec4 a = l.f[w * 2], b = l.f[w * 2 + 1]; float H = a.w, t = u.cam.w;
    const vec2 T[3] = vec2[3](vec2(-1.7320508, -1.0), vec2(1.7320508, -1.0), vec2(0.0, 2.0)); vec2 q = T[gl_VertexIndex];
    uint h = sh(uint(gl_InstanceIndex) * 0x9E3779B1u + 77u); bool drop = k >= 34, veil = !drop && k >= 20 && H > 9.0;
    float big = sqrt(H), life = drop ? 0.55 + 0.22 * big : veil ? 2.6 + 1.5 * h01(h + 8u) : 2.2 + 0.7 * big * (0.6 + 0.8 * h01(h + 8u)), n = t / life + h01(h), f = fract(n);
    h = sh(h + uint(int(floor(n))) * 0x85ebca6bu); float r1 = h01(h + 1u), r2 = h01(h + 2u), r3 = h01(h + 3u), r4 = h01(h + 4u), s = f * life;
    vec3 D = vec3(b.x, 0.0, b.y), X = vec3(-b.y, 0.0, b.x), W = vec3(u.wind.x, 0.0, u.wind.y) * u.wind.z, P = a.xyz + X * (r1 * 2.0 - 1.0) * b.z * 0.9; float size, solid;
    if (drop) {                                                 // thrown up and out, and down again
        float v = min(1.3 * big, 7.0) * (0.5 + 0.7 * r2); P += (D * (0.2 + 0.7 * r3) + X * (r4 - 0.5) * 0.9) * v * s * 0.6 + vec3(0.0, v * s * 0.8 - 4.9 * s * s, 0.0); size = 0.010 + 0.016 * r4; solid = 0.9; if (P.y < a.y - 0.1) solid = 0.0;
    } else if (veil) {                                          // torn off the falling water: it falls on, slower and slower, and the wind takes it
        float y = 1.0 - 0.75 * r2; P += -D * b.w * y + vec3(0.0, H * y - 9.0 * (1.0 - exp(-s * 0.9)), 0.0) + D * (0.8 + 1.1 * s) + W * 1.0 * s; size = (0.9 + 1.0 * s) * (0.7 + 0.6 * r3) * min(H * 0.03, 1.4); solid = 0.24 * smoothstep(0.0, 0.2, f) * (1.0 - f);
    } else {                                                    // the cloud at its foot
        P += D * (0.1 + (0.35 + 0.8 * r2) * s) * min(big * 0.45, 2.2) + W * 0.5 * s + X * (r3 - 0.5) * s * 0.5 * min(big * 0.4, 2.0) + vec3(0.0, (0.15 + 0.35 * r4) * min(big, 6.0) * s * (1.0 - 0.45 * f), 0.0);
        size = (0.22 + 0.55 * f) * (0.7 + 0.6 * r3) * min(big, 9.0) * 0.8; solid = (H > 9.0 ? 0.46 : 0.17) * smoothstep(0.0, 0.18, f) * pow(1.0 - f, 1.3);
    }
    vec3 d = P - u.cam.xyz; float dist = length(d), px = size / dist * u.rt.w; d /= dist;
    if (drop) { float m = max(0.55 / px, 1.0); size *= m; solid *= min(1.0, 2.0 / (m * m)); } else solid *= smoothstep(0.6, 1.8, dist / max(size, 0.2));      // (it is not a wall to walk into)
    if (!drop) solid *= smoothstep(-0.5, 0.6, (P.y - land(P.xz)) / size) * canopy_sky(s_can, P, u.can0, u.can1);      // (not where it would cut into the ground or a bush: the edge would show)
    if (H <= 0.0 || solid < 0.003) { gl_Position = vec4(0.0, 0.0, 2.0, 1.0); v_q = vec2(0.0); v_c = v_s = vec4(0.0); v_d = vec3(0.0); return; }
    float lit = canopy_sun(s_can, P, u.can0, u.can1); vec3 L = u.sun.xyz;      // is the sun behind a hill?
    for (int j = 0; j < 5; j++) { vec3 g = P + vec3(0.0, 1.0, 0.0) + L * (7.0 * pow(2.4, float(j))); lit = min(lit, clamp((g.y - land(g.xz)) * 0.25 + 0.5, 0.0, 1.0)); }
    float mu = dot(d, L); P += (u.rt.xyz * q.x + u.up.xyz * q.y) * size;
    v_q = q; v_d = P - u.cam.xyz; v_c = vec4(u.amb.rgb * 0.80 * u.sunc.w, solid);
    v_s = vec4(u.sunc.rgb * lit * (0.46 + 0.14 * (1.0 - mu) + 1.6 * pow(max(mu, 0.0), 8.0)) * u.sunc.w, drop ? 0.0 : lit);
    gl_Position = u.vp * vec4(P, 1.0);
}
