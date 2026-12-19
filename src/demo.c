// demo.c: a standalone host (built when GPU2_DEMO is defined): a window, the renderer, a fly camera, and the planner's numbers in
// the title bar.
//   gpu2.exe [--debug] [--novsync] [--shots] [--serve] [--headless] [--scotland] [--sponza] [--blades B1,B2,B3] [--radius R1,R2,R3] (a batch file turns the commas into spaces: that works too) [--heightmap PNG] [--paint PNG] [MODEL]      --scotland: the Scotland world (assets/scotland_height.png and _paint.png, tools/scotland.py)   --shots: waits for the quality level to settle at 100%, presses F9 by itself, and quits when the screenshots are done
//                                                           --serve: runs the tickets dropped into out/ (src/serve.c); tools/host.bat keeps it built and running
//   click: capture the mouse   arrows: look   WASD: move   Q/C: down, E: up   Shift: fast   Esc: the links in the corner on and off (and frees the mouse)
//   F1/F2/F3: AO / probes / point shadow off   F4: the floor's albedo from a function / from its png   Enter: one screenshot into out/shots/ with the camera hidden in it (Shift+Enter: drawn anew in 1920 x 1080; Ctrl+Enter: as if the GPU had no limit; Ctrl+Shift+Enter: both. These take from seconds to a minute)   Space: a quick tour (camera places, suns, lights, water; any movement key ends it; Shift+Space: the tour with a screenshot in each step; Space again: the next step; Home/Backspace: back to the start view)   L: a light at the camera (again: its kind; wheel: intensity, Shift+wheel: radius, until the camera moves)   wheel otherwise: the sun around the day   F9: every anchor x every debug mode into out/, and docs/README.png
#include "common.h"

// an r_src function: the floor's albedo made in code (a 8 x 8 checker, orange and teal, with a soft shade across each square)
static uint8_t *checker(int *w, int *h, void *user) {
    (void)user;
    *w = *h = 256;
    uint8_t *px = (uint8_t *)SDL_malloc(256 * 256 * 4);
    if (!px) return NULL;
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            int odd = ((x / 32) + (y / 32)) & 1;
            float shade = 0.75f + 0.25f * ((float)(x % 32) / 32.0f);
            uint8_t *p = px + ((size_t)y * 256 + (size_t)x) * 4;
            p[0] = (uint8_t)((odd ? 230.0f : 30.0f) * shade);
            p[1] = (uint8_t)((odd ? 120.0f : 150.0f) * shade);
            p[2] = (uint8_t)((odd ? 40.0f : 160.0f) * shade);
            p[3] = 255;
        }
    return px;
}

// ---- camera anchors for the F9 screenshots: places worth looking at, found in the terrain itself (the terrain is procedural, so no fixed coordinates)
typedef struct Anchor { const char *name; vec3 pos; float yaw, pitch; } Anchor;

#ifndef GPU2_SOUND
#define GPU2_SOUND 0                    // the sound (src/sound.c, library/sound) is not built in: 1, or /DGPU2_SOUND=1, brings it back with its slider, --mute and the ticket `listen`
#endif
#if GPU2_SOUND
#include "sound.c"
#endif
#include "day.c"
#include "ui.c"

static void look_yp(vec3 from, vec3 to, float *yaw, float *pitch) {
    vec3 d = v3_sub(to, from);
    *yaw = atan2f(d.x, -d.z);                           // yaw 0 looks down -z
    *pitch = atan2f(d.y, sqrtf(d.x * d.x + d.z * d.z));
}

static float terrain_slope(float x, float z) {          // 0: flat, 1: a wall (the bake's measure: 1 - n.y)
    const float e = 3.0f;
    float hx = geo_terrain_height(x + e, z) - geo_terrain_height(x - e, z), hz = geo_terrain_height(x, z + e) - geo_terrain_height(x, z - e);
    return 1.0f - 2.0f * e / sqrtf(hx * hx + 4.0f * e * e + hz * hz);
}

// a camera `dist` m from the ground point (px, pz) on the side of the model, `up` m above the ground there, looking at the point (raised by `rise`)
static Anchor ground_anchor(const char *name, float px, float pz, const float mp[3], float dist, float up, float rise) {
    float dx = mp[0] - px, dz = mp[2] - pz, l = sqrtf(dx * dx + dz * dz);
    if (l < 1.0f) { dx = 0.0f; dz = 1.0f; l = 1.0f; }
    float cx = px + dx / l * dist, cz = pz + dz / l * dist;
    float hc = geo_terrain_height(cx, cz), hp = geo_terrain_height(px, pz);
    Anchor a = { name, v3(cx, (hc > hp ? hc : hp) + up, cz), 0.0f, 0.0f };      // (never below the target's own height: no looking up a wall)
    look_yp(a.pos, v3(px, geo_terrain_height(px, pz) + rise, pz), &a.yaw, &a.pitch);
    return a;
}

// scan the ground around the origin for the spots: the steepest rock slope, the highest peak, flat sand, flat meadow
static int find_anchors_(Anchor *out, const float mp[3]) {
    float rock_s = -1.0f, rx = 0, rz = 0, peak = -1e9f, qx = 0, qz = 0, sand_s = 1e9f, sx = 0, sz = 0, mead_s = 1e9f, mx = 0, mz = 0;
    for (float z = -900.0f; z <= 900.0f; z += 10.0f)
        for (float x = -900.0f; x <= 900.0f; x += 10.0f) {
            float y = geo_terrain_height(x, z), sl = terrain_slope(x, z);
            if (y > 8.0f && y < 80.0f && sl > rock_s) { rock_s = sl; rx = x; rz = z; }
            if (y > peak) { peak = y; qx = x; qz = z; }
            if (y > -2.0f && y < 3.0f && sl < sand_s) { sand_s = sl; sx = x; sz = z; }
            if (y > 12.0f && y < 40.0f && sl < mead_s) { mead_s = sl; mx = x; mz = z; }
        }
    int n = 0;
    Anchor a;
    a.name = "box"; a.pos = v3(mp[0] + 6.44f, mp[1] + 15.38f, mp[2] + 39.90f); a.yaw = -0.144f; a.pitch = -0.066f; out[n++] = a;       // the hero view, in front of the open side (the start view too)
    a.name = "box_inside"; a.pos = v3(mp[0], mp[1] + 10.0f, mp[2] + 12.0f); look_yp(a.pos, v3(mp[0], mp[1] + 9.0f, mp[2] - 14.0f), &a.yaw, &a.pitch); out[n++] = a;
    a.name = "box_low"; a.pos = v3(mp[0] + 14.0f, mp[1] + 3.0f, mp[2] + 46.0f); look_yp(a.pos, v3(mp[0], mp[1] + 6.0f, mp[2]), &a.yaw, &a.pitch); out[n++] = a;
    out[n++] = ground_anchor("meadow", mx, mz, mp, 14.0f, 2.2f, 0.0f);
    out[n++] = ground_anchor("meadow_close", mx, mz, mp, 4.0f, 2.2f, 0.0f);      // (close: a pixel is a few centimetres, the detail textures are at their sharpest)
    out[n++] = ground_anchor("sand", sx, sz, mp, 14.0f, 2.2f, 0.0f);
    out[n++] = ground_anchor("sand_close", sx, sz, mp, 4.0f, 2.2f, 0.0f);
    out[n++] = ground_anchor("rock", rx, rz, mp, 22.0f, 6.0f, 2.0f);
    out[n++] = ground_anchor("rock_close", rx, rz, mp, 7.0f, 3.0f, 1.0f);
    out[n++] = ground_anchor("peak", qx, qz, mp, 90.0f, 25.0f, 0.0f);
    a.name = "vista"; a.pos = v3(mp[0], geo_terrain_height(mp[0], mp[2] + 200.0f) + 45.0f, mp[2] + 200.0f); look_yp(a.pos, v3(mp[0], a.pos.y - 15.0f, mp[2] - 2000.0f), &a.yaw, &a.pitch); out[n++] = a;
    // three places for the woods: deep in one, at its edge looking in, and a shore with woods across the water (the woods' noise is src/flora.c's)
    float best[3] = { -1e9f, -1e9f, -1e9f }, at[3][3] = { { 0 } };
    for (float z = -1200.0f; z <= 1200.0f; z += 12.0f)
        for (float x = -1200.0f; x <= 1200.0f; x += 12.0f) {
            float y = geo_terrain_height(x, z), sl = terrain_slope(x, z), w = fl_wood(x, z);
            if (y < -1.4f || y > 30.0f || sl > 0.12f) continue;
            float far_ = 1e9f, open_ = 0.0f;
            for (int k = 0; k < 8; k++) { float a = (float)k * 0.785398f, u = fl_wood(x + 35.0f * cosf(a), z + 35.0f * sinf(a)); if (u < far_) far_ = u; if (u > open_) open_ = u; }
            if (y > 4.0f && far_ > 0.52f && hypotf(x - mp[0], z - mp[2]) > 150.0f && fl_near_tree(x, z, R_VEG0.tree_density) > 3.0f) for (int k = 0; k < 16; k++) {
                float a = (float)k * 0.392699f, up = 0.0f, thick = 0.0f;
                for (int q = 1; q <= 5; q++) { float px = x + 9.0f * (float)q * cosf(a), pz = z + 9.0f * (float)q * sinf(a); up += fabsf(geo_terrain_height(px, pz) - y - 0.3f * (float)q); thick += fl_wood(px, pz); }
                for (int q = 1; q <= 5; q++) if (fl_near_tree(x + 2.6f * (float)q * cosf(a), z + 2.6f * (float)q * sinf(a), R_VEG0.tree_density) < 1.3f + 0.25f * (float)q) up += 12.0f;
                float sc = thick * 0.2f - 0.035f * up - 2.0f * sl;
                if (sc > best[0]) { best[0] = sc; at[0][0] = x; at[0][1] = z; at[0][2] = a; }
            }
            if (y > 3.0f && w < 0.47f) for (int k = 0; k < 16; k++) {
                float a = (float)k * 0.392699f, e = 0.0f, h1 = geo_terrain_height(x + 40.0f * cosf(a), z + 40.0f * sinf(a));
                for (int q = 1; q <= 4; q++) e += fl_wood(x + 28.0f * (float)q * cosf(a), z + 28.0f * (float)q * sinf(a));
                float sc = e * 0.25f - w * 0.3f - 0.02f * fabsf(h1 - y - 3.0f) - sl;
                if (sc > best[1]) { best[1] = sc; at[1][0] = x; at[1][1] = z; at[1][2] = a; }
            }
            if (y > -1.2f && y < 1.6f) for (int k = 0; k < 16; k++) {
                float a = (float)k * 0.392699f, wet = 0.0f, land = 0.0f;
                for (int q = 1; q <= 12; q++) { float px = x + 14.0f * (float)q * cosf(a), pz = z + 14.0f * (float)q * sinf(a), h = geo_terrain_height(px, pz); if (q <= 6) wet += h < -2.6f; else if (h > 0.0f && h < 40.0f) land += vg_smooth(0.48f, 0.58f, fl_wood(px, pz)); }
                float sc = wet + 1.4f * land - 20.0f * sl;
                if (sc > best[2]) { best[2] = sc; at[2][0] = x; at[2][1] = z; at[2][2] = a; }
            }
        }
    static const char *const wn[3] = { "forest", "glade", "lake" };
    for (int k = 0; k < 3; k++) {
        if (best[k] < -1e8f) continue;
        float x = at[k][0], z = at[k][1], an = at[k][2], y = geo_terrain_height(x, z);
        a.name = wn[k]; a.pos = v3(x, y + 1.75f, z);
        look_yp(a.pos, v3(x + 30.0f * cosf(an), y + (k == 1 ? 5.5f : k == 2 ? 1.9f : 3.5f), z + 30.0f * sinf(an)), &a.yaw, &a.pitch);
        out[n++] = a;
    }
    return n;
}

static int find_anchors(Anchor *out, const float mp[3]) {
    geo_river_show(0);                                  // (searched on the ground as it was before the rivers: they do not move the old places)
    int n = find_anchors_(out, mp);
    geo_river_show(1);
    if (geo_river_count() > 0) {                        // from the water's edge, looking upstream, and from above the lower river
        static const struct { const char *name; int at, to; float side, up; } V[] = { { "stream", 566, 520, -2.2f, 1.7f }, { "river", 392, 338, 2.4f, 2.0f }, { "falls", 262, 236, -2.0f, 1.8f }, { "cliff", 0, 0, -3.6f, 1.9f } };      // (points of the courses, and how far from the edge)
        const GeoRiverPt *q = geo_river_points();
        for (int i = 0; i < 4; i++) {
            int at = V[i].at, to = V[i].to;
            if (!at) { for (int k = 1; k < geo_river_count(); k++) if (q[k].slope > 3.0f) to = k; at = to + 100; }      // (the foot of the last cliff that water falls from)
            if (at >= geo_river_count()) continue;
            const GeoRiverPt *c = &q[at], *t = &q[to]; const float o = V[i].side + (V[i].side > 0.0f ? c->w : -c->w), x = c->x - c->dz * o, z = c->z + c->dx * o;
            Anchor a; a.name = V[i].name; a.pos = v3(x, fmaxf(geo_terrain_height(x, z), c->y) + V[i].up, z);
            look_yp(a.pos, v3(t->x, t->y + 0.5f, t->z), &a.yaw, &a.pitch); out[n++] = a;
        }
    }
    if (wy_hamlet[3] > 0.5f && geo_way_count(GEO_ROAD) > 40) {      // the hamlet from the road that leads into it, and its bridge from the bank
        const GeoWayPt *w = geo_way_points(GEO_ROAD); const int m = geo_way_count(GEO_ROAD); Anchor a; int mid = 0; float b = 1e18f; for (int i = 0; i < m; i++) { const float d = (w[i].x - wy_hamlet[0]) * (w[i].x - wy_hamlet[0]) + (w[i].z - wy_hamlet[1]) * (w[i].z - wy_hamlet[1]); if (d < b) { b = d; mid = i; } }
        float best = -1e9f; for (int s = -1; s <= 1; s += 2) for (int k = 14; k <= 26; k += 2) { const int i = mid + s * k; if (i < 1 || i >= m - 1 || hypotf(w[i].x - w[mid].x, w[i].z - w[mid].z) > 2.2f * (float)k) continue; const float x = w[i].x, z = w[i].z, y = w[i].y + 2.6f; if (geo_river_dist(x, z, NULL) < 9.0f) continue; float low = 5.0f; for (int q = 1; q < 16; q++) { const float t = (float)q / 16.0f; low = fminf(low, y + (w[mid].y + 1.5f - y) * t - geo_terrain_height(x + (w[mid].x - x) * t, z + (w[mid].z - z) * t)); }
            const float v = fminf(low, 1.0f) + 0.12f * w[i].y; if (v > best) { best = v; a.pos = v3(x, y, z); look_yp(a.pos, v3(w[mid].x, w[mid].y + 2.4f, w[mid].z), &a.yaw, &a.pitch); } }
        if (best > -1e8f) { a.name = "hamlet"; out[n++] = a; }
        if (wy_bridge[3] > 0.5f) { const float c = cosf(wy_bridge[2]), s = sinf(wy_bridge[2]); float bs = -1e9f; for (int k = 0; k < 8; k++) { const float u = (k & 1 ? 1.0f : -1.0f) * (k & 4 ? 9.0f : 6.5f), v = (k & 2 ? 1.0f : -1.0f) * 13.5f, x = wy_bridge[0] + u * c - v * s, z = wy_bridge[1] + u * s + v * c, h = geo_terrain_height(x, z), d = geo_river_dist(x, z, NULL); const float q = -fabsf(d - 1.6f) - 0.3f * fabsf(h - geo_terrain_height(wy_bridge[0] + 10.0f * c, wy_bridge[1] + 10.0f * s)); if (q > bs) { bs = q; a.name = "bridge"; a.pos = v3(x, fmaxf(h, geo_terrain_height(wy_bridge[0], wy_bridge[1])) + 1.7f, z); look_yp(a.pos, v3(wy_bridge[0], a.pos.y - 0.9f, wy_bridge[1]), &a.yaw, &a.pitch); } } out[n++] = a; }
    }
    for (int q = 0; q < 9; q++) if (wy_old[q][3] > 0.5f) {      // what is old: from where most of it is in view, a little above it
        static const char *const N[9] = { "castle", "croft", "stones", "abbey", "tower", "chapel", "pillars", "corner", "cottage" }; const float X = wy_old[q][0], Z = wy_old[q][1], Y = geo_terrain_height(X, Z), l0 = q == 0 ? 40.0f : q == 3 ? 27.0f : 20.0f; Anchor a; float best = -1e9f; a.name = N[q];
        for (int i = 0; i < 96; i++) {
            const float an = 6.2831853f * (float)(i % 32) / 32.0f, l = l0 + 5.0f * (float)(i / 32), x = X + l * cosf(an), z = Z + l * sinf(an), y = fmaxf(geo_terrain_height(x, z), 0.0f) + 1.9f; float free_ = 0.0f;
            for (int m = -1; m <= 1; m++) { const float ex = X - 8.0f * (float)m * sinf(an), ez = Z + 8.0f * (float)m * cosf(an), ey = Y + 1.0f; float low = 3.0f; for (int n_ = 1; n_ < 20; n_++) { const float t = (float)n_ / 20.0f; low = fminf(low, y + (ey - y) * t - geo_terrain_height(x + (ex - x) * t, z + (ez - z) * t)); } free_ += fminf(low, 0.8f); }
            const float v = free_ - 0.5f * fmaxf(6.0f - fl_near_tree(x, z, 1.0f), 0.0f) - 0.04f * fabsf(y - Y - 1.5f) - 1.5f * fmaxf(fl_wood(x, z) - 0.50f, 0.0f) + 0.25f * cosf(an - 1.2f); if (v > best) { best = v; a.pos = v3(x, y, z); look_yp(a.pos, v3(X, Y + (q == 0 || q == 3 ? 3.2f : 1.6f), Z), &a.yaw, &a.pitch); }
        }
        out[n++] = a;
    }
    if (wy_pier[3] > 0.5f) {                            // the jetty from the shore beside it
        Anchor a; a.name = "jetty"; const float c = cosf(wy_pier[2]), s = sinf(wy_pier[2]); float best = -1e9f;
        for (int e = -1; e <= 1; e += 2) for (int k = 0; k < 4; k++) { const float w = (float)e * (11.0f + 2.0f * (float)k), l = -5.0f - 1.5f * (float)(k & 1), x = wy_pier[0] + l * c - w * s, z = wy_pier[1] + l * s + w * c, y = fmaxf(geo_terrain_height(x, z), -2.0f) + 2.1f, v = -fabsf(y - 0.8f) - 2.0f * fmaxf(fl_wood(x, z) - 0.50f, 0.0f); if (v > best) { best = v; a.pos = v3(x, y, z); look_yp(a.pos, v3(wy_pier[0] + 7.0f * c, -1.5f, wy_pier[1] + 7.0f * s), &a.yaw, &a.pitch); } }
        out[n++] = a;
    }
    for (int q = 0; q < wy_nfort && q < 2; q++) {        // the castles: from the road before the gate, from the yard, and from the air
        const float *f = wy_fort[q], c = cosf(f[2]), s = sinf(f[2]); const float Y = geo_terrain_height(f[0], f[1]);
        #define FX(U, V) f[0] + (U) * c - (V) * s, f[1] + (U) * s + (V) * c
        #define FA(NAME, U, V, UP, TU, TV, TY) { Anchor a; a.name = NAME; const float p[2] = { FX(U, V) }, t[2] = { FX(TU, TV) }; a.pos = v3(p[0], fmaxf(geo_terrain_height(p[0], p[1]), Y - 6.0f) + (UP), p[1]); look_yp(a.pos, v3(t[0], Y + (TY), t[1]), &a.yaw, &a.pitch); out[n++] = a; }
        if (!q) { FA("fort", 17.0f, 52.0f, 5.0f, -2.0f, 6.0f, 5.5f) FA("bailey", -1.0f, 14.0f, 1.9f, 1.0f, -14.0f, 5.5f) FA("fortress", 44.0f, 40.0f, 28.0f, 0.0f, -2.0f, 1.0f) } else FA("fort2", 17.0f, 52.0f, 5.0f, -2.0f, 6.0f, 5.5f)
        #undef FA
        #undef FX
    }
    if (wy_light[3] > 0.5f) { Anchor a; float best = -1e9f; a.name = "lighthouse"; for (int i = 0; i < 48; i++) { const float an = 0.130900f * (float)i, x = wy_light[0] + 46.0f * cosf(an), z = wy_light[1] + 46.0f * sinf(an), h = geo_terrain_height(x, z), hx = geo_terrain_height(wy_light[0] - 70.0f * cosf(an), wy_light[1] - 70.0f * sinf(an)), v = (h > -1.0f ? 1.0f : 0.0f) + (hx < -4.0f ? 1.0f : 0.0f) - 0.03f * fabsf(h - geo_terrain_height(wy_light[0], wy_light[1])) - 0.1f * fmaxf(5.0f - fl_near_tree(x, z, R_VEG0.tree_density), 0.0f); if (v > best) { best = v; a.pos = v3(x, fmaxf(h, WY_WATER) + 4.0f, z); look_yp(a.pos, v3(wy_light[0], wy_light[2] - 11.0f, wy_light[1]), &a.yaw, &a.pitch); } } out[n++] = a; }
    static const char *const PN[7] = { "", "tarn", "mudpond", "pond", NULL, NULL, "peat" };
    for (int q = 0; q < geo_pond_count(); q++) {        // the ponds, the first of each kind: over the water to what stands behind it, the cyan one from higher up
        const GeoPond *p = geo_pond_get(q); if (!PN[p->kind]) continue; bool had = false; for (int i = 0; i < n; i++) had |= !strcmp(out[i].name, PN[p->kind]); if (had) continue;
        Anchor a; a.name = PN[p->kind]; float best = -1e9f; const float up = p->kind == GEO_POND_CYAN ? 5.0f : p->kind == GEO_POND_MUD ? 2.6f : 2.0f;
        for (int i = 0; i < 128; i++) {
            const float an = 6.2831853f * (float)(i % 32) / 32.0f, l = p->r * 1.15f + 3.0f + 2.5f * (float)(i / 32), c = cosf(an), s = sinf(an), x = p->x + l * c, z = p->z + l * s, h = geo_terrain_height(x, z), d = geo_pond_dist(x, z, NULL); if (d < 1.0f || wy_yard(x, z)) continue;
            float low = 1.0f, far_ = 0.0f; for (int k = 1; k < 16; k++) { const float t = (float)k / 16.0f; low = fminf(low, h + up + (p->y - h - up) * t - geo_terrain_height(x + (p->x - x) * t, z + (p->z - z) * t)); }
            for (int k = 1; k <= 4; k++) far_ += fmaxf(geo_terrain_height(p->x - 60.0f * (float)k * c, p->z - 60.0f * (float)k * s) - p->y, 0.0f) / (60.0f * (float)k);
            const float v = 2.0f * low + fminf(0.5f * far_, 0.8f) - 0.35f * fmaxf(5.0f - fl_near_tree(x, z, R_VEG0.tree_density), 0.0f) - 0.3f * fmaxf(4.0f - fl__great_near(x, z), 0.0f) - 0.15f * fabsf(d - 3.0f) - 0.1f * fabsf(h - p->y - 1.0f);
            if (v > best) { best = v; a.pos = v3(x, fmaxf(h, p->y) + up, z); look_yp(a.pos, v3(p->x, p->y + (p->kind == GEO_POND_CYAN ? 1.0f : 0.2f), p->z), &a.yaw, &a.pitch); }
        }
        if (best > -1e8f) out[n++] = a;
    }
    if (wo_arch[4] > 0.5f) {                            // the arch in the sea, from the water before it
        Anchor a; a.name = "arch"; const float s = geo_coast(wo_arch[0] - 60.0f * wo_arch[3], wo_arch[1] + 60.0f * wo_arch[2]) > geo_coast(wo_arch[0] + 60.0f * wo_arch[3], wo_arch[1] - 60.0f * wo_arch[2]) ? -1.0f : 1.0f, x = wo_arch[0] - 30.0f * s * wo_arch[3] - 7.0f * wo_arch[2], z = wo_arch[1] + 30.0f * s * wo_arch[2] - 7.0f * wo_arch[3];
        a.pos = v3(x, 1.2f, z); look_yp(a.pos, v3(wo_arch[0], 1.6f, wo_arch[1]), &a.yaw, &a.pitch); out[n++] = a;
        a.name = "dive"; a.pos.x += 0.45f * (wo_arch[0] - x); a.pos.z += 0.45f * (wo_arch[1] - z); a.pos.y = fmaxf(geo_terrain_height(a.pos.x, a.pos.z) + 2.0f, -6.5f); if (a.pos.y < -3.2f) { look_yp(a.pos, v3(wo_arch[0], a.pos.y + 0.6f, wo_arch[1]), &a.yaw, &a.pitch); out[n++] = a; }      // (and from under it)
    }
    if (wo_arch[4] > 0.5f || wy_light[3] > 0.5f) {      // the dunes behind the beach, and the kelp off it: the places near there where most of it grows
        const float X = wo_arch[4] > 0.5f ? wo_arch[0] : wy_light[0], Z = wo_arch[4] > 0.5f ? wo_arch[1] : wy_light[1];
        for (int w = 0; w < 2; w++) {
            float best = 0.0f; Anchor a; a.name = w ? "kelp" : "dunes";
            for (int k = -14; k <= 14; k++) for (int i = -14; i <= 14; i++) {
                const float x = X + 7.0f * (float)i, z = Z + 7.0f * (float)k, h = geo_terrain_height(x, z) + 2.0f; float v = 0.0f; if (geo_coast(x, z) > 0.999f || (w ? h > -4.0f || h < -8.5f : h < 0.7f || h > 3.5f)) continue;
                for (int q = 0; q < 16; q++) { const float r = 3.0f + 3.0f * (float)(q / 8), e = 0.7854f * (float)(q % 8), px = x + r * cosf(e), pz = z + r * sinf(e), u = geo_terrain_height(px, pz) + 2.0f; v += (w ? u < -3.6f && u > -9.0f : u > 1.4f && u < 5.0f) ? vg_vnoise(px * 0.045f, pz * 0.045f, 83u) - 0.40f : -0.3f; }
                if (v > best) { best = v; const float gx = geo_terrain_height(x + 6.0f, z) - geo_terrain_height(x - 6.0f, z), gz = geo_terrain_height(x, z + 6.0f) - geo_terrain_height(x, z - 6.0f), g = sqrtf(gx * gx + gz * gz) + 1e-3f, s = w ? -1.0f : 1.0f, cx = x + 8.0f * s * gx / g, cz = z + 8.0f * s * gz / g; a.pos = v3(cx, w ? fminf(fmaxf(geo_terrain_height(cx, cz) + 2.2f, h - 0.4f), -3.4f) : geo_terrain_height(cx, cz) + 2.0f, cz); look_yp(a.pos, v3(x, h - (w ? -0.4f : 1.4f), z), &a.yaw, &a.pitch); }
            }
            if (best > 0.0f) out[n++] = a;
        }
    }
    if (geo_cave_count() > 0 && wo_cave_at[0][3] > 0.5f) {      // a cave: before its mouth, and in its hall
        const int from = wo_arch[4] > 0.5f ? 3 : 0, cn = geo_cave_count() - from; const GeoCavePt *q = geo_cave_points() + from; int f = 1, e; while (f < cn && !q[f].start) f++; e = f + 1; while (e < cn && !q[e].start) e++; Anchor a;      // (the first mouth's own stretch: from f to e - 1, outward)
        { const GeoCavePt *m = &q[e - 1], *i = &q[f + (e - f) / 2]; float dx = m->x - i->x, dz = m->z - i->z; const float l = sqrtf(dx * dx + dz * dz) + 1e-4f, x = m->x + 7.0f * dx / l, z = m->z + 7.0f * dz / l; a.name = "cave"; a.pos = v3(x, fmaxf(geo_terrain_height(x, z) + 2.0f, m->y + 1.2f), z); look_yp(a.pos, v3(i->x, i->y + 1.4f, i->z), &a.yaw, &a.pitch); out[n++] = a; }
        { const int m = f / 2, b = m > 5 ? m - 5 : 0; a.name = "hall"; a.pos = v3(q[b].x, q[b].y + 1.7f, q[b].z); look_yp(a.pos, v3(q[m].x, q[m].y + 1.0f, q[m].z), &a.yaw, &a.pitch); out[n++] = a; }
    }
    if (wo_nhall) {                                     // the deep cave: before its mouth, in the hall, under the hole in its roof, in the second hall
        const float *H = wo_hall[0], *K = wo_hall[1], *s = wo_shaft[0]; const GeoCavePt *q = geo_cave_points(); int b = -1; for (int i = 0; i < geo_cave_count(); i++) if (q[i].h > 12.9f && fabsf(q[i].y - H[2]) < 1.0f && b < 0) b = i - 1; Anchor a; int f = b; while (f > 0 && !q[f].start) f--;
        if (b > 0) {
            { float dx = q[f].x - q[f + 3].x, dz = q[f].z - q[f + 3].z; const float l = sqrtf(dx * dx + dz * dz) + 1e-4f, x = q[f].x + 9.0f * dx / l, z = q[f].z + 9.0f * dz / l; a.name = "deepmouth"; a.pos = v3(x, fmaxf(geo_terrain_height(x, z) + 2.0f, q[f].y + 1.5f), z); look_yp(a.pos, v3(q[f + 3].x, q[f + 3].y + 1.5f, q[f + 3].z), &a.yaw, &a.pitch); out[n++] = a; }
            a.name = "deephall"; a.pos = v3(q[b].x, H[2] + 2.6f, q[b].z); look_yp(a.pos, v3(H[0], H[2] + 5.5f, H[1]), &a.yaw, &a.pitch); out[n++] = a;
            a.name = "skylight"; a.pos = v3(2.0f * H[0] - s[0] + 3.0f, H[2] + 2.0f, 2.0f * H[1] - s[1]); look_yp(a.pos, v3(s[0], H[2] + 11.0f, s[1]), &a.yaw, &a.pitch); out[n++] = a;
            a.name = "deephall2"; { const float dx = H[0] - K[0], dz = H[1] - K[1], l = sqrtf(dx * dx + dz * dz); a.pos = v3(K[0] + 7.0f * dx / l, K[2] + 2.0f, K[1] + 7.0f * dz / l); } look_yp(a.pos, v3(K[0], K[2] + 3.6f, K[1]), &a.yaw, &a.pitch); out[n++] = a;
        }
    }
    if (geo_volcano()[3] > 0.0f) {                      // the volcano from the plain, and from the lip of its crater
        const float *q = geo_volcano(); float best = -1e9f; Anchor a; a.name = "volcano";
        for (int i = 0; i < 180; i++) {
            const float an = 0.10472f * (float)(i % 60), l = q[2] * (1.25f + 0.2f * (float)(i / 60)), x = q[0] + l * cosf(an), z = q[1] + l * sinf(an), h = geo_terrain_height(x, z), y = h + 3.0f; if (h < 0.5f || geo_coast(x, z) < 0.9f) continue;
            float low = 1e9f; for (int k = 1; k < 24; k++) { const float t = (float)k / 40.0f; low = fminf(low, (y + (q[4] * 0.45f - y) * t - geo_terrain_height(x + (q[0] - x) * t, z + (q[1] - z) * t)) / (0.1f + t)); }
            const float v = fminf(low, 6.0f) + 7.0f * cosf(an - 0.75f) + 0.1f * h - 4.0f * geo_burnt(x, z); if (v > best) { best = v; a.pos = v3(x, y, z); look_yp(a.pos, v3(q[0], q[4] * 0.55f, q[1]), &a.yaw, &a.pitch); }
        }
        if (best > -1e8f) out[n++] = a;
        a.name = "crater"; best = -1e9f; for (int i = 0; i < 24; i++) { const float an = 0.261799f * (float)i, x = q[0] + q[5] * 1.02f * cosf(an), z = q[1] + q[5] * 1.02f * sinf(an), h = geo_terrain_height(x, z), v = -fabsf(h - q[4] - 0.6f * q[5]) + 1.5f * sinf(an) + (geo_river_dist(x, z, NULL) < 6.0f ? -20.0f : 0.0f); if (v > best) { best = v; a.pos = v3(x, h + 3.2f, z); look_yp(a.pos, v3(q[0], q[4] - 2.0f, q[1]), &a.yaw, &a.pitch); } } out[n++] = a;
        for (int i = 0; i < geo_river_count(); i++) if (geo_river_points()[i].lava && i + 90 < geo_river_count()) { const GeoRiverPt *c = &geo_river_points()[i + 90], *t = &geo_river_points()[i + 60]; const float o = c->w + 3.0f, x = c->x - c->dz * o, z = c->z + c->dx * o; a.name = "lava"; a.pos = v3(x, fmaxf(geo_terrain_height(x, z), c->y) + 3.0f, z); look_yp(a.pos, v3(t->x, t->y, t->z), &a.yaw, &a.pitch); out[n++] = a; break; }
    }
    for (int q = 0; q < geo_vent_count(); q++) if (geo_vent_get(q)->kind == GEO_VENT_GEYSER) {      // the hot pool from above, the geyser beside it
        const GeoVent *g = geo_vent_get(q); const GeoPond *p = NULL; for (int i = 0; i < geo_pond_count(); i++) if (geo_pond_get(i)->kind == GEO_POND_HOT && geo_pond_get(i)->r > 8.0f && hypotf(geo_pond_get(i)->x - g->x, geo_pond_get(i)->z - g->z) < 60.0f) p = geo_pond_get(i); if (!p) break;
        float dx = p->x - g->x, dz = p->z - g->z, l = sqrtf(dx * dx + dz * dz); dx /= l; dz /= l; Anchor a; a.name = "springs"; { const float x = p->x + 24.0f * dx, z = p->z + 24.0f * dz; a.pos = v3(x, fmaxf(geo_terrain_height(x, z), p->y) + 8.0f, z); look_yp(a.pos, v3(p->x, p->y - 0.5f, p->z), &a.yaw, &a.pitch); out[n++] = a; }
        a.name = "geyser"; { const float x = g->x + 26.0f * (0.5f * dx - 0.87f * dz), z = g->z + 26.0f * (0.5f * dz + 0.87f * dx); a.pos = v3(x, geo_terrain_height(x, z) + 2.0f, z); look_yp(a.pos, v3(g->x, g->y + 7.0f, g->z), &a.yaw, &a.pitch); out[n++] = a; } break;
    }
    for (int i = 0; i < wy_nfield; i++) if (wy_field[i][6] == (float)WF_GRAIN) {      // ripe grain, from the field's end along its rows
        const float *f = wy_field[i], x = f[0] - f[4] * (f[2] + 3.0f), z = f[1] - f[5] * (f[2] + 3.0f), ex = f[0] + f[4] * f[2], ez = f[1] + f[5] * f[2]; Anchor a; a.name = "corn"; a.pos = v3(x, geo_terrain_height(x, z) + 2.0f, z); look_yp(a.pos, v3(ex, geo_terrain_height(ex, ez) + 0.8f, ez), &a.yaw, &a.pitch); out[n++] = a; break;
    }
    {                                                   // the coast: a gentle beach that the waves run up to, with the open sea before it
        const float wd = R_VEG0.wind_deg * 0.0174532925f, wx = cosf(wd), wz = sinf(wd); float best = -1e9f; Anchor a; a.name = "beach";
        if (!geo_terrain_has_heightmap()) for (float z = -1960.0f; z <= 1960.0f; z += 14.0f) for (float x = -1960.0f; x <= 1960.0f; x += 14.0f) {
            const float k = geo_coast(x, z); if (k >= 1.0f || k <= 0.05f) continue;
            const float h = geo_terrain_height(x, z); if (h < -1.4f || h > 0.8f) continue;
            for (int i = 0; i < 16; i++) {
                const float an = 0.392699f * (float)i, c = cosf(an), s = sinf(an); if (geo_terrain_height(x + 30.0f * c, z + 30.0f * s) > -2.8f || geo_coast(x + 110.0f * c, z + 110.0f * s) > 0.02f || geo_coast(x + 60.0f * c, z + 60.0f * s) > 0.6f) continue;
                float v = 1.2f * -(c * wx + s * wz); for (int e = -3; e <= 3; e++) { const float X = x - 16.0f * (float)e * s, Z = z + 16.0f * (float)e * c, b = geo_terrain_height(X - 6.0f * c, Z - 6.0f * s), f = geo_terrain_height(X + 25.0f * c, Z + 25.0f * s); v += (b > -1.3f && b < 1.6f ? 0.60f : 0.0f) + (f < -2.5f && f > -9.0f ? 0.35f : 0.0f) - 2.5f * terrain_slope(X, Z); }
                for (int e = 0; e < 5; e++) { const float A = an + 3.14159f - 1.6f * (float)e / 4.0f + 0.4f; v -= 0.10f * fmaxf(geo_terrain_height(x + 28.0f * cosf(A), z + 28.0f * sinf(A)) - 4.0f, 0.0f); }      // (no cliff at one's back, or on the side one looks to)
                v -= 1.5f * fmaxf(geo_terrain_height(x + 6.0f * c, z + 6.0f * s) + 2.1f, 0.0f);      // (the water is near)
                for (int e = 1; e < 8; e++) v -= 0.6f * fmaxf(geo_terrain_height(x - 9.0f * c + 9.0f * (float)e * cosf(an + 0.85f), z - 9.0f * s + 9.0f * (float)e * sinf(an + 0.85f)) - 0.9f, 0.0f);
                if (v > best) { best = v; const float px = x - 9.0f * c, pz = z - 9.0f * s, t = an + 0.85f; a.pos = v3(px, fmaxf(geo_terrain_height(px, pz), -1.0f) + 2.6f, pz); look_yp(a.pos, v3(px + 60.0f * cosf(t), a.pos.y - 6.0f, pz + 60.0f * sinf(t)), &a.yaw, &a.pitch); }
            }
        }
        if (best > -1e8f) out[n++] = a;
    }
    if (fl_oldw[3] > 0.5f) {                            // the old forest: a giant in front, others behind it, the light of a gap to one side
        Anchor a; a.name = "oldwood"; float best = -1e9f; const int m = (int)ceilf(fl_oldw[2] / FL_GREAT), x0 = (int)floorf(fl_oldw[0] / FL_GREAT), z0 = (int)floorf(fl_oldw[1] / FL_GREAT);
        for (int cz = z0 - m; cz <= z0 + m; cz++) for (int cx = x0 - m; cx <= x0 + m; cx++) {
            float gx, gz; if (!fl__great(cx, cz, &gx, &gz)) continue;
            for (int i = 0; i < 12; i++) {
                const float an = 0.5236f * (float)i, c = cosf(an), s = sinf(an), x = gx + 11.0f * c, z = gz + 11.0f * s, y = geo_terrain_height(x, z), gy = geo_terrain_height(gx, gz); if (fl_old(x, z) < 0.9f || fl__great_near(x, z) < 6.0f || fl__fallen(x, z, 9.5f) || fl__fallen(0.5f * (x + gx), 0.5f * (z + gz), 5.0f) || y < 1.0f || geo_river_dist(x, z, NULL) < 2.0f) continue;
                float v = -0.5f * fabsf(y - gy) - 0.01f * hypotf(x - fl_oldw[0], z - fl_oldw[1]);
                for (int k = 1; k <= 3; k++) for (int j = -1; j <= 1; j++) { const float l = 14.0f * (float)k, w = 0.45f * l * (float)j, px = gx - l * c - w * s, pz = gz - l * s + w * c; v += (fl__gap(px, pz) ? 0.7f : 0.25f) * fl_old(px, pz) - 0.12f * fabsf(geo_terrain_height(px, pz) - y - 0.05f * l) / (float)k; }
                if (v > best) { best = v; a.pos = v3(x, y + 1.7f, z); look_yp(a.pos, v3(gx - 3.0f * s, gy + 3.4f, gz + 3.0f * c), &a.yaw, &a.pitch); }
            }
        }
        if (best > -1e8f) out[n++] = a;
    }
    if (wy_farm[3] > 0.5f) {                            // the farm from its road, and the road from its edge
        const float *f = wy_farm; const GeoWayPt *w = geo_way_points(GEO_ROAD); int k = 0; for (int i = 1; i < 80 && i < geo_way_count(GEO_ROAD); i++) if (hypotf(w[i].x - f[0], w[i].z - f[1]) > 24.0f) { k = i; break; }
        const int q = geo_way_count(GEO_ROAD) > 200 ? 150 : k; Anchor a; float x = f[0] + 26.0f, z = f[1] + 14.0f, best = -1e9f;
        const float tx = wy_paddock[2] > 0.0f ? 0.65f * f[0] + 0.35f * wy_paddock[0] : f[0], tz = wy_paddock[2] > 0.0f ? 0.65f * f[1] + 0.35f * wy_paddock[1] : f[1];
        for (int i = 0; i < 96; i++) {                  // where the barn and the field are both in view, from a little above them
            const float an = 6.2831853f * (float)(i % 32) / 32.0f, l = 30.0f + 7.0f * (float)(i / 32), X = tx + l * cosf(an), Z = tz + l * sinf(an), Y = geo_terrain_height(X, Z) + 1.8f; float free_ = 0.0f;
            if (wy_yard(X, Z) || Y < 2.5f || geo_river_dist(X, Z, NULL) < 1.0f) continue;
            for (int m = 0; m < 2; m++) { const float ex = m ? wy_paddock[0] : f[0], ez = m ? wy_paddock[1] : f[1], ey = geo_terrain_height(ex, ez) + (m ? 0.3f : 1.0f); float low = 3.0f; if (m && wy_paddock[2] <= 0.0f) break; for (int n_ = 1; n_ < 20; n_++) { const float t = (float)n_ / 20.0f; low = fminf(low, Y + (ey - Y) * t - geo_terrain_height(X + (ex - X) * t, Z + (ez - Z) * t)); } free_ += fminf(low, 1.0f); }
            const float up = Y - geo_terrain_height(f[0], f[1]), v = free_ - 0.03f * fabsf(up - 4.0f) - 0.01f * l - 0.4f * fl_wood(X, Z); if (v > best) { best = v; x = X; z = Z; }
        }
        a.name = "farm"; a.pos = v3(x, geo_terrain_height(x, z) + 1.8f, z); look_yp(a.pos, v3(tx, geo_terrain_height(f[0], f[1]) + 1.6f, tz), &a.yaw, &a.pitch); out[n++] = a;
        if (k) { x = w[q].x + 1.6f * w[q].dz; z = w[q].z - 1.6f * w[q].dx; a.name = "road"; a.pos = v3(x, geo_terrain_height(x, z) + 1.7f, z); look_yp(a.pos, v3(w[q - 14].x, w[q - 14].y + 1.0f, w[q - 14].z), &a.yaw, &a.pitch); out[n++] = a; }
    }
    return n;
}

#include "map.c"
#include "serve.c"

static const DbgMode modes[] = {
    { 0, "all" }, { 1, "no_ao" }, { 2, "no_probes" }, { 4, "no_ptshadow" }, { 8, "no_taa" }, { 7, "no_ao_probes_ptshadow" }, { 16, "view_ao_blurred" }, { 32, "view_ao_raw" }, { 64, "view_albedo" }, { 128, "view_light" }, { 256, "view_vt" }, { 512, "view_detail" }, { 1024, "view_grass" }, { 2048, "view_normal" }, { 4096, "view_shadow" }, { 8192, "view_ndl" }, { 16384, "full_detail" }, { 32768, "view_ground" }, { 65536, "view_flat" }, { 131072, "no_detail_fade" }, { 262144, "one_tap" }, { 524288, "no_occlusion" }, { 1048576, "no_demod" }, { 2097152, "no_veg" }, { 4194304, "no_water" }, { 8388608, "no_grade" }, { 16777216, "no_envspec" }, { 33554432, "view_ambient" }
};
static const int nmodes = (int)(sizeof modes / sizeof modes[0]);

// the text hidden in a screenshot (r_screenshot_meta): enough to put the camera back and to know what was in front of it
static float terrain_hit(vec3 o, vec3 d, float *hit_t) {          // where the view ray meets the ground: the distance, or -1 (sky)
    float t0 = 0.0f;
    for (float t = 1.0f; t < 6000.0f; t += 2.0f + t * 0.01f) {
        vec3 p = v3_add(o, v3_scale(d, t));
        if (p.y < geo_terrain_height(p.x, p.z)) {
            float lo = t0, hi = t;
            for (int i = 0; i < 12; i++) { float m = 0.5f * (lo + hi); vec3 q = v3_add(o, v3_scale(d, m)); if (q.y < geo_terrain_height(q.x, q.z)) hi = m; else lo = m; }
            *hit_t = hi;
            return hi;
        }
        t0 = t;
    }
    return -1.0f;
}

static float g_fov = 60.0f;                                     // the vertical field of view, degrees (--fov)

static void shot_meta(char *out, size_t n, R *r, vec3 pos, float yaw, float pitch, int dbg, const Anchor *an, int nan, const char *model) {
    vec3 f = v3(cosf(pitch) * sinf(yaw), sinf(pitch), -cosf(pitch) * cosf(yaw));
    const r_stats *s = r_get_stats(r);
    SDL_Time now = 0; SDL_DateTime dt;
    SDL_GetCurrentTime(&now);
    SDL_TimeToDateTime(now, &dt, true);
    float ht = 0.0f;
    float hit = terrain_hit(pos, f, &ht);
    size_t o = 0;
#define M(...) do { if (o < n) o += (size_t)snprintf(out + o, n - o, __VA_ARGS__); } while (0)
    M("gpu2shot v1 %04d-%02d-%02d %02d:%02d:%02d\n", dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
    M("cam %.2f %.2f %.2f yaw %.4f pitch %.4f fwd %.3f %.3f %.3f\n", pos.x, pos.y, pos.z, yaw, pitch, f.x, f.y, f.z);
    if (hit >= 0.0f) { vec3 h = v3_add(pos, v3_scale(f, hit)); M("look_at %.2f %.2f %.2f (ground, %.1f m away)\n", h.x, h.y, h.z, hit); }
    else M("look_at sky (the view ray meets no ground)\n");
    M("ground_under_cam %.2f m, fov %.0f vertical, near 0.5 far 6000\n", geo_terrain_height(pos.x, pos.z), g_fov);
    M("sun %.1f %.1f (azimuth, elevation), exposure %.2f\n", s->sun_az, s->sun_el, s->exposure);
    M("internal %dx%d (image is 2x), debug mask %d", s->internal_w, s->internal_h, dbg);
    for (int i = 0; i < nmodes; i++) if (modes[i].mask == dbg) M(" (%s)", modes[i].name);
    M("\ngpu %.2f ms, cpu %.2f ms, level %d%%, %d chunks, model %d of %d triangles\n", s->gpu_ms, s->cpu_ms, s->level, s->chunks, s->prop_tris, s->prop_tris_full);
    M("model %s\n", model ? model : "none");
    r_item it[24];
    int ni = r_scene_items(r, it, 24);
    int order[24], inview[24];
    float dist[24], hitd[24];
    mat4 vp = m4_mul(m4_perspective(g_fov, 4.0f / 3.0f, 0.5f, 6000.0f), m4_look_at(pos, v3_add(pos, f), v3(0, 1, 0)));
    for (int i = 0; i < ni; i++) {
        float q[3] = { pos.x, pos.y, pos.z }, d2 = 0.0f, fd[3] = { f.x, f.y, f.z }, tn = -1e30f, tf = 1e30f;
        for (int k = 0; k < 3; k++) {
            float cl = q[k] < it[i].lo[k] ? it[i].lo[k] : q[k] > it[i].hi[k] ? it[i].hi[k] : q[k];
            d2 += (q[k] - cl) * (q[k] - cl);
            if (fabsf(fd[k]) > 1e-6f) {                      // the view ray against the part's box (slabs)
                float t0 = (it[i].lo[k] - q[k]) / fd[k], t1 = (it[i].hi[k] - q[k]) / fd[k];
                if (t0 > t1) { float t = t0; t0 = t1; t1 = t; }
                if (t0 > tn) tn = t0;
                if (t1 < tf) tf = t1;
            } else if (q[k] < it[i].lo[k] || q[k] > it[i].hi[k]) tf = -1.0f;
        }
        dist[i] = sqrtf(d2);
        hitd[i] = (tf >= 0.0f && tn <= tf) ? (tn > 0.0f ? tn : 0.0f) : -1.0f;       // the distance along the view ray where it enters the part (-1: misses)
        inview[i] = hitd[i] >= 0.0f;                         // (any corner on the screen counts too)
        for (int c = 0; c < 8 && !inview[i]; c++) {
            vec3 w = v3((c & 1) ? it[i].hi[0] : it[i].lo[0], (c & 2) ? it[i].hi[1] : it[i].lo[1], (c & 4) ? it[i].hi[2] : it[i].lo[2]);
            float cx = vp.m[0] * w.x + vp.m[4] * w.y + vp.m[8] * w.z + vp.m[12], cy = vp.m[1] * w.x + vp.m[5] * w.y + vp.m[9] * w.z + vp.m[13], cw = vp.m[3] * w.x + vp.m[7] * w.y + vp.m[11] * w.z + vp.m[15];
            if (cw > 0.0f && fabsf(cx) <= cw && fabsf(cy) <= cw) inview[i] = 1;
        }
        order[i] = i;
    }
    for (int i = 1; i < ni; i++) { int k = order[i], j = i - 1; while (j >= 0 && dist[order[j]] > dist[k]) { order[j + 1] = order[j]; j--; } order[j + 1] = k; }
    float best = 1e30f; int bi = -1;
    for (int i = 0; i < ni; i++) if (hitd[i] >= 0.0f && hitd[i] < best) { best = hitd[i]; bi = i; }
    if (bi >= 0) M("view ray enters model part %s at %.1f m%s\n", it[bi].name, best, (hit >= 0.0f && hit < best) ? " (the ground is nearer)" : "");
    if (ni) M("model parts (%d), nearest first: name dist_m on_screen bounds\n", ni);
    for (int i = 0; i < ni && i < 7; i++) {
        int k = order[i];
        M("  %s %.1f %s %.1f %.1f %.1f .. %.1f %.1f %.1f\n", it[k].name, dist[k], inview[k] ? "yes" : "no", it[k].lo[0], it[k].lo[1], it[k].lo[2], it[k].hi[0], it[k].hi[1], it[k].hi[2]);
    }
    int near3[3] = { -1, -1, -1 };
    float nd[3] = { 1e30f, 1e30f, 1e30f };
    for (int i = 0; i < nan; i++) {
        vec3 d = v3_sub(an[i].pos, pos);
        float l = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        for (int k = 0; k < 3; k++) if (l < nd[k]) { for (int j = 2; j > k; j--) { nd[j] = nd[j - 1]; near3[j] = near3[j - 1]; } nd[k] = l; near3[k] = i; break; }
    }
    M("nearest anchors:");
    for (int k = 0; k < 3; k++) if (near3[k] >= 0) M(" %s %.0f m;", an[near3[k]].name, nd[k]);
    M("\n");
#undef M
}

// --serve: everything SDL_Log says (and the failures main reports) also goes to out/gpu2.log, so a crash can be read without the console; the last run's log is kept as out/gpu2.prev.log
static FILE *g_log;
static void SDLCALL log_tee(void *ud, int cat, SDL_LogPriority pr, const char *msg) {
    (void)ud; (void)cat; (void)pr;
    fprintf(stderr, "%s\n", msg);
    if (g_log) { fprintf(g_log, "%s\n", msg); fflush(g_log); }
}

static int parse_list(const char *s, float out[3]) {       // "200,100,50": up to 3 numbers separated by commas (or spaces)
    int n = 0;
    while (*s && n < 3) {
        char *e;
        float v = (float)SDL_strtod(s, &e);
        if (e == s) break;
        if (v > 0.0f) out[n++] = v;
        s = e;
        while (*s == ',' || *s == ' ') s++;
    }
    return n;
}

// gpu2 --bake [NAME..]: the files in assets/ anew from the recipes in library/ (tools/bake.c, a program of its own: this one runs no recipe). It is built the first time, and again when one of its parts is newer
static int run_bake(int argc, char **argv, int at) {
#ifdef _WIN32
    static const char *const EXE = ".build/bake.exe", *const RUN = ".build\\bake.exe", *const MAKE = "tools\\bake.bat";
#else
    static const char *const EXE = ".build/bake", *const RUN = ".build/bake", *const MAKE = "mkdir -p .build && cc -O2 -w -DNDEBUG -fno-tree-sra tools/bake.c 3rd/c2/3rd/mir.c 3rd/c2/3rd/mir-gen.c -lm -ldl -lpthread -o .build/bake";
#endif
    static const char *const PART[] = { "tools/bake.c", "tools/deflate.h", "3rd/c2/c2.h", "3rd/c2/3rd/mir.c", "3rd/c2/3rd/mir.h", "3rd/c2/3rd/mir-gen.c" };
    SDL_PathInfo e, p; bool old = !SDL_GetPathInfo(EXE, &e);
    for (int i = 0; i < 6; i++) { if (!SDL_GetPathInfo(PART[i], &p)) { printf("gpu2 --bake: %s is missing (start it in the folder of gpu2)\n", PART[i]); return 1; } if (!old && p.modify_time > e.modify_time) old = true; }
    if (old) { printf("building the baker (half a minute, only when it has changed)\n"); fflush(stdout); if (system(MAKE)) { printf("gpu2 --bake: could not build it\n"); return 1; } }
    char cmd[400]; int n = snprintf(cmd, sizeof cmd, "%s", RUN);
    for (int i = at + 1; i < argc && n < 300; i++) { const size_t l = strspn(argv[i], "abcdefghijklmnopqrstuvwxyz"); if (!l || argv[i][l] || l > 20) { printf("gpu2 --bake: %s? (gpu2 --bake list)\n", argv[i]); return 1; } n += snprintf(cmd + n, sizeof cmd - (size_t)n, " %s", argv[i]); }
    fflush(stdout); return system(cmd) != 0;
}

static void print_help(void) {
    printf("gpu2 [options] [MODEL.obj|.glb|.gltf]\n\n"
           "  -h, --help          this text\n"
           "  --scotland          the Scotland world (assets/scotland_height.png and _paint.png), low sun, lochs, no snow\n"
           "  --sponza            the Sponza atrium as the model (the same as assets/sponza.glb)\n"
           "  --world PATH        what the land is made into (assets/world.txt, written by library/world/valley.c2; none: the land alone)\n"
           "  --bake [NAME..]     makes the files in assets/ anew from their recipes in library/ and ends (all of them, or: flora, sounds, corner, world, lake, north, worlds; list: what is what)\n"
           "  --eroded            the built-in land after a long time of rain (assets/erosion.bin): valleys, gullies, scree, and woods that grow where it is damp\n"
#if GPU2_SOUND
           "  --mute              no sound (the slider \"sound\"; it is silent too while the window is not in front, and while a ticket runs)\n"
#endif
           "  --leafmap           light between the trees by a grid of leaves around the camera (or the words \"leaf map\" in the window)\n"
           "  --range M           full detail out to M metres, 43 to 187 (the slider \"range\"; the usual is 43)\n"
           "  --heightmap PNG     a 16-bit heightmap (2048 texels or less: maps onto the 4 km world; 4096 or 8192: streamed)\n"
           "  --paint PNG         a painted map over the whole world (rgba: colour, how much replaces the rules)\n"
           "  --blades B1[,B2[,B3]]   grass rings: blades of grass per m2 in each ring (default 54,14,5)\n"
           "  --radius R1[,R2[,R3]]   grass rings: each ring's OUTER radius in metres (default 14,45,90)\n"
           "                          ring 1 is the disc out to R1, ring 2 the band R1 to R2, ring 3 the band R2 to R3, nothing grows beyond R3;\n"
           "                          a ring fades into the next; the cost follows the ring's cells, so a dense far ring is slow; the planner\n"
           "                          shortens all radii at low geometry settings (a batch file turns the commas into spaces: that works too)\n"
           "  --cards N           from grass ring N on (1 to 3) the grass is made of cards (patches of blades cut out in the pixel stage: far fewer vertices); 0: all blades (default 2)\n"
           "  --tint              debug: tints each grass ring (red ring 1, green ring 2, blue ring 3) to tell them apart\n"
           "  --fov DEG           the vertical field of view in degrees (default 60; 10 to 150)\n"
           "  --norocks           no rocks scattered over the terrain (the GPU makes and culls them)\n"
           "  --simpleao          the older ambient occlusion (8 samples in the hemisphere) instead of GTAO (horizons)\n"
           "  --cpucull           the props' clusters culled on the CPU (frustum and cone only) instead of the GPU (also the hidden ones)\n"
           "  --novsync           no vertical sync\n"
           "  --debug             the GPU debug layer\n"
           "  --shots             wait for the quality level to settle, take the debug screenshots, quit\n"
           "  --serve             run the tickets dropped into out/ (tools/host.bat keeps it built and running)\n"
           "  --headless          no window\n\n"
           "mouse: the words in the corner are links (season, weather, wind, time, place, quality); a click anywhere else captures the mouse and hides them\n"
           "keys: Esc shows and hides the links (and frees the mouse), WASD/QCE move, arrows look, Shift fast, Enter screenshot, Shift+Enter the same in 1920 x 1080, Ctrl+Enter without limits (as far and as fine as it goes), Ctrl+Shift+Enter both, Space tour, F11 fullscreen, Alt+F4 quits\n");
}

// a window whose picture stands still for four seconds says where it hangs, in out/window.log
typedef struct Watch { SDL_Thread *th; SDL_AtomicInt beat, stop; int secs; } Watch;      // secs: gone after so many seconds, whatever hangs (--for)
static int SDLCALL watch_run(void *arg) {
    Watch *w = (Watch *)arg; int last = -1, still = 0; const Uint64 t0 = SDL_GetTicks(); const char *was = NULL;
    while (!SDL_GetAtomicInt(&w->stop)) {
        if (w->secs) for (int i = 0; i < 50; i++) { SDL_Delay(10); const char *at = r__at; if (SDL_GetAtomicInt(&w->beat) < 3 && at != was) { was = at; SDL_Log("gpu2: %6llu ms  frame %d: %s", (unsigned long long)SDL_GetTicks(), SDL_GetAtomicInt(&w->beat), at); } } else SDL_Delay(500);
        const int b = SDL_GetAtomicInt(&w->beat);
        if (w->secs && SDL_GetTicks() - t0 > (Uint64)w->secs * 1000) { SDL_Log("gpu2: the end after %d s: %d frames, now at: %s", w->secs, b, r__at); if (g_log) fflush(g_log); _Exit(b > 2 ? 0 : 5); }
        if (b != last) { if (still >= 8) SDL_Log("gpu2: it goes on, after %d s", still / 2); last = b; still = 0; continue; }
        if (++still == 8 || still == 40) SDL_Log("gpu2: no frame for %d s (after %d frames). It is at: %s", still / 2, b, r__at);
    }
    return 0;
}
static void watch_start(Watch *w, int secs) { w->secs = secs; w->th = SDL_CreateThread(watch_run, "watch", w); }
static void watch_stop(Watch *w) { SDL_SetAtomicInt(&w->stop, 1); if (w->th) SDL_WaitThread(w->th, NULL); w->th = NULL; }
// ---- the start. The driver compiles the shaders when the pipelines are made (gpu.c: r__pipes_start), which takes many seconds after they have changed, or under another program name: it keeps what it has
// compiled by that. Meanwhile the window goes on answering and says how far it is. The first two frames are drawn unseen, on a thread of their own
static SDL_Surface *start_text(const char *a, const char *b, int w, int h) {
    SDL_Surface *s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32); SDL_Renderer *q = s ? SDL_CreateSoftwareRenderer(s) : NULL; if (!q) { SDL_DestroySurface(s); return NULL; }
    SDL_SetRenderDrawColor(q, 24, 28, 34, 255); SDL_RenderClear(q); SDL_SetRenderDrawColor(q, 214, 216, 206, 255); SDL_RenderDebugText(q, floorf(0.5f * ((float)w - 8.0f * (float)strlen(a))), (float)h * 0.5f - 10.0f, a);
    SDL_SetRenderDrawColor(q, 130, 136, 140, 255); SDL_RenderDebugText(q, floorf(0.5f * ((float)w - 8.0f * (float)strlen(b))), (float)h * 0.5f + 6.0f, b); SDL_RenderPresent(q); SDL_DestroyRenderer(q); return s;
}
static void start_pump(void) { SDL_PumpEvents(); if (SDL_HasEvent(SDL_EVENT_QUIT)) { SDL_Log("gpu2: closed while it was starting"); if (g_log) fflush(g_log); _Exit(0); } }      // (a compile can't be stopped: the program just goes)
static void start_gpu(SDL_GPUDevice *dev, SDL_Window *win, const char *b) {      // the same with the GPU, beside what is being made
     SDL_Surface *t = start_text("gpu2 is loading", b, 480, 360); if (!t) return;
    SDL_GPUTextureCreateInfo ti; SDL_zero(ti); ti.type = SDL_GPU_TEXTURETYPE_2D; ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER; ti.width = 480; ti.height = 360; ti.layer_count_or_depth = 1; ti.num_levels = 1; ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTransferBufferCreateInfo bi; SDL_zero(bi); bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD; bi.size = 480 * 360 * 4;
    SDL_GPUTexture *x = SDL_CreateGPUTexture(dev, &ti); SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(dev, &bi); uint8_t *m = tb ? (uint8_t *)SDL_MapGPUTransferBuffer(dev, tb, false) : NULL;
    if (x && m) {
        for (int y = 0; y < 360; y++) memcpy(m + y * 480 * 4, (const uint8_t *)t->pixels + y * t->pitch, 480 * 4);
        SDL_UnmapGPUTransferBuffer(dev, tb); SDL_GPUCommandBuffer *c = SDL_AcquireGPUCommandBuffer(dev); SDL_GPUTexture *sw = NULL; Uint32 w = 0, h = 0;
        if (c) {
            SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(c); SDL_GPUTextureTransferInfo q; SDL_zero(q); q.transfer_buffer = tb; q.pixels_per_row = 480; q.rows_per_layer = 360; SDL_GPUTextureRegion g; SDL_zero(g); g.texture = x; g.w = 480; g.h = 360; g.d = 1; SDL_UploadToGPUTexture(cp, &q, &g, false); SDL_EndGPUCopyPass(cp);
            if (SDL_AcquireGPUSwapchainTexture(c, win, &sw, &w, &h) && sw) { SDL_GPUBlitInfo b2; SDL_zero(b2); b2.source.texture = x; b2.source.w = 480; b2.source.h = 360; b2.destination.texture = sw; b2.destination.w = w; b2.destination.h = h; b2.load_op = SDL_GPU_LOADOP_DONT_CARE; b2.filter = SDL_GPU_FILTER_NEAREST; SDL_BlitGPUTexture(c, &b2); }
            SDL_SubmitGPUCommandBuffer(c);
        }
    }
    if (x) SDL_ReleaseGPUTexture(dev, x);
    if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb);
    SDL_DestroySurface(t);
}
static SDL_Window *start_win;                            // r_create waits for the driver: say how far it is (the driver keeps what it has compiled, so this is seen once after the shaders have changed)
// The small pictures are more than a courtesy. On an Intel iGPU under Windows, a window whose first present is a heavy frame after seconds of loading hangs for good in the driver (3 starts of 3 without
// them, none of 3 with them; answering Windows' messages alone does not help). So the first one goes out as soon as the GPU has the window
static int start_how = 3;                               // (--start N, for tests: 1 the window answers while it loads, 2 it shows how far it is)
static void start_wait(void) {
    static int shown = -1; if (start_how & 1) start_pump(); if (!(start_how & 2) || !r__pp.dev) return;
    const int t = (int)(SDL_GetTicks() - r__pp.t0), made = SDL_GetAtomicInt(&r__pp.made); if (t / 300 == shown) return;
    shown = t / 300; char b[64]; if (made < P_COUNT) snprintf(b, sizeof b, "the driver compiles the shaders: %d of %d", made, (int)P_COUNT); else snprintf(b, sizeof b, "the land and what grows on it"); start_gpu(r__pp.dev, start_win, b);
}
typedef struct Start { R *r; const r_view *v; SDL_AtomicInt done; bool ok; } Start;
static int SDLCALL start_run(void *arg) { Start *s = (Start *)arg; if (SDL_getenv("GPU2_SLOW_START")) SDL_Delay((Uint32)SDL_atoi(SDL_getenv("GPU2_SLOW_START"))); s->ok = r__frame_unseen(s->r, s->v) && r__frame_unseen(s->r, s->v); SDL_SetAtomicInt(&s->done, 1); return 0; }
static bool start_frames(R *r, const r_view *v, SDL_Window *win) {
    Start s; SDL_zero(s); s.r = r; s.v = v; const Uint64 t0 = SDL_GetTicks(); SDL_Thread *th = SDL_CreateThread(start_run, "first frames", &s); if (!th) return r_frame(r, v);
    int shown = -1; while (!SDL_GetAtomicInt(&s.done)) { start_pump(); const int t = (int)(SDL_GetTicks() - t0); if (t > 500 && t / 1000 != shown) { shown = t / 1000; char b[48]; snprintf(b, sizeof b, "the first frames: %d s", shown); start_gpu(r->dev, win, b); } SDL_Delay(15); }
    SDL_WaitThread(th, NULL); r->t_last = SDL_GetPerformanceCounter(); SDL_Log("gpu2: the first two frames took %llu ms", (unsigned long long)(SDL_GetTicks() - t0)); return s.ok;
}
int main(int argc, char **argv) {
    r_desc d = { 0 };
    bool auto_shots = false, serve = false, headless = false;
    const char *paint_path = NULL;
    bool scotland = false, leafmap = false; float range = 0.0f; int secs = 0; bool no_words = false, seen_start = false;
    float blades[3] = { 0, 0, 0 }, radii[3] = { 0, 0, 0 };
    int n_blades = 0, n_radius = 0, cards = -1, cull = -1;
    bool cpucull = false, simpleao = false, norocks = false;
    d.vsync = true;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help") || !strcmp(argv[i], "/?")) { print_help(); return 0; }
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--bake")) return run_bake(argc, argv, i);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--debug")) d.debug = true;
        if (!strcmp(argv[i], "--novsync")) d.vsync = false;
        if (!strcmp(argv[i], "--fov") && i + 1 < argc) { float fv = (float)SDL_atof(argv[i + 1]); if (fv >= 10.0f && fv <= 150.0f) g_fov = fv; else SDL_Log("gpu2: --fov wants 10 to 150 degrees"); argv[++i] = (char *)""; }      // the vertical field of view
        if (!strcmp(argv[i], "--norocks")) norocks = true;                                                          // no rocks scattered over the terrain
        if (!strcmp(argv[i], "--simpleao")) simpleao = true;                                                        // the older ambient occlusion (hemisphere samples) instead of GTAO
        if (!strcmp(argv[i], "--cpucull")) cpucull = true;                                                          // the props' clusters culled on the CPU (no occlusion), to compare
        if (!strcmp(argv[i], "--shots")) auto_shots = true;
        if (!strcmp(argv[i], "--serve")) serve = true;
        if (!strcmp(argv[i], "--headless")) headless = true;
        if (!strcmp(argv[i], "--scotland")) { scotland = true; d.heightmap = "assets/scotland_height.png"; paint_path = "assets/scotland_paint.png"; }      // Corange's Scotland demo as the world (tools/scotland.py makes the files)
        if (!strcmp(argv[i], "--world") && i + 1 < argc) { d.world = argv[i + 1]; argv[i] = argv[i + 1] = (char *)""; if (!strcmp(d.world, "none")) d.world = "none"; }
        if (!strcmp(argv[i], "--eroded")) { d.erosion = "assets/erosion.bin"; argv[i] = (char *)""; }
        if (!strcmp(argv[i], "--leafmap")) { leafmap = true; argv[i] = (char *)""; }
#if GPU2_SOUND
        if (!strcmp(argv[i], "--mute")) { snd_user = 0.0f; argv[i] = (char *)""; }
#endif
        if (!strcmp(argv[i], "--for") && i + 1 < argc) { secs = SDL_atoi(argv[i + 1]); argv[i] = argv[i + 1] = (char *)""; }      // (a test: the window goes after so many seconds; ticket `window`)
        if (!strcmp(argv[i], "--start") && i + 1 < argc) { start_how = SDL_atoi(argv[i + 1]); argv[i] = argv[i + 1] = (char *)""; }
        if (!strcmp(argv[i], "--nowords")) { no_words = true; argv[i] = (char *)""; }
        if (!strcmp(argv[i], "--seenstart")) { seen_start = true; argv[i] = (char *)""; }
        if (!strcmp(argv[i], "--range") && i + 1 < argc) { range = (float)atof(argv[i + 1]); argv[i] = argv[i + 1] = (char *)""; }
        if (!strcmp(argv[i], "--heightmap") && i + 1 < argc) { d.heightmap = argv[i + 1]; argv[++i] = (char *)""; }       // (the value is blanked: the model argument below skips empty ones)
        if (!strcmp(argv[i], "--blades") && i + 1 < argc) { n_blades = parse_list(argv[i + 1], blades); argv[++i] = (char *)""; while (n_blades < 3 && i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') { blades[n_blades++] = (float)SDL_atof(argv[i + 1]); argv[++i] = (char *)""; } }       // grass rings: blades per m2 in each (--blades 200,100,50)
        if (!strcmp(argv[i], "--radius") && i + 1 < argc) { n_radius = parse_list(argv[i + 1], radii); argv[++i] = (char *)""; while (n_radius < 3 && i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') { radii[n_radius++] = (float)SDL_atof(argv[i + 1]); argv[++i] = (char *)""; } }       // ... and each ring's outer radius in metres (--radius 45,90,125)
        if (!strcmp(argv[i], "--tint")) cull = 2;                                                                   // debug: tint each grass ring (red 1, green 2, blue 3)
        if (!strcmp(argv[i], "--cards") && i + 1 < argc) { cards = SDL_atoi(argv[i + 1]); argv[++i] = (char *)""; }       // from which grass ring on the grass is made of cards (0: never)
        if (!strcmp(argv[i], "--paint") && i + 1 < argc) { paint_path = argv[i + 1]; argv[++i] = (char *)""; }
    }
    d.fixed_res = serve || auto_shots;                  // (the tickets' and --shots' pictures are the same size every time)
    if (serve) {
        SDL_CreateDirectory("out");
        remove("out/gpu2.prev.log");
        rename("out/gpu2.log", "out/gpu2.prev.log");
        g_log = fopen("out/gpu2.log", "wb");
        SDL_SetLogOutputFunction(log_tee, NULL);
    }
    if (!serve && (!headless || secs)) { SDL_CreateDirectory("out"); g_log = fopen("out/window.log", "wb"); SDL_SetLogOutputFunction(log_tee, NULL); SDL_Log("gpu2: start"); }      // (a window that hangs leaves its reason there)
    if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    SDL_Window *win = headless ? NULL : SDL_CreateWindow("gpu2", 960, 720, SDL_WINDOW_RESIZABLE);       // --headless: no window, no swapchain, nothing on screen
    if (!win && !headless) { fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
    d.window = win;
    d.model = "assets/cornell.gltf";
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--sponza")) d.model = "assets/sponza.glb";
    for (int i = 1; i < argc; i++) if (argv[i][0] && strncmp(argv[i], "--", 2)) { d.model = argv[i]; break; }       // gpu2 PATH.gltf|.glb|.obj: that model instead (the `model` ticket still overrides it)
    static char model_path[160], hm_path[160];
    if (serve) {                                        // the `model` command leaves its choice here for the restart
        FILE *sf = fopen("out/serve_state.cfg", "rb");
        char sl[200];
        while (sf && fgets(sl, sizeof sl, sf)) {
            size_t l = strlen(sl);
            while (l > 0 && (sl[l - 1] == '\n' || sl[l - 1] == '\r')) sl[--l] = 0;
            if (!strncmp(sl, "model=", 6)) {
                if (!strcmp(sl + 6, "none")) d.model = NULL;
                else if (strcmp(sl + 6, "default")) { snprintf(model_path, sizeof model_path, "%s", sl + 6); d.model = model_path; }
            }
            if (!strncmp(sl, "heightmap=", 10) && strcmp(sl + 10, "default")) { snprintf(hm_path, sizeof hm_path, "%s", sl + 10); d.heightmap = hm_path; }
        }
        if (sf) fclose(sf);
    }
    static Watch watch; if (!serve && (win || secs)) watch_start(&watch, secs);
    if (win) { start_win = win; r__busy = start_wait; }
    R *r = r_create(&d);
    r__busy = NULL;
    if (!r) { SDL_Log("renderer: %s", SDL_GetError()); return 1; }
    if (range > 0.0f) r_set_range(r, range);
    r_set_leaf_map(r, leafmap);
    if (paint_path) r_set_paint(r, paint_path, 0.0f);
    if (cpucull) r_set_gpu_cull(r, false);
    if (simpleao) r_set_ao_mode(r, 0);
    if (norocks) r_set_rocks(r, 0.0f);
    if (cull >= 0) { r_veg vg = *r_get_veg(r); vg.grass_cull_off = cull == 2 ? 2 : cull == 1 ? 0 : 1; r_set_veg(r, &vg); }
    if (cards >= 0) { r_veg vg = *r_get_veg(r); vg.grass_card_ring = cards; r_set_veg(r, &vg); }
    if (n_blades > 0 || n_radius > 0) {                  // the grass rings from the command line (a list shorter than the other one's leaves the rest as they were)
        r_veg vg = *r_get_veg(r);
        for (int i = 0; i < n_blades; i++) vg.ring_blades[i] = blades[i];
        for (int i = 0; i < n_radius; i++) vg.ring_radius[i] = radii[i];
        vg.grass_rings = n_radius > 0 ? n_radius : n_blades;
        if (n_blades > 0 && n_radius > 0 && n_blades != n_radius) vg.grass_rings = n_blades < n_radius ? n_blades : n_radius;
        vg.grass_distance = vg.ring_radius[vg.grass_rings - 1];
        r_set_veg(r, &vg);
    }
    if (scotland) { r_look lk = *r_get_look(r); lk.snow_line = 400.0f; r_set_look(r, &lk); r_water wt = *r_get_water(r); wt.level = 30.0f; wt.deep[0] = 0.02f; wt.deep[1] = 0.06f; wt.deep[2] = 0.07f; wt.waves = 0.5f; r_set_water(r, &wt); r_set_sun(r, 215.0f, 22.0f); }       // (a low sun from the south-west: the hills show their relief; the lochs: the valley floors under 30 m)       // (the demo has no snow: the painted colours stand)

    vec3 pos = v3(0.0f, 110.0f, 230.0f);
    float yaw = 0.0f, pitch = -0.30f;                   // yaw 0 looks down -z
    float mp[3];
    if (r_model_pos(r, mp)) { pos = v3(mp[0] + 6.44f, mp[1] + 15.38f, mp[2] + 39.90f); yaw = -0.144f; pitch = -0.066f; }      // in front of the open side, close: the box fills the view, the lochs to the right
    bool run = true, grab = false;
    // L drops a point light at the camera; while it is the last thing touched (the camera has not moved since), L cycles its kind and the wheel its intensity (Shift: radius).
    // Otherwise the wheel turns the sun around a day: azimuth by 6 degrees a step, its elevation following (low in the night half)
    typedef struct LKind { const char *name; float rgb[3], intensity, radius, cone, w, h; } LKind;
    static const LKind kinds[] = { { "warm lamp", { 1.0f, 0.72f, 0.42f }, 4.0f, 25.0f, 0.0f, 0.0f, 0.0f }, { "cool white", { 0.80f, 0.90f, 1.0f }, 4.0f, 25.0f, 0.0f, 0.0f, 0.0f },
                                   { "candle", { 1.0f, 0.55f, 0.20f }, 1.0f, 8.0f, 0.0f, 0.0f, 0.0f }, { "red", { 1.0f, 0.12f, 0.08f }, 4.0f, 25.0f, 0.0f, 0.0f, 0.0f },
                                   { "green", { 0.15f, 1.0f, 0.2f }, 4.0f, 25.0f, 0.0f, 0.0f, 0.0f }, { "blue", { 0.15f, 0.3f, 1.0f }, 4.0f, 25.0f, 0.0f, 0.0f, 0.0f },
                                   { "floodlight", { 1.0f, 1.0f, 0.95f }, 14.0f, 90.0f, 0.0f, 0.0f, 0.0f },
                                   { "spot (flashlight)", { 1.0f, 0.95f, 0.85f }, 8.0f, 45.0f, 22.0f, 0.0f, 0.0f }, { "wide spot", { 1.0f, 0.85f, 0.6f }, 6.0f, 35.0f, 40.0f, 0.0f, 0.0f },
                                   { "panel 2 x 1 m", { 1.0f, 0.95f, 0.9f }, 6.0f, 35.0f, 0.0f, 2.0f, 1.0f }, { "softbox 4 x 3 m", { 0.9f, 0.95f, 1.0f }, 6.0f, 45.0f, 0.0f, 4.0f, 3.0f },
                                   { "fire (flicker)", { 1.0f, 0.5f, 0.15f }, 3.5f, 16.0f, 0.0f, 0.0f, 0.0f }, { "pulse", { 0.3f, 0.5f, 1.0f }, 5.0f, 25.0f, 0.0f, 0.0f, 0.0f }, { "alarm (blink)", { 1.0f, 0.1f, 0.05f }, 6.0f, 25.0f, 0.0f, 0.0f, 0.0f } };
    static const struct { int mode; float rate, depth; } kmode[] = { { 0, 0, 0 }, { 0, 0, 0 }, { 1, 9.0f, 0.45f }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 },
                                                       { 1, 7.0f, 0.55f }, { 2, 0.5f, 0.8f }, { 3, 1.5f, 1.0f } };
    const int nkinds = (int)(sizeof kinds / sizeof kinds[0]);
    int light_id = -1, light_kind = 0;
    bool light_placed = false;
    vec3 light_pos = v3(0, 0, 0);
    r_light light = { { 0, 0, 0 }, 25.0f, { 1, 1, 1 }, 30.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 0, 0.0f, 0.0f };
    float sun_az = scotland ? 215.0f : 52.0f;
    Ui ui; ui_init(&ui);
    char hud[96] = "";                                  // what the last light / sun change was, kept in the title
    int dbg = 0;                                        // F1: AO off, F2: probes off, F3: point shadow off
    // F9: freezes the camera and goes through the anchors (find_anchors): at each one, a screenshot per debug mode into out/<anchor>_<n>_<mode>.png (see out/space.log), so the
    // results can be shared as files. Last, the first anchor again with everything on, written to docs/README.png (the picture the readme embeds)
    float mpos[3] = { 0.0f, 0.0f, 0.0f };
    if (!r_model_pos(r, mpos)) mpos[1] = geo_terrain_height(0.0f, 0.0f);
    Anchor anchors[64];
    int nanch = find_anchors(anchors, mpos);
    int nsteps = nanch * nmodes + 1;
    Srv srv;
    memset(&srv, 0, sizeof srv);
    srv.exit_code = -1;
    if (serve) { srv.lines = (char (*)[SRV_LEN])SDL_malloc((size_t)SRV_MAXL * SRV_LEN); if (!srv.lines) serve = false; }
    int tour_req = 0;                                    // set by a ticket (tour N, tour stop)
    SrvCtx sc = { r, &pos, &yaw, &pitch, anchors, nanch, modes, nmodes, &dbg, &run, NULL, d.model, &tour_req };
    int drawn = 0;
#if GPU2_SOUND
    static Snd snd;                                     // (it starts when the picture stands: after the 30th frame)
#endif
    bool serve_ready = false;                            // --serve: the first look at the directory waits for the planner to settle, 2 s at most
    int serve_poll = 0;
    int seq = -1, seq_frame = 0, seq_dbg = 0;
    bool want_shot = false;
    // Space: a quick tour of what the renderer does. Each step puts the camera at an anchor (it drifts and turns slowly), sets the sun, the clouds and some lights; a movement key
    // or Space again ends it. The lights are three slots that the tour keeps (an intensity of 0 is off)
    typedef struct TourStep { const char *name, *anchor; float az, el, secs, drift, turn, cloud; int lights; } TourStep;
    static const TourStep tour_steps[] = {
        { "meadow at noon: grass, bushes, trees, their shadows", "meadow", 60.0f, 35.0f, 8.0f, 0.0f, 0.05f, 0.0f, 0 },
        { "walking through the grass: it bends away", "meadow_close", 60.0f, 35.0f, 8.0f, 1.6f, 0.0f, 0.0f, 0 },
        { "the same meadow at dusk", "meadow", 250.0f, 8.0f, 7.0f, 0.0f, 0.05f, 0.0f, 0 },
        { "against the light: the blades and leaves glow", "meadow", 210.0f, 35.0f, 7.0f, 0.0f, 0.03f, 0.0f, 0 },
        { "night, a spot light that follows the camera", "meadow", 90.0f, -12.0f, 9.0f, 0.0f, 0.08f, 0.0f, 1 },
        { "rock close up, morning", "rock_close", 120.0f, 20.0f, 7.0f, 0.0f, 0.06f, 0.0f, 0 },
        { "sand and water", "sand", 100.0f, 25.0f, 8.0f, 0.0f, 0.06f, 0.0f, 0 },
        { "water at sunset", "sand_close", 250.0f, 5.0f, 8.0f, 0.0f, 0.05f, 0.0f, 0 },
        { "the peak under heavy cloud", "peak", 150.0f, 40.0f, 8.0f, 0.0f, 0.04f, 0.85f, 0 },
        { "the valley seen from far", "vista", 120.0f, 30.0f, 8.0f, 0.0f, 0.03f, 0.0f, 0 },
        { "the Cornell box in daylight", "box", 60.0f, 35.0f, 7.0f, 0.0f, 0.06f, 0.0f, 0 },
        { "inside the box: coloured lamps at night", "box_inside", 90.0f, -12.0f, 8.0f, 0.0f, 0.05f, 0.0f, 2 },
        { "an area light panel at dusk", "box_low", 250.0f, 8.0f, 8.0f, 0.0f, 0.05f, 0.0f, 3 },
        { "light kinds: a flickering fire, a pulsing blue lamp, a blinking alarm", "box_low", 90.0f, -12.0f, 9.0f, 0.0f, 0.05f, 0.0f, 4 },
        { "far trees: the simple crowns of the distant forest", "meadow", 40.0f, 12.0f, 8.0f, 0.0f, 0.04f, 0.0f, 0 } };
    const int ntour = (int)(sizeof tour_steps / sizeof tour_steps[0]);
    int tour = -1, tour_ids[3] = { -1, -1, -1 };
    float tour_t = 0.0f;
    bool in_cave = false; vec3 was_at = pos;
    bool go_home = false;                               // Home or Backspace: the start view again (the camera, the sun, the clouds, the tour's lights off)
    const vec3 home_pos = pos; const float home_yaw = yaw, home_pitch = pitch;
    float home_sun[3]; r_get_sun(r, home_sun);
    const float home_sun_az = sun_az;
    { const float l = sqrtf(home_sun[0] * home_sun[0] + home_sun[1] * home_sun[1] + home_sun[2] * home_sun[2]); if (l > 0.0f) dy_from_sun(atan2f(-home_sun[0], -home_sun[2]) * 57.2957795f, asinf(-home_sun[1] / l) * 57.2957795f, home_sun[0] > 0.0f); }      // (time starts from the light that is there)
    bool tour_shots = false, tour_shot_done = false;                // Shift+Space: the same tour, with a screenshot taken in each step (once the scene has settled)
    r_clouds tour_clouds = *r_get_clouds(r);
    vec3 saved_pos = pos; float saved_yaw = yaw, saved_pitch = pitch;
    uint64_t t_title = SDL_GetTicks(), t_prev = SDL_GetTicks();
    const uint64_t t_start = SDL_GetTicks();
int big = 0, big_n = 0, big_at = -1, big_w = 0, big_h = 0; bool big_done = false;      // Shift+Enter, Ctrl+Enter, both: 1: 1920 x 1080, 2: no limits; frames spent on making what it needs; frames averaged (-1: not yet); the usual size; it has been asked for
    bool shots_pressed = false;                          // --shots: the F9 press has been sent
    int full_frames = 0;                                 // --shots: frames in a row at full level
    while (run) {
        // --shots: the planner starts a few dials down after the startup hitches and needs a while to climb back, so wait until it has been at full level for a second (25 s at most)
        if (auto_shots && !shots_pressed) {
            const r_stats *ps = r_get_stats(r);
            full_frames = ps->level >= 100 ? full_frames + 1 : 0;
        }
        if (auto_shots && !shots_pressed && SDL_GetTicks() - t_start > 3000 && (full_frames >= 60 || SDL_GetTicks() - t_start > 25000)) {       // the same event a keyboard makes, so it takes the normal path
            SDL_Event sp;
            SDL_zero(sp);
            sp.type = SDL_EVENT_KEY_DOWN;
            sp.key.key = SDLK_F9;
            sp.key.scancode = SDL_SCANCODE_F9;
            sp.key.down = true;
            SDL_PushEvent(&sp);
            shots_pressed = true;
        }
        if (serve) {
            const r_stats *ps = r_get_stats(r);
            sc.stats = ps;
            if (!serve_ready) {
                full_frames = ps->level >= 100 ? full_frames + 1 : 0;
                if (full_frames >= 60 || SDL_GetTicks() - t_start > 2000) serve_ready = true;       // (a short wait: a ticket that needs full quality says wait_light)
            } else if (!srv.active && seq < 0 && ++serve_poll >= 20) { serve_poll = 0; srv_poll(&srv, &sc); }
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) run = false;
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_ESCAPE) {
                if (grab) { grab = false; if (win) SDL_SetWindowRelativeMouseMode(win, false); ui.off = false; } else ui.off = !ui.off;      // (the links on and off; the mouse is freed for them. The window closes by its own button or Alt+F4)
            }
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F9 && seq < 0 && !srv.active) { seq = 0; seq_frame = 0; seq_dbg = dbg; saved_pos = pos; saved_yaw = yaw; saved_pitch = pitch; SDL_CreateDirectory("out"); }
            if (win && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.key == SDLK_F11 || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT)))) {      // F11 or Alt+Enter: fullscreen on and off
                SDL_SetWindowFullscreen(win, (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) == 0);
                continue;                                                      // (no screenshot, no other key handling for this press)
            }
            if (seq < 0 && !srv.active && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_RETURN && !(e.key.mod & SDL_KMOD_ALT) && !big) {
                const bool wide = (e.key.mod & SDL_KMOD_SHIFT) != 0, ultra = (e.key.mod & SDL_KMOD_CTRL) != 0;      // Shift: 1920 x 1080. Ctrl: as if the GPU had no limit
                if ((wide || ultra) && tour < 0) { big = (wide ? 1 : 0) + (ultra ? 2 : 0); big_n = 0; big_at = -1; big_w = r_get_stats(r)->internal_w; big_h = r_get_stats(r)->internal_h; if (ultra) r_set_ultra(r, true); if (win) SDL_SetWindowTitle(win, ultra ? "gpu2: a picture without limits, please wait..." : "gpu2: a 1920 x 1080 picture, please wait..."); }
                else want_shot = true;
            }
            if (seq < 0 && !srv.active && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.key == SDLK_HOME || e.key.key == SDLK_BACKSPACE)) go_home = true;
            if (seq < 0 && !srv.active && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_SPACE) {
                if (tour >= 0) { tour = (tour + 1) % ntour; tour_t = 0.0f; tour_shot_done = false; }          // (inside the tour: the next step)
                else { tour = 0; tour_t = -1.0f; tour_clouds = *r_get_clouds(r); light_id = -1; tour_shots = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0; tour_shot_done = false; }
            }
            if (seq < 0 && !srv.active && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_L) {
                if (light_id < 0) { light_kind = 0; light.pos[0] = pos.x; light.pos[1] = pos.y; light.pos[2] = pos.z; }
                else light_kind = (light_kind + 1) % nkinds;
                const LKind *kd = &kinds[light_kind];
                memcpy(light.rgb, kd->rgb, sizeof light.rgb); light.intensity = kd->intensity; light.radius = kd->radius; light.cone_deg = kd->cone; light.size[0] = kd->w; light.size[1] = kd->h; light.mode = kmode[light_kind].mode; light.rate = kmode[light_kind].rate; light.depth = kmode[light_kind].depth;
                light.dir[0] = cosf(pitch) * sinf(yaw); light.dir[1] = sinf(pitch); light.dir[2] = -cosf(pitch) * cosf(yaw);       // (a spot light points where the camera looks)
                if (light_id < 0) { light_id = r_light_add(r, &light); light_placed = false; if (light_id < 0) SDL_Log("gpu2: all the lights are in use"); }
                else r_light_set(r, light_id, &light);
                if (light_id >= 0) snprintf(hud, sizeof hud, "gpu2: light %d, %s, intensity %.1f, radius %.0f m", light_id, kd->name, (double)light.intensity, (double)light.radius);
            }
            if (seq < 0 && !srv.active && e.type == SDL_EVENT_MOUSE_WHEEL) {
                float w = e.wheel.y != 0.0f ? e.wheel.y : e.wheel.x;
                if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) w = -w;
                if (light_id >= 0) {
                    if (SDL_GetModState() & SDL_KMOD_SHIFT) { light.radius *= powf(1.15f, w); light.radius = light.radius < 2.0f ? 2.0f : light.radius > 400.0f ? 400.0f : light.radius; }
                    else { light.intensity *= powf(1.2f, w); light.intensity = light.intensity < 0.05f ? 0.05f : light.intensity > 3000.0f ? 3000.0f : light.intensity; }
                    r_light_set(r, light_id, &light);
                    snprintf(hud, sizeof hud, "gpu2: light %d, %s, intensity %.1f, radius %.0f m", light_id, kinds[light_kind].name, (double)light.intensity, (double)light.radius);
                } else {
                    float h = dy.hour + 0.25f * w;               // a quarter of an hour a step: the slider moves with it
                    ui_slide(&ui, r, UI_S_HOUR, h - 24.0f * floorf(h / 24.0f));
                    snprintf(hud, sizeof hud, "gpu2: %02d:%02d", (int)dy.hour, (int)(dy.hour * 60.0f) % 60);
                }
            }
            if (seq < 0 && !srv.active && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key >= SDLK_0 && e.key.key <= SDLK_9) r_set_quality(r, (int)(e.key.key - SDLK_0));      // 0 auto, 1 lowest dials .. 9 highest      // Space: one screenshot of what is on screen, with its camera hidden in it
            if (seq < 0 && !srv.active && e.type == SDL_EVENT_KEY_DOWN && e.key.key >= SDLK_F1 && e.key.key <= SDLK_F3) { dbg ^= 1 << (e.key.key - SDLK_F1); r_set_debug(r, dbg); }
            if (seq < 0 && !srv.active && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F4) {      // the same material, its albedo from a function and back from a file
                static bool from_func = false;
                from_func = !from_func;
                r_material m = { from_func ? r_func(checker, NULL) : r_path("assets/tex/tiles_albedo.png"), r_path("assets/tex/tiles_normal.png"), r_path("assets/tex/tiles_mr.png") };
                if (!r_set_material(r, "tiles", &m)) fprintf(stderr, "r_set_material: no material called tiles\n");
            }
            if (win && (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) && !grab) {
                const float dn = SDL_GetWindowPixelDensity(win); const bool mo = e.type == SDL_EVENT_MOUSE_MOTION;
                ui.x = (mo ? e.motion.x : e.button.x) * dn; ui.y = (mo ? e.motion.y : e.button.y) * dn;
                if (mo && ui.drag >= 0) ui_slide(&ui, r, ui.drag, UIS[ui.drag].lo + (UIS[ui.drag].hi - UIS[ui.drag].lo) * (ui.x / (8.0f * (float)ui.scale) - 1.0f - UI_LABEL) / UI_TRACK);
            }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_UP) ui.drag = -1;
            if (win && e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && !grab && seq < 0 && !srv.active && tour < 0 && e.button.button == SDL_BUTTON_LEFT && ui_click(&ui, r, anchors, nanch, &pos, &yaw, &pitch, &sun_az)) { hud[0] = 0; continue; }
            if (win && e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && !grab) { grab = true; SDL_SetWindowRelativeMouseMode(win, true); }
        }
        // look: the mouse while captured (the motion is read here, once a frame, as the sum SDL kept: it cannot be lost to the
        // event queue while keys are down), or the arrow keys
        float mx = 0.0f, my = 0.0f;
        SDL_GetRelativeMouseState(&mx, &my); if (big) mx = my = 0;
        if (grab && seq < 0 && !srv.active) { yaw += mx * 0.003f; pitch -= my * 0.003f; }
        uint64_t now = SDL_GetTicks();
        float dt = (float)(now - t_prev) * 0.001f;
        t_prev = now;
        if (dt > 0.1f) dt = 0.1f;

        if (srv.active) { srv_step(&srv, &sc); ui.t = 1.0f; }       // (a ticket says itself what the weather is)
        else if (win) { ui_step(&ui, r, dt); if (seq < 0 && tour < 0) ui_time(&ui, r, dt, &sun_az); }
#if GPU2_SOUND
        r__at = "sound";
        if (win && !snd.tried && drawn > 30 && snd_user > 0.0f) snd_open(&snd);
        if (snd.out) { snd.volume = srv.active || seq >= 0 || !(SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) ? 0.0f : snd_user; snd_step(&snd, r, pos, yaw, dt); }
#endif
        r__at = "the words in the window";
        if (win && !no_words) ui_frame(&ui, r, win, anchors, nanch, !grab && seq < 0 && !srv.active && tour < 0, pos, dt);
        if (tour_req > 0 && tour < 0) { tour_clouds = *r_get_clouds(r); light_id = -1; }
        if (tour_req > 0) { tour = (tour_req - 1) % ntour; tour_t = -1.0f; tour_req = 0; }
        else if (tour_req < 0) { tour_req = 0; if (tour >= 0) { tour = -1; r_set_clouds(r, &tour_clouds); for (int q = 0; q < 3; q++) if (tour_ids[q] >= 0) { r_light dark = { { 0, 0, 0 }, 1.0f, { 0, 0, 0 }, 0.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 0, 0.0f, 0.0f }; r_light_set(r, tour_ids[q], &dark); } } }
        int sa = seq < 0 ? 0 : seq == nanch * nmodes ? 0 : seq / nmodes, sm = seq < 0 ? 0 : seq == nanch * nmodes ? 0 : seq % nmodes;       // (the last step: the first anchor, everything on)
        if (seq >= 0) { pos = anchors[sa].pos; yaw = anchors[sa].yaw; pitch = anchors[sa].pitch; }
        if (go_home) {
            go_home = false;
            if (tour >= 0) { tour = -1; r_set_clouds(r, &tour_clouds); }
            for (int q = 0; q < 3; q++) if (tour_ids[q] >= 0) { r_light dark = { { 0, 0, 0 }, 1.0f, { 0, 0, 0 }, 0.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 0, 0.0f, 0.0f }; r_light_set(r, tour_ids[q], &dark); }
            pos = home_pos; yaw = home_yaw; pitch = home_pitch;
            float hl = sqrtf(home_sun[0] * home_sun[0] + home_sun[1] * home_sun[1] + home_sun[2] * home_sun[2]);
            if (hl > 1e-6f) {
                float hel = asinf(-home_sun[1] / hl) * 57.2957795f, haz = atan2f(-home_sun[0], -home_sun[2]) * 57.2957795f;
                r_set_sun(r, haz, hel);
            }
            sun_az = home_sun_az;
            snprintf(hud, sizeof hud, "gpu2: back at the start view");
        }
        bool tour_end = false;
        if (tour >= 0) {                                // the tour: a movement key or the mouse ends it, else it sets the step's scene and moves the camera
            const bool *ks = SDL_GetKeyboardState(NULL);
            if (ks[SDL_SCANCODE_W] || ks[SDL_SCANCODE_A] || ks[SDL_SCANCODE_S] || ks[SDL_SCANCODE_D] || ks[SDL_SCANCODE_E] || ks[SDL_SCANCODE_Q] || ks[SDL_SCANCODE_C] || ks[SDL_SCANCODE_LEFT] || ks[SDL_SCANCODE_RIGHT] || ks[SDL_SCANCODE_UP] || ks[SDL_SCANCODE_DOWN] || (grab && (fabsf(mx) + fabsf(my)) > 2.0f)) tour_end = true;
            else {
                if (tour_t < 0.0f) tour_t = 0.0f;                 // (the first frame of a step: set the scene)
                const TourStep *ts = &tour_steps[tour];
                if (tour_t == 0.0f) {
                    r_set_sun(r, ts->az, ts->el); sun_az = ts->az;
                    r_clouds cd = tour_clouds; if (ts->cloud > 0.0f) cd.coverage = ts->cloud; r_set_clouds(r, &cd);
                    snprintf(hud, sizeof hud, "gpu2: tour %d/%d%s, %s (Space ends it)", tour + 1, ntour, tour_shots ? " + shots" : "", ts->name);
                }
                const Anchor *an = &anchors[0];
                for (int q = 0; q < nanch; q++) if (!strcmp(anchors[q].name, ts->anchor)) an = &anchors[q];
                float yw = an->yaw + ts->turn * tour_t;
                pos = v3_add(an->pos, v3(sinf(yw) * ts->drift * tour_t, 0.0f, -cosf(yw) * ts->drift * tour_t));
                yaw = yw; pitch = an->pitch;
                vec3 tf = v3(cosf(pitch) * sinf(yaw), sinf(pitch), -cosf(pitch) * cosf(yaw));
                r_light L[3];
                for (int q = 0; q < 3; q++) { L[q].pos[0] = L[q].pos[1] = L[q].pos[2] = 0.0f; L[q].radius = 1.0f; L[q].rgb[0] = L[q].rgb[1] = L[q].rgb[2] = 0.0f; L[q].intensity = 0.0f; L[q].dir[0] = 0.0f; L[q].dir[1] = -1.0f; L[q].dir[2] = 0.0f; L[q].cone_deg = 0.0f; L[q].size[0] = L[q].size[1] = 0.0f; L[q].mode = 0; L[q].rate = 0.0f; L[q].depth = 0.0f; }
                if (ts->lights == 1) {                  // a flashlight
                    L[0] = (r_light){ { pos.x, pos.y, pos.z }, 50.0f, { 1.0f, 0.95f, 0.85f }, 8.0f, { tf.x, tf.y, tf.z }, 22.0f, { 0, 0 }, 0, 0.0f, 0.0f };
                } else if (ts->lights == 2) {           // coloured lamps in the room
                    L[0] = (r_light){ { mpos[0] - 9.0f, mpos[1] + 9.0f, mpos[2] - 4.0f }, 30.0f, { 1.0f, 0.2f, 0.12f }, 14.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 0, 0.0f, 0.0f };
                    L[1] = (r_light){ { mpos[0] + 9.0f, mpos[1] + 9.0f, mpos[2] - 4.0f }, 30.0f, { 0.15f, 0.3f, 1.0f }, 14.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 0, 0.0f, 0.0f };
                    L[2] = (r_light){ { mpos[0], mpos[1] + 14.0f, mpos[2] + 2.0f }, 30.0f, { 1.0f, 0.72f, 0.42f }, 6.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 0, 0.0f, 0.0f };
                } else if (ts->lights == 4) {           // the light kinds
                    L[0] = (r_light){ { mpos[0] - 10.0f, mpos[1] + 6.0f, mpos[2] + 36.0f }, 30.0f, { 1.0f, 0.5f, 0.15f }, 4.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 1, 8.0f, 0.55f };
                    L[1] = (r_light){ { mpos[0] + 14.0f, mpos[1] + 7.0f, mpos[2] + 40.0f }, 30.0f, { 0.3f, 0.5f, 1.0f }, 5.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 2, 0.5f, 0.8f };
                    L[2] = (r_light){ { mpos[0], mpos[1] + 10.0f, mpos[2] + 30.0f }, 30.0f, { 1.0f, 0.1f, 0.05f }, 6.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 3, 1.5f, 1.0f };
                } else if (ts->lights == 3) {           // a rectangular panel in front of the box and a warm point light
                    L[0] = (r_light){ { mpos[0] + 18.0f, mpos[1] + 12.0f, mpos[2] + 34.0f }, 60.0f, { 1.0f, 0.95f, 0.9f }, 8.0f, { -0.35f, -0.12f, -1.0f }, 0.0f, { 8.0f, 4.0f }, 0, 0.0f, 0.0f };
                    L[1] = (r_light){ { mpos[0] - 16.0f, mpos[1] + 6.0f, mpos[2] + 30.0f }, 40.0f, { 1.0f, 0.5f, 0.2f }, 3.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 0, 0.0f, 0.0f };
                }
                for (int q = 0; q < 3; q++) {
                    if (tour_ids[q] < 0) { if (ts->lights == 0) continue; tour_ids[q] = r_light_add(r, &L[q]); }
                    else r_light_set(r, tour_ids[q], &L[q]);
                }
                tour_t += dt;
                if (tour_shots && !tour_shot_done && tour_t > ts->secs * 0.6f) { want_shot = true; tour_shot_done = true; }
                if (tour_t > ts->secs) { tour = (tour + 1) % ntour; tour_t = 0.0f; tour_shot_done = false; }
            }
            if (tour_end) { tour = -1; r_set_clouds(r, &tour_clouds); for (int q = 0; q < 3; q++) if (tour_ids[q] >= 0) { r_light dark = { { 0, 0, 0 }, 1.0f, { 0, 0, 0 }, 0.0f, { 0, -1, 0 }, 0.0f, { 0, 0 }, 0, 0.0f, 0.0f }; r_light_set(r, tour_ids[q], &dark); } snprintf(hud, sizeof hud, "gpu2: tour ended"); }
        }
        vec3 f = v3(cosf(pitch) * sinf(yaw), sinf(pitch), -cosf(pitch) * cosf(yaw));
        vec3 right = v3_norm(v3_cross(f, v3(0, 1, 0)));
        static const bool none[SDL_SCANCODE_COUNT];
        if (big && !want_shot) {                                         // the steps of such a picture: what it needs is made (at the usual size); then time stands still and the frames are averaged; then it is taken
            const int ready = big & 2 ? 30 : 1, frames = big & 2 ? 64 : 40;
            if (big_n < ready || (big_n < 900 && (big & 2) && !r_ultra_ready(r) && big_at < 0)) big_n++;
            else if (big_at < 0) { big_at = 0; if (big & 1) r_set_size(r, 1920, 1080); else { const int k = big_h * 2 <= 720 ? 2 : 1; r_set_size(r, big_w * k, big_h * k); } r_set_accumulate(r, true); }
            else if (++big_at >= frames + 4) want_shot = true;
        }
        const bool *k = (seq >= 0 || srv.active || tour >= 0 || big || want_shot) ? none : SDL_GetKeyboardState(NULL);      // (the camera stays where it is while the screenshots are taken)
        if (k[SDL_SCANCODE_LEFT]) yaw -= 1.8f * dt;
        if (k[SDL_SCANCODE_RIGHT]) yaw += 1.8f * dt;
        if (k[SDL_SCANCODE_UP]) pitch += 1.2f * dt;
        if (k[SDL_SCANCODE_DOWN]) pitch -= 1.2f * dt;
        pitch = pitch < -1.55f ? -1.55f : pitch > 1.55f ? 1.55f : pitch;
        float sp = (k[SDL_SCANCODE_LSHIFT] ? 500.0f : 60.0f) * dt;
        if (k[SDL_SCANCODE_W]) pos = v3_add(pos, v3_scale(f, sp));
        if (k[SDL_SCANCODE_S]) pos = v3_sub(pos, v3_scale(f, sp));
        if (k[SDL_SCANCODE_D]) pos = v3_add(pos, v3_scale(right, sp));
        if (k[SDL_SCANCODE_A]) pos = v3_sub(pos, v3_scale(right, sp));
        if (k[SDL_SCANCODE_E]) pos.y += sp;
        if (k[SDL_SCANCODE_Q] || k[SDL_SCANCODE_C]) pos.y -= sp;      // (not Ctrl: that is for Ctrl+Enter)
            {
                GeoCavePt cp; const float g = geo_terrain_height(pos.x, pos.z) + 2.0f; const bool in = geo_cave_count() && geo_cave_dist(pos.x, pos.z, &cp) < -0.25f && pos.y < cp.y + cp.h + 0.8f && pos.y > cp.y - 2.0f;
                if (in && g > cp.y + 2.6f) { pos.y = fminf(fmaxf(pos.y, cp.y + 1.5f), cp.y + 0.72f * cp.h); in_cave = true; }      // (in a gallery: between its floor and its roof)
                else if (in_cave && pos.y < g - 1.0f) pos = was_at;         // (its wall)
                else { in_cave = false; if (pos.y < g) pos.y = g; }
                was_at = pos;
            }      // the camera stays above the ground (the terrain is one-sided: from below it is a wall of back faces)

        if (light_id >= 0) {                            // the camera moving ends the light's editing: L drops a new one
            if (!light_placed) { light_pos = pos; light_placed = true; }
            else if (fabsf(pos.x - light_pos.x) + fabsf(pos.y - light_pos.y) + fabsf(pos.z - light_pos.z) > 0.01f) light_id = -1;
        }
        const r_stats *s = r_get_stats(r);              // the internal size the planner chose last frame: the projection's aspect
        float aspect = s->internal_w > 0 ? (float)s->internal_w / (float)s->internal_h : 4.0f / 3.0f;
        mat4 vp = m4_mul(m4_perspective(g_fov, aspect, 0.5f, 6000.0f), m4_look_at(pos, v3_add(pos, f), v3(0, 1, 0)));
        r_view view;
        memcpy(view.view_proj, vp.m, sizeof view.view_proj);
        view.znear = 0.5f; view.zfar = 6000.0f;
        view.cam_pos[0] = pos.x; view.cam_pos[1] = pos.y; view.cam_pos[2] = pos.z;

        if (seq >= 0) {
            const bool last = seq == nanch * nmodes;
            const int settle = sm == 0 ? 90 : 30;            // a new place needs its virtual texture levels, probes and TAA history; a new mode only the TAA history
            if (seq_frame == 0) r_set_debug(r, last ? 0 : modes[sm].mask);
            if (seq_frame == settle) {
                char path[128];
                if (last) { SDL_CreateDirectory("docs"); snprintf(path, sizeof path, "docs/README.png"); }
                else snprintf(path, sizeof path, "out/%s_%02d_%s.png", anchors[sa].name, sm, modes[sm].name);
                r_screenshot(r, path);
                FILE *fi = fopen("out/space.log", seq == 0 ? "w" : "a");
                if (fi) {
                    if (seq == 0) fprintf(fi, "internal %dx%d, screenshots are the internal image at 2x; %d anchors x %d modes\n", s->internal_w, s->internal_h, nanch, nmodes);
                    if (sm == 0 && !last) fprintf(fi, "\n[%s] camera pos %.2f %.2f %.2f yaw %.4f pitch %.4f (ground there %.1f m)\n", anchors[sa].name, pos.x, pos.y, pos.z, yaw, pitch, geo_terrain_height(pos.x, pos.z));
                    fprintf(fi, "%s: mask %d, gpu %.2f ms, cpu %.2f ms, level %d%%\n", path, last ? 0 : modes[sm].mask, s->gpu_ms, s->cpu_ms, s->level);
                    fclose(fi);
                }
            }
            if (++seq_frame > settle) {
                seq_frame = 0;
                if (++seq >= nsteps) { seq = -1; dbg = seq_dbg; r_set_debug(r, dbg); pos = saved_pos; yaw = saved_yaw; pitch = saved_pitch; fprintf(stderr, "screenshots done: out/ and docs/README.png\n"); if (auto_shots) run = false; }
            }
        }
        if (want_shot) {
            want_shot = false;
            char meta[1400], path[96];
            shot_meta(meta, sizeof meta, r, pos, yaw, pitch, dbg, anchors, nanch, d.model);
            SDL_CreateDirectory("out"); SDL_CreateDirectory("out/shots");
            SDL_Time tn = 0; SDL_DateTime dt;
            SDL_GetCurrentTime(&tn); SDL_TimeToDateTime(tn, &dt, true);
            for (int n = 0;; n++) {                      // (a second one in the same second gets a suffix)
                if (n == 0) snprintf(path, sizeof path, "out/shots/shot_%04d%02d%02d_%02d%02d%02d.png", dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
                else snprintf(path, sizeof path, "out/shots/shot_%04d%02d%02d_%02d%02d%02d_%d.png", dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second, n + 1);
                SDL_PathInfo pi;
                if (!SDL_GetPathInfo(path, &pi) || n > 99) break;
            }
            r_screenshot_meta(r, path, meta);
            fprintf(stderr, "screenshot: %s\n", path);
            if (big) big_done = true;
        }
        if (headless && serve && serve_ready && !srv.active && seq < 0 && srv.exit_code < 0) {      // nobody looks and no ticket waits: draw nothing (it used to draw the last view over and over, day and night)
            serve_poll = 20;
            SDL_Delay(250);
            continue;
        }
        if (drawn == 0 || drawn == 1 || drawn == 30) SDL_Log("gpu2: frame %d at %llu ms", drawn, (unsigned long long)SDL_GetTicks());
        const bool drew = win && !serve && drawn == 0 && !seen_start ? start_frames(r, &view, win) : r_frame(r, &view); r__at = "between two frames"; drawn++; SDL_AddAtomicInt(&watch.beat, 1);
        if (!drew) { fprintf(stderr, "frame: %s\n", SDL_GetError()); break; }
        if (big_done) { big_done = false; big = 0; big_at = -1; r_set_accumulate(r, false); r_set_ultra(r, false); r_set_size(r, 0, 0); }
        if (headless && !srv.active && seq < 0) SDL_Delay(10);       // (the frames before the first ticket)
        if (headless && srv.active && srv.pace > 0.0f && !srv.bench_i && (srv.settle > 0 || srv.wait > 0)) SDL_Delay((Uint32)fminf(s->fence_ms * srv.pace, 60.0f));      // (a ticket's settling frames: the GPU rests as long as it works)
        if (SDL_GetTicks() - t_title > 500) {
            char title[240], qs[16];
            if (s->quality) snprintf(qs, sizeof qs, "  [quality %d]", s->quality); else qs[0] = 0;
            snprintf(title, sizeof title, "gpu2  %.0f fps  gpu %.2f ms  cpu %.2f ms  %dx%d  level %d%%%s  %d chunks%s%s%s",
                     s->fps, s->gpu_ms, s->cpu_ms, s->internal_w, s->internal_h, s->level, qs, s->chunks, (dbg & 1) ? "  [no AO]" : "", (dbg & 2) ? "  [no probes]" : "", (dbg & 4) ? "  [no pt shadow]" : "");
            if (hud[0]) snprintf(title + strlen(title), sizeof title - strlen(title), "  | %s", hud);
            if (srv.active) snprintf(title + strlen(title), sizeof title - strlen(title), "  [ticket %s %d/%d]", srv.name, srv.pc, srv.n);
            if (seq >= 0) snprintf(title + strlen(title), sizeof title - strlen(title), "  [shots %d/%d %s %s]", seq + 1, nsteps, anchors[sa].name, seq == nanch * nmodes ? "readme" : modes[sm].name);
            if (win && !big) SDL_SetWindowTitle(win, title);
            t_title = SDL_GetTicks();
        }
    }
    if (srv.active) srv_finish(&srv, &sc, "ticket ends: the window was closed");
    watch_stop(&watch);
#if GPU2_SOUND
    snd_close(&snd);
#endif
    SDL_free(srv.lines);
    ui_free(&ui);
    r_destroy(r);
    if (win) SDL_DestroyWindow(win);
    SDL_Quit();
    return srv.exit_code >= 0 ? srv.exit_code : 0;
}
