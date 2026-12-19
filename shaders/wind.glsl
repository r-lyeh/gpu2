// wind.glsl: the wind's gusts, the same ones for the trees (tree.vert) and the grass (grass.comp), so that one is seen to cross the meadow and go into the wood. And how a tree's limbs move in it.
float wg_h(ivec2 c) { uint x = uint(c.x) * 0x9E3779B1u ^ uint(c.y) * 0x85ebca6bu; x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; return float(x & 0xffffffu) / 16777216.0; }
float wg_n(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f); ivec2 c = ivec2(i); return mix(mix(wg_h(c), wg_h(c + ivec2(1, 0)), f.x), mix(wg_h(c + ivec2(0, 1)), wg_h(c + 1), f.x), f.y); }
// 0 a lull .. 1 a gust: patches wider across the wind than along it, that travel downwind at 9 m/s, and smaller ones in them that are a little faster. dir: where it blows (unit)
float wind_gust(vec2 p, float t, vec2 dir) {
    vec2 q = vec2(dot(p, dir) - 9.0 * t, dot(p, vec2(-dir.y, dir.x)));
    float a = wg_n(q * vec2(0.030, 0.014)), b = wg_n((q - vec2(3.0 * t, 0.0)) * vec2(0.085, 0.045) + 17.0);
    return smoothstep(0.24, 0.80, a * 0.68 + b * 0.32);
}
// how far a branch is moved: p: from the tree's foot (m). A smooth function of the place, so leaves stay on their twigs and twigs on their limbs; nothing at the trunk, more the further out. Two swings: the limb's, slow,
// and its outer twigs', quick; each part of the crown at its own moment
vec3 branch_sway(vec3 p, float phase, float t, vec2 dir, float strength, float gust, float soft) {
    float r = length(p.xz), k = strength * soft * (0.18 + 0.95 * gust), up = smoothstep(0.2, 2.5, p.y);
    float a = phase + dot(p, vec3(0.62, 0.40, 0.55)), b = phase * 1.7 + dot(p, vec3(-1.7, 1.3, 1.9));
    float s1 = sin(t * 2.1 + a) + 0.5 * sin(t * 3.4 + a * 1.6 + 1.0), s2 = sin(t * 5.2 + b) * 0.6 + sin(t * 7.3 + b * 1.3) * 0.4;
    float big = 0.020 * r * min(r * 0.35, 1.0), small = 0.012 * min(r, 3.0);
    return up * k * (vec3(dir.x, 0.0, dir.y) * (big * (0.9 + s1) + small * s2) + vec3(-dir.y, 0.0, dir.x) * (big * 0.45 * sin(t * 1.7 + a * 1.3) + small * 0.5 * s2) + vec3(0.0, big * 0.8 * sin(t * 2.4 + a * 0.8) + small * 0.7 * sin(t * 4.6 + b), 0.0));
}
// a small push and its change since the last frame, and a size (0..2), in one float (grass.comp to veg.vert, sock.vert). Bits 23 to 30 never all set: always a number
float wg_pack(float share, vec2 d) { vec2 a = clamp(d * 2.0, -1.0, 1.0); uvec2 q = uvec2(sign(a) * sqrt(abs(a)) * 1023.0 + 1024.5); return uintBitsToFloat(uint(clamp(share * 0.5, 0.0, 1.0) * 254.0 + 0.5) << 23 | q.x << 11 | q.y); }
float wg_share(float f) { return float(floatBitsToUint(f) >> 23) / 127.0; }
vec2 wg_diff(float f) { uint b = floatBitsToUint(f); vec2 a = (vec2(float(b >> 11 & 2047u), float(b & 2047u)) - 1024.0) / 1023.0; return sign(a) * a * a * 0.5; }
// how far the shade of the crowns swings on the ground (m)
vec3 shade_sway(vec2 p, float t, vec2 dir, float strength) {
    if (strength < 0.02) return vec3(0.0);
    float g = wind_gust(p, t, dir), a = dot(p, vec2(0.31, 0.27)), k = strength * (0.03 + 0.11 * g); vec2 s = dir * (0.8 * sin(t * 2.1 + a * 2.0) + 0.4 * sin(t * 3.4 + a * 3.3)) + vec2(-dir.y, dir.x) * (0.5 * sin(t * 1.7 + a * 2.7) + 0.2 * sin(t * 5.2 + a * 5.0));
    return vec3(s.x, 0.0, s.y) * k;
}
