/* PES6PORT — puente estado del partido -> motor gráfico propio (ver render_bridge.h). */
#include "render_bridge.h"

#include "assets.h"
#include "p6mesh.h"
#include "pes6_game.h"
#include "ps2vis.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BRIDGE_MAX_RIGS 64
#define BRIDGE_MAX_INST 512
#define BRIDGE_MAX_STAD 384
#define BRIDGE_MAX_BTEX 512
#define BRIDGE_MAX_TEX 256

typedef struct {
    uint32_t node;
    float t1[19 * 16];
    uint64_t stamp;
} bridge_rig;

typedef struct {
    render_mesh *mesh;
    uint32_t tex_hash;
    const uint32_t *px;
    int tw, th;
} bridge_stad;

typedef struct {
    render_mesh *mesh;
    int model;
    uint64_t cats;
    uint32_t node;
    uint32_t tex_gen;
    int textured;
} bridge_body;

typedef struct {
    int used;
    uint64_t key;
    uint32_t *px;
    int w, h;
    uint64_t stamp;
} bridge_tex;

typedef struct {
    int used;
    int db_id, node, tex;
    float su, sv, ou, ov;
    uint8_t blend, blend_a, blend_b, blend_eq, atest, atest_ref;
    uint64_t stamp;
} bridge_btex;

struct pes6_render_bridge {
    render_engine *e;
    char root[1024];
    int stadium, variant;
    int stad_dirty;
    uint64_t stad_uid0;
    uint8_t stad_hidden[BRIDGE_MAX_STAD];
    int body_model;
    char ball_path[1024], ball_loaded[1024];
    render_mesh *ball;
    float ball_model[16];
    int ball_model_ok, ball_captured;
    float view[16], proj[16];
    int view_ok;
    bridge_stad stad[BRIDGE_MAX_STAD];
    int nstad;
    bridge_body body[PES6_CHARAS];
    bridge_tex btex_mem[BRIDGE_MAX_TEX];
    bridge_btex btex[BRIDGE_MAX_BTEX];
    uint32_t btex_gen;
    uint64_t btex_clock;
    bridge_rig rig[BRIDGE_MAX_RIGS];
    int nrig;
    uint64_t rig_clock;
    pes6_render_bridge_stats st;
};

extern int pes6_p6mbody_player_model(int db_id) __attribute__((weak));
extern uint64_t pes6_p6mbody_player_bits(int db_id) __attribute__((weak));
extern const char *pes6_balls_p6m_path(void) __attribute__((weak));
static pes6_render_bridge *g_active;

static int fin4(const float *m, int n, float lim) {
    for (int i = 0; i < n; i++) if (!isfinite(m[i]) || fabsf(m[i]) > lim) return 0;
    return 1;
}

static int mat_ok(const float m[16]) {
    if (!fin4(m, 16, 1e6f)) return 0;
    float s = 0.0f;
    for (int i = 0; i < 16; i++) s += fabsf(m[i]);
    return s > 0.5f;
}

static void mat4_id(float m[16]) {
    memset(m, 0, 64);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void mat4_mul(float out[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}

/* Inversa de una matriz afin 4x4 column-major (vista del juego): rotacion 3x3 inversa y
 * traslacion -R^-1 * t. */
static int mat4_affine_inv(float out[16], const float m[16]) {
    const float a = m[0], b = m[4], c = m[8];
    const float d = m[1], e = m[5], f = m[9];
    const float g = m[2], h = m[6], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(fabsf(det) > 1e-12f)) return -1;
    const float id = 1.0f / det;
    const float r00 = (e * i - f * h) * id, r01 = (c * h - b * i) * id, r02 = (b * f - c * e) * id;
    const float r10 = (f * g - d * i) * id, r11 = (a * i - c * g) * id, r12 = (c * d - a * f) * id;
    const float r20 = (d * h - e * g) * id, r21 = (b * g - a * h) * id, r22 = (a * e - b * d) * id;
    const float tx = m[12], ty = m[13], tz = m[14];
    memset(out, 0, 64);
    out[0] = r00; out[1] = r10; out[2] = r20;
    out[4] = r01; out[5] = r11; out[6] = r21;
    out[8] = r02; out[9] = r12; out[10] = r22;
    out[12] = -(r00 * tx + r01 * ty + r02 * tz);
    out[13] = -(r10 * tx + r11 * ty + r12 * tz);
    out[14] = -(r20 * tx + r21 * ty + r22 * tz);
    out[15] = 1.0f;
    return 0;
}

static bridge_rig *rig_find(pes6_render_bridge *b, uint32_t node) {
    for (int i = 0; i < b->nrig; i++) if (b->rig[i].node == node) return &b->rig[i];
    return NULL;
}

void pes6_render_bridge_capture_model(pes6_render_bridge *b, uint32_t node, const float t1[19 * 16]) {
    if (!b || !node || !t1) return;
    if (!fin4(t1, 19 * 16, 1e7f)) return;
    bridge_rig *r = rig_find(b, node);
    if (!r) {
        if (b->nrig >= BRIDGE_MAX_RIGS) {
            int old = 0;
            for (int i = 1; i < b->nrig; i++) if (b->rig[i].stamp < b->rig[old].stamp) old = i;
            r = &b->rig[old];
        } else {
            r = &b->rig[b->nrig++];
        }
        r->node = node;
    }
    memcpy(r->t1, t1, 19 * 16 * sizeof(float));
    r->stamp = ++b->rig_clock;
}

static bridge_btex *btex_find(pes6_render_bridge *b, int db_id, int node) {
    for (int i = 0; i < BRIDGE_MAX_BTEX; i++)
        if (b->btex[i].used && b->btex[i].db_id == db_id && b->btex[i].node == node) return &b->btex[i];
    return NULL;
}

static int btex_has_player(const pes6_render_bridge *b, int db_id) {
    if (db_id <= 0) return 0;
    for (int i = 0; i < BRIDGE_MAX_BTEX; i++)
        if (b->btex[i].used && b->btex[i].db_id == db_id) return 1;
    return 0;
}

static bridge_tex *tex_for_key(pes6_render_bridge *b, uint64_t key, const uint32_t *abgr, int w, int h) {
    int free_i = -1, lru_i = -1;
    for (int i = 0; i < BRIDGE_MAX_TEX; i++) {
        bridge_tex *t = &b->btex_mem[i];
        if (!t->used) { if (free_i < 0) free_i = i; continue; }
        if (t->key == key && t->w == w && t->h == h) { t->stamp = ++b->btex_clock; return t; }
        if (lru_i < 0 || t->stamp < b->btex_mem[lru_i].stamp) lru_i = i;
    }
    const int pick = free_i >= 0 ? free_i : lru_i;
    if (pick < 0) return NULL;
    for (int i = 0; i < BRIDGE_MAX_BTEX; i++)
        if (b->btex[i].used && b->btex[i].tex == pick) {
            b->btex[i].used = 0;
            b->btex_gen++;
        }
    bridge_tex *victim = &b->btex_mem[pick];
    const size_t n = (size_t)w * (size_t)h;
    uint32_t *copy = (uint32_t *)malloc(n * sizeof(uint32_t));
    if (!copy) return NULL;
    memcpy(copy, abgr, n * sizeof(uint32_t));
    free(victim->px);
    victim->used = 1; victim->key = key; victim->px = copy; victim->w = w; victim->h = h;
    victim->stamp = ++b->btex_clock;
    return victim;
}

void pes6_render_bridge_capture_body(int db_id, int node, uint64_t tex_key,
                                     const uint32_t *abgr, int w, int h,
                                     float su, float sv, float ou, float ov,
                                     int blend, int blend_a, int blend_b, int blend_eq,
                                     int atest, int atest_ref) {
    pes6_render_bridge *b = g_active;
    if (!b || db_id <= 0 || node <= 0 || !abgr || w <= 0 || h <= 0) return;
    int tex_id = -1;
    for (int i = 0; i < BRIDGE_MAX_TEX; i++)
        if (b->btex_mem[i].used && b->btex_mem[i].key == tex_key &&
            b->btex_mem[i].w == w && b->btex_mem[i].h == h) { tex_id = i; b->btex_mem[i].stamp = ++b->btex_clock; break; }
    if (tex_id < 0) {
        bridge_tex *t = tex_for_key(b, tex_key, abgr, w, h);
        if (!t) return;
        tex_id = (int)(t - b->btex_mem);
    }
    bridge_btex *e = btex_find(b, db_id, node);
    if (!e) {
        bridge_btex *old = NULL;
        for (int i = 0; i < BRIDGE_MAX_BTEX; i++) {
            if (!b->btex[i].used) { e = &b->btex[i]; break; }
            if (!old || b->btex[i].stamp < old->stamp) old = &b->btex[i];
        }
        if (!e) e = old;
        if (!e) return;
        memset(e, 0, sizeof *e);
        e->used = 1; e->db_id = db_id; e->node = node; e->tex = tex_id;
        e->su = su; e->sv = sv; e->ou = ou; e->ov = ov;
        e->blend = (uint8_t)(blend != 0); e->blend_a = (uint8_t)blend_a; e->blend_b = (uint8_t)blend_b;
        e->blend_eq = (uint8_t)blend_eq; e->atest = (uint8_t)(atest != 0); e->atest_ref = (uint8_t)atest_ref;
        e->stamp = ++b->btex_clock;
        b->btex_gen++;
        return;
    }
    const int changed = e->tex != tex_id || e->su != su || e->sv != sv || e->ou != ou || e->ov != ov ||
                        e->blend != (blend != 0) || e->blend_a != (uint8_t)blend_a || e->blend_b != (uint8_t)blend_b ||
                        e->blend_eq != (uint8_t)blend_eq || e->atest != (atest != 0) || e->atest_ref != (uint8_t)atest_ref;
    e->tex = tex_id;
    e->su = su; e->sv = sv; e->ou = ou; e->ov = ov;
    e->blend = (uint8_t)(blend != 0); e->blend_a = (uint8_t)blend_a; e->blend_b = (uint8_t)blend_b;
    e->blend_eq = (uint8_t)blend_eq; e->atest = (uint8_t)(atest != 0); e->atest_ref = (uint8_t)atest_ref;
    e->stamp = ++b->btex_clock;
    if (changed) b->btex_gen++;
}

void pes6_render_bridge_capture_active(uint32_t node, const float t1[19 * 16]) {
    if (g_active) pes6_render_bridge_capture_model(g_active, node, t1);
}

void pes6_render_bridge_capture_view(pes6_render_bridge *b, const float view[16]) {
    if (!b || !view || !mat_ok(view)) return;
    memcpy(b->view, view, sizeof b->view);
    b->view_ok = 1;
}

void pes6_render_bridge_capture_active_view(const float view[16]) {
    if (g_active) pes6_render_bridge_capture_view(g_active, view);
}

void pes6_render_bridge_capture_ball(pes6_render_bridge *b, const float model[16]) {
    if (!b || !model || !mat_ok(model)) return;
    memcpy(b->ball_model, model, sizeof b->ball_model);
    b->ball_model_ok = 1;
    b->ball_captured = 1;
}

void pes6_render_bridge_capture_ball_active(const float model[16]) {
    if (g_active) pes6_render_bridge_capture_ball(g_active, model);
}

void pes6_render_bridge_set_ball_p6m(pes6_render_bridge *b, const char *path) {
    if (!b) return;
    snprintf(b->ball_path, sizeof b->ball_path, "%s", path && *path ? path : "");
    render_mesh_destroy(b->e, b->ball);
    b->ball = NULL;
    b->ball_loaded[0] = 0;
}

static void stad_clear(pes6_render_bridge *b) {
    for (int i = 0; i < b->nstad; i++) {
        render_mesh_destroy(b->e, b->stad[i].mesh);
        b->stad[i].mesh = NULL;
    }
    b->nstad = 0;
}

static void body_clear(pes6_render_bridge *b) {
    for (int i = 0; i < PES6_CHARAS; i++) {
        render_mesh_destroy(b->e, b->body[i].mesh);
        memset(&b->body[i], 0, sizeof b->body[i]);
        b->body[i].model = -1;
    }
}

pes6_render_bridge *pes6_render_bridge_create(render_engine *e, const char *root, char *err, size_t errlen) {
    if (!e) { if (err && errlen) snprintf(err, errlen, "render_bridge: sin motor"); return NULL; }
    pes6_render_bridge *b = (pes6_render_bridge *)calloc(1, sizeof *b);
    if (!b) { if (err && errlen) snprintf(err, errlen, "render_bridge: sin memoria"); return NULL; }
    b->e = e;
    snprintf(b->root, sizeof b->root, "%s", root && *root ? root : ".");
    b->stadium = -1; b->variant = 0; b->body_model = -1; b->stad_dirty = 1;
    for (int i = 0; i < PES6_CHARAS; i++) b->body[i].model = -1;
    mat4_id(b->view);
    mat4_id(b->ball_model);
    pes6_assets_init(b->root);
    g_active = b;
    return b;
}

void pes6_render_bridge_destroy(pes6_render_bridge *b) {
    if (!b) return;
    stad_clear(b);
    body_clear(b);
    render_mesh_destroy(b->e, b->ball);
    b->ball = NULL;
    if (g_active == b) g_active = NULL;
    free(b);
}

int pes6_render_bridge_set_stadium(pes6_render_bridge *b, int stadium, int variant) {
    if (!b) return -1;
    if (stadium != b->stadium || variant != b->variant) {
        stad_clear(b);
        b->stadium = stadium;
        b->variant = variant < 0 ? 0 : variant > 5 ? 0 : variant;
        b->stad_dirty = 1;
        pes6_p6mesh_select(stadium);
    }
    return 0;
}

void pes6_render_bridge_set_body_model(pes6_render_bridge *b, int model) {
    if (b) b->body_model = model < 0 || model > 148 ? -1 : model;
}

/* Categorias visibles del cuerpo segun el estado de aspecto del chara (ps2vis.c) y, si
 * p6mbody.c ya dibujo al jugador, sus bits con camisa viva; mas manos propias, guante y tacos. */
static uint64_t chara_cats(const pes6_chara *c, const uint8_t *o, const uint8_t *p) {
    uint64_t bits = 0;
    if (pes6_p6mbody_player_bits) {
        const pes6_sheet *s = pes6_chara_sheet(c);
        if (s) bits = pes6_p6mbody_player_bits((int)s->db_id);
    }
    if (!bits) {
        if (!o || !p) return ~0ull;
        bits = pes6_ps2vis(o, p);
    }
    bits |= (1ull << 2) | (1ull << 42);                  /* BARE_HAND_CATS */
    bits |= (1ull << 1) | (1ull << 53);                  /* GLOVE_CATS */
    bits |= 1ull << 52;                                  /* tacos: PES6_STUDS por defecto 4 */
    return bits;
}

static uint32_t bgr_to_rgba(const uint32_t *abgr, int w, int h, uint8_t **out) {
    const size_t n = (size_t)w * (size_t)h;
    uint8_t *px = (uint8_t *)malloc(n * 4u);
    if (!px) return 0;
    for (size_t i = 0; i < n; i++) {
        const uint32_t c = abgr[i];
        px[4u * i + 0] = (uint8_t)(c & 0xFFu);
        px[4u * i + 1] = (uint8_t)((c >> 8) & 0xFFu);
        px[4u * i + 2] = (uint8_t)((c >> 16) & 0xFFu);
        px[4u * i + 3] = (uint8_t)((c >> 24) & 0xFFu);
    }
    *out = px;
    return 1;
}

/* Crea la malla P6M del cuerpo con una textura/material por grupo de nodos capturados del GE. */
static render_mesh *body_from_captures(pes6_render_bridge *b, int db_id, const char *path,
                                       uint64_t cats, char *err, size_t errlen) {
    p6m_model M;
    char e0[256] = "";
    if (p6m_file_load(path, &M, e0, sizeof e0) != 0) {
        if (err && errlen) snprintf(err, errlen, "render_bridge: cuerpo %s: %s", path, e0);
        return NULL;
    }
    if (!M.nv || !M.nt || !M.sec || !M.nsec || !M.mats) { p6m_model_free(&M); return NULL; }
    typedef struct { int node, tex; float su, sv, ou, ov; uint8_t blend, blend_a, blend_b, blend_eq, atest, atest_ref; } bgrp;
    bgrp grp[64];
    int ngrp = 0;
    int bnode[BRIDGE_MAX_BTEX], bmat[BRIDGE_MAX_BTEX], nb = 0;
    const int maxg = (int)(sizeof grp / sizeof grp[0]);
    for (int i = 0; i < BRIDGE_MAX_BTEX; i++) {
        const bridge_btex *e = &b->btex[i];
        if (!e->used || e->db_id != db_id || !e->node) continue;
        int g = 0;
        while (g < ngrp &&
               !(grp[g].tex == e->tex && grp[g].su == e->su && grp[g].sv == e->sv &&
                 grp[g].ou == e->ou && grp[g].ov == e->ov && grp[g].blend == e->blend &&
                 grp[g].blend_a == e->blend_a && grp[g].blend_b == e->blend_b &&
                 grp[g].blend_eq == e->blend_eq && grp[g].atest == e->atest &&
                 grp[g].atest_ref == e->atest_ref)) g++;
        if (g == ngrp) {
            if (ngrp >= maxg) continue;
            grp[g] = (bgrp){ e->node, e->tex, e->su, e->sv, e->ou, e->ov, e->blend,
                             e->blend_a, e->blend_b, e->blend_eq, e->atest, e->atest_ref };
            ngrp++;
        }
        bnode[nb] = e->node;
        bmat[nb] = g;
        nb++;
    }
    if (!ngrp || !nb) { p6m_model_free(&M); return NULL; }
    /* Mapa nodo del P6M -> material del grupo capturado (varios nodos pueden compartir grupo). */
    p6m_section *nsec = (p6m_section *)calloc(M.nsec, sizeof *nsec);
    if (!nsec) { p6m_model_free(&M); return NULL; }
    uint32_t nk = 0;
    for (uint32_t s = 0; s < M.nsec; s++) {
        const p6m_section *sec = &M.sec[s];
        if (sec->cat >= 64 || !((cats >> sec->cat) & 1ull)) continue;
        int g = -1;
        for (int i = 0; i < nb; i++) if (bnode[i] == (int)sec->node) { g = bmat[i]; break; }
        if (g < 0) continue;
        nsec[nk] = *sec;
        nsec[nk].mat = (uint32_t)g;
        nk++;
    }
    if (!nk) { free(nsec); p6m_model_free(&M); return NULL; }
    p6m_mat *nm = (p6m_mat *)calloc((size_t)ngrp, sizeof *nm);
    p6m_tex *nt = (p6m_tex *)calloc((size_t)ngrp, sizeof *nt);
    if (!nm || !nt) { free(nsec); free(nm); free(nt); p6m_model_free(&M); return NULL; }
    for (int g = 0; g < ngrp; g++) {
        const bridge_tex *tx = &b->btex_mem[grp[g].tex];
        if (!tx->used || !tx->px) { free(nsec); free(nm); free(nt); p6m_model_free(&M); return NULL; }
        p6m_mat *m = &nm[g];
        snprintf(m->name, sizeof m->name, "node_%d", grp[g].node);
        m->tex = g;
        m->atest = grp[g].atest;
        m->atest_func = 7; m->atest_ref = grp[g].atest_ref; m->atest_mask = 0xFF;
        m->blend = grp[g].blend; m->blend_a = grp[g].blend_a; m->blend_b = grp[g].blend_b; m->blend_eq = grp[g].blend_eq;
        m->cull = 0;
        /* El P6M de cuerpo guarda la UV cruda; el GE usa u = 1 + p/8 y luego u*su + ou. */
        m->uv_scale[0] = grp[g].su / 8.0f; m->uv_scale[1] = grp[g].sv / 8.0f;
        m->uv_offset[0] = grp[g].su + grp[g].ou; m->uv_offset[1] = grp[g].sv + grp[g].ov;
        m->base_color[0] = m->base_color[1] = m->base_color[2] = m->base_color[3] = 1.0f;
        nt[g].w = tx->w; nt[g].h = tx->h; nt[g].fmt = 0; nt[g].len = (size_t)tx->w * (size_t)tx->h * 4u;
        if (!bgr_to_rgba(tx->px, tx->w, tx->h, &nt[g].data)) {
            for (int k = 0; k < g; k++) free(nt[k].data);
            free(nsec); free(nm); free(nt); p6m_model_free(&M); return NULL;
        }
    }
    free(M.sec); M.sec = nsec; M.nsec = nk;
    free(M.mats); M.mats = nm; M.nmats = (uint32_t)ngrp;
    for (uint32_t k = 0; k < M.ntex; k++) free(M.tex[k].data);
    free(M.tex); M.tex = nt; M.ntex = (uint32_t)ngrp;
    M.profile = P6M_PROFILE_FULL;
    char label[64];
    snprintf(label, sizeof label, "body_textured_%d", db_id);
    return render_mesh_from_model(b->e, &M, label, err, errlen);
}

static int body_for_chara(pes6_render_bridge *b, int i, const pes6_chara *c, uint32_t node,
                          const uint8_t *o, const uint8_t *p, char *err, size_t errlen) {
    int model = b->body_model;
    if (model < 0 && pes6_p6mbody_player_model) {
        /* p6mbody.c puede decir que modelo uso para este jugador (base de datos de la ficha). */
        const pes6_sheet *s = pes6_chara_sheet(c);
        if (s) {
            int m = pes6_p6mbody_player_model((int)s->db_id);
            if (m >= 0 && m <= 148) model = m;
        }
    }
    if (model < 0) model = 0;
    int db_id = -1;
    {
        const pes6_sheet *s = pes6_chara_sheet(c);
        if (s && s->db_id > 0 && s->db_id < 8192) db_id = (int)s->db_id;
    }
    uint64_t cats = chara_cats(c, o, p);
    const int have_tex = db_id > 0 && btex_has_player(b, db_id);
    bridge_body *bb = &b->body[i];
    if (bb->mesh && bb->model == model && bb->cats == cats && bb->node == node &&
        bb->tex_gen == (have_tex ? b->btex_gen : 0) && bb->textured == have_tex) return 0;
    render_mesh_destroy(b->e, bb->mesh);
    memset(bb, 0, sizeof *bb);
    bb->model = -1;
    char path[1400];
    snprintf(path, sizeof path, "%s/assets/bodies/body%04d.p6m", b->root, 996 + model);
    char e1[256] = "";
    render_mesh *m = NULL;
    int textured = 0;
    if (have_tex) {
        m = body_from_captures(b, db_id, path, cats, e1, sizeof e1);
        if (m) textured = 1;
    }
    if (!m) {
        m = render_mesh_load_cats(b->e, path, -1, cats, e1, sizeof e1);
        if (!m) {
            /* sin bits utiles (o sin esa variante): se intenta el modelo entero */
            render_mesh *all = render_mesh_load_cats(b->e, path, -1, ~0ull, e1, sizeof e1);
            if (!all) {
                if (err && errlen) snprintf(err, errlen, "render_bridge: cuerpo %s: %s", path, e1);
                return -1;
            }
            m = all;
            cats = ~0ull;
        }
    }
    bb->mesh = m; bb->model = model; bb->cats = cats; bb->node = node;
    bb->textured = have_tex; bb->tex_gen = have_tex ? b->btex_gen : 0;
    (void)textured;
    return 0;
}

/* Convierte una malla de p6mesh (pes6_ge_mesh) a p6m_model en memoria y crea la malla Vulkan. */
static render_mesh *ge_to_mesh(pes6_render_bridge *b, const pes6_ge_mesh *g, int idx,
                               char *err, size_t errlen) {
    if (!g || !g->v || !g->idx || !g->nv || !g->nt) return NULL;
    p6m_model M;
    p6m_model_init(&M);
    const uint32_t nv = g->nv, nt = g->nt;
    const int has_tex = g->px && g->tw > 0 && g->th > 0;
    M.nv = nv; M.nt = nt; M.nsec = 1; M.nmats = 1; M.ntex = has_tex ? 1u : 0u;
    M.profile = P6M_PROFILE_FULL;
    M.pos = (float *)malloc((size_t)nv * 3u * sizeof(float));
    M.nrm = (float *)malloc((size_t)nv * 3u * sizeof(float));
    M.uv = (float *)malloc((size_t)nv * 2u * sizeof(float));
    M.rgba = (uint8_t *)malloc((size_t)nv * 4u);
    M.idx = (uint32_t *)malloc((size_t)nt * 3u * sizeof(uint32_t));
    M.sec = (p6m_section *)calloc(1, sizeof *M.sec);
    M.mats = (p6m_mat *)calloc(1, sizeof *M.mats);
    if (!M.pos || !M.nrm || !M.uv || !M.rgba || !M.idx || !M.sec || !M.mats) {
        p6m_model_free(&M);
        if (err && errlen) snprintf(err, errlen, "render_bridge: sin memoria (malla estadio %d)", idx);
        return NULL;
    }
    for (uint32_t i = 0; i < nv; i++) {
        const float *v = g->v + (size_t)i * 8u;
        M.pos[3u * i + 0] = v[0]; M.pos[3u * i + 1] = v[1]; M.pos[3u * i + 2] = v[2];
        M.uv[2u * i + 0] = v[3]; M.uv[2u * i + 1] = v[4];
        M.nrm[3u * i + 0] = v[5]; M.nrm[3u * i + 1] = v[6]; M.nrm[3u * i + 2] = v[7];
        if (g->col) {
            const uint32_t c = g->col[i];
            M.rgba[4u * i + 0] = (uint8_t)(c & 0xFFu);
            M.rgba[4u * i + 1] = (uint8_t)((c >> 8) & 0xFFu);
            M.rgba[4u * i + 2] = (uint8_t)((c >> 16) & 0xFFu);
            M.rgba[4u * i + 3] = (uint8_t)((c >> 24) & 0xFFu);
        } else {
            M.rgba[4u * i + 0] = M.rgba[4u * i + 1] = M.rgba[4u * i + 2] = M.rgba[4u * i + 3] = 255;
        }
    }
    memcpy(M.idx, g->idx, (size_t)nt * 3u * sizeof(uint32_t));
    M.sec[0].node = 8; M.sec[0].cat = 0; M.sec[0].mat = 0;
    M.sec[0].first_index = 0; M.sec[0].index_count = nt * 3u;
    p6m_mat *mat = &M.mats[0];
    snprintf(mat->name, sizeof mat->name, "p6mesh");
    mat->tex = has_tex ? 0 : -1;
    mat->atest = 1; mat->atest_func = 7;
    mat->atest_ref = g->atest_ref ? g->atest_ref : 0x80; mat->atest_mask = 0xFF;
    mat->blend = g->blend ? 1 : 0;
    mat->blend_a = 2; mat->blend_b = 3; mat->blend_eq = 0;
    mat->cull = 0;
    if (g->ad_anim) {
        mat->uv_scale[0] = g->ad_su; mat->uv_scale[1] = g->ad_sv;
        mat->uv_offset[0] = g->ad_ou; mat->uv_offset[1] = g->ad_ov;
    } else {
        mat->uv_scale[0] = mat->uv_scale[1] = 1.0f;
        mat->uv_offset[0] = mat->uv_offset[1] = 0.0f;
    }
    mat->base_color[0] = mat->base_color[1] = mat->base_color[2] = mat->base_color[3] = 1.0f;
    if (has_tex) {
        const int w = g->tw, h = g->th;
        M.tex = (p6m_tex *)calloc(1, sizeof *M.tex);
        if (!M.tex) {
            p6m_model_free(&M);
            if (err && errlen) snprintf(err, errlen, "render_bridge: sin memoria (textura estadio %d)", idx);
            return NULL;
        }
        M.tex[0].w = w; M.tex[0].h = h; M.tex[0].fmt = 0;
        M.tex[0].len = (size_t)w * (size_t)h * 4u;
        M.tex[0].data = (uint8_t *)malloc(M.tex[0].len);
        if (!M.tex[0].data) {
            p6m_model_free(&M);
            if (err && errlen) snprintf(err, errlen, "render_bridge: sin memoria (textura estadio %d)", idx);
            return NULL;
        }
        for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
            const uint32_t c = g->px[i];
            M.tex[0].data[4u * i + 0] = (uint8_t)(c & 0xFFu);
            M.tex[0].data[4u * i + 1] = (uint8_t)((c >> 8) & 0xFFu);
            M.tex[0].data[4u * i + 2] = (uint8_t)((c >> 16) & 0xFFu);
            M.tex[0].data[4u * i + 3] = (uint8_t)((c >> 24) & 0xFFu);
        }
    }
    char label[64];
    snprintf(label, sizeof label, "p6mesh[%d]", idx);
    render_mesh *m = render_mesh_from_model(b->e, &M, label, err, errlen);
    if (!m) return NULL;
    const int depth = !(g->sky || g->ground_decal);
    if (render_mesh_set_material_depth(b->e, m, 0, depth, depth, err, errlen) != 0) {
        render_mesh_destroy(b->e, m);
        return NULL;
    }
    return m;
}

static void bridge_camera_pack(const float view[16], float cam[12]) {
    static const int pick[12] = { 0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14 };
    for (int i = 0; i < 12; i++) cam[i] = view[pick[i]];
}

/* Obtiene la escena del estadio de p6mesh (visibilidad, publico, pantalla, vallas, orden) y
 * mantiene las mallas Vulkan y sus texturas dinamicas sincronizadas. */
static int sync_stadium(pes6_render_bridge *b, const float view[16], char *err, size_t errlen) {
    if (b->stadium < 0) { b->nstad = 0; return 0; }
    float cam[12];
    bridge_camera_pack(view, cam);
    int count = 0;
    const pes6_ge_mesh *list = pes6_p6mesh_scene(cam, &count);
    if (!list || count <= 0) {
        if (b->stad_dirty || b->nstad) stad_clear(b);
        b->stad_dirty = 0;
        return 0;
    }
    if (count > BRIDGE_MAX_STAD) count = BRIDGE_MAX_STAD;
    const uint64_t uid0 = list[0].uid;
    if (b->stad_dirty || b->nstad != count || b->stad_uid0 != uid0) {
        stad_clear(b);
        b->stad_uid0 = uid0;
        for (int i = 0; i < count; i++) {
            bridge_stad *s = &b->stad[b->nstad];
            s->mesh = ge_to_mesh(b, &list[i], i, err, errlen);
            if (!s->mesh) { stad_clear(b); return -1; }
            s->tex_hash = list[i].tex_hash;
            s->px = list[i].px;
            s->tw = list[i].tw; s->th = list[i].th;
            b->nstad++;
        }
        b->stad_dirty = 0;
    }
    for (int i = 0; i < b->nstad; i++) {
        const pes6_ge_mesh *g = &list[i];
        bridge_stad *s = &b->stad[i];
        b->stad_hidden[i] = g->hidden ? 1 : 0;
        if (!s->mesh) continue;
        if (g->px && g->tw > 0 && g->th > 0 &&
            (g->tex_hash != s->tex_hash || g->px != s->px || g->tw != s->tw || g->th != s->th)) {
            if (render_mesh_update_texture_abgr(b->e, s->mesh, 0, g->px, g->tw, g->th, err, errlen) != 0)
                return -1;
            s->tex_hash = g->tex_hash; s->px = g->px; s->tw = g->tw; s->th = g->th;
        }
        if (g->ad_anim)
            (void)render_mesh_set_material_uv(s->mesh, 0, g->ad_su, g->ad_sv, g->ad_ou, g->ad_ov);
    }
    return 0;
}

int pes6_render_bridge_frame(pes6_render_bridge *b, char *err, size_t errlen) {
    if (!b) return -1;
    memset(&b->st, 0, sizeof b->st);
    b->st.stadium = b->stadium; b->st.variant = b->variant;
    /* Proyeccion GE del juego (la escribe camera_get_projection) y vista principal. */
    float proj[16], view[16];
    for (int i = 0; i < 16; i++) {
        uint32_t w = psp_read32(PES6_CAMERA_PROJ + 4u * (uint32_t)i);
        memcpy(&proj[i], &w, 4);
    }
    if (b->view_ok) {
        memcpy(view, b->view, sizeof view);
    } else {
        for (int i = 0; i < 16; i++) {
            uint32_t w = psp_read32(PES6_CAMERA_VIEW + 4u * (uint32_t)i);
            memcpy(&view[i], &w, 4);
        }
    }
    if (!mat_ok(proj) || !mat_ok(view)) {
        if (err && errlen) snprintf(err, errlen, "render_bridge: camara del juego invalida");
        return -1;
    }
    float inv_view[16], view_proj[16];
    if (mat4_affine_inv(inv_view, view) != 0) {
        if (err && errlen) snprintf(err, errlen, "render_bridge: vista no inversible");
        return -1;
    }
    mat4_mul(view_proj, proj, view);
    if (sync_stadium(b, view, err, errlen) != 0) return -1;

    render_instance inst[BRIDGE_MAX_INST];
    uint32_t ni = 0;
    const float stad_model[16] = { -1, 0, 0, 0,  0, 1, 0, 0,  0, 0, -1, 0,  0, 0, 0, 1 };
    int visible_stad = 0;
    for (int i = 0; i < b->nstad && ni < BRIDGE_MAX_INST; i++) {
        if (!b->stad[i].mesh || b->stad_hidden[i]) continue;
        memset(&inst[ni], 0, sizeof inst[ni]);
        inst[ni].mesh = b->stad[i].mesh;
        memcpy(inst[ni].model, stad_model, sizeof stad_model);
        ni++; visible_stad++;
    }
    b->st.stadium_meshes = visible_stad;

    for (int i = 1; i < PES6_CHARAS && ni < BRIDGE_MAX_INST; i++) {
        pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim) continue;
        const uint32_t obj = psp_read32(c->anim);
        if (!obj || obj < 0x08800000u || obj >= 0x0A000000u) continue;
        const uint32_t node = psp_read32(obj + PES6_CHARA_OBJ_NODE);
        if (!node) continue;
        bridge_rig *rig = rig_find(b, node);
        if (!rig) continue;
        const uint8_t *o = (const uint8_t *)psp_mem_ptr(obj, 0x20C);
        const uint32_t extra = psp_read32(obj + 0x14);
        const uint8_t *p = extra ? (const uint8_t *)psp_mem_ptr(extra, 16) : NULL;
        if (body_for_chara(b, i, c, node, o, p, err, errlen) != 0) return -1;
        bridge_body *bb = &b->body[i];
        if (!bb->mesh) continue;
        float t1w[19 * 16];
        for (int k = 0; k < 19; k++) mat4_mul(&t1w[16 * k], inv_view, &rig->t1[16 * k]);
        if (render_mesh_set_live_rig(bb->mesh, t1w) != 0) continue;
        memset(&inst[ni], 0, sizeof inst[ni]);
        inst[ni].mesh = bb->mesh;
        mat4_id(inst[ni].model);
        ni++;
        b->st.players++;
        b->st.bodies++;
    }
    const char *bpath = b->ball_path[0] ? b->ball_path : (pes6_balls_p6m_path ? pes6_balls_p6m_path() : NULL);
    if (bpath && bpath[0] && strcmp(bpath, b->ball_loaded) != 0) {
        render_mesh_destroy(b->e, b->ball);
        b->ball = NULL;
        char be[256] = "";
        b->ball = render_mesh_load(b->e, bpath, -1, be, sizeof be);
        if (!b->ball) fprintf(stderr, "render_bridge: balon %s: %s\n", bpath, be);
        snprintf(b->ball_loaded, sizeof b->ball_loaded, "%s", b->ball ? bpath : "");
    }
    if (b->ball && b->ball_model_ok && b->ball_captured && ni < BRIDGE_MAX_INST) {
        memset(&inst[ni], 0, sizeof inst[ni]);
        inst[ni].mesh = b->ball;
        memcpy(inst[ni].model, b->ball_model, sizeof b->ball_model);
        ni++;
        b->st.ball = 1;
    }
    b->ball_captured = 0;
    b->st.draws = 0;
    const float light[3] = { 0.0f, -1.0f, 0.2f };
    if (render_frame_scene(b->e, inst, ni, view_proj, light, 0.0f, err, errlen) != 0) return -1;
    b->st.draws = render_engine_draw_calls(b->e);
    return 0;
}

void pes6_render_bridge_stats_get(const pes6_render_bridge *b, pes6_render_bridge_stats *out) {
    if (!out) return;
    if (!b) { memset(out, 0, sizeof *out); return; }
    *out = b->st;
}
