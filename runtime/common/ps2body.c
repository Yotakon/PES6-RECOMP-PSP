/* PES6PORT — cuerpos PS2 con la animación del juego (ver ps2body.h y docs/48). */
#include "ps2body.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psprecomp/hle.h>

#include "ge.h"
#include "pes6_game.h"
#include "vif.h"
#include "vifmods.h"

/* 0x089AFF10 es la estructura que FUN_0881631c rellena con las tablas del rig; [0] apunta a la
 * tabla 1 (19 matrices 4x4 animadas). Esa memoria es una sola para todos: cuando el GE dibuja, puede
 * tener ya la pose de otro jugador. Por eso se guarda una copia tras cada model_render y cada
 * primitiva busca la suya por las matrices de hueso que trae. */
#define RIG_STRUCT 0x089AFF10u
#define RIG_FLOATS (19 * 16)
#define RIGS 64
#define DRAWN 2048                  /* (jugador, pieza, textura) de un cuadro */

typedef struct {
    float *v;                        /* 8 floats por vértice (x,y,z,u,v,nx,ny,nz) */
    uint32_t *idx;
    uint32_t capv, capt, nv, nt;
    int built;
} body;

static body g_b;                     /* mesh_draw copia los vertices: basta uno */
static int g_model = -2;             /* el modelo VIF de la prueba (-2 sin elegir) */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static float g_rig[RIGS][RIG_FLOATS];
static unsigned g_nrig, g_next;

static int on(void) {
    static int o = -1;
    if (o < 0) o = getenv("PES6_PS2BODY") != NULL;
    return o;
}

static const float *live_rig(void) {
    const uint32_t t1 = psp_read32(RIG_STRUCT);
    return t1 ? (const float *)psp_mem_ptr(t1, RIG_FLOATS * 4) : NULL;
}

void pes6_ps2body_capture(void) {
    if (!on()) return;
    const float *r = live_rig();
    if (!r) return;
    pthread_mutex_lock(&g_mu);
    if (!g_nrig || memcmp(g_rig[(g_next + RIGS - 1) % RIGS], r, sizeof g_rig[0])) {
        memcpy(g_rig[g_next], r, sizeof g_rig[0]);
        g_next = (g_next + 1) % RIGS;
        if (g_nrig < RIGS) g_nrig++;
    }
    pthread_mutex_unlock(&g_mu);
}

/* Cuántos huesos de la primitiva (4x3, como los sube sceGuBoneMatrix; el GE pierde los 8 bits bajos)
 * están en este rig. */
static int score(const float *rig, const float *bones, int n) {
    int hits = 0;
    for (int i = 0; i < n; i++) {
        const float *B = bones + i * 12;
        if (fabsf(B[9]) + fabsf(B[10]) + fabsf(B[11]) < 1.0f) continue;   /* sin traslacion: no identifica */
        for (int m = 0; m < 19; m++) {
            const float *M = rig + m * 16;
            int k = 0;
            for (; k < 12; k++) {
                const float a = M[(k / 3) * 4 + k % 3];
                if (fabsf(a - B[k]) > 1e-4f * fabsf(a) + 1e-3f) break;
            }
            if (k == 12) { hits++; break; }
        }
    }
    return hits;
}

/* El rig de quien se está dibujando: el que mas huesos comparte entre el actual y las copias. */
static int find_rig(float out[RIG_FLOATS], int nweights) {
    const float *bones = NULL;
    (void)pes6_ge_bones(&bones);
    const int n = nweights < 8 ? nweights : 8;
    int best = 0;
    const float *r = live_rig();
    if (r && (best = score(r, bones, n)) > 0) memcpy(out, r, RIG_FLOATS * 4);
    pthread_mutex_lock(&g_mu);
    static unsigned last;       /* las primitivas de un jugador van seguidas */
    for (unsigned k = 0; k < g_nrig && best < n; k++) {
        const unsigned i = (last + k) % g_nrig;
        const int s = score(g_rig[i], bones, n);
        if (s > best) { best = s; memcpy(out, g_rig[i], RIG_FLOATS * 4); if (s == n) last = i; }
    }
    pthread_mutex_unlock(&g_mu);
    return best > 0;
}

static void mul44(float out[16], const float *a, const float *b) {
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[r * 4 + k] * b[k * 4 + c];
            out[r * 4 + c] = s;
        }
}

static const pes6_vif_model *test_model(void) {
    if (g_model == -2) {
        g_model = -1;
        for (int i = 0; i < pes6_vif_model_count(); i++) {
            const char *name = NULL;
            const pes6_vif_model *m = pes6_vif_model_get(i, &name);
            if (m && m->nchunks) { g_model = i; break; }
        }
    }
    return g_model >= 0 ? pes6_vif_model_get(g_model, NULL) : NULL;
}

/* Qué piezas dibuja cada jugador lo decide el juego: el gancho de body_chunk_draw apunta dónde está cada
 * trozo visible del cuerpo PSP, y la primitiva que cae dentro se cambia por los trozos PS2 del mismo
 * nodo y categoría, con la textura que el juego tiene puesta. */
extern void (*psp_hook_body_chunk_draw)(void);
void psp_orig_body_chunk_draw(void);

#define RANGES 2048
typedef struct { uint32_t start, end; int node, cat; } range;
static range g_range[RANGES];        /* ordenados por start, sin solaparse */
static int g_nrange;

static int range_after(uint32_t a) { /* primero con end > a */
    int lo = 0, hi = g_nrange;
    while (lo < hi) { const int m = (lo + hi) / 2; if (g_range[m].end > a) hi = m; else lo = m + 1; }
    return lo;
}

static void chunk_hook(void) {
    const uint32_t block = psp_cpu.r[4], chunk = psp_cpu.r[5];
    const uint32_t size = psp_read32(chunk), node = psp_read32(chunk + 0x34);
    const uint32_t nn = psp_read32(block + 0x38), ids = block + psp_read32(block + 0x3C);
    if (size > 0xB0 && size < 0x40000 && node < nn && nn <= 64) {
        const range r = { chunk & 0x0FFFFFFFu, (chunk & 0x0FFFFFFFu) + size, (int)psp_read32(ids + 4 * node), psp_read8(chunk + 0x43) };
        pthread_mutex_lock(&g_mu);
        const int i = range_after(r.start);
        int j = i;
        while (j < g_nrange && g_range[j].start < r.end) j++;      /* lo que habia ahi ya no esta */
        if (g_nrange - (j - i) + 1 > RANGES) { g_nrange = 0; g_range[g_nrange++] = r; }
        else {
            memmove(g_range + i + 1, g_range + j, (size_t)(g_nrange - j) * sizeof *g_range);
            g_nrange += 1 - (j - i);
            g_range[i] = r;
        }
        pthread_mutex_unlock(&g_mu);
    }
    psp_orig_body_chunk_draw();
}

static int find_range(uint32_t vaddr, range *out) {
    pthread_mutex_lock(&g_mu);
    vaddr &= 0x0FFFFFFFu;
    const int i = range_after(vaddr);
    const int hit = i < g_nrange && g_range[i].start <= vaddr;
    if (hit) *out = g_range[i];
    pthread_mutex_unlock(&g_mu);
    return hit;
}

/* Huesos (tabla 1; los de tabla 2 cuentan como su padre) que mueven las piezas (nodo, categoria). */
static uint32_t bone_mask(const pes6_vif_model *m, int node, int cat) {
    uint32_t mask = 0;
    for (int i = 0; i < m->nchunks; i++) {
        const pes6_vif_chunk *ch = &m->chunks[i];
        if (ch->node_id != node || ch->cat != cat || !ch->bone_list) continue;
        for (int g = 0; g < ch->ngroups; g++)
            for (int k = 0; k < ch->groups[g].nbones && k < PES6_VIF_MAX_W; k++) {
                const int s = ch->groups[g].slots[k];
                if (s < 0 || s >= ch->n1 + ch->n2) continue;
                int b = ch->bone_list[s];
                if (s >= ch->n1) b = b < m->t2_count && m->t2_pair ? m->t2_pair[b * 2 + 1] : -1;
                if (b >= 0 && b < 19) mask |= 1u << b;
            }
    }
    return mask;
}

/* La pieza PS2 sustituye a la del juego solo si mueve al menos los mismos huesos que la del nivel 1 del
 * propio fichero: si no (un solo brazo, una sola mano) se queda la del juego y no falta nada. De la 39
 * en adelante los numeros no significan lo mismo en los dos niveles: tambien la del juego. */
static int covers(const pes6_vif_model *m, int node, int cat) {
    static struct { int node, cat, yes; } memo[128];     /* se pregunta en cada primitiva */
    static int nmemo;
    if (cat >= 39) return 0;
    for (int i = 0; i < nmemo; i++)
        if (memo[i].node == node && memo[i].cat == cat) return memo[i].yes;
    const uint32_t hi = bone_mask(m, node, cat);
    const pes6_vif_model *l = pes6_vif_model_lod1(g_model);
    const uint32_t lo = l ? bone_mask(l, node, cat) : 0;
    const int yes = hi && !(lo & ~hi);
    if (nmemo < 128) { memo[nmemo].node = node; memo[nmemo].cat = cat; memo[nmemo].yes = yes; nmemo++; }
    return yes;
}

/* La matriz de la ranura s de un trozo: tabla 1 directa, tabla 2 local × padre. */
static void slot_matrix(float out[16], const pes6_vif_model *m, const pes6_vif_chunk *ch, const float *t1, int s) {
    memset(out, 0, 16 * sizeof *out);
    if (s < 0 || s >= ch->n1 + ch->n2 || !ch->bone_list) return;
    if (s < ch->n1) {
        const int b = ch->bone_list[s];
        if (b < 0 || b >= 19) return;                     /* la tabla 1 tiene 19 matrices */
        memcpy(out, t1 + b * 16, 64);
        return;
    }
    const int j = ch->bone_list[s];
    if (j < 0 || j >= m->t2_count || !m->t2_local || !m->t2_pair) return;
    const int parent = m->t2_pair[j * 2 + 1];
    const float *p = parent >= 0 && parent < 19 ? t1 + parent * 16 : NULL;
    if (!p) return;
    /* Las matrices animadas llevan la escala de los vertices (s16/32768); la traslacion local del
     * fichero va en unidades del esqueleto de reposo (1 = 16 de vertice): / (32768/16). docs/48. */
    float local[16];
    memcpy(local, m->t2_local + j * 16, sizeof local);
    for (int k = 12; k < 15; k++) local[k] /= 2048.0f;
    mul44(out, local, p);
}

static int build(const float *t1, int node, int cat) {
    const pes6_vif_model *m = test_model();
    if (!m) return 0;
    body *b = &g_b;
    if (!b->built) {
        uint32_t nv = 0, nt = 0;
        for (int i = 0; i < m->nchunks; i++) { nv += (uint32_t)m->chunks[i].nverts; nt += 3u * (uint32_t)m->chunks[i].nrun_idx; }
        if (!nv || !nt) return 0;
        b->v = malloc(sizeof(float) * 8 * nv);
        b->idx = malloc(sizeof(uint32_t) * nt);
        if (!b->v || !b->idx) { free(b->v); free(b->idx); b->v = NULL; b->idx = NULL; return 0; }
        b->capv = nv; b->capt = nt; b->built = 1;
    }
    uint32_t vo = 0, io = 0;
    for (int ci = 0; ci < m->nchunks; ci++) {
        const pes6_vif_chunk *ch = &m->chunks[ci];
        if (ch->node_id != node || ch->cat != cat) continue;
        if (vo + (uint32_t)ch->nverts > b->capv || io + 3u * (uint32_t)ch->nrun_idx > b->capt) break;
        float mat[64][16];
        memset(mat, 0, sizeof mat);                       /* lo no asignado no da basura */
        for (int s = 0; s < ch->n1 + ch->n2 && s < 64; s++) {
            slot_matrix(mat[s], m, ch, t1, s);
        }
        for (int vi = 0; vi < ch->nverts; vi++) {
            const pes6_vif_vert *v = &ch->verts[vi];
            const int gi = ch->vgroup ? ch->vgroup[vi] : -1;
            const pes6_vif_group *g = gi >= 0 ? &ch->groups[gi] : NULL;
            /* Las posiciones del modelo van en s16 como las de PSP: el juego las pasa a 1.0 con
             * /32768 antes de aplicar los huesos (vertex_transform; las matrices llevan escala). */
            const float vx = v->pos[0] / 32768.0f, vy = v->pos[1] / 32768.0f, vz = v->pos[2] / 32768.0f;
            const float mx = v->nrm[0] / 32767.0f, my = v->nrm[1] / 32767.0f, mz = v->nrm[2] / 32767.0f;
            float wsum = 0.0f;
            for (int k = 0; k < v->nw && k < PES6_VIF_MAX_W; k++) wsum += v->w[k];
            /* Vertice rigido (sin pesos, o a cero): va entero al primer hueso de su grupo. Sin esto
             * la mitad del cuerpo caia en (0,0,0). */
            const int rigid = wsum <= 0.0f;
            const int nw = rigid ? 1 : v->nw;
            if (rigid) wsum = 1.0f;
            float px = 0, py = 0, pz = 0, nx = 0, ny = 0, nz = 0;
            for (int k = 0; k < nw && k < PES6_VIF_MAX_W; k++) {
                if (!g) break;
                const int s = g->slots[k];
                if (s < 0 || s >= ch->n1 + ch->n2 || s >= 64) continue;   /* ranura fuera de la lista */
                const float w = rigid ? 1.0f : (float)v->w[k] / wsum;
                const float *M = mat[s];
                /* vector fila: x' = x*M[0] + y*M[4] + z*M[8] + M[12] (FUN_089862cc empaqueta
                 * las columnas 0..2 de las 4 filas del 4x4 y el GE aplica B[0],B[3],B[6],B[9]). */
                px += w * (M[0] * vx + M[4] * vy + M[8] * vz + M[12]);
                py += w * (M[1] * vx + M[5] * vy + M[9] * vz + M[13]);
                pz += w * (M[2] * vx + M[6] * vy + M[10] * vz + M[14]);
                nx -= w * (M[0] * mx + M[4] * my + M[8] * mz);
                ny -= w * (M[1] * mx + M[5] * my + M[9] * mz);
                nz -= w * (M[2] * mx + M[6] * my + M[10] * mz);
            }
            const float nl = sqrtf(nx * nx + ny * ny + nz * nz);
            if (nl > 1e-6f) { nx /= nl; ny /= nl; nz /= nl; }
            float *o = b->v + (vo + (uint32_t)vi) * 8;
            o[0] = px; o[1] = py; o[2] = pz;
            o[3] = (float)v->uv[0] / 4096.0f; o[4] = (float)v->uv[1] / 4096.0f;
            o[5] = nx; o[6] = ny; o[7] = nz;
        }
        /* Las rachas son TIRAS de triangulos (la paridad ya la trae el lector, con un indice repetido):
         * cada indice desde el tercero cierra un triangulo con los dos anteriores. */
        for (int r = 0; r < ch->nruns && ch->run_idx; r++) {
            const int *s = ch->run_idx + ch->runs[r].first;
            for (int k = 2; k < ch->runs[r].count; k++) {
                if (s[k - 2] == s[k - 1] || s[k - 1] == s[k] || s[k - 2] == s[k]) continue;
                b->idx[io++] = vo + (uint32_t)s[k - 2];
                b->idx[io++] = vo + (uint32_t)s[k - 1];
                b->idx[io++] = vo + (uint32_t)s[k];
            }
        }
        vo += (uint32_t)ch->nverts;
    }
    b->nv = vo; b->nt = io / 3;
    return b->nv > 0;
}

/* Cada primitiva con huesos que cae en un trozo visible del cuerpo: la primera de cada pieza de cada
 * jugador en un cuadro se cambia por la pieza PS2; las demás de esa pieza se omiten. */
static int hook(uint32_t vaddr, uint32_t texaddr, int nweights, const pes6_ge_mesh **mesh) {
    if (nweights < 1) return 0;
    static float rig[RIG_FLOATS];
    static struct { uint32_t hash; uint64_t vblank; } drawn[DRAWN];
    static unsigned next, pieces, kept, misses;
    static uint64_t last_log;
    const uint64_t now = psp_display_vblanks();
    if (now - last_log >= 600) {
        if (pieces || kept || misses)
            fprintf(stderr, "[ps2body] 10 s: %u piezas PS2, %u primitivas del juego sin pieza PS2 completa, %u sin pose\n",
                    pieces, kept, misses);
        pieces = kept = misses = 0;
        last_log = now;
    }
    range r;
    const pes6_vif_model *m = test_model();
    if (!m || !find_range(vaddr, &r)) return 0;
    if (!covers(m, r.node, r.cat)) { kept++; return 0; }
    if (!find_rig(rig, nweights)) { misses++; return 0; }
    uint32_t key = 2166136261u;
    for (size_t i = 0; i < sizeof rig; i++) key = (key ^ ((const uint8_t *)rig)[i]) * 16777619u;
    const uint32_t part[3] = { (uint32_t)r.node, (uint32_t)r.cat, texaddr };
    for (size_t i = 0; i < sizeof part; i++) key = (key ^ ((const uint8_t *)part)[i]) * 16777619u;
    *mesh = NULL;
    for (int i = 0; i < DRAWN; i++)
        if (drawn[i].hash == key && drawn[i].vblank == now) return 1;
    if (!build(rig, r.node, r.cat)) return 0;
    drawn[next].hash = key;
    drawn[next].vblank = now;
    next = (next + 1) % DRAWN;
    static pes6_ge_mesh out;
    out.v = g_b.v;
    out.nv = g_b.nv;
    out.idx = g_b.idx;
    out.nt = g_b.nt;
    out.scale = 1.0f;                /* ya esta en el espacio del mundo (el rig); textura del juego */
    out.game_uv = 1;
    *mesh = &out;
    pieces++;
    return 1;
}

void pes6_ps2body_init(void) {
    if (!on()) return;
    pes6_ge_set_body(hook);
    psp_hook_body_chunk_draw = chunk_hook;
    fprintf(stderr, "[ps2body] cuerpos PS2 pieza a pieza, con la textura y la visibilidad del juego (modelo 0)\n");
}
