#version 450
// the internal image to the window: "sharp bilinear". Nearest at non-integer scales makes uneven pixels (some twice as wide as others), plain bilinear is blurry:
// this keeps each source pixel flat in the middle and blends only across the width of one output pixel at its edges.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;

layout(set = 2, binding = 0) uniform sampler2D s_img;           // a linear sampler
layout(set = 3, binding = 0) uniform U { vec4 p; } u;           // xy: the source size in pixels, z: output pixels per source pixel

void main() {
    vec2 texel = v_uv * u.p.xy;
    vec2 base = floor(texel), cd = fract(texel) - 0.5;
    float range = max(0.5 - 0.5 / u.p.z, 0.0);
    vec2 f = (cd - clamp(cd, -range, range)) * u.p.z + 0.5;
    o_col = vec4(texture(s_img, (base + f) / u.p.xy).rgb, 1.0);
}
