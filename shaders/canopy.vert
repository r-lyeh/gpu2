#version 450
// the canopy map's crowns: a square round each crown's shadow (see canopy.glsl)
layout(location = 0) in vec4 a_i0;              // the shadow's middle on the map (m), its half length along the sun, its half width
layout(location = 1) in vec4 a_i1;              // the crown's height above the sea, how thick its leaves are, a number of its own, the height of the crown's middle
layout(location = 2) in float a_need;           // how green the ground must be for it to grow (tree.vert has the same test: without it a painted world had the shade of trees that are not there)
layout(set = 0, binding = 0) uniform sampler2DArray s_vt;
layout(set = 1, binding = 0) uniform U { vec4 c0; vec4 c1; vec4 dir; vec4 lv[8]; } u;      // dir: where the sun's light goes over the ground (unit xy); z: 1 for the map from straight above
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec2 v_q;
layout(location = 2) flat out vec4 v_i;
vec4 vt_at(vec2 xz) {                                   // = lod_at in tree.vert
    for (int i = 0; i < 6; i++) { vec2 uv = (xz - u.lv[i].xy) * u.lv[i].z + 0.5; if (max(abs(uv.x - 0.5), abs(uv.y - 0.5)) < 0.4 || i == 5) return textureLod(s_vt, vec3(uv, float(i)), 0.0); }
    return vec4(0.2, 0.3, 0.1, 1.0);
}
void main() {
    if (a_need >= 0.0) {
        vec4 g = vt_at(a_i0.xy + a_i1.w * u.c1.xy); float green = smoothstep(0.05, 0.22, (g.g - max(g.r, g.b)) / (g.g + 0.02));
        if (a_need > smoothstep(0.03, 0.2, green)) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); v_uv = v_q = vec2(0.0); v_i = vec4(0.0); return; }
    }
    int q = gl_VertexIndex % 6;
    vec2 c = vec2((q == 1 || q == 2 || q == 4) ? 1.0 : -1.0, (q == 2 || q == 4 || q == 5) ? 1.0 : -1.0);
    vec2 p = a_i0.xy + u.dir.xy * (c.x * a_i0.z) + vec2(-u.dir.y, u.dir.x) * (c.y * a_i0.w);
    if (u.dir.z > 0.5) p = a_i0.xy + a_i1.w * u.c1.xy + c * a_i0.w * 2.3;
    v_uv = c; v_q = p;
    v_i = vec4(a_i0.w, a_i1.y, (a_i1.x - u.c1.z) * u.c1.w, u.dir.z > 0.5 ? -1.0 : a_i1.z);
    vec2 uv = (p - u.c0.xy - (u.dir.z > 0.5 ? (u.c0.w - 200.0) * u.c1.xy : vec2(0.0))) * abs(u.c0.z);
    gl_Position = vec4(uv.x * 2.0, -uv.y * 2.0, 0.5, 1.0);
}
