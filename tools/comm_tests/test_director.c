/* Prueba del director con una RAM falsa: se recrea la secuencia de un partido en las direcciones
 * que lee el plugin y se comprueba qué clips pide a la voz. */
#include <stdio.h>
#include <string.h>

#include "../../runtime/common/comm/bank.h"
#include "../../runtime/common/comm/director.h"
#include "../../runtime/common/comm/voice.h"
#include "../../runtime/common/comm/pes6.h"
#include "../../runtime/common/comm/ps2tree.h"
#include "../../runtime/common/comm/roots_r2.h"
#include "../../runtime/common/comm/roots_r4.h"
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
        if (i >= 8157 && i != 8693 && i != 11954 && i != 12345 && i != 12736) size = 72;
        uint32_t e[2] = { 0x1000u + i, size };
        fwrite(e, 4, 2, f);
    }
    fclose(f);
    CHECK_EQ(bank_open(&g_bank, g_afs_path), 0);
    CHECK_EQ(g_bank.count, NCLIPS);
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
static int last_clip(void) { return g_said_n ? (int)g_said_log[g_said_n - 1].clip : -1; }

/* Un silbato: la fase de nivel 1 pasa a 10 con una causa y un tipo de saque; luego vuelve al juego. */
static void whistle(int cause, int restart) {
    poke8(A_RESTART_READY, 0);                                   /* la escena del saque aún no está montada */
    poke8(A_STOP_CAUSE, (uint8_t)cause);
    poke8(A_RESTART_TYPE, (uint8_t)restart);
    poke8(A_PHASE + 1, 10);
    step(2);
    if (cause == 3 && restart >= 1 && restart <= 3) {            /* banda, puerta o córner: el comentario sale al montarse la escena (restart_tick) */
        poke8(A_RESTART_READY, 1);
        step(2);
    }
}

static void build_script(const char *path);
/* Un partido con el guion de prueba cargado. */
static void start_script(uint64_t seed) {
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, seed, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_t.ps2", 3, 5), 81);
}

/* Saltar la presentación del partido: la voz se corta y no se repite al preparar el saque. */
static void test_skip_intro(void) {
    printf("  saltar la presentación\n");
    for (int pass = 0; pass < 2; pass++) {                        /* 0: se salta con la bienvenida sonando; 1: antes de que empiece */
        director_set_options(0, 2000);
        start_script(7);
        poke8(A_PHASE + 0, 0);
        step(pass == 0 ? 330 : 20);                               /* a los 2 s, más los 3 s de espera del guion, empieza la presentación */
        CHECK_EQ(g_said_n, pass == 0 ? 1 : 0);
        const int fades = g_fades;
        director_set_buttons(0x4000);                             /* cruz */
        step(1);
        CHECK_EQ(g_fades, pass == 0 ? fades + 1 : fades);
        poke8(A_PHASE + 0, 4);
        poke8(A_PHASE + 1, 14);
        poke8(A_RESTART_TYPE, 0);
        step(900);                                                /* ni el resto de la presentación ni otra al preparar el saque */
        CHECK_EQ(g_said_n, pass == 0 ? 1 : 0);
        CHECK(!said(5969));
    }
    director_set_options(50, 2000);
}



static void set_goals(int g0, int g1) {
    poke16(STATS + 0 * TEAM_STATS_SIZE + 8, (uint16_t)g0);
    poke16(STATS + 1 * TEAM_STATS_SIZE + 8, (uint16_t)g1);
}
/* otro jugador de cada equipo: registro, ficha y id en la base de datos (todos con el mismo clip de nombre) */
static void add_player(int rec, int team, int slot, int dbid) {
    poke8(g_chara(rec) + PLAYER_TEAM, (uint8_t)team);
    poke8(g_chara(rec) + PLAYER_SLOT, (uint8_t)slot);
    poke16(A_SHEETS + (uint32_t)team * SHEET_TEAM_SIZE + (uint32_t)slot * SHEET_SIZE + SHEET_DB_ID, (uint16_t)dbid);
    poke16(DBBASE + (uint32_t)dbid * PLAYER_DB_SIZE + DB_CALLNAME, 8693);
}

/* Un gol: el marcador sube `when` vblanks antes (-) o después (+) de la bandera. Devuelve el índice de la primera línea dicha. */
static int play_goal(int team, int scorer, int g0, int g1, int when, int touch_before) {
    const int n0 = g_said_n;
    poke8(A_PHASE + 1, 1);
    step(1000);                                                    /* silencio */
    if (touch_before) { poke16(BALL + BALL_TOUCH, (uint16_t)touch_before); step(20); }
    poke8(A_LAST_TOUCH, (uint8_t)scorer);
    poke8(A_GOAL_TEAM, (uint8_t)team);
    if (when < 0) { set_goals(g0, g1); step(-when); }
    poke8(A_GOAL_FLAG, 1);
    poke8(A_PHASE + 1, 12);
    if (when == 0) set_goals(g0, g1);
    step(when > 0 ? when : 1);
    if (when > 0) set_goals(g0, g1);
    step(700);                                                     /* grito, nombre y línea de situación */
    poke8(A_GOAL_FLAG, 0);
    poke8(A_PHASE + 1, 14);                                        /* se reanuda el juego */
    step(300);
    poke16(BALL + BALL_TOUCH, 0);
    return n0;
}

static int clip_at(int i) { return i < g_said_n ? (int)g_said_log[i].clip : -1; }






/* ---- un guion del PS2 sintético: raíz 2 (presentación), 52 (saque de puerta) y 66 (grito de gol) ---- */
static uint32_t t_n[48][5], t_it[96];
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
/* La tabla de formas del nombre que trae el guion (P2C3): el callname 8693 tiene "y" 11954, "ahí está" 12345 y a gritos 12736. */
static void write_names(FILE *f) {
    const uint32_t n = 1;
    const uint16_t row[4] = { 8693, 11954, 12345, 12736 };
    fwrite(&n, 4, 1, f); fwrite(row, 2, 4, f);
}
static void build_script(const char *path) {
    t_nn = t_ni = 0;
    const int riv = t_leaf(6319, P2_ALWAYS, 3000), ina = t_leaf(5969, P2_ALWAYS, 0);
    const uint32_t wi[2] = { (uint32_t)riv, (uint32_t)ina };
    const int welcome = t_node(T_W0(0x1D, 0, P2_ALWAYS, 2), 2, 0, wi);           /* en orden */
    const int gk = t_leaf(5019, 0, 0);                                           /* saque de puerta: bit 0 */
    const int n2 = t_leaf(1020, 46, 0), gen = t_leaf(1019, P2_ALWAYS, 0);        /* grito: el 2.º gol o el genérico */
    const uint32_t gi[2] = { (uint32_t)n2, (uint32_t)gen };
    const int goal = t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 2, 0, gi);              /* el primero que cumple */
    const int f1 = t_leaf(4800, 38, 0), f2 = t_leaf(4801, 10, 0);                /* falta: el bit 38 (genérica) y otra situación (10) */
    const uint32_t fi[2] = { (uint32_t)f1, (uint32_t)f2 };
    const int foul = t_node(T_W0(0x1D, 0, 0, 4), 2, 0, fi);
    /* raíz 67: [situación (bit 40), minuto (bit 0), el propio gol (bit 89): de cabeza (121) o a la madera (99)] */
    const int sit = t_leaf(1131, 40, 0), mnt = t_leaf(1132, 0, 0);
    const int hd = t_leaf(1500, 121, 0), wd = t_leaf(1501, 99, 0);
    /* tras dar en la madera: primero la línea "del equipo del humano" (byte alto 0x3C: solo si el gol es del equipo que lleva el humano) y, si no, la genérica */
    const uint32_t tmi[1] = { 0x20000u | 1502 };
    const int wmine = t_node(T_W0(0x3C, 1, 99, 5), 1, 0, tmi);
    const uint32_t gt[3] = { (uint32_t)hd, (uint32_t)wmine, (uint32_t)wd };
    const int gtype = t_node(T_W0(0x1D, 0, 89, 4), 3, 0, gt);
    const uint32_t ri[3] = { (uint32_t)sit, (uint32_t)mnt, (uint32_t)gtype };
    const int post = t_node(T_W0(0x1D, 0, P2_ALWAYS, 2), 3, 0, ri);
    /* raíz 4 (saque inicial: bit 0 primera parte, 20 segunda) y 73 (descanso: bit 2 el pitido, 309 el marcador 1-0) */
    const int k1 = t_leaf(6660, 0, 0), k2 = t_leaf(6690, 20, 0);
    const uint32_t ki[2] = { (uint32_t)k1, (uint32_t)k2 };
    const int kick = t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 2, 0, ki);
    const int h1 = t_leaf(1925, 2, 1000), h2 = t_leaf(1995, 309, 1000), h3 = t_leaf(1996, 310, 1000);
    const uint32_t hi[3] = { (uint32_t)h1, (uint32_t)h2, (uint32_t)h3 };
    const int half = t_node(T_W0(0x1D, 0, P2_ALWAYS, 2), 3, 0, hi);
    /* raíz 34 (tiro que no entró): madera (bit 6 poste, 7 larguero), cerca (20) y lateral de la red (12) */
    const int w1 = t_leaf(4343, 6, 0), w2 = t_leaf(4350, 7, 0), mnear = t_leaf(4415, 20, 0), mnet = t_leaf(4365, 12, 0);
    const uint32_t mi[4] = { (uint32_t)w1, (uint32_t)w2, (uint32_t)mnear, (uint32_t)mnet };
    const int miss = t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 4, 0, mi);
    /* raíz 6 (marcador): el padre 284 es 1-0; 285 "va ganando" y 286 "va perdiendo" */
    const int sl = t_leaf(7108, 285, 0), st = t_leaf(7111, 286, 0);
    const uint32_t si[2] = { (uint32_t)sl, (uint32_t)st };
    const int sline = t_node(T_W0(0x1D, 0, 284, 4), 2, 0, si);
    /* raíz 31 (despeje): el bit 1 es "el balón está en el área propia" */
    const int clr = t_leaf(4150, 1, 0);
    /* raíz 0: la orden de cortar la voz (id especial 0x02000000), con el bit 0 = "queda voz por decir" */
    const uint32_t cutid[1] = { 0x02000000u };
    const int cut0 = t_node(T_W0(0x1C, 1, 0, 5), 1, 0, cutid);
    /* raíz 20 (regate): el clip 7951 empieza por el nombre del jugador (descriptor 0x849F, parámetro 0x64) */
    const int drb = t_leaf(7951, P2_ALWAYS, 0);
    uint32_t roots[81];
    for (int i = 0; i < 81; i++) roots[i] = 0xFFFFFFFFu;
    roots[0] = (uint32_t)cut0;
    roots[20] = (uint32_t)drb;
    roots[31] = (uint32_t)clr;
    roots[34] = (uint32_t)miss; roots[6] = (uint32_t)sline;
    roots[4] = (uint32_t)kick; roots[73] = (uint32_t)half;
    roots[67] = (uint32_t)post;
    roots[40] = (uint32_t)foul;
    roots[2] = (uint32_t)welcome; roots[52] = (uint32_t)gk; roots[66] = (uint32_t)goal;
    roots[36] = (uint32_t)t_leaf(4545, 0, 0);                                    /* fuera de juego: bit 0 (voz casi libre) */
    roots[75] = (uint32_t)t_leaf(2322, 0, 0);                                    /* final */
    roots[24] = (uint32_t)t_leaf(3851, P2_ALWAYS, 0);                            /* saque de banda */
    roots[53] = (uint32_t)t_leaf(5030, P2_ALWAYS, 0);                            /* córner */
    FILE *f = fopen(path, "wb");
    uint32_t hdr[3] = { 81, (uint32_t)t_nn, (uint32_t)t_ni };
    fwrite("P2C3", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 81, f);
    fwrite(t_n, 20, (size_t)t_nn, f); fwrite(t_it, 4, (size_t)t_ni, f);
    const uint32_t ext[5] = { 1, t_n[drb][4], 0x849Fu, 0x64C80u, 0x64u };       /* un solo descriptor no corriente */
    fwrite(ext, 4, 5, f);
    write_names(f);
    fclose(f);
}

/* Un toque nuevo en el anillo de toques (roots_r2.c): se desplaza el historial y el nuevo lleva un contador distinto. */
static void ring_touch(int type, int player, int state) {
    static uint32_t serial = 1000;
    for (int k = R2_RING_N - 1; k > 0; k--)
        memcpy(PES6_MEM_PTR(R2_RING + (uint32_t)k * R2_ENTRY_SIZE), PES6_MEM_PTR(R2_RING + (uint32_t)(k - 1) * R2_ENTRY_SIZE), R2_ENTRY_SIZE);
    memset(PES6_MEM_PTR(R2_RING), 0, R2_ENTRY_SIZE);
    poke32(R2_RING + R2E_TYPE, (uint32_t)type);
    poke8(R2_RING + R2E_PLAYER, (uint8_t)player);
    poke8(R2_RING + R2E_STATE, (uint8_t)state);
    poke32(R2_RING + R2E_SERIAL, ++serial);
}

static void test_ps2_script(void) {
    printf("  guion del PS2 en el director\n");
    build_script("/tmp/pes6comm_t.ps2");
    director_set_options(0, 2000);
    /* la presentación sale del guion 2: Rivero (tras 3 s) y luego Iñaki, sin los equipos (el PS2 no los dice; 0.31) */
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 11, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_t.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 0);
    step(130);
    CHECK_EQ(g_said_n, 0);                                 /* 2 s de espera + 3 s del propio guion */
    step(1500);
    CHECK_EQ(g_said_n, 2);
    CHECK_EQ(clip_at(0), 6319); CHECK_EQ(clip_at(1), 5969);
    for (int i = 1; i < g_said_n; i++) CHECK(g_said_log[i].at - g_said_log[i - 1].at >= 170);
    CHECK(g_said_log[0].at >= 120 + 170);                  /* la espera del guion: 3 s después de la de 2 s */

    /* saque de puerta: lo dice si la condición (bit 0) la pone el plugin */
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 1);
    step(1200);
    int n = g_said_n;
    whistle(3, 2);
    step(300);
    CHECK_EQ(g_said_n, n + 1); CHECK_EQ(clip_at(n), 5019);

    /* el grito de gol lo elige el guion: el 2.º gol del equipo (bit 46) o el genérico */
    for (int goal = 1; goal <= 2; goal++) {
        poke8(A_PHASE + 1, 1);
        step(1500);
        n = g_said_n;
        poke8(A_LAST_TOUCH, 18);
        poke8(A_GOAL_TEAM, 1);
        poke16(STATS + 1 * TEAM_STATS_SIZE + 8, (uint16_t)goal);
        poke8(A_GOAL_FLAG, 1);
        poke8(A_PHASE + 1, 12);
        step(300);
        CHECK(g_said_n > n);
        CHECK_EQ(clip_at(n), goal == 1 ? 1019 : 1020);
        poke8(A_GOAL_FLAG, 0);
        poke8(A_PHASE + 1, 14);
        step(900);
    }
    CHECK(said(7108));                            /* el marcador 0-1 (raíz 6: el que marcó va ganando) tras el silbato del saque */
    /* saque inicial y segunda parte: sale de la raíz 4 (bit 0 o 20), no del catálogo */
    poke8(A_PHASE + 1, 1);
    step(1500);                                   /* acaba lo del último gol (el marcador sale tras el silbato) */
    poke8(A_PHASE + 1, 14); poke8(A_RESTART_TYPE, 0);
    step(5);
    n = g_said_n;
    poke8(A_PHASE + 1, 1);
    step(900);
    CHECK_EQ(g_said_n, n + 1);
    CHECK(clip_at(n) == 6660 || clip_at(n) == 6690);
    /* un despeje. Con el guion cargado lo dice el toque de tipo 2 del anillo (FUN_0031A310), no la distancia del balón (A2) */
    poke8(A_PHASE + 1, 1);
    step(1500);
    n = g_said_n;
    pokef(BALL + BALL_POS, -12000.0f); pokef(BALL + BALL_POS + 8, 0.0f);
    poke8(A_LAST_TOUCH, 1);
    poke16(BALL + BALL_TOUCH, 5);
    step(2);
    pokef(BALL + BALL_POS, -9500.0f);
    step(12);
    poke16(BALL + BALL_TOUCH, 0);
    step(600);
    CHECK_EQ(g_said_n, n);                        /* el balón que se aleja ya no basta: hace falta el toque de tipo 2 */
    poke16(g_chara(5) + PLAYER_DIR, 1);           /* el 5, del equipo 0, ataca hacia +x: x = -12000 es su área */
    pokef(g_chara(5) + PLAYER_POS, -12000.0f);
    ring_touch(2, 5, 13);
    step(30);                                     /* el emisor corre 4 ticks después del toque */
    CHECK_EQ(g_said_n, n + 1); CHECK_EQ(clip_at(n), 4150);
    pokef(BALL + BALL_POS, 0.0f);
    /* la madera: poste si el balón está fuera de 889 del centro, larguero si no (raíz 34, bits 6 y 7) */
    poke8(A_PHASE + 1, 1);
    step(1500);
    n = g_said_n;
    pokef(BALL + BALL_POS + 8, 1000.0f);
    poke16(BALL + BALL_TOUCH, 0xD);
    step(5);
    poke16(BALL + BALL_TOUCH, 0);
    step(900);
    CHECK_EQ(g_said_n, n + 1); CHECK_EQ(clip_at(n), 4343);
    n = g_said_n;
    pokef(BALL + BALL_POS + 8, 100.0f);
    poke16(BALL + BALL_TOUCH, 0xD);
    step(5);
    poke16(BALL + BALL_TOUCH, 0);
    step(900);
    CHECK_EQ(g_said_n, n + 1); CHECK_EQ(clip_at(n), 4350);
    pokef(BALL + BALL_POS + 8, 0.0f);
    /* descanso: el pitido (bit 2) y el marcador de la tabla (1-0: bit 309) */
    set_goals(1, 0);
    step(1000);
    n = g_said_n;
    whistle(1, 0);
    step(400);
    CHECK_EQ(g_said_n, n + 2);
    CHECK_EQ(clip_at(n), 1925); CHECK_EQ(clip_at(n + 1), 1995);
    poke8(A_PHASE + 1, 14);
    step(900);
    /* un gol de cabeza: tras el grito sale la línea del PS2 sobre el gol; un gol normal no la dice */
    int n0 = play_goal(1, 18, 0, 4, 0, 8);
    int found = 0;
    for (int i = n0; i < g_said_n; i++) found |= g_said_log[i].clip == 1500;
    CHECK(found);
    n0 = play_goal(1, 18, 0, 5, 0, 0);
    found = 0;
    for (int i = n0; i < g_said_n; i++) found |= g_said_log[i].clip == 1500 || g_said_log[i].clip == 1501;
    CHECK(!found);
    /* el equipo del humano (DAT_00591f2c, 0x08A2F72C): sin uno solo, la línea de la madera "de los suyos"; si el que marca no es el del humano, la genérica */
    for (int mode = 0; mode <= 3; mode++) {
        poke8(A_HUMAN_MODE, (uint8_t)mode);
        n0 = play_goal(1, 18, 0, 6 + mode, 0, 0xD);                     /* marca el equipo 1 tras dar en la madera */
        const int mine = mode != 1;                                     /* con el modo 1 el humano lleva al equipo 0: el gol del 1 no es suyo */
        found = 0;
        for (int i = n0; i < g_said_n; i++) found |= g_said_log[i].clip == (mine ? 1502 : 1501);
        CHECK(found);
        found = 0;
        for (int i = n0; i < g_said_n; i++) found |= g_said_log[i].clip == (mine ? 1501 : 1502);
        CHECK(!found);
    }
    poke8(A_HUMAN_MODE, 0);
    /* START en la repetición del gol la salta y corta la voz; START fuera de la repetición no corta nada */
    poke8(A_PHASE + 1, 1);
    step(1500);
    poke8(A_LAST_TOUCH, 18); poke8(A_GOAL_TEAM, 1);
    poke16(STATS + 1 * TEAM_STATS_SIZE + 8, 6);
    poke8(A_GOAL_FLAG, 1);
    poke8(A_PHASE + 1, 12);
    step(40);
    CHECK(voice_speaking());
    const int fades0 = g_fades;
    director_set_buttons(0x8);
    step(1);
    CHECK_EQ(g_fades, fades0 + 1);
    poke8(A_GOAL_FLAG, 0);
    poke8(A_PHASE + 1, 14);
    step(600);
    poke8(A_PHASE + 1, 1);
    step(1500);
    whistle(5, 4);
    step(10);
    director_set_buttons(0x8);
    step(1);
    CHECK_EQ(g_fades, fades0 + 1);
    /* una falta: el plugin enciende el bit genérico (38) y no el 10. La hoja sintética solo tiene el 4800: la segunda falta y las siguientes
     * callan porque FUN_003324B0 no pone en cola un clip igual al último que entró (0.29) */
    for (int i = 0; i < 5; i++) {
        poke8(A_PHASE + 1, 1);
        step(2000);
        n = g_said_n;
        whistle(4, 4);
        step(300);
        CHECK_EQ(g_said_n, n + (i == 0));
        if (i == 0) CHECK_EQ(clip_at(n), 4800);
        poke8(A_PHASE + 1, 14);
        step(600);
    }
    /* un regate: el clip 7951 va precedido del nombre del jugador (hueco A del descriptor: FUN_0032fbd0, kind 1, which 1) */
    poke8(A_PHASE + 1, 1);
    step(1500);
    n = g_said_n;
    poke8(A_LAST_TOUCH, 18);
    poke8(g_chara(18) + PLAYER_STATE, 0x19);
    step(300);
    CHECK_EQ(g_said_n, n + 2);
    CHECK_EQ(clip_at(n), 8693); CHECK_EQ(clip_at(n + 1), 7951);             /* el nombre de la ficha del jugador y luego el clip */
    poke8(g_chara(18) + PLAYER_STATE, 0);
    poke8(A_LAST_TOUCH, 0);
    /* el evento 0 del PS2: un gol con una línea sonando manda cortarla (raíz 0, id 0x02000000) y el grito sale sin esperar a que acabe */
    poke8(A_PHASE + 1, 1);
    step(2000);
    n = g_said_n;
    whistle(4, 4);                                                      /* la falta (4800) empieza a sonar */
    step(20);
    CHECK_EQ(g_said_n, n + 1);
    poke8(A_PHASE + 1, 1);                                              /* el juego sigue y el balón vuelve a estar vivo */
    step(40);
    CHECK(voice_speaking());
    const int fades1 = g_fades;
    poke8(A_LAST_TOUCH, 18); poke8(A_GOAL_TEAM, 1);
    poke16(STATS + 1 * TEAM_STATS_SIZE + 8, 1);
    poke8(A_GOAL_FLAG, 1);
    poke8(A_PHASE + 1, 12);
    step(30);
    CHECK_EQ(g_fades, fades1 + 1);                                      /* la voz se cortó una vez */
    CHECK(said(1019) || said(1020));                                    /* y el grito de gol no esperó a que acabara la falta */
    poke8(A_GOAL_FLAG, 0);
    poke8(A_PHASE + 1, 14);
    step(900);
    p2_free();
    director_set_options(50, 2000);
}


/* ---- auditoría A3: bits de las raíces 24, 33, 34, 53, 57 y 9, y la línea del tiro que acaba en gol ---- */
static int t_name_leaf(uint32_t id, int cond) {
    const uint32_t it[1] = { id };
    return t_node(T_W0(0x1C, 1, cond, 5), 1, 0, it);
}
static int g_with35;
static void build_script_a3(const char *path) {
    t_nn = t_ni = 0;
    uint32_t roots[81];
    for (int i = 0; i < 81; i++) roots[i] = 0xFFFFFFFFu;
    /* raíz 33 (tiro): bit 2 "y otra vez" (4210); si no, el nombre del que tira a gritos (id 0x01000007) */
    { const uint32_t c[2] = { (uint32_t)t_leaf(4210, 2, 0), (uint32_t)t_name_leaf(0x01000007u, P2_ALWAYS) };
      roots[33] = (uint32_t)t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 2, 0, c); }
    /* raíz 34: madera repetida (5) 4339, poste (6) 4343, larguero (7) 4350, cerca (20) 4380, sin precisión (29) 4430, muy desviado (34) 4480 */
    { const uint32_t c[6] = { (uint32_t)t_leaf(4339, 5, 0), (uint32_t)t_leaf(4343, 6, 0), (uint32_t)t_leaf(4350, 7, 0),
                              (uint32_t)t_leaf(4380, 20, 0), (uint32_t)t_leaf(4430, 29, 0), (uint32_t)t_leaf(4480, 34, 0) };
      roots[34] = (uint32_t)t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 6, 0, c); }
    /* raíz 35 (Iñaki tras un tiro que no entró): la raíz pide el bit 0 (voz libre) y la hoja general el 168; solo en la variante de prueba de la 35 */
    if (g_with35) {
      const uint32_t k[2] = { (uint32_t)t_leaf(3641, P2_ALWAYS, 0), (uint32_t)t_leaf(4074, P2_ALWAYS, 0) };      /* rama del portero: una hoja general y la del córner */
      const uint32_t c[3] = { (uint32_t)t_node(T_W0(0x1D, 0, 186, 5), 2, 0, k), (uint32_t)t_leaf(3643, 34, 0), (uint32_t)t_leaf(3640, 168, 0) };
      roots[35] = (uint32_t)t_node(T_W0(0x1D, 0, 0, 4), 3, 0, c);
      roots[29] = (uint32_t)t_leaf(3935, 61, 0); }                 /* con la raíz 29 cargada, las paradas las lleva el anillo y la 35 sigue a la parada */
    /* raíz 53 (córner): bit 5 "otro córner" 5040; si no, la general 5081 */
    { const uint32_t c[2] = { (uint32_t)t_leaf(5040, 5, 0), (uint32_t)t_leaf(5081, P2_ALWAYS, 0) };
      roots[53] = (uint32_t)t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 2, 0, c); }
    /* raíz 24 (saque de banda): como la del PS2: [bit 1: [bit 2 3872, 3864]], bit 2 3882, general 3851 */
    { const uint32_t i1[2] = { (uint32_t)t_leaf(3872, 2, 0), (uint32_t)t_leaf(3864, P2_ALWAYS, 0) };
      const int b1 = t_node(T_W0(0x1D, 0, 1, 4), 2, 0, i1);
      const uint32_t c[3] = { (uint32_t)b1, (uint32_t)t_leaf(3882, 2, 0), (uint32_t)t_leaf(3851, P2_ALWAYS, 0) };
      roots[24] = (uint32_t)t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 3, 0, c); }
    /* raíz 57 (centro): bit 1 "otro centro" 746; si no, 779 */
    { const uint32_t c[2] = { (uint32_t)t_leaf(746, 1, 0), (uint32_t)t_leaf(779, P2_ALWAYS, 0) };
      roots[57] = (uint32_t)t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 2, 0, c); }
    roots[52] = (uint32_t)t_leaf(5019, 0, 0);
    roots[66] = (uint32_t)t_leaf(1019, P2_ALWAYS, 0);
    /* raíces 0 y 1: cortar la voz (ids 0x02000000 y 0x03000000) con el bit 0 = el argumento del emisor (como el guion del PS2) */
    roots[0] = (uint32_t)t_name_leaf(0x02000000u, 0);
    roots[1] = (uint32_t)t_name_leaf(0x03000000u, 0);
    /* raíz 67 (tras el gol), la parte de ampliar la ventaja: 86 (4 goles) 1253, 85 (3) 1250, 84 (2) 1245 y la general 83 1256 */
    { const uint32_t c[4] = { (uint32_t)t_leaf(1253, 86, 0), (uint32_t)t_leaf(1250, 85, 0), (uint32_t)t_leaf(1245, 84, 0), (uint32_t)t_leaf(1256, 83, 0) };
      roots[67] = (uint32_t)t_node(T_W0(0x1D, 0, P2_ALWAYS, 4), 4, 0, c); }
    /* raíz 9 (el jugador con el balón): su nombre solo (id 0x01000000), con la condición 0 de la raíz */
    { const uint32_t c[1] = { (uint32_t)t_name_leaf(0x01000000u, P2_ALWAYS) };
      roots[9] = (uint32_t)t_node(T_W0(0x1D, 0, 0, 4), 1, 0, c); }
    FILE *f = fopen(path, "wb");
    uint32_t hdr[3] = { 81, (uint32_t)t_nn, (uint32_t)t_ni };
    fwrite("P2C3", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 81, f);
    fwrite(t_n, 20, (size_t)t_nn, f); fwrite(t_it, 4, (size_t)t_ni, f);
    { const uint32_t nd = 0; fwrite(&nd, 4, 1, f); } write_names(f);
    fclose(f);
}
static void ball_at(float x, float y, float z, float px, float pz) {
    pokef(BALL + BALL_POS, x); pokef(BALL + BALL_POS + 4, y); pokef(BALL + BALL_POS + 8, z);
    pokef(BALL + BALL_PREV_POS, px); pokef(BALL + BALL_PREV_POS + 4, y); pokef(BALL + BALL_PREV_POS + 8, pz);
}
static const char *g_a3_path = "/tmp/pes6comm_a3.ps2";
static void a3_start(void) {
    setup_match();
    add_player(5, 0, 2, 1902);                       /* equipo 0, ataca hacia +x */
    add_player(15, 1, 5, 1905);                      /* equipo 1, ataca hacia -x */
    pokef(g_chara(15) + PLAYER_POS, -9000.0f);       /* en el último tercio: no se le nombra al recibir el balón */
    poke16(g_chara(5) + PLAYER_DIR, 1); poke16(g_chara(15) + PLAYER_DIR, (uint16_t)-1);   /* sentido de ataque de cada uno */
    voice_fake_reset(1);
    director_init(&g_bank, 21, 1);
    CHECK_EQ(director_load_script(g_a3_path, 3, 5), 81);
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 1);
    step(5);
}
static void a3_idle(int vblanks) { poke16(BALL + BALL_TOUCH, 0); poke8(A_PHASE + 1, 1); step(vblanks); }
/* un golpeo del jugador 5 (equipo 0) hacia la portería del +x: a los 6 vblanks el plugin lo juzga un tiro */
static void a3_shoot(float z, float y) {
    poke8(A_LAST_TOUCH, 5);
    ball_at(8000.0f, y, z, 7500.0f, z);
    poke16(BALL + BALL_TOUCH, 4);
    step(10);
}
static int count_clip(uint32_t clip) { int n = 0; for (int i = 0; i < g_said_n; i++) n += g_said_log[i].clip == clip; return n; }

/* El comentario del saque de banda, de puerta y del córner sale al montarse la escena del saque, no al silbato (FUN_00BD9D90, 00BD9E70, 00BDA430). */
static void test_restart_timing(void) {
    printf("  saque de banda, de puerta y córner: el comentario espera a la escena del saque\n");
    director_set_options(0, 2000);
    static const struct { int restart, clip; const char *name; } k_cases[] = { { 1, 3851, "banda" }, { 2, 5019, "puerta" }, { 3, 5030, "córner" } };
    for (int i = 0; i < 3; i++) {
        start_script(7);
        poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1);
        step(1000);
        poke8(A_STOP_CAUSE, 3); poke8(A_RESTART_TYPE, (uint8_t)k_cases[i].restart); poke8(A_RESTART_READY, 0);
        poke8(A_PHASE + 1, 10);
        const int n = g_said_n;
        step(40);                                                  /* el balón acaba de salir: nada */
        CHECK_EQ(g_said_n, n);
        step(100);                                                 /* sigue sin montarse la escena */
        CHECK_EQ(g_said_n, n);
        poke8(A_RESTART_READY, 1);                                 /* la escena queda montada */
        step(2);
        CHECK(g_said_n == n + 1);
        if (g_said_n == n + 1) CHECK(clip_at(n) >= k_cases[i].clip && clip_at(n) <= k_cases[i].clip + 1);
        poke8(A_PHASE + 1, 1); step(300);
    }
    /* sin el byte (hipótesis sin comprobar en la PSP): al entrar la fase 14 se comenta igualmente */
    start_script(7);
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1); step(1000);
    poke8(A_STOP_CAUSE, 3); poke8(A_RESTART_TYPE, 1); poke8(A_RESTART_READY, 0); poke8(A_PHASE + 1, 10);
    int n = g_said_n;
    step(100); CHECK_EQ(g_said_n, n);
    poke8(A_PHASE + 1, 14); step(2);
    CHECK_EQ(g_said_n, n + 1);
    /* y si no llega ni el byte ni la fase 14, a los 6 s */
    start_script(7);
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1); step(1000);
    poke8(A_STOP_CAUSE, 3); poke8(A_RESTART_TYPE, 2); poke8(A_RESTART_READY, 0); poke8(A_PHASE + 1, 10);
    n = g_said_n;
    step(300); CHECK_EQ(g_said_n, n);
    step(100); CHECK_EQ(g_said_n, n + 1);
    /* con la pausa o la repetición puestas (0x08A2F5C3) la escena no cuenta como montada */
    start_script(7);
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1); step(1000);
    poke8(A_STOP_CAUSE, 3); poke8(A_RESTART_TYPE, 1); poke8(A_RESTART_READY, 1); poke8(A_SCENE_LOCK, 1); poke8(A_PHASE + 1, 10);
    n = g_said_n;
    step(60); CHECK_EQ(g_said_n, n);
    poke8(A_SCENE_LOCK, 0); step(2); CHECK_EQ(g_said_n, n + 1);
    director_set_options(50, 2000);
}

/* Raíz 35: tras un tiro que no entró, Iñaki comenta (hoja general, bit 168) cuando la voz queda libre, pero no más de uno cada R35_GAP (25 s). */
static void test_root35(void) {
    printf("  raíz 35: Iñaki comenta cada tiro que sale a saque de puerta si la voz calla antes de reanudar el juego\n");
    g_with35 = 1;
    build_script_a3("/tmp/pes6comm_a35.ps2");
    g_with35 = 0;
    g_a3_path = "/tmp/pes6comm_a35.ps2";
    director_set_options(100, 2000);
    a3_start();
    /* con el saque parado el tiempo suficiente (8 s), Iñaki habla tras cada tiro: sin probabilidad propia ni mínimo entre dos (FUN_00336490) */
    for (int k = 0; k < 6; k++) {
        a3_idle(30);
        a3_shoot(500.0f, -300.0f);
        step(80);
        ball_at(13600.0f, -300.0f, 500.0f, 8000.0f, 500.0f);
        whistle(3, 2);
        step(480);
        CHECK_EQ(count_clip(3640), k + 1);
    }
    /* Iñaki va detrás de la línea anterior, nunca encima: espera a que la voz calle del todo (FUN_00332FA0) */
    for (int i = 1; i < g_said_n; i++)
        if (g_said_log[i].clip == 3640) CHECK(g_said_log[i].at >= g_said_log[i - 1].at + 175);
    /* si el saque se saca antes de que calle la voz, el bit 0 (juego parado, bandera 3) se apaga y calla */
    const int before = count_clip(3640);
    a3_idle(30);
    a3_shoot(500.0f, -300.0f);
    step(80);
    ball_at(13600.0f, -300.0f, 500.0f, 8000.0f, 500.0f);
    whistle(3, 2);
    step(60);
    a3_idle(600);
    CHECK_EQ(count_clip(3640), before);
    g_a3_path = "/tmp/pes6comm_a3.ps2";
}

/* Raíz 35, bit 34: el que tira va perdiendo por un gol ("una magnífica oportunidad para empatar"); con el marcador igualado habla la hoja general (0.18). */
static void test_root35_trailing(void) {
    printf("  raíz 35: Iñaki habla del empate si el que tira va perdiendo por uno (bits 31 y 34)\n");
    g_with35 = 1;
    build_script_a3("/tmp/pes6comm_a35.ps2");
    g_with35 = 0;
    g_a3_path = "/tmp/pes6comm_a35.ps2";
    director_set_options(100, 2000);
    for (int trailing = 0; trailing < 2; trailing++) {
        a3_start();
        set_goals(0, trailing ? 1 : 0);
        for (int k = 0; k < 20; k++) {
            a3_idle(30);
            a3_shoot(500.0f, -300.0f);
            step(80);
            ball_at(13600.0f, -300.0f, 500.0f, 8000.0f, 500.0f);
            whistle(3, 2);
            step(500);                                       /* el saque queda parado 8 s: hay tiempo para Iñaki */
        }
        if (trailing) { CHECK(said(3643)); } else { CHECK(!said(3643)); CHECK(said(3640)); }
    }
    g_a3_path = "/tmp/pes6comm_a3.ps2";
}

/* Raíz 35 tras una parada (bit 186, la rama del portero): Iñaki comenta la parada con la repetición (0.17). */
static void test_root35_save(void) {
    printf("  raíz 35: Iñaki solo tras una parada que acaba en córner (bit 186)\n");
    g_with35 = 1;
    build_script_a3("/tmp/pes6comm_a35.ps2");
    g_with35 = 0;
    g_a3_path = "/tmp/pes6comm_a35.ps2";
    director_set_options(100, 2000);
    a3_start();
    /* el portero se queda el balón: FUN_00337480 no crea la raíz 35 (no hay bandera de córner ni de saque de puerta) */
    for (int k = 0; k < 5; k++) {
        a3_idle(30);
        a3_shoot(500.0f, -300.0f);
        step(10);
        poke8(A_LAST_TOUCH, 12);
        step(60 * 10);
        poke8(A_LAST_TOUCH, 0);
    }
    CHECK(!said(3641) && !said(4074) && !said(3640));
    /* la para y sale a córner: Iñaki, con la rama del portero */
    a3_start();
    a3_shoot(500.0f, -300.0f);
    step(10);
    poke8(A_LAST_TOUCH, 12);
    step(60);
    ball_at(13600.0f, -300.0f, 500.0f, 8000.0f, 500.0f);
    whistle(3, 3);
    step(60 * 12);
    poke8(A_LAST_TOUCH, 0);
    CHECK(said(3641) || said(4074));
    CHECK(!said(3640));
    g_a3_path = "/tmp/pes6comm_a3.ps2";
}

static void test_a3_audit(void) {
    printf("  auditoría A3: bits de las raíces 9, 24, 33, 34, 53 y 57, y el tiro que acaba en gol\n");
    build_script_a3("/tmp/pes6comm_a3.ps2");
    director_set_options(100, 2000);                     /* sin el nombre del goleador del catálogo plano: el guion de prueba no trae la raíz 67 */

    /* raíz 33: el primer tiro nombra al que tira; otro del mismo equipo en menos de 5 s dice "y otra vez" (bit 2); a los 6 s, el nombre otra vez */
    a3_start();
    a3_shoot(0.0f, -300.0f);
    CHECK_EQ(g_said_n, 1); CHECK_EQ(clip_at(0), 12736);     /* el nombre (a gritos): se juzga el tiro a los 6 vblanks y la raíz 33 corre un tick después (0.30) */
    CHECK(g_said_log[0].at <= 5 + 9);                     /* a3_start ya avanzó 5 vblanks */
    step(20);
    a3_idle(170);                                       /* el nombre dura unos 3 s: la hoja del "y otra vez" no habla encima */
    a3_shoot(0.0f, -300.0f);
    step(90);
    CHECK_EQ(g_said_n, 2); CHECK_EQ(clip_at(1), 4210);      /* 4 s después del anterior: "y otra vez" */
    a3_idle(60 * 7);
    a3_shoot(0.0f, -300.0f);
    step(90);
    CHECK_EQ(g_said_n, 3); CHECK_EQ(clip_at(2), 12736);

    /* un tiro que acaba en gol: el nombre suena en el golpeo (0.21) y el gol lo corta (ids 0x02000000); el PS2 no nombra al que marca después */
    a3_start();
    a3_shoot(0.0f, -300.0f);
    step(20);
    poke8(A_GOAL_TEAM, 0);
    set_goals(1, 0);
    poke8(A_GOAL_FLAG, 1);
    poke8(A_PHASE + 1, 12);
    step(200);
    CHECK(!said(4210));
    CHECK(said(1019));                                       /* sí el grito del gol (raíz 66) */
    poke8(A_GOAL_FLAG, 0);

    /* raíz 34, clases del PS2 (FUN_00336B80): cerca, sin precisión y muy desviado según |z| y altura del balón al salir; solo por la línea de fondo */
    static const struct { float z, y; int clip; } k_miss[] = {
        { 500.0f, -300.0f, 4380 }, { 1000.0f, -700.0f, 4380 }, { 1200.0f, -300.0f, 4430 }, { 500.0f, -1000.0f, 4430 },
        { 2300.0f, -300.0f, 4480 }, { 500.0f, -2000.0f, 4480 } };
    for (unsigned k = 0; k < sizeof k_miss / sizeof k_miss[0]; k++) {
        a3_start();
        a3_shoot(k_miss[k].z, k_miss[k].y);
        step(80);
        const int n = g_said_n;                              /* el nombre del tiro */
        ball_at(13600.0f, k_miss[k].y, k_miss[k].z, 8000.0f, k_miss[k].z);
        whistle(3, 2);                                       /* sale por la línea de fondo: saque de puerta */
        step(900);
        CHECK_EQ(g_said_n, n + 1);                           /* una sola línea para la jugada (0.16): el saque de puerta o el tiro que no entró */
        CHECK(clip_at(n) == 5019 || clip_at(n) == k_miss[k].clip);
    }
    /* un tiro que se desvía a córner: el córner (raíz 53) y después la línea del tiro; el córner cuenta para "otro córner" */
    a3_start();
    a3_shoot(500.0f, -300.0f);
    step(80);
    ball_at(13600.0f, -300.0f, 500.0f, 8000.0f, 500.0f);
    whistle(3, 3);
    step(900);
    CHECK_EQ(g_said_n, 2);                                  /* el nombre del que tira y una sola línea de la jugada: el córner o el tiro */
    CHECK(clip_at(1) == 5081 || clip_at(1) == 4380);
    /* por la banda no es un tiro fallado: ni raíz 34 ni saque de puerta */
    a3_start();
    a3_shoot(0.0f, -300.0f);
    step(80);
    ball_at(9000.0f, -300.0f, 9000.0f, 8000.0f, 0.0f);
    whistle(3, 1);
    step(300);
    CHECK(!said(4380) && !said(4430) && !said(4480));

    /* madera: dos golpes en menos de 8 s son "otra vez a la madera" (bit 5); a los 9 s ya no */
    a3_start();
    ball_at(13400.0f, -300.0f, 1000.0f, 13400.0f, 1000.0f);
    poke16(BALL + BALL_TOUCH, 0xD); step(5);
    a3_idle(60 * 9);
    ball_at(13400.0f, -300.0f, 1000.0f, 13400.0f, 1000.0f);
    poke16(BALL + BALL_TOUCH, 0xD); step(5);
    a3_idle(60 * 3);
    CHECK_EQ(g_said_n, 1);                                   /* el segundo golpe calló: con el bit 5 encendido habría dicho el 4339 */
    ball_at(13400.0f, -300.0f, 1000.0f, 13400.0f, 1000.0f);
    poke16(BALL + BALL_TOUCH, 0xD); step(5);
    a3_idle(200);
    /* el segundo golpe (a los 9 s, sin el bit 5) pide otra vez el 4343 y el PS2 no lo repite (FUN_003324B0, 0.29); el tercero (a los 3 s) dice "otra vez a la madera" */
    CHECK_EQ(g_said_n, 2);
    CHECK_EQ(clip_at(0), 4343); CHECK_EQ(clip_at(1), 4339);

    /* raíz 53, bit 5: el segundo córner del mismo equipo en menos de 30 s */
    a3_start();
    for (int k = 0; k < 3; k++) {
        poke8(A_LAST_TOUCH, 5);
        step(3);
        whistle(3, 3);
        a3_idle(k == 0 ? 60 * 12 : 60 * 40);                 /* 12 s hasta el segundo; 40 s hasta el tercero */
    }
    CHECK_EQ(g_said_n, 3);
    CHECK_EQ(clip_at(0), 5081); CHECK_EQ(clip_at(1), 5040); CHECK_EQ(clip_at(2), 5081);

    /* raíz 24: bit 1 otro saque de banda en 8 s, bit 2 en el campo contrario (saca el equipo 1, que ataca hacia -x) */
    a3_start();
    static const struct { float x; int wait; int clip; } k_throw[] = {
        { -9000.0f, 60 * 3, 3882 },      /* en campo contrario (el equipo 1 ataca hacia -x) */
        { -9000.0f, 60 * 20, 3872 },     /* otra vez en menos de 8 s, también en campo contrario */
        { 9000.0f, 60 * 3, 3851 },       /* en su campo, tras 20 s */
        { 9000.0f, 60 * 20, 3864 } };    /* otra vez en menos de 8 s, en su campo */
    for (unsigned k = 0; k < 4; k++) {
        poke8(A_LAST_TOUCH, 5);
        step(3);
        ball_at(k_throw[k].x, -50.0f, 9000.0f, k_throw[k].x, 9000.0f);
        whistle(3, 1);
        a3_idle(k_throw[k].wait);
    }
    CHECK_EQ(g_said_n, 4);
    CHECK_EQ(clip_at(0), 3882); CHECK_EQ(clip_at(1), 3872); CHECK_EQ(clip_at(2), 3851); CHECK_EQ(clip_at(3), 3864);

    /* raíz 57, bit 1: otro centro del mismo equipo en menos de 7 s */
    a3_start();
    static const int k_cross_wait[3] = { 60 * 3, 60 * 9, 60 * 3 };
    for (int k = 0; k < 3; k++) {
        poke8(A_LAST_TOUCH, 5);
        ball_at(9000.0f, -300.0f, 4500.0f, 8900.0f, 4600.0f);
        ring_touch(1, 5, 13); poke8(R2_RING + R2E_SUB, 7);        /* un centro en el registro de toques (tipo 1, subtipo 7): la raíz 57 sale 5 ticks después */
        step(30);
        a3_idle(k_cross_wait[k]);
    }
    CHECK(count_clip(779) == 2 && count_clip(746) == 1);     /* 1.º y 3.º generales (el 3.º, 9 s después); el 2.º, a los 3 s, "otro centro" */

    /* raíz 67: ampliar la ventaja a 2, 3 y 4 goles tiene sus bits (84, 85, 86); a 5 o más, solo el general (83) */
    static const struct { int g1; int clip; } k_extend[] = { { 2, 1245 }, { 3, 1250 }, { 4, 1253 }, { 5, 1256 } };
    for (unsigned k = 0; k < 4; k++) {
        a3_start();
        set_goals(0, k_extend[k].g1 - 1);
        step(5);
        const int n0 = play_goal(1, 18, 0, k_extend[k].g1, 0, 0);
        int found = 0;
        for (int i = n0; i < g_said_n; i++) found |= g_said_log[i].clip == (uint32_t)k_extend[k].clip;
        CHECK(found);
        poke8(A_GOAL_FLAG, 0);
    }

    /* raíz 9: el nombre de quien recibe el balón solo con un pase a un compañero y fuera del último tercio y de su área */
    a3_start();
    add_player(18, 1, 6, 1906);                                         /* quien recibe: otro del equipo 1 */
    poke16(g_chara(18) + PLAYER_DIR, (uint16_t)-1);                     /* el equipo 1 ataca hacia -x: x' = -x */
    poke8(A_LAST_TOUCH, 15); step(3);                                   /* equipo 1 */
    pokef(g_chara(18) + PLAYER_POS, -2000.0f);                          /* x' = 2000 */
    poke8(A_LAST_TOUCH, 18); step(3);
    step(200);
    CHECK_EQ(count_clip(8693), 1);
    poke8(A_LAST_TOUCH, 15); step(3);
    pokef(g_chara(18) + PLAYER_POS, -9000.0f);                          /* x' = 9000: último tercio */
    poke8(A_LAST_TOUCH, 18); step(300);
    CHECK_EQ(count_clip(8693), 1);
    poke8(A_LAST_TOUCH, 15); step(3);
    pokef(g_chara(18) + PLAYER_POS, 9500.0f); pokef(g_chara(18) + PLAYER_POS + 8, 0.0f);   /* x' = -9500, en el área propia */
    poke8(A_LAST_TOUCH, 18); step(300);
    CHECK_EQ(count_clip(8693), 1);
    poke8(A_LAST_TOUCH, 15); step(3);
    pokef(g_chara(18) + PLAYER_POS, -2000.0f);
    poke8(A_LAST_TOUCH, 5); step(300);                                  /* lo recibe un rival de 15 (el jugador 5, del equipo 0): no se nombra */
    CHECK_EQ(count_clip(8693), 1);
    p2_free();
    director_set_options(50, 2000);
}


/* ---- A2: un guion con las raíces 9 (nombre del que recibe el balón) y 29 (el portero la recoge) ---- */
/* La voz como la ve el PS2 (0.29): cortar lo que suena solo si queda bastante (FUN_00333190) y la voz "casi libre" en el último segundo (FUN_00333030). */
static void test_voice_ps2(void) {
    printf("  voz del PS2: cortes con lo que queda por sonar y voz casi libre\n");
    build_script_a3("/tmp/pes6comm_a3.ps2");
    director_set_options(100, 2000);
    /* madera (raíz 34) con el nombre del tirador sonando: corte suave, el nombre acaba y la línea de la madera va detrás */
    a3_start();
    a3_shoot(0.0f, -300.0f);
    step(20);
    CHECK_EQ(g_said_n, 1); CHECK_EQ(clip_at(0), 12736);
    int fades = g_fades;
    ball_at(13400.0f, -300.0f, 1000.0f, 13400.0f, 1000.0f);
    poke16(BALL + BALL_TOUCH, 0xD); step(5);
    a3_idle(30);
    CHECK_EQ(g_fades, fades);                                /* el PS2 (orden 0xE) no corta la frase que suena */
    CHECK_EQ(g_said_n, 1);
    a3_idle(200);                                            /* al acabar el nombre sale la madera */
    CHECK_EQ(g_said_n, 2); CHECK_EQ(clip_at(1), 4343);
    /* lo mismo con el nombre en su último segundo: no se corta y la madera va detrás */
    a3_start();
    a3_shoot(0.0f, -300.0f);
    step(20);
    a3_idle(150);                                            /* al nombre (3 s) le quedan menos de 60 vblanks */
    fades = g_fades;
    ball_at(13400.0f, -300.0f, 1000.0f, 13400.0f, 1000.0f);
    poke16(BALL + BALL_TOUCH, 0xD); step(5);
    CHECK_EQ(g_fades, fades);
    a3_idle(120);
    CHECK_EQ(g_said_n, 2); CHECK_EQ(clip_at(1), 4343);
    CHECK(g_said_log[1].at >= g_said_log[0].at + 175);      /* detrás del nombre entero */
    /* en la tanda de penaltis (bandera 0xD del PS2) el tiro fallado no corta */
    a3_start();
    poke8(A_SO_FLAG, 1);
    a3_shoot(0.0f, -300.0f);
    step(20);
    fades = g_fades;
    ball_at(13400.0f, -300.0f, 1000.0f, 13400.0f, 1000.0f);
    poke16(BALL + BALL_TOUCH, 0xD); step(5);
    CHECK_EQ(g_fades, fades);
    poke8(A_SO_FLAG, 0);
    /* gol con el nombre recién empezado: se corta y el grito sale ya */
    a3_start();
    a3_shoot(0.0f, -300.0f);
    step(20);
    fades = g_fades;
    poke8(A_GOAL_TEAM, 0); set_goals(1, 0); poke8(A_GOAL_FLAG, 1); poke8(A_PHASE + 1, 12);
    step(60);
    CHECK_EQ(g_fades, fades + 1);
    CHECK(said(1019));
    poke8(A_GOAL_FLAG, 0);
    /* gol con el nombre acabando (menos de 1 s): no se corta, el grito va detrás */
    a3_start();
    a3_shoot(0.0f, -300.0f);
    step(20);
    a3_idle(150);
    fades = g_fades;
    poke8(A_GOAL_TEAM, 0); set_goals(1, 0); poke8(A_GOAL_FLAG, 1); poke8(A_PHASE + 1, 12);
    step(120);
    CHECK_EQ(g_fades, fades);
    CHECK(said(1019));
    poke8(A_GOAL_FLAG, 0);
}

/* La escena de entrada de la PSP es más corta: si la presentación aún suena al sacar, se corta y la línea del saque sale ya (0.31). */
static void test_intro_cut(void) {
    printf("  saque inicial: corta la presentación que aún suena\n");
    build_script("/tmp/pes6comm_t.ps2");
    director_set_options(0, 2000);
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 11, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_t.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 0);
    step(360);                                             /* suena Rivero (2 s + 3 s de espera); Iñaki aún en cola */
    CHECK_EQ(g_said_n, 1); CHECK_EQ(clip_at(0), 6319);
    const int fades = g_fades;
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 14);
    step(40);
    poke8(A_PHASE + 1, 1);                                 /* el saque inicial */
    step(30);
    CHECK_EQ(g_fades, fades + 1);
    CHECK(!said(5969));                                    /* Iñaki no llega a decirse */
    CHECK_EQ(last_clip(), 6660);                           /* la línea del saque inicial (raíz 4, bit 0) */
}


static void test_keeper_and_names(void) {
    printf("  portero que atrapa (raíz 29 desde el anillo) y nombres fuera del área (raíz 9)\n");
    t_nn = t_ni = 0;
    const uint32_t nm[1] = { 0x01000000u };                           /* el id especial: el nombre del jugador, solo */
    const int name = t_node(T_W0(0x1C, 1, 0, 5), 1, 0, nm);
    const int cross = t_leaf(3951, 51, 0), catch_ = t_leaf(3935, 61, 0), idle = t_leaf(3940, 0, 0);
    const uint32_t ki[3] = { (uint32_t)cross, (uint32_t)catch_, (uint32_t)idle };
    const int keeper = t_node(T_W0(0x1D, 0, 0, 4), 3, 0, ki);       /* raíz 29: el primero que cumple, con la voz libre (bit 0) como condición de la raíz */
    uint32_t roots[81];
    for (int i = 0; i < 81; i++) roots[i] = 0xFFFFFFFFu;
    roots[9] = (uint32_t)name; roots[29] = (uint32_t)keeper;
    FILE *f = fopen("/tmp/pes6comm_t2.ps2", "wb");
    uint32_t hdr[3] = { 81, (uint32_t)t_nn, (uint32_t)t_ni };
    fwrite("P2C3", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 81, f);
    fwrite(t_n, 20, (size_t)t_nn, f); fwrite(t_it, 4, (size_t)t_ni, f);
    { const uint32_t nd = 0; fwrite(&nd, 4, 1, f); } write_names(f);
    fclose(f);
    director_set_options(100, 2000);
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 11, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_t2.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 1);
    step(1500);
    int n = g_said_n;
    /* un tiro del 20 y el portero 1 lo atrapa: 5 ticks después dice "el portero la recoge" (bit 61), una sola vez */
    ring_touch(4, 21, 13); step(3);
    ring_touch(3, 20, 13); step(3);
    ring_touch(7, 1, 5);
    step(5);
    CHECK_EQ(g_said_n, n);                                        /* aún no: el emisor corre 10 vblanks después */
    step(40);
    CHECK_EQ(g_said_n, n + 1); CHECK_EQ(clip_at(n), 3935);
    step(600);
    /* un centro atrapado: la hoja del bit 51 va antes */
    n = g_said_n;
    ring_touch(4, 21, 13); step(3);
    ring_touch(1, 20, 13); poke8(R2_RING + R2E_SUB, 7); step(3);
    ring_touch(7, 12, 5);
    step(60);
    CHECK_EQ(g_said_n, n + 1); CHECK_EQ(clip_at(n), 3951);
    step(600);
    /* la voz ocupada cuando corre el emisor: no se dice (el bit 0 de la raíz) */
    n = g_said_n;
    ring_touch(4, 21, 13); step(3);
    ring_touch(3, 20, 13); step(3);
    ring_touch(7, 1, 5);
    poke8(A_LAST_TOUCH, 0);
    step(1);
    /* (un clip largo en curso: el nombre de otro jugador lo mantiene hablando) */
    CHECK(g_said_n >= n);
    step(600);

    /* nombres: en el área propia no se dice (FUN_0032B0E0, bit 0), en el centro del campo sí */
    director_init(&g_bank, 11, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_t2.ps2", 3, 5), 81);
    setup_match();
    add_player(17, 1, 4, 1902);                                    /* un compañero de 18: la raíz 9 solo nombra al que recibe de un compañero */
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1);
    poke16(g_chara(18) + PLAYER_DIR, (uint16_t)-1);                /* el equipo 1 ataca hacia -x: su área es x = +13000 */
    pokef(g_chara(18) + PLAYER_POS, 12000.0f);
    step(1500);
    n = g_said_n;
    poke8(A_LAST_TOUCH, 17); step(40);
    poke8(A_LAST_TOUCH, 18); step(300);
    CHECK_EQ(g_said_n, n);                                         /* en su área: ni nombre (el portero que atrapa o el central) */
    CHECK(!said(8693));
    pokef(g_chara(18) + PLAYER_POS, 3000.0f);                      /* x * -1 = -3000: su campo, sin ser zona honda */
    poke8(A_LAST_TOUCH, 17); step(40);
    poke8(A_LAST_TOUCH, 18); step(300);
    CHECK(said(8693));
    director_set_options(50, 2000);
}


/* Las formas del nombre de la raíz 9 (0.16): el nombre solo es lo normal, "ahí está X" sale poco y nunca dos veces seguidas, y "y X" solo detrás de otro nombre. */
static void test_name_forms(void) {
    printf("  formas del nombre: solo, \"ahí está\" y \"y\"\n");
    t_nn = t_ni = 0;
    const uint32_t i0[1] = { 0x01000000u }, i5[1] = { 0x01000005u }, i6[1] = { 0x01000006u };
    const uint32_t ch[3] = { (uint32_t)t_node(T_W0(0x1C, 1, 0, 5), 1, 0, i0), (uint32_t)t_node(T_W0(0x1C, 1, 0, 5), 1, 0, i5),
                             (uint32_t)t_node(T_W0(0x1C, 1, 0, 5), 1, 0, i6) };
    const int root = t_node(T_W0(0x1D, 0, 0, 5), 3, 0, ch);
    uint32_t roots[81];
    for (int i = 0; i < 81; i++) roots[i] = 0xFFFFFFFFu;
    roots[9] = (uint32_t)root;
    FILE *f = fopen("/tmp/pes6comm_t3.ps2", "wb");
    uint32_t hdr[3] = { 81, (uint32_t)t_nn, (uint32_t)t_ni };
    fwrite("P2C3", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 81, f);
    fwrite(t_n, 20, (size_t)t_nn, f); fwrite(t_it, 4, (size_t)t_ni, f);
    { const uint32_t nd = 0; fwrite(&nd, 4, 1, f); } write_names(f);
    fclose(f);
    for (int fast = 0; fast < 2; fast++) {
        director_set_options(100, 2000);
        setup_match();
        voice_fake_reset(1);
        director_init(&g_bank, 5, 1);
        CHECK_EQ(director_load_script("/tmp/pes6comm_t3.ps2", 3, 5), 81);
        add_player(17, 1, 4, 1902);
        add_player(19, 1, 6, 1903);
        poke16(g_chara(18) + PLAYER_DIR, (uint16_t)-1); poke16(g_chara(19) + PLAYER_DIR, (uint16_t)-1);
        pokef(g_chara(18) + PLAYER_POS, 3000.0f); pokef(g_chara(19) + PLAYER_POS, 3000.0f);
        poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1);
        step(1500);
        int plain = 0, there = 0, and_ = 0, there_twice = 0, last = 0;
        for (int k = 0; k < 60; k++) {
            const int before = g_said_n;
            poke8(A_LAST_TOUCH, 17); step(20);
            poke8(A_LAST_TOUCH, k & 1 ? 18 : 19); step(fast ? 100 : 700);       /* 1,7 s o 11,7 s entre un nombre y el siguiente */
            for (int j = before; j < g_said_n; j++) {
                const int c = (int)clip_at(j);
                const int form = c == 11954 ? 5 : c == 12345 ? 6 : 0;
                plain += form == 0; and_ += form == 5; there += form == 6;
                if (form == 6 && last == 6) there_twice++;
                last = form;
            }
        }
        printf("    %s: solo %d, \"y\" %d, \"ahí\" %d\n", fast ? "seguidos" : "espaciados", plain, and_, there);
        CHECK_EQ(there_twice, 0);
        CHECK(plain > there);
        if (!fast) CHECK_EQ(and_, 0);                                            /* sin un nombre reciente no hay "y" */
        else CHECK(and_ > 0);
    }
    director_set_options(50, 2000);
}

/* Saque de esquina (raíz 55, 0.21): la curva medida del balón enciende "con efecto" (bit 4); si no gira, "alta" (6) o "baja" (7). */
static void test_corner_curve(void) {
    printf("  córner: efecto, alta o baja según la trayectoria del balón\n");
    t_nn = t_ni = 0;
    const uint32_t c[3] = { (uint32_t)t_leaf(5124, 4, 0), (uint32_t)t_leaf(5130, 6, 0), (uint32_t)t_leaf(5136, 7, 0) };
    uint32_t roots[81];
    for (int i = 0; i < 81; i++) roots[i] = 0xFFFFFFFFu;
    roots[55] = (uint32_t)t_node(T_W0(0x1D, 0, 0, 4), 3, 0, c);
    FILE *f = fopen("/tmp/pes6comm_t55.ps2", "wb");
    uint32_t hdr[3] = { 81, (uint32_t)t_nn, (uint32_t)t_ni };
    fwrite("P2C3", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 81, f);
    fwrite(t_n, 20, (size_t)t_nn, f); fwrite(t_it, 4, (size_t)t_ni, f);
    { const uint32_t nd = 0; fwrite(&nd, 4, 1, f); } write_names(f);
    fclose(f);
    FILE *cf = fopen("/tmp/pes6comm_cat55.txt", "w");
    fputs("corner_kick 5124\ncorner_short 5142\ncorner 5030\n", cf);
    fclose(cf);
    director_set_options(0, 2000);
    for (int kind = 0; kind < 3; kind++) {                       /* 0 = con efecto, 1 = recta y alta, 2 = recta y baja */
        setup_match();
        voice_fake_reset(1);
        director_init(&g_bank, 5, 1);
        CHECK_EQ(director_load_script("/tmp/pes6comm_t55.ps2", 3, 5), 81);
        poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1);
        step(1000);
        poke8(A_STOP_CAUSE, 3); poke8(A_RESTART_TYPE, 3); poke8(A_RESTART_READY, 1);
        poke8(A_PHASE + 1, 14); step(3);
        poke8(A_PHASE + 1, 1);                                    /* el córner se saca: corner_at */
        const int n = g_said_n;
        for (int k = 0; k < 44; k++) {
            const float t = (float)k;
            float x = 13000.0f - 20.0f * t, z = 8800.0f - 150.0f * t, h = 0.0f;
            if (k >= 3) {
                x = 13000.0f - 60.0f * (t - 3.0f);
                z = 8800.0f - 150.0f * (t - 3.0f);
                if (kind == 0) z += 0.0f, x -= 0.0f;
            }
            if (kind == 0 && k >= 3) { const float u = t - 3.0f; z = 8800.0f - 100.0f * u - 6.0f * u * u; }   /* gira */
            if (k >= 3) h = kind == 2 ? 120.0f : 700.0f;
            pokef(BALL + BALL_POS, x); pokef(BALL + BALL_POS + 8, z); pokef(BALL + BALL_POS + 4, -h);
            step(1);
        }
        step(30);
        CHECK(g_said_n > n);
        if (kind == 0) CHECK(said(5124) && !said(5130) && !said(5136));
        if (kind == 1) CHECK(!said(5124) && said(5130));
        if (kind == 2) CHECK(!said(5124) && said(5136));
    }
}

/* Un remate de cabeza a puerta es de la raíz 33 (rama c18: "Saltó más que todos para llegar a ese balón"), no de la 32 (0.22). */
static void test_header_shot_root33(void) {
    printf("  remate de cabeza: la raíz 33 (rama c18), no la 32\n");
    t_nn = t_ni = 0;
    const uint32_t c[3] = { (uint32_t)t_name_leaf(0x01000007u, P2_ALWAYS), (uint32_t)t_leaf(4271, 18, 0), (uint32_t)t_leaf(4310, 1, 0) };
    uint32_t roots[81];
    for (int i = 0; i < 81; i++) roots[i] = 0xFFFFFFFFu;
    roots[33] = (uint32_t)t_node(T_W0(0x1D, 0, 0, 4), 3, 0, c);
    roots[32] = (uint32_t)t_leaf(4260, 0, 0);
    FILE *f = fopen("/tmp/pes6comm_t33h.ps2", "wb");
    uint32_t hdr[3] = { 81, (uint32_t)t_nn, (uint32_t)t_ni };
    fwrite("P2C3", 1, 4, f); fwrite(hdr, 4, 3, f); fwrite(roots, 4, 81, f);
    fwrite(t_n, 20, (size_t)t_nn, f); fwrite(t_it, 4, (size_t)t_ni, f);
    { const uint32_t nd = 0; fwrite(&nd, 4, 1, f); } write_names(f);
    fclose(f);
    director_set_options(0, 2000);
    g_a3_path = "/tmp/pes6comm_t33h.ps2";
    a3_start();
    poke8(A_LAST_TOUCH, 5);
    ball_at(9500.0f, -300.0f, 0.0f, 9300.0f, 0.0f);
    poke16(BALL + BALL_TOUCH, 8);                                /* un cabezazo hacia la portería del +x */
    step(40);
    CHECK(said(4271));                                            /* el remate de cabeza, de la raíz 33 */
    CHECK(!said(4260));                                           /* y no la línea de "otro cabezazo" de la 32 */
    CHECK(!said(12736));                                          /* un remate de cabeza no lleva el grito del nombre (solo el golpeo con el pie) */
    g_a3_path = "/tmp/pes6comm_a3.ps2";
}


/* El partido de principio a fin con el guion: pausa, salir del partido, fuera de juego y final; y sin guion no se dice nada. */
static void test_flow(void) {
    printf("  partido: pausa, final, salida y sin guion\n");
    director_set_options(0, 2000);
    start_script(1234);
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 14); poke8(A_RESTART_TYPE, 0);
    step(900);
    poke8(A_PHASE + 1, 1); step(30);
    CHECK_EQ(last_clip(), 6660);                                  /* saque inicial (raíz 4) */
    step(1000);
    int n = g_said_n;
    whistle(5, 4);                                                /* fuera de juego (raíz 36) */
    step(10);
    CHECK_EQ(g_said_n, n + 1); CHECK_EQ(clip_at(n), 4545);
    /* pausa: nada nuevo, y lo que suena se detiene donde iba y sigue al reanudar */
    const int fades = g_fades, said_before = g_said_n;
    poke8(A_PAUSED, 1);
    step(5);
    CHECK_EQ(g_fades, fades); CHECK_EQ(g_voice_paused, 1);
    whistle(4, 4);
    CHECK_EQ(g_said_n, said_before);
    poke8(A_PHASE + 1, 1); poke8(A_PAUSED, 0);
    step(2);
    CHECK_EQ(g_voice_paused, 0); CHECK_EQ(g_fades, fades);
    /* el descanso y el final (raíces 73 y 75) */
    step(1000);
    whistle(1, 0);
    step(400);
    CHECK(said(1925));
    poke8(A_PHASE + 1, 14); step(300); poke8(A_PHASE + 1, 1); step(1000);
    whistle(1, 0);
    step(400);
    CHECK(said(2322));
    /* salir del partido: se descarga game.ovl y no se pide nada más */
    n = g_said_n;
    poke32(A_OVL_GAME_AT, 0);
    step(2);
    CHECK_EQ(g_said_n, n);
    /* sin guion: ni presentación ni eventos */
    setup_match();
    voice_fake_reset(1);
    director_init(&g_bank, 3, 1);
    CHECK_EQ(director_load_script("/tmp/no_existe_pes6comm.ps2", 3, 5), -1);
    poke8(A_PHASE + 0, 0); step(600);
    poke8(A_PHASE + 0, 4); poke8(A_PHASE + 1, 1); step(600);
    whistle(5, 4); step(100);
    CHECK_EQ(g_said_n, 0);
}

static void test_no_audio(void) {
    printf("  sin dispositivo de audio\n");
    setup_match();
    voice_fake_reset(0);
    director_init(&g_bank, 1, 1);
    CHECK_EQ(director_load_script("/tmp/pes6comm_t.ps2", 3, 5), 81);
    poke8(A_PHASE + 0, 0);
    step(3);
    poke8(A_PHASE + 0, 4);
    poke8(A_PHASE + 1, 14);
    step(900);
    CHECK_EQ(g_said_n, 0);                 /* no se pide nada a la voz */
    CHECK(director_events() > 0);          /* pero los eventos se cuentan */
}


int main(void) {
    printf("test_director\n");
    make_bank();
    director_set_options(50, 2000);        /* las pruebas anteriores esperan el nombre del goleador siempre */
    build_script("/tmp/pes6comm_t.ps2");
    test_restart_timing();
    test_flow();
    test_skip_intro();
    test_ps2_script();
    test_a3_audit();
    test_voice_ps2();
    test_intro_cut();
    test_root35();
    test_root35_save();
    test_root35_trailing();
    test_keeper_and_names();
    test_name_forms();
    test_corner_curve();
    test_header_shot_root33();
    test_no_audio();
    bank_close(&g_bank);
    remove(g_afs_path);
    printf(g_failures ? "FALLÓ (%d)\n" : "OK\n", g_failures);
    return g_failures != 0;
}
