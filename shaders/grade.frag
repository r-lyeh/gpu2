#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
// the last step on the internal image, on a copy, so the history never sees it: from the scene's light to the picture. Bloom (the lens spreads what is brighter than white), exposure, the film's curve,
// contrast, saturation, warm highlights against cool shadows, a vignette, grain.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D s_img;
layout(set = 2, binding = 1) uniform sampler2D s_bloom;
layout(set = 3, binding = 0) uniform G {
    vec4 p;                 // xy: texel size, z: bloom strength, w: vignette
    vec4 q;                 // exposure, contrast, saturation, warmth
    vec4 r;                 // x: 1 for a debug view (shown as it is), y: the film (0: ACES, saturated and hard; 1: AgX, bright colours go pale as on film), z: grain, w: the grain's seed
    vec4 s;                 // x: how much the darks are opened up (0: not), y: the light under which that begins, z: how little colour the eye sees in the dark (0: all), w: the sensor's noise
} g;

vec3 aces(vec3 c) { return pow(clamp((c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14), 0.0, 1.0), vec3(1.0 / 2.2)); }
// AgX (Troy Sobotka), the polynomial fit by Benjamin Wrensch, with a little more contrast than its base look
vec3 agx(vec3 c) {
    const mat3 M = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051, 0.0784335999999992, 0.878468636469772, 0.0784336, 0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const mat3 I = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438, -0.0980208811401368, 1.15190312990417, -0.0980434501171241, -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    vec3 x = clamp((log2(max(M * c, vec3(1e-6))) + 12.47393) / (4.026069 + 12.47393), 0.0, 1.0), x2 = x * x, x4 = x2 * x2;
    x = 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
    x = pow(max(x, vec3(0.0)), vec3(1.38));
    float y = dot(x, vec3(0.2126, 0.7152, 0.0722));
    return clamp(I * (y + 1.25 * (x - y)), 0.0, 1.0);
}
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }

void main() {
    vec3 e = texture(s_img, v_uv).rgb;
    if (g.r.x > 0.5) { o_col = vec4(e, 1.0); return; }
    vec3 lin = hdr_dec(e);
    vec4 bl = texture(s_bloom, v_uv);                            // (bloom.frag, made at the size that the scene was drawn in)
    lin += bl.rgb * g.p.z;
    vec2 d = v_uv - 0.5;
    lin *= g.q.x * (1.0 - g.p.w * dot(d, d) * 3.0);               // (the vignette is the lens': less light, before the film)
    if (g.s.x > 0.01) {                                          // the shade of an evening opened up. By the light round the pixel, not the pixel's own, so that leaves and blades keep their contrast
        float y = bl.a * g.q.x;
        lin *= 1.0 + g.s.x / (1.0 + pow(y / g.s.y, 1.5));
    }
    if (g.s.z > 0.0) { float y = dot(lin, vec3(0.2, 0.6, 0.2)); lin = mix(lin, y * vec3(0.72, 0.92, 1.30), g.s.z / (1.0 + y * y * 14.0)); }       // (night: the rods see no colour, and blue best)
    vec3 c = mix(aces(lin), g.r.y > 0.0 ? agx(lin) : vec3(0.0), g.r.y);
    c = mix(c, c * c * (3.0 - 2.0 * c), g.q.y);                  // contrast
    float luma = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3(luma), c, g.q.z);                               // saturation
    c *= mix(vec3(1.0 - 0.5 * g.q.w, 1.0, 1.0 + 0.5 * g.q.w), vec3(1.0 + 0.5 * g.q.w, 1.0, 1.0 - 0.5 * g.q.w), luma);    // warm lights, cool shadows
    // the sensor: photons are counted, so what is dark is noisy, more so with a longer exposure (g.s.w), and there each colour by itself. A pixel's noise is half its neighbours': the colours were filled in between them
    vec2 px = floor(v_uv / g.p.xy), sd = g.r.w * vec2(17.13, 9.71);
    vec3 n = vec3(hash(px + sd), hash(px + 31.7 + sd), hash(px + 71.3 + sd)) + 0.6 * vec3(hash(px + vec2(1, 0) + sd), hash(px + vec2(32.7, 31.7) + sd), hash(px + vec2(71.3, 72.3) + sd)) - 0.8;
    float gray = dot(n, vec3(0.33)) * 1.5, dk = 1.0 - luma;
    c += vec3(gray) * (g.r.z * (0.35 + luma * (1.0 - luma) * 2.6) + 0.5 / 255.0) + mix(vec3(gray), n, 0.55 * dk) * g.s.w * 0.016 * (0.25 + 0.75 * dk * dk) * smoothstep(0.0, 0.10, luma + 0.03);
    o_col = vec4(clamp(c, 0.0, 1.0), 1.0);
}
