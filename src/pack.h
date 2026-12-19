// pack.h: the vertex format, 24 bytes where kit.gpu's was 64. Integrated GPUs live and die by memory bandwidth.
//
//   position   3 x float32      (12)   (chunk-local quantization comes with the terrain)
//   normal     octahedral, 2 x snorm16 (4)
//   tangent    octahedral, 2 x snorm16 (4)   the bitangent's sign goes in the uv's top bit, see GeoVertex
//   uv         2 x float16      (4)
//
// Header only and SDL-free (tests/test.c round-trips it without a window).
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct GeoVertex {
    float    p[3];
    int16_t  n[2];
    int16_t  t[2];
    uint16_t uv[2];
} GeoVertex;

static inline int16_t geo__snorm16(float x) {
    x = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x;
    return (int16_t)lrintf(x * 32767.0f);
}

// a unit vector -> octahedral, 2 x snorm16
static inline void geo_oct_pack(const float v[3], int16_t out[2]) {
    float l = fabsf(v[0]) + fabsf(v[1]) + fabsf(v[2]);
    float x = v[0] / l, y = v[1] / l, z = v[2] / l;
    if (z < 0.0f) {
        float ox = (1.0f - fabsf(y)) * (x >= 0.0f ? 1.0f : -1.0f);
        float oy = (1.0f - fabsf(x)) * (y >= 0.0f ? 1.0f : -1.0f);
        x = ox; y = oy;
    }
    out[0] = geo__snorm16(x);
    out[1] = geo__snorm16(y);
}

static inline void geo_oct_unpack(const int16_t in[2], float v[3]) {
    float x = (float)in[0] / 32767.0f, y = (float)in[1] / 32767.0f;
    float z = 1.0f - fabsf(x) - fabsf(y);
    if (z < 0.0f) {
        float ox = (1.0f - fabsf(y)) * (x >= 0.0f ? 1.0f : -1.0f);
        float oy = (1.0f - fabsf(x)) * (y >= 0.0f ? 1.0f : -1.0f);
        x = ox; y = oy;
    }
    float l = sqrtf(x * x + y * y + z * z);
    v[0] = x / l; v[1] = y / l; v[2] = z / l;
}

// float32 <-> float16 (round to nearest even; overflow -> inf, tiny -> subnormal or 0)
static inline uint16_t geo_f16_pack(float f) {
    uint32_t b; memcpy(&b, &f, 4);
    uint32_t sign = (b >> 16) & 0x8000u, e = (b >> 23) & 0xffu, m = b & 0x7fffffu;
    if (e == 0xffu) return (uint16_t)(sign | 0x7c00u | (m ? 0x200u : 0u));         // inf, nan
    int ne = (int)e - 127 + 15;
    if (ne >= 31) return (uint16_t)(sign | 0x7c00u);                                // overflow
    if (ne <= 0) {                                                                  // subnormal half, or zero
        if (ne < -10) return (uint16_t)sign;
        m |= 0x800000u;
        uint32_t shift = (uint32_t)(14 - ne), h = m >> shift, rem = m & ((1u << shift) - 1u), half = 1u << (shift - 1);
        if (rem > half || (rem == half && (h & 1u))) h++;
        return (uint16_t)(sign | h);
    }
    uint32_t h = (uint32_t)ne << 10 | (m >> 13), rem = m & 0x1fffu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) h++;                         // (a carry into the exponent is correct)
    return (uint16_t)(sign | h);
}

static inline float geo_f16_unpack(uint16_t h) {
    uint32_t sign = (uint32_t)(h & 0x8000u) << 16, e = (h >> 10) & 0x1fu, m = h & 0x3ffu, b;
    if (e == 0) {
        if (m == 0) b = sign;
        else { int s = 0; while (!(m & 0x400u)) { m <<= 1; s++; } m &= 0x3ffu; b = sign | (uint32_t)(127 - 15 - s + 1) << 23 | m << 13; }
    } else if (e == 31) b = sign | 0x7f800000u | m << 13;
    else b = sign | (e + 127 - 15) << 23 | m << 13;
    float f; memcpy(&f, &b, 4);
    return f;
}

// tangent: xyz = direction, w = bitangent sign (+1 / -1). The sign is stored in the lowest bit of t[1], which costs the tangent
// 1/32767 of precision on one axis and saves a whole extra field.
static inline void geo_vertex_pack(GeoVertex *o, const float p[3], const float n[3], const float t[4], const float uv[2]) {
    memcpy(o->p, p, sizeof o->p);
    geo_oct_pack(n, o->n);
    geo_oct_pack(t, o->t);
    o->t[1] = (int16_t)((o->t[1] & ~1) | (t[3] < 0.0f ? 1 : 0));
    o->uv[0] = geo_f16_pack(uv[0]);
    o->uv[1] = geo_f16_pack(uv[1]);
}

static inline void geo_vertex_unpack(const GeoVertex *v, float p[3], float n[3], float t[4], float uv[2]) {
    memcpy(p, v->p, sizeof v->p);
    geo_oct_unpack(v->n, n);
    int16_t tt[2] = { v->t[0], (int16_t)(v->t[1] & ~1) };
    geo_oct_unpack(tt, t);
    t[3] = (v->t[1] & 1) ? -1.0f : 1.0f;
    uv[0] = geo_f16_unpack(v->uv[0]);
    uv[1] = geo_f16_unpack(v->uv[1]);
}
