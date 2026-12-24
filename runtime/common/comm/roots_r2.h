/* Raíces 22, 25, 26, 27, 28, 30, 56, 58 y 60 del guion del PS2 (agente R2). Ver docs/raices/R2.md.
 *
 * Este módulo mira la RAM de la PSP, reproduce las condiciones de las funciones emisoras del PS2 y devuelve peticiones
 * "juega la raíz R con estos bits encendidos". No habla ni toca la voz: el director las pasa por el intérprete (p2_play).
 * Todas las direcciones salen de una correspondencia PS2 <-> PSP con evidencia escrita en docs/raices/R2.md. */
#ifndef PES6_ROOTS_R2_H
#define PES6_ROOTS_R2_H

#include <stdint.h>

/* ---- direcciones de la PSP (evidencia: docs/raices/R2.md, secciones "Correspondencias") ---- */
#define R2_RING          0x090B3CC8u   /* anillo de 10 toques de 0x40 bytes; el 0 es el último */
#define R2_RING_N        10
#define R2_ENTRY_SIZE    0x40u
#define R2E_TYPE         0x04u         /* u32 tipo del toque (1 golpeo, 3, 4/5 control, 6, 7/9 portero...) */
#define R2E_PLAYER       0x08u         /* u8 registro del jugador */
#define R2E_STATE        0x09u         /* u8 estado del jugador en el toque */
#define R2E_FLAGS        0x0Au         /* u8 */
#define R2E_SERIAL       0x1Cu         /* u32 contador: cambia con cada toque nuevo */
#define R2E_SUB8         0x24u         /* u8 (rec+0x20) */
#define R2E_SUB          0x25u         /* u8 subtipo del golpeo (rec+0x21) */
#define R2E_ANGLE        0x2Cu         /* s16 (rec+0x28) */
#define R2E_X            0x10u         /* float x del balón en el toque (rec+0xC; FUN_00349D90 mide la distancia entre dos toques) */
#define R2E_Z            0x18u         /* float z del balón en el toque (rec+0x14) */
#define R2E_D28          0x28u         /* u32 (rec+0x24): FUN_00319E80 lo compara (como float) con 1,6384e6 (= 1280^2) */
#define R2E_SHOTFLAG     0x29u         /* u8 (rec+0x25): bit 0 de un tiro (FUN_00341280) */
#define A_R2_SPOT_X      0x08A2F658u   /* float, donde se reanuda el juego (saque de banda, falta, penalti) */
#define A_R2_SPOT_Z      0x08A2F660u   /* float */
#define A_R2_TAKER       0x08A2F64Du   /* u8 el que va a sacar */
#define A_R2_CARRIER     0x08A2F619u   /* u8 el jugador "principal" del equipo con el balón (FUN_0030e540(0) del PS2) */
#define A_R2_ADV_TIMER   0x08A2F60Cu   /* u32 ticks que quedan del periodo (R5; PS2 0x591E0C) */
#define A_R2_ADV_TIMER2  0x08A2F610u   /* s16 tiempo añadido en ticks (R5; PS2 0x591E10) */
#define A_R2_ADV_FLAG    0x08A2F712u   /* u8 periodo en juego (R5, probable; PS2 0x591F12) */
#define A_R2_PERIOD      0x08A2F5D9u   /* u8 periodo: 0 primera parte, 1 segunda (R5, comprobado; PS2 0x591DCD) */
#define A_R2_RESTART_FL  0x08A2F724u   /* u8 (PS2 0x591F24), significado sin identificar */
#define A_R2_MATCHSET    0x08A2F3E8u   /* u8 DAT_00591BD0 (0x08A2F3E8 por interpolación, "probable"): el ajuste con el que la raíz 29 compara los tiros del rival (bit 53); se anota en el log al empezar */
#define R2_SHEET_FOOT    0x68u         /* u8 de la ficha: bit 0 = pie bueno (FUN_00310860; field_map `ficha 0x1a -> 0x68`, comparado `&1` 39 veces) */
#define R2_SHEET_GKLVL   0x84u         /* u8 de la ficha: (& 0x3F) >> 3 = nivel 0 a 7 que lee FUN_00310440 (field_map `ficha 0x21 -> 0x84`, comparado `&63` 17 veces) */
#define A_R2_SIDEFLAG    0x08A2F6FDu   /* u8[2] por lado: FUN_003108e0 (PS2 0x591EFD), comprobado en el emparejado; su significado no está identificado */
#define A_R2_HUMAN       0x08A2F6E8u   /* u8[2] por lado: registro del jugador controlado por ese lado, 0xFF ninguno */
#define A_R2_RESTART_CTR 0x090BAAACu   /* s32 contador de ticks que se pone a 0 al preparar la escena del saque (PS2 0xCBCC6C) */
#define A_R2_TICKS       0x08A2F3F0u   /* u8 ticks de juego por segundo (= A_CLOCK_UNIT de pes6.h) */
#define PLAYER_SIDE      0x13u         /* u8 lado (0 o 1) para la tabla A_R2_HUMAN */
#define PLAYER_CAT       0x10u         /* u8 puesto del jugador; FUN_0030d990 lo clasifica: 0 nada, 1..9 =1, 10..28 =2, >=29 =3 (FUN_00292f00) */
#define PLAYER_ANIMPTR   0x04u         /* u32 puntero a la animación; +0x30 = s16 id de animación */
#define PLAYER_DIR       0x14u         /* s16 +-1: sentido de ataque (x * dir = coordenada del que ataca hacia +x) */
#define PLAYER_KICKTYPE  0x4Au         /* u8 tipo de pase/saque elegido; 2 = largo */
#define PLAYER_CURV      0x1Cu         /* s32 */
#define SHEET_B4         0xB4u         /* u8: FUN_003109c0 del PS2 mira su bit 7 (saque de banda largo del jugador) */
#define SHEET_RATING     0x76u         /* u8 & 0x7f: atributo que lee FUN_0030FC50 del PS2 (0x5929F6 = ficha + 0x76) para el bit 8 de la raíz 56 */
#define BALL_PRED_T0     0x10BCu       /* s32 */
#define BALL_PRED_T1     0x10C0u       /* s32 */

/* Entrada del director en cada vblank con el balón en juego o parado. */
/* Las tareas de las raíces 29, 30, 31 y 57 ya no esperan a que la voz se libere (0.30): corren una vez, como en el PS2. */
#define R2_VOICE_GRACE 0u
#define R2_VOICE_GRACE_31 0u
typedef struct {
    unsigned vblank;      /* contador de vblanks (60 por segundo) */
    int p0, p1;           /* fases de la PSP: p0 == 4 partido, p1 == 1 balón en juego, 14 preparando un saque */
    int voice_idle;       /* FUN_00333030: la voz está libre */
} r2_env;

/* Una petición: jugar la raíz `root` con los bits encendidos. */
#define R2_MAX_BITS 24
typedef struct {
    int root;
    int prio;             /* prioridad con la que el director encola la línea */
    int nbits;
    int bits[R2_MAX_BITS];
    int group;            /* toque del anillo que lanzó la tarea (0: ninguno); las raíces 29, 30 y 31 de un mismo toque no hablan las dos */
} r2_req;

void r2_set_trace(int on);                                 /* A2: registra cada toque nuevo del anillo */
void r2_reset(void);                                       /* partido nuevo */
void r2_shot_record_frame(void);                            /* una vez por frame: sigue el registro del último tiro */
int  r2_shot_record_bit168(void);
int  r2_frame(const r2_env *e, r2_req *out, int max);       /* una vez por vblank; devuelve cuántas peticiones dejó */
void r2_spoke(int root);                                   /* el guion habló: el PS2 reinicia los vigilantes cercanos */

/* Piezas sueltas, expuestas para las pruebas. */
int  r2_ring_serial(void);
int  r2_prev_distinct_is_shot(void);          /* FUN_00341090(FUN_0030FE30(1)) */
int  r2_geom_final_third(float x, float z);   /* FUN_00340880 */
int  r2_geom_wide(float x, float z);          /* FUN_00340bf0 */
int  r2_geom_box(float x, float z);           /* FUN_003405e0: área rival */
int  r2_geom_own_box(float x, float z);       /* FUN_00340590: área propia */
int  r2_shot_style(void);                                      /* raíz 35, FUN_00337BE0: clase del último golpeo (2 a 10) */
int  r2_shot33_bits(int shooter, float x_norm, int *bits, int max);   /* raíz 33, FUN_003376B0: 15, 18, 19, 20, 22 (desde lejos), 23 (vaselina) */
int  r2_shot35_bits(int *bits, int max);                       /* raíz 35, FUN_003357A0: 147 a 159 (tiro libre, golpeo largo) */
int  r2_shot_state(void);                                      /* estado del jugador en ese golpeo */
int  r2_last_player(void);                                     /* jugador del último toque del anillo (0 = ninguno) */
int  r2_throwin_bits(int *bits, int max);                       /* raíz 24, FUN_003204B0: bits 10 a 13, cómo salió el balón */
int  r2_interception_bits(int player, int *bits, int max);   /* raíz 17, FUN_0032A050: bits de zona del que corta el pase */
int  r2_angle_ok(float x, float z);           /* FUN_00340d50 + FUN_00341c90 */
int  r2_rating(int raw);                      /* FUN_00288670(raw, 0x28) */
int  r2_name_zone_ok(int player);             /* A2: bit 0 de la raíz 9 (FUN_0032B0E0): ni último tercio, ni defensa profunda, ni área propia */

#endif
