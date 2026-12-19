// plan.h: the frame planner. Each frame it takes how long the last one took on the GPU (and, later, what the view looks like)
// and answers: which passes run, at what quality. It never touches the GPU, and it is a pure function of its inputs plus its own
// state, so a recorded session replays to the same decisions. SDL-free: tests/test.c drives it with a made-up cost model.
//
// The controller: the user's scalability file is the ceiling; the planner keeps a second copy (cur) under it and moves one dial
// at a time. Over budget (ema > 1.05 * budget for 6 frames): drop the dial whose next step loses least of the picture for each ms it saves (plan.c, pl_knobs), if it has room. Well under
// (for 60 frames: ema plus what the next dial back cost last time still fits the budget): raise it. Both wait a cooldown after any move, and a dial that was
// raised and then had to be dropped again soon after is locked for a while, so it cannot flicker.
// Resolution above the base (sc_render_res_boost) is the last thing the planner spends spare GPU time on: it starts at the base and climbs a quarter step at a time (up to 2x each side)
// only when every other dial is at the ceiling, with extra headroom, since the cost grows with the pixel count; it is the first thing dropped.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "scal.h"

typedef struct FramePlan {
    int   internal_w, internal_h;   // the 3D passes' size (the blit to the window scales it)
    bool  taa, ao, ibl, shadows;
    bool  lens;                     // the lens's and the shutter's blur
    bool  upscale;                  // the picture is made at twice the size it is drawn in
    int   ao_div;                   // AO at 1/ao_div of the internal size: 1, 2 or 4
    int   detail_taps;              // the terrain's detail layers: 2 taps per layer, or 1
    int   shadow_pages;             // shadow page updates this frame, at most
    int   probes_per_frame;         // light probes refreshed this frame, at most
    float lod_error;                // geometry LOD threshold in pixels (bigger: coarser)
    float veg_error;                // the same for the plants alone: 1 (finest) to 4
    float ground;                   // the distance field's share of its reach (0: none)
    float under;                    // the share of the woods' undergrowth
    float decor;                    // the share of the small moving things
    int   cloud_steps, shaft_steps; // steps through the clouds, and through the lit air of the woods
    int   level;                    // 0..100: how much of the user's ceiling is in use
} FramePlan;

typedef struct ViewStats {          // what the last frame showed (later: sky fraction, depth range, dynamic light coverage...)
    int props_in_view;              // triangles of the model drawn: 0 = none in view (the shadow and probe dials cost nothing then, so they are neither dropped nor left low)
} ViewStats;

#define PL_KNOBS 14                 // (knob 0 is the resolution above the base: dropped first, raised last)
typedef struct Planner {
    Scalability ceil, cur;          // the user's values, and the ones in use (cur <= ceil)
    int   base_w, base_h;
    float budget_ms, ema_ms;
    int   over, under, cooldown;    // consecutive frames over/under, frames to wait after a move
    int   lock[PL_KNOBS];           // frames before a dial may be raised again
    int   last_raised, since_raise; // the dial raised last (-1: none), and how many frames ago
    float est[PL_KNOBS];            // what each dial is worth in ms (learned from how the frame time moved after it was moved)
    int   pend, pend_wait;          // the dial whose move is still settling (-1: none), and frames left
    float pend_ema;                 // the frame time when it was moved
    uint32_t frame;
    int   moves;                    // total dial moves (HUD, tests)
    bool  props_hidden;             // the last view showed no props
    int   shed, shed_calm;          // last resort: 1 = the AO pass is off because every dial was already at its floor and the frame was still over budget; frames spent calm since
    int   manual;                   // 0: the planner moves the dials; 1..9: every dial is held at that step between its lowest and the ceiling
} Planner;

void pl_init(Planner *p, const Scalability *ceiling, int base_w, int base_h, float budget_ms);
void pl_set_manual(Planner *p, int level);       // 0 = auto; 1 = every dial at its lowest .. 9 = every dial at the ceiling (the resolution boost too)
void pl_step(Planner *p, float gpu_ms, const ViewStats *vs, FramePlan *out);   // vs may be NULL
void pl_plan(const Planner *p, FramePlan *out);                                // the plan for the current dials
