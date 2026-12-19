#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
#include "bow.glsl"
// a puff of spray, or a drop (spray.vert)
layout(location = 0) in vec2 v_q;
layout(location = 1) in vec4 v_c;
layout(location = 2) in vec4 v_s;
layout(location = 3) in vec3 v_d;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;
layout(set = 3, binding = 0) uniform C { vec4 sun; } u;         // toward the sun
void main() {
    float r = dot(v_q, v_q); if (r >= 1.0) discard;
    float a = v_c.a * (1.0 - r) * (1.0 - r); vec3 c = v_c.rgb + v_s.rgb;
    if (v_s.w > 0.0) c += v_s.rgb * rainbow(normalize(v_d), u.sun.xyz) * 2.2;
    if (a < 0.003) discard;
    o_col = vec4(hdr_enc(c) * a, a); o_alb = vec4(vec3(a), a * 0.5);
}
