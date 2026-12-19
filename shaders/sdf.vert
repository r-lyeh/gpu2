#version 450
// the whole picture as one triangle, with the ray through each corner (sdf.frag)
layout(set = 1, binding = 0) uniform U { mat4 vp; vec4 cam; } u;
layout(location = 0) out vec3 v_dir;
void main() {
    vec2 c = vec2(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0);
    mat4 iv = inverse(u.vp);
    vec4 a = iv * vec4(c, 0.0, 1.0), b = iv * vec4(c, 1.0, 1.0);
    v_dir = b.xyz / b.w - a.xyz / a.w;
    gl_Position = vec4(c, u.cam.w, 1.0);                        // (as near as anything of this grid can be: where something nearer is drawn already, the pixel is not even begun)
}
