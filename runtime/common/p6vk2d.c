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

typedef struct { uint64_t key; uint32_t *px; int w, h, opaque; render_texture *rt; uint64_t used; } tex2d;
typedef struct { pes6_p6vk2d_state st; uint32_t first, count; } batch2d;
typedef struct {
    uint32_t fb;
    int valid;
    uint32_t nv, nb, capv, capb;
    pes6_p6vk2d_vert *v;
    batch2d *b;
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

static list2d *list_of(uint32_t fb, int make) {
    int free_slot = -1;
    for (int i = 0; i < MAX_FB; i++) {
        if (g_list[i].valid && g_list[i].fb == fb) return &g_list[i];
        if (free_slot < 0 && !g_list[i].valid) free_slot = i;
    }
    if (!make || free_slot < 0) return NULL;
    list2d *l = &g_list[free_slot];
    l->fb = fb; l->valid = 1; l->nv = l->nb = 0;
    return l;
}

void pes6_p6vk2d_clear(uint32_t fb) {
    list2d *l = list_of(fb, 1);
    if (l) l->nv = l->nb = 0;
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
    if (b && !memcmp(&b->st, st, sizeof *st)) b->count += nv;
    else { b = &l->b[l->nb++]; b->st = *st; b->first = l->nv; b->count = nv; }
    l->nv += nv;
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

static void cell_range(box2d q, int *c0, int *c1, int *r0, int *r1) {
    *c0 = (int)fminf(fmaxf((q.x0 + 272.0f) / CELL, 0.0f), GCOLS - 1);
    *c1 = (int)fminf(fmaxf((q.x1 + 272.0f) / CELL, 0.0f), GCOLS - 1);
    *r0 = (int)fminf(fmaxf(q.y0 / CELL, 0.0f), GROWS - 1);
    *r1 = (int)fminf(fmaxf(q.y1 / CELL, 0.0f), GROWS - 1);
}

static void grid_reset(void) { g_cur_gen++; g_nnode = 0; }

static int grid_hits(const pes6_p6vk2d_vert *v, uint32_t tri) {
    const box2d q = box_of(v + tri);
    int c0, c1, r0, r1;
    cell_range(q, &c0, &c1, &r0, &r1);
    for (int r = r0; r <= r1; r++)
        for (int c = c0; c <= c1; c++) {
            if (g_gen[r][c] != g_cur_gen) continue;
            for (int32_t n = g_head[r][c]; n >= 0; n = (int32_t)g_node[n].next) {
                const uint32_t o = g_node[n].tri;
                const box2d p = box_of(v + o);
                if (q.x0 < p.x1 && q.x1 > p.x0 && q.y0 < p.y1 && q.y1 > p.y0 &&
                    !separated(v + tri, v + o) && !separated(v + o, v + tri))
                    return 1;
            }
        }
    return 0;
}

static void grid_add(const pes6_p6vk2d_vert *v, uint32_t tri) {
    int c0, c1, r0, r1;
    cell_range(box_of(v + tri), &c0, &c1, &r0, &r1);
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

int pes6_p6vk2d_submit(render_engine *e, uint32_t fb, int wide, int keep) {
    static render_p2d_vertex *ov;
    g_engine = e;
    list2d *l = list_of(fb, 0);
    const int slot = keep && l ? (int)(l - g_list) : -1;
    const float pad = (float)(wide - 480) / 2.0f, half = 240.0f + pad;
    if (!l || (!l->nv && !(keep && render_engine_p2d_ready(e, slot)))) {
        render_engine_set_p2d(e, NULL, 0, -1, 0.0f);
        return 0;
    }
    if (!ov && !(ov = (render_p2d_vertex *)malloc(sizeof *ov * MAX_VERT))) return 0;
    int w = 0, h = 0;
    render_engine_size(e, &w, &h);
    const float sx = (float)w / (float)wide, sy = (float)h / 272.0f;
    g_nob = 0;
    for (uint32_t i = 0; i < l->nb; i++) {
        const batch2d *b = &l->b[i];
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
            }
        }
        const render_texture *tex = NULL;
        if (b->st.tex_key && !(tex = engine_tex(e, b->st.tex_key))) continue;
        /* recorte en pixeles del objetivo (filas invertidas) */
        const int full = b->st.sx0 <= 0 && b->st.sx1 >= 479;
        int cx = full ? 0 : (int)(((float)b->st.sx0 + pad) * sx);
        int cw = full ? w : (int)((float)(b->st.sx1 - b->st.sx0 + 1) * sx);
        int cy = (int)((float)(271 - b->st.sy1) * sy);
        int ch = (int)((float)(b->st.sy1 - b->st.sy0 + 1) * sy);
        if (cx < 0) cx = 0;
        if (cy < 0) cy = 0;
        render_p2d_batch o = { .verts = ov + b->first, .count = count, .tex = tex, .zfunc = b->st.zfunc,
                               .zwrite = b->st.zwrite, .sc_x = cx, .sc_y = cy, .sc_w = cw, .sc_h = ch,
                               .st = b->st.gs };
        /* Los que leen el destino (mezcla, mascara) no pueden juntar triangulos que se pisen. */
        if (render_engine_p2d_ordered(e) || (!b->st.gs.blend && !b->st.gs.write_mask)) { push_batch(&o); continue; }
        uint32_t start = 0;
        grid_reset();
        for (uint32_t t = 0; t + 2 < count; t += 3) {
            if (grid_hits(src, t)) {
                o.verts = ov + b->first + start; o.count = t - start;
                push_batch(&o);
                start = t;
                grid_reset();
            }
            grid_add(src, t);
        }
        if (count > start) { o.verts = ov + b->first + start; o.count = count - start; push_batch(&o); }
    }
    { static int log_on = -1, n;
      if (log_on < 0) log_on = getenv("PES6_P6VK_LOG") != NULL;
      if (log_on && n++ % 60 == 0) fprintf(stderr, "[p6vk2d] %u triangulos, %u lotes, %u dibujos, %d texturas\n",
                                          l->nv / 3, l->nb, g_nob, g_ntex); }
    render_engine_set_p2d(e, g_ob, g_nob, slot, pad);
    if (keep) l->nv = l->nb = 0;         /* ya esta en el framebuffer guardado */
    return 1;
}

void pes6_p6vk2d_release(render_engine *e) {
    g_engine = e;
    for (int i = 0; i < g_ntex; i++) drop_tex(&g_tex[i]);
    g_ntex = 0;
    pes6_p6vk2d_reset();
}
