#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
// a puff of smoke, a tongue of flame, a spark (plume.vert)
layout(location = 0) in vec2 v_q;
layout(location = 1) in vec4 v_c;
layout(location = 2) in vec4 v_s;
layout(location = 3) in vec4 v_g;
layout(location = 4) in vec3 v_l;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;
layout(set = 3, binding = 0) uniform C { vec4 t; } u;           // x: the time
float h2(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vn(vec2 p) { vec2 i = floor(p), f = p - i; f = f * f * (3.0 - 2.0 * f); return mix(mix(h2(i), h2(i + vec2(1.0, 0.0)), f.x), mix(h2(i + vec2(0.0, 1.0)), h2(i + vec2(1.0, 1.0)), f.x), f.y); }
void main() {
    if (v_g.w > 3.5) {                                          // a fish: its body and its tail, dark on the back and bright below
        vec2 f = v_q; float body = abs(f.y) - 0.62 * sqrt(max(1.0 - pow((f.x - 0.18) / 0.80, 2.0), 0.0)), tail = max(abs(f.y) - 0.75 * (-0.42 - f.x), -f.x - 0.98 + 0.25 * (1.0 - abs(f.y))); if (min(f.x > -0.62 ? body : 1.0, f.x < -0.42 ? tail : 1.0) > 0.0) discard;
        o_col = vec4(hdr_enc((v_c.rgb * 0.8 + v_s.rgb * 0.45) * mix(1.0, 0.18, smoothstep(-0.35, 0.45, f.y))), 1.0); o_alb = vec4(vec3(1.0), 0.5); return;
    }
    vec2 q = v_q; float r = dot(q, q); if (r >= 1.0) discard;
    if (v_g.w > 2.5) { float a = (1.0 - r); a *= a; if (a * v_g.r < 0.0004) discard; o_col = vec4(hdr_enc(v_g.rgb * a) * 0.6, 0.02); o_alb = vec4(vec3(0.02), 0.02); return; }      // the beam of a lighthouse: hardly more than light (but not nothing: over the sky, what covers nothing is not looked at, taa.frag)
    if (v_g.w > 1.5) { float a = (1.0 - r); o_col = vec4(hdr_enc(v_g.rgb * a + v_c.rgb * v_c.a * a) * a, a * max(v_c.a, 0.6)); o_alb = vec4(vec3(a), a * 0.5); return; }
    vec2 p = q * 1.7 + v_s.w;
    if (v_g.w > 0.5) {                                          // a flame: narrow at its top, torn from below by the air that rushes up
        float n = vn(p * 1.6 - vec2(0.0, u.t.x * 2.6)) * 0.65 + vn(p * 3.4 - vec2(0.0, u.t.x * 4.6)) * 0.35, y = q.y * 0.5 + 0.5, wide = mix(0.85, 0.16, smoothstep(0.15, 1.0, y)), d = abs(q.x + (n - 0.5) * 0.7 * y) / wide, a = (1.0 - smoothstep(0.35, 1.0, d)) * smoothstep(0.0, 0.18, y) * (1.0 - smoothstep(0.55, 1.0, y + (n - 0.5) * 0.7));
        if (a < 0.01) discard;
        o_col = vec4(hdr_enc(v_g.rgb * a * (0.45 + 1.1 * (1.0 - d * d * 0.6))) * a, min(a * 0.55, 1.0)); o_alb = vec4(vec3(a), a * 0.5); return;
    }
    float n = vn(p) * 0.55 + vn(p * 2.3 + 7.0) * 0.28 + vn(p * 5.1 + 3.0) * 0.17, k = 1.0 - r, a = v_c.a * smoothstep(0.10, 0.85, k * (0.35 + 1.30 * n) + 0.25 * k);
    if (a < 0.004) discard;
    vec3 nn = normalize(vec3(q + (vec2(vn(p * 2.1 + 11.0), vn(p * 2.1 + 23.0)) - 0.5) * 1.1, sqrt(max(k, 0.05)))); float w = clamp(dot(nn, v_l) * 0.5 + 0.55, 0.0, 1.0);      // (a ball lit from where the sun is, its light creeps round it)
    vec3 c = v_c.rgb * (0.80 + 0.35 * nn.y) * (0.72 + 0.40 * n) + v_s.rgb * w * (0.60 + 0.55 * n) + v_g.rgb * (0.4 + 1.2 * n * n);
    o_col = vec4(hdr_enc(c) * a, a); o_alb = vec4(vec3(a), a * 0.5);
}
