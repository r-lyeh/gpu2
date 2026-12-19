#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
// what the grade needs of a pixel's surroundings, made small (it is smooth): rgb: the light that the lens spreads, a: how bright it is around here
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_c;
layout(set = 2, binding = 0) uniform sampler2D s_img;
layout(set = 3, binding = 0) uniform G { vec4 p; } g;           // xy: a pixel of the small picture, z: 1 for the bloom, w: 1 for the surroundings
void main() {
    vec3 b = vec3(0.0); float y = 0.0; const vec3 Y = vec3(0.2126, 0.7152, 0.0722);
    if (g.p.z > 0.0) {                                          // three rings of taps; only what is brighter than white counts, and a tiny very bright spot not without end
        const vec3 R = vec3(1.5, 4.0, 9.0), W = vec3(0.075, 0.035, 0.015);
        for (int k = 0; k < 3; k++) for (int i = 0; i < 8; i++) {
            float a = 0.7853982 * (float(i) + 0.33 * float(k)); vec3 s = hdr_dec(texture(s_img, v_uv + vec2(cos(a), sin(a)) * g.p.xy * R[k]).rgb); float l = dot(s, Y);
            b += s * (max(min(l, 12.0) - 1.2, 0.0) / max(l, 1e-3)) * W[k];
        }
    }
    if (g.p.w > 0.0) {
        y = dot(hdr_dec(texture(s_img, v_uv).rgb), Y) * 0.34;
        for (int i = 0; i < 6; i++) { float a = 1.0471976 * float(i) + 0.4; y += dot(hdr_dec(texture(s_img, v_uv + vec2(cos(a), sin(a)) * g.p.xy * 3.0).rgb), Y) * 0.11; }
    }
    o_c = vec4(b, y);
}
