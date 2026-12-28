/* PES6PORT — capa de P6VK (p6vk2d.h): lo que dibuja el juego, en listas por framebuffer PSP, y los
 * lotes para el motor. */
#include "p6vk2d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TEX   2048
#define MAX_FB    4
#define MAX_VERT  (1u << 19)         /* lo que cabe en el bufer del motor (p2d.inc.c) */

typedef struct { uint64_t key; uint32_t *px; int w, h, opaque; uint32_t *bad; int bad_h, margin; render_texture *rt; uint64_t used; } tex2d;
typedef struct { pes6_p6vk2d_state st; uint32_t first, count;     int xf;                       /* 1: vertices en xv, indices en ix; first/count son de indices */
    uint32_t xfirst, xn, block;   /* primer vertice, cuantos, y su bloque */
} batch2d;
typedef struct {
    uint32_t fb;
    int valid;
    uint32_t nv, nb, capv, capb;
    pes6_p6vk2d_vert *v;
    batch2d *b;
    render_p2d_xvert *xv; uint32_t nxv, capxv;
    uint32_t *ix; uint32_t nix, capix;
    float *blk; uint32_t nblk, capblk;
} list2d;

static tex2d g_tex[MAX_TEX];
static int g_ntex;
static list2d g_list[MAX_FB];
static uint64_t g_tick;
static render_engine *g_engine;          /* el motor dueno de las rt */

static tex2d *find_tex(uint64_t key) {
    for (int i = 0; i < g_ntex; i++) if (g_tex[i].key == key) return &g_tex[i];
    return NULL;
}

static void drop_tex(tex2d *t) {
    if (t->rt) render_texture_destroy(g_engine, t->rt);
    free(t->px);
    free(t->bad);
    memset(t, 0, sizeof *t);
}

int pes6_p6vk2d_need_texture(uint64_t key) {
    tex2d *t = find_tex(key);
    if (t) t->used = ++g_tick;
    return t == NULL;
}

void pes6_p6vk2d_texture(uint64_t key, const uint32_t *abgr, int w, int h) {
    tex2d *t;
    if (g_ntex < MAX_TEX) t = &g_tex[g_ntex++];
    else {                               /* la menos usada deja su sitio */
        t = &g_tex[0];
        for (int i = 1; i < MAX_TEX; i++) if (g_tex[i].used < t->used) t = &g_tex[i];
        drop_tex(t);
    }
    memset(t, 0, sizeof *t);
    const size_t n = (size_t)w * (size_t)h * 4u;
    t->px = (uint32_t *)malloc(n);
    if (!t->px) return;
    memcpy(t->px, abgr, n);
    t->key = key; t->w = w; t->h = h; t->used = ++g_tick;
    t->opaque = 1;
    for (size_t i = 0; i < n / 4u; i++)
        if (abgr[i] >> 24 != 255u) { t->opaque = 0; break; }
}

int pes6_p6vk2d_texture_opaque(uint64_t key) {
    const tex2d *t = find_tex(key);
    return t && t->opaque;
}

/* Tabla de sumas, en texeles del nivel 0, de los que en algun nivel no tienen alfa 255. */
static int bad_table(tex2d *t, int h0) {
    if (t->bad) return t->bad_h == h0;
    const int w = t->w;
    if (h0 <= 0 || h0 > t->h || (w & (w - 1)) || (h0 & (h0 - 1))) return 0;
    uint32_t *s = (uint32_t *)calloc((size_t)(w + 1) * (size_t)(h0 + 1), sizeof *s);
    if (!s) return 0;
    int at = 0, l = 0;
    for (; at < t->h; l++) {
        const int lw = w >> l ? w >> l : 1, lh = h0 >> l ? h0 >> l : 1;
        for (int y = 0; y < lh && at + y < t->h; y++)
            for (int x = 0; x < lw; x++) {
                if (t->px[(size_t)(at + y) * w + x] >> 24 == 255u) continue;
                const int sx = w / lw, sy = h0 / lh;
                for (int j = 0; j < sy; j++)
                    for (int i = 0; i < sx; i++) s[(size_t)(y * sy + j + 1) * (w + 1) + x * sx + i + 1] = 1;
            }
        at += lh;
    }
    for (int y = 1; y <= h0; y++)
        for (int x = 1; x <= w; x++)
            s[(size_t)y * (w + 1) + x] += s[(size_t)(y - 1) * (w + 1) + x] + s[(size_t)y * (w + 1) + x - 1] -
                                          s[(size_t)(y - 1) * (w + 1) + x - 1];
    t->bad = s; t->bad_h = h0; t->margin = (1 << (l - 1)) + 1;      /* bilineal en el nivel mas pequeno */
    return 1;
}

/* Tramos [a, b] de texeles que toca el intervalo [lo, hi] en un eje. */
static int spans(float lo, float hi, int size, int margin, int clamp, int out[2][2]) {
    if (!isfinite(lo) || !isfinite(hi) || fabsf(lo) > 1e6f || fabsf(hi) > 1e6f) goto all;
    int a = (int)floorf(lo) - margin, b = (int)floorf(hi) + margin;
    if (clamp) {
        out[0][0] = a < 0 ? 0 : a >= size ? size - 1 : a;
        out[0][1] = b < 0 ? 0 : b >= size ? size - 1 : b;
        return 1;
    }
    if (b - a + 1 >= size) goto all;
    a &= size - 1; b &= size - 1;
    if (a <= b) { out[0][0] = a; out[0][1] = b; return 1; }
    out[0][0] = 0; out[0][1] = b; out[1][0] = a; out[1][1] = size - 1;
    return 2;
all:
    out[0][0] = 0; out[0][1] = size - 1;
    return 1;
}

/* 1: el triangulo sale entero con alfa de fuente 255 (color de vertice y texeles que puede leer). */
static int tri_opaque(const render_p2d_state *g, tex2d *t, const pes6_p6vk2d_vert *v) {
    if ((v[0].col & v[1].col & v[2].col) >> 24 != 255u) return 0;
    if (!g->textured || !g->tex_alpha) return 1;
    if (!t) return 0;
    if (t->opaque) return 1;
    const int w = (int)(g->tp[0] & 0xFFFFu), h = (int)(g->tp[0] >> 16);
    if (w != t->w || !bad_table(t, h)) return 0;
    int u[2][2], r[2][2];
    const int nu = spans(fminf(v[0].u, fminf(v[1].u, v[2].u)), fmaxf(v[0].u, fmaxf(v[1].u, v[2].u)), w,
                         t->margin, (g->tp[1] & P2D_CLAMP_U) != 0, u);
    const int nv = spans(fminf(v[0].v, fminf(v[1].v, v[2].v)), fmaxf(v[0].v, fmaxf(v[1].v, v[2].v)), h,
                         t->margin, (g->tp[1] & P2D_CLAMP_V) != 0, r);
    for (int j = 0; j < nv; j++)
        for (int i = 0; i < nu; i++) {
            const uint32_t *s = t->bad;
            const size_t W = (size_t)w + 1;
            if (s[(r[j][1] + 1) * W + u[i][1] + 1] - s[r[j][0] * W + u[i][1] + 1] -
                s[(r[j][1] + 1) * W + u[i][0]] + s[r[j][0] * W + u[i][0]])
                return 0;
        }
    return 1;
}

static list2d *list_of(uint32_t fb, int make) {
    int free_slot = -1;
    for (int i = 0; i < MAX_FB; i++) {
        if (g_list[i].valid && g_list[i].fb == fb) return &g_list[i];
        if (free_slot < 0 && !g_list[i].valid) free_slot = i;
    }
    if (!make || free_slot < 0) return NULL;
    list2d *l = &g_list[free_slot];
    l->fb = fb; l->valid = 1; l->nv = l->nb = l->nxv = l->nix = l->nblk = 0;
    return l;
}

void pes6_p6vk2d_clear(uint32_t fb) {
    list2d *l = list_of(fb, 1);
    if (l) l->nv = l->nb = l->nxv = l->nix = l->nblk = 0;
}

void pes6_p6vk2d_reset(void) {
    for (int i = 0; i < MAX_FB; i++) g_list[i].valid = 0;
}

void pes6_p6vk2d_prim(uint32_t fb, const pes6_p6vk2d_state *st, const pes6_p6vk2d_vert *v, uint32_t nv) {
    list2d *l = list_of(fb, 1);
    if (!l || !nv) return;
    if (l->nv + nv > MAX_VERT) {
        static int told;
        if (!told++) fprintf(stderr, "[p6vk2d] lista llena (%u vertices)\n", l->nv);
        return;
    }
    if (l->nv + nv > l->capv) {
        const uint32_t cap = l->capv * 2 + nv + 4096;
        pes6_p6vk2d_vert *p = (pes6_p6vk2d_vert *)realloc(l->v, (size_t)cap * sizeof *p);
        if (!p) return;
        l->v = p; l->capv = cap;
    }
    if (l->nb >= l->capb) {
        const uint32_t cap = l->capb * 2 + 256;
        batch2d *p = (batch2d *)realloc(l->b, (size_t)cap * sizeof *p);
        if (!p) return;
        l->b = p; l->capb = cap;
    }
    memcpy(l->v + l->nv, v, (size_t)nv * sizeof *v);
    batch2d *b = l->nb ? &l->b[l->nb - 1] : NULL;
    if (b && !b->xf && !memcmp(&b->st, st, sizeof *st)) b->count += nv;
    else { b = &l->b[l->nb++]; b->st = *st; b->first = l->nv; b->count = nv; b->xf = 0; }
    l->nv += nv;
}

static int grow(void **p, uint32_t *cap, uint32_t need, size_t size) {
    if (need <= *cap) return 1;
    const uint32_t c = *cap * 2 + need + 1024;
    void *q = realloc(*p, (size_t)c * size);
    if (!q) return 0;
    *p = q; *cap = c;
    return 1;
}

int pes6_p6vk2d_hw_blend(void) {
    static int on = -1;
    if (on < 0) { const char *v = getenv("PES6_P6VK_HWBLEND"); on = !(v && *v == '0'); }
    return on;
}

void pes6_p6vk2d_prim_xf(uint32_t fb, const pes6_p6vk2d_state *st, const render_p2d_xvert *v, uint32_t nv,
                         const uint32_t *idx, uint32_t ni, const float *block) {
    list2d *l = list_of(fb, 1);
    if (!l || !nv || !ni) return;
    if (l->nxv + nv > P2D_MAXXV || l->nix + ni > P2D_MAXXI) {
        static int told;
        if (!told++) fprintf(stderr, "[p6vk2d] lista de geometria llena (%u vertices)\n", l->nxv);
        return;
    }
    if (!grow((void **)&l->xv, &l->capxv, l->nxv + nv, sizeof *l->xv) ||
        !grow((void **)&l->ix, &l->capix, l->nix + ni, sizeof *l->ix) ||
        !grow((void **)&l->b, &l->capb, l->nb + 1, sizeof *l->b)) return;
    const size_t bs = P2D_XF_FLOATS * sizeof(float);
    if (!l->nblk || memcmp(l->blk + (size_t)(l->nblk - 1) * P2D_XF_FLOATS, block, bs) != 0) {
        if (l->nblk >= P2D_MAXBLK || !grow((void **)&l->blk, &l->capblk, l->nblk + 1, bs)) return;
        memcpy(l->blk + (size_t)l->nblk++ * P2D_XF_FLOATS, block, bs);
    }
    batch2d *b = l->nb ? &l->b[l->nb - 1] : NULL;
    if (!(b && b->xf && b->block == l->nblk - 1 && !memcmp(&b->st, st, sizeof *st))) {
        b = &l->b[l->nb++];
        b->st = *st; b->xf = 1; b->block = l->nblk - 1;
        b->first = l->nix; b->count = 0; b->xfirst = l->nxv; b->xn = 0;
    }
    memcpy(l->xv + l->nxv, v, (size_t)nv * sizeof *v);
    for (uint32_t i = 0; i < ni; i++) l->ix[l->nix + i] = idx[i] + b->xn;
    l->nxv += nv; l->nix += ni;
    b->xn += nv; b->count += ni;
}

/* El shader lee texeles sueltos (texelFetch): filtro y repeticion los hace el, como el GE. */
static const render_texture *engine_tex(render_engine *e, uint64_t key) {
    tex2d *t = find_tex(key);
    if (!t) return NULL;
    if (!t->rt) {
        char err[256] = "";
        t->rt = render_texture_create_sampled(e, (const uint8_t *)t->px, t->w, t->h, 0, 1, 1, err, sizeof err);
        if (!t->rt) { static int told; if (told++ < 3) fprintf(stderr, "[p6vk2d] textura: %s\n", err); }
    }
    return t->rt;
}

typedef struct { float x0, y0, x1, y1; } box2d;

static box2d box_of(const pes6_p6vk2d_vert *v) {
    box2d b = { fminf(v[0].x, fminf(v[1].x, v[2].x)), fminf(v[0].y, fminf(v[1].y, v[2].y)),
                fmaxf(v[0].x, fmaxf(v[1].x, v[2].x)), fmaxf(v[0].y, fmaxf(v[1].y, v[2].y)) };
    return b;
}

/* Dos triangulos se pisan si ningun lado de ninguno los separa. Tocarse por un lado o un vertice no
 * cuenta: la regla de relleno da cada pixel a uno solo. */
static int separated(const pes6_p6vk2d_vert *a, const pes6_p6vk2d_vert *b) {
    for (int i = 0; i < 3; i++) {
        const float nx = a[(i + 1) % 3].y - a[i].y, ny = a[i].x - a[(i + 1) % 3].x;
        float lo_a = 1e30f, hi_a = -1e30f, lo_b = 1e30f, hi_b = -1e30f;
        for (int k = 0; k < 3; k++) {
            const float pa = a[k].x * nx + a[k].y * ny, pb = b[k].x * nx + b[k].y * ny;
            lo_a = fminf(lo_a, pa); hi_a = fmaxf(hi_a, pa); lo_b = fminf(lo_b, pb); hi_b = fmaxf(hi_b, pb);
        }
        const float eps = 1e-3f * (fabsf(nx) + fabsf(ny));
        if (hi_a <= lo_b + eps || hi_b <= lo_a + eps) return 1;
    }
    return 0;
}

/* Rejilla de los triangulos del lote en curso, para buscar solapes sin comparar con todos. */
#define CELL   16
#define GCOLS  (1024 / CELL)
#define GROWS  (272 / CELL + 1)
typedef struct { uint32_t tri, next; } node2d;
static int32_t g_head[GROWS][GCOLS];
static uint32_t g_gen[GROWS][GCOLS], g_cur_gen = 1;
static node2d *g_node;
static uint32_t g_nnode, g_capnode;

/* Caja de cada triangulo apuntado (se calcula una vez) y marca de la ultima consulta que lo probo
 * (un triangulo esta en varias celdas). Los muy grandes van aparte, sin repartir por celdas. */
#define BIG_CELLS 48
static box2d g_box[MAX_VERT / 3];
static uint32_t g_seen[MAX_VERT / 3], g_query;
static uint32_t g_big[256], g_nbig;

static void cell_range(box2d q, int *c0, int *c1, int *r0, int *r1) {
    *c0 = (int)fminf(fmaxf((q.x0 + 272.0f) / CELL, 0.0f), GCOLS - 1);
    *c1 = (int)fminf(fmaxf((q.x1 + 272.0f) / CELL, 0.0f), GCOLS - 1);
    *r0 = (int)fminf(fmaxf(q.y0 / CELL, 0.0f), GROWS - 1);
    *r1 = (int)fminf(fmaxf(q.y1 / CELL, 0.0f), GROWS - 1);
}

static void grid_reset(void) { g_cur_gen++; g_nnode = 0; g_nbig = 0; }

static int overlaps(const pes6_p6vk2d_vert *v, uint32_t tri, box2d q, uint32_t o) {
    const box2d p = g_box[o / 3];
    return q.x0 < p.x1 && q.x1 > p.x0 && q.y0 < p.y1 && q.y1 > p.y0 &&
           !separated(v + tri, v + o) && !separated(v + o, v + tri);
}

static int grid_hits(const pes6_p6vk2d_vert *v, uint32_t tri) {
    const box2d q = box_of(v + tri);
    int c0, c1, r0, r1;
    cell_range(q, &c0, &c1, &r0, &r1);
    g_query++;
    for (uint32_t i = 0; i < g_nbig; i++)
        if (overlaps(v, tri, q, g_big[i])) return 1;
    for (int r = r0; r <= r1; r++)
        for (int c = c0; c <= c1; c++) {
            if (g_gen[r][c] != g_cur_gen) continue;
            for (int32_t n = g_head[r][c]; n >= 0; n = (int32_t)g_node[n].next) {
                const uint32_t o = g_node[n].tri;
                if (g_seen[o / 3] == g_query) continue;
                g_seen[o / 3] = g_query;
                if (overlaps(v, tri, q, o)) return 1;
            }
        }
    return 0;
}

static void grid_add(const pes6_p6vk2d_vert *v, uint32_t tri) {
    int c0, c1, r0, r1;
    g_box[tri / 3] = box_of(v + tri);
    cell_range(g_box[tri / 3], &c0, &c1, &r0, &r1);
    if ((c1 - c0 + 1) * (r1 - r0 + 1) > BIG_CELLS && g_nbig < 256) { g_big[g_nbig++] = tri; return; }
    for (int r = r0; r <= r1; r++)
        for (int c = c0; c <= c1; c++) {
            if (g_nnode >= g_capnode) {
                const uint32_t cap = g_capnode * 2 + 8192;
                node2d *p = (node2d *)realloc(g_node, (size_t)cap * sizeof *p);
                if (!p) return;
                g_node = p; g_capnode = cap;
            }
            if (g_gen[r][c] != g_cur_gen) { g_gen[r][c] = g_cur_gen; g_head[r][c] = -1; }
            g_node[g_nnode] = (node2d){ tri, (uint32_t)g_head[r][c] };
            g_head[r][c] = (int32_t)g_nnode++;
        }
}

static render_p2d_batch *g_ob;
static uint32_t g_nob, g_capob;

static void push_batch(const render_p2d_batch *b) {
    if (g_nob >= g_capob) {
        const uint32_t cap = g_capob * 2 + 1024;
        render_p2d_batch *p = (render_p2d_batch *)realloc(g_ob, (size_t)cap * sizeof *p);
        if (!p) return;
        g_ob = p; g_capob = cap;
    }
    g_ob[g_nob++] = *b;
}

static uint32_t barriers(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < g_nob; i++) n += g_ob[i].barrier != 0;
    return n;
}

/* recorte en pixeles del objetivo (filas invertidas) */
static void scissor_of(const pes6_p6vk2d_state *st, float pad, float sx, float sy, int w, render_p2d_batch *o) {
    const int full = st->sx0 <= 0 && st->sx1 >= 479;
    int cx = full ? 0 : (int)(((float)st->sx0 + pad) * sx);
    const int cw = full ? w : (int)((float)(st->sx1 - st->sx0 + 1) * sx);
    int cy = (int)((float)(271 - st->sy1) * sy);
    const int ch = (int)((float)(st->sy1 - st->sy0 + 1) * sy);
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    o->sc_x = cx; o->sc_y = cy; o->sc_w = cw; o->sc_h = ch;
}

int pes6_p6vk2d_submit(render_engine *e, uint32_t fb, int wide, int keep, int match) {
    static render_p2d_vertex *ov;
    g_engine = e;
    list2d *l = list_of(fb, 0);
    const int slot = keep && l ? (int)(l - g_list) : -1;
    const float pad = (float)(wide - 480) / 2.0f, half = 240.0f + pad;
    if (!l || (!l->nv && !l->nix && !(keep && render_engine_p2d_ready(e, slot)))) {
        render_engine_set_p2d(e, NULL, 0, -1, 0.0f);
        return 0;
    }
    if (!ov && !(ov = (render_p2d_vertex *)malloc(sizeof *ov * MAX_VERT))) return 0;
    int w = 0, h = 0;
    render_engine_size(e, &w, &h);
    const float sx = (float)w / (float)wide, sy = (float)h / 272.0f;
    g_nob = 0;
    grid_reset();                        /* lo escrito desde la ultima barrera */
    static pes6_p6vk2d_vert *pos;        /* posiciones finales, para los solapes */
    if (!pos && !(pos = (pes6_p6vk2d_vert *)malloc(sizeof *pos * MAX_VERT))) return 0;
    int barrier = 0;
    /* En partido (match) la mezcla "alfa de la fuente" la hace la GPU: sin leer el destino ni
     * barreras. No es la cuenta exacta del GE (8 bits en vez de 16; aprobado 28/12/2026).
     * PES6_P6VK_HWBLEND=0 vuelve a la del GE. Los menus siguen con la del GE. */
    const int hw = pes6_p6vk2d_hw_blend() && match;
    int unknown = 0;                     /* la GPU transformo algo: no se sabe que pixeles escribio */
    int readers = 0;                     /* sin lectores no hace falta la rejilla */
    for (uint32_t i = 0; i < l->nb; i++) {
        const render_p2d_state *g = &l->b[i].st.gs;
        if ((g->blend || g->write_mask) && !(hw && g->blend && !g->write_mask && g->blend_eq == 0 &&
                                             g->blend_a == 2 && g->blend_b == 3)) readers = 1;
    }
    for (uint32_t i = 0; i < l->nb; i++) {
        const batch2d *b = &l->b[i];
        if (b->xf) {
            float *block = l->blk + (size_t)b->block * P2D_XF_FLOATS;
            block[P2D_XF_HALF] = (float)wide / 2.0f;
            const render_texture *t = NULL;
            if (b->st.tex_key && !(t = engine_tex(e, b->st.tex_key))) continue;
            render_p2d_batch o = { .count = b->count, .tex = t, .zfunc = b->st.zfunc, .zwrite = b->st.zwrite,
                                   .st = b->st.gs, .xv = l->xv + b->xfirst, .nxv = b->xn,
                                   .idx = l->ix + b->first, .block = block };
            scissor_of(&b->st, pad, sx, sy, w, &o);
            if (o.st.blend) { o.st.blend = 0; o.st.tp[1] |= P2D_HW_BLEND; }
            push_batch(&o);
            unknown = 1;
            continue;
        }
        const pes6_p6vk2d_vert *src = l->v + b->first;
        const uint32_t count = b->count - b->count % 3u;
        /* Pantalla ancha, igual que ge_vk.c (docs/31): el 2D de lado a lado se estira; el resto queda
         * en los 480 del centro. El 3D ya viene proyectado al ancho completo. */
        const int flat = pad > 0 && b->st.through;
        int whole = 0;
        if (flat) {
            float lo_all = 1e9f, hi_all = -1e9f, narrow = 1e9f;
            for (uint32_t t = 0; t + 2 < count; t += 3) {
                const box2d q = box_of(src + t);
                lo_all = fminf(lo_all, q.x0); hi_all = fmaxf(hi_all, q.x1); narrow = fminf(narrow, q.x1 - q.x0);
            }
            whole = lo_all <= 0.0f && hi_all >= 480.0f && narrow >= 32.0f;
        }
        for (uint32_t t = 0; t + 2 < count; t += 3) {
            const box2d q = box_of(src + t);
            const float k = flat && (whole || (q.x0 <= 0.0f && q.x1 >= 480.0f)) ? half / 240.0f : 1.0f;
            for (int m = 0; m < 3; m++) {
                const pes6_p6vk2d_vert *s = &src[t + m];
                render_p2d_vertex *o = &ov[b->first + t + m];
                o->x = (s->x - 240.0f) * k / half;
                o->y = 1.0f - s->y / 136.0f;     /* el objetivo se lee de abajo arriba */
                o->z = 1.0f - s->z / 65535.0f;
                o->w = s->iw > 0.0f ? 1.0f / s->iw : 1.0f;
                o->u = s->u; o->v = s->v; o->fog = s->fog; o->col = s->col;
                pos[b->first + t + m] = *s;
                pos[b->first + t + m].x = (s->x - 240.0f) * k + 240.0f;
            }
        }
        const render_texture *tex = NULL;
        if (b->st.tex_key && !(tex = engine_tex(e, b->st.tex_key))) continue;
        render_p2d_batch o = { .verts = ov + b->first, .count = count, .tex = tex, .zfunc = b->st.zfunc,
                               .zwrite = b->st.zwrite, .st = b->st.gs };
        scissor_of(&b->st, pad, sx, sy, w, &o);
        /* Leen el destino la mezcla y la mascara. Un triangulo con mezcla "alfa de la fuente" y alfa
         * 255 no depende de el: sale como opaco (solo RGB). El resto necesita barrera si pisa algo
         * escrito desde la anterior (no hay acceso en orden de rasterizado en Vulkan 1.1). */
        const render_p2d_state *g = &b->st.gs;
        const int std = g->blend && !g->write_mask && g->blend_eq == 0 && g->blend_a == 2 && g->blend_b == 3;
        const int fixed = hw && std;
        const int reads = !fixed && (g->blend || g->write_mask);
        const int can = std && !fixed;
        if (fixed) { o.st.blend = 0; o.st.tp[1] |= P2D_HW_BLEND; }
        tex2d *tx = can && b->st.tex_key ? find_tex(b->st.tex_key) : NULL;
        render_p2d_batch opaque = o;
        opaque.st.blend = 0;
        if (g->fmt != 0) opaque.st.tp[1] |= P2D_KEEP_ALPHA;
        uint32_t start = 0;
        int solid = 0;
        if (reads && unknown && count) { barrier = 1; grid_reset(); unknown = 0; }
        for (uint32_t t = 0; t + 2 < count; t += 3) {
            const int is_solid = can && tri_opaque(g, tx, src + t);
            const int hit = reads && !is_solid && grid_hits(pos, b->first + t);
            if (t && (is_solid != solid || hit)) {
                render_p2d_batch d = solid ? opaque : o;
                d.verts = ov + b->first + start; d.count = t - start; d.barrier = barrier;
                push_batch(&d);
                start = t; barrier = 0;
            }
            if (hit) { barrier = 1; grid_reset(); }
            solid = is_solid;
            if (readers) grid_add(pos, b->first + t);
        }
        if (count > start) {
            render_p2d_batch d = solid ? opaque : o;
            d.verts = ov + b->first + start; d.count = count - start; d.barrier = barrier;
            push_batch(&d);
            barrier = 0;
        }
    }
    { static int log_on = -1, n;
      if (log_on < 0) log_on = getenv("PES6_P6VK_LOG") != NULL;
      if (log_on && n++ % 60 == 0) fprintf(stderr, "[p6vk2d] %u triangulos, %u lotes, %u dibujos, %u barreras, %d texturas\n",
                                          (l->nv + l->nix) / 3, l->nb, g_nob, barriers(), g_ntex); }
    render_engine_set_p2d(e, g_ob, g_nob, slot, pad);
    if (keep) l->nv = l->nb = l->nxv = l->nix = l->nblk = 0;         /* ya esta en el framebuffer guardado */
    return 1;
}

void pes6_p6vk2d_release(render_engine *e) {
    g_engine = e;
    for (int i = 0; i < g_ntex; i++) drop_tex(&g_tex[i]);
    g_ntex = 0;
    pes6_p6vk2d_reset();
}
