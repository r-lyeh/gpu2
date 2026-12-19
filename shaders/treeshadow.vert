#version 450
#extension GL_GOOGLE_include_directive : require
// the near part of the canopy map (canopy.glsl): the plants' own meshes as the sun sees them, slid down its rays to sea level
layout(set = 0, binding = 0) uniform sampler2DArray s_vt;
layout(location = 0) in vec4 a_p;                       // = tree.vert's
layout(location = 1) in vec4 a_n;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_c;
layout(location = 4) in vec4 a_i0;
layout(location = 5) in vec4 a_i1;
layout(set = 1, binding = 0) uniform U { vec4 c0; vec4 c1; vec4 dir; vec4 lv[8]; } u;      // = canopy.vert's; dir.x: 1 / the metres it covers
layout(location = 0) out vec3 v_uv;
layout(location = 1) out vec2 v_h;                      // how high (0..1), 1 for a leaf
vec4 vt_at(vec2 xz) {
    for (int i = 0; i < 6; i++) { vec2 uv = (xz - u.lv[i].xy) * u.lv[i].z + 0.5; if (max(abs(uv.x - 0.5), abs(uv.y - 0.5)) < 0.4 || i == 5) return textureLod(s_vt, vec3(uv, float(i)), 0.0); }
    return vec4(0.2, 0.3, 0.1, 1.0);
}
void main() {
    v_uv = vec3(0.0); v_h = vec2(0.0);
    if (a_i1.w >= 0.0) {
        vec4 g = vt_at(a_i0.xy); float green = smoothstep(0.05, 0.22, (g.g - max(g.r, g.b)) / (g.g + 0.02));
        if (a_i1.w > smoothstep(0.03, 0.2, green)) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
    }
    float s = a_i0.z, cy = cos(a_i1.y), sy = sin(a_i1.y), leaf = a_c.a > 0.45 ? 1.0 : 0.0; vec3 lp = a_p.xyz * 32.0 * s, P = vec3(a_i0.x, a_i1.z, a_i0.y) + vec3(lp.x * cy - lp.z * sy, lp.y, lp.x * sy + lp.z * cy);
    v_uv = vec3(a_uv * 16.0, floor(a_c.a * 255.0 + 0.5) - 128.0 * leaf); v_h = vec2((P.y - u.c0.w + 240.0) * 0.01, leaf);
    vec2 uv = (P.xz - P.y * u.c1.xy - u.c0.xy) * u.dir.x;
    gl_Position = vec4(uv.x * 2.0, -uv.y * 2.0, 0.5, 1.0);
}
