// bake.c: makes the files in assets/ anew from the recipes in library/, when somebody asks for it (gpu2 --bake [NAME..]). The game itself runs no recipe: it only reads what lies in assets/.
// The compiler of the recipes is inside (3rd/c2/c2.h and MIR), so nothing has to be installed. src/demo.c builds this program the first time, into .build/, and again when one of its parts is newer:
//   cc -O2 -DNDEBUG -fno-tree-sra tools/bake.c 3rd/c2/3rd/mir.c 3rd/c2/3rd/mir-gen.c -lm -ldl -lpthread -o .build/bake      (Windows: tools/bake.bat)
// A new file takes the old one's place only when its recipe has run to the end; one that comes out the same is left alone.
#define C2_IMPLEMENTATION
#include "../3rd/c2/c2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "deflate.h"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#include "../3rd/stb/stb_image.h"

static const struct { const char *name, *recipe, *out; int pack, how; const char *what; } T[] = {      // how: 0 with all, 1 only when named
    { "flora",  "library/scene/flora.c2",  "assets/flora.bin",  1, 0, "trees, plants, ruins, castles, all that stands on the land" },
    { "sounds", "library/scene/sounds.c2", "assets/sounds.bin", 1, 0, "the 67 sounds" },
    { "corner", "library/scene/corner.c2", "assets/corner.glb", 0, 0, "a street corner (a model to look at)" },
    { "world",  "library/world/valley.c2", "assets/world.txt",  0, 1, "the valley (a text: changes made by hand are lost)" },
    { "lake",   "library/world/lake.c2",   "assets/lake.txt",   0, 1, "the lake" },
    { "north",  "library/world/north.c2",  "assets/north.txt",  0, 1, "the moor" } };
enum { TN = sizeof T / sizeof *T };

static unsigned char *load(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); const long l = ftell(f); fseek(f, 0, SEEK_SET); unsigned char *d = (unsigned char *)malloc((size_t)l + 1);
    if (d && fread(d, 1, (size_t)l, f) != (size_t)l) { free(d); d = NULL; }
    fclose(f); *n = (size_t)l; return d;
}
static double now(void) { struct timespec t; timespec_get(&t, TIME_UTC); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static int bake(int k) {
    const double t0 = now(); char tmp[96]; snprintf(tmp, sizeof tmp, "%s.new", T[k].out);
    printf("%-7s %s -> %s\n", T[k].name, T[k].recipe, T[k].out); fflush(stdout);
    C2 *c = C2_new(); C2_include_dir(c, "library"); C2_include_dir(c, "3rd/c2"); C2_set_opt_level(c, 3);
    const char *err = C2_compile_file(c, T[k].recipe); if (*err) { fprintf(stderr, "%s\n", err); C2_delete(c); return 1; }
    char *av[3] = { (char *)T[k].recipe, tmp, NULL }; const int rc = C2_run_main(c, 2, av); fflush(stdout); C2_delete(c);
    size_t n = 0, on = 0; unsigned char *d = rc ? NULL : load(tmp, &n);
    if (!d || !n) { fprintf(stderr, "%s: the recipe failed (%d): %s stays as it was\n", T[k].name, rc, T[k].out); free(d); remove(tmp); return 1; }
    unsigned char *o = load(T[k].out, &on); size_t file = on;       // (what is in them is compared, not how it was packed)
    if (o && on > 8 && !memcmp(o, "FLRZ", 4)) { unsigned size; memcpy(&size, o + 4, 4); int got = 0; char *u = stbi_zlib_decode_malloc_guesssize((const char *)o + 8, (int)on - 8, (int)size, &got); free(o); o = (unsigned char *)u; on = u ? (size_t)got : 0; }
    const int same = o && on == n && !memcmp(d, o, n); free(o); if (same) remove(tmp);
    if (!same && T[k].pack) {                           // = tools/pack.py: "FLRZ", the size, then zlib
        size_t zn = 0; unsigned char *z = n < 0x7fffffff ? df_zlib(d, n, &zn) : NULL; FILE *f = z ? fopen(tmp, "wb") : NULL; const unsigned size = (unsigned)n;
        int ok = f && fwrite("FLRZ", 1, 4, f) == 4 && fwrite(&size, 1, 4, f) == 4 && fwrite(z, 1, zn, f) == zn; if (f && fclose(f)) ok = 0;
        free(z); if (!ok) { free(d); fprintf(stderr, "%s: could not write %s\n", T[k].name, tmp); remove(tmp); return 1; }
        file = zn + 8;
    } else if (!same) file = n;
    free(d);
    if (!same) { remove(T[k].out); if (rename(tmp, T[k].out)) { fprintf(stderr, "%s: could not put %s in its place (is the game open?): the new one is %s\n", T[k].name, T[k].out, tmp); return 1; } }
    printf("%-7s %s, %.1f MB, %.1f s\n\n", T[k].name, same ? "the same as before" : "done", (double)file / 1e6, now() - t0); fflush(stdout); return 0;
}
int main(int argc, char **argv) {
    int bad = 0, all = argc < 2;
    for (int i = 1; i < argc; i++) {
        int k = 0; while (k < TN && strcmp(argv[i], T[k].name)) k++;
        if (!strcmp(argv[i], "worlds")) { for (int j = 0; j < TN; j++) if (T[j].how) bad += bake(j); }
        else if (!strcmp(argv[i], "all")) all = 1;
        else if (k == TN) { printf("gpu2 --bake [NAME..]: the files in assets/ anew from their recipes. Without a name: those marked *.\n\n"); for (int j = 0; j < TN; j++) printf("  %c %-7s %s: %s\n", T[j].how ? ' ' : '*', T[j].name, T[j].out, T[j].what); printf("    worlds  the last three together\n"); return !!strcmp(argv[i], "list"); }
        else bad += bake(k);
    }
    if (all) for (int k = 0; k < TN; k++) if (!T[k].how) bad += bake(k);
    if (bad) fprintf(stderr, "%d of them failed\n", bad);
    return bad != 0;
}
