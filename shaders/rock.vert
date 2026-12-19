#version 450
#extension GL_GOOGLE_include_directive : require
#include "cloud.glsl"
// rocks scattered over the terrain (src/rock.c's mesh, copies made and culled by scatter.comp): the same as prop.vert, but each instance's place, turn and size
// come from the list the compute pass wrote (2 vec4 a rock), from the first one of this LOD's list on. Drawn with prop.frag.
//@msl 1 0 0 0 0
//@msl 1 1 1 0 0
//@msl 0 0 2 0 0
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec2 a_n;
layout(location = 2) in vec2 a_t;
layout(location = 3) in vec2 a_uv;

layout(set = 1, binding = 0) uniform U { mat4 view_proj; vec4 cam; mat4 light_vp; vec4 atm; vec4 cl; vec4 cl2; } u;     // cam.w: fog density, atm.x: its falloff with altitude
layout(set = 1, binding = 1) uniform R { uvec4 base; } rk;           // x: this LOD's first rock in the list
layout(std430, set = 0, binding = 0) readonly buffer I { vec4 inst[]; }; // per rock: xyz where it stands, w its size; the turn about y, and the y, x, z stretch; its tint and the ground's sun shadow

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
    uint i = (rk.base.x + uint(gl_InstanceIndex)) * 3u;
    vec4 a = inst[i], b = inst[i + 1u], t = inst[i + 2u];
    vec3 sc = a.w * b.yzw;
    float c = cos(b.x), s = sin(b.x);
    vec3 p = a_pos * sc, nl = oct_decode(a_n) / sc;
    vec4 w = vec4(a.xyz + vec3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z), 1.0);
    gl_Position = u.view_proj * w;
    v_n = normalize(vec3(c * nl.x + s * nl.z, nl.y, -s * nl.x + c * nl.z));
    v_wp = w.xyz;
    v_uv = a_uv;
    v_view = u.cam.xyz - w.xyz;
    v_fog = fog_amount(u.cam.xyz, w.xyz, u.cam.w, u.atm.x);
    v_cs = cloud_shadow(w.xyz, u.cl, u.cl2) * t.w;                  // (the ground's own sun shadow where it lies: the hill's shade falls on it too)
    // moss and lichen on the sides that face the sky, in patches, where it is not too high
    vec3 mp = w.xyz * 1.3; float mn = fract(sin(dot(floor(mp), vec3(12.9898, 78.233, 37.719))) * 43758.5453);
    float moss = smoothstep(0.35, 0.85, v_n.y + (mn - 0.5) * 0.7 + 0.25 * sin(b.x * 5.0)) * (1.0 - smoothstep(38.0, 55.0, w.y)) * smoothstep(1.0, 5.0, w.y);
    v_tint = mix(t.rgb, vec3(0.42, 0.55, 0.18), moss * 0.85);
    v_ls = (u.light_vp * vec4(w.xyz + v_n * 0.12, 1.0)).xyz;       // (normal offset: shadow acne)
}
