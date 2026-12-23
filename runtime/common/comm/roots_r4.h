/* Raíces 61 a 65 (tanda de penaltis), 68 (comentario tras el gol), 69 (gol anulado) y 75 a 77 (final) del guion del PS2.
 *
 * Todo lo que hay aquí sale de comparar la decompilación del PES 6 de PS2 con la de la PSP (ver docs/raices/R4.md, que
 * trae la tabla de direcciones, la evidencia y el nivel de confianza de cada una). El director solo tiene que llamar a
 * r4_frame() una vez por vblank con el partido en marcha y avisar de unos pocos hechos (final, gol, noche). */
#ifndef PES6_ROOTS_R4_H
#define PES6_ROOTS_R4_H

#include <stdint.h>
#include "ps2tree.h"

/* ---- direcciones de la PSP (ULES00476). Evidencia: docs/raices/R4.md ---- */
#define A_SO_FLAG        0x08A2F711u   /* u8: 1 = hay tanda de penaltis (PS2 0x00591F11) */
#define A_SO_COUNT       0x090B9C3Du   /* u8: penaltis ya tirados; el bit 0 es el equipo que tira (PS2 0x00CBBDFD) */
#define A_SO_ZONE        0x090B9C3Fu   /* u8 0..5: zona de la portería a la que va el tiro (PS2 0x00CBBDFF) */
#define A_SO_RESULT      0x090B9C40u   /* u8: 0xFF sin resultado, 1 gol, 0 no gol (PS2 0x00CBBE00) */
#define A_SO_DIVE        0x090B9C41u   /* u8: código de la parada del portero (PS2 0x00CBBE01) */
#define A_SO_SPECIAL     0x090B9C42u   /* u8: 1 = penalti "especial" (decisivo o 25 % al azar) (PS2 0x00CBBE02) */
#define A_SO_KICKER      0x090B9C44u   /* u8: registro del jugador que tira (PS2 0x00CBBE04) */
#define A_SO_KEEPER      0x090B9C45u   /* u8: registro del portero (PS2 0x00CBBE05) */
#define A_SO_STATS_OFF   0x0Cu         /* u16 de cada equipo en el bloque de estadísticas: goles de la tanda (+0x2F4 por equipo) */
#define A_SUBSTATE       0x090BAFA0u   /* u8: motivo del paro cuando la fase 1 vale 0x0C: 0 gol, 1 gol anulado, 2.., 0x10 fin de periodo */
#define A_GAME_MODE      0x08A2F415u   /* u8: modo de juego; 7 = práctica de penaltis (PS2 0x00591C09, comparado en FUN_00342780) */
#define GAME_MODE_PENALTY_PRACTICE 7
/* ---- auditoría A5: direcciones nuevas (docs/auditoria/A5.md trae la evidencia de cada una) ---- */
#define A_PAD_MODE       0x08A2F72Cu   /* u8 0..3: qué mandos hay (FUN_0030E5B0 del PS2, 0x591F2C; globals_map comprobado). 1 y 2 fijan el lado que comenta */
#define A_COMP_CODE      0x08A2FF04u   /* u8: última bandera de fin de periodo 0x21..0x2B (FUN_09009390 = FUN_00C00630; PS2 0x592704) */
#define A_SO_MODE        0x08A2F414u   /* u8: vale 2 al empezar la tanda (FUN_009E3020 del PS2, 0x591C08) */
#define A_NOFLAG_MODE    0x08A2FAE8u   /* u8 (PS2 0x5922E8), con A_NOFLAG_SIDE 0x08A2FAE9 (0x5922E9): lo lee la función "quién gana" */
#define A_COMP_ACTIVE    0x08A3FB00u   /* u8: 2 = hay competición (FUN_088FBEE8 = FUN_00292AA0); 0x08A3FB06/07 son sus datos */
#define A_SO_BUSY        0x090B9D45u   /* u8: bits 1 y 2 = escena de la tanda ocupada; FUN_00358190 espera a que se apaguen (FUN_00B24670 = FUN_08F3F018; PS2 0xCBBF0D, delta 0x83FDE38) */
#define R4_OBJ_CAPTAIN   0x207u        /* u8 del objeto que apunta el registro del jugador (+4): 1 si es el capitán (lo escribe la misma función en PS2 y PSP) */
#define R4_SHEET_SPECIAL 0x76u         /* u8 de la ficha (field_map: comprobado); el bit 7 es el de FUN_00311AD0; PS2 0x5929F6 */
#define A_TICK           0x08A2F5D0u   /* u32 contador de pasos (PS2 0x591DC4, comprobado) */
#define A_JOURNAL        0x090B3CCCu   /* diario de toques del balón, entrada 0 (PS2 0xCB5F24; stride 0x40): +0 tipo, +4 actor, +0x14 float z, +0x18 paso, +0x20 subtipo */
#define PHASE1_SHOOTOUT  5
#define PHASE1_AFTER     0x0C

typedef struct {
    int level;                            /* nivel del comentarista (0 a 3) */
    unsigned vblank;
    int busy;                             /* ya habla alguien o hay líneas en cola */
    int (*rnd)(void);                     /* azar >= 0 */
    void (*say)(const p2_line *ln, int n, int prio);   /* encola las líneas detrás de lo que ya hay */
    const int *was_behind;                /* int[2]: el lado fue por detrás en algún momento del partido */
} r4_host_t;

/* Un penalti de la tanda tal como lo ve el guion. */
typedef struct {
    int count;                            /* penaltis tirados antes de este (PS2 cbbdfd) */
    int zone, dive;                       /* zona 0..5 y código del portero ya reducido a 0..5 */
    int result;                           /* 0xFF, 0 o 1 */
    int special;
    int kicker, keeper;
    int goals[2];                         /* goles de la tanda de cada lado */
    int wood_post, wood_bar;              /* el tiro dio en el poste (fuera de 889) o en el larguero (dentro) */
    int keeper_touched;                   /* el portero tocó el balón */
    int captain;                          /* el que tira es el capitán (objeto del jugador +0x207; FUN_00311840) */
    int specialist;                       /* el que tira es especialista (bit 7 de ficha +0x76; FUN_00311AD0) */
} r4_kick_t;

/* El marcador y el resultado al final, para las raíces 75 a 77. */
typedef struct {
    int goals[2];
    int pens[2];
    int so;                               /* hubo tanda */
    int comeback;                         /* lado que remontó y ganó, o -1 */
} r4_result_t;

/* ---- lado que comenta (auditoría A5) ---- */
int r4_winner_side(void);                                   /* FUN_00B78B60 = FUN_08F90ED0: 0 o 1 el equipo que gana (con la tanda), 2 empate */
/* FUN_003414D0 del PS2 con los datos de la PSP: kind 0 = el lado que gana, 2 = al azar; los mandos (A_PAD_MODE 1 o 2) lo fijan. */
int r4_pick_side(int kind, int (*rnd)(void));
int r4_regular_time_continues(void);                        /* FUN_08FE4270: el pitido de fin de periodo no es el final (prórroga, etc.) */

/* ---- lógica pura (probada en tests/test_roots_r4.c) ---- */
int r4_so_decided(int goals0, int goals1, int count);       /* PS2 FUN_009E62D0 = PSP FUN_08E01F20 */
int r4_dive_index(uint8_t code);
int r4_class_from_diff(int diff);                           /* PS2 FUN_00334030: 0xD empate, 0x10 gana por 1, 10 pierde por 1... */
int r4_result_class(const r4_result_t *r, int side);        /* con la tanda: 0xE gana, 0xC pierde */
void r4_bits_61(p2_ctx *c);
void r4_bits_62(p2_ctx *c, const r4_kick_t *k);
/* Devuelve por *score_decides y *miss_decides las dos "ranuras" que el PS2 guarda para la raíz 64 y la 65. */
void r4_bits_63(p2_ctx *c, const r4_kick_t *k, int coin, int *score_decides, int *miss_decides);
void r4_bits_64(p2_ctx *c, const r4_kick_t *k, int miss_decides, int prev_cat);
void r4_bits_65(p2_ctx *c, const r4_kick_t *k, int score_decides, int category);
int r4_kick_category(const r4_kick_t *k);                    /* 3 gol, 1 parado, 2 fuera sin tocar el portero */
void r4_bits_68(p2_ctx *c, int scorer, int goals_s, int goals_o, int coin);
void r4_bits_75(p2_ctx *c, const r4_result_t *r);
void r4_bits_76(p2_ctx *c, const r4_result_t *r, int side);
void r4_bits_77(p2_ctx *c, const r4_result_t *r, int side, int night);

/* ---- el director ---- */
void r4_reset(void);                                         /* partido nuevo */
void r4_set_night(int night);                                /* 1 si la presentación fue "buenas noches" */
/* Una vez por vblank, con el partido en marcha y sin pausa. */
void r4_frame(const r4_host_t *h);
/* El pitido del final (sin tanda): el director ya dijo la raíz 75; siguen la 76 y la 77 cuando la voz calle. */
void r4_full_time(void);
/* Tras el gol: la raíz 68. Devuelve cuántas líneas dijo. */
int r4_goal_comment(const r4_host_t *h, int scorer, int goals_s, int goals_o);
int r4_shootout_active(void);

#endif
