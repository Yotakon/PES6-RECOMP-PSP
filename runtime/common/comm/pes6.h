/* Direcciones y estructuras de PES 6 (PSP, Europa, ULES00476) que usa el plugin.
 *
 * Salen de la ingeniería inversa del EBOOT y de game.ovl (docs/traducciones-ps2-psp.md). Otra versión del juego (otra
 * región o un ISO modificado que mueva el EBOOT) necesitaría volver a derivarlas. */
#ifndef PES6_H
#define PES6_H

#include "mem.h"

#define PES6_DISC_ID "ULES00476"

/* ---- escenas y overlays ---- */
#define A_SCENE_STACK    0x089ECF88u   /* pila de (escena, cuadro); la entrada 0 es la actual */
#define A_SCENE_FRAME    (A_SCENE_STACK + 4u)
#define SCENE_MATCH      8
#define SCENE_WIRELESS   15
#define A_OVL_GAME_AT    0x08D4E800u   /* game.ovl residente: hay un partido cargado */
#define A_MWO3_MAGIC     0x336F574Du
#define OVL_GAME_ID      0x11u

/* ---- ritmo del juego (solo lectura) ----
 * El plugin no cambia el ritmo: los 60 FPS los pone el EBOOT parcheado (rama PES6-EDIT, tools/patch_pes6.py). Aquí solo se lee
 * a qué ritmo corre el motor, para escalar los umbrales: 30 en la PSP original, 60 con ese parche. */
#define A_SIM_FPS        0x08A2F5FCu   /* u8 */
#define A_CLOCK_UNIT     0x08A2F3F0u   /* u8 ticks por segundo */

/* ---- el partido ---- */
#define A_PAUSED         0x08A2F5C1u   /* u8: el menú de pausa está abierto */
#define A_MATCH_TEAMS    0x08A2F3C8u   /* u16[2] los dos equipos (índice de la tabla de equipos) */
#define TEAM_COUNT       296u
#define A_PHASE          0x090B9C18u   /* u8[10]: [0] == 4 en juego, [1] == 1 balón vivo */
#define A_BALL_PTR       0x089C43F4u
#define BALL_POS         0x10u         /* float x, y (negativo = arriba), z */
#define BALL_PREV_POS    0x20u
#define BALL_TOUCH       0x84u         /* s16 código del último toque */
#define A_LAST_TOUCH     0x08A2F64Cu   /* u8 índice del último jugador que lo tocó */
#define A_GOAL_FLAG      0x08A2FB72u
#define A_GOAL_TEAM      0x08A2FCB0u
#define A_OWN_GOAL       0x08A2F710u
#define A_HUMAN_MODE     0x08A2F72Cu   /* u8: DAT_00591f2c del PS2 (emparejado, pureza 1,00): 1 el humano lleva al equipo 0, 2 al 1, 0 y 3 nadie o los dos */
#define A_STOP_CAUSE     0x08A2FEFEu   /* 1 fin de periodo, 2 gol, 3 fuera, 4 falta, 5 fuera de juego */
#define A_RESTART_TYPE   0x08A2FEFFu   /* 0 saque inicial, 1 banda, 2 puerta, 3 córner, 4 libre */
#define A_RESTART_READY  0x08A2FEFDu   /* u8: 1 con la escena del saque montada (PS2 0x5926FD; FUN_00BD9D90, 00BD9E70 y 00BDA430 piden fase 4, este byte a 1 y el tipo de saque) */
#define A_SCENE_LOCK     0x08A2F5C3u   /* u8: pausa o repetición (PS2 0x591DB7); los tres predicados de arriba solo valen con él a 0 */
#define A_PLAYERS        0x08A2BDD0u   /* 23 registros de 0x240 bytes (el 0 no se usa) */
#define PLAYER_SIZE      0x240u
#define PLAYER_SLOT      0x11u
#define PLAYER_TEAM      0x12u
#define PLAYER_STATE     0x16u
#define PLAYER_POS       0xE0u         /* float x, y, z */
#define A_SHEETS         0x08A30158u
#define SHEET_TEAM_SIZE  0x6900u
#define SHEET_SIZE       0x348u
#define SHEET_DB_ID      0x46u         /* u16 id en la base de datos de jugadores */
#define A_PLAYER_DB_PTR  0x08A05A20u
#define PLAYER_DB_SIZE   0x7Cu
#define DB_CALLNAME      0x30u         /* u16: clip con el nombre en un ?_sound.afs de PS2 */
#define A_TEAM_STATS_PTR 0x090B1110u   /* -> 2 x 0x2F4; +8 = goles (s16) */
#define TEAM_STATS_SIZE  0x2F4u

/* ---- lectura ---- */
static inline unsigned g_scene(void) { return (unsigned)mem_r32(A_SCENE_STACK); }
static inline unsigned g_scene_frame(void) { return (unsigned)mem_r32(A_SCENE_FRAME); }
static inline int g_game_ovl_loaded(void) {
    return mem_r32(A_OVL_GAME_AT) == A_MWO3_MAGIC && mem_r32(A_OVL_GAME_AT + 4) == OVL_GAME_ID;
}
static inline int g_match_running(void) {
    const unsigned s = g_scene();
    return (s == SCENE_MATCH || s == SCENE_WIRELESS) && g_game_ovl_loaded();
}
static inline uint8_t g_phase(int level) { return mem_r8(A_PHASE + (uint32_t)level); }
static inline uint8_t g_paused(void) { return mem_r8(A_PAUSED); }
static inline uint8_t g_stop_cause(void) { return mem_r8(A_STOP_CAUSE); }
static inline uint8_t g_restart_type(void) { return mem_r8(A_RESTART_TYPE); }
static inline uint8_t g_restart_ready(void) { return mem_r8(A_RESTART_READY); }
static inline uint8_t g_goal_flag(void) { return mem_r8(A_GOAL_FLAG); }
static inline uint8_t g_goal_team(void) { return mem_r8(A_GOAL_TEAM); }
static inline uint8_t g_own_goal(void) { return mem_r8(A_OWN_GOAL); }
static inline uint8_t g_human_mode(void) { return mem_r8(A_HUMAN_MODE); }
static inline uint8_t g_last_touch(void) { return mem_r8(A_LAST_TOUCH); }
static inline uint16_t g_match_team(int side) { return mem_r16(A_MATCH_TEAMS + 2u * (uint32_t)side); }

/* Goles de un equipo, o -1 si aún no existe el bloque de estadísticas. */
static inline int g_team_goals(int team) {
    const uint32_t st = mem_r32(A_TEAM_STATS_PTR);
    if (!st) return -1;
    return (int16_t)mem_r16(st + (uint32_t)team * TEAM_STATS_SIZE + 8u);
}

/* Tiros de un equipo (+0xE del bloque de estadísticas, s16): verificado en PPSSPP, sube 1 con cada tiro del equipo (el +0x12, con los que van a puerta o dan en la madera). -1 si no hay bloque. */
static inline int g_team_shots(int team) {
    const uint32_t st = mem_r32(A_TEAM_STATS_PTR);
    if (!st) return -1;
    return (int16_t)mem_r16(st + (uint32_t)team * TEAM_STATS_SIZE + 0xEu);
}

static inline uint32_t g_chara(int i) { return (unsigned)i < 23 ? A_PLAYERS + (uint32_t)i * PLAYER_SIZE : 0; }
static inline int g_chara_team(int i) { return i >= 0 && i < 23 ? mem_r8(g_chara(i) + PLAYER_TEAM) : 0; }
static inline int g_chara_slot(int i) { return i >= 0 && i < 23 ? mem_r8(g_chara(i) + PLAYER_SLOT) : 0; }
static inline int g_chara_state(int i) { return i >= 0 && i < 23 ? mem_r8(g_chara(i) + PLAYER_STATE) : 0; }
static inline float g_chara_x(int i) { return i >= 0 && i < 23 ? mem_rf(g_chara(i) + PLAYER_POS) : 0.0f; }

typedef struct { float x, y, z, px, py, pz; int16_t touch; } ball_t;
/* Lee el balón; 0 si el juego aún no lo ha creado. */
static inline int g_ball(ball_t *b) {
    const uint32_t p = mem_r32(A_BALL_PTR);
    if (!p || !mem_ok(p, 0x90)) return 0;
    b->x = mem_rf(p + BALL_POS);       b->y = mem_rf(p + BALL_POS + 4);       b->z = mem_rf(p + BALL_POS + 8);
    b->px = mem_rf(p + BALL_PREV_POS); b->py = mem_rf(p + BALL_PREV_POS + 4); b->pz = mem_rf(p + BALL_PREV_POS + 8);
    b->touch = (int16_t)mem_r16(p + BALL_TOUCH);
    return 1;
}

/* Un paso lógico medido en pasos de 30 Hz: 1 en la PSP, 0,5 a 60 Hz. */
static inline float g_step_30(void) {
    const uint8_t fps = mem_r8(A_SIM_FPS);
    return fps ? 30.0f / (float)fps : 1.0f;
}

/* Clip con el nombre de un jugador del partido: registro -> ficha -> id en la base de datos -> callname. */
static inline int g_callname(int player) {
    if (player < 1 || player > 22) return -1;
    const int team = g_chara_team(player), slot = g_chara_slot(player);
    if (team > 1 || slot > 31) return -1;
    const uint32_t sheet = A_SHEETS + (uint32_t)team * SHEET_TEAM_SIZE + (uint32_t)slot * SHEET_SIZE;
    const uint32_t id = mem_r16(sheet + SHEET_DB_ID);
    const uint32_t db = mem_r32(A_PLAYER_DB_PTR);
    if (!id || id >= 5000 || !db) return -1;
    return mem_r16(db + id * PLAYER_DB_SIZE + DB_CALLNAME);
}

#endif
