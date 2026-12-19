// world.c: reads the description of the world (part of gpu.c): assets/world.txt, written by library/world/valley.c2 or by hand. It goes through the ages in the order in which they came, and each may change what
// the ones before have left: rock (the noise of terrain.c), water that fills valleys and wears down hills, rivers that cut; then what grows (flora.c); then people, who level, clear, dig and build (ways.c).
// Lines, metres, x to the east and z to the south; # starts a remark:
//   land X Z                                another land altogether: the part of the endless noise that lies X Z from the usual one (rain can only wear what lies within 2 km of 0 0 there)
//   relief K                                how high the hills are: 1 the usual mountains, 0.4 a low country (its lakes stay)
//   plain X Z RX RZ TURN Y ROLL [SX SZ]     gentle ground at the height Y in an ellipse turned by TURN degrees, rising and falling by ROLL, climbing SX and SZ per metre
//   rain X Z R OUT K                        a highland that the rain has worn (assets/erosion.bin) by K (0..1), running out over OUT metres
//   river W0 W1 X Z X Z ..                  from the spring to the lake; W0, W1: half its width there and at its mouth
//   volcano X Z R H                          a volcano R metres in radius and H high, lava in its crater, streams of it down its sides, ash over it
//   geyser X Z R N                           N springs and steam holes within R metres, one of them a geyser, one a pool in all its colours
//   cave X Z R                               galleries in the steepest even slope within R metres: a way along the hill under a few metres of rock, with a mouth at each end, windows, and a hall with a fire in it
//   hall X Z R                               a deep cave in a hill within R metres (2 at most): a way in, a hall 16 m high with a hole in its roof, a second one behind it
//   stacks X Z R N                           N rocks in the sea before the coast within R metres, the first one with an arch through it
//   moor K                                   a treeless land: heather, bog and gorse in the place of woods and meadows (0..1)
//   pond X Z R SIZE KIND                    a small water with a level of its own, SIZE metres in radius, where there is a hollow or level ground within R metres. KIND: cyan (melt water, under rocks),
//                                           mud (brown, in dried mud with cracks), green (dark, in a wood, with duckweed and reeds), peat (a black pool in a bog)
//   farm X Z R                              a barn and its paddock, where there is least to dig within R metres
//   road A B ..                             a cart road from place to place: farm, hamlet, far (a level spot a long way off) or X Z. Where it crosses a river it gets a bridge
//   hamlet X Z N                            N cottages along the road that comes by there, a well, a chapel
//   oldwood X Z R [SIZE]                    a wood that nobody has ever cut, SIZE metres in radius (75), where the woods are deepest within R metres (flora.c: fl_old)
//   castle X Z R                            time: what is left of a castle, on the best knoll within R metres; nobody has cleared the ground there since
//   croft X Z R                             a cottage that has lost its roof, at the edge of a wood within R metres
//   fort X Z R                               a castle that is lived in: walls, towers, a gatehouse, a great tower, houses inside and along the road to its gate (up to 4)
//   tower X Z R                              a watchtower where one sees the furthest (up to 8)
//   light X Z R [1]                          a fire for ships on a head of land by the sea: a stone tower with an open fire on it; 1: a lighthouse with a lamp and red bands, some six hundred years later
//   abbey X Z R                              a ruined church on level ground within R metres
//   ruins X Z R N                            N small ruins within R metres (20 at most): a tower's stump, a chapel's wall, a row of pillars, a corner of a house, a cottage
//   stones X Z R N                          a circle of N standing stones on open ground within R metres
//   jetty X Z R N                           a jetty into the lake, within R metres, with N boats and a rack for the nets
//   box X Z                                 about where the model stands (a test box; the camera starts in front of it): -140 -60 when nothing is said
//   fields X Z R N                          up to N parcels of ploughed land, grain and hay, where the ground allows, with walls and hedges between them
#define WO_RIVERS 8
#define WO_ROADS 8
#define WO_PONDS GEO_PONDS
#define WO_FARM 1e7f                    // the names of places in a road
#define WO_HAMLET 2e7f
#define WO_FAR 3e7f
static struct World { bool ok; int nrain, nriver, nroad, npond; float pond[WO_PONDS][5]; int nfort, ntower; float fort[4][3], tower[8][3], light[4], abbey[3], ruins[4], volcano[4], geyser[3][4], moor; int ngeyser, ncave, nhall; float hall[2][3], cave[4][3], stacks[4]; float farm[3], hamlet[3], fields[4], castle[3], croft[3], stones[4], oldwood[4], jetty[4]; struct { float w0, w1, p[24][2]; int n; } river[WO_RIVERS]; struct { float p[12][2]; int n; } road[WO_ROADS]; } wo;
static float fl_oldw[4];                 // the old forest: its middle, its radius, 1 when there is one (wo_oldwood)
float fl_wood(float x, float z); static float vg_smooth(float a, float b, float x);
// the old forest: where the woods are deepest, off the valley floors. Its land becomes gentle, a wood on rolling ground: that is why it is chosen before anything else is laid out
static bool wo_oldwood(GeoPlain *plain, int *np) {
    const float S = wo.oldwood[3], R = wo.oldwood[2]; const int n = (int)(R / 16.0f); float best = 0.30f, bx = 0.0f, bz = 0.0f, by = 0.0f; fl_oldw[3] = 0.0f;
    for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
        const float x = wo.oldwood[0] + 16.0f * (float)a, z = wo.oldwood[1] + 16.0f * (float)b; float v = 0.0f, m = 0.0f, q = 0.0f; if (a * a + b * b > n * n || fmaxf(fabsf(x), fabsf(z)) > 1300.0f) continue;
        for (int i = 0; i < 24; i++) {
            const float an = 2.4f * (float)i, r = S * sqrtf(((float)i + 0.5f) / 24.0f), px = x + r * cosf(an), pz = z + r * sinf(an), h = geo_terrain_height(px, pz); bool taken = h < 0.5f;
            for (int k = 0; k < *np && !taken; k++) { const float c = cosf(plain[k].yaw), s = sinf(plain[k].yaw), dx = px - plain[k].x, dz = pz - plain[k].z; taken = hypotf((dx * c + dz * s) / plain[k].rx, (-dx * s + dz * c) / plain[k].rz) < 1.35f; }
            m += h / 24.0f; q += h * h / 24.0f; if (!taken) v += vg_smooth(0.50f, 0.58f, fl_wood(px, pz)) / 24.0f;
        }
        v -= 0.010f * sqrtf(fmaxf(q - m * m, 0.0f)) + 0.0003f * hypotf(x - wo.oldwood[0], z - wo.oldwood[1]) + 0.02f * fmaxf(m - 34.0f, 0.0f);
        if (v > best) { best = v; bx = x; bz = z; by = m; }
    }
    if (best <= 0.30f) { SDL_Log("gpu2: no wood deep enough for an old forest"); return false; }
    fl_oldw[0] = bx; fl_oldw[1] = bz; fl_oldw[2] = S; fl_oldw[3] = 1.0f;
    if (*np < 8) plain[(*np)++] = (GeoPlain){ bx, bz, 1.15f * S, 1.15f * S, 0.0f, fmaxf(fminf(by, 30.0f), 6.0f), 8.0f, 0.0f, 0.0f };
    SDL_Log("gpu2: an old forest at %.0f %.0f, %.0f m across", (double)bx, (double)bz, (double)(2.0f * S)); return true;
}
// the ponds, once the rivers run: each where the ground is level or hollow already, off the rivers and the lakes; a cyan one high up under rocks, a dark green one among trees, a brown one in the open
static void wo_springs(void) {                          // hot water: the big pool in the middle, the geyser beside it, small pools and steam round about
    geo_vent_clear(); if (geo_volcano()[3] > 0.0f) { const float *q = geo_volcano(); const GeoPond l = { q[0], q[1], q[5] * 0.62f, q[4], GEO_POND_LAVA }; geo_pond_add(&l); }
    for (int k = 0; k < wo.ngeyser; k++) {
        const float *w = wo.geyser[k]; const int n = (int)(w[2] / 6.0f); float best = 1e9f, X = w[0], Z = w[1];
        for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
            const float x = w[0] + 6.0f * (float)a, z = w[1] + 6.0f * (float)b; if (a * a + b * b > n * n || geo_river_dist(x, z, NULL) < 40.0f || geo_coast(x, z) < 1.0f) continue; float lo = 1e9f, hi = -1e9f;
            for (int i = 0; i < 16; i++) { const float an = 0.392699f * (float)i, r = i & 1 ? 40.0f : 18.0f, h = geo_terrain_height(x + r * cosf(an), z + r * sinf(an)); lo = fminf(lo, h); hi = fmaxf(hi, h); } const float v = hi - lo + (lo < 0.8f ? 50.0f : 0.0f) + 0.02f * hypotf(x - w[0], z - w[1]); if (v < best) { best = v; X = x; Z = z; }
        }
        if (best > 40.0f) { SDL_Log("gpu2: no level place for hot springs near %.0f %.0f", (double)w[0], (double)w[1]); continue; }
        #define LOW(PX, PZ, S) float y = 1e9f; for (int i = 0; i < 12; i++) y = fminf(y, geo_terrain_height((PX) + (S) * cosf(0.523599f * (float)i), (PZ) + (S) * sinf(0.523599f * (float)i)))
        { LOW(X, Z, 13.0f); const GeoPond p = { X, Z, 12.0f, y - 0.05f, GEO_POND_HOT }; geo_pond_add(&p); const GeoVent v = { X, y, Z, 8.0f, GEO_VENT_STEAM }; geo_vent_add(&v); }
        const int many = (int)w[3]; for (int i = 0; i < many; i++) {
            const uint32_t q = vg_hash(9800u + (uint32_t)(k * 40 + i)); const float an = i ? 2.4f * (float)i + 1.2f * vg_h01(q) : 0.7f, r = i ? 25.0f + 4.2f * (float)i * (0.7f + 0.6f * vg_h01(q + 1u)) : 34.0f, x = X + r * cosf(an), z = Z + r * sinf(an); if (geo_pond_dist(x, z, NULL) < 9.0f || geo_terrain_height(x, z) < 0.6f) continue;
            if (!i || (i % 5 == 1 && geo_pond_count() < GEO_PONDS - 1)) { const float s = i ? 3.0f + 2.0f * vg_h01(q + 2u) : 3.6f; LOW(x, z, s + 1.0f); const GeoPond p = { x, z, s, y - 0.05f, GEO_POND_HOT }; geo_pond_add(&p); const GeoVent v = { x, y, z, i ? s * 0.7f : 21.0f, i ? GEO_VENT_STEAM : GEO_VENT_GEYSER }; geo_vent_add(&v); }
            else { const GeoVent v = { x, geo_terrain_height(x, z), z, 0.7f + 1.1f * vg_h01(q + 3u), GEO_VENT_STEAM }; geo_vent_add(&v); }
        }
        #undef LOW
        SDL_Log("gpu2: hot springs at %.0f %.0f", (double)X, (double)Z);
    }
}
// a way along a hill at one height, both ways from a place: how far it gets before the slope grows too gentle, too steep or turns too sharply. p: its points, 2 m apart, the start in the middle
static int wo_contour(float x0, float z0, float (*p)[2]) {
    enum { M = 24 }; float side[2][M][2]; int n[2] = { 0, 0 }; const float H = geo_terrain_height(x0, z0);
    for (int s = 0; s < 2; s++) {
        float x = x0, z = z0, px = 0.0f, pz = 0.0f;
        for (int i = 0; i < M; i++) {
            const float e = 3.0f, gx = (geo_terrain_height(x + e, z) - geo_terrain_height(x - e, z)) / (2.0f * e), gz = (geo_terrain_height(x, z + e) - geo_terrain_height(x, z - e)) / (2.0f * e), g = sqrtf(gx * gx + gz * gz); if (g < 0.50f || g > 1.7f || geo_river_dist(x, z, NULL) < 14.0f || geo_coast(x, z) < 0.8f) break;
            float dx = (s ? 1.0f : -1.0f) * -gz / g, dz = (s ? 1.0f : -1.0f) * gx / g; if (i && dx * px + dz * pz < 0.55f) break; px = dx; pz = dz;
            if (i || s) { side[s][n[s]][0] = x; side[s][n[s]++][1] = z; }
            x += 2.0f * dx; z += 2.0f * dz; const float o = (H - geo_terrain_height(x, z)) / g; if (fabsf(o) > 1.6f) break; x += gx / g * o; z += gz / g * o;
        }
    }
    int k = 0; for (int i = n[0] - 1; i >= 0; i--, k++) { p[k][0] = side[0][i][0]; p[k][1] = side[0][i][1]; } for (int i = 0; i < n[1]; i++, k++) { p[k][0] = side[1][i][0]; p[k][1] = side[1][i][1]; } return k;
}
static float wo_arch[5];                                // the rock with the arch: x, z, the way it is long, 1 when there is one
#define WO_MOUTHS 20
static float wo_mouth[WO_MOUTHS][4]; static int wo_nmouth;      // where the galleries come out: the middle of each hole, half its height
static void wo_mouth_add(const GeoCavePt *c, int n) { for (int i = 0; i < n && wo_nmouth < WO_MOUTHS; i++) if (geo_terrain_height(c[i].x, c[i].z) < c[i].y + 0.75f * c[i].h) { float *m = wo_mouth[wo_nmouth++]; m[0] = c[i].x; m[1] = c[i].y + 0.5f * c[i].h; m[2] = c[i].z; m[3] = 0.5f * c[i].h; return; } }
static float wo_cave_at[4][4];                          // the halls: x, z, the floor, 1 when there is one
static void wo_caves(void) {
    wo_nmouth = 0; geo_cave_clear(); memset(wo_cave_at, 0, sizeof wo_cave_at);
    if (wo_arch[4] > 0.5f) { GeoCavePt c[3]; for (int i = 0; i < 3; i++) c[i] = (GeoCavePt){ wo_arch[0] - wo_arch[3] * 15.0f * (float)(i - 1), wo_arch[1] + wo_arch[2] * 15.0f * (float)(i - 1), -3.4f, 3.4f + 2.2f * fabsf((float)(i - 1)), 7.4f + 1.6f * fabsf((float)(i - 1)), 0 }; geo_cave_add(c, 3); for (int e = -1; e <= 1; e += 2) { float *m = wo_mouth[wo_nmouth++]; m[0] = wo_arch[0] - wo_arch[3] * 5.0f * (float)e; m[1] = -0.4f; m[2] = wo_arch[1] + wo_arch[2] * 5.0f * (float)e; m[3] = 3.3f; } }
    for (int k = 0; k < wo.ncave; k++) {
        const float *w = wo.cave[k]; const int n = (int)(w[2] / 7.0f); float best = 0.0f, P[48][2], Q[48][2]; int np = 0;
        for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
            const float x = w[0] + 7.0f * (float)a, z = w[1] + 7.0f * (float)b, h = geo_terrain_height(x, z); if (a * a + b * b > n * n || h < 12.0f || h > 70.0f) continue; const int c = wo_contour(x, z, Q); if (c < 14) continue;
            const float v = (float)c - 0.012f * hypotf(x - w[0], z - w[1]) - 0.06f * fabsf(h - 26.0f); if (v > best) { best = v; np = c; memcpy(P, Q, sizeof P); }
        }
        if (np < 14) { SDL_Log("gpu2: no slope for a cave near %.0f %.0f", (double)w[0], (double)w[1]); continue; }
        // the way under the hill: 6.6 m under the ground, its floor level; at its ends and at the windows it turns down the slope and comes out
        const int mid = np / 2; const float Y = geo_terrain_height(P[mid][0], P[mid][1]) - 6.6f; GeoCavePt c[64]; int nc = 0;
        for (int i = 0; i < np; i++) { const float u = vg_h01(vg_hash(9950u + (uint32_t)(k * 50 + i / 3))), hall = expf(-(float)((i - mid) * (i - mid)) / 7.0f); c[nc++] = (GeoCavePt){ P[i][0], P[i][1], Y + 0.25f * sinf((float)i * 0.6f), 1.35f + 0.5f * u + 1.9f * hall, 2.9f + 0.5f * u + 0.9f * hall, 0 }; }
        geo_cave_add(c, nc);
        for (int j = 0; j < 4; j++) {                       // the two mouths, and two windows
            const int i = j == 0 ? 0 : j == 1 ? np - 1 : j == 2 ? mid - 5 : mid + 5; float x = P[i][0], z = P[i][1]; nc = 0; const float r = j < 2 ? 1.5f : 1.0f, hh = j < 2 ? 3.0f : 2.0f, lift = j < 2 ? 0.0f : 0.7f;
            for (int q = 0; q < 16; q++) {
                c[nc++] = (GeoCavePt){ x, z, Y + lift, r + 0.05f * (float)q, hh + 0.05f * (float)q, 0 }; if (geo_terrain_height(x, z) < Y - 1.2f) break;
                const float e = 2.0f, gx = geo_terrain_height(x + e, z) - geo_terrain_height(x - e, z), gz = geo_terrain_height(x, z + e) - geo_terrain_height(x, z - e), g = sqrtf(gx * gx + gz * gz) + 1e-4f; float dx = -gx / g, dz = -gz / g;
                if (j < 2 && q < 3) { const int o = j ? np - 3 : 2; const float ex = P[i][0] - P[o][0], ez = P[i][1] - P[o][1], l = sqrtf(ex * ex + ez * ez) + 1e-4f; dx = 0.6f * dx + 0.8f * ex / l; dz = 0.6f * dz + 0.8f * ez / l; }
                x += 1.5f * dx; z += 1.5f * dz;
            }
            geo_cave_add(c, nc); wo_mouth_add(c, nc);
        }
        wo_cave_at[k][0] = P[mid][0]; wo_cave_at[k][1] = P[mid][1]; wo_cave_at[k][2] = Y; wo_cave_at[k][3] = 1.0f; SDL_Log("gpu2: a cave at %.0f %.0f, its floor at %.0f m, %d m long", (double)P[mid][0], (double)P[mid][1], (double)Y, 2 * np);
    }
}
// the deep caves (`hall X Z R`): a gallery that goes down into a hill from a mouth in its side, and opens into a hall some 16 m high with a hole in its roof; behind that a second one. src/ground.c draws them from a grid of their own
static float wo_hall[4][5]; static int wo_nhall;        // the halls: x, z, the floor, half the width, the height
static float wo_shaft[2][4]; static int wo_nshaft;      // the holes: x, z, half the width, the floor under it
static float wo_low(float x, float z, float r, float *hi) { float m = 1e9f, M = -1e9f; for (int i = 0; i < 17; i++) { const float a = 0.785398f * (float)i, q = i > 15 ? 0.0f : i > 7 ? r : 0.5f * r, h = geo_terrain_height(x + q * cosf(a), z + q * sinf(a)); m = fminf(m, h); M = fmaxf(M, h); } if (hi) *hi = M; return m; }
static void wo_halls(void) {
    wo_nhall = wo_nshaft = 0;
    for (int k = 0; k < wo.nhall; k++) {
        const float *w = wo.hall[k], H = 16.0f, R = 13.0f, H2 = 10.0f, R2 = 8.5f; float best = -1e9f, X = 0, Z = 0, A = 0, S = 0, A2 = 0; const int n = (int)(w[2] / 12.0f);
        for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
            const float x = w[0] + 12.0f * (float)a, z = w[1] + 12.0f * (float)b; if (a * a + b * b > n * n || geo_coast(x, z) < 0.95f) continue; const float h = geo_terrain_height(x, z); if (h < 32.0f || h > 170.0f) continue;
            float hi; const float lo = wo_low(x, z, R + 3.0f, &hi), Y = lo - H - 5.0f; if (hi - lo > 14.0f || Y < 4.0f || geo_river_dist(x, z, NULL) < 40.0f || geo_cave_dist(x, z, NULL) < 40.0f) continue;
            for (int e = 0; e < 16; e++) {
                const float an = 0.392699f * (float)e, c = cosf(an), s = sinf(an); float l = R + 8.0f; while (l < 110.0f && geo_terrain_height(x + c * l, z + s * l) > Y + 9.0f) l += 2.0f; if (l < 38.0f || l > 100.0f) continue;      // (l: where the hill has come down to the mouth)
                const float mx = x + c * l, mz = z + s * l, fall = (geo_terrain_height(mx - 4.0f * c, mz - 4.0f * s) - geo_terrain_height(mx + 4.0f * c, mz + 4.0f * s)) / 8.0f; if (fall < 0.5f || geo_river_dist(mx, mz, NULL) < 12.0f || geo_coast(mx, mz) < 0.95f || geo_terrain_height(mx + 8.0f * c, mz + 8.0f * s) < 1.0f) continue;
                for (int f = -2; f <= 2; f++) {         // the second hall: on, or off to a side
                    const float a2 = an + 3.14159f + 0.7f * (float)f, D = R + R2 + 12.0f, x2 = x + D * cosf(a2), z2 = z + D * sinf(a2); if (wo_low(x2, z2, R2 + 2.0f, NULL) < Y - 2.0f + H2 + 4.0f) continue;
                    const float v = 3.0f * fminf(fall, 1.4f) - 0.05f * fabsf(l - 56.0f) - 0.10f * (hi - lo) - 0.004f * hypotf(x - w[0], z - w[1]) + 0.3f * fabsf((float)f); if (v > best) { best = v; X = x; Z = z; A = an; S = l; A2 = a2; }
                }
            }
        }
        if (best < -1e8f) { SDL_Log("gpu2: no hill for a hall near %.0f %.0f", (double)w[0], (double)w[1]); continue; }
        const float Y = wo_low(X, Z, R + 3.0f, NULL) - H - 5.0f, c = cosf(A), s = sinf(A), Ym = geo_terrain_height(X + c * S, Z + s * S) - 0.4f; GeoCavePt q[48]; int m = 0;
        for (float l = S + 5.0f; l > R - 3.0f; l -= 3.0f) {      // the way in, with a bend or two; it goes down gently, then faster
            const float t = fminf(fmaxf((S - l) / (S - R), 0.0f), 1.0f), side = 5.0f * sinf(t * 7.0f) * t * (1.0f - t) * 4.0f, u = vg_h01(vg_hash(9970u + (uint32_t)(k * 64 + m))); if (m < 48) q[m++] = (GeoCavePt){ X + c * l - s * side, Z + s * l + c * side, Ym + (Y + 0.3f - Ym) * t * t * (3.0f - 2.0f * t), 1.7f + 0.7f * u + 1.2f * t * t, 3.3f + 0.8f * u + 2.0f * t * t, 0 };
        }
        geo_cave_add(q, m); wo_mouth_add(q, m);
        q[0] = (GeoCavePt){ X + 6.0f * c, Z + 6.0f * s, Y + 0.2f, R - 3.0f, H - 3.0f, 0 }; q[1] = (GeoCavePt){ X, Z, Y, R, H, 0 }; q[2] = (GeoCavePt){ X + 7.0f * cosf(A2), Z + 7.0f * sinf(A2), Y - 0.4f, R - 3.5f, H - 4.0f, 0 }; geo_cave_add(q, 3);
        const float D = R + R2 + 12.0f; m = 0; for (float l = R - 1.0f; l < D - R2 + 5.0f; l += 3.0f) { const float t = (l - R + 1.0f) / (D - R2 + 5.0f - R); q[m++] = (GeoCavePt){ X + l * cosf(A2) - 2.5f * sinf(A2) * sinf(t * 3.14f), Z + l * sinf(A2) + 2.5f * cosf(A2) * sinf(t * 3.14f), Y - 0.4f - 1.6f * t, 2.0f, 3.6f, 0 }; } geo_cave_add(q, m);
        const float x2 = X + D * cosf(A2), z2 = Z + D * sinf(A2); q[0] = (GeoCavePt){ x2 - 3.0f * cosf(A2), z2 - 3.0f * sinf(A2), Y - 2.0f, R2 - 1.5f, H2 - 1.0f, 0 }; q[1] = (GeoCavePt){ x2 + 4.0f * cosf(A2), z2 + 4.0f * sinf(A2), Y - 2.2f, R2, H2, 0 }; geo_cave_add(q, 2);
        { const float a = A + 1.9f; wo_shaft[wo_nshaft][0] = X + 4.0f * cosf(a); wo_shaft[wo_nshaft][1] = Z + 4.0f * sinf(a); wo_shaft[wo_nshaft][2] = 3.2f; wo_shaft[wo_nshaft++][3] = Y; }
        const float A_[2][5] = { { X, Z, Y, R, H }, { x2, z2, Y - 2.0f, R2, H2 } }; memcpy(wo_hall[wo_nhall], A_, sizeof A_); wo_nhall += 2;
        SDL_Log("gpu2: a hall at %.0f %.0f, its floor at %.0f m, %.0f m under the hill; the mouth at %.0f %.0f, %.0f m away", (double)X, (double)Z, (double)Y, (double)(geo_terrain_height(X, Z) - Y), (double)(X + c * S), (double)(Z + s * S), (double)S);
    }
}
static void wo_ponds(void) {
    geo_pond_clear(); wo_springs();
    for (int q = 0; q < wo.npond; q++) {
        const float *w = wo.pond[q], S = fmaxf(fminf(w[3], 45.0f), 3.0f), step = fmaxf(4.0f, w[2] / 24.0f); const int kind = (int)w[4], n = (int)(w[2] / step); float best = 1e9f; GeoPond o = { 0.0f, 0.0f, S, 0.0f, kind };
        for (int b = -n; b <= n; b++) for (int a = -n; a <= n; a++) {
            const float x = w[0] + step * (float)a, z = w[1] + step * (float)b; if (a * a + b * b > n * n || geo_coast(x, z) < 1.0f || geo_river_dist(x, z, NULL) < S * 1.5f + 9.0f) continue;
            float lo = 1e9f, hi = -1e9f, m = 0.0f, rim = 0.0f, wood = 0.0f, rock = 0.0f; bool wet = false;
            for (int i = 0; i < 20; i++) { const float an = 0.62832f * (float)i, r = i < 10 ? S * 1.15f : S * 0.55f, X = x + r * cosf(an), Z = z + r * sinf(an), h = geo_terrain_height(X, Z); lo = fminf(lo, h); hi = fmaxf(hi, h); m += h / 20.0f; if (i < 10) rim += h / 10.0f; wood += vg_smooth(0.46f, 0.54f, fl_wood(X, Z)) / 20.0f; wet |= h < 0.2f; }
            if (wet) continue;
            for (int i = 0; i < 8; i++) { const float an = 0.785398f * (float)i; rock += fmaxf(geo_terrain_height(x + (S + 45.0f) * cosf(an), z + (S + 45.0f) * sinf(an)) - m, 0.0f) / 8.0f; }
            const float old = fl_oldw[3] > 0.5f ? hypotf(x - fl_oldw[0], z - fl_oldw[1]) - fl_oldw[2] : 1e9f;
            float v = 1.0f * (hi - lo) + 0.6f * (m - rim) + 0.02f * hypotf(x - w[0], z - w[1]) + (kind == GEO_POND_PEAT ? 0.0f : kind == GEO_POND_GREEN ? 5.0f * (1.0f - wood) : kind == GEO_POND_CYAN ? 2.0f * wood - 0.15f * fminf(rock, 25.0f) + 0.12f * fabsf(m - 46.0f) : 4.0f * wood); if (kind != GEO_POND_GREEN && old < 20.0f) v += 20.0f;
            if (v < best) { best = v; o.x = x; o.z = z; o.y = lo + 0.25f * (rim - lo) - 0.10f; }
        }
        if (best < 1e8f && geo_pond_add(&o)) SDL_Log("gpu2: a %s pond at %.0f %.0f, %.1f m high, %.0f m across", kind == GEO_POND_CYAN ? "cyan" : kind == GEO_POND_MUD ? "muddy" : "green", (double)o.x, (double)o.z, (double)o.y, (double)(2.0f * S)); else SDL_Log("gpu2: no place for a pond near %.0f %.0f", (double)w[0], (double)w[1]);
    }
}
static void wo_stacks(void) {
    if (wo.stacks[3] < 0.5f) return; GeoStack s[16]; int n = 0, want = (int)wo.stacks[3]; if (want > 16) want = 16;
    for (int t = 0; t < 6000 && n < want; t++) {
        const uint32_t q = vg_hash(9300u + (uint32_t)t); const float a = 6.2831853f * vg_h01(q), r = wo.stacks[2] * sqrtf(vg_h01(q + 1u)), x = wo.stacks[0] + r * cosf(a), z = wo.stacks[1] + r * sinf(a), h = geo_terrain_height(x, z); if (h > (n ? -4.5f : -5.0f) || h < -13.0f) continue;
        GeoStack o = { x, z, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }; const float e = 12.0f, gx = geo_terrain_height(x + e, z) - geo_terrain_height(x - e, z), gz = geo_terrain_height(x, z + e) - geo_terrain_height(x, z - e), g = sqrtf(gx * gx + gz * gz) + 1e-3f; o.c = gx / g; o.s = gz / g;      // (a rock is long toward the land: what is left of a headland)
        const float u = vg_h01(q + 2u); o.rz = n ? 3.0f + 3.5f * u * u : 4.6f; o.rx = n ? o.rz * (1.0f + 0.9f * vg_h01(q + 3u)) : 15.0f; o.top = n ? 5.0f + 15.0f * vg_h01(q + 4u) * (0.4f + 0.6f * u) : 6.8f;
        bool free_ = true; for (int i = 0; i < n && free_; i++) free_ = hypotf(s[i].x - x, s[i].z - z) > s[i].rx + o.rx + 7.0f; if (!free_) continue;
        if (!n) { wo_arch[0] = x; wo_arch[1] = z; wo_arch[2] = o.c; wo_arch[3] = o.s; wo_arch[4] = 1.0f; } s[n++] = o;
    }
    geo_set_stacks(s, n); SDL_Log("gpu2: %d rocks in the sea near %.0f %.0f", n, (double)wo_arch[0], (double)wo_arch[1]);
}
static bool wo_load(const char *path) {
    fl_oldw[3] = 0.0f; geo_set_land(0.0f, 0.0f); geo_set_relief(1.0f);
    memset(&wo, 0, sizeof wo); wo_box[0] = -140.0f; wo_box[1] = -60.0f; wo_box[2] = 0.0f; geo_set_plains(NULL, 0); geo_set_volcano(NULL); geo_set_stacks(NULL, 0); wo_arch[4] = 0.0f; geo_vent_clear(); geo_set_rain(NULL, -1); if (!path || !strcmp(path, "none")) return false;
    size_t size = 0; char *text = (char *)SDL_LoadFile(path, &size); if (!text) { SDL_Log("gpu2: no %s: the plain land", path); return false; }
    static GeoPlain plain[8]; static float rain[8][5]; int np = 0, line = 0, bad = 0;
    for (char *s = text; s && *s; line++) {
        char *e = strchr(s, '\n'); if (e) *e = 0; char *h = strchr(s, '#'); if (h) *h = 0;
        char cmd[16] = ""; float v[56]; int n = 0, at = 0; if (sscanf(s, "%15s%n", cmd, &at) == 1) {
            for (char *q = s + at; n < 56;) { while (*q == ' ' || *q == '\t' || *q == '\r') q++; if (!*q) break; char *z = q; const float f = strtof(q, &z); if (z != q) { v[n++] = f; q = z; continue; }
                const float name = !strncmp(q, "farm", 4) ? WO_FARM : !strncmp(q, "hamlet", 6) ? WO_HAMLET : !strncmp(q, "far", 3) ? WO_FAR : !strncmp(q, "cyan", 4) ? (float)GEO_POND_CYAN : !strncmp(q, "mud", 3) ? (float)GEO_POND_MUD : !strncmp(q, "green", 5) ? (float)GEO_POND_GREEN : !strncmp(q, "peat", 4) ? (float)GEO_POND_PEAT : 0.0f; if (!name) { n = -1; break; } v[n++] = name; if (n < 56) v[n++] = 0.0f; while (*q && *q != ' ' && *q != '\t' && *q != '\r') q++; }
            bool ok = true;
            if (!strcmp(cmd, "relief") && n == 1) { geo_set_relief(fmaxf(fminf(v[0], 2.0f), 0.05f)); s = e ? e + 1 : NULL; continue; }
            if (!strcmp(cmd, "land") && n == 2) { geo_set_land(v[0], v[1]); s = e ? e + 1 : NULL; continue; }
            if (!strcmp(cmd, "plain") && n >= 7 && np < 8) plain[np++] = (GeoPlain){ v[0], v[1], fmaxf(v[2], 10.0f), fmaxf(v[3], 10.0f), v[4] * 0.0174532925f, v[5], v[6], n > 8 ? v[7] : 0.0f, n > 8 ? v[8] : 0.0f };
            else if (!strcmp(cmd, "rain") && n == 5 && wo.nrain < 8) memcpy(rain[wo.nrain++], v, sizeof rain[0]);
            else if (!strcmp(cmd, "river") && n >= 6 && !(n & 1) && n <= 50 && wo.nriver < WO_RIVERS) { wo.river[wo.nriver].w0 = v[0]; wo.river[wo.nriver].w1 = v[1]; wo.river[wo.nriver].n = n / 2 - 1; memcpy(wo.river[wo.nriver++].p, v + 2, sizeof(float) * (size_t)(n - 2)); }
            else if (!strcmp(cmd, "pond") && n == 6 && wo.npond < WO_PONDS) memcpy(wo.pond[wo.npond++], v, sizeof wo.pond[0]);
            else if (!strcmp(cmd, "farm") && n == 3) memcpy(wo.farm, v, sizeof wo.farm);
            else if (!strcmp(cmd, "road") && n >= 4 && !(n & 1) && n <= 24 && wo.nroad < WO_ROADS) { wo.road[wo.nroad].n = n / 2; memcpy(wo.road[wo.nroad++].p, v, sizeof(float) * (size_t)n); }
            else if (!strcmp(cmd, "hamlet") && n == 3) memcpy(wo.hamlet, v, sizeof wo.hamlet);
            else if (!strcmp(cmd, "oldwood") && (n == 3 || n == 4)) { memcpy(wo.oldwood, v, sizeof(float) * 3); wo.oldwood[3] = n == 4 ? v[3] : 75.0f; }
            else if (!strcmp(cmd, "jetty") && n == 4) memcpy(wo.jetty, v, sizeof wo.jetty);
            else if (!strcmp(cmd, "box") && n == 2) { wo_box[0] = v[0]; wo_box[1] = v[1]; wo_box[2] = 1.0f; }
            else if (!strcmp(cmd, "volcano") && n == 4) memcpy(wo.volcano, v, 16);
            else if (!strcmp(cmd, "geyser") && n == 4 && wo.ngeyser < 3) memcpy(wo.geyser[wo.ngeyser++], v, 16);
            else if (!strcmp(cmd, "cave") && n == 3 && wo.ncave < 4) memcpy(wo.cave[wo.ncave++], v, 12);
            else if (!strcmp(cmd, "hall") && n == 3 && wo.nhall < 2) memcpy(wo.hall[wo.nhall++], v, 12);
            else if (!strcmp(cmd, "stacks") && n == 4) memcpy(wo.stacks, v, 16);
            else if (!strcmp(cmd, "moor") && n == 1) wo.moor = fminf(fmaxf(v[0], 0.0f), 1.0f);
            else if (!strcmp(cmd, "fort") && n == 3 && wo.nfort < 4) memcpy(wo.fort[wo.nfort++], v, 12);
            else if (!strcmp(cmd, "tower") && n == 3 && wo.ntower < 8) memcpy(wo.tower[wo.ntower++], v, 12);
            else if (!strcmp(cmd, "light") && (n == 3 || n == 4)) memcpy(wo.light, v, (size_t)n * 4);
            else if (!strcmp(cmd, "abbey") && n == 3) memcpy(wo.abbey, v, 12);
            else if (!strcmp(cmd, "ruins") && n == 4) memcpy(wo.ruins, v, 16);
            else if (!strcmp(cmd, "castle") && n == 3) memcpy(wo.castle, v, sizeof wo.castle);
            else if (!strcmp(cmd, "croft") && n == 3) memcpy(wo.croft, v, sizeof wo.croft);
            else if (!strcmp(cmd, "stones") && n == 4) memcpy(wo.stones, v, sizeof wo.stones);
            else if (!strcmp(cmd, "fields") && n == 4) memcpy(wo.fields, v, sizeof wo.fields);
            else ok = false;
            if (!ok) { SDL_Log("gpu2: %s, line %d: cannot read \"%s ..\"", path, line + 1, cmd); bad++; }
        }
        s = e ? e + 1 : NULL;
    }
    SDL_free(text); geo_set_plains(plain, np); geo_set_volcano(wo.volcano); wo_stacks(); if (wo.oldwood[2] > 0.0f && wo_oldwood(plain, &np)) geo_set_plains(plain, np); geo_set_rain((const float (*)[5])rain, wo.nrain); wo.ok = true;
    SDL_Log("gpu2: the world of %s: %d plains, %d highlands worn by rain, %d rivers, %d roads, %.0f cottages, %.0f fields%s", path, np, wo.nrain, wo.nriver, wo.nroad, (double)wo.hamlet[2], (double)wo.fields[3], bad ? " (and lines that make no sense)" : ""); return true;
}
