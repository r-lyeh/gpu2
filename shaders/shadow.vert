#version 450
// the sun's (and the point lights') depth pass over the props
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec2 a_n;
layout(location = 2) in vec2 a_t;
layout(location = 3) in vec2 a_uv;
layout(location = 0) out vec2 v_uv;
layout(set = 1, binding = 0) uniform U { mat4 light_vp; } u;
layout(set = 1, binding = 1) uniform M { mat4 model; } m;
void main() { v_uv = a_uv; gl_Position = u.light_vp * (m.model * vec4(a_pos, 1.0)); }
