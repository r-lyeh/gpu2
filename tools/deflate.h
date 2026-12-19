// deflate.h: zlib's format with Huffman codes of each block's own (stb_image_write only has the fixed ones: a fifth larger). For tools/bake.c; stbi_zlib_decode reads it back
#include <stdlib.h>
#include <string.h>
typedef struct { unsigned char *p; size_t n, cap; unsigned long long bits; int nb; } DfOut;
static void df_put(DfOut *o, unsigned v, int n) {
    o->bits |= (unsigned long long)v << o->nb; o->nb += n;
    while (o->nb >= 8) { if (o->n == o->cap) { o->cap = o->cap * 2 + 4096; o->p = (unsigned char *)realloc(o->p, o->cap); } o->p[o->n++] = (unsigned char)o->bits; o->bits >>= 8; o->nb -= 8; }
}
static unsigned df_rev(unsigned v, int n) { unsigned r = 0; while (n--) { r = r << 1 | (v & 1); v >>= 1; } return r; }
typedef struct { unsigned f; int s; } DfSym;
static int df_by(const void *a, const void *b) { const DfSym *x = (const DfSym *)a, *y = (const DfSym *)b; return x->f != y->f ? (x->f < y->f ? -1 : 1) : x->s - y->s; }
static void df_code(const unsigned *freq, int n, int most, unsigned char *len, unsigned *code) {      // the lengths (Huffman; too long ones are evened out), then the canonical codes, bit-reversed
    DfSym q[288]; int m = 0; memset(len, 0, (size_t)n); for (int i = 0; i < n; i++) if (freq[i]) { q[m].f = freq[i]; q[m++].s = i; }
    if (m == 1) { q[m].f = 1; q[m].s = q[0].s ? 0 : 1; m++; }
    int count[64] = { 0 };
    if (m) {
        qsort(q, (size_t)m, sizeof *q, df_by); unsigned long long w[576]; int up[576], a = 0, b = m, e = m; for (int i = 0; i < m; i++) w[i] = q[i].f;
        for (; e < 2 * m - 1; e++) { int c[2]; for (int k = 0; k < 2; k++) c[k] = a < m && (b >= e || w[a] <= w[b]) ? a++ : b++; w[e] = w[c[0]] + w[c[1]]; up[c[0]] = up[c[1]] = e; }
        int dep[576]; dep[2 * m - 2] = 0; for (int i = 2 * m - 3; i >= 0; i--) { dep[i] = dep[up[i]] + 1; if (i < m) count[dep[i] < 63 ? dep[i] : 63]++; }
        for (int i = 63; i > most; i--) { count[most] += count[i]; count[i] = 0; }
        unsigned long long k = 0; for (int i = 1; i <= most; i++) k += (unsigned long long)count[i] << (most - i);
        while (k > 1ull << most) { count[most]--; for (int i = most - 1; i > 0; i--) if (count[i]) { count[i]--; count[i + 1] += 2; break; } k--; }
        int at = 0; for (int i = most; i > 0; i--) for (int c = count[i]; c > 0; c--) len[q[at++].s] = (unsigned char)i;      // (the rarest have the longest)
    }
    unsigned next[17] = { 0 }, c = 0; count[0] = 0; for (int i = 1; i <= most; i++) { c = (c + (unsigned)count[i - 1]) << 1; next[i] = c; }
    for (int i = 0; i < n; i++) code[i] = len[i] ? df_rev(next[len[i]]++, len[i]) : 0;
}
static const unsigned short DF_L[30] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258,259 }, DF_D[31] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577,32769 };
static int df_lx(int s) { return s < 8 || s == 28 ? 0 : (s - 4) / 4; }
static int df_dx(int s) { return s < 4 ? 0 : (s - 2) / 2; }
static unsigned char *df_zlib(const unsigned char *d, size_t n, size_t *out) {
    enum { BLOCK = 1 << 16, WIN = 32768, TRY = 160 };
    DfOut o = { 0 }; df_put(&o, 0x78, 8); df_put(&o, 0xda, 8);
    int *head = (int *)malloc(sizeof(int) << 16), *prev = (int *)malloc(sizeof(int) * WIN); unsigned *tok = (unsigned *)malloc(sizeof(unsigned) * BLOCK); if (!head || !prev || !tok) { free(head); free(prev); free(tok); return NULL; }
    for (int i = 0; i < 65536; i++) head[i] = -1;
    #define DF_H(i) ((((unsigned)d[i] | (unsigned)d[(i) + 1] << 8 | (unsigned)d[(i) + 2] << 16) * 2654435761u) >> 16)
    #define DF_IN(i) do { if ((i) + 2 < n) { const unsigned h_ = DF_H(i); prev[(i) & (WIN - 1)] = head[h_]; head[h_] = (int)(i); } } while (0)
    size_t i = 0; int kept = 0, kd = 0;                 // kept: the match that the byte before had put off
    for (int last = 0; !last;) {
        int nt = 0; unsigned lf[286] = { 0 }, df[30] = { 0 };
        while (nt < BLOCK - 2 && i < n) {
            int best = 2, bd = 0;
            if (i + 2 < n) { int p = head[DF_H(i)]; const int most = n - i < 258 ? (int)(n - i) : 258;
                for (int t = 0; t < TRY && p >= 0 && i - (size_t)p <= WIN; t++) { if (best >= most) break; if (d[(size_t)p + (size_t)best] == d[i + (size_t)best]) { int l = 0; while (l < most && d[(size_t)p + (size_t)l] == d[i + (size_t)l]) l++; if (l > best) { best = l; bd = (int)(i - (size_t)p); } } const int q = prev[p & (WIN - 1)]; if (q >= p) break; p = q; } }
            if (best == 3 && bd > 4096) { best = 2; bd = 0; }
            if (kept && kept >= (bd ? best : 0)) {      // the one before was as good: it is taken, from the byte before
                tok[nt++] = (unsigned)kept << 16 | (unsigned)kd; for (size_t e = i - 1 + (size_t)kept; i < e; i++) DF_IN(i); kept = 0; continue; }
            if (kept) tok[nt++] = d[i - 1];
            DF_IN(i);
            if (bd) { kept = best; kd = bd; } else { kept = 0; tok[nt++] = d[i]; }
            i++;
        }
        if (i >= n) { if (kept) { tok[nt++] = d[i - 1]; kept = 0; } last = 1; }      // (put off at the very end: one byte is left of it at most)
        for (int k = 0; k < nt; k++) if (tok[k] >> 16) { int s = 0; while (DF_L[s + 1] <= tok[k] >> 16) s++; lf[257 + s]++; s = 0; while (DF_D[s + 1] <= (tok[k] & 0xffff)) s++; df[s]++; } else lf[tok[k]]++;
        lf[256] = 1; unsigned char ll[286 + 30], cl[19]; unsigned lc[286], dc[30], cc[19], cf[19] = { 0 }; df_code(lf, 286, 15, ll, lc); unsigned char dl[30]; df_code(df, 30, 15, dl, dc);
        int nl = 286, nd = 30; while (nl > 257 && !ll[nl - 1]) nl--; while (nd > 1 && !dl[nd - 1]) nd--;
        memmove(ll + nl, dl, (size_t)nd); struct { unsigned char s, x; } r[320]; int nr = 0;
        for (int k = 0; k < nl + nd;) { int c = 1; while (k + c < nl + nd && ll[k + c] == ll[k]) c++;
            if (!ll[k] && c >= 3) { c = c > 138 ? 138 : c; r[nr].s = c > 10 ? 18 : 17; r[nr++].x = (unsigned char)(c > 10 ? c - 11 : c - 3); }
            else if (c >= 4) { c = c > 7 ? 7 : c; r[nr].s = ll[k]; r[nr++].x = 0; r[nr].s = 16; r[nr++].x = (unsigned char)(c - 4); }
            else { c = 1; r[nr].s = ll[k]; r[nr++].x = 0; }
            k += c; }
        for (int k = 0; k < nr; k++) cf[r[k].s]++;
        df_code(cf, 19, 7, cl, cc); static const unsigned char O[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 }; int nc = 19; while (nc > 4 && !cl[O[nc - 1]]) nc--;
        df_put(&o, (unsigned)last, 1); df_put(&o, 2, 2); df_put(&o, (unsigned)nl - 257, 5); df_put(&o, (unsigned)nd - 1, 5); df_put(&o, (unsigned)nc - 4, 4); for (int k = 0; k < nc; k++) df_put(&o, cl[O[k]], 3);
        for (int k = 0; k < nr; k++) { df_put(&o, cc[r[k].s], cl[r[k].s]); if (r[k].s > 15) df_put(&o, r[k].x, r[k].s == 16 ? 2 : r[k].s == 17 ? 3 : 7); }
        df_code(lf, 286, 15, ll, lc);                   // (its tail was lent to the distances)
        for (int k = 0; k < nt; k++) {
            if (!(tok[k] >> 16)) { df_put(&o, lc[tok[k]], ll[tok[k]]); continue; }
            const int L = (int)(tok[k] >> 16), D = (int)(tok[k] & 0xffff); int s = 0; while (DF_L[s + 1] <= L) s++; df_put(&o, lc[257 + s], ll[257 + s]); df_put(&o, (unsigned)(L - DF_L[s]), df_lx(s));
            s = 0; while (DF_D[s + 1] <= D) s++; df_put(&o, dc[s], dl[s]); df_put(&o, (unsigned)(D - DF_D[s]), df_dx(s));
        }
        df_put(&o, lc[256], ll[256]);
    }
    if (o.nb) df_put(&o, 0, 8 - o.nb);
    unsigned a = 1, b = 0; for (size_t k = 0; k < n; k++) { a = (a + d[k]) % 65521; b = (b + a) % 65521; } for (int k = 24; k >= 0; k -= 8) df_put(&o, (b << 16 | a) >> k & 255, 8);
    free(head); free(prev); free(tok); *out = o.n; return o.p;
    #undef DF_H
    #undef DF_IN
}
