#include "p6mbody.h"

#include "p6m_import.h"
#include "ps2vis.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BODY_BATCHES 256
#define BODY_BONES   8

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
} body_var;

struct pes6_p6mbody {
    p6m_model M;
    char path[512];
    body_var *vars;
    int nvars, capvars;
    float *pose;                 /* scratch: nbones*16 skin matrices */
};

static _Atomic uint64_t g_body_uid = 1;

static int grow_var(body_var *b, uint32_t nv, uint32_t nt) {
    if (nv > b->capv) {
        uint32_t c = b->capv ? b->capv : 256;
        while (c < nv) c *= 2;
        float *v = realloc(b->v, (size_t)c * 8 * sizeof(float));
        uint8_t *w = realloc(b->wt, (size_t)c * 8);
        if (!v || !w) { if (v) b->v = v; if (w) b->wt = w; return 0; }
        b->v = v; b->wt = w; b->capv = c;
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
    uint64_t bits = 0;
    uint64_t t;
    (void)tri_bits(m, a, &bits);
    t = 0; if (tri_bits(m, b, &t) && __builtin_popcountll(bits | t) <= BODY_BONES) bits |= t;
    t = 0; if (tri_bits(m, c, &t) && __builtin_popcountll(bits | t) <= BODY_BONES) bits |= t;
    /* si un vertice trae huesos fuera del lote, se reasignaran al mayor del tramo */
    return bits;
}

static int add_vertex(body_var *b, const body_tramo *tr, const p6m_model *m, uint32_t vi) {
    if (!grow_var(b, b->nv + 1, b->nt)) return -1;
    const uint32_t v = b->nv++;
    float *o = b->v + (size_t)v * 8;
    o[0] = m->pos[3 * (size_t)vi];
    o[1] = m->pos[3 * (size_t)vi + 1];
    o[2] = m->pos[3 * (size_t)vi + 2];
    o[3] = m->uv ? m->uv[2 * (size_t)vi] : 0.0f;
    o[4] = m->uv ? m->uv[2 * (size_t)vi + 1] : 0.0f;
    o[5] = m->nrm ? m->nrm[3 * (size_t)vi] : 0.0f;
    o[6] = m->nrm ? m->nrm[3 * (size_t)vi + 1] : 0.0f;
    o[7] = m->nrm ? m->nrm[3 * (size_t)vi + 2] : 1.0f;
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
        /* normaliza a 128 si los pesos de origen excedian (raro) */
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
    var->cat_bits = cat_bits;
    if (var->uid == 0) var->uid = atomic_fetch_add(&g_body_uid, 1);
    /* lista de triangulos visibles (secciones node/cat de P6M) */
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
        /* lote greedy: menos huesos nuevos por triangulo, tope 8 */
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
        if (!set) { /* triangulo sin huesos: lote con hueso 0 */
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
    /* rellenar el mesh GE */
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

/* ---- pose P6M (SKEL + ANIM opcional), math column-major como p6m_view.c ---- */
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
    /* jerarquia: resolver padres antes que hijos (aunque no esten ordenados) */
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

int pes6_p6mbody_load(const char *path, pes6_p6mbody **out, char *err, size_t errlen) {
    if (!path || !out) { if (err) snprintf(err, errlen, "argumentos"); return -1; }
    *out = NULL;
    pes6_p6mbody *b = calloc(1, sizeof *b);
    if (!b) { if (err) snprintf(err, errlen, "sin memoria"); return -1; }
    if (p6m_import_file(path, &b->M, err, errlen) != 0) { free(b); return -1; }
    if (!b->M.nv || !b->M.nt || !b->M.pos || !b->M.idx) { p6m_model_free(&b->M); free(b); if (err) snprintf(err, errlen, "P6M sin geometria"); return -1; }
    snprintf(b->path, sizeof b->path, "%s", path);
    if (b->M.nbones) {
        b->pose = malloc((size_t)b->M.nbones * 16 * sizeof(float));
        if (!b->pose) { p6m_model_free(&b->M); free(b); if (err) snprintf(err, errlen, "sin memoria"); return -1; }
    }
    *out = b;
    return 0;
}

void pes6_p6mbody_free(pes6_p6mbody *b) {
    if (!b) return;
    for (int i = 0; i < b->nvars; i++) {
        free(b->vars[i].v); free(b->vars[i].wt); free(b->vars[i].idx);
    }
    free(b->vars); free(b->pose);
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
        gb->first = tr->first; gb->count = tr->count;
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

const pes6_ge_mesh *pes6_p6mbody_mesh(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                      int anim, float time) {
    if (!b) return NULL;
    int vi = -1;
    for (int i = 0; i < b->nvars; i++)
        if (b->vars[i].node_sel == node && b->vars[i].cat_bits == cat_bits) { vi = i; break; }
    if (vi < 0) {
        if (b->nvars == b->capvars) {
            int c = b->capvars ? b->capvars * 2 : 4;
            body_var *q = realloc(b->vars, (size_t)c * sizeof *q);
            if (!q) return NULL;
            b->vars = q; b->capvars = c;
        }
        body_var *var = &b->vars[b->nvars];
        memset(var, 0, sizeof *var);
        if (!build_variant(b, var, node, cat_bits)) {
            free(var->v); free(var->wt); free(var->idx);
            return NULL;
        }
        vi = b->nvars++;
    }
    body_var *var = &b->vars[vi];
    if (anim < 0 || (uint32_t)anim >= b->M.nanims) anim = -1;
    pose_eval(b, anim, time, b->pose);
    fill_batch_bones(var, b, b->pose);
    var->mesh.v = var->v; var->mesh.nv = var->nv;
    var->mesh.idx = var->idx; var->mesh.nt = var->nt;
    var->mesh.wt = var->wt; var->mesh.batch = var->gb; var->mesh.nbatch = var->ntr;
    var->mesh.uid = var->uid;
    return &var->mesh;
}

const pes6_ge_mesh *pes6_p6mbody_mesh_live(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                           const uint8_t *state_vis, int anim, float time) {
    return pes6_p6mbody_mesh(b, node, pes6_ps2vis_live(cat_bits, state_vis), anim, time);
}

