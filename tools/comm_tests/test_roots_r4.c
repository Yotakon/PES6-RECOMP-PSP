/* Pruebas de roots_r4.c: la lógica pura de los bits y la tanda de penaltis / el final dentro del director con una RAM falsa.
 * Los números de bit y los de memoria son los de docs/raices/R4.md. */
#include <stdio.h>
#include <string.h>

#include "../../runtime/common/comm/bank.h"
#include "../../runtime/common/comm/director.h"
#include "../../runtime/common/comm/voice.h"
#include "../../runtime/common/comm/pes6.h"
#include "../../runtime/common/comm/ps2tree.h"
#include "../../runtime/common/comm/roots_r4.h"
#include "game_support.h"

#define NCLIPS 13127
#define STATS   0x09100000u
#define BALL    0x09110000u

static bank_t g_bank;
static char g_afs_path[] = "/tmp/pes6comm_r4_XXXXXX";

static void make_bank(void) {
    int fd = mkstemp(g_afs_path);
    FILE *f = fdopen(fd, "wb");
    uint32_t hdr[2] = { 0x00534641u, NCLIPS };
    fwrite(hdr, 4, 2, f);
    for (uint32_t i = 0; i < NCLIPS; i++) {
        uint32_t e[2] = { 0x1000u + i, 13500u * 2 };      /* 2 s por clip */
        fwrite(e, 4, 2, f);
    }
    fclose(f);
    CHECK_EQ(bank_open(&g_bank, g_afs_path), 0);
}

static int bits_of(const p2_ctx *c, int n) { return (c->bits[n / 32] >> (n % 32)) & 1; }
static p2_ctx fresh(void) { p2_ctx c; p2_ctx_clear(&c, 3, 0); return c; }

/* ---- lógica pura ---- */
static void journal_entry(uint32_t type, uint8_t actor, float z, uint8_t sub);

static void test_pure(void) {
    printf("  lógica pura\n");
    /* FUN_009E62D0: tras 5 penaltis decide una ventaja de 3; tras 6 y 7, de 2; el 8º, la del que va por detrás; luego, una vez por pareja */
    CHECK_EQ(r4_so_decided(0, 0, 0), 0);
    CHECK_EQ(r4_so_decided(3, 0, 5), 1);   CHECK_EQ(r4_so_decided(2, 0, 5), 0);
    CHECK_EQ(r4_so_decided(0, 2, 6), 1);   CHECK_EQ(r4_so_decided(1, 2, 6), 0);
    CHECK_EQ(r4_so_decided(2, 0, 7), 1);   CHECK_EQ(r4_so_decided(0, 2, 7), 1);   CHECK_EQ(r4_so_decided(1, 1, 7), 0);
    CHECK_EQ(r4_so_decided(0, 1, 8), 1);   CHECK_EQ(r4_so_decided(1, 0, 8), 0);   CHECK_EQ(r4_so_decided(2, 0, 8), 1);
    CHECK_EQ(r4_so_decided(5, 4, 9), 1);   CHECK_EQ(r4_so_decided(5, 5, 9), 0);   CHECK_EQ(r4_so_decided(4, 5, 10), 0);
    CHECK_EQ(r4_so_decided(5, 4, 11), 1);
    CHECK_EQ(r4_dive_index(0x80), 0); CHECK_EQ(r4_dive_index(0x10), 1); CHECK_EQ(r4_dive_index(0x20), 2);
    CHECK_EQ(r4_dive_index(0xC0), 3); CHECK_EQ(r4_dive_index(0x40), 4); CHECK_EQ(r4_dive_index(0x60), 5);
    CHECK_EQ(r4_dive_index(0x00), 1);
    /* FUN_00334030 */
    CHECK_EQ(r4_class_from_diff(0), 0xD); CHECK_EQ(r4_class_from_diff(1), 0x10); CHECK_EQ(r4_class_from_diff(2), 0x11);
    CHECK_EQ(r4_class_from_diff(9), 0x18); CHECK_EQ(r4_class_from_diff(10), 0x1A);
    CHECK_EQ(r4_class_from_diff(-1), 10); CHECK_EQ(r4_class_from_diff(-3), 8); CHECK_EQ(r4_class_from_diff(-9), 2); CHECK_EQ(r4_class_from_diff(-12), 1);
    r4_result_t r = { { 1, 1 }, { 4, 3 }, 1, -1 };
    CHECK_EQ(r4_result_class(&r, 0), 0xE); CHECK_EQ(r4_result_class(&r, 1), 0xC);
    r.pens[0] = 2; r.pens[1] = 4;
    CHECK_EQ(r4_result_class(&r, 0), 0xC); CHECK_EQ(r4_result_class(&r, 1), 0xE);

    /* raíz 62: el primero y los demás */
    r4_kick_t k;
    memset(&k, 0, sizeof k);
    k.special = 1;
    p2_ctx c = fresh();
    r4_bits_62(&c, &k);
    CHECK(bits_of(&c, 0) && bits_of(&c, 1) && bits_of(&c, 2) && !bits_of(&c, 3) && !bits_of(&c, 4));
    k.count = 3; k.special = 0;
    c = fresh(); r4_bits_62(&c, &k);
    CHECK(!bits_of(&c, 0) && !bits_of(&c, 1) && !bits_of(&c, 2) && bits_of(&c, 4));

    /* raíz 63: el segundo del equipo 1, dos goles abajo y a un fallo de perderlo todo */
    memset(&k, 0, sizeof k);
    k.count = 5; k.kicker = 12; k.goals[0] = 3; k.goals[1] = 1;      /* tira el lado 1 (impar), pierde por 2, tras 5 penaltis */
    int sd = -1, md = -1;
    c = fresh(); r4_bits_63(&c, &k, 1, &sd, &md);
    CHECK(bits_of(&c, 7) && !bits_of(&c, 6));                         /* "van dos por abajo" */
    CHECK(bits_of(&c, 9));                                            /* el portero tira */
    CHECK_EQ(md, 0);                                                  /* si falla, 3-1 tras 5: aún no (hacen falta 3 de ventaja) */
    CHECK_EQ(sd, 0);                                                  /* si marca, 3-2: sigue */
    CHECK(!bits_of(&c, 5) && !bits_of(&c, 2));
    k.goals[0] = 4;                                                   /* 4-1: si falla, se acabó; si marca, 4-2 aún no */
    c = fresh(); r4_bits_63(&c, &k, 1, &sd, &md);
    CHECK_EQ(md, 1); CHECK_EQ(sd, 0); CHECK(bits_of(&c, 5) && !bits_of(&c, 7));
    k.goals[0] = 3; k.goals[1] = 1;
    CHECK(bits_of(&c, 3) && !bits_of(&c, 4));                         /* par == moneda */
    CHECK(bits_of(&c, 11) && bits_of(&c, 12 + 1) /* ronda 3 */ && !bits_of(&c, 12));

    /* raíz 64: gol a la derecha (zona 5) con el portero tirándose a la izquierda (código 0x80 -> 0) */
    memset(&k, 0, sizeof k);
    k.count = 0; k.zone = 5; k.dive = r4_dive_index(0x80); k.result = 1; k.goals[0] = 1; k.keeper_touched = 0;
    c = fresh(); r4_bits_64(&c, &k, 0, 0);
    CHECK(bits_of(&c, 1) && bits_of(&c, 4) && bits_of(&c, 3) && bits_of(&c, 33) && bits_of(&c, 32));
    CHECK(bits_of(&c, 8) && bits_of(&c, 10) && !bits_of(&c, 11));
    CHECK(bits_of(&c, 18) && !bits_of(&c, 12));                       /* el portero fue al lado contrario */
    CHECK(bits_of(&c, 23));                                           /* tabla 0x3B7AC0: zona 5 con parada 0 */
    CHECK(!bits_of(&c, 26) && !bits_of(&c, 2));
    /* un tiro al palo del equipo 1 que deja la tanda decidida */
    memset(&k, 0, sizeof k);
    k.count = 4; k.zone = 3; k.dive = 1; k.result = 0; k.goals[0] = 4; k.goals[1] = 1; k.wood_post = 1;
    c = fresh(); r4_bits_64(&c, &k, 1, 1);
    CHECK(bits_of(&c, 26) && bits_of(&c, 37) && !bits_of(&c, 38) && !bits_of(&c, 31) && bits_of(&c, 28));
    CHECK(!bits_of(&c, 2));                                           /* tras 4 penaltis no hay nada decidido */
    k.count = 5;
    c = fresh(); r4_bits_64(&c, &k, 1, 0);
    CHECK(bits_of(&c, 2) && bits_of(&c, 39) && bits_of(&c, 40));      /* tras 5 con 4-1 sí */

    /* raíz 65 */
    memset(&k, 0, sizeof k);
    k.count = 3; k.zone = 2; k.dive = 3; k.goals[0] = 1; k.goals[1] = 3;
    c = fresh(); r4_bits_65(&c, &k, 1, 3);
    CHECK(bits_of(&c, 7) && !bits_of(&c, 10) && bits_of(&c, 14) == 0 && bits_of(&c, 3) && bits_of(&c, 5));
    CHECK(bits_of(&c, 24) && bits_of(&c, 27) && !bits_of(&c, 28) && bits_of(&c, 25) && bits_of(&c, 6));
    CHECK(r4_kick_category(&k) == 2);
    k.result = 1; CHECK_EQ(r4_kick_category(&k), 3);
    k.result = 0; k.keeper_touched = 1; CHECK_EQ(r4_kick_category(&k), 1);

    /* raíz 68 */
    c = fresh(); r4_bits_68(&c, 0, 1, 0, 0);
    CHECK(bits_of(&c, 53) && bits_of(&c, 54) && !bits_of(&c, 55) && !bits_of(&c, 56) && !bits_of(&c, 57));
    c = fresh(); r4_bits_68(&c, 1, 3, 2, 0);
    CHECK(!bits_of(&c, 53) && bits_of(&c, 56) && !bits_of(&c, 57));               /* 3-2: lo deja a un gol de ventaja (clase 0x10) con más goles */
    c = fresh(); r4_bits_68(&c, 1, 2, 1, 0);
    CHECK(bits_of(&c, 56) && !bits_of(&c, 53));                                    /* se pone por delante con otro gol ya marcado */
    c = fresh(); r4_bits_68(&c, 0, 2, 2, 1);
    CHECK(bits_of(&c, 57) && bits_of(&c, 55));
    c = fresh(); r4_bits_68(&c, 0, 1, 2, 0);
    CHECK(bits_of(&c, 59));                                                         /* acorta a un gol y el lado que comenta es el suyo */

    /* final */
    r4_result_t pen = { { 1, 1 }, { 4, 3 }, 1, -1 };
    c = fresh(); r4_bits_75(&c, &pen);
    CHECK(bits_of(&c, 0) && bits_of(&c, 10));
    c = fresh(); r4_bits_76(&c, &pen, 0);
    CHECK(bits_of(&c, 82) && bits_of(&c, 83) && bits_of(&c, 47) && bits_of(&c, 6) && !bits_of(&c, 86) && !bits_of(&c, 35));
    c = fresh(); r4_bits_76(&c, &pen, 1);
    CHECK(bits_of(&c, 86) && bits_of(&c, 15) && bits_of(&c, 119) && !bits_of(&c, 47));
    r4_result_t win = { { 3, 0 }, { 0, 0 }, 0, 0 };                                  /* 3-0 con remontada del 0 (no puede, pero se prueba) */
    c = fresh(); r4_bits_76(&c, &win, 0);
    CHECK(bits_of(&c, 81) && !bits_of(&c, 80) && bits_of(&c, 78) && !bits_of(&c, 82) && bits_of(&c, 2));
    r4_result_t nil = { { 0, 0 }, { 0, 0 }, 0, -1 };
    c = fresh(); r4_bits_76(&c, &nil, 0);
    CHECK(bits_of(&c, 35) && bits_of(&c, 45) && !bits_of(&c, 44));
    c = fresh(); r4_bits_77(&c, &nil, 0, 1);
    CHECK(bits_of(&c, 286) && bits_of(&c, 413) && !bits_of(&c, 414) && bits_of(&c, 415));
    c = fresh(); r4_bits_77(&c, &pen, 1, 0);
    CHECK(bits_of(&c, 291) && bits_of(&c, 296) && !bits_of(&c, 295) && bits_of(&c, 414));
}

/* ---- el guion sintético: una hoja por condición que se quiere comprobar ---- */
static uint32_t t_n[96][5], t_it[256];
static int t_nn, t_ni;
static uint32_t W0(int top, int leaf, int cond, int mode) {
    return ((uint32_t)top << 24) | ((leaf ? 1u : 0u) << 23) | ((uint32_t)cond << 10) | (1u << 9) | ((uint32_t)mode << 5) | 0x1Fu;
}
static int node(uint32_t w0, int cnt, uint32_t x0, const uint32_t *items) {
    const int i = t_nn++;
    t_n[i][0] = x0; t_n[i][1] = 0; t_n[i][2] = w0; t_n[i][3] = ((uint32_t)cnt << 24) | (100u << 16) | 0xFFu; t_n[i][4] = (uint32_t)t_ni;
    for (int k = 0; k < cnt; k++) t_it[t_ni++] = items[k];
    return i;
}
static int leaf(int clip, int cond) { const uint32_t it[1] = { 0x20000u | (uint32_t)clip }; return node(W0(0x1C, 1, cond, 5), 1, 0, it); }
static int first_of(int cond, int n, const int *l) {                 /* rama de modo 4: la primera que cumple */
    uint32_t it[8];
    for (int i = 0; i < n; i++) it[i] = (uint32_t)l[i];
    return node(W0(0x1D, 0, cond, 4), n, 0, it);
}
static int seq_of(int n, const int *l) {                              /* rama de modo 2: todas, en orden */
    uint32_t it[8];
    for (int i = 0; i < n; i++) it[i] = (uint32_t)l[i];
    return node(W0(0x1D, 0, P2_ALWAYS, 2), n, 0, it);
}
#define ARR(...) ((const int[]){ __VA_ARGS__ })

static void build_script(const char *path) {
    t_nn = t_ni = 0;
    uint32_t roots[81];
    for (int i = 0; i < 81; i++) roots[i] = 0xFFFFFFFFu;
    roots[61] = (uint32_t)leaf(851, P2_ALWAYS);
    roots[62] = (uint32_t)first_of(0, 2, ARR(leaf(857, 2), leaf(861, 4)));            /* condición de la raíz: el bit 0 */
    roots[63] = (uint32_t)first_of(P2_ALWAYS, 6, ARR(leaf(863, 1), leaf(886, 7), leaf(890, 9), leaf(867, 2), leaf(888, 8), leaf(892, 10)));
    roots[64] = (uint32_t)first_of(P2_ALWAYS, 6, ARR(leaf(900, 6), leaf(897, 1), leaf(941, 27), leaf(955, 37), leaf(956, 38), leaf(959, 26)));
    roots[65] = (uint32_t)first_of(P2_ALWAYS, 3, ARR(leaf(985, 23), leaf(126, 16), leaf(980, 3)));
    roots[68] = (uint32_t)first_of(P2_ALWAYS, 3, ARR(leaf(325, 53), leaf(343, 57), leaf(335, 56)));
    roots[69] = (uint32_t)leaf(1666, P2_ALWAYS);
    roots[66] = (uint32_t)leaf(1019, P2_ALWAYS);                                    /* el grito de gol */
    roots[75] = (uint32_t)first_of(0, 2, ARR(leaf(2283, 10), leaf(2318, P2_ALWAYS)));
    roots[76] = (uint32_t)first_of(P2_ALWAYS, 4, ARR(leaf(2285, 82), leaf(2500, 47), leaf(2523, 86), leaf(2422, 35)));
    roots[77] = (uint32_t)seq_of(2, ARR(first_of(P2_ALWAYS, 2, ARR(leaf(2693, 291), leaf(2705, 286))), leaf(2770, 413)));
    FILE *f = fopen(path, "wb");
    uint32_t hdr[3] = { 81, (uint32_t)t_nn, (uint32_t)t_ni };
    fwrite("P2C1", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 81, f);
    fwrite(t_n, 20, (size_t)t_nn, f); fwrite(t_it, 4, (size_t)t_ni, f);
    fclose(f);
}

static void setup_match(void) {
    ram_reset();
    poke32(A_SCENE_STACK, SCENE_MATCH);
    poke32(A_OVL_GAME_AT, A_MWO3_MAGIC);
    poke32(A_OVL_GAME_AT + 4, OVL_GAME_ID);
    poke16(A_MATCH_TEAMS, 10);
    poke16(A_MATCH_TEAMS + 2, 20);
    poke32(A_TEAM_STATS_PTR, STATS);
    poke32(A_BALL_PTR, BALL);
}
static void step(int n) { for (int i = 0; i < n; i++) { director_frame(); voice_fake_tick(); } }
static int clip_at(int i) { return i < g_said_n ? (int)g_said_log[i].clip : -1; }
static void set_pens(int g0, int g1) {
    poke16(STATS + A_SO_STATS_OFF, (uint16_t)g0);
    poke16(STATS + TEAM_STATS_SIZE + A_SO_STATS_OFF, (uint16_t)g1);
}

typedef struct { int n; int clips[16]; int prio; } cap_t;
static cap_t g_cap;
static void cap_say(const p2_line *ln, int n, int prio) { for (int i = 0; i < n && g_cap.n < 16; i++) g_cap.clips[g_cap.n++] = ln[i].clip; g_cap.prio = prio; }
static int cap_rnd(void) { return 0; }

static void test_goal_comment(void) {
    printf("  raíz 68 (comentario tras el gol)\n");
    ram_reset();                                                     /* r4_pick_side lee A_PAD_MODE: modo 0, el azar manda */
    r4_host_t h = { 3, 100, 0, cap_rnd, cap_say, NULL };
    memset(&g_cap, 0, sizeof g_cap);
    CHECK_EQ(r4_goal_comment(&h, 0, 1, 0), 1);                       /* único gol, lado 0: 325 (c53) */
    CHECK_EQ(g_cap.clips[0], 325);
    memset(&g_cap, 0, sizeof g_cap);
    CHECK_EQ(r4_goal_comment(&h, 1, 2, 2), 1);                       /* empata: 343 (c57) */
    CHECK_EQ(g_cap.clips[0], 343);
    memset(&g_cap, 0, sizeof g_cap);
    CHECK_EQ(r4_goal_comment(&h, 1, 3, 1), 0);                       /* ventaja de 2: ninguna de las hojas de la prueba */
    CHECK_EQ(r4_goal_comment(&h, -1, 3, 1), 0);
}

static void test_shootout(void) {
    printf("  tanda de penaltis y final\n");
    setup_match();
    voice_fake_reset(1);
    director_set_options(0, 2000);
    build_script("/tmp/pes6comm_r4.ps2");
    director_init(&g_bank, 9, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r4.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 1);
    step(400);
    CHECK_EQ(g_said_n, 0);
    /* la tanda empieza: la fase 1 vale 5 y el juego pone el indicador de tanda */
    poke8(A_PHASE + 1, 5);
    poke8(A_PHASE + 2, 1);
    poke8(A_SO_FLAG, 1);
    poke8(A_SO_RESULT, 0xFF);
    poke8(A_SO_SPECIAL, 1);
    poke8(A_SO_KICKER, 18);
    poke8(A_SO_KEEPER, 12);
    step(5);
    CHECK_EQ(g_said_n, 1); CHECK_EQ(clip_at(0), 851);                  /* raíz 61, una sola vez */
    step(400);
    CHECK_EQ(g_said_n, 1);
    /* primer penalti: la fase 2 pasa de 6; la raíz 62 (primer tiro) y la 63 (el primero en tirar) */
    poke8(A_PHASE + 2, 8);
    poke8(A_SO_COUNT, 0);
    step(10);
    CHECK_EQ(g_said_n, 2); CHECK_EQ(clip_at(1), 857);
    step(400);
    CHECK_EQ(g_said_n, 3); CHECK_EQ(clip_at(2), 863);                  /* "aquí está el primer jugador en tirar" */
    /* el gol: zona 5, portero al otro lado; resultado aplicado (fase 2 = 9) */
    poke8(A_SO_ZONE, 5);
    poke8(A_SO_DIVE, 0x80);
    set_pens(1, 0);
    poke8(A_SO_RESULT, 1);
    poke8(A_PHASE + 2, 9);
    poke8(A_GOAL_TEAM, 0);
    poke8(A_GOAL_FLAG, 1);                                             /* el balón en la red enciende la bandera también en la tanda */
    step(10);
    CHECK_EQ(clip_at(3), 897);                                         /* raíz 64: bit 1, gol */
    for (int i = 0; i < g_said_n; i++) CHECK(clip_at(i) != 1019);      /* y no se dice el grito de gol de la raíz 66 */
    poke8(A_GOAL_FLAG, 0);
    step(600);
    CHECK_EQ(clip_at(4), 980);                                         /* raíz 65: categoría gol */
    CHECK_EQ(g_said_n, 5);
    /* segundo penalti (del otro equipo): el juego borra el resultado y sube el contador */
    poke8(A_SO_RESULT, 0xFF);
    poke8(A_SO_COUNT, 1);
    poke8(A_PHASE + 2, 8);
    step(10);
    CHECK_EQ(clip_at(5), 861);                                         /* no es el primero: bit 4 */
    step(400);
    const int before = g_said_n;
    /* el portero (registro 12) para el tiro: la raíz 64 pide el bit 27 y la 65 la categoría "parado" (lo dice el diario de toques) */
    journal_entry(0x3, 12, 0.0f, 0);
    step(5);
    poke8(A_SO_RESULT, 0);
    poke8(A_PHASE + 2, 9);
    step(10);
    CHECK_EQ(clip_at(before), 941);
    step(600);
    CHECK_EQ(clip_at(before + 1), 126);
    /* otro penalti, marcado por el equipo 1, y la tanda se decide: tras 5 penaltis 3-0 */
    poke8(A_SO_RESULT, 0xFF);
    poke8(A_SO_COUNT, 5);
    poke8(A_PHASE + 2, 8);
    step(500);
    set_pens(3, 0);
    poke8(A_SO_RESULT, 1);
    poke8(A_PHASE + 2, 9);
    step(10);
    const int after = g_said_n;
    CHECK_EQ(clip_at(after - 1), 897);                                  /* gol: raíz 64 (bit 1) */
    step(600);
    CHECK_EQ(g_said_n, after);                                         /* decidida: sin comentario de la raíz 65 */
    /* acaba la tanda: 75 (decidido por penaltis), 76 (ganó la tanda) y 77 (la charla y la despedida) */
    poke16(STATS + 8, 1); poke16(STATS + TEAM_STATS_SIZE + 8, 1);
    poke8(A_PHASE + 1, 12);
    poke8(A_SO_FLAG, 1);
    step(2000);
    const int n = g_said_n;
    CHECK(n >= after + 4);
    CHECK_EQ(clip_at(after), 2283);                                    /* raíz 75, bit 10 */
    CHECK_EQ(clip_at(after + 1), 2285);                                /* raíz 76, bit 82 (o 2500/2523 según el lado: siempre la 2285 con tanda) */
    CHECK(clip_at(after + 2) == 2693);                                 /* raíz 77: la charla de la tanda (bit 291) */
    CHECK_EQ(clip_at(after + 3), 2770);                                /* y la despedida (bit 413) */
}

/* La práctica de penaltis (modo 7): la tanda se comenta pero no el resultado. */
static void test_penalty_practice(void) {
    printf("  práctica de penaltis\n");
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 5, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r4.ps2", 3, 5), 81);
    poke8(A_GAME_MODE, GAME_MODE_PENALTY_PRACTICE);
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 5);
    poke8(A_PHASE + 2, 8);
    poke8(A_SO_FLAG, 1);
    poke8(A_SO_RESULT, 0xFF);
    poke8(A_SO_SPECIAL, 1);
    step(3);                                                           /* se detecta el partido */
    step(400);
    CHECK(g_said_n >= 2 && clip_at(0) == 851);
    poke8(A_SO_RESULT, 1);
    set_pens(3, 0);
    poke8(A_SO_COUNT, 5);
    poke8(A_PHASE + 2, 9);
    step(900);
    const int n = g_said_n;
    poke8(A_PHASE + 1, 12);
    step(2000);
    CHECK_EQ(g_said_n, n);
}

static void test_final_without_shootout(void) {
    printf("  final sin tanda\n");
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 21, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r4.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 1);
    step(400);
    poke16(STATS + 8, 0); poke16(STATS + TEAM_STATS_SIZE + 8, 0);
    /* dos pitidos de fin de periodo: el descanso y el final */
    for (int i = 0; i < 2; i++) {
        poke8(A_STOP_CAUSE, 1);
        poke8(A_PHASE + 1, 10);
        step(2);
        poke8(A_PHASE + 1, 1);
        step(1500);
    }
    /* 0-0: la raíz 75 genérica, la 76 (empate, bit 35) y la 77 (0-0, bit 286, y la despedida) */
    int i75 = -1;
    for (int i = 0; i < g_said_n; i++) if (clip_at(i) == 2318) i75 = i;
    CHECK(i75 >= 0);
    CHECK_EQ(clip_at(i75 + 1), 2422);
    CHECK_EQ(clip_at(i75 + 2), 2705);
    CHECK_EQ(clip_at(i75 + 3), 2770);
}


/* ---- auditoría A5 ---- */

/* FUN_003414D0 + FUN_00B78D80 del PS2 con los datos de la PSP */
static int rnd_one(void) { return 1; }
static void test_pick_side(void) {
    printf("  lado que comenta (FUN_003414D0)\n");
    ram_reset();
    poke32(A_TEAM_STATS_PTR, STATS);
    CHECK_EQ(r4_winner_side(), 2);                                   /* 0-0 y sin tanda: empate */
    poke16(STATS + 8, 2); poke16(STATS + TEAM_STATS_SIZE + 8, 1);    /* goles: el +0x2FC del PS2 es el +8 del segundo equipo */
    CHECK_EQ(r4_winner_side(), 0);
    poke16(STATS + 8, 0);
    CHECK_EQ(r4_winner_side(), 1);
    poke16(STATS + 8, 1);                                            /* 1-1 y tanda 3-5 */
    set_pens(3, 5);
    CHECK_EQ(r4_winner_side(), 1);
    set_pens(5, 3);
    CHECK_EQ(r4_winner_side(), 0);
    set_pens(4, 4);
    CHECK_EQ(r4_winner_side(), 2);
    poke8(A_NOFLAG_MODE, 1); poke8(A_NOFLAG_MODE + 1, 0);            /* la rama de DAT_005922E8: gana el equipo 1 si el byte vale 0 */
    CHECK_EQ(r4_winner_side(), 1);
    poke8(A_NOFLAG_MODE + 1, 1);
    CHECK_EQ(r4_winner_side(), 0);
    poke8(A_NOFLAG_MODE, 0);
    /* modo 0 o 3 (kind 0): gana el que va por delante; con empate, el azar */
    poke16(STATS + 8, 2); poke16(STATS + TEAM_STATS_SIZE + 8, 1);
    for (int mode = 0; mode <= 3; mode += 3) {
        poke8(A_PAD_MODE, (uint8_t)mode);
        CHECK_EQ(r4_pick_side(0, cap_rnd), 0);                       /* el rnd del azar no cuenta */
        CHECK_EQ(r4_pick_side(0, rnd_one), 0);
        CHECK_EQ(r4_pick_side(2, cap_rnd), 0);                       /* kind 2: siempre el azar, aunque haya ganador */
        CHECK_EQ(r4_pick_side(2, rnd_one), 1);
    }
    poke16(STATS + 8, 1); set_pens(4, 4);                            /* empate total: azar también en kind 0 */
    CHECK_EQ(r4_pick_side(0, cap_rnd), 0);
    CHECK_EQ(r4_pick_side(0, rnd_one), 1);
    /* los mandos lo fijan: 1 = lado 0, 2 = lado 1, con cualquier kind y cualquier marcador */
    poke8(A_PAD_MODE, 1);
    CHECK_EQ(r4_pick_side(0, rnd_one), 0); CHECK_EQ(r4_pick_side(2, rnd_one), 0);
    poke8(A_PAD_MODE, 2);
    CHECK_EQ(r4_pick_side(0, cap_rnd), 1); CHECK_EQ(r4_pick_side(2, cap_rnd), 1);
    /* FUN_08FE4270: las banderas de fin de periodo 0x21, 0x23, 0x24, 0x26 y 0x28 dejan el partido por seguir */
    ram_reset();
    for (int code = 0; code < 0x30; code++) {
        poke8(A_COMP_CODE, (uint8_t)code);
        const int cont = code == 0x21 || code == 0x23 || code == 0x24 || code == 0x26 || code == 0x28;
        CHECK_EQ(r4_regular_time_continues(), cont);
    }
    poke8(A_COMP_CODE, 0x22); poke8(A_SO_MODE, 2);
    CHECK_EQ(r4_regular_time_continues(), 1);                        /* tras la tanda no hay segundo final */
}

/* El pitido de las 90' de una eliminatoria con prórroga (bandera 0x23) no abre la 76 ni la 77; con 0x22 (final) sí. */
static void test_extra_time_gate(void) {
    printf("  prórroga: el pitido de las 90' no es el final\n");
    for (int pass = 0; pass < 2; pass++) {
        setup_match();
        voice_fake_reset(1);
        director_init(&g_bank, 21 + pass, 1);
        CHECK_EQ(director_load_script("/tmp/pes6comm_r4.ps2", 3, 5), 81);
        poke8(A_PHASE + 0, 4);
        poke8(A_PHASE + 1, 1);
        step(400);
        poke8(A_COMP_CODE, pass == 0 ? 0x23 : 0x22);
        for (int i = 0; i < 2; i++) {
            poke8(A_STOP_CAUSE, 1);
            poke8(A_PHASE + 1, 10);
            step(2);
            poke8(A_PHASE + 1, 1);
            step(1500);
        }
        int i75 = -1;
        for (int i = 0; i < g_said_n; i++) if (clip_at(i) == 2318) i75 = i;
        CHECK(i75 >= 0);
        if (pass == 0) CHECK_EQ(g_said_n, i75 + 1);                  /* con prórroga, nada después de la 75 */
        else CHECK(g_said_n >= i75 + 3 && clip_at(i75 + 1) == 2422);
    }
}

/* El diario de toques (PSP 0x090B3CCC, PS2 0xCB5F24): con una entrada del paso actual el módulo deja de adivinar el toque del portero y la madera */
static void so_first_kick(int seed) {
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, seed, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r4.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 1);
    step(400);
    poke8(A_PHASE + 1, 5); poke8(A_PHASE + 2, 1);
    poke8(A_SO_FLAG, 1); poke8(A_SO_RESULT, 0xFF); poke8(A_SO_SPECIAL, 1);
    poke8(A_SO_KICKER, 18); poke8(A_SO_KEEPER, 12);
    step(5);
    poke8(A_PHASE + 2, 8); poke8(A_SO_COUNT, 0);
    step(420);                                                       /* raíces 61, 62 y 63 */
}
static void journal_entry(uint32_t type, uint8_t actor, float z, uint8_t sub) {
    poke32(A_TICK, 5000);
    poke32(A_JOURNAL, type); poke8(A_JOURNAL + 4, actor); pokef(A_JOURNAL + 0x14, z);
    poke32(A_JOURNAL + 0x18, 5000); poke8(A_JOURNAL + 0x20, sub);
}
static void finish_kick(int result) {
    poke8(A_SO_ZONE, 1); poke8(A_SO_DIVE, 0x10);
    poke8(A_SO_RESULT, (uint8_t)result);
    poke8(A_PHASE + 2, 9);
    step(10);
}
static void test_journal(void) {
    printf("  diario de toques: portero y madera\n");
    /* poste: tipo 0xB, subtipo 1, |z| >= 889 -> bit 37 */
    so_first_kick(41);
    journal_entry(0xB, 7, 1000.0f, 1);
    step(5);
    finish_kick(0);
    CHECK_EQ(clip_at(g_said_n - 1), 955);
    /* larguero: subtipo 2, |z| < 889 -> bit 38 */
    so_first_kick(42);
    journal_entry(0xB, 7, -500.0f, 2);
    step(5);
    finish_kick(0);
    CHECK_EQ(clip_at(g_said_n - 1), 956);
    /* el portero (registro 12) es el actor de la entrada 0: bit 27, sin que A_LAST_TOUCH ayude */
    so_first_kick(43);
    journal_entry(0x3, 12, 0.0f, 0);
    step(5);
    finish_kick(0);
    CHECK_EQ(clip_at(g_said_n - 1), 941);
    /* otro actor y tipo cualquiera: ni portero ni madera, "no es gol" (bit 26) */
    so_first_kick(44);
    journal_entry(0x3, 7, 0.0f, 0);
    poke8(A_LAST_TOUCH, 12);                                         /* la heurística diría "portero": con el diario vivo manda el diario */
    step(5);
    finish_kick(0);
    CHECK_EQ(clip_at(g_said_n - 1), 959);
    /* tipo 0xB con subtipo 6 (no es madera): tampoco */
    so_first_kick(45);
    journal_entry(0xB, 7, 1000.0f, 6);
    step(5);
    finish_kick(0);
    CHECK_EQ(clip_at(g_said_n - 1), 959);
    /* el diario se lee siempre, como el PS2 (FUN_0030FE30 devuelve la entrada 0): el último toque suelto no cuenta */
    so_first_kick(46);
    journal_entry(0x3, 7, 0.0f, 0);
    poke8(A_LAST_TOUCH, 12);
    step(5);
    finish_kick(0);
    CHECK_EQ(clip_at(g_said_n - 1), 959);
}

/* FUN_00358190: el primer penalti espera a que la escena de la tanda quede libre (A_SO_BUSY bits 1 y 2), con salida de seguridad a los 10 s */
static void test_first_kick_waits_scene(void) {
    printf("  primer penalti: espera a la escena\n");
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 51, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r4.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1);
    step(400);
    poke8(A_PHASE + 1, 5); poke8(A_PHASE + 2, 1);
    poke8(A_SO_FLAG, 1); poke8(A_SO_RESULT, 0xFF); poke8(A_SO_SPECIAL, 1);
    poke8(A_SO_KICKER, 18); poke8(A_SO_KEEPER, 12);
    step(5);
    CHECK_EQ(g_said_n, 1);                                             /* raíz 61 */
    poke8(A_SO_BUSY, 2);
    poke8(A_PHASE + 2, 8); poke8(A_SO_COUNT, 0);
    step(300);
    CHECK_EQ(g_said_n, 1);                                             /* escena ocupada: ni 62 ni 63 */
    poke8(A_SO_BUSY, 1);                                               /* el bit 0 no cuenta */
    step(10);
    CHECK_EQ(g_said_n, 2);
    /* salida de seguridad: si el indicador no baja nunca, a los 10 s se sigue */
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 52, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r4.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1);
    step(400);
    poke8(A_PHASE + 1, 5); poke8(A_PHASE + 2, 8);
    poke8(A_SO_FLAG, 1); poke8(A_SO_RESULT, 0xFF); poke8(A_SO_SPECIAL, 1);
    poke8(A_SO_BUSY, 4);
    step(300);
    CHECK_EQ(g_said_n, 1);
    step(400);
    CHECK(g_said_n >= 2);
}

/* Auditoría A5: raíz 63, bits 8 (el capitán, byte +0x207 del objeto del jugador) y 10 (especialista, bit 7 de ficha +0x76) */
static void test_captain_specialist(void) {
    printf("  raíz 63: capitán y especialista\n");
    const uint32_t OBJ = 0x09120000u;
    r4_kick_t k;
    memset(&k, 0, sizeof k);
    p2_ctx c = fresh();
    k.count = 3; k.kicker = 18; k.captain = 1;
    r4_bits_63(&c, &k, 0, NULL, NULL);
    CHECK(bits_of(&c, 8) && !bits_of(&c, 10) && !bits_of(&c, 9));
    c = fresh(); k.captain = 0; k.specialist = 1;
    r4_bits_63(&c, &k, 0, NULL, NULL);
    CHECK(!bits_of(&c, 8) && bits_of(&c, 10));
    /* con RAM: el penalti 2 lo tira el 18 (equipo 1, ficha 4), que es el capitán; el penalti siguiente, el especialista */
    for (int pass = 0; pass < 2; pass++) {
        so_first_kick(60 + pass);
        CHECK_EQ(clip_at(g_said_n - 1), 863);                        /* sin capitán ni especialista: el primero en tirar */
        const int base = g_said_n;
        poke8(A_SO_RESULT, 0);
        poke8(A_PHASE + 2, 9); step(5);
        poke8(A_SO_RESULT, 0xFF);                                    /* ya hay otro penalti */
        poke8(A_SO_COUNT, 2);                                        /* no es el primero: la hoja 1 calla */
        poke8(g_chara(18) + PLAYER_TEAM, 1); poke8(g_chara(18) + PLAYER_SLOT, 4);
        if (pass == 0) { poke32(g_chara(18) + 4, OBJ); poke8(OBJ + R4_OBJ_CAPTAIN, 1); }
        else poke8(A_SHEETS + SHEET_TEAM_SIZE + 4 * SHEET_SIZE + R4_SHEET_SPECIAL, 0x80 | 0x3F);
        poke8(A_PHASE + 2, 8);
        step(900);
        CHECK(g_said_n > base);
        CHECK_EQ(clip_at(g_said_n - 1), pass == 0 ? 888 : 892);
    }
}

static void test_annulled_goal(void) {
    printf("  gol anulado (raíz 69)\n");
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 33, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r4.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 1);
    step(400);
    poke8(A_PHASE + 1, 12);
    poke8(A_SUBSTATE, 0);
    step(10);
    CHECK_EQ(g_said_n, 0);                                             /* un gol normal no dispara la raíz 69 */
    poke8(A_SUBSTATE, 1);
    step(5);
    CHECK_EQ(clip_at(g_said_n - 1), 1666);
    const int n = g_said_n;
    step(300);
    CHECK_EQ(g_said_n, n);                                             /* una sola vez por anulación */
}

int main(void) {
    printf("test_roots_r4\n");
    make_bank();
    test_pure();
    build_script("/tmp/pes6comm_r4.ps2");
    director_init(&g_bank, 1, 0);
    director_load_script("/tmp/pes6comm_r4.ps2", 3, 5);
    test_goal_comment();
    test_shootout();
    test_penalty_practice();
    test_final_without_shootout();
    test_pick_side();
    test_extra_time_gate();
    test_journal();
    test_first_kick_waits_scene();
    test_captain_specialist();
    test_annulled_goal();
    p2_free();
    bank_close(&g_bank);
    remove(g_afs_path);
    printf(g_failures ? "FALLÓ (%d)\n" : "OK\n", g_failures);
    return g_failures != 0;
}
