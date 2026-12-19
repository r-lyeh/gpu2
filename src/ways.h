// ways.h: the things people have left in the land (src/ways.c places them, src/flora.c draws them)
#define WY_THINGS 4096
typedef struct WyThing { float x, z, y, yaw, tilt, scale, far_; int name; } WyThing;      // tilt: how much it climbs per metre along its length; far_: drawn to so many metres
enum { WT_WALL_A, WT_WALL_B, WT_FENCE_A, WT_FENCE_B, WT_GATE, WT_BARN, WT_HAY, WT_COTTAGE_A, WT_COTTAGE_B, WT_COTTAGE_C, WT_COTTAGE_D, WT_CHAPEL, WT_BRIDGE, WT_WELL, WT_KEEP, WT_CURTAIN_A, WT_CURTAIN_B, WT_CROFT, WT_RUBBLE, WT_MENHIR, WT_JETTY, WT_BOAT, WT_NETS,
       WT_RAMPART_A, WT_RAMPART_B, WT_TOWER_A, WT_TOWER_B, WT_GATEHOUSE, WT_DONJON, WT_HALL, WT_TIMBER_A, WT_TIMBER_B, WT_TIMBER_C, WT_LIGHT, WT_WATCH,
       WT_BEACON, WT_ABBEY_A, WT_ABBEY_B, WT_ABBEY_C, WT_STUMP, WT_STUB, WT_PILLAR_A, WT_PILLAR_B, WT_BLOCKS_A, WT_BLOCKS_B, WT_FIRE, WT_BRAZIER,
       WT_HEDGE_A, WT_HEDGE_B, WT_HEDGE_C, WT_APPLE, WT_BIRCH, WT_FERN, WT_NAMES };      // (from WT_HEDGE_A on: what grows)
static const char *const WT_NAME[WT_NAMES] = { "wall a", "wall b", "fence a", "fence b", "gate", "barn", "haycock", "cottage a", "cottage b", "cottage c", "cottage d", "chapel", "bridge", "well",
    "keep", "curtain a", "curtain b", "croft", "rubble", "menhir", "jetty", "boat", "nets",
    "rampart a", "rampart b", "tower a", "tower b", "gatehouse", "donjon", "hall", "timber a", "timber b", "timber c", "lighthouse", "watchtower", "beacon", "abbey a", "abbey b", "abbey c", "stump", "stub", "pillar a", "pillar b", "blocks a", "blocks b", "campfire", "brazier", "hazel", "hawthorn", "bramble", "oak d", "birch d", "fern b" };
static WyThing wy_thing[WY_THINGS]; static int wy_nthing;
static float wy_farm[4];                // the barn: x, z, which way it faces, 1 when there is one
static float wy_hamlet[4], wy_bridge[4]; // the well: x, z, which way the road goes there, 1; the first bridge: the same
#define WY_OLD 24
static float wy_old[WY_OLD][4];             // what is left of the castle, the old cottage and the stone circle, then the church, then the small ones (ruins): x, z, how far it reaches, 1 when there is one
#define WY_FORTS 4
static float wy_fort[WY_FORTS][4]; static int wy_nfort;      // the castles that are lived in: x, z, yaw (the gate looks along its z), how far they reach
static float wy_light[4];              // the lighthouse: x, z, how high its lamp is, 1 when there is one
#define WY_TOWERS 8
static float wy_tower[WY_TOWERS][3]; static int wy_ntower;
static float wy_pier[4];               // the jetty: x, z, which way it goes out, 1 when there is one
static float wy_paddock[3];             // the walled meadow by the barn: x, z, its mean radius (0: none)
#define WY_WALL 160
static float wy_mesh(float x, float z);
// what people build comes before what lies there: they break the rock that is in the way. How far a place is from a thing's own ground (m, below 0: on it)
static float wy_from(const WyThing *t, float x, float z) {
    //                                     walls        fences       gate  barn  hay   cottages                chapel bridge well  keep  curtains    croft rubble stone jetty boat nets hedges            apple birch fern
    static const float HL[WT_NAMES] = { 1.1f, 1.1f, 1.6f, 1.6f, 1.6f, 5.6f, 0.6f, 5.0f, 5.8f, 3.9f, 6.3f, 7.6f, 8.7f, 0.9f, 5.0f, 3.6f, 3.6f, 4.7f, 1.6f, 0.6f, 0.5f, 2.2f, 2.6f, 4.0f, 4.0f, 4.0f, 4.0f, 7.0f, 6.2f, 7.8f, 4.1f, 3.6f, 5.2f, 4.3f, 1.7f, 4.6f, 5.3f, 5.3f, 5.6f, 3.4f, 3.1f, 0.7f, 0.7f, 2.4f, 3.0f, 0.8f, 0.4f, 0.8f, 0.8f, 0.8f, 0.4f, 0.3f, 0.3f }, HW[WT_NAMES] = { 0.35f, 0.35f, 0.15f, 0.15f, 0.8f, 4.2f, 0.6f, 3.2f, 3.2f, 3.9f, 3.9f, 3.2f, 2.3f, 0.9f, 5.0f, 0.9f, 0.9f, 2.8f, 1.6f, 0.6f, 0.5f, 0.8f, 0.6f, 1.6f, 1.6f, 4.0f, 4.0f, 4.2f, 6.2f, 4.3f, 3.3f, 3.4f, 3.3f, 4.3f, 1.7f, 4.6f, 1.4f, 1.4f, 1.5f, 3.4f, 0.9f, 0.7f, 0.7f, 2.4f, 3.0f, 0.8f, 0.4f, 0.6f, 0.6f, 0.6f, 0.4f, 0.3f, 0.3f };
    const float c = cosf(t->yaw), s = sinf(t->yaw), dx = x - t->x, dz = z - t->z, u = fmaxf(fabsf(dx * c + dz * s) - HL[t->name], 0.0f), v = fmaxf(fabsf(-dx * s + dz * c) - HW[t->name], 0.0f); return sqrtf(u * u + v * v);
}
static bool wy_yard(float x, float z) {                 // worked land: no tree grows there by itself. Round what is old they do, only not in its walls
    if (wy_light[3] > 0.5f && hypotf(x - wy_light[0], z - wy_light[1]) < 26.0f) return true;
    for (int k = 0; k < WY_OLD; k++) if (wy_old[k][3] > 0.5f && fabsf(x - wy_old[k][0]) < wy_old[k][2] && fabsf(z - wy_old[k][1]) < wy_old[k][2]) {
        for (int i = 0; i < wy_nthing; i++) { const WyThing *t = &wy_thing[i]; if (fabsf(t->x - x) < 12.0f && fabsf(t->z - z) < 12.0f && wy_from(t, x, z) < 1.7f) return true; }
        return false;
    }
    return geo_work_dist(x, z) < 3.0f;
}
static bool wy_big(int name) { return name == WT_BARN || (name >= WT_COTTAGE_A && name <= WT_BRIDGE) || (name >= WT_KEEP && name <= WT_CROFT) || (name >= WT_RAMPART_A && name <= WT_STUB); }      // a building
// the fields: x, z, yaw, half their length and width, and what is on them, for the ground's paint (vt_bake.frag)
#define WY_FIELDS 24
enum { WF_YARD, WF_PLOUGHED, WF_GRAIN, WF_HAY, WF_GREEN, WF_GARDEN, WF_COURT };
static float wy_field[WY_FIELDS][8]; static int wy_nfield;      // x, z, hx, hz, cos, sin, kind, a number of its own
static void wy_field_add(float x, float z, float hx, float hz, float yaw, int kind) { if (wy_nfield >= WY_FIELDS) return; float *f = wy_field[wy_nfield]; f[0] = x; f[1] = z; f[2] = hx; f[3] = hz; f[4] = cosf(yaw); f[5] = sinf(yaw); f[6] = (float)kind; f[7] = (float)wy_nfield++; }
