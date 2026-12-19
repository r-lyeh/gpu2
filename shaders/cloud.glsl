// cloud.glsl: included by the vertex stages (the clouds' shadows on the ground) and by taa.frag (the clouds in the sky). One function for both, so a shadow lies under its cloud.
// The clouds are a flat layer at an altitude; the pattern is fractal value noise, thresholded by the coverage, drifting with the wind.
uint cl_hash(ivec2 c) {
    uint x = uint(c.x) * 0x9E3779B1u ^ (uint(c.y) + 0x85ebca6bu) * 0xC2B2AE35u;
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}
float cl_n(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    ivec2 c = ivec2(i);
    float a = float(cl_hash(c) & 0xffffu), b = float(cl_hash(c + ivec2(1, 0)) & 0xffffu), d = float(cl_hash(c + ivec2(0, 1)) & 0xffffu), e = float(cl_hash(c + ivec2(1, 1)) & 0xffffu);
    return mix(mix(a, b, f.x), mix(d, e, f.x), f.y) / 65535.0;
}
float cl_fbm(vec2 p, int oct) {
    float v = 0.0, a = 0.5, tot = 0.0;
    for (int i = 0; i < 4; i++) {
        if (i >= oct) break;
        v += a * cl_n(p); tot += a;
        p = mat2(1.6, 1.2, -1.2, 1.6) * p; a *= 0.5;
    }
    return v / tot;
}
// density 0..1 at a point of the layer (p in metres, the drift already added); coverage 0..1; scale: metres of the biggest features
float cloud_dens(vec2 p, float scale, float cov, int oct) {
    float thr = mix(0.62, 0.38, cov) + 0.03;
    float n = cl_fbm(p / scale, oct);
    return smoothstep(thr, thr + 0.10, n);
}
// the sun's light at a point on the ground: cl = (coverage, scale (0: no clouds), altitude, how dark the darkest shadow is), cl2 = (drift offset xz, then per metre of height the sun's ray moves in x and z)
float cloud_shadow(vec3 P, vec4 cl, vec4 cl2) {
    if (cl.y <= 0.0 || cl.w <= 0.0) return 1.0;
    float h = max(cl.z - P.y, 0.0);
    return 1.0 - cl.w * cloud_dens(P.xz + cl2.zw * h + cl2.xy, cl.y, cl.x, 3);
}
