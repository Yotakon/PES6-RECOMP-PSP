/* PES6PORT — puente estado del partido -> motor gráfico propio (ver render_bridge.h). */
#include "render_bridge.h"

#include "assets.h"
#include "inner.h"
#include "mesh.h"
#include "p6mcloth.h"
#include "p6mesh.h"
#include "pes6_game.h"
#include "ps2vis.h"
#include "ps2_shadow_data.h"
#include "shadow_mask_psp.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define P6M_BALL_SCALE   (1.0f / 32768.0f)   /* vertices P6M del balon (int16/32768) */
#define PS2_DAY_LIGHT_LX  1.28f             /* L diurna PS2 en ejes P6VK (giro 180) */
#define PS2_DAY_LIGHT_LZ (-1.2f)

#define BRIDGE_MAX_RIGS 64
#define BRIDGE_MAX_INST 512
#define BRIDGE_MAX_STAD 384
#define BRIDGE_MAX_BTEX 512
#define BRIDGE_MAX_TEX 256
#define BRIDGE_MAX_FACES 64

typedef struct {
    uint32_t node;
    float t1[19 * 16];
    float node_m[16];             /* matriz del nodo en espacio de vista (node + PES6_NODE_MATRIX) */
    int node_ok;
    uint8_t low13;                /* modelo PSP de 13 huesos (LOD lejano): 0..11 y 12=cabeza */
    uint64_t stamp;
} bridge_rig;

typedef struct {
    render_mesh *mesh;
    uint32_t tex_hash;
    const uint32_t *px;
    int tw, th;
} bridge_stad;

typedef struct {
    p6m_model M;                  /* copia persistente para p6mcloth (pos/joints/weights/idx/sec) */
    p6mcloth *cloth[2];
    p6mcloth_state *state[2];
    uint32_t nbones;
    uint8_t *kind;                /* 1 = t1_NN, 2 = t2_NN */
    uint32_t *parent;
    int *t1;
    float (*local)[16];
    float (*inv_bind)[16];
    float *live;
    float *pose;
    uint8_t *done;
    uint32_t *node_v[2];          /* vertice del modelo de cada nodo de tela por variante */
    uint32_t node_n[2];
} bridge_cloth;

static void cloth_free(bridge_cloth *c);

static double bridge_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

typedef struct {
    render_mesh *mesh;
    int model;
    uint64_t cats;
    uint32_t node;
    uint64_t tex_sig;              /* firma de las texturas/parametros de este jugador */
    int textured;
    int inner_on, inner;
    bridge_cloth *cloth;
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
    uint8_t clamp_u, clamp_v;
    render_lighting light;
    int light_ok;
    uint64_t stamp;
} bridge_btex;

typedef struct {
    int used, db_id, captured;
    const struct pes6_mesh *src;
    render_mesh *mesh;
    int eye_mat[2];                /* materiales de ojos por lado (z<=0 / z>0), -1 si no hay */
    float model[16], morph[15], eye_uv[4], eye_ref[4];
    render_lighting light;
    int light_ok;
    uint64_t stamp;
} bridge_face;

#define BRIDGE_MAX_HEADS 128          /* 23 chara x 2 grupos (cabeza/pelo) + margen */
#define BRIDGE_MAX_HMATS 8
#define BRIDGE_MAX_HTEX 96

typedef struct {
    int used;
    uint64_t key, stamp;
    int w, h;
    uint32_t *px;
} bridge_htex;

typedef struct {
    int used;
    uint64_t raw, content, stamp;
    int w, h, htex;
} bridge_hmemo;

typedef struct {
    int used;
    uint64_t tex_key;
    int tex_w, tex_h, htex;
    uint8_t atest, atest_ref, blend, blend_a, blend_b, blend_eq;
    float *pos, *nrm, *uv;
    uint8_t *rgba;
    uint32_t *tri;
    uint32_t nv, nt, capv, capt;
} bridge_hmat;

typedef struct {
    int used;
    uint32_t node;
    int group;
    uint32_t frame_mark;
    uint64_t stamp;
    int nmat;
    bridge_hmat mat[BRIDGE_MAX_HMATS];
    float model[16];
    int model_ok;
    render_lighting light;
    int light_ok;
    render_mesh *mesh;
    uint64_t mesh_sig;
} bridge_head;

typedef struct {
    render_overlay_vertex *v;
    uint32_t n, cap;
    struct bridge_ovtex_s *tx;
    int depth_test;
    int shadow;                   /* 1 = mascara de sombra 0x81 (capa intermedia); 2 = suelo del juego,
                                     en espacio de camara (se dibuja sobre el estadio, bajo las sombras) */
    int fog;                      /* capa de suelo: niebla del GE y su color */
    uint32_t fog_color;
} bridge_ovbatch;

typedef struct bridge_ovtex_s {
    int used;
    uint64_t key, built_key;
    int w, h;
    uint32_t *px;
    render_texture *tex;
    uint64_t stamp;
    int sampled, linear, clamp_u, clamp_v;   /* filtro y envoltura del GE (capa de suelo) */
} bridge_ovtex;

#define BRIDGE_MAX_OVTEX 16

typedef struct {
    float *pos, *nrm, *uv;
    uint32_t *col, *idx;
    uint32_t nv, capv, ni, capi;
    float model[16];
    uint32_t *tex_px;
    int tex_w, tex_h, tex_ok;
    uint64_t tex_key;
    int blend, blend_a, blend_b, blend_eq, atest, atest_ref, ztest, zwrite;
    render_lighting light;
    int light_ok;
    render_mesh *mesh;
    uint64_t built_hash;
} bridge_ball_orig;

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
    bridge_ball_orig ball_orig;
    bridge_ovbatch *ov;
    int nov, ovcap;
    bridge_ovtex ovtex[BRIDGE_MAX_OVTEX];
    uint64_t ovtex_clock;
    render_lighting ball_light;
    int ball_light_ok;
    uint64_t cloth_vblank;
    float view[16], proj[16];
    int view_ok;
    bridge_stad stad[BRIDGE_MAX_STAD];
    int nstad;
    bridge_body body[PES6_CHARAS];
    bridge_tex btex_mem[BRIDGE_MAX_TEX];
    bridge_btex btex[BRIDGE_MAX_BTEX];
    uint32_t btex_gen;
    uint64_t btex_clock;
    bridge_face face[BRIDGE_MAX_FACES];
    uint64_t face_clock;
    bridge_htex htex[BRIDGE_MAX_HTEX];
    uint64_t htex_clock;
    bridge_head head[BRIDGE_MAX_HEADS];
    uint32_t head_frame;
    uint64_t head_clock;
    bridge_hmemo hmemo[128];
    uint64_t hmemo_clock;
    float *ht_pos, *ht_nrm, *ht_uv;
    uint8_t *ht_rgba;
    uint32_t ht_capv;
    bridge_rig rig[BRIDGE_MAX_RIGS];
    int nrig;
    uint64_t rig_clock;
    render_overlay_vertex *shadow_v;
    uint32_t shadow_n, shadow_cap;
    int shadow_on;
    uint8_t *sh_grid, *sh_blob;   /* rejilla y blob PS2 del estadio/variante de sombras */
    uint32_t sh_grid_sz, sh_blob_sz;
    int sh_st, sh_var, sh_loaded;
    pes6_render_bridge_stats st;
};

extern int pes6_p6mbody_player_model(int db_id) __attribute__((weak));
extern uint64_t pes6_p6mbody_player_bits(int db_id) __attribute__((weak));
extern const char *pes6_balls_p6m_path(void) __attribute__((weak));
extern int pes6_weather_kind(void) __attribute__((weak));
extern int pes6_weather_night(void) __attribute__((weak));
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

void pes6_render_bridge_capture_model_bones(pes6_render_bridge *b, uint32_t node,
                                            const float t1[19 * 16], int nbones) {
    if (!b || !node || !t1) return;
    const int low13 = (nbones == 13);
    const int nvalid = low13 ? 13 : 19;
    if (!fin4(t1, (size_t)nvalid * 16, 1e7f)) return;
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
    if (low13) memset(r->t1, 0, sizeof r->t1);
    memcpy(r->t1, t1, (size_t)nvalid * 16 * sizeof(float));
    r->low13 = (uint8_t)low13;
    {
        const float *nm = (const float *)psp_mem_ptr(node + PES6_NODE_MATRIX, 16 * sizeof(float));
        r->node_ok = 0;
        if (nm && fin4(nm, 16, 1e7f) && mat_ok(nm)) {
            memcpy(r->node_m, nm, 16 * sizeof(float));
            r->node_ok = 1;
        }
    }
    r->stamp = ++b->rig_clock;
}

void pes6_render_bridge_capture_model(pes6_render_bridge *b, uint32_t node, const float t1[19 * 16]) {
    pes6_render_bridge_capture_model_bones(b, node, t1, 19);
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

/* Firma estable de las entradas de cuerpo de un jugador: si otra textura cambia o entra otro
 * jugador, los demas cuerpos no se reconstruyen. */
static uint64_t btex_player_sig(const pes6_render_bridge *b, int db_id) {
    uint64_t h[BRIDGE_MAX_BTEX];
    int n = 0;
    for (int i = 0; i < BRIDGE_MAX_BTEX; i++) {
        const bridge_btex *e = &b->btex[i];
        if (!e->used || e->db_id != db_id) continue;
        const bridge_tex *tx = e->tex >= 0 && e->tex < BRIDGE_MAX_TEX ? &b->btex_mem[e->tex] : NULL;
        uint64_t x = 1469598103934665603ull;
        uint32_t w[4] = { (uint32_t)e->node, (uint32_t)(tx ? tx->w : 0), (uint32_t)(tx ? tx->h : 0), 0 };
        x = (x ^ (tx ? tx->key : 0)) * 1099511628211ull;
        for (int k = 0; k < 4; k++) x = (x ^ w[k]) * 1099511628211ull;
        uint32_t f[4];
        memcpy(&f[0], &e->su, 4); memcpy(&f[1], &e->sv, 4);
        memcpy(&f[2], &e->ou, 4); memcpy(&f[3], &e->ov, 4);
        for (int k = 0; k < 4; k++) x = (x ^ f[k]) * 1099511628211ull;
        uint32_t q = (uint32_t)e->blend | ((uint32_t)e->blend_a << 8) | ((uint32_t)e->blend_b << 16) |
                     ((uint32_t)e->blend_eq << 24);
        x = (x ^ q) * 1099511628211ull;
        q = (uint32_t)e->atest | ((uint32_t)e->atest_ref << 8) | ((uint32_t)e->clamp_u << 16) |
            ((uint32_t)e->clamp_v << 24);
        x = (x ^ q) * 1099511628211ull;
        h[n++] = x;
    }
    for (int i = 1; i < n; i++) {              /* ordenacion por insercion: n es pequeno */
        uint64_t v = h[i];
        int j = i - 1;
        while (j >= 0 && h[j] > v) { h[j + 1] = h[j]; j--; }
        h[j + 1] = v;
    }
    uint64_t acc = 1469598103934665603ull ^ (uint64_t)n;
    for (int i = 0; i < n; i++) acc = (acc ^ h[i]) * 1099511628211ull;
    return acc;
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
                                     int atest, int atest_ref, int clamp_u, int clamp_v,
                                     const render_lighting *light) {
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
        e->clamp_u = (uint8_t)(clamp_u != 0); e->clamp_v = (uint8_t)(clamp_v != 0);
        if (light) { e->light = *light; e->light_ok = 1; }
        e->stamp = ++b->btex_clock;
        b->btex_gen++;
        return;
    }
    const int changed = e->tex != tex_id || e->su != su || e->sv != sv || e->ou != ou || e->ov != ov ||
                        e->blend != (blend != 0) || e->blend_a != (uint8_t)blend_a || e->blend_b != (uint8_t)blend_b ||
                        e->blend_eq != (uint8_t)blend_eq || e->atest != (atest != 0) || e->atest_ref != (uint8_t)atest_ref ||
                        e->clamp_u != (uint8_t)(clamp_u != 0) || e->clamp_v != (uint8_t)(clamp_v != 0);
    e->tex = tex_id;
    e->su = su; e->sv = sv; e->ou = ou; e->ov = ov;
    e->blend = (uint8_t)(blend != 0); e->blend_a = (uint8_t)blend_a; e->blend_b = (uint8_t)blend_b;
    e->blend_eq = (uint8_t)blend_eq; e->atest = (uint8_t)(atest != 0); e->atest_ref = (uint8_t)atest_ref;
    e->clamp_u = (uint8_t)(clamp_u != 0); e->clamp_v = (uint8_t)(clamp_v != 0);
    if (light) { e->light = *light; e->light_ok = 1; }
    e->stamp = ++b->btex_clock;
    if (changed) b->btex_gen++;
}

void pes6_render_bridge_capture_active(uint32_t node, const float t1[19 * 16], int nbones) {
    if (g_active) pes6_render_bridge_capture_model_bones(g_active, node, t1, nbones);
}

void pes6_render_bridge_capture_view(pes6_render_bridge *b, const float view[16]) {
    if (!b || !view || !mat_ok(view)) return;
    memcpy(b->view, view, sizeof b->view);
    b->view_ok = 1;
}

void pes6_render_bridge_capture_active_view(const float view[16]) {
    if (g_active) pes6_render_bridge_capture_view(g_active, view);
}

void pes6_render_bridge_capture_ball(pes6_render_bridge *b, const float model[16],
                                     const render_lighting *light) {
    if (!b || !model || !mat_ok(model)) return;
    memcpy(b->ball_model, model, sizeof b->ball_model);
    b->ball_model_ok = 1;
    b->ball_captured = 1;
    if (light) { b->ball_light = *light; b->ball_light_ok = 1; }
}

void pes6_render_bridge_capture_ball_active(const float model[16], const render_lighting *light) {
    if (g_active) pes6_render_bridge_capture_ball(g_active, model, light);
}

static void ov_rgba(uint32_t c, float out[4]) {
    out[0] = (float)(c & 0xFFu) / 255.0f;
    out[1] = (float)((c >> 8) & 0xFFu) / 255.0f;
    out[2] = (float)((c >> 16) & 0xFFu) / 255.0f;
    out[3] = (float)((c >> 24) & 0xFFu) / 255.0f;
}

static bridge_ovtex *ovtex_for(pes6_render_bridge *b, const uint32_t *px, int w, int h) {
    uint64_t key = 1469598103934665603ull;
    const size_t n = (size_t)w * (size_t)h;
    for (size_t i = 0; i < n; i++) {
        const uint32_t c = px[i];
        key = (key ^ c) * 1099511628211ull;
    }
    key ^= ((uint64_t)w << 32) | (uint32_t)h;
    key = key ? key : 1;
    bridge_ovtex *old = NULL;
    for (int i = 0; i < BRIDGE_MAX_OVTEX; i++) {
        bridge_ovtex *e = &b->ovtex[i];
        if (e->used && e->key == key && e->w == w && e->h == h) {
            e->stamp = ++b->ovtex_clock;
            return e;
        }
        if (!old || !e->used || e->stamp < old->stamp) old = e;
    }
    if (!old) return NULL;
    uint32_t *copy = (uint32_t *)malloc(n * sizeof(uint32_t));
    if (!copy) return NULL;
    memcpy(copy, px, n * sizeof(uint32_t));
    free(old->px);
    old->used = 1; old->key = key; old->w = w; old->h = h; old->px = copy; old->stamp = ++b->ovtex_clock;
    return old;
}

/* La textura de overlay se sube al motor en el hilo de render (aqui), no en la captura del GE. */
static render_texture *ovtex_ready(pes6_render_bridge *b, bridge_ovtex *tx) {
    if (!tx || !tx->used || !tx->px) return NULL;
    if (tx->tex && tx->built_key == tx->key) return tx->tex;
    if (tx->tex) { render_texture_destroy(b->e, tx->tex); tx->tex = NULL; }
    const size_t n = (size_t)tx->w * (size_t)tx->h;
    uint8_t *rgba = (uint8_t *)malloc(n * 4u);
    if (!rgba) return NULL;
    for (size_t i = 0; i < n; i++) {
        const uint32_t c = tx->px[i];
        rgba[4u * i] = (uint8_t)(c & 0xFFu);
        rgba[4u * i + 1] = (uint8_t)((c >> 8) & 0xFFu);
        rgba[4u * i + 2] = (uint8_t)((c >> 16) & 0xFFu);
        rgba[4u * i + 3] = (uint8_t)((c >> 24) & 0xFFu);
    }
    tx->tex = tx->sampled ? render_texture_create_sampled(b->e, rgba, tx->w, tx->h, tx->linear, tx->clamp_u,
                                                          tx->clamp_v, NULL, 0)
                          : render_texture_create(b->e, rgba, tx->w, tx->h, NULL, 0);
    free(rgba);
    if (tx->tex) tx->built_key = tx->key;
    return tx->tex;
}

static bridge_ovbatch *ov_begin(pes6_render_bridge *b, bridge_ovtex *tx, int depth_test, int shadow) {
    if (b->nov >= b->ovcap) {
        int nc = b->ovcap ? b->ovcap * 2 : 16;
        bridge_ovbatch *q = (bridge_ovbatch *)realloc(b->ov, (size_t)nc * sizeof *q);
        if (!q) return NULL;
        memset(q + b->ovcap, 0, (size_t)(nc - b->ovcap) * sizeof *q);
        b->ov = q; b->ovcap = nc;
    }
    bridge_ovbatch *o = &b->ov[b->nov++];
    if (!o->v) {
        o->cap = 256;
        o->v = (render_overlay_vertex *)malloc((size_t)o->cap * sizeof *o->v);
        if (!o->v) { b->nov--; return NULL; }
    }
    o->n = 0; o->fog = 0; o->tx = tx; o->depth_test = depth_test; o->shadow = shadow;
    return o;
}

static int ov_reserve(bridge_ovbatch *o, uint32_t need) {
    if (need <= o->cap) return 1;
    uint32_t nc = o->cap ? o->cap : 64;
    while (nc < need) nc *= 2;
    render_overlay_vertex *q = (render_overlay_vertex *)realloc(o->v, (size_t)nc * sizeof *q);
    if (!q) return 0;
    o->v = q; o->cap = nc;
    return 1;
}

void pes6_render_bridge_capture_overlay_pts(const pes6_ge_pt *pts, int count) {
    pes6_render_bridge *b = g_active;
    if (!b || !pts || count < 3) return;
    bridge_ovbatch *o = ov_begin(b, NULL, 1, 0);
    if (!o || !ov_reserve(o, (uint32_t)count)) return;
    for (int i = 0; i < count; i++) {
        render_overlay_vertex *v = &o->v[o->n++];
        v->x = pts[i].x; v->y = pts[i].y; v->z = pts[i].z; v->u = v->v = 0.0f;
        float c[4]; ov_rgba(pts[i].rgba, c);
        v->r = c[0]; v->g = c[1]; v->b = c[2]; v->a = c[3];
    }
}

void pes6_render_bridge_capture_overlay_tex(const uint32_t *px, int w, int h,
                                             const pes6_ge_tpt *pts, int count) {
    pes6_render_bridge *b = g_active;
    if (!b || !px || w <= 0 || h <= 0 || !pts || count < 3) return;
    bridge_ovtex *tx = ovtex_for(b, px, w, h);
    if (!tx) return;
    bridge_ovbatch *o = ov_begin(b, tx, 1, 0);
    if (!o || !ov_reserve(o, (uint32_t)count)) return;
    for (int i = 0; i < count; i++) {
        render_overlay_vertex *v = &o->v[o->n++];
        v->x = pts[i].x; v->y = pts[i].y; v->z = pts[i].z; v->u = pts[i].u; v->v = pts[i].v;
        float c[4]; ov_rgba(pts[i].rgba, c);
        v->r = c[0]; v->g = c[1]; v->b = c[2]; v->a = c[3];
    }
}

void pes6_render_bridge_capture_decal(const uint32_t *px, int w, int h, int linear, int clamp_u,
                                      int clamp_v, const pes6_ge_tpt *pts, int count,
                                      const float *fog, uint32_t fog_color) {
    pes6_render_bridge *b = g_active;
    if (!b || !px || w <= 0 || h <= 0 || !pts || count < 3) return;
    bridge_ovtex *tx = ovtex_for(b, px, w, h);
    if (!tx) return;
    tx->sampled = 1; tx->linear = linear; tx->clamp_u = clamp_u; tx->clamp_v = clamp_v;
    bridge_ovbatch *o = b->nov ? &b->ov[b->nov - 1] : NULL;
    if (!o || o->shadow != 2 || o->tx != tx || o->fog != (fog != NULL) || o->fog_color != fog_color) {
        o = ov_begin(b, tx, 0, 2);
        if (o) { o->fog = fog != NULL; o->fog_color = fog_color; }
    }
    if (!o || !ov_reserve(o, o->n + (uint32_t)count)) return;
    for (int i = 0; i < count; i++) {
        render_overlay_vertex *v = &o->v[o->n++];
        v->x = pts[i].x; v->y = pts[i].y; v->z = pts[i].z; v->u = pts[i].u; v->v = pts[i].v;
        float c[4]; ov_rgba(pts[i].rgba, c);
        v->r = c[0]; v->g = c[1]; v->b = c[2]; v->a = c[3];
        v->fog = fog ? fog[i] : 1.0f;
    }
}

void pes6_render_bridge_capture_overlay_pts_active(const pes6_ge_pt *pts, int count) {
    if (g_active) pes6_render_bridge_capture_overlay_pts(pts, count);
}

void pes6_render_bridge_capture_overlay_tex_active(const uint32_t *px, int w, int h,
                                                    const pes6_ge_tpt *pts, int count) {
    if (g_active) pes6_render_bridge_capture_overlay_tex(px, w, h, pts, count);
}

static uint64_t px_hash(const uint32_t *px, int w, int h) {
    uint64_t k = 1469598103934665603ull;
    const size_t n = (size_t)w * (size_t)h;
    for (size_t i = 0; i < n; i++) k = (k ^ px[i]) * 1099511628211ull;
    k = (k ^ ((uint64_t)(uint32_t)w << 32) ^ (uint32_t)h) * 1099511628211ull;
    return k ? k : 1;
}

/* Identidad de una textura por su CONTENIDO RGBA (no por el puntero del guest, que puede
 * cambiar entre cuadros): el mismo aspecto reutiliza textura y evita reconstruir mallas. */
static int htex_get(pes6_render_bridge *b, uint64_t raw_key, const uint32_t *px, int w, int h) {
    if (!b || !px || w <= 0 || h <= 0) return -1;
    if (raw_key) {
        for (int i = 0; i < (int)(sizeof b->hmemo / sizeof b->hmemo[0]); i++) {
            const bridge_hmemo *m = &b->hmemo[i];
            if (!m->used || m->raw != raw_key || m->w != w || m->h != h) continue;
            if (m->htex < 0 || m->htex >= BRIDGE_MAX_HTEX) break;
            bridge_htex *e = &b->htex[m->htex];
            if (!e->used || e->key != m->content || e->w != w || e->h != h) break;
            e->stamp = ++b->htex_clock;
            b->hmemo[i].stamp = ++b->hmemo_clock;
            return m->htex;
        }
    }
    const uint64_t ck = px_hash(px, w, h);
    bridge_htex *old = NULL;
    int found = -1;
    for (int i = 0; i < BRIDGE_MAX_HTEX; i++) {
        bridge_htex *e = &b->htex[i];
        if (e->used && e->key == ck && e->w == w && e->h == h) { found = i; e->stamp = ++b->htex_clock; break; }
        if (!old || !e->used || e->stamp < old->stamp) old = e;
    }
    if (found < 0) {
        if (!old) return -1;
        const size_t n = (size_t)w * (size_t)h;
        uint32_t *copy = (uint32_t *)malloc(n * sizeof *copy);
        if (!copy) return -1;
        memcpy(copy, px, n * sizeof *copy);
        free(old->px);
        old->used = 1; old->key = ck; old->w = w; old->h = h; old->px = copy;
        old->stamp = ++b->htex_clock;
        found = (int)(old - b->htex);
    }
    if (raw_key) {
        int slot = -1;
        for (int i = 0; i < (int)(sizeof b->hmemo / sizeof b->hmemo[0]); i++) {
            if (!b->hmemo[i].used) { slot = i; break; }
            if (slot < 0 || b->hmemo[i].stamp < b->hmemo[slot].stamp) slot = i;
        }
        if (slot >= 0) {
            b->hmemo[slot].used = 1; b->hmemo[slot].raw = raw_key; b->hmemo[slot].content = ck;
            b->hmemo[slot].w = w; b->hmemo[slot].h = h; b->hmemo[slot].htex = found;
            b->hmemo[slot].stamp = ++b->hmemo_clock;
        }
    }
    return found;
}

static void hmat_free(bridge_hmat *m) {
    free(m->pos); free(m->nrm); free(m->uv); free(m->rgba); free(m->tri);
    memset(m, 0, sizeof *m);
}

static int hmat_reserve(bridge_hmat *m, uint32_t nv, uint32_t nt) {
    if (nv > m->capv) {
        uint32_t nc = m->capv ? m->capv : 256;
        while (nc < nv) nc *= 2;
        float *p = (float *)realloc(m->pos, (size_t)nc * 3 * sizeof(float));
        if (!p) return 0;
        m->pos = p;
        float *q = (float *)realloc(m->nrm, (size_t)nc * 3 * sizeof(float));
        if (!q) return 0;
        m->nrm = q;
        float *r = (float *)realloc(m->uv, (size_t)nc * 2 * sizeof(float));
        if (!r) return 0;
        m->uv = r;
        uint8_t *c = (uint8_t *)realloc(m->rgba, (size_t)nc * 4);
        if (!c) return 0;
        m->rgba = c;
        m->capv = nc;
    }
    if (nt > m->capt) {
        uint32_t nc = m->capt ? m->capt : 256;
        while (nc < nt) nc *= 2;
        uint32_t *t = (uint32_t *)realloc(m->tri, (size_t)nc * 3 * sizeof(uint32_t));
        if (!t) return 0;
        m->tri = t;
        m->capt = nc;
    }
    return 1;
}

void pes6_render_bridge_capture_head(uint32_t node, int group, const float *pos, const float *nrm, const float *uv,
                                     const uint32_t *rgba, uint32_t nv,
                                     const uint32_t *tri, uint32_t nt, const float model[16],
                                     const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                     int blend, int blend_a, int blend_b, int blend_eq,
                                     int atest, int atest_ref, const render_lighting *light) {
    pes6_render_bridge *b = g_active;
    if (!b || !node || !pos || !nrm || !uv || !rgba || !tri || !model || !nv || !nt) return;
    if (!fin4(pos, (int)(nv * 3u), 1e7f) || !fin4(nrm, (int)(nv * 3u), 1e7f) || !fin4(uv, (int)(nv * 2u), 1e7f)) return;
    if (!mat_ok(model)) return;
    if (nv > 8192 || nt > 8192) return;
    int ti = htex_get(b, tex_key, abgr, w, h);
    if (ti < 0) return;
    const uint64_t ckey = b->htex[ti].key;
    bridge_head *hd = NULL, *old = NULL;
    for (int i = 0; i < BRIDGE_MAX_HEADS; i++) {
        bridge_head *e = &b->head[i];
        if (e->used && e->node == node && e->group == group) { hd = e; break; }
        if (!old || !e->used || e->stamp < old->stamp) old = e;
    }
    static int evict_log;
    if (!hd) {
        if (old && old->used && getenv("PES6_BRIDGE_LOG") && evict_log++ < 12)
            fprintf(stderr, "[head] evict node=%08X g=%d -> node=%08X g=%d frame=%u\n",
                    old->node, old->group, node, group, b->head_frame);
        hd = old;
        if (!hd) return;
        for (int i = 0; i < hd->nmat; i++) hmat_free(&hd->mat[i]);
        render_mesh_destroy(b->e, hd->mesh);
        memset(hd, 0, sizeof *hd);
        hd->used = 1; hd->node = node; hd->group = group;
    }
    hd->stamp = ++b->head_clock;
    if (hd->frame_mark != b->head_frame) {
        hd->frame_mark = b->head_frame;
        for (int i = 0; i < hd->nmat; i++) { hd->mat[i].nv = 0; hd->mat[i].nt = 0; }
        hd->model_ok = 0;
        hd->light_ok = 0;
    }
    memcpy(hd->model, model, sizeof hd->model);
    hd->model_ok = 1;
    if (light) { hd->light = *light; hd->light_ok = 1; }
    bridge_hmat *m = NULL;
    for (int i = 0; i < hd->nmat; i++) {
        bridge_hmat *e = &hd->mat[i];
        if (e->used && e->tex_key == ckey && e->tex_w == w && e->tex_h == h &&
            e->atest == (uint8_t)(atest != 0) && e->atest_ref == (uint8_t)atest_ref &&
            e->blend == (uint8_t)(blend != 0) && e->blend_a == (uint8_t)blend_a &&
            e->blend_b == (uint8_t)blend_b && e->blend_eq == (uint8_t)blend_eq) {
            m = e; break;
        }
    }
    if (!m) {
        for (int i = 0; i < hd->nmat && !m; i++) {
            bridge_hmat *e = &hd->mat[i];
            if (e->used && e->nv == 0 && e->nt == 0) m = e;
        }
        if (!m && hd->nmat < BRIDGE_MAX_HMATS) m = &hd->mat[hd->nmat++];
        if (!m) return;
        const uint32_t keep_capv = m->capv, keep_capt = m->capt;
        float *kp = m->pos, *kn = m->nrm, *ku = m->uv;
        uint8_t *kc = m->rgba; uint32_t *kt = m->tri;
        memset(m, 0, sizeof *m);
        m->pos = kp; m->nrm = kn; m->uv = ku; m->rgba = kc; m->tri = kt;
        m->capv = keep_capv; m->capt = keep_capt;
        m->used = 1; m->tex_key = ckey; m->tex_w = w; m->tex_h = h; m->htex = ti;
        m->atest = (uint8_t)(atest != 0); m->atest_ref = (uint8_t)atest_ref;
        m->blend = (uint8_t)(blend != 0); m->blend_a = (uint8_t)blend_a;
        m->blend_b = (uint8_t)blend_b; m->blend_eq = (uint8_t)blend_eq;
    } else {
        m->htex = ti;
    }
    if (!hmat_reserve(m, m->nv + nv, m->nt + nt)) return;
    const uint32_t base = m->nv;
    memcpy(m->pos + (size_t)base * 3u, pos, (size_t)nv * 3u * sizeof(float));
    memcpy(m->nrm + (size_t)base * 3u, nrm, (size_t)nv * 3u * sizeof(float));
    memcpy(m->uv + (size_t)base * 2u, uv, (size_t)nv * 2u * sizeof(float));
    for (uint32_t i = 0; i < nv; i++) {
        const uint32_t c = rgba[i];
        m->rgba[(size_t)(base + i) * 4u + 0] = (uint8_t)(c & 0xFFu);
        m->rgba[(size_t)(base + i) * 4u + 1] = (uint8_t)((c >> 8) & 0xFFu);
        m->rgba[(size_t)(base + i) * 4u + 2] = (uint8_t)((c >> 16) & 0xFFu);
        m->rgba[(size_t)(base + i) * 4u + 3] = (uint8_t)((c >> 24) & 0xFFu);
    }
    for (uint32_t k = 0; k < nt * 3u; k++) {
        const uint32_t x = tri[k];
        m->tri[(size_t)m->nt * 3u + k] = x < nv ? base + x : base;
    }
    m->nv += nv; m->nt += nt;
}

void pes6_render_bridge_capture_head_active(uint32_t node, int group, const float *pos, const float *nrm, const float *uv,
                                            const uint32_t *rgba, uint32_t nv,
                                            const uint32_t *tri, uint32_t nt, const float model[16],
                                            const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                            int blend, int blend_a, int blend_b, int blend_eq,
                                            int atest, int atest_ref, const render_lighting *light) {
    if (g_active)
        pes6_render_bridge_capture_head(node, group, pos, nrm, uv, rgba, nv, tri, nt, model, abgr, w, h,
                                        tex_key, blend, blend_a, blend_b, blend_eq, atest, atest_ref, light);
}

static int grow_f(void **p, uint32_t *cap, uint32_t need, size_t elem) {
    if (need <= *cap) return 1;
    uint32_t nc = *cap ? *cap : 256;
    while (nc < need) nc *= 2;
    void *q = realloc(*p, (size_t)nc * elem);
    if (!q) return 0;
    *p = q; *cap = nc;
    return 1;
}

static int ball_grow_verts(bridge_ball_orig *o, uint32_t need) {
    if (need <= o->capv) return 1;
    uint32_t nc = o->capv ? o->capv : 256;
    while (nc < need) nc *= 2;
    float *pos = (float *)realloc(o->pos, (size_t)nc * 3u * sizeof(float));
    if (!pos) return 0;
    o->pos = pos;
    float *nrm = (float *)realloc(o->nrm, (size_t)nc * 3u * sizeof(float));
    if (!nrm) return 0;
    o->nrm = nrm;
    float *uv = (float *)realloc(o->uv, (size_t)nc * 2u * sizeof(float));
    if (!uv) return 0;
    o->uv = uv;
    uint32_t *col = (uint32_t *)realloc(o->col, (size_t)nc * sizeof(uint32_t));
    if (!col) return 0;
    o->col = col;
    o->capv = nc;
    return 1;
}

void pes6_render_bridge_capture_ball_prim(const float *pos, const float *nrm, const float *uv,
                                          const uint32_t *rgba, uint32_t nv,
                                          const uint32_t *tri, uint32_t nt, const float model[16],
                                          const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                          int blend, int blend_a, int blend_b, int blend_eq,
                                          int atest, int atest_ref, int ztest, int zwrite,
                                          const render_lighting *light) {
    pes6_render_bridge *b = g_active;
    bridge_ball_orig *o = b ? &b->ball_orig : NULL;
    if (!o || !pos || !uv || !tri || !model || !nv || !nt) return;
    if (!fin4(pos, (int)(nv * 3u), 1e7f) || !fin4(uv, (int)(nv * 2u), 1e7f)) return;
    if (nrm && !fin4(nrm, (int)(nv * 3u), 1e7f)) nrm = NULL;
    if (!mat_ok(model)) return;
    if (!ball_grow_verts(o, o->nv + nv) ||
        !grow_f((void **)&o->idx, &o->capi, o->ni + nt * 3u, sizeof(uint32_t))) return;
    memcpy(o->pos + (size_t)o->nv * 3u, pos, (size_t)nv * 3u * sizeof(float));
    memcpy(o->uv + (size_t)o->nv * 2u, uv, (size_t)nv * 2u * sizeof(float));
    if (nrm) memcpy(o->nrm + (size_t)o->nv * 3u, nrm, (size_t)nv * 3u * sizeof(float));
    else for (uint32_t i = 0; i < nv; i++) {
        o->nrm[(size_t)(o->nv + i) * 3u] = 0.0f;
        o->nrm[(size_t)(o->nv + i) * 3u + 1] = 1.0f;
        o->nrm[(size_t)(o->nv + i) * 3u + 2] = 0.0f;
    }
    for (uint32_t i = 0; i < nv; i++) o->col[o->nv + i] = rgba ? rgba[i] : 0xFFFFFFFFu;
    for (uint32_t k = 0; k < nt * 3u; k++) o->idx[o->ni + k] = tri[k] + o->nv;
    o->nv += nv; o->ni += nt * 3u;
    memcpy(o->model, model, sizeof o->model);
    o->blend = blend != 0; o->blend_a = blend_a; o->blend_b = blend_b; o->blend_eq = blend_eq;
    o->atest = atest != 0; o->atest_ref = atest_ref;
    o->ztest = ztest != 0; o->zwrite = zwrite != 0;
    if (light) { o->light = *light; o->light_ok = 1; }
    if (abgr && w > 0 && h > 0 && (tex_key != o->tex_key || w != o->tex_w || h != o->tex_h || !o->tex_ok)) {
        uint32_t *copy = (uint32_t *)malloc((size_t)w * (size_t)h * sizeof(uint32_t));
        if (copy) {
            memcpy(copy, abgr, (size_t)w * (size_t)h * sizeof(uint32_t));
            free(o->tex_px); o->tex_px = copy; o->tex_w = w; o->tex_h = h; o->tex_key = tex_key; o->tex_ok = 1;
        }
    }
}

void pes6_render_bridge_capture_ball_prim_active(const float *pos, const float *nrm, const float *uv,
                                                 const uint32_t *rgba, uint32_t nv,
                                                 const uint32_t *tri, uint32_t nt, const float model[16],
                                                 const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                                 int blend, int blend_a, int blend_b, int blend_eq,
                                                 int atest, int atest_ref, int ztest, int zwrite,
                                                 const render_lighting *light) {
    if (g_active)
        pes6_render_bridge_capture_ball_prim(pos, nrm, uv, rgba, nv, tri, nt, model, abgr, w, h,
                                             tex_key, blend, blend_a, blend_b, blend_eq, atest,
                                             atest_ref, ztest, zwrite, light);
}

void pes6_render_bridge_set_ball_p6m(pes6_render_bridge *b, const char *path) {
    if (!b) return;
    snprintf(b->ball_path, sizeof b->ball_path, "%s", path && *path ? path : "");
    render_mesh_destroy(b->e, b->ball);
    b->ball = NULL;
    b->ball_loaded[0] = 0;
}

static bridge_face *face_entry(pes6_render_bridge *b, int db_id) {
    bridge_face *free_e = NULL;
    for (int i = 0; i < BRIDGE_MAX_FACES; i++) {
        bridge_face *f = &b->face[i];
        if (f->used && f->db_id == db_id) return f;
        if (!f->used && !free_e) free_e = f;
    }
    bridge_face *old = free_e;
    if (!old) {
        for (int i = 0; i < BRIDGE_MAX_FACES; i++)
            if (!old || b->face[i].stamp < old->stamp) old = &b->face[i];
        render_mesh_destroy(b->e, old->mesh);
        memset(old, 0, sizeof *old);
    }
    old->used = 1; old->db_id = db_id;
    return old;
}

void pes6_render_bridge_capture_face(pes6_render_bridge *b, int db_id, const float world[12],
                                     const float morph[15], const float eye_uv[4],
                                     const float eye_ref[4], const render_lighting *light) {
    if (!b || db_id <= 0 || !world) return;
    if (!fin4(world, 12, 1e7f)) return;
    bridge_face *f = face_entry(b, db_id);
    if (!f) return;
    /* GE mesh_draw: la cabeza se dibuja con el tamano medio de sus tres ejes (anula el
     * estiramiento de Editar) y en unidades int16/32768; el puente copia esa misma cuenta. */
    float w[12];
    memcpy(w, world, sizeof w);
    float len[3];
    for (int k = 0; k < 3; k++)
        len[k] = sqrtf(w[k * 3] * w[k * 3] + w[k * 3 + 1] * w[k * 3 + 1] +
                       w[k * 3 + 2] * w[k * 3 + 2]);
    const float mean = cbrtf(len[0] * len[1] * len[2]);
    if (mean > 0.0f && len[0] > 0.0f && len[1] > 0.0f && len[2] > 0.0f)
        for (int k = 0; k < 9; k++) w[k] = world[k] * (mean / len[k / 3]);
    const float sc = 1.0f / 32768.0f;
    memset(f->model, 0, sizeof f->model);
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++) f->model[c * 4 + r] = w[c * 3 + r] * sc;
    f->model[12] = w[9]; f->model[13] = w[10]; f->model[14] = w[11]; f->model[15] = 1.0f;
    for (int i = 0; i < 15; i++) f->morph[i] = morph ? morph[i] : 0.0f;
    for (int i = 0; i < 4; i++) f->eye_uv[i] = eye_uv ? eye_uv[i] : (i < 2 ? 1.0f : 0.0f);
    for (int i = 0; i < 4; i++) f->eye_ref[i] = eye_ref ? eye_ref[i] : 0.0f;
    if (light) { f->light = *light; f->light_ok = 1; }
    f->captured = 1;
    f->stamp = ++b->face_clock;
}

void pes6_render_bridge_capture_face_active(int db_id, const float world[12],
                                            const float morph[15], const float eye_uv[4],
                                            const float eye_ref[4], const render_lighting *light) {
    if (g_active)
        pes6_render_bridge_capture_face(g_active, db_id, world, morph, eye_uv, eye_ref, light);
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
        cloth_free(b->body[i].cloth);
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
    b->shadow_on = 1;
    { const char *sh = getenv("PES6_SHADOWS"); if (sh && sh[0] == '0') b->shadow_on = 0; }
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
    render_mesh_destroy(b->e, b->ball_orig.mesh);
    b->ball_orig.mesh = NULL;
    free(b->shadow_v);
    for (int i = 0; i < BRIDGE_MAX_HEADS; i++) {
        for (int k = 0; k < b->head[i].nmat; k++) hmat_free(&b->head[i].mat[k]);
        render_mesh_destroy(b->e, b->head[i].mesh);
    }
    for (int i = 0; i < BRIDGE_MAX_HTEX; i++) free(b->htex[i].px);
    free(b->ht_pos); free(b->ht_nrm); free(b->ht_uv); free(b->ht_rgba);
    free(b->sh_grid); free(b->sh_blob);
    free(b->ball_orig.pos); free(b->ball_orig.nrm); free(b->ball_orig.uv);
    free(b->ball_orig.col); free(b->ball_orig.idx); free(b->ball_orig.tex_px);
    for (int i = 0; i < b->ovcap; i++) free(b->ov[i].v);
    free(b->ov);
    for (int i = 0; i < BRIDGE_MAX_OVTEX; i++) {
        if (b->ovtex[i].tex) render_texture_destroy(b->e, b->ovtex[i].tex);
        free(b->ovtex[i].px);
    }
    for (int i = 0; i < BRIDGE_MAX_FACES; i++) {
        render_mesh_destroy(b->e, b->face[i].mesh);
        b->face[i].mesh = NULL;
    }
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

static void cloth_free(bridge_cloth *c) {
    if (!c) return;
    for (int i = 0; i < 2; i++) {
        if (c->state[i]) p6mcloth_state_free(c->state[i]);
        if (c->cloth[i]) p6mcloth_free(c->cloth[i]);
    }
    p6m_model_free(&c->M);
    free(c->kind); free(c->parent); free(c->t1); free(c->local); free(c->inv_bind);
    free(c->live); free(c->pose); free(c->done);
    free(c->node_v[0]); free(c->node_v[1]);
    free(c);
}

static void cloth_trs(const float t[3], const float q[4], const float s[3], float m[16]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float l = sqrtf(x * x + y * y + z * z + w * w);
    if (l < 1e-12f) { x = y = z = 0.0f; w = 1.0f; l = 1.0f; }
    x /= l; y /= l; z /= l; w /= l;
    memset(m, 0, 64);
    m[0] = (1 - 2 * y * y - 2 * z * z) * s[0]; m[1] = (2 * x * y + 2 * z * w) * s[0]; m[2] = (2 * x * z - 2 * y * w) * s[0];
    m[4] = (2 * x * y - 2 * z * w) * s[1]; m[5] = (1 - 2 * x * x - 2 * z * z) * s[1]; m[6] = (2 * y * z + 2 * x * w) * s[1];
    m[8] = (2 * x * z + 2 * y * w) * s[2]; m[9] = (2 * y * z - 2 * x * w) * s[2]; m[10] = (1 - 2 * x * x - 2 * y * y) * s[2];
    m[12] = t[0]; m[13] = t[1]; m[14] = t[2]; m[15] = 1.0f;
}

/* Crea la tela de un cuerpo a partir del P6M ya subdividido (M) y guarda una copia minima del
 * modelo y el mapa de huesos t1_NN/t2_NN para calcular la pose desde el rig vivo. */
static bridge_cloth *cloth_prepare(const p6m_model *M, int loose_ok) {
    if (!M || !M->nv || !M->nt || !M->pos || !M->joints || !M->weights || !M->bones) return NULL;
    bridge_cloth *c = (bridge_cloth *)calloc(1, sizeof *c);
    if (!c) return NULL;
    p6m_model *C = &c->M;
    C->nv = M->nv; C->nt = M->nt; C->nsec = M->nsec; C->nbones = M->nbones;
    C->pos = (float *)malloc((size_t)M->nv * 3u * sizeof(float));
    C->joints = (uint8_t *)malloc((size_t)M->nv * 4u);
    C->weights = (uint8_t *)malloc((size_t)M->nv * 4u);
    C->idx = (uint32_t *)malloc((size_t)M->nt * 3u * sizeof(uint32_t));
    C->sec = (p6m_section *)calloc(M->nsec, sizeof *C->sec);
    c->nbones = M->nbones;
    c->kind = (uint8_t *)calloc(M->nbones, 1);
    c->parent = (uint32_t *)malloc((size_t)M->nbones * sizeof(uint32_t));
    c->t1 = (int *)malloc((size_t)M->nbones * sizeof(int));
    c->local = (float (*)[16])calloc(M->nbones, 16 * sizeof(float));
    c->inv_bind = (float (*)[16])calloc(M->nbones, 16 * sizeof(float));
    c->live = (float *)calloc((size_t)M->nbones, 16 * sizeof(float));
    c->pose = (float *)calloc((size_t)M->nbones, 16 * sizeof(float));
    c->done = (uint8_t *)calloc(M->nbones, 1);
    if (!C->pos || !C->joints || !C->weights || !C->idx || !C->sec || !c->kind || !c->parent || !c->t1 ||
        !c->local || !c->inv_bind || !c->live || !c->pose || !c->done) {
        cloth_free(c); return NULL;
    }
    memcpy(C->pos, M->pos, (size_t)M->nv * 3u * sizeof(float));
    memcpy(C->joints, M->joints, (size_t)M->nv * 4u);
    memcpy(C->weights, M->weights, (size_t)M->nv * 4u);
    memcpy(C->idx, M->idx, (size_t)M->nt * 3u * sizeof(uint32_t));
    memcpy(C->sec, M->sec, (size_t)M->nsec * sizeof(p6m_section));
    unsigned seen = 0;
    int rig_ok = 1;
    for (uint32_t i = 0; i < M->nbones; i++) {
        int idx = -1;
        if (sscanf(M->bones[i].name, "t1_%d", &idx) == 1 && idx >= 0 && idx < 19) {
            c->kind[i] = 1; c->t1[i] = idx; seen |= 1u << idx;
        } else if (sscanf(M->bones[i].name, "t2_%d", &idx) == 1) {
            if (M->bones[i].parent >= M->nbones) { rig_ok = 0; break; }
            c->kind[i] = 2; c->t1[i] = -1;
            cloth_trs(M->bones[i].t, M->bones[i].r, M->bones[i].s, c->local[i]);
            c->local[i][12] /= 2048.0f; c->local[i][13] /= 2048.0f; c->local[i][14] /= 2048.0f;
        } else { rig_ok = 0; break; }
        c->parent[i] = M->bones[i].parent;
        memcpy(c->inv_bind[i], M->bones[i].inv_bind, 16 * sizeof(float));
    }
    if (!rig_ok || seen != 0x7FFFFu) { cloth_free(c); return NULL; }
    (void)loose_ok;
    for (int loose = 0; loose < 2; loose++) {
        c->cloth[loose] = p6mcloth_build(C, loose);
        if (!c->cloth[loose]) continue;
        const uint32_t nn = p6mcloth_nodes(c->cloth[loose]);
        c->node_v[loose] = (uint32_t *)malloc((size_t)(nn ? nn : 1) * sizeof(uint32_t));
        if (!c->node_v[loose]) { p6mcloth_free(c->cloth[loose]); c->cloth[loose] = NULL; continue; }
        c->node_n[loose] = nn;
        for (uint32_t i = 0; i < nn; i++) c->node_v[loose][i] = p6mcloth_node_vertex(c->cloth[loose], i);
    }
    if (!c->cloth[0] && !c->cloth[1]) { cloth_free(c); return NULL; }
    return c;
}

#define CLOTH_MAX_JOBS 64
#define CLOTH_MAX_THREADS 4
typedef struct {
    const p6mcloth *pc;
    p6mcloth_state *st;
    const float *pose;
    uint64_t vblank;
} cloth_job;

static struct {
    int init, threads;
    pthread_t tid[CLOTH_MAX_THREADS];
    pthread_mutex_t mu, done_mu;
    pthread_cond_t work, done;
    cloth_job jobs[CLOTH_MAX_JOBS];
    int n, next, finished;
    unsigned gen, seen;
    int quit;
} g_cw = {
    .mu = PTHREAD_MUTEX_INITIALIZER,
    .done_mu = PTHREAD_MUTEX_INITIALIZER,
    .work = PTHREAD_COND_INITIALIZER,
    .done = PTHREAD_COND_INITIALIZER,
};

static void *cloth_worker(void *arg) {
    (void)arg;
    unsigned seen = 0;
    for (;;) {
        pthread_mutex_lock(&g_cw.mu);
        while (!g_cw.quit && g_cw.gen == seen) pthread_cond_wait(&g_cw.work, &g_cw.mu);
        if (g_cw.quit) { pthread_mutex_unlock(&g_cw.mu); return NULL; }
        seen = g_cw.gen;
        pthread_mutex_unlock(&g_cw.mu);
        for (;;) {
            pthread_mutex_lock(&g_cw.mu);
            if (g_cw.next >= g_cw.n) { pthread_mutex_unlock(&g_cw.mu); break; }
            const int i = g_cw.next++;
            pthread_mutex_unlock(&g_cw.mu);
            const cloth_job *j = &g_cw.jobs[i];
            p6mcloth_step(j->pc, j->st, j->pose, j->vblank);
            pthread_mutex_lock(&g_cw.done_mu);
            g_cw.finished++;
            if (g_cw.finished >= g_cw.n) pthread_cond_signal(&g_cw.done);
            pthread_mutex_unlock(&g_cw.done_mu);
        }
    }
}

/* Hilos del paso de tela del puente (PES6_CLOTH_THREADS, 0 = serie). Por cuadro
 * se entregan los trabajos de todos los cuerpos y se espera su fin: el resultado
 * es el mismo que en serie, sin retraso de cuadro. */
static void cloth_pool_init(void) {
    if (g_cw.init) return;
    g_cw.init = 1;
    const char *e = getenv("PES6_CLOTH_THREADS");
    int nt = e && *e ? atoi(e) : 2;
    if (nt < 0) nt = 0;
    if (nt > CLOTH_MAX_THREADS) nt = CLOTH_MAX_THREADS;
    for (int i = 0; i < nt; i++) {
        if (pthread_create(&g_cw.tid[i], NULL, cloth_worker, NULL) == 0) {
            pthread_detach(g_cw.tid[i]);
            g_cw.threads++;
        } else break;
    }
}

static void cloth_run_jobs(const cloth_job *jobs, int n) {
    if (n <= 0) return;
    cloth_pool_init();
    if (g_cw.threads <= 0) {
        for (int i = 0; i < n; i++)
            p6mcloth_step(jobs[i].pc, jobs[i].st, jobs[i].pose, jobs[i].vblank);
        return;
    }
    pthread_mutex_lock(&g_cw.mu);
    memcpy(g_cw.jobs, jobs, (size_t)n * sizeof *jobs);
    g_cw.n = n;
    g_cw.next = 0;
    g_cw.finished = 0;
    g_cw.gen++;
    pthread_cond_broadcast(&g_cw.work);
    pthread_mutex_unlock(&g_cw.mu);
    pthread_mutex_lock(&g_cw.done_mu);
    while (g_cw.finished < n) pthread_cond_wait(&g_cw.done, &g_cw.done_mu);
    pthread_mutex_unlock(&g_cw.done_mu);
}

static void cloth_pose(bridge_cloth *c, const float *t1w, int low13) {
    memset(c->done, 0, c->nbones);
    for (uint32_t i = 0; i < c->nbones; i++) {
        if (c->kind[i] != 1) continue;
        memcpy(c->live + 16 * (size_t)i, t1w + 16 * (size_t)c->t1[i], 16 * sizeof(float));
        c->done[i] = 1;
    }
    uint32_t left = 0;
    for (uint32_t i = 0; i < c->nbones; i++) if (!c->done[i]) left++;
    for (uint32_t pass = 0; pass < c->nbones && left; pass++) {
        int progress = 0;
        for (uint32_t i = 0; i < c->nbones; i++) {
            if (c->done[i] || c->kind[i] != 2) continue;
            const uint32_t par = c->parent[i];
            if (par >= c->nbones || !c->done[par]) continue;
            mat4_mul(c->live + 16 * (size_t)i, c->live + 16 * (size_t)par, c->local[i]);
            c->done[i] = 1; left--; progress = 1;
        }
        if (!progress) break;
    }
    if (left) return;
    for (uint32_t i = 0; i < c->nbones; i++) {
        float m2[16];
        memcpy(m2, c->live + 16 * (size_t)i, sizeof m2);
        for (int k = 0; k < 12; k++) m2[k] /= 2048.0f;
        mat4_mul(c->pose + 16 * (size_t)i, m2, c->inv_bind[i]);
    }
    if (low13) {
        for (uint32_t i = 0; i < c->nbones; i++) {
            if (c->kind[i] != 1) continue;
            const int j = c->t1[i];
            if (j <= 11 || j == 16) continue;
            uint32_t p = c->parent[i];
            while (p < c->nbones) {
                if (c->kind[p] == 1 && (c->t1[p] <= 11 || c->t1[p] == 16)) break;
                p = c->parent[p];
            }
            if (p < c->nbones) memcpy(c->pose + 16 * (size_t)i, c->pose + 16 * (size_t)p, 16 * sizeof(float));
        }
    }
}

/* Piezas de una cabeza P6M en el orden en que faces.c las encadena (base, pelo, boca,
 * ojos, oclusion, eyeline, pestanas). */
enum { FACE_P_FACE = 0, FACE_P_HAIR, FACE_P_MOUTH, FACE_P_EYES, FACE_P_OCCL,
       FACE_P_LINE, FACE_P_LASH, FACE_P_N };

static void face_mat_setup(p6m_mat *m, int tex, int atest_ref, int blend, const char *name) {
    p6m_mat_default(m);
    snprintf(m->name, sizeof m->name, "%s", name);
    m->tex = tex;
    m->atest = 1; m->atest_func = 7;
    m->atest_ref = (uint8_t)(atest_ref ? atest_ref : 0x80);
    m->atest_mask = 0xFF;
    m->blend = (uint8_t)(blend ? 1 : 0);
    m->blend_a = 2; m->blend_b = 3; m->blend_eq = 0; m->cull = 0;
    m->uv_scale[0] = m->uv_scale[1] = 1.0f;
    m->uv_offset[0] = m->uv_offset[1] = 0.0f;
}

/* Construye una malla multi-material con una cabeza pes6_mesh (cara + pelo + boca + ojos +
 * eyeline + pestanas + oclusion) y sus 15 morphs. Los ojos van partidos por lado (z<=0 / z>0)
 * con su propia transformacion UV de mirada (material uv_scale/uv_offset que fija el cuadro). */
static render_mesh *face_mesh_from_pes6(pes6_render_bridge *b, const pes6_mesh *base,
                                        int eye_mat[2], char *err, size_t errlen) {
    eye_mat[0] = eye_mat[1] = -1;
    if (!base) return NULL;
    const pes6_mesh *parts[FACE_P_N] = { base, base->hair, base->mouth, base->eyes,
                                         base->eyeoccl, base->eyeline, base->eyelash };
    static const char *const pname[FACE_P_N] = { "cara", "pelo", "boca", "ojos",
                                                 "oclusion", "eyeline", "pestanas" };
    int inc[FACE_P_N] = { 0 };
    const uint32_t *tpx[FACE_P_N] = { 0 };
    int tw[FACE_P_N] = { 0 }, th[FACE_P_N] = { 0 }, tidx[FACE_P_N];
    uint32_t voff[FACE_P_N] = { 0 };
    memset(tidx, 0xFF, sizeof tidx);
    uint64_t nv_tot = 0, nt_tot = 0;
    int ntex = 0, tex_piece[FACE_P_N];
    for (int i = 0; i < FACE_P_N; i++) {
        const pes6_mesh *p = parts[i];
        if (!p || !p->v || !p->nv || !p->idx || !p->nt) continue;
        const uint32_t *px = pes6_mesh_texture(p, &tw[i], &th[i]);
        const int has_tex = px && tw[i] > 0 && th[i] > 0;
        if (i != FACE_P_FACE && !has_tex) continue;      /* faces.c no encadena piezas sin textura */
        inc[i] = 1;
        voff[i] = (uint32_t)nv_tot;
        nv_tot += p->nv;
        nt_tot += p->nt;
        if (has_tex) {
            tpx[i] = px;
            tidx[i] = ntex;
            tex_piece[ntex++] = i;
        } else {
            tw[i] = th[i] = 0;
        }
    }
    if (!nv_tot || !nt_tot) return NULL;
    typedef struct { int piece, side; } fgroup;
    fgroup grp[24];
    int ng = 0;
    int eye_tris[2] = { 0, 0 };
    if (inc[FACE_P_EYES]) {
        const pes6_mesh *p = parts[FACE_P_EYES];
        for (uint32_t k = 0; k + 2 < p->nt * 3u; k += 3) {
            const uint32_t ia = p->idx[k], ib = p->idx[k + 1], ic = p->idx[k + 2];
            if (ia >= p->nv || ib >= p->nv || ic >= p->nv) continue;
            const int sa = p->v[(size_t)ia * 8u + 2] > 0.0f;
            const int sb = p->v[(size_t)ib * 8u + 2] > 0.0f;
            const int sc = p->v[(size_t)ic * 8u + 2] > 0.0f;
            if (sa != sb || sa != sc) {
                if (err && errlen) snprintf(err, errlen, "render_bridge: cara %d: triangulo de ojos cruza z=0", base->id);
                return NULL;
            }
            eye_tris[sa]++;
        }
    }
    for (int i = 0; i < FACE_P_N && ng < 24; i++) {
        if (!inc[i]) continue;
        if (i == FACE_P_EYES) {
            for (int side = 0; side < 2 && ng < 24; side++)
                if (eye_tris[side]) grp[ng++] = (fgroup){ i, side };
        } else {
            grp[ng++] = (fgroup){ i, -1 };
        }
    }
    if (!ng) return NULL;
    uint64_t idx_cap = 0;
    for (int g = 0; g < ng; g++) idx_cap += (uint64_t)parts[grp[g].piece]->nt * 3u;
    p6m_model M;
    p6m_model_init(&M);
    M.nv = (uint32_t)nv_tot; M.nt = (uint32_t)(idx_cap / 3u);
    M.profile = P6M_PROFILE_FULL;
    M.pos = (float *)malloc((size_t)M.nv * 3u * sizeof(float));
    M.nrm = (float *)malloc((size_t)M.nv * 3u * sizeof(float));
    M.uv = (float *)malloc((size_t)M.nv * 2u * sizeof(float));
    M.rgba = (uint8_t *)malloc((size_t)M.nv * 4u);
    M.idx = (uint32_t *)malloc((size_t)idx_cap * sizeof(uint32_t));
    M.nmats = (uint32_t)ng; M.nsec = (uint32_t)ng;
    M.mats = (p6m_mat *)calloc((size_t)ng, sizeof *M.mats);
    M.sec = (p6m_section *)calloc((size_t)ng, sizeof *M.sec);
    M.ntex = (uint32_t)ntex;
    M.tex = ntex ? (p6m_tex *)calloc((size_t)ntex, sizeof *M.tex) : NULL;
    if (!M.pos || !M.nrm || !M.uv || !M.rgba || !M.idx || !M.mats || !M.sec || (ntex && !M.tex)) {
        p6m_model_free(&M); return NULL;
    }
    for (int i = 0; i < FACE_P_N; i++) {
        if (!inc[i]) continue;
        const pes6_mesh *p = parts[i];
        for (uint32_t k = 0; k < p->nv; k++) {
            const float *v = p->v + (size_t)k * 8u;
            const uint32_t o = voff[i] + k;
            for (int a = 0; a < 3; a++) {
                M.pos[3u * o + (uint32_t)a] = v[a];
                M.nrm[3u * o + (uint32_t)a] = v[5 + a];
            }
            M.uv[2u * o] = v[3]; M.uv[2u * o + 1] = v[4];
            M.rgba[4u * o] = M.rgba[4u * o + 1] = M.rgba[4u * o + 2] = M.rgba[4u * o + 3] = 255;
        }
    }
    for (int t = 0; t < ntex; t++) {
        const int i = tex_piece[t];
        p6m_tex *tx = &M.tex[t];
        tx->w = tw[i]; tx->h = th[i]; tx->fmt = 0;
        tx->len = (size_t)tx->w * (size_t)tx->h * 4u;
        tx->data = (uint8_t *)malloc(tx->len);
        if (!tx->data) { p6m_model_free(&M); return NULL; }
        for (size_t k = 0; k < (size_t)tx->w * (size_t)tx->h; k++) {
            const uint32_t c = tpx[i][k];
            tx->data[4u * k + 0] = (uint8_t)(c & 0xFFu);
            tx->data[4u * k + 1] = (uint8_t)((c >> 8) & 0xFFu);
            tx->data[4u * k + 2] = (uint8_t)((c >> 16) & 0xFFu);
            tx->data[4u * k + 3] = (uint8_t)((c >> 24) & 0xFFu);
        }
    }
    int g_write[24];
    uint32_t out_idx = 0;
    for (int g = 0; g < ng; g++) {
        const int i = grp[g].piece, side = grp[g].side;
        const pes6_mesh *p = parts[i];
        const int atest_ref = p->atest_ref ? p->atest_ref : 0x80;
        const int blend = p->blend ? 1 : 0;
        const int write = !blend;
        g_write[g] = write;
        face_mat_setup(&M.mats[g], tidx[i], atest_ref, blend, pname[i]);
        p6m_section *sec = &M.sec[g];
        sec->node = 8; sec->cat = 0; sec->mat = (uint32_t)g;
        sec->first_index = out_idx;
        const uint32_t first = out_idx;
        for (uint32_t k = 0; k + 2 < p->nt * 3u; k += 3) {
            const uint32_t ia = p->idx[k], ib = p->idx[k + 1], ic = p->idx[k + 2];
            if (ia >= p->nv || ib >= p->nv || ic >= p->nv) continue;
            if (i == FACE_P_EYES) {
                const int s = p->v[(size_t)ia * 8u + 2] > 0.0f;
                if (s != side) continue;
            }
            M.idx[out_idx++] = voff[i] + ia;
            M.idx[out_idx++] = voff[i] + ib;
            M.idx[out_idx++] = voff[i] + ic;
        }
        sec->index_count = out_idx - first;
        if (i == FACE_P_EYES && side >= 0) eye_mat[side] = g;
    }
    M.nt = out_idx / 3u;
    /* 15 gestos faciales: se conservan los indices aunque algun canal quede vacio. */
    M.morph = (p6m_morph_chan *)calloc(PES6_MORPHS, sizeof *M.morph);
    if (!M.morph) { p6m_model_free(&M); return NULL; }
    uint32_t total_delta = 0;
    for (int g = 0; g < PES6_MORPHS; g++) {
        p6m_morph_chan *ch = &M.morph[g];
        snprintf(ch->name, sizeof ch->name, "gesture_%d", g);
        ch->flags = P6M_MORPH_POS; ch->weight = 0.0f;
        uint32_t cnt = 0;
        for (int i = 0; i < FACE_P_N; i++) {
            const pes6_mesh *p = parts[i];
            if (!inc[i] || !p->morph) continue;
            for (uint32_t v = 0; v < p->nv; v++) {
                const float *d = p->morph + ((size_t)g * p->nv + v) * 3u;
                if (d[0] != 0.0f || d[1] != 0.0f || d[2] != 0.0f) cnt++;
            }
        }
        ch->count = cnt;
        if (!cnt) continue;
        ch->vidx = (uint32_t *)malloc((size_t)cnt * sizeof(uint32_t));
        ch->dv = (float *)malloc((size_t)cnt * 3u * sizeof(float));
        if (!ch->vidx || !ch->dv) { p6m_model_free(&M); return NULL; }
        uint32_t k = 0;
        for (int i = 0; i < FACE_P_N; i++) {
            const pes6_mesh *p = parts[i];
            if (!inc[i] || !p->morph) continue;
            for (uint32_t v = 0; v < p->nv; v++) {
                const float *d = p->morph + ((size_t)g * p->nv + v) * 3u;
                if (d[0] == 0.0f && d[1] == 0.0f && d[2] == 0.0f) continue;
                ch->vidx[k] = voff[i] + v;
                ch->dv[3u * k] = d[0]; ch->dv[3u * k + 1] = d[1]; ch->dv[3u * k + 2] = d[2];
                k++;
            }
        }
        total_delta += cnt;
    }
    if (!total_delta) { free(M.morph); M.morph = NULL; M.nmorph = 0; }
    else M.nmorph = PES6_MORPHS;
    char label[64];
    snprintf(label, sizeof label, "face_%d", base->id);
    render_mesh *rm = render_mesh_from_model(b->e, &M, label, err, errlen);
    if (!rm) return NULL;
    for (int g = 0; g < ng; g++) {
        if (render_mesh_set_material_depth(b->e, rm, (uint32_t)g, 1, g_write[g], err, errlen) != 0) {
            render_mesh_destroy(b->e, rm); return NULL;
        }
    }
    return rm;
}

static int model_has_inner(const p6m_model *M, uint64_t want) {
    for (uint32_t s = 0; s < M->nsec; s++) {
        const p6m_section *sec = &M->sec[s];
        if (sec->node != 0x65 || sec->cat >= 64) continue;
        if (!((want >> sec->cat) & 1ull)) continue;
        if (sec->first_index + sec->index_count <= (uint64_t)M->nt * 3u && sec->index_count >= 3) return 1;
    }
    return 0;
}

/* Color dominante de las mangas de la camiseta con la textura/UV capturados del GE (mismo
 * calculo que p6mbody.c sleeve_probe + ge.c probe + pes6_inner_dominant). */
static uint32_t inner_color_for(pes6_render_bridge *b, int db_id, const p6m_model *M, uint64_t cats) {
    const bridge_btex *sh = btex_find(b, db_id, 0x68);
    if (!sh) return 0;
    const bridge_tex *tx = &b->btex_mem[sh->tex];
    if (!tx->used || !tx->px || tx->w <= 0 || tx->h <= 0) return 0;
    const uint64_t sleeve = (1ull << 3) | (1ull << 4) | (1ull << 31) | (1ull << 32) | (1ull << 33);
    float probe[256][2];
    uint32_t n = 0;
    for (uint32_t s = 0; s < M->nsec && n < 256; s++) {
        const p6m_section *sec = &M->sec[s];
        if (sec->node != 0x68 || sec->cat >= 64) continue;
        if (!((cats >> sec->cat) & 1ull) || !((sleeve >> sec->cat) & 1ull)) continue;
        if ((uint64_t)sec->first_index + sec->index_count > (uint64_t)M->nt * 3u) continue;
        for (uint32_t k = 0; k + 2 < sec->index_count && n < 256; k += 3) {
            const uint32_t *ix = M->idx + sec->first_index + k;
            if (ix[0] >= M->nv || ix[1] >= M->nv || ix[2] >= M->nv) continue;
            for (int c = 0; c < 2; c++)
                probe[n][c] = (M->uv[2u * ix[0] + (uint32_t)c] + M->uv[2u * ix[1] + (uint32_t)c] +
                               M->uv[2u * ix[2] + (uint32_t)c]) / 3.0f;
            n++;
        }
    }
    if (!n) return 0;
    uint32_t texel[256];
    for (uint32_t i = 0; i < n; i++) {
        const float u = (1.0f + probe[i][0] / 8.0f) * sh->su + sh->ou;
        const float v = (1.0f + probe[i][1] / 8.0f) * sh->sv + sh->ov;
        int x = (int)floorf(u * (float)tx->w);
        int y = (int)floorf(v * (float)tx->h);
        if (sh->clamp_u) { if (x < 0) x = 0; else if (x >= tx->w) x = tx->w - 1; }
        else x &= tx->w - 1;
        if (sh->clamp_v) { if (y < 0) y = 0; else if (y >= tx->h) y = tx->h - 1; }
        else y &= tx->h - 1;
        texel[i] = tx->px[y * tx->w + x];
    }
    return pes6_inner_dominant(texel, n);
}

/* Crea la malla P6M del cuerpo con una textura/material por grupo de nodos capturados del GE.
 * Si el jugador tiene inner (inner.c) y color de manga, las piezas 54/55 sustituyen a la piel
 * de brazos/munecas con la textura de arrugas propia. */
static render_mesh *body_from_captures(pes6_render_bridge *b, int db_id, const char *path,
                                       uint64_t cats, int inner_on, int *inner_used,
                                       bridge_cloth **cloth_out, char *err, size_t errlen) {
    if (inner_used) *inner_used = 0;
    if (cloth_out) *cloth_out = NULL;
    p6m_model M;
    char e0[256] = "";
    if (p6m_file_load(path, &M, e0, sizeof e0) != 0) {
        if (err && errlen) snprintf(err, errlen, "render_bridge: cuerpo %s: %s", path, e0);
        return NULL;
    }
    if (!M.nv || !M.nt || !M.sec || !M.nsec || !M.mats) { p6m_model_free(&M); return NULL; }
    const int prepared = pes6_inner_prepare(&M);
    const int sub_cloth = !getenv("PES6_NO_CLOTH") && p6mcloth_subdivide(&M);
    int use_inner = 0;
    uint64_t skin65_cats = cats, inner_bits = 0;
    uint32_t inner_color = 0;
    if (inner_on && prepared && pes6_inner_get(db_id)) {
        inner_color = inner_color_for(b, db_id, &M, cats);
        if (inner_color) {
            /* La piel y el inner solo existen en el nodo 0x65: no hay que quitar las
             * categorias 3/31 del nodo 0x68, que son las mangas de la camiseta. */
            uint64_t skin = cats;
            const uint64_t want = pes6_inner_split(&skin);
            if (want && model_has_inner(&M, want)) {
                inner_bits = want; skin65_cats = skin; use_inner = 1;
            }
        }
    }
    typedef struct { int node, tex; float su, sv, ou, ov; uint8_t blend, blend_a, blend_b, blend_eq, atest, atest_ref; } bgrp;
    bgrp grp[64];
    int ngrp = 0;
    int bnode[BRIDGE_MAX_BTEX], bmat[BRIDGE_MAX_BTEX], nb = 0;
    const int maxg = (int)(sizeof grp / sizeof grp[0]);
    for (int i = 0; i < BRIDGE_MAX_BTEX; i++) {
        const bridge_btex *e = &b->btex[i];
        if (!e->used || e->db_id != db_id || !e->node || e->node >= 0x10000) continue;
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
    p6m_section *nsec = (p6m_section *)calloc(M.nsec, sizeof *nsec);
    if (!nsec) { p6m_model_free(&M); return NULL; }
    uint32_t nk = 0;
    for (uint32_t s = 0; s < M.nsec; s++) {
        const p6m_section *sec = &M.sec[s];
        if ((uint64_t)sec->first_index + sec->index_count > (uint64_t)M.nt * 3u) continue;
        int g = -1;
        if (use_inner && sec->node == 0x65 && sec->cat < 64 && ((inner_bits >> sec->cat) & 1ull)) {
            g = ngrp;                                     /* material del inner */
        } else {
            const uint64_t scats = (use_inner && sec->node == 0x65) ? skin65_cats : cats;
            if (sec->cat >= 64 || !((scats >> sec->cat) & 1ull)) continue;
            for (int i = 0; i < nb; i++) if (bnode[i] == (int)sec->node) { g = bmat[i]; break; }
            if (g < 0) continue;
        }
        nsec[nk] = *sec;
        nsec[nk].mat = (uint32_t)g;
        nk++;
    }
    if (!nk) { free(nsec); p6m_model_free(&M); return NULL; }
    const int ntex_n = ngrp + (use_inner ? 1 : 0);
    p6m_mat *nm = (p6m_mat *)calloc((size_t)ntex_n, sizeof *nm);
    p6m_tex *nt = (p6m_tex *)calloc((size_t)ntex_n, sizeof *nt);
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
    if (use_inner) {
        uint32_t *buf = (uint32_t *)malloc((size_t)INNER_TW * INNER_TH * sizeof *buf);
        if (!buf) { for (int k = 0; k < ngrp; k++) free(nt[k].data); free(nsec); free(nm); free(nt); p6m_model_free(&M); return NULL; }
        pes6_inner_texture(inner_color, buf);
        p6m_tex *tx = &nt[ngrp];
        tx->w = INNER_TW; tx->h = INNER_TH; tx->fmt = 0; tx->len = (size_t)INNER_TW * INNER_TH * 4u;
        if (!bgr_to_rgba(buf, INNER_TW, INNER_TH, &tx->data)) {
            free(buf); for (int k = 0; k < ngrp; k++) free(nt[k].data); free(nsec); free(nm); free(nt); p6m_model_free(&M); return NULL;
        }
        free(buf);
        p6m_mat *m = &nm[ngrp];
        snprintf(m->name, sizeof m->name, "inner");
        m->tex = ngrp;
        m->atest = 1; m->atest_func = 7; m->atest_ref = 0x80; m->atest_mask = 0xFF;
        m->blend = 0; m->blend_a = 2; m->blend_b = 3; m->blend_eq = 0; m->cull = 0;
        m->uv_scale[0] = m->uv_scale[1] = 1.0f;
        m->uv_offset[0] = m->uv_offset[1] = 0.0f;
        m->base_color[0] = m->base_color[1] = m->base_color[2] = m->base_color[3] = 1.0f;
    }
    bridge_cloth *bc = sub_cloth ? cloth_prepare(&M, 1) : NULL;
    free(M.sec); M.sec = nsec; M.nsec = nk;
    free(M.mats); M.mats = nm; M.nmats = (uint32_t)ntex_n;
    for (uint32_t k = 0; k < M.ntex; k++) free(M.tex[k].data);
    free(M.tex); M.tex = nt; M.ntex = (uint32_t)ntex_n;
    M.profile = P6M_PROFILE_FULL;
    char label[64];
    snprintf(label, sizeof label, "body_textured_%d", db_id);
    render_mesh *rm = render_mesh_from_model(b->e, &M, label, err, errlen);
    if (!rm) { cloth_free(bc); return NULL; }
    if (inner_used) *inner_used = use_inner;
    if (cloth_out) *cloth_out = bc; else cloth_free(bc);
    return rm;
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
    const uint64_t tex_sig = have_tex ? btex_player_sig(b, db_id) : 0;
    const int inner_on = db_id > 0 && pes6_inner_get(db_id);
    bridge_body *bb = &b->body[i];
    if (bb->mesh && bb->model == model && bb->cats == cats && bb->node == node &&
        bb->tex_sig == tex_sig && bb->textured == have_tex &&
        bb->inner_on == inner_on) return 0;
    render_mesh_destroy(b->e, bb->mesh);
    cloth_free(bb->cloth);
    memset(bb, 0, sizeof *bb);
    bb->model = -1;
    char path[1400];
    snprintf(path, sizeof path, "%s/assets/bodies/body%04d.p6m", b->root, 996 + model);
    char e1[256] = "";
    render_mesh *m = NULL;
    bridge_cloth *bc = NULL;
    int textured = 0, inner_used = 0;
    if (have_tex) {
        m = body_from_captures(b, db_id, path, cats, inner_on, &inner_used, &bc, e1, sizeof e1);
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
    bb->textured = have_tex; bb->tex_sig = tex_sig;
    bb->inner_on = inner_on; bb->inner = inner_used; bb->cloth = bc;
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

static uint64_t ball_orig_hash(const bridge_ball_orig *o) {
    uint64_t h = 1469598103934665603ull;
#define BH(v) do { const uint8_t *_p = (const uint8_t *)&(v); for (size_t _i = 0; _i < sizeof(v); _i++) h = (h ^ _p[_i]) * 1099511628211ull; } while (0)
    BH(o->nv); BH(o->ni);
    for (size_t i = 0; i < (size_t)o->nv * 3u; i++) { const float v = o->pos[i]; BH(v); }
    for (size_t i = 0; i < (size_t)o->nv * 3u; i++) { const float v = o->nrm[i]; BH(v); }
    for (size_t i = 0; i < (size_t)o->nv * 2u; i++) { const float v = o->uv[i]; BH(v); }
    for (size_t i = 0; i < o->nv; i++) { const uint32_t v = o->col[i]; BH(v); }
    for (size_t i = 0; i < o->ni; i++) { const uint32_t v = o->idx[i]; BH(v); }
    BH(o->tex_key); BH(o->tex_w); BH(o->tex_h);
    BH(o->blend); BH(o->blend_a); BH(o->blend_b); BH(o->blend_eq);
    BH(o->atest); BH(o->atest_ref); BH(o->ztest); BH(o->zwrite);
#undef BH
    return h ? h : 1;
}

static render_mesh *ball_orig_build(pes6_render_bridge *b, char *err, size_t errlen) {
    bridge_ball_orig *o = &b->ball_orig;
    if (!o->nv || o->ni < 3) return NULL;
    const uint32_t nv = o->nv, nt = o->ni / 3u;
    p6m_model M;
    p6m_model_init(&M);
    M.nv = nv; M.nt = nt; M.nsec = 1; M.nmats = 1; M.ntex = o->tex_ok ? 1u : 0u;
    M.profile = P6M_PROFILE_FULL;
    M.pos = (float *)malloc((size_t)nv * 3u * sizeof(float));
    M.nrm = (float *)malloc((size_t)nv * 3u * sizeof(float));
    M.uv = (float *)malloc((size_t)nv * 2u * sizeof(float));
    M.rgba = (uint8_t *)malloc((size_t)nv * 4u);
    M.idx = (uint32_t *)malloc((size_t)nt * 3u * sizeof(uint32_t));
    M.sec = (p6m_section *)calloc(1, sizeof *M.sec);
    M.mats = (p6m_mat *)calloc(1, sizeof *M.mats);
    if (!M.pos || !M.nrm || !M.uv || !M.rgba || !M.idx || !M.sec || !M.mats) {
        p6m_model_free(&M); return NULL;
    }
    memcpy(M.pos, o->pos, (size_t)nv * 3u * sizeof(float));
    memcpy(M.nrm, o->nrm, (size_t)nv * 3u * sizeof(float));
    memcpy(M.uv, o->uv, (size_t)nv * 2u * sizeof(float));
    memcpy(M.idx, o->idx, (size_t)nt * 3u * sizeof(uint32_t));
    for (uint32_t i = 0; i < nv; i++) {
        const uint32_t c = o->col[i];
        M.rgba[4u * i] = (uint8_t)(c & 0xFFu);
        M.rgba[4u * i + 1] = (uint8_t)((c >> 8) & 0xFFu);
        M.rgba[4u * i + 2] = (uint8_t)((c >> 16) & 0xFFu);
        M.rgba[4u * i + 3] = (uint8_t)((c >> 24) & 0xFFu);
    }
    M.sec[0].node = 8; M.sec[0].cat = 0; M.sec[0].mat = 0;
    M.sec[0].first_index = 0; M.sec[0].index_count = nt * 3u;
    p6m_mat *mat = &M.mats[0];
    p6m_mat_default(mat);
    snprintf(mat->name, sizeof mat->name, "ball_orig");
    mat->tex = o->tex_ok ? 0 : -1;
    mat->atest = o->atest ? 1 : 0;
    mat->atest_func = 7; mat->atest_ref = o->atest_ref; mat->atest_mask = 0xFF;
    mat->blend = o->blend ? 1 : 0;
    mat->blend_a = (uint8_t)o->blend_a; mat->blend_b = (uint8_t)o->blend_b; mat->blend_eq = (uint8_t)o->blend_eq;
    mat->cull = 0;
    mat->uv_scale[0] = mat->uv_scale[1] = 1.0f;
    mat->uv_offset[0] = mat->uv_offset[1] = 0.0f;
    mat->base_color[0] = mat->base_color[1] = mat->base_color[2] = mat->base_color[3] = 1.0f;
    if (o->tex_ok) {
        M.tex = (p6m_tex *)calloc(1, sizeof *M.tex);
        if (!M.tex) { p6m_model_free(&M); return NULL; }
        M.tex[0].w = o->tex_w; M.tex[0].h = o->tex_h; M.tex[0].fmt = 0;
        M.tex[0].len = (size_t)o->tex_w * (size_t)o->tex_h * 4u;
        M.tex[0].data = (uint8_t *)malloc(M.tex[0].len);
        if (!M.tex[0].data) { p6m_model_free(&M); return NULL; }
        for (size_t i = 0; i < (size_t)o->tex_w * (size_t)o->tex_h; i++) {
            const uint32_t c = o->tex_px[i];
            M.tex[0].data[4u * i] = (uint8_t)(c & 0xFFu);
            M.tex[0].data[4u * i + 1] = (uint8_t)((c >> 8) & 0xFFu);
            M.tex[0].data[4u * i + 2] = (uint8_t)((c >> 16) & 0xFFu);
            M.tex[0].data[4u * i + 3] = (uint8_t)((c >> 24) & 0xFFu);
        }
    }
    render_mesh *rm = render_mesh_from_model(b->e, &M, "ball_orig", err, errlen);
    if (!rm) return NULL;
    if (render_mesh_set_material_depth(b->e, rm, 0, o->ztest, o->zwrite, err, errlen) != 0) {
        render_mesh_destroy(b->e, rm); return NULL;
    }
    return rm;
}

static void lighting_unlit_white(render_lighting *l) {
    memset(l, 0, sizeof *l);
    l->enabled = 1; l->lit = 0; l->nsign = 1.0f;
    for (int k = 0; k < 3; k++) { l->mat_amb[k] = 1.0f; l->mat_dif[k] = 1.0f; l->fog_color[k] = 0.0f; }
    l->mat_alpha = 1.0f;
}

static int head_scratch(pes6_render_bridge *b, uint32_t nv) {
    if (nv <= b->ht_capv) return 1;
    uint32_t nc = b->ht_capv ? b->ht_capv : 256;
    while (nc < nv) nc *= 2;
    float *p = (float *)realloc(b->ht_pos, (size_t)nc * 3u * sizeof(float));
    if (!p) return 0;
    b->ht_pos = p;
    float *n = (float *)realloc(b->ht_nrm, (size_t)nc * 3u * sizeof(float));
    if (!n) return 0;
    b->ht_nrm = n;
    float *u = (float *)realloc(b->ht_uv, (size_t)nc * 2u * sizeof(float));
    if (!u) return 0;
    b->ht_uv = u;
    uint8_t *c = (uint8_t *)realloc(b->ht_rgba, (size_t)nc * 4u);
    if (!c) return 0;
    b->ht_rgba = c;
    b->ht_capv = nc;
    return 1;
}

static int heads_frame(pes6_render_bridge *b, render_instance *inst, uint32_t *ni,
                       const float inv_view[16], const render_lighting *unlit, char *err, size_t errlen) {
    static unsigned builds, calls;
    int active = 0, used = 0;
    for (int hi = 0; hi < BRIDGE_MAX_HEADS; hi++) {
        if (b->head[hi].used) used++;
        if (b->head[hi].used && b->head[hi].frame_mark == b->head_frame) active++;
    }
    for (int hi = 0; hi < BRIDGE_MAX_HEADS; hi++) {
        bridge_head *h = &b->head[hi];
        if (!h->used || h->frame_mark != b->head_frame || !h->model_ok) continue;
        const bridge_hmat *act[BRIDGE_MAX_HMATS];
        int na = 0;
        uint32_t totv = 0, tott = 0;
        for (int i = 0; i < h->nmat; i++) {
            if (!h->mat[i].used || h->mat[i].nv < 3 || h->mat[i].nt < 1) continue;
            act[na++] = &h->mat[i];
            totv += h->mat[i].nv; tott += h->mat[i].nt;
        }
        if (!na || !totv || !tott) continue;
        uint64_t sg = 1469598103934665603ull;
#define SH(x) do { __typeof__(x) _v = (x); const uint8_t *_p = (const uint8_t *)&_v; for (size_t _i = 0; _i < sizeof _v; _i++) sg = (sg ^ _p[_i]) * 1099511628211ull; } while (0)
        SH(h->node); SH(h->group); SH((uint32_t)na); SH(totv); SH(tott);
        for (int g = 0; g < na; g++) {
            const bridge_hmat *m = act[g];
            SH(m->tex_key); SH((uint32_t)m->tex_w); SH((uint32_t)m->tex_h);
            SH(m->atest); SH(m->atest_ref); SH(m->blend); SH(m->blend_a); SH(m->blend_b); SH(m->blend_eq);
            SH(m->nv); SH(m->nt);
            for (uint32_t k = 0; k < m->nt * 3u; k++) SH(m->tri[k]);
        }
#undef SH
        float world[16];
        mat4_mul(world, inv_view, h->model);
        int rebuilt = 0;
        if (h->mesh && h->mesh_sig != sg && getenv("PES6_BRIDGE_LOG")) {
            static int rlog;
            if (rlog++ < 8) {
                fprintf(stderr, "[head] rebuild node=%08X g=%d na=%d v=%u t=%u sig=%llx->%llx:",
                        h->node, h->group, na, totv, tott, (unsigned long long)h->mesh_sig, (unsigned long long)sg);
                for (int g = 0; g < na; g++)
                    fprintf(stderr, " [%llx %dx%d h%d nv%u nt%u a%d/%d b%d %d,%d,%d]",
                            (unsigned long long)act[g]->tex_key, act[g]->tex_w, act[g]->tex_h, act[g]->htex,
                            act[g]->nv, act[g]->nt, act[g]->atest, act[g]->atest_ref, act[g]->blend,
                            act[g]->blend_a, act[g]->blend_b, act[g]->blend_eq);
                fprintf(stderr, "\n");
            }
        }
        if (!h->mesh || h->mesh_sig != sg) {
            builds++;
            p6m_model M;
            p6m_model_init(&M);
            M.nv = totv; M.nt = tott; M.nsec = (uint32_t)na; M.nmats = (uint32_t)na;
            M.profile = P6M_PROFILE_FULL;
            M.pos = (float *)malloc((size_t)totv * 3u * sizeof(float));
            M.nrm = (float *)malloc((size_t)totv * 3u * sizeof(float));
            M.uv = (float *)malloc((size_t)totv * 2u * sizeof(float));
            M.rgba = (uint8_t *)malloc((size_t)totv * 4u);
            M.idx = (uint32_t *)malloc((size_t)tott * 3u * sizeof(uint32_t));
            M.sec = (p6m_section *)calloc((size_t)na, sizeof *M.sec);
            M.mats = (p6m_mat *)calloc((size_t)na, sizeof *M.mats);
            int tex_of_mat[BRIDGE_MAX_HMATS];
            int tex_htex[BRIDGE_MAX_HMATS];
            int ntex = 0;
            if (!M.pos || !M.nrm || !M.uv || !M.rgba || !M.idx || !M.sec || !M.mats) {
                p6m_model_free(&M);
                return -1;
            }
            for (int g = 0; g < na; g++) {
                const bridge_hmat *m = act[g];
                int tx = -1;
                for (int t = 0; t < ntex; t++) if (tex_htex[t] == m->htex) { tx = t; break; }
                if (tx < 0) { tx = ntex; tex_htex[ntex++] = m->htex; }
                tex_of_mat[g] = tx;
            }
            M.ntex = (uint32_t)ntex;
            M.tex = (p6m_tex *)calloc((size_t)ntex, sizeof *M.tex);
            if (!M.tex) { p6m_model_free(&M); return -1; }
            for (int t = 0; t < ntex; t++) {
                const bridge_htex *ht = &b->htex[tex_htex[t]];
                if (!ht->used || !ht->px) { p6m_model_free(&M); return -1; }
                M.tex[t].w = ht->w; M.tex[t].h = ht->h; M.tex[t].fmt = 0;
                M.tex[t].len = (size_t)ht->w * (size_t)ht->h * 4u;
                M.tex[t].data = (uint8_t *)malloc(M.tex[t].len);
                if (!M.tex[t].data) { p6m_model_free(&M); return -1; }
                memcpy(M.tex[t].data, ht->px, M.tex[t].len);
            }
            uint32_t vo = 0, io = 0;
            for (int g = 0; g < na; g++) {
                const bridge_hmat *m = act[g];
                const int tx = tex_of_mat[g];
                memcpy(M.pos + (size_t)vo * 3u, m->pos, (size_t)m->nv * 3u * sizeof(float));
                memcpy(M.nrm + (size_t)vo * 3u, m->nrm, (size_t)m->nv * 3u * sizeof(float));
                memcpy(M.uv + (size_t)vo * 2u, m->uv, (size_t)m->nv * 2u * sizeof(float));
                memcpy(M.rgba + (size_t)vo * 4u, m->rgba, (size_t)m->nv * 4u);
                for (uint32_t k = 0; k < m->nt * 3u; k++) M.idx[io + k] = m->tri[k] + vo;
                p6m_mat *mat = &M.mats[g];
                p6m_mat_default(mat);
                snprintf(mat->name, sizeof mat->name, "head%d", g);
                mat->tex = tx;
                mat->atest = m->atest; mat->atest_func = 7; mat->atest_ref = m->atest_ref; mat->atest_mask = 0xFF;
                mat->blend = m->blend; mat->blend_a = m->blend_a; mat->blend_b = m->blend_b; mat->blend_eq = m->blend_eq;
                mat->cull = 0;
                M.sec[g].node = h->node; M.sec[g].cat = 0; M.sec[g].mat = (uint32_t)g;
                M.sec[g].first_index = io; M.sec[g].index_count = m->nt * 3u;
                vo += m->nv; io += m->nt * 3u;
            }
            render_mesh_destroy(b->e, h->mesh);
            h->mesh = render_mesh_from_model(b->e, &M, "head_orig", err, errlen);
            if (!h->mesh) return -1;
            h->mesh_sig = sg;
            rebuilt = 1;
        }
        if (!rebuilt) {
            if (!head_scratch(b, totv)) return -1;
            float *p = b->ht_pos, *n = b->ht_nrm, *u = b->ht_uv;
            uint8_t *c = b->ht_rgba;
            uint32_t vo = 0;
            for (int g = 0; g < na; g++) {
                const bridge_hmat *m = act[g];
                memcpy(p + (size_t)vo * 3u, m->pos, (size_t)m->nv * 3u * sizeof(float));
                memcpy(n + (size_t)vo * 3u, m->nrm, (size_t)m->nv * 3u * sizeof(float));
                memcpy(u + (size_t)vo * 2u, m->uv, (size_t)m->nv * 2u * sizeof(float));
                memcpy(c + (size_t)vo * 4u, m->rgba, (size_t)m->nv * 4u);
                vo += m->nv;
            }
            (void)render_mesh_update_vertices(h->mesh, p, n, u, c, totv);
        }
        (void)render_mesh_set_lighting(h->mesh, h->light_ok ? &h->light : unlit, h->model);
        if (*ni < BRIDGE_MAX_INST) {
            memset(&inst[*ni], 0, sizeof inst[*ni]);
            inst[*ni].mesh = h->mesh;
            memcpy(inst[*ni].model, world, sizeof world);
            (*ni)++;
            b->st.orig_heads++;
        }
    }
    calls++;
    if (getenv("PES6_BRIDGE_LOG") && (calls % 120u) == 0)
        fprintf(stderr, "[head] frame %u active=%d used=%d builds=%u\n", b->head_frame, active, used, builds);
    return 0;
}

static int body_light_for(const pes6_render_bridge *b, int db_id, render_lighting *out) {
    int ok = 0;
    uint64_t best = 0;
    for (int i = 0; i < BRIDGE_MAX_BTEX; i++) {
        const bridge_btex *e = &b->btex[i];
        if (!e->used || e->db_id != db_id || !e->node || e->node >= 0x10000 || !e->light_ok) continue;
        if (!ok || e->stamp >= best) { best = e->stamp; *out = e->light; ok = 1; }
    }
    return ok;
}


/* Sombras dinamicas PS2: mallas de la entrada 5316, rejilla de cobertura y blob de clima
 * del estadio (P6PAK type=13/14), matriz de luz y alfa por vertice del microcodigo VU1:
 *   alfa = trunc(clamp(C.y + C.x*Y_ps2, 0, C.y)), Y_ps2 = -y_mundo (P6VK y arriba +)
 *   C.y = 128 * v114 * v118; C.x = C.y/(H*k), k=1 jugador, k=4 balon.
 * Dia despejado: bloque 1 (o bloque 0 con LOD 0 cercano) x1, H=100, L=(-1.28,+1.2).
 * Noche despejada: bloque 2 x4, H=80, Lx=sx-X/5120, Lz=sz-Z/5120.
 * Estado GS: negro, ALPHA=0x44 (dest*(1-As/128)), ZTE=1 ZTST=ALWAYS, ZMSK=0; se dibuja
 * entre el estadio y los jugadores. */
static uint16_t sh_rd16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t sh_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static float sh_rdf(const uint8_t *p) { uint32_t u = sh_rd32(p); float f; memcpy(&f, &u, 4); return f; }
static float sh_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* FUN_00186fe0: interior de triangulo por signo de los tres productos cruzados (>=0). */
static int sh_in_tri(float px, float pz, const uint8_t *a, const uint8_t *b, const uint8_t *c) {
    const float ax = (float)(int16_t)sh_rd16(a), az = (float)(int16_t)sh_rd16(a + 2);
    const float bx = (float)(int16_t)sh_rd16(b), bz = (float)(int16_t)sh_rd16(b + 2);
    const float cx = (float)(int16_t)sh_rd16(c), cz = (float)(int16_t)sh_rd16(c + 2);
    float dx, dz, qx, qz;
    dx = bx - ax; dz = bz - az; qx = px - ax; qz = pz - az;
    if (dx * qz < dz * qx) return 0;
    dx = cx - bx; dz = cz - bz; qx = px - bx; qz = pz - bz;
    if (dx * qz < dz * qx) return 0;
    dx = ax - cx; dz = az - cz; qx = px - cx; qz = pz - cz;
    if (dx * qz < dz * qx) return 0;
    return 1;
}

/* FUN_00186ce0: peso interpolado en el triangulo (vertices int16 x,z + u16 peso). */
static float sh_tri_cov(float px, float pz, const uint8_t *a, const uint8_t *b, const uint8_t *c) {
    const float xa = (float)(int16_t)sh_rd16(a), za = (float)(int16_t)sh_rd16(a + 2);
    const float xb = (float)(int16_t)sh_rd16(b), zb = (float)(int16_t)sh_rd16(b + 2);
    const float xc = (float)(int16_t)sh_rd16(c), zc = (float)(int16_t)sh_rd16(c + 2);
    const float wa = (float)sh_rd16(a + 4) / 65535.0f;
    const float wb = (float)sh_rd16(b + 4) / 65535.0f;
    const float wc = (float)sh_rd16(c + 4) / 65535.0f;
    const float f22 = px - xa, f24 = xb - xa, f25 = zb - za;
    const float f3 = (xc - xa) - f24, f23 = pz - za, f2 = (zc - za) - f25;
    float f0, f20 = 0.0f, f21 = 0.0f;
    if (f2 == 0.0f) {
        f21 = f25;
        f0 = f22 / f23;
        f20 = f0 * f25;
    } else if (f3 == 0.0f) {
        f20 = f24;
        f0 = f23 / f22;
        f21 = f0 * f24;
    } else {
        f0 = f2 / f3;
        if (f22 == 0.0f) {
            /* Rama 186dac: en el codigo PS2 salta el msub; el punto Q queda en x=0. */
            f21 = f25 - f0 * f24;
            f20 = 0.0f;
        } else {
            const float acc = f25;
            f21 = acc - f0 * f24;             /* msub.s: ACC - f0*f24 */
            if (f23 == 0.0f) {
                const float f1 = f21 / f0;
                f21 = 0.0f;
                f20 = -1.0f * f1;              /* rama 186f7c */
            } else {
                const float f1 = f23 / f22;
                f0 = f1 - f0;
                f20 = f21 / f0;
                f21 = f1 * f20;
            }
        }
    }
    /* Longitudes |BC|, |Q-B| y |Q-A|, |P-A| (sqrtf = 0x1cd9e0). */
    const float f1 = f20 - f24;
    const float lenBC = sqrtf(f2 * f2 + f3 * f3);
    const float fdz = f21 - f25;
    const float lenQB = sqrtf(f1 * f1 + fdz * fdz);
    const float wQ = wb + (wc - wb) * lenQB / lenBC;
    const float lenQA = sqrtf(f20 * f20 + f21 * f21);
    const float lenPA = sqrtf((px - xa) * (px - xa) + (pz - za) * (pz - za));
    if (!(lenPA < lenQA)) return wQ;
    return wa + (wQ - wa) * lenPA / lenQA;
}

/* FUN_00186a60: cobertura de la rejilla PS2 en coordenadas logicas [-30000,30000). */
static float sh_grid_coverage(const uint8_t *g, uint32_t gsz, float x, float z) {
    if (!g || gsz < 0x0c) return 0.0f;
    if (x <= -30000.0f || x >= 30000.0f || z <= -30000.0f || z >= 30000.0f) return 0.0f;
    const uint32_t off0 = sh_rd32(g), off1 = sh_rd32(g + 4), off2 = sh_rd32(g + 8);
    const int ix = (int)((x + 30000.0f) / 2000.0f);
    const int iz = (int)((z + 30000.0f) / 2000.0f);
    if (ix < 0 || ix >= 30 || iz < 0 || iz >= 30) return 0.0f;
    const uint32_t cp = off0 + 8u * (uint32_t)(ix + iz * 30);
    if (cp + 8u > gsz) return 0.0f;
    const int16_t cnt = (int16_t)sh_rd16(g + cp);
    const uint16_t val = sh_rd16(g + cp + 2);
    const uint32_t ptr = sh_rd32(g + cp + 4);
    if (cnt == 0) {
        float c = (float)val / 65535.0f;
        if (c > 1.0f) c = 1.0f;
        return c;
    }
    for (int i = 0; i < cnt; i++) {
        const uint32_t lp = ptr + 2u * (uint32_t)i;
        if (lp + 2u > gsz) break;
        const uint32_t ti = sh_rd16(g + lp);
        const uint32_t tb = off1 + 6u * ti;
        if (tb + 6u > gsz) continue;
        uint32_t vi[3];
        for (int k = 0; k < 3; k++) vi[k] = off2 + 6u * sh_rd16(g + tb + 2u * (uint32_t)k);
        if (vi[0] + 6u > gsz || vi[1] + 6u > gsz || vi[2] + 6u > gsz) continue;
        const uint8_t *pa = g + vi[0], *pb = g + vi[1], *pc = g + vi[2];
        if (!sh_in_tri(x, z, pa, pb, pc)) continue;
        const float cov = sh_tri_cov(x, z, pa, pb, pc);
        return cov > 1.0f ? 1.0f : cov;
    }
    return 0.0f;
}

static uint8_t *sh_read_span(const char *path, uint32_t off, uint32_t size, uint32_t *out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, (long)off, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc(size ? size : 1u);
    if (!buf) { fclose(f); return NULL; }
    const size_t got = fread(buf, 1, size, f);
    fclose(f);
    if (got != size) { free(buf); return NULL; }
    if (out) *out = size;
    return buf;
}

static int sh_assets_load(pes6_render_bridge *b, int var) {
    if (b->sh_loaded && b->sh_st == b->stadium && b->sh_var == var)
        return b->sh_grid != NULL && b->sh_blob != NULL && b->sh_blob_sz >= 0x48 + 0xa4;
    free(b->sh_grid); b->sh_grid = NULL; b->sh_grid_sz = 0;
    free(b->sh_blob); b->sh_blob = NULL; b->sh_blob_sz = 0;
    b->sh_loaded = 1; b->sh_st = b->stadium; b->sh_var = var;
    const char *path = NULL;
    uint32_t off = 0, size = 0, crc = 0;
    if (!pes6_assets_shadow(b->stadium, var, 0, &path, &off, &size, &crc)) return 0;
    b->sh_grid = sh_read_span(path, off, size, &b->sh_grid_sz);
    path = NULL;
    if (b->sh_grid && pes6_assets_shadow(b->stadium, var, 1, &path, &off, &size, &crc))
        b->sh_blob = sh_read_span(path, off, size, &b->sh_blob_sz);
    return b->sh_grid != NULL && b->sh_blob != NULL && b->sh_blob_sz >= 0x48 + 0xa4;
}

static int shadow_push(pes6_render_bridge *b, float x, float y, float z, float a) {
    if (b->shadow_n >= b->shadow_cap) {
        uint32_t nc = b->shadow_cap ? b->shadow_cap * 2u : 2048u;
        while (nc < b->shadow_n + 1u) nc *= 2u;
        render_overlay_vertex *q = (render_overlay_vertex *)realloc(b->shadow_v, (size_t)nc * sizeof *q);
        if (!q) return 0;
        b->shadow_v = q; b->shadow_cap = nc;
    }
    render_overlay_vertex *v = &b->shadow_v[b->shadow_n++];
    v->x = x; v->y = y; v->z = z; v->u = v->v = 0.0f;
    v->r = 0.0f; v->g = 0.0f; v->b = 0.0f; v->a = a;
    return 1;
}

static void shadow_alpha(float y, float Cx, float Cy, float Lx, float Lz,
                         float *ox, float *oz, float *oa) {
    /* El mundo P6VK tiene y negativa hacia arriba (pies ~0, cabeza ~-88), igual que
     * Y_ps2 del VU: alfa = C.y + C.x * Y_ps2; se apaga hacia la cabeza. */
    float a = Cy + Cx * y;
    if (a < 0.0f) a = 0.0f;
    if (a > Cy) a = Cy;
    int ai = (int)a;                        /* FTOI0: trunca hacia cero */
    *ox = -y * Lx;                          /* desplazamiento a y=0 (se suma a x,z) */
    *oz = -y * Lz;
    *oa = (ai > 0 ? (float)ai : 0.0f) / 128.0f;
}

static void shadow_emit_block12(pes6_render_bridge *b, const float (*t1w)[16], int block,
                                float Lx, float Lz, float Cx, float Cy) {
    const float (*local)[3] = block == 1 ? ps2_shadow1_local : ps2_shadow2_local;
    const uint8_t *bone = block == 1 ? ps2_shadow1_bone : ps2_shadow2_bone;
    const uint16_t *idx = block == 1 ? ps2_shadow1_idx : ps2_shadow2_idx;
    const uint32_t nv = block == 1 ? PS2_SHADOW1_NV : PS2_SHADOW2_NV;
    const uint32_t ntri = block == 1 ? PS2_SHADOW1_NTRI : PS2_SHADOW2_NTRI;
    float wx[128], wy[128], wz[128], wa[128];
    if (nv > 128) return;
    for (uint32_t i = 0; i < nv; i++) {
        const float *m = t1w[bone[i]];
        const float lx = local[i][0], ly = local[i][1], lz = local[i][2];
        const float x = (m[0] * lx + m[4] * ly + m[8] * lz) * (1.0f / 2048.0f) + m[12];
        const float y = (m[1] * lx + m[5] * ly + m[9] * lz) * (1.0f / 2048.0f) + m[13];
        const float z = (m[2] * lx + m[6] * ly + m[10] * lz) * (1.0f / 2048.0f) + m[14];
        float dx, dz, a;
        shadow_alpha(y, Cx, Cy, Lx, Lz, &dx, &dz, &a);
        wx[i] = x + dx; wy[i] = 0.0f; wz[i] = z + dz; wa[i] = a;
    }
    for (uint32_t t = 0; t < ntri; t++) {
        const uint16_t a = idx[3u * t], c = idx[3u * t + 1u], d = idx[3u * t + 2u];
        if (!shadow_push(b, wx[a], wy[a], wz[a], wa[a])) return;
        if (!shadow_push(b, wx[c], wy[c], wz[c], wa[c])) return;
        if (!shadow_push(b, wx[d], wy[d], wz[d], wa[d])) return;
    }
}

static void shadow_emit_block0(pes6_render_bridge *b, const float (*t1w)[16],
                               float Lx, float Lz, float Cx, float Cy) {
    float wx[PS2_SHADOW0_NV], wy[PS2_SHADOW0_NV], wz[PS2_SHADOW0_NV], wa[PS2_SHADOW0_NV];
    for (uint32_t i = 0; i < PS2_SHADOW0_NV; i++) {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        int any = 0;
        for (int k = 0; k < 4; k++) {
            const float w = (float)ps2_shadow0_weight[i][k] / 128.0f;
            if (w <= 0.0f) continue;
            const float *m = t1w[ps2_shadow0_bone[i][k]];
            const float lx = ps2_shadow0_local[i][k][0];
            const float ly = ps2_shadow0_local[i][k][1];
            const float lz = ps2_shadow0_local[i][k][2];
            x += ((m[0] * lx + m[4] * ly + m[8] * lz) * (1.0f / 2048.0f) + m[12]) * w;
            y += ((m[1] * lx + m[5] * ly + m[9] * lz) * (1.0f / 2048.0f) + m[13]) * w;
            z += ((m[2] * lx + m[6] * ly + m[10] * lz) * (1.0f / 2048.0f) + m[14]) * w;
            any = 1;
        }
        if (!any) { x = y = z = 0.0f; }
        float dx, dz, a;
        shadow_alpha(y, Cx, Cy, Lx, Lz, &dx, &dz, &a);
        wx[i] = x + dx; wy[i] = 0.0f; wz[i] = z + dz; wa[i] = a;
    }
    for (uint32_t t = 0; t < PS2_SHADOW0_NTRI; t++) {
        const uint16_t a = ps2_shadow0_idx[3u * t], c = ps2_shadow0_idx[3u * t + 1u],
                       d = ps2_shadow0_idx[3u * t + 2u];
        if (!shadow_push(b, wx[a], wy[a], wz[a], wa[a])) return;
        if (!shadow_push(b, wx[c], wy[c], wz[c], wa[c])) return;
        if (!shadow_push(b, wx[d], wy[d], wz[d], wa[d])) return;
    }
}

typedef struct {
    uint8_t ok;
    float t1[19 * 16];
    float wx, wy, wz;                 /* posicion de mundo del nodo */
    float lx, lz;                     /* coordenadas logicas para la rejilla */
    float height;                     /* altura en cm (ficha +0x58) */
    int lod;                          /* obj + 0x1ba (PSP 1 = LOD mas cercano) */
} bridge_shadow_src;

typedef struct {
    uint8_t ok;
    float model[16];                  /* matriz de mundo del balon dibujado */
    float radius;                     /* radio de mundo de la malla del balon */
    float lx, lz;                     /* posicion logica del balon */
} bridge_ball_shadow;

/* Malla real del balon PS2 (entrada 39, 156 tri / 80 pos) en su transform de mundo. */
static void shadow_emit_ball(pes6_render_bridge *b, const bridge_ball_shadow *bs,
                             float Lx, float Lz, float Cx, float Cy) {
    if (!bs->ok || !(bs->radius > 0.0f)) return;
    float c0[3] = { bs->model[0], bs->model[1], bs->model[2] };
    float c1[3] = { bs->model[4], bs->model[5], bs->model[6] };
    float c2[3] = { bs->model[8], bs->model[9], bs->model[10] };
    const float l0 = sqrtf(c0[0] * c0[0] + c0[1] * c0[1] + c0[2] * c0[2]);
    const float l1 = sqrtf(c1[0] * c1[0] + c1[1] * c1[1] + c1[2] * c1[2]);
    const float l2 = sqrtf(c2[0] * c2[0] + c2[1] * c2[1] + c2[2] * c2[2]);
    float r[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    if (l0 > 1e-6f && l1 > 1e-6f && l2 > 1e-6f) {
        for (int k = 0; k < 3; k++) {
            r[0][k] = c0[k] / l0;
            r[1][k] = c1[k] / l1;
            r[2][k] = c2[k] / l2;
        }
    }
    const float sc = bs->radius / PS2_SHADOW_BALL_R;
    const float cx = bs->model[12], cy = bs->model[13], cz = bs->model[14];
    float wx[PS2_SHADOW_BALL_NV], wy[PS2_SHADOW_BALL_NV], wz[PS2_SHADOW_BALL_NV], wa[PS2_SHADOW_BALL_NV];
    for (uint32_t i = 0; i < PS2_SHADOW_BALL_NV; i++) {
        const float lx = ps2_shadow_ball_local[i][0] * sc;
        const float ly = ps2_shadow_ball_local[i][1] * sc;
        const float lz = ps2_shadow_ball_local[i][2] * sc;
        const float x = cx + r[0][0] * lx + r[1][0] * ly + r[2][0] * lz;
        const float y = cy + r[0][1] * lx + r[1][1] * ly + r[2][1] * lz;
        const float z = cz + r[0][2] * lx + r[1][2] * ly + r[2][2] * lz;
        float dx, dz, a;
        shadow_alpha(y, Cx, Cy, Lx, Lz, &dx, &dz, &a);
        wx[i] = x + dx; wy[i] = 0.0f; wz[i] = z + dz; wa[i] = a;
    }
    for (uint32_t t = 0; t < PS2_SHADOW_BALL_NTRI; t++) {
        const uint16_t a = ps2_shadow_ball_idx[3u * t], c = ps2_shadow_ball_idx[3u * t + 1u],
                       d = ps2_shadow_ball_idx[3u * t + 2u];
        if (!shadow_push(b, wx[a], wy[a], wz[a], wa[a])) return;
        if (!shadow_push(b, wx[c], wy[c], wz[c], wa[c])) return;
        if (!shadow_push(b, wx[d], wy[d], wz[d], wa[d])) return;
    }
}

static float shadow_height_cm(const pes6_chara *c) {
    const pes6_sheet *sh = c ? pes6_chara_sheet(c) : NULL;
    const pes6_db_player *db = sh ? pes6_db_player_at(sh->db_id) : NULL;
    if (!db) return 0.0f;                  /* sin ficha: sin offset de altura */
    return (float)((((const uint8_t *)db)[0x58] & 0x3Fu) + 148u);
}

static void shadows_build(pes6_render_bridge *b, const bridge_shadow_src *src,
                          const bridge_ball_shadow *ball,
                          const float view[16], const float inv_view[16]) {
    b->shadow_n = 0;
    b->st.shadows = 0;
    b->st.shadow_vertices = 0;
    if (!b->shadow_on) return;
    const int wk = pes6_weather_kind ? pes6_weather_kind() : 0;
    const int night = pes6_weather_night ? pes6_weather_night() : 0;
    const int assets_ok = sh_assets_load(b, night ? 3 : 0);
    if (getenv("PES6_SHADOW_LOG")) {
        static int nlog;
        if ((nlog++ % 120) == 0) {
            int nsrc = 0;
            for (int i = 1; i < PES6_CHARAS; i++) if (src[i].ok) nsrc++;
            fprintf(stderr, "[shadows] log %d: wk=%d night=%d estadio=%d assets=%d grid=%u blob=%u src=%d ball=%d\n",
                    nlog, wk, night, b->stadium, assets_ok, b->sh_grid_sz, b->sh_blob_sz, nsrc, ball ? ball->ok : 0);
        }
    }
    if (!assets_ok) return;
    const uint8_t *blob = b->sh_blob + 0x48;
    const float H = sh_rdf(blob + 0x8c);
    const float nearVal = sh_rdf(blob + 0x94), nearD = sh_rdf(blob + 0x98);
    const float farD = sh_rdf(blob + 0x9c), farVal = sh_rdf(blob + 0xa0);
    float focal = 0.0f;
    {
        uint32_t w = psp_read32(0x089D6590u);
        memcpy(&focal, &w, 4);
    }
    if (!(focal > 1.0f)) focal = 1430.0f;
    /* Factor de camara f26 de FUN_001afdd0: pitch y altura en unidades PS2. */
    const float camy = inv_view[13];
    const float fwd_y = inv_view[9];        /* eje +Z de camara en mundo (columna 2) */
    const int xi = (int)(32768.0f * asinf(sh_clampf(fwd_y, -1.0f, 1.0f)) / 3.14159265358979323846f);
    const int yi = (int)(-5.0f * camy);
    float f26 = 1.0f;
    if (xi >= -1849 && yi >= -1849) {
        const int mn = xi < yi ? xi : yi;
        f26 = (float)(-1350 - mn) / 500.0f;
    }
    for (int i = 1; i < PES6_CHARAS; i++) {
        const bridge_shadow_src *s = &src[i];
        if (!s->ok) continue;
        const float (*t1w)[16] = (const float (*)[16])s->t1;
        /* Punto de profundidad PS2: ancla + 0.512*altura_cm (cabeza en mundo P6VK). */
        const float px = s->wx, py = s->wy + 0.512f * s->height, pz = s->wz;
        const float view_z = view[2] * px + view[6] * py + view[10] * pz + view[14];
        const float d = view_z / focal;
        float v118;
        if (d <= nearD) v118 = nearVal;
        else if (d >= farD) v118 = farVal;
        else {
            const float t = (d - farD) / (nearD - farD);
            v118 = nearVal * (1.0f - t) + farVal * t;
        }
        const float cov = sh_grid_coverage(b->sh_grid, b->sh_grid_sz, s->lx, s->lz);
        float v114 = sh_clampf(1.0f - cov, 0.3f, 1.0f);
        const float ov = (2.0f - d) * 2.0f;
        if (ov < 1.0f && f26 < 1.0f) {
            v114 = ov > f26 ? ov : f26;
            if (v114 < 0.0f) v114 = 0.0f;
        }
        const float Cy = 128.0f * v114 * v118;
        const float Cx = Cy / H;
        if (!night) {
            if (s->lod == 0 || s->lod == 1)
                shadow_emit_block0(b, t1w, PS2_DAY_LIGHT_LX, PS2_DAY_LIGHT_LZ, Cx, Cy);
            else
                shadow_emit_block12(b, t1w, 1, PS2_DAY_LIGHT_LX, PS2_DAY_LIGHT_LZ, Cx, Cy);
        } else {
            static const float sx[4] = { 1.0f, -1.0f, 1.0f, -1.0f };
            static const float sz[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
            const float X = s->wx, Z = s->wz;
            for (int k = 0; k < 4; k++) {
                const float Lx = sx[k] - X / 5120.0f;
                const float Lz = sz[k] - Z / 5120.0f;
                shadow_emit_block12(b, t1w, 2, Lx, Lz, Cx, Cy);
            }
        }
        b->st.shadows++;
    }
    if (ball && ball->ok) {
        const float cov = sh_grid_coverage(b->sh_grid, b->sh_grid_sz, ball->lx, ball->lz);
        const float v114 = sh_clampf(1.0f - cov, 0.3f, 1.0f);
        const float Cy = 128.0f * v114 * nearVal;      /* v118 del balon = valor cercano */
        /* Dia: C.x = Cy/(H*4) (byte+8 del owner = 1); noche: Cy/H (savestate PS2). */
        const float Cx = Cy / (H * (night ? 1.0f : 4.0f));
        if (!night) {
            shadow_emit_ball(b, ball, PS2_DAY_LIGHT_LX, PS2_DAY_LIGHT_LZ, Cx, Cy);
        } else {
            static const float sx[4] = { 1.0f, -1.0f, 1.0f, -1.0f };
            static const float sz[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
            const float X = ball->model[12], Z = ball->model[14];
            for (int k = 0; k < 4; k++) {
                const float Lx = sx[k] - X / 5120.0f;
                const float Lz = sz[k] - Z / 5120.0f;
                shadow_emit_ball(b, ball, Lx, Lz, Cx, Cy);
            }
        }
    }
    b->st.shadow_vertices = (int)b->shadow_n;
    if (getenv("PES6_SHADOW_LOG") && b->shadow_n) {
        static int slog;
        if ((slog++ % 120) == 0) {
            float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
            float amin = 1e30f, amax = -1e30f;
            for (uint32_t i = 0; i < b->shadow_n; i++) {
                const render_overlay_vertex *v = &b->shadow_v[i];
                if (v->x < mn[0]) mn[0] = v->x; if (v->x > mx[0]) mx[0] = v->x;
                if (v->y < mn[1]) mn[1] = v->y; if (v->y > mx[1]) mx[1] = v->y;
                if (v->z < mn[2]) mn[2] = v->z; if (v->z > mx[2]) mx[2] = v->z;
                if (v->a < amin) amin = v->a; if (v->a > amax) amax = v->a;
            }
            const render_overlay_vertex *v0 = &b->shadow_v[0];
            fprintf(stderr, "[shadows] verts=%u x[%.1f %.1f] y[%.1f %.1f] z[%.1f %.1f] a[%.3f %.3f] v0=(%.1f %.1f %.1f a=%.3f)\n",
                    b->shadow_n, mn[0], mx[0], mn[1], mx[1], mn[2], mx[2], amin, amax, v0->x, v0->y, v0->z, v0->a);
        }
    }
}

/* Mascara de sombra 0x81 (atlas PSP) generada sin captura del GE: replica exacta de la
 * pasada render_pass_world (0x08826758) sobre la lista de efectos de 0x089ECFB0.
 * Cada nodo activo actualiza 4 vertices de su malla de sprite (x,z +- medio tamano) y el
 * alfa del color; todo se envia con el atlas PSP 0x0081 a la capa de sombra intermedia. */
static uint32_t mask_u32(uint32_t a) {
    const uint8_t *p = (const uint8_t *)psp_mem_ptr(a, 4);
    return p ? sh_rd32(p) : 0u;
}
static uint16_t mask_u16(uint32_t a) {
    const uint8_t *p = (const uint8_t *)psp_mem_ptr(a, 2);
    return p ? sh_rd16(p) : 0u;
}
static uint8_t mask_u8(uint32_t a) {
    const uint8_t *p = (const uint8_t *)psp_mem_ptr(a, 1);
    return p ? p[0] : 0u;
}
static float mask_f32(uint32_t a) {
    const uint8_t *p = (const uint8_t *)psp_mem_ptr(a, 4);
    return p ? sh_rdf(p) : 0.0f;
}
static int mask_addr_ok(uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }

static void mask_auto_build(pes6_render_bridge *b) {
    if (!b || !b->shadow_on) return;
    if (mask_u16(0x089ED010u) != 0x0081u) return;     /* textura enlazada por la pasada */
    uint32_t node = mask_u32(0x089ECFB0u);
    if (!mask_addr_ok(node)) return;
    bridge_ovtex *tx = NULL;
    bridge_ovbatch *o = NULL;
    for (int guard = 0; guard < 1024 && mask_addr_ok(node); guard++) {
        const uint32_t next = mask_u32(node + 0x130u);
        if (mask_u8(node) == 0) { node = next; continue; }
        const uint32_t desc = mask_u32(node + 0x34u);
        if (!mask_addr_ok(desc)) { node = next; continue; }
        const float f114 = mask_f32(node + 0x114u), f118 = mask_f32(node + 0x118u);
        if (!(f114 > 0.0f)) { node = next; continue; }
        float f27 = f118 * f114;
        if (!(f27 > 0.0f)) { node = next; continue; }
        const uint32_t mesh = mask_u32(desc + 0xCu);
        if (!mask_addr_ok(mesh)) { node = next; continue; }
        const uint32_t vb = mask_u32(mesh + 8u);
        if (!mask_addr_ok(vb)) { node = next; continue; }
        const float half = mask_f32(desc + 0x10u);
        if (!isfinite(half) || half <= 0.0f) { node = next; continue; }
        f27 *= mask_f32(0x089B0524u);
        if (!(f27 > 0.0f)) { node = next; continue; }
        float px, pz;
        const uint32_t m0 = mask_u32(node + 0x2Cu);
        if (m0) {
            if (!mask_addr_ok(m0)) { node = next; continue; }
            const uint32_t a0 = mask_u32(m0 + 4u);
            if (!mask_addr_ok(a0)) { node = next; continue; }
            const uint32_t p = mask_u32(a0 + 0x1Cu);
            if (!mask_addr_ok(p + 0x30u) || !mask_addr_ok(p + 0x3Cu)) { node = next; continue; }
            float M[16], v[4];
            for (int k = 0; k < 16; k++) M[k] = mask_f32(node + 0x50u + 4u * (uint32_t)k);
            for (int k = 0; k < 4; k++) v[k] = mask_f32(p + 0x30u + 4u * (uint32_t)k);
            px = M[0] * v[0] + M[4] * v[1] + M[8] * v[2] + M[12] * v[3];
            pz = M[2] * v[0] + M[6] * v[1] + M[10] * v[2] + M[14] * v[3];
        } else {
            const float y = mask_f32(node + 0x84u);
            float fac = 1.0f + y / 200.0f;
            if (fac < 0.2f) fac = 0.2f;
            f27 *= fac;
            if (!(f27 > 0.0f)) { node = next; continue; }
            px = mask_f32(node + 0x80u);
            pz = mask_f32(node + 0x88u);
        }
        if (!isfinite(px) || !isfinite(pz)) { node = next; continue; }
        if (!o) {
            const size_t n = (size_t)SHADOW_MASK_W * (size_t)SHADOW_MASK_H;
            uint32_t *atlas = (uint32_t *)malloc(n * sizeof *atlas);
            if (!atlas) return;
            for (size_t i = 0; i < n; i++) atlas[i] = (uint32_t)shadow_mask_psp_alpha[i] << 24;
            tx = ovtex_for(b, atlas, SHADOW_MASK_W, SHADOW_MASK_H);
            free(atlas);
            if (!tx) return;
            o = ov_begin(b, tx, 0, 1);
            if (!o) return;
        }
        if (!ov_reserve(o, o->n + 6u)) return;
        const int alpha = f27 < 1.0f ? ((int)(255.0f * f27) & 0xFF) : 0xFF;
        const uint32_t rgba = (mask_u32(mesh + 4u) & 0x00FFFFFFu) | ((uint32_t)alpha << 24);
        float col[4];
        ov_rgba(rgba, col);
        float vx[4], vy[4], vz[4], vu[4], vv[4];
        for (int i = 0; i < 4; i++) {
            const uint32_t vi = vb + 24u * (uint32_t)i;
            vx[i] = px + ((i == 1 || i == 3) ? half : -half);
            vz[i] = pz + ((i >= 2) ? half : -half);
            vy[i] = mask_f32(vi + 4u);
            vu[i] = mask_f32(vi + 16u);
            vv[i] = mask_f32(vi + 20u);
        }
        static const int tri[6] = { 0, 1, 2, 1, 2, 3 };   /* strip de 4 vertices */
        for (int k = 0; k < 6; k++) {
            const int i = tri[k];
            render_overlay_vertex *v = &o->v[o->n++];
            v->x = vx[i]; v->y = vy[i]; v->z = vz[i];
            v->u = vu[i]; v->v = vv[i];
            v->r = col[0]; v->g = col[1]; v->b = col[2]; v->a = col[3];
        }
        node = next;
    }
}

int pes6_render_bridge_frame(pes6_render_bridge *b, char *err, size_t errlen) {
    if (!b) return -1;
    static int tim_env = -1;
    static double tsum[8];
    static unsigned tn;
    if (tim_env < 0) tim_env = getenv("PES6_BRIDGE_TIMING") != NULL;
    const double t_start = tim_env ? bridge_now_ms() : 0.0;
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
    const double t_sync = tim_env ? bridge_now_ms() : 0.0;

    render_instance inst[BRIDGE_MAX_INST];
    uint32_t ni = 0;
    const float stad_model[16] = { -1, 0, 0, 0,  0, 1, 0, 0,  0, 0, -1, 0,  0, 0, 0, 1 };
    render_lighting unlit;
    lighting_unlit_white(&unlit);
    int visible_stad = 0;
    for (int i = 0; i < b->nstad && ni < BRIDGE_MAX_INST; i++) {
        if (!b->stad[i].mesh || b->stad_hidden[i]) continue;
        (void)render_mesh_set_lighting(b->stad[i].mesh, &unlit, stad_model);
        memset(&inst[ni], 0, sizeof inst[ni]);
        inst[ni].mesh = b->stad[i].mesh;
        memcpy(inst[ni].model, stad_model, sizeof stad_model);
        ni++; visible_stad++;
    }
    b->st.stadium_meshes = visible_stad;
    const uint32_t stadium_count = ni;
    const uint64_t cloth_vb = ++b->cloth_vblank;
    cloth_job cjobs[CLOTH_MAX_JOBS];
    int ncjobs = 0;
    struct { bridge_body *bb; bridge_cloth *cl; int loose; int job; } cpend[CLOTH_MAX_JOBS];
    int ncpend = 0;
    bridge_shadow_src ssrc[PES6_CHARAS];
    memset(ssrc, 0, sizeof ssrc);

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
        if (rig->low13) {
            /* Modelo PSP de 13 huesos (LOD lejano): ranuras 0..11 y 12 = cabeza (t1_16 del
             * esqueleto de 19). Los huesos ausentes (pies 12/13, brazos 14/15/17/18) van
             * rigidos al ancestro que si existe (4/5/9/10/9/10). */
            for (int k = 0; k < 13; k++) mat4_mul(&t1w[16 * k], inv_view, &rig->t1[16 * k]);
            memcpy(&t1w[16 * 16], &t1w[16 * 12], 64);
            static const int src[19] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 4, 5, 9, 10, 12, 9, 10 };
            for (int k = 0; k < 19; k++)
                if (k != 16 && src[k] != k) memcpy(&t1w[16 * k], &t1w[16 * src[k]], 64);
            if (render_mesh_set_live_rig_lod(bb->mesh, t1w, 1) != 0) continue;
        } else {
            for (int k = 0; k < 19; k++) mat4_mul(&t1w[16 * k], inv_view, &rig->t1[16 * k]);
            if (render_mesh_set_live_rig(bb->mesh, t1w) != 0) continue;
        }
        {
            bridge_shadow_src *ss = &ssrc[i];
            memcpy(ss->t1, t1w, sizeof ss->t1);
            if (rig->node_ok) {
                float nw[16];
                mat4_mul(nw, inv_view, rig->node_m);
                ss->wx = nw[12]; ss->wy = nw[13]; ss->wz = nw[14];
            } else {
                ss->wx = -0.2f * c->pos.x;
                ss->wy = -0.2f * c->pos.y;
                ss->wz = 0.2f * c->pos.z;
            }
            ss->lx = c->pos.x; ss->lz = c->pos.z;
            ss->height = shadow_height_cm(c);
            ss->lod = psp_read8(obj + 0x1ba);
            ss->ok = 1;
        }
        {
            const pes6_sheet *sh = pes6_chara_sheet(c);
            const int bdb = sh ? (int)sh->db_id : -1;
            render_lighting bl;
            if (bdb > 0 && body_light_for(b, bdb, &bl)) {
                float idm[16]; mat4_id(idm);
                (void)render_mesh_set_lighting(bb->mesh, &bl, idm);
            } else {
                float idm[16]; mat4_id(idm);
                (void)render_mesh_set_lighting(bb->mesh, &unlit, idm);
            }
        }
        if (bb->cloth) {
            bridge_cloth *cl = bb->cloth;
            const int loose = (int)((bb->cats >> 20) & 1);
            p6mcloth *pc = cl->cloth[loose];
            int job = -1;
            if (pc) {
                if (!cl->state[loose]) cl->state[loose] = p6mcloth_state_new(pc);
                if (cl->state[loose] && ncjobs < CLOTH_MAX_JOBS) {
                    cloth_pose(cl, t1w, rig->low13);
                    cjobs[ncjobs] = (cloth_job){ pc, cl->state[loose], cl->pose, cloth_vb };
                    job = ncjobs++;
                }
            }
            if (ncpend < CLOTH_MAX_JOBS)
                cpend[ncpend++] = (typeof(cpend[0])){ bb, cl, loose, job };
        }
        memset(&inst[ni], 0, sizeof inst[ni]);
        inst[ni].mesh = bb->mesh;
        mat4_id(inst[ni].model);
        ni++;
        b->st.players++;
        b->st.bodies++;
        if (bb->inner) b->st.inner++;
    }
    const double t_bodies = tim_env ? bridge_now_ms() : 0.0;
    cloth_run_jobs(cjobs, ncjobs);
    const double t_cloth = tim_env ? bridge_now_ms() : 0.0;
    for (int i = 0; i < ncpend; i++) {
        const int loose = cpend[i].loose;
        bridge_cloth *cl = cpend[i].cl;
        int applied = 0;
        if (cpend[i].job >= 0 && cl->state[loose]) {
            const float *off = p6mcloth_offsets(cl->state[loose]);
            if (render_mesh_set_vertex_offsets(cpend[i].bb->mesh, cl->node_v[loose], off, cl->node_n[loose]) == 0)
                applied = 1;
        }
        if (!applied) (void)render_mesh_set_vertex_offsets(cpend[i].bb->mesh, NULL, NULL, 0);
        if (applied) b->st.cloth++;
    }
    const double t_apply = tim_env ? bridge_now_ms() : 0.0;
    for (int i = 0; i < BRIDGE_MAX_FACES; i++) {
        bridge_face *f = &b->face[i];
        if (!f->used || !f->captured) continue;
        const pes6_mesh *src = pes6_mesh_for_player(f->db_id);
        if (!src) { f->captured = 0; continue; }
        if (!f->mesh || f->src != src) {
            render_mesh_destroy(b->e, f->mesh);
            f->mesh = NULL; f->src = NULL;
            f->eye_mat[0] = f->eye_mat[1] = -1;
            f->mesh = face_mesh_from_pes6(b, src, f->eye_mat, err, errlen);
            if (!f->mesh) return -1;
            f->src = src;
            if (render_mesh_morph_count(f->mesh) > 0)
                (void)render_mesh_set_morphs(f->mesh, f->morph, PES6_MORPHS);
        } else if (render_mesh_morph_count(f->mesh) > 0) {
            (void)render_mesh_set_morphs(f->mesh, f->morph, PES6_MORPHS);
        }
        if (src->eyes) {
            for (int side = 0; side < 2; side++) {
                if (f->eye_mat[side] < 0) continue;
                const float du = (f->eye_ref[side * 2] != 0.0f && src->eyes->eye_dens[side][0] != 0.0f)
                    ? src->eyes->eye_dens[side][0] / f->eye_ref[side * 2] : 1.0f;
                const float dv = (f->eye_ref[side * 2 + 1] != 0.0f && src->eyes->eye_dens[side][1] != 0.0f)
                    ? src->eyes->eye_dens[side][1] / f->eye_ref[side * 2 + 1] : 1.0f;
                (void)render_mesh_set_material_uv(f->mesh, (uint32_t)f->eye_mat[side],
                    f->eye_uv[0], f->eye_uv[1], f->eye_uv[2] * du, f->eye_uv[3] * dv);
            }
        }
        float fw[16];
        mat4_mul(fw, inv_view, f->model);
        (void)render_mesh_set_lighting(f->mesh, f->light_ok ? &f->light : &unlit, fw);
        if (getenv("PES6_BRIDGE_LOG")) {
            static int flog;
            if (flog < 4 || (flog % 120) == 0)
                fprintf(stderr, "[bridge] cara %d: t=(%.1f %.1f %.1f) s=%.6f\n", f->db_id,
                        fw[12], fw[13], fw[14], sqrtf(fw[0] * fw[0] + fw[1] * fw[1] + fw[2] * fw[2]));
            flog++;
        }
        if (ni < BRIDGE_MAX_INST) {
            memset(&inst[ni], 0, sizeof inst[ni]);
            inst[ni].mesh = f->mesh;
            memcpy(inst[ni].model, fw, sizeof fw);
            ni++;
            b->st.faces++;
        }
        f->captured = 0;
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
    bridge_ball_shadow bsh;
    memset(&bsh, 0, sizeof bsh);
    if (b->ball && b->ball_model_ok && b->ball_captured && ni < BRIDGE_MAX_INST) {
        float ms[16], bm[16];
        memcpy(ms, b->ball_model, sizeof ms);
        for (int c = 0; c < 3; c++)
            for (int r = 0; r < 4; r++) ms[c * 4 + r] *= P6M_BALL_SCALE;
        mat4_mul(bm, inv_view, ms);
        (void)render_mesh_set_lighting(b->ball, b->ball_light_ok ? &b->ball_light : &unlit, bm);
        memset(&inst[ni], 0, sizeof inst[ni]);
        inst[ni].mesh = b->ball;
        memcpy(inst[ni].model, bm, sizeof bm);
        ni++;
        b->st.ball = 1;
        if (getenv("PES6_BRIDGE_LOG")) {
            static int nlog;
            if ((nlog++ % 120) == 0)
                fprintf(stderr, "[bridge] balon P6M t=(%.1f %.1f %.1f) s=%.6f\n",
                        bm[12], bm[13], bm[14], sqrtf(bm[0] * bm[0] + bm[1] * bm[1] + bm[2] * bm[2]));
        }
        memcpy(bsh.model, bm, sizeof bsh.model);
        float lo[3], hi[3];
        render_mesh_bounds(b->ball, lo, hi);
        float rloc = 0.0f;
        for (int k = 0; k < 3; k++) {
            const float a = fabsf(lo[k]), b2 = fabsf(hi[k]);
            if (a > rloc) rloc = a;
            if (b2 > rloc) rloc = b2;
        }
        const float sx = sqrtf(bsh.model[0] * bsh.model[0] + bsh.model[1] * bsh.model[1] + bsh.model[2] * bsh.model[2]);
        bsh.radius = rloc * sx;
        bsh.ok = bsh.radius > 0.0f;
    }
    b->ball_captured = 0;
    if (!b->st.ball && b->ball_orig.nv && b->ball_orig.ni >= 3 && ni < BRIDGE_MAX_INST) {
        bridge_ball_orig *o = &b->ball_orig;
        const uint64_t h = ball_orig_hash(o);
        if (!o->mesh || o->built_hash != h) {
            render_mesh_destroy(b->e, o->mesh);
            o->mesh = ball_orig_build(b, err, errlen);
            o->built_hash = o->mesh ? h : 0;
            if (!o->mesh) return -1;
        }
        float om[16];
        mat4_mul(om, inv_view, o->model);
        (void)render_mesh_set_lighting(o->mesh, o->light_ok ? &o->light : &unlit, om);
        memset(&inst[ni], 0, sizeof inst[ni]);
        inst[ni].mesh = o->mesh;
        memcpy(inst[ni].model, om, sizeof om);
        ni++;
        b->st.ball = 1;
        memcpy(bsh.model, om, sizeof bsh.model);
        float rad = 0.0f;
        const float cx = om[12], cy = om[13], cz = om[14];
        for (uint32_t i = 0; i < o->nv; i++) {
            const float px = o->pos[3u * i], py = o->pos[3u * i + 1u], pz = o->pos[3u * i + 2u];
            const float dx = om[0] * px + om[4] * py + om[8] * pz + om[12] - cx;
            const float dy = om[1] * px + om[5] * py + om[9] * pz + om[13] - cy;
            const float dz = om[2] * px + om[6] * py + om[10] * pz + om[14] - cz;
            const float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (d > rad) rad = d;
        }
        bsh.radius = rad;
        bsh.ok = rad > 0.0f;
    }
    if (bsh.ok) {
        const pes6_ball *bo = pes6_ball_obj();
        if (bo) { bsh.lx = bo->pos.x; bsh.lz = bo->pos.z; }
        else { bsh.lx = -5.0f * bsh.model[12]; bsh.lz = 5.0f * bsh.model[14]; }
    }
    b->ball_orig.nv = 0;
    b->ball_orig.ni = 0;
    if (heads_frame(b, inst, &ni, inv_view, &unlit, err, errlen) != 0) return -1;
    b->head_frame++;
    shadows_build(b, ssrc, &bsh, view, inv_view);
    mask_auto_build(b);
    render_overlay_batch shb[130], ovb[130];
    uint32_t nsh = 0, nov = 0;
    /* La capa de suelo del juego (escudos): ZTEST ALWAYS sobre el cesped y bajo las sombras. */
    for (int i = 0; i < b->nov && i < 256 && nsh < 64; i++) {
        bridge_ovbatch *o = &b->ov[i];
        if (o->shadow != 2 || !o->n) continue;
        for (uint32_t k = 0; k < o->n; k++) {
            const float x = o->v[k].x, y = o->v[k].y, z = o->v[k].z;
            o->v[k].x = inv_view[0] * x + inv_view[4] * y + inv_view[8] * z + inv_view[12];
            o->v[k].y = inv_view[1] * x + inv_view[5] * y + inv_view[9] * z + inv_view[13];
            o->v[k].z = inv_view[2] * x + inv_view[6] * y + inv_view[10] * z + inv_view[14];
        }
        memset(&shb[nsh], 0, sizeof shb[nsh]);
        shb[nsh].verts = o->v;
        shb[nsh].count = o->n;
        shb[nsh].tex = ovtex_ready(b, o->tx);
        shb[nsh].fog = o->fog;
        for (int k = 0; k < 3; k++) shb[nsh].fog_rgb[k] = (float)((o->fog_color >> (8 * k)) & 0xFF) / 255.0f;
        if (shb[nsh].tex) nsh++;
    }
    if (b->shadow_n >= 3) {
        memset(&shb[nsh], 0, sizeof shb[nsh]);
        shb[nsh].verts = b->shadow_v;
        shb[nsh].count = b->shadow_n;
        shb[nsh].tex = NULL;
        shb[nsh].depth_test = 0;            /* ZTEST=ALWAYS, ZMSK=0 */
        nsh++;
    }
    if (b->nov > 256) { if (err && errlen) snprintf(err, errlen, "render_bridge: demasiados lotes de overlay"); return -1; }
    for (int i = 0; i < b->nov && i < 256; i++) {
        if (!b->ov[i].n || b->ov[i].shadow == 2) continue;
        render_overlay_batch *dst;
        if (b->ov[i].shadow) {
            if (nsh >= 130) continue;
            dst = &shb[nsh++];
        } else {
            if (nov >= 130) continue;
            dst = &ovb[nov++];
        }
        memset(dst, 0, sizeof *dst);
        dst->verts = b->ov[i].v;
        dst->count = b->ov[i].n;
        dst->tex = b->ov[i].tx ? ovtex_ready(b, b->ov[i].tx) : NULL;
        dst->depth_test = b->ov[i].shadow ? 0 : b->ov[i].depth_test;
    }
    b->st.overlays = (int)nov;
    b->nov = 0;
    b->st.draws = 0;
    const double t_pre = tim_env ? bridge_now_ms() : 0.0;
    if (render_frame_scene_overlay_split(b->e, inst, ni, stadium_count, view_proj,
                                         shb, nsh, ovb, nov, err, errlen) != 0) return -1;
    b->st.draws = render_engine_draw_calls(b->e);
    if (tim_env) {
        const double t_end = bridge_now_ms();
        tsum[0] += t_end - t_start;
        tsum[1] += t_sync - t_start;
        tsum[2] += t_bodies - t_sync;
        tsum[3] += t_pre - t_bodies;
        tsum[4] += t_end - t_pre;
        tsum[5] += t_cloth - t_bodies;
        tsum[6] += t_apply - t_cloth;
        tsum[7] += t_pre - t_apply;
        if (++tn % 120u == 0) {
            fprintf(stderr, "[bridge-time] %u: total %.2f sync %.2f bodies %.2f mas_cpu %.2f gpu_render %.2f ms (cloth %.2f apply %.2f resto %.2f)\n",
                    tn, tsum[0] / 120.0, tsum[1] / 120.0, tsum[2] / 120.0, tsum[3] / 120.0, tsum[4] / 120.0,
                    tsum[5] / 120.0, tsum[6] / 120.0, tsum[7] / 120.0);
            memset(tsum, 0, sizeof tsum);
        }
    }
    return 0;
}

void pes6_render_bridge_stats_get(const pes6_render_bridge *b, pes6_render_bridge_stats *out) {
    if (!out) return;
    if (!b) { memset(out, 0, sizeof *out); return; }
    *out = b->st;
}
