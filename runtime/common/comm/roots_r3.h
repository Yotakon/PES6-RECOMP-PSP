/* Raíces del guion del PS2 que dependen de las faltas, tarjetas y tiros libres (agente R3).
 * Lee de la RAM de la PSP las mismas condiciones que el PS2 miraba en su ejecutable (ver docs/raices/R3.md, con la
 * evidencia de cada dirección) y pide al director que juegue la raíz con esos bits.
 *
 * Raíces tratadas: 50 (tiro libre sacado), 44 (tarjeta pendiente de una ventaja), 41 (falta con lesión o penalti, antes de la tarjeta), 42 (tarjeta y lesión), 45 (el lesionado), 47 (frustración o falta
 * táctica, por clase de falta), 48 (tiro libre, el lanzamiento), 43 (falta pitada tras dar la ventaja). Las demás de R3 (23, 37, 46) y las inalcanzables en español (38, 39, 51) están en el
 * documento con lo que falta para portarlas. */
#ifndef PES6_ROOTS_R3_H
#define PES6_ROOTS_R3_H

#include <stdint.h>

/* ---- direcciones de la PSP (ULES00476) que no estaban en pes6.h; cada una lleva su evidencia en docs/raices/R3.md ---- */
#define R3_A_SCENE_ID     0x090BAFA0u  /* u8 escena del partido en curso (0 a 0x13); PS2 0xCBD750 */
#define R3_A_EVFLAGS      0x090BB0E0u  /* u32 banderas de evento 0 a 31 y +4 las 32 a 45; PS2 0xCBD890 */
#define R3_A_CUT_FLAGS    0x090BA95Cu  /* u32 pasos ya hechos del guion de la escena; PS2 0xCBCB34 */
#define R3_A_CUT_KIND     0x090BA95Eu  /* u8; PS2 0xCBCB36 */
#define R3_A_CUT_STEP     0x090BA95Fu  /* u8; PS2 0xCBCB37 */
#define R3_A_FK_STOPPED   0x08A2F5C3u  /* u8; PS2 0x591DB7 (FUN_0030F330) */
#define R3_A_FK_BIT1      0x090B9C84u  /* u8; PS2 0xCBBE44 (FUN_00993D80 con saque 4) */
#define R3_A_RING         0x090B3CC8u  /* anillo de toques; la tarea FUN_0031B900 copia la entrada 0 desde +4 a rec+0x74 */
/* puertas de la raíz 44: las direcciones son las que lee la PSP en FUN_08FD7D10 o las del mapa PS2→PSP */
#define R3_A_ORDER        0x08A2F2B0u  /* alineación por lado, 0x8B bytes; PS2 0x591A90 */
#define R3_A_FIT_SHEETS   0x08A30158u  /* fichas, 0x6900 por lado y 0x348 por jugador */
#define R3_A_SUBS_N       0x08A2F6F6u  /* u8[2]; PS2 0x591EF6 */
#define R3_A_SUBS_FIRST   0x08A2F6F8u  /* u8[2]; PS2 0x591EF8 */
#define R3_A_SUBS_MAX     0x08A2F3DBu  /* u8; PS2 0x591BC3 */
#define R3_A_SQUAD_LAST   0x08A3FB03u  /* u8 (FUN_088FC130) */
#define R3_A_NO_SUBS      0x08A81678u  /* u32 (FUN_0893E9B0) */
#define R3_A_G_F12        0x08A2F712u  /* PS2 0x591F12 */
#define R3_A_G_E0C        0x08A2F60Cu  /* PS2 0x591E0C */
#define R3_A_G_E10        0x08A2F610u  /* PS2 0x591E10 */
#define R3_A_G_F24        0x08A2F724u  /* PS2 0x591F24 */
#define R3_A_ADV_PLAY     0x090BABE0u  /* u8 != 0 con una ventaja en juego; PS2 0xCBCD90 */
#define R3_A_ADVANTAGE    0x090BAC01u  /* u8 1 tarjeta pendiente tras ventaja; PS2 0xCBCDB1 */
#define R3_A_CARD_LEVEL   0x090BAC31u  /* u8 1 falta, 2 aviso, 3 amarilla, 4 roja; PS2 0xCBCDE1 */
#define R3_A_FOUL_CULPRIT 0x090BAC32u  /* u8 registro del que comete la falta; PS2 0xCBCDE2 */
#define R3_A_FOUL_VICTIM  0x090BAC33u  /* u8 registro del que la recibe; PS2 0xCBCDE3 */
#define R3_A_STOP_DETAIL  0x08A2FEFDu  /* u8, 1 en una parada con causa; PS2 0x5926FD */
#define R3_A_BALL_X       0x08A2F658u  /* float x del balón; PS2 0x591E58 */
#define R3_A_BALL_Z       0x08A2F660u  /* float z del balón; PS2 0x591E60 */
#define R3_A_FK_TAKER     0x08A2F64Du  /* u8 registro que va a sacar; PS2 0x591E4D */
#define R3_A_FK_KIND      0x08A2FB76u  /* u8 clase del tiro libre que escribe el silbato (FUN_090091b8 = FUN_00C00...); PS2 0x592376; bits 9 y 10 de la raíz 48 */
#define R3_A_INJURED_ID   0x090BAF91u  /* u8 jugador lesionado (0xFF ninguno); PS2 gp-0x4C3 */
#define R3_A_SCENE_PLAYER 0x090BAFB6u  /* u8 jugador de la escena; PS2 0xCBD766 */
#define R3_SHEET_YELLOWS  0xD5u        /* u8 amarillas de la ficha; PS2 0x592A55 con la ficha en 0x592980 */
#define R3_SHEET_FORM     0x9Au        /* u8 (& 0x7F) condición del jugador; PS2 0x592A1A */
#define R3_SHEET_INJURY   0xF0u        /* 3 bytes de la lesión de la ficha (ver r3_injury_level) */
#define R3_A_INJ_U16      0x089C40F4u  /* u16[36] de la tabla de lesiones (EBOOT); PS2 0x3AB6D0 */
#define R3_A_INJ_FLT      0x089C413Cu  /* float[31]; PS2 0x3AB720 */
#define R3_A_TEAM_FRONT  0x08A2F680u  /* float[2] x del jugador más adelantado de cada lado; PS2 0x591E80 */
#define R3_A_TEAM_BACK   0x08A2F6E0u  /* float[2] x del más atrasado; PS2 0x591EE0 */
#define R3_PLAYER_SIDE     0x13u        /* u8 lado del registro (PS2 0x58E5C3) */
#define R3_PLAYER_DIR     0x14u        /* s16 sentido de ataque del registro (+1 o -1) */
#define R3_PLAYER_ANG_A   0x26u        /* u16 ángulo (field_map: comprobado), lo usa la clase 5 de la raíz 47 */
#define R3_PLAYER_ANG_B   0x28u        /* u16 ángulo (field_map: comprobado) */
#define R3_PLAYER_ANG_TAB 0x128u       /* u16[23] ángulo respecto a cada jugador (field_map: comprobado) */
#define R3_STATE_TACKLE   0x0Du        /* PLAYER_STATE de la entrada (la clase 5 de FUN_003469F0 lo exige al que comete la falta) */

/* banderas de evento (R3_A_EVFLAGS) del guion de faltas: 0xB falta, 0xC aviso, 0xD amarilla, 0xE segunda amarilla,
 * 0xF roja directa, 0x10 a 0x12 lo mismo con ventaja previa, 0x13 falta dentro del área */
#define R3_EVF_FOUL       0x0Bu
#define R3_EVF_YELLOW1    0x0Du
#define R3_EVF_YELLOW2    0x0Eu
#define R3_EVF_ADV_Y1     0x10u
#define R3_EVF_ADV_Y2     0x11u

typedef struct {
    /* Pide al director que juegue `root` con esos bits de condición. Devuelve cuántas líneas dejó en cola. */
    int (*say)(int root, const int *bits, int nbits);
    /* La voz está libre (FUN_00333030 del PS2). */
    int (*voice_idle)(void);
    /* FUN_00333320: corte de voz del guion de `root`, con `arg` como bit 0. Puede ser NULL. */
    int (*cut)(int root, int arg);
    /* Registro opcional (printf). */
    void (*log)(const char *fmt, ...);
} r3_env;

void r3_init(const r3_env *env);
void r3_reset(void);                  /* partido nuevo */
void r3_frame(void);                  /* una vez por vblank con el partido en juego y sin pausa */

/* Lecturas puras de la RAM (las usan las pruebas y el documento): */
int r3_event_flag(unsigned n);                 /* bandera de evento n (0 a 45) */
int r3_injury_level(int player);
int r3_foul40_bits(int fouls, int *bits, int max);   /* raíz 40 (FUN_00348010): zona peligrosa, área, faltas del equipo; -1 si no se sabe quién la cometió */
int r3_fk_wait_bits(int *bits, int max);         /* raíz 49 (FUN_00345A00): bits de la espera del tiro libre; -1 si no se sabe quién saca */
int r3_victim_hurt(void);                          /* la víctima de la falta en curso está lesionada (filtra la respuesta de Iñaki de la raíz 47) */
int r3_victim_hurt(void);              /* la víctima de la falta en curso está lesionada (filtra la respuesta de Iñaki de la raíz 47) */               /* 0 sano, 1 leve, 2 grave (FUN_00277360 del PS2) */
void r3_tick(int paused);
unsigned r3_live_ticks(void);
int r3_foul43_due(void);                       /* raíz 43 en vez de la 40: banderas (1 o 3) o 0 */
void r3_emit_43(int flags);
int r3_foul_type(void);                        /* rec+0x28 de la falta en curso: 2 a 5 */
int r3_card_level(void);                       /* 1 a 4 (FUN_00349210) */
int r3_foul_in_progress(void);                 /* falta o penalti con el silbato (FUN_00BD9DF0 del PS2) */

#endif
