/* PES6PORT -- cuerpos nativos P6M y su sustitucion en el GE (docs/81).
 *
 * El cuerpo de cada jugador es un P6M FULL en <raiz>/assets/bodies/bodyNNNN.p6m:
 *   - secciones node/cat de la geometria (incluidas manos, guante, botas y camisas),
 *   - SKEL: huesos t1_00..t1_18 (tabla 1 del rig PSP) y t2_NN (tabla 2 local),
 *   - pesos por vertice e invBind = inversa de la pose de reposo.
 * El runtime no lee VIF ni modelos de PC: p6m_file_load() carga solo P6M nativo.
 * La animacion sale del rig vivo 0x089AFF10; la tabla 2 se compone con los locales del SKEL.
 * La geometria P6M de reposo esta en unidades del modelo ((raw/16) * T1_rest); para llevar
 * la matriz viva al mismo espacio se multiplica por S_in = diag(1/2048,1/2048,1/2048,1)
 * antes de invBind: en reposo el skin resultante es la escala global del juego.
 */
#include "p6mbody.h"

#include "kits.h"
#include "p6m.h"
#include "pes6_game.h"
#include "ps2vis.h"

#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <psprecomp/hle.h>

#define BODY_BATCHES 256
#define BODY_BONES   8

/* ---- adaptador P6M -> mallas del GE ------------------------------------- */

typedef struct { uint32_t first, count; uint8_t id[BODY_BONES]; int n; } body_tramo;
typedef struct { uint32_t *idx; uint32_t n, cap; } tri_acc;

typedef struct {
    int node_sel;                /* -1 = todos los nodos */
    uint64_t cat_bits;
    pes6_ge_mesh mesh;
    float *v;
    uint8_t *wt;
    uint32_t *idx;
    body_tramo tr[BODY_BATCHES];
    uint32_t ntr;
    uint32_t nv, nt, capv, capt;
    uint64_t uid;
    pes6_ge_batch gb[BODY_BATCHES];   /* batches con matrices de hueso de la ultima pose */
    uint32_t *src;               /* vertice P6M de cada vertice de la variante */
    float *formas;               /* copia deformada de v (manos), se rehace en cada dibujo */
    int con_formas;
} body_var;

/* Manos PES 2021: cuatro piezas (mano y guante de cada lado) con 9 formas, las de la entrada
 * 5451. Lado 0 = hueso t1_17, lado 1 = t1_18. */
#define FORMAS 9
#define PIEZAS 4
static const char *const PIEZA[PIEZAS] = { "hand_r", "hand_l", "glove_r", "glove_l" };

struct pes6_p6mbody {
    p6m_model M;
    char path[512];
    body_var *vars;
    int nvars, capvars;
    float *pose;                 /* scratch: nbones*16 skin matrices */
    float *live;                 /* scratch rig: nbones*16 matrices vivas en espacio P6M */
    unsigned char *done;         /* scratch rig: huesos resueltos en la pasada jerarquica */
    unsigned char *bone_kind;    /* 1 = t1_NN (rig vivo), 2 = t2_NN (local del SKEL) */
    int *bone_t1;                /* kind 1: indice 0..18 de tabla 1 */
    float (*bone_local)[16];     /* kind 2: local del SKEL con traslacion /2048 */
    float *rig_src;              /* ultima T1 viva copiada (19*16) */
    uint32_t rig_hash;
    int rig_valid;
    int32_t *forma_de;           /* por vertice P6M: pieza<<24 | indice en sus morphs, o -1 */
    const p6m_morph_chan *forma[PIEZAS][FORMAS];
};

static _Atomic uint64_t g_body_uid = 1;
static const float (*g_pesos)[FORMAS];   /* pesos del jugador que se esta dibujando (hilo del GE) */
static int setup_formas(pes6_p6mbody *b, char *err, size_t errlen);
static void pesos_de(uint32_t state, float out[2][FORMAS]);

static int grow_var(body_var *b, uint32_t nv, uint32_t nt) {
    if (nv > b->capv) {
        uint32_t c = b->capv ? b->capv : 256;
        while (c < nv) c *= 2;
        float *v = realloc(b->v, (size_t)c * 8 * sizeof(float));
        uint8_t *w = realloc(b->wt, (size_t)c * 8);
        uint32_t *src = realloc(b->src, (size_t)c * sizeof *src);
        if (v) b->v = v;
        if (w) b->wt = w;
        if (src) b->src = src;
        if (!v || !w || !src) return 0;
        b->capv = c;
    }
    if (nt > b->capt) {
        uint32_t c = b->capt ? b->capt : 256;
        while (c < nt) c *= 2;
        uint32_t *x = realloc(b->idx, (size_t)c * 3 * sizeof(uint32_t));
        if (!x) return 0;
        b->idx = x; b->capt = c;
    }
    return 1;
}

static int tri_bits(const p6m_model *m, uint32_t vi, uint64_t *bits) {
    if (vi >= m->nv || !m->joints || !m->weights) return 0;
    int any = 0;
    for (int k = 0; k < 4; k++) {
        const uint8_t w = m->weights[4 * (size_t)vi + (uint32_t)k];
        if (!w) continue;
        const uint32_t b = m->joints[4 * (size_t)vi + (uint32_t)k];
        if (b < 64) { *bits |= 1ull << b; any = 1; }
    }
    return any;
}

static uint64_t pack_bits(const p6m_model *m, uint32_t a, uint32_t b, uint32_t c) {
    uint64_t bits = 0, t;
    (void)tri_bits(m, a, &bits);
    t = 0; if (tri_bits(m, b, &t) && __builtin_popcountll(bits | t) <= BODY_BONES) bits |= t;
    t = 0; if (tri_bits(m, c, &t) && __builtin_popcountll(bits | t) <= BODY_BONES) bits |= t;
    return bits;
}

static int add_vertex(body_var *b, const body_tramo *tr, const p6m_model *m, uint32_t vi) {
    if (!grow_var(b, b->nv + 1, b->nt)) return -1;
    const uint32_t v = b->nv++;
    b->src[v] = vi;
    float *o = b->v + (size_t)v * 8;
    o[0] = m->pos[3 * (size_t)vi];
    o[1] = m->pos[3 * (size_t)vi + 1];
    o[2] = m->pos[3 * (size_t)vi + 2];
    o[3] = m->uv ? m->uv[2 * (size_t)vi] : 0.0f;
    o[4] = m->uv ? m->uv[2 * (size_t)vi + 1] : 0.0f;
    /* El VIF PS2 trae la normal con el signo contrario al que espera el GE del port
     * (la ruta VIF anterior usaba -nrm); se niega igual al adaptar el P6M. */
    o[5] = m->nrm ? -m->nrm[3 * (size_t)vi] : 0.0f;
    o[6] = m->nrm ? -m->nrm[3 * (size_t)vi + 1] : 0.0f;
    o[7] = m->nrm ? -m->nrm[3 * (size_t)vi + 2] : 1.0f;
    uint8_t *wt = b->wt + (size_t)v * 8;
    memset(wt, 0, 8);
    int sum = 0, big = 0;
    for (int k = 0; k < 4; k++) {
        const uint8_t q = m->weights ? m->weights[4 * (size_t)vi + (uint32_t)k] : 0;
        if (!q) continue;
        const uint32_t bone = m->joints ? m->joints[4 * (size_t)vi + (uint32_t)k] : 0;
        for (int s = 0; s < tr->n; s++) {
            if (tr->id[s] != bone) continue;
            const int val = wt[s] + q;
            wt[s] = (uint8_t)(val > 255 ? 255 : val);
            sum += q;
            if (wt[s] > wt[big]) big = s;
            break;
        }
    }
    if (!sum) { wt[0] = 128; }
    else if (sum < 128) wt[big] = (uint8_t)(wt[big] + (128 - sum));
    else if (sum > 128) {
        int tot = 0;
        for (int s = 0; s < 8; s++) tot += wt[s];
        if (tot > 0) {
            int acc = 0, last = 0;
            for (int s = 0; s < 8; s++) {
                if (!wt[s]) continue;
                const int q = wt[s] * 128 / tot;
                wt[s] = (uint8_t)q; acc += q; last = s;
            }
            wt[last] = (uint8_t)(wt[last] + (128 - acc));
        }
    }
    return (int)v;
}

static uint32_t fnv(uint32_t h, const void *data, size_t n);

static int build_variant(pes6_p6mbody *b, body_var *var, int node, uint64_t cat_bits) {
    const p6m_model *m = &b->M;
    var->nv = var->nt = var->ntr = 0;
    var->node_sel = node;
    var->cat_bits = cat_bits;
    if (var->uid == 0) var->uid = atomic_fetch_add(&g_body_uid, 1);
    uint32_t cap = 0, ntri = 0;
    typedef struct { uint32_t v[3]; uint64_t bits; uint8_t done; } ptri;
    ptri *tri = NULL;
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p6m_section *sec = &m->sec[s];
        if (node >= 0 && (int)sec->node != node) continue;
        if (cat_bits != ~0ull) {
            if (sec->cat >= 64 || !((cat_bits >> sec->cat) & 1ull)) continue;
        }
        if ((uint64_t)sec->first_index + sec->index_count > (uint64_t)m->nt * 3) continue;
        for (uint32_t t = 0; t + 2 < sec->index_count; t += 3) {
            const uint32_t a = m->idx[sec->first_index + t];
            const uint32_t bb = m->idx[sec->first_index + t + 1];
            const uint32_t c = m->idx[sec->first_index + t + 2];
            if (a >= m->nv || bb >= m->nv || c >= m->nv || a == bb || bb == c || a == c) continue;
            if (ntri == cap) {
                uint32_t nc = cap ? cap * 2 : 512;
                ptri *q = realloc(tri, (size_t)nc * sizeof *q);
                if (!q) { free(tri); return 0; }
                tri = q; cap = nc;
            }
            ptri *p = &tri[ntri++];
            p->v[0] = a; p->v[1] = bb; p->v[2] = c;
            p->bits = pack_bits(m, a, bb, c);
            p->done = 0;
        }
    }
    if (!ntri) { free(tri); return 0; }
    uint32_t *map = malloc((size_t)m->nv * sizeof *map);
    if (!map) { free(tri); return 0; }
    uint32_t left = ntri;
    while (left && var->ntr < BODY_BATCHES) {
        uint64_t set = 0;
        for (;;) {
            int best = 9; uint64_t add = 0;
            for (uint32_t i = 0; i < ntri && best > 1; i++) {
                if (tri[i].done) continue;
                const int fresh = __builtin_popcountll(tri[i].bits & ~set);
                if (fresh && fresh < best && __builtin_popcountll(set | tri[i].bits) <= BODY_BONES) {
                    best = fresh; add = tri[i].bits;
                }
            }
            if (!add) break;
            set |= add;
        }
        if (!set) {
            for (uint32_t i = 0; i < ntri; i++) if (!tri[i].done) { set = 1; tri[i].bits = 1; break; }
        }
        body_tramo *tr = &var->tr[var->ntr];
        memset(tr, 0, sizeof *tr);
        for (int k = 0; k < 64 && tr->n < BODY_BONES; k++)
            if ((set >> k) & 1ull) tr->id[tr->n++] = (uint8_t)k;
        tr->first = var->nt;
        tr->count = 0;
        for (int i = 0; i < (int)m->nv; i++) map[i] = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < ntri; i++) {
            if (tri[i].done || (tri[i].bits & ~set)) continue;
            if (!grow_var(var, var->nv, var->nt + 1)) break;
            for (int k = 0; k < 3; k++) {
                const uint32_t vi = tri[i].v[k];
                if (map[vi] == 0xFFFFFFFFu) {
                    const int nv = add_vertex(var, tr, m, vi);
                    if (nv < 0) break;
                    map[vi] = (uint32_t)nv;
                }
                var->idx[var->nt * 3 + (uint32_t)k] = map[vi];
            }
            var->nt++;
            tr->count++;
            tri[i].done = 1;
            left--;
        }
        var->ntr++;
    }
    free(map); free(tri);
    memset(&var->mesh, 0, sizeof var->mesh);
    var->mesh.v = var->v; var->mesh.nv = var->nv;
    var->mesh.idx = var->idx; var->mesh.nt = var->nt;
    var->mesh.wt = var->wt;
    var->mesh.batch = var->gb;
    var->mesh.nbatch = var->ntr;
    var->mesh.uid = var->uid;
    var->mesh.scale = 1.0f;
    var->mesh.game_uv = 1;
    var->con_formas = 0;
    for (uint32_t i = 0; b->forma_de && i < var->nv && !var->con_formas; i++)
        var->con_formas = b->forma_de[var->src[i]] >= 0;
    if (var->con_formas) {
        var->formas = malloc((size_t)var->nv * 8 * sizeof(float));
        if (!var->formas) return 0;
        var->mesh.uid = 0;           /* los vertices cambian: nada de buffers fijos */
    }
    /* textura propia: solo si todas las secciones dibujadas usan la misma (botines); si no,
     * se queda la del juego */
    int tex = -2;
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p6m_section *sec = &m->sec[s];
        if (node >= 0 && (int)sec->node != node) continue;
        if (cat_bits != ~0ull && (sec->cat >= 64 || !((cat_bits >> sec->cat) & 1ull))) continue;
        const int t = sec->mat < m->nmats ? m->mats[sec->mat].tex : -1;
        tex = tex == -2 || tex == t ? t : -1;
    }
    if (tex >= 0 && (uint32_t)tex < m->ntex) {
        var->mesh.px = (const uint32_t *)(const void *)m->tex[tex].data;
        var->mesh.tw = m->tex[tex].w;
        var->mesh.th = m->tex[tex].h;
        var->mesh.tex_hash = fnv(2166136261u, m->tex[tex].data, m->tex[tex].len);
        var->mesh.bilinear = 1;
        var->mesh.game_uv = 0;
    }
    for (uint32_t i = 0; i < var->ntr; i++) {
        var->gb[i].first = var->tr[i].first;
        var->gb[i].count = var->tr[i].count;
        memset(var->gb[i].bone, 0, sizeof var->gb[i].bone);
    }
    return var->nt > 0;
}

/* ---- matematica P6M (matrices 4x4 column-major, como p6m.c/p6m_view.c) ---- */
static void pm_mul(float o[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            o[c * 4 + r] = s;
        }
}

static void pm_trs(const float t[3], const float q[4], const float s[3], float m[16]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float l = sqrtf(x*x + y*y + z*z + w*w);
    if (l < 1e-12f) { x = y = z = 0.0f; w = 1.0f; l = 1.0f; }
    x /= l; y /= l; z /= l; w /= l;
    memset(m, 0, 64);
    m[0] = (1 - 2*y*y - 2*z*z) * s[0]; m[1] = (2*x*y + 2*z*w) * s[0]; m[2] = (2*x*z - 2*y*w) * s[0];
    m[4] = (2*x*y - 2*z*w) * s[1]; m[5] = (1 - 2*x*x - 2*z*z) * s[1]; m[6] = (2*y*z + 2*x*w) * s[1];
    m[8] = (2*x*z + 2*y*w) * s[2]; m[9] = (2*y*z - 2*x*w) * s[2]; m[10] = (1 - 2*x*x - 2*y*y) * s[2];
    m[12] = t[0]; m[13] = t[1]; m[14] = t[2]; m[15] = 1.0f;
}

static void sample_chan(const p6m_chan *c, float t, float out[4]) {
    if (!c || !c->nkeys || !c->times || !c->vals) return;
    if (t <= c->times[0]) { memcpy(out, c->vals, 16); return; }
    if (t >= c->times[c->nkeys - 1]) { memcpy(out, c->vals + 4 * (c->nkeys - 1), 16); return; }
    uint32_t hi = 1;
    while (hi < c->nkeys && c->times[hi] < t) hi++;
    const uint32_t lo = hi - 1;
    const float dt = c->times[hi] - c->times[lo];
    const float a = dt > 1e-9f ? (t - c->times[lo]) / dt : 0.0f;
    for (int k = 0; k < 4; k++) out[k] = c->vals[4 * lo + (uint32_t)k] * (1.0f - a) + c->vals[4 * hi + (uint32_t)k] * a;
    if (c->path == 1) {
        const float l = sqrtf(out[0]*out[0] + out[1]*out[1] + out[2]*out[2] + out[3]*out[3]);
        if (l > 1e-12f) for (int k = 0; k < 4; k++) out[k] /= l;
    }
}

static int pose_eval(const pes6_p6mbody *b, int anim, float time, float *skin) {
    const p6m_model *m = &b->M;
    if (!m->nbones || !m->bones) return 0;
    const uint32_t nb = m->nbones;
    float *loc = malloc((size_t)nb * 16 * sizeof(float));
    float *glob = malloc((size_t)nb * 16 * sizeof(float));
    unsigned char *done = calloc((size_t)nb, 1);
    if (!loc || !glob || !done) { free(loc); free(glob); free(done); return 0; }
    const int use_anim = anim >= 0 && (uint32_t)anim < m->nanims && m->anims;
    for (uint32_t i = 0; i < nb; i++) {
        float t[3] = { m->bones[i].t[0], m->bones[i].t[1], m->bones[i].t[2] };
        float q[4] = { m->bones[i].r[0], m->bones[i].r[1], m->bones[i].r[2], m->bones[i].r[3] };
        float s[3] = { m->bones[i].s[0], m->bones[i].s[1], m->bones[i].s[2] };
        if (use_anim) {
            const p6m_anim *a = &m->anims[anim];
            for (uint32_t c = 0; c < a->nch; c++) {
                const p6m_chan *ch = &a->ch[c];
                if (ch->bone != i) continue;
                float o[4] = {0,0,0,0};
                sample_chan(ch, time, o);
                if (ch->path == 0) { t[0] = o[0]; t[1] = o[1]; t[2] = o[2]; }
                else if (ch->path == 1) { q[0] = o[0]; q[1] = o[1]; q[2] = o[2]; q[3] = o[3]; }
                else if (ch->path == 2) { s[0] = o[0]; s[1] = o[1]; s[2] = o[2]; }
            }
        }
        pm_trs(t, q, s, loc + 16 * (size_t)i);
    }
    uint32_t left = nb;
    for (int pass = 0; pass < (int)nb && left; pass++) {
        int progress = 0;
        for (uint32_t i = 0; i < nb; i++) {
            if (done[i]) continue;
            const uint32_t p = m->bones[i].parent;
            if (p == 0xFFFFFFFFu || p >= nb) { memcpy(glob + 16 * (size_t)i, loc + 16 * (size_t)i, 64); done[i] = 1; left--; progress = 1; }
            else if (done[p]) { pm_mul(glob + 16 * (size_t)i, glob + 16 * (size_t)p, loc + 16 * (size_t)i); done[i] = 1; left--; progress = 1; }
        }
        if (!progress) break;
    }
    for (uint32_t i = 0; i < nb; i++) {
        if (done[i]) pm_mul(skin + 16 * (size_t)i, glob + 16 * (size_t)i, m->bones[i].inv_bind);
        else pm_trs((const float[3]){0,0,0}, (const float[4]){0,0,0,1}, (const float[3]){1,1,1}, skin + 16 * (size_t)i);
    }
    free(loc); free(glob); free(done);
    return 1;
}

/* Huesos giro_<antebrazo>_<porcentaje>: llevan esa parte de la torsion de la mano sobre el eje
 * codo -> muneca, para que la piel no se estrangule en la muneca. bone_local guarda el eje (en
 * el espacio del antebrazo) y la fraccion. */
static int giro_setup(pes6_p6mbody *b, uint32_t i) {
    const p6m_model *m = &b->M;
    int fore = -1, pct = 0, hand = -1;
    if (sscanf(m->bones[i].name, "giro_%d_%d", &fore, &pct) != 2 || (fore != 14 && fore != 15))
        return 0;
    int ante = -1;
    for (uint32_t k = 0; k < m->nbones; k++) {
        int t = -1;
        if (sscanf(m->bones[k].name, "t1_%d", &t) != 1) continue;
        if (t == fore) ante = (int)k;
        if (t == fore + 3) hand = (int)k;
    }
    if (ante < 0 || hand < 0) return 0;
    const float *ih = m->bones[hand].inv_bind, *ia = m->bones[ante].inv_bind;
    float w[3], e[3], n = 0;
    for (int k = 0; k < 3; k++)
        w[k] = -(ih[4 * k] * ih[12] + ih[4 * k + 1] * ih[13] + ih[4 * k + 2] * ih[14]);
    for (int k = 0; k < 3; k++) {
        e[k] = ia[k] * w[0] + ia[4 + k] * w[1] + ia[8 + k] * w[2] + ia[12 + k];
        n += e[k] * e[k];
    }
    if (n <= 0) return 0;
    for (int k = 0; k < 3; k++) b->bone_local[i][k] = e[k] / sqrtf(n);
    b->bone_local[i][3] = (float)pct / 100.0f;
    b->bone_t1[i] = fore;
    return 1;
}

/* out = antebrazo * giro(eje, fraccion * torsion de la mano respecto del antebrazo) */
static void giro_pose(float out[16], const float *F, const float *H, const float eje[4]) {
    float R[3][3];                  /* rotacion local de la mano: F^T H sin escala */
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            const float *f = F + 4 * r, *h = H + 4 * c;
            const float nf = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
            const float nh = sqrtf(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
            R[r][c] = (f[0] * h[0] + f[1] * h[1] + f[2] * h[2]) / (nf * nh);
        }
    float q[4];                     /* x y z w */
    const float tr = R[0][0] + R[1][1] + R[2][2];
    if (tr > 0) {
        const float s = 2 * sqrtf(1 + tr);
        q[3] = s / 4; q[0] = (R[2][1] - R[1][2]) / s;
        q[1] = (R[0][2] - R[2][0]) / s; q[2] = (R[1][0] - R[0][1]) / s;
    } else {
        const int i = R[0][0] > R[1][1] && R[0][0] > R[2][2] ? 0 : R[1][1] > R[2][2] ? 1 : 2;
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        const float s = 2 * sqrtf(1 + R[i][i] - R[j][j] - R[k][k]);
        q[i] = s / 4; q[j] = (R[j][i] + R[i][j]) / s;
        q[k] = (R[k][i] + R[i][k]) / s; q[3] = (R[k][j] - R[j][k]) / s;
    }
    if (q[3] < 0) for (int k = 0; k < 4; k++) q[k] = -q[k];
    const float a = 2 * atan2f(q[0] * eje[0] + q[1] * eje[1] + q[2] * eje[2], q[3]) * eje[3];
    const float c = cosf(a), s = sinf(a), x = eje[0], y = eje[1], z = eje[2], t = 1 - c;
    const float G[3][3] = {{t * x * x + c, t * x * y - s * z, t * x * z + s * y},
                           {t * x * y + s * z, t * y * y + c, t * y * z - s * x},
                           {t * x * z - s * y, t * y * z + s * x, t * z * z + c}};
    memcpy(out, F, 16 * sizeof(float));
    for (int col = 0; col < 3; col++)
        for (int r = 0; r < 3; r++)
            out[4 * col + r] = F[r] * G[0][col] + F[4 + r] * G[1][col] + F[8 + r] * G[2][col];
}

/* Prepara el mapa hueso P6M -> rig vivo (t1_NN) / local de tabla 2 (t2_NN). */
static int setup_rig_map(pes6_p6mbody *b, char *err, size_t errlen) {
    const p6m_model *m = &b->M;
    const uint32_t nb = m->nbones;
    if (nb < 19) { if (err) snprintf(err, errlen, "P6M de cuerpo sin SKEL t1_00..t1_18"); return -1; }
    b->bone_kind = calloc(nb, 1);
    b->bone_t1 = malloc((size_t)nb * sizeof(int));
    b->bone_local = calloc(nb, sizeof *b->bone_local);
    b->live = malloc((size_t)nb * 16 * sizeof(float));
    b->done = calloc(nb, 1);
    b->rig_src = malloc(19 * 16 * sizeof(float));
    if (!b->bone_kind || !b->bone_t1 || !b->bone_local || !b->live || !b->done || !b->rig_src) {
        if (err) snprintf(err, errlen, "sin memoria (rig P6M)");
        return -1;
    }
    unsigned seen = 0;
    for (uint32_t i = 0; i < nb; i++) {
        int idx = -1;
        if (sscanf(m->bones[i].name, "t1_%d", &idx) == 1 && idx >= 0 && idx < 19) {
            b->bone_kind[i] = 1;
            b->bone_t1[i] = idx;
            seen |= 1u << idx;
        } else if (sscanf(m->bones[i].name, "t2_%d", &idx) == 1) {
            const uint32_t p = m->bones[i].parent;
            if (p >= nb) { if (err) snprintf(err, errlen, "hueso t2_%d sin padre valido", idx); return -1; }
            b->bone_kind[i] = 2;
            b->bone_t1[i] = -1;
            float l[16];
            pm_trs(m->bones[i].t, m->bones[i].r, m->bones[i].s, l);
            /* local de tabla 2 en el espacio del rig vivo: traslacion /2048 */
            l[12] /= 2048.0f; l[13] /= 2048.0f; l[14] /= 2048.0f;
            memcpy(b->bone_local[i], l, sizeof l);
        } else if (giro_setup(b, i)) {
            b->bone_kind[i] = 3;
        } else {
            if (err) snprintf(err, errlen, "hueso P6M sin nombre t1_NN/t2_NN: %s", m->bones[i].name);
            return -1;
        }
    }
    if (seen != 0x7FFFFu) { if (err) snprintf(err, errlen, "faltan huesos t1_00..t1_18 (mascara %05X)", seen); return -1; }
    b->rig_valid = 0;
    return 0;
}

/* Cuerpos PES 2021 marcados por el conversor: su antebrazo es mas largo que el de PSP, asi que
 * la mano cuelga de la muneca de la malla (movida por el antebrazo) y conserva el giro de PSP. */
#define WRIST_TAG "[muneca-malla]"

static void wrist_fix(pes6_p6mbody *b) {
    const p6m_model *m = &b->M;
    if (!strstr(m->source, WRIST_TAG)) return;
    for (int lado = 0; lado < 2; lado++) {
        int fore = -1, hand = -1;
        for (uint32_t i = 0; i < m->nbones; i++) {
            if (b->bone_kind[i] != 1) continue;
            if (b->bone_t1[i] == 14 + lado) fore = (int)i;
            if (b->bone_t1[i] == 17 + lado) hand = (int)i;
        }
        if (fore < 0 || hand < 0) continue;
        /* posicion de reposo de la muneca de la malla = -R^T t de inv_bind (rigida) */
        const float *ib = m->bones[hand].inv_bind, *F = b->pose + 16 * (size_t)fore;
        float w[3], m2[16];
        for (int k = 0; k < 3; k++)
            w[k] = -(ib[4 * k] * ib[12] + ib[4 * k + 1] * ib[13] + ib[4 * k + 2] * ib[14]);
        memcpy(m2, b->live + 16 * (size_t)hand, sizeof m2);
        for (int k = 0; k < 12; k++) m2[k] /= 2048.0f;
        for (int k = 0; k < 3; k++)
            m2[12 + k] = F[k] * w[0] + F[4 + k] * w[1] + F[8 + k] * w[2] + F[12 + k];
        pm_mul(b->pose + 16 * (size_t)hand, m2, ib);
    }
}

static int pose_from_rig(pes6_p6mbody *b, const float *t1, uint32_t rig_hash) {
    const p6m_model *m = &b->M;
    if (!m->nbones || !b->pose || !b->live || !t1) return 0;
    if (b->rig_valid && b->rig_hash == rig_hash &&
        !memcmp(b->rig_src, t1, 19 * 16 * sizeof(float))) return 1;
    memcpy(b->rig_src, t1, 19 * 16 * sizeof(float));
    b->rig_hash = rig_hash;
    b->rig_valid = 1;
    const uint32_t nb = m->nbones;
    memset(b->done, 0, nb);
    for (uint32_t i = 0; i < nb; i++) {
        if (b->bone_kind[i] != 1) continue;
        memcpy(b->live + 16 * (size_t)i, t1 + 16 * (size_t)b->bone_t1[i], 16 * sizeof(float));
        b->done[i] = 1;
    }
    for (uint32_t i = 0; i < nb; i++) {
        if (b->bone_kind[i] != 3) continue;
        const int fore = b->bone_t1[i];
        giro_pose(b->live + 16 * (size_t)i, t1 + 16 * (size_t)fore, t1 + 16 * (size_t)(fore + 3),
                  b->bone_local[i]);
        b->done[i] = 1;
    }
    uint32_t left = 0;
    for (uint32_t i = 0; i < nb; i++) if (!b->done[i]) left++;
    for (uint32_t pass = 0; pass < nb && left; pass++) {
        int progress = 0;
        for (uint32_t i = 0; i < nb; i++) {
            if (b->done[i] || b->bone_kind[i] != 2) continue;
            const uint32_t p = m->bones[i].parent;
            if (p >= nb || !b->done[p]) continue;
            pm_mul(b->live + 16 * (size_t)i, b->live + 16 * (size_t)p, b->bone_local[i]);
            b->done[i] = 1;
            left--;
            progress = 1;
        }
        if (!progress) break;
    }
    if (left) return 0;
    for (uint32_t i = 0; i < nb; i++) {
        float m2[16];
        memcpy(m2, b->live + 16 * (size_t)i, sizeof m2);
        /* S_in = diag(1/2048,1/2048,1/2048,1): escala las columnas lineales, no la traslacion. */
        for (int k = 0; k < 12; k++) m2[k] /= 2048.0f;
        pm_mul(b->pose + 16 * (size_t)i, m2, m->bones[i].inv_bind);
    }
    wrist_fix(b);
    return 1;
}

int pes6_p6mbody_load(const char *path, pes6_p6mbody **out, char *err, size_t errlen) {
    if (!path || !out) { if (err) snprintf(err, errlen, "argumentos"); return -1; }
    *out = NULL;
    pes6_p6mbody *b = calloc(1, sizeof *b);
    if (!b) { if (err) snprintf(err, errlen, "sin memoria"); return -1; }
    if (p6m_file_load(path, &b->M, err, errlen) != 0) { free(b); return -1; }
    if (!b->M.nv || !b->M.nt || !b->M.pos || !b->M.idx) {
        p6m_model_free(&b->M); free(b);
        if (err) snprintf(err, errlen, "P6M sin geometria");
        return -1;
    }
    if (setup_rig_map(b, err, errlen) != 0 || setup_formas(b, err, errlen) != 0) {
        pes6_p6mbody_free(b);
        return -1;
    }
    b->pose = malloc((size_t)b->M.nbones * 16 * sizeof(float));
    if (!b->pose) {
        if (err) snprintf(err, errlen, "sin memoria");
        pes6_p6mbody_free(b);
        return -1;
    }
    snprintf(b->path, sizeof b->path, "%s", path);
    *out = b;
    return 0;
}

void pes6_p6mbody_free(pes6_p6mbody *b) {
    if (!b) return;
    for (int i = 0; i < b->nvars; i++) {
        free(b->vars[i].v); free(b->vars[i].wt); free(b->vars[i].idx);
        free(b->vars[i].src); free(b->vars[i].formas);
    }
    free(b->vars); free(b->pose); free(b->forma_de);
    free(b->live); free(b->done); free(b->bone_kind); free(b->bone_t1);
    free(b->bone_local); free(b->rig_src);
    p6m_model_free(&b->M);
    free(b);
}

int pes6_p6mbody_bones(const pes6_p6mbody *b) { return b ? (int)b->M.nbones : 0; }
int pes6_p6mbody_anims(const pes6_p6mbody *b) { return b ? (int)b->M.nanims : 0; }
const char *pes6_p6mbody_bone_name(const pes6_p6mbody *b, int i) {
    return b && i >= 0 && (uint32_t)i < b->M.nbones ? b->M.bones[i].name : NULL;
}
const char *pes6_p6mbody_anim_name(const pes6_p6mbody *b, int i) {
    return b && i >= 0 && (uint32_t)i < b->M.nanims ? b->M.anims[i].name : NULL;
}
float pes6_p6mbody_anim_duration(const pes6_p6mbody *b, int anim) {
    return b && anim >= 0 && (uint32_t)anim < b->M.nanims ? b->M.anims[anim].duration : 0.0f;
}

static void fill_batch_bones(body_var *var, const pes6_p6mbody *b, const float *skin) {
    const uint32_t nb = b->M.nbones;
    const float ident[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    for (uint32_t i = 0; i < var->ntr; i++) {
        const body_tramo *tr = &var->tr[i];
        pes6_ge_batch *gb = &var->gb[i];
        gb->first = tr->first;
        gb->count = tr->count;
        for (int k = 0; k < 8; k++) {
            const float *M = skin && k < tr->n && tr->id[k] < nb ? skin + 16 * (size_t)tr->id[k] : ident;
            float *o = gb->bone + k * 12;
            o[0] = M[0];  o[1] = M[1];  o[2] = M[2];
            o[3] = M[4];  o[4] = M[5];  o[5] = M[6];
            o[6] = M[8];  o[7] = M[9];  o[8] = M[10];
            o[9] = M[12]; o[10] = M[13]; o[11] = M[14];
        }
    }
}

/* Inner (cat 54, PES 2021): con manga larga (cat 4) no se dibuja, va debajo de ella; con la
 * corta sustituye a la piel del brazo (nodo 0x65, cats de la manga), que si no lo atraviesa. */
#define INNER_CAT 54
#define ARM_SKIN_CATS ((1ull << 3) | (1ull << 4) | (0xFull << 30))

static uint64_t inner_cats(int node, uint64_t bits) {
    if (bits & (1ull << 4)) return bits & ~(1ull << INNER_CAT);
    if (node == 0x65 && (bits >> INNER_CAT & 1)) return bits & ~ARM_SKIN_CATS;
    return bits;
}

static body_var *get_variant(pes6_p6mbody *b, int node, uint64_t cat_bits) {
    if (!b) return NULL;
    cat_bits = inner_cats(node, cat_bits);
    for (int i = 0; i < b->nvars; i++)
        if (b->vars[i].node_sel == node && b->vars[i].cat_bits == cat_bits) return &b->vars[i];
    if (b->nvars == b->capvars) {
        int c = b->capvars ? b->capvars * 2 : 4;
        body_var *q = realloc(b->vars, (size_t)c * sizeof *q);
        if (!q) return NULL;
        b->vars = q; b->capvars = c;
        /* mesh.batch apunta a gb[] dentro de cada body_var: el realloc mueve el array y
         * deja esos punteros colgando. Se recompone en todas las variantes existentes. */
        for (int i = 0; i < b->nvars; i++) b->vars[i].mesh.batch = b->vars[i].gb;
    }
    body_var *var = &b->vars[b->nvars];
    memset(var, 0, sizeof *var);
    if (!build_variant(b, var, node, cat_bits)) {
        free(var->v); free(var->wt); free(var->idx); free(var->src); free(var->formas);
        return NULL;
    }
    b->nvars++;
    return var;
}

/* Cada forma es la pose 0 mas su delta: v = pose0 + suma(peso[k] * (pose[k] - pose0)), que
 * para pesos que suman 1 es la mezcla suma(peso[k] * pose[k]). La normal guardada va negada. */
static void aplicar_formas(const pes6_p6mbody *b, body_var *var, const float w[2][FORMAS]) {
    memcpy(var->formas, var->v, (size_t)var->nv * 8 * sizeof(float));
    for (uint32_t i = 0; w && i < var->nv; i++) {
        const int32_t f = b->forma_de[var->src[i]];
        if (f < 0) continue;
        const int pieza = f >> 24;
        const uint32_t j = (uint32_t)f & 0xFFFFFFu;
        float *o = var->formas + (size_t)i * 8;
        for (int k = 1; k < FORMAS; k++) {
            const float a = w[pieza & 1][k];
            const p6m_morph_chan *c = b->forma[pieza][k];
            if (a == 0.0f) continue;
            for (int x = 0; x < 3; x++) {
                o[x] += a * c->dv[3 * (size_t)j + (size_t)x];
                if (c->dnv) o[5 + x] -= a * c->dnv[3 * (size_t)j + (size_t)x];
            }
        }
    }
    var->mesh.v = var->formas;
}

/* Lee los canales <pieza>_<forma> del P6M. Las 9 formas de una pieza comparten vertices. */
static int setup_formas(pes6_p6mbody *b, char *err, size_t errlen) {
    int hay = 0;
    for (uint32_t i = 0; i < b->M.nmorph; i++) {
        const p6m_morph_chan *c = &b->M.morph[i];
        for (int p = 0; p < PIEZAS; p++) {
            const size_t n = strlen(PIEZA[p]);
            if (strncmp(c->name, PIEZA[p], n) || c->name[n] != '_') continue;
            const int k = c->name[n + 1] - '0';
            if (k >= 0 && k < FORMAS && !c->name[n + 2] && c->vidx && c->dv) { b->forma[p][k] = c; hay = 1; }
        }
    }
    if (!hay) return 0;
    b->forma_de = malloc((size_t)b->M.nv * sizeof *b->forma_de);
    if (!b->forma_de) { if (err) snprintf(err, errlen, "sin memoria"); return -1; }
    memset(b->forma_de, 0xFF, (size_t)b->M.nv * sizeof *b->forma_de);
    for (int p = 0; p < PIEZAS; p++) {
        const p6m_morph_chan *c0 = b->forma[p][0];
        for (int k = 0; k < FORMAS; k++) {
            const p6m_morph_chan *c = b->forma[p][k];
            if (!c != !c0 || (c && (c->count != c0->count || memcmp(c->vidx, c0->vidx, (size_t)c->count * 4)))) {
                if (err) snprintf(err, errlen, "formas de %s incompletas", PIEZA[p]);
                return -1;
            }
        }
        for (uint32_t j = 0; c0 && j < c0->count; j++)
            if (c0->vidx[j] < b->M.nv) b->forma_de[c0->vidx[j]] = (int32_t)(((uint32_t)p << 24) | j);
    }
    return 0;
}

const pes6_ge_mesh *pes6_p6mbody_mesh(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                      int anim, float time) {
    body_var *var = get_variant(b, node, cat_bits);
    if (!var) return NULL;
    if (anim < 0 || (uint32_t)anim >= b->M.nanims) anim = -1;
    pose_eval(b, anim, time, b->pose);
    if (var->con_formas) aplicar_formas(b, var, NULL);
    fill_batch_bones(var, b, b->pose);
    return &var->mesh;
}

const pes6_ge_mesh *pes6_p6mbody_mesh_rig(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                          const uint8_t *state_vis, const float *t1, uint32_t rig_hash) {
    if (!b || !t1) return NULL;
    if (state_vis) cat_bits = pes6_ps2vis_live(cat_bits, state_vis);
    body_var *var = get_variant(b, node, cat_bits);
    if (!var) return NULL;
    if (!pose_from_rig(b, t1, rig_hash)) return NULL;
    if (var->con_formas) aplicar_formas(b, var, g_pesos);
    fill_batch_bones(var, b, b->pose);
    return &var->mesh;
}

const pes6_ge_mesh *pes6_p6mbody_mesh_live(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                           const uint8_t *state_vis, int anim, float time) {
    return pes6_p6mbody_mesh(b, node, pes6_ps2vis_live(cat_bits, state_vis), anim, time);
}

/* ----runtime: identificacion del cuerpo PSP, poses y sustitucion en el GE ---- */

#define RIG_STRUCT 0x089AFF10u
#define RIG_FLOATS (19 * 16)
#define RIGS 256
#define SAME_DRAW 300
#define DRAWN 4096

#define RANGES 2048
#define STATES 512
#define MODELS 149
#define BODY_FIRST_ID 996
#define BLOCKS 64
#define NODE_BOOTS 0x70
#define BARE_HAND_CATS ((1ull << 2) | (1ull << 42))
#define GLOVE_CATS     ((1ull << 1) | (1ull << 53))
#define GAME_FIXED_HAND(c) ((c) >= 41 && (c) <= 50)

static struct { char path[1024]; pes6_p6mbody *b; int tried; } g_slot[MODELS];
static int g_body_assets;

extern void (*psp_hook_body_chunk_draw)(void);
extern void (*psp_hook_player_parts)(void);
void psp_orig_body_chunk_draw(void);
void psp_orig_player_parts(void);
extern void (*psp_hook_player_state_near)(void);
extern void (*psp_hook_hand_select)(void);
void psp_orig_player_state_near(void);
void psp_orig_hand_select(void);
void psp_func_08827324(void);                  /* (objeto, categoria, mascara): oculta/ensena una categoria */

/* Cuerpos "[manos-juego]": se encienden las manos y guantes deformables (animados) de la PSP,
 * que el juego trae apagados (docs/48), y no se dibujan las manos ni el guante del P6M. */
static int g_game_hands;
static int g_form_hands;
static struct { uint32_t state; float w[2][FORMAS]; } g_hand[STATES];
static unsigned g_nhand;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static float g_rig[RIGS][RIG_FLOATS];
static uint32_t g_rig_hash[RIGS];
static unsigned g_nrig, g_next;
static unsigned g_pushes, g_push_cur, g_push_peak;
static uint64_t g_push_vb;
static _Atomic uint32_t g_ver_range, g_ver_who, g_ver_vis, g_ver_block;
static uint32_t rig_hash_fn(const float *rig);

static const float *live_rig(void) {
    const uint32_t t1 = psp_read32(RIG_STRUCT);
    return t1 ? (const float *)psp_mem_ptr(t1, RIG_FLOATS * 4) : NULL;
}

static uint32_t push_rig(const float *r);
void pes6_p6mbody_capture(void) {
    if (!g_body_assets) return;
    const float *r = live_rig();
    if (!r) return;
    pthread_mutex_lock(&g_mu);
    push_rig(r);
    pthread_mutex_unlock(&g_mu);
}

static int has_bone(const float *rig, const float *B) {
    for (int m = 0; m < 19; m++) {
        const float *M = rig + m * 16;
        int k = 9;
        for (; k < 12; k++) {
            const float a = M[(k / 3) * 4 + k % 3];
            if (fabsf(a - B[k]) > 1e-4f * fabsf(a) + 1e-3f) break;
        }
        if (k < 12) continue;
        for (k = 0; k < 9; k++) {
            const float a = M[(k / 3) * 4 + k % 3];
            if (fabsf(a - B[k]) > 1e-4f * fabsf(a) + 1e-3f) break;
        }
        if (k == 9) return 1;
    }
    return 0;
}

static int find_rig(float out[RIG_FLOATS], uint32_t *hash_out, uint32_t *ver_out, int nweights) {
    const float *bones = NULL;
    (void)pes6_ge_bones(&bones);
    const int n = nweights < 8 ? nweights : 8;
    const float *live = pes6_ge_thread_on() ? NULL : live_rig();
    static unsigned last;
    static struct { float b[8 * 12]; int n; unsigned pushes; } miss;
    int found = 0;
    pthread_mutex_lock(&g_mu);
    *ver_out = atomic_load_explicit(&g_ver_who, memory_order_relaxed);
    if (!live && miss.n == n && miss.pushes == g_pushes && n && !memcmp(miss.b, bones, (size_t)n * 48)) {
        pthread_mutex_unlock(&g_mu);
        return 0;
    }
    for (int i = 0; i < n && !found; i++) {
        const float *B = bones + i * 12;
        if (fabsf(B[9]) + fabsf(B[10]) + fabsf(B[11]) < 1.0f) continue;
        if (live && has_bone(live, B)) {
            memcpy(out, live, RIG_FLOATS * 4);
            *hash_out = rig_hash_fn(live);
            found = 1;
            break;
        }
        for (unsigned k = 0; k < g_nrig; k++) {
            const unsigned r = (last + k) % g_nrig;
            if (!has_bone(g_rig[r], B)) continue;
            memcpy(out, g_rig[r], RIG_FLOATS * 4);
            *hash_out = g_rig_hash[r];
            last = r;
            found = 1;
            break;
        }
    }
    if (!found && n && !live) { memcpy(miss.b, bones, (size_t)n * 48); miss.n = n; miss.pushes = g_pushes; }
    pthread_mutex_unlock(&g_mu);
    return found;
}

typedef struct { uint32_t start, end, block; int node, cat; uint32_t sig; } range;
static range g_range[RANGES];
static int g_nrange;

static struct { uint32_t state; uint64_t bits; } g_vis[STATES];
static struct { uint32_t hash, state; } g_who[RIGS * 2];
static unsigned g_nvis, g_nwho;
static struct { uint32_t block; uint64_t cand[3]; int model; uint64_t reset_vb; } g_block[BLOCKS];
static unsigned g_nblock;

static uint32_t fnv(uint32_t h, const void *data, size_t n) {
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)data)[i]) * 16777619u;
    return h;
}

static const struct { uint32_t hash; uint64_t models[3]; } IDS[] = {
#include "body_ids.h"
};

static int body_available(int model) {
    return model >= 0 && model < MODELS && g_slot[model].path[0] != 0;
}

static pes6_p6mbody *body_get(int model) {
    if (!body_available(model)) return NULL;
    if (g_slot[model].b) return g_slot[model].b;
    if (g_slot[model].tried) return NULL;
    g_slot[model].tried = 1;
    char err[160] = {0};
    pes6_p6mbody *b = NULL;
    if (pes6_p6mbody_load(g_slot[model].path, &b, err, sizeof err) != 0) {
        fprintf(stderr, "[p6mbody] %s: %s\n", g_slot[model].path, err);
        return NULL;
    }
    g_slot[model].b = b;
    return b;
}

static int p6mbody_any(const pes6_p6mbody *b, int node, uint64_t bits) {
    if (!b || !bits) return 0;
    for (uint32_t s = 0; s < b->M.nsec; s++) {
        const p6m_section *sec = &b->M.sec[s];
        if ((int)sec->node != node || sec->cat >= 64) continue;
        if ((bits >> sec->cat) & 1ull) return 1;
    }
    return 0;
}

static void identify(uint32_t block, uint32_t chunk, uint32_t size) {
    const uint32_t off = psp_read32(chunk + 0x08), nv = psp_read32(chunk + 0x10), vtype = psp_read32(chunk + 0x2C);
    if ((vtype & 0x3FFFu) != 0x0522u) return;
    const uint32_t stride = 2 * (((vtype >> 14) & 7) + 1) + 14;
    if (!nv || nv > 2000 || off >= size || nv * stride > size - off) return;
    const uint8_t *v = psp_mem_ptr(chunk + off, nv * stride);
    if (!v) return;
    const uint32_t h = fnv(2166136261u, v, nv * stride);
    size_t lo = 0, hi = sizeof IDS / sizeof *IDS;
    while (lo < hi) { const size_t mid = (lo + hi) / 2; if (IDS[mid].hash < h) lo = mid + 1; else hi = mid; }
    if (lo == sizeof IDS / sizeof *IDS || IDS[lo].hash != h) return;
    unsigned k = 0;
    while (k < g_nblock && k < BLOCKS && g_block[k].block != block) k++;
    if (k == g_nblock || k == BLOCKS) {
        k = g_nblock++ % BLOCKS;
        g_block[k].block = block;
        memset(g_block[k].cand, 0xFF, sizeof g_block[k].cand);
        g_block[k].model = -1;
    }
    uint64_t c[3];
    for (int w = 0; w < 3; w++) c[w] = g_block[k].cand[w] & IDS[lo].models[w];
    if (!(c[0] | c[1] | c[2])) memcpy(c, IDS[lo].models, sizeof c);
    memcpy(g_block[k].cand, c, sizeof c);
    for (int m = 0; m < MODELS; m++) {
        if (!(c[m / 64] >> (m % 64) & 1)) continue;
        if (m == g_block[k].model) return;
        if (!body_available(m)) continue;
        g_block[k].model = m;
        fprintf(stderr, "[p6mbody] bloque %08x: modelo %d (body%04d.p6m)\n", block, m, BODY_FIRST_ID + m);
        return;
    }
    g_block[k].model = -1;
}

static int range_after(uint32_t a) {
    int lo = 0, hi = g_nrange;
    while (lo < hi) { const int m = (lo + hi) / 2; if (g_range[m].end > a) hi = m; else lo = m + 1; }
    return lo;
}

static uint32_t rig_hash_fn(const float *rig) {
    uint32_t h = 2166136261u, w;
    for (int k = 0; k < 16; k++) { memcpy(&w, rig + k, 4); h = (h ^ w) * 16777619u; }
    for (int b = 1; b < 19; b++)
        for (int k = 12; k < 15; k++) { memcpy(&w, rig + b * 16 + k, 4); h = (h ^ w) * 16777619u; }
    return h;
}

static uint32_t push_rig(const float *r) {
    if (g_nrig && !memcmp(g_rig[(g_next + RIGS - 1) % RIGS], r, sizeof g_rig[0]))
        return g_rig_hash[(g_next + RIGS - 1) % RIGS];
    const uint32_t h = rig_hash_fn(r);
    memcpy(g_rig[g_next], r, sizeof g_rig[0]);
    g_rig_hash[g_next] = h;
    g_pushes++;
    g_next = (g_next + 1) % RIGS;
    if (g_nrig < RIGS) g_nrig++;
    return h;
}

static uint32_t chunk_sig(uint32_t chunk, uint32_t size) {
    const uint32_t off = psp_read32(chunk + 0x08), nv = psp_read32(chunk + 0x10), vtype = psp_read32(chunk + 0x2C);
    if (!nv || nv > 2000 || off >= size) return 0;
    const uint32_t stride = 2 * (((vtype >> 14) & 7) + 1) + 14;
    uint32_t n = nv * stride;
    if (n > size - off) return 0;
    if (n > 512) n = 512;
    const uint8_t *v = psp_mem_ptr(chunk + off, n);
    return v ? fnv(fnv(2166136261u, &nv, sizeof nv), v, n) : 0;
}

static void chunk_hook(void) {
    const uint32_t block = psp_cpu.r[4], chunk = psp_cpu.r[5], state = psp_cpu.r[6];
    const uint32_t size = psp_read32(chunk), node = psp_read32(chunk + 0x34);
    const uint32_t nn = psp_read32(block + 0x38), ids = block + psp_read32(block + 0x3C);
    if (size > 0xB0 && size < 0x40000 && node < nn && nn <= 64) {
        const range r = { chunk & 0x0FFFFFFFu, (chunk & 0x0FFFFFFFu) + size, block,
                          (int)psp_read32(ids + 4 * node), psp_read8(chunk + 0x43), chunk_sig(chunk, size) };
        const float *rig = live_rig();
        static uint32_t last_state, last_hash;
        static uint64_t last_vblank;
        pthread_mutex_lock(&g_mu);
        if (rig && (state != last_state || psp_display_vblanks() != last_vblank)) {
            last_state = state;
            last_vblank = psp_display_vblanks();
            if (last_vblank != g_push_vb) { if (g_push_cur > g_push_peak) g_push_peak = g_push_cur; g_push_cur = 0; g_push_vb = last_vblank; }
            g_push_cur++;
            last_hash = push_rig(rig);
            g_who[g_nwho % (RIGS * 2)].hash = last_hash;
            g_who[g_nwho++ % (RIGS * 2)].state = state;
            atomic_fetch_add_explicit(&g_ver_who, 1, memory_order_release);
        }
        const int i = range_after(r.start);
        if (i >= g_nrange || memcmp(&g_range[i], &r, sizeof r)) {
            static unsigned reused;
            if (i < g_nrange && g_range[i].start == r.start && g_range[i].end == r.end && g_range[i].sig != r.sig) {
                if (reused++ < 40) fprintf(stderr, "[p6mbody] bloque %08x: otro cuerpo en la misma memoria (trozo %08x)\n", block, chunk);
                for (unsigned k = 0; k < g_nblock && k < BLOCKS; k++)
                    if (g_block[k].block == block && g_block[k].reset_vb != psp_display_vblanks()) {
                        g_block[k].reset_vb = psp_display_vblanks();
                        memset(g_block[k].cand, 0xFF, sizeof g_block[k].cand);
                        g_block[k].model = -1;
                        atomic_fetch_add_explicit(&g_ver_block, 1, memory_order_release);
                    }
            }
            identify(block, chunk, size);
            atomic_fetch_add_explicit(&g_ver_block, 1, memory_order_release);
            int j = i;
            while (j < g_nrange && g_range[j].start < r.end) j++;
            if (g_nrange - (j - i) + 1 > RANGES) { g_nrange = 0; g_range[g_nrange++] = r; }
            else {
                memmove(g_range + i + 1, g_range + j, (size_t)(g_nrange - j) * sizeof *g_range);
                g_nrange += 1 - (j - i);
                g_range[i] = r;
            }
            atomic_fetch_add_explicit(&g_ver_range, 1, memory_order_release);
        }
        pthread_mutex_unlock(&g_mu);
    }
    psp_orig_body_chunk_draw();
}

static void parts_hook(void) {
    const uint32_t obj = psp_cpu.r[4];
    psp_orig_player_parts();
    const uint32_t set = psp_read32(obj + 0x10), extra = psp_read32(obj + 0x14);
    const uint8_t *o = psp_mem_ptr(obj, 0x20C), *p = psp_mem_ptr(extra, 16);
    if (!o || !p || !set) return;
    const int n = (int8_t)psp_read8(set + 4);
    const uint32_t pairs = psp_read32(set + 0x14);
    if (n <= 0 || n > 8 || !pairs) return;
    const uint64_t bits = pes6_ps2vis(o, p) | (g_game_hands ? 0 : BARE_HAND_CATS);
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < n; i++) {
        const uint32_t state = psp_read32(pairs + 8u * (uint32_t)i + 4);
        unsigned k = 0;
        while (k < g_nvis && k < STATES && g_vis[k].state != state) k++;
        if (k == g_nvis || k == STATES) k = g_nvis++ % STATES;
        g_vis[k].state = state;
        g_vis[k].bits = bits;
    }
    atomic_fetch_add_explicit(&g_ver_vis, 1, memory_order_release);
    pthread_mutex_unlock(&g_mu);
}

static int lookup_range(uint32_t vaddr, range *out, uint32_t *ver) {
    pthread_mutex_lock(&g_mu);
    vaddr &= 0x0FFFFFFFu;
    const int i = range_after(vaddr);
    const int ok = i < g_nrange && g_range[i].start <= vaddr;
    if (ok) *out = g_range[i];
    *ver = atomic_load_explicit(&g_ver_range, memory_order_relaxed);
    pthread_mutex_unlock(&g_mu);
    return ok;
}

static int lookup_model(uint32_t block, int *model, uint32_t *ver) {
    pthread_mutex_lock(&g_mu);
    *model = -1;
    for (unsigned k = 0; k < g_nblock && k < BLOCKS; k++)
        if (g_block[k].block == block) *model = g_block[k].model;
    *ver = atomic_load_explicit(&g_ver_block, memory_order_relaxed);
    pthread_mutex_unlock(&g_mu);
    return *model >= 0;
}

static int lookup_bits(uint32_t h, uint64_t *bits, uint32_t *state_out,
                       uint32_t *wver, uint32_t *vver) {
    pthread_mutex_lock(&g_mu);
    uint64_t b = 0;
    uint32_t st = 0;
    for (unsigned n = 0; n < RIGS * 2 && n < g_nwho && !b; n++) {
        const unsigned w = (g_nwho - 1 - n) % (RIGS * 2);
        if (g_who[w].hash != h) continue;
        for (unsigned k = 0; k < g_nvis && k < STATES; k++)
            if (g_vis[k].state == g_who[w].state) { b = g_vis[k].bits; st = g_who[w].state; }
    }
    *bits = b;
    *state_out = st;
    *wver = atomic_load_explicit(&g_ver_who, memory_order_relaxed);
    *vver = atomic_load_explicit(&g_ver_vis, memory_order_relaxed);
    pthread_mutex_unlock(&g_mu);
    return b != 0;
}

static uint64_t psp_cats(uint32_t block, int node) {
    static struct { uint32_t block, node, ver; uint64_t cats; } cache[64];
    static unsigned next;
    pthread_mutex_lock(&g_mu);
    const uint32_t ver = atomic_load_explicit(&g_ver_range, memory_order_relaxed);
    for (unsigned i = 0; i < 64; i++)
        if (cache[i].cats && cache[i].block == block && cache[i].node == (uint32_t)node && cache[i].ver == ver) {
            const uint64_t c = cache[i].cats;
            pthread_mutex_unlock(&g_mu);
            return c;
        }
    uint64_t c = 0;
    for (int i = 0; i < g_nrange; i++)
        if (g_range[i].block == block && g_range[i].node == node && g_range[i].cat >= 0 && g_range[i].cat < 64)
            c |= 1ull << g_range[i].cat;
    const unsigned k = next++ % 64;
    cache[k].block = block; cache[k].node = (uint32_t)node; cache[k].ver = ver; cache[k].cats = c;
    pthread_mutex_unlock(&g_mu);
    return c;
}

static int hook(uint32_t vaddr, uint32_t texaddr, int nweights, const pes6_ge_mesh **mesh) {
    if (nweights < 1) return 0;
    static float rig[RIG_FLOATS];
    static uint32_t rig_h, rig_ver;
    static int rig_ok;
    static range cr;
    static uint32_t cr_ver;
    static int cr_ok;
    static uint32_t cmodel_block, cmodel_ver;
    static int cmodel = -1, cmodel_ok;
    static uint32_t cbits_rh, cbits_wv, cbits_vv, cbits_state;
    static uint64_t cbits;
    static int cbits_ok;
    static struct { uint32_t hash, epoch, seq; } drawn[DRAWN];
    static unsigned pieces, nomodel, novis, misses;
    static uint64_t spent;
    static uint32_t target, epoch = 1, seq;
    if (pes6_ge_target() != target) { target = pes6_ge_target(); epoch++; }
    seq++;
    static uint64_t last_log;
    const uint64_t now = psp_display_vblanks();
    if (now - last_log >= 600) {
        pthread_mutex_lock(&g_mu);
        const unsigned peak = g_push_peak > g_push_cur ? g_push_peak : g_push_cur;
        g_push_peak = 0;
        pthread_mutex_unlock(&g_mu);
        if (pieces || nomodel || novis || misses)
            fprintf(stderr, "[p6mbody] poses guardadas por cuadro: hasta %u (caben %d)\n", peak, RIGS);
        if (pieces || nomodel || novis || misses)
            fprintf(stderr, "[p6mbody] 10 s: %u nodos P6M; primitivas del juego: %u sin modelo, %u sin piezas, %u sin pose; %u ms en huesos\n",
                    pieces, nomodel, novis, misses, (unsigned)(spent / 1000000));
        pieces = nomodel = novis = misses = 0;
        spent = 0;
        last_log = now;
    }
    range r;
    uint64_t bits = 0;
    const uint32_t rv = atomic_load_explicit(&g_ver_range, memory_order_acquire);
    if (!(cr_ok && cr_ver == rv && (vaddr & 0x0FFFFFFFu) >= cr.start && (vaddr & 0x0FFFFFFFu) < cr.end)) {
        if (!lookup_range(vaddr, &cr, &cr_ver)) { cr_ok = 0; return 0; }
        cr_ok = 1;
    }
    r = cr;
    static int keep_boots = -1;
    if (keep_boots < 0) keep_boots = getenv("PES6_GAME_BOOTS") != NULL;
    if (keep_boots && r.node == NODE_BOOTS) return 0;
    if (r.node == 0x65 && GAME_FIXED_HAND(r.cat)) { *mesh = NULL; return 1; }
    /* El modelo del kit (KITINFO +0x3C, o `model` de config.txt) manda: los cuerpos PSP de
     * muchos equipos son duplicados entre si y el hash no distingue cual de los modelos PS2
     * les toca. Asi todo equipo, tambien los sin licencia, usa el cuerpo PS2 y su UV de PS2
     * (nunca el UV/atlas de la PSP). El hash de body_ids.h queda como respaldo. */
    int model = pes6_kits_bound_model(texaddr);
    if (model >= 0 && body_available(model)) {
        static unsigned char told[MODELS];
        if (!told[model]) {
            told[model] = 1;
            fprintf(stderr, "[p6mbody] modelo del kit %d -> body%04d.p6m\n", model, BODY_FIRST_ID + model);
        }
    } else {
        const uint32_t bv = atomic_load_explicit(&g_ver_block, memory_order_acquire);
        if (!(cmodel_ok && cmodel_block == r.block && cmodel_ver == bv))
            lookup_model(r.block, &cmodel, &cmodel_ver), cmodel_block = r.block, cmodel_ok = 1;
        if (cmodel < 0) { nomodel++; return 0; }
        model = cmodel;
    }
    const float *bones = NULL;
    (void)pes6_ge_bones(&bones);
    const int nb = nweights < 8 ? nweights : 8;
    const uint32_t wv = atomic_load_explicit(&g_ver_who, memory_order_acquire);
    const uint32_t vv = atomic_load_explicit(&g_ver_vis, memory_order_acquire);
    int same = 0;
    if (pes6_ge_thread_on() && rig_ok && rig_ver == wv) {
        int seen = 0;
        same = 1;
        for (int i = 0; i < nb; i++) {
            const float *B = bones + i * 12;
            if (fabsf(B[9]) + fabsf(B[10]) + fabsf(B[11]) < 1.0f) continue;
            seen = 1;
            if (!has_bone(rig, B)) { same = 0; break; }
        }
        if (!seen) same = 0;
    }
    if (!same) rig_ok = 0;
    if (!rig_ok) {
        if (!find_rig(rig, &rig_h, &rig_ver, nweights)) { misses++; return 0; }
        rig_ok = 1;
    }
    if (!(cbits_ok && cbits_rh == rig_h && cbits_wv == wv && cbits_vv == vv)) {
        lookup_bits(rig_h, &cbits, &cbits_state, &cbits_wv, &cbits_vv);
        cbits_rh = rig_h;
        cbits_ok = 1;
    }
    bits = cbits;
    const uint8_t *vis = NULL;
    if (cbits_state) {
        vis = (const uint8_t *)psp_mem_ptr(cbits_state, 30);
        if (vis) bits = pes6_ps2vis_live(bits, vis);
    }
    pes6_p6mbody *bm = body_get(model);
    if (!bm) { nomodel++; return 0; }
    if (!bits) { novis++; return 0; }
    if (r.node == 0x7b && g_game_hands) { *mesh = NULL; return 1; }
    if (r.node == 0x7b) bits |= GLOVE_CATS;
    if (!p6mbody_any(bm, r.node, bits)) return 0;
    static int split = -1;
    if (split < 0) split = getenv("PES6_BODY_ONE_MESH") == NULL;
    if (split && r.cat >= 0 && r.cat < 64) {
        static uint32_t pc_block, pc_node, pc_ver;
        static uint64_t pc_cats;
        if (pc_ver != cr_ver || pc_block != r.block || pc_node != (uint32_t)r.node) {
            pc_cats = psp_cats(r.block, r.node);
            pc_block = r.block; pc_node = (uint32_t)r.node; pc_ver = cr_ver;
        }
        const uint64_t acc = (1ull << 8) | (1ull << 9) | (1ull << 16) | (1ull << 24) | (1ull << 25) |
                             (1ull << 27) | (1ull << 28) | (1ull << 45) | (1ull << 46) | (1ull << 47) | (1ull << 48);
        const uint64_t mine = (acc >> r.cat & 1) ? bits & (1ull << r.cat) : bits & ~(acc & pc_cats);
        if (!mine) { *mesh = NULL; return 1; }
        bits = mine;
    }
    const uint32_t key = fnv(fnv(fnv(rig_h, &r.node, sizeof r.node), &bits, sizeof bits), &model, sizeof model);
    *mesh = NULL;
    unsigned slot = key & (DRAWN - 1);
    for (int i = 0; i < 16 && drawn[slot].epoch == epoch; i++, slot = (slot + 1) & (DRAWN - 1))
        if (drawn[slot].hash == key) {
            if (seq - drawn[slot].seq > SAME_DRAW) break;
            drawn[slot].seq = seq;
            return 1;
        }
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    /* vis ya se aplico arriba; se pasa NULL para no recalcular la camisa sobre bits ya filtrados */
    float pesos[2][FORMAS];
    if (g_form_hands) { pesos_de(cbits_state, pesos); g_pesos = (const float (*)[FORMAS])pesos; }
    const pes6_ge_mesh *out = pes6_p6mbody_mesh_rig(bm, r.node, bits, NULL, rig, rig_h);
    g_pesos = NULL;
    if (!out || !out->nt) return 0;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    spent += (uint64_t)((t1.tv_sec - t0.tv_sec) * 1000000000ll + (t1.tv_nsec - t0.tv_nsec));
    drawn[slot].hash = key;
    drawn[slot].epoch = epoch;
    drawn[slot].seq = seq;
    *mesh = out;
    pieces++;
    return 1;
}

static int ends_p6m(const char *s) {
    const size_t n = strlen(s);
    return n > 4 && !strcmp(s + n - 4, ".p6m");
}

static void state_near_hook(void) {
    const uint32_t ent = psp_cpu.r[4];
    psp_orig_player_state_near();
    const uint32_t obj = psp_read32(ent + 16), regs = obj ? psp_read32(obj + 24) : 0;
    if (!regs) return;
    const uint32_t on = (psp_read32(ent + 12) | psp_read8(ent + 510)) != 0;
    psp_write32(regs + 28, on);
    psp_write32(regs + 56, on);
}

/* Con la mano deformable encendida se ocultan las mallas fijas 41-50 y, en el portero con
 * guantes, el guante estatico (categoria 1). */
static void hand_select_hook(void) {
    const uint32_t ent = psp_cpu.r[4];
    psp_orig_hand_select();
    const uint32_t obj = psp_read32(ent + 16), regs = obj ? psp_read32(obj + 24) : 0;
    if (!regs || !psp_read32(regs + 28)) return;
    const uint32_t save[4] = { psp_cpu.r[4], psp_cpu.r[5], psp_cpu.r[6], psp_cpu.r[31] };
    for (uint32_t c = 41; c < 51; c++) {
        psp_cpu.r[4] = obj; psp_cpu.r[5] = c; psp_cpu.r[6] = 0x20000000u;
        psp_func_08827324();
    }
    if (psp_read32(ent + 12) == 0) {
        psp_cpu.r[4] = obj; psp_cpu.r[5] = 1; psp_cpu.r[6] = 0x20011100u;
        psp_func_08827324();
    }
    psp_cpu.r[4] = save[0]; psp_cpu.r[5] = save[1]; psp_cpu.r[6] = save[2]; psp_cpu.r[31] = save[3];
}

/* hand_select (088485D4) corre tras copiar el juego los 9 pesos de cada mano (08812E88):
 * regs+0x24 -> mano del hueso t1_17 (categorias 41-45), regs+0x40 -> la de t1_18 (46-50). */
static void forms_hand_hook(void) {
    const uint32_t ent = psp_cpu.r[4];
    psp_orig_hand_select();
    const uint32_t obj = psp_read32(ent + 16), regs = obj ? psp_read32(obj + 24) : 0;
    if (!regs) return;
    float w[2][FORMAS];
    for (int l = 0; l < 2; l++) {
        const uint32_t r = psp_read32(regs + (l ? 0x40u : 0x24u)), a = r ? psp_read32(r + 24) : 0;
        const float *src = a ? (const float *)psp_mem_ptr(a, sizeof w[l]) : NULL;
        if (!src) return;
        memcpy(w[l], src, sizeof w[l]);
    }
    const int n = (int8_t)psp_read8(obj + 4);
    const uint32_t pairs = psp_read32(obj + 0x14);
    if (n <= 0 || n > 8 || !pairs) return;
    static unsigned told;
    if (told < 40) {
        float sum[2] = { 0.0f, 0.0f };
        for (int l = 0; l < 2; l++) for (int k = 0; k < FORMAS; k++) sum[l] += w[l][k];
        if (sum[0] != 0.0f || sum[1] != 0.0f) {
            told++;
            fprintf(stderr, "[p6mbody] pesos de mano: suma %.3f / %.3f\n", sum[0], sum[1]);
        }
    }
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < n; i++) {
        const uint32_t state = psp_read32(pairs + 8u * (uint32_t)i + 4);
        unsigned k = 0;
        while (k < g_nhand && k < STATES && g_hand[k].state != state) k++;
        if (k == g_nhand || k == STATES) k = g_nhand++ % STATES;
        g_hand[k].state = state;
        memcpy(g_hand[k].w, w, sizeof w);
    }
    pthread_mutex_unlock(&g_mu);
}

static void pesos_de(uint32_t state, float out[2][FORMAS]) {
    memset(out, 0, 2 * FORMAS * sizeof(float));
    pthread_mutex_lock(&g_mu);
    for (unsigned k = 0; k < g_nhand && k < STATES; k++)
        if (g_hand[k].state == state) { memcpy(out, g_hand[k].w, sizeof g_hand[k].w); break; }
    pthread_mutex_unlock(&g_mu);
}

void pes6_p6mbody_init(const char *root) {
    memset(g_slot, 0, sizeof g_slot);
    g_body_assets = 0;
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/assets/bodies", root && *root ? root : ".");
    DIR *d = opendir(dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.' || !ends_p6m(e->d_name)) continue;
            int id = -1, n = 0;
            if (sscanf(e->d_name, "body%d.p6m%n", &id, &n) != 1 || e->d_name[n] != '\0') continue;
            if (id < BODY_FIRST_ID || id >= BODY_FIRST_ID + MODELS) continue;
            char path[1600];
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            struct stat st;
            if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            const int m = id - BODY_FIRST_ID;
            if (g_slot[m].path[0]) continue;
            snprintf(g_slot[m].path, sizeof g_slot[m].path, "%s", path);
            g_body_assets++;
        }
        closedir(d);
    }
    if (!g_body_assets) {
        fprintf(stderr, "[p6mbody] sin cuerpos P6M en %s (se usan los cuerpos PSP)\n", dir);
        return;
    }
    pes6_ge_set_body(hook);
    psp_hook_body_chunk_draw = chunk_hook;
    psp_hook_player_parts = parts_hook;
    /* la marca se lee del primer cuerpo presente: un juego de cuerpos es de un solo tipo */
    for (int m = 0; m < MODELS; m++) {
        if (!g_slot[m].path[0]) continue;
        const pes6_p6mbody *b = body_get(m);
        g_game_hands = b && strstr(b->M.source, "[manos-juego]") != NULL;
        g_form_hands = b && b->forma_de != NULL;
        break;
    }
    if (g_game_hands) {
        psp_hook_player_state_near = state_near_hook;
        psp_hook_hand_select = hand_select_hook;
        fprintf(stderr, "[p6mbody] manos deformables del juego encendidas\n");
    } else if (g_form_hands) {
        psp_hook_hand_select = forms_hand_hook;
        fprintf(stderr, "[p6mbody] manos PES 2021 de 9 formas\n");
    }
    fprintf(stderr, "[p6mbody] %d cuerpo(s) P6M nativo(s) en %s; pose del rig vivo\n", g_body_assets, dir);
}
