#version 450
// a probe's ambient cube from its capture: for each of the 6 axes, the cosine-weighted sum of the 6 x 8 x 8 captured radiances.
// One 1-pixel draw per probe and axis, into the probe texture's slab of that axis (pixel x = axis * probes in x + the probe's x).
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_vis;                       // (a second target, RG16F) along this axis: the mean distance the probe sees and its square, in probe cells (capped at 4)

layout(set = 2, binding = 0) uniform sampler2D s_atlas;     // the capture: face f of probe row k at (8 f.., 8 k..), 8 x 8 each
layout(set = 2, binding = 1) uniform sampler2D s_dist;      // the same texels' distances (m)
layout(set = 3, binding = 0) uniform I { vec4 p; } u;       // x: the probe's row in the atlas, y: the axis, z: a probe cell (m, the largest spacing)

const float PI = 3.14159265;
const vec3 FD[6] = vec3[](vec3(1, 0, 0), vec3(-1, 0, 0), vec3(0, 1, 0), vec3(0, -1, 0), vec3(0, 0, 1), vec3(0, 0, -1));   // = src/gpu.c
const vec3 FU[6] = vec3[](vec3(0, 1, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(0, 0, 1), vec3(0, 1, 0), vec3(0, 1, 0));

void main() {
    int a = int(u.p.y + 0.5);
    vec3 A = FD[a];
    int row = int(u.p.x);
    vec3 sum = vec3(0.0);
    float back = 0.0, mw = 0.0, m1 = 0.0, m2 = 0.0;
    for (int f = 0; f < 6; f++) {
        vec3 right = normalize(cross(FD[f], FU[f]));
        vec3 up = cross(right, FD[f]);
        for (int j = 0; j < 8; j++) for (int i = 0; i < 8; i++) {
            float x = (float(i) + 0.5) / 8.0 * 2.0 - 1.0, y = 1.0 - (float(j) + 0.5) / 8.0 * 2.0;
            float r2 = 1.0 + x * x + y * y;
            vec3 d = (FD[f] + right * x + up * y) * inversesqrt(r2);
            float dOmega = (1.0 / 16.0) / (r2 * sqrt(r2));              // the solid angle of one texel of a cube face
            vec4 t = texelFetch(s_atlas, ivec2(f * 8 + i, row * 8 + j), 0);
            sum += t.rgb * (max(dot(d, A), 0.0) * dOmega);
            back += (1.0 - t.a) * dOmega / (4.0 * PI);               // (the share of the sphere that shows the back of a surface: 4 pi of solid angle)
            float dc = min(texelFetch(s_dist, ivec2(f * 8 + i, row * 8 + j), 0).r / max(u.p.z, 0.01), 4.0);
            float lw = pow(max(dot(d, A), 0.0), 8.0) * dOmega;            // (a narrow lobe around the axis: what the probe sees that way)
            mw += lw; m1 += lw * dc; m2 += lw * dc * dc;
        }
    }
    float valid = 1.0 - smoothstep(0.15, 0.45, back);                   // inside a solid: no weight, so the walls next to it do not get its darkness
    o_col = vec4(sum / PI * valid, valid);
    o_vis = vec4(m1 / max(mw, 1e-6), m2 / max(mw, 1e-6), 0.0, 1.0);
}
