// the sea's waves, shared by the vertex stage (the geometry) and the pixel stage (the normal and the foam): five Gerstner waves around the wind's direction.
// A Gerstner wave moves points in a circle, so crests get sharp and troughs wide; where the crests are steep enough the surface folds (the Jacobian of the horizontal move goes toward 0): that is where foam forms.
struct Waves {
    vec3 d;                 // the displacement of the point
    vec2 g;                 // the slope's xz parts (the normal is (-g.x, 1 - sy, -g.y))
    float sy;
    float jac;              // the sum of the waves' steepness times cos: the surface folds as it nears 1
    float h;                // -1 (trough) .. 1 (crest), the height without the units
};
Waves waves(vec2 p, float t, float w, vec2 d0, float dist) {
    const float WL[5] = float[5](60.0, 27.0, 12.0, 5.5, 2.5);
    const float WT[5] = float[5](0.0, 0.5, -0.65, 1.1, -1.3);
    float ww = clamp(w, 0.0, 2.5);
    float sc = 0.7 + 0.8 * ww;                                  // the bigger the sea the longer the waves
    vec2 dp = vec2(-d0.y, d0.x);
    Waves r;
    r.d = vec3(0.0); r.g = vec2(0.0); r.sy = 0.0; r.jac = 0.0; r.h = 0.0;
    float asum = 0.0;
    for (int i = 0; i < 5; i++) {
        float lam = WL[i] * sc, k = 6.2831853 / lam;
        float A = lam * 0.014 * ww * (1.0 - smoothstep(lam * 3.0, lam * 16.0, dist));
        vec2 dir = d0 * cos(WT[i]) + dp * sin(WT[i]);
        float ph = dot(p, dir) * k - t * sqrt(9.81 * k) + float(i) * 1.7;
        float c = cos(ph), s = sin(ph);
        r.d += vec3(dir.x * A * c, A * s, dir.y * A * c);        // (the steepness factor is 1: the wave height sets how sharp it is)
        r.g += dir * (k * A * c);
        r.sy += k * A * s;
        r.jac += k * A * c;
        r.h += A * s; asum += A;
    }
    r.h /= max(asum, 1e-3);
    return r;
}
