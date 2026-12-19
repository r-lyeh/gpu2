#version 450
// ambient occlusion from the depth buffer alone: 8 samples in the hemisphere above the surface (normal from the depth's own
// derivatives), compared in eye distance. The sample pattern turns every frame (interleaved gradient noise): the temporal
// resolve averages the noise away. Output: 1 = open, 0 = closed.
// p.w = 1: GTAO instead (Jimenez et al. 2016, "Practical Real-Time Strategies for Accurate Indirect Occlusion"): in 2 slices through the eye, the highest
// horizon on each side is found from the depth (4 steps a side), and the visible arc between the two horizons is integrated with the cosine of the
// normal projected into the slice. Same taps, but an occlusion that follows the real shape (and darkens creases less like a halo). p.w = 0: the
// hemisphere samples below, the fallback.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_ao;

layout(set = 2, binding = 0) uniform sampler2D s_depth;
layout(set = 3, binding = 0) uniform A {
    mat4 vp;                // this frame's view-projection, without the jitter
    mat4 inv_vp;
    vec4 cam;               // xyz: the eye
    vec4 p;                 // x: near, y: far, z: frame number, w: 1 GTAO, 0 the hemisphere samples
} a;

float lin(float d) { return a.p.y * a.p.x / (a.p.y - d * (a.p.y - a.p.x)); }       // depth 0..1 -> distance along the view
// a 4 x 4 ordered pattern of rotations: the resolve blurs exactly 4 x 4 texels, so every pixel of the blur has a different rotation and the pattern cancels
const float BAYER[16] = float[](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);

vec3 pos_at(vec2 uv, float d) {
    vec4 w = a.inv_vp * vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d, 1.0);
    return w.xyz / w.w;
}

void main() {
    // (at half or quarter resolution this texel's centre lies on a corner between full-size depth pixels: take one of them for good, and place the point where that pixel is)
    vec2 fs = vec2(textureSize(s_depth, 0));
    vec2 uvc = (floor(v_uv * fs) + 0.5) / fs;
    float d = texture(s_depth, uvc).r;
    if (d >= 1.0) { o_ao = vec4(1.0); return; }
    vec3 P = pos_at(uvc, d);
    // the normal from the depth: on each axis the neighbour that is closer in space (dFdx/dFdy straddle two planes at a crease and give a wrong normal there)
    vec2 px = 1.0 / vec2(textureSize(s_depth, 0));
    vec3 pr = pos_at(uvc + vec2(px.x, 0.0), texture(s_depth, uvc + vec2(px.x, 0.0)).r) - P;
    vec3 pl = P - pos_at(uvc - vec2(px.x, 0.0), texture(s_depth, uvc - vec2(px.x, 0.0)).r);
    vec3 pd = pos_at(uvc + vec2(0.0, px.y), texture(s_depth, uvc + vec2(0.0, px.y)).r) - P;
    vec3 pu = P - pos_at(uvc - vec2(0.0, px.y), texture(s_depth, uvc - vec2(0.0, px.y)).r);
    vec3 ddx = dot(pr, pr) < dot(pl, pl) ? pr : pl, ddy = dot(pd, pd) < dot(pu, pu) ? pd : pu;
    vec3 n = normalize(cross(ddx, ddy));
    if (dot(n, a.cam.xyz - P) < 0.0) n = -n;
    float t = lin(d);
    float radius = 1.8 + t * 0.03;                                  // world meters: grows with the distance so it stays a few pixels
    // seen at a grazing angle one pixel spans a long stretch of ground along the view ray, and the depth jitter moves it by about as much: the bias grows as the surface turns
    // away from the eye (otherwise a flat meadow darkens in bands), and the occlusion fades out on the most grazing surfaces
    float ndv = clamp(dot(n, normalize(a.cam.xyz - P)), 0.04, 1.0);
    float bias = (0.05 + t * 0.002) / ndv;
    float fade = 1.0 - smoothstep(600.0, 1800.0, t);
    ivec2 ip = ivec2(gl_FragCoord.xy) & 3;
    float rot = fract((BAYER[ip.y * 4 + ip.x] + 0.5) / 16.0 + a.p.z * 0.61803399) * 6.2831853;
    if (a.p.w > 0.5) {
        vec3 V = normalize(a.cam.xyz - P);
        // the radius on the screen: the world radius at this distance, at least 2 texels, at most a sixth of the screen
        vec3 side = normalize(cross(V, abs(V.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
        vec4 cr = a.vp * vec4(P + side * radius, 1.0);
        vec2 uvr = vec2(cr.x / cr.w * 0.5 + 0.5, 0.5 - cr.y / cr.w * 0.5);
        float ruv = clamp(length(uvr - uvc), 2.0 * px.x, 0.16);
        float jit = fract(float(ip.x * 4 + ip.y) * 0.37 + a.p.z * 0.7548777);
        float vis = 0.0;
        vec3 Pb = P + n * (0.03 + t * 0.002);                           // a little off the surface: the depth's own steps (and a grazing plane) do not occlude it
        for (int sl = 0; sl < 2; sl++) {
            float phi = rot * 0.5 + float(sl) * 1.5707963;              // (a slice covers both directions: half a turn is all of them)
            vec2 dir = vec2(cos(phi), sin(phi));
            vec3 T = pos_at(uvc + dir * px.x, d) - P;                   // the slice's direction in the world, on the screen's side +dir
            vec3 X = normalize(T - V * dot(T, V));
            vec3 axis = normalize(cross(X, V));
            vec3 pn = n - axis * dot(n, axis);
            float pl2 = length(pn);
            if (pl2 < 1e-4) { vis += 1.0; continue; }
            float gam = atan(dot(pn, X), dot(pn, V));                    // the normal's angle from V in the slice, positive toward +dir
            float c0 = -1.0, c1 = -1.0;                                 // the highest horizon's cosine to V on the -dir and +dir sides
            for (int k = 0; k < 4; k++) {
                float t0 = (float(k) + jit) / 4.0;
                vec2 o = dir * max(ruv * t0 * t0, px.x * (float(k) + 1.0));
                for (int sd = 0; sd < 2; sd++) {
                    vec2 su = uvc + (sd == 0 ? -o : o);
                    if (any(lessThan(su, vec2(0.0))) || any(greaterThan(su, vec2(1.0)))) continue;
                    vec3 S = pos_at(su, texture(s_depth, su).r) - Pb;
                    float l2 = dot(S, S);
                    if (l2 < 1e-8) continue;
                    float c = dot(S, V) * inversesqrt(l2);
                    c = mix(c, -1.0, clamp(l2 / (radius * radius) - 0.25, 0.0, 1.0));     // far samples count less: no dark halos behind objects
                    // thin things (grass blades) are not walls: past one, the horizon sinks back toward the lower samples behind it (the paper's thickness heuristic)
                    if (sd == 0) c0 = c > c0 ? c : mix(c0, c, 0.25); else c1 = c > c1 ? c : mix(c1, c, 0.25);
                }
            }
            float h0 = -acos(clamp(c0, -1.0, 1.0)), h1 = acos(clamp(c1, -1.0, 1.0));
            h0 = gam + max(h0 - gam, -1.5707963);                       // no horizon below the surface
            h1 = gam + min(h1 - gam, 1.5707963);
            float cg = cos(gam), sg = sin(gam);
            float arc = 0.25 * (-cos(2.0 * h0 - gam) + cg + 2.0 * h0 * sg) + 0.25 * (-cos(2.0 * h1 - gam) + cg + 2.0 * h1 * sg);
            vis += pl2 * arc;
        }
        float ao = clamp(vis / 2.0, 0.0, 1.0);
        ao = mix(1.0, ao, smoothstep(0.08, 0.35, ndv));
        o_ao = vec4(mix(1.0, ao, fade), 0.0, 0.0, 1.0);
        return;
    }
    vec3 up = abs(n.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 tx = normalize(cross(up, n)), ty = cross(n, tx);
    float occ = 0.0;
    for (int i = 0; i < 8; i++) {
        float fi = (float(i) + 0.5) / 8.0;
        float ang = rot + float(i) * 2.399963;                      // golden-angle spiral
        float r = sqrt(fi);
        vec3 dir = tx * (cos(ang) * r) + ty * (sin(ang) * r) + n * sqrt(max(1.0 - r * r, 0.0));
        vec3 S = P + dir * (radius * mix(0.25, 1.0, fi));
        vec4 c = a.vp * vec4(S, 1.0);
        vec2 uv = vec2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
        float diff = c.w - lin(texture(s_depth, uv).r);             // > 0: the surface seen there is in front of the sample
        occ += step(bias, diff) * (1.0 - smoothstep(radius * 0.5, radius * 1.5, diff));
    }
    float ao = clamp(1.0 - occ / 8.0 * 1.1, 0.0, 1.0);
    ao = mix(1.0, ao, smoothstep(0.08, 0.35, ndv));
    o_ao = vec4(mix(1.0, ao * ao, fade), 0.0, 0.0, 1.0);
}
