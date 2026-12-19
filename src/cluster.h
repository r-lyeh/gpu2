// cluster.h: clusters and the coarser copies of a mesh (src/cluster.c). SDL-free.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "pack.h"

#define GEO_CLUSTER_TRIS 128                                // triangles in a cluster (at most)
#define GEO_LODS         6                                  // LOD 0 (the mesh itself) and up to 5 coarser copies
typedef struct GeoCluster { uint32_t first, count; float c[3], r; float axis[3], cut; } GeoCluster;       // indices [first, first + count) of its LOD; bounding sphere; normal cone (cut = sin of its angle, 2: no cone)
typedef struct GeoRun { uint32_t first, count; } GeoRun;                                                // a stretch of indices to draw
GeoCluster *geo_cluster_build(const GeoVertex *v, uint32_t *idx, uint32_t ni, int *n_out);
uint32_t geo_simplify_grid(const GeoVertex *v, uint32_t nv, const uint32_t *idx, uint32_t ni, float cell, const float org[3], GeoVertex **ov, uint32_t *onv, uint32_t **oidx);
void     geo_clip_planes(const float *clip, float pl[6][4]);
int      geo_cluster_cull(const GeoCluster *cl, int ncl, const float *clip, const float cam[3], GeoRun *out, int max_runs, uint32_t *tris);
