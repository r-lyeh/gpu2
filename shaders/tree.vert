#version 450
#extension GL_GOOGLE_include_directive : require
#include "cloud.glsl"
#include "wind.glsl"
// the terrain's trees and bushes: the plants of assets/flora.bin (library/scene/flora.c2) where src/flora.c puts them, each near mesh, light mesh or picture an instance. The ground's height, its
// greenness (does it grow here?) and its shadow are read here, as in veg.vert.
layout(set = 0, binding = 0) uniform sampler2D s_hm;
layout(set = 0, binding = 1) uniform sampler2DArray s_vt;
layout(set = 0, binding = 2) uniform sampler2DArray s_sky;
layout(set = 0, binding = 3) uniform sampler2D s_base;
layout(set = 0, binding = 4) uniform sampler2D s_base2;
layout(set = 1, binding = 0) uniform V {                // = veg.vert's
    mat4 view_proj;
    vec4 cam;
    vec4 hp;                // w: 1 for the pictures
    vec4 wd;                // x: time, z: tree line
    vec4 wind;
    vec4 k;                 // w: 1 when a model stands on the terrain
    vec4 lv[8];
    vec4 cells;
    vec4 blades;
    vec4 cl;
    vec4 cl2;
    vec4 sunv;
    vec4 rk;
    vec4 ring;
    vec4 ring_dt;           // x: seconds since the last frame (0: nothing to tell of how things moved); y: 1 / the side of the near ground's grid (m), z: how far that reaches (0: none there)
    vec4 outer;             // the near ground's second grid: 1 / its side, how far it reaches (0: there is none)
} v;
layout(set = 1, binding = 1) uniform P { vec4 p[320]; } pl;      // per plant: height (m), the picture's half width, the crown's middle, its half height; and its radius

layout(location = 0) in vec4 a_p;                       // position (1/32 of a unit is a metre), w: the wind's share
layout(location = 1) in vec4 a_n;                       // normal, w: how much of the sky it sees
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_c;                       // colour (square root), a: the tile, + 128 for leaves
layout(location = 4) in vec4 a_i0;                      // the instance: x, z, scale, crown radius (m)
layout(location = 5) in vec4 a_i1;                      // plant, yaw, y, how green the ground must be

invariant gl_Position;                                   // (drawn twice: its depth, then its light)
layout(location = 0) out vec3 v_wp;
layout(location = 1) out vec3 v_n;
layout(location = 2) out vec3 v_uv;                     // z: the tile or the picture
layout(location = 3) out vec4 v_col;                    // a: 0 bark, 1 leaf, 2 picture
layout(location = 4) out vec4 v_misc;                   // x: the sky it sees in its crown, y: the sun's shadow of the land, z: the sky the ground sees, w: the clouds' shadow
layout(location = 5) out float v_fog;
layout(location = 6) out vec3 v_view;
layout(location = 7) out vec3 v_cr;                     // the place in the crown (the crown is the unit ball)
layout(location = 8) flat out vec2 v_ir;
layout(location = 9) flat out vec4 v_fade;             // x: the level's fade (0 to 1 leaving, 1 to 2 coming), y: the frame's shift of the pattern

layout(location = 11) flat out vec2 v_pic;             // a picture: the one from the next side, how far the eye is on the way there (0..1)
layout(location = 10) out vec2 v_mo;                    // how far it moved since the last frame (motion.glsl)

vec4 lod_at(sampler2DArray s, vec2 xz) {
    for (int i = 0; i < 6; i++) {
        vec2 uv = (xz - v.lv[i].xy) * v.lv[i].z + 0.5;
        if (max(abs(uv.x - 0.5), abs(uv.y - 0.5)) < 0.4 || i == 5) return textureLod(s, vec3(uv, float(i)), 0.0);
    }
    return vec4(0.2, 0.3, 0.1, 1.0);
}
float height(vec2 xz) { return v.hp.x + v.hp.y * textureLod(s_hm, (xz + 0.5 * v.hp.z) / v.hp.z, 0.0).r; }
// the near ground is rock with ledges (src/ground.c), not the mesh: how high it is over that at a place (x), how much of it is bare rock (y)
vec2 ledge(vec2 xz) {
    if (v.ring_dt.z < 4.0) return vec2(0.0);
    float d = length(xz - v.cam.xz), R = max(v.outer.y, v.ring_dt.z), w = 1.0 - smoothstep(0.70 * R, 0.97 * R, d);
    if (w <= 0.0) return vec2(0.0);
    vec4 b = d < 0.90 * v.ring_dt.z || v.outer.y <= 0.0 ? textureLod(s_base, xz * v.ring_dt.y, 0.0) : textureLod(s_base2, xz * v.outer.x, 0.0);      // (past the finest grid the next one: the range slider)
    return abs(b.x + b.y - height(xz)) > 1.6 ? vec2(0.0) : b.ba * w;      // (a tile that still holds another place)
}
// the ground as its mesh has it near the camera: flat triangles with corners 2 m apart (terrain.vert), not the curve that the texture's filter makes of them: in a hollow that lies lower, and what stood on it was buried
float mesh_h(vec2 xz) {
    vec2 q = xz * 0.5, c = floor(q) * 2.0, f = fract(q); float a = height(c), b = height(c + vec2(2.0, 0.0)), d = height(c + vec2(0.0, 2.0)), e = height(c + 2.0);
    return f.x + f.y < 1.0 ? a + (b - a) * f.x + (d - a) * f.y : e + (d - e) * (1.0 - f.x) + (b - e) * (1.0 - f.y);
}
// the land's shadow on a point above the ground: the ground knows only its own, but where the sun's ray through the point comes down it is the same ray (a crown stands in the sun while its foot is in a mountain's shadow)
float land_sun(vec3 P, float ground, float foot) {
    vec3 L = -normalize(v.sunv.xyz);
    if (L.y < 0.03) return foot;
    vec2 k = L.xz / L.y;
    float h = max(P.y - ground, 0.0), m = 80.0 / max(length(k), 0.01);      // (looked for no further than 80 m away)
    h = clamp(P.y - height(P.xz - k * min(h, m)), 0.0, m);
    float a = lod_at(s_vt, P.xz - k * h).a;
    h = clamp(P.y - height(P.xz - k * h), 0.0, m);
    return min(a, lod_at(s_vt, P.xz - k * h).a);        // (on a slope steeper than the sun is high the search does not settle: a thing is in the sun only when both looks say so)
}
float fog_amount(vec3 eye, vec3 p, float dens, float k) {
    float len = length(p - eye), a = k * (p.y - eye.y);
    float f = abs(a) < 1e-3 ? exp(-k * eye.y) : exp(-k * eye.y) * (1.0 - exp(-a)) / a;
    return 1.0 - exp(-len * dens * f);
}
// a deer: its mesh stands and looks (library/life/deer.c2, facing +x). Its legs swing from hip and shoulder, one after the other when it walks, crosswise when it trots; its neck bends down to the grass.
// ph: where in its stride it is, q: whole: how low the head is (0..60), rest: how fast it goes (0..0.9)
void deer(inout vec3 p, inout vec3 n, float s, float ph, float q) {
    float low = clamp(floor(q + 0.001) / 60.0, 0.0, 1.0), go = clamp(fract(q + 0.001) / 0.9, 0.0, 1.0), amp = smoothstep(0.0, 0.10, go) * (0.26 + 0.34 * go);
    vec3 o = p / s;
    if (o.x < 0.52 && o.y < 0.66) {                     // a leg
        bool fore = o.x > -0.05, left = o.z > 0.0; float hy = 0.62, hx = fore ? 0.30 : -0.38, t = smoothstep(0.60, 0.40, o.y);
        float walk = (left ? 0.0 : 0.5) + (fore ? 0.25 : 0.0), trot = left == fore ? 0.0 : 0.5, a = ph + 6.2831853 * (go > 0.35 ? trot : walk), sw = sin(a) * amp, up = max(cos(a), 0.0);
        vec2 d = vec2(o.x - hx, o.y - hy); float c = cos(sw * t), z = sin(sw * t); d = vec2(d.x * c - d.y * z, d.x * z + d.y * c);
        float shin = smoothstep(0.34, 0.12, o.y); d.x -= (fore ? 1.0 : 0.6) * up * amp * 0.20 * shin; d.y += up * amp * 0.22 * shin;      // (the foot comes forward off the ground, the joint bent)
        o.xy = vec2(hx, hy) + d;
    }
    float neck = smoothstep(0.0, 0.24, dot(o.xy - vec2(0.38, 0.72), vec2(0.50, 0.87))) * step(0.36, o.x);
    if (neck > 0.0) {
        float head = smoothstep(1.02, 1.08, o.y), a = -2.05 * low * neck, b = -0.95 * low; vec2 k = vec2(0.38, 0.72), top = vec2(0.565, 1.07), d = o.xy - k;
        vec2 r1 = k + vec2(d.x * cos(a) - d.y * sin(a), d.x * sin(a) + d.y * cos(a)), e = top - k; float A = -2.05 * low; vec2 tp = k + vec2(e.x * cos(A) - e.y * sin(A), e.x * sin(A) + e.y * cos(A)), f = o.xy - top, r2 = tp + vec2(f.x * cos(b) - f.y * sin(b), f.x * sin(b) + f.y * cos(b));
        o.xy = mix(r1, r2, head); float g = mix(a, b, head); n.xy = vec2(n.x * cos(g) - n.y * sin(g), n.x * sin(g) + n.y * cos(g));
    }
    o.y += amp * 0.05 * sin(2.0 * ph + 1.0);
    p = o * s;
}
void main() {
    vec2 at = a_i0.xy;
    vec4 g = lod_at(s_vt, at);
    float green = smoothstep(0.05, 0.22, (g.g - max(g.r, g.b)) / (g.g + 0.02));
    v_pic = vec2(0.0); v_wp = v_n = v_uv = v_view = v_cr = vec3(0.0); v_col = v_misc = vec4(0.0); v_fog = 0.0; v_ir = vec2(1.0); v_fade = vec4(0.0);
    bool model = v.k.w > 0.5 && all(greaterThan(at, v.lv[6].xz - 4.0)) && all(lessThan(at, v.lv[7].xz + 4.0));
    if (a_i1.w > smoothstep(0.03, 0.2, green) || model) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
    int id = int(a_i1.x + 0.001);
    v_fade = vec4((a_i1.x - float(id)) * 4.0, fract(v.wd.x * 37.0) * 8.0, min(pl.p[id * 2 + 1].y, pl.p[id * 2 + 1].y > 14.5 ? 14.0 : 13.0), fract(dot(at, vec2(0.7548, 0.5698))));      // z: the colour it turns in autumn (0: none), w: how early
    vec4 pa = pl.p[id * 2], pb = pl.p[id * 2 + 1];
    float s = a_i0.z, cy = cos(a_i1.y), sy = sin(a_i1.y);
    vec3 base = vec3(at.x, a_i1.z + ledge(at).x, at.y), P, n;
    float hf, phase = fract(dot(at, vec2(0.129898, 0.78233)) * 43.7) * 6.2831853;
    float t = v.wd.x, dt = v.ring_dt.x; vec3 was = vec3(0.0); v_mo = vec2(0.0);
    float gust = wind_gust(at, t, v.wind.xy), sway = 0.4 * sin(t * 1.7 + phase) + 0.2 * sin(t * 2.9 + phase * 2.0);
    vec2 push = v.wind.xy * v.wind.z * (0.25 + 0.85 * gust + sway * (0.45 + 0.55 * gust)), push0 = push; float gust0 = gust;
    if (dt > 0.0 && v.wind.z > 0.0) { float t0 = t - dt; gust0 = wind_gust(at, t0, v.wind.xy); float sw = 0.4 * sin(t0 * 1.7 + phase) + 0.2 * sin(t0 * 2.9 + phase * 2.0); push0 = v.wind.xy * v.wind.z * (0.25 + 0.85 * gust0 + sw * (0.45 + 0.55 * gust0)); }
    vec3 rest = vec3(0.0); bool moved = false;      // (rest: where it is when no wind blows: its shade and its moss are looked up there)
    if (v.hp.w > 0.5) {                                 // a picture: one square that faces the eye, from the side the eye is on
        vec2 e = normalize(v.cam.xz - at), el = vec2(e.x * cy + e.y * sy, -e.x * sy + e.y * cy);      // (to the eye, in the world and in the plant's own frame)
        float ang = atan(-el.x, el.y);
        float turn_ = ang / 6.2831853 * 8.0; int view = int(floor(turn_)) & 7, q = gl_VertexIndex % 6;
        vec2 c = vec2((q == 1 || q == 2 || q == 4) ? 1.0 : 0.0, (q == 2 || q == 4 || q == 5) ? 1.0 : 0.0);
        vec2 rt = vec2(e.y, -e.x);
        float mid = 0.5 * pa.x * s, rise = (v.cam.y - base.y - mid) / max(length(v.cam.xz - at), 1.0);
        bool over = rise > 0.38 + 0.10 * fract(phase * 3.7);      // looked down on from more than some 22 degrees: the pictures taken from 45 (each tree changes at its own angle)
        hf = c.y;
        P = base + vec3(rt.x, 0.0, rt.y) * ((c.x * 2.0 - 1.0) * pa.y * s) + vec3(0.0, c.y * pa.x * s, 0.0);
        if (over) P = base + vec3(0.0, mid, 0.0) + vec3(rt.x, 0.0, rt.y) * ((c.x * 2.0 - 1.0) * pa.y * s) + vec3(-e.x, 1.0, -e.y) * (0.70710678 * (c.y * 2.0 - 1.0) * 0.70710678 * (mid + pa.y * s));
        was = vec3(push0.x - push.x, 0.0, push0.y - push.y) * (hf * hf * pa.x * s * 0.012); P.xz += push * hf * hf * pa.x * s * 0.012;
        n = vec3(e.x, 0.0, e.y);                        // (the picture's own normals are turned by this one, in the pixel stage)
        v_uv = vec3(c.x, 1.0 - c.y, float(id * 16 + view + (over ? 8 : 0)));
        v_pic = vec2(float(id * 16 + ((view + 1) & 7) + (over ? 8 : 0)), fract(turn_));
        v_col = vec4(1.0, 1.0, 1.0, 2.0);
        v_misc.x = 1.0;
    } else {
        vec3 lp = a_p.xyz * 32.0 * s;                   // (snorm16 at 1/1024 m)
        vec3 ln = a_n.xyz, lp0 = lp; float code = pb.y;
        if (code > 14.5) lp.y += lp.x * a_i0.w;                 // (a piece of a wall or a fence: as the slope is)
        else if (code > 13.5) { deer(lp, ln, s, a_i0.w, -a_i1.w - 1.0); code = 13.0; }
        n = vec3(ln.x * cy - ln.z * sy, ln.y, ln.x * sy + ln.z * cy);
        P = base + vec3(lp.x * cy - lp.z * sy, lp.y, lp.x * sy + lp.z * cy);
        hf = clamp(lp.y / (pa.x * s), 0.0, 1.0);
        float leaf = a_c.a > 0.45 ? 1.0 : 0.0;
        if (pb.y > 13.5 && pb.y < 14.5) P.y += mesh_h(P.xz) - mesh_h(at);      // (its feet on the slope)
        if (code > 11.5 && code < 12.5) P.y = mesh_h(P.xz) + lp.y + 0.015;      // (dead leaves lie on the ground, whatever its slope)
        if (leaf < 0.5 && code < 11.5 && lp.y < 0.9) P.y += (mesh_h(P.xz) - mesh_h(at)) * (1.0 - smoothstep(0.10, 0.90, lp.y));      // (the roots follow the ground, up the slope and down it)
        rest = P; moved = true;
        float bend_ = hf * hf * pa.x * s * 0.012 * (code > 11.5 ? a_p.w * 3.0 : 1.0); vec3 Q = P; P.xz += push * bend_; Q.xz += push0 * bend_;
        if (code < 11.5) {                              // (each limb on its own: the trunk stands, its branches swing about it)
            float soft = code < 0.5 ? 0.6 : 1.0; P += branch_sway(P - base, phase, t, v.wind.xy, v.wind.z, gust, soft); if (dt > 0.0) Q += branch_sway(Q - base, phase, t - dt, v.wind.xy, v.wind.z, gust0, soft);
        }
        if (leaf > 0.5) { float fl = phase + dot(lp, vec3(2.1, 1.3, 1.7)), fk = 0.030 * v.wind.z * (0.35 + 0.65 * a_p.w); P += n * (sin(t * 5.3 + fl) * fk * (0.25 + 1.1 * gust)); if (dt > 0.0) Q += n * (sin((t - dt) * 5.3 + fl) * fk * (0.25 + 1.1 * gust0)); }      // the sprays flutter
        was = Q - P;
        v_uv = vec3(a_uv * 16.0, floor(a_c.a * 255.0 + 0.5) - 128.0 * leaf + v.hp.w);      // (+ 0.25 for the light mesh: the nearest layer is the same)
        v_col = vec4(a_c.rgb * a_c.rgb, leaf);
        v_misc.x = a_n.w;
    }
    float tint = fract(phase * 7.13);
    v_col.rgb *= mix(vec3(0.82, 0.88, 0.85), vec3(1.13, 1.06, 1.0), tint);      // (no two trees are the same green)
    if (!moved) rest = P;
    v_wp = rest; v_n = n;
    if (v_col.a > 0.5 && pb.y > 0.5 && pb.y < 9.5) v_col.rgb *= 1.0 + 0.16 * min(v.wind.z, 1.5) * (gust - 0.4) * vec3(0.9, 1.0, 1.3) * (0.3 + 0.7 * a_p.w * step(v.hp.w, 0.5) + 0.35 * step(0.5, v.hp.w));      // (a gust turns the leaves over: their undersides are paler. It is seen to run over a wood)
    v_ir = 1.0 / vec2(max(pb.x * s, 0.1), max(pa.w * s, 0.1));
    v_cr = (rest - base - vec3(0.0, pa.z * s, 0.0)) * vec3(v_ir.x, v_ir.y, v_ir.x);
    v_misc.y = land_sun(rest, base.y, g.a); v_misc.z = lod_at(s_sky, at).r; v_misc.w = cloud_shadow(P, v.cl, v.cl2);
    v_view = v.cam.xyz - P;
    v_fog = fog_amount(v.cam.xyz, P, v.cam.w, v.wind.w);
    gl_Position = v.view_proj * vec4(P, 1.0);
    if (dt > 0.0) { vec4 q = v.view_proj * vec4(P + was, 1.0); if (min(q.w, gl_Position.w) > 0.1) v_mo = gl_Position.xy / gl_Position.w - q.xy / q.w; }
}
