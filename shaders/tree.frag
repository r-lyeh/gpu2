#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
#include "air.glsl"
#include "canopy.glsl"
#include "tree.glsl"
#include "motion.glsl"
// (treez.frag has settled which pixels these are: nothing is thrown away here)
// a tree's or a bush's pixel: bark, a spray of leaves cut out of its card, or the whole plant from a picture (colour, normal, shade) far away. A crown is lit as what it is, a cloud of small leaves: the
// sun fades on its way in, what comes through a leaf is yellower than what it sends back, and the sky's light is less the deeper a leaf hangs.
layout(location = 0) in vec3 v_wp;
layout(location = 1) in vec3 v_n;
layout(location = 2) in vec3 v_uv;
layout(location = 3) in vec4 v_col;
layout(location = 4) in vec4 v_misc;
layout(location = 5) in float v_fog;
layout(location = 6) in vec3 v_view;
layout(location = 7) in vec3 v_cr;
layout(location = 8) flat in vec2 v_ir;
layout(location = 9) flat in vec4 v_fade;
layout(location = 11) flat in vec2 v_pic;
layout(location = 10) in vec2 v_mo;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;
layout(set = 2, binding = 0) uniform sampler2DArray s_tile;      // rgb: the tint (0.4 is 1), a: the cover
layout(set = 2, binding = 1) uniform sampler2DArray s_pic;       // the pictures: colour and cover
layout(set = 2, binding = 2) uniform sampler2DArray s_picn;      // normal (x right, y up, z to the eye) and shade

layout(set = 2, binding = 3) uniform sampler2D s_can;      // the shade of the trees
layout(set = 3, binding = 0) uniform L {                // = LtFrame in src/common.h
    vec4 sun_dir;
    vec4 sun_rgb;
    vec4 ambient_rgb;
    ivec4 counts;
    vec4 sky_h;
    vec4 sky_z;
    vec4 sky_g;
    vec4 air0, air1;                                    // the air (air.glsl)
    vec4 can0, can1;                                    // the canopy map (canopy.glsl)
    vec4 lp[16];
    vec4 lc[16];
    vec4 sh[9];
    vec4 ld[16];
    vec4 la[16];                                         // x, y: half size of an area light, z: 1 when the light is one
    vec4 lm0, lm1;                                      // the leaf map (leaf.glsl)
} l;
layout(set = 3, binding = 1) uniform T { vec4 tr; } t;  // x: how much light goes through the leaves

#define LAMPS_TEX 4
#define LAMPS_BLOCK 2
#include "lamps.glsl"
#define LEAF_TEX 5
#include "leaf.glsl"
#include "weather.glsl"


// the sky's light on a surface facing n (irradiance / pi, spherical harmonics made on the CPU: lt_sky_sh in src/lightlist.c)
vec3 sh_irr(vec3 n) {
    return max(l.sh[0].rgb + l.sh[1].rgb * n.y + l.sh[2].rgb * n.z + l.sh[3].rgb * n.x + l.sh[4].rgb * (n.x * n.y) + l.sh[5].rgb * (n.y * n.z)
             + l.sh[6].rgb * (3.0 * n.z * n.z - 1.0) + l.sh[7].rgb * (n.x * n.z) + l.sh[8].rgb * (n.x * n.x - n.y * n.y), vec3(0.0));
}
vec3 sky_to(vec3 d) { return sky_radiance(d, -l.sun_dir.xyz, l.sun_rgb.rgb, l.ambient_rgb.w, l.sky_h, l.sky_z, l.sky_g, l.air0, l.air1); }      // the sky's light from the direction d

float moss_h(vec2 c) { vec3 q = fract(vec3(c.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float moss_n(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f); return mix(mix(moss_h(i), moss_h(i + vec2(1, 0)), f.x), mix(moss_h(i + vec2(0, 1)), moss_h(i + vec2(1, 1)), f.x), f.y); }
const float NEAR_K = 0.92, LEAF_TILT = 1.1;
void main() {
    // (a bare crown is a haze of twigs thinner than a pixel: as many pixels of it as it covers, others each frame)
    float cut = v_fade.z > 9.5 && v_fade.z < 10.5 ? 0.06 + 0.88 * fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715))) + 0.61803399 * floor(v_fade.y)) : 0.42;
    vec3 alb = v_col.rgb, n = normalize(v_n), cr = v_cr, V = normalize(v_view);
    float ao = v_misc.x, leaf = v_col.a; const bool rough_ = v_col.a > 1.5 || fract(v_uv.z) > 0.1;      // (a picture, or the light mesh)
    if (leaf > 1.5) {
        // between two of the pictures: some pixels from the one, some from the other, more and more of the next as the eye goes round (others each frame: the TAA mixes them)
        float rnd_ = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy) + 5.588238 * floor(v_fade.y), vec2(0.06711056, 0.00583715))) + 0.37);
        vec3 at_ = vec3(v_uv.xy, rnd_ < smoothstep(0.12, 0.88, v_pic.y) ? v_pic.x : v_uv.z);
        vec4 a = texture(s_pic, at_), b = texture(s_picn, at_);
        alb *= a.rgb;
        vec3 q = b.xyz * 2.0 - 1.0;
        n = normalize(vec3(v_n.z, 0.0, -v_n.x) * q.x + vec3(0.0, q.y, 0.0) + v_n * q.z);
        ao = b.a;
        cr += n * vec3(0.85, 0.40, 0.85);               // (the picture is flat: the leaf stands about this much nearer)
        leaf = smoothstep(0.9, 1.15, alb.g / max(alb.r, 1e-3));      // (bark is redder than green)
    } else {
        vec4 a = texture(s_tile, v_uv);
        vec3 fn = cross(dFdx(v_wp), dFdy(v_wp)); float facing = abs(dot(fn, V)) / max(length(fn), 1e-9);
        alb *= a.rgb * 2.5;
        if (leaf < 0.5 && v_fade.z < 12.5) {            // the bark's relief: what is dark in its pattern lies deep. The slope from the pattern's change over the pixel (Mikkelsen's way: no tangents needed)
            float w = max(length(dFdx(v_uv.xy)), length(dFdy(v_uv.xy))), near2 = 1.0 - smoothstep(0.010, 0.045, w);
            if (near2 > 0.0) {
                const vec3 K = vec3(0.35, 0.45, 0.20) * 2.5; vec2 e = vec2(dFdx(v_uv.x), dFdx(v_uv.y)), f = vec2(dFdy(v_uv.x), dFdy(v_uv.y)); float m = max(1.0, 0.004 / max(w, 1e-5));      // (at least a texel apart)
                float h0 = min(dot(a.rgb, K), 1.3), hx = (min(dot(textureGrad(s_tile, vec3(v_uv.xy + e * m, v_uv.z), e, f).rgb, K), 1.3) - h0) / m, hy = (min(dot(textureGrad(s_tile, vec3(v_uv.xy + f * m, v_uv.z), e, f).rgb, K), 1.3) - h0) / m;
                vec3 px = dFdx(v_wp), py = dFdy(v_wp), r1 = cross(py, n), r2 = cross(n, px); float det = dot(px, r1);
                n = normalize(abs(det) * n - sign(det) * (hx * r1 + hy * r2) * 0.016 * near2);
                ao *= mix(1.0, smoothstep(0.0, 0.8, h0), 0.45 * near2);
            }
        }
        if (leaf > 0.5 && v_fade.z < 9.5) {              // each leaf hangs its own way: its two chances are in its colour (own_leaf in library/core/material.c2)
            float warm = clamp((a.r / max(a.g, 1e-3) - 0.90) / 0.35, 0.0, 1.0), shade = clamp((a.g * 2.5 - 0.55) / 0.85, 0.0, 1.0);
            n = normalize(n + LEAF_TILT * vec3(warm - 0.5, 0.35 * (shade - 0.5), fract(warm * 7.0 + shade * 3.0) - 0.5));
        }
        if (v_fade.z > 9.5) leaf *= v_fade.z > 10.5 ? 0.6 : 0.0;       // (twigs are wood; petals let light through)
    }
    if (SPRING > 0.0 && v_fade.z > 0.5 && v_fade.z < 9.5) alb = mix(alb, alb * vec3(1.55, 1.38, 0.95), leaf * SPRING * (0.55 + 0.45 * v_fade.w));      // young leaves: thin and yellow green
    if (AUTUMN > 0.0 && v_fade.z > 0.5 && v_fade.z < 9.5 && leaf > 0.0) {         // each kind its colour, each tree its day, the top and the outside first
        float k = smoothstep(0.0, 0.45, AUTUMN * 1.45 - v_fade.w * 0.6 - 0.25 * (1.0 - ao) - 0.15 * (0.5 - 0.5 * n.y)), b = dot(alb, vec3(0.30, 0.55, 0.15));
        vec3 to = v_fade.z < 1.5 ? vec3(2.9, 1.75, 0.18) : v_fade.z < 2.5 ? vec3(2.7, 1.00, 0.14) : v_fade.z < 3.5 ? vec3(1.75, 0.86, 0.30) : vec3(2.5, 0.52, 0.14);      // birch, beech, oak, bramble
        alb = mix(alb, b * to, k * leaf);
    }
    if (v_col.a < 0.5 && v_fade.z != 13.0 && v_fade.z != 12.0) {                    // moss and lichen on the bark: on the side away from the sun, and where it lies level
        vec2 q = vec2(v_wp.x + v_wp.z, v_wp.y * 0.6); float a = moss_n(q * 1.9) * 0.6 + moss_n(q * 6.3) * 0.4, m = smoothstep(0.62, 0.85, a + 0.22 * max(-n.z, 0.0) + 0.35 * max(n.y, 0.0) - 0.10);
        alb = mix(alb, vec3(0.055, 0.085, 0.022) * (0.7 + 0.6 * a), m * (v_fade.z > 13.5 ? 0.45 * smoothstep(0.45, 0.75, moss_n(v_wp.xz * 0.7 + v_wp.y)) : 0.8));
        float up_ = fract(v_fade.w * 7.31);                      // ivy: on one trunk in three, from the foot up, its leaves by cells; it stays green in winter
        if (up_ < 0.34 && v_fade.z < 10.5) {
            float axis = length(v_cr.xz) / max(v_ir.x, 1e-3); vec2 qi = vec2(atan(n.z, n.x) * (axis < 1.3 ? max(axis, 0.20) : 0.20), v_wp.y); float top = -1.0 + 1.0 * fract(v_fade.w * 23.7), thick = moss_n(qi * vec2(3.0, 1.1) + 40.0) + 0.55 * smoothstep(top + 0.25, top - 1.2, v_cr.y) - 0.9 * smoothstep(top - 0.35, top + 0.25, v_cr.y);
            vec2 c = qi * vec2(12.0, 13.0); c.x += 0.5 * mod(floor(c.y), 2.0); vec2 i = floor(c), o = i + 0.5 + 0.45 * (vec2(moss_h(i), moss_h(i + 9.0)) - 0.5); vec2 cb = mat2(0.82, 0.57, -0.57, 0.82) * c * 1.17 + 5.3, ib = floor(cb), e1 = (c - o) * vec2(1.0, 0.85), e2 = cb - ib - 0.5 - 0.4 * (vec2(moss_h(ib + 3.0), moss_h(ib + 14.0)) - 0.5); float d1 = length(e1) * (1.0 + 0.24 * cos(5.0 * atan(e1.x, -e1.y))), d2 = length(e2) * (1.0 + 0.24 * cos(5.0 * atan(e2.x, -e2.y))), d = min(d1, d2 + 0.06), h = d1 < d2 + 0.06 ? moss_h(i + 31.0) : 0.8 * moss_h(ib + 31.0), far = smoothstep(0.35, 1.2, fwidth(c.x) + fwidth(c.y));
            float m2 = smoothstep(0.62, 0.72, thick) * mix(1.0 - smoothstep(0.40, 0.50, d), 0.80, far);
            alb = mix(alb, mix(vec3(0.026, 0.060, 0.016), vec3(0.060, 0.115, 0.030), h) * mix(1.25 - 0.9 * d, 0.8, far), m2); if (m2 > 0.3 && far < 0.9) n = normalize(n + (1.0 - far) * 0.5 * vec3(h - 0.5, 0.35 * (1.0 - 2.0 * d), moss_h(i + 77.0) - 0.5));
        }
    } else if (v_col.a < 0.5 && v_col.r < 0.25 && v_col.g > v_col.r * 0.64) { float a = moss_n(v_wp.xz * 3.1 + v_wp.y) * 0.6 + moss_n(v_wp.xz * 11.0) * 0.4; alb = mix(alb, vec3(0.060, 0.095, 0.022) * (0.7 + 0.6 * a), 0.9 * smoothstep(0.35, 0.65, a) * smoothstep(0.2, 0.8, n.y)); }      // (a fallen trunk: all of its upper side)
    alb *= 1.0 - 0.22 * WET;
    if (FROST > 0.0) { float a = v_fade.z > 9.5 && v_fade.z < 10.5 && leaf < 0.01 ? 0.72 : 0.50 * smoothstep(0.25, 0.8, ao * (0.6 + 0.4 * n.y)) + 0.10; alb = mix(alb, vec3(0.70, 0.75, 0.82), FROST * a * (v_col.a < 0.5 ? 0.22 : 1.0)); }      // (rime: twigs are white with it)
    if (LYING > 0.0) {                                  // snow: on what looks up; and blown against the trunks, on the side that the wind came from
        float up = n.y + 0.30 * (0.5 * moss_n(vec2(v_wp.x * 3.0, v_wp.y * 2.6 + v_wp.z)) + 0.5 * moss_n(vec2(v_wp.z * 3.0 + 7.0, v_wp.y * 2.6 - v_wp.x)) - 0.5), s;
        if (v_col.a < 0.5 && v_fade.z < 12.5) s = max(smoothstep(0.62 - 0.40 * LYING, 0.86 - 0.40 * LYING, up), 0.92 * smoothstep(0.62, 0.86, dot(normalize(n.xz + 1e-4), vec2(-0.77, -0.64)) * 0.75 + 0.55 * (moss_n(vec2(v_wp.x + v_wp.z, v_wp.y) * vec2(5.0, 1.6)) - 0.18)) * smoothstep(0.35, 0.8, LYING));
        else if (v_fade.z > 9.5 && v_fade.z < 10.5) s = 0.55 * smoothstep(0.75 - 0.45 * LYING, 1.10 - 0.45 * LYING, up * 0.6 + 0.6 * ao);      // (on twigs a line of it)
        else s = smoothstep(0.98 - 0.52 * LYING, 1.24 - 0.52 * LYING, up * 0.75 + 0.5 * ao) * (v_fade.z > 12.5 ? smoothstep(0.02, 0.30, up) : 1.0);      // (none on a wall, all of it on its top)
        alb = mix(alb, vec3(0.80, 0.83, 0.88), s * min(LYING * 1.5, 1.0)); leaf *= 1.0 - 0.8 * s;
    }
    vec3 L = -l.sun_dir.xyz;
    float thru = crown_sun(cr, v_ir, L);
    if (v_fade.z > 9.5) thru = mix(1.0, thru, v_fade.z > 11.5 ? 0.0 : v_fade.z > 10.5 ? 0.7 : 0.25);
    ao = mix(ao, 1.0, 0.04);
    float self = mix(thru, 1.0, 0.0) * mix(0.45, 1.30, smoothstep(0.05, 0.6, ao)), sh = v_misc.y * v_misc.w * min(self, 1.2) * canopy_others(s_can, v_wp, v_wp.y + (0.25 - v_cr.y) / v_ir.y, l.can0, l.can1), ndl = dot(n, L);
    vec2 cn = v_fade.z > 11.5 ? canopy_near(s_can, v_wp, l.can0, l.can1, 0.10, 0.30, false) : canopy_near(s_can, v_wp + n * (v_col.a > 1.5 ? vec3(0.85, 0.40, 0.85) / v_ir.xyx : vec3(0.05)), l.can0, l.can1, (rough_ ? 0.6 : 0.05) * L.y, (rough_ ? 1.0 : 0.12) * L.y, false);      // (near the camera: what really hangs between this leaf and the sun)
    // (a picture and the light mesh have no leaf where the map's mesh has one: there only what hangs well nearer to the sun shades, on top of what the crown's own shape says)
    if (rough_) cn.x *= v_col.a > 1.5 ? 0.6 : 0.8;       // (its far side glows with what comes through it)
    sh = mix(sh, rough_ ? sh * (1.0 - cn.x) : v_misc.y * v_misc.w * (1.0 - cn.x) * NEAR_K, cn.y);
    if (v_col.a > 0.5 && v_col.a < 1.5 && leaf > 0.1 && v_fade.z < 9.5) {         // sun between leaves: some hang in it, the next ones in the shade of those (`ref` has it so; the mean stays)
        float px = max(length(dFdx(v_uv.xy)), length(dFdy(v_uv.xy))) * 11.0, dn = moss_n(v_uv.xy * 11.0 + v_uv.z * 7.0);
        sh *= mix(1.0, 0.25 + 1.5 * smoothstep(0.28, 0.72, dn), (0.8 - 0.25 * cn.y) * (1.0 - smoothstep(0.35, 1.2, px)));
    }
    float grain = 1.0;                                      // further out, in the light mesh and the pictures: the same in clumps of leaves as big as a pixel or two
    if (rough_ && leaf > 0.1 && v_fade.z < 9.5) {
        vec2 q = v_col.a > 1.5 ? v_uv.xy * (0.9 / v_ir.xy) * 3.2 + v_uv.z * 7.0 : (vec2(v_cr.x + 0.61 * v_cr.z, v_cr.y + 0.37 * v_cr.z) / v_ir.xy) * 2.6; float w = max(length(dFdx(q)), length(dFdy(q)));
        float a = mix(moss_n(q), 0.5, smoothstep(0.7, 1.6, w)), b = mix(moss_n(q * 0.43 + 9.0), 0.5, smoothstep(1.4, 3.6, w));
        grain = smoothstep(0.24, 0.76, a * 0.58 + b * 0.42);
        sh *= 0.12 + 1.78 * grain; grain = 0.62 + 0.62 * grain;
    }
    vec3 sun = l.sun_rgb.rgb * sh;
    // (under a high sun a leaf is lit at a slant more often than its crown's round normal says: `ref` has 30% less there than with the sun low)
    vec3 col = alb * sun * mix(max(ndl, 0.0), clamp((ndl + 0.30) / 1.30, 0.0, 1.0) * (1.0 - 0.30 * smoothstep(0.25, 0.7, L.y)), leaf);
    if (leaf > 0.0) {                                   // through the leaves: when the sun is behind them, most of all looking toward it
        float fwd = max(dot(-V, L), 0.0);
        vec3 tc = alb * (v_fade.z > 10.5 ? vec3(1.0) : vec3(1.18, 1.20, 0.50));
        col += tc * sun * (leaf * t.tr.x * (0.30 * clamp(0.35 - ndl, 0.0, 1.0) + 0.40 * pow(fwd, 6.0)));
    }
    float open_ = leaf_open(v_wp + n * (v_col.a > 0.5 ? 2.0 : 0.6), n, canopy_sky_others(s_can, v_wp, v_wp.y + (0.25 - v_cr.y) / v_ir.y, l.can0, l.can1));      // (what the other crowns leave of the sky: measured with `ref`, which traces the woods)
    float sky = 0.62 * grain * ao * v_misc.z * mix(mix(0.34, 0.22, leaf), 1.0, open_);
    float low = canopy_sky(s_can, v_wp, l.can0, l.can1);      // (and how light the ground under it is: what a leaf that looks down gets)
    sky *= mix(0.45 + 0.55 * low, 1.0, smoothstep(-0.9, 0.1, n.y));
    vec3 green = mix(through(vec3(0.85, 1.0, 0.25)), vec3(1.0), v_fade.z > 10.5 ? 0.85 : open_ * mix(0.0, 0.40, ao));      // (what comes through leaves has lost its blue)
    vec3 bounce = l.sun_rgb.rgb * max(L.y, 0.0) * mix(vec3(0.03, 0.04, 0.015), vec3(0.16, 0.17, 0.19), LYING) * (0.5 - 0.5 * n.y) * v_misc.y * low;      // (the sunlit meadow under it)
    col += alb * (sh_irr(n) * green * sky + bounce * sqrt(ao)) + lamps(v_wp, n, alb);
    // light that has been from leaf to leaf keeps only the colour they do not eat: the inside of a crown is deep green, not black
    if (leaf > 0.0 && v_fade.z < 10.5) col += alb * alb * leaf * (l.sun_rgb.rgb * max(L.y, 0.0) * 0.9 + l.ambient_rgb.rgb * 2.0) * (1.0 - ao) * v_misc.y * 0.10 * open_ * open_ * (0.30 + 0.70 * sqrt(thru)) * (0.60 + 0.40 * low);
    col += alb * leaf_glow(v_wp + n * (v_col.a > 0.5 ? 1.2 : 0.6)) * l.sun_rgb.rgb * (v_misc.y * v_misc.w * (0.35 + 0.65 * ao));
    // the green light that seeps down through a wood under a high sun, from leaf to leaf, on what stands in the true shade of the near map (measured with `ref`)
    col += alb * through(vec3(0.95, 0.95, 0.22)) * l.sun_rgb.rgb * (L.y * L.y * v_misc.y * v_misc.w * cn.y * (0.006 + 0.075 * (1.0 - open_)) * (0.25 + 1.15 * ao) * (0.45 + 0.95 * clamp(0.5 + 0.75 * n.y, 0.0, 1.0)));
    float F = 0.35 * (v_fade.z > 9.5 ? 2.8 : 1.0) * 0.04 * pow(1.0 - max(dot(n, V), 0.0), 3.0) + 0.006;
    col += sh_irr(reflect(-V, n)) * F * sky * leaf;     // the sheen of leaves
    float s2 = pow(max(dot(n, normalize(L + V)), 0.0), 18.0);
    col += sun * s2 * 0.05 * leaf;
    float drops = max(max(t.tr.y, FROST * 0.5), 0.7 * smoothstep(0.35, 0.8, WET)), dv = length(v_view);
    if (drops > 0.01 && v_col.a > 0.5 && v_col.a < 1.5 && dv < 9.0) {      // drops on the leaves, of dew or after rain: lenses, as on the grass (sock.vert), each in a cell of the card
        vec2 q = v_uv.xy * 34.0, c = floor(q), o = c + 0.2 + 0.6 * vec2(moss_h(c), moss_h(c + 51.0)); float r = 0.05 + 0.13 * moss_h(c + 17.0), w = max(fwidth(q.x), 1e-3), e = length(q - o), k = (1.0 - smoothstep(max(r, w * 0.8) * 0.7, max(r, w * 0.8), e)) * min(1.0, r * r * 3.0 / (w * w));
        if (moss_h(c + 5.0) < drops * 0.7) { float mu = dot(-V, L), spark = 1.0 + 16.0 * pow(moss_h(c + 91.0 + floor(l.sun_rgb.w * 0.7 + moss_h(c) * 7.0)), 9.0); col += k * smoothstep(9.0, 5.0, dv) * (sun * (0.25 + 2.4 * smoothstep(0.45, 0.95, mu)) * spark * 0.8 + sh_irr(vec3(0.0, 1.0, 0.0)) * sky * mix(0.5, 0.13, WET)); }
    }
    if (v_fade.z > 13.5 && v_col.a < 0.5 && v_col.r < 0.03 && v_col.b > 1.3 * v_col.r) {      // the panes of a cottage: when it gets dark somebody lights a lamp, in most of the rooms
        float dark = 1.0 - smoothstep(0.04, 0.30, dot(sh_irr(vec3(0.0, 1.0, 0.0)), vec3(0.333)) + dot(l.sun_rgb.rgb, vec3(0.333)) * max(L.y, 0.0)); vec2 room = floor(v_wp.xz * 0.45 + 0.5);
        float h = moss_h(room + 3.0); col += vec3(1.0, 0.46, 0.13) * dark * step(0.16, h) * (0.20 + 0.24 * h) * (0.75 + 0.25 * moss_n(v_wp.xz * 5.0 + v_wp.y * 4.0));
    }
    vec3 SKY = sky_to(normalize(vec3(-v_view.x, 0.0, -v_view.z) + vec3(1e-6)));
    vec3 fog_t = pow(vec3(1.0 - v_fog), vec3(1.0 - 0.45 * l.sky_g.z, 1.0, 1.0 + 0.9 * l.sky_g.z));
    o_col = vec4(hdr_enc(mix(SKY, col, fog_t) * l.sh[1].w), 1.0);
    // no albedo for the TAA to divide by: a leaf has next to no blue, so the light of the leaf that was in this pixel a frame ago, times this one's albedo, came out as blue and yellow dots
    o_alb = mo_put(v_mo);
    if (l.counts.z == 1) o_col = vec4(pow(clamp(alb, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0);
}
