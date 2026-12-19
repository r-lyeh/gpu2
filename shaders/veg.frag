#version 450
#extension GL_GOOGLE_include_directive : require
#include "film.glsl"
#include "air.glsl"
#include "canopy.glsl"
// vegetation's pixel: flat facets (the normal comes from the screen derivatives; for the grass it leans toward up, like the ground under it), the sun with a soft wrap, light through
// the blades and leaves (below), the sun's shadow from the virtual texture (sampled by the vertex stage), the hemisphere ambient, ACES, the fog to the sky.
layout(location = 0) in vec3 v_wp;
layout(location = 1) in vec3 v_col;
layout(location = 2) in vec4 v_misc;
layout(location = 3) in float v_fog;
layout(location = 4) in vec3 v_view;
layout(location = 5) in float v_cs;
layout(location = 6) in vec4 v_sh;                      // a grass patch (z > 0): x across, y up, z its seed, w the number of blades across
layout(location = 7) in vec2 v_mo;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;

layout(set = 2, binding = 0) uniform sampler2D s_can;      // the shade of the trees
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
layout(set = 3, binding = 1) uniform T { vec4 tr; } t;  // x: how much light goes through the blades and leaves (r_veg.translucency: 0 none, 1 the default), y: dew

#define LAMPS_TEX 1
#define LAMPS_BLOCK 2
#include "lamps.glsl"
#define LEAF_TEX 2
#include "leaf.glsl"
#include "weather.glsl"
#include "wind.glsl"
#include "motion.glsl"


// the sky's light on a surface facing n (irradiance / pi, spherical harmonics made on the CPU: lt_sky_sh in src/lightlist.c)
vec3 sh_irr(vec3 n) {
    return max(l.sh[0].rgb + l.sh[1].rgb * n.y + l.sh[2].rgb * n.z + l.sh[3].rgb * n.x + l.sh[4].rgb * (n.x * n.y) + l.sh[5].rgb * (n.y * n.z)
             + l.sh[6].rgb * (3.0 * n.z * n.z - 1.0) + l.sh[7].rgb * (n.x * n.z) + l.sh[8].rgb * (n.x * n.x - n.y * n.y), vec3(0.0));
}
vec3 sky_to(vec3 d) { return sky_radiance(d, -l.sun_dir.xyz, l.sun_rgb.rgb, l.ambient_rgb.w, l.sky_h, l.sky_z, l.sky_g, l.air0, l.air1); }      // the sky's light from the direction d

void main() {
    float card_var = 1.0;
    if (v_sh.z > 0.0) {                                         // a grass patch: a screen of blades (a tapering triangle each, its own height), the rest is cut away
        float uu = v_sh.x * v_sh.w, id = floor(uu);
        float hs = fract(sin(id * 12.9898 + v_sh.z * 78.233) * 43758.5453), h2 = fract(hs * 7.13 + 0.37);
        float bh = 0.5 + 0.5 * hs, lean = (fract(hs * 3.7) - 0.5) * 0.9;                           // each blade has its own height and lean (its centre moves along the height), so the card has no straight verticals
        float c = (fract(uu) - 0.5) + (h2 - 0.5) * 0.3 - lean * v_sh.y;
        if (v_sh.y > bh || abs(c) > 0.42 * (1.0 - v_sh.y / bh)) discard;
        card_var = 0.75 + 0.5 * fract(hs * 11.3);                                               // a shade of its own per blade
    }
    vec3 n = v_sh.z > 0.0 ? vec3(0.0, 1.0, 0.0) : normalize(cross(dFdx(v_wp), dFdy(v_wp)) + vec3(1e-9));      // (a card's blades all face up: no derivatives)
    if (dot(n, v_view) < 0.0) n = -n;
    vec3 face = n;                                              // (the blade's own side, before the lean)
    const float code = 0.0;                                     // (grass; the plants that were 1 and 2 here are tree.frag's now)
    if (code < 0.5) n = normalize(mix(n, vec3(0.0, 1.0, 0.0), 0.6));
    vec3 alb = v_col * card_var;
    float warm = clamp((0.745 - l.sun_rgb.b / max(l.sun_rgb.r, 1e-3)) / 0.575, 0.0, 1.0);        // (0 under the high sun, 1 at the horizon: the plants' colours are strengthened for white light, and that much of them under an orange one is neon)
    alb = mix(vec3(dot(alb, vec3(0.3, 0.5, 0.2))), alb, 1.0 - 0.45 * warm);
    if (SPRING > 0.0) alb *= mix(vec3(1.0), vec3(1.18, 1.20, 0.95), SPRING);
    if (AUTUMN > 0.0) alb = mix(alb, dot(alb, vec3(0.3, 0.5, 0.2)) * vec3(1.6, 1.08, 0.42), AUTUMN * 0.6);
    if (BARE > 0.0) alb = mix(alb, (0.5 + dot(alb, vec3(3.0, 5.0, 2.0))) * vec3(0.200, 0.150, 0.080), BARE * 0.70);      // (winter: straw)
    alb *= 1.0 - 0.22 * WET;
    if (FROST > 0.0) alb = mix(alb, vec3(0.66, 0.71, 0.78), FROST * (0.12 + 0.62 * smoothstep(0.45, 1.0, v_misc.x)) * (0.4 + 0.6 * canopy_sky(s_can, v_wp, l.can0, l.can1)));      // (frost grows where the grass sees the open sky)
    if (LYING > 0.0) alb = mix(alb, vec3(0.80, 0.83, 0.88), LYING * 0.45 * smoothstep(0.55, 1.0, v_misc.x));
    vec3 L = -l.sun_dir.xyz;
    float ndl = dot(n, L), shade = canopy_sun_fine(s_can, v_wp + shade_sway(v_wp.xz, l.sun_rgb.w, WIND.xy, WIND.z), l.can0, l.can1, false), sh = v_misc.y * v_cs * shade;
    float wrap = clamp((ndl + 0.3) / 1.3, 0.0, 1.0);
    if (code < 0.5) {                                           // a blade stands: what it takes of the sun goes with its own face, and three quarters of that come out on the far side (src/ref.c: the same). A card's blades face every way: the mean of them
        float f = dot(face, L);
        wrap = v_sh.z > 0.0 ? 0.56 * sqrt(max(1.0 - L.y * L.y, 0.05)) : f > 0.0 ? f : -0.75 * f;
    }
    if (code < 0.5) sh *= exp(-(1.15 - v_misc.x) * 0.28 * (max(1.0 / (max(v_misc.z, 0.0) + 0.1) - 1.15, 0.0) + 22.0 * max(-v_misc.z, 0.0)));       // (a low sun reaches a blade through its neighbours: the lower and the lower down, the more of them)
    sh *= mix(mix(0.20, 0.50, smoothstep(0.40, 0.85, v_misc.z)), 1.0, smoothstep(0.18, 0.80, v_misc.x));      // (even under a high sun the foot of a blade is in the shade of the others: dark between them, bright at the tips)
    vec3 sun = l.sun_rgb.rgb * wrap * sh;
    float open_ = leaf_open(v_wp + vec3(0.0, 0.8, 0.0), n, canopy_sky(s_can, v_wp, l.can0, l.can1)); vec3 hemi = sh_irr(n) * mix(through(vec3(0.26, 0.275, 0.18)), vec3(1.0), open_);
    hemi += through(vec3(0.85, 1.0, 0.35)) * l.sun_rgb.rgb * (0.045 * L.y * L.y * v_misc.y * v_cs * (1.0 - shade) * (1.0 - open_));      // (the green light that seeps through the leaves of a wood)
    hemi += leaf_glow(v_wp + vec3(0.0, 0.8, 0.0)) * l.sun_rgb.rgb * (v_misc.y * v_cs);
    float ao = v_misc.x;
    if (code < 0.5) hemi *= mix(vec3(1.0, 1.08, 0.50), vec3(1.0, 0.98, 0.86), max(LYING, 0.6 * BARE));                                // (it sees half of the sky, and its neighbours in the rest; but what falls on a blade's far side comes through, and what one sends back the next one gets: measured with `ref` at dawn)
    vec3 col = alb * (sun * (code < 0.5 ? 1.85 * mix(0.7, 1.0, ao) : mix(0.4, 1.0, ao)) + hemi * ao * v_misc.w) + lamps(v_wp, n, alb);      // (v_misc.w: the sky the ground sees there)
    // light through the blades and leaves (thin-surface translucency, the cheap kind of subsurface scattering): lit from behind they glow in their own colour, deeper and
    // yellower than the lit side. Two parts: a soft one whenever the sun is on the far side of the surface, and a tight one looking toward the sun through it (the forward
    // scatter: low sun, against the light). Blades are thin, leaves in a crown thicker, trunks opaque; the sun's shadow at the plant gates it like the direct light.
    float thin = code < 0.5 ? 1.0 : code > 1.5 ? 0.35 : 0.0;
    if (thin > 0.0 && t.tr.x > 0.0) {
        vec3 Vn = normalize(v_view);
        float fwd = max(dot(-Vn, L), 0.0);
        float tr = thin * t.tr.x * ((code < 0.5 ? 0.0 : 0.15) * max(-dot(n, L), 0.0) + 0.16 * pow(fwd, 5.0)) * smoothstep(-0.05, 0.1, L.y);   // (on until the sun is down)
        vec3 tcol = alb * alb / max(max(alb.r, max(alb.g, alb.b)), 0.02) * vec3(1.02, 1.08, 0.55) * 1.35;      // the colour that comes through: deeper (its albedo twice), toward yellow
        col += tcol * l.sun_rgb.rgb * tr * sh;
    }
    if (t.tr.y > 0.01) {                                        // dew: the drops too far off to be drawn one by one (sock.vert): a grey bloom on the tips, silver toward the sun
        float mu = max(dot(-normalize(v_view), L), 0.0), top = smoothstep(0.35, 1.0, v_misc.x) * t.tr.y * smoothstep(2.0, 9.0, length(v_view));
        col = mix(col, (hemi * v_misc.w * 0.55 + l.sun_rgb.rgb * sh * (0.05 + 0.55 * smoothstep(0.4, 1.0, mu)) * smoothstep(-0.05, 0.08, L.y)), 0.30 * top);
    }
    col *= l.sh[1].w;                                           // the eye adaptation (src/gpu.c r__adapt): 1 outdoors, more in the dark
    vec3 SKY = sky_to(normalize(vec3(-v_view.x, 0.0, -v_view.z) + vec3(1e-6))) * l.sh[1].w;      // (the haze is the sky at the horizon in this direction: far terrain meets the sky with no seam)
    vec3 fog_t = pow(vec3(1.0 - v_fog), vec3(1.0 - 0.45 * l.sky_g.z, 1.0, 1.0 + 0.9 * l.sky_g.z));      // the transmittance per channel: blue goes first (the look's haze_tint), so near haze is blue and far haze pale
    o_col = vec4(hdr_enc(mix(SKY, col, fog_t)), 1.0);              // (light, exposed: the film curve comes last, in grade.frag)
    o_alb = mo_put(v_mo);                                             // (as the ground and the leaves: a pixel that is ground in one frame and blade in the next must keep its light in one unit, or it comes out black)
}
