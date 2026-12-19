// scal.c: the scalability tree's file and presets (see scal.h)
#include <stdio.h>
#include <string.h>
#include "scal.h"

void sc_defaults(Scalability *s) {
#define X(f) s->f = 1.0f;
    SC_NODES(X)
#undef X
}

void sc_preset(Scalability *s, ScPreset p) {
    sc_defaults(s);
    switch (p) {
    case SC_LOW:    s->sc_render_res_boost = 0.0f; s->sc_render_res = 0.0f; s->sc_render_geom = 0.5f; s->sc_render_tex_aniso = 0.0f; s->sc_render_tex_detail = 0.5f;
                    s->sc_render_light_ibl = 0.0f; s->sc_render_shadow_pages = 0.25f; s->sc_render_post_taa = 0.0f; s->sc_render_post_upscale = 0.0f;
                    s->sc_render_post_ao = 0.0f; break;
    case SC_MEDIUM: s->sc_render_res_boost = 0.0f; s->sc_render_res = 0.5f; s->sc_render_geom = 0.75f; s->sc_render_tex_aniso = 0.25f;
                    s->sc_render_shadow_pages = 0.5f; s->sc_render_post_ao_res = 0.5f; break;
    case SC_HIGH:   s->sc_render_res_boost = 0.5f; s->sc_render_tex_aniso = 0.5f; s->sc_render_post_ao_res = 0.5f; break;
    case SC_ULTRA:  break;
    }
}

bool sc_load(Scalability *s, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        const char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';' || *p == '\n' || *p == '\r' || *p == '\0') continue;
        char key[128]; float v;
        if (sscanf(p, "%127s = %f", key, &v) != 2) continue;
#define X(n) if (!strcmp(key, #n)) { s->n = v; continue; }
        SC_NODES(X)
#undef X
    }
    fclose(f);
    return true;
}

bool sc_save(const Scalability *s, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "# scalability: each value in [0..1]; a node's effective value is itself times its parents' (sc_render_x_y: sc_render_x, sc_render, sc)\n"
               "# this file is the ceiling: the planner lowers values under it when the GPU is over budget and raises them back up to it\n");
#define X(n) fprintf(f, "%s = %.3f\n", #n, s->n);
    SC_NODES(X)
#undef X
    fclose(f);
    return true;
}
