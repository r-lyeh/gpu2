// ui.c: a few words in the corner of the window that can be clicked: season, weather, wind, hour, place, quality (part of demo.c). They are there from the start, whenever the mouse is free;
// Esc turns them off and on. SDL's own small font on a surface, handed to the renderer as a picture (r_set_overlay): it is not in the screenshots.
enum { UI_SEASON, UI_WEATHER, UI_WIND, UI_TIME, UI_PLACE, UI_WATER, UI_FIRE, UI_PEOPLE, UI_RUINS, UI_CASTLES, UI_QUALITY, UI_WOODS, UI_ROWS };
static const struct { const char *name; const char *item[16]; } UI[UI_ROWS] = {
    { "season",  { "spring", "summer", "autumn", "winter" } },
    { "weather", { "dry", "rainbow", "rain", "fog", "mist", "dew", "frost", "snow", "changing" } },
    { "wind",    { "calm", "breeze", "strong", "storm" } },
    { "time",    { "dawn", "day", "sunset", "night" } },
    { "place",   { "box", "glade", "cliff", "forest", "oldwood", "vista" } },
    { "water",   { "beach", "lake", "stream", "falls", "tarn", "pond", "mudpond", "peat", "dunes", "arch", "dive", "kelp" } },
    { "deep",    { "cave", "hall", "deepmouth", "deephall", "skylight", "deephall2", "volcano", "crater", "lava", "springs", "geyser" } },      // (what is under the ground, or comes out of it)
    { "people",  { "farm", "corn", "hamlet", "bridge", "jetty" } },      // (places too: what they have built)
    { "ruins",   { "castle", "abbey", "tower", "chapel", "pillars", "corner", "cottage", "croft", "stones" } },
    { "castles", { "fort", "bailey", "fortress", "fort2", "lighthouse" } },
    { "quality", { "auto", "1", "3", "5", "7", "9" } },
    { "woods",   { "flat light", "leaf map" } },
};
// and sliders under them, dragged with the mouse. The hour moves the sun over the sky of the middle of Europe (as high as the season has it), the moon by its age
enum { UI_DRY, UI_RAINBOW, UI_RAIN, UI_FOG, UI_MIST, UI_DEW, UI_FROST, UI_SNOW, UI_CHANGING };                 // the words of the weather's row, from dry to white
enum { UI_S_SPEED, UI_S_HOUR, UI_S_DATE, UI_S_MOON, UI_S_MIST, UI_S_HEIGHT, UI_S_TORN, UI_S_RANGE,
#if GPU2_SOUND
    UI_S_SOUND,
#endif
    UI_SLIDERS };
static const struct { const char *name; float lo, hi; } UIS[UI_SLIDERS] = { { "speed", 0.0f, 1.0f }, { "hour", 0.0f, 24.0f }, { "date", 0.0f, 364.0f }, { "moon", 0.0f, 29.5f }, { "mist", 0.0f, 1.0f }, { "height", 0.0f, 30.0f }, { "torn", 0.0f, 1.0f }, { "range", 43.0f, 187.0f },
#if GPU2_SOUND
    { "sound", 0.0f, 1.0f },
#endif
};
#define UI_TRACK 24                                     // columns
#define UI_LINES (UI_ROWS + UI_SLIDERS)
#define UI_LABEL 8                                      // the columns before the first link
#define UI_COLS 84
#define UI_GAP 1.5f                                     // between two links
typedef struct UiSky { r_weather w; float wind, waves, clouds; } UiSky;      // what fades over a few seconds after a click
typedef struct Ui {
    SDL_Surface *s; SDL_Renderer *sr;
    int now[UI_ROWS], hot_r, hot_i, scale, drawn;       // now: the word that is on in each row (-1: none); hot: the one under the mouse
    float alpha; bool off;
    vec3 at;                                            // where the last place put the camera
    float x, y;                                         // the mouse, in the window's pixels
    int drag; bool cust;                                // the slider held by the mouse (-1: none); the mist was set by hand
    UiSky from, to; float t;                            // t < 1: on the way from one to the other
} Ui;

static void ui_init(Ui *u) {
    memset(u, 0, sizeof *u);
    u->now[UI_SEASON] = 1; u->now[UI_WIND] = 1; u->now[UI_TIME] = 1; u->now[UI_PLACE] = u->now[UI_WATER] = u->now[UI_FIRE] = u->now[UI_PEOPLE] = u->now[UI_RUINS] = u->now[UI_CASTLES] = -1;
    u->hot_r = -1; u->t = 1.0f; u->drawn = -1; u->drag = -1; u->now[UI_WEATHER] = UI_CHANGING;
}
static void ui_free(Ui *u) { if (u->sr) SDL_DestroyRenderer(u->sr); if (u->s) SDL_DestroySurface(u->s); u->sr = NULL; u->s = NULL; }
static bool ui_goes(int row) { return row >= UI_PLACE && row <= UI_CASTLES; }      // (the rows whose words are places)
static bool ui_has(int row, int i, const Anchor *an, int nan_) {      // (a world without that place does not offer it)
    if (!ui_goes(row)) return true;
    for (int k = 0; k < nan_; k++) if (!strcmp(an[k].name, UI[row].item[i])) return true;
    return false;
}
static UiSky ui_sky(const R *r) { UiSky s = { *r_get_weather(r), r_get_veg(r)->wind_strength, r_get_water(r)->waves, r_get_clouds(r)->coverage }; return s; }
#if GPU2_SOUND
#define UI_SOUND(s) (s) == UI_S_SOUND ? snd_user :
#else
#define UI_SOUND(s)
#endif
// time goes on: the hour, the date, the leaves and, unless a weather was asked for, the weather
static void ui_time(Ui *u, R *r, float dt, float *sun_az) {
    if (u->t < 1.0f) { dy_show_sun(r, sun_az); return; }
    dy_pass(r, dy.speed * dt / 3600.0f, dt); dy_show(r, sun_az, false); if (dy.speed > 0.0f) { const int s = dy_season(dy.date); if (s != u->now[UI_SEASON]) { u->now[UI_SEASON] = s; u->drawn = -1; } if (dy.speed > 30.0f && u->now[UI_TIME] >= 0) { u->now[UI_TIME] = -1; u->drawn = -1; } if (dy.own && dy.total > 0.5 && u->now[UI_WIND] >= 0) { u->now[UI_WIND] = -1; u->drawn = -1; } }
}
static float ui_value(const Ui *u, const R *r, int s) { const r_weather *w = r_get_weather(r); return s == UI_S_SPEED ? (dy.speed <= 0.0f ? 0.0f : (log10f(dy.speed) + 1.0f) / 4.5563f) : s == UI_S_DATE ? dy.date : s == UI_S_HOUR ? dy.hour : s == UI_S_MOON ? r_get_night(r)->day : s == UI_S_MIST ? w->fog : s == UI_S_HEIGHT ? w->fog_top : s == UI_S_RANGE ? r_get_range(r) : UI_SOUND(s) w->torn; }
static void ui_slide(Ui *u, R *r, int s, float v) {
    v = v < UIS[s].lo ? UIS[s].lo : v > UIS[s].hi ? UIS[s].hi : v; u->drawn = -1;
    if (s == UI_S_SPEED) { const float e = v * 4.5563f - 1.0f; dy.speed = v < 0.03f ? 0.0f : fabsf(e) < 0.08f ? 1.0f : powf(10.0f, e); return; }      // (0: it stands still; x0.1 to x3600, an hour a second)
    if (s == UI_S_HOUR) { dy.hour = fminf(v, 23.99f); dy.az_off = 0.0f; u->now[UI_TIME] = -1; return; }
    if (s == UI_S_DATE) { dy.date = floorf(v); u->now[UI_SEASON] = dy_season(v); return; }
#if GPU2_SOUND
    if (s == UI_S_SOUND) { snd_user = v; return; }
#endif
    if (s == UI_S_RANGE) { r_set_range(r, v); return; }      // (how far the full detail goes)
    if (s == UI_S_MOON) { r_night n = *r_get_night(r); n.on = true; n.day = v; r_set_night(r, &n); return; }
    r_weather w = *r_get_weather(r); float *o[3] = { &w.fog, &w.fog_top, &w.torn }, *a[3] = { &u->from.w.fog, &u->from.w.fog_top, &u->from.w.torn }, *b[3] = { &u->to.w.fog, &u->to.w.fog_top, &u->to.w.torn };
    *o[s - UI_S_MIST] = *a[s - UI_S_MIST] = *b[s - UI_S_MIST] = v; u->cust = true; dy.w.fog = w.fog; dy.w.fog_top = w.fog_top; dy.w.torn = w.torn; r_set_weather(r, &w);
}
// what the words that are on stand for (the numbers of the readme's matrix)
static UiSky ui_want(const Ui *u, const R *r) {
    UiSky s = ui_sky(r);
    r_weather w = { 0 };
    const int se = u->now[UI_SEASON], we = u->now[UI_WEATHER], wi = u->now[UI_WIND];
    w.fog_top = 9.0f;
    if (se == 0) w.bloom = 1.0f;
    if (se == 2) w.autumn = 1.0f;
    if (se == 3) { w.autumn = 1.0f; w.bare = 1.0f; w.ice = 1.0f; }
    if (we == UI_RAIN) { w.rain = 1.0f; w.wet = 1.0f; }
    if (we == UI_SNOW) { w.snow = 0.35f; w.lying = 1.0f; }
    if (we == UI_MIST) { w.fog = 0.8f; w.fog_top = 9.0f; w.torn = 0.9f; }      // (torn banks low on the water)
    if (we == UI_FOG) { w.fog = 0.45f; w.fog_top = 24.0f; }      // (thick, and higher than the eye)
    if (we == UI_DEW) w.dew = 1.0f;
    if (we == UI_FROST) w.frost = 1.0f;
    if (we == UI_RAINBOW) { w.rainbow = 1.0f; w.rain = 0.10f; w.wet = 0.9f; }
    if (u->cust) { w.fog = s.w.fog; w.fog_top = s.w.fog_top; w.torn = s.w.torn; }
    if (dy.own || we < 0) { r_weather q = s.w; q.autumn = w.autumn; q.bare = w.bare; q.bloom = w.bloom; if (se == 3) { q.ice = 1.0f; } else q.ice = 0.0f; if (se != 3) q.lying = 0.0f; w = q; }      // (a weather that changes by itself goes on from where it is)
    s.w = w;
    static const float WIND[4] = { 0.1f, 0.6f, 1.4f, 2.4f }, WAVES[4] = { 0.15f, 0.55f, 1.0f, 1.4f }, CLOUDS[4] = { 0.30f, 0.38f, 0.55f, 0.80f };
    if (wi >= 0) { s.wind = WIND[wi]; s.waves = WAVES[wi]; s.clouds = CLOUDS[wi]; }
    if (we == UI_RAIN || we == UI_SNOW) s.clouds = fmaxf(s.clouds, 0.62f);
    return s;
}
static void ui_step(Ui *u, R *r, float dt) {            // the way there: about three seconds
    if (u->t >= 1.0f) return;
    u->t = fminf(u->t + dt / 3.0f, 1.0f); dy.begun = false;                // (the time that runs takes up what this leaves)
    const float k = u->t * u->t * (3.0f - 2.0f * u->t);
    r_weather w; r_veg v = *r_get_veg(r); r_water wa = *r_get_water(r); r_clouds c = *r_get_clouds(r);
    const float *a = (const float *)&u->from.w, *b = (const float *)&u->to.w; float *o = (float *)&w;      // (r_weather is all floats)
    for (size_t i = 0; i < sizeof w / sizeof(float); i++) o[i] = a[i] + (b[i] - a[i]) * k;
    v.wind_strength = u->from.wind + (u->to.wind - u->from.wind) * k; wa.waves = u->from.waves + (u->to.waves - u->from.waves) * k; c.coverage = u->from.clouds + (u->to.clouds - u->from.clouds) * k;
    r_set_weather(r, &w); r_set_veg(r, &v); r_set_water(r, &wa); r_set_clouds(r, &c);
}
static bool ui_find(const Ui *u, const Anchor *an, int nan_, float x, float y, int *row, int *item) {      // the link under a point
    const float c = 8.0f * (float)u->scale, px = (x - c) / c, py = (y - c) / (c * 1.75f);
    const int ro = (int)floorf(py);
    if (ro < 0 || ro >= UI_ROWS || px < 0.0f) return false;
    float at = UI_LABEL;
    for (int i = 0; UI[ro].item[i]; i++) {
        if (!ui_has(ro, i, an, nan_)) continue;
        float n = (float)strlen(UI[ro].item[i]);
        if (px >= at - 0.5f && px < at + n + 0.5f) { *row = ro; *item = i; return true; }
        at += n + UI_GAP;
    }
    return false;
}
// a click: true if it was on a link (and then not one that captures the mouse)
static bool ui_click(Ui *u, R *r, const Anchor *an, int nan_, vec3 *pos, float *yaw, float *pitch, float *sun_az) {
    int ro, i;
    if (u->off || u->alpha < 0.2f) return false;
    { const float c = 8.0f * (float)u->scale, px = (u->x - c) / c, py = (u->y - c) / (c * 1.75f); const int s = (int)floorf(py) - UI_ROWS;
      if (s >= 0 && s < UI_SLIDERS && px >= UI_LABEL - 1.0f && px <= UI_LABEL + UI_TRACK + 1.0f) { u->drag = s; ui_slide(u, r, s, UIS[s].lo + (UIS[s].hi - UIS[s].lo) * (px - UI_LABEL) / UI_TRACK); return true; } }
    if ( !ui_find(u, an, nan_, u->x, u->y, &ro, &i)) return false;
    u->now[ro] = i; u->drawn = -1;
    if (ro == UI_WEATHER) u->cust = false;
    if (ro == UI_WEATHER && i == UI_RAINBOW) { float az, el; dy_sun(dy.hour, dy.date, &az, &el); if (el > 28.0f || el < 6.0f) { dy.hour = dy_hour_of(dy.date, 16.0f, true); dy.az_off = 0.0f; u->now[UI_TIME] = -1; } }      // (a high sun has its bow under the horizon)
    if (ro == UI_SEASON) {                                  // the light stays as it is, a sunset a sunset: it is the hour that follows, the one when the sun of this season stands that high (or comes nearest to it)
        float d[3]; r_get_sun(r, d); const float y = -d[1] / fmaxf(sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), 1e-6f);
        dy.date = DY_MID[i]; dy_from_sun(*sun_az, asinf(fmaxf(fminf(y, 1.0f), -1.0f)) * 57.2957795f, d[0] > 0.0f);      // (the sun is in the west after noon)
    }
    if (ro == UI_SEASON || ro == UI_WEATHER || ro == UI_WIND) { if (ro == UI_WEATHER) dy.own = i == UI_CHANGING; else if (ro == UI_WIND) { dy.own = false; if (u->now[UI_WEATHER] == UI_CHANGING) u->now[UI_WEATHER] = -1; } if (dy.own) u->now[UI_WIND] = -1; u->from = ui_sky(r); u->to = ui_want(u, r); u->t = 0.0f; }
    else if (ro == UI_TIME) {
        static const float SUN[4][2] = { { 80.0f, 12.0f }, { 60.0f, 40.0f }, { 298.0f, 5.0f }, { 298.0f, -22.0f } };
        r_night n = *r_get_night(r); n.on = true; n.moon_light = 3.0f; r_set_night(r, &n);
        *sun_az = SUN[i][0]; r_set_sun(r, SUN[i][0], SUN[i][1]); dy_from_sun(SUN[i][0], SUN[i][1], i > 1);
    } else if (ui_goes(ro)) {
        for (int k = 0; k < UI_ROWS; k++) if (ui_goes(k) && k != ro) u->now[k] = -1;
        for (int k = 0; k < nan_; k++) if (!strcmp(an[k].name, UI[ro].item[i])) { *pos = an[k].pos; *yaw = an[k].yaw; *pitch = an[k].pitch; break; }
        u->at = *pos;
    } else if (ro == UI_WOODS) r_set_leaf_map(r, i == 1);
    else r_set_quality(r, SDL_atoi(UI[ro].item[i]));       // ("auto" is 0)
    return true;
}
static void ui_text(SDL_Renderer *q, float o, float x, float y, const char *t, int g, int b) {      // o: the rim's width
    SDL_SetRenderDrawColor(q, 0, 0, 0, 255);            // (a dark rim: it has to be read on snow too)
    for (int k = 0; k < 4; k++) SDL_RenderDebugText(q, x + (k == 0 ? -o : k == 1 ? o : 0.0f), y + (k == 2 ? -o : k == 3 ? o : 0.0f), t);
    SDL_SetRenderDrawColor(q, (Uint8)g, (Uint8)g, (Uint8)b, 255);
    SDL_RenderDebugText(q, x, y, t);
}
// once a frame. free_: the mouse is free and nothing else (a ticket, the tour, the screenshots) holds the camera
static void ui_frame(Ui *u, R *r, SDL_Window *win, const Anchor *an, int nan_, bool free_, vec3 pos, float dt) {
    { const int q = r_get_stats(r)->quality; int k = -1; for (int i = 0; UI[UI_QUALITY].item[i]; i++) if (SDL_atoi(UI[UI_QUALITY].item[i]) == q) k = i;      // (keys change these too)
      if (k != u->now[UI_QUALITY]) { u->now[UI_QUALITY] = k; u->drawn = -1; } }
    if (u->now[UI_WOODS] != (int)r_get_leaf_map(r)) { u->now[UI_WOODS] = (int)r_get_leaf_map(r); u->drawn = -1; }
    if ((u->now[UI_PLACE] >= 0 || u->now[UI_WATER] >= 0 || u->now[UI_FIRE] >= 0 || u->now[UI_PEOPLE] >= 0 || u->now[UI_RUINS] >= 0 || u->now[UI_CASTLES] >= 0) && v3_len(v3_sub(pos, u->at)) > 5.0f) { u->now[UI_PLACE] = u->now[UI_WATER] = u->now[UI_FIRE] = u->now[UI_PEOPLE] = u->now[UI_RUINS] = u->now[UI_CASTLES] = -1; u->drawn = -1; }
    int W = 0, H = 0;
    SDL_GetWindowSizeInPixels(win, &W, &H);
    int sc = (int)((float)H / 450.0f + 0.5f), most = W / (UI_COLS * 8); if (sc > most) sc = most; if (sc < 1) sc = 1;
    int ro = -1, it = -1;
    if (sc != u->scale) { u->scale = sc; u->drawn = -1; ui_free(u); }
    if (free_ && !u->off && u->alpha > 0.2f) (void)(ui_find(u, an, nan_, u->x, u->y, &ro, &it) || (ro = -1));
    const bool show = free_ && !u->off;
    u->alpha += ((show ? 1.0f : 0.0f) - u->alpha) * fminf(dt * (show ? 12.0f : 4.0f), 1.0f);
    if (!show && u->alpha < 0.02f) u->alpha = 0.0f;
    if (u->alpha <= 0.0f) { r_set_overlay(r, NULL, 0, 0, 0.0f, 0.0f, 0.0f); return; }
    { static float was[UI_SLIDERS]; for (int s = 0; s < UI_SLIDERS; s++) { float v = ui_value(u, r, s); if (fabsf(v - was[s]) > (UIS[s].hi - UIS[s].lo) * 0.002f) { was[s] = v; u->drawn = -1; } } }
    if (ro != u->hot_r || it != u->hot_i) {
        if ((ro >= 0) != (u->hot_r >= 0)) { static SDL_Cursor *cur[2]; int k = ro >= 0; if (!cur[k]) cur[k] = SDL_CreateSystemCursor(k ? SDL_SYSTEM_CURSOR_POINTER : SDL_SYSTEM_CURSOR_DEFAULT); if (cur[k]) SDL_SetCursor(cur[k]); }
        u->hot_r = ro; u->hot_i = it; u->drawn = -1;
    }
    const int w = UI_COLS * 8 * sc, h = (int)((float)(UI_LINES * 14 + 8) * (float)sc);
    const uint8_t *px = NULL;
    if (u->drawn < 0) {
        if (!u->s) { u->s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32); u->sr = u->s ? SDL_CreateSoftwareRenderer(u->s) : NULL; }
        if (!u->sr) { u->off = true; SDL_Log("gpu2: no links in the window: %s", SDL_GetError()); return; }
        SDL_SetRenderDrawColor(u->sr, 0, 0, 0, 0); SDL_RenderClear(u->sr);
        SDL_SetRenderScale(u->sr, (float)sc, (float)sc);
        const float rim = sc > 1 ? 0.5f : 1.0f;
        for (int y = 0; y < UI_ROWS; y++) {
            float x = 8.0f, ty = 8.0f + 14.0f * (float)y;
            { bool any = false; for (int i = 0; UI[y].item[i]; i++) any |= ui_has(y, i, an, nan_); if (!any) continue; }      // (a world with none of them)
            ui_text(u->sr, rim, x, ty, UI[y].name, 175, 185);
            x += 8.0f * UI_LABEL;
            for (int i = 0; UI[y].item[i]; i++) {
                if (!ui_has(y, i, an, nan_)) continue;
                const bool on = u->now[y] == i, hot = y == u->hot_r && i == u->hot_i; const float n = 8.0f * (float)strlen(UI[y].item[i]);
                ui_text(u->sr, rim, x, ty, UI[y].item[i], on || hot ? 255 : 205, on ? 110 : 255);
                if (hot) { SDL_FRect f = { x, ty + 9.0f, n - 1.0f, 1.0f }; SDL_RenderFillRect(u->sr, &f); }
                x += n + 8.0f * UI_GAP;
            }
        }
        for (int s = 0; s < UI_SLIDERS; s++) {
            const float x = 8.0f + 8.0f * UI_LABEL, y = 8.0f + 14.0f * (float)(UI_ROWS + s), v = ui_value(u, r, s), k = fminf(fmaxf((v - UIS[s].lo) / (UIS[s].hi - UIS[s].lo), 0.0f), 1.0f), wd = 8.0f * UI_TRACK;
            char t[24];
            ui_text(u->sr, rim, 8.0f, y, UIS[s].name, 175, 185);
            static const char *const MON[12] = { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" }; static const int MD[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
            if (s == UI_S_SPEED) snprintf(t, sizeof t, dy.speed <= 0.0f ? "still" : dy.speed < 10.0f ? "x%.2f" : "x%.0f", (double)dy.speed);
            else if (s == UI_S_DATE) { int d = (int)v, m = 0; while (m < 11 && d >= MD[m]) d -= MD[m++]; snprintf(t, sizeof t, "%d %s", d + 1, MON[m]); }
            else if (s == UI_S_HOUR) snprintf(t, sizeof t, "%02d:%02d", (int)v % 24, (int)(v * 60.0f) % 60);
            else if (s == UI_S_MOON) snprintf(t, sizeof t, "%s", v < 1.5f || v > 28.0f ? "new" : v < 5.9f ? "waxing" : v < 8.9f ? "half" : v < 13.3f ? "waxing" : v < 16.3f ? "full" : v < 20.6f ? "waning" : v < 23.6f ? "half" : "waning");
            else snprintf(t, sizeof t, s == UI_S_HEIGHT || s == UI_S_RANGE ? "%.0f m" : "%.2f", (double)v);
            SDL_FRect a = { x - rim, y + 3.0f - rim, wd + 2.0f * rim, 1.0f + 2.0f * rim }, b = { x, y + 3.0f, wd, 1.0f }, kn = { x + wd * k - 2.0f - rim, y - rim, 4.0f + 2.0f * rim, 7.0f + 2.0f * rim }, kk = { x + wd * k - 2.0f, y, 4.0f, 7.0f };
            SDL_SetRenderDrawColor(u->sr, 0, 0, 0, 255); SDL_RenderFillRect(u->sr, &a); SDL_RenderFillRect(u->sr, &kn);
            SDL_SetRenderDrawColor(u->sr, 205, 205, 255, 255); SDL_RenderFillRect(u->sr, &b);
            SDL_SetRenderDrawColor(u->sr, 255, 255, 110, 255); SDL_RenderFillRect(u->sr, &kk);
            ui_text(u->sr, rim, x + wd + 10.0f, y, t, 205, 255);
        }
        SDL_FlushRenderer(u->sr); SDL_RenderPresent(u->sr);
        px = (const uint8_t *)u->s->pixels; u->drawn = 1;
    }
    r_set_overlay(r, px, w, h, 0.0f, 0.0f, 0.85f * u->alpha);
}
