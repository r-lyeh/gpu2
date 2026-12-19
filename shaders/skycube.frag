#version 450
#extension GL_GOOGLE_include_directive : require
#include "cloud.glsl"
#include "film.glsl"
#include "air.glsl"
// the sky cube: the sky as a specular environment, one face and one mip level a draw. Mip m stands for the roughness m / 4: each texel averages the sky (gradient, sun glow, clouds)
// over a cone around its direction, the cone as wide as a GGX lobe of that roughness. Drawn again when the sky changes (src/gpu.c). The target is float: linear light.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 3, binding = 0) uniform S {
    vec4 sun;               // xyz: toward the sun, w: the sky's brightness
    vec4 sunc;              // the sun's colour
    vec4 sky_h;             // the look: horizon rgb
    vec4 sky_z;             // zenith rgb, w: its power
    vec4 sky_g;             // x: the sun glow's strength, y: its tightness
    vec4 cl;                // the clouds (cloud.glsl)
    vec4 cl2;
    vec4 eye;               // where the clouds are seen from
    vec4 par;               // x: the face, y: the roughness
    vec4 air0, air1;        // the air (air.glsl)
    vec4 amb;               // the sky's light on the clouds
} s;
layout(set = 2, binding = 0) uniform sampler3D s_noise;
#include "clouds.glsl"

vec3 sky_at(vec3 d, float j) {                          // (below the horizon the horizon's colour: the surface's own ground light is mixed in by the reader)
    vec3 dd = normalize(vec3(d.x, max(d.y, 0.0), d.z) + vec3(1e-5));
    vec3 c = sky_radiance(dd, s.sun.xyz, s.sunc.rgb, s.sun.w, s.sky_h, s.sky_z, s.sky_g, s.air0, s.air1);
    vec4 cl = clouds_march(s.eye.xyz, dd, s.sun.xyz, s.sunc.rgb, s.amb.rgb, s.cl, s.cl2, 6, j);
    return c * cl.a + cl.rgb;
}

void main() {
    float u = v_uv.x * 2.0 - 1.0, v = v_uv.y * 2.0 - 1.0;                // (v runs down the face, as the rows of a texture do)
    int f = int(s.par.x + 0.5);
    vec3 d = f == 0 ? vec3(1.0, -v, -u) : f == 1 ? vec3(-1.0, -v, u) : f == 2 ? vec3(u, 1.0, v) : f == 3 ? vec3(u, -1.0, -v) : f == 4 ? vec3(u, -v, 1.0) : vec3(-u, -v, -1.0);
    d = normalize(d);
    float rough = s.par.y;
    float cone = 1.4 * rough * rough;                                   // the half angle of the lobe
    vec3 acc = vec3(0.0);
    if (cone < 0.01) acc = sky_at(d, 0.5);
    else {
        vec3 a = abs(d.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        vec3 t1 = normalize(cross(a, d)), t2 = cross(d, t1);
        const int N = 24;
        float cmin = cos(cone);
        for (int i = 0; i < N; i++) {
            float z = 1.0 - (1.0 - cmin) * (float(i) + 0.5) / float(N), r = sqrt(max(1.0 - z * z, 0.0)), ang = float(i) * 2.39996323;
            acc += sky_at(t1 * (r * cos(ang)) + t2 * (r * sin(ang)) + d * z, fract(float(i) * 0.618));
        }
        acc /= float(N);
    }
    o_col = vec4(acc, 1.0);
}
