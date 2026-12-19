#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
#include "canopy.glsl"
// a drop's, a web's, a bee's or a butterfly's pixel (sock.vert)
layout(location = 0) in vec2 v_q;
layout(location = 1) in vec4 v_c;
layout(location = 2) in vec3 v_s;
layout(location = 3) in vec3 v_wp;
layout(location = 4) flat in ivec2 v_k;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;
layout(set = 2, binding = 0) uniform sampler2D s_can;
layout(set = 3, binding = 0) uniform C { vec4 can0, can1; } u;
void main() {
    float a = v_c.a, sun = canopy_sun(s_can, v_wp, u.can0, u.can1), keep = 1.0; vec3 c = v_c.rgb + v_s * sun; int k = v_k.x;
    vec2 q = v_q; float r = length(q), fw = max(fwidth(q.x), fwidth(q.y));
    if (k == 0) { if (r > 1.0) discard; c = v_c.rgb * mix(0.8, 1.2, smoothstep(0.6, -0.6, q.y)) + v_s * sun; a *= 1.0 - r * r * 0.5; keep = 0.6; }
    else if (k == 1) {                                          // spokes, and the spiral between them, straight from spoke to spoke. A thread is far thinner than a pixel, the drops on it make it seen: as much of the pixel as they cover
        if (r > 1.0) discard;
        float n = 13.0 + float(v_k.y % 5), at = atan(q.y, q.x) / 6.2831853 * n + float(v_k.y & 7) * 0.13, f = abs(fract(at) - 0.5), bend = cos(3.1415927 / n) / cos((0.5 - f) * 6.2831853 / n);
        if (r > 0.80 + 0.20 * sin(floor(at + 0.5) * 2.4 + float(v_k.y))) discard;      // (hung from what there was: no two spokes are as long)
        float across = (0.5 - f) * 6.2831853 / n * r, ring = r / bend, step_ = 0.062, l = abs(fract(ring / step_) - 0.5) * step_, w = max(fw * 0.75, 0.006), th = 0.0075;
        float line = max(max(0.0, 1.0 - across / w) , ring > 0.16 && ring < 0.93 ? max(0.0, 1.0 - l / w) : 0.0), cover = line * min(1.0, th / w);
        cover = max(cover, r < 0.05 ? 0.5 : 0.0); if (cover * a < 0.004) discard;
        float bead = 0.6 + 0.8 * fract(sin(dot(floor(q * 60.0), vec2(12.99, 78.23)) + float(v_k.y)) * 43758.5); c *= bead; a *= min(cover * 1.3, 1.0); keep = 0.5;
    } else if (k == 2) {                                        // from the side: a striped body, a dark head, the blur of wings
        float e = length(q * vec2(1.0, 1.75) + vec2(0.0, 0.25)), h = length((q - vec2(0.85, -0.12)) * 2.6), wg = length((q - vec2(-0.05, 0.62)) * vec2(1.5, 1.9)); bool big = v_k.y == 1;
        if (e < 1.0) { float st = fract(q.x * (big ? 1.3 : 2.2) + 0.2); vec3 alb = big ? (q.x < -0.55 ? vec3(0.55, 0.52, 0.45) : st < 0.5 ? vec3(0.02) : vec3(0.60, 0.38, 0.03)) : (st < 0.45 ? vec3(0.03, 0.02, 0.01) : vec3(0.42, 0.24, 0.05)); c *= alb * mix(0.6, 1.2, smoothstep(-0.6, 0.5, q.y)); }
        else if (h < 1.0) c *= 0.025; else if (wg < 1.0) { c *= 0.35; a *= 0.35; } else discard;
    } else if (k == 4) {
        int kind = v_k.y & 7; bool back = v_k.y >= 8192; float a0 = float(v_k.y >> 3 & 1023) * 0.37, an = atan(q.y, q.x) + a0; vec3 alb; float e = fw * 0.6;
        if (kind == 0) { float n = 17.0, p = abs(fract(an / 6.2831853 * n) - 0.5) * 2.0, lim = 0.80 + 0.20 * fract(sin(floor(an / 6.2831853 * n) * 12.9 + a0) * 43758.5); if (r > lim + e || (p > 0.86 - 0.5 * smoothstep(0.75, 1.0, r) && r > 0.42 && fw < 0.18)) discard; alb = r < 0.33 ? vec3(0.66, 0.44, 0.03) * (0.7 + 0.5 * fract(sin(dot(floor(q * 14.0), vec2(12.9, 78.2))) * 43758.5)) : vec3(0.74, 0.73, 0.71) * (0.86 + 0.14 * p); }      // a daisy
        else if (kind == 1) { float p = abs(fract(an / 6.2831853 * 5.0) - 0.5) * 2.0; if (r > 1.0 - 0.28 * p * p * p + e) discard; alb = r < 0.25 ? vec3(0.42, 0.34, 0.02) : vec3(0.72, 0.52, 0.02) * (0.75 + 0.35 * r) * (1.0 - 0.25 * smoothstep(0.7, 1.0, p)); }      // a buttercup
        else if (kind == 2) { float p = abs(fract(an / 6.2831853 * 4.0) - 0.5) * 2.0; if (r > 1.0 - 0.10 * p * p + 0.03 * sin(an * 19.0) + e) discard; alb = r < 0.16 ? vec3(0.10, 0.12, 0.03) : r < 0.34 ? vec3(0.025, 0.012, 0.015) : vec3(0.60, 0.040, 0.014) * (0.70 + 0.35 * r + 0.12 * sin(an * 31.0)) * (1.0 - 0.35 * smoothstep(0.80, 1.0, p)); }      // a poppy
        else if (kind == 3) {                                   // a bluebell: an arching stalk with bells down one side
            float side = (v_k.y >> 3 & 1) == 1 ? 1.0 : -1.0, st = abs(q.x * side - 0.30 * (q.y + 0.1) * (q.y + 0.1) + 0.1); alb = vec3(0.0); float hit = 0.0;
            if (st < max(0.035, fw * 0.6) && q.y < 0.92) { hit = 1.0; alb = vec3(0.10, 0.16, 0.05); }
            for (int i = 0; i < 7; i++) { float y = 0.85 - 0.22 * float(i); vec2 c = vec2((0.30 * (y + 0.1) * (y + 0.1) - 0.1 + 0.20) * side, y - 0.10), b = (q - c) / vec2(0.12, 0.17); if (abs(b.x) < 0.62 + 0.35 * smoothstep(-0.3, -1.0, b.y) && abs(b.y) < 1.0) { hit = 1.0; alb = vec3(0.11, 0.10, 0.50) * (1.1 - 0.4 * abs(b.x)); } }
            if (hit < 0.5) discard; back = false; }
        else { float n = 24.0, p = abs(fract(an / 6.2831853 * n) - 0.5) * 2.0; if (r > 0.75 + 0.25 * (1.0 - p) + e) discard; alb = mix(vec3(0.10, 0.03, 0.14), vec3(0.42, 0.10, 0.40), smoothstep(0.1, 0.8, r)) * (0.8 + 0.3 * p); }      // a knapweed
        if (back) alb = kind == 0 ? mix(vec3(0.10, 0.17, 0.05), alb, smoothstep(0.30, 0.45, r)) * 0.8 : alb * vec3(0.75, 0.8, 0.8);
        c *= alb; keep = 0.35;
    } else {                                                    // a wing: x from the body out, y from its back to its front
        float rim = min(min(1.0 - q.x, 1.0), 1.0); c *= mix(0.12, 1.0, smoothstep(0.05, 0.22, rim)) * (length(q - vec2(0.60, 0.52)) < 0.09 ? 0.2 : 1.0);
    }
    if (k < 2) { vec3 e = c * a; float s = clamp(dot(e, vec3(0.33)) * 3.0, a, 0.92); c = e / max(s, 1e-4); a = s; }      // (a spark far smaller than its pixel: the target holds encoded light and no more than so much of it, so its light is spread before it is written)
    if (a < 0.004) discard;
    o_col = vec4(hdr_enc(c) * a, a); o_alb = vec4(vec3(a), a * keep);
}
