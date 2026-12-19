// sound.c: what the land sounds like where the camera is (part of demo.c). The sounds come from assets/sounds.bin (library/scene/sounds.c2 makes them; nothing is recorded); here is who is heard, from where, how loud and
// how muffled. Things that go on (wind, water, rain, crickets) are a dozen voices whose loudness follows the place, the weather, the season and the hour; birds and the rest are heard now and then, each from a place of its own.
// The same gusts that cross the meadow and shake the trees (shaders/wind.glsl) are heard. Both ears: a sound from the left reaches the left ear first, and the air swallows the high notes of what is far away.
enum { SB_OPEN, SB_LEAVES, SB_NEEDLES, SB_GRASS, SB_RAIN, SB_DRIP, SB_BROOK, SB_STREAM, SB_FALLS, SB_LAP, SB_CRICKET, SB_HOPPER, SB_FROG, SB_BEDS };
static const char *const SB_NAME[SB_BEDS] = { "wind/open", "wind/leaves", "wind/needles", "wind/grass", "rain/ground", "rain/leaves", "water/brook", "water/stream", "water/falls", "water/lapping", "small/crickets", "small/grasshoppers", "small/frogs" };
#define SND_VOICES 28                   // the first SB_BEDS go on for ever
#define SND_RATE 48000
#define SND_ECHO 32768
static float snd_user = 0.5f;           // the slider `sound` (ui.c); 0: silent
typedef struct SndClip { char name[24]; uint32_t first, count, loop, take; } SndClip;
typedef struct SndVoice { const SndClip *c; double at; float step, gain, want, pan, pan_to, cut, cut_to, lp[2][2], far_; bool on; } SndVoice;      // cut: 0..1, how much the low pass lets through a sample
typedef struct Snd {
    uint8_t *file; const SndClip *clip; const int16_t *pcm; int nclip; float ratio;
    SndVoice v[SND_VOICES]; SDL_AudioStream *out; SDL_Mutex *mtx; bool tried; float owed; float volume, now;      // volume: what is wanted, now: on the way there
    float echo[2][SND_ECHO], elp[2]; int epos; uint32_t rnd; double t; float next, thunder, step_left, bark; vec3 last; bool moved;
} Snd;
static float snd_rnd(Snd *s) { s->rnd = vg_hash(s->rnd + 0x9e3779b9u); return (float)(s->rnd & 0xffffffu) / 16777216.0f; }
static bool snd_load(Snd *s, const char *path) {
    memset(s, 0, sizeof *s); s->rnd = (uint32_t)SDL_GetPerformanceCounter() | 1u; s->next = 1.0f; s->thunder = 20.0f; s->volume = 0.5f;
    size_t n = 0; s->file = fl_file(path, &n); uint32_t h[2] = { 0, 0 }; if (s->file && n > 12) memcpy(h, s->file + 4, 8);
    if (!s->file || n < 12 || memcmp(s->file, "SND1", 4) || h[0] > 4096 || h[1] < 8000 || n < 12 + (size_t)h[0] * sizeof(SndClip)) { SDL_Log("gpu2: no sounds (%s)", path); SDL_free(s->file); s->file = NULL; return false; }
    s->nclip = (int)h[0]; s->clip = (const SndClip *)(const void *)(s->file + 12); s->pcm = (const int16_t *)(const void *)(s->clip + s->nclip); s->ratio = (float)h[1] / (float)SND_RATE;
    const size_t samples = (n - 12 - (size_t)s->nclip * sizeof(SndClip)) / 2; for (int i = 0; i < s->nclip; i++) if ((size_t)s->clip[i].first + s->clip[i].count > samples || s->clip[i].count < 8) { SDL_Log("gpu2: %s is damaged", path); SDL_free(s->file); s->file = NULL; return false; }
    for (int b = 0; b < SB_BEDS; b++) for (int i = 0; i < s->nclip; i++) if (!strcmp(s->clip[i].name, SB_NAME[b])) { SndVoice *v = &s->v[b]; v->c = &s->clip[i]; v->at = snd_rnd(s) * (float)v->c->count; v->step = s->ratio; v->cut = v->cut_to = 0.9f; v->on = true; }
    return true;
}
static float snd_at(const Snd *s, const SndClip *c, double at) {      // a sample between samples (a cubic through four)
    int i = (int)floor(at); const float f = (float)(at - (double)i); const int n = (int)c->count; float q[4];
    for (int k = 0; k < 4; k++) { int j = i + k - 1; if (c->loop) { j %= n; if (j < 0) j += n; } q[k] = j < 0 || j >= n ? 0.0f : (float)s->pcm[c->first + (uint32_t)j]; }
    return (q[1] + 0.5f * f * (q[2] - q[0] + f * (2.0f * q[0] - 5.0f * q[1] + 4.0f * q[2] - q[3] + f * (3.0f * (q[1] - q[2]) + q[3] - q[0])))) / 32768.0f;
}
static void snd_mix(Snd *s, float *out, int frames) {
    const float ease = 1.0f - expf(-1.0f / (0.12f * SND_RATE));
    for (int i = 0; i < frames; i++) {
        float L = 0.0f, R = 0.0f, eL = 0.0f, eR = 0.0f; s->now += (s->volume - s->now) * ease * 0.5f;
        for (int k = 0; k < SND_VOICES; k++) {
            SndVoice *v = &s->v[k]; if (!v->on) continue;
            v->gain += (v->want - v->gain) * ease; v->pan += (v->pan_to - v->pan) * ease; v->cut += (v->cut_to - v->cut) * ease;
            if (v->gain < 1e-5f && v->want <= 0.0f) { v->at += v->step; if (v->at >= v->c->count) { if (v->c->loop) v->at -= v->c->count; else v->on = false; } continue; }
            const double lag = v->pan * 0.00033 * SND_RATE * v->step; const float a = snd_at(s, v->c, v->at - (lag > 0.0 ? lag : 0.0)), b = lag == 0.0 ? a : snd_at(s, v->c, v->at + (lag < 0.0 ? lag : 0.0));      // (0.66 ms from ear to ear; pan > 0: from the right, the left ear hears it later)
            const float gl = cosf((v->pan * 0.75f + 1.0f) * 0.785398f), gr = sinf((v->pan * 0.75f + 1.0f) * 0.785398f), x[2] = { a * gl * v->gain, b * gr * v->gain };
            for (int e = 0; e < 2; e++) { v->lp[e][0] += (x[e] - v->lp[e][0]) * v->cut; v->lp[e][1] += (v->lp[e][0] - v->lp[e][1]) * v->cut; }
            L += v->lp[0][1]; R += v->lp[1][1]; eL += v->lp[0][1] * v->far_; eR += v->lp[1][1] * v->far_;
            v->at += v->step; if (v->at >= v->c->count) { if (v->c->loop) v->at -= v->c->count; else v->on = false; }
        }
        const int p = s->epos; const float dl = s->echo[0][(p - 9371) & (SND_ECHO - 1)] * 0.6f + s->echo[1][(p - 15013) & (SND_ECHO - 1)] * 0.5f + s->echo[0][(p - 2203) & (SND_ECHO - 1)] * 0.35f, dr = s->echo[1][(p - 10733) & (SND_ECHO - 1)] * 0.6f + s->echo[0][(p - 17389) & (SND_ECHO - 1)] * 0.5f + s->echo[1][(p - 2713) & (SND_ECHO - 1)] * 0.35f;      // (what comes back from the slopes and from between the trunks)
        s->elp[0] += (dl - s->elp[0]) * 0.22f; s->elp[1] += (dr - s->elp[1]) * 0.22f; s->echo[0][p] = eL + 0.42f * s->elp[0]; s->echo[1][p] = eR + 0.42f * s->elp[1]; s->epos = (p + 1) & (SND_ECHO - 1);
        L = (L + s->elp[0]) * s->now * 2.4f; R = (R + s->elp[1]) * s->now * 2.4f; out[i * 2] = tanhf(L); out[i * 2 + 1] = tanhf(R);
    }
}
static void SDLCALL snd_feed(void *user, SDL_AudioStream *st, int more, int total) { (void)total; float b[512 * 2]; while (more > 0) { int n = more / 8; if (n > 512) n = 512; if (n < 1) n = 1; { Snd *s = (Snd *)user; SDL_LockMutex(s->mtx); snd_mix(s, b, n); SDL_UnlockMutex(s->mtx); } SDL_PutAudioStreamData(st, b, n * 8); more -= n * 8; } }
static void snd_open(Snd *s) {
    if (s->tried) return;
    s->tried = true; if (!s->file && !snd_load(s, "assets/sounds.bin")) { s->tried = true; return; }
    s->tried = true; s->volume = s->now = 0.0f; s->mtx = SDL_CreateMutex(); if (!s->mtx) return;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) { SDL_Log("gpu2: silent (%s)", SDL_GetError()); return; }
    const SDL_AudioSpec want = { SDL_AUDIO_F32, 2, SND_RATE }; s->out = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, snd_feed, s); if (!s->out) { SDL_Log("gpu2: silent (%s)", SDL_GetError()); return; }
    SDL_ResumeAudioStreamDevice(s->out); SDL_Log("gpu2: sound by %s", SDL_GetCurrentAudioDriver());
}
static void snd_close(Snd *s) { if (s->out) SDL_DestroyAudioStream(s->out); s->out = NULL; if (s->mtx) SDL_DestroyMutex(s->mtx); s->mtx = NULL; SDL_free(s->file); s->file = NULL; }

// from which side and how muffled: dx, dz to it, the camera's yaw (it looks to (sin, -cos))
static void snd_place(SndVoice *v, float dx, float dz, float yaw, float dist) { const float l = sqrtf(dx * dx + dz * dz); const float side = l > 0.01f ? (dx * cosf(yaw) + dz * sinf(yaw)) / l : 0.0f; v->pan_to = side * fminf(l / 2.0f, 1.0f); v->cut_to = 0.95f / (1.0f + dist / 55.0f); if (l > 0.01f && dx * sinf(yaw) - dz * cosf(yaw) < 0.0f) v->cut_to *= 0.8f; }      // (behind: a little duller)
static SndVoice *snd_play(Snd *s, const char *name, float gain, float pitch) {      // one of its takes, on a voice that is free
    int n = 0, pick = -1; for (int i = 0; i < s->nclip; i++) if (!strcmp(s->clip[i].name, name) && snd_rnd(s) < 1.0f / (float)++n) pick = i;
    if (pick < 0) return NULL;
    for (int k = SB_BEDS; k < SND_VOICES; k++) { SndVoice *v = &s->v[k]; if (v->on) continue; memset(v, 0, sizeof *v); v->c = &s->clip[pick]; v->step = s->ratio * pitch; v->gain = v->want = gain; v->cut = v->cut_to = 0.9f; v->on = true; return v; }
    return NULL;
}
static void snd_bird(Snd *s, const char *name, vec3 pos, float yaw, float near_, float far_, float loud) {      // from somewhere around
    const float a = 6.2831853f * snd_rnd(s), d = near_ + (far_ - near_) * snd_rnd(s); SndVoice *v = snd_play(s, name, loud * 9.0f / (9.0f + d), 0.96f + 0.08f * snd_rnd(s)); (void)pos;
    if (v) { snd_place(v, d * cosf(a), d * sinf(a), yaw, d); v->pan = v->pan_to; v->cut = v->cut_to; v->far_ = 0.10f + 0.35f * fminf(d / 120.0f, 1.0f); }
}
static float snd_gust(float x, float z, float t, const float dir[2]) {      // = wind_gust in shaders/wind.glsl
    const float q0 = x * dir[0] + z * dir[1] - 9.0f * t, q1 = -x * dir[1] + z * dir[0]; float r[2];
    for (int k = 0; k < 2; k++) { const float u = k ? (q0 - 3.0f * t) * 0.085f + 17.0f : q0 * 0.030f, w = k ? q1 * 0.045f + 17.0f : q1 * 0.014f, fx = floorf(u), fz = floorf(w); float a = u - fx, b = w - fz, h[4]; a = a * a * (3.0f - 2.0f * a); b = b * b * (3.0f - 2.0f * b);
        for (int c = 0; c < 4; c++) { uint32_t g = (uint32_t)((int)fx + (c & 1)) * 0x9E3779B1u ^ (uint32_t)((int)fz + (c >> 1)) * 0x85ebca6bu; g ^= g >> 15; g *= 0x2c1b3c6du; g ^= g >> 12; h[c] = (float)(g & 0xffffffu) / 16777216.0f; } r[k] = (h[0] + (h[1] - h[0]) * a) * (1.0f - b) + (h[2] + (h[3] - h[2]) * a) * b; }
    return vg_smooth(0.24f, 0.80f, r[0] * 0.68f + r[1] * 0.32f);
}
static void snd_step(Snd *s, R *r, vec3 pos, float yaw, float dt) {
    if (!s->file) return;
    // the picture never waits for the sound: when the mixer is at work just now, this step is left out and its time goes to the next one
    dt += s->owed; if (s->mtx && !SDL_TryLockMutex(s->mtx)) { s->owed = fminf(dt, 0.25f); return; }
    s->owed = 0.0f; s->t += dt;
    const r_weather *w = r_get_weather(r); const r_veg *g = r_get_veg(r); const float t = (float)((double)(r__ticks(r) % 3600000u) * 0.001), ground = geo_terrain_height(pos.x, pos.z), up = fmaxf(pos.y - ground, 0.0f), level = r->water.on ? r->water.level : -1e3f;
    const float *sun = r->sky_sun; const float el = -sun[1] / fmaxf(sqrtf(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]), 1e-6f); const bool morning = sun[0] < 0.0f;      // (the light goes west)
    const float dir[2] = { cosf(g->wind_deg * 0.0174532925f), sinf(g->wind_deg * 0.0174532925f) }, gust = snd_gust(pos.x, pos.z, t, dir), blow = g->wind_strength * (0.25f + 0.95f * gust), low = 1.0f / (1.0f + up / 25.0f);
    float wood = 0.0f, fir = 0.0f, side[2] = { 0 };
    for (int i = 0; i < 9; i++) { const float a = 0.785398f * (float)i, d = i ? 14.0f : 0.0f, x = pos.x + d * cosf(a), z = pos.z + d * sinf(a), h = geo_terrain_height(x, z); if (h < 0.4f || h > g->treeline) continue; const float k = g->trees ? vg_smooth(0.49f, 0.58f, fl_wood(x, z)) / 9.0f : 0.0f; wood += k; fir += k * vg_smooth(0.46f, 0.58f, vg_vnoise(x * 0.0032f, z * 0.0032f, 23u) + (h - 18.0f) * 0.012f); side[0] += k * cosf(a); side[1] += k * sinf(a); }
    const float leafy = (wood - fir) * (1.0f - 0.92f * w->bare) + 0.05f * (1.0f - w->bare), meadow = (1.0f - wood) * vg_smooth(3.0f, 7.0f, ground) * vg_smooth(75.0f, 55.0f, ground) * (1.0f - w->lying);
    SndVoice *b = s->v; for (int i = 0; i < SB_BEDS; i++) b[i].want = 0.0f;
    b[SB_OPEN].want = 0.05f + 0.42f * powf(blow, 1.4f) * (0.5f + 0.5f * (1.0f - wood)) + 0.10f * vg_smooth(20.0f, 80.0f, up + fmaxf(ground - 40.0f, 0.0f)); b[SB_OPEN].cut_to = 0.25f + 0.5f * fminf(blow, 1.0f); b[SB_OPEN].pan_to = 0.4f * (-dir[0] * cosf(yaw) - dir[1] * sinf(yaw));
    b[SB_LEAVES].want = 0.62f * leafy * powf(blow, 1.3f) * (1.0f + 0.5f * w->autumn * (1.0f - w->bare)) * low; b[SB_NEEDLES].want = 0.55f * fir * powf(blow, 1.2f) * low; b[SB_GRASS].want = 0.16f * meadow * powf(blow, 1.5f) * low * (0.6f + 0.8f * w->autumn);
    { const float l = fminf(sqrtf(side[0] * side[0] + side[1] * side[1]) * 3.0f, 1.0f), p = l > 0.01f ? (side[0] * cosf(yaw) + side[1] * sinf(yaw)) / fmaxf(sqrtf(side[0] * side[0] + side[1] * side[1]), 1e-4f) * l : 0.0f; b[SB_LEAVES].pan_to = b[SB_NEEDLES].pan_to = 0.7f * p; b[SB_DRIP].pan_to = 0.4f * p; b[SB_GRASS].pan_to = -0.4f * p; }
    b[SB_RAIN].want = 0.55f * powf(w->rain, 0.7f) * (1.0f - 0.4f * wood) * (0.4f + 0.6f * low); b[SB_DRIP].want = 0.50f * wood * (1.0f - 0.7f * w->bare) * fmaxf(w->rain, 0.30f * vg_smooth(0.5f, 1.0f, w->wet) * (w->lying < 0.3f ? 1.0f : 0.0f)) * low;
    // water: the nearest of the rivers, by how steep it runs there; the falls; the shore
    const float thaw = 1.0f - 0.75f * w->ice; const GeoRiverPt *q = geo_river_points(); const int nq = r->river ? geo_river_count() : 0; float best = 1e18f, sum = 0.0f, sl = 0.0f, dx = 0.0f, dz = 0.0f;
    for (int i = 0; i < nq; i += 3) { if (q[i].y < level + 0.05f) continue; const float x = q[i].x - pos.x, y = q[i].y - pos.y, z = q[i].z - pos.z, d2 = x * x + y * y + z * z; if (d2 < best) best = d2; if (d2 > 90.0f * 90.0f) continue; const float k = 1.0f / (d2 + 6.0f); sum += k; sl += k * q[i].slope; dx += k * x; dz += k * z; }
    if (sum > 0.0f) { const float d = sqrtf(best), steep = vg_smooth(0.04f, 0.22f, sl / sum), loud = thaw * 1.0f / (1.0f + d / 5.0f) * vg_smooth(90.0f, 40.0f, d); b[SB_BROOK].want = 0.70f * loud * (1.0f - 0.7f * steep); b[SB_STREAM].want = 0.85f * loud * steep; snd_place(&b[SB_BROOK], dx / sum, dz / sum, yaw, d); snd_place(&b[SB_STREAM], dx / sum, dz / sum, yaw, d); }
    if (r->river) { float all = 0.0f, near_ = 1e9f; dx = dz = 0.0f; for (int i = 0; i < r->river->nfall; i++) { const float *f = r->river->fall[i], x = f[0] - pos.x, y = f[1] - pos.y, z = f[2] - pos.z, d = sqrtf(x * x + y * y + z * z), k = f[3] * f[3] / ((d + 3.0f) * (d + 3.0f)) * fminf(f[6], 2.0f); all += k; dx += k * x; dz += k * z; near_ = d < near_ && k > 0.3f * all ? d : near_; }
        if (all > 1e-5f) { b[SB_FALLS].want = thaw * fminf(0.75f * powf(all, 0.38f), 1.0f); if (b[SB_FALLS].want < 0.02f) b[SB_FALLS].want = 0.0f; snd_place(&b[SB_FALLS], dx / all, dz / all, yaw, fminf(near_, 400.0f)); } }
    if (level > -900.0f && pos.y < level + 60.0f) { float d = 1e9f; dx = dz = 0.0f; static const float D[6] = { 0.0f, 4.0f, 9.0f, 18.0f, 32.0f, 55.0f }; for (int a = 0; a < 12; a++) for (int i = 0; i < 6; i++) { const float x = D[i] * cosf(0.5236f * (float)a), z = D[i] * sinf(0.5236f * (float)a); if (geo_terrain_height(pos.x + x, pos.z + z) < level) { if (D[i] < d) d = D[i]; dx += x / (D[i] * D[i] + 9.0f); dz += z / (D[i] * D[i] + 9.0f); break; } }
        if (d < 1e8f) { d = sqrtf(d * d + (pos.y - level) * (pos.y - level)); b[SB_LAP].want = 0.62f * (1.0f - w->ice) * (0.25f + 0.75f * fminf(r->water.waves, 1.5f)) / (1.0f + d / 9.0f); snd_place(&b[SB_LAP], dx * 10.0f, dz * 10.0f, yaw, d); } }
    const float cold = fmaxf(fmaxf(w->bare, w->lying), 0.6f * w->frost), warm = (1.0f - cold) * (1.0f - w->rain) * (1.0f - 0.8f * w->bloom), night = vg_smooth(0.05f, -0.10f, el);
    b[SB_CRICKET].want = 0.16f * meadow * warm * vg_smooth(0.16f, -0.02f, el) * low; b[SB_HOPPER].want = 0.12f * meadow * warm * vg_smooth(0.42f, 0.62f, el) * (1.0f - 0.5f * w->autumn) * low; b[SB_HOPPER].pan_to = 0.5f; b[SB_CRICKET].pan_to = -0.2f;
    b[SB_FROG].want = 0.30f * (1.0f - cold) * night * (0.5f + 0.5f * w->bloom) * (b[SB_LAP].want > 0.0f ? fminf(b[SB_LAP].want * 5.0f, 1.0f) : 0.0f); b[SB_FROG].pan_to = b[SB_LAP].pan_to; b[SB_FROG].cut_to = b[SB_LAP].cut_to;
    // now and then
    s->next -= dt;
    if (s->next <= 0.0f) {
        const float dawn = morning ? vg_smooth(-0.16f, -0.02f, el) * vg_smooth(0.55f, 0.15f, el) : 0.6f * vg_smooth(-0.12f, 0.0f, el) * vg_smooth(0.40f, 0.10f, el), day = vg_smooth(-0.04f, 0.10f, el), season = w->bare > 0.5f || w->lying > 0.4f ? 0.12f : w->autumn > 0.5f ? 0.22f : w->bloom > 0.4f ? 1.0f : 0.55f, eager = season * (0.35f * day + 1.0f * dawn) * (1.0f - 0.8f * w->rain) * (1.0f - 0.5f * fminf(blow * 0.5f, 1.0f)), u = snd_rnd(s), o = snd_rnd(s); const bool grove = wood > 0.12f || o < 0.55f, high = ground > 55.0f;
        s->next = 0.4f + (1.4f + 3.6f * snd_rnd(s)) / (0.15f + 1.7f * eager) * (high ? 2.0f : 1.0f); if (s->next > 22.0f) s->next = 22.0f;
        if (night > 0.7f) { if (u < 0.30f && wood > 0.05f) snd_bird(s, "bird/owl", pos, yaw, 40.0f, 160.0f, 1.0f); s->next = 9.0f + 18.0f * snd_rnd(s); }
        else if (eager > 0.02f) {
            const bool winter = season < 0.2f, spring = season > 0.9f;
            if (high) snd_bird(s, u < 0.6f ? "bird/raven" : "bird/buzzard", pos, yaw, 60.0f, 220.0f, 1.3f);
            else if (u < 0.05f) snd_bird(s, "bird/raven", pos, yaw, 80.0f, 250.0f, 1.2f);
            else if (u < 0.09f && !winter && el > 0.3f) snd_bird(s, "bird/buzzard", pos, yaw, 70.0f, 200.0f, 1.1f);
            else if (u < 0.17f && b[SB_LAP].want > 0.02f && w->ice < 0.3f) snd_bird(s, "bird/duck", pos, yaw, 20.0f, 90.0f, 0.8f);
            else if (winter) snd_bird(s, u < 0.6f ? "bird/robin" : "bird/great_tit", pos, yaw, 18.0f, 70.0f, 0.55f);
            else if (!grove && el > 0.15f) snd_bird(s, "bird/skylark", pos, yaw, 45.0f, 120.0f, 0.75f);
            else if (u < 0.24f && spring) snd_bird(s, "bird/cuckoo", pos, yaw, 90.0f, 240.0f, 1.6f);
            else if (u < 0.31f && spring) snd_bird(s, "bird/woodpecker", pos, yaw, 40.0f, 140.0f, 1.2f);
            else if (u < 0.46f + 0.25f * dawn) snd_bird(s, "bird/blackbird", pos, yaw, 15.0f, 90.0f, 0.75f);
            else if (u < 0.62f) snd_bird(s, "bird/chaffinch", pos, yaw, 12.0f, 80.0f, 0.60f); else if (u < 0.74f) snd_bird(s, "bird/great_tit", pos, yaw, 12.0f, 80.0f, 0.55f); else if (u < 0.84f) snd_bird(s, "bird/robin", pos, yaw, 12.0f, 60.0f, 0.55f); else if (u < 0.92f) snd_bird(s, "bird/chiffchaff", pos, yaw, 15.0f, 80.0f, 0.50f); else snd_bird(s, "bird/wren", pos, yaw, 10.0f, 50.0f, 0.60f);
        }
    }
    if (w->rain > 0.6f) { s->thunder -= dt; if (s->thunder < 0.0f) { SndVoice *v = snd_play(s, "rain/thunder", 0.55f + 0.5f * snd_rnd(s), 0.8f + 0.3f * snd_rnd(s)); if (v) { v->pan = v->pan_to = 1.4f * snd_rnd(s) - 0.7f; v->cut = v->cut_to = 0.10f + 0.3f * snd_rnd(s); v->far_ = 0.5f; } s->thunder = 28.0f + 60.0f * snd_rnd(s); } }
    s->bark -= dt; if (r->flora && s->bark < 0.0f) for (int i = 0; i < r->flora->ndeer; i++) { const struct FlDeer *d = &r->flora->deer[i]; if (d->act != 3 || d->seen < r->flora->deer_frame - 1) continue; SndVoice *v = snd_rnd(s) < 0.6f ? snd_play(s, "small/roe", 0.6f, 0.94f + 0.12f * snd_rnd(s)) : NULL; if (v) { snd_place(v, d->x - pos.x, d->z - pos.z, yaw, 14.0f); v->pan = v->pan_to; v->far_ = 0.35f; } s->bark = 25.0f; break; }
    // steps, for who walks: near the ground and at the pace of someone on foot
    if (s->moved && dt > 0.0f) {
        const float mx = pos.x - s->last.x, mz = pos.z - s->last.z, l = sqrtf(mx * mx + mz * mz), pace = l / dt;
        if (up < 3.0f && pace > 0.4f && pace < 12.0f) { s->step_left -= l; if (s->step_left < 0.0f) { s->step_left = pace > 4.0f ? 1.5f + 0.12f * pace : 0.78f; const bool way = fabsf(geo_way_dist(pos.x, pos.z, GEO_ROAD, NULL)) < 1.5f || fabsf(geo_way_dist(pos.x, pos.z, GEO_TRAIL, NULL)) < 0.6f || ground < 3.0f; SndVoice *v = snd_play(s, w->lying > 0.4f ? "step/snow" : way ? "step/gravel" : wood > 0.35f ? "step/leaves" : "step/grass", 0.20f + 0.06f * snd_rnd(s), 0.92f + 0.16f * snd_rnd(s)); if (v) { v->pan = v->pan_to = snd_rnd(s) < 0.5f ? -0.12f : 0.12f; } } }
    }
    s->last = pos; s->moved = true;
    if (s->mtx) SDL_UnlockMutex(s->mtx);
}
// a ticket's ear: so many seconds of what is heard here, into a .wav (`listen NAME SECONDS`)
static bool snd_listen(R *r, vec3 pos, float yaw, float secs, const char *path) {
    Snd *s = (Snd *)SDL_malloc(sizeof *s); bool ok = false; if (!s) return false;
    if (snd_load(s, "assets/sounds.bin")) {
        s->rnd = 77; s->volume = s->now = 0.5f; const int n = (int)(secs * SND_RATE); int16_t *o = (int16_t *)SDL_malloc((size_t)n * 4); FILE *f = fopen(path, "wb");
        if (o && f) {
            float b[800 * 2]; for (int i = 0; i < 90; i++) { snd_step(s, r, pos, yaw, 1.0f / 60.0f); snd_mix(s, b, 800); }      // (until every bed is as loud as it wants)
            for (int at = 0; at < n; at += 800) { const int m = n - at < 800 ? n - at : 800; snd_step(s, r, pos, yaw, 1.0f / 60.0f); snd_mix(s, b, m); for (int i = 0; i < m * 2; i++) o[at * 2 + i] = (int16_t)(b[i] * 32000.0f); }
            const uint32_t bytes = (uint32_t)n * 4, h[11] = { 0x46464952u, 36 + bytes, 0x45564157u, 0x20746d66u, 16, 1 | 2 << 16, SND_RATE, SND_RATE * 4, 4 | 16 << 16, 0x61746164u, bytes }; ok = fwrite(h, 4, 11, f) == 11 && fwrite(o, 4, (size_t)n, f) == (size_t)n;
        }
        if (f) fclose(f);
        SDL_free(o); SDL_free(s->file);
    }
    SDL_free(s); return ok;
}
