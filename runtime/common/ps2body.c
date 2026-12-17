/* PES6PORT — cuerpos PS2 con la animación del juego (ver ps2body.h y docs/48). */
#include "ps2body.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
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
#define RIGS 256                     /* poses guardadas: 22 jugadores x niveles de detalle x pasadas, con el hilo de la GE retrasado */
#define SAME_DRAW 300                 /* primitivas */
#define DRAWN 4096                  /* (jugador, nodo) de un cuadro: tabla directa, potencia de 2 */

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static float g_rig[RIGS][RIG_FLOATS];
static uint32_t g_rig_hash[RIGS];
static unsigned g_nrig, g_next;
static unsigned g_pushes, g_push_cur, g_push_peak;   /* poses guardadas en el cuadro actual y el maximo visto */
static uint64_t g_push_vb;            /* rigs nuevos: invalida los fallos recordados */
/* Versiones de las tablas que lee el hilo del GE (se suben con g_mu tomado): su cache local no
 * necesita mutex mientras la version no cambie. */
static _Atomic uint32_t g_ver_range, g_ver_who, g_ver_vis, g_ver_block;
static uint32_t rig_hash(const float *rig);

static int on(void) {
    static int o = -1;
    if (o < 0) o = getenv("PES6_PS2BODY") != NULL;
    return o;
}

/* Manos deformables del juego (entrada 5451): por defecto se encienden (como en PS2) y se
 * ocultan las mallas rigidas del cuerpo (PS2 y PSP). PES6_GAME_HANDS=1 las apaga y deja
 * las manos del juego (fijas). */
static int hands_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("PES6_GAME_HANDS") == NULL;
    return on;
}

static const float *live_rig(void) {
    const uint32_t t1 = psp_read32(RIG_STRUCT);
    return t1 ? (const float *)psp_mem_ptr(t1, RIG_FLOATS * 4) : NULL;
}

static uint32_t push_rig(const float *r);
void pes6_ps2body_capture(void) {
    if (!on()) return;
    const float *r = live_rig();
    if (!r) return;
    pthread_mutex_lock(&g_mu);
    push_rig(r);
    pthread_mutex_unlock(&g_mu);
}

/* ¿Está este hueso de la primitiva (4x3, como lo sube sceGuBoneMatrix; el GE pierde los 8 bits
 * bajos) en este rig? */
static int has_bone(const float *rig, const float *B) {
    for (int m = 0; m < 19; m++) {
        const float *M = rig + m * 16;
        int k = 9;                                     /* la traslación primero: descarta casi todo */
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

/* El rig de quien se está dibujando. Un solo hueso igual, con su traslación, ya dice de quién es: no
 * puede haber dos jugadores con la misma matriz. Antes se buscaba el rig que más huesos compartía, y
 * como los huesos auxiliares no están en ninguno se recorrían los 64 en cada primitiva (13 µs). */
static int find_rig(float out[RIG_FLOATS], uint32_t *hash_out, uint32_t *ver_out, int nweights) {
    const float *bones = NULL;
    (void)pes6_ge_bones(&bones);
    const int n = nweights < 8 ? nweights : 8;
    const float *live = pes6_ge_thread_on() ? NULL : live_rig();
    static unsigned last;       /* las primitivas de un jugador van seguidas */
    static struct { float b[8 * 12]; int n; unsigned pushes; } miss;     /* la última sin pose */
    int found = 0;
    pthread_mutex_lock(&g_mu);
    *ver_out = atomic_load_explicit(&g_ver_who, memory_order_relaxed);
    if (!live && miss.n == n && miss.pushes == g_pushes && n && !memcmp(miss.b, bones, (size_t)n * 48)) {
        pthread_mutex_unlock(&g_mu);          /* sus primitivas vecinas traen los mismos huesos: no se recorre todo otra vez */
        return 0;
    }
    for (int i = 0; i < n && !found; i++) {
        const float *B = bones + i * 12;
        if (fabsf(B[9]) + fabsf(B[10]) + fabsf(B[11]) < 1.0f) continue;   /* sin traslación: no identifica */
        if (live && has_bone(live, B)) {
            memcpy(out, live, RIG_FLOATS * 4);
            *hash_out = rig_hash(live);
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
extern void (*psp_hook_player_state_near)(void);
extern void (*psp_hook_hand_select)(void);
void psp_orig_player_state_near(void);
void psp_orig_hand_select(void);
void psp_func_08827324(void);                  /* (objeto, categoría, máscara): oculta/enseña una categoría */
void psp_orig_body_chunk_draw(void);
void psp_orig_player_parts(void);

#define RANGES 2048
#define STATES 512                   /* jugadores x niveles de detalle */
#define MODELS 149
#define BLOCKS 64
/* Manos (2), guante (1) y el resto del guante (53): ahora también de PS2 (rígidas; los dedos que anima game.ovl
 * aún no). PES6_GAME_HANDS=1 / PES6_GAME_BOOTS=1 devuelven las del juego. */
#define KEEP_GAME ((1ull << 1) | (1ull << 2) | (1ull << 53))
#define NODE_BOOTS 0x70

typedef struct { uint32_t start, end, block; int node, cat; uint32_t sig; } range;
static range g_range[RANGES];        /* ordenados por start, sin solaparse */
static int g_nrange;

static struct { uint32_t state; uint64_t bits; } g_vis[STATES];
static struct { uint32_t hash, state; } g_who[RIGS * 2];
static unsigned g_nvis, g_nwho;
static struct { uint32_t block; uint64_t cand[3]; int model, vif; uint64_t reset_vb; } g_block[BLOCKS];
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

/* Con g_mu tomado. Devuelve el hash de la pose (ya guardado en el rig o recien calculado). */
static uint32_t push_rig(const float *r) {
    if (g_nrig && !memcmp(g_rig[(g_next + RIGS - 1) % RIGS], r, sizeof g_rig[0]))
        return g_rig_hash[(g_next + RIGS - 1) % RIGS];
    const uint32_t h = rig_hash(r);
    memcpy(g_rig[g_next], r, sizeof g_rig[0]);
    g_rig_hash[g_next] = h;
    g_pushes++;
    g_next = (g_next + 1) % RIGS;
    if (g_nrig < RIGS) g_nrig++;
    return h;
}

/* Firma de los vértices del trozo (los primeros 512 bytes y su cantidad): si el juego carga otro cuerpo en
 * la misma memoria con trozos del mismo tamaño (repeticiones, cambios de jugador), el trozo parece el mismo
 * y se seguiría con el modelo PS2 del cuerpo anterior. */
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
        if (i >= g_nrange || memcmp(&g_range[i], &r, sizeof r)) {       /* trozo nuevo en memoria */
            static unsigned reused;
            if (i < g_nrange && g_range[i].start == r.start && g_range[i].end == r.end && g_range[i].sig != r.sig)
            {
                if (reused++ < 40) fprintf(stderr, "[ps2body] bloque %08x: otro cuerpo en la misma memoria (trozo %08x)\n", block, chunk);
                /* los candidatos del cuerpo anterior ya no valen; una vez por cuadro (los trozos del nuevo cuerpo llegan juntos) */
                for (unsigned k = 0; k < g_nblock && k < BLOCKS; k++)
                    if (g_block[k].block == block && g_block[k].reset_vb != psp_display_vblanks()) {
                        g_block[k].reset_vb = psp_display_vblanks();
                        memset(g_block[k].cand, 0xFF, sizeof g_block[k].cand);
                        g_block[k].model = g_block[k].vif = -1;
                        atomic_fetch_add_explicit(&g_ver_block, 1, memory_order_release);
                    }
            }
            identify(block, chunk, size);
            atomic_fetch_add_explicit(&g_ver_block, 1, memory_order_release);
            int j = i;
            while (j < g_nrange && g_range[j].start < r.end) j++;      /* lo que habia ahi ya no esta */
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
    atomic_fetch_add_explicit(&g_ver_vis, 1, memory_order_release);
    pthread_mutex_unlock(&g_mu);
}

/* Consultas sueltas bajo g_mu: el hook las cachea en el hilo del GE y solo entra al mutex cuando
 * cambia la version de la tabla que lee. */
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
        if (g_block[k].block == block) *model = g_block[k].vif;
    *ver = atomic_load_explicit(&g_ver_block, memory_order_relaxed);
    pthread_mutex_unlock(&g_mu);
    return *model >= 0;
}

static int lookup_bits(uint32_t h, uint64_t *bits, uint32_t *wver, uint32_t *vver) {
    pthread_mutex_lock(&g_mu);
    uint64_t b = 0;
    for (unsigned n = 0; n < RIGS * 2 && n < g_nwho && !b; n++) {
        const unsigned w = (g_nwho - 1 - n) % (RIGS * 2);
        if (g_who[w].hash != h) continue;
        for (unsigned k = 0; k < g_nvis && k < STATES; k++)
            if (g_vis[k].state == g_who[w].state) b = g_vis[k].bits;
    }
    *bits = b;
    *wver = atomic_load_explicit(&g_ver_who, memory_order_relaxed);
    *vver = atomic_load_explicit(&g_ver_vis, memory_order_relaxed);
    pthread_mutex_unlock(&g_mu);
    return b != 0;
}

/* Categorías que el bloque de PSP tiene en un nodo (las que el juego puede pedir dibujar). */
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

static int selected(const pes6_vif_chunk *ch, int node, uint64_t bits) {
    return ch->node_id == node && ch->cat >= 0 && ch->cat < 64 && (bits >> ch->cat & 1);
}

/* La geometría de un (modelo, nodo, piezas) se prepara una vez, en el espacio del modelo y partida en
 * tramos de ocho huesos como mucho (lo que admite una primitiva de la GE). Hueso 0-18: tabla 1 (el
 * rig); 19+j: la matriz local j de la tabla 2 sobre su padre. */
#define PREPS 512
#define BATCHES 64

typedef struct { uint32_t first, count; int n; uint8_t id[8]; } tramo;
typedef struct {
    int vif, node;
    uint64_t bits;
    uint32_t serial;                 /* cambia cada vez que se rehace la geometría */
    float *v;
    uint8_t *wt;
    uint32_t *idx;
    uint32_t nv, nt, capv, capt;
    tramo t[BATCHES];
    uint32_t nbatch;
} prep;

static prep g_prep[PREPS];
static unsigned g_nprep, g_prep_next;

/* Los huesos de un vértice (identificador y peso, suma 128). */
static int influences(const pes6_vif_model *m, const pes6_vif_chunk *ch, int vi, int id[4], int w[4]) {
    const pes6_vif_vert *v = &ch->verts[vi];
    const int gi = ch->vgroup ? ch->vgroup[vi] : -1;
    if (gi < 0) return 0;
    const pes6_vif_group *g = &ch->groups[gi];
    float sum = 0.0f;
    for (int k = 0; k < v->nw && k < PES6_VIF_MAX_W; k++) sum += v->w[k];
    const int rigid = sum <= 0.0f;                    /* sin pesos: entero al primer hueso */
    const int nw = rigid ? 1 : (v->nw < PES6_VIF_MAX_W ? v->nw : PES6_VIF_MAX_W);
    int n = 0, total = 0;
    for (int k = 0; k < nw; k++) {
        const int s = g->slots[k];
        if (s < 0 || s >= ch->n1 + ch->n2 || !ch->bone_list) continue;
        const int b = ch->bone_list[s];
        int bone;
        if (s < ch->n1) { if (b >= 19) continue; bone = b; }
        else { if (b >= m->t2_count || 19 + b >= 64) continue; bone = 19 + b; }
        const int q = rigid ? 128 : (int)(v->w[k] / sum * 128.0f + 0.5f);
        if (q <= 0) continue;
        id[n] = bone; w[n++] = q; total += q;
    }
    if (n) {                                          /* el redondeo, al hueso que más pesa */
        int big = 0;
        for (int k = 1; k < n; k++) if (w[k] > w[big]) big = k;
        w[big] += 128 - total;
    }
    return n;
}

static int grow(prep *p, uint32_t nv, uint32_t nt) {
    if (nv > p->capv) {
        const uint32_t cap = nv * 2;
        float *v = realloc(p->v, sizeof(float) * 8 * cap);
        if (!v) return 0;
        p->v = v;
        uint8_t *w = realloc(p->wt, (size_t)8 * cap);
        if (!w) return 0;
        p->wt = w; p->capv = cap;
    }
    if (nt > p->capt) {
        const uint32_t cap = nt * 2;
        uint32_t *x = realloc(p->idx, sizeof(uint32_t) * 3 * cap);
        if (!x) return 0;
        p->idx = x; p->capt = cap;
    }
    return 1;
}

/* Un vértice nuevo del tramo t, con sus pesos en el orden de los huesos del tramo. */
static int add_vert(prep *p, const tramo *t, const pes6_vif_model *m, const pes6_vif_chunk *ch, int vi) {
    if (!grow(p, p->nv + 1, p->nt)) return -1;
    const pes6_vif_vert *v = &ch->verts[vi];
    float *o = p->v + (size_t)p->nv * 8;
    for (int k = 0; k < 3; k++) {
        o[k] = v->pos[k] / 32768.0f;                  /* como las de PSP: s16 / 32768 */
        o[5 + k] = -v->nrm[k] / 32767.0f;
    }
    o[3] = v->uv[0] / 4096.0f; o[4] = v->uv[1] / 4096.0f;
    uint8_t *wt = p->wt + (size_t)p->nv * 8;
    memset(wt, 0, 8);
    int id[4], w[4], sum = 0, big = 0;
    const int n = influences(m, ch, vi, id, w);
    for (int k = 0; k < n; k++)
        for (int s = 0; s < t->n; s++)
            if (t->id[s] == id[k]) {
                wt[s] = (uint8_t)(wt[s] + w[k]);
                sum += w[k];
                if (wt[s] > wt[big]) big = s;
                break;
            }
    if (sum && sum < 128) wt[big] = (uint8_t)(wt[big] + 128 - sum);    /* un hueso que no cupo */
    return (int)p->nv++;
}

/* Los huesos de un triángulo, un bit por identificador; como mucho ocho. */
static uint64_t tri_bones(const pes6_vif_model *m, const pes6_vif_chunk *ch, const int tri[3]) {
    uint64_t set = 0;
    for (int c = 0; c < 3; c++) {
        int id[4], w[4];
        const int n = influences(m, ch, tri[c], id, w);
        for (int k = 0; k < n; k++)
            if (__builtin_popcountll(set | 1ull << id[k]) <= 8) set |= 1ull << id[k];
    }
    return set;
}

typedef struct { uint16_t chunk; int v[3]; uint64_t bones; uint8_t done; } tri_t;

/* Junta los triángulos en los menos tramos posibles: a cada tramo entra primero todo lo que ya cabe
 * en sus huesos y luego el triángulo que menos huesos nuevos pide. */
static void pack(prep *p, const pes6_vif_model *m, tri_t *tri, uint32_t n) {
    int *map[256] = { 0 };
    uint32_t left = n;
    while (left && p->nbatch < BATCHES) {
        uint64_t set = 0;
        for (;;) {
            int best = 9;
            uint64_t add = 0;
            for (uint32_t i = 0; i < n && best > 1; i++) {
                if (tri[i].done) continue;
                const int fresh = __builtin_popcountll(tri[i].bones & ~set);
                if (fresh && fresh < best && __builtin_popcountll(set | tri[i].bones) <= 8) {
                    best = fresh;
                    add = tri[i].bones;
                }
            }
            if (!add) break;
            set |= add;
        }
        tramo *t = &p->t[p->nbatch++];
        *t = (tramo){ p->nt, 0, 0, { 0 } };
        for (int b = 0; b < 64; b++)
            if (set >> b & 1) t->id[t->n++] = (uint8_t)b;
        for (int c = 0; c < 256; c++) { free(map[c]); map[c] = NULL; }
        for (uint32_t i = 0; i < n; i++) {
            if (tri[i].done || (tri[i].bones & ~set)) continue;
            const int c = tri[i].chunk;
            const pes6_vif_chunk *ch = &m->chunks[c];
            if (!map[c]) {
                map[c] = malloc(sizeof(int) * (size_t)ch->nverts);
                if (!map[c]) goto out;
                memset(map[c], 0xFF, sizeof(int) * (size_t)ch->nverts);
            }
            if (!grow(p, p->nv, p->nt + 1)) goto out;
            for (int k = 0; k < 3; k++) {
                const int vi = tri[i].v[k];
                if (map[c][vi] < 0) map[c][vi] = add_vert(p, t, m, ch, vi);
                if (map[c][vi] < 0) goto out;
                p->idx[p->nt * 3 + (uint32_t)k] = (uint32_t)map[c][vi];
            }
            p->nt++;
            t->count++;
            tri[i].done = 1;
            left--;
        }
    }
out:
    for (int c = 0; c < 256; c++) free(map[c]);
}

static prep *prepare(int vif, const pes6_vif_model *m, int node, uint64_t bits) {
    for (unsigned i = 0; i < g_nprep; i++)
        if (g_prep[i].vif == vif && g_prep[i].node == node && g_prep[i].bits == bits) return &g_prep[i];
    prep *p = &g_prep[g_nprep < PREPS ? g_nprep++ : g_prep_next++ % PREPS];
    static uint32_t serial;
    p->vif = vif; p->node = node; p->bits = bits; p->serial = ++serial;
    p->nv = p->nt = p->nbatch = 0;
    size_t cap = 0;
    for (int i = 0; i < m->nchunks && i < 256; i++)
        if (selected(&m->chunks[i], node, bits)) cap += (size_t)m->chunks[i].nrun_idx;
    tri_t *tri = cap ? malloc(sizeof *tri * cap) : NULL;
    uint32_t n = 0;
    /* Las rachas son TIRAS de triángulos (la paridad ya la trae el lector, con un índice repetido). */
    for (int i = 0; tri && i < m->nchunks && i < 256; i++) {
        const pes6_vif_chunk *ch = &m->chunks[i];
        if (!selected(ch, node, bits)) continue;
        for (int r = 0; r < ch->nruns && ch->run_idx; r++) {
            const int *s = ch->run_idx + ch->runs[r].first;
            for (int k = 2; k < ch->runs[r].count; k++) {
                if (s[k - 2] == s[k - 1] || s[k - 1] == s[k] || s[k - 2] == s[k]) continue;
                tri_t *t = &tri[n++];
                *t = (tri_t){ (uint16_t)i, { s[k - 2], s[k - 1], s[k] }, 0, 0 };
                t->bones = tri_bones(m, ch, t->v);
            }
        }
    }
    if (tri) pack(p, m, tri, n);
    free(tri);
    return p;
}

/* La matriz 4x4 del hueso `id` en la pose del jugador, en el formato de las de la GE (4x3). */
static void bone_matrix(float out[12], const pes6_vif_model *m, const float *t1, int id) {
    float mat[16];
    memset(mat, 0, sizeof mat);
    if (id < 19) memcpy(mat, t1 + id * 16, sizeof mat);
    else {
        const int j = id - 19;
        const int parent = m->t2_local && m->t2_pair ? m->t2_pair[j * 2 + 1] : -1;
        if (parent >= 0 && parent < 19) {
            /* En el rig vivo del juego (0x089AFF10) la parte lineal de T1 va escalada ~2048
             * respecto a la traslacion (lineal ~263, traslacion ~14.6 = 113.4*0.129), igual
             * que los vertices raw/32768; por eso la traslacion local de tabla 2 se divide
             * entre 2048: local_j * T1[padre] reproduce entonces T1[frame]. El conversor
             * de preview usa T1 raw (escala 1) y pos/16, y alli NO se divide. */
            float local[16];
            memcpy(local, m->t2_local + j * 16, sizeof local);
            for (int k = 12; k < 15; k++) local[k] /= 2048.0f;
            mul44(mat, local, t1 + parent * 16);
        }
    }
    for (int k = 0; k < 12; k++) out[k] = mat[(k / 3) * 4 + k % 3];
}

/* La primera primitiva de cada nodo de cada jugador en un cuadro se cambia por todas las piezas de
 * PS2 visibles de ese nodo; las demás primitivas del juego de ese nodo se omiten. */
static int hook(uint32_t vaddr, uint32_t texaddr, int nweights, const pes6_ge_mesh **mesh) {
    (void)texaddr;
    if (nweights < 1) return 0;
    static float rig[RIG_FLOATS];
    static uint32_t rig_h, rig_ver;
    static int rig_ok;
    static range cr;
    static uint32_t cr_ver;
    static int cr_ok;
    static uint32_t cmodel_block, cmodel_ver;
    static int cmodel = -1, cmodel_ok;
    static uint32_t cbits_rh, cbits_wv, cbits_vv;
    static uint64_t cbits;
    static int cbits_ok;
    static struct { uint32_t hash, epoch, seq; } drawn[DRAWN];
    static unsigned pieces, nomodel, novis, misses;
    static uint64_t spent;
    static uint32_t target, epoch = 1, seq;
    /* El cuadro, visto desde la GE: cambia el buffer en el que se dibuja. Además una pieza solo se da
     * por dibujada entre primitivas cercanas (las de un nodo de un jugador van seguidas). */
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
            fprintf(stderr, "[ps2body] poses guardadas por cuadro: hasta %u (caben %d)\n", peak, RIGS);
        if (pieces || nomodel || novis || misses)
            fprintf(stderr, "[ps2body] 10 s: %u nodos PS2; primitivas del juego: %u sin modelo, %u sin piezas, %u sin pose; %u ms en huesos\n",
                    pieces, nomodel, novis, misses, (unsigned)(spent / 1000000));
        pieces = nomodel = novis = misses = 0;
        spent = 0;
        last_log = now;
    }
    range r;
    int model = -1;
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
    if (r.cat < 64 && (KEEP_GAME >> r.cat & 1)) {
        /* Piezas rigidas de manos/guante (cats 1, 2, 53). Con las manos deformables del juego
         * encendidas (defecto) se omiten aqui y se quitan tambien de bits mas abajo: antes se
         * dibujaban las deformables encima de estas rigidas. Con PES6_GAME_HANDS=1 se dejan
         * pasar para que las dibuje el juego. */
        if (!hands_on()) return 0;
        *mesh = NULL;
        return 1;
    }
    const uint32_t bv = atomic_load_explicit(&g_ver_block, memory_order_acquire);
    if (!(cmodel_ok && cmodel_block == r.block && cmodel_ver == bv))
        lookup_model(r.block, &cmodel, &cmodel_ver), cmodel_block = r.block, cmodel_ok = 1;
    model = cmodel;
    if (model < 0) { nomodel++; return 0; }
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
        lookup_bits(rig_h, &cbits, &cbits_wv, &cbits_vv);
        cbits_rh = rig_h;
        cbits_ok = 1;
    }
    bits = cbits;
    const pes6_vif_model *m = model >= 0 ? pes6_vif_model_get(model, NULL) : NULL;
    if (!m) { nomodel++; return 0; }
    if (!bits) { novis++; return 0; }
    bits &= ~KEEP_GAME;                  /* las manos las pone el modelo del juego (deformables o fijas) */
    int any = 0;
    for (int i = 0; i < m->nchunks && !any; i++) any = selected(&m->chunks[i], r.node, bits);
    if (!any) return 0;                  /* nodo que PS2 no tiene: se queda el del juego */
    /* Cada primitiva del juego lleva su propio material (el color de muñequeras, polainas, cintas...): se
     * sustituye solo por las piezas PS2 de su categoría. Las piezas que el bloque de PSP no tiene (el puño
     * del guante, 53) van con la primitiva de la categoría 1, y el resto con la primera visible. */
    static int split = -1;
    if (split < 0) split = getenv("PES6_BODY_ONE_MESH") == NULL;
    if (split && r.cat >= 0 && r.cat < 64) {
        static uint32_t pc_block, pc_node, pc_ver;
        static uint64_t pc_cats;
        if (pc_ver != cr_ver || pc_block != r.block || pc_node != (uint32_t)r.node) {
            pc_cats = psp_cats(r.block, r.node);
            pc_block = r.block; pc_node = (uint32_t)r.node; pc_ver = cr_ver;
        }
        const uint64_t psp = pc_cats;
        /* accesorios sueltos (muñequeras, polainas, cintas): cada uno con su material; el resto del cuerpo
         * (hombros, brazos, puño 53...) sale entero con la primera primitiva que llegue */
        const uint64_t acc = (1ull << 8) | (1ull << 9) | (1ull << 16) | (1ull << 24) | (1ull << 25) |
                             (1ull << 27) | (1ull << 28) | (1ull << 45) | (1ull << 46) | (1ull << 47) | (1ull << 48);
        const uint64_t mine = (acc >> r.cat & 1) ? bits & (1ull << r.cat) : bits & ~(acc & psp);
        if (!mine) { *mesh = NULL; return 1; }          /* su pieza PS2 la dibuja otra primitiva */
        bits = mine;
    }
    const uint32_t key = fnv(fnv(rig_h, &r.node, sizeof r.node), &bits, sizeof bits);
    *mesh = NULL;
    unsigned slot = key & (DRAWN - 1);
    for (int i = 0; i < 16 && drawn[slot].epoch == epoch; i++, slot = (slot + 1) & (DRAWN - 1))
        if (drawn[slot].hash == key) {
            if (seq - drawn[slot].seq > SAME_DRAW) break;          /* otro cuadro en el mismo buffer */
            drawn[slot].seq = seq;
            return 1;
        }
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    const prep *p = prepare(model, m, r.node, bits);
    if (!p->nt) return 0;
    static pes6_ge_batch batch[BATCHES];
    for (uint32_t b = 0; b < p->nbatch; b++) {
        batch[b].first = p->t[b].first;
        batch[b].count = p->t[b].count;
        for (int k = 0; k < 8; k++) bone_matrix(batch[b].bone + k * 12, m, rig, k < p->t[b].n ? p->t[b].id[k] : 0);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    spent += (uint64_t)((t1.tv_sec - t0.tv_sec) * 1000000000ll + (t1.tv_nsec - t0.tv_nsec));
    drawn[slot].hash = key;
    drawn[slot].epoch = epoch;
    drawn[slot].seq = seq;
    static pes6_ge_mesh out;
    out.v = p->v;
    out.nv = p->nv;
    out.idx = p->idx;
    out.nt = p->nt;
    out.wt = p->wt;
    out.batch = batch;
    out.nbatch = p->nbatch;
    out.uid = p->serial;
    out.scale = 1.0f;                /* los huesos llevan al mundo; textura y UV del juego */
    out.game_uv = 1;
    *mesh = &out;
    pieces++;
    return 1;
}

/* Manos deformables (docs/48): PS2 enciende las dos banderas de dibujo de las manos en el estado cercano
 * (+28 y +56 de la lista de registros del objeto); la PSP las deja a 0 y usa mallas fijas. Igual que el
 * parche V4 de pes6-kitserver: jugador de campo o portero con guantes (entidad[12] | entidad[510]). */
static void state_near_hook(void) {
    const uint32_t ent = psp_cpu.r[4];
    psp_orig_player_state_near();
    if (!hands_on()) return;
    const uint32_t obj = psp_read32(ent + 16), regs = obj ? psp_read32(obj + 24) : 0;
    if (!regs) return;
    const uint32_t on = (psp_read32(ent + 12) | psp_read8(ent + 510)) != 0;
    psp_write32(regs + 28, on);
    psp_write32(regs + 56, on);
}

/* Con la mano deformable encendida se ocultan las mallas fijas 41-50 y, en el portero con guantes, el guante
 * estático (categoría 1) en el nivel cercano (entrada 1: máscara 0x20011100) si no hay cuerpo PS2: con él esa
 * primitiva es la que hace salir el puño del guante (53) en body_chunk_draw y el propio gancho la omite. */
static void hand_select_hook(void) {
    const uint32_t ent = psp_cpu.r[4];
    psp_orig_hand_select();
    if (!hands_on()) return;
    const uint32_t obj = psp_read32(ent + 16), regs = obj ? psp_read32(obj + 24) : 0;
    if (!regs || !psp_read32(regs + 28)) return;
    const uint32_t save[4] = { psp_cpu.r[4], psp_cpu.r[5], psp_cpu.r[6], psp_cpu.r[31] };
    for (uint32_t c = 41; c < 51; c++) {
        psp_cpu.r[4] = obj; psp_cpu.r[5] = c; psp_cpu.r[6] = 0x20000000u;
        psp_func_08827324();
    }
    if (psp_read32(ent + 12) == 0 && !on()) {      /* con cuerpo PS2 el guante estático dispara el puño (cat. 53) y no se dibuja */
        psp_cpu.r[4] = obj; psp_cpu.r[5] = 1; psp_cpu.r[6] = 0x20011100u;
        psp_func_08827324();
    }
    psp_cpu.r[4] = save[0]; psp_cpu.r[5] = save[1]; psp_cpu.r[6] = save[2]; psp_cpu.r[31] = save[3];
}

void pes6_ps2body_init(void) {
    if (!on()) return;
    pes6_ge_set_body(hook);
    psp_hook_body_chunk_draw = chunk_hook;
    psp_hook_player_parts = parts_hook;
    psp_hook_player_state_near = state_near_hook;
    psp_hook_hand_select = hand_select_hook;
    fprintf(stderr, "[ps2body] cuerpos PS2 enteros: modelo del kit, piezas de PS2, textura del juego\n");
}
