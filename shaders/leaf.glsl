// leaf.glsl: how much of the sky a surface that faces n sees between the leaves (src/leaf.c), 0..1; old: what the flat map says (canopy.glsl), where there is no leaf map
layout(set = 2, binding = LEAF_TEX) uniform sampler3D s_leaf;      // rgb: where the light comes from, a: its mean
float leaf_open(vec3 p, vec3 n, float old) {
    if (l.lm0.w < 0.5) return old;
    vec3 q = (p - l.lm0.xyz) * l.lm1.xyz, e = abs(q - 0.5); float w = (1.0 - smoothstep(0.36, 0.47, max(e.x, e.z))) * (1.0 - smoothstep(0.42, 0.49, e.y));
    if (w <= 0.0) return old;
    vec4 t = textureLod(s_leaf, vec3(clamp(q.x, 0.008, 0.992) * 0.5, q.yz), 0.0); vec3 d = (t.rgb - 0.50196) * 1.0204;      // (an open sky: a 1, d (0, 0.5, 0): 0.5 + 0.5 n.y of a half sphere)
    return mix(old, clamp((0.5 * t.a + dot(d, n)) / max(0.5 + 0.5 * n.y, 0.22), 0.0, 1.0), w);
}
// the light that sunlit leaves send into their surroundings: a wood glows green from within. A share of the sun's
vec3 leaf_glow(vec3 p) {
    if (l.lm0.w < 0.5) return vec3(0.0);
    vec3 q = (p - l.lm0.xyz) * l.lm1.xyz, e = abs(q - 0.5); float w = (1.0 - smoothstep(0.36, 0.47, max(e.x, e.z))) * (1.0 - smoothstep(0.42, 0.49, e.y));
    if (w <= 0.0) return vec3(0.0);
    return vec3(0.050, 0.088, 0.019) * (1.5 * w * textureLod(s_leaf, vec3(clamp(q.x, 0.008, 0.992) * 0.5 + 0.5, q.yz), 0.0).r);
}
