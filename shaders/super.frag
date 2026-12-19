#version 450
#extension GL_GOOGLE_include_directive : require
#include "motion.glsl"
// the picture at twice the size it was drawn in: each frame is drawn with its pixels' centres in another place, so over some frames every pixel of the larger picture has been looked at. Its history is kept at that size,
// moved with the camera and with what the plants say of themselves (motion.glsl), and each frame adds what it saw, most where a centre fell close by.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;            // rgb: the light, encoded; a: how far away
layout(set = 2, binding = 0) uniform sampler2D s_now;       // this frame alone, everything in it (taa.frag's third output)
layout(set = 2, binding = 1) uniform sampler2D s_res;       // the resolve's picture (small, smooth): where the history knows nothing
layout(set = 2, binding = 2) uniform sampler2D s_depth;
layout(set = 2, binding = 3) uniform sampler2D s_alb;
layout(set = 2, binding = 4) uniform sampler2D s_hist;      // this pass a frame ago
layout(set = 3, binding = 0) uniform U {
    mat4 inv_vp;
    mat4 prev_vp;
    vec4 p;                 // the small picture's size, the jitter (its pixels)
    vec4 q;                 // x: 1 when there is a history, y: near, z: far, w: how much a frame counts
} u;
float lin(float d) { return u.q.z * u.q.y / (u.q.z - d * (u.q.z - u.q.y)); }
vec3 sharp(vec2 uv) {                                   // = taa.frag's: Catmull-Rom in five looks
    vec2 sz = vec2(textureSize(s_hist, 0)), p = uv * sz, c = floor(p - 0.5) + 0.5, f = p - c;
    if (dot(abs(f - round(f)), vec2(1.0)) < 0.01) return texture(s_hist, uv).rgb;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w = w1 + w2;
    vec2 a = (c - 1.0) / sz, b = (c + w2 / w) / sz, d = (c + 2.0) / sz;
    vec4 r = vec4(texture(s_hist, b).rgb, 1.0) * (w.x * w.y) + vec4(texture(s_hist, vec2(b.x, a.y)).rgb, 1.0) * (w.x * w0.y) + vec4(texture(s_hist, vec2(b.x, d.y)).rgb, 1.0) * (w.x * w3.y)
           + vec4(texture(s_hist, vec2(a.x, b.y)).rgb, 1.0) * (w0.x * w.y) + vec4(texture(s_hist, vec2(d.x, b.y)).rgb, 1.0) * (w3.x * w.y);
    return max(r.rgb / r.a, vec3(0.0));
}
void main() {
    vec2 sz = u.p.xy, p = v_uv * sz, i0 = floor(p + u.p.zw), dl = p - (i0 + 0.5 - u.p.zw);      // (the centre of pixel i saw the place i + 0.5 - jitter)
    ivec2 I = ivec2(i0), M = ivec2(sz) - 1;
    vec3 mn = vec3(1e9), mx = vec3(-1e9), m1 = vec3(0.0), m2 = vec3(0.0), sum = vec3(0.0); float ws = 0.0, zc = 2.0; ivec2 zi = I;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        ivec2 q = clamp(I + ivec2(x, y), ivec2(0), M); vec3 c = texelFetch(s_now, q, 0).rgb; float z = texelFetch(s_depth, q, 0).r; vec2 d = dl - vec2(x, y);
        float w = exp(-dot(d, d) * 9.0); sum += c * w; ws += w; mn = min(mn, c); mx = max(mx, c); m1 += c; m2 += c * c;
        if (z < zc) { zc = z; zi = q; }
    }
    vec3 cur = sum / ws; float near_ = exp(-dot(dl, dl) * 4.0), z0 = texelFetch(s_depth, clamp(I, ivec2(0), M), 0).r;      // near_: how close to this place the frame looked
    vec3 base = texture(s_res, v_uv).rgb;
    float dist = min(lin(zc), 6e4); o_col = vec4(mix(base, cur, 0.35 * near_), z0 >= 1.0 ? 6e4 : dist);
    vec4 al = texelFetch(s_alb, clamp(I, ivec2(0), M), 0);
    if (u.q.x < 0.5) return;
    vec2 zuv = (vec2(zi) + 0.5 - u.p.zw) / sz; vec4 w = u.inv_vp * vec4(zuv.x * 2.0 - 1.0, 1.0 - zuv.y * 2.0, min(zc, 1.0), 1.0), hc = u.prev_vp * (w / w.w);
    if (hc.w <= 0.0) return;
    vec2 mo = mo_get(texelFetch(s_alb, zi, 0)) * vec2(0.5, -0.5), huv = v_uv + vec2(hc.x / hc.w * 0.5 + 0.5, 0.5 - hc.y / hc.w * 0.5) - zuv - mo;
    if (any(lessThan(huv, vec2(0.0))) || any(greaterThan(huv, vec2(1.0)))) return;
    float was = texture(s_hist, huv).a, own = zc < 1.0 ? lin(zc) + hc.w - lin(zc) : 6e4, bare_ = zc < 1.0 ? 1.0 - smoothstep(0.75, 0.90, was / max(own, 0.1)) : 0.0;      // (something nearer was there: it has just been uncovered)
    if (bare_ > 0.0) {                                      // ... unless it is still close by: a stalk thinner than a pixel is in one frame and not in the next, and with its history gone the pixel flickered
        vec2 c = (vec2(I) + 0.5) / sz, e = 1.5 / sz; vec4 a = textureGather(s_depth, c - e, 0), b = textureGather(s_depth, c + e, 0), f = textureGather(s_depth, c + vec2(e.x, -e.y), 0), g = textureGather(s_depth, c + vec2(-e.x, e.y), 0), m = min(min(a, b), min(f, g));
        bare_ *= 1.0 - smoothstep(0.75, 0.90, was / max(lin(min(min(m.x, m.y), min(m.z, m.w))), 0.1));
    }
    vec2 way = (huv - v_uv) * sz * 2.0; float slow = 1.0 - smoothstep(0.0, 2.0, length(way));
    // what the history may be: what this frame has around here, a little wider where nothing moves (a twig thinner than a pixel is in one frame and not in the next)
    m1 /= 9.0; vec3 sd = sqrt(max(m2 / 9.0 - m1 * m1, vec3(0.0))), wide = (mx - mn) * mix(0.02, 0.45, slow), lo = max(mn, m1 - 1.6 * sd) - wide, hi = min(mx, m1 + 1.6 * sd) + wide;
    lo = min(lo, base); hi = max(hi, base);
    vec3 h = clamp(sharp(huv), lo, hi);
    float k = u.q.w * mix(0.04, 1.0, near_) * mix(1.8, 0.4, slow); k = mix(k, 0.8, max(bare_, 1.0 - al.a));      // (al.a: small quick things in front)
    vec3 fresh = mix(cur, base, bare_ * 0.7);
    o_col.rgb = mix(h, fresh, clamp(k, 0.0, 1.0));
}
