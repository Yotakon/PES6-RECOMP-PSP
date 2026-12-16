/* PES6PORT -- puente P6PAK -> pes6_ge_mesh (ver p6mesh.h y docs/58). */
#include "p6mesh.h"

#include "assets.h"
#include "pes6_game.h"

#include <stdatomic.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int black_overlay(uint32_t id);
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static float lef(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

/* Texturas ausentes en el disco PS2 (docs/62): en vez de omitir la seccion y dejar ver el
 * muro/fachada que hay detras, se sustituyen por texturas reales del mismo estadio. */
static uint32_t fallback_tex(uint32_t id) {
    const uint32_t t = id & 0xFFFFFFu;
    uint32_t fb = 0;
    if (t == 0x2752) fb = 0x2751;                     /* cartel principal */
    else if (t >= 0x2774 && t <= 0x277a)              /* publico: gradas */
        fb = t <= 0x2775 ? 0x2737 : 0x2738;
    else if (t >= 0x27d8 && t <= 0x27da)              /* publico y base+9 */
        fb = t == 0x27d8 ? 0x2737 : 0x2738;
    else if (t >= 0x283c && t <= 0x286a) {            /* vallas: carteles KONAMI reales */
        static const uint32_t ads[] = { 0x2730, 0x2731, 0x2734, 0x2739, 0x273a, 0x2751 };
        fb = ads[(t - 0x283c) % (sizeof ads / sizeof ads[0])];
    } else if (t == 0x4266 || t == 0x4267)            /* dinamicas de otros estadios */
        fb = 0x2730;
    return fb ? P6PAK_ID_TEX(fb) : 0;
}

static uint32_t *get_tex(p6mesh_set *s, uint32_t id, int *w, int *h) {
    for (int i = 0; i < s->ntexs; i++)
        if (s->texs[i].id == id) {
            *w = s->texs[i].w; *h = s->texs[i].h;
            return s->texs[i].px;
        }
    uint32_t *px = NULL; int tw = 1, th = 1;
    if (!id) {
        px = (uint32_t *)malloc(4);
        if (!px) return NULL;
        px[0] = 0xFFFFFFFFu;
        tw = th = 1;
    } else {
        uint32_t cand[2] = { id, fallback_tex(id) };
        for (int k = 0; k < 2 && !px; k++) {
            if (!cand[k]) continue;
            pes6_asset_tex t;
            if (pes6_assets_tex_load(cand[k], &t)) {
                px = pes6_assets_tex_rgba(&t);
                if (px) { tw = (int)t.w; th = (int)t.h; }
                pes6_assets_tex_free(&t);
            }
        }
    }
    if (!px) return NULL;            /* sin textura: se omite el grupo, no se tapa el estadio */
    (void)0;
    struct p6mesh_tex *nt = (struct p6mesh_tex *)realloc(s->texs, (size_t)(s->ntexs + 1) * sizeof *nt);
    if (!nt) { free(px); return NULL; }
    s->texs = nt;
    s->texs[s->ntexs].id = id;
    s->texs[s->ntexs].px = px;
    s->texs[s->ntexs].w = tw;
    s->texs[s->ntexs].h = th;
    s->ntexs++;
    *w = tw; *h = th;
    return px;
}

typedef struct {
    uint32_t tex_id;
    uint32_t *idx;
    uint32_t n, cap;
} group;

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

/* Carga una malla P6M2, agrupa sus secciones por textura (menos llamadas al GE)
 * y crea una pes6_ge_mesh por textura. Devuelve cuantas mallas anyadio. */
static int add_mesh(p6mesh_set *s, uint32_t id) {
    pes6_asset_mesh am;
    if (!pes6_assets_mesh_load(id, &am)) return 0;
    const uint32_t nv = am.nverts, nt = am.ntris, ns = am.nsec;
    float *v = (float *)malloc((size_t)nv * 8 * sizeof(float));
    uint32_t *col = (uint32_t *)malloc((size_t)nv * sizeof(uint32_t));
    if (!v || !col) { free(v); free(col); pes6_assets_mesh_free(&am); return 0; }
    for (uint32_t i = 0; i < nv; i++) {
        const uint8_t *q = am.verts + (size_t)i * 48;
        float *o = v + (size_t)i * 8;
        o[0] = lef(q + 0); o[1] = lef(q + 4); o[2] = lef(q + 8);
        o[5] = lef(q + 12); o[6] = lef(q + 16); o[7] = lef(q + 20);
        o[3] = lef(q + 24); o[4] = lef(q + 28);
        memcpy(&col[i], q + 32, 4);          /* RGBA -> 0xAABBGGRR (orden de la GE) */
        if ((col[i] & 0x00FFFFFFu) == 0) col[i] = 0xFFFFFFFFu;  /* luz 0 = decal sin luz */
    }
    group *gr = NULL; int ngr = 0, capgr = 0;
    int nsec = 0, ntris = 0;
    for (uint32_t k = 0; k < ns; k++) {
        const uint8_t *sec = am.sections + (size_t)k * 32;
        const uint32_t tex_id = le32(sec + 8), first = le32(sec + 12), count = le32(sec + 16);
        const uint32_t flags = le32(sec + 20);
        if (flags & 1u) continue;                 /* sombra/decal transparente: sin mezcla alfa */
        if ((uint64_t)first + count > (uint64_t)nt * 3) continue;
        uint32_t ec = count - count % 3;
        if (ec < 3) continue;
        int g = 0;
        while (g < ngr && gr[g].tex_id != tex_id) g++;
        if (g == ngr) {
            if (ngr == capgr) {
                int c = capgr ? capgr * 2 : 16;
                group *q = (group *)realloc(gr, (size_t)c * sizeof *q);
                if (!q) break;
                gr = q; capgr = c;
            }
            gr[ngr].tex_id = tex_id; gr[ngr].idx = NULL; gr[ngr].n = gr[ngr].cap = 0;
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
        memcpy(q->idx + q->n, am.indices + first, (size_t)ec * sizeof *q->idx);
        q->n += ec;
        nsec++;
        ntris += (int)(ec / 3);
    }
    pes6_assets_mesh_free(&am);
    if (!ngr) { free(v); free(col); free(gr); return 0; }
    if (!push_ptr((void ***)&s->vv, &s->nvv, &s->capv, v)) { free(v); goto fail; }
    if (!push_ptr((void ***)&s->colv, &s->ncol, &s->capcol, col)) { free(col); goto fail; }
    int added = 0;
    for (int g = 0; g < ngr; g++) {
        if (!gr[g].idx || !gr[g].n) { free(gr[g].idx); continue; }
        if (gr[g].tex_id == P6PAK_ID_TEX(0x2718)) { free(gr[g].idx); continue; }  /* cielo */
        if (black_overlay(gr[g].tex_id)) { free(gr[g].idx); continue; }           /* mascara/sombra */
        int tw = 1, th = 1;
        uint32_t *px = get_tex(s, gr[g].tex_id, &tw, &th);
        if (!px) { free(gr[g].idx); continue; }
        if (s->n == s->cap) {
            int c = s->cap ? s->cap * 2 : 16;
            pes6_ge_mesh *nm = (pes6_ge_mesh *)realloc(s->m, (size_t)c * sizeof *nm);
            if (!nm) { free(gr[g].idx); continue; }
            s->m = nm; s->cap = c;
        }
        if (!push_ptr((void ***)&s->idxv, &s->nidx, &s->capidx, gr[g].idx)) {
            free(gr[g].idx); continue;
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
        m->blend = semi || line;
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
    (void)ntris;
    free(gr);
    if (!added) {
        s->nvv--; s->ncol--;
        free(v); free(col);
    }
    return added;
fail:
    for (int g = 0; g < ngr; g++) free(gr[g].idx);
    free(gr);
    return 0;
}


/* Textura de solo alfa (RGB todo 0): mascara/sombra pensada para mezcla; sin blend se
 * veria negra opaca, asi que se omite en el estadio nativo. */
static int black_overlay(uint32_t id) {
    pes6_asset_tex t;
    if (!id || !pes6_assets_tex_load(id, &t)) return 0;
    int black = 1;
    for (uint32_t i = 0; i < t.pal_count && i < 256; i++) {
        const uint8_t *q = t.palette + (size_t)i * 4;
        if (q[0] | q[1] | q[2]) { black = 0; break; }
    }
    if (!black) {
        /* Textura practicamente transparente (p. ej. 0x2736, alfa 2): no dibujar nada. */
        uint32_t max_a = 0;
        const uint32_t npix = t.w * t.h;
        if (t.fmt == 8) {
            for (uint32_t i = 0; i < npix; i++) {
                uint32_t ci = t.pixels[i];
                if (ci >= t.pal_count) ci = 0;
                uint32_t a = t.palette[(size_t)ci * 4 + 3];
                if (a > max_a) max_a = a;
            }
        } else if (t.fmt == 4) {
            for (uint32_t i = 0; i < npix; i++) {
                uint8_t b = t.pixels[i >> 1];
                uint32_t ci = (i & 1) ? (b >> 4) : (b & 15);
                if (ci >= t.pal_count) ci = 0;
                uint32_t a = t.palette[(size_t)ci * 4 + 3];
                if (a > max_a) max_a = a;
            }
        }
        if (max_a <= 8) black = 1;
    }
    pes6_assets_tex_free(&t);
    return black;
}
int pes6_p6mesh_load_stadium(p6mesh_set *s, int stadium) {
    memset(s, 0, sizeof *s);
    /* 0..3 son niveles de detalle del publico del lado este y 4..7 los del resto:
     * se dibuja un solo nivel de cada grupo (el mas completo), no los cuatro solapados. */
    static const int slots[] = { 8, 11, 3, 7, 9, 10 };
    int ok = 0;
    for (size_t i = 0; i < sizeof slots / sizeof slots[0]; i++) {
        const uint32_t id = P6PAK_ID_MESH(stadium, slots[i]);
        if (pes6_assets_find(id, P6PAK_MESH)) ok += add_mesh(s, id);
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
    return pes6_assets_find(P6PAK_ID_MESH(stadium, 8), P6PAK_MESH) != NULL;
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
