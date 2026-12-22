/* Reloj del partido y raíces 78 (avisos de tiempo), 80 (tiempo añadido), más los bits de minuto de las raíces 67, 4, 6 y 34.
 *
 * Todas las direcciones de aquí salen de emparejar funciones del PS2 con las de la PSP (ver docs/raices/R5.md, con la
 * evidencia de cada una). Ninguna se ha leído todavía con el juego en marcha en PPSSPP: están "comprobadas por decompilación".
 * Portable: solo usa mem.h, pes6.h y ps2tree.h (vale con -DPES6_HOST y con el SDK de PSP). */
#ifndef PES6_ROOTS_R5_H
#define PES6_ROOTS_R5_H

#include <stdint.h>
#include "ps2tree.h"
#include "pes6.h"

/* ---- el reloj (RAM del EBOOT; PS2 entre paréntesis) ---- */
#define A_CLK_PERIOD     0x08A2F5D9u   /* u8 periodo: 0 1ª parte, 1 2ª, 2 y 3 prórroga, 4 penaltis (DAT_00591dcd) */
#define A_CLK_BASEMIN    0x08A2F5CCu   /* u8 minuto en que empieza el periodo: 0, 45, 90, 105 (DAT_00591dc0) */
#define A_CLK_START      0x08A2F5C4u   /* u32 ticks del periodo al empezar (DAT_00591db8) */
#define A_CLK_SCALE      0x08A2F5C8u   /* float 18 / (duración + 1) (DAT_00591dbc) */
#define A_CLK_REMAIN     0x08A2F60Cu   /* u32 ticks que quedan del periodo (DAT_00591e0c) */
#define A_CLK_EXTRA      0x08A2F610u   /* s16 ticks de tiempo añadido por parar el juego (DAT_00591e10) */
#define A_CLK_ACTIVE     0x08A2F712u   /* u8 el periodo está en juego (DAT_00591f12) */
#define A_CLK_OVER       0x08A2F713u   /* u8 el reloj llegó a 0 (DAT_00591f13) */
#define A_CLK_DUR        0x08A2F3D8u   /* u8 duración elegida: 5 * (n + 1) minutos reales (DAT_00591bc0) */
#define A_CLK_ET_OK      0x08A2F3D5u   /* u8 prórroga permitida (DAT_00591bbd) */
#define A_CLK_ADDED_SET  0x08A2FB7Bu   /* u8 el tiempo añadido ya está fijado (DAT_0059237b) */
#define A_ADDED_MIN      0x090B9CD8u   /* u32 minutos de tiempo añadido, válido con A_CLK_ADDED_SET (uRam00cbbea0) */
#define A_PLAY_STARTED   0x08A2F5C0u   /* u8 el partido ha empezado (DAT_00591db4); A_PAUSED (0x08A2F5C1) es DAT_00591db5 */
#define A_CLK_FL24       0x08A2F724u   /* u8 sin identificar; FUN_0030DBA0 lo pide a 0 con el reloj parado (DAT_00591f24) */
#define A_PERIOD_ENDED   0x08A2F5C3u   /* u8 el periodo terminó (DAT_00591db7) */
/* El panel del tiempo añadido (PS2: struct 0xCCBF20 de game.ovl). Visible si el objeto del sprite tiene +0xA4 == 1. */
#define A_BOARD_PTR      0x090C9720u   /* u32 != 0 cuando el panel existe (iGpffffb4e4) */
#define A_BOARD_HANDLE   0x090C9728u   /* u32 puntero al puntero del sprite (uRam00ccbf20) */
#define BOARD_VISIBLE    0xA4u

typedef struct {
    int valid;               /* 1 si el reloj está inicializado (ticks de inicio > 0 y periodo conocido) */
    int period;              /* 0..4 */
    int minute;              /* 0..120, como FUN_08dbd198 */
    int running;             /* quedan ticks en el periodo */
    int active;              /* A_CLK_ACTIVE */
    int period_over;         /* A_CLK_OVER */
    int added_set;           /* el tiempo añadido está fijado */
    int added_min;           /* minutos añadidos, o -1 si aún no */
    int unit;                /* ticks por segundo */
    int dur;                 /* índice de la duración */
    int match_minutes;       /* minutos reales del partido (5 * (dur + 1)) */
    uint32_t start, remain;
} r5_clock_t;

/* Lee el reloj. Devuelve c->valid. */
int r5_clock_read(r5_clock_t *c);
/* Minuto actual (0..120), o -1 si el reloj no es válido. */
int r5_minute(void);

/* Un partido nuevo: borra los estados de los detectores. */
void r5_reset(void);

/* Quien reproduce: juega `root` con `ctx`; devuelve 1 si el guion dijo algo. */
typedef int (*r5_fire_fn)(int root, const p2_ctx *ctx, void *user);
/* Una vez por vblank con el partido en juego (director_frame). Lanza los avisos de tiempo (raíz 78) y el tiempo añadido (raíz 80)
 * con la cadencia del PS2 (una vez cada 10 vblanks), mirando el reloj, la zona del balón y el marcador. `level` y `busy` son
 * los del contexto del guion. */
void r5_frame(unsigned vblank, int level, int busy, r5_fire_fn fire, void *user);

/* ---- los bits de las raíces 78 y 80 (puros, para probarlos) ---- */
void r5_bits_time_warning(p2_ctx *c, int period, int minute, int g0, int g1);
void r5_bits_added_time(p2_ctx *c, int added_min);

/* ---- raíz 67 (FUN_00319010): lo que depende del minuto del gol ---- */
void r5_note_goal(void);       /* se llama al detectar el gol: guarda minuto, periodo y si fue en el descuento */
/* Pone los bits 0..39, 45 y 51 de la raíz 67. `total` = goles de los dos tras el gol; `equalizer` y `reduce1` = situación del marcador. */
void r5_goal_bits(p2_ctx *c, int team, int total, int equalizer, int reduce1);
void r5_goal_bits_at(p2_ctx *c, int team, int total, int equalizer, int reduce1, int minute, int period, int added);

/* ---- raíz 34 (FUN_00336E10): de qué lado salió el tiro ---- */
/* 1 por encima (|z| < 963), 3 o 4 fuera del poste (según el lado del atacante), 0 alto y ancho. `x` fija la portería atacada. */
int r5_miss_side(float x, float z, float height);
/* class: 2 cerca, 3 sin precisión, 4 muy desviado. Pone los bits de lado (17/18/19, 26/27/28, 31/32/33). */
void r5_miss_bits(p2_ctx *c, int cls, int side);

/* ---- raíz 4 (FUN_0031E4E0): periodo del saque. Pone 0 / 20 / 22 / 25 según el periodo real; sin reloj válido deja `second_half`. */
void r5_kickoff_bits(p2_ctx *c, int second_half);

/* ---- raíz 6 (FUN_0031C380): bits 173 y 174 (minuto 45..80) y 175 (un solo gol en el partido) ---- */
void r5_score_line_bits(p2_ctx *c, int total_goals);

#endif
