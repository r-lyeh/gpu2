#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
#include "motion.glsl"
// what the lens and the shutter do to the picture, in the scene's light: what is nearer or further than where it is focused goes soft (a disc), and what moved while the shutter was open is drawn out along its way
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D s_img;
layout(set = 2, binding = 1) uniform sampler2D s_dist;      // a: how far away
layout(set = 2, binding = 2) uniform sampler2D s_alb;       // (what the plants say of their own motion)
layout(set = 3, binding = 0) uniform U {
    mat4 inv_vp;
    mat4 prev_vp;
    vec4 p;                 // the picture's size, near, far
    vec4 q;                 // x: how wide the lens is open (pixels of blur for 1/m out of focus), y: 1 / the distance it is focused at, z: the shutter: the share of the frame it is open, w: the frame's number
} u;
float coc(float s) { return clamp(u.q.x * (1.0 / max(s, 0.15) - u.q.y), -5.0, 5.0); }      // (pixels; above 0: nearer than the focus)
void main() {
    vec3 c = texture(s_img, v_uv).rgb; o_col = vec4(c, 1.0);
    float s = texture(s_dist, v_uv).a, r = abs(coc(s)); vec2 vel = vec2(0.0);
    // something near and soft spreads over what is behind it: the widest blur around here, looked for in eight places
    float rn = 0.0; if (u.q.x > 0.0) for (int i = 0; i < 8; i++) { float a = 0.7853982 * float(i); rn = max(rn, coc(texture(s_dist, v_uv + vec2(cos(a), sin(a)) * 3.0 / u.p.xy).a)); }
    if (u.q.z > 0.0) {
        float z = (u.p.w - u.p.z * u.p.w / min(s, u.p.w * 0.98)) / (u.p.w - u.p.z); vec4 w = u.inv_vp * vec4(v_uv.x * 2.0 - 1.0, 1.0 - v_uv.y * 2.0, z, 1.0), h = u.prev_vp * (w / w.w);
        if (h.w > 0.1) vel = (v_uv - vec2(h.x / h.w * 0.5 + 0.5, 0.5 - h.y / h.w * 0.5) + mo_get(texture(s_alb, v_uv)) * vec2(0.5, -0.5)) * u.q.z; 
        float l = length(vel * u.p.xy); vel *= min(1.0, 14.0 / max(l, 1e-3));
    }
    float R = max(r, rn), m = length(vel * u.p.xy);
    if (R < 0.35 && m < 0.8) return;
    float j = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy) + 5.588238 * u.q.w, vec2(0.06711056, 0.00583715)))) * 6.2831853;
    vec3 sum = hdr_dec(c); float ws = 1.0; const int N = 14; float clampd = dot(sum, vec3(0.33)) * 6.0 + 4.0;
    for (int i = 0; i < N; i++) {
        float f = (float(i) + 0.5) / float(N), a = 2.3999632 * float(i) + j, rr = sqrt(f) * R; vec2 o = vec2(cos(a), sin(a)) * rr / u.p.xy + vel * (fract(f * 7.0 + j * 0.159) - 0.5), t = v_uv + o;
        float st = texture(s_dist, t).a, ct = coc(st), w = st < s * 0.93 ? smoothstep(rr - 1.0, rr + 0.5, abs(ct)) : r > 0.35 ? 1.0 : smoothstep(rr - 1.0, rr + 0.5, abs(ct)) ;      // (what is sharp does not leak into what is soft before it)
        w = max(w, m > 0.8 ? 0.6 : 0.0); vec3 x = min(hdr_dec(texture(s_img, t).rgb), vec3(clampd)); sum += x * w; ws += w;
    }
    o_col.rgb = hdr_enc(sum / ws);
}
