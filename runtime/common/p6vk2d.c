/* PES6PORT — capa 2D de P6VK (p6vk2d.h). Solo admite el estado que ge.c ha comprobado
 * (modulate con alfa de textura, source-over, ztest ALWAYS); el resto lo informa ge.c. */
#include "p6vk2d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TEX   512
#define MAX_FB    4
#define MAX_BATCH 1024
#define MAX_VERT  65536

typedef struct { uint64_t key; uint32_t *px; int w, h; render_texture *rt[8]; uint64_t used; } tex2d;
typedef struct { pes6_p6vk2d_state st; uint32_t first, count; } batch2d;
typedef struct {
    uint32_t fb;
    int valid;
    int full, bad;      /* empezo con borrado de color / algo que la capa no sabe dibujar */
    uint32_t nv, nb;
    pes6_p6vk2d_vert v[MAX_VERT];
    batch2d b[MAX_BATCH];
} list2d;

static tex2d g_tex[MAX_TEX];
static int g_ntex;
static list2d *g_list[MAX_FB];
static uint64_t g_tick;
static render_engine *g_engine;          /* el motor dueno de las rt[] */

static tex2d *find_tex(uint64_t key) {
    for (int i = 0; i < g_ntex; i++) if (g_tex[i].key == key) return &g_tex[i];
    return NULL;
}

static void drop_tex(tex2d *t) {
    for (int k = 0; k < 8; k++) if (t->rt[k]) { render_texture_destroy(g_engine, t->rt[k]); t->rt[k] = NULL; }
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
}

static list2d *list_of(uint32_t fb, int make) {
    int free_slot = -1;
    for (int i = 0; i < MAX_FB; i++) {
        if (g_list[i] && g_list[i]->valid && g_list[i]->fb == fb) return g_list[i];
        if (free_slot < 0 && (!g_list[i] || !g_list[i]->valid)) free_slot = i;
    }
    if (!make || free_slot < 0) return NULL;
    if (!g_list[free_slot]) g_list[free_slot] = (list2d *)malloc(sizeof(list2d));
    list2d *l = g_list[free_slot];
    if (!l) return NULL;
    l->fb = fb; l->valid = 1; l->nv = l->nb = 0; l->full = l->bad = 0;
    return l;
}

void pes6_p6vk2d_clear(uint32_t fb) {
    list2d *l = list_of(fb, 1);
    if (l) { l->nv = l->nb = 0; l->full = 1; l->bad = 0; }
}

void pes6_p6vk2d_bad(uint32_t fb) {
    list2d *l = list_of(fb, 1);
    if (l) l->bad = 1;
}

int pes6_p6vk2d_complete(uint32_t fb) {
    const list2d *l = list_of(fb, 0);
    return l && l->full && !l->bad && l->nv > 6;   /* algo mas que el fondo del borrado */
}

void pes6_p6vk2d_prim(uint32_t fb, const pes6_p6vk2d_state *st, const pes6_p6vk2d_vert *v, uint32_t nv) {
    list2d *l = list_of(fb, 1);
    if (!l || !nv) return;
    if (l->nv + nv > MAX_VERT || l->nb >= MAX_BATCH) {
        static int told;
        if (!told++) fprintf(stderr, "[p6vk2d] lista 2D llena (%u vertices, %u lotes)\n", l->nv, l->nb);
        l->bad = 1;
        return;
    }
    memcpy(l->v + l->nv, v, (size_t)nv * sizeof *v);
    batch2d *b = l->nb ? &l->b[l->nb - 1] : NULL;
    if (b && !memcmp(&b->st, st, sizeof *st)) b->count += nv;
    else { b = &l->b[l->nb++]; b->st = *st; b->first = l->nv; b->count = nv; }
    l->nv += nv;
}

static const render_texture *engine_tex(render_engine *e, const pes6_p6vk2d_state *st) {
    tex2d *t = st->tex_key ? find_tex(st->tex_key) : NULL;
    if (!t) return NULL;
    const int k = (st->linear ? 1 : 0) | (st->clamp_u ? 2 : 0) | (st->clamp_v ? 4 : 0);
    if (!t->rt[k]) {
        char err[256] = "";
        t->rt[k] = render_texture_create_sampled(e, (const uint8_t *)t->px, t->w, t->h,
                                                 st->linear, st->clamp_u, st->clamp_v, err, sizeof err);
        if (!t->rt[k]) { static int told; if (told++ < 3) fprintf(stderr, "[p6vk2d] textura: %s\n", err); }
    }
    return t->rt[k];
}

int pes6_p6vk2d_submit(render_engine *e, uint32_t fb, int wide) {
    static render_overlay_batch ob[MAX_BATCH];
    static render_overlay_vertex *ov;
    g_engine = e;
    list2d *l = list_of(fb, 0);
    if (!l || !l->nv) { render_engine_set_top(e, NULL, 0, NULL); return 0; }
    if (!ov && !(ov = (render_overlay_vertex *)malloc(sizeof *ov * MAX_VERT))) return 0;
    const float pad = (float)(wide - 480) / 2.0f, half = 240.0f + pad;
    uint32_t nb = 0;
    for (uint32_t i = 0; i < l->nb; i++) {
        const batch2d *b = &l->b[i];
        const pes6_p6vk2d_vert *src = l->v + b->first;
        /* Pantalla ancha, igual que ge_vk.c (docs/31): el 2D de lado a lado se estira; el resto
         * queda en los 480 del centro. */
        int whole = 0;
        if (pad > 0) {
            float lo_all = 1e9f, hi_all = -1e9f, narrow = 1e9f;
            for (uint32_t t = 0; t + 2 < b->count; t += 3) {
                const float lo = fminf(src[t].x, fminf(src[t + 1].x, src[t + 2].x));
                const float hi = fmaxf(src[t].x, fmaxf(src[t + 1].x, src[t + 2].x));
                lo_all = fminf(lo_all, lo); hi_all = fmaxf(hi_all, hi); narrow = fminf(narrow, hi - lo);
            }
            whole = lo_all <= 0.0f && hi_all >= 480.0f && narrow >= 32.0f;
        }
        for (uint32_t t = 0; t + 2 < b->count; t += 3) {
            const float lo = fminf(src[t].x, fminf(src[t + 1].x, src[t + 2].x));
            const float hi = fmaxf(src[t].x, fmaxf(src[t + 1].x, src[t + 2].x));
            const float k = pad > 0 && (whole || (lo <= 0.0f && hi >= 480.0f)) ? half / 240.0f : 1.0f;
            for (int m = 0; m < 3; m++) {
                const pes6_p6vk2d_vert *s = &src[t + m];
                render_overlay_vertex *o = &ov[b->first + t + m];
                o->x = (s->x - 240.0f) * k / half;
                o->y = 1.0f - s->y / 136.0f;     /* el objetivo se lee de abajo arriba */
                o->z = b->st.depth ? 1.0f - s->z / 65535.0f : 0.0f; o->u = s->u; o->v = s->v;
                o->r = (float)(s->col & 0xFF) / 255.0f;
                o->g = (float)((s->col >> 8) & 0xFF) / 255.0f;
                o->b = (float)((s->col >> 16) & 0xFF) / 255.0f;
                o->a = (float)(s->col >> 24) / 255.0f;
            }
        }
        render_overlay_batch *d = &ob[nb];
        memset(d, 0, sizeof *d);
        d->verts = ov + b->first;
        d->depth_test = b->st.depth ? 2 : 0;
        d->count = b->count - b->count % 3u;
        if (b->st.tex_key && !(d->tex = engine_tex(e, &b->st))) continue;
        /* recorte en pixeles del objetivo (filas invertidas) */
        int w = 0, h = 0;
        render_engine_size(e, &w, &h);
        const float sx = (float)w / (float)wide, sy = (float)h / 272.0f;
        const int full = b->st.sx0 <= 0 && b->st.sx1 >= 479;
        d->scissor = 1;
        d->sc_x = full ? 0 : (int)(((float)b->st.sx0 + pad) * sx);
        d->sc_w = full ? w : (int)((float)(b->st.sx1 - b->st.sx0 + 1) * sx);
        d->sc_y = (int)((float)(271 - b->st.sy1) * sy);
        d->sc_h = (int)((float)(b->st.sy1 - b->st.sy0 + 1) * sy);
        if (d->sc_w < 0) d->sc_w = 0;
        if (d->sc_h < 0) d->sc_h = 0;
        if (d->sc_x < 0) d->sc_x = 0;
        if (d->sc_y < 0) d->sc_y = 0;
        nb++;
    }
    static const float ident[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };
    render_engine_set_top(e, ob, nb, ident);
    return (int)nb;
}

void pes6_p6vk2d_release(render_engine *e) {
    g_engine = e;
    for (int i = 0; i < g_ntex; i++)
        for (int k = 0; k < 8; k++)
            if (g_tex[i].rt[k]) { render_texture_destroy(e, g_tex[i].rt[k]); g_tex[i].rt[k] = NULL; }
    g_engine = NULL;
}
