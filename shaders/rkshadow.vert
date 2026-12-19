#version 450
// the rocks' shadows on the ground: per rock of a LOD's list (scatter.comp) a 4 x 4 patch on the terrain, an ellipse stretched along the sun from the rock's foot as far
// as its height throws it, drawn as a multiply by vshadow.frag (the same as the trees' patches in veg.vert). Weaker where the ground is already in the sun's shadow,
// with a low sun gone, and fading into the fog.
//@msl 0 0 0 0 0
//@msl 0 1 2 0 0
//@msl 1 0 0 0 0
//@msl 1 1 1 0 0
layout(set = 0, binding = 0) uniform sampler2D s_hm;
layout(std430, set = 0, binding = 1) readonly buffer I { vec4 inst[]; };     // 3 vec4 a rock (see rock.vert)
layout(set = 1, binding = 0) uniform U {
    mat4 view_proj;
    vec4 cam;               // xyz, w: the fog's density
    vec4 sun;               // xyz: where the sun's light goes, w: the fog's falloff with altitude
    vec4 hp;                // hmin, hrange, the height window's size
} u;
layout(set = 1, binding = 1) uniform R { uvec4 base; } rk;              // x: this LOD's first rock in the list
layout(location = 0) out vec3 v_wp;          // y below 0: a solid thing's shadow, not a crown's
layout(location = 6) out vec4 v_sh;

float height(vec2 xz) { return u.hp.x + u.hp.y * textureLod(s_hm, (xz + 0.5 * u.hp.z) / u.hp.z, 0.0).r; }
float fog_amount(vec3 eye, vec3 p, float dens, float k) {
    float len = length(p - eye), a = k * (p.y - eye.y);
    float f = abs(a) < 1e-3 ? exp(-k * eye.y) : exp(-k * eye.y) * (1.0 - exp(-a)) / a;
    return 1.0 - exp(-len * dens * f);
}
void main() {
    uint i = (rk.base.x + uint(gl_InstanceIndex)) * 3u;
    vec4 a = inst[i], b = inst[i + 1u], t = inst[i + 2u];
    vec3 sd = normalize(u.sun.xyz);
    float up = clamp(-sd.y, 0.0, 1.0);
    float g0 = height(a.xz);
    float Ht = a.y + 0.8 * a.w * b.y - g0, rad = 0.9 * a.w * max(b.z, b.w);
    if (up < 0.08 || Ht < 0.05) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); v_sh = vec4(0.0); return; }
    vec2 dxz = normalize(sd.xz + vec2(1e-5)), perp = vec2(-dxz.y, dxz.x);
    // where the light past the rock's top meets the ground: it goes down `up` for every sqrt(1 - up^2) along, and the ground rises toward it (a slope that faces the sun: a short shadow) or falls away (a long one)
    float along = sqrt(max(1.0 - up * up, 0.0)), sl = (height(a.xz + dxz * 1.5) - height(a.xz - dxz * 1.5)) / 3.0, down = up + along * sl;
    if (down < 0.02) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); v_sh = vec4(0.0); return; }      // (a slope turned away from the sun: all of it is in shade)
    float L = min(Ht * along / down, 3.0 * Ht);
    float ea = min((up * rad + along * 0.5 * Ht) / down, 1.5 * Ht + rad), eb = rad;      // (half the rock's outline as the sun sees it, laid on that slope: on level ground half the throw and the rock's radius)
    int cell = gl_VertexIndex / 6, q = gl_VertexIndex % 6;
    int ci = (q == 1 || q == 3 || q == 4) ? 1 : 0, cj = (q == 2 || q == 4 || q == 5) ? 1 : 0;
    vec2 uv = vec2(float(cell % 4 + ci) / 4.0, float(cell / 4 + cj) / 4.0) * 2.0 - 1.0;
    vec2 xz = a.xz + dxz * (0.5 * L) + dxz * uv.x * ea + perp * uv.y * eb;
    vec3 P = vec3(xz.x, height(xz) + 0.15 + 0.012 * length(xz - u.cam.xz), xz.y);
    float strength = smoothstep(0.08, 0.3, up) * smoothstep(0.02, 0.15, down) * smoothstep(0.05, 0.4, t.w) * 0.85;
    v_wp = vec3(xz.x, -1.0, xz.y);
    v_sh = vec4(uv, strength * (1.0 - fog_amount(u.cam.xyz, P, u.cam.w, u.sun.w)), 0.0);
    gl_Position = u.view_proj * vec4(P, 1.0);
}
