// canopy.glsl: the shade of the trees and bushes, on anything (the ground, the grass, other trees): the crowns' shadows are drawn into a map as the sun sees them (src/flora.c, canopy.vert|frag), slid down
// the sun's rays to sea level, so a point finds the crown above it by sliding down the same way. r: how much the leaves take, g: how high that crown is (what stands higher is not in its shade).
//   c0: the map's middle (xy), 1 / its size (z), 0 when there is none (w)      c1: how far a ray moves in x and z for each metre it falls (xy), the lowest height, 1 / the range
float canopy_sun(sampler2D s, vec3 p, vec4 c0, vec4 c1) {
    if (c0.w < 0.5) return 1.0;
    vec2 uv = (p.xz - p.y * c1.xy - c0.xy) * abs(c0.z) + 0.5, e = abs(uv - 0.5);
    float m = max(e.x, e.y);
    if (m > 0.499) return 1.0;
    vec2 t = textureLod(s, vec2(uv.x * 0.5, uv.y * (2.0 / 3.0)), 0.0).rg;
    return 1.0 - t.r * smoothstep(-0.6, 0.7, t.g / c1.w + c1.z - p.y) * (1.0 - smoothstep(0.42, 0.499, m));
}
// the same for a point inside a crown whose own mark on the map is at the height g: that crown's shade is worked out elsewhere (tree.glsl: crown_sun), so only what is not it counts
float canopy_others(sampler2D s, vec3 p, float g, vec4 c0, vec4 c1) {
    if (c0.w < 0.5) return 1.0;
    vec2 uv = (p.xz - p.y * c1.xy - c0.xy) * abs(c0.z) + 0.5, e = abs(uv - 0.5);
    float m = max(e.x, e.y);
    if (m > 0.499) return 1.0;
    vec2 t = textureLod(s, vec2(uv.x * 0.5, uv.y * (2.0 / 3.0)), 0.0).rg;
    float h = t.g / c1.w + c1.z;
    return 1.0 - t.r * smoothstep(-1.0, 2.0, h - p.y) * smoothstep(0.3, 0.8, abs(h - g)) * (1.0 - smoothstep(0.42, 0.499, m));
}
// how much of the sky the crowns leave open over a point: the second map, below the first in the same texture (half its size), is the crowns seen from straight above, with soft wide edges.
// (The sun's map will not do for this: in the evening the shadow of one tree lies over a whole meadow.) c0.w: the height the first map is centered for, + 200
float canopy_sky(sampler2D s, vec3 p, vec4 c0, vec4 c1) {
    if (c0.w < 0.5) return 1.0;
    vec2 uv = (p.xz - c0.xy - (c0.w - 200.0) * c1.xy) * abs(c0.z) + 0.5, e = abs(uv - 0.5);
    float m = max(e.x, e.y);
    if (m > 0.49) return 1.0;
    vec2 t = textureLod(s, vec2(uv.x * 0.25, (2.0 + uv.y) / 3.0), 0.0).rg;
    return 1.0 - t.r * smoothstep(-1.0, 2.0, t.g / c1.w + c1.z - p.y) * (1.0 - smoothstep(0.42, 0.49, m));
}
// (the same without the crown whose own mark is at the height g: how much of the sky a leaf sees through its own crown is baked into the plant)
float canopy_sky_others(sampler2D s, vec3 p, float g, vec4 c0, vec4 c1) {
    if (c0.w < 0.5) return 1.0;
    vec2 uv = (p.xz - c0.xy - (c0.w - 200.0) * c1.xy) * abs(c0.z) + 0.5, e = abs(uv - 0.5);
    float m = max(e.x, e.y);
    if (m > 0.49) return 1.0;
    vec2 t = textureLod(s, vec2(uv.x * 0.25, (2.0 + uv.y) / 3.0), 0.0).rg;
    float h = t.g / c1.w + c1.z;
    return 1.0 - t.r * smoothstep(-1.0, 2.0, h - p.y) * smoothstep(0.6, 1.4, abs(h - g)) * (1.0 - smoothstep(0.42, 0.49, m));
}
// near the camera the plants' own meshes are in the map too (its right half; src/flora.c, treeshadow.vert): every branch and gap, 8 cm a texel. x: how much is taken of the light at p, y: how much this map
// counts here (0: too far away, or the sun is too low for it). lift: how far above p a thing must hang to shade it
float can_h(vec2 t, vec4 c0) { return t.g / max(t.r, 1e-3) * 100.0 + c0.w - 240.0; }      // (metres; kept from 40 m under the ground at the camera, in half floats: 2 cm)
vec2 canopy_near(sampler2D s, vec3 p, vec4 c0, vec4 c1, float lift, float ramp, bool fine) {
    if (c0.w < 0.5 || c0.z > 0.0) return vec2(0.0);
    float CAN_NEAR = -0.125 / c0.z;                          // (an eighth of what the left half covers: 80 m)
    vec2 uv = (p.xz - p.y * c1.xy - c0.xy) / CAN_NEAR + 0.5, e = abs(uv - 0.5); float m = max(e.x, e.y);
    if (m > 0.485) return vec2(0.0);
    vec2 at = vec2(0.5 + 0.5 * uv.x, uv.y * (2.0 / 3.0)), px = vec2(0.5, 2.0 / 3.0) / CAN_NEAR; float w = 1.0 - smoothstep(0.29, 0.48, m);
    vec2 t = textureLod(s, at, 0.0).rg; float h = can_h(t, c0) - p.y, a = t.r * smoothstep(lift, lift + ramp, h);
    if (!fine) return vec2(a, w);
    // (the sun is half a degree wide: the shade of what hangs high is soft)
    float r = clamp(0.0047 * (t.r > 0.1 ? h : 7.0) * sqrt(1.0 + dot(c1.xy, c1.xy)), 0.05, 0.6); const vec2 O[4] = vec2[4](vec2(0.92, 0.38), vec2(-0.38, 0.92), vec2(-0.92, -0.38), vec2(0.38, -0.92));
    for (int i = 0; i < 4; i++) { t = textureLod(s, at + O[i] * r * px, 0.0).rg; h = can_h(t, c0) - p.y; a += t.r * smoothstep(lift, lift + ramp, h); }
    return vec2(a * 0.2, w);
}
// the sun that comes through the crowns to p, with every gap where the near map reaches
float canopy_sun_fine(sampler2D s, vec3 p, vec4 c0, vec4 c1, bool fine) {
    vec2 n = canopy_near(s, p, c0, c1, 0.10, 0.30, fine); return n.y >= 1.0 ? 1.0 - n.x : mix(canopy_sun(s, p, c0, c1), 1.0 - n.x, n.y);
}
