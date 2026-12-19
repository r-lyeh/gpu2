#version 450
// a leaf's or a branch's place in the near canopy map: how much it takes, and how high it hangs (times that, so that a blend with nothing keeps the height)
layout(location = 0) in vec3 v_uv;
layout(location = 1) in vec2 v_h;
layout(set = 2, binding = 0) uniform sampler2DArray s_tile;
layout(location = 0) out vec4 o_c;
void main() {
    float r = 1.0;
    if (v_h.y > 0.5) { float a = texture(s_tile, v_uv).a; if (a < 0.2) discard; r = smoothstep(0.2, 0.40, a); }
    o_c = vec4(r, r * v_h.x, 0.0, 1.0);
}
