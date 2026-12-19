// vector.h: a growable array of any type, as a plain pointer (stb_ds style). C99, header only, public domain.
// The length and capacity live just before the first element, so v[i] works as for any array, and a NULL
// pointer is an empty vector. The macros expand where they're used: memory comes from that code's own malloc
// (a plugin's from its arena), so a vector is freed by the code that grew it.
//
//   int *v = NULL;                        // empty
//   vec_push(v, 42);                      // grows as needed (doubling)
//   for (int i = 0; i < vec_len(v); i++) use(v[i]);
//   vec_insert(v, 0, 7); vec_del(v, 1);   // in the middle: the rest move
//   int top = vec_pop(v);                 // (not on an empty one)
//   vec_free(v);                          // back to NULL
#pragma once
#include <stdlib.h>
#include <string.h>

typedef struct vec__hdr { int len, cap; } vec__hdr;

#define vec__h(v)           ((vec__hdr *)(void *)(v) - 1)
#define vec_len(v)          ((v) ? vec__h(v)->len : 0)
#define vec_cap(v)          ((v) ? vec__h(v)->cap : 0)
#define vec_push(v, x)      (vec__fit((void **)&(v), sizeof *(v), vec_len(v) + 1), (v)[vec__h(v)->len++] = (x))
#define vec_pop(v)          ((v)[--vec__h(v)->len])
#define vec_last(v)         ((v)[vec__h(v)->len - 1])
#define vec_clear(v)        ((v) ? (void)(vec__h(v)->len = 0) : (void)0)
#define vec_free(v)         ((v) ? (free(vec__h(v)), (v) = NULL, (void)0) : (void)0)
#define vec_reserve(v, n)   vec__fit((void **)&(v), sizeof *(v), (n))
#define vec_resize(v, n)    (vec__fit((void **)&(v), sizeof *(v), (n)), vec__h(v)->len = (n))   // (new elements: not set)
#define vec_del(v, i)       (memmove(&(v)[i], &(v)[(i) + 1], sizeof *(v) * (size_t)(vec__h(v)->len - (i) - 1)), vec__h(v)->len--)
#define vec_del_first(v, n) (memmove(&(v)[0], &(v)[n], sizeof *(v) * (size_t)(vec__h(v)->len - (n))), vec__h(v)->len -= (n))
#define vec_insert(v, i, x) (vec__fit((void **)&(v), sizeof *(v), vec_len(v) + 1), \
                             memmove(&(v)[(i) + 1], &(v)[i], sizeof *(v) * (size_t)(vec__h(v)->len - (i))), \
                             vec__h(v)->len++, (v)[i] = (x))

static inline void vec__fit(void **pv, size_t size, int need) {   // room for need elements (at least)
    vec__hdr *h = *pv ? vec__h(*pv) : NULL;
    int cap = h ? h->cap : 0;
    if (need <= cap) return;
    int c = cap ? cap * 2 : 8;
    while (c < need) c *= 2;
    vec__hdr *n = (vec__hdr *)realloc(h, sizeof(vec__hdr) + size * (size_t)c);
    if (!h) n->len = 0;
    n->cap = c;
    *pv = n + 1;
}
