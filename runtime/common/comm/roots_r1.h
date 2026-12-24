/* Raíces 5, 7, 8, 10, 11, 12, 14, 15, 18, 16, 21 y 32 del guion (3 y 13 quedaron bloqueadas, ver docs/raices/R1.md) del PS2 (agente R1): charla de juego en general.
 * Qué hace cada una, de dónde sale cada condición y con qué confianza: docs/raices/R1.md.
 *
 * El módulo lee la RAM de la PSP por su cuenta (src/pes6.h y las constantes de abajo) y habla con el director solo a través
 * de r1_host_t, así que se prueba con una RAM falsa y un anfitrión falso (tests/test_roots_r1.c). */
#ifndef PES6_ROOTS_R1_H
#define PES6_ROOTS_R1_H

#include <stdint.h>
#include "ps2tree.h"

/* Qué raíces están activas (un bit por raíz de R1_ROOT_*). Por defecto, todas las implementadas. */
#define R1_ROOT_5   (1u << 0)
#define R1_ROOT_10  (1u << 1)
#define R1_ROOT_11  (1u << 2)
#define R1_ROOT_12  (1u << 3)
#define R1_ROOT_15  (1u << 4)
#define R1_ROOT_18  (1u << 5)
#define R1_ROOT_21  (1u << 6)
#define R1_ROOT_14  (1u << 7)
#define R1_ROOT_7   (1u << 8)    /* pases (FUN_0032BA00), 0.33 */
#define R1_ROOT_8   (1u << 9)    /* pase al hueco (FUN_00329170), 0.33 */
#define R1_ROOT_32  (1u << 10)   /* cabezazo (FUN_00329940), 0.33 */
#define R1_ROOT_16  (1u << 11)   /* contraataque (FUN_0031A840 -> FUN_0031A7A0), 0.34 */
#define R1_ROOT_ALL 0xFFFu

typedef struct {
    /* Deja `c` limpio, con el nivel de comentarista y si la voz está ocupada (p2_ctx_clear). */
    void (*begin)(p2_ctx *c);
    /* Juega la raíz con esos bits y encola las líneas. Devuelve cuántas dijo (0 = el guion calló). */
    int (*say)(int root, const p2_ctx *c, int prio);
    /* FUN_00333030: la voz está libre (nada hablando ni en cola). */
    int (*voice_idle)(void);
} r1_host_t;

/* Offsets del registro de jugador (A_PLAYERS + i * PLAYER_SIZE) que usa este módulo, además de los de pes6.h. */
#define R1_PLAYER_ROLE   0x10u   /* u8: 0 portero, 1 a 9 defensa, 10 a 28 medio, 29 o más delantero (FUN_00292f00 = FUN_088fc2ac) */
#define R1_PLAYER_DIR    0x14u   /* s16: +1 / -1, hacia dónde ataca; multiplica x y z para llevarlos al marco del que ataca */
#define R1_PLAYER_SIDE   0x13u   /* u8 lado (0 o 1): índice de las tablas por lado (PS2 0x58E5C3; FUN_0030E710) */
/* Línea de fuera de juego de cada lado: float[2] (PS2 DAT_00591EE0 [lado], FUN_0030E810). La PSP la usa igual en game.ovl:
 * ovl_psp_game_decomp.c:51168 es ovl_ps2_game_decomp.c:48557 con 0x08A2F6E0 en lugar de 0x591EE0. */
#define A_R1_OFFSIDE_LINE 0x08A2F6E0u
/* Segundo jugador "principal" (PS2 DAT_00591E1A, FUN_0030E540(1)); globals_map_p2: comprobado, 24 votos. */
#define A_R1_SECOND_CARRIER 0x08A2F61Au
/* Punto x, z donde va a caer el balón (PS2 DAT_00591F1C y DAT_00591F20, FUN_0030E7A0 y FUN_0030E7B0; globals_map_p2: comprobado, 19 y 18 votos). Raíz 8, bit 2. */
#define A_R1_BALL_TARGET  0x08A2F71Cu

#define A_R1_NEAREST     0x08A2F64Fu   /* u8[2][2]: los dos jugadores de cada lado más cercanos al balón (FUN_08EBDD40; PS2 0x591E4F) */
#define A_R1_MODE        0x08A2F415u   /* u8 (PS2 0x591C09) */
#define A_R1_591F14      0x08A2F714u   /* u8 (PS2 0x591F14) */
int r1_take_interception(void);                /* jugador que cortó (raíz 17), 0 si no hay */
int r1_take_tackle(int *bits, int max);        /* raíz 19: bits, o -1 si no hay */
int r1_take_shot(void);                        /* tirador (raíz 33); -1: otro toque nuevo; 0: ninguno */
int r1_take_wood(float *z);                    /* 1: el tiro dio en la madera (FUN_00337480); z lateral del toque */
int r1_take_reception(void);                   /* quien recibe un pase de un compañero (raíz 9) */
int r1_reception_switch(void);                 /* bit 17 de la raíz 9 para la última recepción */
void r1_reset(void);                           /* partido nuevo */
void r1_set_mask(unsigned mask);
/* Raíz 72, el cambio de jugadores (FUN_00354820 -> FUN_00353BD0). Direcciones de la PSP (game.ovl salvo las dos últimas): */
/* raíz 71 (FUN_00354C00, FUN_003549C0, FUN_00310680, FUN_00C32210 = PSP FUN_090383F0, FUN_00C32710 = PSP FUN_090388D0) */
#define A_R71_QUEUE     0x08A2F6F6u   /* u8[2] cambios pedidos sin hacer por equipo (PS2 0x591EF6) */
#define A_R71_SUBS      0x08A2F2B0u   /* 0x8B B por equipo, cambios de 8 B: +0x52 y +0x53 los dos jugadores (PS2 0x591A90) */
#define A_R71_MODE      0x08A2F415u   /* u8 tipo de partido; 5 no pide cambios (PS2 0x591C09) */
#define A_R71_TEAM      0x08A80DF4u   /* 0xF0 B por equipo (PS2 0x5E3610): +0 equipo, +1 banderas 1, 2, 4 */
#define A_R71_X_GATE    0x08A2F730u   /* s32 (PS2 0x591F30): 32767 o |v| <= 7961 */
#define A_R72_SUBSTATE  0x090BAFA0u   /* u8, 15 en la escena del cambio (FUN_08FFF820; PS2 FUN_00BF6280) */
#define A_R72_SHOWN     0x090BAAB8u   /* puntero a u8; bit 1 = cambio hecho (FUN_090296A8; PS2 0x00C22520, bit 0) */
#define A_R72_INFO      0x090BAAB0u   /* puntero a 8 B: u16 banderas, +6 y +7 cambios de cada equipo en esta tanda (FUN_08F98B00) */
#define A_R72_DONE      0x08A2F6F8u   /* u8[2] cambios ya hechos por equipo (PS2 0x591EF8) */
#define A_R72_MAX       0x08A2F3DBu   /* u8 cambios permitidos (PS2 0x591BC3) */
/* La tanda en A_R72_INFO: +2 sale, +3 entra, +4 puesto del que sale, +5 puesto del que entra (FUN_08F98B00; PS2 0x00C22860/830/810/7F0). */
#define A_R72_RECORDS   0x08A2F302u   /* cambios: registros de 8 B, 0x8B por equipo; +4 motivo (FUN_09037F08; PS2 0x591AE6) */
#define A_R72_PLAYERS   0x08A301C0u   /* fichas de partido: 0x348 por jugador, 0x6900 por equipo (PS2 0x5929E8) */
#define R72_S_2C    0x2Cu  /* u16 (PS2 FUN_00C109C0/10B20, PSP FUN_09019038/19178) */
#define R72_S_32    0x32u  /* u16 (PS2 FUN_00C10730..108E0, PSP FUN_09018DF8..18F80) */
#define R72_S_FOULS     0x38u         /* u16 faltas cometidas (PS2 FUN_00C106C0, PSP FUN_09018D98) */
#define A_R72_CHANGE_N  0x090C872Cu   /* u16[2] tandas hechas por equipo (PS2 FUN_00C17D30, 0x00CCAEBC) */
#define A_R72_PERIOD    0x08A2F5D9u   /* u8 periodo (PS2 0x591DCD) */
#define R72_P_NATION    0x4Du         /* &7: índice de la tabla PS2 0x3B7208 (bit 0x1E: valor mayor que 2 = 4 a 7) */
#define R72_P_NEW       0x67u         /* bit 0: fichaje nuevo (FUN_00311C50) */
#define R72_P_YELLOW    0x6Du         /* FUN_0030EDB0 */
#define R72_P_RED       0x6Eu         /* FUN_0030ECA0 */
/* Una vez por vblank con el partido en marcha y sin pausa. `vblank` es el contador del director (60 por segundo). */
void r1_frame(const r1_host_t *h, unsigned vblank);
/* Charla de antes del saque (raíz 5, FUN_0031E8A0). second_half = 0 antes del primer saque, 1 antes del de la segunda parte. */
void r1_prematch(const r1_host_t *h, int second_half);

/* Raíz 23: FUN_00992220 (¿vale la entrada?) y FUN_00991F40 (cómo acabó: 0 sigue; 1, 2 o 0xFF, acabada). Reciben el registro del jugador que entra.
 * Sin ellas la raíz 23 calla. */
typedef int (*r1_tackle_ok_fn)(uint32_t player_record);
typedef int (*r1_tackle_result_fn)(uint32_t player_record);
void r1_set_tackle_queries(r1_tackle_ok_fn ok, r1_tackle_result_fn result);
void r1_note_interception_said(void);          /* la raíz 17 habló: la 23 calla 30 ticks */
void r1_note_shot_said(void);                  /* la raíz 33 habló: la 23 no se crea durante 4 ticks */

/* El director detectó un despeje (raíz 31): la raíz 14 espera al siguiente que coja el balón. */
void r1_clearance(void);

/* Raíz 16: FUN_00993A80 (PSP FUN_08DB0D08) para el lado que tiene el balón. */
int r1_counter_attack(int side);

/* Piezas puras, expuestas para las pruebas. x y z ya normalizados al marco del que ataca (x > 0 hacia la portería rival). */
int r1_in_field(float x, float z);             /* FUN_00340630 */
int r1_att_third(float x, float z);            /* FUN_00340880 */
int r1_in_box(float x, float z);               /* FUN_003405e0: área rival */
int r1_wide(float x, float z);                 /* FUN_00340bf0 */
int r1_zone7(float z);                         /* FUN_0032E190: 1 a 7 de izquierda a derecha, 4 el centro */
int r1_role_class(int role);                   /* FUN_00292f00 */

#endif
