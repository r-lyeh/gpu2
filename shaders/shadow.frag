#version 450
// the depth pass: only a cut-out material (leaves, chains) writes anything of its own, it throws away the texels the base colour image has no alpha for
layout(location = 0) in vec2 v_uv;
layout(set = 2, binding = 0) uniform sampler2DArray s_ma;     // the material textures (the same array as prop.frag's s_ma)
layout(set = 3, binding = 0) uniform Mt { vec4 params; } mt;  // z: the material's texture layer (-1: none)
void main() {
    if (mt.params.z >= 0.0 && texture(s_ma, vec3(v_uv, mt.params.z)).a < 0.5) discard;
}
