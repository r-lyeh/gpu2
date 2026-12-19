// mesh.c: GPU meshes: a vertex buffer and an index buffer, uploaded once through a transfer buffer
#include "common.h"

GeoMesh *geo_mesh_create(SDL_GPUDevice *dev, const GeoVertex *v, uint32_t nv, const uint32_t *idx, uint32_t ni) {
    uint32_t vb_n = nv * (uint32_t)sizeof *v, ib_n = ni * (uint32_t)sizeof *idx;
    GeoMesh *m = (GeoMesh *)SDL_calloc(1, sizeof *m);
    if (!m) return NULL;
    m->nv = nv;
    m->ni = ni;
    m->cpu_v = (GeoVertex *)SDL_malloc(sizeof *v * (nv ? nv : 1));
    m->cpu_i = (uint32_t *)SDL_malloc(sizeof(uint32_t) * (ni ? ni : 1));
    if (m->cpu_v) memcpy(m->cpu_v, v, sizeof *v * nv);
    if (m->cpu_i) memcpy(m->cpu_i, idx, sizeof(uint32_t) * ni);

    SDL_GPUBufferCreateInfo bi;
    SDL_zero(bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bi.size = vb_n;
    m->vb = SDL_CreateGPUBuffer(dev, &bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_INDEX;
    bi.size = ib_n;
    m->ib = SDL_CreateGPUBuffer(dev, &bi);

    SDL_GPUTransferBufferCreateInfo ti;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    ti.size = vb_n + ib_n;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(dev, &ti);
    void *map = tb ? SDL_MapGPUTransferBuffer(dev, tb, false) : NULL;
    if (!m->vb || !m->ib || !map) { if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb); geo_mesh_destroy(dev, m); return NULL; }
    memcpy(map, v, vb_n);
    memcpy((char *)map + vb_n, idx, ib_n);
    SDL_UnmapGPUTransferBuffer(dev, tb);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation src = { tb, 0 };
    SDL_GPUBufferRegion dst = { m->vb, 0, vb_n };
    SDL_UploadToGPUBuffer(cp, &src, &dst, false);
    src.offset = vb_n;
    dst.buffer = m->ib;
    dst.size = ib_n;
    SDL_UploadToGPUBuffer(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence) { SDL_WaitForGPUFences(dev, true, &fence, 1); SDL_ReleaseGPUFence(dev, fence); }
    SDL_ReleaseGPUTransferBuffer(dev, tb);
    return m;
}

void geo_mesh_destroy(SDL_GPUDevice *dev, GeoMesh *m) {
    if (!m) return;
    if (m->vb) SDL_ReleaseGPUBuffer(dev, m->vb);
    if (m->ib) SDL_ReleaseGPUBuffer(dev, m->ib);
    SDL_free(m->cpu_v);
    SDL_free(m->cpu_i);
    SDL_free(m);
}
