#version 450
// a tree's or bush's shadow on the ground (see shaders/veg.vert, the patches): a multiply on what the terrain drew (the blend state does the multiplying; the albedo target is not written, so the
// demodulated TAA sees a darker light on the same albedo). The colour is encoded (film.glsl), so 0.45 here is about a sixth of the light: the sun gone, the sky left.
// A crown lets light through in spots, and a spot on the ground is a round picture of the sun: the shade is dappled, softer toward the rim and under a high crown.
layout(location = 0) in vec3 v_wp;                      // x, z: the ground; y: the crown's radius
layout(location = 6) in vec4 v_sh;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;
float h(vec2 c) { vec3 q = fract(vec3(c.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float n2(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f); return mix(mix(h(i), h(i + vec2(1, 0)), f.x), mix(h(i + vec2(0, 1)), h(i + vec2(1, 1)), f.x), f.y); }
void main() {
    float r = length(v_sh.xy), big = clamp(v_wp.y * 0.35, 0.35, 1.6);
    float a = n2(v_wp.xz / big) * 0.55 + n2(v_wp.xz / (big * 0.42) + 7.3) * 0.45;
    float px = length(fwidth(v_wp.xz));
    float d = smoothstep(0.25, 0.60, a + 0.55 * (1.0 - r) - 0.02);      // leafy: thick in the middle, broken at the rim
    d = mix(d, 0.72, clamp(px / (big * 0.9) - 0.2, 0.0, 1.0));          // (too fine to see: its mean)
    d *= 1.0 - smoothstep(0.82, 1.0, r);
    if (v_wp.y < 0.0) d = 1.0 - smoothstep(0.35, 1.0, r);               // (a rock's: solid)
    o_col = vec4(mix(vec3(1.0), vec3(0.50, 0.53, 0.58), d * v_sh.z), 1.0);
    o_alb = vec4(1.0);
}
