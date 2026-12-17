/* PES6PORT -- puente P6M -> pes6_ge_mesh para estadios nativos (docs/58, docs/P6M_FORMAT.md).
 *
 * Carga `stadium_XX_slotNN.p6m` desde el indice assets.c (GEOM+MATL+TEX+MORPH en un unico
 * contenedor P6M), agrupa secciones por material y crea una pes6_ge_mesh por grupo. */
#include "p6mesh.h"

#include "assets.h"
#include "p6m.h"
#include "pes6_game.h"

#include <stdatomic.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int push_ptr(void ***arr, int *n, int *cap, void *p) {
    if (*n == *cap) {
        int c = *cap ? *cap * 2 : 16;
        void **q = (void **)realloc(*arr, (size_t)c * sizeof(void *));
        if (!q) return 0;
        *arr = q; *cap = c;
    }
    (*arr)[(*n)++] = p;
    return 1;
}

/* Clasifica el alfa de la textura de una capa de estadio:
 * - semi: alfa real (decal de cesped/publico) -> mezcla en vez de recortar;
 * - line: atlas de lineas de campo (pocos texels, alfa baja, resto transparente). */
static void alpha_kind(const uint32_t *px, int w, int h, int *semi, int *line) {
    const size_t n = (size_t)w * (size_t)h;
    size_t nz = 0, opaque = 0;
    unsigned max_a = 0;
    for (size_t i = 0; i < n; i++) {
        const unsigned a = px[i] >> 24;
        if (!a) continue;
        nz++;
        if (a >= 250) opaque++;
        if (a > max_a) max_a = a;
    }
    *semi = nz && max_a > 128 && opaque * 2 < nz;
    *line = nz && max_a <= 80 && nz * 8 < n;
}

/* Textura de solo alfa (RGB todo 0) o practicamente transparente (alfa <= 8):
 * mascara/sombra pensada para mezcla; sin blend se veria negra opaca, asi que se omite. */
static int rx_texture_black(const p6m_tex *t) {
    if (!t || !t->data || t->w <= 0 || t->h <= 0) return 1;
    const size_t n = (size_t)t->w * (size_t)t->h;
    uint32_t max_a = 0;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *q = t->data + i * 4;
        if (q[0] | q[1] | q[2]) return 0;
        if (q[3] > max_a) max_a = q[3];
    }
    (void)max_a;
    return 1;
}

static int rx_texture_alpha_only(const p6m_tex *t) {
    if (!t || !t->data || t->w <= 0 || t->h <= 0) return 1;
    const size_t n = (size_t)t->w * (size_t)t->h;
    uint32_t max_a = 0;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *q = t->data + i * 4;
        if (q[3] > max_a) max_a = q[3];
    }
    return max_a <= 8;
}

static uint32_t *rx_texture_px(const p6m_tex *t, int *w, int *h) {
    *w = t->w; *h = t->h;
    uint32_t *px = (uint32_t *)malloc((size_t)t->w * (size_t)t->h * sizeof *px);
    if (!px) return NULL;
    const size_t n = (size_t)t->w * (size_t)t->h;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *q = t->data + i * 4;   /* P6M TEX RGBA8 lineal (R,G,B,A) */
        px[i] = (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
    }
    return px;
}

typedef struct {
    uint32_t mat;
    uint32_t *idx;
    uint32_t n, cap;
} group;

static uint32_t mat_tex_id(const p6m_mat *mt) {
    uint32_t id = 0;
    if (mt && sscanf(mt->name, "tex_%x", &id) == 1) return id;
    return 0;
}

/* Carga una malla P6M de estadio, agrupa secciones por material y crea una
 * pes6_ge_mesh por grupo con textura. Devuelve cuantas mallas anyadio. */
static int add_mesh(p6mesh_set *s, const char *path, int slot) {
    p6m_model M;
    char err[128] = "";
    if (p6m_file_load(path, &M, err, sizeof err) != 0) {
        fprintf(stderr, "[p6mesh] %s: %s\n", path, err);
        return 0;
    }
    if (!M.nv || !M.nt || !M.idx || !M.pos || !M.nrm || !M.uv || !M.sec || !M.nsec) {
        p6m_model_free(&M);
        return 0;
    }
    const uint32_t nv = M.nv, nt = M.nt, ns = M.nsec;
    float *v = (float *)malloc((size_t)nv * 8 * sizeof(float));
    uint32_t *col = (uint32_t *)malloc((size_t)nv * sizeof(uint32_t));
    if (!v || !col) { free(v); free(col); p6m_model_free(&M); return 0; }
    for (uint32_t i = 0; i < nv; i++) {
        float *o = v + (size_t)i * 8;
        o[0] = M.pos[3*i]; o[1] = M.pos[3*i+1]; o[2] = M.pos[3*i+2];
        o[3] = M.uv[2*i]; o[4] = M.uv[2*i+1];
        o[5] = M.nrm[3*i]; o[6] = M.nrm[3*i+1]; o[7] = M.nrm[3*i+2];
        const uint8_t *c = M.rgba ? M.rgba + 4ull * i : NULL;
        col[i] = c ? ((uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24) : 0xFFFFFFFFu;
        if ((col[i] & 0x00FFFFFFu) == 0) col[i] = 0xFFFFFFFFu;  /* luz 0 = decal sin luz */
    }
    group *gr = NULL; int ngr = 0, capgr = 0;
    int nsec = 0;
    for (uint32_t k = 0; k < ns; k++) {
        const p6m_section *sec = &M.sec[k];
        if (sec->flags & 1u) continue;             /* sombra/decal transparente: sin mezcla alfa */
        if (sec->mat >= M.nmats) continue;
        if ((uint64_t)sec->first_index + sec->index_count > (uint64_t)nt * 3) continue;
        uint32_t ec = sec->index_count - sec->index_count % 3;
        if (ec < 3) continue;
        int g = 0;
        while (g < ngr && gr[g].mat != sec->mat) g++;
        if (g == ngr) {
            if (ngr == capgr) {
                int c = capgr ? capgr * 2 : 16;
                group *q = (group *)realloc(gr, (size_t)c * sizeof *q);
                if (!q) break;
                gr = q; capgr = c;
            }
            gr[ngr].mat = sec->mat; gr[ngr].idx = NULL; gr[ngr].n = gr[ngr].cap = 0;
            ngr++;
        }
        group *q = &gr[g];
        if (q->n + ec > q->cap) {
            uint32_t c = q->cap ? q->cap : 64;
            while (c < q->n + ec) c *= 2;
            uint32_t *ni = (uint32_t *)realloc(q->idx, (size_t)c * sizeof *ni);
            if (!ni) break;
            q->idx = ni; q->cap = c;
        }
        memcpy(q->idx + q->n, M.idx + sec->first_index, (size_t)ec * sizeof *q->idx);
        q->n += ec;
        nsec++;
    }
    if (!ngr) { free(v); free(col); free(gr); p6m_model_free(&M); return 0; }
    if (!push_ptr((void ***)&s->vv, &s->nvv, &s->capv, v)) { free(v); free(col); free(gr); p6m_model_free(&M); return 0; }
    if (!push_ptr((void ***)&s->colv, &s->ncol, &s->capcol, col)) { free(col); free(gr); p6m_model_free(&M); return 0; }
    int added = 0;
    for (int g = 0; g < ngr; g++) {
        if (!gr[g].idx || !gr[g].n) { free(gr[g].idx); continue; }
        const p6m_mat *mt = &M.mats[gr[g].mat];
        const uint32_t tid = mat_tex_id(mt);
        if ((tid & 0x00FFFFFFu) == 0x2718u) { free(gr[g].idx); continue; }   /* cielo */
        int ti = mt->tex;
        if (ti < 0 || (uint32_t)ti >= M.ntex) { free(gr[g].idx); continue; }
        const p6m_tex *tx = &M.tex[ti];
        if (rx_texture_black(tx) || rx_texture_alpha_only(tx)) { free(gr[g].idx); continue; }
        int tw = 1, th = 1;
        uint32_t *px = rx_texture_px(tx, &tw, &th);
        if (!px) { free(gr[g].idx); continue; }
        if (s->n == s->cap) {
            int c = s->cap ? s->cap * 2 : 16;
            pes6_ge_mesh *nm = (pes6_ge_mesh *)realloc(s->m, (size_t)c * sizeof *nm);
            if (!nm) { free(gr[g].idx); free(px); continue; }
            s->m = nm; s->cap = c;
        }
        if (!push_ptr((void ***)&s->idxv, &s->nidx, &s->capidx, gr[g].idx)) {
            free(gr[g].idx); free(px); continue;
        }
        struct p6mesh_tex *nts = (struct p6mesh_tex *)realloc(s->texs, (size_t)(s->ntexs + 1) * sizeof *nts);
        if (nts) {
            s->texs = nts;
            s->texs[s->ntexs].id = tid ? tid : (uint32_t)ti;
            s->texs[s->ntexs].px = px;
            s->texs[s->ntexs].w = tw;
            s->texs[s->ntexs].h = th;
            s->ntexs++;
        }
        pes6_ge_mesh *m = &s->m[s->n++];
        memset(m, 0, sizeof *m);
        m->v = v; m->col = col; m->nv = nv;
        m->idx = gr[g].idx; m->nt = gr[g].n / 3;
        m->px = px; m->tw = tw; m->th = th;
        m->scale = 1.0f;
        m->game_uv = 0;
        m->atest_ref = 1;                 /* solo descarta alfa 0 (lineas, recortes, publico) */
        int semi = 0, line = 0;
        alpha_kind(px, tw, th, &semi, &line);
        m->blend = mt->blend ? 1 : (semi || line);
        m->line_layer = line;
        m->bilinear = 1;
        int ground = 1;
        for (uint32_t q = 0; q < gr[g].n; q++) {
            const uint32_t vi = gr[g].idx[q];
            if (vi < nv && fabsf(v[(size_t)vi * 8 + 1]) > 0.02f) { ground = 0; break; }
        }
        m->ground_decal = ground && (semi || line);
        s->ntris += (int)m->nt;
        added++;
    }
    s->nsections += nsec;
    free(gr);
    p6m_model_free(&M);
    if (!added) {
        s->nvv--; s->ncol--;
        free(v); free(col);
    }
    (void)slot;
    return added;
}

int pes6_p6mesh_load_stadium(p6mesh_set *s, int stadium) {
    memset(s, 0, sizeof *s);
    /* Teselas del estadio en el render PS2: principal (8) y vallas (11/9/10). */
    static const int slots[] = { 8, 11, 9, 10 };
    int ok = 0;
    for (size_t i = 0; i < sizeof slots / sizeof slots[0]; i++) {
        const pes6_p6m_asset *a = pes6_assets_find(stadium, slots[i]);
        if (a) ok += add_mesh(s, a->path, slots[i]);
    }
    if (ok) fprintf(stderr, "[p6mesh] estadio %d: %d mallas, %d secciones, %d triangulos, %d texturas\n",
                    stadium, ok, s->nsections, s->ntris, s->ntexs);
    if (!ok) pes6_p6mesh_free(s);
    return ok > 0;
}

void pes6_p6mesh_free(p6mesh_set *s) {
    if (!s) return;
    free(s->m);
    for (int i = 0; i < s->nidx; i++) free(s->idxv[i]);
    free(s->idxv);
    for (int i = 0; i < s->nvv; i++) free(s->vv[i]);
    free(s->vv);
    for (int i = 0; i < s->ncol; i++) free(s->colv[i]);
    free(s->colv);
    for (int i = 0; i < s->ntexs; i++) free(s->texs[i].px);
    free(s->texs);
    memset(s, 0, sizeof *s);
}

int pes6_p6mesh_has_stadium(int stadium) {
    if (stadium < 0) return 0;
    return pes6_assets_has_stadium(stadium);
}

/* ---- callback de escena para ge.c ----------------------------------------- */

static _Atomic int g_pending = -1, g_current = -2;
static p6mesh_set g_set;

static const pes6_ge_mesh *scene_cb(const float camera[12], int *count) {
    (void)camera;
    if (count) *count = 0;
    const int pend = atomic_load_explicit(&g_pending, memory_order_acquire);
    if (pend != atomic_load_explicit(&g_current, memory_order_relaxed)) {
        if (g_set.n) pes6_p6mesh_free(&g_set);
        atomic_store_explicit(&g_current, pend, memory_order_relaxed);
        if (pend >= 0) {
            if (pes6_p6mesh_load_stadium(&g_set, pend))
                fprintf(stderr, "[p6mesh] estadio nativo %d activo\n", pend);
            else
                fprintf(stderr, "[p6mesh] estadio %d no disponible en assets\n", pend);
        }
    }
    if (!g_set.n) return NULL;
    const uint32_t sc = pes6_scene();
    if (sc != PES6_SCENE_MATCH && sc != PES6_SCENE_TRAINING && sc != PES6_SCENE_DEMO) return NULL;
    if (count) *count = g_set.n;
    return g_set.m;
}

void pes6_p6mesh_init(void) {
    atomic_store(&g_pending, -1);
    atomic_store(&g_current, -2);
    pes6_ge_set_scene(scene_cb);
}

void pes6_p6mesh_select(int stadium) {
    atomic_store_explicit(&g_pending, stadium, memory_order_release);
}
