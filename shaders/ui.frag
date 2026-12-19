#version 450
// a picture laid over the window, pixel for pixel (r_set_overlay)
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D s_img;
layout(set = 3, binding = 0) uniform U { vec4 p; } u;           // x: how solid
void main() { vec4 c = texture(s_img, v_uv); o_col = vec4(c.rgb, c.a * u.p.x); }
