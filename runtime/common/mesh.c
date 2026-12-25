/* PES6PORT — carga de caras/pelo P6M nativo (y P6M1 legado; ver mesh.h). */
#include "mesh.h"
#include "eye_uv.h"

#include "p6m.h"
#include "p6m_import.h"
#include "png.h"
#include "playerlist.h"

#include <pthread.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    pes6_mesh *m;
    int n, cap;
} mesh_list;

static mesh_list L;

/* Reduce a 512 como mucho conservando cobertura alfa: el RGB es la media ponderada por alfa
 * del bloque (sin arrastrar el blanco de los texeles transparentes) y el alfa es el maximo
 * del bloque, para que las hebras finas del pelo sobrevivan al recorte alpha-test (el
 * muestreo nearest las hacia desaparecer y el pelo salia semitransparente). */
static uint32_t *texture_cap(uint32_t *px, int tw, int th, int *w, int *h) {
    if (!px || (tw <= 512 && th <= 512)) { *w = tw; *h = th; return px; }
    const int nw = tw > th ? 512 : (int)((long)tw * 512 / th);
    const int nh = th >= tw ? 512 : (int)((long)th * 512 / tw);
    uint32_t *sm = malloc((size_t)nw * nh * 4);
    if (!sm) { free(px); *w = *h = 0; return NULL; }
    for (int y = 0; y < nh; y++) {
        const int y0 = (int)((long)y * th / nh);
        int y1 = (int)((long)(y + 1) * th / nh);
        if (y1 <= y0) y1 = y0 + 1;
        if (y1 > th) y1 = th;
        for (int x = 0; x < nw; x++) {
            const int x0 = (int)((long)x * tw / nw);
            int x1 = (int)((long)(x + 1) * tw / nw);
            if (x1 <= x0) x1 = x0 + 1;
            if (x1 > tw) x1 = tw;
            uint64_t sr = 0, sg = 0, sb = 0, sw = 0;
            unsigned ma = 0, first = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) {
                    const uint32_t v = px[(size_t)yy * (size_t)tw + (size_t)xx];
                    const unsigned a = v >> 24;
                    if (!first) first = v;
                    if (a > ma) ma = a;
                    if (a) {
                        sr += (uint64_t)(v & 0xFFu) * a;
                        sg += (uint64_t)((v >> 8) & 0xFFu) * a;
                        sb += (uint64_t)((v >> 16) & 0xFFu) * a;
                        sw += a;
                    }
                }
            if (!sw) { sm[(size_t)y * nw + x] = first; continue; }
            const unsigned r = (unsigned)((sr + sw / 2) / sw);
            const unsigned g = (unsigned)((sg + sw / 2) / sw);
            const unsigned b = (unsigned)((sb + sw / 2) / sw);
            sm[(size_t)y * nw + x] = r | g << 8 | b << 16 | (uint32_t)ma << 24;
        }
    }
    free(px);
    *w = nw; *h = nh;
    return sm;
}

/* Texturas ya cargadas: las cabezas repiten boca, ojos, eyeline y pestanas, asi que la misma
 * imagen se guarda una sola vez y la comparten todas las mallas que la usan. Se comprueba byte a
 * byte (el hash solo descarta las distintas). */
typedef struct { uint32_t *px; int w, h, refs; uint64_t hash; } tex_comun;
static tex_comun *g_pool;
static int g_npool, g_cpool, g_reusadas;

static uint32_t *tex_comparte(uint32_t *px, int w, int h, uint32_t *id) {
    if (!px) return NULL;
    const size_t n = (size_t)w * (size_t)h;
    uint64_t f = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) f = (f ^ px[i]) * 1099511628211ull;
    *id = (uint32_t)(f ^ (f >> 32)) | 1u;               /* 0 = sin identidad */
    for (int i = 0; i < g_npool; i++)
        if (g_pool[i].hash == f && g_pool[i].w == w && g_pool[i].h == h &&
            !memcmp(g_pool[i].px, px, n * 4)) {
            free(px);
            g_pool[i].refs++;
            g_reusadas++;
            return g_pool[i].px;
        }
    if (g_npool == g_cpool) {
        const int cap = g_cpool ? g_cpool * 2 : 64;
        tex_comun *p = realloc(g_pool, (size_t)cap * sizeof *p);
        if (!p) return px;                              /* sin sitio en la lista: queda propia */
        g_pool = p;
        g_cpool = cap;
    }
    g_pool[g_npool++] = (tex_comun){ px, w, h, 1, f };
    return px;
}

static void tex_suelta(uint32_t *px) {
    for (int i = 0; px && i < g_npool; i++)
        if (g_pool[i].px == px) {
            if (--g_pool[i].refs) return;
            g_pool[i] = g_pool[--g_npool];
            break;
        }
    free(px);
}

static void carga_textura_p6m(const p6m_model *pm, int ti, pes6_mesh *m) {
    if (ti >= 0 && (uint32_t)ti < pm->ntex && pm->tex[ti].data && pm->tex[ti].w > 0 && pm->tex[ti].h > 0) {
        const p6m_tex *t = &pm->tex[ti];
        int tw = t->w, th = t->h;
        uint32_t *px = malloc((size_t)tw * th * sizeof *px);
        if (px) {
            const uint8_t *q = t->data;
            for (int i = 0; i < tw * th; i++) {
                const uint8_t *c = q + (size_t)i * 4;     /* P6M TEX RGBA8 lineal */
                px[i] = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24;
            }
            px = texture_cap(px, tw, th, &m->tex_w, &m->tex_h);
            m->tex_px = tex_comparte(px, m->tex_w, m->tex_h, &m->tex_hash);
        }
        if (!m->tex_px)
            fprintf(stderr, "[mesh] sin memoria para una textura de %dx%d\n", tw, th);
    }
}

static uint64_t morph_uid_nuevo(void) {          /* pes6_mesh.morph_uid */
    static uint64_t cargas;
    return __atomic_add_fetch(&cargas, 1, __ATOMIC_RELAXED);
}

/* P6M nativo: GEOM -> v[8] (x,y,z,u,v,nx,ny,nz), TEX del material -> tex_px, MORPH -> 15 gestos. */
static int fill_from_p6m(const p6m_model *pm, pes6_mesh *m) {
    if (!pm->nv || !pm->nt || !pm->idx || !pm->pos || !pm->nrm || !pm->uv) return -1;
    m->v = malloc((size_t)pm->nv * 8 * sizeof(float));
    m->idx = malloc((size_t)pm->nt * 3 * sizeof(uint32_t));
    if (!m->v || !m->idx) return -1;
    for (uint32_t i = 0; i < pm->nv; i++) {
        float *o = m->v + (size_t)i * 8;
        o[0] = pm->pos[3*i]; o[1] = pm->pos[3*i+1]; o[2] = pm->pos[3*i+2];
        o[3] = pm->uv[2*i]; o[4] = pm->uv[2*i+1];
        o[5] = pm->nrm[3*i]; o[6] = pm->nrm[3*i+1]; o[7] = pm->nrm[3*i+2];
    }
    memcpy(m->idx, pm->idx, (size_t)pm->nt * 3 * sizeof(uint32_t));
    m->nv = pm->nv; m->nt = pm->nt;
    int ti = -1;
    uint32_t mat_tex = 0xFFFFFFFFu;
    for (uint32_t s = 0; s < pm->nsec && ti < 0; s++) {
        const uint32_t mi = pm->sec[s].mat;
        if (mi < pm->nmats && pm->mats[mi].tex >= 0) { ti = pm->mats[mi].tex; mat_tex = mi; }
    }
    for (uint32_t i = 0; i < pm->nmats && ti < 0; i++)
        if (pm->mats[i].tex >= 0) { ti = pm->mats[i].tex; mat_tex = i; }
    if (mat_tex < pm->nmats) {
        m->atest_ref = (int)pm->mats[mat_tex].atest_ref;
        m->blend = (int)pm->mats[mat_tex].blend;
    }
    carga_textura_p6m(pm, ti, m);
    if (pm->nmorph && pm->morph) {
        m->morph = calloc((size_t)PES6_MORPHS * m->nv * 3, sizeof(float));
        if (m->morph) {
            m->morph_uid = morph_uid_nuevo();
            for (uint32_t i = 0; i < pm->nmorph && i < 64; i++) {
                const p6m_morph_chan *c = &pm->morph[i];
                int g = (int)i;
                if (!strncmp(c->name, "gesture_", 8)) g = atoi(c->name + 8);
                if (g < 0 || g >= PES6_MORPHS || !c->dv || !c->vidx) continue;
                for (uint32_t k = 0; k < c->count; k++) {
                    const uint32_t v = c->vidx[k];
                    if (v >= m->nv) continue;
                    memcpy(m->morph + ((size_t)g * m->nv + v) * 3, c->dv + (size_t)k * 3, 12);
                }
            }
        }
    }
    if (pm->part[0] + pm->part[1] + pm->part[2] <= m->nt) {
        m->part[0] = pm->part[0]; m->part[1] = pm->part[1]; m->part[2] = pm->part[2];
    }
    return 0;
}

/* Compara el final del nombre con una extension (".p6m" mide 4, ".mesh" mide 5). */
static int termina_con(const char *s, const char *ext) {
    const size_t n = strlen(s), e = strlen(ext);
    return n >= e && !strcasecmp(s + n - e, ext);
}

/* Extension de malla cara/pelo soportada (".p6m" o ".mesh"), o NULL. */
static const char *ext_malla(const char *s) {
    if (termina_con(s, ".p6m")) return ".p6m";
    if (termina_con(s, ".mesh")) return ".mesh";
    return NULL;
}

int pes6_mesh_load(const char *path, pes6_mesh *m) {
    memset(m, 0, sizeof *m);
    m->id = -1;
    /* Un solo camino modular: p6m_import_file lee P6M nativo y migra P6M1
     * (.mesh) + .morf (P6MF) sin un segundo lector P6M1 en mesh.c. */
    p6m_model pm;
    char err[128] = "";
    if (p6m_import_file(path, &pm, err, sizeof err) != 0) {
        if (err[0]) fprintf(stderr, "[mesh] %s: %s\n", path, err);
        return -1;
    }
    const int ok = fill_from_p6m(&pm, m) == 0;
    p6m_model_free(&pm);
    if (!ok) { pes6_mesh_free(m); return -1; }
    snprintf(m->path, sizeof m->path, "%s", path);
    {   /* <id>.p6m/.mesh -> id */
        const char *base = strrchr(path, '/');
        base = base ? base + 1 : path;
        char *end = NULL;
        long id = strtol(base, &end, 10);
        if (end && *end == '.' ) m->id = (int)id;
        if (termina_con(base, "_pelo.p6m") || termina_con(base, "_pelo.mesh"))
            m->alpha = 1;
    }
    return 0;
}

void pes6_mesh_free(pes6_mesh *m) {
    if (!m) return;
    free(m->v);
    free(m->idx);
    free(m->morph);
    tex_suelta(m->tex_px);
    memset(m, 0, sizeof *m);
}

static int lista_agrega(pes6_mesh m) {
    if (L.n == L.cap) {
        int cap = L.cap ? L.cap * 2 : 8;
        pes6_mesh *p = realloc(L.m, (size_t)cap * sizeof *p);
        if (!p) return -1;
        L.m = p;
        L.cap = cap;
    }
    L.m[L.n++] = m;
    return 0;
}

static int add_face_pack(const char *path);

/* faces/<id>.p6m o assets/heads/<id>.p6m: solo se apunta el id. Cargar todas al arrancar no cabe
 * en memoria con muchas cabezas; cada una se lee la primera vez que aparece y se conserva. */
static int add_pendiente(const char *path) {
    const char *base = strrchr(path, '/'), *ext = strrchr(path, '.');
    if (!base || !ext || strcasecmp(ext, ".p6m")) return 0;
    if (!strstr(path, "/faces/") && !strstr(path, "/heads/")) return 0;
    char *end = NULL;
    const long id = strtol(base + 1, &end, 10);
    if (end != ext || end == base + 1 || id < 0 || id > 65535) return 0;
    pes6_mesh m;
    memset(&m, 0, sizeof m);
    m.id = (int)id;
    m.pendiente = 1;
    snprintf(m.path, sizeof m.path, "%s", path);
    return lista_agrega(m) == 0;
}

static void add(const char *path) {
    pes6_mesh m;
    /* un pack de cabeza (cara, pelo, boca, ojos...) lleva una textura por pieza, tambien
     * cuando esta en mods/faces: cargado como malla suelta se pintaba entero con la de la cara */
    if (add_pendiente(path)) return;
    if (add_face_pack(path)) return;
    if (pes6_mesh_load(path, &m) != 0) {
        fprintf(stderr, "[mesh] %s: no es P6M/P6M1 valido\n", path);
        return;
    }
    if (lista_agrega(m) != 0) { pes6_mesh_free(&m); return; }
    fprintf(stderr, "[mesh] %s: %u vertices, %u triangulos, id %d\n", path, m.nv, m.nt, m.id);
}

/* ---- P6M de cara empaquetado en un unico archivo (multi-material) ------------------------- */
enum { PK_CARA = 0, PK_PELO, PK_BOCA, PK_OJOS, PK_EYELINE, PK_PESTANAS, PK_OCLUSION, PK_N };

static int pieza_de_material(const char *name) {
    if (!strcasecmp(name, "cara") || !strcasecmp(name, "piel")) return PK_CARA;
    if (!strcasecmp(name, "pelo") || !strcasecmp(name, "hair")) return PK_PELO;
    if (!strcasecmp(name, "boca") || !strcasecmp(name, "oral")) return PK_BOCA;
    if (!strcasecmp(name, "ojos") || !strcasecmp(name, "eyes") || !strcasecmp(name, "eye")) return PK_OJOS;
    if (!strcasecmp(name, "eyeline") || !strcasecmp(name, "eyeline_sg")) return PK_EYELINE;
    if (!strcasecmp(name, "pestanas") || !strcasecmp(name, "eyelash") || !strcasecmp(name, "eyelashes"))
        return PK_PESTANAS;
    if (!strcasecmp(name, "oclusion") || !strcasecmp(name, "occlusion") ||
        !strcasecmp(name, "eyeocclusion")) return PK_OCLUSION;
    return -1;
}

static int es_pack_cara(const p6m_model *pm) {
    if (pm->nmats < 2) return 0;
    int seen[PK_N] = { 0 }, kinds = 0;
    for (uint32_t i = 0; i < pm->nmats; i++) {
        const int k = pieza_de_material(pm->mats[i].name);
        if (k >= 0 && !seen[k]) { seen[k] = 1; kinds++; }
    }
    return kinds >= 2 && seen[PK_CARA];
}

static int id_de_path(const char *path) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char *end = NULL;
    const long id = strtol(base, &end, 10);
    return end && *end == '.' ? (int)id : -1;
}

/* Extrae una pieza (por nombre de material) del P6M empaquetado, compactando sus vertices y
 * filtrando los morphs gesture_* a esa pieza. */
static int fill_pieza_pack(const p6m_model *pm, int kind, pes6_mesh *m,
                           const char *path, int id) {
    if (!pm->nv || !pm->nt || !pm->idx || !pm->pos || !pm->nrm || !pm->uv) return -1;
    uint32_t *vmap = malloc((size_t)pm->nv * sizeof *vmap);
    if (!vmap) return -1;
    for (uint32_t i = 0; i < pm->nv; i++) vmap[i] = 0xFFFFFFFFu;
    uint32_t nv = 0, nidx = 0, mat_sel = 0xFFFFFFFFu;
    for (uint32_t s = 0; s < pm->nsec; s++) {
        const uint32_t mi = pm->sec[s].mat;
        if (mi >= pm->nmats || pieza_de_material(pm->mats[mi].name) != kind) continue;
        if (mat_sel == 0xFFFFFFFFu) mat_sel = mi;
        uint32_t a = pm->sec[s].first_index, n = pm->sec[s].index_count;
        if (a > pm->nt * 3u) continue;
        if (a + n > pm->nt * 3u) n = pm->nt * 3u - a;
        for (uint32_t k = 0; k < n; k++) {
            const uint32_t v = pm->idx[a + k];
            if (v >= pm->nv) { free(vmap); return -1; }
            if (vmap[v] == 0xFFFFFFFFu) vmap[v] = nv++;
        }
        nidx += n;
    }
    if (!nv || !nidx || mat_sel == 0xFFFFFFFFu) { free(vmap); return -1; }
    m->v = malloc((size_t)nv * 8 * sizeof(float));
    m->idx = malloc((size_t)nidx * sizeof(uint32_t));
    if (!m->v || !m->idx) { free(vmap); free(m->v); free(m->idx); m->v = NULL; m->idx = NULL; return -1; }
    for (uint32_t i = 0; i < pm->nv; i++) if (vmap[i] != 0xFFFFFFFFu) {
        float *o = m->v + (size_t)vmap[i] * 8;
        o[0] = pm->pos[3*i]; o[1] = pm->pos[3*i+1]; o[2] = pm->pos[3*i+2];
        o[3] = pm->uv[2*i]; o[4] = pm->uv[2*i+1];
        o[5] = pm->nrm[3*i]; o[6] = pm->nrm[3*i+1]; o[7] = pm->nrm[3*i+2];
    }
    uint32_t out = 0;
    for (uint32_t s = 0; s < pm->nsec; s++) {
        const uint32_t mi = pm->sec[s].mat;
        if (mi >= pm->nmats || pieza_de_material(pm->mats[mi].name) != kind) continue;
        uint32_t a = pm->sec[s].first_index, n = pm->sec[s].index_count;
        if (a > pm->nt * 3u) continue;
        if (a + n > pm->nt * 3u) n = pm->nt * 3u - a;
        for (uint32_t k = 0; k < n; k++) m->idx[out++] = vmap[pm->idx[a + k]];
    }
    m->nv = nv; m->nt = nidx / 3u;
    if (kind == PK_OJOS) pes6_eye_uv_density(m->v, nv, 8, m->eye_dens);
    m->atest_ref = (int)pm->mats[mat_sel].atest_ref;
    m->blend = (int)pm->mats[mat_sel].blend;
    carga_textura_p6m(pm, pm->mats[mat_sel].tex, m);
    if (pm->nmorph && pm->morph) {
        m->morph = calloc((size_t)PES6_MORPHS * nv * 3, sizeof(float));
        if (m->morph) {
            m->morph_uid = morph_uid_nuevo();
            for (uint32_t i = 0; i < pm->nmorph && i < 64; i++) {
                const p6m_morph_chan *c = &pm->morph[i];
                int g = (int)i;
                if (!strncmp(c->name, "gesture_", 8)) g = atoi(c->name + 8);
                if (g < 0 || g >= PES6_MORPHS || !c->dv || !c->vidx) continue;
                for (uint32_t k = 0; k < c->count; k++) {
                    const uint32_t v = c->vidx[k];
                    if (v >= pm->nv || vmap[v] == 0xFFFFFFFFu) continue;
                    memcpy(m->morph + ((size_t)g * nv + vmap[v]) * 3, c->dv + (size_t)k * 3, 12);
                }
            }
        }
    }
    if (kind == PK_CARA && pm->part[0] + pm->part[1] + pm->part[2] <= m->nt) {
        m->part[0] = pm->part[0]; m->part[1] = pm->part[1]; m->part[2] = pm->part[2];
    }
    m->id = id;
    snprintf(m->path, sizeof m->path, "%s", path);
    free(vmap);
    return 0;
}

/* Carga un P6M de cara con varias piezas (materiales cara/pelo/boca/ojos/eyeline/pestanas/oclusion)
 * como una cara base con sus piezas enlazadas, igual que el reparto en carpetas separadas. */
static int carga_pack(const char *path, pes6_mesh *out) {
    p6m_model pm;
    char err[128] = "";
    if (p6m_import_file(path, &pm, err, sizeof err) != 0) return 0;
    if (!es_pack_cara(&pm)) { p6m_model_free(&pm); return 0; }
    const int id = id_de_path(path);
    pes6_mesh base;
    memset(&base, 0, sizeof base);
    base.id = -1;
    if (fill_pieza_pack(&pm, PK_CARA, &base, path, id) != 0) {
        p6m_model_free(&pm);
        return 0;
    }
    pes6_mesh *sub[PK_N] = { 0 };
    for (int k = 1; k < PK_N; k++) {
        int has = 0;
        for (uint32_t s = 0; s < pm.nsec && !has; s++) {
            const uint32_t mi = pm.sec[s].mat;
            if (mi < pm.nmats && pieza_de_material(pm.mats[mi].name) == k) has = 1;
        }
        if (!has) continue;
        pes6_mesh *p = calloc(1, sizeof *p);
        if (!p || fill_pieza_pack(&pm, k, p, path, id) != 0) { free(p); continue; }
        if (k == PK_PELO) { p->is_hair = 1; p->alpha = 1; }
        else if (k == PK_BOCA) p->is_mouth = 1;
        else if (k == PK_OJOS) p->is_eyes = 1;
        else if (k == PK_EYELINE) p->is_eyeline = 1;
        else if (k == PK_PESTANAS) p->is_eyelash = 1;
        else if (k == PK_OCLUSION) p->is_eyeoccl = 1;
        sub[k] = p;
    }
    memcpy(base.neck_rgb, pm.neck_rgb, 4);
    memcpy(base.neck_seam, pm.neck_seam, sizeof base.neck_seam);
    base.hair = sub[PK_PELO];
    base.mouth = sub[PK_BOCA];
    base.eyes = sub[PK_OJOS];
    base.eyeline = sub[PK_EYELINE];
    base.eyelash = sub[PK_PESTANAS];
    base.eyeoccl = sub[PK_OCLUSION];
    p6m_model_free(&pm);
    *out = base;
    return 1;
}

static void suelta_pack(pes6_mesh *base) {
    pes6_mesh *sub[] = { base->hair, base->mouth, base->eyes, base->eyeline, base->eyelash, base->eyeoccl };
    for (int k = 0; k < 6; k++) if (sub[k]) { pes6_mesh_free(sub[k]); free(sub[k]); }
    pes6_mesh_free(base);
}

static int add_face_pack(const char *path) {
    pes6_mesh base;
    if (!carga_pack(path, &base)) return 0;
    if (lista_agrega(base) != 0) { suelta_pack(&base); return 0; }
    fprintf(stderr, "[mesh] %s: pack de cabeza id %d (%u v/%u t; piezas encadenadas)\n",
            path, base.id, base.nv, base.nt);
    return 1;
}

/* faces/map.txt: <id jugador>,"<archivo>" (el mismo de Kitserver; toda la info va ahi).
 * De aqui solo se toman las lineas que apuntan a un .p6m o .mesh; las .bin de caras y
 * pelos del juego se dejan para kserv, que a su vez ignora estos. El nombre <id>.p6m o
 * <id>.mesh vale si no hay mapa. */
static void set_id(const char *path, int id) {
    for (int i = 0; i < L.n; i++)
        if (!strcmp(L.m[i].path, path)) {
            if (L.m[i].id != id) {
                fprintf(stderr, "[mesh] %s: id %d -> %d (map.txt)\n", path, L.m[i].id, id);
                L.m[i].id = id;
            }
            return;
        }
    int before = L.n;
    add(path);
    if (L.n > before) L.m[L.n - 1].id = id;
}

static void scan_map_file(const char *dir, const char *file) {
    char path[700];
    snprintf(path, sizeof path, "%s/%s", dir, file);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#' || *p == ';' || *p == '\n' || *p == '\r') continue;
        const char *end = NULL;
        const long id = pes6_playerlist_field(p, &end);       /* ID o nombre (playerlist.txt) */
        if (id < 0) continue;
        p = (char *)end;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p == '"') p++;
        char name[256];
        size_t k = 0;
        while (*p && *p != '"' && *p != ',' && *p != '\n' && *p != '\r' && k + 1 < sizeof name)
            name[k++] = *p++;
        name[k] = 0;
        while (k && (name[k - 1] == ' ' || name[k - 1] == '\t')) name[--k] = 0;
        if (!k) continue;
        for (char *c = name; *c; c++) if (*c == '\\') *c = '/';   /* rutas de Kitserver (Windows) */
        if (!ext_malla(name))
            continue;   /* not ours: kserv's entry */
        char full[900];
        if (name[0] == '/') snprintf(full, sizeof full, "%s", name);
        else snprintf(full, sizeof full, "%s/%s", dir, name);
        set_id(full, (int)id);
    }
    fclose(f);
}

static void scan_map(const char *dir) {
    scan_map_file(dir, "map.txt");      /* the Kitserver file, shared: .mesh lines only */
}

static void scan_dir(const char *dir, int hair) {
    const int first = L.n;
    DIR *d = opendir(dir);
    if (!d) {
        if (!hair) fprintf(stderr, "[mesh] no puedo abrir %s\n", dir);
        return;
    }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (ext_malla(e->d_name)) {
            char path[700];
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            add(path);
        }
    }
    closedir(d);
    scan_map(dir);
    for (int i = first; hair && i < L.n; i++) L.m[i].is_hair = L.m[i].alpha = 1;
}

/* Misma version: las dos rutas cuelgan de la misma carpeta (la de encima de faces/ o hair/). */
static int same_root(const char *a, const char *af, const char *b, const char *bf) {
    const char *x = strstr(a, af), *y = strstr(b, bf);
    return x && y && x - a == y - b && !strncmp(a, b, (size_t)(x - a));
}

/* Assets nativos de cabeza: <root>/assets/heads/<id>.p6m (P6M FULL con todas las piezas:
 * cara, pelo, boca, ojos, eyeline, pestanas y oclusion). Un solo directorio y un solo archivo
 * por cabeza; mismo patron que los estadios nativos de assets/stadiums. Se cargan antes que
 * los mods heredados (mods/faces y mods/hair siguen aceptandose para mods Kitserver). */
static int scan_native_dir(const char *dir, int kind) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    const int first = L.n;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!ext_malla(e->d_name)) continue;
        char stem[256];
        snprintf(stem, sizeof stem, "%s", e->d_name);
        char *dot = strrchr(stem, '.');
        if (dot) *dot = 0;
        char *end = NULL;
        const long id = strtol(stem, &end, 10);
        if (!end || *end || id < 0 || id > 65535) {
            fprintf(stderr, "[mesh] nativo %s/%s: el nombre debe ser <id>.p6m\n", dir, e->d_name);
            continue;
        }
        char path[700];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        add(path);
    }
    closedir(d);
    for (int i = first; i < L.n; i++) {
        if (kind == 1) L.m[i].is_hair = L.m[i].alpha = 1;
        else if (kind == 2) L.m[i].is_mouth = 1;
        else if (kind == 3) L.m[i].is_eyes = 1;
        else if (kind == 4) L.m[i].is_eyeline = 1;
        else if (kind == 5) L.m[i].is_eyelash = 1;
        else if (kind == 6) L.m[i].is_eyeoccl = 1;
    }
    return L.n - first;
}

/* Solo la malla base de la cara (no pelo ni piezas colgadas de ella). */
static int es_cara_base(const pes6_mesh *m) {
    return !m->is_hair && !m->is_mouth && !m->is_eyes &&
           !m->is_eyeline && !m->is_eyelash && !m->is_eyeoccl;
}

int pes6_mesh_scan_native(const char *root) {
    if (!root || !*root) return 0;
    char dir[700];
    snprintf(dir, sizeof dir, "%s/assets/heads", root);
    const int nh = scan_native_dir(dir, 0);
    if (nh)
        fprintf(stderr, "[mesh] assets nativos: %d cabeza(s) en %s/assets/heads\n", nh, root);
    return nh;
}

int pes6_mesh_scan(const char *mods) {
    if (!mods || !*mods) return 0;
    char dir[600];
    snprintf(dir, sizeof dir, "%s/faces", mods);
    scan_dir(dir, 0);
    snprintf(dir, sizeof dir, "%s/hair", mods);
    scan_dir(dir, 1);
    DIR *top = opendir(mods);
    if (top) {
        struct dirent *e;
        while ((e = readdir(top)) != NULL) {
            if (e->d_name[0] == '.') continue;
            if (!strcmp(e->d_name, "faces") || !strcmp(e->d_name, "hair")) continue;
            snprintf(dir, sizeof dir, "%s/%s/faces", mods, e->d_name);
            scan_dir(dir, 0);
            snprintf(dir, sizeof dir, "%s/%s/hair", mods, e->d_name);
            scan_dir(dir, 1);
        }
        closedir(top);
    }
    /* <nombre>_pelo.p6m/.mesh se dibuja con <nombre>.p6m/.mesh */
    for (int i = 0; i < L.n; i++) {
        const char *ext = ext_malla(L.m[i].path);
        if (!ext) continue;
        const size_t pl = strlen(L.m[i].path), el = strlen(ext);
        if (pl <= el + 5 || strncasecmp(L.m[i].path + pl - el - 5, "_pelo", 5)) continue;
        char base[600];
        snprintf(base, sizeof base, "%.*s%s", (int)(pl - el - 5), L.m[i].path, ext);
        for (int j = 0; j < L.n; j++)
            if (!strcmp(L.m[j].path, base) && !L.m[j].hair) {
                L.m[j].hair = &L.m[i];
                L.m[i].id = -1;                  /* el pelo no se busca por jugador */
                fprintf(stderr, "[mesh] pelo %s -> %s\n", L.m[i].path, L.m[j].path);
                break;
            }
    }
    /* hair/<id>.p6m o hair/map.txt: el pelo de ese jugador (manda sobre _pelo) */
    for (int i = 0; i < L.n; i++) {
        if (!L.m[i].is_hair || L.m[i].id < 0) continue;
        for (int j = 0; j < L.n; j++)
            if (es_cara_base(&L.m[j]) && !L.m[j].hair && L.m[j].id == L.m[i].id
                && same_root(L.m[j].path, "/faces/", L.m[i].path, "/hair/")) {
                L.m[j].hair = &L.m[i];
                fprintf(stderr, "[mesh] pelo %s -> %s\n", L.m[i].path, L.m[j].path);
            }
    }
    if (L.n) fprintf(stderr, "[mesh] %d malla(s) de cara/pelo, %d textura(s) distintas, %d reutilizada(s)\n",
                     L.n, g_npool, g_reusadas);
    return L.n;
}

/* ---- textura (.pam RGBA) tal cual, la del atlas del mesh ---- */
static uint32_t *read_pam(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char line[128];
    int depth = 0, maxval = 0;
    *w = *h = 0;
    if (!fgets(line, sizeof line, f) || strncmp(line, "P7", 2)) { fclose(f); return NULL; }
    while (fgets(line, sizeof line, f) && strncmp(line, "ENDHDR", 6)) {
        sscanf(line, "WIDTH %d", w);
        sscanf(line, "HEIGHT %d", h);
        sscanf(line, "DEPTH %d", &depth);
        sscanf(line, "MAXVAL %d", &maxval);
    }
    uint32_t *px = NULL;
    if (depth == 4 && maxval == 255 && *w > 0 && *h > 0 && *w <= 2048 && *h <= 2048 &&
        (px = malloc((size_t)*w * (size_t)*h * 4)) &&
        fread(px, 4, (size_t)*w * (size_t)*h, f) != (size_t)*w * (size_t)*h) {
        free(px);
        px = NULL;
    }
    fclose(f);
    return px;
}

/* <mesh>.pam, the atlas as it is (0xAABBGGRR texels); loaded once and kept.
 * La lista crece: antes tenia 32 entradas fijas y, con mas caras/pelos en un partido, las
 * texturas que no cabian se volvian a leer del PNG en cada dibujo (tirones y fugas). */
typedef struct { const pes6_mesh *m; uint32_t *px; int w, h; } mesh_tex;
static mesh_tex *g_mtex;
static int g_nmtex, g_cmtex;

const uint32_t *pes6_mesh_texture(const pes6_mesh *m, int *w, int *h) {
    if (!m || !w || !h) return NULL;
    if (m->tex_px) { *w = m->tex_w; *h = m->tex_h; return m->tex_px; }
    for (int i = 0; i < g_nmtex; i++)
        if (g_mtex[i].m == m) { *w = g_mtex[i].w; *h = g_mtex[i].h; return g_mtex[i].px; }
    static int log = -1;
    if (log < 0) { const char *e = getenv("PES6_MESH_LOG"); log = e && *e && *e != '0'; }
    char path[600];
    snprintf(path, sizeof path, "%s", m->path);
    char *dot = strrchr(path, '.');
    if (!dot) return NULL;
    int tw = 0, th = 0;
    uint32_t *px = NULL;
    snprintf(dot, sizeof path - (size_t)(dot - path), ".png");
    px = pes6_png_load(path, &tw, &th);          /* PNG (lo normal en los mods) */
    if (!px) {                                   /* ... y el .pam de antes, si está */
        snprintf(dot, sizeof path - (size_t)(dot - path), ".pam");
        px = read_pam(path, &tw, &th);
        if (px && log) fprintf(stderr, "[mesh] %s: PAM (mejor en PNG)\n", path);
    }
    if (!px) {
        if (log) fprintf(stderr, "[mesh] %s: sin textura\n", path);
        tw = th = 0;
    } else {
        px = texture_cap(px, tw, th, &tw, &th);
    }
    if (g_nmtex == g_cmtex) {
        const int cap = g_cmtex ? g_cmtex * 2 : 8;
        mesh_tex *n = realloc(g_mtex, sizeof *n * (size_t)cap);
        if (n) { g_mtex = n; g_cmtex = cap; }
    }
    if (g_nmtex < g_cmtex) {
        g_mtex[g_nmtex++] = (mesh_tex){ m, px, tw, th };   /* tambien los fallos: no reintentar cada cuadro */
    }
    *w = tw;
    *h = th;
    return px;
}

int pes6_mesh_count(void) { return L.n; }
const pes6_mesh *pes6_mesh_get(int i) { return i >= 0 && i < L.n ? &L.m[i] : NULL; }

static pthread_mutex_t g_carga = PTHREAD_MUTEX_INITIALIZER;

/* La pide el hilo del juego o el del GE: se lee una sola vez. Si falla (archivo malo o sin
 * memoria) queda vacia, se avisa y el jugador sale con su cara del juego. */
static void carga_pendiente(pes6_mesh *m) {
    {
        pes6_mesh n;
        int ok = carga_pack(m->path, &n);
        if (ok && !n.tex_px) { suelta_pack(&n); ok = 0; }      /* sin textura saldria negra */
        else if (!ok) ok = pes6_mesh_load(m->path, &n) == 0;   /* cabeza de una sola pieza */
        if (ok) {
            n.id = m->id;
            if (!n.hair) n.hair = m->hair;      /* pelo aparte (hair/ o _pelo) */
            snprintf(n.path, sizeof n.path, "%s", m->path);
            *m = n;
            fprintf(stderr, "[mesh] cargada id %d (%s)\n", m->id, m->path);
        }
        if (!m->v) fprintf(stderr, "[mesh] %s: no se pudo cargar\n", m->path);
        m->pendiente = 0;
    }
}

const pes6_mesh *pes6_mesh_for_player(int id) {
    const pes6_mesh *r = NULL;
    if (getenv("PES6_PRUEBA_CARA") && id >= 0) id = 1475;    /* SOLO rama de prueba: una cabeza para todos */
    pthread_mutex_lock(&g_carga);
    for (int i = 0; i < L.n && !r; i++)
        if (es_cara_base(&L.m[i]) && L.m[i].id == id) {
            if (L.m[i].pendiente) carga_pendiente(&L.m[i]);
            if (L.m[i].v) r = &L.m[i];
        }
    pthread_mutex_unlock(&g_carga);
    return r;
}
