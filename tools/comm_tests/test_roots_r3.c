/* Prueba de las raíces de faltas y tiros libres (src/roots_r3.c) con una RAM falsa: se recrea la secuencia de una falta
 * en las direcciones que lee el módulo y se comprueba qué raíz pide y con qué bits. */
#include <stdio.h>
#include <string.h>

#include "../../runtime/common/comm/pes6.h"
#include "../../runtime/common/comm/roots_r3.h"
#include "game_support.h"

#define MAX_SAY 16
static struct { int root; int bits[32]; int n; } g_say[MAX_SAY];
static int g_nsay;
static int g_n47, g_bits47[32], g_nb47;
static int fake_say(int root, const int *bits, int nbits) {
    if (root == 47) {                                  /* la 47 sale con la primera línea de la falta: se anota aparte */
        g_n47++; g_nb47 = nbits;
        for (int i = 0; i < nbits && i < 32; i++) g_bits47[i] = bits[i];
        return 1;
    }
    if (g_nsay < MAX_SAY) {
        g_say[g_nsay].root = root;
        g_say[g_nsay].n = nbits;
        for (int i = 0; i < nbits && i < 32; i++) g_say[g_nsay].bits[i] = bits[i];
        g_nsay++;
    }
    return 1;
}
static int fake_idle(void) { return 1; }

static int has(int i, int bit) {
    for (int k = 0; k < g_say[i].n; k++) if (g_say[i].bits[k] == bit) return 1;
    return 0;
}

#define SHEET(team, slot) (A_SHEETS + (uint32_t)(team) * SHEET_TEAM_SIZE + (uint32_t)(slot) * SHEET_SIZE)

static void set_flag(unsigned n, int on) {
    const uint32_t a = n < 32 ? R3_A_EVFLAGS : R3_A_EVFLAGS + 4;
    const unsigned b = n < 32 ? n : n - 32;
    poke32(a, on ? (mem_r32(a) | (1u << b)) : (mem_r32(a) & ~(1u << b)));
}
static void set_phase(int p0, int p1, int p2, int p3) {
    poke8(A_PHASE, (uint8_t)p0); poke8(A_PHASE + 1, (uint8_t)p1); poke8(A_PHASE + 2, (uint8_t)p2); poke8(A_PHASE + 3, (uint8_t)p3);
}

/* Dos equipos: el 14 es del equipo 0 (ataca hacia +x, dirección +1), el 15 del equipo 1 (dirección -1). */
static void setup(void) {
    ram_reset();
    g_nsay = 0; g_n47 = 0; g_nb47 = 0;
    poke8(g_chara(14) + PLAYER_TEAM, 0); poke8(g_chara(14) + PLAYER_SLOT, 3); poke16(g_chara(14) + R3_PLAYER_DIR, 1);
    poke8(g_chara(5) + PLAYER_TEAM, 1);  poke8(g_chara(5) + PLAYER_SLOT, 4);  poke16(g_chara(5) + R3_PLAYER_DIR, (uint16_t)-1);
    /* tablas de lesiones: factor[1] = 10, tabla[0] = 1 (da 10, leve); factor[2] = 100 (da 100, grave) */
    pokef(R3_A_INJ_FLT + 4, 10.0f); pokef(R3_A_INJ_FLT + 8, 100.0f);
    poke16(R3_A_INJ_U16, 1);
    poke8(R3_A_G_F24, 1);                                        /* FUN_0030DBA0 == 0 */
    poke8(R3_A_FIT_SHEETS + 0xD4, 1); poke8(R3_A_FIT_SHEETS + 0x6900 + 0xD4, 1);   /* FUN_0030F050 == 0 */
    r3_env env = { fake_say, fake_idle, NULL, NULL };
    r3_init(&env);
}

/* La falta de 14 (equipo 0) sobre 5 (equipo 1) con la tarjeta `level`, en (x, z), con el silbato ya sonando. */
static void whistle(int level, float x, float z) {
    poke8(R3_A_CARD_LEVEL, (uint8_t)level);
    poke8(R3_A_FOUL_CULPRIT, 14); poke8(R3_A_FOUL_VICTIM, 5);
    pokef(R3_A_BALL_X, x); pokef(R3_A_BALL_Z, z);
    poke8(R3_A_STOP_DETAIL, 1); poke8(A_STOP_CAUSE, 4); poke8(A_RESTART_TYPE, 4);
    set_phase(4, 10, 0, 0);
    r3_frame();
}
static void to_scene_phase3(void) { poke8(R3_A_SCENE_ID, 2); set_phase(4, 12, 0, 3); r3_frame(); }
static void to_card_step(void) { poke32(R3_A_CUT_FLAGS, 0x20); set_phase(4, 12, 0, 5); r3_frame(); }

static void test_reads(void) {
    setup();
    set_flag(0xD, 1); set_flag(0x20, 1);
    CHECK_EQ(r3_event_flag(0xD), 1); CHECK_EQ(r3_event_flag(0xE), 0); CHECK_EQ(r3_event_flag(0x20), 1);
    CHECK_EQ(r3_event_flag(46), 0);
    /* lesión del 5: bytes (1, 0, 0) -> 10 * 1 = 10 -> leve; (2, 0, 0) -> 100 -> grave; (0, 0, 0) -> 0 -> sana */
    uint32_t rec = SHEET(1, 4) + R3_SHEET_INJURY;
    poke8(rec, 1); CHECK_EQ(r3_injury_level(5), 1);
    poke8(rec, 2); CHECK_EQ(r3_injury_level(5), 2);
    poke8(rec, 0); CHECK_EQ(r3_injury_level(5), 0);
    poke8(rec, 40); CHECK_EQ(r3_injury_level(5), 0);          /* fuera de la tabla */
    poke8(R3_A_CARD_LEVEL, 0); CHECK_EQ(r3_card_level(), 1);
    poke8(R3_A_CARD_LEVEL, 3); CHECK_EQ(r3_card_level(), 3);
    poke8(R3_A_CARD_LEVEL, 9); CHECK_EQ(r3_card_level(), 0);
    /* la falta con el silbato exige fase 0 = 4, causa 4 y saque libre o penalti */
    poke8(R3_A_STOP_DETAIL, 1); poke8(A_STOP_CAUSE, 4); poke8(A_RESTART_TYPE, 4); set_phase(4, 10, 0, 0);
    CHECK_EQ(r3_foul_in_progress(), 1);
    poke8(A_RESTART_TYPE, 5); CHECK_EQ(r3_foul_in_progress(), 1);
    poke8(A_RESTART_TYPE, 1); CHECK_EQ(r3_foul_in_progress(), 0);
    poke8(A_RESTART_TYPE, 4); poke8(A_STOP_CAUSE, 5); CHECK_EQ(r3_foul_in_progress(), 0);   /* fuera de juego: otra raíz */
    poke8(A_STOP_CAUSE, 4); set_phase(3, 10, 0, 0); CHECK_EQ(r3_foul_in_progress(), 0);
}

static void test_yellow_with_injury(void) {
    setup();
    poke8(SHEET(1, 4) + R3_SHEET_INJURY, 1);                    /* la víctima (5) está lesionada: leve */
    set_flag(R3_EVF_YELLOW1, 1);
    whistle(3, -4000.0f, 1000.0f);                               /* falta en el campo del que la comete, fuera del área */
    CHECK_EQ(g_nsay, 0);                                         /* con el silbato aún no sale nada */
    to_scene_phase3();
    CHECK_EQ(g_nsay, 1);
    CHECK_EQ(g_say[0].root, 41);
    CHECK(has(0, 0x2c) == 0);                                    /* no es penalti */
    CHECK(has(0, 0x2f) && has(0, 0x30) && has(0, 0x2d) && !has(0, 0x2e));
    CHECK(has(0, 0x36) && has(0, 0x37) && !has(0, 0x38));
    CHECK(has(0, 0x3b) && !has(0, 0x3a) && !has(0, 0x39) && !has(0, 0x2b));   /* primera amarilla */
    to_scene_phase3();                                           /* la misma fase no repite */
    CHECK_EQ(g_nsay, 1);
    to_card_step();
    CHECK_EQ(g_nsay, 2);
    CHECK_EQ(g_say[1].root, 42);
    CHECK(has(1, 0x3c) && has(1, 0x3d) && has(1, 0x3e) && has(1, 0x41) && has(1, 0x46) && has(1, 0x4a));
    CHECK(!has(1, 0x42) && !has(1, 0x43) && !has(1, 0x3f) && !has(1, 0x40));
    to_card_step();
    CHECK_EQ(g_nsay, 2);
}

static void test_penalty_red(void) {
    setup();
    /* el que comete la falta es el 14 (dirección +1): su área está en x < -9241 */
    whistle(4, -11000.0f, 500.0f);
    poke8(A_RESTART_TYPE, 5);
    to_scene_phase3();
    CHECK_EQ(g_say[0].root, 41);
    CHECK(has(0, 0x2c) && has(0, 0x38) && !has(0, 0x2f));
    CHECK(has(0, 0x39) && has(0, 0x2e) && has(0, 0x31));         /* sin lesión */
    CHECK(has(0, 0x36) && !has(0, 0x2b));
    to_card_step();
    CHECK_EQ(g_say[1].root, 42);
    CHECK(has(1, 0x43) && has(1, 0x44) && has(1, 0x3f) && has(1, 0x42) && has(1, 0x48) && !has(1, 0x3e));
}

static void test_other_team_orientation(void) {
    /* el que comete la falta es del equipo 1 (dirección -1): el mismo punto x = +11000 es SU área */
    setup();
    poke8(R3_A_CARD_LEVEL, 2);
    poke8(R3_A_FOUL_CULPRIT, 5); poke8(R3_A_FOUL_VICTIM, 14);
    pokef(R3_A_BALL_X, 11000.0f); pokef(R3_A_BALL_Z, -800.0f);
    poke8(R3_A_STOP_DETAIL, 1); poke8(A_STOP_CAUSE, 4); poke8(A_RESTART_TYPE, 5); set_phase(4, 10, 0, 0);
    r3_frame();
    to_scene_phase3();
    CHECK(has(0, 0x2c));
    CHECK(has(0, 0x2b));                                         /* aviso (2): nivel menor que 3 */
}

static void test_second_yellow_and_advantage(void) {
    setup();
    set_flag(R3_EVF_ADV_Y2, 1);                                  /* segunda amarilla tras ventaja */
    whistle(3, 2000.0f, 0.0f);
    to_scene_phase3();
    CHECK(has(0, 0x3a) && !has(0, 0x3b));
    /* sin banderas se usa la ficha: 1 amarilla */
    setup();
    poke8(SHEET(0, 3) + R3_SHEET_YELLOWS, 1);
    whistle(3, 2000.0f, 0.0f);
    to_scene_phase3();
    CHECK(has(0, 0x3b) && !has(0, 0x3a));
}

static void test_step_and_kind_bits(void) {
    setup();
    whistle(1, 0.0f, 0.0f);
    poke8(R3_A_CUT_KIND, 8); poke8(R3_A_CUT_STEP, 0x0A);
    to_scene_phase3();
    CHECK(has(0, 0x34) && !has(0, 0x32) && !has(0, 0x35) && !has(0, 0x33));   /* 0x0A no está en la lista de FUN_0030D4E0 */
    CHECK(has(0, 0x2b));
    setup();
    whistle(1, 0.0f, 0.0f);
    poke8(R3_A_CUT_KIND, 6); poke8(R3_A_CUT_STEP, 0x24);
    to_scene_phase3();
    CHECK(has(0, 0x32) && has(0, 0x33));
}

static void test_wrong_scene_and_order(void) {
    setup();
    whistle(3, 0.0f, 0.0f);
    poke8(R3_A_SCENE_ID, 10); set_phase(4, 12, 0, 3); r3_frame();     /* otra escena: nada */
    CHECK_EQ(g_nsay, 0);
    poke8(R3_A_SCENE_ID, 2); poke32(R3_A_CUT_FLAGS, 0x20); set_phase(4, 12, 0, 5); r3_frame();   /* la tarjeta antes de la 41 no vale */
    CHECK_EQ(g_nsay, 0);
    set_phase(4, 12, 0, 3); r3_frame();                               /* ahora sí la 41 */
    CHECK_EQ(g_nsay, 1);
    set_phase(4, 12, 0, 5); r3_frame();                               /* y luego la 42 */
    CHECK_EQ(g_nsay, 2);
    CHECK_EQ(g_say[1].root, 42);
    /* ph3 = 0 no cuenta como paso de tarjeta */
    setup();
    whistle(3, 0.0f, 0.0f);
    to_scene_phase3();
    poke32(R3_A_CUT_FLAGS, 0x20); set_phase(4, 12, 0, 0); r3_frame();
    CHECK_EQ(g_nsay, 1);
    /* sin la bandera 0x20 tampoco */
    poke32(R3_A_CUT_FLAGS, 0x10); set_phase(4, 12, 0, 4); r3_frame();
    CHECK_EQ(g_nsay, 1);
}

static void test_advantage_card44(void) {
    setup();
    poke8(R3_A_ADVANTAGE, 1); poke8(R3_A_CARD_LEVEL, 3); poke8(R3_A_FOUL_CULPRIT, 14);
    poke8(SHEET(0, 3) + R3_SHEET_YELLOWS, 1);
    poke8(R3_A_G_F24, 1);                                        /* FUN_0030DBA0 == 0 */
    poke8(R3_A_FIT_SHEETS + 0xD4, 1); poke8(R3_A_FIT_SHEETS + 0x6900 + 0xD4, 1);   /* los dos equipos completos */
    poke8(R3_A_SCENE_ID, 2); poke32(R3_A_CUT_FLAGS, 0x20); set_phase(4, 12, 0, 3);
    r3_frame(); r3_frame();                                      /* una sola vez */
    CHECK_EQ(g_nsay, 1);
    CHECK_EQ(g_say[0].root, 44);
    CHECK(has(0, 0) && has(0, 4) && has(0, 7) && has(0, 9) && !has(0, 1) && !has(0, 2) && !has(0, 8));
    /* con un equipo por debajo de 7 (FUN_0030F050) no suena */
    setup();
    poke8(R3_A_ADVANTAGE, 1); poke8(R3_A_CARD_LEVEL, 3); poke8(R3_A_G_F24, 1);
    poke8(R3_A_FIT_SHEETS + 0xD4, 0); poke8(R3_A_FIT_SHEETS + 0x6900 + 0xD4, 0);
    poke8(R3_A_SCENE_ID, 2); poke32(R3_A_CUT_FLAGS, 0x20); set_phase(4, 12, 0, 3);
    r3_frame();
    CHECK_EQ(g_nsay, 0);
    /* sin ventaja pendiente no suena */
    setup();
    poke8(R3_A_CARD_LEVEL, 3); poke8(R3_A_SCENE_ID, 2); poke32(R3_A_CUT_FLAGS, 0x20); set_phase(4, 12, 0, 3);
    r3_frame();
    CHECK_EQ(g_nsay, 0);
}

static void test_free_kick_taken50(void) {
    setup();
    whistle(1, 5000.0f, 0.0f);
    to_scene_phase3();
    poke8(R3_A_STOP_DETAIL, 1); poke8(A_RESTART_TYPE, 4); set_phase(4, 14, 0x10, 0); r3_frame();   /* tiro libre colocado */
    const int before = g_nsay;
    CHECK_EQ(g_say[before - 1].root, 48);
    r3_frame();
    CHECK_EQ(g_nsay, before);                                    /* sin sacar no suena */
    poke32(R3_A_RING + 4, 3); poke8(R3_A_RING + 8, 14); poke32(R3_A_RING + 0x1C, 1);
    r3_frame();                                                  /* con la falta pitada no se copia */
    CHECK_EQ(g_nsay, before);
    pokef(g_chara(14) + PLAYER_POS, 8000.0f);
    poke8(R3_A_FK_BIT1, 1);
    set_phase(4, 1, 0, 0); poke8(R3_A_STOP_DETAIL, 0);
    r3_frame(); r3_frame();
    CHECK_EQ(g_nsay, before + 1);
    CHECK_EQ(g_say[before].root, 50);
    CHECK(has(before, 1) && has(before, 3) && has(before, 4) && !has(before, 5));
}

/* los cuatro sitios de FUN_00349350, vistos por las líneas de la raíz 41 (0x2c = área) y las faltas del culpable 14 (dirección +1) */
static void test_foul_zone(void) {
    struct { float x, z, front; int type; } t[] = {
        { -10000.0f, 0.0f, 0.0f, 5 }, { -8000.0f, 0.0f, 8000.0f, 4 }, { -8000.0f, 0.0f, 7000.0f, 3 },
        { 3000.0f, 0.0f, 0.0f, 3 }, { 5000.0f, 0.0f, 0.0f, 2 }, { 0.0f, 9000.0f, 0.0f, 2 },
    };
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        setup();
        poke8(g_chara(1) + R3_PLAYER_SIDE, 1); poke16(g_chara(1) + R3_PLAYER_DIR, (uint16_t)-1);   /* el 14 (>= 12) tiene enfrente al registro 1 */
        pokef(R3_A_TEAM_FRONT + 4, -t[i].front);                  /* el rival ataca hacia -x */
        whistle(1, t[i].x, t[i].z);
        CHECK_EQ(r3_foul_type(), t[i].type);
    }
}

static void test_no_foul_no_output(void) {
    setup();
    poke8(R3_A_SCENE_ID, 2); set_phase(4, 12, 0, 3); poke8(A_STOP_CAUSE, 3); poke8(R3_A_STOP_DETAIL, 1);
    for (int i = 0; i < 5; i++) r3_frame();
    CHECK_EQ(g_nsay, 0);
    poke8(A_STOP_CAUSE, 5); poke8(A_RESTART_TYPE, 4);                 /* fuera de juego */
    for (int i = 0; i < 5; i++) r3_frame();
    CHECK_EQ(g_nsay, 0);
}

static int has47(int bit) { for (int i = 0; i < g_nb47; i++) if (g_bits47[i] == bit) return 1; return 0; }

/* Raíz 47: la clase de falta */
static void test_class47(void) {
    /* sin clase: el 14 (equipo 0) derriba al 5 (equipo 1) en medio campo; sin amarillas, nada que decir (bit 0 apagado) */
    setup();
    pokef(R3_A_TEAM_FRONT + 4, 3000.0f); pokef(R3_A_TEAM_BACK + 0, -1000.0f);         /* lados: el 5 es del lado 1 */
    poke8(g_chara(5) + 0x13, 1); poke8(g_chara(14) + 0x13, 0);
    pokef(g_chara(5) + PLAYER_POS, 0.0f);
    poke8(SHEET(1, 4) + R3_SHEET_FORM, 40);
    whistle(1, 0.0f, 0.0f);
    CHECK_EQ(g_n47, 1);
    CHECK(!has47(0) && !has47(1) && !has47(0x0E) && !has47(0x11));
    whistle(1, 0.0f, 0.0f);
    CHECK_EQ(g_n47, 1);                                                 /* una vez por falta */

    /* clase 1: la víctima es la más adelantada de su lado y la defensa rival está a su altura */
    setup();
    poke8(g_chara(5) + 0x13, 1); poke8(g_chara(14) + 0x13, 0);
    pokef(R3_A_TEAM_FRONT + 4, -2000.0f); pokef(R3_A_TEAM_BACK + 0, -2500.0f);
    pokef(g_chara(5) + PLAYER_POS, -2000.0f);
    poke8(SHEET(1, 4) + R3_SHEET_FORM, 40);
    whistle(1, 0.0f, 0.0f);
    CHECK_EQ(g_n47, 1);
    CHECK(has47(0) && has47(1) && !has47(0x0E));
    /* la defensa rival más lejos de 1280: no es clase 1 */
    setup();
    poke8(g_chara(5) + 0x13, 1); poke8(g_chara(14) + 0x13, 0);
    pokef(R3_A_TEAM_FRONT + 4, -2000.0f); pokef(R3_A_TEAM_BACK + 0, -5000.0f);
    pokef(g_chara(5) + PLAYER_POS, -2000.0f);
    whistle(1, 0.0f, 0.0f);
    CHECK(!has47(1));

    /* clase 2: víctima con la condición alta (>= 0x5B): la raíz no tiene hoja, pero los bits 5 y 6 sí */
    setup();
    poke8(g_chara(5) + 0x13, 1); poke8(g_chara(14) + 0x13, 0);
    pokef(R3_A_TEAM_FRONT + 4, 9000.0f);                                 /* la víctima no es la más adelantada */
    poke8(SHEET(1, 4) + R3_SHEET_FORM, 0x5C);
    whistle(1, 0.0f, 0.0f);
    CHECK(has47(5) && has47(6) && has47(0) && !has47(1));

    /* clase 3: la víctima (el 5, del equipo 1, dirección -1) es el portero y cae en su área: x * -1 < -9241 */
    setup();
    poke8(g_chara(5) + 0x13, 1); poke8(g_chara(14) + 0x13, 0);
    poke8(g_chara(5) + 0x10, 0);
    pokef(g_chara(5) + PLAYER_POS, 12000.0f); pokef(g_chara(5) + PLAYER_POS + 8, 1000.0f);
    poke8(SHEET(1, 4) + R3_SHEET_FORM, 40);
    whistle(1, 0.0f, 0.0f);
    CHECK(has47(0x0E) && has47(0) && !has47(0x11));
    /* si no es el portero (rol distinto de 0) no cuenta */
    setup();
    poke8(g_chara(5) + 0x13, 1); poke8(g_chara(14) + 0x13, 0);
    poke8(g_chara(5) + 0x10, 3);
    pokef(g_chara(5) + PLAYER_POS, 12000.0f);
    poke8(SHEET(1, 4) + R3_SHEET_FORM, 40);
    whistle(1, 0.0f, 0.0f);
    CHECK(!has47(0x0E));

    /* clase 4: el que la comete (14) ya tiene una amarilla */
    setup();
    poke8(g_chara(5) + 0x13, 1); poke8(g_chara(14) + 0x13, 0);
    poke8(g_chara(5) + 0x10, 3);
    poke8(SHEET(0, 3) + R3_SHEET_YELLOWS, 1);
    pokef(R3_A_TEAM_FRONT + 4, 9000.0f);
    poke8(SHEET(1, 4) + R3_SHEET_FORM, 40);
    whistle(1, 0.0f, 0.0f);
    CHECK(has47(0x11) && has47(0) && !has47(0x0E));
    CHECK_EQ(g_n47, 1);
}

/* Los registros de la falta se rellenan después del silbato: la 47 espera a que estén */
/* Raíz 45: el lesionado */
static int find(int root) { for (int i = 0; i < g_nsay; i++) if (g_say[i].root == root) return i; return -1; }

static void test_injury45(void) {
    const uint32_t OBJ = 0x09130000u;
    /* con un lesionado leve (nivel 1) y la escena 0xC en fase 3: bits 0, 4 y la animación */
    setup();
    whistle(1, 0.0f, 0.0f);
    poke8(SHEET(1, 4) + R3_SHEET_INJURY, 1);                           /* el 5 lesión leve */
    poke8(R3_A_SCENE_ID, 0x0C); set_phase(4, 12, 0, 3);
    r3_frame();
    CHECK_EQ(find(45), -1);                                            /* aún no hay lesionado marcado */
    poke8(R3_A_INJURED_ID, 5);
    poke8(R3_A_SCENE_PLAYER, 5); poke32(g_chara(5) + 4, OBJ); poke16(OBJ + 0x30, 0x59C);
    r3_frame();
    CHECK(find(45) >= 0);
    int i = find(45);
    CHECK(has(i, 0) && has(i, 4) && !has(i, 1) && !has(i, 7) && has(i, 0x0B) && !has(i, 0x0C));
    r3_frame();
    CHECK_EQ(find(45), i);                                              /* una sola vez */
    int n = 0; for (int k = 0; k < g_nsay; k++) if (g_say[k].root == 45) n++;
    CHECK_EQ(n, 1);

    /* sano: bit 1; grave: bits 4 y 7; animación 0x59D (nada de 0xB ni 0xC) */
    setup();
    whistle(1, 0.0f, 0.0f);
    poke8(R3_A_INJURED_ID, 5); poke8(R3_A_SCENE_PLAYER, 5); poke32(g_chara(5) + 4, OBJ); poke16(OBJ + 0x30, 0x59D);
    poke8(R3_A_SCENE_ID, 0x0C); set_phase(4, 12, 0, 3); r3_frame();
    i = find(45);
    CHECK(i >= 0 && has(i, 1) && !has(i, 4) && !has(i, 7) && !has(i, 0x0B) && !has(i, 0x0C));
    setup();
    whistle(1, 0.0f, 0.0f);
    poke8(SHEET(1, 4) + R3_SHEET_INJURY, 2);
    poke8(R3_A_INJURED_ID, 5); poke8(R3_A_SCENE_PLAYER, 5); poke32(g_chara(5) + 4, OBJ); poke16(OBJ + 0x30, 0);
    poke8(R3_A_SCENE_ID, 10); set_phase(4, 12, 0, 4); poke32(R3_A_EVFLAGS, 1u << 0x1C); r3_frame();
    i = find(45);
    CHECK(i >= 0 && has(i, 4) && has(i, 7) && !has(i, 1) && has(i, 0x0C) && !has(i, 0x0B));
    /* la escena 10 sin las banderas 0x1C o 0x1D no vale */
    setup();
    whistle(1, 0.0f, 0.0f);
    poke8(R3_A_INJURED_ID, 5);
    poke8(R3_A_SCENE_ID, 10); set_phase(4, 12, 0, 4); r3_frame();
    CHECK_EQ(find(45), -1);
    /* jugador marcado fuera de 1 a 22: no se arma */
    setup();
    whistle(1, 0.0f, 0.0f);
    poke8(R3_A_INJURED_ID, 0x30);
    poke8(R3_A_SCENE_ID, 0x0C); set_phase(4, 12, 0, 3); r3_frame();
    CHECK_EQ(find(45), -1);
    /* a los 20 s se desarma */
    setup();
    whistle(1, 0.0f, 0.0f);
    poke8(R3_A_INJURED_ID, 5);
    set_phase(4, 12, 0, 0); poke8(R3_A_SCENE_ID, 2);
    for (int k = 0; k < 20 * 60 + 5; k++) r3_frame();
    poke8(R3_A_SCENE_ID, 0x0C); set_phase(4, 12, 0, 3); r3_frame();
    CHECK_EQ(find(45), -1);
}

static void test_free_kick(void) {
    setup();
    whistle(1, 5000.0f, 0.0f);
    poke8(A_RESTART_TYPE, 4);
    poke8(R3_A_FK_TAKER, 14);
    set_phase(4, 0x0E, 0x00, 0); r3_frame();                           /* aún no está colocado */
    CHECK_EQ(g_nsay, 0);
    set_phase(4, 0x0E, 0x10, 0); r3_frame();
    CHECK_EQ(g_nsay, 1);
    CHECK_EQ(g_say[0].root, 48);
    CHECK(has(0, 0) && !has(0, 2) && has(0, 7));                       /* x = 5000 en el campo contrario, pero antes de 5401 */
    r3_frame();
    CHECK_EQ(g_nsay, 1);                                                /* una sola vez por falta */
    /* tras sacarlo y volver al juego la falta se da por acabada y otra empieza limpia */
    set_phase(4, 1, 0, 0);
    for (int i = 0; i < 40; i++) r3_frame();
    pokef(R3_A_BALL_X, 8000.0f);
    whistle(1, 8000.0f, 0.0f);
    set_phase(4, 0x0E, 0x10, 0); r3_frame();
    CHECK_EQ(g_nsay, 2);
    CHECK(has(1, 0) && has(1, 2) && !has(1, 7));
    /* el taker del equipo 1 (dirección -1) ve x = +5000 como -5000: ni siquiera bit 0 */
    setup();
    whistle(1, 5000.0f, 0.0f);
    poke8(R3_A_FK_TAKER, 5);
    set_phase(4, 0x0E, 0x10, 0); r3_frame();
    CHECK_EQ(g_nsay, 1);
    CHECK(!has(0, 0) && !has(0, 2) && has(0, 7));
}

static void test_penalty_has_no_48(void) {
    setup();
    whistle(1, -11000.0f, 0.0f);                                        /* dentro de su área */
    poke8(A_RESTART_TYPE, 5);
    set_phase(4, 0x0E, 0x10, 0); r3_frame();
    CHECK_EQ(g_nsay, 0);
}


/* Auditoría A5: clase 5 de la raíz 47 (entrada por detrás, FUN_003469F0): el que la comete está en el estado 0xD y los tres ángulos
 * (víctima +0x26 y +0x28, y la tabla del que la comete) están a menos de 0x3000 de su +0x28 */
static void setup_behind(uint16_t va, uint16_t vb, uint16_t cb, uint16_t ct) {
    setup();
    poke8(g_chara(5) + 0x13, 1); poke8(g_chara(14) + 0x13, 0);
    poke8(g_chara(5) + 0x10, 3);                                         /* no es el portero */
    poke8(g_chara(5), 5);                                                /* byte 0 del registro: su propio índice */
    pokef(R3_A_TEAM_FRONT + 4, 9000.0f);                                 /* no es la más adelantada */
    poke8(SHEET(1, 4) + R3_SHEET_FORM, 40);
    poke8(g_chara(14) + PLAYER_STATE, R3_STATE_TACKLE);
    poke16(g_chara(5) + R3_PLAYER_ANG_A, va); poke16(g_chara(5) + R3_PLAYER_ANG_B, vb);
    poke16(g_chara(14) + R3_PLAYER_ANG_B, cb);
    poke16(g_chara(14) + R3_PLAYER_ANG_TAB + 5 * 2, ct);
}
static void test_class47_from_behind(void) {
    setup_behind(0x1000, 0x1800, 0x1400, 0x1400);
    whistle(1, 0.0f, 0.0f);
    CHECK_EQ(g_n47, 1);
    CHECK(has47(0) && has47(0x14) && !has47(1) && !has47(0x0E) && !has47(0x11));
    /* la diferencia se pliega: 0xF800 y 0x0800 están a 0x1000 */
    setup_behind(0xF800, 0xF800, 0x0800, 0x0800);
    whistle(1, 0.0f, 0.0f);
    CHECK(has47(0x14));
    /* un ángulo opuesto (0x8000 de diferencia) no es por detrás */
    setup_behind(0x1000, 0x1800, 0x1400, 0x9400);
    whistle(1, 0.0f, 0.0f);
    CHECK(!has47(0x14) && !has47(0));
    setup_behind(0x1000, 0x1800, 0x9400, 0x1400);
    whistle(1, 0.0f, 0.0f);
    CHECK(!has47(0x14));
    /* justo en el límite: 0x3000 no cuenta, 0x2FFF sí */
    setup_behind(0x0000, 0x0000, 0x3000, 0x3000);
    whistle(1, 0.0f, 0.0f);
    CHECK(!has47(0x14));
    setup_behind(0x0000, 0x0000, 0x2FFF, 0x2FFF);
    whistle(1, 0.0f, 0.0f);
    CHECK(has47(0x14));
    /* sin el estado 0xD del que la comete, nada */
    setup_behind(0x1000, 0x1800, 0x1400, 0x1400);
    poke8(g_chara(14) + PLAYER_STATE, 7);
    whistle(1, 0.0f, 0.0f);
    CHECK(!has47(0x14));
    /* la amarilla previa (clase 4) va antes que la 5, como en el PS2 */
    setup_behind(0x1000, 0x1800, 0x1400, 0x1400);
    poke8(SHEET(0, 3) + R3_SHEET_YELLOWS, 1);
    whistle(1, 0.0f, 0.0f);
    CHECK(has47(0x11) && !has47(0x14));
}

/* Auditoría A5: bits 9 y 10 de la raíz 48 = DAT_00592376 (PSP 0x08A2FB76) igual a 0 o a 1, como FUN_00345F80 */
static void test_free_kick_kind(void) {
    for (int kind = 0; kind < 3; kind++) {
        setup();
        whistle(1, 5000.0f, 0.0f);
        poke8(A_RESTART_TYPE, 4); poke8(R3_A_FK_TAKER, 14);
        poke8(R3_A_FK_KIND, (uint8_t)kind);
        set_phase(4, 0x0E, 0x10, 0); r3_frame();
        CHECK_EQ(g_nsay, 1);
        CHECK_EQ(has(0, 9), kind == 0);
        CHECK_EQ(has(0, 10), kind == 1);
    }
}

/* Auditoría A5: restart type 5 = penalti. FUN_09008DF0 (PSP) y FUN_09008C68 dan "4" a la vez (saque 5 y formación del penalti) cuando la falta cae
 * en el área del que la comete; la geometría de foul_type (x' < -9241, |z'| < 5160) es la misma de FUN_08FE6168 */
static void test_restart5_is_area(void) {
    setup();
    whistle(1, -9300.0f, 5100.0f);                                      /* justo dentro del área del equipo 0 */
    poke8(A_RESTART_TYPE, 5);
    set_phase(4, 0x0E, 0x10, 0); r3_frame();
    CHECK_EQ(g_nsay, 0);                                                /* penalti: ni raíz 48 */
    setup();
    whistle(1, -9200.0f, 0.0f);                                         /* x' = -9200 no es del área (corte en -9241) */
    poke8(A_RESTART_TYPE, 4);
    set_phase(4, 0x0E, 0x10, 0); r3_frame();
    CHECK_EQ(g_nsay, 1);
    setup();
    whistle(1, -9300.0f, 5200.0f);                                      /* |z'| >= 5160: fuera del área */
    poke8(A_RESTART_TYPE, 4);
    set_phase(4, 0x0E, 0x10, 0); r3_frame();
    CHECK_EQ(g_nsay, 1);
}

static void test_reset(void) {
    setup();
    whistle(3, 0.0f, 0.0f);
    to_scene_phase3();
    CHECK_EQ(g_nsay, 1);
    to_scene_phase3();
    CHECK_EQ(g_nsay, 1);                                                /* la misma falta no repite */
    r3_reset();                                                         /* partido nuevo: se olvida lo dicho */
    to_scene_phase3();
    CHECK_EQ(g_nsay, 2);
}

/* Raíz 49 (espera del tiro libre): solo habla si el balón está a más de 6732 del que saca, hacia la portería rival. */
static int bit_in(const int *b, int n, int bit) { for (int i = 0; i < n; i++) if (b[i] == bit) return 1; return 0; }
static void test_fk_wait_bits(void) {
    printf("  raíz 49: la espera del tiro libre solo en el campo contrario\n");
    int b[16], n;
    setup();
    poke8(R3_A_FK_TAKER, 14);                                        /* equipo 0, ataca hacia +x */
    pokef(R3_A_BALL_X, 9000.0f); pokef(R3_A_BALL_Z, 4000.0f);        /* a los costados del área rival */
    n = r3_fk_wait_bits(b, 16);
    CHECK(bit_in(b, n, 0) && bit_in(b, n, 27) && !bit_in(b, n, 28) && bit_in(b, n, 43));
    pokef(R3_A_BALL_X, -11000.0f);                                    /* en su propia área: ni el bit 0 */
    n = r3_fk_wait_bits(b, 16);
    CHECK(!bit_in(b, n, 0) && !bit_in(b, n, 31) && !bit_in(b, n, 37) && bit_in(b, n, 28));
    poke8(R3_A_FK_TAKER, 5);                                         /* equipo 1 ataca hacia -x: x = -9000 es SU campo contrario */
    pokef(R3_A_BALL_X, -9000.0f);
    n = r3_fk_wait_bits(b, 16);
    CHECK(bit_in(b, n, 0));
    pokef(R3_A_BALL_X, 9000.0f);
    n = r3_fk_wait_bits(b, 16);
    CHECK(!bit_in(b, n, 0));
    poke8(R3_A_FK_TAKER, 0);
    CHECK_EQ(r3_fk_wait_bits(b, 16), -1);
}

/* Raíz 40 (la falta): zona peligrosa (39), área (1), fuera del área (5), portero (14) y las faltas del equipo (38 o 40). */
static void test_foul40_bits(void) {
    printf("  raíz 40: zona peligrosa, área y faltas del equipo\n");
    int b[16], n;
    setup();
    poke8(R3_A_FOUL_CULPRIT, 5); poke8(R3_A_FOUL_VICTIM, 14);            /* el 14 es del equipo 0 y ataca hacia +x */
    pokef(R3_A_BALL_X, 6000.0f); pokef(R3_A_BALL_Z, 1000.0f);             /* a 7465 de la línea de fondo: zona peligrosa, fuera del área */
    n = r3_foul40_bits(1, b, 16);
    CHECK(bit_in(b, n, 39) && bit_in(b, n, 5) && !bit_in(b, n, 1) && bit_in(b, n, 38) && !bit_in(b, n, 40) && bit_in(b, n, 3));
    n = r3_foul40_bits(3, b, 16);
    CHECK(bit_in(b, n, 40) && !bit_in(b, n, 38));
    pokef(R3_A_BALL_X, 1000.0f);                                          /* en el medio campo: sin "zona peligrosa" */
    n = r3_foul40_bits(1, b, 16);
    CHECK(!bit_in(b, n, 39));
    pokef(R3_A_BALL_X, 10500.0f); pokef(R3_A_BALL_Z, 0.0f);               /* dentro del área rival */
    n = r3_foul40_bits(1, b, 16);
    CHECK(bit_in(b, n, 1) && !bit_in(b, n, 5) && bit_in(b, n, 8));
    poke8(R3_A_FOUL_VICTIM, 0);
    CHECK_EQ(r3_foul40_bits(1, b, 16), -1);
}

/* raíz 43: ventaja en juego y falta pitada entre 1 y 4 s después */
static void live_frames(int n) { for (int i = 0; i < n; i++) { r3_tick(0); r3_frame(); } }

static void ball_live(int on) { poke8(R3_A_G_F12, (uint8_t)on); }

/* ventaja vista en el primer fotograma y el juego sigue `ticks` más */
static void advantage_then(int ticks) {
    setup();
    ball_live(1);
    poke8(R3_A_ADV_PLAY, 1); live_frames(1);
    poke8(R3_A_ADV_PLAY, 0); live_frames(ticks);
    ball_live(0);
}

static void test_root43(void) {
    setup(); ball_live(1); live_frames(120);
    CHECK_EQ(r3_foul43_due(), 0);                               /* sin ventaja */
    advantage_then(60);  CHECK_EQ(r3_foul43_due(), 0);          /* 1 s justo: no */
    advantage_then(61);  CHECK_EQ(r3_foul43_due(), 1);
    advantage_then(181); CHECK_EQ(r3_foul43_due(), 3);
    advantage_then(240); CHECK_EQ(r3_foul43_due(), 0);          /* 4 s: ya no */
    advantage_then(100); live_frames(1); ball_live(1); live_frames(1);
    CHECK_EQ(r3_foul43_due(), 0);                               /* al reanudarse se borra */
    /* la ventaja que sigue encendida no vuelve a marcar la hora */
    setup(); ball_live(1); poke8(R3_A_ADV_PLAY, 1); live_frames(100);
    CHECK_EQ(r3_foul43_due(), 1);

    advantage_then(120);
    poke8(R3_A_CARD_LEVEL, 3);
    r3_emit_43(r3_foul43_due());
    CHECK_EQ(g_nsay, 1); CHECK_EQ(g_say[0].root, 43);
    CHECK(has(0, 0) && has(0, 1) && has(0, 6) && has(0, 10) && has(0, 11) && !has(0, 12));
    set_flag(R3_EVF_YELLOW1, 1);                                /* con tarjeta, la 44 sustituye a la 42 */
    whistle(3, -4000.0f, 1000.0f);
    to_scene_phase3(); to_card_step();
    CHECK_EQ(g_say[g_nsay - 1].root, 44);
    CHECK(has(g_nsay - 1, 0) && has(g_nsay - 1, 1));
}

int main(void) {
    printf("test_roots_r3\n");
    test_reads();
    test_yellow_with_injury();
    test_penalty_red();
    test_other_team_orientation();
    test_second_yellow_and_advantage();
    test_step_and_kind_bits();
    test_wrong_scene_and_order();
    test_advantage_card44();
    test_free_kick_taken50();
    test_foul_zone();
    test_no_foul_no_output();
    test_class47();
    test_injury45();
    test_free_kick();
    test_penalty_has_no_48();
    test_class47_from_behind();
    test_free_kick_kind();
    test_restart5_is_area();
    test_reset();
    test_fk_wait_bits();
    test_foul40_bits();
    test_root43();
    printf(g_failures ? "FALLÓ (%d)\n" : "OK\n", g_failures);
    return g_failures != 0;
}
