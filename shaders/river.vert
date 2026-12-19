#version 450
// a river's water: the strip that src/river.c laid along its course. Far away it is lifted a little, where the ground's mesh is too coarse for its bed
layout(set = 1, binding = 0) uniform W { mat4 view_proj; vec4 cam; vec4 p; vec4 wind; } w;      // = water.vert's
layout(location = 0) in vec4 a_p;
layout(location = 1) in vec4 a_r;
layout(location = 2) in vec2 a_d;
layout(location = 0) out vec3 v_wp;
layout(location = 1) out vec2 v_p0;
layout(location = 2) out vec4 v_r;                      // metres from the spring, metres across, half the width, how steep
layout(location = 3) out vec3 v_d;                      // the way it runs, white water
void main() {
    v_wp = a_p.xyz; v_wp.y += smoothstep(-1.8, 0.0, a_p.y) * clamp((length(a_p.xyz - w.cam.xyz) - 60.0) * 0.003, 0.0, 0.6);
    v_wp.xz += a_d * smoothstep(0.8, 1.5, a_r.z) * (0.45 + 0.012 * length(a_p.xyz - w.cam.xyz));      // (a waterfall stands off its rock)
    v_p0 = a_p.xz; v_r = vec4(a_p.w, a_r.xyz); v_d = vec3(a_d, a_r.w);
    gl_Position = w.view_proj * vec4(v_wp, 1.0);
    // (down a step the bed's coarse mesh comes through here and there: in the middle of the stream the water counts as a little nearer than it is)
    float k = smoothstep(0.08, 0.30, a_r.z) * (1.0 - smoothstep(0.80, 1.0, abs(a_r.x) / a_r.y));
    if (k > 0.0) { vec3 e = w.cam.xyz - v_wp; vec4 c = w.view_proj * vec4(v_wp + e * min(0.55 * k / max(length(e), 0.1), 0.4), 1.0); gl_Position.z = c.z / c.w * gl_Position.w; }
}
