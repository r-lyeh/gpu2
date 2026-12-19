// plan.c: the frame planner (see plan.h)
#include <stddef.h>
#include <string.h>
#include "plan.h"

// loss: how far each step down takes the picture from the one without limits (tools/tune.py over seven views, in its units), counted from the top: what is lost altogether at one step, at two, ..
// (the noise of that measurement, 7 units, is taken off; the lens and the small moving things are not in it and stand here by eye)
// ms: what a step saves on an Intel iGPU at 320 x 240, until the planner has seen for itself
typedef struct Knob { size_t off; float lo, step, ms, loss[4]; } Knob;

// Over budget, the dial goes down whose next step loses least for each millisecond it saves; with time to spare, the one comes back up that gives most for each it costs. (The order here decides only between equals.)
static const Knob pl_knobs[PL_KNOBS] = {
    { offsetof(Scalability, sc_render_res_boost),    0.00f, 0.25f, 2.0f, { 0 } },        // above the base resolution: always the first to go and the last to come back
    { offsetof(Scalability, sc_render_post_ao_res),      0.25f, 0.25f, 0.30f, { 0.5f, 1.5f, 4.0f } },
    { offsetof(Scalability, sc_render_post_air),         0.00f, 0.50f, 0.45f, { 2.0f, 13.0f } },
    { offsetof(Scalability, sc_render_post_lens),        0.00f, 1.00f, 0.50f, { 10.0f } },
    { offsetof(Scalability, sc_render_tex_detail),       0.50f, 0.50f, 0.60f, { 8.5f } },
    { offsetof(Scalability, sc_render_shadow_pages),     0.25f, 0.25f, 0.10f, { 0.5f, 1.0f, 2.0f } },
    { offsetof(Scalability, sc_render_light_probes),     0.25f, 0.25f, 0.10f, { 0.5f, 1.0f, 2.0f } },
    { offsetof(Scalability, sc_render_decor),            0.00f, 0.50f, 0.15f, { 8.0f, 22.0f } },
    { offsetof(Scalability, sc_render_under),            0.00f, 0.50f, 0.40f, { 14.0f, 34.0f } },
    { offsetof(Scalability, sc_render_ground),           0.40f, 0.30f, 0.90f, { 7.0f, 11.0f } },      // (never none: with the nose on a cliff its ledges are the picture. 17 m stay)
    { offsetof(Scalability, sc_render_post_upscale),     0.00f, 1.00f, 0.45f, { 16.0f } },
    { offsetof(Scalability, sc_render_veg),              0.25f, 0.25f, 0.90f, { 115.0f, 191.0f, 249.0f } },
    { offsetof(Scalability, sc_render_geom),             0.25f, 0.25f, 0.50f, { 16.0f, 20.0f, 24.0f } },
    { offsetof(Scalability, sc_render_res),              0.00f, 0.25f, 1.30f, { 42.0f, 80.0f, 118.0f, 159.0f } },
};
#define KF(s, i) (*(float *)((char *)(s) + pl_knobs[i].off))

#define PL_OVER 1.05f

void pl_init(Planner *p, const Scalability *ceiling, int base_w, int base_h, float budget_ms) {
    memset(p, 0, sizeof *p);
    p->ceil = *ceiling;
    p->cur = *ceiling;
    p->cur.sc_render_res_boost = 0.0f;                  // (starts at the base resolution; climbs when there is spare time)
    p->base_w = base_w > 0 ? base_w : 320;
    p->base_h = base_h > 0 ? base_h : 240;
    p->budget_ms = budget_ms > 0 ? budget_ms : 16.6f;
    p->last_raised = -1;
    p->pend = -1;
    for (int i = 0; i < PL_KNOBS; i++) p->est[i] = pl_knobs[i].ms;     // a guess, until each dial has been moved once
}

static bool pl_prop_knob(int i) { return pl_knobs[i].off == offsetof(Scalability, sc_render_shadow_pages) || pl_knobs[i].off == offsetof(Scalability, sc_render_light_probes); }

// what the picture loses when the dial goes from v (after a drop: or gets back when it comes up to v) to the step under it
static float pl_step_loss(const Planner *p, int i, float v) {
    const float st = pl_knobs[i].step; int k = (int)((1.0f - v) / st + 0.5f);
    if (k < 0) k = 0; if (k > 3) k = 3;
    return pl_knobs[i].loss[k] - (k ? pl_knobs[i].loss[k - 1] : 0.0f);
}
static float pl_ms(const Planner *p, int i) { return p->est[i] > 0.05f ? p->est[i] : 0.05f; }

static int pl_drop(Planner *p) {
    int best = -1; float least = 1e30f;
    for (int i = 0; i < PL_KNOBS; i++) {
        if (p->props_hidden && pl_prop_knob(i)) continue;         // (nothing to gain: nothing is drawn with them)
        const float v = KF(&p->cur, i), r = i ? pl_step_loss(p, i, v) / pl_ms(p, i) : -1.0f;
        if (v > pl_knobs[i].lo + 1e-4f && r < least) { least = r; best = i; }
    }
    if (best < 0) return -1;
    const float v = KF(&p->cur, best) - pl_knobs[best].step; KF(&p->cur, best) = v < pl_knobs[best].lo ? pl_knobs[best].lo : v;
    return best;
}

// the dial to raise next: of those that are not locked and whose estimated cost still fits the budget, the one that gives most for it (-1: none)
static int pl_raise_pick(const Planner *p) {
    int best = -1; float most = -1e30f;
    for (int i = 0; i < PL_KNOBS; i++) {
        const float v = KF(&p->cur, i), top = KF(&p->ceil, i), need = i == 0 ? 1.6f * p->est[i] + 0.1f * p->budget_ms : p->est[i];     // (the resolution's cost grows with each step, and a miss costs a visible flicker: more room)
        if (p->lock[i] || v >= top - 1e-4f || p->ema_ms + need >= p->budget_ms) continue;
        const float r = i ? pl_step_loss(p, i, v + pl_knobs[i].step) / pl_ms(p, i) : -1.0f;
        if (r > most) { most = r; best = i; }
    }
    return best;
}

static void pl_raise_apply(Planner *p, int i) {
    float v = KF(&p->cur, i) + pl_knobs[i].step, top = KF(&p->ceil, i);
    KF(&p->cur, i) = v > top ? top : v;
}

void pl_set_manual(Planner *p, int level) {
    if (level < 0) level = 0;
    if (level > 9) level = 9;
    p->manual = level;
    p->over = p->under = p->cooldown = 0;
    p->pend = -1;
    p->last_raised = -1;
    p->shed = p->shed_calm = 0;
    for (int i = 0; i < PL_KNOBS; i++) p->lock[i] = 0;
    if (level == 0) return;                             // auto: the dials stay where they are and the planner takes over from there
    float q = (float)(level - 1) / 8.0f;
    for (int i = 0; i < PL_KNOBS; i++) {
        float lo = pl_knobs[i].lo, top = KF(&p->ceil, i);
        KF(&p->cur, i) = top > lo ? lo + q * (top - lo) : top;
    }
}

void pl_step(Planner *p, float gpu_ms, const ViewStats *vs, FramePlan *out) {
    p->props_hidden = vs && vs->props_in_view == 0;
    if (p->props_hidden && !p->manual)
        for (int i = 0; i < PL_KNOBS; i++) if (pl_prop_knob(i)) KF(&p->cur, i) = KF(&p->ceil, i);       // free while nothing shows them: ready for when the model comes into view
    if (gpu_ms > 5.0f * p->budget_ms) gpu_ms = 5.0f * p->budget_ms;   // a hitch is not a trend
    p->ema_ms = p->frame == 0 ? gpu_ms : p->ema_ms + 0.1f * (gpu_ms - p->ema_ms);
    p->frame++;
    for (int i = 0; i < PL_KNOBS; i++) if (p->lock[i] > 0) p->lock[i]--;
    if (p->last_raised >= 0) p->since_raise++;
    if (p->cooldown > 0) p->cooldown--;
    if (p->manual) { pl_plan(p, out); return; }         // (a fixed level: the numbers above keep running, the dials do not move)

    if (p->pend >= 0 && --p->pend_wait <= 0) {          // a move has settled: what did it really cost or save?
        float d = p->ema_ms > p->pend_ema ? p->ema_ms - p->pend_ema : p->pend_ema - p->ema_ms;
        p->est[p->pend] = 0.5f * (p->est[p->pend] + d);     // (also when nothing changed: a dial that is free in this view must not keep the first guess, or it never comes back)
        p->pend = -1;
    }

    // over budget for a while: drop a dial. Under it by enough to afford the next dial back (by what that dial cost before): count up.
    int cand = pl_raise_pick(p);
    if (p->ema_ms > p->budget_ms * PL_OVER) { p->over++; p->under = 0; }
    else { p->over = 0; if (cand >= 0) p->under++; else p->under = 0; }

    if (cand < 0 && p->ema_ms < 0.985f * p->budget_ms)  // time to spare and nothing that fits it, by what the dials cost when they were last moved, perhaps in a heavier scene: that fades (4% a second), so they are tried again
        for (int i = 0; i < PL_KNOBS; i++) p->est[i] *= 0.9993f;
    if (p->shed) {                                      // AO comes back after 3 s well under the budget (it cost about a quarter of the frame, so 0.6 leaves room)
        p->shed_calm = p->ema_ms < 0.6f * p->budget_ms ? p->shed_calm + 1 : 0;
        if (p->shed_calm >= 180) { p->shed = 0; p->shed_calm = 0; p->cooldown = 60; p->moves++; }
    }
    if (p->cooldown == 0 && p->over >= 6) {
        int k = pl_drop(p);
        if (k >= 0) {
            if (p->last_raised >= 0 && p->since_raise <= 240) p->lock[p->last_raised] = 1800;   // raised, and it did not hold
            p->last_raised = -1;
            p->cooldown = 30;
            p->pend = k; p->pend_ema = p->ema_ms; p->pend_wait = 40;
            p->moves++;
        }
        else if (!p->shed && p->ceil.sc_render_post_ao > 0.5f) { p->shed = 1; p->shed_calm = 0; p->cooldown = 120; p->moves++; }   // nothing left to lower: switch the AO pass off
        p->over = 0;
    } else if (p->cooldown == 0 && p->under >= 60 && cand >= 0) {
        pl_raise_apply(p, cand);
        p->last_raised = cand;
        p->since_raise = 0;
        p->cooldown = 60;
        p->pend = cand; p->pend_ema = p->ema_ms; p->pend_wait = 40;
        p->moves++;
        p->under = 0;
    }
    pl_plan(p, out);
}

void pl_plan(const Planner *p, FramePlan *o) {
    const Scalability *s = &p->cur;
    float f = (0.5f + 0.5f * sc_eff_res(s)) * (1.0f + sc_eff_boost(s));
    int w = (int)((float)p->base_w * f + 0.5f) & ~1, h = (int)((float)p->base_h * f + 0.5f) & ~1;
    o->internal_w = w < 2 ? 2 : w;
    o->internal_h = h < 2 ? 2 : h;
    o->taa = sc_flag(sc_eff_taa(s));
    o->lens = sc_flag(sc_eff_lens(s));
    o->upscale = sc_flag(sc_eff_upscale(s));
    o->ao = sc_flag(sc_eff_ao(s)) && !p->shed;
    o->ibl = sc_flag(sc_eff_ibl(s));
    o->shadows = sc_flag(sc_eff_shadow(s));
    float ar = sc_eff_ao_res(s);
    o->ao_div = ar > 0.75f ? 1 : ar > 0.4f ? 2 : 4;
    o->shadow_pages = sc_count(sc_eff_shadow_pages(s), 64);
    o->probes_per_frame = sc_count(sc_eff_probes(s), 16);
    o->detail_taps = sc_flag(sc_eff_detail(s)) ? 2 : 1;
    float lod = sc_eff_geom(s);
    o->lod_error = 1.0f + (1.0f - (lod > 1.0f ? 1.0f : lod)) * 3.0f;
    lod = sc_eff_veg(s);
    o->veg_error = 1.0f + (1.0f - (lod > 1.0f ? 1.0f : lod)) * 3.0f;
    o->ground = sc_eff_ground(s);
    o->decor = sc_eff_decor(s);
    o->under = sc_eff_under(s);
    lod = sc_eff_air(s);
    o->cloud_steps = 5 + (int)(7.0f * lod + 0.5f);
    o->shaft_steps = 4 + (int)(5.0f * lod + 0.5f);
    float cur = 0, top = 0;
    for (int i = 1; i < PL_KNOBS; i++) { cur += KF(&p->cur, i); top += KF(&p->ceil, i); }      // (the level is how much of the base quality is in use: the boost is not part of it)
    o->level = top > 0 ? (int)(100.0f * cur / top + 0.5f) : 100;
}

#undef KF
#undef PL_OVER

