#version 450
// a crown's shade: thick in the middle, broken at the rim, with spots of sun (the gaps between leaves are too small to cast a sharp edge: each spot is a round picture of the sun)
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec2 v_q;
layout(location = 2) flat in vec4 v_i;          // the crown's radius, its thickness, its height (0..1), its number
layout(set = 3, binding = 0) uniform F { vec4 p; } f;      // x: how far the sun's rays go sideways for each metre they fall
layout(location = 0) out vec4 o_c;
float h(vec2 c) { vec3 q = fract(vec3(c.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float n2(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f); return mix(mix(h(i), h(i + vec2(1, 0)), f.x), mix(h(i + vec2(0, 1)), h(i + vec2(1, 1)), f.x), f.y); }
void main() {
    float r = length(v_uv), big = clamp(v_i.x * 0.45, 0.9, 2.6);
    if (r > 1.0) discard;
    if (v_i.w < 0.0) { o_c = vec4(v_i.y * (1.0 - smoothstep(0.30, 1.0, r)), v_i.z, 0.0, 1.0); return; }      // (from above: how much sky it takes, fading out well past its rim: a gap between trees sees little of it too)
    float a = n2(v_q / big + v_i.w * 17.0) * 0.6 + n2(v_q / (big * 0.45) + 7.3) * 0.4;
    a = mix(a, 0.5, smoothstep(2.0, 7.0, f.p.x));      // (a low sun comes from far behind the tree, and its disc is wide by then: no spots, and no stripes of them on a wall)
    float d = smoothstep(0.38, 0.62, a + 0.60 * (1.0 - r)) * (1.0 - smoothstep(0.80, 1.0, r)) * v_i.y;
    o_c = vec4(d, d > 0.05 ? v_i.z : 0.0, 0.0, 1.0);
}
