#version 450
// a probe's eye: the props lit by the sun and the point lights (with their shadows) and by the probes' previous sweep (that is the bounce:
// each sweep adds one). Diffuse only, radiance out, no fog or tone-map: this is rendered into the capture atlas (RGBA16F).
layout(location = 0) in vec3 v_n;
layout(location = 1) in vec3 v_wp;
layout(location = 2) in float v_fog;
layout(location = 3) in vec3 v_view;
layout(location = 4) in vec3 v_ls;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_dist;                   // (a second target, R16F) how far the probe sees in this texel: the visibility test (integrate.frag, prop.frag)

layout(set = 2, binding = 0) uniform sampler2D s_sm;
layout(set = 2, binding = 1) uniform sampler2DArray s_pl;     // the first point light's shadow: 6 faces, depth from the light
layout(set = 3, binding = 0) uniform L {                // = LtFrame in src/common.h
    vec4 sun_dir;
    vec4 sun_rgb;
    vec4 ambient_rgb;
    ivec4 counts;                                       // x: point lights
    vec4 sky_h;                                         // the look (see r_look)
    vec4 sky_z;
    vec4 sky_g;
    vec4 air0, air1;                                    // the air (air.glsl)
    vec4 can0, can1;                                    // the canopy map (canopy.glsl)
    vec4 lp[16];                                         // xyz: position, w: radius
    vec4 lc[16];                                         // rgb: color times intensity, w: the light's shadow slot + 1 (0: none)
    vec4 sh[9];
    vec4 ld[16];                                         // xyz: where a spot light points, w: the cosine of its outer angle (-1: a point light)
    vec4 la[16];                                         // x, y: half size of an area light, z: 1 when the light is one
} l;

// an area light (a rectangle that faces ld.xyz, half sizes in la.xy): the nearest point of the rectangle to P stands for the light, and only the front of it shines
vec3 area_point(int i, vec3 P) {
    vec3 c = l.lp[i].xyz, nr = l.ld[i].xyz;
    vec3 up = abs(nr.y) > 0.99 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
    vec3 rt = normalize(cross(up, nr)), u = cross(nr, rt), q = P - c;
    return c + rt * clamp(dot(q, rt), -l.la[i].x, l.la[i].x) + u * clamp(dot(q, u), -l.la[i].y, l.la[i].y);
}


// a spot light's share at a pixel: 1 inside its inner cone, fading to 0 at the outer angle (-1 in w: a point light, all around). `toward` goes from the pixel to the light
float spot_cone(int i, vec3 toward) {
    float cw = l.ld[i].w;
    if (cw <= -0.5) return 1.0;
    float c = dot(-toward, l.ld[i].xyz);
    return smoothstep(cw, mix(cw, 1.0, 0.35), c);
}

layout(set = 3, binding = 2) uniform Pl {
    mat4 face[24];                                      // per shadow slot (4): +x -x +y -y +z -z, world -> that face's clip
    vec4 info;                                          // x: near, y: far, z: 1 when the shadow exists
} pl;
layout(set = 2, binding = 2) uniform sampler2D s_pr;          // the probe volume: per probe 6 texels (ambient cube: +x -x +y -y +z -z), see src/gpu.c
layout(set = 2, binding = 3) uniform sampler2D s_prv;         // per probe and axis: the mean distance it sees and its square (in cells; integrate.frag): the visibility test
layout(set = 2, binding = 4) uniform sampler2D s_pro;         // per probe: its offset from its cell's center (moved out of the geometry: src/gpu.c r__probe_relocate)
layout(set = 3, binding = 3) uniform Pv {
    vec4 org;                                           // xyz: the volume's corner, w: 1 once the probes hold something
    vec4 sp;                                            // xyz: probe spacing
    vec4 dim;                                           // xyz: probes per axis
} pv;

// one axis of the ambient cube at a position: bilinear in x through the sampler (inside the axis' slab), by hand in y and z
vec2 pv_vis(int a, vec3 idx) {                          // one probe's visibility moments on one axis
    return texture(s_prv, vec2((float(a) * pv.dim.x + idx.x + 0.5) / (6.0 * pv.dim.x), (idx.z * pv.dim.y + idx.y + 0.5) / (pv.dim.y * pv.dim.z))).rg;
}
vec4 pv_probe(int a, vec3 idx) {                        // one probe's value on one axis of its ambient cube
    return texture(s_pr, vec2((float(a) * pv.dim.x + idx.x + 0.5) / (6.0 * pv.dim.x), (idx.z * pv.dim.y + idx.y + 0.5) / (pv.dim.y * pv.dim.z)));
}
vec4 pv_slab(int a, vec3 i0, vec3 i1, vec3 f) {
    float W = 6.0 * pv.dim.x, H = pv.dim.y * pv.dim.z;
    float u = (float(a) * pv.dim.x + i0.x + f.x + 0.5) / W;
    vec4 c00 = texture(s_pr, vec2(u, (i0.z * pv.dim.y + i0.y + 0.5) / H));
    vec4 c10 = texture(s_pr, vec2(u, (i0.z * pv.dim.y + i1.y + 0.5) / H));
    vec4 c01 = texture(s_pr, vec2(u, (i1.z * pv.dim.y + i0.y + 0.5) / H));
    vec4 c11 = texture(s_pr, vec2(u, (i1.z * pv.dim.y + i1.y + 0.5) / H));
    return mix(mix(c00, c10, f.y), mix(c01, c11, f.y), f.z);
}

// a probe cube's light over the hemisphere of n. The cube holds the irradiance at the 6 axes; between them it is the even part times n^2 plus the odd part times n, which is what the irradiance
// of any light does to its second order. (Weights of n^2 alone, one side per axis, have no slope at the axes: a normal map on a wall or a curtain that faces one did nothing)
vec3 cube_eval(vec3 c[6], vec3 n) {
    vec3 s = n * n, o = 0.5 * n;
    return max((c[0] + c[1]) * (0.5 * s.x) + (c[2] + c[3]) * (0.5 * s.y) + (c[4] + c[5]) * (0.5 * s.z) + (c[0] - c[1]) * o.x + (c[2] - c[3]) * o.y + (c[4] - c[5]) * o.z, vec3(0.0));
}
// the indirect light arriving at p over the hemisphere of n: the probes' ambient cube, trilinear, faded out beyond the volume's edge
vec3 probe_ambient(vec3 p, vec3 n, vec3 fallback) {
    vec3 ext = pv.sp.xyz * pv.dim.xyz;
    vec3 q = (p - pv.org.xyz) / ext, o = max(-q, q - 1.0) * ext;
    float fade = (1.0 - smoothstep(0.0, 4.0, max(o.x, max(o.y, o.z)))) * pv.org.w;
    if (fade <= 0.0) return fallback;
    vec3 gc = clamp((p - pv.org.xyz) / pv.sp.xyz - 0.5, vec3(0.0), pv.dim.xyz - 1.0);
    vec3 i0 = floor(gc), f = gc - i0, i1 = min(i0 + 1.0, pv.dim.xyz - 1.0);
    // the 8 probes around p, each weighted by its trilinear share and by the side of the surface it is on: a probe behind the surface (inside the cube, or past its
    // edge in front of another face) sees other light, and blending it in washed a face out (the short box's face toward the green wall came out white over green)
    vec3 pc[6];
    for (int a = 0; a < 6; a++) pc[a] = vec3(0.0);
    float va = 0.0;
    float wsum = 0.0;
    for (int k = 0; k < 8; k++) {
        vec3 o3 = vec3(float(k & 1), float((k >> 1) & 1), float((k >> 2) & 1));
        vec3 idx = mix(i0, i1, o3), tw = mix(1.0 - f, f, o3);
        vec3 dir = pv.org.xyz + (idx + 0.5) * pv.sp.xyz + texture(s_pro, vec2((idx.x + 0.5) / pv.dim.x, (idx.z * pv.dim.y + idx.y + 0.5) / (pv.dim.y * pv.dim.z))).xyz - p;
        float dl = length(dir), side = dl > 1e-3 ? dot(dir / dl, n) * 0.5 + 0.5 : 1.0;
        side = mix(1.0, side * side + 0.02, smoothstep(0.15, 0.5, dl / max(pv.sp.x, max(pv.sp.y, pv.sp.z))));      // (a probe right at the surface: its direction swings, so it counts whole)
        // the visibility test (as DDGI's): does the probe see as far as p, in p's direction? Its mean distance that way and the spread of it (Chebyshev): a probe behind a
        // wall or inside the box sees the wall nearer than p, and drops out; this is what keeps a probe past an edge from washing a face out
        float cell = max(pv.sp.x, max(pv.sp.y, pv.sp.z)), dp = min(dl / cell, 4.0);
        vec3 pd = dl > 1e-3 ? -dir / dl : n, pd2 = pd * pd;
        vec2 mo = pd2.x * pv_vis(pd.x >= 0.0 ? 0 : 1, idx) + pd2.y * pv_vis(pd.y >= 0.0 ? 2 : 3, idx) + pd2.z * pv_vis(pd.z >= 0.0 ? 4 : 5, idx);
        float vis = 1.0;
        if (dp > mo.x + 0.05) {
            float var = max(mo.y - mo.x * mo.x, 0.004), dd = dp - mo.x;
            vis = var / (var + dd * dd);
            vis = max(vis * vis * vis, 0.0);
        }
        float w = tw.x * tw.y * tw.z * side * (vis + 0.002);
        for (int a = 0; a < 6; a++) { vec4 t = pv_probe(a, idx); pc[a] += w * t.rgb; if (a == 0) va += w * t.a; }
        wsum += w;
    }
    for (int a = 0; a < 6; a++) pc[a] /= max(va, 1e-6);        // (a probe inside a solid has weight 0: only the valid ones are averaged)
    return mix(fallback, cube_eval(pc, n), fade * min(va / max(wsum, 1e-6), 1.0));
}

layout(set = 3, binding = 1) uniform Mt {
    vec4 color;
    vec4 params;                                        // x: roughness, y: metallic
    vec4 emissive;
} mt;

const float PI = 3.14159265;

float sun_shadow() {
    vec2 uv = vec2(v_ls.x * 0.5 + 0.5, 0.5 - v_ls.y * 0.5);
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || v_ls.z > 1.0) return 1.0;
    vec2 px = 1.0 / vec2(textureSize(s_sm, 0));
    float lit = 0.0;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)
        lit += (v_ls.z - 0.0015 <= texture(s_sm, uv + vec2(x, y) * px).r) ? 1.0 : 0.0;
    return lit / 9.0;
}

float point_shadow(int slot, int li, vec3 n) {                          // the light li's shadow, in the cube map of its slot (1 to 4)
    if (pl.info.z < 0.5 || slot < 1) return 1.0;
    vec3 P = v_wp + n * 0.1;
    vec3 d = P - l.lp[li].xyz, a = abs(d);
    int f = (a.x >= a.y && a.x >= a.z) ? (d.x > 0.0 ? 0 : 1) : (a.y >= a.z ? (d.y > 0.0 ? 2 : 3) : (d.z > 0.0 ? 4 : 5));
    if (l.ld[li].w > -0.5 || l.la[li].z > 0.5) f = 0;                   // a spot or an area light has one face, along its direction
    f += 6 * (slot - 1);
    vec4 c = pl.face[f] * vec4(P, 1.0);
    if (c.w <= 0.0 || abs(c.x) > c.w || abs(c.y) > c.w) return 1.0;       // (outside that face's frustum: the light's own cone or half space ends about there)
    vec2 uv = vec2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
    float bias = 0.04 + 0.01 * c.w;
    vec2 px = 1.0 / vec2(textureSize(s_pl, 0).xy);
    float nr = pl.info.x, fr = pl.info.y, lit = 0.0;
    bool area = l.la[li].z > 0.5;                                        // a rectangle lights from many points: a wide, soft penumbra (5 x 5 taps, 1.6 texels apart) and a little of its light always gets round the occluder
    int K = area ? 2 : 1;
    float st = area ? 1.6 : 1.0;
    for (int y = -K; y <= K; y++) for (int x = -K; x <= K; x++) {
        float z = texture(s_pl, vec3(uv + vec2(x, y) * px * st, float(f))).r;
        float stored = nr * fr / (fr - z * (fr - nr));                  // depth 0..1 -> distance along the face's axis
        lit += (c.w - bias <= stored) ? 1.0 : 0.0;
    }
    lit /= float((2 * K + 1) * (2 * K + 1));
    return area ? mix(lit, 1.0, 0.12) : lit;
}

void main() {
    vec3 n = normalize(v_n);
    vec3 V = normalize(v_view);
    if (dot(n, V) < 0.0) n = -n;
    vec3 alb = mt.color.rgb * (1.0 - mt.params.y);
    float sh = sun_shadow();
    vec3 e = max(dot(n, -l.sun_dir.xyz), 0.0) * l.sun_rgb.rgb * sh;
    for (int i = 0; i < l.counts.x && i < 16; i++) {
        bool area = l.la[i].z > 0.5;
        vec3 d = (area ? area_point(i, v_wp) : l.lp[i].xyz) - v_wp;
        float dist = length(d);
        if (dist >= l.lp[i].w) continue;                  // outside the light's radius
        float w = clamp(1.0 - pow(dist / l.lp[i].w, 4.0), 0.0, 1.0);
        e += max(dot(n, d / dist), 0.0) * l.lc[i].rgb * w * w / (1.0 + 0.1 * dist * dist) * (area ? max(dot(-d / dist, l.ld[i].xyz), 0.0) : spot_cone(i, d / dist)) * point_shadow(int(l.lc[i].w + 0.5), i, n);
    }
    vec3 sky = l.ambient_rgb.rgb * 1.6, ground = l.ambient_rgb.rgb * 0.5;
    e += probe_ambient(v_wp + n * 0.2, n, mix(ground, sky, 0.5 + 0.5 * n.y));
    o_col = vec4(alb * e, gl_FrontFacing ? 1.0 : 0.0);       // (no emissive: every emissive material is a light as well, and what that light does is already in e: with both, a lamp counted twice)
    o_dist = vec4(length(v_view));          // (alpha: 0 where the probe sees the back of a surface, i.e. it sits inside a solid)
}
