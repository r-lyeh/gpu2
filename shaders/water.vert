#version 450
#extension GL_GOOGLE_include_directive : require
#include "water.glsl"
// the sea: a grid of 96 x 96 cells made from the vertex number alone, centered under the camera, its spacing growing with the distance (fine near, 100 m cells at the far edge, where the waves have faded anyway),
// every vertex moved by the Gerstner waves of water.glsl. The pixel stage works out the normal and the foam from the same waves.
layout(set = 1, binding = 0) uniform W {
    mat4 view_proj;
    vec4 cam;               // xyz
    vec4 p;                 // x: the water level (m), y: the grid's half size (m), z: time (s), w: the waves (0 calm .. 2.5)
    vec4 wind;              // xy: the direction the waves travel (unit)
} w;
layout(location = 0) out vec3 v_wp;
layout(location = 1) out vec2 v_p0;
const int N = 96;
void main() {
    int cell = gl_VertexIndex / 6, corner = gl_VertexIndex % 6;
    const vec2 off[6] = vec2[6](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0));
    vec2 u = (vec2(float(cell % N), float(cell / N)) + off[corner]) / float(N) * 2.0 - 1.0;
    vec2 c = floor(w.cam.xz / 2.0) * 2.0;                       // (the grid's center moves in steps)
    vec2 p0 = c + sign(u) * pow(abs(u), vec2(2.2)) * w.p.y;
    Waves wv = waves(p0, w.p.z, w.p.w, w.wind.xy, length(p0 - w.cam.xz));
    v_p0 = p0;
    v_wp = vec3(p0.x + wv.d.x, w.p.x + wv.d.y, p0.y + wv.d.z);
    gl_Position = w.view_proj * vec4(v_wp, 1.0);
}
