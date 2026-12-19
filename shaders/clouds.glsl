// clouds.glsl: the clouds in the sky, with a body: a layer of cumulus marched through from the eye. Included by taa.frag (the background) and skycube.frag (reflections) after cloud.glsl
// (whose cloud_dens says where they are, so their shadows on the ground lie under them) and with s_noise, a small tileable volume of billows (src/gpu.c r__make_noise) that eats into their edges.
// x: the density (0..1) at p; h: the height in the layer (0 its base, 1 its top)
float cloud_at(vec3 p, float h, vec4 cl, vec4 cl2, int oct) {
    float thr = mix(0.62, 0.38, cl.x) + 0.03;
    float n = cl_fbm((p.xz + cl2.xy) / cl.y, oct);
    float body = clamp((n - thr) * 5.5, 0.0, 1.0);                       // (thin at the rim, where the ground's shadow starts)
    body -= pow(h, 1.2) * (0.92 - 0.35 * cl.x);                          // the thicker it is, the higher it towers: round tops over a flat base
    body *= smoothstep(0.0, 0.08, h);
    if (body <= 0.0) return 0.0;
    vec3 q = (p + vec3(cl2.x, 0.0, cl2.y) * 1.25) / (cl.y * 0.34);
    float e = textureLod(s_noise, q, 0.0).r * 0.65 + textureLod(s_noise, q * 3.1 + 0.37, 0.0).r * 0.35;
    return clamp((body - (1.0 - e) * 0.62 * (1.0 - 0.5 * body)) * 3.2, 0.0, 1.0);
}
// rgb: the light the clouds send to the eye along d; a: how much of what is behind them comes through. sun: the sun's light there, amb: the sky's; j: the first step's offset (0..1)
vec4 clouds_march(vec3 eye, vec3 d, vec3 to_sun, vec3 sun, vec3 amb, vec4 cl, vec4 cl2, int steps, float j) {
    if (cl.y <= 0.0 || d.y < 0.012) return vec4(0.0, 0.0, 0.0, 1.0);
    float H0 = cl.z - eye.y, TH = cl.y * 0.45;
    if (H0 < 50.0) return vec4(0.0, 0.0, 0.0, 1.0);
    float t0 = H0 / d.y, t1 = (H0 + TH) / d.y;
    t1 = min(t1, t0 + TH * 5.0);                                         // (a grazing ray: it has met something solid by then)
    float dt = (t1 - t0) / float(steps), mu = dot(d, to_sun);
    float g1 = 0.65, pf = (1.0 - g1 * g1) / pow(1.0 + g1 * g1 - 2.0 * g1 * mu, 1.5), pb = 0.75 / pow(1.25 + mu, 1.5);
    float ph = 0.30 * min(pf, 9.0) + 0.55 * pb + 0.20;                    // forward (the silver lining), back, and all around
    vec3 col = vec3(0.0);
    float T = 1.0;
    const float S = 0.016;                                              // extinction, 1/m, in the thick of it
    for (int i = 0; i < steps; i++) {
        float t = t0 + dt * (float(i) + j);
        vec3 p = eye + d * t;
        float h = (p.y - cl.z) / TH, de = cloud_at(p, h, cl, cl2, 3);
        if (de < 0.01) continue;
        float od = 0.0, s0 = 0.0;
        for (int k = 0; k < 3; k++) {                                   // the way out to the sun, in growing steps
            float sl = TH * (k == 0 ? 0.08 : k == 1 ? 0.18 : 0.42);
            vec3 q = p + to_sun * (s0 + 0.5 * sl);
            float hq = (q.y - cl.z) / TH;
            if (hq < 1.0 && hq > 0.0) od += cloud_at(q, hq, cl, cl2, 2) * sl;
            s0 += sl;
        }
        od *= S;
        float lit = exp(-od) + 0.42 * exp(-0.28 * od) + 0.16 * exp(-0.07 * od);      // once scattered, and the two wider orders that keep a cloud white instead of black
        lit *= 1.0 - 0.55 * exp(-de * 7.0 - h * 3.0);                    // (the thin rim has little to scatter with: soft dark edges on the sunlit side)
        vec3 L = sun * (0.36 * ph * lit) + amb * (0.45 + 0.75 * h);
        float a = 1.0 - exp(-S * de * dt);
        col += L * (T * a); T *= 1.0 - a;
        if (T < 0.03) { T = 0.0; break; }
    }
    // far away the haze takes them: they fade into the sky behind
    float f = exp(-t0 / 16000.0) * smoothstep(0.012, 0.05, d.y);
    return vec4(col * f, mix(1.0, T, f));
}
