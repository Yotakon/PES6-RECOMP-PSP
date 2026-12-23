/* Pruebas de src/roots_r5.c: el reloj de la PSP, los bits de las raíces 78, 80, 67, 34, 4 y 6, y el director con los
 * avisos de tiempo (RAM falsa; los números de periodo, minuto y ticks son los que escribe el juego, ver docs/raices/R5.md). */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../runtime/common/comm/bank.h"
#include "../../runtime/common/comm/director.h"
#include "../../runtime/common/comm/pes6.h"
#include "../../runtime/common/comm/ps2tree.h"
#include "../../runtime/common/comm/roots_r5.h"
#include "../../runtime/common/comm/voice.h"
#include "game_support.h"

#define NCLIPS 13127
#define STATS   0x09100000u
#define BALL    0x09110000u
#define BOARD   0x09130000u       /* el panel del tiempo añadido falso: BOARD = struct, +0x100 = puntero al sprite, +0x200 = sprite */

static int bit(const p2_ctx *c, int b) { return (int)((c->bits[b / 32] >> (b % 32)) & 1u); }

/* El reloj tal como lo deja el juego: partido de 10 minutos reales (dur = 1) a 30 ticks por segundo. */
static void clock_set(int period, int minute_into_period, int unit, int dur) {
    const uint32_t per_half = (uint32_t)unit * (uint32_t)(dur + 1) * (period < 2 ? 150u : 50u);
    const uint32_t len = period < 2 ? 45u : 15u;
    const uint32_t elapsed = per_half * (uint32_t)minute_into_period / len;
    static const uint8_t base[4] = { 0, 45, 90, 105 };
    poke8(A_CLOCK_UNIT, (uint8_t)unit);
    poke8(A_CLK_DUR, (uint8_t)dur);
    poke8(A_CLK_PERIOD, (uint8_t)period);
    poke8(A_CLK_BASEMIN, base[period]);
    poke32(A_CLK_START, per_half);
    poke32(A_CLK_REMAIN, per_half - elapsed);
    pokef(A_CLK_SCALE, 18.0f / (float)(dur + 1));
    poke8(A_CLK_ACTIVE, 1);
    poke8(A_CLK_OVER, 0);
}

static void test_clock(void) {
    printf("  reloj\n");
    r5_clock_t c;
    ram_reset();
    CHECK_EQ(r5_clock_read(&c), 0);                          /* sin inicializar */
    CHECK_EQ(r5_minute(), -1);
    clock_set(0, 0, 30, 1);
    CHECK_EQ(r5_clock_read(&c), 1);
    CHECK_EQ(c.minute, 0); CHECK_EQ(c.period, 0); CHECK_EQ(c.match_minutes, 10); CHECK(c.running);
    for (int m = 0; m < 45; m++) {                           /* un minuto de partido cada 1/45 de la mitad */
        clock_set(0, m, 30, 1);
        CHECK_EQ(r5_minute(), m);
    }
    for (int m = 0; m < 45; m += 11) { clock_set(1, m, 30, 1); CHECK_EQ(r5_minute(), 45 + m); }
    clock_set(1, 30, 60, 3);                                 /* a 60 Hz y 20 minutos */
    CHECK_EQ(r5_minute(), 75);
    clock_set(1, 20, 30, 1); poke8(A_CLOCK_UNIT, 60);        /* cambia la unidad con el periodo ya iniciado: el minuto no se mueve (no depende de la unidad) */
    CHECK_EQ(r5_minute(), 65);
    clock_set(2, 7, 30, 1);                                  /* prórroga: base 90, 15 minutos */
    CHECK_EQ(r5_minute(), 97);
    clock_set(3, 14, 30, 1);
    CHECK_EQ(r5_minute(), 119);
    /* el periodo acabó (remain 0): el minuto es el del final del periodo */
    clock_set(0, 0, 30, 1); poke32(A_CLK_REMAIN, 0);
    CHECK_EQ(r5_minute(), 45); CHECK_EQ(r5_clock_read(&c), 1); CHECK(!c.running);
    clock_set(1, 0, 30, 1); poke32(A_CLK_REMAIN, 0); CHECK_EQ(r5_minute(), 90);
    clock_set(2, 0, 30, 1); poke32(A_CLK_REMAIN, 0); CHECK_EQ(r5_minute(), 105);
    clock_set(3, 0, 30, 1); poke32(A_CLK_REMAIN, 0); CHECK_EQ(r5_minute(), 120);
    clock_set(1, 10, 30, 1); poke8(A_CLK_OVER, 1); CHECK_EQ(r5_minute(), 90);   /* A_CLK_OVER manda sobre los ticks */
    clock_set(0, 10, 30, 1); poke8(A_CLK_PERIOD, 4); poke8(A_CLK_OVER, 1);
    poke8(A_CLK_ET_OK, 0); CHECK_EQ(r5_minute(), 90);
    poke8(A_CLK_ET_OK, 1); CHECK_EQ(r5_minute(), 120);       /* penaltis */
    /* basura: periodo fuera de rango, unidad 0 o más ticks restantes que al empezar */
    clock_set(0, 10, 30, 1); poke8(A_CLK_PERIOD, 9); CHECK_EQ(r5_clock_read(&c), 0);
    clock_set(0, 10, 30, 1); poke8(A_CLOCK_UNIT, 0); CHECK_EQ(r5_clock_read(&c), 0);
    clock_set(0, 10, 30, 1); poke32(A_CLK_REMAIN, mem_r32(A_CLK_START) + 5); CHECK_EQ(r5_clock_read(&c), 0);
    /* tiempo añadido: solo cuenta con el indicador puesto */
    clock_set(0, 44, 30, 1);
    poke32(A_ADDED_MIN, 4);
    CHECK_EQ(r5_clock_read(&c), 1); CHECK_EQ(c.added_min, -1);
    poke8(A_CLK_ADDED_SET, 1);
    CHECK_EQ(r5_clock_read(&c), 1); CHECK_EQ(c.added_min, 4);
    poke32(A_ADDED_MIN, 77); r5_clock_read(&c); CHECK_EQ(c.added_min, 9);
}

static void test_bits(void) {
    printf("  bits de las raíces\n");
    p2_ctx c;
    /* raíz 78 */
    p2_ctx_clear(&c, 3, 0);
    r5_bits_time_warning(&c, 0, 15, 0, 0);
    CHECK(bit(&c, 0) && bit(&c, 1) && !bit(&c, 2) && !bit(&c, 5) && !bit(&c, 6));
    CHECK(bit(&c, 62) && bit(&c, 65) && !bit(&c, 63) && bit(&c, 67) && bit(&c, 64));
    p2_ctx_clear(&c, 3, 0);
    r5_bits_time_warning(&c, 1, 85, 2, 1);
    CHECK(!bit(&c, 0) && bit(&c, 5) && bit(&c, 9) && !bit(&c, 8));
    CHECK(!bit(&c, 62) && bit(&c, 63) && bit(&c, 66) && !bit(&c, 67));
    const int mins[8] = { 15, 28, 30, 40, 60, 73, 75, 85 }, bits[8] = { 1, 2, 3, 4, 6, 7, 8, 9 };
    for (int i = 0; i < 8; i++) {
        p2_ctx_clear(&c, 3, 0);
        r5_bits_time_warning(&c, i < 4 ? 0 : 1, mins[i], 1, 1);
        for (int j = 0; j < 8; j++) CHECK_EQ(bit(&c, bits[j]), i == j);
    }
    /* raíz 80 */
    for (int a = 0; a <= 7; a++) {
        p2_ctx_clear(&c, 3, 0);
        r5_bits_added_time(&c, a);
        CHECK(bit(&c, 0));
        const int want[7] = { 1, 2, 3, 4, 7, 8, 9 };
        const int exp = a <= 5 ? (a == 4 ? 7 : a == 5 ? 8 : a + 1) : 9;
        for (int k = 0; k < 7; k++) CHECK_EQ(bit(&c, want[k]), want[k] == exp);
    }
    /* raíz 67: gol del equipo 1 en el minuto 3, el primero del partido */
    p2_ctx_clear(&c, 3, 0);
    r5_goal_bits_at(&c, 1, 1, 0, 0, 3, 0, 0);
    CHECK(bit(&c, 0) && bit(&c, 1) && bit(&c, 2) && !bit(&c, 3) && bit(&c, 13) && bit(&c, 24) && bit(&c, 25) && bit(&c, 26));
    CHECK(!bit(&c, 12) && !bit(&c, 11) && !bit(&c, 37) && bit(&c, 38) && bit(&c, 45) && !bit(&c, 51));
    p2_ctx_clear(&c, 3, 0);                                  /* minuto 40 exacto, en el descuento de la primera parte */
    r5_goal_bits_at(&c, 0, 3, 0, 0, 45, 0, 1);
    CHECK(bit(&c, 11) && bit(&c, 22) && bit(&c, 31) && !bit(&c, 9) && bit(&c, 37) && !bit(&c, 45));
    p2_ctx_clear(&c, 3, 0);
    r5_goal_bits_at(&c, 0, 1, 0, 0, 40, 0, 0);
    CHECK(bit(&c, 9) && !bit(&c, 10) && !bit(&c, 2));
    p2_ctx_clear(&c, 3, 0);                                  /* 87': 2.ª parte, empate en el 86 o más, un gol más (tarde) */
    r5_goal_bits_at(&c, 1, 1, 1, 0, 87, 1, 0);
    CHECK(bit(&c, 12) && !bit(&c, 1) && bit(&c, 21) && !bit(&c, 20) && bit(&c, 33) && bit(&c, 51) && !bit(&c, 45));
    p2_ctx_clear(&c, 3, 0);                                  /* 80', 2.ª parte: bit 19; no hay bit 39 sin descuento */
    r5_goal_bits_at(&c, 1, 4, 0, 1, 80, 1, 0);
    CHECK(bit(&c, 19) && bit(&c, 13) == 0 && !bit(&c, 39));
    p2_ctx_clear(&c, 3, 0);
    r5_goal_bits_at(&c, 1, 4, 0, 1, 90, 1, 1);
    CHECK(bit(&c, 39) && bit(&c, 22) && bit(&c, 11));
    p2_ctx_clear(&c, 3, 0);                                  /* prórroga */
    r5_goal_bits_at(&c, 0, 2, 0, 0, 97, 2, 0);
    CHECK(bit(&c, 23) && bit(&c, 24) == 0 && bit(&c, 25) && bit(&c, 26) && bit(&c, 28) && !bit(&c, 27));
    /* sin gol anotado no pone nada */
    ram_reset();
    p2_ctx_clear(&c, 3, 0);
    r5_note_goal();
    r5_goal_bits(&c, 0, 1, 0, 0);
    CHECK(!bit(&c, 0));
    clock_set(0, 2, 30, 1);                                  /* con reloj, el minuto sale de la RAM en el momento del gol */
    r5_note_goal();
    clock_set(1, 30, 30, 1);                                 /* el minuto sigue pero el gol conserva el suyo */
    r5_goal_bits(&c, 0, 1, 0, 0);
    CHECK(bit(&c, 0) && bit(&c, 2) && bit(&c, 45) && bit(&c, 1));
}

static void test_miss(void) {
    printf("  tiro que no entró: el lado\n");
    CHECK_EQ(r5_miss_side(13000.0f, 500.0f, 700.0f), 1);        /* dentro de los palos (|z| < 963): por encima, a cualquier altura */
    CHECK_EQ(r5_miss_side(13000.0f, -962.0f, 10.0f), 1);
    CHECK_EQ(r5_miss_side(13000.0f, 1500.0f, 100.0f), 3);       /* hacia +x, z positiva */
    CHECK_EQ(r5_miss_side(13000.0f, -1500.0f, 100.0f), 4);
    CHECK_EQ(r5_miss_side(-13000.0f, 1500.0f, 100.0f), 4);      /* hacia -x, el lado se invierte */
    CHECK_EQ(r5_miss_side(-13000.0f, -1500.0f, 100.0f), 3);
    CHECK_EQ(r5_miss_side(13000.0f, 1500.0f, 700.0f), 0);       /* ancho y alto: sin lado */
    CHECK_EQ(r5_miss_side(13000.0f, 1500.0f, 647.0f), 3);
    p2_ctx c;
    const int base[3] = { 17, 26, 31 };
    for (int cls = 2; cls <= 4; cls++) {
        for (int side = 0; side <= 4; side += (side == 1 ? 2 : 1)) {
            p2_ctx_clear(&c, 3, 0);
            r5_miss_bits(&c, cls, side);
            const int b = base[cls - 2];
            CHECK_EQ(bit(&c, b), side == 3); CHECK_EQ(bit(&c, b + 1), side == 4); CHECK_EQ(bit(&c, b + 2), side == 1);
        }
    }
    p2_ctx_clear(&c, 3, 0);
    r5_miss_bits(&c, 7, 3);                                     /* clase desconocida: nada */
    for (int i = 0; i < 40; i++) CHECK(!bit(&c, i));
}

static void test_kickoff_and_score_line(void) {
    printf("  saque y marcador\n");
    p2_ctx c;
    ram_reset();
    p2_ctx_clear(&c, 3, 0); p2_ctx_set(&c, 0, 1);
    r5_kickoff_bits(&c, 0);                                     /* sin reloj: no cambia lo que había */
    CHECK(bit(&c, 0));
    clock_set(2, 0, 30, 1);
    r5_kickoff_bits(&c, 0);
    CHECK(!bit(&c, 0) && bit(&c, 22) && !bit(&c, 25));
    clock_set(3, 0, 30, 1);
    p2_ctx_clear(&c, 3, 0); p2_ctx_set(&c, 20, 1);
    r5_kickoff_bits(&c, 1);
    CHECK(!bit(&c, 20) && bit(&c, 25));
    clock_set(1, 0, 30, 1);
    p2_ctx_clear(&c, 3, 0); p2_ctx_set(&c, 20, 1);
    r5_kickoff_bits(&c, 1);
    CHECK(bit(&c, 20) && !bit(&c, 22));                         /* segunda parte: igual que antes */
    /* raíz 6 */
    clock_set(1, 10, 30, 1);                                    /* minuto 55 */
    p2_ctx_clear(&c, 3, 0);
    r5_score_line_bits(&c, 1);
    CHECK(bit(&c, 173) && bit(&c, 174) && bit(&c, 175));
    clock_set(0, 30, 30, 1);                                    /* minuto 30 */
    p2_ctx_clear(&c, 3, 0);
    r5_score_line_bits(&c, 2);
    CHECK(!bit(&c, 173) && !bit(&c, 174) && !bit(&c, 175));
    clock_set(1, 36, 30, 1);                                    /* minuto 81: fuera (m < 81) */
    p2_ctx_clear(&c, 3, 0);
    r5_score_line_bits(&c, 1);
    CHECK(!bit(&c, 173) && bit(&c, 175));
    ram_reset();
    p2_ctx_clear(&c, 3, 0);
    r5_score_line_bits(&c, 1);                                  /* sin reloj, nada */
    CHECK(!bit(&c, 175));
}

/* ---- r5_frame sin director: quién se lanza, cuándo y con qué bits ---- */
static struct { int root; int b[8]; } g_fire[64];
static int g_nfire, g_next_spoke = 1;
static int fire_rec(int root, const p2_ctx *c, void *user) {
    (void)user;
    g_fire[g_nfire].root = root;
    const int want[8] = { 1, 2, 3, 4, 6, 7, 8, 9 };
    for (int i = 0; i < 8; i++) g_fire[g_nfire].b[i] = root == 78 ? bit(c, want[i]) : bit(c, i + 1);
    g_nfire++;
    return g_next_spoke;
}
static void board(int visible) {
    poke32(A_BOARD_PTR, BOARD);
    poke32(A_BOARD_HANDLE, BOARD + 0x100);
    poke32(BOARD + 0x100, BOARD + 0x200);
    poke8(BOARD + 0x200 + BOARD_VISIBLE, visible ? 1 : 0);
}
static unsigned g_vb;
static void poll(int n) { for (int i = 0; i < n; i++) r5_frame(++g_vb, 3, 0, fire_rec, NULL); }
static void live(int period, int min_in, int g0, int g1) {
    clock_set(period, min_in, 30, 1);
    poke8(A_PLAY_STARTED, 1); poke8(A_PAUSED, 0); poke8(A_PERIOD_ENDED, 0);
    poke32(A_TEAM_STATS_PTR, STATS);
    poke16(STATS + 8, (uint16_t)g0); poke16(STATS + TEAM_STATS_SIZE + 8, (uint16_t)g1);
    poke32(A_BALL_PTR, BALL);
    pokef(BALL + BALL_POS, 0.0f);
}

static void test_frame(void) {
    printf("  avisos de tiempo y tiempo añadido\n");
    ram_reset();
    r5_reset();
    g_nfire = 0; g_next_spoke = 1; g_vb = 100;
    live(0, 10, 0, 0);
    poll(40);
    CHECK_EQ(g_nfire, 0);                                       /* minuto 10: nada */
    live(0, 15, 1, 0);
    poll(5);
    CHECK_EQ(g_nfire, 1); CHECK_EQ(g_fire[0].root, 78); CHECK_EQ(g_fire[0].b[0], 1);   /* bit 1 = 15' (el primer sondeo es inmediato) */
    poll(40);
    poll(200);
    CHECK_EQ(g_nfire, 1);                                       /* sonó: no repite en el mismo minuto */
    live(0, 18, 1, 0); poll(30);
    CHECK_EQ(g_nfire, 1);
    live(0, 19, 1, 0); poll(30);                                /* 19': el sondeo vuelve a armarse */
    live(0, 28, 1, 0); poll(30);
    CHECK_EQ(g_nfire, 2); CHECK_EQ(g_fire[1].b[1], 1);          /* bit 2 = 28' */
    live(0, 30, 1, 0); poll(30);                                /* el 30' no suena si el 28' sonó y no se armó (32') */
    CHECK_EQ(g_nfire, 2);
    live(0, 32, 1, 0); poll(30);
    live(0, 40, 1, 0); poll(30);
    CHECK_EQ(g_nfire, 3); CHECK_EQ(g_fire[2].b[3], 1);          /* bit 4 = 40' */
    /* si el guion calló, se vuelve a intentar en el mismo minuto */
    r5_reset(); g_nfire = 0; g_next_spoke = 0;
    live(0, 30, 1, 1);
    poll(100);
    CHECK(g_nfire >= 5);
    CHECK_EQ(g_fire[0].root, 78); CHECK_EQ(g_fire[0].b[2], 1);
    g_next_spoke = 1;
    /* el balón fuera de la zona central, el juego en pausa o el periodo acabado: nada */
    r5_reset(); g_nfire = 0;
    live(1, 15, 0, 0); pokef(BALL + BALL_POS, 4000.0f); poll(60); CHECK_EQ(g_nfire, 0);
    pokef(BALL + BALL_POS, -3840.0f); poll(60); CHECK_EQ(g_nfire, 1); CHECK_EQ(g_fire[0].b[4], 1);   /* 60': bit 6 */
    r5_reset(); g_nfire = 0;
    live(1, 30, 0, 0); poke8(A_PAUSED, 1); poll(60); CHECK_EQ(g_nfire, 0);
    poke8(A_PAUSED, 0); poke8(A_PERIOD_ENDED, 1); poll(60); CHECK_EQ(g_nfire, 0);
    poke8(A_PERIOD_ENDED, 0); poke8(A_PLAY_STARTED, 0); poll(60); CHECK_EQ(g_nfire, 0);
    poke8(A_PLAY_STARTED, 1); poll(60); CHECK_EQ(g_nfire, 1);                                        /* 75': bit 8 */
    CHECK_EQ(g_fire[0].b[6], 1);
    /* prórroga: no hay avisos */
    r5_reset(); g_nfire = 0;
    live(2, 0, 0, 0); poll(100); CHECK_EQ(g_nfire, 0);

    /* tiempo añadido: sale cuando el panel se ve, una vez por panel */
    r5_reset(); g_nfire = 0;
    live(0, 44, 0, 0);
    poke8(A_CLK_ADDED_SET, 1); poke32(A_ADDED_MIN, 3);
    board(0); poll(60); CHECK_EQ(g_nfire, 0);
    board(1); poll(60);
    CHECK_EQ(g_nfire, 1); CHECK_EQ(g_fire[0].root, 80); CHECK_EQ(g_fire[0].b[3], 1);   /* bit 4 = 3 minutos */
    poll(300); CHECK_EQ(g_nfire, 1);
    board(0); poll(30); board(1); poke32(A_ADDED_MIN, 5); poll(60);
    CHECK_EQ(g_nfire, 2); CHECK_EQ(g_fire[1].root, 80); CHECK_EQ(g_fire[1].b[7], 1);   /* bit 8 = 5 minutos */
}

/* ---- auditoría A4: voz ocupada, 0x591F24 y cadencia a 60 FPS ---- */
static void test_frame_audit(void) {
    printf("  auditoría A4: voz ocupada, reloj parado y 60 Hz\n");
    /* con la voz ocupada el sondeo no hace nada ni gasta el aviso del tiempo añadido (FUN_00332fa0 != 0) */
    ram_reset(); r5_reset(); g_nfire = 0; g_next_spoke = 1; g_vb = 100;
    live(0, 44, 0, 0);
    poke8(A_CLK_ADDED_SET, 1); poke32(A_ADDED_MIN, 2);
    board(1);
    for (int i = 0; i < 60; i++) r5_frame(++g_vb, 3, 1, fire_rec, NULL);
    CHECK_EQ(g_nfire, 0);
    poll(60);
    CHECK_EQ(g_nfire, 1); CHECK_EQ(g_fire[0].root, 80); CHECK_EQ(g_fire[0].b[2], 1);            /* bit 3 = 2 minutos */
    /* ya dicho el aviso del tiempo añadido en un minuto sin aviso, la 78 queda marcada como "con tiempo añadido" y no suena después */
    live(0, 15, 0, 0); board(0); poll(40);
    CHECK_EQ(g_nfire, 1);
    /* el reloj parado (ticks a 0) solo cuenta como "en juego" con 0x591F24 a 0 */
    ram_reset(); r5_reset(); g_nfire = 0; g_vb = 100;
    live(0, 15, 0, 0);
    poke8(A_CLK_ACTIVE, 0); poke32(A_CLK_REMAIN, 0); poke16(A_CLK_EXTRA, 0);
    poke8(A_CLK_FL24, 1);
    poll(40); CHECK_EQ(g_nfire, 0);
    poke8(A_CLK_FL24, 0);
    poll(40); CHECK(g_nfire >= 1);
    /* a 60 Hz un tick dura un vblank: se sondea cada 5 vblanks, no cada 10 */
    ram_reset(); r5_reset(); g_nfire = 0; g_next_spoke = 0; g_vb = 100;
    poke8(A_SIM_FPS, 60);
    live(0, 15, 0, 0);
    poll(50);
    CHECK(g_nfire >= 9 && g_nfire <= 11);
    ram_reset(); r5_reset(); g_nfire = 0; g_next_spoke = 0; g_vb = 100;
    live(0, 15, 0, 0);
    poll(50);
    CHECK(g_nfire >= 4 && g_nfire <= 6);
}

/* ---- el director: el árbol del PS2 con las raíces 78 y 80 ---- */
static uint32_t t_n[64][5], t_it[256];
static int t_nn, t_ni;
static uint32_t T_W0(int top, int leaf, int cond, int mode) {
    return ((uint32_t)top << 24) | ((leaf ? 1u : 0u) << 23) | ((uint32_t)cond << 10) | (1u << 9) | ((uint32_t)mode << 5) | 0x1Fu;
}
static int t_node(uint32_t w0, int cnt, const uint32_t *items) {
    const int i = t_nn++;
    t_n[i][0] = 0; t_n[i][1] = 0; t_n[i][2] = w0; t_n[i][3] = ((uint32_t)cnt << 24) | (100u << 16) | 0xFFu; t_n[i][4] = (uint32_t)t_ni;
    for (int k = 0; k < cnt; k++) t_it[t_ni++] = items[k];
    return i;
}
static int t_leaf(int clip, int cond) {
    const uint32_t it[1] = { 0x20000u | (uint32_t)clip };
    return t_node(T_W0(0x1C, 1, cond, 5), 1, it);
}
static void build_script(const char *path) {
    t_nn = t_ni = 0;
    /* raíz 78: 15' (bit 1), 28' (2), 60' (6), 85' (9), y el 40' con el marcador (62 sin goles, 63 un gol) */
    const int a = t_leaf(2810, 1), b = t_leaf(2814, 2), c = t_leaf(2837, 6), d = t_leaf(2846, 9);
    const int e1 = t_leaf(2827, 62), e2 = t_leaf(2832, 63), e3 = t_leaf(2820, P2_ALWAYS);
    const uint32_t ei[3] = { (uint32_t)e1, (uint32_t)e2, (uint32_t)e3 };
    const int e = t_node(T_W0(0x1D, 0, 4, 4), 3, ei);
    const uint32_t wi[5] = { (uint32_t)a, (uint32_t)b, (uint32_t)c, (uint32_t)d, (uint32_t)e };
    const int warn = t_node(T_W0(0x1D, 0, P2_ALWAYS, 6), 5, wi);
    /* raíz 80: 1 minuto (bit 2), 3 (4), 5 (8) */
    const int m1 = t_leaf(2888, 2), m3 = t_leaf(2899, 4), m5 = t_leaf(2911, 8);
    const uint32_t mi[3] = { (uint32_t)m1, (uint32_t)m3, (uint32_t)m5 };
    const int added = t_node(T_W0(0x1D, 0, 0, 4), 3, mi);
    uint32_t roots[81];
    for (int i = 0; i < 81; i++) roots[i] = 0xFFFFFFFFu;
    roots[78] = (uint32_t)warn; roots[80] = (uint32_t)added;
    FILE *f = fopen(path, "wb");
    uint32_t hdr[3] = { 81, (uint32_t)t_nn, (uint32_t)t_ni };
    fwrite("P2C1", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 81, f);
    fwrite(t_n, 20, (size_t)t_nn, f); fwrite(t_it, 4, (size_t)t_ni, f);
    fclose(f);
}

static bank_t g_bank;
static char g_afs_path[] = "/tmp/pes6comm_r5_XXXXXX";
static void make_bank(void) {
    int fd = mkstemp(g_afs_path);
    FILE *f = fdopen(fd, "wb");
    uint32_t hdr[2] = { 0x00534641u, NCLIPS };
    fwrite(hdr, 4, 2, f);
    for (uint32_t i = 0; i < NCLIPS; i++) { uint32_t e[2] = { 0x1000u + i, 13500u * 3 }; fwrite(e, 4, 2, f); }
    fclose(f);
    CHECK_EQ(bank_open(&g_bank, g_afs_path), 0);
}
static int said(uint32_t clip) {
    for (int i = 0; i < g_said_n; i++) if (g_said_log[i].clip == clip) return 1;
    return 0;
}
static void step(int n) { for (int i = 0; i < n; i++) { director_frame(); voice_fake_tick(); } }

static void test_director(void) {
    printf("  director: avisos de tiempo por el guion del PS2\n");
    build_script("/tmp/pes6comm_r5.ps2");
    ram_reset();
    voice_fake_reset(1);
    CHECK_EQ(director_init(&g_bank, 3, 0), 0);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r5.ps2", 3, 5), 81);
    poke32(A_SCENE_STACK, SCENE_MATCH);
    poke32(A_OVL_GAME_AT, A_MWO3_MAGIC);
    poke32(A_OVL_GAME_AT + 4, OVL_GAME_ID);
    poke16(A_MATCH_TEAMS, 10); poke16(A_MATCH_TEAMS + 2, 20);
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1);
    live(0, 3, 0, 0);
    step(600);                                       /* se detecta el partido y pasa el tiempo sin nada que decir */
    CHECK_EQ(g_said_n, 0);
    live(0, 15, 0, 0);
    step(100);
    CHECK(said(2810));
    const int n = g_said_n;
    step(600);
    CHECK_EQ(g_said_n, n);                           /* no se repite */
    live(0, 19, 0, 0); step(100);
    live(0, 40, 0, 0); step(100);                    /* 40': 0-0, bit 62 */
    CHECK(said(2827));
    live(1, 15, 1, 0); step(100);                    /* 60' */
    CHECK(said(2837));
    /* el tiempo añadido: el panel se ve, 3 minutos (bit 4) */
    live(1, 43, 1, 0); step(100);                    /* 88': el sondeo se rearma tras el aviso del 60' */
    live(1, 44, 1, 0);
    poke8(A_CLK_ADDED_SET, 1); poke32(A_ADDED_MIN, 3); board(1);
    step(200);
    CHECK(said(2899));
    /* el partido en pausa no habla */
    board(0); step(100);
    director_init(&g_bank, 3, 0);
}

int main(void) {
    printf("test_roots_r5\n");
    make_bank();
    test_clock();
    test_bits();
    test_miss();
    test_kickoff_and_score_line();
    test_frame();
    test_frame_audit();
    test_director();
    bank_close(&g_bank);
    remove(g_afs_path);
    printf(g_failures ? "FALLÓ (%d)\n" : "OK\n", g_failures);
    return g_failures != 0;
}
