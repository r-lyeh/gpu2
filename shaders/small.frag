#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
// a small thing's pixel (small.vert): its outline, cut out of a quad. The alpha of the second target tells the resolve how much of this pixel is not to be smoothed over time (taa.frag)
layout(location = 0) in vec2 v_q;
layout(location = 1) in vec4 v_c;
layout(location = 2) flat in ivec2 v_k;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;
void main() {
    vec2 q = v_q; float a = 1.0; int k = v_k.x; vec3 c = v_c.rgb;
    if (k == 11) {                                              // a duck from the side, its head to the right: a drake, or the brown one. Body, neck, head and bill are round (each a ball cut out of the quad), and lit as such
        bool he = v_k.y == 0; a = 0.0; vec3 m = vec3(0.0); float y = q.y + 0.50, up = 0.0;      // (y: from the water up)
        vec2 b = vec2((q.x + 0.12) / 0.74, (y - 0.10) / (0.40 - 0.10 * (q.x + 0.12))); float r = dot(b, b);
        if (y > -0.04 && r < 1.0) { a = 1.0; up = b.y * 0.8 + 0.2; float w = length((q - vec2(-0.22, -0.27)) / vec2(0.46, 0.17));      // (its folded wing)
            m = he ? mix(vec3(0.36, 0.35, 0.33), vec3(0.085, 0.036, 0.020), smoothstep(0.16, 0.30, q.x)) : vec3(0.115, 0.092, 0.068) * (0.75 + 0.5 * step(0.5, fract(q.x * 5.0 + y * 7.0)));
            if (w < 1.0) { m = he ? vec3(0.24, 0.21, 0.18) : vec3(0.082, 0.066, 0.050); if (q.x < -0.38 && w > 0.5) m = he ? vec3(0.05, 0.10, 0.34) : vec3(0.40, 0.34, 0.26); up += 0.15 * (1.0 - w); } }
        vec2 tl = vec2(q.x + 0.88, y - 0.22 - 0.30 * -(q.x + 0.78)); if (abs(tl.x) < 0.16 && abs(tl.y) < 0.075 * (1.3 + tl.x * 4.0)) { a = 1.0; m = he ? vec3(0.62) : vec3(0.22, 0.17, 0.11); up = 0.5; if (he && tl.x > 0.02) m = vec3(0.02); }      // (the tail, turned up)
        float nk = q.x - 0.44 - 0.10 * smoothstep(0.25, 0.75, y); if (abs(nk) < 0.135 - 0.03 * y && y > 0.22 && y < 0.78) { a = 1.0; up = 0.25 - nk * 1.5; m = he ? (y < 0.46 ? vec3(0.085, 0.036, 0.020) : y < 0.52 ? vec3(0.70) : vec3(0.010, 0.085, 0.040)) : vec3(0.120, 0.100, 0.078); }
        vec2 hq = (q - vec2(0.57, 0.30)) / vec2(0.185, 0.165); r = dot(hq, hq); if (r < 1.0) { a = 1.0; up = hq.y * 0.8 + 0.2; m = he ? vec3(0.012, 0.105, 0.048) : vec3(0.110, 0.092, 0.072); if (length(q - vec2(0.62, 0.34)) < 0.035) { m = vec3(0.005); up = 0.0; } }
        float bl = q.x - 0.72; if (bl > 0.0 && bl < 0.24 && abs(q.y - 0.265 + 0.10 * bl) < 0.055 - 0.08 * bl) { a = 1.0; up = 0.4; m = he ? vec3(0.55, 0.45, 0.06) : vec3(0.24, 0.14, 0.06); }
        c *= m * 2.0 * (0.62 + 0.62 * clamp(up, -0.4, 1.0));
    } else if (k == 0) { float w = 0.62 * (1.0 - q.y * q.y) * (1.0 - 0.35 * q.y); a = step(abs(q.x), w); c *= 1.0 - 0.35 * smoothstep(0.10, 0.0, abs(q.x)); }
    else if (k == 3) { float r = q.y > -0.05 ? length(vec2(q.x - 0.45, q.y - 0.45) * vec2(1.0, 1.05)) - 0.55 : length(vec2(q.x - 0.38, q.y + 0.42)) - 0.42; a = step(r, 0.0); c *= mix(0.12, 1.0, smoothstep(0.0, -0.13, r)); }
    else if (k == 4) { float w = mix(0.42, 0.06, q.x) , s = q.y + 0.35 * q.x * q.x; a = step(abs(s), w); if (q.x < 0.10) a = max(a, step(abs(q.x), 0.09) * step(abs(q.y), 1.0)); }
    else if (k == 9) a = step(abs(q.x), q.y > 0.55 ? 1.0 : 0.55);
    else if (k == 10) { float w = abs(q.x); a = step(abs(abs(q.y) - 0.5 + 0.12 * w), 0.36 * (1.0 - 0.35 * w)); }
    else if (k == 5) a = (1.0 - q.x * q.x) * smoothstep(1.0, 0.2, abs(q.y));
    else { float r = dot(q, q); a = r >= 1.0 ? 0.0 : exp(-r * 3.0) - 0.0498; }
    a *= v_c.a;
    if (k == 2) { float r = dot(q, q); float g = r >= 1.0 ? 0.0 : exp(-r * 4.0) - 0.018; if (g <= 0.0) discard; o_col = vec4(hdr_enc(c * g * 3.0), 0.0); o_alb = vec4(vec3(0.0), min(g * 3.0, 1.0)); return; }      // (a light: added)
    if (a < 0.004) discard;
    o_col = vec4(hdr_enc(c) * a, a); o_alb = vec4(vec3(a), a);
}
