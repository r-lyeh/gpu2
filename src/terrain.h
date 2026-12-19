// terrain.h: the terrain's constants and chunk list. SDL-free.
#pragma once
#include <stdint.h>

#define GEO_WORLD        4096.0f    // meters, centered on the origin
#define GEO_WINDOW       4096.0f    // meters the height texture covers: the whole world, or (a heightmap of 4096 or 8192 texels) a window that follows the camera
#define GEO_TILE         64         // the window is refilled in tiles of GEO_TILE x GEO_TILE texels
#define GEO_HM           2048       // height texture: GEO_HM x GEO_HM texels (2 m)
#define GEO_LEAF         32.0f      // the finest chunk, meters
#define GEO_CHUNK_CELLS  16         // every chunk is the same 16 x 16 grid (plus a skirt), at its own size
#define GEO_HMIN         (-64.0f)   // the height texture stores (h - GEO_HMIN) / GEO_HRANGE in 16 bits
#define GEO_HRANGE       256.0f

typedef struct GeoChunk { float x, z, size, morph; } GeoChunk;    // south-west corner and edge, meters; morph: 0 = this grid's own heights .. 1 = the parent's coarser grid (geomorphing: no popping when the quadtree splits)

void geo_terrain_occluder(const uint16_t *px, int n);    // build the occlusion pyramid from the heights (the 2048^2 bake, or the big heightmap when there is one)
void geo_terrain_set_occlusion(int on);                  // 1 (default): nodes hidden behind the ground are not drawn
void geo_terrain_set_erosion(const int16_t *d, const uint8_t *wet, int n);      // see terrain.c; the arrays stay the caller's
float geo_wet(float x, float z);
int  geo_erosion_side(void);
int  geo_terrain_occluded_count(void);                   // the nodes the last geo_terrain_select dropped for it

// rivers (the noise world only): see terrain.c
#define GEO_RIVER_MAX    6144
#define GEO_RIVER_STEP   1.0f       // metres between a course's points
#define GEO_RIVER_REACH  26.0f      // how far from its edge a river shapes the land
typedef struct GeoRiverPt { float x, z, y, yb, w, s, slope, dx, dz; int start, end, pond, lava; } GeoRiverPt;       // y: the water's level, yb: the same without the falls (the banks do not follow each of them), w: half its width, s: metres from the spring, dx dz: the way it runs
int  geo_river_add(const float (*course)[2], int n, float w0, float w1, float end);      // 0: no room, or the world is a file
void geo_river_clear(void);
void geo_river_show(int on);                            // 0: the ground as it was without them
int  geo_river_count(void);
const GeoRiverPt *geo_river_points(void);
float geo_river_dist(float x, float z, GeoRiverPt *out);
// ponds: small still waters with a level of their own, dug where the world asks for them. geo_river_dist knows them too (out->pond: the kind), so whatever keeps off a river keeps off a pond
#define GEO_PONDS 12
enum { GEO_POND_CYAN = 1, GEO_POND_MUD, GEO_POND_GREEN, GEO_POND_LAVA, GEO_POND_HOT, GEO_POND_PEAT };      // melt water full of rock flour; a shrinking hole of brown water in dried mud; a dark one in the woods, with duckweed
typedef struct GeoPond { float x, z, r, y; int kind; } GeoPond;       // r: its mean radius (m), y: the water's level
// fire under the ground: one volcano (a cone with a crater that holds lava), and places where hot water or steam comes out
void geo_set_volcano(const float v[4]);                 // x, z, its radius, its height; v[3] 0: none
const float *geo_volcano(void);                         // x, z, radius, height (0: there is none), how high the lava stands, the crater's radius
void geo_river_lava(int first);                         // the river points from this one on carry lava
enum { GEO_VENT_STEAM, GEO_VENT_GEYSER };
typedef struct GeoVent { float x, y, z, size; int kind; } GeoVent;
#define GEO_VENTS 48
// caves: galleries in the rock of a hillside, a few metres under the ground above them, with mouths and windows where the slope falls away under their floor. They exist in the near ground (src/ground.c);
// the height map knows nothing of them
typedef struct GeoCavePt { float x, z, y, r, h; int start; } GeoCavePt;      // on the floor, half its width, its height; start: not joined to the one before
#define GEO_CAVE_MAX 512
// rocks that stand in the sea before the coast: a middle, the way they are turned, half their length and width, how high they are
typedef struct GeoStack { float x, z, c, s, rx, rz, top; } GeoStack;
void geo_set_stacks(const GeoStack *s, int n);
void geo_cave_clear(void); int geo_cave_add(const GeoCavePt *p, int n); int geo_cave_count(void); const GeoCavePt *geo_cave_points(void);
float geo_cave_dist(float x, float z, GeoCavePt *at);   // metres to the nearest gallery's wall, seen from above (inside < 0), and the gallery there; 1e9: far
float geo_burnt(float x, float z);                      // 0..1: ground that fire and hot water have laid bare
void geo_vent_clear(void); bool geo_vent_add(const GeoVent *v); int geo_vent_count(void); const GeoVent *geo_vent_get(int i);
void geo_pond_clear(void);
bool geo_pond_add(const GeoPond *p);
int  geo_pond_count(void);
const GeoPond *geo_pond_get(int i);
float geo_pond_dist(float x, float z, int *which);      // metres to the nearest one's edge, below 0 in it; 1e9 when none is near
float geo_coast(float x, float z);                      // 1 on the island .. 0 where the sea begins to be deep, by the world's edge
float geo_river_bar(float x, float z);                  // 0..1: how much of a gravel bank a place is: on the inside of a bend, where the water is slow and drops what it carries

// ways: trodden trails and a cart road (src/ways.c finds where they run). A road cuts into the slope and is banked up below it; geo_terrain_height has that in it
#define GEO_WAY_MAX      16384
#define GEO_WAY_REACH    8.0f       // how far from its middle a way knows of a place (m)
enum { GEO_TRAIL, GEO_ROAD, GEO_WAYS };
typedef struct GeoWayPt { float x, z, y, s, dx, dz; int start, end; } GeoWayPt;       // y: the road's own height; s: metres from its start; dx, dz: the way it runs
int  geo_way_add(int kind, const float (*pts)[2], int n);      // a smooth line through the points
void geo_way_clear(void);
int  geo_way_count(int kind);
const GeoWayPt *geo_way_points(int kind);
float geo_way_dist(float x, float z, int kind, GeoWayPt *out);      // metres to its middle, + on the right side of the way it runs and - on the left; 1e9 when none is near
// what people have done to the ground: cut and filled to an even slope, hx x hz metres around x, z (along yaw and across it), running out into the land over `out` metres. The last one counts most
#define GEO_WORKS 64
typedef struct GeoWork { float x, z, yaw, hx, hz, out, y, gx, gz; } GeoWork;      // y: its height in the middle; gx, gz: how much it climbs per metre in x and in z
void  geo_work_clear(void);
bool  geo_work_add(const GeoWork *w);
int   geo_work_count(void);
const GeoWork *geo_work_get(int i);
float geo_work_dist(float x, float z);                  // metres to the nearest one's edge, below 0 on it; 1e9 when none is near
// the land's own shape, before water and people: what a world's description asks for (src/world.c)
typedef struct GeoPlain { float x, z, rx, rz, yaw, y, roll, sx, sz; } GeoPlain;      // gentle ground at the height y in an ellipse, rising and falling by `roll`, climbing sx, sz per metre
void geo_set_land(float x, float z);                  // which part of the endless noise this land is, 0 0: the usual one
void geo_set_relief(float k);                          // how high its hills are: 1 as ever, 0.4 a low country
bool geo_land_moved(float *x, float *z);               // (where that is; both may be NULL)
void geo_set_plains(const GeoPlain *p, int n);          // (copies them; 8 at most)
void geo_set_rain(const float (*r)[5], int n);          // where the rain has worn the land (geo_terrain_set_erosion): x, z, radius, how far it runs out, how much. n < 0: everywhere
float geo_rain(float x, float z);                       // 0..1
float geo_damp(float x, float z);                       // how wet a place is, 0 a dry ridge .. 1 where a stream runs: geo_wet, or in a land without rain what ways.c worked out from its shape (-1: nobody knows)
float geo_laid(float x, float z);                       // what water has laid down there (m; negative: taken away)
void geo_set_damp(const uint8_t *px, int n);            // n x n over the world; stays the caller's
