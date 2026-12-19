#version 450
#extension GL_GOOGLE_include_directive : require
#include "cloud.glsl"
// props (glTF meshes, 24 B packed vertices): the model matrix is per draw, the sun's light-space position goes to the fragment stage
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec2 a_n;
layout(location = 2) in vec2 a_t;
layout(location = 3) in vec2 a_uv;

layout(set = 1, binding = 0) uniform U { mat4 view_proj; vec4 cam; mat4 light_vp; vec4 atm; vec4 cl; vec4 cl2; } u;     // cam.w: fog density, atm.x: its falloff with altitude
layout(set = 1, binding = 1) uniform M { mat4 model; } m;

layout(location = 0) out vec3 v_n;
layout(location = 1) out vec3 v_wp;
layout(location = 2) out float v_fog;
layout(location = 3) out vec3 v_view;
layout(location = 4) out vec3 v_ls;
layout(location = 5) out vec2 v_uv;
layout(location = 6) out float v_cs;
layout(location = 7) out vec3 v_tint;

vec3 oct_decode(vec2 e) {
    vec3 v = vec3(e, 1.0 - abs(e.x) - abs(e.y));
    if (v.z < 0.0) v.xy = (1.0 - abs(v.yx)) * vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
    return normalize(v);
}

// the fog's share of the colour: 1 - the transmittance through a fog whose density falls off with altitude (exp(-k y), k = the look's fog_falloff), integrated along the ray from the eye to the point
float fog_amount(vec3 eye, vec3 p, float dens, float k) {
    float len = length(p - eye), a = k * (p.y - eye.y);
    float f = abs(a) < 1e-3 ? exp(-k * eye.y) : exp(-k * eye.y) * (1.0 - exp(-a)) / a;
    return 1.0 - exp(-len * dens * f);
}

void main() {
    vec4 w = m.model * vec4(a_pos, 1.0);
    gl_Position = u.view_proj * w;
    v_n = normalize(mat3(m.model) * oct_decode(a_n));
    v_wp = w.xyz;
    v_uv = a_uv;
    v_view = u.cam.xyz - w.xyz;
    v_fog = fog_amount(u.cam.xyz, w.xyz, u.cam.w, u.atm.x);
    v_cs = cloud_shadow(w.xyz, u.cl, u.cl2);
    v_tint = vec3(1.0);
    v_ls = (u.light_vp * vec4(w.xyz + v_n * (0.12 + 0.30 * smoothstep(0.6, 0.0, abs(dot(v_n, normalize(vec3(u.light_vp[0][2], u.light_vp[1][2], u.light_vp[2][2])))))), 1.0)).xyz;       // (normal offset, more where the light only grazes the face: shadow acne)
}
