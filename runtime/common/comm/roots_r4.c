/* Raíces 61 a 65, 68, 69 y 75 a 77 del guion del PS2. Ver roots_r4.h y docs/raices/R4.md.
 *
 * Cada función r4_bits_* repite una función emisora del PES 6 de PS2 (SLES_543.62) con los campos del PS2 cambiados por
 * los de la PSP que hacen lo mismo; el número de bit es el que lee el árbol, así que no se cambia nada. */
#include "roots_r4.h"

#include <math.h>
#include <string.h>

#include "log.h"
#include "pes6.h"

/* La tabla de 0x3B7AC0 del PS2 (6 zonas x 6 códigos de parada): 1 cuando el portero se tiró al lado contrario del tiro. */
static const uint8_t k_wrong_side[6][6] = {
    { 0, 0, 1, 0, 0, 1 }, { 0, 0, 0, 0, 0, 0 }, { 1, 0, 0, 1, 0, 0 },
    { 0, 0, 1, 0, 0, 1 }, { 0, 0, 0, 0, 0, 0 }, { 1, 0, 0, 1, 0, 0 } };

#define POST_Z 889.0f                 /* el mismo corte que usa el PS2 (FUN_00357650) y el director: fuera de 889 es poste, dentro larguero */

static void bit(p2_ctx *c, int n, int on) { p2_ctx_set(c, n, on ? 1 : 0); }

/* ---------------------------------------------------------------- lógica pura */

/* PS2 FUN_009E62D0, PSP FUN_08E01F20: ¿está decidida la tanda con estos goles tras `n` penaltis? */
int r4_so_decided(int a, int b, int n) {
    int d;
    if (n == 5) goto l5;
    if (n == 6) goto l6;
    if (n == 7) goto l7;
    if (n == 8) { if (a < b) return 1; goto l7; }
    if (n < 5) return 0;
    return (n & 1) == 1 && a != b;
l7: d = a - b; if (d < 0) d = -d;
    if (d > 1) return 1;
l6: if (b - a > 1) return 1;
l5: d = a - b; if (d < 0) d = -d;
    return d > 2;
}

/* PS2 FUN_00357650/FUN_00357180: el código de la parada del portero reducido a 0..5 (cualquier otro vale 1). */
int r4_dive_index(uint8_t code) {
    switch (code) {
    case 0x40: return 4;
    case 0x10: return 1;
    case 0x20: return 2;
    case 0x80: return 0;
    case 0x60: return 5;
    case 0xC0: return 3;
    default: return 1;
    }
}

/* PS2 FUN_00334030: la situación de un equipo por la diferencia de goles. */
int r4_class_from_diff(int diff) {
    if (diff >= 10) return 0x1A;
    if (diff <= -10) return 1;
    if (diff == 0) return 0xD;
    return diff > 0 ? 0xF + diff : 0xB + diff;
}

/* PS2 FUN_0033FF70: tras una tanda, el que gana la tanda queda en 0xE y el que pierde en 0xC. */
int r4_result_class(const r4_result_t *r, int side) {
    if (r->so) {
        const int side0_wins = r->pens[1] < r->pens[0];
        return (side == 0) == side0_wins ? 0xE : 0xC;
    }
    return r4_class_from_diff(r->goals[side] - r->goals[side ^ 1]);
}

int r4_kick_category(const r4_kick_t *k) {
    if (k->result == 1) return 3;
    return k->keeper_touched ? 1 : 2;
}

void r4_bits_61(p2_ctx *c) { bit(c, 0, 1); }     /* FUN_003581F0 llama al guion sin contexto */

/* FUN_00358000 (evento 64): bit 0 = penalti especial; 1, 2, 4 = primero o siguientes. Sin los datos de la competición no hay bit 3. */
void r4_bits_62(p2_ctx *c, const r4_kick_t *k) {
    bit(c, 0, k->special == 1);
    bit(c, 1, k->count == 0);
    bit(c, 2, k->count == 0);
    bit(c, 3, 0);
    bit(c, 4, k->count != 0);
}

/* FUN_00357CC0 (evento 65): quién tira y qué se juega. El capitán (8) y el especialista (10) salen del registro y la ficha del que tira (auditoría A5). */
void r4_bits_63(p2_ctx *c, const r4_kick_t *k, int coin, int *score_decides, int *miss_decides) {
    const int par = k->count & 1;
    const int mine = k->goals[par], other = k->goals[par ^ 1];
    const int round = (k->count >> 1) + 1;
    const int sd = r4_so_decided(par == 0 ? k->goals[0] + 1 : k->goals[0], par == 1 ? k->goals[1] + 1 : k->goals[1], k->count);
    const int md = r4_so_decided(k->goals[0], k->goals[1], k->count);
    if (score_decides) *score_decides = sd;
    if (miss_decides) *miss_decides = md;
    bit(c, 1, k->count == 0);
    bit(c, 2, sd);
    bit(c, 3, par == coin);
    bit(c, 4, par == (coin ^ 1));
    bit(c, 5, md);
    bit(c, 6, mine - other == 1);
    bit(c, 7, mine - other == -2);
    bit(c, 8, k->captain);                                /* FUN_00311840: objeto del jugador +0x207 */
    bit(c, 9, k->kicker == 1 || k->kicker == 12);         /* FUN_0030E690: los porteros son los registros 1 y 12 */
    bit(c, 10, k->specialist);                            /* FUN_00311AD0: bit 7 del byte +0x76 de la ficha */
    bit(c, 11, round < 12);
    for (int i = 2; i <= 11; i++) bit(c, 10 + i, round == i);
}

/* FUN_00357650 (evento 66): cómo fue el penalti. */
void r4_bits_64(p2_ctx *c, const r4_kick_t *k, int miss_decides, int prev_cat) {
    const int cnt = k->count, z = k->zone, d = k->dive, r = k->result;
    const int dec = r4_so_decided(k->goals[0], k->goals[1], cnt);
    bit(c, 1, r == 1);
    bit(c, 2, dec);
    bit(c, 3, cnt <= 1);
    bit(c, 4, cnt == 0);
    bit(c, 5, k->goals[0] != 0 && cnt == 1);
    bit(c, 6, miss_decides);
    bit(c, 8, z == 5 || z == 2);
    bit(c, 9, z == 5 || z == 2);
    bit(c, 10, z == 5);
    bit(c, 11, z == 2);
    bit(c, 12, d == 5 || d == 2);
    bit(c, 14, z == 3 || z == 0);
    bit(c, 15, z == 3 || z == 0);
    bit(c, 16, z == 3);
    bit(c, 17, z == 0);
    bit(c, 18, d == 3 || d == 0);
    bit(c, 20, z == 4 || z == 1);
    bit(c, 21, z == 1);
    bit(c, 22, d == 4);
    bit(c, 23, z >= 0 && z < 6 && d >= 0 && d < 6 && k_wrong_side[z][d]);
    bit(c, 24, z == 1);
    bit(c, 26, r == 0);
    bit(c, 27, k->keeper_touched);
    bit(c, 28, prev_cat == 1);
    bit(c, 29, d == 1 || d == 4);
    bit(c, 31, !k->wood_post && !k->wood_bar && !k->keeper_touched);
    bit(c, 32, cnt < 2);
    bit(c, 33, cnt == 0);
    bit(c, 34, k->goals[0] == 0 && cnt == 1);
    bit(c, 35, z == 1);
    bit(c, 37, k->wood_post);
    bit(c, 38, k->wood_bar);
    bit(c, 39, dec);
    bit(c, 40, dec);
}

/* FUN_00357180 (evento 67): el comentario de Iñaki sobre el penalti; `category` es 3 gol, 1 parado, 2 fuera. */
void r4_bits_65(p2_ctx *c, const r4_kick_t *k, int score_decides, int category) {
    const int par = k->count & 1, z = k->zone, d = k->dive;
    const int g0 = k->goals[0], g1 = k->goals[1];
    bit(c, 1, k->count == 9);
    bit(c, 3, category == 3);
    bit(c, 4, category == 1);
    bit(c, 5, category == 3);
    bit(c, 6, z >= 0 && z < 6 && d >= 0 && d < 6 && k_wrong_side[z][d]);
    bit(c, 7, par == 1 && g1 - g0 == 2);
    bit(c, 10, par == 1 && g0 == g1);
    bit(c, 11, g0 == 3);
    bit(c, 14, g1 == 1);
    bit(c, 16, category == 1);
    bit(c, 17, d == 1 || d == 4);
    bit(c, 23, category == 2);
    bit(c, 24, score_decides);
    bit(c, 25, z != 1 && z != 4);
    bit(c, 27, z == 2 || z == 5);
    bit(c, 28, z == 0 || z == 3);
    bit(c, 30, z == 1);
    bit(c, 33, k->wood_post || k->wood_bar);
    bit(c, 34, k->wood_post);
}

/* FUN_00315570 (evento 77, raíz 68), solo lo que no pide el minuto ni la ficha del gol: 53 (único gol), 54/55 (el lado que comenta),
 * 56 (se pone por delante), 57 (empata), 59 (acorta). El 58 pide el minuto y el 66 y el 69 la forma del gol. */
void r4_bits_68(p2_ctx *c, int scorer, int goals_s, int goals_o, int coin) {
    const int cls = r4_class_from_diff(goals_s - goals_o);
    const int total = goals_s + goals_o;
    bit(c, 53, total == 1);
    bit(c, 54, scorer == coin);
    bit(c, 55, scorer == (coin ^ 1));
    bit(c, 56, (cls == 0xF || cls == 0x10) && total != 1);
    bit(c, 57, cls == 0xD);
    bit(c, 59, cls == 10 && coin == scorer);
}

/* FUN_0033D2F0 (raíz 75): 0 = no es entrenamiento; 10 = decidido por penaltis (flag 0x13 del PS2). El resto es de la competición. */
void r4_bits_75(p2_ctx *c, const r4_result_t *r) {
    bit(c, 0, 1);
    bit(c, 10, r->so);
}

/* FUN_0033C680 + FUN_0033C0D0 (raíz 76): el resultado desde el lado `side`. */
void r4_bits_76(p2_ctx *c, const r4_result_t *r, int side) {
    const int L = r4_result_class(r, side);
    const int g0 = r->goals[0], g1 = r->goals[1];
    bit(c, 0, 1);
    bit(c, 2, g0 < 11 && g1 < 11);
    bit(c, 6, L > 0xD);
    bit(c, 15, L < 0xD);
    bit(c, 16, L == 0xD);
    bit(c, 35, L == 0xD);
    bit(c, 44, g0 == g1 && g0 > 2);
    bit(c, 45, g0 == 0 && g1 == 0);
    bit(c, 47, L > 0xD);
    bit(c, 78, r->comeback == side);
    bit(c, 79, g0 + g1 == 1);
    bit(c, 80, L == 0x10);
    bit(c, 81, L > 0x11);
    bit(c, 82, r->so);
    bit(c, 83, 1);                                         /* "no es entrenamiento" (iVar4 != 0x12) */
    bit(c, 86, L < 0xD);
    bit(c, 113, r->comeback >= 0 && r->comeback == (side ^ 1));
    bit(c, 114, g0 + g1 == 1);
    bit(c, 115, L == 10);
    bit(c, 116, L < 9);
    bit(c, 117, L == 8);
    bit(c, 119, r->so);
    bit(c, 120, 1);
}

/* FUN_0033AEB0 y auxiliares (raíz 77): lo que se mide con marcador, tanda y hora. La clasificación, las rachas y los trofeos son de la competición. */
void r4_bits_77(p2_ctx *c, const r4_result_t *r, int side, int night) {
    const int L = r4_result_class(r, side);
    const int P = r4_class_from_diff(r->goals[side] - r->goals[side ^ 1]);
    const int g0 = r->goals[0], g1 = r->goals[1], total = g0 + g1;
    bit(c, 0, 1);
    bit(c, 225, L >= 0xD);
    bit(c, 226, r->goals[side ^ 1] == 0 && L > 0xD);
    bit(c, 243, L > 0xD);
    bit(c, 244, P < 0xD);
    bit(c, 248, L == 10);
    bit(c, 254, L < 0xD);
    bit(c, 277, P > 0xD);
    bit(c, 278, P == 0xD);
    bit(c, 279, P < 0xD);
    bit(c, 281, P > 0xD);
    bit(c, 282, P == 0xD);
    bit(c, 285, P < 0xD);
    bit(c, 286, L == 0xD && g0 == 0);
    bit(c, 291, r->so);
    bit(c, 295, L > 0xD);
    bit(c, 296, L < 0xD);
    bit(c, 307, total == 1);
    bit(c, 312, L > 0xD);
    bit(c, 313, L < 0xD);
    bit(c, 319, L > 0xD);
    bit(c, 320, L < 0xD);
    bit(c, 322, r->comeback == side);
    bit(c, 337, L > 0xD);
    bit(c, 338, L < 0xD);
    bit(c, 339, L > 0x11 || L < 9);
    bit(c, 343, L > 0xD);
    bit(c, 344, L < 0xD);
    bit(c, 346, L == 0x10 && total != 1);
    bit(c, 359, L > 0xD);
    bit(c, 360, L < 0xD);
    bit(c, 413, 1);                                        /* no es la ceremonia del trofeo */
    bit(c, 414, !night);
    bit(c, 415, night);
}

/* ---------------------------------------------------------------- el lado que comenta (auditoría A5) */

/* FUN_00B78D80 (PS2) = FUN_08F910B8 (PSP, mismo código): quién va ganando, 2 si empatan. La variante de competición
 * (FUN_00B78BA0, con el global de FUN_088FBEE8) no se porta: en esos modos se usa la de amistoso. */
int r4_winner_side(void) {
    if (mem_r8(A_NOFLAG_MODE) != 0) return mem_r8(A_NOFLAG_MODE + 1) == 0;
    const uint32_t st = mem_r32(A_TEAM_STATS_PTR);
    if (!st) return 2;
    const int g0 = (int16_t)mem_r16(st + 8), g1 = (int16_t)mem_r16(st + 0x2FC);
    const int p0 = (int16_t)mem_r16(st + 0xC), p1 = (int16_t)mem_r16(st + 0x300);
    if (g1 < g0) return 0;
    if (g0 < g1) return 1;
    if (p1 < p0) return 0;
    if (p0 < p1) return 1;
    return 2;
}

/* FUN_003414D0 (PS2): el lado se fija por los mandos si A_PAD_MODE vale 1 (lado 0) o 2 (lado 1); con 0 o 3 depende de `kind`. */
int r4_pick_side(int kind, int (*rnd)(void)) {
    const unsigned mode = mem_r8(A_PAD_MODE);
    const int coin = rnd ? (rnd() & 1) : 0;
    if (mode == 2) return 1;
    if (mode == 1) return 0;
    if (kind == 0) {
        const int w = r4_winner_side();
        return w == 2 ? coin : w;
    }
    return coin;
}

/* FUN_08FE4270 (PSP, 1.000 con FUN_00BD9AF0): con el paro de fin de periodo, las banderas 0x21, 0x23, 0x24, 0x26 y 0x28 devuelven 1
 * (el partido sigue: prórroga, desempate) y A_SO_MODE == 2 anula el final. Solo el 2 es el final del partido. */
int r4_regular_time_continues(void) {
    const unsigned code = mem_r8(A_COMP_CODE);
    if (code == 0x21 || code == 0x23 || code == 0x24 || code == 0x26 || code == 0x28) return 1;
    return mem_r8(A_SO_MODE) == 2;
}

/* ---------------------------------------------------------------- el partido */

#define GIVE_UP_65   (60u * 12)       /* el comentario del penalti se descarta si la voz no queda libre en 12 s */
#define GIVE_UP_END  (60u * 25)       /* y cada línea del final, en 25 s */

static struct {
    unsigned vb;
    int in_so, intro_done, armed, awaiting, rearm, ended, seen_kick, pend65;
    unsigned pend65_since;
    int score_decides, miss_decides, cat[2];
    int wood_post, wood_bar, keeper_touched;
    r4_kick_t last;                    /* el penalti del que se espera el comentario de la raíz 65 */
    int last_cat;
    int stage;                         /* final: 0 nada, 1 raíz 75, 2 raíz 76, 3 raíz 77 */
    unsigned stage_at, stage_since;
    int side, so;
    int night;
    int behind[2];
    int p1_prev, sub_prev;
    int16_t touch_prev;
    unsigned busy_since;               /* desde cuándo está ocupada la escena de la tanda (0 = no) */
    int journal_live;                  /* el diario de toques se escribe durante la tanda (se ve una entrada nueva) */
} R;

void r4_reset(void) {
    memset(&R, 0, sizeof R);
    R.night = -1;                      /* se decide con la presentación */
    R.side = -1;
}
void r4_set_night(int night) { R.night = night ? 1 : 0; }
int r4_shootout_active(void) { return R.in_so; }

static int team_goals(int side, uint32_t off) {
    const uint32_t st = mem_r32(A_TEAM_STATS_PTR);
    return st ? (int16_t)mem_r16(st + (uint32_t)side * TEAM_STATS_SIZE + off) : 0;
}

/* El diario de toques (PS2 0xCB5F24, PSP 0x090B3CCC): FUN_0030FE30(&p, 0) devuelve siempre la entrada 0. El PS2 lee de ahí, en
 * FUN_00357650 y FUN_00357180, "el último actor es el portero" (bit 27 y la categoría de la 65) y "tipo 0xB y subtipo 1 o 2" (madera, bits 37 y 38,
 * con |z| < 889 = larguero). La propia PSP lo compara con A_SO_KEEPER (FUN_0895D4F8). Que se escriba durante la tanda no se ha
 * visto en juego: solo se usa tras ver una entrada con el paso actual (`journal_live`); si no, valen las heurísticas de siempre. */
static void journal_poll(void) {
    const int32_t d = (int32_t)(mem_r32(A_JOURNAL + 0x18) - mem_r32(A_TICK));
    if (mem_r32(A_JOURNAL) != 0 && d >= -1 && d <= 1) R.journal_live = 1;
}

static void journal_apply(void) {
    if (!R.journal_live) return;
    const uint32_t type = mem_r32(A_JOURNAL);
    const unsigned sub = mem_r8(A_JOURNAL + 0x20), keeper = mem_r8(A_SO_KEEPER);
    const int wood = type == 0xB && (sub == 1 || sub == 2);
    const float z = mem_rf(A_JOURNAL + 0x14);
    R.keeper_touched = keeper != 0 && mem_r8(A_JOURNAL + 4) == keeper;
    R.wood_post = wood && fabsf(z) >= POST_Z;
    R.wood_bar = wood && fabsf(z) < POST_Z;
}

static int kicker_index(int p) { return p == 0xFF ? 1 : p % 0x17; }

static void read_kick(r4_kick_t *k) {
    memset(k, 0, sizeof *k);
    k->count = mem_r8(A_SO_COUNT);
    k->zone = mem_r8(A_SO_ZONE);
    k->dive = r4_dive_index(mem_r8(A_SO_DIVE));
    k->result = mem_r8(A_SO_RESULT);
    k->special = mem_r8(A_SO_SPECIAL);
    k->kicker = mem_r8(A_SO_KICKER);
    k->keeper = mem_r8(A_SO_KEEPER);
    k->goals[0] = team_goals(0, A_SO_STATS_OFF);
    k->goals[1] = team_goals(1, A_SO_STATS_OFF);
    k->wood_post = R.wood_post;
    k->wood_bar = R.wood_bar;
    k->keeper_touched = R.keeper_touched;
    if (k->kicker) {
        const uint32_t rec = g_chara(kicker_index(k->kicker));
        const uint32_t obj = mem_r32(rec + 4u);
        k->captain = obj != 0 && mem_r8(obj + R4_OBJ_CAPTAIN) != 0;
        const int team = mem_r8(rec + PLAYER_TEAM), slot = mem_r8(rec + PLAYER_SLOT);
        k->specialist = team < 2 && slot < 32 && (mem_r8(A_SHEETS + (uint32_t)team * SHEET_TEAM_SIZE + (uint32_t)slot * SHEET_SIZE + R4_SHEET_SPECIAL) & 0x80u) != 0;
    }
}

/* Juega una raíz con los bits que pone `fill`; devuelve cuántas líneas dijo. */
typedef void (*fill_fn)(p2_ctx *c, void *arg);
static int play(const r4_host_t *h, int root, int busy, int prio, fill_fn fill, void *arg) {
    if (!p2_loaded() || !p2_has_root(root)) return 0;
    p2_ctx c;
    p2_line out[8];
    p2_ctx_clear(&c, h->level, busy);
    p2_ctx_set(&c, 0, 1);
    if (fill) fill(&c, arg);
    const int n = p2_play(root, &c, out, 8);
    if (n > 0) h->say(out, n, prio);
    plog("[r4] v%u raíz %d -> %d líneas%s", h->vblank, root, n, busy ? " (habla otro)" : "");
    return n;
}

typedef struct { const r4_kick_t *k; int coin, *sd, *md, md_in, sd_in, prev, cat; } so_arg;
static void fill_62(p2_ctx *c, void *a) { r4_bits_62(c, ((so_arg *)a)->k); }
static void fill_63(p2_ctx *c, void *a) { so_arg *s = a; r4_bits_63(c, s->k, s->coin, s->sd, s->md); }
static void fill_64(p2_ctx *c, void *a) { so_arg *s = a; r4_bits_64(c, s->k, s->md_in, s->prev); }
static void fill_65(p2_ctx *c, void *a) { so_arg *s = a; r4_bits_65(c, s->k, s->sd_in, s->cat); }

static void track_kick(void) {
    journal_poll();
    ball_t b;
    if (!g_ball(&b)) return;
    if (b.touch == 0xD && R.touch_prev != 0xD) {                     /* el balón da en la madera (el mismo código 0xD que el director) */
        if (fabsf(b.z) >= POST_Z) R.wood_post = 1; else R.wood_bar = 1;
    }
    R.touch_prev = b.touch;
    const int keeper = mem_r8(A_SO_KEEPER);
    if (keeper && g_last_touch() == keeper) R.keeper_touched = 1;
}

static void start_final(const r4_host_t *h, int first_stage, int so) {
    R.stage = first_stage;
    R.so = so;
    R.stage_at = h ? h->vblank + 60u : R.vb + 60u;
    R.stage_since = R.vb;
    R.side = -1;                       /* el lado que comenta se sortea al decir la primera línea */
}

static void fill_result(r4_result_t *r) {
    memset(r, 0, sizeof *r);
    r->goals[0] = team_goals(0, 8);
    r->goals[1] = team_goals(1, 8);
    r->pens[0] = team_goals(0, A_SO_STATS_OFF);
    r->pens[1] = team_goals(1, A_SO_STATS_OFF);
    r->so = R.so;
    /* el que ganó los goles tras ir por detrás (ctx[0x37] del PS2; con tanda el marcador está igualado y no hay remontada) */
    r->comeback = r->goals[0] > r->goals[1] && R.behind[0] ? 0 : r->goals[1] > r->goals[0] && R.behind[1] ? 1 : -1;
}

static void final_arg_75(p2_ctx *c, void *a) { r4_bits_75(c, a); }
typedef struct { const r4_result_t *r; int side, night; } fin_arg;
static void final_arg_76(p2_ctx *c, void *a) { fin_arg *f = a; r4_bits_76(c, f->r, f->side); }
static void final_arg_77(p2_ctx *c, void *a) { fin_arg *f = a; r4_bits_77(c, f->r, f->side, f->night); }

static void final_step(const r4_host_t *h) {
    if (!R.stage) return;
    if (h->vblank < R.stage_at) return;
    if (h->busy) {
        if (h->vblank - R.stage_since > GIVE_UP_END) { plog("[r4] final: la voz no calló, se deja"); R.stage = 0; }
        return;
    }
    r4_result_t r;
    fill_result(&r);
    /* el pitido de las 90' de una eliminatoria con prórroga no es el final (FUN_08FE4270): ni la 76 ni la 77 */
    if (!R.so && R.stage == 2 && r4_regular_time_continues()) { plog("[r4] v%u fin del tiempo reglamentario con partido por seguir: sin raíces 76 ni 77", h->vblank); R.stage = 0; return; }
    if (R.night < 0) R.night = h->rnd() & 1;
    if (R.side < 0) R.side = r4_pick_side(0, h->rnd);                /* FUN_0033FF70: FUN_003414D0(&b, 0, 0xFF), el que gana */
    fin_arg f = { &r, R.side, R.night };
    if (R.stage == 1) play(h, 75, 0, 6, final_arg_75, &r);
    else if (R.stage == 2) play(h, 76, 0, 6, final_arg_76, &f);
    else play(h, 77, 0, 6, final_arg_77, &f);
    R.stage = R.stage == 3 ? 0 : R.stage + 1;
    R.stage_at = h->vblank + 30u;
    R.stage_since = h->vblank;
}

void r4_full_time(void) {
    if (R.stage) return;
    R.so = 0;
    R.stage = 2;
    R.stage_at = R.vb + 90u;
    R.stage_since = R.vb;
    R.side = -1;
}

/* FUN_00358190 (PS2): el primer penalti espera a que FUN_00B24670 sea 0 (bits 1 y 2 de A_SO_BUSY). Salida de seguridad a los 10 s. */
static int first_kick_scene_busy(const r4_host_t *h) {
    if (R.seen_kick || (mem_r8(A_SO_BUSY) & 6u) == 0) { R.busy_since = 0; return 0; }
    if (!R.busy_since) R.busy_since = h->vblank;
    return h->vblank - R.busy_since < 600u;
}

static void shootout_step(const r4_host_t *h) {
    const int p2 = g_phase(2);
    const uint8_t res = mem_r8(A_SO_RESULT);
    r4_kick_t k;
    so_arg a;
    memset(&a, 0, sizeof a);
    if (!R.intro_done) {                                              /* FUN_003581F0: una vez, al empezar la tanda */
        R.intro_done = 1;
        R.armed = 1;
        play(h, 61, h->busy, 5, NULL, NULL);
    }
    if (res == 0xFF) {
        if (R.rearm) { R.rearm = 0; R.armed = 1; R.pend65 = 0; }
        if (!R.awaiting && !R.ended) { R.wood_post = R.wood_bar = R.keeper_touched = 0; R.touch_prev = 0; }
        if (R.awaiting) track_kick();
        if (R.armed && !R.awaiting && !R.ended && p2 > 6 && !first_kick_scene_busy(h)) {   /* FUN_00358190: la fase 2 pasa de 6 */
            read_kick(&k);
            int busy = h->busy;
            a.k = &k;
            busy |= play(h, 62, busy, 5, fill_62, &a) > 0;
            a.coin = r4_pick_side(2, h->rnd);                           /* FUN_003414D0(&b, 2, 0xFF) */
            a.sd = &R.score_decides; a.md = &R.miss_decides;
            play(h, 63, busy, 6, fill_63, &a);
            R.armed = 0;
            R.awaiting = 1;
            R.wood_post = R.wood_bar = R.keeper_touched = 0;
        }
    } else if (R.awaiting) {
        track_kick();
        if (p2 >= 9) {                                                 /* el resultado ya está aplicado: FUN_00357650 */
            journal_apply();
            read_kick(&k);
            a.k = &k;
            a.md_in = R.miss_decides;
            a.prev = R.cat[k.count & 1];
            play(h, 64, h->busy, 6, fill_64, &a);
            R.last = k;
            R.last_cat = r4_kick_category(&k);
            R.cat[k.count & 1] = R.last_cat;
            R.awaiting = 0;
            R.seen_kick = 1;
            R.rearm = 1;
            if (r4_so_decided(k.goals[0], k.goals[1], k.count)) R.ended = 1;
            else { R.pend65 = 1; R.pend65_since = h->vblank; }
        }
    }
    if (R.pend65) {                                                    /* FUN_00357180, cuando la voz queda libre */
        if (h->vblank - R.pend65_since > GIVE_UP_65) R.pend65 = 0;
        else if (!h->busy && !R.awaiting) {
            a.k = &R.last;
            a.sd_in = R.score_decides;
            a.cat = R.last_cat;
            play(h, 65, 0, 6, fill_65, &a);
            R.pend65 = 0;
        }
    }
}

void r4_frame(const r4_host_t *h) {
    R.vb = h->vblank;
    if (h->was_behind) { R.behind[0] = h->was_behind[0]; R.behind[1] = h->was_behind[1]; }
    const int p1 = g_phase(1);
    const int so_now = p1 == PHASE1_SHOOTOUT && mem_r8(A_SO_FLAG) == 1;
    if (so_now) {
        if (!R.in_so) { R.in_so = 1; R.intro_done = R.armed = R.awaiting = R.rearm = R.ended = R.seen_kick = R.pend65 = 0; memset(R.cat, 0, sizeof R.cat); }
        shootout_step(h);
    } else if (R.in_so) {
        R.in_so = 0;
        /* en la práctica de penaltis el PS2 tiene otro tipo de partido (0x12) y no comenta el resultado: aquí tampoco */
        if (R.seen_kick && R.stage == 0 && mem_r8(A_GAME_MODE) != GAME_MODE_PENALTY_PRACTICE) { start_final(h, 1, 1); plog("[r4] v%u fin de la tanda: %d-%d", h->vblank, team_goals(0, A_SO_STATS_OFF), team_goals(1, A_SO_STATS_OFF)); }
    }
    /* un gol anulado: el motivo del paro (PSP 0x090BAFA0) vale 1 con la fase 0x0C (PS2 FUN_00BD9570) */
    const int sub = mem_r8(A_SUBSTATE);
    if (p1 == PHASE1_AFTER && sub == 1 && !(R.p1_prev == PHASE1_AFTER && R.sub_prev == 1)) play(h, 69, h->busy, 6, NULL, NULL);
    R.p1_prev = p1;
    R.sub_prev = sub;
    final_step(h);
}

int r4_goal_comment(const r4_host_t *h, int scorer, int goals_s, int goals_o) {
    if (scorer < 0 || scorer > 1 || !p2_loaded() || !p2_has_root(68)) return 0;
    p2_ctx c;
    p2_line out[8];
    p2_ctx_clear(&c, h->level, h->busy);
    p2_ctx_set(&c, 0, 1);
    r4_bits_68(&c, scorer, goals_s, goals_o, r4_pick_side(2, h->rnd));      /* FUN_003414D0(&b, 2, 0xFF) */
    const int n = p2_play(68, &c, out, 8);
    if (n > 0) h->say(out, n, 6);
    plog("[r4] v%u raíz 68 (goles %d-%d del lado %d) -> %d líneas", h->vblank, goals_s, goals_o, scorer, n);
    return n > 0 ? n : 0;
}
