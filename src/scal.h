// scal.h: the scalability tree. Adapted from kit.gpu's scalability.h: every node is a float in [0..1] (or a count), and a node's
// effective value is itself times all its ancestors', so setting a parent to 0 turns off its whole subtree.
// The user's file sets the ceiling; the planner (plan.c) owns a second copy and moves its values up and down under that ceiling.
// SDL-free on purpose: the planner and its tests build without a window.
#pragma once
#include <stdbool.h>
#include <stddef.h>

// one line per node: X(name)   (the struct, the file parser, the writer and the printer all come from this list)
#define SC_NODES(X) \
    X(sc)                       /* master */ \
    X(sc_render) \
    X(sc_render_res)            /* internal resolution: 0 = 50%, 1 = 100% of base */ \
    X(sc_render_res_boost)      /* above the base: 0 = base, 1 = 2x each side. The planner only climbs it when every other dial is at the ceiling and there is GPU time left */ \
    X(sc_render_geom)           /* LOD error: 1 = finest */ \
    X(sc_render_veg)            /* plants: how near a tree is still a mesh, how much grass, how fine its blades: 1 = the most */ \
    X(sc_render_ground)         /* how far the rocky ground is a distance field: 1 = 43 m, 0 = nowhere (the mesh alone) */ \
    X(sc_render_decor)          /* how many small things move about: leaves, insects, birds, rain, and from which size in pixels on */ \
    X(sc_render_under)          /* the undergrowth of the woods: ferns, saplings, branches, leaves on the ground: 1 = all, 0 = a third */ \
    X(sc_render_tex)            /* textures */ \
    X(sc_render_tex_vt)         /* virtual texture cache pages */ \
    X(sc_render_tex_aniso)      /* 0 = 1x .. 1 = 16x */ \
    X(sc_render_tex_detail)     /* the terrain's detail layers: > 0.5 = two taps per layer (no visible tiling), otherwise one (about 30% off the terrain's pixel cost) */ \
    X(sc_render_light) \
    X(sc_render_light_ibl)      /* [0|1] */ \
    X(sc_render_light_probes)   /* probe updates per frame */ \
    X(sc_render_shadow)         /* [0|1] */ \
    X(sc_render_shadow_pages)   /* shadow page updates per frame */ \
    X(sc_render_post) \
    X(sc_render_post_taa)       /* [0|1] */ \
    X(sc_render_post_upscale)   /* [0|1] the picture is made twice as wide and high as it is drawn, out of several frames (super.frag); not above 720 lines */ \
    X(sc_render_post_lens)      /* [0|1] what is out of focus is soft, what moves is drawn out (lens.frag) */ \
    X(sc_render_post_ao)        /* [0|1] */ \
    X(sc_render_post_air)       /* the steps through the clouds and the light shafts: 0 = few, 1 = all */ \
    X(sc_render_post_ao_res)    /* 0.25 = quarter res .. 1 = full */

typedef struct Scalability {
#define X(f) float f;
    SC_NODES(X)
#undef X
} Scalability;

typedef enum ScPreset { SC_LOW, SC_MEDIUM, SC_HIGH, SC_ULTRA } ScPreset;

// effective values (node * ancestors)
#define sc_eff_render(s)        ((s)->sc_render * (s)->sc)
#define sc_eff_res(s)           ((s)->sc_render_res * sc_eff_render(s))
#define sc_eff_boost(s)         ((s)->sc_render_res_boost * sc_eff_render(s))
#define sc_eff_geom(s)          ((s)->sc_render_geom * sc_eff_render(s))
#define sc_eff_ground(s)        ((s)->sc_render_ground * sc_eff_render(s))
#define sc_eff_decor(s)         ((s)->sc_render_decor * sc_eff_render(s))
#define sc_eff_under(s)         ((s)->sc_render_under * sc_eff_render(s))
#define sc_eff_veg(s)           ((s)->sc_render_veg * sc_eff_render(s))
#define sc_eff_air(s)           ((s)->sc_render_post_air * sc_eff_post(s))
#define sc_eff_tex(s)           ((s)->sc_render_tex * sc_eff_render(s))
#define sc_eff_tex_vt(s)        ((s)->sc_render_tex_vt * sc_eff_tex(s))
#define sc_eff_aniso(s)         ((s)->sc_render_tex_aniso * sc_eff_tex(s))
#define sc_eff_detail(s)        ((s)->sc_render_tex_detail * sc_eff_tex(s))
#define sc_eff_light(s)         ((s)->sc_render_light * sc_eff_render(s))
#define sc_eff_ibl(s)           ((s)->sc_render_light_ibl * sc_eff_light(s))
#define sc_eff_probes(s)        ((s)->sc_render_light_probes * sc_eff_light(s))
#define sc_eff_shadow(s)        ((s)->sc_render_shadow * sc_eff_render(s))
#define sc_eff_shadow_pages(s)  ((s)->sc_render_shadow_pages * sc_eff_shadow(s))
#define sc_eff_post(s)          ((s)->sc_render_post * sc_eff_render(s))
#define sc_eff_taa(s)           ((s)->sc_render_post_taa * sc_eff_post(s))
#define sc_eff_upscale(s)       ((s)->sc_render_post_upscale * sc_eff_taa(s))
#define sc_eff_lens(s)          ((s)->sc_render_post_lens * sc_eff_taa(s))
#define sc_eff_ao(s)            ((s)->sc_render_post_ao * sc_eff_post(s))
#define sc_eff_ao_res(s)        ((s)->sc_render_post_ao_res * sc_eff_ao(s))

#define sc_flag(eff)            ((eff) > 0.5f)
#define sc_count(eff, max_n)    ((int)((eff) * (float)(max_n) + 0.5f))

void sc_defaults(Scalability *s);                       // everything at 1: the ceiling
void sc_preset(Scalability *s, ScPreset p);
bool sc_load(Scalability *s, const char *path);         // "key = value" lines, # comments; false if the file is missing
bool sc_save(const Scalability *s, const char *path);
