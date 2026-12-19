// lamps.glsl: the runtime point, spot and area lights on the ground and the plants, diffuse only. The four that matter most have shadows, from the same maps as the model's (prop.frag),
// so a lamp in a room does not light the hill through the floor. Needs the block l; LAMPS_TEX and LAMPS_BLOCK are the bindings
layout(set = 2, binding = LAMPS_TEX) uniform sampler2DArray s_pl;
layout(set = 3, binding = LAMPS_BLOCK) uniform Pl {
    mat4 face[24];                                      // per shadow slot (4): +x -x +y -y +z -z, world -> that face's clip
    vec4 info;                                          // x: near, y: far, z: 1 when the shadow exists
} pl;
// an area light (a rectangle that faces ld.xyz, half sizes in la.xy): the nearest point of the rectangle to P stands for the light, and only the front of it shines
vec3 area_point(int i, vec3 P) {
    vec3 c = l.lp[i].xyz, nr = l.ld[i].xyz;
    vec3 up = abs(nr.y) > 0.99 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
    vec3 rt = normalize(cross(up, nr)), u = cross(nr, rt), q = P - c;
    return c + rt * clamp(dot(q, rt), -l.la[i].x, l.la[i].x) + u * clamp(dot(q, u), -l.la[i].y, l.la[i].y);
}
float lamp_shadow(int i, vec3 P) {
    int slot = int(l.lc[i].w + 0.5);
    if (pl.info.z < 0.5 || slot < 1) return 1.0;
    vec3 d = P - l.lp[i].xyz, a = abs(d);
    int f = (a.x >= a.y && a.x >= a.z) ? (d.x > 0.0 ? 0 : 1) : (a.y >= a.z ? (d.y > 0.0 ? 2 : 3) : (d.z > 0.0 ? 4 : 5));
    bool one = l.ld[i].w > -0.5 || l.la[i].z > 0.5;     // a spot or an area light has one face, along its direction
    if (one) f = 0;
    f += 6 * (slot - 1);
    vec4 c = pl.face[f] * vec4(P, 1.0);
    if (c.w <= 0.0) return one ? 0.0 : 1.0;
    vec2 uv = clamp(c.xy / c.w, -0.99, 0.99) * vec2(0.5, -0.5) + 0.5, px = 1.5 / vec2(textureSize(s_pl, 0).xy);      // (past the face's edge: what the edge says)
    float lit = 0.0;                                    // (the ground and the plants are not in the map, so they cannot shade themselves: hardly a margin)
    for (int k = 0; k < 4; k++) {
        float z = textureLod(s_pl, vec3(uv + (vec2(k & 1, k >> 1) - 0.5) * px, float(f)), 0.0).r;
        lit += c.w - 0.02 <= pl.info.x * pl.info.y / (pl.info.y - z * (pl.info.y - pl.info.x)) ? 0.25 : 0.0;
    }
    return lit;
}
vec3 lamps(vec3 P, vec3 n, vec3 alb) {
    vec3 c = vec3(0.0);
    for (int i = 0; i < l.counts.x && i < 16; i++) {
        bool area = l.la[i].z > 0.5;
        vec3 d = (area ? area_point(i, P) : l.lp[i].xyz) - P;
        float dist = length(d);
        if (dist >= l.lp[i].w) continue;
        vec3 L = d / dist;
        float w = clamp(1.0 - pow(dist / l.lp[i].w, 4.0), 0.0, 1.0), cw = l.ld[i].w;
        float spot = area ? max(dot(-L, l.ld[i].xyz), 0.0) : cw <= -0.5 ? 1.0 : smoothstep(cw, mix(cw, 1.0, 0.35), dot(-L, l.ld[i].xyz));
        float k = max(dot(n, L), 0.0) * (w * w / (1.0 + 0.1 * dist * dist)) * spot;
        if (k > 0.0) c += alb * k * l.lc[i].rgb * lamp_shadow(i, P + n * 0.1);
    }
    return c;
}
