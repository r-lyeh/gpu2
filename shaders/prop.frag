#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
#include "air.glsl"
#include "canopy.glsl"
// props: metal-rough PBR (the terrain's BRDF) from the material's factors, the sun with a shadow map (3x3 PCF), up to 4 point lights
// (no shadows yet), indirect light from the probe volume (sky hemisphere outside it), fog, ACES.
layout(location = 0) in vec3 v_n;
layout(location = 1) in vec3 v_wp;
layout(location = 2) in float v_fog;
layout(location = 3) in vec3 v_view;
layout(location = 4) in vec3 v_ls;
layout(location = 5) in vec2 v_uv;
layout(location = 6) in float v_cs;
layout(location = 7) in vec3 v_tint;                                    // a colour on the albedo (1 for the props; the rocks: a share of the ground's colour under them)
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;                                    // the albedo for the demodulated TAA (see terrain.frag)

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


// the sky's light on a surface facing n (irradiance / pi, spherical harmonics made on the CPU: lt_sky_sh in src/lightlist.c)
vec3 sh_irr(vec3 n) {
    return max(l.sh[0].rgb + l.sh[1].rgb * n.y + l.sh[2].rgb * n.z + l.sh[3].rgb * n.x + l.sh[4].rgb * (n.x * n.y) + l.sh[5].rgb * (n.y * n.z)
             + l.sh[6].rgb * (3.0 * n.z * n.z - 1.0) + l.sh[7].rgb * (n.x * n.z) + l.sh[8].rgb * (n.x * n.x - n.y * n.y), vec3(0.0));
}

layout(set = 3, binding = 2) uniform Pl {
    mat4 face[24];                                      // per shadow slot (4): +x -x +y -y +z -z, world -> that face's clip
    vec4 info;                                          // x: near, y: far, z: 1 when the shadow exists
} pl;
layout(set = 2, binding = 3) uniform sampler2DArray s_ma;     // material textures, one layer per textured material (src/gltf.c): base color (sRGB)
layout(set = 2, binding = 8) uniform sampler2D s_can;         // the shade of the trees (canopy.glsl)
layout(set = 2, binding = 5) uniform samplerCube s_sky;        // the sky as a specular environment (src/gpu.c, skycube.frag): mip m is the roughness m / 4, linear light
layout(set = 2, binding = 4) uniform sampler2DArray s_mb;     // normal xy, roughness, metallic
layout(set = 2, binding = 2) uniform sampler2D s_pr;          // the probe volume: per probe 6 texels (ambient cube: +x -x +y -y +z -z), see src/gpu.c
layout(set = 2, binding = 6) uniform sampler2D s_prv;         // per probe and axis: the mean distance it sees and its square (in cells; integrate.frag): the visibility test
layout(set = 2, binding = 7) uniform sampler2D s_pro;         // per probe: its offset from its cell's center (moved out of the geometry: src/gpu.c r__probe_relocate)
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

// the indirect light arriving at p over the hemisphere of n: the probes' ambient cube, trilinear, faded out beyond the volume's edge
// the sky as a specular environment: the sky cube (the gradient, the sun's glow and the clouds, prefiltered by roughness: src/gpu.c, skycube.frag) above the horizon, the harmonics'
// downward light below it (the horizon softens with roughness), and the roughest surfaces take the harmonics as before
vec3 sky_env(vec3 R, float rough) {
    float a = rough * rough;
    vec3 c = textureLod(s_sky, R, rough * 4.0).rgb;
    float w = 0.03 + 0.55 * a;
    vec3 e = mix(sh_irr(vec3(0.0, -1.0, 0.0)), c, smoothstep(-w, w, R.y));
    return mix(e, sh_irr(R), smoothstep(0.6, 1.0, rough));
}

// a probe cube's light over the hemisphere of n. The cube holds the irradiance at the 6 axes; between them it is the even part times n^2 plus the odd part times n, which is what the irradiance
// of any light does to its second order. (Weights of n^2 alone, one side per axis, have no slope at the axes: a normal map on a wall or a curtain that faces one did nothing)
vec3 cube_eval(vec3 c[6], vec3 n) {
    vec3 s = n * n, o = 0.5 * n;
    return max((c[0] + c[1]) * (0.5 * s.x) + (c[2] + c[3]) * (0.5 * s.y) + (c[4] + c[5]) * (0.5 * s.z) + (c[0] - c[1]) * o.x + (c[2] - c[3]) * o.y + (c[4] - c[5]) * o.z, vec3(0.0));
}
// the volume's share at p for a surface that looks along n (0: outside it, the sky's hemisphere light)
float probe_fade(vec3 p, vec3 n) {
    vec3 ext = pv.sp.xyz * pv.dim.xyz;
    vec3 q = (p - pv.org.xyz) / ext, o = max(-q, q - 1.0) * ext;
    float fade = (1.0 - smoothstep(0.0, 4.0, max(o.x, max(o.y, o.z)))) * pv.org.w;
    {   // an outer wall (within 4 m of the volume's side, facing out of it, or outside it): the probes inside see the room, not the sky that wall looks at, so the hemisphere light takes over
        float dx[4] = float[4](p.x - pv.org.x, pv.org.x + ext.x - p.x, p.z - pv.org.z, pv.org.z + ext.z - p.z);   // distances to the four sides: each side fades on its own, so nothing jumps where the nearest side changes
        float nd[4] = float[4](-n.x, n.x, -n.z, n.z);
        for (int s4 = 0; s4 < 4; s4++) fade *= 1.0 - smoothstep(0.3, 0.75, nd[s4]) * (1.0 - smoothstep(0.0, 4.0, max(dx[s4], 0.0)));
    }
    return fade;
}
// the 8 probes around p blended into one cube (rgb on the 6 axes), for a surface with the normal n; returns how valid it is (0: every probe is inside something)
float probe_gather(vec3 p, vec3 n, out vec3 c[6]) {
    for (int a = 0; a < 6; a++) c[a] = vec3(0.0);
    float va = 0.0;
    vec3 gc = clamp((p - pv.org.xyz) / pv.sp.xyz - 0.5, vec3(0.0), pv.dim.xyz - 1.0);
    vec3 i0 = floor(gc), f = gc - i0, i1 = min(i0 + 1.0, pv.dim.xyz - 1.0);
    // the 8 probes around p, each weighted by its trilinear share and by the side of the surface it is on: a probe behind the surface (inside the cube, or past its
    // edge in front of another face) sees other light, and blending it in washed a face out (the short box's face toward the green wall came out white over green)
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
        for (int a = 0; a < 6; a++) { vec4 t = pv_probe(a, idx); c[a] += w * t.rgb; if (a == 0) va += w * t.a; }
        wsum += w;
    }
    for (int a = 0; a < 6; a++) c[a] /= max(va, 1e-6);         // (a probe inside a solid has weight 0: only the valid ones are averaged)
    return min(va / max(wsum, 1e-6), 1.0);
}

layout(set = 3, binding = 1) uniform Mt {
    vec4 color;
    vec4 params;                                        // x: roughness, y: metallic, z: the material's texture layer (-1: none), w: 1 for leaves (light goes through)
    vec4 emissive;
} mt;

const float PI = 3.14159265;

vec3 shade(vec3 n, vec3 V, vec3 L, vec3 alb, float rough, float metal) {        // BRDF * cos
    vec3 H = normalize(V + L);
    float ndl = max(dot(n, L), 0.0), ndv = max(dot(n, V), 1e-3), ndh = max(dot(n, H), 0.0), vdh = max(dot(V, H), 0.0);
    float a = rough * rough, a2 = a * a;
    float dd = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * dd * dd);
    float k = a * 0.5;
    float G = (ndl / (ndl * (1.0 - k) + k)) * (ndv / (ndv * (1.0 - k) + k));
    vec3 F0 = mix(vec3(0.04), alb, metal);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
    vec3 spec = D * G * F / max(4.0 * ndl * ndv, 1e-3);
    return (alb * (1.0 - metal) / PI * (1.0 - F) + spec) * ndl;
}

float sun_shadow() {
    vec2 uv = vec2(v_ls.x * 0.5 + 0.5, 0.5 - v_ls.y * 0.5);
    // the receiver's depth slope in the map's own coordinates (from the screen derivatives; before any early return, they need every pixel of the quad): each tap is compared with the depth
    // the surface itself has at that tap, so the bias can be tiny. A big constant bias is what let the sun through the seam where two walls meet (a bright strip along the corner).
    vec2 dux = dFdx(uv), duy = dFdy(uv);
    float dzx = dFdx(v_ls.z), dzy = dFdy(v_ls.z);
    float det = dux.x * duy.y - dux.y * duy.x;
    vec2 dz = abs(det) > 1e-12 ? vec2(dzx * duy.y - dux.y * dzy, dux.x * dzy - dzx * duy.x) / det : vec2(0.0);   // dz/du, dz/dv
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || v_ls.z > 1.0) return 1.0;
    vec2 px = 1.0 / vec2(textureSize(s_sm, 0));
    float lit = 0.0;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        vec2 o = vec2(x, y) * px;
        float off = clamp(dot(dz, o), -0.0015, 0.0015);                // (across a seam the derivatives are those of two surfaces: do not trust them far)
        lit += (v_ls.z + off - 0.0004 <= texture(s_sm, uv + o).r) ? 1.0 : 0.0;
    }
    return lit / 9.0;
}

// the tangent frame from the screen derivatives of the position and the uv (no tangents in the vertices). glTF's +y is toward the image's top, i.e. toward smaller v.
mat3 cotangent_frame(vec3 N, vec3 p, vec2 uv) {
    vec3 dp1 = dFdx(p), dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N), dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invmax = inversesqrt(max(max(dot(T, T), dot(B, B)), 1e-20));
    return mat3(T * invmax, -B * invmax, N);
}

#include "weather.glsl"
// the scattered rocks: their mesh has no texture, so the stone is made here: two colours in patches, a grain, cracks along beds; and the same as height, for the normal
float ro_h(vec3 p) { uvec3 q = uvec3(ivec3(floor(p)) + 32768); uint x = q.x * 0x9E3779B1u ^ q.y * 0x85ebca6bu ^ q.z * 0xC2B2AE35u; x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; x *= 0x297a2d39u; return float((x ^ (x >> 15)) >> 8) / 16777216.0; }
float ro_n(vec3 p) { vec3 i = floor(p), f = p - i; f = f * f * (3.0 - 2.0 * f); vec2 e = vec2(0.0, 1.0);
    return mix(mix(mix(ro_h(i), ro_h(i + e.yxx), f.x), mix(ro_h(i + e.xyx), ro_h(i + e.yyx), f.x), f.y), mix(mix(ro_h(i + e.xxy), ro_h(i + e.yxy), f.x), mix(ro_h(i + e.xyy), ro_h(i + e.yyy), f.x), f.y), f.z); }
float ro_relief(vec3 p, float px) {
    vec3 q = p + 0.9 * vec3(ro_n(p * 1.3), ro_n(p * 1.3 + 9.0), ro_n(p * 1.3 + 21.0)) + 0.25 * vec3(ro_n(p * 4.7), ro_n(p * 4.7 + 3.0), 0.0); float a = ro_n(q * vec3(0.8, 1.3, 0.8));
    float h = (smoothstep(0.0, 0.10, abs(a - 0.5)) - 1.0) * 0.045 + 0.05 * smoothstep(0.38, 0.62, a);
    if (px < 0.15) h += (ro_n(q * vec3(3.1, 6.0, 3.1)) - 0.5) * 0.06 * smoothstep(0.15, 0.05, px);
    if (px < 0.04) h += (ro_n(p * 14.0) - 0.5) * 0.025 * smoothstep(0.04, 0.015, px);
    return h;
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

vec3 sky_to(vec3 d) { return sky_radiance(d, -l.sun_dir.xyz, l.sun_rgb.rgb, l.ambient_rgb.w, l.sky_h, l.sky_z, l.sky_g, l.air0, l.air1); }      // the sky's light from the direction d

// the trees' shade on a model. With the sun near the horizon a texel of that map is a few centimetres of a wall and 10 m of the way to the tree: its edge came out as stripes. The sun is a disc, and from there blurs it all
float trees_sun(vec3 p) {
    float s = canopy_sun(s_can, p, l.can0, l.can1), k = length(l.can1.xy);
    if (k < 3.0) return s;
    for (int i = 1; i <= 3; i++) { float d = float(i) * 0.05 * min(k, 14.0); s += canopy_sun(s_can, p + vec3(0.0, d, 0.0), l.can0, l.can1) + canopy_sun(s_can, p - vec3(0.0, d, 0.0), l.can0, l.can1); }
    return s / 7.0;
}
void main() {
    o_alb = vec4(1.0);
    vec3 n = normalize(v_n);
    vec3 V = normalize(v_view);
    if (dot(n, V) < 0.0) n = -n;                        // two-sided
    vec3 ng = n;
    vec3 alb = mt.color.rgb * v_tint;
    float rough = clamp(mt.params.x, 0.05, 1.0), metal = mt.params.y;
    if (mt.params.w < -0.5) {                           // a rock
        float px = length(fwidth(v_wp)) * 0.7;
        if (px < 0.4) {
            float e = max(px * 0.7, 0.012), h0 = ro_relief(v_wp, px); vec3 g = (vec3(ro_relief(v_wp + vec3(e, 0.0, 0.0), px), ro_relief(v_wp + vec3(0.0, e, 0.0), px), ro_relief(v_wp + vec3(0.0, 0.0, e), px)) - h0) / e;
            n = normalize(n - (g - n * dot(g, n)) * 0.9 * smoothstep(0.4, 0.2, px));
            alb *= 1.0 + clamp(h0 * 3.0, -0.25, 0.2);
        }
        float pa = ro_n(v_wp * 0.7 + 5.0) * 0.6 + ro_n(v_wp * 2.3) * 0.4;
        alb *= mix(vec3(0.78, 0.76, 0.74), vec3(1.25, 1.18, 1.05), smoothstep(0.3, 0.7, pa));
        alb *= 1.0 - 0.35 * WET; rough = mix(rough, 0.45, WET * 0.7);
        if (LYING > 0.0) alb = mix(alb, vec3(0.84, 0.87, 0.91), smoothstep(0.95 - 0.45 * LYING, 1.05 - 0.45 * LYING, ng.y + (pa - 0.5) * 0.4) * step(0.02, LYING));
    }
    if (mt.params.z >= 0.0) {                           // a textured material
        vec4 a = texture(s_ma, vec3(v_uv, mt.params.z)), d = texture(s_mb, vec3(v_uv, mt.params.z));
        if (a.a < 0.5) discard;                         // (a cut-out: leaves, chains; the alpha of the base color image)
        alb *= a.rgb;
        rough = clamp(mt.params.x * d.b, 0.05, 1.0);
        metal = mt.params.y * d.a;
        vec3 tn = vec3(d.rg * 2.0 - 1.0, 0.0);
        tn.z = sqrt(max(1.0 - dot(tn.xy, tn.xy), 0.0));
        n = normalize(cotangent_frame(n, v_wp, v_uv) * tn);
    }

    float sh = sun_shadow() * v_cs * trees_sun(v_wp), leaf = max(mt.params.w, 0.0) * (1.0 - metal);
    vec3 col = shade(n, V, -l.sun_dir.xyz, alb, rough, metal) * l.sun_rgb.rgb * PI * sh;
    vec3 through = alb * vec3(1.05, 1.10, 0.45) * (0.75 * leaf);                // a leaf lets through nearly as much as it sends back, and yellower: the blue is what it eats
    col += through * max(dot(n, l.sun_dir.xyz), 0.0) * l.sun_rgb.rgb * sh;
    for (int i = 0; i < l.counts.x && i < 16; i++) {
        bool area = l.la[i].z > 0.5;
        vec3 d = (area ? area_point(i, v_wp) : l.lp[i].xyz) - v_wp;
        float dist = length(d);
        if (dist >= l.lp[i].w) continue;                  // outside the light's radius
        float w = clamp(1.0 - pow(dist / l.lp[i].w, 4.0), 0.0, 1.0);
        float att = w * w / (1.0 + 0.1 * dist * dist) * (area ? max(dot(-d / dist, l.ld[i].xyz), 0.0) : spot_cone(i, d / dist));
        if (area && rough < 0.6) {                        // a shiny surface sees the rectangle where its reflection meets it: the highlight takes the shape of the light
            vec3 R = reflect(-V, n), nr = l.ld[i].xyz;
            float dn = dot(R, nr);
            if (abs(dn) > 1e-3) {
                float t = dot(l.lp[i].xyz - v_wp, nr) / dn;
                if (t > 0.0) {
                    vec3 H = v_wp + R * t, c = l.lp[i].xyz;
                    vec3 up = abs(nr.y) > 0.99 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
                    vec3 rt = normalize(cross(up, nr)), u = cross(nr, rt), q = H - c;
                    vec3 Pr = c + rt * clamp(dot(q, rt), -l.la[i].x, l.la[i].x) + u * clamp(dot(q, u), -l.la[i].y, l.la[i].y);
                    d = mix(d, Pr - v_wp, smoothstep(0.6, 0.1, rough));
                    dist = length(d);
                }
            }
        }
        col += shade(n, V, d / dist, alb, rough, metal) * l.lc[i].rgb * att * PI * point_shadow(int(l.lc[i].w + 0.5), i, ng);
    }
    // the probes, once, for the surface's own normal (not the normal map's: which probes see it does not change with the relief), then looked up along the relief and along the reflection
    vec3 pc[6];
    float pf = probe_fade(v_wp + ng * 0.2, ng), pval = pf > 0.0 ? probe_gather(v_wp + ng * 0.2, ng, pc) : 0.0;
    vec3 amb_irr = pf * pval > 0.0 ? mix(sh_irr(n), cube_eval(pc, n), pf * pval) : sh_irr(n);
    if (l.counts.z == 13) { o_col = vec4(pow(clamp(amb_irr, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0); o_alb = vec4(1.0); return; }      // debug view: the ambient light alone (what the probes or the sky give)
    col += alb * (1.0 - metal) * amb_irr;
    if (leaf > 0.0) col += through * (pf * pval > 0.0 ? mix(sh_irr(-n), cube_eval(pc, -n), pf * pval) : sh_irr(-n));
    // the indirect specular: the probes' ambient cube looked up along the reflection (blurred toward the normal as the surface gets rougher: the cube is as soft as roughness 1),
    // weighted by the split-sum environment BRDF (Karis' analytic fit). It is what lights metals outside the sun and the point lights, and gives the sheen of the other materials
    {
        float ndv = max(dot(n, V), 1e-3);
        vec3 R = normalize(mix(reflect(-V, n), n, rough * rough));
        vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022), c1 = vec4(1.0, 0.0425, 1.04, -0.04);
        vec4 rr = rough * c0 + c1;
        float a004 = min(rr.x * rr.x, exp2(-9.28 * ndv)) * rr.x + rr.y;
        vec2 ab = vec2(-1.04, 1.04) * a004 + rr.zw;
        vec3 F0 = mix(vec3(0.04), alb, metal);
        float rf = pf > 0.0 ? probe_fade(v_wp + ng * 0.2, R) * pval : 0.0;
        vec3 env = rf > 0.0 ? mix(sky_env(R, rough), cube_eval(pc, R), rf) : sky_env(R, rough);
        if (l.counts.z != 12) col += (F0 * ab.x + ab.y) * env * (1.0 - 0.7 * leaf) * mix(1.0, clamp(dot(ng, R) * 4.0 + 1.0, 0.0, 1.0), 0.5);      // (debug no_envspec: left out)
    }
    col += mt.emissive.rgb;
    float em = clamp(dot(mt.emissive.rgb, vec3(1.0 / 3.0)) / (dot(col, vec3(1.0 / 3.0)) + 1e-4), 0.0, 1.0);      // the share of the light that is not the albedo's: the demodulation leaves it alone

    col *= l.sh[1].w;                                           // the eye adaptation (src/gpu.c r__adapt): 1 outdoors, more in the dark
    // the fog fades to the sky itself (the colour the frame is cleared to: src/gpu.c): the far terrain meets the sky with no seam
    vec3 SKY = sky_to(normalize(vec3(-v_view.x, 0.0, -v_view.z) + vec3(1e-6))) * l.sh[1].w;      // (the haze is the sky at the horizon in this direction: far terrain meets the sky with no seam)
    vec3 fog_t = pow(vec3(1.0 - v_fog), vec3(1.0 - 0.45 * l.sky_g.z, 1.0, 1.0 + 0.9 * l.sky_g.z));      // the transmittance per channel: blue goes first (the look's haze_tint), so near haze is blue and far haze pale
    o_col = vec4(hdr_enc(mix(SKY, col, fog_t)), 1.0);              // (light, exposed: the film curve comes last, in grade.frag)
    o_alb = vec4(max(mix(pow(clamp(alb, 0.0, 1.0), vec3(1.0 / 2.2)), vec3(1.0), 1.0 - (1.0 - v_fog) * (1.0 - em)), vec3(0.005)), 1.0);      // (red 0 means a plant's motion: motion.glsl)
}
