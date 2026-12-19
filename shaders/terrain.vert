#version 450
#extension GL_GOOGLE_include_directive : require
#include "cloud.glsl"
// a terrain chunk: a 16 x 16 grid (src/terrain.c geo_gen_chunk) placed and sized by the chunk uniform, heights from the height
// texture (R16_UNORM, linear), the normal from its gradient. The skirt vertices (a_pos.y = 1) are dropped to hide cracks.
layout(location = 0) in vec3 a_pos;

layout(set = 0, binding = 0) uniform sampler2D s_hm;
layout(set = 0, binding = 1) uniform sampler2D s_coarse;                   // the whole world at 1/2048 of its size a texel (streamed worlds: beyond the camera's window)
layout(set = 0, binding = 2) uniform sampler2D s_pr;                       // the probe volume (the props read the same one): per probe 6 texels, the ambient cube (see src/gpu.c)
layout(set = 1, binding = 0) uniform U {                                   // cam.w: fog density
    mat4 view_proj; vec4 cam;
    vec4 pv_org;                                                           // the probe volume: xyz: corner, w: 1 once it holds something
    vec4 pv_sp;                                                            // xyz: probe spacing, w: the fog's falloff with altitude
    vec4 pv_dim;                                                           // xyz: probes per axis
    vec4 cl;                                                               // the clouds (cloud.glsl)
    vec4 cl2;
} u;
layout(set = 1, binding = 1) uniform C {
    vec4 chunk;             // xy: south-west corner (x, z), z: size, w: the morph toward the parent grid (0..1)
    vec4 hp;                // hmin, hrange, the height window's size, cells
    vec4 wd;                // x: the world's size when the height texture is only a window around the camera (0: it is the whole world)
} c;

invariant gl_Position;                                                     // (drawn twice, for its depth and then for its light: the same to the last bit)
layout(location = 0) out vec3 v_n;
layout(location = 1) out vec3 v_wp;
layout(location = 2) out vec2 v_uv;
layout(location = 3) out float v_fog;
layout(location = 4) out vec3 v_view;
layout(location = 6) out float v_cs;                                           // the sun's share under the clouds
layout(location = 5) out vec4 v_pr;                                        // the probes' light on this vertex (rgb) and how far inside the volume it is (w); per vertex: the grid is as coarse as the probes

// the near texture (2 m a texel) is a window around the camera; past 1500 m it blends into the coarse whole-world one, which has all of it by 1850 m
// the fog's share of the colour: 1 - the transmittance through a fog whose density falls off with altitude (exp(-k y), k = the look's fog_falloff), integrated along the ray from the eye to the point
float fog_amount(vec3 eye, vec3 p, float dens, float k) {
    float len = length(p - eye), a = k * (p.y - eye.y);
    float f = abs(a) < 1e-3 ? exp(-k * eye.y) : exp(-k * eye.y) * (1.0 - exp(-a)) / a;
    return 1.0 - exp(-len * dens * f);
}

float far_w(vec2 xz) {
    if (c.wd.x <= 0.0) return 0.0;
    return smoothstep(1500.0, 1850.0, max(abs(xz.x - u.cam.x), abs(xz.y - u.cam.z)));
}
float height(vec2 xz) {
    float w = far_w(xz);
    float hn = w < 1.0 ? textureLod(s_hm, (xz + 0.5 * c.hp.z) / c.hp.z, 0.0).r : 0.0;
    float hf = w > 0.0 ? textureLod(s_coarse, xz / c.wd.x + 0.5, 0.0).r : 0.0;
    return c.hp.x + c.hp.y * mix(hn, hf, w);
}

// one axis of the ambient cube at a position (the same lookup as prop.frag's, trilinear: x through the sampler, y and z by hand)
vec4 pv_slab(int a, vec3 i0, vec3 i1, vec3 f) {
    float W = 6.0 * u.pv_dim.x, H = u.pv_dim.y * u.pv_dim.z;
    float x = (float(a) * u.pv_dim.x + i0.x + f.x + 0.5) / W;
    vec4 c00 = textureLod(s_pr, vec2(x, (i0.z * u.pv_dim.y + i0.y + 0.5) / H), 0.0);
    vec4 c10 = textureLod(s_pr, vec2(x, (i0.z * u.pv_dim.y + i1.y + 0.5) / H), 0.0);
    vec4 c01 = textureLod(s_pr, vec2(x, (i1.z * u.pv_dim.y + i0.y + 0.5) / H), 0.0);
    vec4 c11 = textureLod(s_pr, vec2(x, (i1.z * u.pv_dim.y + i1.y + 0.5) / H), 0.0);
    return mix(mix(c00, c10, f.y), mix(c01, c11, f.y), f.z);
}
vec4 probe_light(vec3 p, vec3 n) {
    vec3 ext = u.pv_sp.xyz * u.pv_dim.xyz;
    vec3 q = (p - u.pv_org.xyz) / ext, o = max(-q, q - 1.0) * ext;
    float fade = (1.0 - smoothstep(0.0, 4.0, max(o.x, max(o.y, o.z)))) * u.pv_org.w;
    if (fade <= 0.0) return vec4(0.0);
    vec3 gc = clamp((p - u.pv_org.xyz) / u.pv_sp.xyz - 0.5, vec3(0.0), u.pv_dim.xyz - 1.0);
    vec3 i0 = floor(gc), f = gc - i0, i1 = min(i0 + 1.0, u.pv_dim.xyz - 1.0), nn = n * n;
    vec4 c4 = nn.x * pv_slab(n.x >= 0.0 ? 0 : 1, i0, i1, f) + nn.y * pv_slab(n.y >= 0.0 ? 2 : 3, i0, i1, f) + nn.z * pv_slab(n.z >= 0.0 ? 4 : 5, i0, i1, f);
    vec3 c = c4.rgb / max(c4.a, 1e-3);                  // (a probe inside a solid has weight 0: only the valid ones are averaged)
    return vec4(c, fade * min(c4.a, 1.0));
}

void main() {
    float size = c.chunk.z, cell = size / c.hp.w;
    vec2 xz = c.chunk.xy + a_pos.xz * cell;
    float y = height(xz);
    if (c.chunk.w > 0.0) {                                      // geomorphing: the odd vertices slide to what the parent's grid (every other vertex) would give there
        vec2 od = mod(a_pos.xz, 2.0);
        float hc = y;
        if (od.x > 0.5 && od.y < 0.5) hc = 0.5 * (height(xz - vec2(cell, 0.0)) + height(xz + vec2(cell, 0.0)));
        else if (od.x < 0.5 && od.y > 0.5) hc = 0.5 * (height(xz - vec2(0.0, cell)) + height(xz + vec2(0.0, cell)));
        else if (od.x > 0.5 && od.y > 0.5) hc = 0.5 * (height(xz + vec2(cell, -cell)) + height(xz + vec2(-cell, cell)));
        y = mix(y, hc, c.chunk.w);
    }
    float e = mix(c.hp.z, max(c.wd.x, c.hp.z), far_w(xz)) / 2048.0;                                  // the gradient's step: one texel, for every level of detail (a step that grows with the chunk made each chunk shade differently: blocks)
    float hx = height(xz + vec2(e, 0.0)) - height(xz - vec2(e, 0.0));
    float hz = height(xz + vec2(0.0, e)) - height(xz - vec2(0.0, e));
    v_n = normalize(vec3(-hx, 2.0 * e, -hz));
    if (a_pos.y > 0.5) y -= size * 0.15 + 1.0;                  // skirt
    vec3 p = vec3(xz.x, y, xz.y);
    gl_Position = u.view_proj * vec4(p, 1.0);
    v_wp = p;
    v_uv = xz / 32.0;
    v_view = u.cam.xyz - p;
    v_fog = fog_amount(u.cam.xyz, p, u.cam.w, u.pv_sp.w);
    v_cs = cloud_shadow(p, u.cl, u.cl2);
    v_pr = probe_light(p + v_n * 0.2, v_n);
}
