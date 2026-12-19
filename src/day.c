// day.c: time that runs by itself (part of demo.c): the hour, the date, the moon, and a weather that changes with them. Everything follows from the time since the start, which is always the same one
// (half past nine on a day in July): a run of the program can be repeated. A ticket keeps it still, but for its own `pass HOURS`.
#define DAY_YEAR 365.0f
typedef struct Day {
    float hour, date, speed;                            // date: days since 1 January; speed: hours of the game in an hour
    double total;                                       // hours since the start
    float az_off;                                       // the light may have been set by hand from where no sun of this place stands: it drifts back to its course over some hours
    float set_az, set_el; uint64_t at;                  // the sun as it was last given to the renderer, and when
    bool own;                                           // the weather changes by itself (else: what was clicked stays)
    r_weather w; float wind, clouds; bool begun;        // the state it is in
} Day;
static Day dy = { .hour = 9.5f, .date = 190.0f, .speed = 1.0f, .own = true };
static float dy_sm(float a, float b, float x) { x = (x - a) / (b - a); x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; return x * x * (3.0f - 2.0f * x); }
static float dy_h(uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return (float)(x & 0xffffffu) / 16777216.0f; }
static float dy_noise(double t, uint32_t s) { const double i = floor(t); const float f = (float)(t - i), u = f * f * (3.0f - 2.0f * f); const uint32_t k = (uint32_t)(int64_t)i * 2654435761u + s * 7919u; const uint32_t k1 = (uint32_t)((int64_t)i + 1) * 2654435761u + s * 7919u; return dy_h(k) + (dy_h(k1) - dy_h(k)) * u; }
static float dy_decl(float date) { return 23.44f * 0.0174532925f * sinf(6.2831853f * (date - 80.0f) / DAY_YEAR); }
static void dy_sun(float hour, float date, float *az, float *el) {      // the sun at 47 degrees north. az: 0 in the south, 90 in the east
    const float d = dy_decl(date), h = (hour - 12.0f) * 0.261799388f, la = 0.8203f, e = -cosf(d) * sinf(h), s = sinf(la) * cosf(d) * cosf(h) - cosf(la) * sinf(d), y = sinf(la) * sinf(d) + cosf(la) * cosf(d) * cosf(h);
    *az = atan2f(e, s) * 57.2957795f; if (*az < 0.0f) *az += 360.0f;
    *el = asinf(y < -1.0f ? -1.0f : y > 1.0f ? 1.0f : y) * 57.2957795f;
}
static float dy_hour_of(float date, float want, bool evening) {      // the hour when the sun stands that high, before noon or after
    float lo = 0.0f, hi = 12.0f, az, el;
    for (int i = 0; i < 24; i++) { const float m = 0.5f * (lo + hi); dy_sun(m, date, &az, &el); if (el < want) lo = m; else hi = m; }
    return evening ? 24.0f - hi : hi;
}
static int dy_season(float date) { return date < 60.0f || date >= 335.0f ? 3 : date < 152.0f ? 0 : date < 244.0f ? 1 : 2; }
static const float DY_MID[4] = { 97.0f, 190.0f, 288.0f, 16.0f };      // the day that each season's word stands for
// what the year does: the leaves turn from the end of September, fall in November, the blossom comes in April
static void dy_leaves(float d, float *autumn, float *bare, float *bloom) {
    *autumn = d > 200.0f ? dy_sm(258.0f, 286.0f, d) : 1.0f - dy_sm(52.0f, 72.0f, d);
    *bare = d > 200.0f ? dy_sm(300.0f, 334.0f, d) : 1.0f - dy_sm(74.0f, 94.0f, d);
    *bloom = dy_sm(82.0f, 95.0f, d) * (1.0f - dy_sm(122.0f, 142.0f, d));
}
static float dy_warm(double total, float hour, float date) { return 9.0f + 11.0f * sinf(6.2831853f * (date - 111.0f) / DAY_YEAR) + 4.5f * cosf(0.261799f * (hour - 15.0f)) + 7.0f * (dy_noise(total / 53.0, 5u) - 0.5f); }      // degrees
// the light was set by hand: which hour is it now, and how far is that sun from its course
static void dy_from_sun(float az, float el, bool evening) { float a, e; dy.hour = dy_hour_of(dy.date, el, evening); dy_sun(dy.hour, dy.date, &a, &e); a = az - a; dy.az_off = a - 360.0f * floorf(a / 360.0f + 0.5f); dy.set_az = az; dy.set_el = el; }
// h hours pass. dt: seconds of the watch (nothing jumps, however fast the hours go)
static void dy_pass(R *r, float h, float dt) {
    if (!dy.begun) { dy.w = *r_get_weather(r); dy.wind = r_get_veg(r)->wind_strength; dy.clouds = r_get_clouds(r)->coverage; dy.begun = true; }
    dy.total += (double)h; dy.hour += h; while (dy.hour >= 24.0f) { dy.hour -= 24.0f; dy.date += 1.0f; if (dy.date >= DAY_YEAR) dy.date -= DAY_YEAR; }
    dy.az_off *= expf(-h / 3.0f);
    { r_night n = *r_get_night(r); if (h > 0.0f) { n.day = fmodf(n.day + h / 24.0f, 29.53f); if (fabsf(n.day - r_get_night(r)->day) > 0.0f) r_set_night(r, &n); } }
    r_weather *w = &dy.w; const float k = 1.0f - expf(-fmaxf(h / 0.2f, dt * 0.5f)); float az, el; dy_sun(dy.hour, dy.date, &az, &el);
    float lv[3]; dy_leaves(dy.date + dy.hour / 24.0f, &lv[0], &lv[1], &lv[2]); w->autumn += (lv[0] - w->autumn) * k; w->bare += (lv[1] - w->bare) * k; w->bloom += (lv[2] - w->bloom) * k;
    if (!dy.own) return;
    const double T = dy.total; const float in = dy_sm(0.0f, 4.0f, (float)T), warm = dy_warm(T, dy.hour, dy.date), press = (0.62f * dy_noise(T / 17.0, 1u) + 0.38f * dy_noise(T / 6.0, 2u)) * in + 0.40f * (1.0f - in);
    const float storm = dy_sm(0.62f, 0.82f, press), fall = dy_sm(0.56f, 0.76f, press), rain = fall * dy_sm(0.0f, 2.0f, warm), snow = fall * (1.0f - dy_sm(0.0f, 2.0f, warm)), clear = 1.0f - dy_sm(0.38f, 0.56f, press);
    const float dawn = dy_sm(-9.0f, -1.0f, el) * (1.0f - dy_sm(9.0f, 22.0f, el)) * (dy.hour < 12.0f ? 1.0f : 0.0f) * in, still = 1.0f - dy_sm(0.35f, 0.6f, dy_noise(T / 9.0, 3u));
    #define TO(F, V) F += ((V) - F) * k
    TO(w->rain, rain); TO(w->snow, 0.6f * snow); TO(dy.wind, 0.6f * (1.0f - in) + in * (0.15f + 0.85f * dy_noise(T / 9.0, 3u) + 1.2f * storm)); TO(dy.clouds, 0.38f * (1.0f - in) + in * (0.22f + 0.50f * dy_sm(0.35f, 0.62f, press)));
    TO(w->fog, 0.85f * dawn * clear * still * dy_sm(0.35f, 0.6f, dy_noise(floor(T / 24.0) + 0.5, 4u) + 0.35f * w->wet)); TO(w->torn, 0.85f); TO(w->fog_top, 9.0f);
    TO(w->dew, dawn * clear * dy_sm(1.0f, 3.0f, warm)); TO(w->frost, dawn * clear * (1.0f - dy_sm(-0.5f, 1.5f, warm))); TO(w->rainbow, dy_sm(0.02f, 0.10f, w->rain) * (1.0f - dy_sm(0.35f, 0.7f, w->rain)));
    #undef TO
    // what lasts: puddles dry in the wind and the sun, snow stays until it is warm, ice grows in a long frost
    #define ADD(F, V) F = fminf(fmaxf(F + (V) * h, 0.0f), 1.0f)
    ADD(w->wet, 1.8f * w->rain + 0.10f * dy_sm(0.0f, 3.0f, warm) * dy_sm(0.05f, 0.3f, w->lying) - (0.05f + 0.10f * dy_sm(0.0f, 40.0f, el) + 0.05f * dy.wind) * dy_sm(-1.0f, 12.0f, warm) * (1.0f - fall));
    ADD(w->lying, 0.45f * w->snow - 0.018f * fmaxf(warm - 1.0f, 0.0f) - 0.10f * w->rain); ADD(w->ice, -0.008f * (warm - 0.5f) * (warm > 0.5f ? 1.6f : 1.0f));
    #undef ADD
}
static void dy_put_sun(R *r, float *sun_az, bool now) {
    float az, el; dy_sun(dy.hour, dy.date, &az, &el); az += dy.az_off; float d = az - dy.set_az; d -= 360.0f * floorf(d / 360.0f + 0.5f);      // (a moved sun paints the ground's shadows and the probes anew: when it has gone a tenth of a degree, ten times a second at most)
    if (now || (hypotf(d * cosf(el * 0.0174533f), el - dy.set_el) > 0.12f && SDL_GetTicks() > dy.at + 100)) { r_set_sun(r, az, el); if (sun_az) *sun_az = az; dy.set_az = az; dy.set_el = el; dy.at = SDL_GetTicks(); r_night n = *r_get_night(r); if (el < 0.0f && !n.on) { n.on = true; r_set_night(r, &n); } }
}
static void dy_show_sun(R *r, float *sun_az) { dy_put_sun(r, sun_az, false); }
// hands it to the renderer, where it has changed enough to be seen
static void dy_show(R *r, float *sun_az, bool now) {
    const float *a = (const float *)&dy.w, *b = (const float *)r_get_weather(r); bool other = false; for (size_t i = 0; i < sizeof(r_weather) / sizeof(float); i++) other |= fabsf(a[i] - b[i]) > 0.004f;
    if (other) r_set_weather(r, &dy.w);
    if (dy.own) {
        const float waves = 0.10f + 0.62f * fminf(dy.wind, 2.4f);
        if (fabsf(r_get_veg(r)->wind_strength - dy.wind) > 0.01f) { r_veg v = *r_get_veg(r); v.wind_strength = dy.wind; r_set_veg(r, &v); if (dy.total > 0.0) { r_water q = *r_get_water(r); q.waves = q.waves + (waves - q.waves) * 0.2f; r_set_water(r, &q); } }
        if (fabsf(r_get_clouds(r)->coverage - dy.clouds) > 0.003f) { r_clouds c = *r_get_clouds(r); c.coverage = dy.clouds; r_set_clouds(r, &c); }
    }
    { const float tide = 0.36f * sinf((float)(6.283185307 * fmod(dy.total / 12.42, 1.0))); if (fabsf(tide - r_get_water(r)->tide) > 0.004f) { r_water q = *r_get_water(r); q.tide = tide; r_set_water(r, &q); } }      // (high water twice a day; at the start it is half way and rising)
    dy_put_sun(r, sun_az, now);
}
