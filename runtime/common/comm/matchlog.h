/* Registro de jugadas del partido y análisis de rendimiento del PS2 (FUN_00C5AF80, FUN_00C5ADD0 y, para el portero, FUN_00C5A7D0, 00C5B530, 00C5B3C0 y 00C5B1F0).
 * La PSP graba el mismo registro (PS2 0xCBFAA0 -> 0x090BD2F0). Un evento se identifica por su dirección; 0 es "ninguno".
 * Lo usa la raíz 72 (roots_r1.c). */
#ifndef PES6_MATCHLOG_H
#define PES6_MATCHLOG_H

#include <stdint.h>

#define ML_RECORDS 0x090BD2F0u   /* {u16 desplazamiento, u8 tipo, u8 jugador} */
#define ML_COUNT   0x090C8512u
#define ML_DATA    0x090C2110u
#define ML_LINEUP  0x090C86B0u   /* [equipo][0x20], 0xFF: no está (PS2 0xCCAE40) */
#define ML_T_PLAY  0x090B1218u   /* 18 tipos de jugada (PS2 0xCB3450) */
#define ML_T_STOP  0x090B11E8u   /* 2 tipos {0x0A, 0x0B} (PS2 0xCB3410) */
#define ML_T_AFTER 0x090B11F8u   /* 9 tipos (PS2 0xCB3420) */
#define ML_T_CUT   0x090B1238u   /* 9 tipos (PS2 0xCB3470) */
#define ML_SIDES   0x090B1450u   /* lado de ataque por periodo (PS2 0xCB36C0) */

/* Jugador: equipo << 5 | índice. */
int ml_midfield_won(unsigned player);      /* 0x370000 sobre FUN_00C5AF80: tiro 0x0B desde x < -6732.5 que acaba en el rival */
int ml_deep_pass(unsigned player);         /* 0x36FFA0 sobre FUN_00C5ADD0: x < -5145 */
int ml_has_type4(unsigned player);         /* FUN_002C2100 filtro 3 */
int ml_touches(unsigned player);           /* FUN_002C2100 filtro 0x1F */

/* Portero (raíz 72, FUN_003534A0). */
int ml_gk_long_shot(unsigned player);      /* FUN_00C5A7D0 + 0x36FEC0 */
int ml_gk_action_shot(unsigned player);    /* FUN_00C5B530 */
int ml_gk_shot_lost(unsigned player);      /* FUN_00C5B3C0 */
int ml_gk_bad_kick(unsigned player);       /* FUN_00C5B1F0 */

/* Delanteros (puesto 9: papel 4; puestos 10 a 12: papel 5). */
int ml_fw_linked(unsigned player);         /* FUN_00C5DB10 + 0x3702E0 */
int ml_fw_assisted_last(unsigned player);  /* FUN_00C5CEB0 */
int ml_fw_assisted_deep(unsigned player);  /* FUN_00C5ABB0 + 0x36FFD0 / 0x36FE30 */
int ml_fw_missed(unsigned player);         /* FUN_00C5A9D0 + 0x36FF40 */

#endif
