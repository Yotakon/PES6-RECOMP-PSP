/* Pruebas de escritorio de src/roots_r2.c (raíces 22, 25, 26, 27, 28, 30, 56, 58 y 60) con una RAM falsa. */
#include <stdio.h>
#include <string.h>

#include "../../runtime/common/comm/pes6.h"
#include "../../runtime/common/comm/roots_r2.h"
#include "game_support.h"

#define STATS 0x09100000u
#define BALL  0x09110000u

static unsigned g_vb;
static int g_serial;

static void setup(void) {
    ram_reset();
    g_vb = 1000;
    g_serial = 100;
    r2_reset();
    poke32(A_BALL_PTR, BALL);
    poke32(A_TEAM_STATS_PTR, STATS);
    for (int i = 1; i < 23; i++) {
        poke8(g_chara(i) + PLAYER_TEAM, i < 12 ? 0 : 1);
        poke8(g_chara(i) + PLAYER_SLOT, (uint8_t)(i < 12 ? i : i - 11));
        poke8(g_chara(i) + PLAYER_SIDE, i < 12 ? 0 : 1);
        poke16(g_chara(i) + PLAYER_DIR, (uint16_t)(i < 12 ? 1 : -1));     /* el equipo 0 ataca hacia +x */
    }
    poke8(A_R2_HUMAN, 2); poke8(A_R2_HUMAN + 1, 13);                       /* el jugador que controla cada lado: en el centro */
    pokef(g_chara(1) + PLAYER_POS, -13000.0f);                              /* porteros */
    pokef(g_chara(12) + PLAYER_POS, 13000.0f);
}
static void put(int p, float x, float z) { pokef(g_chara(p) + PLAYER_POS, x); pokef(g_chara(p) + PLAYER_POS + 8, z); }

static void ring_push(int type, int player, int state, int flags, int sub, int sub8, int angle) {
    for (int k = R2_RING_N - 1; k > 0; k--)
        memcpy(PES6_MEM_PTR(R2_RING + (uint32_t)k * R2_ENTRY_SIZE), PES6_MEM_PTR(R2_RING + (uint32_t)(k - 1) * R2_ENTRY_SIZE), R2_ENTRY_SIZE);
    const uint32_t e = R2_RING;
    memset(PES6_MEM_PTR(e), 0, R2_ENTRY_SIZE);
    poke32(e + R2E_TYPE, (uint32_t)type);
    poke8(e + R2E_PLAYER, (uint8_t)player);
    poke8(e + R2E_STATE, (uint8_t)state);
    poke8(e + R2E_FLAGS, (uint8_t)flags);
    poke8(e + R2E_SUB, (uint8_t)sub);
    poke8(e + R2E_SUB8, (uint8_t)sub8);
    poke16(e + R2E_ANGLE, (uint16_t)angle);
    poke32(e + R2E_SERIAL, (uint32_t)++g_serial);
}

static r2_req g_out[8];
static int tick(int p1, int idle) {
    r2_env e = { g_vb++, 4, p1, idle };
    return r2_frame(&e, g_out, 8);
}
static int has_bit(const r2_req *q, int bit) { for (int i = 0; i < q->nbits; i++) if (q->bits[i] == bit) return 1; return 0; }
static int find_root(int n, int root) { for (int i = 0; i < n; i++) if (g_out[i].root == root) return i; return -1; }
/* primer vblank del partido (lo que ya hay en el anillo no cuenta) */
static void start(void) { CHECK_EQ(tick(1, 1), 0); }

static void test_geometry(void) {
    printf("  geometría y valoración\n");
    CHECK(r2_geom_final_third(8000, 0));  CHECK(!r2_geom_final_third(7680, 0));  CHECK(!r2_geom_final_third(14000, 0));
    CHECK(r2_geom_wide(0, 6000));         CHECK(!r2_geom_wide(0, 5000));         CHECK(!r2_geom_wide(0, 9000));
    CHECK(r2_geom_box(9300, 5000));       CHECK(!r2_geom_box(9300, 5200));       CHECK(!r2_geom_box(9000, 0));
    CHECK(r2_geom_own_box(-9300, 100));   CHECK(!r2_geom_own_box(9300, 100));
    CHECK(r2_angle_ok(8000, 0));                       /* en línea con la portería: ángulo 0 */
    CHECK(r2_angle_ok(12000, 1500));                   /* 45 grados o menos al palo */
    CHECK(!r2_angle_ok(13000, 5000));                  /* junto a la línea de fondo y de lado: demasiado cerrado */
    CHECK_EQ(r2_rating(0x28), 0); CHECK_EQ(r2_rating(0x64), 100); CHECK(r2_rating(95) > 0x5A); CHECK(!(r2_rating(94) > 0x5A));
}

static void test_ring_and_root22(void) {
    printf("  raíz 22: control del balón\n");
    setup();
    start();
    /* el jugador 5 pasó antes (golpeo sin subtipo especial); ahora el 6 controla (tipo 5, estado 8) fuera del último tercio */
    put(6, 3000, 0);
    poke8(g_chara(6) + PLAYER_CAT, 5);
    ring_push(1, 5, 0, 0, 0, 0, 0);
    int n = tick(1, 1);
    CHECK_EQ(n, 0);
    ring_push(5, 6, 8, 0, 0, 0, 0);
    n = tick(1, 1);
    CHECK_EQ(n, 1);
    CHECK_EQ(g_out[0].root, 22);
    CHECK(has_bit(&g_out[0], 0)); CHECK(has_bit(&g_out[0], 1)); CHECK(!has_bit(&g_out[0], 2));
    /* estado 4: no es "buen control" (bit 1) pero sí del grupo del bit 2 */
    ring_push(1, 5, 0, 0, 0, 0, 0);
    tick(1, 1);
    ring_push(4, 6, 4, 0, 0, 0, 0);
    n = tick(1, 1);
    CHECK_EQ(n, 1);
    CHECK(has_bit(&g_out[0], 0)); CHECK(!has_bit(&g_out[0], 1)); CHECK(has_bit(&g_out[0], 2));
    /* en el último tercio del campo el bit 0 se apaga (FUN_00340880) */
    put(6, 9000, 0);
    ring_push(1, 5, 0, 0, 0, 0, 0);
    tick(1, 1);
    ring_push(5, 6, 8, 0, 0, 0, 0);
    n = tick(1, 1);
    CHECK_EQ(n, 1);
    CHECK(!has_bit(&g_out[0], 0));
    /* el mismo jugador otra vez: no es un control nuevo */
    put(6, 3000, 0);
    ring_push(5, 6, 8, 0, 0, 0, 0);
    tick(1, 1);
    ring_push(5, 6, 8, 0, 0, 0, 0);
    CHECK_EQ(tick(1, 1), 0);
    /* sin toque nuevo (el contador no cambia) no hay nada; el balón parado (fase 14) tampoco */
    CHECK_EQ(tick(1, 1), 0);
    ring_push(5, 7, 8, 0, 0, 0, 0);
    CHECK_EQ(tick(14, 1), 0);
    /* un toque del tipo 0 o 0x10 se ignora */
    setup(); start();
    ring_push(0x10, 6, 8, 0, 0, 0, 0);
    CHECK_EQ(tick(1, 1), 0);
}

static int wait_root(int n, int idle, int root, r2_req *q);
static void test_root30(void) {
    printf("  raíz 30: despeje o bloqueo del portero (tarea FUN_003499A0, un tick después del toque)\n");
    r2_req q;
    setup(); start();
    /* un tiro (tipo 6) y el portero 12 lo bloquea con estado 6 (tipo 7, subtipo 3) */
    ring_push(6, 5, 0, 0, 0, 0, 0);
    tick(1, 1);
    ring_push(7, 12, 6, 0, 3, 3, 0x1000);
    int n = tick(1, 1);
    CHECK_EQ(find_root(n, 30), -1);                              /* el emisor corre un tick (2 vblanks) después */
    CHECK_EQ(wait_root(10, 1, 30, &q), 2);
    CHECK(has_bit(&q, 1)); CHECK(has_bit(&q, 5)); CHECK(has_bit(&q, 6));
    CHECK(!has_bit(&q, 7)); CHECK(has_bit(&q, 8)); CHECK(has_bit(&q, 12)); CHECK(!has_bit(&q, 13)); CHECK(has_bit(&q, 14));
    /* estado 0x11 con un cabezazo previo (tipo 3) y el ángulo de lado */
    ring_push(3, 5, 0, 0, 0, 8, 0);
    tick(1, 1);
    ring_push(9, 12, 0x11, 0, 0, 2, 0x4000);
    tick(1, 1);
    CHECK(wait_root(10, 1, 30, &q) > 0);
    CHECK(has_bit(&q, 7)); CHECK(!has_bit(&q, 8)); CHECK(has_bit(&q, 13)); CHECK(!has_bit(&q, 6)); CHECK(!has_bit(&q, 5));
    /* con la voz ocupada la tarea corre igual a su hora (1 tick), una sola vez, con el bit 1 apagado: el árbol calla (FUN_003499A0, como el PS2; 0.30) */
    ring_push(1, 5, 0, 0, 7, 0, 0);                            /* un centro */
    tick(1, 0);
    ring_push(7, 12, 6, 0, 0, 2, 0);
    tick(1, 0);
    CHECK(wait_root(10, 0, 30, &q) > 0); CHECK(!has_bit(&q, 1));
    CHECK_EQ(wait_root(60, 1, 30, &q), 0);                     /* y no vuelve a salir cuando la voz se libera */
    /* el portero tocando después del portero, o sin ataque antes, no cuenta */
    setup(); start();
    ring_push(1, 5, 0, 0, 7, 0, 0); tick(1, 1);
    ring_push(7, 12, 6, 0, 0, 2, 0); tick(1, 1);
    wait_root(10, 1, 30, &q);
    ring_push(7, 12, 6, 0, 0, 2, 0);
    tick(1, 1);
    CHECK_EQ(wait_root(10, 1, 30, &q), 0);
    ring_push(1, 5, 0, 0, 0, 0, 0);                            /* un pase normal (subtipo 0) */
    tick(1, 1);
    ring_push(7, 12, 6, 0, 0, 2, 0);
    tick(1, 1);
    CHECK_EQ(wait_root(10, 1, 30, &q), 0);
}

static void test_root58(void) {
    printf("  raíz 58: centro cortado\n");
    setup(); start();
    put(20, -5000, 3000);                                       /* un defensa del equipo 1 */
    poke8(g_chara(20) + PLAYER_CAT, 4);                         /* categoría 1: 1..9 */
    /* centro del equipo 0 (jugador 8) y luego recibe el 20 (tipo 5): "lo paró el defensa" */
    ring_push(1, 8, 0, 0, 8, 0, 0);
    int n = tick(1, 1);
    CHECK_EQ(find_root(n, 58), -1);
    ring_push(5, 20, 3, 0, 0, 0, 0);
    n = tick(1, 1);
    int i = find_root(n, 58);
    CHECK(i >= 0);
    if (i >= 0) { CHECK(has_bit(&g_out[i], 7)); CHECK(!has_bit(&g_out[i], 8)); }
    /* el defensa sin categoría (0) o un compañero del que centró: nada */
    ring_push(1, 8, 0, 0, 7, 0, 0);
    tick(1, 1);
    ring_push(5, 9, 3, 0, 0, 0, 0);
    CHECK_EQ(find_root(tick(1, 1), 58), -1);
    poke8(g_chara(20) + PLAYER_CAT, 0);
    ring_push(1, 8, 0, 0, 7, 0, 0);
    tick(1, 1);
    ring_push(5, 20, 3, 0, 0, 0, 0);
    CHECK_EQ(find_root(tick(1, 1), 58), -1);
    /* "nadie llegó": el centro sale con la bandera 4 y el balón sigue en el aire (+0x10BC > 0, +0x10C0 < 0) */
    ring_push(1, 8, 4, 4, 8, 0, 0);
    tick(1, 1);
    CHECK_EQ(find_root(tick(1, 1), 58), -1);
    poke32(BALL + BALL_PRED_T0, 30);
    poke32(BALL + BALL_PRED_T1, (uint32_t)-1);
    n = tick(1, 1);
    i = find_root(n, 58);
    CHECK(i >= 0);
    if (i >= 0) { CHECK(has_bit(&g_out[i], 8)); CHECK(!has_bit(&g_out[i], 7)); }
    CHECK_EQ(find_root(tick(1, 1), 58), -1);                    /* una sola vez */
    /* sin la bandera 4 no se dice */
    poke32(BALL + BALL_PRED_T0, 30);
    ring_push(1, 8, 0, 0, 8, 0, 0);
    tick(1, 1);
    CHECK_EQ(find_root(tick(1, 1), 58), -1);
    CHECK_EQ(find_root(tick(1, 1), 58), -1);
}

static void test_27_28(void) {
    printf("  raíces 27 y 28: gol seguro y portero solo\n");
    setup(); start();
    poke8(A_LAST_TOUCH, 5);
    put(1, -13000, 0);
    /* portero solo: el 5 a 8000 de la línea, el portero rival a 13000, ningún defensa entre medias */
    put(5, 8000, 0);
    int n = tick(1, 1);
    CHECK_EQ(n, 1);
    CHECK_EQ(g_out[0].root, 28);
    CHECK_EQ(tick(1, 1), 0);                                    /* una sola vez por posesión */
    /* que hable cualquier raíz no reinicia el vigilante (el PS2 solo lo reinicia con el balón parado o sin último toque) */
    r2_spoke(28); r2_spoke(30);
    CHECK_EQ(tick(1, 1), 0);
    /* se pierde la posesión (nadie la tiene) y vuelve a empezar */
    poke8(A_LAST_TOUCH, 0);
    tick(1, 1);
    poke8(A_LAST_TOUCH, 5);
    CHECK_EQ(find_root(tick(1, 1), 28), 0);
    /* portería vacía: el portero rival queda atrás del que lleva el balón */
    poke8(A_LAST_TOUCH, 0); tick(1, 1);
    poke8(A_LAST_TOUCH, 5);
    put(5, 13500, 200);
    n = tick(1, 1);
    CHECK_EQ(n, 1);
    CHECK_EQ(g_out[0].root, 27);
    /* un defensa del equipo rival por delante (el controlado por el usuario) lo impide */
    poke8(A_LAST_TOUCH, 0); tick(1, 1);
    poke8(A_LAST_TOUCH, 5);
    poke8(A_R2_HUMAN + 1, 15);
    put(15, 9000, 0);                                          /* el controlado por el lado del portero rival está por delante */
    put(5, 8000, 0);
    n = tick(1, 1);
    CHECK_EQ(find_root(n, 28), -1);                            /* 8000 <= 9000 + 512 */
    poke8(A_LAST_TOUCH, 0); tick(1, 1);
    poke8(A_LAST_TOUCH, 5);
    put(15, 3000, 0);
    put(5, 8000, 0);
    CHECK_EQ(find_root(tick(1, 1), 28), 0);
    /* fuera del último tercio de ataque (menos de 6681) no hay "solo ante el portero" */
    poke8(A_LAST_TOUCH, 0); tick(1, 1);
    poke8(A_LAST_TOUCH, 5);
    put(5, 5000, 0);
    CHECK_EQ(find_root(tick(1, 1), 28), -1);
    /* ángulo cerrado (junto a la línea de fondo, de lado) */
    put(5, 7000, 8500);
    CHECK_EQ(find_root(tick(1, 1), 28), -1);
    /* con el reloj parado pero con tiempo por jugar (FUN_0030DBA0 falso) se reinicia y no dice nada; con el periodo en juego sí */
    poke8(A_LAST_TOUCH, 0); tick(1, 1);
    poke8(A_LAST_TOUCH, 5);
    put(5, 8000, 0);
    poke32(A_R2_ADV_TIMER, 5);
    CHECK_EQ(tick(1, 1), 0);
    poke8(A_R2_ADV_FLAG, 1);                                   /* periodo en juego: es lo normal con el balón rodando */
    CHECK_EQ(find_root(tick(1, 1), 28), 0);
    poke8(A_R2_ADV_FLAG, 0);
    poke32(A_R2_ADV_TIMER, 0);
    /* los del equipo 1 atacan hacia -x: sus coordenadas se normalizan con dir = -1 */
    setup(); start();
    poke8(A_LAST_TOUCH, 17);
    put(1, -13000, 0);
    put(17, -8000, 0);
    n = tick(1, 1);
    CHECK_EQ(n, 1);
    CHECK_EQ(g_out[0].root, 28);
}

static void test_56(void) {
    printf("  raíz 56: otra ocasión de centrar\n");
    setup(); start();
    poke8(A_LAST_TOUCH, 8); poke8(A_R2_CARRIER, 8);
    ring_push(1, 8, 0, 0, 0, 0, 0);
    tick(1, 1);
    /* el 8 entra en la banda derecha del último tercio; dos compañeros en el área y un defensa rival */
    put(8, 10000, 6500);
    put(9, 10500, 0); put(10, 11000, 1000);
    put(13, -11000, 0);                                          /* un rival en su área (dir -1: x raw positivo... se prueba abajo) */
    put(13, 11000, 0);
    int n = tick(1, 1);
    int i = find_root(n, 56);
    CHECK(i >= 0);
    if (i >= 0) {
        const r2_req *q = &g_out[i];
        CHECK(has_bit(q, 18)); CHECK(has_bit(q, 19)); CHECK(!has_bit(q, 20)); CHECK(has_bit(q, 28));
        CHECK(has_bit(q, 22)); CHECK(!has_bit(q, 21)); CHECK(!has_bit(q, 27));
        CHECK(has_bit(q, 13));                                   /* 0-0: "el primer gol" */
        CHECK(!has_bit(q, 6)); CHECK(!has_bit(q, 8));
    }
    /* ya está dentro: nada hasta que pasen 4 s moviéndose; el contador solo avanza con +0x1C distinto de 0 */
    for (int k = 0; k < 600; k++) CHECK_EQ(find_root(tick(1, 1), 56), -1);
    poke32(g_chara(8) + PLAYER_CURV, 1);
    int fired = 0;
    for (int k = 0; k < 4 * 60; k++) { if (find_root(tick(1, 1), 56) >= 0) fired++; }
    CHECK_EQ(fired, 2);                                          /* a los 6 s quieto (contador 720) y a los 4 s moviéndose (240) */
    /* con un centro del equipo hace menos de 7 s: bit 6 */
    ring_push(1, 8, 0, 0, 7, 0, 0);
    tick(1, 1);
    for (int k = 0; k < 4 * 60 - 3; k++) tick(1, 1);
    int got6 = 0;
    for (int k = 0; k < 10; k++) { const int j = find_root(tick(1, 1), 56); if (j >= 0) got6 = has_bit(&g_out[j], 6); }
    CHECK(got6);
    /* se va de la zona: al reentrar solo habla si pasaron 5 s desde la entrada anterior */
    put(8, 3000, 0);
    tick(1, 1);
    put(8, 10000, 6500);
    CHECK(find_root(tick(1, 1), 56) >= 0);                       /* hace mucho que entró */
    put(8, 3000, 0);
    tick(1, 1);
    put(8, 10000, 6500);
    CHECK_EQ(find_root(tick(1, 1), 56), -1);                     /* acaba de entrar */
    put(8, 3000, 0);
    for (int k = 0; k < 6 * 60; k++) tick(1, 1);
    put(8, 10000, 6500);
    CHECK(find_root(tick(1, 1), 56) >= 0);
    /* la dice si el último toque fue un tiro? no */
    setup(); start();
    poke8(A_LAST_TOUCH, 8); poke8(A_R2_CARRIER, 8);
    ring_push(1, 8, 0, 6, 6, 0, 0);
    tick(1, 1);
    ring_push(1, 8, 0, 0, 6, 0, 0);
    tick(1, 1);
    put(8, 10000, 6500);
    CHECK_EQ(find_root(tick(1, 1), 56), -1);
    /* valoración de la ficha (+0x76 & 0x7F) mayor que 90 fuera del área: bit 8 */
    setup(); start();
    poke8(A_LAST_TOUCH, 8); poke8(A_R2_CARRIER, 8);
    ring_push(1, 8, 0, 0, 0, 0, 0);
    tick(1, 1);
    poke8(A_SHEETS + 8 * SHEET_SIZE + SHEET_RATING, 0x80 | 95);
    put(8, 10000, 6500);
    { const int j = find_root(tick(1, 1), 56); CHECK(j >= 0); if (j >= 0) CHECK(has_bit(&g_out[j], 8)); }
    /* marcador: pierde 0-1 en la segunda parte con el tiempo agotado: bits 15 y 17; en la primera, solo el 15 */
    for (int per = 1; per >= 0; per--) {
        setup(); start();
        poke16(STATS + 8, 0); poke16(STATS + TEAM_STATS_SIZE + 8, 1);
        poke8(A_R2_PERIOD, (uint8_t)per);
        poke8(A_LAST_TOUCH, 8); poke8(A_R2_CARRIER, 8);
        ring_push(1, 8, 0, 0, 0, 0, 0);
        tick(1, 1);
        put(8, 10000, 6500);
        const int j = find_root(tick(1, 1), 56);
        CHECK(j >= 0);
        if (j >= 0) {
            CHECK(has_bit(&g_out[j], 15)); CHECK(!has_bit(&g_out[j], 13)); CHECK(!has_bit(&g_out[j], 16));
            CHECK_EQ(has_bit(&g_out[j], 17), per == 1);
        }
    }
}

static void test_throw_in(void) {
    printf("  raíces 25 y 26: saque de banda\n");
    setup(); start();
    poke8(A_RESTART_TYPE, 1);
    poke8(A_R2_TAKER, 7);
    poke8(A_R2_TICKS, 60);
    pokef(A_R2_SPOT_X, 8000.0f); pokef(A_R2_SPOT_Z, -9000.0f);
    poke8(A_SHEETS + 7 * SHEET_SIZE + SHEET_B4, 0x80);              /* el 7 del equipo 0 tiene el saque largo */
    poke32(g_chara(7) + PLAYER_ANIMPTR, 0x09130000u);
    poke16(0x09130000u + 0x30u, 0x100);
    CHECK_EQ(tick(14, 1), 0);
    CHECK_EQ(tick(14, 1), 0);                                    /* aún sin la animación del saque */
    poke16(0x09130000u + 0x30u, 0x5D1);
    int n = tick(14, 1);
    CHECK_EQ(n, 1);
    CHECK_EQ(g_out[0].root, 25);
    CHECK(has_bit(&g_out[0], 2));                                /* 8000 > 6732,5: la mitad del campo rival */
    CHECK_EQ(tick(14, 1), 0);                                    /* una vez por saque */
    /* el balón vuelve a estar en juego: rápido (contador < ticks), tipo 2 y z < 0 */
    poke8(g_chara(7) + PLAYER_KICKTYPE, 2);
    poke32(A_R2_RESTART_CTR, 30);
    n = tick(1, 1);
    CHECK_EQ(n, 1);
    CHECK_EQ(g_out[0].root, 26);
    CHECK(has_bit(&g_out[0], 1)); CHECK(has_bit(&g_out[0], 2)); CHECK(has_bit(&g_out[0], 5)); CHECK(!has_bit(&g_out[0], 4));
    CHECK_EQ(tick(1, 1), 0);
    /* otro saque: en la propia mitad, lento y normal */
    poke8(g_chara(7) + PLAYER_KICKTYPE, 0);
    poke32(A_R2_RESTART_CTR, 300);
    pokef(A_R2_SPOT_X, 3000.0f);
    n = tick(14, 1);
    CHECK_EQ(n, 1);
    CHECK(!has_bit(&g_out[0], 2));
    n = tick(1, 1);
    CHECK_EQ(n, 1);
    CHECK(g_out[0].root == 26 && !has_bit(&g_out[0], 1) && !has_bit(&g_out[0], 2));
    /* un saque de puerta no es un saque de banda */
    poke8(A_RESTART_TYPE, 2);
    tick(14, 1); poke16(0x09130000u + 0x30u, 0x5D0);
    CHECK_EQ(tick(14, 1), 0);
    CHECK_EQ(tick(1, 1), 0);
    /* equipo 1: x del saque en bruto positivo se lee con dir = -1 */
    setup(); start();
    poke8(A_RESTART_TYPE, 1); poke8(A_R2_TAKER, 15);
    poke32(g_chara(15) + PLAYER_ANIMPTR, 0x09130000u); poke16(0x09130000u + 0x30u, 0x5D0);
    pokef(A_R2_SPOT_X, -8000.0f);
    poke8(A_SHEETS + SHEET_TEAM_SIZE + 4 * SHEET_SIZE + SHEET_B4, 0x80);
    n = tick(14, 1);
    CHECK_EQ(n, 1);
    CHECK(has_bit(&g_out[0], 2));
    /* sin la marca de saque largo de la ficha no se enciende el bit 2 aunque el saque sea en campo rival */
    setup(); start();
    poke8(A_RESTART_TYPE, 1); poke8(A_R2_TAKER, 15);
    poke32(g_chara(15) + PLAYER_ANIMPTR, 0x09130000u); poke16(0x09130000u + 0x30u, 0x5D0);
    pokef(A_R2_SPOT_X, -8000.0f);
    n = tick(14, 1);
    CHECK_EQ(n, 1);
    CHECK(!has_bit(&g_out[0], 2));
}

static void test_penalty(void) {
    printf("  raíz 60: penalti\n");
    setup(); start();
    poke8(A_RESTART_TYPE, 5);
    poke8(A_R2_TAKER, 9);
    poke16(STATS + 8, 0); poke16(STATS + TEAM_STATS_SIZE + 8, 1);   /* el equipo 0 pierde 0-1 */
    for (int k = 0; k < 150; k++) CHECK_EQ(tick(14, 1), 0);
    int n = tick(14, 1);
    CHECK_EQ(n, 1);
    CHECK_EQ(g_out[0].root, 60);
    CHECK(has_bit(&g_out[0], 1)); CHECK(!has_bit(&g_out[0], 6)); CHECK(!has_bit(&g_out[0], 11)); CHECK(!has_bit(&g_out[0], 16));
    CHECK_EQ(tick(14, 1), 0);
    /* 0-0 */
    tick(1, 1);
    poke16(STATS + TEAM_STATS_SIZE + 8, 0);
    setup(); start();
    poke8(A_RESTART_TYPE, 5); poke8(A_R2_TAKER, 9);
    for (int k = 0; k < 151; k++) n = tick(14, 1);
    CHECK_EQ(n, 1);
    CHECK(has_bit(&g_out[0], 11)); CHECK(!has_bit(&g_out[0], 6)); CHECK(!has_bit(&g_out[0], 1));   /* 0-0: nadie marcó, rec+0x35 sigue en 0xFF */
    /* gana 2-1 */
    tick(1, 1);
    poke16(STATS + 8, 2); poke16(STATS + TEAM_STATS_SIZE + 8, 1);
    for (int k = 0; k < 151; k++) n = tick(14, 1);
    CHECK_EQ(n, 1);
    CHECK(has_bit(&g_out[0], 16)); CHECK(!has_bit(&g_out[0], 11)); CHECK(!has_bit(&g_out[0], 6));
    /* empatado 1-1 y el último gol lo marcó el equipo del que lanza (el 0): bit 6 (FUN_00333CE0 pone rec+0x35 al que empata) */
    setup(); start();
    poke16(STATS + 8, 0); poke16(STATS + TEAM_STATS_SIZE + 8, 1); tick(1, 1);
    poke16(STATS + 8, 1); tick(1, 1);
    poke8(A_RESTART_TYPE, 5); poke8(A_R2_TAKER, 9);
    for (int k = 0; k < 151; k++) n = tick(14, 1);
    CHECK_EQ(n, 1);
    CHECK(has_bit(&g_out[0], 6)); CHECK(!has_bit(&g_out[0], 1)); CHECK(!has_bit(&g_out[0], 11)); CHECK(!has_bit(&g_out[0], 16));
    /* empatado, pero lo igualó el rival: sin bit 6 */
    setup(); start();
    poke16(STATS + 8, 1); poke16(STATS + TEAM_STATS_SIZE + 8, 0); tick(1, 1);
    poke16(STATS + TEAM_STATS_SIZE + 8, 1); tick(1, 1);
    poke8(A_RESTART_TYPE, 5); poke8(A_R2_TAKER, 9);
    for (int k = 0; k < 151; k++) n = tick(14, 1);
    CHECK_EQ(n, 1);
    CHECK(!has_bit(&g_out[0], 6)); CHECK(!has_bit(&g_out[0], 1));
    /* una falta normal (tipo 4) no es penalti */
    tick(1, 1);
    poke8(A_RESTART_TYPE, 4);
    for (int k = 0; k < 200; k++) CHECK_EQ(tick(14, 1), 0);
    /* sin marcador conocido no se inventa */
    setup(); start();
    poke32(A_TEAM_STATS_PTR, 0);
    poke8(A_RESTART_TYPE, 5); poke8(A_R2_TAKER, 9);
    for (int k = 0; k < 200; k++) CHECK_EQ(tick(14, 1), 0);
}


/* ---- A2: raíz 29 (el portero la recoge) y 31 (despeje) desde el anillo, raíz 9 (zona del nombre) ---- */
static void ring_extra(int shot29, uint32_t d28, float x, float z) {
    poke32(R2_RING + R2E_D28, d28);                              /* el u32 de +0x28 y el byte de +0x29 comparten sitio: primero el u32 */
    if (shot29) poke8(R2_RING + R2E_SHOTFLAG, (uint8_t)shot29);
    pokef(R2_RING + R2E_X, x);
    pokef(R2_RING + R2E_Z, z);
}
/* Deja pasar `n` vblanks y devuelve cuántos tardó en salir una petición de la raíz, 0 si no salió; la petición queda en *q. */
static int wait_root(int n, int idle, int root, r2_req *q) {
    for (int k = 1; k <= n; k++) {
        const int m = tick(1, idle);
        const int i = find_root(m, root);
        if (i >= 0) { *q = g_out[i]; return k; }
    }
    return 0;
}

static void test_keeper_kick_out_is_not_a_catch(void) {
    printf("  raíz 29: el saque del portero no es una atrapada, y una posesión habla una sola vez\n");
    r2_req q;
    /* el portero atrapa (tipo 7) y luego saca con el pie (tipo 1, subtipo 9, como en un partido real): habla la atrapada y no el saque */
    setup(); start();
    ring_push(3, 20, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(7, 1, 18, 0, 1, 1, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0);                          /* la atrapada */
    ring_push(1, 1, 13, 5, 9, 0, 0); tick(1, 1);                  /* el saque */
    CHECK_EQ(wait_root(40, 1, 29, &q), 0);
    /* un saque solo (sin atrapada antes en el anillo) tampoco */
    setup(); start();
    ring_push(1, 1, 13, 4, 10, 0, 0); tick(1, 1);
    CHECK_EQ(wait_root(40, 1, 29, &q), 0);
    /* el toque de tipo 13 del portero (el balón en su área antes de un saque de puerta) tampoco */
    setup(); start();
    ring_push(13, 1, 13, 2, 0, 0, 0); tick(1, 1);
    CHECK_EQ(wait_root(40, 1, 29, &q), 0);
    /* dos acciones seguidas del mismo portero (la agarra y la vuelve a tocar): solo habla la primera */
    setup(); start();
    ring_push(3, 20, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(7, 1, 17, 0, 1, 4, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0);
    ring_push(7, 1, 18, 0, 1, 1, 0); tick(1, 1);
    CHECK_EQ(wait_root(40, 1, 29, &q), 0);
    /* otro portero, o el mismo tras un toque de un compañero, vuelve a hablar */
    ring_push(1, 5, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(7, 1, 18, 0, 1, 1, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0);
}

/* Una parada (tiro y toque del portero con subtipo 2) lanza dos tareas: la 30 (despeja o bloquea) y la 29 (la atrapa o para). Las dos salen con el mismo grupo
 * (toque) y la 30 antes que la 29, para que el director deje hablar solo a la primera que diga algo (director.c, g_r2_group_said). */
static void test_keeper_group(void) {
    printf("  raíces 29 y 30: mismo toque del portero, mismo grupo y la 30 primero\n");
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(3, 20, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0x1000); tick(1, 1);
    int g29 = 0, g30 = 0, w29 = 0, w30 = 0;
    for (int k = 1; k <= 40; k++) {
        const int m = tick(1, 1);
        for (int i = 0; i < m; i++) {
            if (g_out[i].root == 29) { g29 = g_out[i].group; w29 = k; }
            if (g_out[i].root == 30) { g30 = g_out[i].group; w30 = k; }
        }
    }
    CHECK(g29 != 0); CHECK_EQ(g29, g30);
    CHECK(w30 > 0 && w30 < w29);                                 /* la 30 sale antes (1 tick) que la 29 (5 ticks) */
    /* con la voz ocupada las dos corren a su hora (1 y 5 ticks) con el bit de voz apagado: no hay espera (0.30) */
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(3, 20, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0x1000); tick(1, 1);
    int seen30 = 0, seen29 = 0, grp = 0;
    for (int k = 1; k <= 40; k++) {
        const int m = tick(1, 0);
        for (int i = 0; i < m; i++) {
            if (g_out[i].root == 30) { seen30 = k; CHECK(!has_bit(&g_out[i], 1)); grp = g_out[i].group; }
            if (g_out[i].root == 29) { seen29 = k; CHECK(!has_bit(&g_out[i], 0)); }
        }
    }
    CHECK(seen30 > 0 && seen29 > seen30);
    /* otro toque, otro grupo */
    ring_push(1, 5, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(7, 1, 18, 0, 1, 1, 0); tick(1, 1);
    r2_req q;
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(q.group != 0); CHECK(q.group != grp);
}

static void test_root29(void) {
    printf("  raíz 29: el portero la recoge, el centro en sus manos, la parada\n");
    r2_req q;
    /* un tiro (tipo 3) del 20 y el portero 1 lo atrapa (tipo 7, subtipo 2): sale 5 ticks (10 vblanks) después, con el bit 61 */
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(3, 20, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0x1000);
    int n = tick(1, 1);
    CHECK_EQ(find_root(n, 29), -1);                              /* el emisor no corre en el mismo vblank */
    const int w = wait_root(20, 1, 29, &q);
    CHECK_EQ(w, 10);
    CHECK(has_bit(&q, 0)); CHECK(has_bit(&q, 61)); CHECK(!has_bit(&q, 48)); CHECK(!has_bit(&q, 51));
    /* bit 53 (0.19): el rival ha tirado más veces que el ajuste, no ha marcado, y el equipo del portero ha tirado más de 2 */
    for (int ok = 0; ok < 2; ok++) {
        setup(); start();
        poke8(A_R2_MATCHSET, 2);
        poke16(STATS + 0 * TEAM_STATS_SIZE + 0xE, 3);               /* equipo del portero 1 (equipo 0) */
        poke16(STATS + 1 * TEAM_STATS_SIZE + 0xE, 5);               /* el rival, equipo 1 */
        poke16(STATS + 1 * TEAM_STATS_SIZE + 8, ok ? 0 : 1);        /* y si ya ha marcado, no */
        ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
        ring_push(3, 20, 13, 0, 0, 1, 0); tick(1, 1);
        ring_push(7, 1, 5, 0, 1, 2, 0x1000); tick(1, 1);
        CHECK(wait_root(20, 1, 29, &q) > 0);
        CHECK(has_bit(&q, 53) == ok);
    }
    /* bits 38 a 42 (0.22): la pierna con que pegó el tirador (estado 0xD derecha, 0xC izquierda), sin mirar la ficha */
    for (int c = 0; c < 3; c++) {
        setup(); start();
        ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
        ring_push(3, 20, c == 1 ? 0xC : 0xD, 0, 0, 1, 0); poke8(R2_RING + R2E_STATE, (uint8_t)(c == 1 ? 0xC : c == 2 ? 0x10 : 0xD)); tick(1, 1);
        ring_push(7, 1, 5, 0, 1, 2, 0x1000); tick(1, 1);
        CHECK(wait_root(20, 1, 29, &q) > 0);
        if (c == 0) { CHECK(has_bit(&q, 41) && !has_bit(&q, 42) && has_bit(&q, 39) && has_bit(&q, 40) && has_bit(&q, 38)); }
        if (c == 1) { CHECK(has_bit(&q, 42) && !has_bit(&q, 41) && has_bit(&q, 38)); }
        if (c == 2) { CHECK(!has_bit(&q, 41) && !has_bit(&q, 42) && !has_bit(&q, 38)); }   /* otro estado: ninguno */
    }
    /* la voz ocupada cuando el emisor corre: el bit 0 queda apagado (el PS2 lo mira al correr, no al tocar) */
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(3, 20, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0x1000); tick(1, 1);
    CHECK(wait_root(20, 0, 29, &q) > 0); CHECK(!has_bit(&q, 0)); CHECK(has_bit(&q, 61));   /* corre a su hora con el bit 0 apagado */
    /* con la bandera del lado (FUN_003108E0) también el bit 48; un toque del portero rival (12) mira la bandera del otro lado */
    setup(); start();
    poke8(A_R2_SIDEFLAG + 0, 1);
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(3, 20, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(has_bit(&q, 48)); CHECK(has_bit(&q, 61));
    setup(); start();
    poke8(A_R2_SIDEFLAG + 0, 1);                                 /* la del lado 0; el portero 12 es del lado 1 */
    ring_push(4, 9, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(1, 10, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(7, 12, 5, 0, 1, 2, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(!has_bit(&q, 48)); CHECK(!has_bit(&q, 61));
    /* un centro (tipo 1, subtipo 7) atrapado: bit 51; sin tiro delante y sin bandera no hay 61 */
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(1, 20, 13, 0, 7, 0, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(has_bit(&q, 51)); CHECK(!has_bit(&q, 52)); CHECK(!has_bit(&q, 61));
    /* un saque de esquina (tipo 1, subtipo 6): bit 52 */
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(1, 20, 13, 0, 6, 0, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(has_bit(&q, 52)); CHECK(!has_bit(&q, 51));
    /* el pase de un compañero (tipo 1 del mismo lado) no es una parada: sin 48 ni 61 aunque la bandera esté */
    setup(); start();
    poke8(A_R2_SIDEFLAG + 0, 1);
    ring_push(4, 6, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(1, 5, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(!has_bit(&q, 48)); CHECK(!has_bit(&q, 61));
    /* tras un despeje (tipo 2) o una entrada (tipo 10) tampoco */
    for (int t = 2; t <= 10; t += 8) {
        setup(); start();
        ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
        ring_push(t, 20, 13, 0, 0, 0, 0); tick(1, 1);
        ring_push(3, 19, 13, 0, 0, 1, 0); tick(1, 1);
        ring_push(7, 1, 5, 0, 1, 2, 0); tick(1, 1);
        CHECK(wait_root(20, 1, 29, &q) > 0);
        CHECK(has_bit(&q, 61));                                  /* el tiro (T1) lo sostiene: lo que excluye es que T1 sea el 2 o el 10 */
    }
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(2, 20, 13, 0, 0, 0, 0); tick(1, 1);
    poke8(A_R2_SIDEFLAG + 0, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(!has_bit(&q, 61)); CHECK(!has_bit(&q, 48));
    /* "gran parada": subtipo 2 del portero y un tiro a puerta (rec+0x25 bit 0) delante; "disparo difícil": marca 1 y estado 13 */
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(3, 20, 13, 1, 0, 1, 0); ring_extra(1, 0, 0, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 2, 2, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(has_bit(&q, 22)); CHECK(has_bit(&q, 35));
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(3, 20, 13, 0, 0, 1, 0); ring_extra(0, 0, 0, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(!has_bit(&q, 22)); CHECK(!has_bit(&q, 35));
    /* el portero que ya había tocado (tipo 7, acción) y otro toque a menos de 256: bit 55; más lejos, 56 */
    for (int far = 0; far < 2; far++) {
        setup(); start();
        ring_push(7, 12, 5, 0, 0, 2, 0); ring_extra(0, 0, 100.0f, 100.0f);
        for (int k = 0; k < 12; k++) tick(1, 1);                 /* la tarea de este primer toque sale y se descarta */
        ring_push(7, 1, 5, 0, 1, 2, 0); ring_extra(0, 0, far ? 5000.0f : 150.0f, 100.0f); tick(1, 1);
        CHECK(wait_root(20, 1, 29, &q) > 0);
        CHECK_EQ(has_bit(&q, 55), !far); CHECK_EQ(has_bit(&q, 56), far);
    }
    /* un jugador de campo no lanza la raíz 29 (el árbol solo habla del portero) y el juego parado la cancela */
    setup(); start();
    ring_push(3, 20, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(9, 6, 12, 0, 0, 1, 0); tick(1, 1);
    CHECK_EQ(wait_root(30, 1, 29, &q), 0);
    setup(); start();
    ring_push(4, 21, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(3, 20, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0); tick(1, 1);
    for (int k = 0; k < 12; k++) CHECK_EQ(find_root(tick(10, 1), 29), -1);     /* fase 10: el silbato */
    CHECK_EQ(wait_root(30, 1, 29, &q), 0);
    /* el segundo toque distinto cuenta aunque sea el hueco vacío del anillo (jugador 0), como en el PS2 (FUN_00340E90 solo salta el 0xFF) */
    setup(); start();
    ring_push(3, 20, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(7, 1, 5, 0, 1, 2, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 29, &q) > 0); CHECK(has_bit(&q, 61));
}

static void test_root31(void) {
    printf("  raíz 31: despeje (toque de tipo 2 del anillo)\n");
    r2_req q;
    setup(); start();
    poke16(g_chara(5) + PLAYER_DIR, 1);
    put(5, -12000.0f, 0.0f);                                     /* en su área */
    ring_push(1, 20, 13, 0, 7, 0, 0); tick(1, 1);                /* centro del rival */
    ring_push(2, 5, 0x10, 0, 0, 1, 0); ring_extra(0, 1000, 0, 0);
    int n = tick(1, 1);
    CHECK_EQ(find_root(n, 31), -1);
    const int w = wait_root(20, 1, 31, &q);
    CHECK_EQ(w, 8);                                              /* 4 ticks = 8 vblanks */
    CHECK(has_bit(&q, 0)); CHECK(has_bit(&q, 1)); CHECK(!has_bit(&q, 15));
    CHECK(has_bit(&q, 3)); CHECK(has_bit(&q, 25)); CHECK(has_bit(&q, 31)); CHECK(!has_bit(&q, 27));
    CHECK(has_bit(&q, 7)); CHECK(has_bit(&q, 24)); CHECK(has_bit(&q, 6));
    /* fuera del área: 15 en vez de 1; el balón venía de lejos (rec+0x24 >= 1280^2): 27 en vez de 3, 25 y 31 */
    setup(); start();
    poke16(g_chara(5) + PLAYER_DIR, 1);
    put(5, -3000.0f, 0.0f);
    ring_push(1, 20, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(2, 5, 13, 0, 0, 1, 0); ring_extra(0, 2000000u, 0, 0); tick(1, 1);
    CHECK(wait_root(20, 0, 31, &q) > 0);
    CHECK(!has_bit(&q, 0)); CHECK(!has_bit(&q, 1)); CHECK(has_bit(&q, 15)); CHECK(!has_bit(&q, 3)); CHECK(has_bit(&q, 27));
    CHECK(!has_bit(&q, 7)); CHECK(!has_bit(&q, 24));
    /* un despeje del equipo 1: el área propia se mira con su sentido (x * -1) */
    setup(); start();
    put(16, 12000.0f, 0.0f);
    ring_push(2, 16, 13, 0, 0, 1, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 31, &q) > 0); CHECK(has_bit(&q, 1));
    /* el pase anterior (tipo 1, subtipo 4) y el que lo interceptó: 37 con marca limpia, 36 con la marca 1 */
    setup(); start();
    ring_push(1, 20, 13, 0, 4, 0, 0); tick(1, 1);
    ring_push(2, 5, 13, 0, 0, 1, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 31, &q) > 0); CHECK(has_bit(&q, 37)); CHECK(!has_bit(&q, 36));
    setup(); start();
    ring_push(1, 20, 13, 1, 4, 0, 0); tick(1, 1);
    ring_push(2, 5, 13, 0, 0, 1, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 31, &q) > 0); CHECK(!has_bit(&q, 37)); CHECK(has_bit(&q, 36));
    /* sin el juego en marcha (p1 distinto de 1) el emisor no corre */
    setup(); start();
    ring_push(1, 20, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(2, 5, 13, 0, 0, 1, 0); tick(1, 1);
    for (int k = 0; k < 12; k++) CHECK_EQ(find_root(tick(10, 1), 31), -1);
    CHECK_EQ(wait_root(30, 1, 31, &q), 0);
}

static void test_name_zone(void) {
    printf("  raíz 9: zona del bit 0 (el nombre no se dice en el área, ni en el último tercio ni en la zona honda)\n");
    setup();
    poke16(g_chara(5) + PLAYER_DIR, 1);
    put(5, 0.0f, 0.0f);       CHECK(r2_name_zone_ok(5));
    put(5, 7000.0f, 3000.0f); CHECK(r2_name_zone_ok(5));
    put(5, 7700.0f, 0.0f);    CHECK(!r2_name_zone_ok(5));        /* último tercio (x > 7680) */
    put(5, -7000.0f, 0.0f);   CHECK(r2_name_zone_ok(5));
    put(5, -7700.0f, 0.0f);   CHECK(!r2_name_zone_ok(5));        /* zona honda de la propia mitad */
    put(5, -12000.0f, 0.0f);  CHECK(!r2_name_zone_ok(5));        /* área propia: el portero que atrapa no se nombra */
    put(1, -12500.0f, 200.0f);
    poke16(g_chara(1) + PLAYER_DIR, 1);
    CHECK(!r2_name_zone_ok(1));
    poke16(g_chara(16) + PLAYER_DIR, (uint16_t)-1);              /* el equipo 1 ataca hacia -x: su x se invierte */
    put(16, 7700.0f, 0.0f);   CHECK(!r2_name_zone_ok(16));       /* x * -1 = -7700: zona honda de su propia mitad */
    put(16, -7700.0f, 0.0f);  CHECK(!r2_name_zone_ok(16));       /* x * -1 = 7700: su último tercio */
    put(16, 3000.0f, 0.0f);   CHECK(r2_name_zone_ok(16));
}

static void test_misc(void) {
    printf("  fases y primer vblank\n");
    setup();
    r2_env e = { 1, 0, 1, 1 };
    CHECK_EQ(r2_frame(&e, g_out, 8), 0);                         /* fuera de partido */
    setup();
    ring_push(5, 6, 8, 0, 0, 0, 0);                              /* lo que ya había en el anillo al entrar no se dice */
    CHECK_EQ(tick(1, 1), 0);
    CHECK_EQ(tick(1, 1), 0);
    r2_spoke(30);
}


/* Raíz 24, bits 10 a 13 (FUN_003204B0): cómo salió el balón, con los dos últimos toques de jugadores distintos; los registros 0xFF no cuentan. */
static int bits_in(const int *b, int n, int bit) { for (int i = 0; i < n; i++) if (b[i] == bit) return 1; return 0; }
static void test_throwin_bits(void) {
    printf("  saque de banda: bits 10 a 13 desde el anillo\n");
    int b[4], n;
    setup();
    n = r2_throwin_bits(b, 4);                                  /* anillo vacío */
    CHECK_EQ(n, 0);
    /* el portero (tipo 7, s8 3) toca y el balón sale: bit 10; el aviso de balón fuera (0xFF) se salta */
    ring_push(7, 1, 12, 0, 0, 3, 0);
    ring_push(11, 0xFF, 12, 0, 0, 0, 0);
    n = r2_throwin_bits(b, 4);
    CHECK(bits_in(b, n, 10)); CHECK(!bits_in(b, n, 11)); CHECK(!bits_in(b, n, 12) && !bits_in(b, n, 13));
    /* un despeje (tipo 2) tras un pase (tipo 1, subtipo 4) sin la marca 1: bit 13; con la marca, bit 12 */
    setup();
    ring_push(1, 5, 12, 0, 4, 0, 0);
    ring_push(2, 8, 12, 0, 0, 0, 0);
    n = r2_throwin_bits(b, 4);
    CHECK(bits_in(b, n, 13)); CHECK(!bits_in(b, n, 12)); CHECK(!bits_in(b, n, 10));
    setup();
    ring_push(1, 5, 12, 1, 4, 0, 0);
    ring_push(2, 8, 12, 0, 0, 0, 0);
    n = r2_throwin_bits(b, 4);
    CHECK(bits_in(b, n, 12)); CHECK(!bits_in(b, n, 13));
    /* un despeje tras un toque del portero: bit 11 */
    setup();
    ring_push(7, 1, 12, 0, 0, 2, 0);
    ring_push(2, 8, 12, 0, 0, 0, 0);
    n = r2_throwin_bits(b, 4);
    CHECK(bits_in(b, n, 11));
    /* el último toque es el corte de un defensor (tipo 10): bit 9, como en 4 de los 5 saques del log de la 0.15 (hipótesis) */
    setup();
    ring_push(4, 6, 12, 1, 4, 1, 0);
    ring_push(10, 16, 12, 1, 1, 1, 0);
    ring_push(11, 0xFF, 12, 0, 0, 0, 0);
    put(16, 12000.0f, 0.0f);                                          /* el que corta (equipo 1, ataca hacia -x) está en su propia área */
    n = r2_throwin_bits(b, 4);
    CHECK_EQ(n, 1); CHECK(bits_in(b, n, 9));
    put(16, 2000.0f, 0.0f);                                           /* corta en el mediocampo (el rival atacaba): no es "buena defensa en su área" */
    n = r2_throwin_bits(b, 4);
    CHECK(!bits_in(b, n, 9));
    /* un toque cualquiera: ninguno */
    setup();
    ring_push(1, 5, 12, 0, 2, 0, 0);
    ring_push(4, 6, 12, 0, 0, 1, 0);
    CHECK_EQ(r2_throwin_bits(b, 4), 0);
}

/* Raíz 17 (FUN_0032A050): las zonas del que corta el pase, con su posición normalizada al sentido de ataque. */
static void test_interception_bits(void) {
    printf("  pase cortado: bits de zona de la raíz 17\n");
    int b[8], n;
    setup();
    put(3, 0.0f, 0.0f);                                          /* mediocampo del equipo 0 */
    n = r2_interception_bits(3, b, 8);
    CHECK(bits_in(b, n, 0) && bits_in(b, n, 3) && bits_in(b, n, 6));
    CHECK(!bits_in(b, n, 1) && !bits_in(b, n, 2) && !bits_in(b, n, 4) && !bits_in(b, n, 5));
    put(3, 10000.0f, 1000.0f);                                   /* área rival: 1 y 2 */
    n = r2_interception_bits(3, b, 8);
    CHECK(bits_in(b, n, 1) && bits_in(b, n, 2) && !bits_in(b, n, 3));
    put(3, -6000.0f, 3000.0f);                                   /* campo propio hondo: el bit 4, y el 3 también */
    n = r2_interception_bits(3, b, 8);
    CHECK(bits_in(b, n, 4) && bits_in(b, n, 3) && !bits_in(b, n, 5));
    put(3, -10000.0f, 0.0f);                                     /* área propia: 5 y 4, sin el 3 */
    n = r2_interception_bits(3, b, 8);
    CHECK(bits_in(b, n, 5) && bits_in(b, n, 4) && !bits_in(b, n, 3));
    put(14, 10000.0f, 0.0f);                                     /* el equipo 1 ataca hacia -x: su "área rival" está en x negativa */
    n = r2_interception_bits(14, b, 8);
    CHECK(!bits_in(b, n, 1) && bits_in(b, n, 5));
}

/* Raíz 35, clase del golpeo (FUN_00337BE0): centro por la derecha/izquierda/raso, tiro, pase raso, volea; un tiro (tipo 3) o nada, 10. */
static void test_shot_style(void) {
    printf("  raíz 35: clase del golpeo (centro, tiro, pase raso, volea)\n");
    static const struct { int type, sub; float z; int want; } k[] = {
        { 1, 7, 6000.0f, 2 }, { 1, 8, -6000.0f, 3 }, { 1, 7, 1000.0f, 4 }, { 1, 0x10, 500.0f, 6 }, { 1, 6, -500.0f, 7 },
        { 1, 4, 0.0f, 5 }, { 1, 0xD, 0.0f, 5 }, { 1, 0xC, 0.0f, 9 }, { 1, 0xB, 0.0f, 9 }, { 3, 0, 0.0f, 10 }, { 1, 2, 0.0f, 10 } };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        setup();
        ring_push(k[i].type, 5, 12, 0, k[i].sub, 1, 0);
        ring_extra(0, 0, 8000.0f, k[i].z);
        CHECK_EQ(r2_shot_style(), k[i].want);
    }
    /* con el aviso de balón fuera (tipo 11, jugador 0xFF) delante, se mira el toque siguiente */
    setup();
    ring_push(1, 5, 12, 0, 7, 1, 0); ring_extra(0, 0, 8000.0f, 6000.0f);
    ring_push(11, 0xFF, 12, 0, 1, 6, 0);
    CHECK_EQ(r2_shot_style(), 2);
}

/* Raíz 33 (FUN_003376B0): "desde lejos" (22), vaselina (23), por encima (15), cabezazo (18 a 20) desde el toque del tiro. */
static void test_shot33_bits(void) {
    printf("  raíz 33: desde lejos, vaselina, por encima y cabezazo\n");
    int b[8], n;
    setup();
    ring_push(3, 20, 13, 0, 0, 1, 0);                              /* tiro normal (subtipo-8 1, estado 0xD) */
    n = r2_shot33_bits(20, 6000.0f, b, 8);
    CHECK(bits_in(b, n, 1));                                        /* "no fue en palomita ni horizontal" */
    CHECK(bits_in(b, n, 22) && !bits_in(b, n, 23) && !bits_in(b, n, 15));   /* desde más de 4480 de la línea: "desde lejos" */
    n = r2_shot33_bits(20, 11000.0f, b, 8);
    CHECK(!bits_in(b, n, 22));                                       /* dentro de los 4480: no */
    setup();
    ring_push(3, 20, 0x10, 0, 0, 1, 0);
    n = r2_shot33_bits(20, 6000.0f, b, 8);
    CHECK(!bits_in(b, n, 22));                                       /* estado 0x10: no */
    setup();
    ring_push(3, 20, 13, 0, 0, 6, 0);
    n = r2_shot33_bits(20, 6000.0f, b, 8);
    CHECK(bits_in(b, n, 23) && !bits_in(b, n, 22));                  /* vaselina */
    setup();
    ring_push(3, 20, 13, 0, 0, 5, 0);
    n = r2_shot33_bits(20, 11000.0f, b, 8);
    CHECK(bits_in(b, n, 15));
    setup();
    ring_push(3, 20, 13, 0, 0, 8, 0);                              /* subtipo-8 8 (palomita u horizontal): sin el bit 1 la raíz calla */
    n = r2_shot33_bits(20, 11000.0f, b, 8);
    CHECK(!bits_in(b, n, 1));
    setup();
    ring_push(3, 20, 13, 0, 0, 3, 0);
    n = r2_shot33_bits(20, 11000.0f, b, 8);
    CHECK(bits_in(b, n, 18) && bits_in(b, n, 20) && !bits_in(b, n, 19));
    setup();
    ring_push(1, 20, 13, 0, 4, 1, 0);                                /* no es un toque de tiro (tipo 1) */
    CHECK_EQ(r2_shot33_bits(20, 6000.0f, b, 8), -1);
}

/* Raíz 35, bits 147 a 159: un tiro libre (subtipo 0xC) o un golpeo largo (subtipo 6) y la zona del balón. */
static void test_shot35_bits(void) {
    printf("  raíz 35: tiro libre y golpeo largo (147 a 159)\n");
    int b[16], n;
    setup();
    ring_push(1, 5, 12, 0, 0xC, 0, 0); ring_extra(0, 0, 9000.0f, 1000.0f);          /* tiro libre desde lejos del centro */
    n = r2_shot35_bits(b, 16);
    CHECK(bits_in(b, n, 153) && bits_in(b, n, 155) && bits_in(b, n, 156) && !bits_in(b, n, 152) && !bits_in(b, n, 158));
    setup();
    ring_push(1, 5, 12, 0, 0xC, 0, 0); ring_extra(0, 0, 3000.0f, 1000.0f);          /* y desde cerca del centro del campo */
    n = r2_shot35_bits(b, 16);
    CHECK(bits_in(b, n, 155) && bits_in(b, n, 158) && bits_in(b, n, 159) && !bits_in(b, n, 156));
    setup();
    ring_push(1, 5, 12, 0, 6, 0, 0); ring_extra(0, 0, 9000.0f, 0.0f);
    n = r2_shot35_bits(b, 16);
    CHECK(bits_in(b, n, 152) && bits_in(b, n, 153) && !bits_in(b, n, 155));
    setup();
    ring_push(1, 5, 12, 0, 4, 0, 0);
    CHECK_EQ(r2_shot35_bits(b, 16) == 0 || !bits_in(b, r2_shot35_bits(b, 16), 153), 1);
}

/* Raíz 31: si el rival toca el balón antes de que corra el emisor, no se dice el despeje; raíz 57: un centro del registro de toques. */
static void test_clearance_rival_and_cross(void) {
    printf("  despeje interceptado por el rival y centro por el registro de toques\n");
    r2_req q;
    setup(); start();
    poke16(g_chara(5) + PLAYER_DIR, 1);
    put(5, -3000.0f, 0.0f);
    ring_push(1, 20, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(2, 5, 13, 0, 0, 1, 0); tick(1, 1);                     /* despeje del 5 (equipo 0) */
    ring_push(4, 20, 13, 0, 0, 1, 0); tick(1, 1);                    /* el 20, del otro equipo, ya la tiene */
    CHECK_EQ(wait_root(30, 1, 31, &q), 0);                         /* no se dice nada */
    setup(); start();
    ring_push(1, 20, 13, 0, 0, 0, 0); tick(1, 1);
    ring_push(2, 5, 13, 0, 0, 1, 0); tick(1, 1);
    ring_push(4, 6, 13, 0, 0, 1, 0); tick(1, 1);                     /* la toca un compañero: sigue valiendo */
    CHECK(wait_root(30, 1, 31, &q) > 0);
    /* un centro (tipo 1, subtipo 7) lanza la raíz 57 a los 5 ticks; otro del mismo equipo a los 3 s, con el bit 1 */
    setup(); start();
    ring_push(1, 5, 13, 0, 7, 0, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 57, &q) > 0);
    CHECK(!has_bit(&q, 1));
    ring_push(1, 5, 13, 0, 7, 0, 0); tick(1, 1);
    CHECK(wait_root(20, 1, 57, &q) > 0);
    CHECK(has_bit(&q, 1));
}

int main(void) {
    printf("test_roots_r2\n");
    test_geometry();
    test_ring_and_root22();
    test_root30();
    test_root29();
    test_keeper_group();
    test_keeper_kick_out_is_not_a_catch();
    test_root31();
    test_name_zone();
    test_root58();
    test_27_28();
    test_56();
    test_throw_in();
    test_throwin_bits();
    test_interception_bits();
    test_shot_style();
    test_shot33_bits();
    test_shot35_bits();
    test_clearance_rival_and_cross();
    test_penalty();
    test_misc();
    printf(g_failures ? "FALLÓ (%d)\n" : "OK\n", g_failures);
    return g_failures != 0;
}
