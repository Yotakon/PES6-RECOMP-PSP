/* Las raíces de faltas (roots_r3.c) dentro del director: una falta con tarjeta pasa por el guion del PS2 y suena el clip
 * de la hoja cuyos bits pone el módulo. Usa un guion sintético con las raíces 41, 42 y 48. */
#include <stdio.h>
#include <string.h>

#include "../../runtime/common/comm/bank.h"
#include "../../runtime/common/comm/director.h"
#include "../../runtime/common/comm/voice.h"
#include "../../runtime/common/comm/pes6.h"
#include "../../runtime/common/comm/ps2tree.h"
#include "../../runtime/common/comm/roots_r3.h"
#include "game_support.h"

#define NCLIPS 13127
#define STATS   0x09100000u
#define BALL    0x09110000u
#define DBBASE  0x09120000u

static bank_t g_bank;
static char g_afs_path[] = "/tmp/pes6comm_test_XXXXXX";

static void make_bank(void) {
    int fd = mkstemp(g_afs_path);
    FILE *f = fdopen(fd, "wb");
    uint32_t hdr[2] = { 0x00534641u, NCLIPS };            /* "AFS\0" */
    fwrite(hdr, 4, 2, f);
    for (uint32_t i = 0; i < NCLIPS; i++) {
        /* 3 s por clip; los huecos de nombres (8157..13126) de 72 bytes salvo el nombre 8693 y su variante */
        uint32_t size = 13500u * 3;
        if (i >= 8157 && i != 8693 && i != 12736) size = 72;
        uint32_t e[2] = { 0x1000u + i, size };
        fwrite(e, 4, 2, f);
    }
    fclose(f);
    CHECK_EQ(bank_open(&g_bank, g_afs_path), 0);
    CHECK_EQ(g_bank.count, NCLIPS);
}

static void setup_match(void) {
    ram_reset();
    poke8(R3_A_G_F24, 1);                                        /* FUN_0030DBA0 == 0 */
    poke8(R3_A_FIT_SHEETS + 0xD4, 1); poke8(R3_A_FIT_SHEETS + 0x6900 + 0xD4, 1);   /* FUN_0030F050 == 0 */
    poke32(A_SCENE_STACK, SCENE_MATCH);
    poke32(A_OVL_GAME_AT, A_MWO3_MAGIC);
    poke32(A_OVL_GAME_AT + 4, OVL_GAME_ID);
    poke16(A_MATCH_TEAMS, 10);
    poke16(A_MATCH_TEAMS + 2, 20);
    poke32(A_TEAM_STATS_PTR, STATS);
    poke32(A_BALL_PTR, BALL);
    poke32(A_PLAYER_DB_PTR, DBBASE);
    /* porteros: el registro 1 es del equipo 0 y defiende x < 0; el 12, del equipo 1 */
    poke8(g_chara(1) + PLAYER_TEAM, 0);  pokef(g_chara(1) + PLAYER_POS, -13000.0f);
    poke8(g_chara(12) + PLAYER_TEAM, 1); pokef(g_chara(12) + PLAYER_POS, 13000.0f);
    /* el jugador 18 es del equipo 1, ficha 3; su id en la base es 1901 y su callname el clip 8693 */
    poke8(g_chara(18) + PLAYER_TEAM, 1);
    poke8(g_chara(18) + PLAYER_SLOT, 3);
    poke16(A_SHEETS + 1 * SHEET_TEAM_SIZE + 3 * SHEET_SIZE + SHEET_DB_ID, 1901);
    poke16(DBBASE + 1901 * PLAYER_DB_SIZE + DB_CALLNAME, 8693);
}

static void step(int n) {
    for (int i = 0; i < n; i++) { director_frame(); voice_fake_tick(); }
}

static int said(uint32_t clip) {
    for (int i = 0; i < g_said_n; i++) if (g_said_log[i].clip == clip) return 1;
    return 0;
}
static uint32_t t_n[32][5], t_it[64];
static int t_nn, t_ni;
static uint32_t T_W0(int top, int leaf, int cond, int mode) {      /* bit 9 puesto: puede hablar aunque haya otro */
    return ((uint32_t)top << 24) | ((leaf ? 1u : 0u) << 23) | ((uint32_t)cond << 10) | (1u << 9) | ((uint32_t)mode << 5) | 0x1Fu;
}
static int t_node(uint32_t w0, int cnt, uint32_t x0, const uint32_t *items) {
    const int i = t_nn++;
    t_n[i][0] = x0; t_n[i][1] = 0; t_n[i][2] = w0; t_n[i][3] = ((uint32_t)cnt << 24) | (100u << 16) | 0xFFu; t_n[i][4] = (uint32_t)t_ni;
    for (int k = 0; k < cnt; k++) t_it[t_ni++] = items[k];
    return i;
}
static int t_leaf(int clip, int cond, uint32_t x0) {
    const uint32_t it[1] = { 0x20000u | (uint32_t)clip };
    return t_node(T_W0(0x1C, 1, cond, 5), 1, x0, it);
}

static void build_script(const char *path) {
    t_nn = t_ni = 0;
    /* raíz 41: el bit 0x3b (primera amarilla) dice 4730; la roja (0x39), 4731; el resto, nada */
    const int a1 = t_leaf(4730, 0x3b, 0), a2 = t_leaf(4731, 0x39, 0);
    const uint32_t i41[2] = { (uint32_t)a1, (uint32_t)a2 };
    const int r41 = t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 2, 0, i41);
    /* raíz 42: bit 0x41 (primera amarilla), 4785 */
    const int b1 = t_leaf(4785, 0x41, 0);
    const uint32_t i42[1] = { (uint32_t)b1 };
    const int r42 = t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 1, 0, i42);
    /* raíz 48: la condición de la raíz es el bit 0; la hoja, 4924 */
    const int c1 = t_leaf(4924, P2_ALWAYS, 0);
    const uint32_t i48[1] = { (uint32_t)c1 };
    const int r48 = t_node(T_W0(0x1D, 0, 0, 4), 1, 0, i48);
    uint32_t roots[81];
    for (int i = 0; i < 81; i++) roots[i] = 0xFFFFFFFFu;
    roots[41] = (uint32_t)r41; roots[42] = (uint32_t)r42; roots[48] = (uint32_t)r48;
    FILE *f = fopen(path, "wb");
    uint32_t hdr[3] = { 81, (uint32_t)t_nn, (uint32_t)t_ni };
    fwrite("P2C1", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 81, f);
    fwrite(t_n, 20, (size_t)t_nn, f); fwrite(t_it, 4, (size_t)t_ni, f);
    fclose(f);
}

static void foul_scenario(int level, int yellow_flag) {
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 3, 0);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r3.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 1);
    step(900);
    g_said_n = 0;
    /* falta del jugador 18 (equipo 1) sobre el 3, con el silbato */
    poke8(g_chara(3) + PLAYER_TEAM, 0); poke8(g_chara(3) + PLAYER_SLOT, 2);
    poke16(g_chara(18) + R3_PLAYER_DIR, (uint16_t)-1);
    poke8(R3_A_CARD_LEVEL, (uint8_t)level);
    poke8(R3_A_FOUL_CULPRIT, 18); poke8(R3_A_FOUL_VICTIM, 3);
    pokef(R3_A_BALL_X, 3000.0f); pokef(R3_A_BALL_Z, 0.0f);
    poke8(R3_A_STOP_DETAIL, 1); poke8(A_STOP_CAUSE, 4); poke8(A_RESTART_TYPE, 4);
    poke8(A_PHASE + 1, 10);
    step(3);
    if (yellow_flag) poke32(R3_A_EVFLAGS, 1u << R3_EVF_YELLOW1);
    poke8(R3_A_SCENE_ID, 2);
    poke8(A_PHASE + 1, 12); poke8(A_PHASE + 3, 3);
    step(300);
    poke32(R3_A_CUT_FLAGS, 0x20); poke8(A_PHASE + 3, 5);
    step(300);
}

int main(void) {
    printf("test_roots_r3_director\n");
    make_bank();
    build_script("/tmp/pes6comm_r3.ps2");
    director_set_options(0, 2000);
    foul_scenario(3, 1);                          /* primera amarilla: 41 y 42 dicen su línea */
    CHECK(said(4730)); CHECK(said(4785)); CHECK(!said(4731));
    foul_scenario(4, 0);                          /* roja: la 41 dice la de la roja; la 42 no tiene hoja para ella */
    CHECK(said(4731)); CHECK(!said(4730)); CHECK(!said(4785));
    /* tiro libre: la raíz 48 (bit 0: el balón en el campo contrario del que saca) */
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 3, 0);
    CHECK_EQ(director_load_script("/tmp/pes6comm_r3.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1);
    step(900);
    g_said_n = 0;
    poke8(g_chara(3) + PLAYER_TEAM, 0); poke8(g_chara(3) + PLAYER_SLOT, 2); poke16(g_chara(3) + R3_PLAYER_DIR, 1);
    poke16(g_chara(18) + R3_PLAYER_DIR, (uint16_t)-1);
    poke8(R3_A_CARD_LEVEL, 1); poke8(R3_A_FOUL_CULPRIT, 3); poke8(R3_A_FOUL_VICTIM, 18);
    poke8(R3_A_FK_TAKER, 18);
    pokef(R3_A_BALL_X, -6000.0f); pokef(R3_A_BALL_Z, 0.0f);          /* para el 18 (dirección -1) es x = +6000 */
    poke8(R3_A_STOP_DETAIL, 1); poke8(A_STOP_CAUSE, 4); poke8(A_RESTART_TYPE, 4);
    poke8(A_PHASE + 1, 10);
    step(3);
    poke8(A_PHASE + 1, 0x0E); poke8(A_PHASE + 2, 0x10);
    step(300);
    CHECK(said(4924));
    bank_close(&g_bank);
    remove(g_afs_path);
    printf(g_failures ? "FALLÓ (%d)\n" : "OK\n", g_failures);
    return g_failures != 0;
}
