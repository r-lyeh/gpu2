// obj.c: Wavefront .obj (+ .mtl) -> props, one GeoProp per material. Diffuse color (Kd), the diffuse texture (map_Kd; its alpha is a cut-out mask)
// and a map_d line (the material is two-sided) are read; a bump map (map_bump) is a height image: its slope becomes the normal map (obj__bump_normals). The model is scaled so that its longest
// horizontal side is OBJ_SIZE units, centred on x and z, with its lowest point at y = 0: it is placed like the glTF models are (14 m per unit).
#define OBJ_SIZE    GEO_MODEL_SIDE
#define OBJ_MATMAX  64

typedef struct ObjMat { char name[48]; float kd[3]; char map[160], bump[160]; bool two; } ObjMat;

static const char *obj__word(const char *s) { while (*s == ' ' || *s == '\t') s++; return s; }
static const char *obj__rest(const char *s) { return obj__word(s); }

// the mtl file: materials by name
static int obj__read_mtl(ObjMat *mats, const char *path) {
    size_t n = 0;
    char *txt = (char *)SDL_LoadFile(path, &n);
    if (!txt) { SDL_Log("gpu2: cannot read %s", path); return 0; }
    char *buf = (char *)SDL_malloc(n + 1);
    if (!buf) { SDL_free(txt); return 0; }
    memcpy(buf, txt, n); buf[n] = 0; SDL_free(txt);
    int nm = 0;
    for (char *line = strtok(buf, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        for (char *t = line + strlen(line); t > line && (t[-1] == ' ' || t[-1] == '\t'); t--) t[-1] = 0;
        const char *s = obj__word(line);
        if (!strncmp(s, "newmtl ", 7) && nm < OBJ_MATMAX) {
            ObjMat *m = &mats[nm++];
            memset(m, 0, sizeof *m);
            snprintf(m->name, sizeof m->name, "%s", obj__rest(s + 7));
            m->kd[0] = m->kd[1] = m->kd[2] = 0.8f;
        } else if (nm > 0) {
            ObjMat *m = &mats[nm - 1];
            if (!strncmp(s, "Kd ", 3)) sscanf(s + 3, "%f %f %f", &m->kd[0], &m->kd[1], &m->kd[2]);
            else if (!strncmp(s, "map_Kd ", 7)) snprintf(m->map, sizeof m->map, "%s", obj__rest(s + 7));
            else if (!strncmp(s, "map_d ", 6)) m->two = true;
            else if (!strncmp(s, "map_bump ", 9) || !strncmp(s, "bump ", 5)) {          // (options such as -bm 1.0 come first: skipped, the file name is the last word)
                const char *w = obj__rest(s + (s[0] == 'm' ? 9 : 5)), *last = w;
                for (const char *t = w; *t; t++) if ((*t == ' ' || *t == '\t') && t[1] && t[1] != ' ') last = t + 1;
                snprintf(m->bump, sizeof m->bump, "%s", last);
            }
        }
    }
    SDL_free(buf);
    return nm;
}

// a height image -> a tangent-space normal map in the same RGBA layout (red, green = the normal's x and y around 128; the image wraps, as the textures do).
// The height is the image's red, 0..1 per texel, and the slope is what is read off it (a central difference, times a strength).
static GeoImg obj__bump_normals(const GeoImg *h) {
    GeoImg n = { NULL, h->w, h->h, false };
    if (!h->px || h->w < 2 || h->h < 2) return n;
    n.px = (uint8_t *)SDL_malloc((size_t)h->w * (size_t)h->h * 4);
    if (!n.px) return n;
    const float strength = 3.0f * (h->w < 512 ? (float)h->w / 512.0f : 1.0f);     // (a smaller image has bigger steps from texel to texel: the slope is the same per metre)
    for (int y = 0; y < h->h; y++)
        for (int x = 0; x < h->w; x++) {
            int xm = (x + h->w - 1) % h->w, xp = (x + 1) % h->w, ym = (y + h->h - 1) % h->h, yp = (y + 1) % h->h;
            float dx = ((float)h->px[((size_t)y * h->w + xp) * 4] - (float)h->px[((size_t)y * h->w + xm) * 4]) * (0.5f / 255.0f);
            float dy = ((float)h->px[((size_t)yp * h->w + x) * 4] - (float)h->px[((size_t)ym * h->w + x) * 4]) * (0.5f / 255.0f);
            float nx = -dx * strength, ny = dy * strength, nz = 1.0f;                 // (image rows run down, the green of a normal map runs up)
            float il = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz);
            uint8_t *o = n.px + ((size_t)y * h->w + x) * 4;
            o[0] = (uint8_t)((nx * il * 0.5f + 0.5f) * 255.0f + 0.5f);
            o[1] = (uint8_t)((ny * il * 0.5f + 0.5f) * 255.0f + 0.5f);
            o[2] = (uint8_t)((nz * il * 0.5f + 0.5f) * 255.0f + 0.5f);
            o[3] = 255;
        }
    return n;
}

// a tiny open-addressing table: (position, uv, normal) index triples -> vertex numbers
typedef struct ObjKey { int v, t, n; } ObjKey;

bool geo_obj_load(GeoModel *out, SDL_GPUDevice *dev, const char *path) {
    size_t sz = 0;
    char *txt = (char *)SDL_LoadFile(path, &sz);
    if (!txt) { SDL_Log("gpu2: cannot read %s", path); return false; }
    char dir[512], mtl[640];
    snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
    if (bs && (!sl || bs > sl)) sl = bs;
    if (sl) sl[1] = 0; else dir[0] = 0;
    ObjMat mats[OBJ_MATMAX];
    int nmat = 0;
    float (*P)[3] = NULL, (*T)[2] = NULL, (*N)[3] = NULL;
    int np = 0, nt = 0, nn = 0, cp = 0, ct = 0, cn = 0;
    ObjKey *corner = NULL; int *tmat = NULL;                 // corners of the triangles (3 per triangle), the material of each triangle
    int ntri = 0, ctri = 0, cur = -1;
    for (char *p = txt; p < txt + sz;) {
        char *e = p; while (e < txt + sz && *e != '\n') e++;
        char save = *e; *e = 0;
        for (char *t = e; t > p && (t[-1] == '\r' || t[-1] == ' ' || t[-1] == '\t'); t--) t[-1] = 0;       // (windows line ends, trailing blanks)
        const char *s = obj__word(p);
        if (s[0] == 'v' && s[1] == ' ') {
            if (np == cp) { cp = cp ? cp * 2 : 4096; P = (float (*)[3])SDL_realloc(P, sizeof *P * (size_t)cp); }
            if (P) { float *q = P[np]; q[0] = q[1] = q[2] = 0; sscanf(s + 2, "%f %f %f", &q[0], &q[1], &q[2]); np++; }
        } else if (s[0] == 'v' && s[1] == 't' && s[2] == ' ') {
            if (nt == ct) { ct = ct ? ct * 2 : 4096; T = (float (*)[2])SDL_realloc(T, sizeof *T * (size_t)ct); }
            if (T) { float *q = T[nt]; q[0] = q[1] = 0; sscanf(s + 3, "%f %f", &q[0], &q[1]); nt++; }
        } else if (s[0] == 'v' && s[1] == 'n' && s[2] == ' ') {
            if (nn == cn) { cn = cn ? cn * 2 : 4096; N = (float (*)[3])SDL_realloc(N, sizeof *N * (size_t)cn); }
            if (N) { float *q = N[nn]; q[0] = q[1] = q[2] = 0; sscanf(s + 3, "%f %f %f", &q[0], &q[1], &q[2]); nn++; }
        } else if (!strncmp(s, "mtllib ", 7) && nmat == 0) {
            snprintf(mtl, sizeof mtl, "%s%s", dir, obj__rest(s + 7));
            nmat = obj__read_mtl(mats, mtl);
        } else if (!strncmp(s, "usemtl ", 7)) {
            const char *nm = obj__rest(s + 7);
            cur = -1;
            for (int i = 0; i < nmat; i++) if (!strcmp(mats[i].name, nm)) cur = i;
        } else if (s[0] == 'f' && s[1] == ' ') {
            ObjKey c[16];
            int k = 0;
            for (const char *q = s + 2; *q && k < 16;) {
                q = obj__word(q);
                if (!*q) break;
                int a = 0, b = 0, d = 0;
                char *end;
                a = (int)strtol(q, &end, 10); q = end;
                if (*q == '/') { q++; if (*q != '/') { b = (int)strtol(q, &end, 10); q = end; } if (*q == '/') { q++; d = (int)strtol(q, &end, 10); q = end; } }
                while (*q && *q != ' ' && *q != '\t') q++;
                c[k].v = a < 0 ? np + a : a - 1; c[k].t = b == 0 ? -1 : b < 0 ? nt + b : b - 1; c[k].n = d == 0 ? -1 : d < 0 ? nn + d : d - 1;
                k++;
            }
            for (int i = 1; i + 1 < k; i++) {                // a fan
                if (ntri == ctri) { ctri = ctri ? ctri * 2 : 4096; corner = (ObjKey *)SDL_realloc(corner, sizeof *corner * 3 * (size_t)ctri); tmat = (int *)SDL_realloc(tmat, sizeof *tmat * (size_t)ctri); }
                if (!corner || !tmat) break;
                corner[3 * ntri] = c[0]; corner[3 * ntri + 1] = c[i]; corner[3 * ntri + 2] = c[i + 1];
                tmat[ntri++] = cur;
            }
        }
        *e = save;
        p = e + 1;
    }
    SDL_free(txt);
    bool ok = false;
    if (np == 0 || ntri == 0 || !corner || !tmat) goto done;
    {
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (int i = 0; i < np; i++) for (int c = 0; c < 3; c++) { if (P[i][c] < lo[c]) lo[c] = P[i][c]; if (P[i][c] > hi[c]) hi[c] = P[i][c]; }
        float side = hi[0] - lo[0] > hi[2] - lo[2] ? hi[0] - lo[0] : hi[2] - lo[2];
        float k = side > 1e-9f ? OBJ_SIZE / side : 1.0f, cx = 0.5f * (lo[0] + hi[0]), cz = 0.5f * (lo[2] + hi[2]);
        SDL_Log("gpu2: %s: %d positions, %d triangles, %d materials, scaled by %g", path, np, ntri, nmat, (double)k);
        for (int mi = -1; mi < nmat; mi++) {
            int count = 0;
            for (int t = 0; t < ntri; t++) count += tmat[t] == mi;
            if (!count) continue;
            uint32_t cap = 1; while (cap < (uint32_t)count * 6u) cap <<= 1;        // (a table of twice the corners, at most)
            int *tab = (int *)SDL_malloc(sizeof *tab * cap);
            GeoVertex *v = (GeoVertex *)SDL_malloc(sizeof *v * 3 * (size_t)count);
            ObjKey *keys = (ObjKey *)SDL_malloc(sizeof *keys * 3 * (size_t)count);
            uint32_t *idx = (uint32_t *)SDL_malloc(sizeof *idx * 3 * (size_t)count);
            if (!tab || !v || !keys || !idx) { SDL_free(tab); SDL_free(v); SDL_free(keys); SDL_free(idx); continue; }
            for (uint32_t i = 0; i < cap; i++) tab[i] = -1;
            GeoProp pp;
            memset(&pp, 0, sizeof pp);
            for (int c = 0; c < 3; c++) { pp.bmin[c] = 1e30f; pp.bmax[c] = -1e30f; }
            uint32_t nv = 0, ni = 0;
            for (int t = 0; t < ntri; t++) {
                if (tmat[t] != mi) continue;
                float fn[3] = { 0, 1, 0 };
                {   // the face normal, for corners without one
                    const ObjKey *c = &corner[3 * t];
                    if (c[0].v >= 0 && c[1].v >= 0 && c[2].v >= 0 && c[0].v < np && c[1].v < np && c[2].v < np) {
                        float e1[3], e2[3];
                        for (int a = 0; a < 3; a++) { e1[a] = P[c[1].v][a] - P[c[0].v][a]; e2[a] = P[c[2].v][a] - P[c[0].v][a]; }
                        fn[0] = e1[1] * e2[2] - e1[2] * e2[1]; fn[1] = e1[2] * e2[0] - e1[0] * e2[2]; fn[2] = e1[0] * e2[1] - e1[1] * e2[0];
                        geo__norm3(fn);
                    }
                }
                for (int j = 0; j < 3; j++) {
                    ObjKey c = corner[3 * t + j];
                    if (c.v < 0 || c.v >= np) c.v = 0;
                    if (c.t >= nt) c.t = -1;
                    if (c.n >= nn) c.n = -1;
                    uint32_t h = ((uint32_t)c.v * 73856093u) ^ ((uint32_t)(c.t + 1) * 19349663u) ^ ((uint32_t)(c.n + 1) * 83492791u), s = h & (cap - 1);
                    int found = -1;
                    while (tab[s] >= 0) {
                        const ObjKey *q = &keys[tab[s]];
                        if (q->v == c.v && q->t == c.t && q->n == c.n) { found = tab[s]; break; }
                        s = (s + 1) & (cap - 1);
                    }
                    if (found < 0) {
                        found = (int)nv;
                        tab[s] = found;
                        keys[nv] = c;
                        float pos[3] = { (P[c.v][0] - cx) * k, (P[c.v][1] - lo[1]) * k, (P[c.v][2] - cz) * k };
                        float nrm[3] = { fn[0], fn[1], fn[2] }, uv[2] = { 0, 0 }, tg[4] = { 1, 0, 0, 1 };
                        if (c.n >= 0) { nrm[0] = N[c.n][0]; nrm[1] = N[c.n][1]; nrm[2] = N[c.n][2]; geo__norm3(nrm); }
                        if (c.t >= 0) { uv[0] = T[c.t][0]; uv[1] = 1.0f - T[c.t][1]; }
                        float up[3] = { fabsf(nrm[1]) < 0.99f ? 0.0f : 1.0f, fabsf(nrm[1]) < 0.99f ? 1.0f : 0.0f, 0.0f };
                        tg[0] = up[1] * nrm[2] - up[2] * nrm[1]; tg[1] = up[2] * nrm[0] - up[0] * nrm[2]; tg[2] = up[0] * nrm[1] - up[1] * nrm[0];
                        geo__norm3(tg);
                        geo_vertex_pack(&v[nv++], pos, nrm, tg, uv);
                        for (int a = 0; a < 3; a++) { if (pos[a] < pp.bmin[a]) pp.bmin[a] = pos[a]; if (pos[a] > pp.bmax[a]) pp.bmax[a] = pos[a]; }
                    }
                    idx[ni++] = (uint32_t)found;
                }
            }
            for (int i = 0; i < 16; i += 5) pp.model[i] = 1.0f;                       // identity
            pp.color[3] = 1.0f; pp.rough = 0.8f; pp.layer = -1; pp.lscale = 1.0f;
            pp.color[0] = pp.color[1] = pp.color[2] = 0.8f;
            if (mi >= 0) {
                const ObjMat *m = &mats[mi];
                snprintf(pp.mat, sizeof pp.mat, "%s", m->name);
                memcpy(pp.color, m->kd, sizeof m->kd);
                pp.two_sided = m->two;
                if (m->map[0]) {
                    char full[800], *q;
                    snprintf(full, sizeof full, "%s%s", dir, m->map);
                    for (q = full; *q; q++) if (*q == '\\') *q = '/';
                    size_t fn_ = 0;
                    void *own = SDL_LoadFile(full, &fn_);
                    if (!own) SDL_Log("gpu2: cannot read the image %s", full);
                    GeoImg a = geo__decode(own, fn_);
                    SDL_free(own);
                    int layer = a.px ? geo__alloc_layer(out) : -1;
                    if (layer >= 0) {
                        GeoImg bn = { NULL, 0, 0, false };
                        if (m->bump[0]) {                                           // the bump map: heights -> normals
                            char bf[800];
                            snprintf(bf, sizeof bf, "%s%s", dir, m->bump);
                            for (q = bf; *q; q++) if (*q == '\\') *q = '/';
                            size_t bn_ = 0;
                            void *bown = SDL_LoadFile(bf, &bn_);
                            GeoImg bh = geo__decode(bown, bn_);
                            SDL_free(bown);
                            bn = obj__bump_normals(&bh);
                            geo__img_free(&bh);
                        }
                        geo__layer_fill(out, layer, &a, bn.px ? &bn : NULL, NULL);
                        geo__img_free(&bn);
                        pp.layer = layer; pp.color[0] = pp.color[1] = pp.color[2] = 1.0f;
                    }
                    geo__img_free(&a);
                }
            }
            if (ni / 3 > GEO_CLUSTER_MIN) geo__build_lods(&pp, dev, v, nv, idx, ni);
            if (!pp.mesh) pp.mesh = geo_mesh_create(dev, v, nv, idx, ni);
            SDL_free(tab); SDL_free(v); SDL_free(keys); SDL_free(idx);
            if (pp.mesh) vec_push(out->v, pp);
        }
        ok = vec_len(out->v) > 0;
    }
done:
    SDL_free(P); SDL_free(T); SDL_free(N); SDL_free(corner); SDL_free(tmat);
    return ok;
}
