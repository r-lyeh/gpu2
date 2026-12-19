// mat4.h (from replay2's editor/engine/mat4.h): 4x4 matrices for 3D (column-major, as GLSL: m[col * 4 + row]); right-handed, y up; clip space as
// SDL_GPU's (x, y -1..1 with y up, depth 0..1). Header only.
#pragma once
#include <math.h>
#include <string.h>

typedef struct mat4 { float m[16]; } mat4;
typedef struct vec3 { float x, y, z; } vec3;

static inline vec3 v3(float x, float y, float z) { return (vec3){ x, y, z }; }
static inline vec3 v3_add(vec3 a, vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline vec3 v3_sub(vec3 a, vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline vec3 v3_scale(vec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float v3_dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline vec3 v3_cross(vec3 a, vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float v3_len(vec3 a) { return sqrtf(v3_dot(a, a)); }
static inline vec3 v3_norm(vec3 a) { float l = v3_len(a); return l > 0 ? v3_scale(a, 1 / l) : a; }

static inline mat4 m4_identity(void) { mat4 r = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } }; return r; }
static inline mat4 m4_mul(mat4 a, mat4 b) {
    mat4 r;
    for (int c = 0; c < 4; c++)
        for (int rr = 0; rr < 4; rr++)
            r.m[c * 4 + rr] = a.m[0 * 4 + rr] * b.m[c * 4 + 0] + a.m[1 * 4 + rr] * b.m[c * 4 + 1] + a.m[2 * 4 + rr] * b.m[c * 4 + 2] + a.m[3 * 4 + rr] * b.m[c * 4 + 3];
    return r;
}
static inline vec3 m4_point(mat4 a, vec3 p) {        // (w assumed 1, not divided)
    return v3(a.m[0] * p.x + a.m[4] * p.y + a.m[8] * p.z + a.m[12], a.m[1] * p.x + a.m[5] * p.y + a.m[9] * p.z + a.m[13],
              a.m[2] * p.x + a.m[6] * p.y + a.m[10] * p.z + a.m[14]);
}
static inline vec3 m4_dir(mat4 a, vec3 d) {
    return v3(a.m[0] * d.x + a.m[4] * d.y + a.m[8] * d.z, a.m[1] * d.x + a.m[5] * d.y + a.m[9] * d.z, a.m[2] * d.x + a.m[6] * d.y + a.m[10] * d.z);
}
// p through a projection: clip (x, y, z, w) -> ndc in out, w returned (<= 0: behind)
static inline float m4_project(mat4 a, vec3 p, vec3 *ndc) {
    float x = a.m[0] * p.x + a.m[4] * p.y + a.m[8] * p.z + a.m[12], y = a.m[1] * p.x + a.m[5] * p.y + a.m[9] * p.z + a.m[13];
    float z = a.m[2] * p.x + a.m[6] * p.y + a.m[10] * p.z + a.m[14], w = a.m[3] * p.x + a.m[7] * p.y + a.m[11] * p.z + a.m[15];
    if (w != 0) *ndc = v3(x / w, y / w, z / w);
    return w;
}

// translation, rotation (radians, applied y, then x, then z: R = Ry Rx Rz, as Replay's transform3d) and scale
static inline mat4 m4_trs(vec3 t, vec3 r, vec3 s) {
    float cx = cosf(r.x), sx = sinf(r.x), cy = cosf(r.y), sy = sinf(r.y), cz = cosf(r.z), sz = sinf(r.z);
    // Ry * Rx * Rz, columns
    float m00 = cy * cz + sy * sx * sz, m01 = cx * sz, m02 = -sy * cz + cy * sx * sz;
    float m10 = -cy * sz + sy * sx * cz, m11 = cx * cz, m12 = sy * sz + cy * sx * cz;
    float m20 = sy * cx, m21 = -sx, m22 = cy * cx;
    mat4 m = { { m00 * s.x, m01 * s.x, m02 * s.x, 0, m10 * s.y, m11 * s.y, m12 * s.y, 0, m20 * s.z, m21 * s.z, m22 * s.z, 0, t.x, t.y, t.z, 1 } };
    return m;
}
static inline mat4 m4_look_at(vec3 eye, vec3 at, vec3 up) {
    vec3 f = v3_norm(v3_sub(at, eye)), s = v3_norm(v3_cross(f, up));
    if (v3_len(s) == 0) s = v3_norm(v3_cross(f, v3(0, 0, 1)));
    vec3 u = v3_cross(s, f);
    mat4 m = { { s.x, u.x, -f.x, 0, s.y, u.y, -f.y, 0, s.z, u.z, -f.z, 0, -v3_dot(s, eye), -v3_dot(u, eye), v3_dot(f, eye), 1 } };
    return m;
}
// perspective: fovy in degrees, depth 0 (near) .. 1 (far)
static inline mat4 m4_perspective(float fovy_deg, float aspect, float n, float f) {
    float t = 1 / tanf(fovy_deg * 3.14159265f / 360);
    mat4 m = { { t / aspect, 0, 0, 0, 0, t, 0, 0, 0, 0, f / (n - f), -1, 0, 0, n * f / (n - f), 0 } };
    return m;
}
// orthographic: a box -w/2..w/2, -h/2..h/2, depth n..f -> 0..1
static inline mat4 m4_ortho(float w, float h, float n, float f) {
    mat4 m = { { 2 / w, 0, 0, 0, 0, 2 / h, 0, 0, 0, 0, 1 / (n - f), 0, 0, 0, n / (n - f), 1 } };
    return m;
}
static inline mat4 m4_transpose(mat4 a) { mat4 r; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) r.m[i * 4 + j] = a.m[j * 4 + i]; return r; }
static inline mat4 m4_inverse(mat4 a) {               // (general; a singular one gives identity)
    const float *m = a.m;
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (det == 0) return m4_identity();
    mat4 r;
    for (int i = 0; i < 16; i++) r.m[i] = inv[i] / det;
    return r;
}
