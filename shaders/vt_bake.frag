#version 450
// the virtual texture's page filler: paints one level of the terrain's material clipmap (6 levels of 512 x 512, each twice the
// area per texel of the last, the camera in the middle) from the height texture and the material rules. It runs when the camera has
// moved a level's worth, not per frame, so the terrain's pixel shader only has to read the result. Real art (painted maps, splat
// layers, decals) goes here instead of the rules: the lookup side does not change.  rgb: albedo (linear), a: the sun's shadow
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_sky;                     // (a second texture, R8, the same levels: r__vt_bake) how much of the sky the ground sees here

layout(set = 2, binding = 0) uniform sampler2D s_hm;
layout(set = 2, binding = 1) uniform sampler2D s_sm;       // the props' sun shadow map: the model's shadow on the ground is looked up in it
layout(set = 2, binding = 2) uniform sampler2D s_paint;    // the painted map: rgb albedo (linear), a how much of it replaces the rules; covers the whole world (1 texel and a = 0 when there is none)
layout(set = 2, binding = 3) uniform sampler2D s_pwin;     // streamed paint: a 4 km window of 2 m texels that wraps (the tiles around the camera, see r_set_paint_tiles)
layout(set = 2, binding = 4) uniform sampler2D s_riv;      // how far it is to a river's edge (src/river.c): (r * 8 - 2) m; g: how much of a gravel bank it is
layout(set = 2, binding = 5) uniform sampler2D s_land;     // the land (src/ways.c): rg its normal, b how damp, a what water laid down (over half) or took away, in 1/10.6 m
layout(set = 2, binding = 6) uniform sampler2D s_way;      // how far it is to the middle of a trail (r) and of the road (g): signed, 1 is 8 m
layout(set = 3, binding = 0) uniform B {
    vec4 a;                 // xy: the level's center (world x, z), z: texel size (m), w: extent (m)
    vec4 hp;                // hmin, hrange, world size
    vec4 sun;               // xyz: the direction the light travels, w: 1 + the number of fields when there is a map of the land and its ways
    vec4 gs;                // x: decals, y: the painted map's world size (0: none), z: 1 with rivers, w: 1 once the props' sun shadow map exists
    mat4 lvp;               // world -> that map's clip
    vec4 dc[48];            // per decal 3: [0] center xz, half width, half length; [1] cos, sin, soft edge (m), opacity; [2] rgb
    vec4 pw;                // the paint window: xy: its corner (world x, z), z: its size (m), w: 1 + the corner tile's slot x + 8 y, when there is one (else the map above is the whole paint)
    vec4 fd[48];            // what people grow (src/ways.h, wy_field), per field 2: [0] its middle xz, half its length and width; [1] cos, sin, what is on it, a number of its own
    vec4 pd[12];            // ponds whose banks are not gravel: xy: the middle, z: how far to look, w: 2 mud, 3 in the woods (src/terrain.h)
    vec4 vo[2];             // the volcano: x, z, radius, height, the lava's level, the crater's radius; [1].z: how much of a moor the land is
} b;

float height(vec2 xz) { return b.hp.x + b.hp.y * textureLod(s_hm, (xz + 0.5 * b.hp.z) / b.hp.z, 0.0).r; }

float h21(vec2 p) {                                              // an integer hash (a sine of a big number is not precise on every GPU: it shows as blocks)
    uvec2 q = uvec2(ivec2(floor(p + 0.5)));
    uint h = q.x * 374761393u + q.y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffffffu) / 16777216.0;
}
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(h21(i), h21(i + vec2(1, 0)), f.x), mix(h21(i + vec2(0, 1)), h21(i + vec2(1, 1)), f.x), f.y);
}

uint whash(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
float wh01(uint x) { return float(whash(x) & 0xffffffu) / 16777216.0; }
uint wih(ivec2 c, uint salt) { return whash(uint(c.x) * 0x9E3779B1u ^ whash(uint(c.y) + salt * 0x85ebca6bu)); }
float wnoise(vec2 p, uint s) {                                  // = vg_vnoise in src/gpu.c
    vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f); ivec2 c = ivec2(i);
    return mix(mix(wh01(wih(c, s)), wh01(wih(c + ivec2(1, 0), s)), f.x), mix(wh01(wih(c + ivec2(0, 1), s)), wh01(wih(c + ivec2(1, 1), s)), f.x), f.y);
}

vec2 ways(vec2 xz) {                                            // metres to the middle of a trail and of the road. The sign makes the blend of four texels exact at the middle; where two ways meet it says nothing: the nearest texel then
    vec2 q = xz * 0.5 + 1023.5, f = fract(q); ivec2 i = clamp(ivec2(floor(q)), ivec2(0), ivec2(2046));
    vec2 a = texelFetch(s_way, i, 0).rg, c = texelFetch(s_way, i + ivec2(1, 0), 0).rg, d = texelFetch(s_way, i + ivec2(0, 1), 0).rg, e = texelFetch(s_way, i + ivec2(1, 1), 0).rg;
    vec2 lo = min(min(a, c), min(d, e)), hi = max(max(a, c), max(d, e)), m = abs(mix(mix(a, c, f.x), mix(d, e, f.x), f.y)), near = min(min(abs(a), abs(c)), min(abs(d), abs(e)));
    return 8.0 * mix(m, near, step(vec2(0.5), hi - lo));
}
void main() {
    vec2 xz = b.a.xy + (v_uv - 0.5) * b.a.w;
    float texel = b.a.z;
    float y = height(xz);
    float e = max(texel, b.hp.z / 2048.0);
    float hx = height(xz + vec2(e, 0.0)) - height(xz - vec2(e, 0.0));
    float hz = height(xz + vec2(0.0, e)) - height(xz - vec2(0.0, e));
    vec3 n = normalize(vec3(-hx, 2.0 * e, -hz));
    float slope = 1.0 - n.y;

    float j = (vnoise(xz * 0.35) - 0.5) * 0.12;                         // low-frequency breakup, the same at every level
    vec3 sand = vec3(0.40, 0.34, 0.22), rock = vec3(0.21, 0.19, 0.17), snow = vec3(0.88, 0.90, 0.93);
    // colour in several sizes (each fades toward its mean where a texel is too coarse for it): lush and sunlit greens in broad patches, patches of dry straw, mottling, and the same for sand and rock
    float f2 = 1.0 - smoothstep(1.7, 4.5, texel), f3 = 1.0 - smoothstep(0.4, 1.3, texel);
    float n1 = vnoise(xz * 0.011), n2 = mix(0.5, vnoise(xz * 0.07 + 17.3), f2), n3 = mix(0.5, vnoise(xz * 0.31 + 5.1), f3);
    vec3 grass = mix(vec3(0.062, 0.100, 0.028), vec3(0.118, 0.128, 0.042), n1);
    grass = mix(grass, vec3(0.158, 0.146, 0.078), smoothstep(0.50, 0.80, n2) * 0.7);
    float wood = 0.7 * wnoise(xz * 0.0065, 7u) + 0.3 * wnoise(xz * 0.021, 17u);      // the woods (src/flora.c, fl_wood): under them old leaves, needles and moss, no meadow
    if (b.vo[1].z > 0.0) wood -= 0.26 * b.vo[1].z;
    float floor_ = smoothstep(0.525, 0.585, wood) * (1.0 - smoothstep(30.0, 45.0, y));
    vec3 litter = mix(vec3(0.105, 0.070, 0.038), vec3(0.052, 0.068, 0.022), smoothstep(0.45, 0.70, mix(0.5, vnoise(xz * 0.23 + 3.0), f3))) * (0.7 + 0.6 * mix(0.5, vnoise(xz * 0.9 + 1.7), f3));
    grass = mix(grass, litter, floor_ * 0.92);
    grass *= 0.78 + 0.44 * n3;
    float scrub = smoothstep(0.54, 0.68, mix(0.5, vnoise(xz * 0.13 + 31.0), f2) * 0.55 + mix(0.5, vnoise(xz * 0.42 + 19.0), f3) * 0.45) * f2;      // heather, rushes and low scrub: dark clumps a few metres wide
    grass = mix(grass, vec3(0.046, 0.058, 0.022), scrub * 0.7 * (1.0 - floor_));
    if (b.vo[1].z > 0.0) {                                              // the moor: heather in flower and out of it, straw-coloured grass and deer sedge between, dark wet moss in the hollows
        float h1 = mix(0.5, vnoise(xz * 0.075 + 5.0), f2), h2 = mix(0.5, vnoise(xz * 0.31 + 44.0), f3), he = smoothstep(0.40, 0.58, h1 * 0.62 + h2 * 0.38 + 0.10 * (n1 - 0.5));
        vec3 bent = mix(vec3(0.150, 0.128, 0.058), vec3(0.092, 0.098, 0.036), smoothstep(0.3, 0.7, n2)) * (0.8 + 0.4 * n3);
        vec3 ling = mix(vec3(0.128, 0.066, 0.094), vec3(0.080, 0.050, 0.056), smoothstep(0.35, 0.72, mix(0.5, vnoise(xz * 0.052 + 81.0), f2) * 0.6 + 0.4 * n3)) * (0.75 + 0.5 * h2);
        vec3 moss = mix(vec3(0.052, 0.060, 0.020), vec3(0.100, 0.052, 0.026), smoothstep(0.4, 0.75, h2));
        grass = mix(grass, mix(mix(bent, ling, he), moss, smoothstep(0.30, 0.18, n2 + 0.3 * h1)), b.vo[1].z);
    }
    float asp = dot(n.xz, vec2(0.5, 0.85)) / max(length(n.xz), 0.05) * smoothstep(0.03, 0.2, slope);    // the aspect: one side of a slope is drier (warmer straw), the other greener
    grass = mix(grass, grass * vec3(1.22, 1.12, 0.92) + vec3(0.006, 0.005, 0.0), 0.35 * smoothstep(0.1, 0.8, asp));
    vec2 dn = n.xz / max(length(n.xz), 0.05), pn = vec2(-dn.y, dn.x);    // down the slope, and across it: erosion streaks run down the fall line (long in that direction)
    float streak = mix(0.5, vnoise(vec2(dot(xz, pn) * 0.9, dot(xz, dn) * 0.09) + 41.0), f2) * 0.6 + mix(0.5, vnoise(vec2(dot(xz, pn) * 3.1, dot(xz, dn) * 0.35) + 7.0), f3) * 0.4;
    sand *= 0.85 + 0.3 * mix(0.5, vnoise(xz * 0.09 + 3.0), f2);
    rock = mix(rock, rock * vec3(1.3, 1.02, 0.78), vnoise(xz * 0.05 + 2.0)) * (0.7 + 0.6 * mix(0.5, vnoise(xz * 0.15 + 8.0), f2));
    rock *= 0.45 + 1.1 * streak;                                         // the streaks: dark gullies and pale scree
    vec3 alb = mix(sand, grass, smoothstep(-4.0, 6.0, y));
    alb = mix(alb, rock, smoothstep(0.17, 0.40, slope + j + 0.12 * (streak - 0.5) + 0.20 * (n3 - 0.5) + 0.10 * (n2 - 0.5)));    // grass climbs the ledges between the gullies
    float snowk = smoothstep(55.0, 75.0, y + j * 60.0) * (1.0 - smoothstep(0.25, 0.5, slope));
    snowk = smoothstep(0.30, 0.70, snowk + ((n3 - 0.5) * 0.7 + (n2 - 0.5) * 0.5 + (mix(0.5, vnoise(xz * 1.3 + 71.0), f3) - 0.5) * 0.4) * smoothstep(0.0, 0.12, snowk) * (1.0 - smoothstep(0.88, 1.0, snowk)));      // (its edge is in patches)
    float ash = 0.0;
    if (b.vo[0].w > 0.0) {                                              // the volcano: black and rust-red cinders, sulphur at the lip, black tongues of older lava; nothing grows and no snow lies on it
        vec2 vd = xz - b.vo[0].xy; float d = length(vd), t = d / b.vo[0].z, rc = b.vo[1].y;
        if (t < 1.0) {
            ash = 1.0 - smoothstep(0.74, 0.92, t + 0.16 * (n2 - 0.5) + 0.10 * (n3 - 0.5)); snowk *= 1.0 - ash;
            vec3 c = mix(vec3(0.034, 0.032, 0.031), vec3(0.078, 0.070, 0.064), smoothstep(0.3, 0.75, 0.55 * n3 + 0.45 * streak)); c = mix(c, vec3(0.130, 0.060, 0.040), smoothstep(0.52, 0.74, n1 * 0.4 + n2 * 0.4 + 0.2 * streak + 0.25 * smoothstep(0.35, 0.1, t)) * 0.75);
            float tongue = smoothstep(0.60, 0.66, vnoise(vec2(atan(vd.y, vd.x) * 5.0, d * 0.006) + 7.0) + 0.10 * (n3 - 0.5)) * smoothstep(rc, rc * 1.5, d); c = mix(c, vec3(0.020, 0.0195, 0.0195) * (0.6 + 0.9 * n3), tongue);
            c = mix(c, vec3(0.300, 0.262, 0.115), smoothstep(0.62, 0.80, n3 * 0.6 + n2 * 0.4 + 0.12) * smoothstep(1.5, 1.1, d / rc) * smoothstep(0.75, 0.95, d / rc) * 0.8);
            alb = mix(alb, c, ash);
        }
    }
    alb = mix(alb, snow, snowk);
    float damp = 0.0;
    if (b.sun.w > 0.5) {                                                // what water does to the land: greener and darker where it gathers, a stony thread where it runs, pale fans of stones where it comes out of the hill, bare rock where it has cut
        vec4 ld = textureLod(s_land, xz / 4096.0 + 0.5, clamp(log2(texel * 0.5), 0.0, 8.0)); damp = ld.b; float laid = (ld.a - 0.502) * 21.2, low = 1.0 - snowk, flat_ = 1.0 - smoothstep(0.10, 0.30, slope);
        alb = mix(alb, alb * vec3(0.62, 0.86, 0.60), smoothstep(0.34, 0.62, damp + 0.10 * (n2 - 0.5)) * low * smoothstep(1.0, 4.0, y) * (0.35 + 0.65 * flat_));
        vec3 stones_ = mix(vec3(0.115, 0.108, 0.098), vec3(0.285, 0.272, 0.250), smoothstep(0.30, 0.72, 0.6 * mix(0.5, vnoise(xz * 1.3 + 9.0), f3) + 0.4 * mix(0.5, vnoise(xz * 0.27 + 2.0), f2)));
        float fan = smoothstep(0.7, 3.2, laid + 1.3 * (n2 - 0.5) + 0.8 * (n3 - 0.5)) * smoothstep(0.035, 0.12, slope) * smoothstep(8.0, 22.0, y);
        alb = mix(alb, stones_, fan * 0.82 * low);
        float cut = smoothstep(1.2, 5.0, -laid) * smoothstep(0.08, 0.20, slope + 0.10 * (n3 - 0.5)); alb = mix(alb, rock * vec3(0.92, 0.88, 0.84), cut * 0.75 * low);
        float rill = smoothstep(0.60, 0.70, damp + 0.05 * (n3 - 0.5)) * step(0.02, abs(laid) + 0.0) * smoothstep(1.0, 3.0, y); alb = mix(alb, stones_ * vec3(0.52, 0.52, 0.50), rill * 0.85 * low);
        if (b.gs.y <= 0.0) {                                            // the ways of people and animals
            vec2 wd = ways(xz); vec3 earth = mix(vec3(0.158, 0.135, 0.107), vec3(0.120, 0.1025, 0.0812), smoothstep(0.4, 0.7, mix(0.5, vnoise(xz * 0.8 + 3.0), f3))) * (0.70 + 0.60 * mix(0.5, vnoise(xz * 1.9 + 3.0), f3));
            float w = 0.20 + 0.16 * n2, thin = min(1.0, 0.9 / max(texel, 0.5)), trail = (1.0 - smoothstep(w, w + 0.42 + texel, wd.x + (n3 - 0.5) * 0.45)) * thin * smoothstep(0.2, 1.2, y) * smoothstep(0.20, 0.45, 0.35 + vnoise(xz * 0.045 + 60.0));
            alb = mix(alb, earth, trail * 0.90 * low);
            // the road: two ruts with grass between them, the ground beside them worn, stones in the ruts
            float r1 = abs(wd.y + (n3 - 0.5) * 0.35), rut = 1.0 - smoothstep(0.20, 0.36 + 0.45 * texel, abs(r1 - 0.80)), worn = 1.0 - smoothstep(1.25, 1.95 + texel, r1 + (n2 - 0.5) * 0.5), far_ = smoothstep(1.0, 3.0, texel), mid = 1.0 - smoothstep(0.05, 0.40, r1);
            float road = mix(max(rut * 0.96, worn * mix(0.55, 0.25, n3) * (1.0 - 0.9 * mid)), worn * 0.70 * min(1.0, 3.4 / max(texel, 0.5)), far_);
            vec3 dirt = mix(earth * vec3(1.32, 1.34, 1.44), stones_ * vec3(1.0, 0.95, 0.86), 0.45 * smoothstep(0.62, 0.75, mix(0.5, vnoise(xz * 4.3), f3)));
            alb = mix(alb, dirt, road * low);
            for (int i = 0; i + 1 < int(b.sun.w + 0.5) && i < 24; i++) {      // the fields: furrows and rows along their length, uneven edges
                vec4 f0 = b.fd[2 * i], f1 = b.fd[2 * i + 1]; vec2 d = xz - f0.xy, q = vec2(f1.x * d.x + f1.y * d.y, -f1.y * d.x + f1.x * d.y); if (abs(q.x) > f0.z + 1.0 || abs(q.y) > f0.w + 1.0) continue;
                float edge = min(f0.z - abs(q.x), f0.w - abs(q.y)) + (n3 - 0.5) * 0.9, k = smoothstep(-0.1, 0.5 + texel, edge) * low, kind = f1.z, fine_ = 1.0 - smoothstep(0.25, 0.9, texel), headland = smoothstep(1.2, 2.2, min(f0.z - abs(q.x), 9.0));
                float row = fine_ * headland * cos(q.y * 6.2831853 / (kind < 1.5 ? 0.9 : kind > 4.5 ? 1.1 : 0.5)), wide = vnoise(vec2(q.y * 0.45 + f1.w * 13.0, q.x * 0.02)), m = 0.75 + 0.5 * n3;
                vec3 c = kind < 1.5 ? mix(vec3(0.088, 0.062, 0.042), vec3(0.135, 0.100, 0.070), 0.5 + 0.5 * row) * (0.8 + 0.4 * wide)                                  // ploughed: dark damp earth, its crests dry
                       : kind < 2.5 ? mix(vec3(0.270, 0.200, 0.078), vec3(0.345, 0.262, 0.108), wide) * (0.86 + 0.14 * row)                                               // ripe grain
                       : kind < 3.5 ? mix(vec3(0.150, 0.165, 0.052), vec3(0.215, 0.205, 0.085), smoothstep(0.35, 0.65, 0.5 + 0.5 * cos(q.y * 6.2831853 / 5.2)))            // a hay meadow, mown in swaths
                       : kind > 5.5 ? mix(vec3(0.196, 0.168, 0.144), vec3(0.262, 0.226, 0.194), wide) * (0.72 + 0.50 * n3) * (0.86 + 0.28 * vnoise(q * 1.7))                                    // a castle's yard: earth that many feet have trodden hard
                       : kind < 4.5 ? mix(vec3(0.062, 0.110, 0.028), vec3(0.090, 0.140, 0.040), wide) * (0.85 + 0.15 * row)                                               // young green
                       : mix(vec3(0.095, 0.070, 0.048), vec3(0.060, 0.115, 0.030), smoothstep(-0.1, 0.5, row + (vnoise(q * 1.7 + f1.w * 9.0) - 0.5) * 0.9));               // a garden: beds with paths between them
                alb = mix(alb, c * m, k);
            }
        }
    }
    if (b.gs.z > 0.5) {                                                 // by a river: stones and gravel under the water and at its edge, dark wet earth, then the grass is lusher
        vec2 rv = textureLod(s_riv, xz / 4096.0 + 0.5, 0.0).rg; float e = rv.r * 8.0 - 2.0 + (n3 - 0.5) * 0.5 + (n2 - 0.5) * 0.4;
        vec3 gravel = mix(vec3(0.070, 0.066, 0.060), vec3(0.200, 0.190, 0.172), smoothstep(0.25, 0.75, mix(0.5, vnoise(xz * 1.9 + 3.0), f3) * 0.6 + mix(0.5, vnoise(xz * 3.7), f3) * 0.4));
        alb = mix(alb, alb * vec3(0.70, 0.86, 0.62), (1.0 - smoothstep(1.0, 4.5, e)) * (1.0 - snowk));
        float bar = smoothstep(0.25, 0.60, rv.g + 0.25 * (n3 - 0.5) + 0.2 * (n2 - 0.5));      // a bank of gravel on the inside of a bend: sorted, fine and pale at the top, coarse and wet by the water, tufts on its back
        gravel = mix(gravel, mix(vec3(0.150, 0.143, 0.130), vec3(0.330, 0.315, 0.285), smoothstep(0.2, 0.8, 0.5 * mix(0.5, vnoise(xz * 2.7 + 8.0), f3) + 0.5 * n3)), bar * smoothstep(0.3, 1.8, e));
        float mud = 0.0, peat = 0.0; for (int i = 0; i < 12; i++) if (b.pd[i].w > 0.5 && distance(xz, b.pd[i].xy) < b.pd[i].z) { if (b.pd[i].w < 2.5) mud = 1.0; else peat = 1.0; }
        for (int i = 0; i < 12; i++) if (abs(b.pd[i].w - 5.0) < 0.5) {   // a hot spring: a crust of white stone that the water has left, and on it, as the run-off cools, bands of living colour: yellow, orange, rust
            vec2 q = xz - b.pd[i].xy; float R = (b.pd[i].z - 14.0) / 1.7, d = length(q) - R, a = atan(q.y, q.x), S = 0.9 * R + 2.0; if (d > S * 1.9) continue;
            float ray = vnoise(vec2(a * 4.0 + 20.0, d * 0.10)) * 0.6 + vnoise(vec2(a * 13.0 + 40.0, d * 0.22)) * 0.4, w = d / S * (0.62 + 0.85 * ray) + 0.12 * (n3 - 0.5);
            vec3 c = mix(vec3(0.34, 0.27, 0.060), vec3(0.46, 0.170, 0.030), smoothstep(0.02, 0.20, w)); c = mix(c, vec3(0.200, 0.070, 0.028), smoothstep(0.20, 0.42, w)); c = mix(c, vec3(0.420, 0.390, 0.350) * (0.75 + 0.4 * n3), smoothstep(0.42, 0.62, w));
            alb = mix(alb, c, 1.0 - smoothstep(0.95, 1.35, w)); mud = 0.0; peat = 0.0; e = 99.0; bar = 0.0;
        }
        if (mud > 0.0) {                                                // the mud that the water has left: dark and wet by the edge, then paler, dried into plates with cracks between them
            float dryd = smoothstep(0.4, 2.6, e);
            vec3 clay =  mix(vec3(0.0699, 0.0566, 0.0480), vec3(0.262, 0.212, 0.180) * (0.82 + 0.36 * n3), dryd);      // (a tone of its own, r / g 1.236 and g / b 1.178, grass takes it for bare: terrain.glsl cracks it and gives it its warmth back)
            alb = mix(alb, clay, (1.0 - smoothstep(4.6, 6.4, e + (n2 - 0.5) * 2.4)) * (1.0 - snowk));
        } else if (peat > 0.0) {                                        // black earth and moss
            alb = mix(alb, mix(vec3(0.030, 0.026, 0.018), vec3(0.040, 0.062, 0.018), smoothstep(0.35, 0.65, n3) * smoothstep(0.0, 0.8, e)), (1.0 - smoothstep(0.9, 2.2, e)) * (1.0 - 0.6 * snowk));
        } else
        alb = mix(alb, gravel, max(1.0 - smoothstep(0.35, 0.85, e), bar * (1.0 - 0.45 * smoothstep(0.55, 0.75, n3) * smoothstep(1.6, 3.5, e))));
        if (b.vo[0].w > 0.0 && ash > 0.3 && e < 6.0) alb = mix(alb, vec3(0.017, 0.0165, 0.0165) * (0.7 + 0.8 * n3), ash * (1.0 - smoothstep(3.0, 5.5, e)));      // (the black banks of the lava streams)
        else if (mud + peat < 0.5) alb *= mix(0.55, 1.0, smoothstep(0.0, 0.6 + 0.5 * bar, e));
    }
    if (b.gs.y > 0.0) {                                                 // the painted map
        vec4 pm = textureLod(s_paint, xz / b.gs.y + 0.5, 0.0);                   // (the overview, or the whole map)
        if (b.pw.w > 0.5) {
            vec2 wq = (xz - b.pw.xy) / b.pw.z;                                  // inside the window: the tiles' own texels
            float ph = b.pw.w - 1.0;                                            // (the window wraps: the corner tile sits in slot ph.x, ph.y)
            vec2 slot = vec2(mod(ph, 8.0), floor(ph / 8.0)) / 8.0;
            if (all(greaterThan(wq, vec2(0.0))) && all(lessThan(wq, vec2(1.0)))) pm = textureLod(s_pwin, wq + slot, 0.0);
        }
        pm.rgb *= 1.0 + (mix(0.5, vnoise(xz * 1.9 + 23.0), f3) - 0.5) * 0.7 + (mix(0.5, vnoise(xz * 0.45 + 9.0), f2) - 0.5) * 0.3;      // a painted map is a few metres a texel: the fine mottling is added here, as for the rules' colours
        alb = mix(alb, pm.rgb, pm.a);
    }
    for (int i = 0; i < int(b.gs.x) && i < 16; i++) {                   // decals: soft-edged oriented rectangles, in order
        vec2 d = xz - b.dc[3 * i].xy;
        vec2 q = abs(vec2(b.dc[3 * i + 1].x * d.x + b.dc[3 * i + 1].y * d.y, -b.dc[3 * i + 1].y * d.x + b.dc[3 * i + 1].x * d.y)) - b.dc[3 * i].zw;
        float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0);
        alb = mix(alb, b.dc[3 * i + 2].rgb, b.dc[3 * i + 1].w * clamp(-dist / max(b.dc[3 * i + 1].z, 0.01), 0.0, 1.0));
    }

    // mid-scale breakup only: the fine structure comes from the detail textures in the terrain's pixel shader
    float det = 1.0 - smoothstep(0.7, 3.0, texel);
    alb *= 1.0 + (vnoise(xz * 1.7) - 0.5) * 0.25 * det;

    // the sun's shadow: march the heightfield toward the sun; the closest the ray comes to the ground, relative to its distance, is the
    // penumbra (1.4 degrees wide here; the sun's is half a degree, but the steps of the march are coarse. It was 7, and dimmed every evening in the hills). Costs nothing per frame: it is cached with the material, and repainted with it.
    vec3 rd = normalize(-b.sun.xyz);
    float sh = 1.0;
    float near = 1.0 - smoothstep(0.6, 2.2, texel);     // (close to the camera a mound of a man's height has its shadow too)
    float t = mix(6.0 + texel, 0.7, near);                              // (the near field is the pixel shader's n.l: starting further out keeps the 2 m height texels from shading themselves)
    float bias = mix(0.5 + 0.4 * max(texel, 2.0), 0.07, near);            // (the height texels are 2 m: the bilinear facets of the ground would shade themselves at less)
    float top = b.hp.x + b.hp.y;
    for (int i = 0; i < 72; i++) {
        vec3 p = vec3(xz.x, y + bias, xz.y) + rd * t;
        if (p.y > top) break;
        sh = min(sh, clamp(40.0 * (p.y - height(p.xz)) / t, 0.0, 1.0));
        t *= 1.12;
    }
    float ground = 1.0;                                                 // the model's own shadow: the ground's point looked up in the props' sun map (5x5 PCF)
    if (b.gs.w > 0.5) {
        vec3 ls = (b.lvp * vec4(xz.x, y + 0.1, xz.y, 1.0)).xyz;
        vec2 suv = vec2(ls.x * 0.5 + 0.5, 0.5 - ls.y * 0.5);
        if (all(greaterThan(suv, vec2(0.0))) && all(lessThan(suv, vec2(1.0))) && ls.z <= 1.0) {
            vec2 px = 1.0 / vec2(textureSize(s_sm, 0));
            ground = 0.0;
            for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++)
                ground += (ls.z - 0.0008 <= textureLod(s_sm, suv + vec2(i, j) * px, 0.0).r) ? 1.0 : 0.0;
            ground /= 25.0;
        }
    }
    if (b.hp.w > 0.5) alb = vec3(ground);                               // debug view: the model's ground shadow as the albedo
    o_col = vec4(alb, min(smoothstep(0.35, 0.9, sh), ground));
    // the sky the ground sees: in 8 directions the highest horizon over the heightfield (6 steps from a few metres to about 100), each direction's share of the
    // cosine-weighted sky is cos^2 of its horizon's angle. A valley floor or a gully sees less of the sky than a ridge: its ambient light is lower. Cached with the material.
    float vis = 0.0, t0 = max(3.0, 1.5 * texel);
    for (int k = 0; k < 8; k++) {
        float a = float(k) * 0.7853982 + 0.39;
        vec2 dir = vec2(cos(a), sin(a));
        float hm = 0.0, ts = t0;
        for (int s = 0; s < 6; s++) { hm = max(hm, (height(xz + dir * ts) - y - 0.3) / ts); ts *= 2.0; }
        vis += 1.0 / (1.0 + hm * hm);
    }
    vis = mix(0.20, 1.0, vis / 8.0);            // (a hill that stands before the sky is not black: about a fifth of the light comes back from it)
    o_sky = vec4(vis);                    // (the mild partial shadows are mostly the 2 m height texels aliasing: only real shadow stays)
}
