#include "ps2tree.h"
#include "smallio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t x0, x1, w0, w1, first; } node_t;
typedef struct { uint8_t cur, last, used; } state_t;
typedef struct { uint32_t ix, d0, d1, d2; } desc_t;  /* un descriptor de clip que no es el corriente, sin su id: [banderas, 0x64C8x, parámetro] */
#define DESC_D0 0x1Du                                /* el descriptor corriente: 6 725 de 6 769 en español; no se guarda */
#define DESC_D1 0x64C80u

#define MAX_PRIO 8
static uint32_t g_nroots, g_nnodes, g_nitems;
static uint32_t *g_roots, *g_items;
static node_t *g_nodes;
static desc_t *g_desc;                           /* solo los descriptores no corrientes, por orden de elemento; vacío en un archivo de la versión 1 */
static uint32_t g_ndesc;
typedef struct { uint16_t name, form[3]; } names_t;  /* P2C3: la tabla del 0_text.afs del PS2 (FUN_00334500): [nombre, "y", "ahí está", "a gritos"] */
static names_t *g_names;
static uint32_t g_nnames;
static state_t *g_st;
static uint64_t g_rng = 0x9E3779B97F4A7C15ull;
static int (*g_special)(uint32_t);
static int (*g_slot)(int, int, int, int);
static int g_prio_roots[MAX_PRIO], g_nprio;
static int g_prio_on;                            /* iGpffffabbc: el evento que se juega es de la lista prioritaria */
static int g_cur_leaf = -1;                      /* psGpffffabb4: la hoja que habló por último en un evento prioritario */
/* FUN_003324b0 rechaza un clip igual al último que entró en la cola (la entrada anterior a la cabeza del anillo 0x5F0980, que no se borra al vaciarse):
 * el mismo clip no se dice dos veces seguidas, aunque lo pidan dos eventos distintos. Las órdenes de cortar no se rechazan, pero pasan a ser "la última". */
static int g_last_put = -1;

void p2_seed(uint64_t s) { g_rng = s ? s : 0x9E3779B97F4A7C15ull; }
void p2_set_special(int (*fn)(uint32_t id)) { g_special = fn; }
void p2_set_slot(int (*fn)(int, int, int, int)) { g_slot = fn; }
void p2_set_priority_roots(const int *roots, int n) {
    g_nprio = 0;
    for (int i = 0; roots && i < n && i < MAX_PRIO; i++) g_prio_roots[g_nprio++] = roots[i];
}
int p2_loaded(void) { return g_nnodes != 0; }
int p2_roots(void) { return (int)g_nroots; }

static int rnd(int n) {                         /* FUN_0032e980: 0 si n == 0 */
    uint64_t z = (g_rng += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return n > 0 ? (int)((z >> 33) % (uint64_t)n) : 0;
}
static int roll(int percent) { return rnd(100) < percent; }       /* FUN_0032e8d0 */
static int g_force_prob;                                           /* 1: las probabilidades de los nodos valen 100 % (ver p2_force_prob) */
void p2_force_prob(int on) { g_force_prob = on; }

void p2_ctx_clear(p2_ctx *c, int level, int busy) {
    memset(c, 0, sizeof *c);
    c->level = level; c->busy = busy;
    c->side = c->view = -1;                      /* FUN_00313a80 los deja en 0xFF */
}
void p2_ctx_team(p2_ctx *c, int team, int human) {   /* FUN_00313a20 */
    c->side = team;
    c->view = human == 1 ? 0 : human == 2 ? 1 : -1;
}
void p2_ctx_set(p2_ctx *c, int bit, int on) {
    if (bit < 0 || bit >= P2_CTX_BITS) return;
    if (on) c->bits[bit >> 5] |= 1u << (bit & 31);
    else c->bits[bit >> 5] &= ~(1u << (bit & 31));
}
static int ctx_test(const p2_ctx *c, int bit) {                   /* FUN_00313af0 */
    if (bit == P2_ALWAYS) return 1;
    return bit >= 0 && bit < P2_CTX_BITS && (c->bits[bit >> 5] >> (bit & 31) & 1u);
}

void p2_free(void) {
    free(g_roots); free(g_items); free(g_nodes); free(g_st); free(g_desc); free(g_names);
    g_roots = g_items = NULL; g_nodes = NULL; g_st = NULL; g_desc = NULL; g_names = NULL;
    g_nroots = g_nnodes = g_nitems = g_ndesc = g_nnames = 0;
    g_cur_leaf = -1; g_prio_on = 0;
}

int p2_load(const char *path) {
    p2_free();
    FILE *f = pes6_fopen(path, "rb", 4096);
    if (!f) return -1;
    char magic[4];
    uint32_t h[3];
    if (fread(magic, 1, 4, f) != 4 || (memcmp(magic, "P2C1", 4) && memcmp(magic, "P2C2", 4) && memcmp(magic, "P2C3", 4)) || fread(h, 4, 3, f) != 3 ||
        !h[0] || h[0] > 4096 || !h[1] || h[1] > 200000 || h[2] > 400000) { fclose(f); return -1; }
    const int v2 = magic[3] >= '2';                  /* P2C2: detrás de los elementos, n y n registros [elemento, d0, d1, d2] */
    const int v3 = magic[3] == '3';                  /* P2C3: además, n y n registros de 4 u16 [nombre, "y", "ahí está", "a gritos"] (0xFFFF = sin esa forma), por nombre */
    g_nroots = h[0]; g_nnodes = h[1]; g_nitems = h[2];
    g_roots = malloc(4 * (size_t)g_nroots);
    g_nodes = malloc(sizeof(node_t) * (size_t)g_nnodes);
    g_items = malloc(4 * (size_t)(g_nitems ? g_nitems : 1));
    g_st = calloc(g_nnodes, sizeof(state_t));
    int ok = g_roots && g_nodes && g_items && g_st &&
             fread(g_roots, 4, g_nroots, f) == g_nroots && fread(g_nodes, sizeof(node_t), g_nnodes, f) == g_nnodes &&
             (!g_nitems || fread(g_items, 4, g_nitems, f) == g_nitems);
    if (ok && v2) {
        uint32_t nd = 0;
        ok = fread(&nd, 4, 1, f) == 1 && nd <= g_nitems;
        if (ok && nd) {
            g_desc = malloc(sizeof(desc_t) * (size_t)nd);
            ok = g_desc && fread(g_desc, sizeof(desc_t), nd, f) == nd;
            g_ndesc = ok ? nd : 0;
            for (uint32_t i = 0; ok && i < nd; i++)
                if (g_desc[i].ix >= g_nitems || (i && g_desc[i].ix <= g_desc[i - 1].ix)) ok = 0;
        }
    }
    if (ok && v3) {
        uint32_t nn = 0;
        ok = fread(&nn, 4, 1, f) == 1 && nn <= 8192;
        if (ok && nn) {
            g_names = malloc(sizeof(names_t) * (size_t)nn);
            ok = g_names && fread(g_names, sizeof(names_t), nn, f) == nn;
            g_nnames = ok ? nn : 0;
            for (uint32_t i = 1; ok && i < nn; i++) if (g_names[i].name <= g_names[i - 1].name) ok = 0;
        }
    }
    fclose(f);
    for (uint32_t i = 0; ok && i < g_nnodes; i++) {                 /* a prueba de archivos dañados */
        const node_t *n = &g_nodes[i];
        const uint32_t cnt = n->w1 >> 24;
        if ((uint64_t)n->first + cnt > g_nitems) ok = 0;
        if ((n->w0 >> 23 & 3) == 2)
            for (uint32_t k = 0; ok && k < cnt; k++)
                if (g_items[n->first + k] >= g_nnodes) ok = 0;
    }
    for (uint32_t i = 0; ok && i < g_nroots; i++) if (g_roots[i] != 0xFFFFFFFFu && g_roots[i] >= g_nnodes) ok = 0;
    if (!ok) { p2_free(); return -1; }
    p2_reset();
    return 0;
}

/* El estado de los nodos como viene en el overlay: +0xC (cur) y +0xD (last) son los dos bytes bajos de w1, que el archivo trae en 0xFF y 0
 * (las hojas de modo 8, que arrancan en 0 y 0); "usado" empieza apagado. El PS2 recarga el overlay en cada partido; el plugin llama a
 * esto al empezar uno. */
void p2_reset(void) {
    for (uint32_t i = 0; i < g_nnodes; i++) {
        g_st[i].cur = (uint8_t)(g_nodes[i].w1 & 0xFF);
        g_st[i].last = (uint8_t)(g_nodes[i].w1 >> 8 & 0xFF);
        g_st[i].used = 0;
    }
    g_cur_leaf = -1;
    g_last_put = -1;                                               /* FUN_00332F70 borra la cola al empezar */
}
void p2_queue_forget(void) { g_last_put = -1; }

/* ---- el nodo ---- */
#define KIND(n)  ((int)(((n)->w0 >> 23) & 3))        /* 1 hoja, 2 rama */
#define MODE(n)  ((int)(((n)->w0 >> 5) & 0xF))
#define COUNT(n) ((int)((n)->w1 >> 24))
#define PROB(n)  ((int)(((n)->w1 >> 16) & 0xFF))
#define COND(n)  ((int)(((n)->w0 & 0x7FFFFFu) >> 10))
#define TOP(n)   ((int)((n)->w0 >> 24))

static int can_speak(int idx, const p2_ctx *c) {   /* FUN_003325a0 */
    const node_t *n = &g_nodes[idx];
    if (g_st[idx].used) return 0;                                  /* ya dijo todo lo que tenía (modos 8 y 9): bit 1 del byte alto */
    if (!(n->w0 & 3)) return 0;                                    /* bit 0 con el ajuste 0 de DAT_00591bce, bit 1 con el 1; casi todos traen los dos */
    int lvl;
    switch (c->level) {                                            /* bits 2, 3 y 4 del byte alto: niveles 1, 2 y 3 */
    case 3: lvl = (TOP(n) & 0x1F) >> 4; break;
    case 2: lvl = (TOP(n) & 0x0F) >> 3; break;
    case 1: lvl = (TOP(n) & 0x07) >> 2; break;
    default: lvl = 0;
    }
    if (!lvl) return 0;
    if (!g_force_prob && !roll(PROB(n))) return 0;                 /* probabilidad (0 % no habla nunca) */
    if (!ctx_test(c, COND(n))) return 0;                           /* la condición del evento */
    if (((TOP(n) & 0x7F) >> 5) == 1 && c->side != -1 &&            /* nodo de "solo el equipo del humano" (bit 5 del byte alto, sin el 6) */
        c->view != -1 && c->side != c->view) return 0;
    if (!(n->w0 >> 9 & 1) && c->busy) return 0;                    /* solo habla encima de otro lo interrumpible */
    return 1;
}

typedef struct { p2_line *out; int n, max; } sink_t;

static int put(sink_t *s, int clip, unsigned delay) {              /* FUN_003324b0: una entrada en la cola de voz */
    if (s->n >= s->max) return 0;
    if (clip >= 0 && clip == g_last_put) return 0;
    g_last_put = clip;
    s->out[s->n].clip = clip;
    s->out[s->n].delay_ms = delay;
    s->n++;
    return 1;
}

/* El hueco B de un descriptor: el id del clip. Clase 0 (ptid 2) = un clip del banco; 1 = el nombre de un jugador (lo resuelve el anfitrión);
 * 2 y 3 = las órdenes de cortar la voz (0xBCBCBCBC y 0xDEDEDEDE en FUN_00331bf0, clases 0xD y 0xE de la cola de sonido); el resto, el anfitrión. */
static int slot_b(uint32_t id) {
    switch (id >> 24) {
    case 0: return (id >> 16) == 2 ? (int)(id & 0xFFFF) : g_special ? g_special(id) : -1;
    case 2: return P2_CUT_HARD;
    case 3: return P2_CUT_SOFT;
    default: return g_special ? g_special(id) : -1;
    }
}

static const desc_t *find_desc(uint32_t ix) {
    uint32_t lo = 0, hi = g_ndesc;
    while (lo < hi) {
        const uint32_t m = (lo + hi) / 2;
        if (g_desc[m].ix < ix) lo = m + 1; else hi = m;
    }
    return lo < g_ndesc && g_desc[lo].ix == ix ? &g_desc[lo] : NULL;
}

/* FUN_00331bf0 (modo 1 del descriptor, el único que trae el español): [A] + B + [C]. A y C son huecos opcionales (un nombre antes o después
 * del clip); B es el clip. La espera de la hoja (x0) cuenta antes del primero que suene; en las secuencias (modos 2 y 10) solo antes del
 * primer elemento. El parámetro del descriptor (d2) suma su parte baja a B y su parte alta a C. */
static int say(int leaf, uint32_t ix, sink_t *s) {
    const node_t *n = &g_nodes[leaf];
    if (g_prio_on && g_cur_leaf == leaf) return 0;                 /* psGpffffabb4: esta hoja acaba de hablar en un evento prioritario */
    const uint32_t id = g_items[ix];
    const desc_t *d = find_desc(ix);                               /* NULL = el descriptor corriente (solo el clip) */
    if (d && (!(d->d0 & 4) || !(d->d0 & 8))) return 0;             /* los bits 2 y 3 del descriptor deben estar encendidos */
    unsigned base = 0;
    {
        const int mode = MODE(n);
        if (!((mode == 10 || mode == 2) && g_st[leaf].cur != 0)) base = (n->x0 & 0xFFFFu) + (unsigned)rnd((int)(n->x0 >> 16));
    }
    int a = -1, c = -1;
    const int b = slot_b(id);
    int prob1 = 100, prob2 = 100;
    if (d) {
        const int side = (int)(d->d0 & 3);
        const int ac = (int)((d->d0 & 0x3FFu) >> 6), cc = (int)((d->d0 >> 23) & 0xF);
        if (ac && g_slot) a = g_slot(ac, side, (int)((d->d0 >> 10) & 0x1F), (int)((d->d0 & 0xFFFFFu) >> 15));
        if (cc && g_slot) c = g_slot(cc, side, (int)(d->d0 >> 27), (int)(d->d1 & 0x1F));
        prob1 = (int)((d->d1 & 0xFFFu) >> 5);
        prob2 = (int)((d->d1 & 0x7FFFFu) >> 12);
    }
    int res = 0, a_said = 0;
    if (a >= 0 && roll(prob1)) { res |= a_said = put(s, a, base); }
    if (b != -1) {
        const unsigned delay = (d ? d->d2 & 0xFFFFu : 0) + (a_said ? 0 : base);
        if (a < 0 && prob1 != 100) { if (roll(prob1)) res |= put(s, b, delay); }
        else res |= put(s, b, delay);
    }
    if (c >= 0 && roll(prob2)) res |= put(s, c, d ? d->d2 >> 16 : 0);
    if (res && g_prio_on) g_cur_leaf = leaf;                       /* bGpffffabb0 aparte, psGpffffabb4 = esta hoja */
    return res;
}

static int play(int idx, const p2_ctx *c, sink_t *s);

static int play_leaf(int idx, const node_t *n, sink_t *s) {
    const int cnt = COUNT(n), mode = MODE(n);
    state_t *st = &g_st[idx];
    const uint32_t first = n->first;
    int res = 0, i = 0;
    if (!cnt) return 0;
    switch (mode) {
    case 7:                                                        /* al azar; si no sale, el siguiente en orden */
        for (;;) {
            if (i < cnt) res = say(idx, first + (uint32_t)rnd(cnt), s);
            else { i = 0; res = say(idx, first + st->cur % cnt, s); st->cur = (uint8_t)((st->cur + 1) % cnt); }
            i++;
            if (res) return res;
            if (cnt <= i) return 0;
        }
    case 1: case 5:                                                /* al azar sin repetir el último */
        for (;;) {
            do st->cur = (uint8_t)rnd(cnt); while (st->last == st->cur && cnt != 1);
            if (cnt <= i) st->cur = (uint8_t)((st->cur + 1) % cnt);
            res = say(idx, first + st->cur, s);
            i++;
            if (cnt <= i || res) { st->last = st->cur; return res; }
        }
    case 8: {                                                      /* en orden, una vuelta; luego se agota */
        if (st->used) return 0;
        unsigned b = st->cur % cnt;
        for (;;) {
            res = say(idx, first + b, s);
            i++;
            st->cur = (uint8_t)((st->cur + 1) % cnt);
            if (cnt <= i || res) break;
            b = st->cur;
        }
        if (st->cur == st->last) st->used = 1;                     /* de vuelta al punto de partida (+0xC == +0xD) */
        return res;
    }
    case 9:                                                        /* al azar una vez; luego se agota */
        if (st->used) return 0;
        do { st->cur = (uint8_t)rnd(cnt); res = say(idx, first + st->cur, s); i++; } while (!res && i < cnt);
        st->used = 1;
        return res;
    case 10: case 2:                                               /* todos, en orden; si uno falla, se corta */
        st->cur = 0;
        for (;;) {
            res = say(idx, first + (uint32_t)i, s);
            i++;
            if (cnt <= i) return res;
            if (!res) return 0;
            st->cur = (uint8_t)i;
        }
    default:
        return 0;
    }
}

static int play_branch(int idx, const node_t *n, const p2_ctx *c, sink_t *s) {
    const int cnt = COUNT(n), mode = MODE(n);
    state_t *st = &g_st[idx];
    const uint32_t *it = &g_items[n->first];
    int res = 0, i;
    if (!cnt) return 0;
    switch (mode) {
    case 6: {                                                      /* uno de los hijos que puedan hablar */
        uint8_t ok[256];
        int k = 0;
        for (i = 0; i < cnt && k < 256; i++) if (can_speak((int)it[i], c)) ok[k++] = (uint8_t)i;
        if (!k) return 0;
        return play((int)it[ok[rnd(k)]], c, s);
    }
    case 5:
        for (i = 0;;) {
            do st->cur = (uint8_t)rnd(cnt); while (st->last == st->cur && cnt != 1);
            res = play((int)it[st->cur], c, s);
            i++;
            st->last = st->cur;
            if (cnt <= i || res) return res;
        }
    case 4:                                                        /* el primero que pueda hablar y diga algo */
        for (i = 0; i < cnt; i++)
            if (can_speak((int)it[i], c) && (res = play((int)it[i], c, s))) return res;
        return res;
    case 7:
        return play((int)it[rnd(cnt)], c, s);
    case 10:                                                       /* en orden hasta que uno calle */
        for (i = 0;;) {
            res = play((int)it[i], c, s);
            i++;
            if (cnt <= i || !res) break;
        }
        return i < 2 ? res : 1;
    case 2:                                                        /* todos */
        for (i = 0; i < cnt; i++) res |= play((int)it[i], c, s);
        return res;
    case 9:
        if (st->used) return 0;
        i = 0;
        do {
            if (cnt > 1) do st->cur = (uint8_t)rnd(cnt); while (st->last == st->cur);   /* el PS2 se colgaría con un solo hijo: no existe en los datos */
            else st->cur = 0;
            st->last = st->cur;
            res = play((int)it[st->cur], c, s);
            i++;
        } while (!res && i < cnt);
        if (!res) return 0;
        st->used = 1;
        return res;
    default:
        return 0;
    }
}

static int play(int idx, const p2_ctx *c, sink_t *s) {            /* FUN_003327b0 */
    if (idx < 0 || (uint32_t)idx >= g_nnodes) return 0;
    const node_t *n = &g_nodes[idx];
    if (!can_speak(idx, c)) return 0;
    switch (KIND(n)) {
    case 1: return play_leaf(idx, n, s);
    case 2: return play_branch(idx, n, c, s);
    default: return 0;
    }
}

int p2_play_node(int node, const p2_ctx *ctx, p2_line *out, int max) {
    sink_t s = { out, 0, max };
    if (!g_nnodes) return 0;
    g_prio_on = 0;
    play(node, ctx, &s);
    return s.n;
}

int p2_play(int root, const p2_ctx *ctx, p2_line *out, int max) {
    if (root < 0 || (uint32_t)root >= g_nroots || g_roots[root] == 0xFFFFFFFFu) return 0;
    sink_t s = { out, 0, max };
    g_prio_on = 0;                                                  /* iGpffffabbc: ¿es un evento de la lista 0x3E1820? */
    for (int i = 0; i < g_nprio; i++) if (g_prio_roots[i] == root) g_prio_on = 1;
    const int res = play((int)g_roots[root], ctx, &s);              /* FUN_00333440 -> FUN_003327b0 */
    if (res && !g_prio_on) g_cur_leaf = -1;                         /* un evento normal que habla borra la hoja "actual" */
    g_prio_on = 0;
    return s.n;
}

int p2_find_leaf(int clip) {
    for (uint32_t i = 0; i < g_nnodes; i++) {
        const node_t *n = &g_nodes[i];
        if (KIND(n) == 1 && COUNT(n) && g_items[n->first] == (0x20000u | (uint32_t)clip)) return (int)i;
    }
    return -1;
}

/* Reúne los bits de condición distintos que usa el árbol de una raíz (sin el 0 ni el "siempre"). */
static void collect_bits(int node, int depth, int *bits, int *n, int max, uint8_t *seen) {
    if (depth > 24 || node < 0 || (uint32_t)node >= g_nnodes) return;
    const node_t *nd = &g_nodes[node];
    const int b = (int)((nd->w0 & 0x7FFFFFu) >> 10);
    if (b > 0 && b < P2_CTX_BITS && !seen[b]) {
        seen[b] = 1;
        if (*n < max) bits[(*n)++] = b;
    }
    if (KIND(nd) == 2) {
        const uint32_t *it = &g_items[nd->first];
        for (int i = 0; i < COUNT(nd); i++) collect_bits((int)it[i], depth + 1, bits, n, max, seen);
    }
}

int p2_root_bits(int root, int *bits, int max) {
    uint8_t seen[P2_CTX_BITS];
    int n = 0;
    memset(seen, 0, sizeof seen);
    if (root < 0 || (uint32_t)root >= g_nroots || g_roots[root] == 0xFFFFFFFFu) return 0;
    collect_bits((int)g_roots[root], 0, bits, &n, max, seen);
    return n;
}

int p2_child(int root, int k) {
    if (root < 0 || (uint32_t)root >= g_nroots || g_roots[root] == 0xFFFFFFFFu) return -1;
    const node_t *n = &g_nodes[g_roots[root]];
    if (KIND(n) != 2 || k < 0 || k >= COUNT(n)) return -1;
    return (int)g_items[n->first + (uint32_t)k];
}

int p2_nodes(void) { return (int)g_nnodes; }
int p2_items(void) { return (int)g_nitems; }
int p2_node_raw(int node, uint32_t out[5]) {
    if (node < 0 || (uint32_t)node >= g_nnodes) return 0;
    out[0] = g_nodes[node].x0; out[1] = g_nodes[node].x1; out[2] = g_nodes[node].w0; out[3] = g_nodes[node].w1; out[4] = g_nodes[node].first;
    return 1;
}
int p2_item_raw(int item, uint32_t *id, uint32_t desc[3]) {
    if (item < 0 || (uint32_t)item >= g_nitems) return 0;
    *id = g_items[item];
    desc[0] = desc[1] = desc[2] = 0;
    if (!g_nitems) return 0;
    const desc_t *d = find_desc((uint32_t)item);
    if (d) { desc[0] = d->d0; desc[1] = d->d1; desc[2] = d->d2; }
    else { desc[0] = DESC_D0; desc[1] = DESC_D1; }
    return 2;
}
int p2_root_node(int root) { return root >= 0 && (uint32_t)root < g_nroots && g_roots[root] != 0xFFFFFFFFu ? (int)g_roots[root] : -1; }

int p2_has_names(void) { return g_names != NULL; }
int p2_name_form(int name, int form) {
    if (!g_names || form < 0 || form > 2 || name < 0 || name > 0xFFFF) return -1;
    uint32_t lo = 0, hi = g_nnames;
    while (lo < hi) {
        const uint32_t m = (lo + hi) / 2;
        if (g_names[m].name < (uint16_t)name) lo = m + 1; else hi = m;
    }
    if (lo >= g_nnames || g_names[lo].name != (uint16_t)name) return -1;
    return g_names[lo].form[form] == 0xFFFFu ? -1 : (int)g_names[lo].form[form];
}

int p2_has_root(int root) { return root >= 0 && (uint32_t)root < g_nroots && g_roots[root] != 0xFFFFFFFFu; }
