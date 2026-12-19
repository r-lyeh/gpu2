// erode.c: what water has done to the land. Takes the terrain's own noise (src/terrain.c), lets rain run off it for a long time and writes the difference to assets/erosion.bin (gpu2 --eroded reads it):
//   cc -O3 -Isrc -I(SDL3)/include tools/erode.c -lm -lSDL3 -o erode && ./erode assets/erosion.bin [preview.pgm] && python3 tools/pack.py assets/erosion.bin
// Four things, in this order: streams that cut the deeper the more land drains into them (the implicit stream power law, Braun and Willett 2013), slopes that slide until they stand (scree), soil that creeps, and
// a few million drops that each run down, pick up what they can carry and leave it where they slow down (gullies, fans). Then how wet each place is, by the land that drains through it: the forest reads that. And the courses of the
// biggest streams (src/river.c lays water in them).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "terrain.h"
#include "../src/geom.c"                         // (terrain.c and what it needs)
enum { N = 2048 };
static const float DX = GEO_WORLD / N;
static float *h, *h0, *area, *tmp; static int *rec, *ord; static uint8_t *seen;
#define AT(i, k) ((k) * N + (i))
static float rnd(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return (float)(*s >> 8) / 16777216.0f; }
static float sm(float a, float b, float x) { x = (x - a) / (b - a); x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
static float vn(float x, float y) { int i = (int)floorf(x), j = (int)floorf(y); float u = x - i, v = y - j; u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v); float q[4]; for (int c = 0; c < 4; c++) { uint32_t a = (uint32_t)(i + (c & 1)) * 374761393u + (uint32_t)(j + (c >> 1)) * 668265263u; a = (a ^ (a >> 13)) * 1274126177u; q[c] = (float)((a ^ (a >> 16)) & 0xffffff) / 16777216.0f; } return q[0] + (q[1] - q[0]) * u + (q[2] - q[0] + (q[0] - q[1] - q[2] + q[3]) * u) * v; }
// where the water of each cell goes: from the sea and the rim upward, always the lowest open cell next (Barnes' priority flood), so hollows overflow at their lowest edge and none is a dead end
typedef struct Q { float z; int c; } Q;
static Q *heap; static int nh;
static void push(float z, int c) { int i = nh++; while (i && heap[(i - 1) / 2].z > z) { heap[i] = heap[(i - 1) / 2]; i = (i - 1) / 2; } heap[i] = (Q){ z, c }; }
static Q pop(void) { Q r = heap[0], e = heap[--nh]; int i = 0; for (;;) { int a = 2 * i + 1; if (a >= nh) break; if (a + 1 < nh && heap[a + 1].z < heap[a].z) a++; if (heap[a].z >= e.z) break; heap[i] = heap[a]; i = a; } heap[i] = e; return r; }
static int route(void) {
    memset(seen, 0, N * N); nh = 0; int n = 0;
    for (int k = 0; k < N; k++) for (int i = 0; i < N; i++) { const int c = AT(i, k); if (h[c] <= 0.0f || !i || !k || i == N - 1 || k == N - 1) { push(h[c], c); seen[c] = 1; rec[c] = c; } }
    while (nh) {
        const Q q = pop(); ord[n++] = q.c; const int i = q.c % N, k = q.c / N;
        for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) { if ((!a && !b) || i + a < 0 || k + b < 0 || i + a >= N || k + b >= N) continue; const int c = AT(i + a, k + b); if (seen[c]) continue; seen[c] = 1; rec[c] = q.c; push(h[c] > q.z ? h[c] : q.z + 1e-4f, c); }
    }
    for (int j = 0; j < n; j++) {                       // the steepest way down, where there is one (the flood's way is only the first found)
        const int c = ord[j], i = c % N, k = c / N; if (rec[c] == c) continue; float best = 0; int to = rec[c];
        for (int b = -1; b <= 1; b++) for (int a = -1; a <= 1; a++) { if ((!a && !b) || i + a < 0 || k + b < 0 || i + a >= N || k + b >= N) continue; const int e = AT(i + a, k + b); const float s = (h[c] - h[e]) / ((a && b) ? 1.41421f : 1.0f); if (s > best) { best = s; to = e; } }
        rec[c] = to;
    }
    return n;
}
static void drain(int n) {
    for (int c = 0; c < N * N; c++) area[c] = DX * DX;
    for (int pass = 0; pass < 1; pass++) for (int j = n - 1; j >= 0; j--) { const int c = ord[j]; if (rec[c] != c) area[rec[c]] += area[c]; }
}
// the streams: from where most water comes into a lake up along the bigger branch each time, to where little is left
static void streams(FILE *o) {
    enum { MANY = 12, LONG = 400 }; static float p[MANY][LONG][2], w[MANY][2]; static int np[MANY]; int n = 0; uint8_t *near = calloc((size_t)N * N, 1); int *up = malloc((size_t)N * N * 4); if (!near || !up) return;
    for (int c = 0; c < N * N; c++) up[c] = -1;
    for (int c = 0; c < N * N; c++) { const int r = rec[c]; if (r != c && h[c] > 0.0f && (up[r] < 0 || area[c] > area[up[r]])) up[r] = c; }
    while (n < MANY) {
        int best = -1; float most = 9000.0f;
        for (int c = 0; c < N * N; c++) { const int r = rec[c]; if (r == c || h[c] <= 0.0f || h[r] > 0.0f || near[c] || area[c] < most) continue; const float x = (c % N + 0.5f) * DX - GEO_WORLD / 2, z = (c / N + 0.5f) * DX - GEO_WORLD / 2; if (x * x + z * z > 1500.0f * 1500.0f || (x + 136) * (x + 136) + (z + 54) * (z + 54) < 130 * 130) continue; most = area[c]; best = c; }
        if (best < 0) break;
        static int way[LONG * 4], down[80]; int m = 0, nd = 0;
        for (int c = rec[best]; nd < 80 && h[c] > -2.3f;) { down[nd++] = c; int to = c; for (int b = -2; b <= 2; b++) for (int a = -2; a <= 2; a++) { const int i = c % N + a, k = c / N + b; if (i > 0 && k > 0 && i < N && k < N && h[AT(i, k)] < h[to]) to = AT(i, k); } if (to == c) break; c = to; }      // (from the shore into the lake)
        if (nd == 80 || (nd && h[down[nd - 1]] > -1.7f)) { near[best] = 1; continue; }
        while (nd) way[m++] = down[--nd];
        for (int c = best; c >= 0 && m < 360 && area[c] > 2600.0f; c = up[c]) way[m++] = c;
        for (int j = 0; j < m; j++) for (int b = -45; b <= 45; b++) for (int a = -45; a <= 45; a++) { const int i = way[j] % N + a, k = way[j] / N + b; if (i >= 0 && k >= 0 && i < N && k < N) near[AT(i, k)] = 1; }
        near[best] = 1; if (m < 60) continue;
        np[n] = 0; for (int j = m - 1; j >= 0; j -= 5) { float x = 0, z = 0, t = 0; for (int q = -4; q <= 4; q++) { const int e = j + q < 0 ? 0 : j + q >= m ? m - 1 : j + q; x += way[e] % N; z += way[e] / N; t++; } p[n][np[n]][0] = (x / t + 0.5f) * DX - GEO_WORLD / 2; p[n][np[n]][1] = (z / t + 0.5f) * DX - GEO_WORLD / 2; np[n]++; }
        w[n][0] = 0.35f + 0.0035f * sqrtf(area[way[m - 1]]); w[n][1] = 0.35f + 0.0045f * sqrtf(area[best]); fprintf(stderr, "stream %d: %d m, %.0f m2, %.1f to %.1f m wide, from %.1f m, mouth %.0f %.0f\n", n, m * 2, area[best], 2 * w[n][0], 2 * w[n][1], h[way[m - 1]], p[n][np[n] - 1][0], p[n][np[n] - 1][1]); n++;
    }
    fwrite("RIV1", 1, 4, o); fwrite(&n, 4, 1, o); for (int i = 0; i < n; i++) { fwrite(&np[i], 4, 1, o); fwrite(w[i], 4, 2, o); fwrite(p[i], 8, (size_t)np[i], o); } free(near); free(up);
}
int main(int argc, char **argv) {
    const size_t F = (size_t)N * N; h = malloc(F * 4); h0 = malloc(F * 4); area = malloc(F * 4); tmp = malloc(F * 4); rec = malloc(F * 4); ord = malloc(F * 4); seen = malloc(F); heap = malloc(F * sizeof(Q)); float *hard = malloc(F * 4), *keep = malloc(F * 4);
    geo_river_clear();
    for (int k = 0; k < N; k++) for (int i = 0; i < N; i++) {
        const float x = (i + 0.5f) * DX - GEO_WORLD / 2, z = (k + 0.5f) * DX - GEO_WORLD / 2; const int c = AT(i, k);
        h[c] = h0[c] = geo_terrain_height(x, z);
        const float bed = h[c] * 0.05f + 1.7f * vn(x * 0.004f, z * 0.004f); hard[c] = 0.35f + 0.9f * sm(0.35f, 0.75f, 0.6f * vn(x * 0.006f + 9, z * 0.006f) + 0.4f * (bed - floorf(bed)));      // (beds of hard and soft rock: some cliffs stand)
        keep[c] = 1.0f;
    }
    for (int it = 0; it < 26; it++) {                   // streams
        const int n = route(); drain(n);
        for (int j = 0; j < n; j++) { const int c = ord[j], r = rec[c]; if (r == c || h[c] <= 0) continue; const float d = ((c % N != r % N) && (c / N != r / N) ? 1.41421f : 1.0f) * DX, f = 0.046f / hard[c] * powf(area[c], 0.44f) * sm(200, 1500, area[c]) / d; if (h[r] < h[c]) h[c] = (h[c] + f * h[r]) / (1 + f); }
        for (int q = 0; q < 6; q++) {                   // what is too steep slides (scree lies at 36 degrees; hard rock stands)
            memcpy(tmp, h, F * 4);
            for (int k = 1; k < N - 1; k++) for (int i = 1; i < N - 1; i++) { const int c = AT(i, k); const float most = (0.72f + 1.1f * sm(0.6f, 1.1f, hard[c])) * DX; const int nb[4] = { c - 1, c + 1, c - N, c + N }; int lo = -1; float dm = most; for (int e = 0; e < 4; e++) { const float d = h[c] - h[nb[e]]; if (d > dm) { dm = d; lo = nb[e]; } } if (lo >= 0) { const float m = (dm - most) * 0.22f; tmp[c] -= m; tmp[lo] += m; } }
            memcpy(h, tmp, F * 4);
        }
        memcpy(tmp, h, F * 4);                          // soil creeps
        for (int k = 1; k < N - 1; k++) for (int i = 1; i < N - 1; i++) { const int c = AT(i, k); const float l = (h[c - 1] + h[c + 1] + h[c - N] + h[c + N]) * 0.25f - h[c], s = fabsf(h[c + 1] - h[c - 1]) + fabsf(h[c + N] - h[c - N]); tmp[c] = h[c] + l * 0.16f * (1 - sm(1.6f, 4.0f, s)); }
        memcpy(h, tmp, F * 4); fprintf(stderr, "streams %d\n", it);
    }
    uint32_t s = 1234567u; const int DROPS = 1800000;   // drops
    for (int d = 0; d < DROPS; d++) {
        float x = 2 + rnd(&s) * (N - 5), y = 2 + rnd(&s) * (N - 5), vx = 0, vy = 0, sp = 1, w = 1, load = 0;
        for (int t = 0; t < 64; t++) {
            const int i = (int)x, k = (int)y; if (i < 2 || k < 2 || i > N - 4 || k > N - 4) break; const float u = x - i, v = y - k; const int c = AT(i, k); const float a = h[c], b = h[c + 1], e = h[c + N], f = h[c + N + 1], z = (a * (1 - u) + b * u) * (1 - v) + (e * (1 - u) + f * u) * v;
            if (z < 0.05f) break;
            const float gx = (b - a) * (1 - v) + (f - e) * v, gy = (e - a) * (1 - u) + (f - b) * u; vx = vx * 0.35f - gx * 0.65f; vy = vy * 0.35f - gy * 0.65f; const float l = sqrtf(vx * vx + vy * vy); if (l < 1e-5f) break; vx /= l; vy /= l;
            const float X = x + vx, Y = y + vy; const int I = (int)X, K = (int)Y; if (I < 2 || K < 2 || I > N - 4 || K > N - 4) break; const float U = X - I, V = Y - K; const int C = AT(I, K); const float Z = (h[C] * (1 - U) + h[C + 1] * U) * (1 - V) + (h[C + N] * (1 - U) + h[C + N + 1] * U) * V, dz = Z - z;
            const float cap = fmaxf(-dz, 0.02f) * sp * w * 2.4f; float m;
            if (dz > 0 || load > cap) m = dz > 0 ? fminf(dz, load) : (load - cap) * 0.25f; else m = -fminf((cap - load) * 0.22f / (0.6f + hard[c]), -dz);
            load -= m; const float W[4] = { (1 - u) * (1 - v), u * (1 - v), (1 - u) * v, u * v };
            if (m > 0) { h[c] += m * W[0]; h[c + 1] += m * W[1]; h[c + N] += m * W[2]; h[c + N + 1] += m * W[3]; }
            else for (int q = -1; q <= 2; q++) for (int p = -1; p <= 2; p++) { const float r2 = (p - u) * (p - u) + (q - v) * (q - v), g = fmaxf(1 - r2 / 4.0f, 0) * 0.16f; h[AT(i + p, k + q)] += m * g; }
            sp = sqrtf(fmaxf(sp * sp * 0.96f - dz * 1.2f, 0.01f)); w *= 0.975f; x = X; y = Y;
        }
    }
    fprintf(stderr, "drops\n");
    for (int q = 0; q < 3; q++) { memcpy(tmp, h, F * 4); for (int k = 1; k < N - 1; k++) for (int i = 1; i < N - 1; i++) { const int c = AT(i, k); tmp[c] = h[c] * 0.6f + 0.1f * (h[c - 1] + h[c + 1] + h[c - N] + h[c + N]); } memcpy(h, tmp, F * 4); }      // (a 2 m grid shows single cells as teeth)
    { const int n = route(); drain(n); }
    int16_t *d16 = malloc(F * 2); uint8_t *wet = malloc(F); double cut = 0, fill = 0; float most = 0, up = 0;
    for (size_t c = 0; c < F; c++) {
        float d = (h[c] - h0[c]) * sm(-3.0f, 1.0f, h0[c]); const float x = ((int)(c % N) + 0.5f) * DX - GEO_WORLD / 2, z = ((int)(c / N) + 0.5f) * DX - GEO_WORLD / 2, box = sqrtf((x + 136) * (x + 136) + (z + 54) * (z + 54)); d *= sm(45, 110, box);      // (the box's place stays)
        d = d < -60 ? -60 : d > 30 ? 30 : d; d16[c] = (int16_t)lrintf(d * 128); if (d < 0) cut -= d; else fill += d; if (d < most) most = d; if (d > up) up = d;
        const float w = (log2f(area[c]) - 4.0f) / 14.0f; wet[c] = (uint8_t)(255 * (w < 0 ? 0 : w > 1 ? 1 : w));
    }
    for (int q = 0; q < 3; q++) { uint8_t *t = (uint8_t *)tmp; memcpy(t, wet, F); for (int k = 1; k < N - 1; k++) for (int i = 1; i < N - 1; i++) { const int c = AT(i, k); int a = 0; for (int e = -1; e <= 1; e++) for (int b = -1; b <= 1; b++) a += t[c + e * N + b]; wet[c] = (uint8_t)(a / 9); } }      // (the ground beside a stream is damp too)
    fprintf(stderr, "cut %.1f m on average, at most %.1f; filled %.2f, at most %.1f\n", cut / F, -most, fill / F, up);
    FILE *o = fopen(argc > 1 ? argv[1] : "assets/erosion.bin", "wb"); if (!o) return 1; const uint32_t n = N; fwrite("ERO1", 1, 4, o); fwrite(&n, 4, 1, o); fwrite(d16, 2, F, o); fwrite(wet, 1, F, o); streams(o); fclose(o);
    if (argc > 2 && (o = fopen(argv[2], "wb"))) { fprintf(o, "P5\n%d %d\n255\n", N, 2 * N / 2); for (int q = 0; q < 2; q++) for (int k = 0; k < N; k += 2) for (int i = 0; i < N; i += 1) { const float *H = q ? h : h0; const int c = AT(i < N - 1 ? i : N - 2, k < N - 1 ? k : N - 2); const float gx = (H[c + 1] - H[c]) / DX, gz = (H[c + N] - H[c]) / DX, l = (0.6f - gx * 0.6f - gz * 0.5f) / sqrtf(1 + gx * gx + gz * gz); fputc(H[c] < 0 ? 40 : (int)(255 * (l < 0 ? 0 : l > 1 ? 1 : l)), o); } fclose(o); }
    return 0;
}
