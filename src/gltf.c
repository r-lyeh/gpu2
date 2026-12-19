// gltf.c: glTF 2.0 -> props: one GeoProp per mesh primitive (the node's world matrix, the material's factors, packed vertices on
// the GPU). Materials: base color, roughness, metallic, emissive (and KHR_materials_emissive_strength) as factors, plus up to GEO_TEXMAX
// textured materials: their base color, normal and metallic-roughness images are decoded (png, jpg; a file, a data uri or a buffer
// view), resampled to GEO_TEXN^2 and kept as two layers: a = base color, d = normal xy + roughness + metallic. The shader builds the tangent
// frame from the uv derivatives, so no tangents are needed.
#define CGLTF_IMPLEMENTATION
#include "../3rd/cgltf/cgltf.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "../3rd/stb/stb_image.h"

// a decoded image: RGBA8 (stb: from stb_image, freed with its own call; otherwise from SDL_malloc)
typedef struct GeoImg { uint8_t *px; int w, h; bool stb; } GeoImg;
static void geo__img_free(GeoImg *g) { if (g->px) { if (g->stb) stbi_image_free(g->px); else SDL_free(g->px); } g->px = NULL; }

static GeoImg geo__decode(const void *data, size_t n) {
    GeoImg g = { NULL, 0, 0, true };
    int c = 0;
    if (data) g.px = stbi_load_from_memory((const uint8_t *)data, (int)n, &g.w, &g.h, &c, 4);
    return g;
}

// a png / jpg file as RGBA8 (from SDL_malloc, the caller frees it), NULL when it cannot be read
uint8_t *geo_load_image(const char *path, int *w, int *h) {
    size_t n = 0;
    void *own = SDL_LoadFile(path, &n);
    if (!own) return NULL;
    GeoImg g = geo__decode(own, n);
    SDL_free(own);
    if (!g.px) return NULL;
    uint8_t *out = (uint8_t *)SDL_malloc((size_t)g.w * g.h * 4);
    if (out) { memcpy(out, g.px, (size_t)g.w * g.h * 4); *w = g.w; *h = g.h; }
    geo__img_free(&g);
    return out;
}

// a glTF image: a file next to the model, a data uri, or a buffer view
static GeoImg geo__gltf_image(const cgltf_options *opt, const cgltf_image *im, const char *gltf_path) {
    GeoImg g = { NULL, 0, 0, true };
    if (im->buffer_view && im->buffer_view->buffer->data) {
        g = geo__decode((const uint8_t *)im->buffer_view->buffer->data + im->buffer_view->offset, im->buffer_view->size);
    } else if (im->uri && strncmp(im->uri, "data:", 5) == 0) {
        const char *comma = strchr(im->uri, ',');
        if (!comma) return g;
        size_t len = strlen(comma + 1), pad = (len > 0 && comma[len] == '=') + (len > 1 && comma[len - 1] == '=');
        size_t n = len / 4 * 3 - pad;
        void *own = NULL;
        if (cgltf_load_buffer_base64(opt, n, comma + 1, &own) != cgltf_result_success) return g;
        g = geo__decode(own, n);
        free(own);
    } else if (im->uri) {
        char rel[512], full[1024];
        snprintf(rel, sizeof rel, "%s", im->uri);
        cgltf_decode_uri(rel);
        const char *slash = strrchr(gltf_path, '/'), *bslash = strrchr(gltf_path, '\\');
        if (bslash && (!slash || bslash > slash)) slash = bslash;
        int dirn = slash ? (int)(slash - gltf_path) + 1 : 0;
        snprintf(full, sizeof full, "%.*s%s", dirn, gltf_path, rel);
        size_t n = 0;
        void *own = SDL_LoadFile(full, &n);
        if (!own) SDL_Log("gpu2: cannot read the image %s", full);
        g = geo__decode(own, n);
        SDL_free(own);
    }
    if (!g.px) SDL_Log("gpu2: cannot decode an image of %s", gltf_path);
    return g;
}

// an r_src as an image: a color is 1 x 1 (an albedo color is stored sRGB encoded), a path is read, a function is called
static GeoImg geo__src_image(const r_src *s, bool srgb) {
    GeoImg g = { NULL, 0, 0, false };
    if (s->kind == R_SRC_COLOR) {
        g.px = (uint8_t *)SDL_malloc(4);
        g.w = g.h = 1;
        if (!g.px) return g;
        for (int c = 0; c < 4; c++) {
            float v = s->color[c] < 0.0f ? 0.0f : s->color[c] > 1.0f ? 1.0f : s->color[c];
            if (srgb && c < 3) v = powf(v, 1.0f / 2.2f);
            g.px[c] = (uint8_t)(v * 255.0f + 0.5f);
        }
    } else if (s->kind == R_SRC_PATH && s->path) {
        size_t n = 0;
        void *own = SDL_LoadFile(s->path, &n);
        if (!own) SDL_Log("gpu2: cannot read the image %s", s->path);
        g = geo__decode(own, n);
        SDL_free(own);
    } else if (s->kind == R_SRC_FUNC && s->fn) {
        g.px = s->fn(&g.w, &g.h, s->user);
        if (g.px && (g.w <= 0 || g.h <= 0)) geo__img_free(&g);
    }
    return g;
}

// to GEO_TEXN x GEO_TEXN: a box average when it shrinks, bilinear when it grows
static void geo__resample(const uint8_t *src, int sw, int sh, uint8_t *dst) {
    const int N = GEO_TEXN;
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float acc[4] = { 0, 0, 0, 0 };
            if (sw >= N && sh >= N) {
                int x0 = x * sw / N, x1 = (x + 1) * sw / N, y0 = y * sh / N, y1 = (y + 1) * sh / N, cnt = 0;
                for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++, cnt++) for (int c = 0; c < 4; c++) acc[c] += src[((size_t)j * sw + i) * 4 + c];
                for (int c = 0; c < 4; c++) acc[c] /= (float)(cnt ? cnt : 1);
            } else {
                float fx = ((float)x + 0.5f) * (float)sw / (float)N - 0.5f, fy = ((float)y + 0.5f) * (float)sh / (float)N - 0.5f;
                int ix = (int)floorf(fx), iy = (int)floorf(fy);
                float tx = fx - (float)ix, ty = fy - (float)iy;
                for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
                    int px = (ix + i) < 0 ? 0 : (ix + i) >= sw ? sw - 1 : ix + i, py = (iy + j) < 0 ? 0 : (iy + j) >= sh ? sh - 1 : iy + j;
                    float wgt = (i ? tx : 1.0f - tx) * (j ? ty : 1.0f - ty);
                    for (int c = 0; c < 4; c++) acc[c] += wgt * (float)src[((size_t)py * sw + px) * 4 + c];
                }
            }
            for (int c = 0; c < 4; c++) dst[((size_t)y * N + x) * 4 + c] = (uint8_t)(acc[c] + 0.5f);
        }
}

// a new layer at the end of the model's arrays (-1: they are full or memory ran out)
static int geo__alloc_layer(GeoModel *m) {
    if (m->ntex >= GEO_TEXMAX) { SDL_Log("gpu2: more than %d textured materials: the rest use their factors", GEO_TEXMAX); return -1; }
    const size_t lb = (size_t)GEO_TEXN * GEO_TEXN * 4;
    uint8_t *na = (uint8_t *)SDL_realloc(m->tex_a, lb * (size_t)(m->ntex + 1));
    if (na) m->tex_a = na;
    uint8_t *nd = (uint8_t *)SDL_realloc(m->tex_d, lb * (size_t)(m->ntex + 1));
    if (nd) m->tex_d = nd;
    return (na && nd) ? m->ntex++ : -1;
}

// a layer's mean matt color, linear: the base color times what is not metal, over the texels a cut-out keeps
static void geo__layer_mean(GeoModel *m, int layer) {
    const size_t n = (size_t)GEO_TEXN * GEO_TEXN;
    const uint8_t *A = m->tex_a + n * 4 * (size_t)layer, *D = m->tex_d + n * 4 * (size_t)layer;
    float lin[256];
    for (int i = 0; i < 256; i++) { float c = (float)i / 255.0f; lin[i] = c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
    double sum[3] = { 0, 0, 0 }, all[3] = { 0, 0, 0 };
    size_t kept = 0;
    for (size_t i = 0; i < n; i++) {
        if (A[i * 4 + 3] < 128) continue;
        for (int c = 0; c < 3; c++) { float l = lin[A[i * 4 + (size_t)c]]; all[c] += l; sum[c] += l * (1.0f - (float)D[i * 4 + 3] / 255.0f); }
        kept++;
    }
    for (int c = 0; c < 3; c++) { m->tex_mean[layer][c] = kept ? (float)(sum[c] / (double)kept) : 0.0f; m->tex_color[layer][c] = kept ? (float)(all[c] / (double)kept) : 0.0f; }
}

// fills a layer from up to three images (NULL pixels: white albedo / a flat normal / the factors alone)
static void geo__layer_fill(GeoModel *m, int layer, const GeoImg *alb, const GeoImg *nrm, const GeoImg *mr) {
    const size_t lb = (size_t)GEO_TEXN * GEO_TEXN * 4;
    uint8_t *A = m->tex_a + lb * (size_t)layer, *D = m->tex_d + lb * (size_t)layer, *tmp = (uint8_t *)SDL_malloc(lb);
    memset(A, 255, lb);
    for (size_t i = 0; i < lb; i += 4) { D[i] = 128; D[i + 1] = 128; D[i + 2] = 255; D[i + 3] = 255; }
    if (!tmp) return;
    if (alb && alb->px) geo__resample(alb->px, alb->w, alb->h, A);
    if (nrm && nrm->px) { geo__resample(nrm->px, nrm->w, nrm->h, tmp); for (size_t i = 0; i < lb; i += 4) { D[i] = tmp[i]; D[i + 1] = tmp[i + 1]; } }
    if (mr && mr->px) { geo__resample(mr->px, mr->w, mr->h, tmp); for (size_t i = 0; i < lb; i += 4) { D[i + 2] = tmp[i + 1]; D[i + 3] = tmp[i + 2]; } }
    SDL_free(tmp);
    geo__layer_mean(m, layer);
}

// a glTF material's layer: -1 for factors only (or when the arrays are full)
static int geo__material_layer(GeoModel *out, const cgltf_options *opt, const cgltf_material *m, const char *path) {
    const cgltf_texture *tb = m->has_pbr_metallic_roughness ? m->pbr_metallic_roughness.base_color_texture.texture : NULL;
    const cgltf_texture *tm = m->has_pbr_metallic_roughness ? m->pbr_metallic_roughness.metallic_roughness_texture.texture : NULL;
    const cgltf_texture *tn = m->normal_texture.texture;
    if ((!tb || !tb->image) && (!tm || !tm->image) && (!tn || !tn->image)) return -1;
    int layer = geo__alloc_layer(out);
    if (layer < 0) return -1;
    GeoImg a = { NULL, 0, 0, true }, n = a, r = a;
    if (tb && tb->image) a = geo__gltf_image(opt, tb->image, path);
    if (tn && tn->image) n = geo__gltf_image(opt, tn->image, path);
    if (tm && tm->image) r = geo__gltf_image(opt, tm->image, path);
    geo__layer_fill(out, layer, &a, &n, &r);
    geo__img_free(&a); geo__img_free(&n); geo__img_free(&r);
    return layer;
}

// r_set_material: every primitive of the glTF material called name takes the new sources. The layer is reused when the material had one.
int geo_model_set_material(GeoModel *m, const char *name, const r_material *mat, int *layer_out) {
    *layer_out = -1;
    int first = -1, count = 0;
    for (int i = 0; i < vec_len(m->v); i++)
        if (!strcmp(m->v[i].mat, name)) { if (first < 0) first = i; count++; }
    if (!count) return 0;
    const r_src *src[3] = { &mat->albedo, &mat->normal, &mat->mr };
    bool textured = false;
    for (int k = 0; k < 3; k++) textured |= src[k]->kind == R_SRC_PATH || src[k]->kind == R_SRC_FUNC;
    int layer = -1;
    if (textured) {
        layer = m->v[first].layer;
        if (layer < 0) layer = geo__alloc_layer(m);
        if (layer < 0) return 0;
        GeoImg a = geo__src_image(&mat->albedo, true), n = geo__src_image(&mat->normal, false), r = geo__src_image(&mat->mr, false);
        geo__layer_fill(m, layer, &a, &n, &r);
        geo__img_free(&a); geo__img_free(&n); geo__img_free(&r);
        *layer_out = layer;
    }
    for (int i = 0; i < vec_len(m->v); i++) {
        GeoProp *p = &m->v[i];
        if (strcmp(p->mat, name)) continue;
        p->layer = layer;
        if (mat->albedo.kind == R_SRC_COLOR) memcpy(p->color, mat->albedo.color, sizeof p->color);
        else if (mat->albedo.kind != R_SRC_NONE) p->color[0] = p->color[1] = p->color[2] = p->color[3] = 1.0f;      // (the texture is the color)
        if (mat->mr.kind == R_SRC_COLOR) { p->rough = mat->mr.color[1]; p->metal = mat->mr.color[2]; }
        else if (mat->mr.kind != R_SRC_NONE) { p->rough = 1.0f; p->metal = 1.0f; }                                 // (the texture is the factor)
    }
    return count;
}

static void geo__norm3(float v[3]) {
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-12f) { v[0] /= l; v[1] /= l; v[2] /= l; } else { v[0] = 0; v[1] = 1; v[2] = 0; }
}

// a mesh with enough triangles gets clusters (LOD 0 is the mesh itself, its indices put in cluster order) and up to 5 coarser copies by vertex clustering
#define GEO_CLUSTER_MIN 512
static void geo__build_lods(GeoProp *pp, SDL_GPUDevice *dev, const GeoVertex *v, uint32_t nv, uint32_t *idx, uint32_t ni) {
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (uint32_t i = 0; i < nv; i++) for (int c = 0; c < 3; c++) { if (v[i].p[c] < lo[c]) lo[c] = v[i].p[c]; if (v[i].p[c] > hi[c]) hi[c] = v[i].p[c]; }
    float diag = sqrtf((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
    GeoLod *L = &pp->lod[0];
    L->cl = geo_cluster_build(v, idx, ni, &L->ncl);
    L->tris = ni / 3;
    L->mesh = geo_mesh_create(dev, v, nv, idx, ni);
    if (!L->mesh || !L->cl) { if (L->mesh) { geo_mesh_destroy(dev, L->mesh); } free(L->cl); memset(L, 0, sizeof *L); return; }
    pp->mesh = L->mesh;
    pp->nlod = 1;
    uint32_t prev = ni / 3;
    for (int l = 1; l < GEO_LODS && !pp->foliage; l++) {         // (leaf cards welded on a grid are rags: they keep their one level, the library makes the coarser ones)
        float cell = diag * 0.004f * (float)(1 << l);
        GeoVertex *sv; uint32_t snv, *sidx;
        uint32_t sni = geo_simplify_grid(v, nv, idx, ni, cell, lo, &sv, &snv, &sidx);
        if (sni == 0) break;
        uint32_t st = sni / 3;
        if (st * 10 > prev * 9) { free(sv); free(sidx); continue; }          // (hardly any smaller than the last one: not worth a copy)
        GeoLod *D = &pp->lod[pp->nlod];
        D->cl = geo_cluster_build(sv, sidx, sni, &D->ncl);
        D->mesh = D->cl ? geo_mesh_create(dev, sv, snv, sidx, sni) : NULL;
        free(sv); free(sidx);
        if (!D->mesh) { free(D->cl); memset(D, 0, sizeof *D); break; }
        D->tris = st;
        D->err = cell * 0.87f;
        prev = st;
        pp->nlod++;
        if (st < 64) break;
    }
}

// The scenes made here are a few units wide and are placed at 14 m per unit (r__load_model). A model from elsewhere is usually in metres (assets/sponza.glb: 30 of them),
// and would come out hundreds of metres wide: over GLTF_SIDE_MAX units, the props from first on are scaled and moved as obj.c does with its models
// (the longest horizontal side is GEO_MODEL_SIDE, centred on x and z, the lowest point at y = 0). The vertices stay as they are: it goes into the props' matrices.
#define GLTF_SIDE_MAX 16.0f
// A scene baked from the library (generator "gpu2 library") is in metres and stays so: 1 / 14 of a unit each.
static void geo__gltf_fit(GeoModel *m, int first, const char *path, bool metres) {
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (int i = first; i < vec_len(m->v); i++)
        for (int c = 0; c < 3; c++) { if (m->v[i].bmin[c] < lo[c]) lo[c] = m->v[i].bmin[c]; if (m->v[i].bmax[c] > hi[c]) hi[c] = m->v[i].bmax[c]; }
    float side = hi[0] - lo[0] > hi[2] - lo[2] ? hi[0] - lo[0] : hi[2] - lo[2];
    if (side <= GLTF_SIDE_MAX && !metres) return;                              // (also when there are no props)
    const float k = metres ? 1.0f / 14.0f : GEO_MODEL_SIDE / side, off[3] = { -0.5f * (lo[0] + hi[0]) * k, -lo[1] * k, -0.5f * (lo[2] + hi[2]) * k };
    for (int i = first; i < vec_len(m->v); i++) {
        GeoProp *p = &m->v[i];
        for (int col = 0; col < 4; col++) for (int c = 0; c < 3; c++) p->model[col * 4 + c] = p->model[col * 4 + c] * k + (col == 3 ? off[c] : 0.0f);
        for (int c = 0; c < 3; c++) { p->bmin[c] = p->bmin[c] * k + off[c]; p->bmax[c] = p->bmax[c] * k + off[c]; }
        p->lscale *= k;
    }
    SDL_Log("gpu2: %s: %.1f units wide, scaled by %g", path, (double)side, (double)k);
}

bool geo_gltf_load(GeoModel *out, SDL_GPUDevice *dev, const char *path) {
    const int first = vec_len(out->v);
    cgltf_options opt;
    memset(&opt, 0, sizeof opt);
    cgltf_data *d = NULL;
    if (cgltf_parse_file(&opt, path, &d) != cgltf_result_success) { SDL_Log("gpu2: cannot read %s", path); return false; }
    if (cgltf_load_buffers(&opt, d, path) != cgltf_result_success) { SDL_Log("gpu2: cannot load the buffers of %s", path); cgltf_free(d); return false; }
    const cgltf_material *seen[GEO_TEXMAX + 1];                     // materials already turned into layers (and their layer)
    int seen_layer[GEO_TEXMAX + 1], nseen = 0;
    for (cgltf_size ni = 0; ni < d->nodes_count; ni++) {
        const cgltf_node *node = &d->nodes[ni];
        if (!node->mesh) continue;
        float world[16];
        cgltf_node_transform_world(node, world);
        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; pi++) {
            const cgltf_primitive *pr = &node->mesh->primitives[pi];
            if (pr->type != cgltf_primitive_type_triangles) continue;
            const cgltf_accessor *ap = NULL, *an = NULL, *au = NULL, *at = NULL;
            for (cgltf_size k = 0; k < pr->attributes_count; k++) {
                const cgltf_attribute *a = &pr->attributes[k];
                if (a->type == cgltf_attribute_type_position && !ap) ap = a->data;
                if (a->type == cgltf_attribute_type_normal && !an) an = a->data;
                if (a->type == cgltf_attribute_type_texcoord && a->index == 0) au = a->data;
                if (a->type == cgltf_attribute_type_tangent && !at) at = a->data;
            }
            if (!ap) continue;
            uint32_t nv = (uint32_t)ap->count, ni_ = (uint32_t)(pr->indices ? pr->indices->count : ap->count);
            GeoVertex *v = (GeoVertex *)SDL_malloc(sizeof *v * nv);
            uint32_t *idx = (uint32_t *)SDL_malloc(sizeof *idx * ni_);
            if (!v || !idx) { SDL_free(v); SDL_free(idx); continue; }
            GeoProp pp;
            memset(&pp, 0, sizeof pp);
            memcpy(pp.model, world, sizeof pp.model);
            for (int c = 0; c < 3; c++) { pp.bmin[c] = 1e30f; pp.bmax[c] = -1e30f; }
            for (uint32_t i = 0; i < nv; i++) {
                float p[3] = { 0, 0, 0 }, n[3] = { 0, 1, 0 }, uv[2] = { 0, 0 }, t[4] = { 1, 0, 0, 1 };
                cgltf_accessor_read_float(ap, i, p, 3);
                if (an) cgltf_accessor_read_float(an, i, n, 3);
                if (au) cgltf_accessor_read_float(au, i, uv, 2);
                geo__norm3(n);
                if (at) cgltf_accessor_read_float(at, i, t, 4);
                else {                                                      // any direction across the normal
                    float up[3] = { fabsf(n[1]) < 0.99f ? 0.0f : 1.0f, fabsf(n[1]) < 0.99f ? 1.0f : 0.0f, 0.0f };
                    t[0] = up[1] * n[2] - up[2] * n[1]; t[1] = up[2] * n[0] - up[0] * n[2]; t[2] = up[0] * n[1] - up[1] * n[0]; t[3] = 1.0f;
                    geo__norm3(t);
                }
                geo_vertex_pack(&v[i], p, n, t, uv);
                mat4 mm;
                memcpy(mm.m, world, sizeof mm.m);
                vec3 w = m4_point(mm, v3(p[0], p[1], p[2]));
                float wv[3] = { w.x, w.y, w.z };
                for (int c = 0; c < 3; c++) { if (wv[c] < pp.bmin[c]) pp.bmin[c] = wv[c]; if (wv[c] > pp.bmax[c]) pp.bmax[c] = wv[c]; }
            }
            for (uint32_t i = 0; i < ni_; i++) idx[i] = pr->indices ? (uint32_t)cgltf_accessor_read_index(pr->indices, i) : i;
            pp.color[0] = pp.color[1] = pp.color[2] = pp.color[3] = 1.0f;
            pp.rough = 1.0f;
            pp.layer = -1;
            if (pr->material && pr->material->name) snprintf(pp.mat, sizeof pp.mat, "%s", pr->material->name);
            if (pr->material) {
                const cgltf_material *m = pr->material;
                pp.two_sided = m->double_sided != 0;
                pp.foliage = pp.two_sided && m->alpha_mode == cgltf_alpha_mode_mask;
                if (m->has_pbr_metallic_roughness) {
                    memcpy(pp.color, m->pbr_metallic_roughness.base_color_factor, sizeof pp.color);
                    pp.rough = m->pbr_metallic_roughness.roughness_factor;
                    pp.metal = m->pbr_metallic_roughness.metallic_factor;
                }
                int k = 0;
                while (k < nseen && seen[k] != m) k++;
                if (k < nseen) pp.layer = seen_layer[k];
                else {
                    pp.layer = geo__material_layer(out, &opt, m, path);
                    if (nseen <= GEO_TEXMAX) { seen[nseen] = m; seen_layer[nseen++] = pp.layer; }
                }
                float es = m->has_emissive_strength ? m->emissive_strength.emissive_strength : 1.0f;
                for (int c = 0; c < 3; c++) pp.emissive[c] = m->emissive_factor[c] * es;
            }
            pp.lscale = sqrtf(world[0] * world[0] + world[1] * world[1] + world[2] * world[2]);
            if (ni_ / 3 > GEO_CLUSTER_MIN) geo__build_lods(&pp, dev, v, nv, idx, ni_);
            if (!pp.mesh) pp.mesh = geo_mesh_create(dev, v, nv, idx, ni_);
            SDL_free(v);
            SDL_free(idx);
            if (pp.mesh) vec_push(out->v, pp);
        }
    }
    const bool metres = d->asset.generator && !strcmp(d->asset.generator, "gpu2 library");
    cgltf_free(d);
    geo__gltf_fit(out, first, path, metres);
    return vec_len(out->v) > 0;
}

// a square grayscale png (16-bit is best) as the world's heights. false (and the noise stays) when the file is missing or not usable.
bool geo_terrain_load_heightmap(const char *path) {
    size_t n = 0;
    void *data = SDL_LoadFile(path, &n);
    if (!data) return false;
    int w = 0, h = 0, c = 0;
    stbi_us *px = stbi_load_16_from_memory((const uint8_t *)data, (int)n, &w, &h, &c, 1);
    SDL_free(data);
    if (!px) { SDL_Log("gpu2: %s: %s", path, stbi_failure_reason()); return false; }
    if (w != h || w < 64 || w > 8192) { SDL_Log("gpu2: %s: %dx%d is not a square between 64 and 8192", path, w, h); stbi_image_free(px); return false; }
    if (w > 2048 && w != 4096 && w != 8192) { SDL_Log("gpu2: %s: a heightmap over 2048 texels must be 4096 or 8192 (it is %d)", path, w); stbi_image_free(px); return false; }
    uint16_t *keep = (uint16_t *)SDL_malloc((size_t)w * (size_t)h * 2);
    if (!keep) { stbi_image_free(px); return false; }
    memcpy(keep, px, (size_t)w * (size_t)h * 2);
    stbi_image_free(px);
    geo_terrain_set_heightmap(keep, w);                             // (kept for the whole run)
    SDL_Log("gpu2: terrain heights from %s (%dx%d)%s", path, w, h, w > 2048 ? ", streamed through a 4096 m window" : "");
    return true;
}

void geo_model_free(SDL_GPUDevice *dev, GeoModel *m) {
    for (int i = 0; i < vec_len(m->v); i++) {
        GeoProp *p = &m->v[i];
        for (int l = 0; l < p->nlod; l++) { if (l > 0) geo_mesh_destroy(dev, p->lod[l].mesh); free(p->lod[l].cl); }
        geo_mesh_destroy(dev, p->mesh);                             // (LOD 0's mesh is the prop's own)
    }
    vec_free(m->v);
    SDL_free(m->tex_a); SDL_free(m->tex_d);
    m->tex_a = m->tex_d = NULL; m->ntex = 0;
}
