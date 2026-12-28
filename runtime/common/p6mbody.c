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
#include "inner.h"

#include "kits.h"
#include "p6m.h"
#include "p6mcloth.h"
#include "pes6_game.h"
#include "ps2vis.h"
#include "ps2shadows.h"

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
    uint32_t *src;               /* vertice del P6M de cada vertice de la malla */
    float *vc;                   /* copia de v con la tela movida */
    int32_t *node;               /* nodo de tela de cada vertice (tela en la GPU) */
    int cloth_loose;
    int cloth;                   /* -1 sin mirar, 0 no tiene, 1 tiene vertices de tela */
    float *probe;                /* UV de las mangas dibujadas (nodo camiseta), para el color del inner */
    int nprobe;                  /* -1 sin mirar */
} body_var;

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
    int rig_low;
    int rig_valid;
    p6mcloth *cloth[2];          /* [camisa por fuera] */
};

static _Atomic uint64_t g_body_uid = 1;

static int grow_var(body_var *b, uint32_t nv, uint32_t nt) {
    if (nv > b->capv) {
        uint32_t c = b->capv ? b->capv : 256;
        while (c < nv) c *= 2;
        float *v = realloc(b->v, (size_t)c * 8 * sizeof(float));
        uint8_t *w = realloc(b->wt, (size_t)c * 8);
        if (!v || !w) { if (v) b->v = v; if (w) b->wt = w; return 0; }
        b->v = v; b->wt = w;
        uint32_t *src = realloc(b->src, (size_t)c * sizeof *src);
        if (!src) return 0;
        b->src = src; b->capv = c;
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

static int build_variant(pes6_p6mbody *b, body_var *var, int node, uint64_t cat_bits) {
    const p6m_model *m = &b->M;
    var->nv = var->nt = var->ntr = 0;
    var->node_sel = node;
    var->cloth = -1;
    var->nprobe = -1;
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
        } else {
            if (err) snprintf(err, errlen, "hueso P6M sin nombre t1_NN/t2_NN: %s", m->bones[i].name);
            return -1;
        }
    }
    if (seen != 0x7FFFFu) { if (err) snprintf(err, errlen, "faltan huesos t1_00..t1_18 (mascara %05X)", seen); return -1; }
    b->rig_valid = 0;
    return 0;
}

static int pose_from_rig(pes6_p6mbody *b, const float *t1, uint32_t rig_hash, int low13) {
    const p6m_model *m = &b->M;
    if (!m->nbones || !b->pose || !b->live || !t1) return 0;
    const size_t nfl = (low13 ? 13u : 19u) * 16u * sizeof(float);
    if (b->rig_valid && b->rig_hash == rig_hash && b->rig_low == low13 &&
        !memcmp(b->rig_src, t1, nfl)) return 1;
    memset(b->rig_src, 0, 19 * 16 * sizeof(float));
    memcpy(b->rig_src, t1, nfl);
    b->rig_hash = rig_hash;
    b->rig_low = low13;
    b->rig_valid = 1;
    const uint32_t nb = m->nbones;
    int *inherit = (int *)calloc(nb, sizeof *inherit);
    if (!inherit) return 0;
    memset(b->done, 0, nb);
    for (uint32_t i = 0; i < nb; i++) {
        if (b->bone_kind[i] != 1) continue;
        const int j = b->bone_t1[i];
        int slot = j;
        if (low13) {
            if (j <= 11) slot = j;
            else if (j == 16) slot = 12;
            else {
                uint32_t p = m->bones[i].parent;
                while (p < nb) {
                    if (b->bone_kind[p] == 1 && (b->bone_t1[p] <= 11 || b->bone_t1[p] == 16)) break;
                    p = m->bones[p].parent;
                }
                if (p >= nb) { free(inherit); return 0; }
                inherit[i] = (int)p + 1;
                slot = b->bone_t1[p] == 16 ? 12 : b->bone_t1[p];
            }
        }
        memcpy(b->live + 16 * (size_t)i, t1 + 16 * (size_t)slot, 16 * sizeof(float));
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
    if (left) { free(inherit); return 0; }
    if (low13) {
        /* Los huesos t2 colgados de un t1 heredado (LOD 13) van rigidos con el mismo
         * ancestro; sus hijos t2 heredan a su vez. */
        for (uint32_t i = 0; i < nb; i++) {
            if (inherit[i] || b->bone_kind[i] != 2) continue;
            uint32_t q = m->bones[i].parent;
            while (q < nb) {
                if (inherit[q]) { inherit[i] = inherit[q]; break; }
                if (b->bone_kind[q] == 1) break;
                q = m->bones[q].parent;
            }
        }
    }
    for (uint32_t i = 0; i < nb; i++) {
        float m2[16];
        memcpy(m2, b->live + 16 * (size_t)i, sizeof m2);
        /* S_in = diag(1/2048,1/2048,1/2048,1): escala las columnas lineales, no la traslacion. */
        for (int k = 0; k < 12; k++) m2[k] /= 2048.0f;
        pm_mul(b->pose + 16 * (size_t)i, m2, m->bones[i].inv_bind);
    }
    for (uint32_t i = 0; i < nb; i++)
        if (inherit[i]) memcpy(b->pose + 16 * (size_t)i, b->pose + 16 * (size_t)(inherit[i] - 1), 16 * sizeof(float));
    free(inherit);
    return 1;
}

#define CLOTHS 64

/* La simulacion corre en hilos aparte: el hilo que dibuja entrega la pose y usa el ultimo resultado
 * terminado (un cuadro de retraso). `busy` = el hueco es del hilo de tela; el resto del tiempo, del que
 * dibuja. PES6_CLOTH_SYNC=1 la calcula en el mismo hilo (para comparar). */
typedef struct {
    const p6mcloth *b;
    uint32_t who;
    p6mcloth_state *s;
    uint64_t used, posted;        /* vblank del ultimo dibujo y del ultimo trabajo entregado */
    float *pose, *shown;          /* pose del trabajo; desplazamientos que se estan dibujando */
    atomic_int busy;
} cloth_slot;
static cloth_slot g_cloth[CLOTHS];

/* ge.c; debiles para las pruebas que compilan este modulo sin el GE */
extern __typeof__(pes6_ge_cloth_ready) pes6_ge_cloth_ready __attribute__((weak));
extern __typeof__(pes6_ge_cloth_slot) pes6_ge_cloth_slot __attribute__((weak));
extern __typeof__(pes6_ge_cloth_step) pes6_ge_cloth_step __attribute__((weak));
#define CLOTH_THREADS 2
static pthread_mutex_t g_job_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_job_cv = PTHREAD_COND_INITIALIZER;
static cloth_slot *g_job[CLOTHS];
static unsigned g_job_head, g_job_tail;
static int g_workers = -1;        /* -1 sin arrancar; 0 = en el mismo hilo */
static atomic_uint g_cloth_us;    /* tiempo de simulacion, para el registro */

static void cloth_run(cloth_slot *c) {
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    p6mcloth_step(c->b, c->s, c->pose, c->posted);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    atomic_fetch_add_explicit(&g_cloth_us, (unsigned)((t1.tv_sec - t0.tv_sec) * 1000000 +
                              (t1.tv_nsec - t0.tv_nsec) / 1000), memory_order_relaxed);
}

static void *cloth_worker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_job_mu);
        while (g_job_head == g_job_tail) pthread_cond_wait(&g_job_cv, &g_job_mu);
        cloth_slot *c = g_job[g_job_tail++ % CLOTHS];    /* nunca mas de CLOTHS: uno por hueco */
        pthread_mutex_unlock(&g_job_mu);
        cloth_run(c);
        atomic_store_explicit(&c->busy, 0, memory_order_release);
    }
    return NULL;
}

static void cloth_start(void) {
    g_workers = 0;
    if (getenv("PES6_CLOTH_SYNC")) return;
    for (int i = 0; i < CLOTH_THREADS; i++) {
        pthread_t t;
        if (!pthread_create(&t, NULL, cloth_worker, NULL)) { pthread_detach(t); g_workers++; }
    }
}

static void cloth_wait(cloth_slot *c) {
    const struct timespec nap = { 0, 100000 };
    while (atomic_load_explicit(&c->busy, memory_order_acquire)) nanosleep(&nap, NULL);
}

static void cloth_drop(cloth_slot *c) {
    cloth_wait(c);
    p6mcloth_state_free(c->s);
    free(c->pose); free(c->shown);
    c->b = NULL; c->s = NULL; c->pose = c->shown = NULL; c->used = 0;
}

static cloth_slot *cloth_of(const p6mcloth *b, uint32_t who, uint32_t nbones, uint64_t vblank) {
    cloth_slot *old = NULL;
    for (int i = 0; i < CLOTHS; i++) {
        cloth_slot *c = &g_cloth[i];
        if (c->b == b && c->who == who) { c->used = vblank; return c; }
        if (!atomic_load_explicit(&c->busy, memory_order_acquire) && (!old || c->used < old->used)) old = c;
    }
    if (!old) return NULL;
    cloth_drop(old);
    old->s = p6mcloth_state_new(b);
    old->pose = malloc((size_t)nbones * 16 * sizeof(float));
    old->shown = calloc(p6mcloth_nodes(b), 3 * sizeof(float));
    if (!old->s || !old->pose || !old->shown) { cloth_drop(old); return NULL; }
    old->b = b; old->who = who; old->used = vblank; old->posted = ~(uint64_t)0;
    return old;
}

/* Jugabilidad > Fisica de camisetas; se lee al cargar cada cuerpo. */
static int g_cloth_on = 1;
void pes6_p6mbody_set_cloth(int on) { g_cloth_on = on; }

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
    if (setup_rig_map(b, err, errlen) != 0) { pes6_p6mbody_free(b); return -1; }
    b->pose = malloc((size_t)b->M.nbones * 16 * sizeof(float));
    if (!b->pose) {
        if (err) snprintf(err, errlen, "sin memoria");
        pes6_p6mbody_free(b);
        return -1;
    }
    snprintf(b->path, sizeof b->path, "%s", path);
    pes6_inner_prepare(&b->M);                     /* puno recto y UV de las arrugas (docs/87) */
    if (g_cloth_on && !getenv("PES6_NO_CLOTH") && p6mcloth_subdivide(&b->M))
        for (int loose = 0; loose < 2; loose++) b->cloth[loose] = p6mcloth_build(&b->M, loose);
    *out = b;
    return 0;
}

void pes6_p6mbody_free(pes6_p6mbody *b) {
    if (!b) return;
    for (int i = 0; i < b->nvars; i++) {
        free(b->vars[i].v); free(b->vars[i].wt); free(b->vars[i].idx);
        free(b->vars[i].src); free(b->vars[i].probe); free(b->vars[i].vc); free(b->vars[i].node);
    }
    for (int i = 0; i < CLOTHS; i++)
        if (g_cloth[i].b && (g_cloth[i].b == b->cloth[0] || g_cloth[i].b == b->cloth[1])) cloth_drop(&g_cloth[i]);
    p6mcloth_free(b->cloth[0]); p6mcloth_free(b->cloth[1]);
    free(b->vars); free(b->pose);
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

static body_var *get_variant(pes6_p6mbody *b, int node, uint64_t cat_bits) {
    if (!b) return NULL;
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
        free(var->v); free(var->wt); free(var->idx); free(var->src);
        return NULL;
    }
    b->nvars++;
    return var;
}

const pes6_ge_mesh *pes6_p6mbody_mesh(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                      int anim, float time) {
    body_var *var = get_variant(b, node, cat_bits);
    if (!var) return NULL;
    if (anim < 0 || (uint32_t)anim >= b->M.nanims) anim = -1;
    pose_eval(b, anim, time, b->pose);
    fill_batch_bones(var, b, b->pose);
    return &var->mesh;
}

/* Centro de cada triangulo de manga (cats 3, 4, 31, 32, 33) de la variante, en UV. */
static void sleeve_probe(const pes6_p6mbody *b, body_var *var) {
    const p6m_model *m = &b->M;
    const uint64_t sleeve = (1ull << 3) | (1ull << 4) | (1ull << 31) | (1ull << 32) | (1ull << 33);
    var->nprobe = 0;
    if (!m->uv || !(var->probe = malloc(256 * 2 * sizeof *var->probe))) return;
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p6m_section *sec = &m->sec[s];
        if (sec->node != 0x68 || sec->cat >= 64 || !((var->cat_bits & sleeve) >> sec->cat & 1)) continue;
        for (uint32_t t = 0; t + 2 < sec->index_count && var->nprobe < 256; t += 3) {
            const uint32_t *i = m->idx + sec->first_index + t;
            for (int k = 0; k < 2; k++)
                var->probe[2 * var->nprobe + k] =
                    (m->uv[2 * (size_t)i[0] + k] + m->uv[2 * (size_t)i[1] + k] + m->uv[2 * (size_t)i[2] + k]) / 3.0f;
            var->nprobe++;
        }
    }
}

/* Jugador del modelo cuyas listas se estan dibujando (lo anuncia faces.c, en orden en la cola GE). */
static int g_draw_player = -1;
static uint32_t g_inner_color[8192];
/* diagnostico cada 10 s: nodos de jugadores con inner, sin color todavia, y piezas puestas */
static unsigned g_in_shirt, g_in_skin, g_in_nocolor, g_in_drawn, g_in_noplayer;
void pes6_p6mbody_set_player(uint64_t player, uint64_t unused) {
    (void)unused;
    const int p = (int)(int64_t)player;
    g_draw_player = p > 0 && p < 8192 ? p : -1;
}

const pes6_ge_mesh *pes6_p6mbody_mesh_rig_lod(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                              const uint8_t *state_vis, const float *t1,
                                              uint32_t rig_hash, int low13) {
    if (!b || !t1) return NULL;
    if (state_vis) cat_bits = pes6_ps2vis_live(cat_bits, state_vis);
    body_var *var = get_variant(b, node, cat_bits);
    if (!var) return NULL;
    if (!pose_from_rig(b, t1, rig_hash, low13)) return NULL;
    fill_batch_bones(var, b, b->pose);
    return &var->mesh;
}

const pes6_ge_mesh *pes6_p6mbody_mesh_rig(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                          const uint8_t *state_vis, const float *t1, uint32_t rig_hash) {
    return pes6_p6mbody_mesh_rig_lod(b, node, cat_bits, state_vis, t1, rig_hash, 0);
}

/* ---- tela ------------------------------------------------------------------ */

/* La tela en la GPU (cloth.comp): la CPU solo decide el paso y la malla sigue fija; el shader de
 * vertices suma el desplazamiento de cada nodo. 0 = no se pudo: la hace la CPU. */
static void pose_to_world(float *dst, const float *pose, const float *v, uint32_t n);
static int cloth_gpu(pes6_p6mbody *b, body_var *var, const p6mcloth *cl, cloth_slot *c, uint32_t who,
                     int loose, const float *view, uint64_t vblank) {
    (void)who;
    const uint32_t slot = (uint32_t)(c - g_cloth);
    cloth_wait(c);                            /* por si venia de la CPU */
    const p6mcloth_data d = p6mcloth_get_data(cl);
    const pes6_ge_cloth_shape shape = { d.uid, d.nn, d.ne, d.nt, d.vert, d.edge, d.tri, d.wt, d.m->pos,
                                        d.m->joints, d.m->weights };
    const int r = pes6_ge_cloth_slot(slot, &shape);
    if (!r) return 0;
    if (r == 2) p6mcloth_state_reset(c->s);
    if (r == 2 || c->posted != vblank) {
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        if (view) pose_to_world(c->pose, b->pose, view, b->M.nbones);
        else memcpy(c->pose, b->pose, (size_t)b->M.nbones * 16 * sizeof(float));
        c->posted = vblank;
        p6mcloth_plan pl;
        if (p6mcloth_prepare(cl, c->s, c->pose, vblank, &pl)) {
            const pes6_ge_cloth_plan gp = { pl.reset, pl.steps, pl.h, pl.unit, pl.winding, pl.speed,
                                            { pl.air[0], pl.air[1], pl.air[2] }, pl.time0 };
            pes6_ge_cloth_step(slot, &gp, p6mcloth_from(c->s), p6mcloth_to(c->s), p6mcloth_acc(c->s),
                               c->pose, b->M.nbones);
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        atomic_fetch_add_explicit(&g_cloth_us, (unsigned)((t1.tv_sec - t0.tv_sec) * 1000000 +
                                  (t1.tv_nsec - t0.tv_nsec) / 1000), memory_order_relaxed);
    }
    if (var->cloth < 0 || var->cloth_loose != loose || !var->node) {
        int32_t *node = realloc(var->node, (size_t)var->nv * sizeof *node);
        if (!node) return 1;
        var->node = node;
        var->cloth = 0;
        var->cloth_loose = loose;
        for (uint32_t i = 0; i < var->nv; i++) {
            node[i] = p6mcloth_node_of(cl, var->src[i]);
            if (node[i] >= 0) var->cloth = 1;
        }
        if (var->cloth) {                     /* la ruta de CPU usa vc: que exista tambien */
            float *vc = realloc(var->vc, (size_t)var->nv * 8 * sizeof(float));
            if (vc) var->vc = vc;
            else var->cloth = 0;
        }
    }
    if (var->cloth) {
        var->mesh.cloth_node = var->node;
        var->mesh.cloth_uid = d.uid;
        var->mesh.cloth_slot = slot;
    }
    return 1;
}

/* Mueve la tela de la malla `out` (devuelta por pes6_p6mbody_mesh*) con la ultima pose del cuerpo.
 * `who` distingue a los jugadores. La malla pasa a ser dinamica (uid 0) para que el GE la relea. */
/* Los huesos llegan relativos a la camara (la vista del GE es la identidad). La tela necesita la pose
 * en el campo: mundo = vista^-1 * pose. `v` es columna mayor, mundo -> camara. */
static void pose_to_world(float *dst, const float *pose, const float *v, uint32_t n) {
    const float a = v[0], b = v[4], c = v[8], d = v[1], e = v[5], f = v[9], g = v[2], h = v[6], i = v[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    const float r[9] = { (e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det,
                         (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
                         (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det };
    for (uint32_t k = 0; k < 4 * n; k++) {       /* cuatro columnas por hueso */
        const float *s = pose + 4 * (size_t)k;
        float *o = dst + 4 * (size_t)k;
        const float x = s[0] - v[12] * s[3], y = s[1] - v[13] * s[3], z = s[2] - v[14] * s[3];
        for (int j = 0; j < 3; j++) o[j] = r[3 * j] * x + r[3 * j + 1] * y + r[3 * j + 2] * z;
        o[3] = s[3];
    }
}

void pes6_p6mbody_cloth(pes6_p6mbody *b, const pes6_ge_mesh *out, uint32_t who, int loose,
                        const float *view, uint64_t vblank) {
    if (!b || !out) return;
    body_var *var = NULL;
    for (int i = 0; i < b->nvars && !var; i++)
        if (out == &b->vars[i].mesh) var = &b->vars[i];
    if (!var) return;
    var->mesh.v = var->v;             /* sin tela: la malla fija de siempre */
    var->mesh.uid = var->uid;
    var->mesh.cloth_uid = 0;
    var->mesh.cloth_node = NULL;
    const p6mcloth *cl = b->cloth[loose != 0];
    if (!cl || !who) return;
    const int gpu = pes6_ge_cloth_ready && pes6_ge_cloth_ready();
    if (!gpu && g_workers < 0) cloth_start();
    cloth_slot *c = cloth_of(cl, who, b->M.nbones, vblank);
    if (!c) return;
    if (gpu && cloth_gpu(b, var, cl, c, who, loose, view, vblank)) return;
    if (g_workers < 0) cloth_start();
    /* solo se cambia de resultado y se entrega pose una vez por vblank: todos los trozos de un jugador
     * salen con los mismos desplazamientos */
    if (c->posted != vblank && !atomic_load_explicit(&c->busy, memory_order_acquire)) {
        if (view) pose_to_world(c->pose, b->pose, view, b->M.nbones);
        else memcpy(c->pose, b->pose, (size_t)b->M.nbones * 16 * sizeof(float));
        c->posted = vblank;
        if (!g_workers) cloth_run(c);
        memcpy(c->shown, p6mcloth_offsets(c->s), (size_t)p6mcloth_nodes(cl) * 3 * sizeof(float));
        if (g_workers) {
            atomic_store_explicit(&c->busy, 1, memory_order_release);
            pthread_mutex_lock(&g_job_mu);
            g_job[g_job_head++ % CLOTHS] = c;
            pthread_cond_signal(&g_job_cv);
            pthread_mutex_unlock(&g_job_mu);
        }
    }
    if (var->cloth < 0 || var->cloth_loose != loose) {
        var->cloth = 0;
        var->cloth_loose = loose;
        for (uint32_t i = 0; i < var->nv && !var->cloth; i++)
            var->cloth = p6mcloth_node_of(cl, var->src[i]) >= 0;
        if (var->cloth) {
            var->vc = realloc(var->vc, (size_t)var->nv * 8 * sizeof(float));
            if (!var->vc) var->cloth = 0;
        }
    }
    if (!var->cloth) return;
    memcpy(var->vc, var->v, (size_t)var->nv * 8 * sizeof(float));
    for (uint32_t i = 0; i < var->nv; i++) {
        const int n = p6mcloth_node_of(cl, var->src[i]);
        if (n >= 0) for (int k = 0; k < 3; k++) var->vc[8 * (size_t)i + k] += c->shown[3 * n + k];
    }
    var->mesh.v = var->vc;
    var->mesh.uid = 0;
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
/* Los tacos son cuatro juegos aparte en el modelo PC (categorias 49..52). PS2 (0x002D0E20) elige
 * tabla_0x3B1170[tipo del botin o[0x3e]]; la tabla de tipos arranca con 1 en los 9 botines
 * (0x001B42F0), o sea categoria 49. El editor de botines no esta portado; por eleccion del
 * usuario se usa la 52, la que mejor coincide con la suela de la F50 Tunit. env.txt PES6_STUDS=1..4 elige otro juego; 0 = sin tacos. */
static uint64_t stud_cats(void) {
    static int type = -1;
    if (type < 0) {
        const char *e = getenv("PES6_STUDS");
        type = e ? atoi(e) : 4;
        if (type < 0 || type > 4) type = 4;
    }
    return type ? 1ull << (48 + type) : 0;
}
#define GLOVE_CATS     ((1ull << 1) | (1ull << 53))   /* guante de frio: 1 guante + 53 puno */
#define GAME_FIXED_HAND(c) ((c) >= 41 && (c) <= 50)

static struct { char path[1024]; pes6_p6mbody *b; int tried; } g_slot[MODELS];
static int g_body_assets;

extern void (*psp_hook_body_chunk_draw)(void);
extern void (*psp_hook_player_parts)(void);
extern void (*psp_hook_player_state_near)(void);
void psp_orig_body_chunk_draw(void);
void psp_orig_player_parts(void);
void psp_orig_player_state_near(void);

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static float g_rig[RIGS][RIG_FLOATS];
static uint8_t g_rig_low[RIGS];      /* rig de modelo PSP de 13 huesos (LOD lejano) */
static float g_view[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
static float g_rig_view[RIGS][16];   /* la camara con la que el juego compuso cada rig */

void pes6_p6mbody_set_view(const float view[16]) { memcpy(g_view, view, sizeof g_view); }
static uint32_t g_rig_hash[RIGS];
static unsigned g_nrig, g_next;
static unsigned g_pushes, g_push_cur, g_push_peak;
static uint64_t g_push_vb;
static _Atomic uint32_t g_ver_range, g_ver_who, g_ver_vis, g_ver_block;
static uint32_t rig_hash_fn(const float *rig, int low13);

static const float *live_rig(void) {
    const uint32_t t1 = psp_read32(RIG_STRUCT);
    return t1 ? (const float *)psp_mem_ptr(t1, RIG_FLOATS * 4) : NULL;
}

static uint32_t push_rig(const float *r, int low13);
extern void pes6_render_bridge_capture_active(uint32_t node, const float *t1, int nbones) __attribute__((weak));
static uint32_t g_capture_node;
static int g_capture_bones = 19;
enum { CAP_RING = 256 };
static struct { uint32_t node; int nbones; float t1[19 * 16]; } g_cap[CAP_RING];
static uint32_t g_cap_next;
static void cap_bridge_job(uint64_t slot, uint64_t unused) {
    (void)unused;
    if (pes6_render_bridge_capture_active)
        pes6_render_bridge_capture_active(g_cap[slot].node, g_cap[slot].t1, g_cap[slot].nbones);
}
void pes6_p6mbody_capture_node(uint32_t node, int nbones) {
    g_capture_node = node;
    g_capture_bones = nbones;
    if (!g_body_assets) return;
    const float *r = live_rig();
    if (!r) return;
    pthread_mutex_lock(&g_mu);
    push_rig(r, nbones == 13);
    pthread_mutex_unlock(&g_mu);
    pes6_ps2shadows_capture_node(node, r, nbones == 13);
    if (pes6_render_bridge_capture_active && node) {
        const uint32_t slot = g_cap_next++ % CAP_RING;
        const int n = nbones == 13 ? 13 : 19;
        g_cap[slot].node = node;
        g_cap[slot].nbones = nbones;
        memset(g_cap[slot].t1, 0, sizeof g_cap[slot].t1);
        memcpy(g_cap[slot].t1, r, (size_t)n * 16u * sizeof(float));
        pes6_ge_post(cap_bridge_job, slot, 0);
    }
}
void pes6_p6mbody_capture(void) { pes6_p6mbody_capture_node(g_capture_node ? g_capture_node : pes6_ge_node(), g_capture_bones); }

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

static int live_rig_low(const float *live) {
    for (unsigned k = 0; k < g_nrig; k++) {
        const unsigned r = (g_next + RIGS - 1 - k) % RIGS;
        const int low = g_rig_low[r];
        const size_t nfl = (low ? 13u : 19u) * 16u * sizeof(float);
        if (!memcmp(g_rig[r], live, nfl)) return low;
    }
    return 0;
}

static int find_rig(float out[RIG_FLOATS], float view[16], uint32_t *hash_out, uint32_t *ver_out,
                    int *low_out, int nweights) {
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
            const int low = live_rig_low(live);
            memcpy(out, live, RIG_FLOATS * 4);
            memcpy(view, g_view, sizeof g_view);
            *hash_out = rig_hash_fn(live, low);
            *low_out = low;
            found = 1;
            break;
        }
        for (unsigned k = 0; k < g_nrig; k++) {
            const unsigned r = (last + k) % g_nrig;
            if (!has_bone(g_rig[r], B)) continue;
            memcpy(out, g_rig[r], RIG_FLOATS * 4);
            memcpy(view, g_rig_view[r], sizeof g_view);
            *hash_out = g_rig_hash[r];
            *low_out = g_rig_low[r];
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

typedef struct { uint32_t state; uint64_t bits; uint8_t gk, gloves; } vis_entry;
static vis_entry g_vis[STATES];
static struct { uint32_t hash, state, block; } g_who[RIGS * 2];
static unsigned g_nvis, g_nwho;
static struct { uint32_t block; uint64_t cand[3]; int model; uint64_t reset_vb; } g_block[BLOCKS];
static unsigned g_nblock;
static unsigned g_resets;     /* bloques reusados por otro cuerpo, para el registro */

/* Visibilidad viva de la camisa. body_chunk_draw (08817034) recibe en r6 un objeto de estado y
 * consulta la categoria con 08815F7C: `lbu *(estado+4) + cat`; 08815F6C escribe ahi mismo. El
 * arreglo tiene modelo+0x40 entradas (0 = oculta, 1 = visible). `bloque` es el modelo (r4). */
static uint64_t live_shirt(uint64_t bits, uint32_t block, uint32_t state) {
    const uint32_t count = psp_read32(block + 0x40), arr = psp_read32(state + 4);
    const uint32_t n = count < 30 ? count : 30;
    const uint8_t *a = n && arr ? (const uint8_t *)psp_mem_ptr(arr, n) : NULL;
    if (!a) return bits;
    uint8_t vis[30];
    for (uint32_t c = 0; c < 30; c++) vis[c] = c < n ? a[c] : (uint8_t)((bits >> c) & 1u);
    return pes6_ps2vis_live(bits, vis);
}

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

static uint32_t rig_hash_fn(const float *rig, int low13) {
    uint32_t h = 2166136261u, w;
    const int nmat = low13 ? 13 : 19;
    const int nb = low13 ? 13 : 19;
    memcpy(&w, &low13, sizeof w); h = (h ^ w) * 16777619u;
    for (int k = 0; k < 16 && k < nmat * 16; k++) { memcpy(&w, rig + k, 4); h = (h ^ w) * 16777619u; }
    for (int b = 1; b < nb; b++)
        for (int k = 12; k < 15; k++) { memcpy(&w, rig + b * 16 + k, 4); h = (h ^ w) * 16777619u; }
    return h;
}

static uint32_t push_rig(const float *r, int low13) {
    const size_t nfl = (low13 ? 13u : 19u) * 16u * sizeof(float);
    const int prev = (g_next + RIGS - 1) % RIGS;
    if (g_nrig && g_rig_low[prev] == (uint8_t)low13 && !memcmp(g_rig[prev], r, nfl))
        return g_rig_hash[prev];
    const uint32_t h = rig_hash_fn(r, low13);
    memset(g_rig[g_next], 0, sizeof g_rig[0]);
    memcpy(g_rig[g_next], r, nfl);
    memcpy(g_rig_view[g_next], g_view, sizeof g_view);
    g_rig_hash[g_next] = h;
    g_rig_low[g_next] = (uint8_t)low13;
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

/* Identidad directa (docs/88): body_chunk_draw escribe las ordenes GE de UN trozo de UN jugador en la
 * lista del juego (sceGu: contexto en *0x08AA2EA4, puntero de escritura en ctx+8). Cada orden escrita
 * queda ligada al bloque, estado y pose con que se dibujo, y el GE ya no tiene que deducirlos. */
#define GU_CONTEXT 0x08AA2EA4u
#define RECS 4096
#define RECMAP (1u << 18)
#define CHUNK_DL 0x1000u
typedef struct { range r; uint32_t state, push; int rig, player; } chunk_rec;
static chunk_rec g_rec[RECS];
static unsigned g_nrec;
static struct { uint32_t addr, rec; } g_recmap[RECMAP];
static uint32_t g_open_lo, g_open_rec;    /* el trozo que se esta escribiendo (el GE puede ir a la par) */
static int g_model_player = -1;           /* hilo del juego: de quien es el model_render en curso */
static int g_player_model[8192];          /* db_id -> modelo de cuerpo P6M dibujado (para el puente) */
static uint64_t g_player_bits[8192];      /* db_id -> categorias visibles con camisa viva */
static int g_hook_node, g_hook_player;    /* ultimo hook_body: nodo y db_id en curso */
static uint32_t g_ge_render_node;         /* nodo de render en curso en el hilo GE */

void pes6_p6mbody_set_render_node(uint32_t node) { g_ge_render_node = node; }

static int db_id_for_render_node(uint32_t node) {
    if (!node) return -1;
    for (int i = 1; i < 22 + 1; i++) {
        pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim) continue;
        const uint32_t obj = psp_read32(c->anim);
        if (!obj || psp_read32(obj + PES6_CHARA_OBJ_NODE) != node) continue;
        pes6_sheet *s = pes6_chara_sheet(c);
        if (s && s->db_id > 0 && s->db_id < 8192) return (int)s->db_id;
    }
    return -1;
}

int pes6_p6mbody_player_model(int db_id) {
    if (db_id <= 0 || db_id >= 8192) return -1;
    return g_player_model[db_id] ? g_player_model[db_id] - 1 : -1;
}

uint64_t pes6_p6mbody_player_bits(int db_id) {
    if (db_id <= 0 || db_id >= 8192) return 0;
    return g_player_bits[db_id];
}

void pes6_p6mbody_last_node_player(int *node, int *player) {
    if (node) *node = g_hook_node;
    if (player) *player = g_hook_player;
}

void pes6_p6mbody_model_player(int player) { g_model_player = player; }

static uint32_t gu_write_ptr(void) {
    const uint32_t ctx = psp_read32(GU_CONTEXT);
    return ctx ? psp_read32(ctx + 8) & 0x0FFFFFFFu : 0;
}

/* El trozo que escribio la orden `at`, solo si el vertice que se dibuja es suyo. */
static int rec_at(uint32_t at, uint32_t vaddr, chunk_rec *out) {
    at &= 0x0FFFFFFFu; vaddr &= 0x0FFFFFFFu;
    int ok = 0;
    pthread_mutex_lock(&g_mu);
    const uint32_t slot = (at >> 2) & (RECMAP - 1);
    const chunk_rec *c = NULL;
    if (g_open_lo && at >= g_open_lo && at < g_open_lo + CHUNK_DL) c = &g_rec[g_open_rec];
    else if (g_recmap[slot].addr == at) c = &g_rec[g_recmap[slot].rec];
    if (c && vaddr >= c->r.start && vaddr < c->r.end) { *out = *c; ok = 1; }
    pthread_mutex_unlock(&g_mu);
    return ok;
}

static void chunk_hook(void) {
    const uint32_t block = psp_cpu.r[4], chunk = psp_cpu.r[5], state = psp_cpu.r[6];
    const uint32_t size = psp_read32(chunk), node = psp_read32(chunk + 0x34);
    const uint32_t nn = psp_read32(block + 0x38), ids = block + psp_read32(block + 0x3C);
    chunk_rec rec;
    int direct = 0;
    if (size > 0xB0 && size < 0x40000 && node < nn && nn <= 64) {
        const range r = { chunk & 0x0FFFFFFFu, (chunk & 0x0FFFFFFFu) + size, block,
                          (int)psp_read32(ids + 4 * node), psp_read8(chunk + 0x43), chunk_sig(chunk, size) };
        const float *rig = live_rig();
        direct = rig != NULL;
        rec.r = r;
        static uint32_t last_state, last_block, last_hash;
        static uint64_t last_vblank;
        pthread_mutex_lock(&g_mu);
        if (rig && (state != last_state || block != last_block || psp_display_vblanks() != last_vblank)) {
            last_block = block;
            last_state = state;
            last_vblank = psp_display_vblanks();
            if (last_vblank != g_push_vb) { if (g_push_cur > g_push_peak) g_push_peak = g_push_cur; g_push_cur = 0; g_push_vb = last_vblank; }
            g_push_cur++;
            last_hash = push_rig(rig, psp_read32(block + 12) == 13);
            g_who[g_nwho % (RIGS * 2)].hash = last_hash;
            g_who[g_nwho % (RIGS * 2)].block = block;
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
                        g_resets++;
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
        if (direct) {
            /* la pose de ESTE dibujo, aunque no haya cambiado el jugador desde el trozo anterior */
            push_rig(rig, psp_read32(block + 12) == 13);
            rec.rig = (int)((g_next + RIGS - 1) % RIGS);
            rec.push = g_pushes;
            rec.state = state;
            rec.player = g_model_player;
        }
        pthread_mutex_unlock(&g_mu);
    }
    const uint32_t from = direct ? gu_write_ptr() : 0;
    if (!from) { psp_orig_body_chunk_draw(); return; }
    pthread_mutex_lock(&g_mu);
    const uint32_t id = g_nrec++ % RECS;
    g_rec[id] = rec;
    g_open_rec = id;
    g_open_lo = from;
    pthread_mutex_unlock(&g_mu);
    psp_orig_body_chunk_draw();
    const uint32_t to = gu_write_ptr();
    pthread_mutex_lock(&g_mu);
    if (to > from && to - from <= CHUNK_DL)
        for (uint32_t a = from; a < to; a += 4) {
            g_recmap[(a >> 2) & (RECMAP - 1)].addr = a;
            g_recmap[(a >> 2) & (RECMAP - 1)].rec = id;
        }
    g_open_lo = 0;
    pthread_mutex_unlock(&g_mu);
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
    /* Rol (o[0xC..0xF]): 0 = portero, distinto de 0 = jugador de campo. El juego (088D992C)
     * deja o[0x1FE] a 1 siempre en el portero y, en el jugador, solo si hace frio (088FE4E4)
     * y el jugador tiene activado el ajuste de guantes (bit 7 de su aspecto). */
    const uint32_t role = (uint32_t)o[0x0C] | (uint32_t)o[0x0D] << 8 |
                          (uint32_t)o[0x0E] << 16 | (uint32_t)o[0x0F] << 24;
    const int gk = role == 0;
    const int gloves = o[0x1FE] != 0;
    uint64_t bits = pes6_ps2vis(o, p);
    /* Sin mano estatica del modelo: el jugador de campo lleva mano deformable (entrada 5451,
     * bloques 0/1) o, si el juego activa o[0x1FE], el guante de frio estatico node 0x7b
     * cats 1/53; el portero lleva siempre el guante de portero deformable (bloques 2/3). */
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < n; i++) {
        const uint32_t state = psp_read32(pairs + 8u * (uint32_t)i + 4);
        unsigned k = 0;
        while (k < g_nvis && k < STATES && g_vis[k].state != state) k++;
        if (k == g_nvis || k == STATES) k = g_nvis++ % STATES;
        g_vis[k].state = state;
        g_vis[k].bits = bits;
        g_vis[k].gk = (uint8_t)gk;
        g_vis[k].gloves = (uint8_t)gloves;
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

static int lookup_bits(uint32_t h, uint32_t block, uint64_t *bits, uint32_t *state_out,
                       uint8_t *gk_out, uint8_t *gloves_out,
                       uint32_t *wver, uint32_t *vver) {
    pthread_mutex_lock(&g_mu);
    uint64_t b = 0;
    uint8_t gk = 0, gloves = 0;
    for (unsigned n = 0; n < RIGS * 2 && n < g_nwho && !b; n++) {
        const unsigned w = (g_nwho - 1 - n) % (RIGS * 2);
        if (g_who[w].hash != h) continue;
        for (unsigned k = 0; k < g_nvis && k < STATES; k++)
            if (g_vis[k].state == g_who[w].state) {
                b = g_vis[k].bits; gk = g_vis[k].gk; gloves = g_vis[k].gloves;
            }
    }
    *state_out = 0;
    for (unsigned n = 0; n < RIGS * 2 && n < g_nwho; n++) {
        const unsigned w = (g_nwho - 1 - n) % (RIGS * 2);
        if (g_who[w].hash == h && g_who[w].block == block) { *state_out = g_who[w].state; break; }
    }
    *bits = b; *gk_out = gk; *gloves_out = gloves;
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

/* Diagnostico: que bloques se quedan sin modelo y si algun trozo suyo llego a reconocerse. */
#define LOST 16
static struct { uint32_t block, prims; } g_lost[LOST];

static void note_lost(uint32_t block) {
    for (unsigned k = 0; k < LOST; k++)
        if (!g_lost[k].prims || g_lost[k].block == block) { g_lost[k].block = block; g_lost[k].prims++; return; }
}

static void report_lost(void) {
    pthread_mutex_lock(&g_mu);
    const unsigned resets = g_resets;
    g_resets = 0;
    for (unsigned n = 0; n < LOST && g_lost[n].prims; n++) {
        const char *why = "ningun trozo reconocido";
        for (unsigned k = 0; k < g_nblock && k < BLOCKS; k++)
            if (g_block[k].block == g_lost[n].block)
                why = g_block[k].model >= 0 ? "reconocido despues" :
                      g_block[k].reset_vb ? "reusado y sin reconocer" : "candidatos sin cuerpo disponible";
        fprintf(stderr, "[p6mbody]   sin modelo: bloque %08x, %u primitivas (%s)\n", g_lost[n].block, g_lost[n].prims, why);
    }
    pthread_mutex_unlock(&g_mu);
    if (resets) fprintf(stderr, "[p6mbody]   bloques reusados por otro cuerpo: %u\n", resets);
    memset(g_lost, 0, sizeof g_lost);
}

extern int pes6_p6vk3d_owns3d(void) __attribute__((weak));

static int hook(const uint32_t *cmd, int ncmd, uint32_t vaddr, uint32_t texaddr, int nweights,
                const pes6_ge_mesh **mesh) {
    if (nweights < 1) return 0;
    static float rig[RIG_FLOATS], rig_view[16];
    static uint32_t rig_h, rig_ver;
    static int rig_low;
    static int rig_ok;
    static range cr;
    static uint32_t cr_ver;
    static int cr_ok;
    static uint32_t cmodel_block, cmodel_ver;
    static int cmodel = -1, cmodel_ok;
    static uint32_t cbits_rh, cbits_wv, cbits_vv, cbits_state, cbits_block;
    static uint64_t cbits;
    static uint8_t cbits_gk, cbits_gloves;
    static int cbits_ok;
    static struct { uint32_t hash, epoch, seq; } drawn[DRAWN];
    static unsigned pieces, nomodel, novis, misses;
    static unsigned direct_prims, guessed_prims, psp_nobits, psp_nopiece;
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
        report_lost();
        if (direct_prims || guessed_prims)
            fprintf(stderr, "[p6mbody]   identidad directa %u, deducida %u; a la PSP: sin piezas %u, pieza ausente %u\n",
                    direct_prims, guessed_prims, psp_nobits, psp_nopiece);
        direct_prims = guessed_prims = psp_nobits = psp_nopiece = 0;
        if (pes6_inner_any())
            fprintf(stderr, "[inner] camiseta %u, piel %u, sin color %u, puestos %u, sin jugador %u; ultimo color %08x\n",
                    g_in_shirt, g_in_skin, g_in_nocolor, g_in_drawn, g_in_noplayer,
                    g_draw_player > 0 ? g_inner_color[g_draw_player] : 0);
        g_in_shirt = g_in_skin = g_in_nocolor = g_in_drawn = g_in_noplayer = 0;
        const unsigned cloth_us = atomic_exchange_explicit(&g_cloth_us, 0, memory_order_relaxed);
        if (cloth_us) {
            if (pes6_ge_cloth_ready && pes6_ge_cloth_ready())
                fprintf(stderr, "[p6mbody]   tela: en la GPU; la CPU gasta %u ms en decidir los pasos\n", cloth_us / 1000);
            else fprintf(stderr, "[p6mbody]   tela: %u ms en %d hilo(s) aparte\n", cloth_us / 1000, g_workers);
        }
        pieces = nomodel = novis = misses = 0;
        spent = 0;
        last_log = now;
    }
    range r;
    uint64_t bits = 0;
    static chunk_rec rec;
    int direct = 0;
    for (int d = 0; d < ncmd && !direct; d++) direct = rec_at(cmd[d], vaddr, &rec);
    const uint32_t rv = atomic_load_explicit(&g_ver_range, memory_order_acquire);
    if (direct) {
        direct_prims++;
        cr = rec.r;
        cr_ver = rv;
        cr_ok = 1;
    } else if (!(cr_ok && cr_ver == rv && (vaddr & 0x0FFFFFFFu) >= cr.start && (vaddr & 0x0FFFFFFFu) < cr.end)) {
        if (!lookup_range(vaddr, &cr, &cr_ver)) { cr_ok = 0; return 0; }
        cr_ok = 1;
    }
    if (!direct) guessed_prims++;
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
        if (cmodel < 0) { nomodel++; note_lost(r.block); return 0; }
        model = cmodel;
    }
    {
        int pm = direct ? rec.player : g_model_player;
        static uint32_t db_node_cache;
        static int db_cache = -2;
        if (g_ge_render_node != db_node_cache) {
            db_node_cache = g_ge_render_node;
            db_cache = db_id_for_render_node(g_ge_render_node);
        }
        const int db = db_cache;
        if (db > 0) pm = db;
        if (pm > 0 && pm < 8192 && model >= 0 && model <= 148) g_player_model[pm] = model + 1;
        /* P6VK dibuja los cuerpos con el puente y el rig vivo: no necesita la malla GE ni
         * el rig/bits de p6mbody por primitiva. Solo el nodo y el jugador para capturar su
         * textura de cuerpo. */
        if (pes6_p6vk3d_owns3d && pes6_p6vk3d_owns3d()) {
            g_hook_node = (int)r.node;
            g_hook_player = db;
            *mesh = NULL;
            return 1;
        }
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
    if (direct) {
        pthread_mutex_lock(&g_mu);
        const int live = g_pushes - rec.push < RIGS;
        if (live) {
            memcpy(rig, g_rig[rec.rig], RIG_FLOATS * 4);
            memcpy(rig_view, g_rig_view[rec.rig], sizeof rig_view);
            rig_h = g_rig_hash[rec.rig];
            rig_low = g_rig_low[rec.rig];
        }
        pthread_mutex_unlock(&g_mu);
        if (!live) { misses++; return 0; }
        rig_ok = 0;
    } else if (!rig_ok) {
        if (!find_rig(rig, rig_view, &rig_h, &rig_ver, &rig_low, nweights)) { misses++; return 0; }
        rig_ok = 1;
    }
    if (!(cbits_ok && cbits_rh == rig_h && cbits_block == r.block && cbits_wv == wv && cbits_vv == vv)) {
        lookup_bits(rig_h, r.block, &cbits, &cbits_state, &cbits_gk, &cbits_gloves, &cbits_wv, &cbits_vv);
        cbits_block = r.block;
        cbits_rh = rig_h;
        cbits_ok = 1;
    }
    bits = cbits;
    uint8_t gk = cbits_gk, gloves = cbits_gloves;
    if (direct) {
        cbits_ok = 0;
        cbits_state = rec.state;
        pthread_mutex_lock(&g_mu);
        for (unsigned k = 0; k < g_nvis && k < STATES; k++)
            if (g_vis[k].state == rec.state) {
                bits = g_vis[k].bits; gk = g_vis[k].gk; gloves = g_vis[k].gloves;
            }
        pthread_mutex_unlock(&g_mu);
    }
    if (cbits_state) bits = live_shirt(bits, r.block, cbits_state);
    if (r.node == 0x7b) {
        /* Guante de frio estatico: solo jugador de campo con o[0x1FE] (frio + su ajuste). El
         * portero usa siempre su guante de portero deformable (entrada 5451 bloques 2/3). */
        if (gk || !gloves) { *mesh = NULL; return 1; }
        bits |= GLOVE_CATS;
    }
    {
        int pv = direct ? rec.player : g_draw_player;
        const int db = db_id_for_render_node(g_ge_render_node);
        if (db > 0) pv = db;
        if (pv > 0 && pv < 8192 && bits) g_player_bits[pv] = bits;
    }
    pes6_p6mbody *bm = body_get(model);
    if (!bm) { nomodel++; return 0; }
    if (!bits) { novis++; psp_nobits++; return 0; }
    if (r.node == NODE_BOOTS) bits |= stud_cats();
    const int loose = (bits >> 0x14) & 1;
    if (!p6mbody_any(bm, r.node, bits)) { psp_nopiece++; return 0; }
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
    /* inner: la piel que tapa se cambia por sus piezas, pintadas con el color de la manga */
    const int player = direct ? rec.player : g_draw_player;
    int db = db_id_for_render_node(g_ge_render_node);
    if (db <= 0) db = player;
    g_hook_node = (int)r.node; g_hook_player = db;
    const int inner = player > 0 && pes6_inner_get(player);
    uint64_t inner_bits = 0;
    if (player < 0 && pes6_inner_any()) g_in_noplayer++;
    if (inner && r.node == 0x68) g_in_shirt++;
    if (inner && r.node == 0x65) { g_in_skin++; if (!g_inner_color[player]) g_in_nocolor++; }
    if (inner && r.node == 0x65 && g_inner_color[player]) {
        uint64_t skin = bits;
        const uint64_t want = pes6_inner_split(&skin);
        if (want && p6mbody_any(bm, r.node, want)) { inner_bits = want; bits = skin; g_in_drawn++; }
    }
    const uint32_t key = fnv(fnv(fnv(rig_h, &r.node, sizeof r.node), &bits, sizeof bits), &model, sizeof model) ^
                         (inner_bits ? g_inner_color[player] : 0);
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
    /* Dos variantes: crear una puede mover el arreglo de variantes, asi que primero se crean las
     * dos y despues se piden los punteros. Sin piel restante, el inner es la malla principal. */
    if (inner_bits && bits) {
        (void)pes6_p6mbody_mesh_rig_lod(bm, r.node, inner_bits, NULL, rig, rig_h, rig_low);
        (void)pes6_p6mbody_mesh_rig_lod(bm, r.node, bits, NULL, rig, rig_h, rig_low);
    }
    const pes6_ge_mesh *under = inner_bits ? pes6_p6mbody_mesh_rig_lod(bm, r.node, inner_bits, NULL, rig, rig_h, rig_low) : NULL;
    const pes6_ge_mesh *out = bits ? pes6_p6mbody_mesh_rig_lod(bm, r.node, bits, NULL, rig, rig_h, rig_low) : under;
    if (!out || !out->nt) return 0;
    {
        /* texturas del inner: una por color de manga, sin reescribir las que se estan usando */
        static uint32_t px[8][INNER_TW * INNER_TH], pxc[8];
        static int next;
        body_var *ov = NULL, *iv = NULL;
        for (int i = 0; i < bm->nvars; i++) {
            if (out == &bm->vars[i].mesh) ov = &bm->vars[i];
            if (under == &bm->vars[i].mesh) iv = &bm->vars[i];
        }
        if (ov) { ov->mesh.hair = NULL; ov->mesh.px = NULL; ov->mesh.probe_n = 0; }
        if (iv) {                                   /* color de la manga con las arrugas */
            const uint32_t color = g_inner_color[player];
            int c = 0;
            while (c < 8 && pxc[c] != color) c++;
            if (c == 8) { c = next; next = (next + 1) % 8; pxc[c] = color; pes6_inner_texture(color, px[c]); }
            iv->mesh.px = px[c]; iv->mesh.tw = INNER_TW; iv->mesh.th = INNER_TH;
            iv->mesh.tex_hash = color ^ 0x1A2B3C4Du;
            iv->mesh.own_uv = 1;
            iv->mesh.bilinear = 1;
            iv->mesh.hair = NULL;
            if (ov && ov != iv) ov->mesh.hair = &iv->mesh;
        }
        if (ov && inner && r.node == 0x68) {
            if (ov->nprobe < 0) sleeve_probe(bm, ov);
            ov->mesh.probe_uv = ov->probe;
            ov->mesh.probe_n = (uint32_t)ov->nprobe;
            ov->mesh.probe_out = &g_inner_color[player];
        }
    }
    pes6_p6mbody_cloth(bm, out, cbits_state, loose, rig_view, now);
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

/* Mallas deformables de la entrada 5451: el jugador de campo sin guantes de frio usa la mano
 * deformable (bloques 0/1); el portero (rol 0) usa siempre el guante de portero deformable
 * (bloques 2/3). El jugador con guantes de frio (o[0x1FE] que pone el juego) no usa
 * deformables: lleva el guante estatico 0x7b cats 1/53. */
static void state_near_hook(void) {
    const uint32_t ent = psp_cpu.r[4];
    psp_orig_player_state_near();
    const uint8_t *o = psp_mem_ptr(ent, 0x20C);
    if (!o) return;
    const uint32_t role = (uint32_t)o[0x0C] | (uint32_t)o[0x0D] << 8 |
                          (uint32_t)o[0x0E] << 16 | (uint32_t)o[0x0F] << 24;
    /* Reglas por defecto del juego: jugador de campo con guantes de frio activados (o[0x1FE] lo
     * pone el juego con frio + ajuste del jugador) usa el guante estatico y no deformables; sin
     * ellos usa la mano deformable. Portero (rol 0): siempre guante de portero deformable. */
    if (role != 0 && o[0x1FE]) return;
    const uint32_t obj = psp_read32(ent + 16), regs = obj ? psp_read32(obj + 24) : 0;
    if (!regs) return;
    psp_write32(regs + 28, 1);
    psp_write32(regs + 56, 1);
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
    psp_hook_player_state_near = state_near_hook;
    fprintf(stderr, "[p6mbody] %d cuerpo(s) P6M nativo(s) en %s; pose del rig vivo\n", g_body_assets, dir);
}
