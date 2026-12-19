// lightlist.c: the frame's lights (a growable list, 3rd/vector.h) and the lighting uniform block. Culling, clusters, probes and
// shadow pages are what grows around this next.
#include "common.h"

void lt_list_clear(LtList *l) { vec_clear(l->v); }
void lt_list_add(LtList *l, LtLight light) { vec_push(l->v, light); }
void lt_list_free(LtList *l) { vec_free(l->v); }

// a light's kind over time: the factor on its intensity (1 for a steady light). The noise is a smooth value noise of the time, two octaves, a different one for each light
static float lt_noise(float x, int seed) {
    float f = floorf(x), t = x - f;
    uint32_t a = (uint32_t)(int)f * 747796405u + (uint32_t)seed * 2891336453u, b = a + 747796405u;
    a = (a ^ (a >> 15)) * 2246822519u; a ^= a >> 13; b = (b ^ (b >> 15)) * 2246822519u; b ^= b >> 13;
    float u = t * t * (3.0f - 2.0f * t);
    return ((float)(a & 0xffff) * (1.0f - u) + (float)(b & 0xffff) * u) / 65535.0f;
}
static float lt_mode_factor(const LtLight *L, float time, int idx) {
    float d = L->depth < 0.0f ? 0.0f : L->depth > 1.0f ? 1.0f : L->depth, rate = L->rate > 0.0f ? L->rate : 1.0f;
    if (L->mode == 1) { float n = 0.65f * lt_noise(time * rate, idx + 1) + 0.35f * lt_noise(time * rate * 2.7f + 11.0f, idx + 7); return 1.0f + d * (n - 0.5f) * 2.0f; }
    if (L->mode == 2) return 1.0f - d * 0.5f * (1.0f + sinf(time * rate * 6.2831853f));
    if (L->mode == 3) return fmodf(time * rate, 1.0f) < 0.5f ? 1.0f : 1.0f - d;
    return 1.0f;
}

void lt_frame_fill(LtFrame *o, const float sun_dir[3], const float sun_rgb[3], const float ambient[3], const LtList *l, const FramePlan *plan, float time) {
    memset(o, 0, sizeof *o);
    float len = sqrtf(sun_dir[0] * sun_dir[0] + sun_dir[1] * sun_dir[1] + sun_dir[2] * sun_dir[2]);
    if (len < 1e-6f) len = 1.0f;
    for (int i = 0; i < 3; i++) {
        o->sun_dir[i] = sun_dir[i] / len;
        o->sun_rgb[i] = sun_rgb[i];
        o->ambient_rgb[i] = ambient[i];
    }
    int n = vec_len(l->v);
    o->counts[0] = n > LT_MAX_LIGHTS ? LT_MAX_LIGHTS : n;
    for (int i = 0; i < o->counts[0]; i++) {
        const LtLight *L = &l->v[i];
        o->light_pos[i][0] = L->pos[0]; o->light_pos[i][1] = L->pos[1]; o->light_pos[i][2] = L->pos[2]; o->light_pos[i][3] = L->radius;
        float kf = lt_mode_factor(L, time, i);
        for (int c = 0; c < 3; c++) o->light_rgb[i][c] = L->rgb[c] * L->intensity * kf;
        if (L->size[0] > 0.0f && L->size[1] > 0.0f) {                      // an area light: a rectangle that faces dir (no cone)
            float al = sqrtf(L->dir[0] * L->dir[0] + L->dir[1] * L->dir[1] + L->dir[2] * L->dir[2]);
            if (al < 1e-6f) al = 1.0f;
            for (int c = 0; c < 3; c++) o->light_dir[i][c] = L->dir[c] / al;
            o->light_dir[i][3] = -1.0f;
            o->light_area[i][0] = 0.5f * L->size[0]; o->light_area[i][1] = 0.5f * L->size[1]; o->light_area[i][2] = 1.0f; o->light_area[i][3] = 0.0f;
            continue;
        }
        o->light_area[i][0] = o->light_area[i][1] = o->light_area[i][2] = o->light_area[i][3] = 0.0f;
        float dl = sqrtf(L->dir[0] * L->dir[0] + L->dir[1] * L->dir[1] + L->dir[2] * L->dir[2]);
        if (L->cone_deg > 0.0f && dl > 1e-6f) {
            for (int c = 0; c < 3; c++) o->light_dir[i][c] = L->dir[c] / dl;
            o->light_dir[i][3] = cosf(L->cone_deg * 0.0174532925f);
        } else { o->light_dir[i][0] = o->light_dir[i][1] = o->light_dir[i][2] = 0.0f; o->light_dir[i][3] = -1.0f; }
    }
    o->counts[1] = 0;                                                   // (the wind: gpu.c)
    o->counts[3] = plan && plan->detail_taps < 2 ? 1 : 0;             // 1: one detail tap per layer
}

// ---- the physical sky (shaders/air.glsl has the words and the same function for the GPU)
static const float LT_AIR_R[3] = { 0.046f, 0.108f, 0.265f }, LT_AIR_O[3] = { 0.012f, 0.036f, 0.002f };
static const float LT_NIGHT[3] = { 0.0009f, 0.0018f, 0.0036f };
static float lt_air_mass(float y) { if (y < 0.0f) y = 0.0f; return 1.0f / (y + 0.025f * expf(-11.0f * y)); }
static float lt_air_sun_mass(float y) { return y >= 0.0f ? lt_air_mass(y) : 40.0f * (1.0f - y * 14.0f); }
void lt_air(const float d[3], const float to_sun[3], const float a0[4], const float a1[4], float out[3]) {
    float mv = lt_air_mass(d[1]), ms = lt_air_sun_mass(to_sun[1]), mu = d[0] * to_sun[0] + d[1] * to_sun[1] + d[2] * to_sun[2];
    const float g = 0.76f;
    float pr = 0.75f * (1.0f + mu * mu), pm = (1.0f - g * g) / powf(1.0f + g * g - 2.0f * g * mu, 1.5f), dm = mv - ms, mo = ms < 14.0f ? ms : 14.0f;
    for (int c = 0; c < 3; c++) {
        float ts = LT_AIR_R[c] * pr + a0[3] * 0.9f * pm, t = LT_AIR_R[c] + a0[3] * 1.05f;
        float f = fabsf(dm) < 0.02f ? mv * expf(-t * ms) : mv * (expf(-t * ms) - expf(-t * mv)) / (t * dm);
        out[c] = a0[c] * 0.25f * ts * f * expf(-LT_AIR_O[c] * mo) + a1[c] * (1.0f - expf(-t * mv));
    }
}
void lt_air_frame(LtFrame *o, const float sun_space[3], float haze, float coverage) {
    const float to_sun[3] = { -o->sun_dir[0], -o->sun_dir[1], -o->sun_dir[2] };
    float y = to_sun[1], ms = lt_air_sun_mass(y), up = y > 0.0f ? y : 0.0f, on = (y + 0.012f) / 0.042f, cs = (coverage - 0.7f) / 0.3f, avg[3] = { 0, 0, 0 }, w = 0.0f;
    on = on < 0.0f ? 0.0f : on > 1.0f ? 1.0f : on; on = on * on * (3.0f - 2.0f * on);
    cs = cs < 0.0f ? 0.0f : cs > 1.0f ? 1.0f : cs;                        // (a closed cover takes most of the sun itself, not only in its shadows)
    for (int c = 0; c < 3; c++) {
        o->air0[c] = sun_space[c]; o->air1[c] = 0.0f;
        o->sun_rgb[c] = sun_space[c] * expf(-(LT_AIR_R[c] + haze * 1.05f) * ms - LT_AIR_O[c] * ms) * on * (1.0f - 0.8f * cs);
    }
    o->air0[3] = haze; o->air1[3] = 1.0f;
    for (int i = 0; i < 6; i++) for (int j = 0; j < 12; j++) {            // the sky's mean light on level ground (over pi)
        float h = ((float)i + 0.5f) / 6.0f, r = sqrtf(1.0f - h), a = ((float)j + 0.5f) / 12.0f * 6.2831853f, e[3], d[3] = { r * cosf(a), sqrtf(h), r * sinf(a) };
        lt_air(d, to_sun, o->air0, o->air1, e);
        for (int c = 0; c < 3; c++) avg[c] += e[c];
        w += 1.0f;
    }
    const float *night = LT_NIGHT;          // (starlight and a little moon: never quite black)
    float share = (coverage - 0.10f) / 0.85f;
    share = share < 0.0f ? 0.0f : share > 1.0f ? 1.0f : share; share *= 0.85f;
    o->sh[2][3] = share;
    for (int c = 0; c < 3; c++) avg[c] /= w;
    for (int c = 0; c < 3; c++) {
        o->air1[c] = 0.55f * avg[c] + 0.35f * 0.18f * (o->sun_rgb[c] * up + avg[c]) + night[c];
        float sky = avg[c] + 0.35f * o->air1[c];
        float cl = 0.30f * sun_space[c] * expf(-(LT_AIR_R[c] + haze) * ms) * up * on + 0.9f * (avg[0] + avg[1] + avg[2]) / 3.0f + night[c];      // a cloud from below: sunlight that found its way through, and the sky around it, grey
        o->sh[3 + c][3] = cl;
        o->ambient_rgb[c] = (sky + (cl - sky) * share) / 1.6f;
    }
}

// the dusk that is still in the air when the moon has taken over as the light (src/gpu.c r__night): the mean light of the sky that this sun would make, times k, added as light from everywhere
void lt_air_dusk(LtFrame *o, const float to_sun[3], const float sun_space[3], float k) {
    LtFrame t = *o;
    for (int c = 0; c < 3; c++) t.sun_dir[c] = -to_sun[c];
    lt_air_frame(&t, sun_space, o->air0[3], 0.0f);
    float all[3] = { 0, 0, 0 }, one[3] = { 0, 0, 0 };
    const float z[4] = { 0, 0, 0, o->air0[3] }, w1[4] = { 1, 1, 1, 1 };
    for (int i = 0; i < 6; i++) for (int j = 0; j < 12; j++) {
        float h = ((float)i + 0.5f) / 6.0f, r = sqrtf(1.0f - h), a = ((float)j + 0.5f) / 12.0f * 6.2831853f, e[3], d[3] = { r * cosf(a), sqrtf(h), r * sinf(a) };
        lt_air(d, to_sun, t.air0, t.air1, e); for (int c = 0; c < 3; c++) all[c] += e[c];
        lt_air(d, to_sun, z, w1, e); for (int c = 0; c < 3; c++) one[c] += e[c];
    }
    for (int c = 0; c < 3; c++) { o->air1[c] += k * (all[c] / one[c] - LT_NIGHT[c]); o->ambient_rgb[c] += k * fmaxf(t.ambient_rgb[c] - 0.35f * LT_NIGHT[c] / 1.6f, 0.0f); o->sh[3 + c][3] += k * t.sh[3 + c][3]; }
}

void lt_env(const LtFrame *o, const float d[3], float out[3]) {
    const float up_sun = -o->sun_dir[1] > 0.0f ? -o->sun_dir[1] : 0.0f;
    static const float gt[3] = { 0.9f, 1.0f, 0.75f };
    if (d[1] < 0.0f) { for (int c = 0; c < 3; c++) out[c] = (o->ambient_rgb[c] * 0.5f + o->sun_rgb[c] * 0.06f * up_sun) * gt[c]; return; }
    const float to_sun[3] = { -o->sun_dir[0], -o->sun_dir[1], -o->sun_dir[2] };
    if (o->air1[3] > 0.5f) {
        lt_air(d, to_sun, o->air0, o->air1, out);
        for (int c = 0; c < 3; c++) out[c] += (o->sh[3 + c][3] - out[c]) * o->sh[2][3];
        return;
    }
    float zp = o->sky_zenith[3] > 0.01f ? o->sky_zenith[3] : 0.5f, k = powf(d[1], zp), a = d[0] * to_sun[0] + d[1] * to_sun[1] + d[2] * to_sun[2];
    float g = a > 0.0f ? o->sky_glow[0] * powf(a, o->sky_glow[1]) * (1.0f - 0.5f * d[1]) * 0.5f : 0.0f;
    for (int c = 0; c < 3; c++) out[c] = (o->sky_horizon[c] + (o->sky_zenith[c] - o->sky_horizon[c]) * k) * o->sh[0][3] + o->sun_rgb[c] * g;
}

// the sky as light, projected on spherical harmonics (band 2, 9 coefficients) and convolved with the cosine lobe: what an upward, sideways or downward surface gets from the whole sky.
// The environment is lt_env: the physical sky and its clouds, or the painted gradient (the look's horizon to zenith) scaled so that its brightness matches the old flat ambient (1.6 x ambient above), a share of the sun's glow, and a
// ground below the horizon (the ambient's half, plus a little of the sun's light bounced, greener). It is redone every frame (512 samples: nothing), so a moving sun, a new look
// and the day curve all show without a flag
void lt_sky_sh(LtFrame *o) {
    const int NT = 16, NP = 32;
    const float PI_ = 3.14159265f;
    float hor[3], zen[3], zp = o->sky_zenith[3] > 0.01f ? o->sky_zenith[3] : 0.5f, k = o->ambient_rgb[3] > 0.0f ? o->ambient_rgb[3] : 1.0f;
    for (int c = 0; c < 3; c++) { hor[c] = o->sky_horizon[c]; zen[c] = o->sky_zenith[c]; }
    // the gradient's brightness (cosine weighted over the upper hemisphere) against the old flat sky
    float num = 0.0f, den = 0.0f;
    for (int i = 0; i < NT; i++) {
        float th = (i + 0.5f) / (float)NT * 0.5f * PI_, h = cosf(th), w = cosf(th) * sinf(th);
        float lum = 0.0f;
        for (int c = 0; c < 3; c++) { float v = (hor[c] + (zen[c] - hor[c]) * powf(h, zp)) * k; lum += v * (c == 1 ? 0.7152f : c == 0 ? 0.2126f : 0.0722f); }
        num += lum * w; den += w;
    }
    float grad_lum = den > 0.0f ? num / den : 1.0f, flat_lum = (o->ambient_rgb[0] * 0.2126f + o->ambient_rgb[1] * 0.7152f + o->ambient_rgb[2] * 0.0722f) * 1.6f;
    float scale = grad_lum > 1e-6f ? flat_lum / grad_lum : 1.0f;
    o->sh[0][3] = k * scale;                                              // (the painted sky only: the physical one is light as it is)
    float L[9][3];
    memset(L, 0, sizeof L);
    const float dth = PI_ / (float)NT, dph = 2.0f * PI_ / (float)NP;
    for (int i = 0; i < NT; i++) {
        float th = (i + 0.5f) * dth, y = cosf(th), sy = sinf(th);              // y is up
        for (int j = 0; j < NP; j++) {
            float ph = (j + 0.5f) * dph, x = sy * cosf(ph), z = sy * sinf(ph);
            float e[3], dir[3] = { x, y, z };
            lt_env(o, dir, e);
            float wgt = sy * dth * dph;
            float b[9] = { 1.0f, y, z, x, x * y, y * z, 3.0f * z * z - 1.0f, x * z, x * x - y * y };
            static const float Y[9] = { 0.282095f, 0.488603f, 0.488603f, 0.488603f, 1.092548f, 1.092548f, 0.315392f, 1.092548f, 0.546274f };
            for (int m = 0; m < 9; m++) for (int c = 0; c < 3; c++) L[m][c] += e[c] * (Y[m] * b[m]) * wgt;
        }
    }
    // the coefficients come out in the basis of the monomials above: Y[m] is already in L, and the cosine lobe's band factors (1, 2/3, 1/4) times the Y constant go in here
    static const float Y2[9] = { 0.282095f, 0.488603f, 0.488603f, 0.488603f, 1.092548f, 1.092548f, 0.315392f, 1.092548f, 0.546274f };
    static const float A[9] = { 1.0f, 2.0f / 3.0f, 2.0f / 3.0f, 2.0f / 3.0f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f };
    for (int m = 0; m < 9; m++) for (int c = 0; c < 3; c++) o->sh[m][c] = L[m][c] * A[m] * Y2[m];
}
