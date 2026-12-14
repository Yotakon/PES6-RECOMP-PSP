/* PES6PORT — cuerpos PS2 con la animación del juego (ver ps2body.h y docs/48). */
#include "ps2body.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <psprecomp/hle.h>

#include "ge.h"
#include "pes6_game.h"
#include "ps2vis.h"
#include "vif.h"
#include "vifmods.h"

/* 0x089AFF10 es la estructura que FUN_0881631c rellena con las tablas del rig; [0] apunta a la
 * tabla 1 (19 matrices 4x4 animadas). Esa memoria es una sola para todos: cuando el GE dibuja, puede
 * tener ya la pose de otro jugador. Por eso se guarda una copia tras cada model_render y cada
 * primitiva busca la suya por las matrices de hueso que trae. */
#define RIG_STRUCT 0x089AFF10u
#define RIG_FLOATS (19 * 16)
#define RIGS 64
#define DRAWN 4096                  /* (jugador, nodo) de un cuadro: tabla directa, potencia de 2 */

typedef struct {
    float *v;                        /* 8 floats por vértice (x,y,z,u,v,nx,ny,nz) */
    uint32_t *idx;
    uint32_t capv, capt, nv, nt;
} body;

static body g_b;                     /* mesh_draw copia los vertices: basta uno */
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

/* Cada jugador se dibuja con el cuerpo PS2 entero de su modelo y las piezas que elegiría PS2:
 *   - qué piezas: player_parts (la función de visibilidad) da el objeto de aspecto; ps2vis.c le aplica
 *     las reglas de la función de PS2 y se recuerda por estado de visibilidad (obj+0x10);
 *   - quién se está dibujando: body_chunk_draw lleva ese estado en a2 y el rig vivo es el del jugador;
 *   - qué modelo: el juego tiene en memoria los vértices del cuerpo de PSP sin tocar; su hash dice
 *     en qué modelos están (ps2body_ids.h) y se cruzan los candidatos de cada trozo del bloque;
 *   - qué textura: la que el juego tiene puesta al dibujar ese nodo. */
extern void (*psp_hook_body_chunk_draw)(void);
extern void (*psp_hook_player_parts)(void);
void psp_orig_body_chunk_draw(void);
void psp_orig_player_parts(void);

#define RANGES 2048
#define STATES 512                   /* jugadores x niveles de detalle */
#define MODELS 149
#define BLOCKS 64
/* Se quedan del juego: guante (1) y manos (2), que en PS2 anima game.ovl; y el resto del guante (53). */
#define KEEP_GAME ((1ull << 1) | (1ull << 2) | (1ull << 53))
#define NODE_BOOTS 0x70

typedef struct { uint32_t start, end, block; int node, cat; } range;
static range g_range[RANGES];        /* ordenados por start, sin solaparse */
static int g_nrange;

static struct { uint32_t state; uint64_t bits; } g_vis[STATES];
static struct { uint32_t hash, state; } g_who[RIGS * 2];
static unsigned g_nvis, g_nwho;
static struct { uint32_t block; uint64_t cand[3]; int model, vif; } g_block[BLOCKS];
static unsigned g_nblock;

static uint32_t fnv(uint32_t h, const void *data, size_t n) {
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)data)[i]) * 16777619u;
    return h;
}

static const struct { uint32_t hash; uint64_t models[3]; } IDS[] = {
#include "ps2body_ids.h"
};

/* El VIF cargado (body<996+N>) del modelo N, o -1. */
static int vif_of(int model) {
    char want[32];
    snprintf(want, sizeof want, "body%04d.", 996 + model);
    for (int i = 0; i < pes6_vif_model_count(); i++) {
        const char *name = NULL;
        pes6_vif_model_get(i, &name);
        if (name && !strncmp(name, want, strlen(want))) return i;
    }
    return -1;
}

/* Cada trozo con huesos acota los modelos que puede ser su bloque. */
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
        g_block[k].model = g_block[k].vif = -1;
    }
    uint64_t c[3];
    for (int w = 0; w < 3; w++) c[w] = g_block[k].cand[w] & IDS[lo].models[w];
    if (!(c[0] | c[1] | c[2])) memcpy(c, IDS[lo].models, sizeof c);     /* otro cuerpo en la misma memoria */
    memcpy(g_block[k].cand, c, sizeof c);
    /* Entre candidatos con los mismos vértices (cuerpos idénticos en PSP), el primero que esté cargado. */
    for (int m = 0; m < MODELS; m++) {
        if (!(c[m / 64] >> (m % 64) & 1)) continue;
        if (m == g_block[k].model) return;
        const int vif = vif_of(m);
        if (vif < 0) continue;
        g_block[k].model = m;
        g_block[k].vif = vif;
        fprintf(stderr, "[ps2body] bloque %08x: modelo %d (body%04d)\n", block, m, 996 + m);
        return;
    }
    g_block[k].model = g_block[k].vif = -1;
}

static int range_after(uint32_t a) { /* primero con end > a */
    int lo = 0, hi = g_nrange;
    while (lo < hi) { const int m = (lo + hi) / 2; if (g_range[m].end > a) hi = m; else lo = m + 1; }
    return lo;
}

/* Basta con el primer hueso y las traslaciones de los demás: se llama una vez por primitiva. */
static uint32_t rig_hash(const float *rig) {
    uint32_t h = 2166136261u, w;
    for (int k = 0; k < 16; k++) { memcpy(&w, rig + k, 4); h = (h ^ w) * 16777619u; }
    for (int b = 1; b < 19; b++)
        for (int k = 12; k < 15; k++) { memcpy(&w, rig + b * 16 + k, 4); h = (h ^ w) * 16777619u; }
    return h;
}

static void chunk_hook(void) {
    const uint32_t block = psp_cpu.r[4], chunk = psp_cpu.r[5], state = psp_cpu.r[6];
    const uint32_t size = psp_read32(chunk), node = psp_read32(chunk + 0x34);
    const uint32_t nn = psp_read32(block + 0x38), ids = block + psp_read32(block + 0x3C);
    if (size > 0xB0 && size < 0x40000 && node < nn && nn <= 64) {
        const range r = { chunk & 0x0FFFFFFFu, (chunk & 0x0FFFFFFFu) + size, block,
                          (int)psp_read32(ids + 4 * node), psp_read8(chunk + 0x43) };
        const float *rig = live_rig();
        static uint32_t last_state, last_hash;
        static uint64_t last_vblank;
        pthread_mutex_lock(&g_mu);
        if (rig && (state != last_state || psp_display_vblanks() != last_vblank)) {
            last_state = state;
            last_vblank = psp_display_vblanks();
            last_hash = rig_hash(rig);
            g_who[g_nwho % (RIGS * 2)].hash = last_hash;
            g_who[g_nwho++ % (RIGS * 2)].state = state;
        }
        const int i = range_after(r.start);
        if (i >= g_nrange || memcmp(&g_range[i], &r, sizeof r)) {       /* trozo nuevo en memoria */
            identify(block, chunk, size);
            int j = i;
            while (j < g_nrange && g_range[j].start < r.end) j++;      /* lo que habia ahi ya no esta */
            if (g_nrange - (j - i) + 1 > RANGES) { g_nrange = 0; g_range[g_nrange++] = r; }
            else {
                memmove(g_range + i + 1, g_range + j, (size_t)(g_nrange - j) * sizeof *g_range);
                g_nrange += 1 - (j - i);
                g_range[i] = r;
            }
        }
        pthread_mutex_unlock(&g_mu);
    }
    psp_orig_body_chunk_draw();
}

/* El objeto de aspecto de un jugador (a0): sus piezas según las reglas de PS2. */
static void parts_hook(void) {
    const uint32_t obj = psp_cpu.r[4];
    psp_orig_player_parts();
    const uint32_t set = psp_read32(obj + 0x10), extra = psp_read32(obj + 0x14);
    const uint8_t *o = psp_mem_ptr(obj, 0x20C), *p = psp_mem_ptr(extra, 16);
    if (!o || !p || !set) return;
    /* obj+0x10 tiene un estado por nivel de detalle (cuántos en +4, parejas de 8 bytes en +0x14); el
     * que recibe el dibujo de los trozos es el segundo puntero de cada pareja (0x08827324). */
    const int n = (int8_t)psp_read8(set + 4);
    const uint32_t pairs = psp_read32(set + 0x14);
    if (n <= 0 || n > 8 || !pairs) return;
    const uint64_t bits = pes6_ps2vis(o, p);
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < n; i++) {
        const uint32_t state = psp_read32(pairs + 8u * (uint32_t)i + 4);
        unsigned k = 0;
        while (k < g_nvis && k < STATES && g_vis[k].state != state) k++;
        if (k == g_nvis || k == STATES) k = g_nvis++ % STATES;
        g_vis[k].state = state;
        g_vis[k].bits = bits;
    }
    pthread_mutex_unlock(&g_mu);
}

/* El trozo en el que cae la primitiva, el modelo de su bloque y las piezas del jugador de ese rig. */
static int lookup(uint32_t vaddr, const float *rig, range *out, int *model, uint64_t *bits) {
    const uint32_t h = rig ? rig_hash(rig) : 0;
    int ok = 0;
    pthread_mutex_lock(&g_mu);
    vaddr &= 0x0FFFFFFFu;
    const int i = range_after(vaddr);
    if (i < g_nrange && g_range[i].start <= vaddr) {
        *out = g_range[i];
        ok = 1;
        if (rig) {
            *model = -1;
            *bits = 0;
            for (unsigned k = 0; k < g_nblock && k < BLOCKS; k++)
                if (g_block[k].block == out->block) *model = g_block[k].vif;
            for (unsigned n = 0; n < RIGS * 2 && n < g_nwho && !*bits; n++) {
                const unsigned w = (g_nwho - 1 - n) % (RIGS * 2);
                if (g_who[w].hash != h) continue;
                for (unsigned k = 0; k < g_nvis && k < STATES; k++)
                    if (g_vis[k].state == g_who[w].state) *bits = g_vis[k].bits;
            }
        }
    }
    pthread_mutex_unlock(&g_mu);
    return ok;
}

static int selected(const pes6_vif_chunk *ch, int node, uint64_t bits) {
    return ch->node_id == node && ch->cat >= 0 && ch->cat < 64 && (bits >> ch->cat & 1);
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

static int build(const float *t1, const pes6_vif_model *m, int node, uint64_t bits) {
    body *b = &g_b;
    uint32_t needv = 0, needt = 0;
    for (int i = 0; i < m->nchunks; i++)
        if (selected(&m->chunks[i], node, bits)) {
            needv += (uint32_t)m->chunks[i].nverts;
            needt += 3u * (uint32_t)m->chunks[i].nrun_idx;
        }
    if (!needv || !needt) return 0;
    if (needv > b->capv) {
        float *v = realloc(b->v, sizeof(float) * 8 * needv);
        if (!v) return 0;
        b->v = v; b->capv = needv;
    }
    if (needt > b->capt) {
        uint32_t *x = realloc(b->idx, sizeof(uint32_t) * needt);
        if (!x) return 0;
        b->idx = x; b->capt = needt;
    }
    uint32_t vo = 0, io = 0;
    for (int ci = 0; ci < m->nchunks; ci++) {
        const pes6_vif_chunk *ch = &m->chunks[ci];
        if (!selected(ch, node, bits)) continue;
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

/* La primera primitiva de cada nodo de cada jugador en un cuadro se cambia por todas las piezas de
 * PS2 visibles de ese nodo; las demás primitivas del juego de ese nodo se omiten. */
static int hook(uint32_t vaddr, uint32_t texaddr, int nweights, const pes6_ge_mesh **mesh) {
    (void)texaddr;
    if (nweights < 1) return 0;
    static float rig[RIG_FLOATS];
    static struct { uint32_t hash; uint64_t vblank; } drawn[DRAWN];
    static unsigned pieces, nomodel, novis, misses;
    static uint64_t spent;
    static uint64_t last_log;
    const uint64_t now = psp_display_vblanks();
    if (now - last_log >= 600) {
        if (pieces || nomodel || novis || misses)
            fprintf(stderr, "[ps2body] 10 s: %u nodos PS2; primitivas del juego: %u sin modelo, %u sin piezas, %u sin pose; %u ms armando mallas\n",
                    pieces, nomodel, novis, misses, (unsigned)(spent / 1000000));
        pieces = nomodel = novis = misses = 0;
        spent = 0;
        last_log = now;
    }
    range r;
    int model = -1;
    uint64_t bits = 0;
    if (!lookup(vaddr, NULL, &r, NULL, NULL)) return 0;
    if (r.node == NODE_BOOTS || (r.cat < 64 && (KEEP_GAME >> r.cat & 1))) return 0;
    if (!find_rig(rig, nweights)) { misses++; return 0; }
    if (!lookup(vaddr, rig, &r, &model, &bits)) return 0;
    const pes6_vif_model *m = model >= 0 ? pes6_vif_model_get(model, NULL) : NULL;
    if (!m) { nomodel++; return 0; }
    if (!bits) { novis++; return 0; }
    bits &= ~KEEP_GAME;
    int any = 0;
    for (int i = 0; i < m->nchunks && !any; i++) any = selected(&m->chunks[i], r.node, bits);
    if (!any) return 0;                  /* nodo que PS2 no tiene: se queda el del juego */
    const uint32_t key = fnv(rig_hash(rig), &r.node, sizeof r.node);
    *mesh = NULL;
    unsigned slot = key & (DRAWN - 1);
    for (int i = 0; i < 16 && drawn[slot].vblank == now; i++, slot = (slot + 1) & (DRAWN - 1))
        if (drawn[slot].hash == key) return 1;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (!build(rig, m, r.node, bits)) return 0;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    spent += (uint64_t)((t1.tv_sec - t0.tv_sec) * 1000000000ll + (t1.tv_nsec - t0.tv_nsec));
    drawn[slot].hash = key;
    drawn[slot].vblank = now;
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
    psp_hook_player_parts = parts_hook;
    fprintf(stderr, "[ps2body] cuerpos PS2 enteros: modelo del kit, piezas de PS2, textura del juego\n");
}
