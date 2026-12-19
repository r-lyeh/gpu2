// night.glsl: what stands behind the air: the stars, the Milky Way and its neighbour galaxy, the moon with its phases, shooting stars. A formula of the direction alone: no texture.
// ns: the block's numbers (src/gpu.c r__night): rows of the turn from the world to the stars (w: the stars' and the Milky Way's strength, how often stars shoot), the moon (xyz, its radius), the sun (xyz, the time in s), the sunlight over the air (w: a pixel's half width)
uint nh(uvec3 v) { uint h = v.x * 0x9E3779B1u ^ v.y * 0x85ebca6bu ^ v.z * 0xc2b2ae35u; h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12; h *= 0x297a2d39u; return h ^ (h >> 15); }
float nf(inout uint h) { h = h * 1664525u + 1013904223u; return float(h >> 8) / 16777216.0; }
float nnoise(vec3 p) {
    vec3 i = floor(p), f = p - i; f = f * f * (3.0 - 2.0 * f); uvec3 c = uvec3(ivec3(i) + 512); float v[2];
    for (int z = 0; z < 2; z++) {
        vec4 q; for (int k = 0; k < 4; k++) q[k] = float(nh(c + uvec3(k & 1, k >> 1, z)) >> 8) / 16777216.0;
        v[z] = mix(mix(q.x, q.y, f.x), mix(q.z, q.w, f.x), f.y);
    }
    return mix(v[0], v[1], f.z);
}
// one layer of stars: a grid on each face of a cube, at most one star in a cell, kept off the cell's edge. n: cells a side, pr: a pixel's half width (rad): a star is a point, so it gets a pixel's width and keeps its light
vec3 star_layer(vec3 s, float n, float share, float gain, float pr, float tw, uint salt) {
    vec3 a = abs(s); int f = a.x > a.y && a.x > a.z ? 0 : a.y > a.z ? 1 : 2;
    float m = f == 0 ? s.x : f == 1 ? s.y : s.z; vec2 q = (f == 0 ? s.yz : f == 1 ? s.zx : s.xy) / abs(m);
    vec2 g = (q * 0.5 + 0.5) * n, c = floor(g);
    uint h = nh(uvec3(uvec2(c), uint(f * 2 + (m > 0.0 ? 1 : 0)) + salt));
    if (nf(h) > share) return vec3(0.0);
    vec2 o = c + 0.2 + 0.6 * vec2(nf(h), nf(h));
    vec2 u = o / n * 2.0 - 1.0; float sm = sign(m);
    vec3 t = normalize(f == 0 ? vec3(sm, u) : f == 1 ? vec3(u.y, sm, u.x) : vec3(u, sm));
    float e = nf(h), mag = min(0.012 / (0.004 + e * e), 2.5), d = length(s - t) / pr;                      // few bright ones, many faint
    if (d > 2.6) return vec3(0.0);
    float k = nf(h), blink = 1.0 + tw * 0.7 * sin(ns.sun.w * (5.0 + 6.0 * k) + k * 50.0) * sin(ns.sun.w * 3.1 + k * 90.0);
    vec3 tint = k < 0.35 ? mix(vec3(1.0, 0.72, 0.45), vec3(1.0, 0.93, 0.80), k / 0.35) : mix(vec3(1.0), vec3(0.70, 0.82, 1.0), (k - 0.35) / 0.65);
    return tint * (gain * mag * blink * exp(-d * d));
}
vec3 night_sky(vec3 d, vec3 sun_space, float pr) {
    vec3 col = vec3(0.0);                     // (added to the air's own light, which is in front of everything here)
    if (d.y < -0.02) return col;
    float dark = smoothstep(-0.05, -0.20, ns.sun.y), haze = exp(-0.16 * air_mass(d.y)), md = dot(d, ns.moon.xyz), r = ns.moon.w;
    vec3 ext = exp(-(AIR_R + 0.05) * air_mass(d.y));
    if (dark > 0.0) {
        vec3 s = vec3(dot(ns.r0.xyz, d), dot(ns.r1.xyz, d), dot(ns.r2.xyz, d));
        float wash = 1.0 - 0.6 * smoothstep(0.80, 1.0, md) * step(0.0, ns.moon.y);                          // (round a bright moon the faint ones drown)
        const vec3 GP = vec3(-0.868, -0.198, 0.456), GC = vec3(-0.055, -0.873, -0.484);                     // the galaxy's pole and its middle
        float b = dot(s, GP), lon = dot(s, GC);
        float cloud = nnoise(s * 5.0) * 0.5 + nnoise(s * 11.0 + 7.0) * 0.3 + nnoise(s * 27.0) * 0.2, wide = 0.13 + 0.07 * max(lon, 0.0);
        float band = exp(-b * b / (wide * wide)) * (0.35 + 0.65 * smoothstep(-0.6, 1.0, lon)), lane = smoothstep(0.10, 0.0, abs(b + 0.02 + (nnoise(s * 4.0 + 20.0) - 0.5) * 0.12)) * smoothstep(0.35, 0.62, nnoise(s * 9.0 + 3.0) * 0.6 + cloud * 0.4) * smoothstep(-0.5, 0.4, lon);
        vec3 mw = mix(vec3(0.75, 0.85, 1.1), vec3(1.15, 0.95, 0.75), smoothstep(0.2, 1.0, lon) * 0.7) * (band * (0.25 + 1.5 * cloud * cloud) * (1.0 - 0.75 * lane));
        vec3 A = vec3(0.735, 0.133, 0.665); vec3 o = s - A; float al = dot(o, vec3(0.4, 0.6, -0.55)) * 1.1, ac = length(o - vec3(0.4, 0.6, -0.55) * al * 0.9);          // the great galaxy in Andromeda: a small slanted smudge
        mw += vec3(1.0, 0.95, 0.85) * 0.9 * exp(-al * al * 1100.0 - ac * ac * 9000.0) * step(0.5, dot(s, A));
        vec3 st = star_layer(s, 22.0, 0.55, 0.050, pr, 1.0 - d.y, 11u) + star_layer(s, 60.0, 0.45 + 0.50 * band, 0.013, pr, 0.6 * (1.0 - d.y), 41u);
        col += (st * ns.r0.w + mw * (0.0150 * ns.r1.w)) * (dark * wash * haze) * ext;
        // a shooting star: every so often half a second of a line
        float T = ns.sun.w * 0.45, slot = floor(T), k = fract(T) * 4.5; uint h = nh(uvec3(uint(slot), 77u, 5u));
        if (k < 1.0 && nf(h) < ns.r2.w) {
            float az = nf(h) * 6.2831853, el = 0.35 + 0.8 * nf(h), tn = nf(h) * 6.2831853; vec3 p0 = vec3(cos(el) * cos(az), sin(el), cos(el) * sin(az)), e1 = normalize(cross(p0, vec3(0.0, 1.0, 0.0))), e2 = cross(e1, p0), dir = e1 * cos(tn) + e2 * sin(tn);
            float x = dot(d - p0, dir) , y = length(d - p0 - dir * x), head = k * (0.20 + 0.25 * nf(h)), tail = clamp((x - head + 0.13) / 0.13, 0.0, 1.0);
            if (dot(d, p0) > 0.5 && x < head && x > 0.0) col += vec3(0.85, 1.0, 0.95) * (0.22 * tail * tail * exp(-y * y / (pr * pr * 0.7)) * sin(3.14159 * min(k * 1.05, 1.0)) * dark);
        }
    }
    if (r > 0.0 && md > 0.9) {                                  // the moon: grey dust that sends the light back the way it came, so its disc is flat to the edge; lit by the sun where that really is
        vec3 e1 = normalize(cross(ns.moon.xyz, vec3(0.0, 1.0, 0.01))), e2 = cross(e1, ns.moon.xyz); vec2 q = vec2(dot(d, e1), dot(d, e2)) / r; float rr = dot(q, q), aa = pr / r;
        float disc = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, sqrt(rr));
        if (disc > 0.0) {
            vec3 n = e1 * q.x + e2 * q.y - ns.moon.xyz * sqrt(max(1.0 - rr, 0.0));
            float lit = smoothstep(-0.02, 0.22, dot(n, ns.sun.xyz)), sea = smoothstep(0.45, 0.62, nnoise(vec3(q * 1.7 + 3.0, 4.0)) * 0.7 + nnoise(vec3(q * 4.5, 9.0)) * 0.3), spots = nnoise(vec3(q * 9.0, 2.0));
            col = mix(col, (sun_space * (0.085 * lit * (1.0 - 0.45 * sea) * (0.88 + 0.24 * spots)) + vec3(0.0012, 0.0016, 0.0022) * dark) * ext * vec3(1.05, 1.0, 0.92), disc * smoothstep(-0.01, 0.02, d.y));
        }
    }
    return col;
}
