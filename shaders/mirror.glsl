// mirror.glsl: what the water mirrors (part of water_px.glsl): a walk along the reflected ray through last frame's picture, by the distances kept with it. rgb: its light, a: how sure (0: nothing found there)
float mirror_edge(float y) { return smoothstep(0.0, 0.24, y) * smoothstep(0.0, 0.06, 1.0 - y); }      // (a wide fade at the picture's top: a peak or a cloud that goes on above it ended in a straight line on the water)
const float MIRROR_WAVE = 0.45;                         // (the small waves break the picture up less than they turn the sky: a pixel holds many of them)
// (one texel, not the mean of four: between a hill and the sky there is no such thing as half the way)
float far_at(vec2 uv) { vec2 z = vec2(textureSize(s_far, 0)); return textureLod(s_far, (floor(uv * z) + 0.5) / z, 0.0).a; }
// what the picture shows of the sky in a direction (b: the direction through last frame's camera): the clouds
vec4 mirror_sky(vec4 b) {
    if (b.w > 0.0) { vec2 uv = vec2(b.x, -b.y) / b.w * 0.5 + 0.5, e = min(uv, 1.0 - uv); if (min(e.x, e.y) > 0.0 && far_at(uv) > 5e4) return vec4(hdr_dec(textureLod(s_last, uv, 0.0).rgb) * u.last.y, smoothstep(0.0, 0.06, e.x) * mirror_edge(uv.y)); }
    return vec4(0.0);
}
// the height of what the picture has at a place: q: a point on that line of sight, w: how far away it is, s: how far away the picture's thing is. Water must not mirror the water's own picture of a frame ago: near the
// far shore the ray passes a hand above the lake, that is within the same pixel, and what came back was last frame's reflection, of the one before it, and so on: the far water boiled, blue green
float seen_y(vec3 q, float w, float s) { return u.cam.y + (q.y - u.cam.y) * s / w; }
vec4 mirror(vec3 p, vec3 d, float dist) {
    d.y = max(d.y, 0.012); d = normalize(d);
    float j = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy) + 5.588238 * mod(floor(u.wt.x * 60.0), 64.0), vec2(0.06711056, 0.00583715))));
    float t0 = 0.0, t = (0.25 + 0.012 * dist) * (0.7 + 0.6 * j), k = 1.32; vec4 a = u.pvp * vec4(p, 1.0), b = u.pvp * vec4(d, 0.0);
    for (int i = 0; i < 26; i++) {
        vec4 c = a + b * t; if (c.w < 0.1) return vec4(0.0);
        vec2 uv = vec2(c.x, -c.y) / c.w * 0.5 + 0.5, e = min(uv, 1.0 - uv);
        if (min(e.x, e.y) <= 0.0) break;
        float s = far_at(uv), over = c.w - s;
        if (over > 0.0 && over < (t - t0) * abs(b.w) * 1.5 + 0.02 * s + 0.4 && seen_y(p + d * t, c.w, s) > p.y + 0.02 + 0.0035 * s) {
            float lo = t0, hi = t;                      // (halve the last step until it is found)
            for (int q = 0; q < 4; q++) { float m = 0.5 * (lo + hi); c = a + b * m; uv = vec2(c.x, -c.y) / c.w * 0.5 + 0.5; if (c.w - far_at(uv) > 0.0) hi = m; else lo = m; }
            c = a + b * hi; uv = vec2(c.x, -c.y) / c.w * 0.5 + 0.5; e = min(uv, 1.0 - uv);
            if (p.y + d.y * hi < p.y + 0.02) return vec4(0.0);
            return vec4(hdr_dec(textureLod(s_last, uv, 0.0).rgb) * u.last.y, mirror_edge(uv.y));
        }
        t0 = t; t *= k;
    }
    // it left the picture at a side: what stands at that side, at the ray's height, goes on past it. (The sky in its place was a pale patch with a hard edge, where a hill just out of the view should have been)
    if (b.w > 0.0) {
        vec2 uv = vec2(b.x, -b.y) / b.w * 0.5 + 0.5; float o = max(-uv.x, uv.x - 1.0), ey = min(uv.y, 1.0 - uv.y);
        if (o > -0.06 && ey > 0.0) { uv.x = clamp(uv.x, 0.004, 0.996); return vec4(hdr_dec(textureLod(s_last, uv, 0.0).rgb) * u.last.y, (1.0 - smoothstep(0.25, 1.1, o)) * mirror_edge(uv.y)); }
    }
    return mirror_sky(b);
}
