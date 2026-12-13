/* PES6PORT — Master League development, wired to the game (docs/50).
 *
 * ml_dev.c holds the PS2's curves and the arithmetic; this file is the trigger: it
 * watches the scenes, notes which players take the pitch in a Master League match,
 * gives them the match's training EXP when the match is over and writes the grown
 * stats into the player database (the game builds every sheet from it).
 *
 * It is the port's own mechanic: the PSP build kept no development engine, so there is
 * nothing of the game's to switch on. The sidecar (ml_dev.bin) keeps each player's age,
 * curve, EXP and the stats he had when first seen, so growth is applied once and
 * survives the game reloading its database.
 *
 *   PES6_ML_DEV=0         turn it off (on otherwise)
 *   PES6_ML_DEV_EXP=NNN   training EXP a player earns per match (default 20)
 *   PES6_ML_DEV_LOG=1     one line per match with what grew
 */
#ifndef PES6_ML_DEV_GAME_H
#define PES6_ML_DEV_GAME_H

#include <stdint.h>

/* Load the sidecar and hook the per-vblank task. Call once, after psp_cpu_reset. */
void pes6_ml_dev_init(void);

/* The per-vblank task (registered by the init; public so a test can drive it). */
void pes6_ml_dev_frame(void);

/* The players developed by the last match, for the post-match screen. */
int      pes6_ml_dev_last_count(void);
uint32_t pes6_ml_dev_last_id(int index);

/* The same list with what the screen needs: name (ASCII, as the database has it), age,
 * curve, level, EXP and the stat points this match added. Returns how many were filled. */
#include "ml_dev.h"

typedef struct {
    uint32_t id;
    char     name[20];
    uint8_t  age, curve, pos;                   /* pos: the registered position 0..12 */
    uint8_t  stats[PES6_ML_STATS];              /* his stats now (base + growth) */
    uint8_t  exp[PES6_ML_STATS];                /* each ability's bar, 0..99 */
    uint8_t  rating;                            /* the match's score, in tenths: 60 = 6.0 */
    int16_t  gain;                              /* points won by this match */
} pes6_ml_dev_row;

int pes6_ml_dev_rows(pes6_ml_dev_row *out, int max);

/* Which player of the list the screen has selected (the game's own screen shows one at a
 * time on the right) and moving the selection. */
int  pes6_ml_dev_panel_sel(void);
void pes6_ml_dev_panel_move(int delta);

/* The post-match panel: 1 while it should be drawn, hide() closes it (a button). It shows
 * itself after each match and goes away on its own after 15 s. */
int  pes6_ml_dev_panel(void);
void pes6_ml_dev_panel_hide(void);

#endif
