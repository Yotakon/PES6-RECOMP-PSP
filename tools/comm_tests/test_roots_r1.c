/* Prueba de src/roots_r1.c (raíces 5, 7, 8, 10, 11, 12, 14, 15, 18, 21 y 32) con una RAM falsa y un anfitrión falso que anota qué raíz pidió
 * el módulo y con qué bits. */
#include <stdio.h>
#include <string.h>

#include "../../runtime/common/comm/pes6.h"
#include "../../runtime/common/comm/roots_r1.h"
#include "../../runtime/common/comm/roots_r4.h"
#include "../../runtime/common/comm/roots_r5.h"
#include "../../runtime/common/comm/roots_r2.h"
#include "game_support.h"
#include "../../runtime/common/comm/matchlog.h"
#include "../../runtime/common/comm/roots_r4.h"

#define BALL 0x09110000u

static struct { int root; p2_ctx c; int prio; } g_calls[64];
static int g_ncalls;
static int g_reply[100];          /* cuántas líneas "dice" cada raíz (por defecto 1) */
static int g_idle = 1;

static void h_begin(p2_ctx *c) { p2_ctx_clear(c, 3, 0); }
static int h_say(int root, const p2_ctx *c, int prio) {
    if (g_ncalls < 64) { g_calls[g_ncalls].root = root; g_calls[g_ncalls].c = *c; g_calls[g_ncalls].prio = prio; g_ncalls++; }
    return g_reply[root];
}
static int h_idle(void) { return g_idle; }
static const r1_host_t HOST = { h_begin, h_say, h_idle };

static int bit(const p2_ctx *c, int b) { return (c->bits[b / 32] >> (b % 32)) & 1; }
static int last_root(void) { return g_ncalls ? g_calls[g_ncalls - 1].root : -1; }
static const p2_ctx *last_ctx(void) { return &g_calls[g_ncalls - 1].c; }
static int count_root(int r) { int n = 0; for (int i = 0; i < g_ncalls; i++) n += g_calls[i].root == r; return n; }

static unsigned g_now;
static void tick(int n) { while (n-- > 0) r1_frame(&HOST, ++g_now); }

/* un jugador del equipo t en (x, z) crudos; dir es hacia dónde ataca su equipo */
static void put(int i, int t, float x, float z) {
    poke8(g_chara(i) + PLAYER_TEAM, (uint8_t)t);
    poke16(g_chara(i) + R1_PLAYER_DIR, (uint16_t)(int16_t)(t == 0 ? 1 : -1));
    pokef(g_chara(i) + PLAYER_POS, x);
    pokef(g_chara(i) + PLAYER_POS + 8u, z);
}
static void set_ball(float x, float z, int16_t touch) {
    pokef(BALL + BALL_POS, x); pokef(BALL + BALL_POS + 8u, z); pokef(BALL + BALL_PREV_POS, x - 100.0f);
    poke16(BALL + BALL_TOUCH, (uint16_t)touch);
}
/* la línea de fuera de juego de cada lado (PS2 DAT_00591EE0), en coordenadas absolutas */
static void set_lines(float side0, float side1) {
    pokef(A_R1_OFFSIDE_LINE, side0); pokef(A_R1_OFFSIDE_LINE + 4u, side1);
}
static void setup(void) {
    ram_reset();
    memset(g_reply, 0, sizeof g_reply);
    for (int i = 0; i < 100; i++) g_reply[i] = 1;
    g_ncalls = 0; g_idle = 1; g_now = 0;
    poke32(A_BALL_PTR, BALL);
    poke8(A_PHASE, 4); poke8(A_PHASE + 1, 1);
    /* equipo 0 (1 a 11) ataca hacia +x, equipo 1 (12 a 22) hacia -x; todos lejos en su campo */
    for (int i = 1; i <= 11; i++) put(i, 0, -3000.0f + 100.0f * i, 0.0f);
    for (int i = 12; i <= 22; i++) put(i, 1, 3000.0f - 100.0f * (i - 11), 0.0f);
    for (int i = 1; i <= 22; i++) poke8(g_chara(i) + R1_PLAYER_SIDE, (uint8_t)(i <= 11 ? 0 : 1));
    set_lines(12000.0f, -12000.0f);
    set_ball(0.0f, 0.0f, 0);
    r1_reset();
    r1_set_mask(R1_ROOT_ALL);
    tick(2);                                       /* el primer vblank fija el contador del anillo */
}
/* el jugador i toca el balón (queda como el último que lo tocó) */
static void touch_by(int i) { poke8(A_LAST_TOUCH, (uint8_t)i); }

/* un toque nuevo en el anillo del PS2: lo desplaza y escribe el 0. Para un golpe (tipo 1) `sub` es el tipo de golpe (+0x25) y `angle` el del pase (+0x2A). */
static uint32_t g_serial = 100;
static void ring_push(int type, int player, int sub, int angle) {
    for (int k = R2_RING_N - 1; k > 0; k--)
        memcpy(PES6_MEM_PTR(R2_RING + (uint32_t)k * R2_ENTRY_SIZE), PES6_MEM_PTR(R2_RING + (uint32_t)(k - 1) * R2_ENTRY_SIZE), R2_ENTRY_SIZE);
    memset(PES6_MEM_PTR(R2_RING), 0, R2_ENTRY_SIZE);
    poke32(R2_RING + R2E_TYPE, (uint32_t)type); poke8(R2_RING + R2E_PLAYER, (uint8_t)player);
    poke8(R2_RING + R2E_SUB, (uint8_t)sub); poke16(R2_RING + 0x2Au, (uint16_t)angle);
    poke32(R2_RING + R2E_SERIAL, ++g_serial);
    touch_by(player);
}

static void test_pure(void) {
    CHECK(r1_in_field(13657.0f, 8921.0f)); CHECK(!r1_in_field(13658.0f, 0.0f)); CHECK(!r1_in_field(0.0f, 8922.0f));
    CHECK(r1_att_third(7681.0f, 0.0f)); CHECK(!r1_att_third(7680.0f, 0.0f)); CHECK(!r1_att_third(-8000.0f, 0.0f));
    CHECK(r1_in_box(9242.0f, 5159.0f)); CHECK(!r1_in_box(9241.0f, 0.0f)); CHECK(!r1_in_box(9500.0f, 5160.0f));
    CHECK(r1_wide(0.0f, 5160.0f)); CHECK(!r1_wide(0.0f, 5159.0f)); CHECK(!r1_wide(0.0f, 9000.0f));
    CHECK_EQ(r1_zone7(-9000.0f), 1); CHECK_EQ(r1_zone7(-6000.0f), 2); CHECK_EQ(r1_zone7(-3000.0f), 3); CHECK_EQ(r1_zone7(0.0f), 4);
    CHECK_EQ(r1_zone7(3000.0f), 5); CHECK_EQ(r1_zone7(6000.0f), 6); CHECK_EQ(r1_zone7(9000.0f), 7);
    CHECK_EQ(r1_role_class(0), 0); CHECK_EQ(r1_role_class(1), 1); CHECK_EQ(r1_role_class(9), 1); CHECK_EQ(r1_role_class(10), 2);
    CHECK_EQ(r1_role_class(28), 2); CHECK_EQ(r1_role_class(29), 3);
}

static void test_root5(void) {
    setup();
    r1_prematch(&HOST, 0);
    CHECK_EQ(last_root(), 5); CHECK(bit(last_ctx(), 4)); CHECK(!bit(last_ctx(), 91));
    r1_prematch(&HOST, 1);
    CHECK(bit(last_ctx(), 91)); CHECK(!bit(last_ctx(), 4));
    r1_set_mask(R1_ROOT_ALL & ~R1_ROOT_5);
    const int n = g_ncalls;
    r1_prematch(&HOST, 0);
    CHECK_EQ(g_ncalls, n);
}

static void test_root12(void) {
    setup();
    /* el jugador 3 (equipo 0) coge el balón dentro del área rival, pero hace menos de 5 s que se armó la tarea */
    tick(1);                                       /* armada: nadie en el área */
    put(3, 0, 10000.0f, 1000.0f); touch_by(3);
    tick(1);
    CHECK_EQ(count_root(12), 0);
    /* sale y vuelve tras más de 5 s fuera */
    put(3, 0, 5000.0f, 0.0f);
    tick(1);                                       /* se vuelve a armar */
    tick(310);
    put(3, 0, 10000.0f, -4000.0f);
    tick(1);
    CHECK_EQ(count_root(12), 1);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 0));
    tick(5);
    CHECK_EQ(count_root(12), 1);                   /* no repite mientras sigue dentro */
    /* el equipo 1 ataca hacia -x: un jugador suyo en x = -10000 también cuenta */
    put(15, 1, -10000.0f, 0.0f); put(3, 0, 0.0f, 0.0f);
    touch_by(15);
    tick(1);                                       /* armada */
    put(15, 1, 0.0f, 0.0f);
    tick(1);
    tick(320);
    put(15, 1, -10000.0f, 0.0f);
    tick(1);
    CHECK_EQ(count_root(12), 2);
    /* fuera de juego (balón no vivo): ni se arma ni se dice */
    const int n = g_ncalls;
    poke8(A_PHASE + 1, 12);
    put(15, 1, 0.0f, 0.0f); tick(400); put(15, 1, -10000.0f, 0.0f); tick(2);
    CHECK_EQ(g_ncalls, n);
}

static void test_root11(void) {
    setup();
    put(2, 0, 3000.0f, 0.0f); put(3, 0, 8000.0f, 1000.0f);
    /* el 3 golpea con el tipo 3 tras un toque del compañero 2: habla en ese golpe, con la posición del que golpea */
    ring_push(5, 2, 0, 0);
    ring_push(1, 3, 3, 0); tick(1);
    CHECK_EQ(count_root(11), 1);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 0)); CHECK(bit(&g_calls[g_ncalls - 1].c, 2)); CHECK(!bit(&g_calls[g_ncalls - 1].c, 3));
    /* golpea uno de campo propio: sin bit 0, bit 3 */
    put(4, 0, 2000.0f, 0.0f);
    ring_push(5, 2, 0, 0); ring_push(1, 4, 3, 0); tick(1);
    CHECK_EQ(count_root(11), 2);
    CHECK(!bit(&g_calls[g_ncalls - 1].c, 0)); CHECK(bit(&g_calls[g_ncalls - 1].c, 3)); CHECK(!bit(&g_calls[g_ncalls - 1].c, 2));
    /* el toque anterior fue de un rival: nada */
    const int n = count_root(11);
    ring_push(5, 14, 0, 0); ring_push(1, 4, 3, 0); tick(1);
    CHECK_EQ(count_root(11), n);
    /* un golpe de tipo 4 o 5 no la dice */
    ring_push(5, 2, 0, 0); ring_push(1, 4, 5, 0); tick(1);
    CHECK_EQ(count_root(11), n);
}

/* FUN_0032B0E0, bit 17: pase a la otra banda con los dos fuera de 5160, o separados más de 9472. */
static void test_reception_switch(void) {
    static const struct { float from, to; int sw; } k[] = {
        { 6000.0f, -6000.0f, 1 }, { 4000.0f, -4000.0f, 0 }, { 8000.0f, -2000.0f, 1 }, { 7000.0f, 6000.0f, 0 } };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        setup();
        put(2, 0, 0.0f, k[i].from); put(3, 0, 0.0f, k[i].to);
        ring_push(1, 2, 0, 0); tick(1);
        ring_push(4, 3, 0, 0); tick(1);
        CHECK_EQ(r1_take_reception(), 3);
        CHECK_EQ(r1_reception_switch(), k[i].sw);
    }
}

static void test_root10_21(void) {
    setup();
    /* el equipo 1 defiende en +x con su línea de fuera de juego en x = 6000 (lado 1: su propio marco es el de -x, así que la línea se guarda tal cual) */
    set_lines(0.0f, 0.0f);
    pokef(A_R1_OFFSIDE_LINE + 4u, 6000.0f);        /* [lado ^ 1] del equipo 0 = lado 1: el 6000 */
    put(3, 0, 7000.0f, 6500.0f);
    /* el 3 (último tercio no: x = 7000 < 7680) da un pase de tipo 4 tras un toque del 2; la línea (6000) < 7000 + 512: bit 6 */
    ring_push(5, 2, 0, 0);
    ring_push(1, 3, 4, 0); tick(1);
    CHECK_EQ(count_root(10), 1);
    const p2_ctx *c = &g_calls[g_ncalls - 1].c;
    CHECK_EQ(g_calls[g_ncalls - 1].root, 10);
    CHECK(bit(c, 6)); CHECK(!bit(c, 25)); CHECK(bit(c, 30)); CHECK(!bit(c, 31)); CHECK(bit(c, 0));
    CHECK(!bit(c, 7)); CHECK(bit(c, 8)); CHECK(bit(c, 9)); CHECK(bit(c, 23)); CHECK(bit(c, 28));
    CHECK_EQ(count_root(21), 0);
    /* el golpe anterior también era de tipo 4 (y sin la marca &1): bit 31 */
    ring_push(1, 2, 4, 0); ring_push(1, 3, 4, 0); tick(1);
    CHECK_EQ(count_root(10), 2);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 31));
    /* un jugador del equipo 1 (lado 1): su línea es la del lado 0, en SU marco (x * -1) */
    put(15, 1, -7000.0f, 0.0f);
    set_lines(-6000.0f, 6000.0f);
    ring_push(5, 14, 0, 0); ring_push(1, 15, 4, 0); tick(1);
    CHECK_EQ(count_root(10), 3);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 6));      /* (-6000) * (-1) = 6000 < 7000 + 512 */
    /* el receptor "partió la defensa": la línea del rival está por detrás y está centrado: Ah, partir una defensa en 2 (7 y 6) */
    setup();
    set_lines(0.0f, 5000.0f);
    put(3, 0, 6000.0f, 0.0f);
    ring_push(5, 2, 0, 0); ring_push(1, 3, 4, 0); tick(1);
    c = &g_calls[g_ncalls - 1].c;
    CHECK(bit(c, 6)); CHECK(bit(c, 7)); CHECK(bit(c, 26)); CHECK(!bit(c, 8));
    /* con la línea del rival MÁS ADELANTE (x + 512 <= línea) el bit 6 se apaga */
    setup();
    set_lines(0.0f, 8000.0f);
    put(3, 0, 6000.0f, 0.0f);
    ring_push(5, 2, 0, 0); ring_push(1, 3, 4, 0); tick(1);
    c = &g_calls[g_ncalls - 1].c;
    CHECK(!bit(c, 6)); CHECK(bit(c, 25)); CHECK(!bit(c, 30)); CHECK(!bit(c, 31));

    /* la 10 calla, sin línea rival (bit 25) y fuera del último tercio: se arma la 21, que espera sin plazo */
    setup();
    set_lines(0.0f, 8000.0f);
    put(3, 0, 3000.0f, 0.0f);
    g_reply[10] = 0;
    ring_push(5, 2, 0, 0); ring_push(1, 3, 4, 0); tick(1);
    CHECK_EQ(count_root(10), 1);
    CHECK_EQ(count_root(21), 0);
    tick(2000);                                    /* más de 30 s: el PS2 no la cancela */
    put(3, 0, 9000.0f, 6000.0f);
    tick(1);
    CHECK_EQ(count_root(21), 1);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 0)); CHECK(bit(&g_calls[g_ncalls - 1].c, 1)); CHECK(!bit(&g_calls[g_ncalls - 1].c, 2)); CHECK(!bit(&g_calls[g_ncalls - 1].c, 3));
    tick(3);
    CHECK_EQ(count_root(21), 1);                   /* una sola vez */

    /* la tarea sigue al ÚLTIMO que tocó el balón, sea de quien sea */
    setup();
    set_lines(0.0f, 8000.0f);
    put(3, 0, 3000.0f, 0.0f);
    g_reply[10] = 0;
    ring_push(5, 2, 0, 0); ring_push(1, 3, 4, 0); tick(1);
    put(16, 1, -9000.0f, -6000.0f);                /* un rival, en su último tercio (x * -1 = 9000) y z * -1 = 6000 */
    touch_by(16); tick(1);
    CHECK_EQ(count_root(21), 1);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 0)); CHECK(bit(&g_calls[g_ncalls - 1].c, 1)); CHECK(!bit(&g_calls[g_ncalls - 1].c, 2));

    /* si nadie tiene el balón (último toque 0) la tarea acaba sin hablar */
    setup();
    set_lines(0.0f, 8000.0f);
    put(3, 0, 3000.0f, 0.0f);
    g_reply[10] = 0;
    ring_push(5, 2, 0, 0); ring_push(1, 3, 4, 0); tick(1);
    touch_by(0); tick(1);
    touch_by(3); put(3, 0, 9000.0f, 6000.0f); tick(2);
    CHECK_EQ(count_root(21), 0);

    /* si la 10 habla, la 21 no se arma */
    setup();
    set_lines(0.0f, 8000.0f);
    put(3, 0, 3000.0f, 0.0f);
    g_reply[10] = 2;
    ring_push(5, 2, 0, 0); ring_push(1, 3, 4, 0); tick(1);
    put(3, 0, 9000.0f, 6000.0f); tick(2);
    CHECK_EQ(count_root(21), 0);

    /* el toque anterior fue de un rival: ni la 10 ni la 21 */
    setup();
    set_lines(0.0f, 8000.0f);
    put(3, 0, 3000.0f, 0.0f);
    ring_push(5, 14, 0, 0); ring_push(1, 3, 4, 0); tick(1);
    CHECK_EQ(count_root(10), 0);
    /* un centro (sub 7) no lanza nada */
    ring_push(5, 2, 0, 0); ring_push(1, 3, 7, 0); tick(1);
    CHECK_EQ(count_root(10) + count_root(11) + count_root(15), 0);
}

static void test_root15(void) {
    setup();
    put(2, 0, 3000.0f, 3000.0f); put(3, 0, 8000.0f, -6000.0f);
    /* un pase hacia delante (ángulo 0) del 2, que está en x > 0, arma la tarea; el siguiente toque es la recepción del 3 */
    set_lines(0.0f, 0.0f);
    ring_push(5, 2, 0, 0);
    ring_push(1, 2, 5, 0); tick(1);
    CHECK_EQ(count_root(15), 0);
    ring_push(5, 3, 0, 0); tick(1);
    CHECK_EQ(count_root(15), 1);
    const p2_ctx *c = &g_calls[g_ncalls - 1].c;
    CHECK(bit(c, 0)); CHECK(!bit(c, 1)); CHECK(!bit(c, 3)); CHECK(bit(c, 4));
    /* bit 2: el segundo jugador principal (0x08A2F61A) está en el lado contrario */
    ring_push(1, 2, 5, 0); tick(1);
    poke8(A_R1_SECOND_CARRIER, 5); put(5, 0, 0.0f, 4000.0f);
    ring_push(5, 3, 0, 0); tick(1);
    CHECK_EQ(count_root(15), 2);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 2));
    /* con la voz ocupada el bit 0 no se enciende */
    g_idle = 0;
    ring_push(1, 2, 5, 0); tick(1);
    ring_push(5, 3, 0, 0); tick(1);
    CHECK_EQ(count_root(15), 3);
    CHECK(!bit(&g_calls[g_ncalls - 1].c, 0));
    g_idle = 1;
    /* el toque que llega es de un rival (tipo 5): también habla (el PS2 no mira el equipo), con su posición en su marco */
    put(15, 1, -5000.0f, 0.0f);
    ring_push(1, 2, 5, 0); tick(1);
    ring_push(5, 15, 0, 0); tick(1);
    CHECK_EQ(count_root(15), 4);
    CHECK(!bit(&g_calls[g_ncalls - 1].c, 0));      /* en su marco x = 5000: no es el último tercio */
    /* si el toque que llega no es una recepción (otro golpe), se consume sin hablar */
    ring_push(1, 2, 5, 0); tick(1);
    ring_push(1, 15, 5, 0x8000); tick(1);
    ring_push(5, 3, 0, 0); tick(1);
    CHECK_EQ(count_root(15), 4);
    /* un pase hacia atrás (ángulo 0x8000), uno desde el campo propio (x <= 0) o de tipo 9..15 no lo arman */
    ring_push(1, 2, 5, 0x8000); tick(1);
    ring_push(5, 3, 0, 0); tick(1);
    put(2, 0, -3000.0f, 0.0f);
    ring_push(1, 2, 5, 0); tick(1);
    ring_push(5, 3, 0, 0); tick(1);
    put(2, 0, 3000.0f, 0.0f);
    ring_push(1, 2, 9, 0); tick(1);
    ring_push(5, 3, 0, 0); tick(1);
    CHECK_EQ(count_root(15), 4);
}

static void test_root14(void) {
    setup();
    put(2, 0, -9000.0f, 0.0f); touch_by(2); tick(1);
    r1_clearance();
    put(3, 0, 8500.0f, 2000.0f);                   /* un compañero lo recoge muy adelantado: el primer toque nuevo, una recepción */
    ring_push(5, 3, 0, 0); tick(1);
    CHECK_EQ(count_root(14), 1);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 0));
    /* solo el primer toque tras el despeje */
    put(4, 0, 9000.0f, 0.0f); ring_push(5, 4, 0, 0); tick(1);
    CHECK_EQ(count_root(14), 1);
    /* un rival lo recoge junto a su propia portería (x > 7961 en su marco: raw < -7961) */
    r1_clearance();
    put(15, 1, -8500.0f, 0.0f); ring_push(5, 15, 0, 0); tick(1);
    CHECK_EQ(count_root(14), 2);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 0));
    /* lo coge uno en su campo: la raíz se juega sin el bit 0 (el guion calla) y la espera se consume */
    r1_clearance();
    put(5, 0, 0.0f, 0.0f); ring_push(5, 5, 0, 0); tick(1);
    CHECK_EQ(count_root(14), 3);
    CHECK(!bit(&g_calls[g_ncalls - 1].c, 0));
    put(6, 0, 9000.0f, 0.0f); ring_push(5, 6, 0, 0); tick(1);
    CHECK_EQ(count_root(14), 3);
    /* el primer toque no es una recepción (un golpe): se consume sin hablar */
    r1_clearance();
    put(7, 0, 9000.0f, 0.0f); ring_push(1, 7, 5, 0); tick(1);
    ring_push(5, 7, 0, 0); tick(1);
    CHECK_EQ(count_root(14), 3);
    /* caduca a los 6 s */
    r1_clearance();
    tick(400);
    put(7, 0, 9000.0f, 0.0f); ring_push(5, 7, 0, 0); tick(1);
    CHECK_EQ(count_root(14), 3);
    /* un toque de tipo 2 (despeje) en el anillo la arma sin el director, y sin plazo */
    put(9, 0, -9000.0f, 0.0f); ring_push(2, 9, 0, 0); tick(1);
    tick(1200);
    put(10, 0, 8500.0f, 0.0f); ring_push(5, 10, 0, 0); tick(1);
    CHECK_EQ(count_root(14), 4);
    CHECK(bit(&g_calls[g_ncalls - 1].c, 0));
    /* con la máscara apagada no habla */
    r1_set_mask(R1_ROOT_ALL & ~R1_ROOT_14);
    r1_clearance();
    put(8, 0, 9000.0f, 0.0f); ring_push(5, 8, 0, 0); tick(1);
    CHECK_EQ(count_root(14), 4);
}

static void stop_play(int cause, int restart) {
    poke8(A_STOP_CAUSE, (uint8_t)cause); poke8(A_RESTART_TYPE, (uint8_t)restart);
    poke8(A_PHASE + 1, 10);
    tick(1);
}
static void test_root18(void) {
    setup();
    put(2, 0, 3000.0f, 0.0f);
    ring_push(1, 2, 5, 0); tick(30);                          /* pase raso */
    stop_play(3, 2);                                          /* sale por la línea de meta: saque de puerta */
    CHECK_EQ(count_root(18), 1);
    const p2_ctx *c = &g_calls[g_ncalls - 1].c;
    CHECK(bit(c, 2)); CHECK(bit(c, 3)); CHECK(!bit(c, 4));
    /* saque de banda */
    setup();
    put(2, 0, 3000.0f, 0.0f);
    ring_push(1, 2, 5, 0); tick(30);
    stop_play(3, 1);
    CHECK_EQ(count_root(18), 1);
    c = &g_calls[g_ncalls - 1].c;
    CHECK(bit(c, 2)); CHECK(!bit(c, 3)); CHECK(bit(c, 4));
    /* córner: no cuenta */
    setup();
    ring_push(1, 2, 5, 0); tick(30);
    stop_play(3, 3);
    CHECK_EQ(count_root(18), 0);
    /* el último golpe fue un tiro (sub 6): no */
    setup();
    ring_push(1, 2, 6, 0); tick(30);
    stop_play(3, 2);
    CHECK_EQ(count_root(18), 0);
    /* un pase raso precedido de un golpe de tipo 4 tampoco (FUN_00341390 sobre el toque anterior) */
    setup();
    ring_push(1, 2, 4, 0); ring_push(1, 3, 5, 0); tick(30);
    stop_play(3, 2);
    CHECK_EQ(count_root(18), 0);
    /* pasaron más de 3 s desde el golpe */
    setup();
    ring_push(1, 2, 5, 0); tick(200);
    stop_play(3, 2);
    CHECK_EQ(count_root(18), 0);
    /* un gol no cuenta, ni una falta */
    setup();
    ring_push(1, 2, 5, 0); tick(30);
    stop_play(4, 4);
    CHECK_EQ(count_root(18), 0);
}

/* Raíces 7, 8 y 32 (0.33): las lanza el anillo como el PS2 (docs/raices/implementables.md). */
static void ring_kick(int player, int sub, int angle, int target, uint32_t dist2) {
    ring_push(1, player, sub, angle);
    poke8(R2_RING + R2E_SUB8, (uint8_t)target);
    poke32(R2_RING + 0x2Cu, dist2);
    tick(1);
}
static void test_roots_7_8_32(void) {
    /* raíz 8: el golpeo de subtipo 4; bit 2 si el balón cae más allá de la línea rival (que pasa de 3840) sin llegar al último tercio */
    setup();
    put(5, 0, 0.0f, 0.0f);
    set_lines(12000.0f, 5000.0f);                  /* la línea del equipo 1 (rival del 5) en x = 5000 */
    poke32(A_R1_BALL_TARGET, 6000); poke32(A_R1_BALL_TARGET + 4u, 0);
    ring_push(5, 4, 1, 0); tick(1);                /* el anterior, un compañero */
    g_ncalls = 0;
    ring_kick(5, 4, 0x0100, 8, 0x3000000u);
    CHECK_EQ(count_root(8), 1);
    for (int i = 0; i < g_ncalls; i++) if (g_calls[i].root == 8) {
        CHECK(bit(&g_calls[i].c, 0)); CHECK(bit(&g_calls[i].c, 2)); CHECK(bit(&g_calls[i].c, 4)); CHECK(!bit(&g_calls[i].c, 5));
    }
    /* el balón cae en el último tercio: el bit 2 lo decide una función de game.ovl sin portar, queda apagado */
    poke32(A_R1_BALL_TARGET, 9000);
    g_ncalls = 0;
    ring_kick(5, 4, 0x0100, 8, 0x3000000u);
    for (int i = 0; i < g_ncalls; i++) if (g_calls[i].root == 8) CHECK(!bit(&g_calls[i].c, 2));
    /* +0x30 & 0xF == 3: ni la 8 ni la 7 */
    g_ncalls = 0;
    ring_push(1, 5, 4, 0); poke8(R2_RING + 0x30u, 3); tick(1);
    CHECK_EQ(count_root(8), 0);
    /* un centro (subtipo 7) o un golpeo de subtipo 9: ninguna */
    g_ncalls = 0;
    ring_kick(5, 7, 0, 8, 0); ring_kick(5, 9, 0, 8, 0);
    CHECK_EQ(count_root(8), 0); CHECK_EQ(count_root(7), 0);

    /* raíz 7: un pase corto (subtipo 1) en el medio campo, hacia atrás (sector 3) */
    setup();
    put(5, 0, 0.0f, 0.0f); put(8, 0, -2000.0f, 0.0f);
    ring_push(5, 5, 1, 0); tick(1);
    g_ncalls = 0;
    ring_kick(5, 1, 0x8000, 8, 0x100000u);
    CHECK_EQ(count_root(7), 1);
    { const p2_ctx *c = last_ctx(); CHECK_EQ(last_root(), 7); CHECK(bit(c, 0)); CHECK(bit(c, 8)); CHECK(bit(c, 17)); CHECK(!bit(c, 18)); CHECK(!bit(c, 1)); }
    /* hacia el portero: bit 1; largo: 18 */
    g_ncalls = 0;
    ring_kick(5, 1, 0x8000, 1, 0x3000000u);
    { const p2_ctx *c = last_ctx(); CHECK(bit(c, 1)); CHECK(bit(c, 18)); CHECK(!bit(c, 17)); }
    /* en el último tercio la puerta se cierra: solo el bit 0 */
    put(5, 0, 9000.0f, 0.0f);
    g_ncalls = 0;
    ring_kick(5, 1, 0x8000, 8, 0x100000u);
    { const p2_ctx *c = last_ctx(); CHECK(bit(c, 0)); CHECK(!bit(c, 8)); CHECK(!bit(c, 17)); }
    /* pases seguidos: el receptor previsto es el que golpeó antes (bit 2 con dos) */
    setup();
    put(5, 0, 0.0f, 0.0f); put(8, 0, -500.0f, 0.0f);
    ring_kick(8, 1, 0x0100, 5, 0x100000u);
    ring_kick(5, 1, 0x0100, 8, 0x100000u);
    g_ncalls = 0;
    ring_kick(8, 1, 0x0100, 5, 0x100000u);
    CHECK(bit(last_ctx(), 2));

    /* raíz 32: un toque de cabeza (estado 0x10) que no es un tiro; bit 1 si el anterior también fue de cabeza */
    setup();
    put(5, 0, 0.0f, 0.0f);
    g_ncalls = 0;
    ring_push(4, 5, 0, 0); poke8(R2_RING + R2E_STATE, 0x10); tick(1);
    CHECK_EQ(count_root(32), 1); CHECK(bit(last_ctx(), 0)); CHECK(!bit(last_ctx(), 1));
    ring_push(5, 5, 0, 0); poke8(R2_RING + R2E_STATE, 0x10); tick(1);   /* (dos de tipo 4 seguidos no son un toque nuevo para FUN_0031B900) */
    CHECK(bit(last_ctx(), 1));
    g_ncalls = 0;
    ring_push(3, 5, 0, 0); poke8(R2_RING + R2E_STATE, 0x10); tick(1);   /* un tiro de cabeza es de la raíz 33 */
    CHECK_EQ(count_root(32), 0);
}

/* raíz 16: el equipo 0 lleva el balón en campo rival y solo quedan dos defensas por delante de él */
static void counter_scene(void) {
    setup();
    for (int i = 1; i <= 22; i++) { poke32(g_chara(i) + 4u, 0x09120000u); poke8(g_chara(i), (uint8_t)i); }
    poke8(0x0912002Cu, 1);
    poke8(0x08A2F667u, 1); poke8(0x08A2F668u, 1);
    pokef(0x08A2F690u, 0.0f); pokef(0x08A2F694u, 0.0f);
    put(5, 0, 3000.0f, 0.0f); set_ball(3000.0f, 0.0f, 0); touch_by(5);
    poke32(0x08A2F738u, 3000);                    /* destino del balón */
    for (int i = 12; i <= 22; i++) put(i, 1, -2000.0f, 0.0f);
    put(12, 1, 9000.0f, 0.0f); put(13, 1, 5000.0f, 0.0f);
}
static void test_root16(void) {
    counter_scene();
    CHECK(!r1_counter_attack(0));                 /* sin byte 0x090B3127 ni jugador libre */
    poke8(0x090B3127u, 1);
    CHECK(r1_counter_attack(0));
    pokef(BALL + BALL_POS + 8u, 5161.0f); CHECK(!r1_counter_attack(0));
    pokef(BALL + BALL_POS + 8u, 0.0f);
    put(14, 1, 4000.0f, 0.0f); CHECK(!r1_counter_attack(0));       /* tres por delante del balón */
    put(14, 1, -2000.0f, 0.0f);
    poke32(0x08A2F738u, 7000); CHECK(!r1_counter_attack(0));       /* destino más allá de 6016 */
    poke32(0x08A2F738u, (uint32_t)-4000); CHECK(!r1_counter_attack(0));
    poke32(0x08A2F738u, 3000);

    /* el vigilante no habla antes de 300 ticks (300 vblanks a 60) y luego como mucho una vez cada 300 */
    poke8(0x08A2F619u, 5); poke8(0x08A2F712u, 1); touch_by(5);
    g_ncalls = 0; tick(290); CHECK_EQ(count_root(16), 0);
    tick(20); CHECK_EQ(count_root(16), 1);
    tick(290); CHECK_EQ(count_root(16), 1);
    tick(20); CHECK_EQ(count_root(16), 2);
    poke8(A_SCENE_LOCK, 1); tick(700); CHECK_EQ(count_root(16), 2);
}

/* raíz 23: las consultas del juego son dobles de prueba */
static int g_tk_ok = 1, g_tk_res;
static uint32_t g_tk_rec;
static int fake_ok(uint32_t rec) { g_tk_rec = rec; return g_tk_ok; }
static int fake_result(uint32_t rec) { g_tk_rec = rec; return g_tk_res; }
/* el 13 (equipo 1) le entra al 2 (equipo 0) */
static void tackle_scene(int kind) {
    setup();
    r1_set_tackle_queries(fake_ok, fake_result);
    g_tk_ok = 1; g_tk_res = 0;
    ring_push(5, 2, 0, 0); tick(1);
    ring_push(10, 13, 0, 0); poke8(R2_RING + R2E_FLAGS, (uint8_t)kind); tick(1);
    g_ncalls = 0;
}
static void test_root23(void) {
    tackle_scene(1);
    tick(5);
    CHECK_EQ(count_root(23), 0);                     /* la entrada no ha acabado */
    CHECK(g_tk_rec == g_chara(13));
    g_tk_res = 1; tick(1);
    CHECK_EQ(count_root(23), 1);
    CHECK_EQ(bit(last_ctx(), 1), 0);                 /* sin toque posterior, el toque 0 es del que entra */
    CHECK_EQ(bit(last_ctx(), 8), 1);
    CHECK_EQ(bit(last_ctx(), 0), 0);
    tick(5);
    CHECK_EQ(count_root(23), 1);                     /* una sola vez */

    tackle_scene(4);                                 /* +0x24 fuera de 1..3 */
    g_tk_res = 1; tick(3);
    CHECK_EQ(count_root(23), 0);

    tackle_scene(2);
    r1_note_interception_said();                     /* rec+0x14: 30 ticks */
    g_tk_res = 2; tick(1);
    CHECK_EQ(count_root(23), 0);

    tackle_scene(3);
    r1_note_shot_said(); g_tk_res = 0xFF; tick(1);
    CHECK_EQ(count_root(23), 0);

    tackle_scene(1);                                  /* reloj parado: aún corre 3 ticks, como en el PS2 */
    poke8(A_R2_RESTART_FL, 2); tick(2); g_tk_res = 1; tick(1);
    CHECK_EQ(count_root(23), 1);

    tackle_scene(1);
    poke8(A_R2_RESTART_FL, 2); tick(3); g_tk_res = 1; tick(1);  /* al cuarto ya está borrada */
    CHECK_EQ(count_root(23), 0);
    poke8(A_R2_RESTART_FL, 0); tick(3);
    CHECK_EQ(count_root(23), 0);                      /* y no resucita */

    tackle_scene(1);
    poke8(A_PHASE + 1, 10); g_tk_res = 1; tick(1);    /* otra subfase con el reloj en marcha: sigue viva */
    CHECK_EQ(count_root(23), 1);
    r1_set_tackle_queries(0, 0);
}

static void test_mask(void) {
    setup();
    r1_set_mask(0);
    put(2, 0, 3000.0f, 0.0f); put(3, 0, 8000.0f, 1000.0f);
    ring_push(5, 2, 0, 0); ring_push(1, 3, 3, 0); tick(1);
    stop_play(3, 2);
    r1_prematch(&HOST, 0);
    CHECK_EQ(g_ncalls, 0);
}

/* Raíz 71: cambio pedido, balón en el medio y voz libre; una vez por tramo de juego y en 1 de cada 5 sorteos. */
static void setup71(void) {
    setup();
    poke8(A_CLK_PERIOD, 0); poke8(A_CLK_BASEMIN, 0); poke32(A_CLK_START, 162000); pokef(A_CLK_SCALE, 18.0f / 6.0f);
    poke32(A_CLK_REMAIN, 100000); poke8(A_CLK_ACTIVE, 1); poke8(A_CLK_DUR, 5); poke8(A_CLOCK_UNIT, 60);
    poke8(A_PAD_MODE, 3);
    poke8(A_R71_QUEUE, 1);
    g_ncalls = 0;
}
static void test_root71(void) {
    printf("  raíz 71: jugadores calentando\n");
    int said = 0;
    srand(7);
    for (int i = 0; i < 500; i++) { setup71(); tick(60); CHECK(count_root(71) <= 1); said += count_root(71); }
    CHECK(said > 60 && said < 140);                            /* 20 % */
    int seed = 0;                                              /* una semilla que acierte, para las puertas */
    for (; seed < 100; seed++) { srand(seed); if (rand() % 100 >= 80) break; }
#define GATE(stmt, want) do { setup71(); stmt; srand(seed); tick(10); CHECK_EQ(count_root(71), want); } while (0)
    GATE((void)0, 1);
    GATE(poke8(A_R71_QUEUE, 0), 0);
    GATE(set_ball(8000.0f, 0.0f, 0), 0);
    GATE(set_ball(0.0f, 9000.0f, 0), 0);
    GATE(poke32(A_R71_X_GATE, 8000), 0);
    GATE(poke32(A_R71_X_GATE, 32767), 1);
    GATE(g_idle = 0, 0);
    GATE(poke32(A_CLK_REMAIN, 0), 0);
    GATE(poke8(A_PAD_MODE, 0), 0);                             /* sin mandos, decide FUN_00C32210 (aquí, nada pedido) */
    GATE((poke8(A_PAD_MODE, 0), poke8(A_R71_TEAM + 1, 2)), 0); /* pedido, pero con cambios en cola y ninguno en el menú */
    GATE((poke8(A_PAD_MODE, 0), poke8(A_R71_TEAM + 1, 2), poke32(A_R71_TEAM + 0xC, 1), poke8(A_R71_TEAM + 0x16, 1),
          poke8(A_R71_TEAM + 0x1A, 3), poke8(A_R71_TEAM + 0x21, 14), poke8(A_R71_SUBS + 0x52, 3), poke8(A_R71_SUBS + 0x53, 14)), 1);
#undef GATE
}
static void test_root72(void) {
    tackle_scene(1);                                  /* partido en marcha, estado limpio */
    const uint32_t shown = 0x09200000u, info = 0x09200010u;
    poke32(A_R72_SHOWN, shown); poke32(A_R72_INFO, info);
    poke8(shown, 2); poke16(info, 1u | 2u | 0x80u);   /* cambia el equipo 0; bandera 7 = equipo 1 */
    poke16(info, 1u | 2u);
    poke8(info + 6, 1); poke8(A_R72_DONE, 1); poke8(A_R72_MAX, 3);
    tick(3);
    CHECK_EQ(count_root(72), 0);                      /* sin la escena del cambio no habla */
    poke8(A_PHASE + 1, 12); poke8(A_R72_SUBSTATE, 15); tick(5);
    CHECK_EQ(count_root(72), 1);                      /* una vez por escena */
    CHECK_EQ(bit(last_ctx(), 0x9D), 1);
    CHECK_EQ(bit(last_ctx(), 0x9C), 0);
    CHECK_EQ(bit(last_ctx(), 2), 0);
    poke8(A_PHASE + 1, 1); tick(2);
    poke16(info, 1u | 2u | 4u);                       /* otra escena: cambian los dos */
    poke8(info + 6, 2); poke8(A_R72_DONE, 3);
    poke8(A_PHASE + 1, 12); tick(2);
    CHECK_EQ(count_root(72), 2);
    CHECK_EQ(bit(last_ctx(), 2), 1);
    CHECK_EQ(bit(last_ctx(), 0x98), 1);
    CHECK_EQ(bit(last_ctx(), 0x99), 1);
    CHECK_EQ(bit(last_ctx(), 0x9B), 1);
    CHECK_EQ(bit(last_ctx(), 0x43), 0);
    poke8(A_PHASE + 1, 1); tick(2);
    poke16(info, 1u | 2u | 0x20u);                    /* cambio por lesión */
    poke8(A_PHASE + 1, 12); tick(2);
    CHECK_EQ(bit(last_ctx(), 0x43), 1);
    CHECK_EQ(bit(last_ctx(), 0x45), 1);
    CHECK_EQ(bit(last_ctx(), 0x44), 0);

    const uint32_t out = A_R72_PLAYERS + 5u * 0x348u;
    poke8(info + 2, 5); poke8(info + 3, 14); poke8(info + 5, 12);   /* entra un delantero */
    poke8(out + R72_P_YELLOW, 1);
    const uint32_t st = 0x09200100u;
    poke32(A_TEAM_STATS_PTR, st); poke16(st + 8u, 0); poke16(st + TEAM_STATS_SIZE + 8u, 0); /* el equipo 0 gana 1-0 */
    poke8(A_PHASE + 1, 1); tick(2); poke8(A_PHASE + 1, 12); tick(2);
    CHECK_EQ(bit(last_ctx(), 0x49), 1);
    CHECK_EQ(bit(last_ctx(), 0x4E), 1);
    CHECK_EQ(bit(last_ctx(), 0x4D), 1);
    CHECK_EQ(bit(last_ctx(), 0x20), 0);               /* 0-0: sin ventaja; frases de empate */
    CHECK_EQ(bit(last_ctx(), 0x5A), 1);
    CHECK_EQ(bit(last_ctx(), 0x0B), 1);
    CHECK_EQ(bit(last_ctx(), 0x0D), 1);
    CHECK_EQ(bit(last_ctx(), 0x10), 0);
    CHECK_EQ(bit(last_ctx(), 0x0A), 0);               /* la lesión apaga el grupo */

    poke16(st + 8u, 1); poke16(st + TEAM_STATS_SIZE + 8u, 0);
    poke8(A_PHASE + 1, 1); tick(2); poke8(A_PHASE + 1, 12); tick(2);
    CHECK_EQ(bit(last_ctx(), 0x20), 1);
    CHECK_EQ(bit(last_ctx(), 0x5A), 1);
    CHECK_EQ(bit(last_ctx(), 0x0B), 0);
    poke8(A_PAD_MODE, 2); poke8(A_R72_RECORDS + 4u, 2);                 /* mandos 2 (lado 1) y motivo 2 del equipo 0, que cambia */
    poke8(A_PHASE + 1, 1); tick(2); poke8(A_PHASE + 1, 12); tick(2);
    CHECK_EQ(bit(last_ctx(), 0x68), 1);
    CHECK_EQ(bit(last_ctx(), 0x6A), 1);
    poke8(A_PAD_MODE, 1);                             /* mandos 1 (lado 0, el mismo que cambia): sin frase */
    poke8(A_PHASE + 1, 1); tick(2); poke8(A_PHASE + 1, 12); tick(2);
    CHECK_EQ(bit(last_ctx(), 0x68), 0);

    /* perdiendo y sale un defensa (puesto 3): bits de rendimiento; aquí, seis faltas en el hueco 2 */
    poke8(A_R72_RECORDS + 4u, 0); poke16(st + 8u, 0); poke16(st + TEAM_STATS_SIZE + 8u, 1);
    poke8(info + 4, 3);
    poke8(ML_LINEUP + 5u, 2); poke16(st + 2u * 0x28u + R72_S_FOULS, 6);
    poke16(ML_COUNT, 0);
    poke8(A_PHASE + 1, 1); tick(2); poke8(A_PHASE + 1, 12); tick(2);
    CHECK_EQ(bit(last_ctx(), 0x70), 1);
    CHECK_EQ(bit(last_ctx(), 0x7E), 1);
    CHECK_EQ(bit(last_ctx(), 0x80), 1);
    CHECK_EQ(bit(last_ctx(), 0x20), 0);
    poke16(st + 2u * 0x28u + R72_S_FOULS, 5);                /* con cinco no llega */
    poke8(A_PHASE + 1, 1); tick(2); poke8(A_PHASE + 1, 12); tick(2);
    CHECK_EQ(bit(last_ctx(), 0x70), 0);
    CHECK_EQ(bit(last_ctx(), 0x80), 0);
    poke8(info + 4, 6); poke16(st + 2u * 0x28u + R72_S_FOULS, 6);   /* un medio: las faltas no cuentan */
    poke8(A_PHASE + 1, 1); tick(2); poke8(A_PHASE + 1, 12); tick(2);
    CHECK_EQ(bit(last_ctx(), 0x85), 1);
    CHECK_EQ(bit(last_ctx(), 0x7E), 0);
    CHECK_EQ(bit(last_ctx(), 0x70), 0);
    CHECK_EQ(bit(last_ctx(), 0x10), 1);               /* 0-1: derrota */
    CHECK_EQ(bit(last_ctx(), 0x0A), 0);
}

int main(void) {
    test_pure();
    test_root5();
    test_root12();
    test_root11();
    test_root10_21();
    test_root14();
    test_reception_switch();
    test_root15();
    test_root18();
    test_roots_7_8_32();
    test_root16();
    test_root23();
    test_root72();
    test_root71();
    test_mask();
    printf(g_failures ? "test_roots_r1: FALLÓ (%d)\n" : "test_roots_r1: OK\n", g_failures);
    return g_failures != 0;
}
