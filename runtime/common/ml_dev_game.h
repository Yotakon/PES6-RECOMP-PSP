/* PES6PORT — Master League development, wired to the game (docs/50).
 *
 * ml_dev.c holds the PS2's rules; this file is the trigger: it watches the scenes, notes
 * who takes the pitch in a Master League match and, when it is over, develops those of the
 * user's squad. The growth is written into the player database while in the Master League
 * and taken out again on leaving for the main menu.
 *
 *   PES6_ML_DEV=0         turn it off (on otherwise)
 *   PES6_ML_DEV_LOG=1     one line per player with what grew
 */
#ifndef PES6_ML_DEV_GAME_H
#define PES6_ML_DEV_GAME_H

#include <stdint.h>

/* Load the sidecar and hook the per-vblank task. Call once, after psp_cpu_reset. */
void pes6_ml_dev_init(void);

/* The per-vblank task (registered by the init; public so a test can drive it). */
void pes6_ml_dev_frame(void);

/* Off-season training (PS2 states 0x29/0x2A/0x2C/0x2B, docs/50). Available in the
 * end-of-season negotiation weeks (37..44), one session per week. */
enum { PES6_ML_TRAIN_ACT_AUTO = 0, PES6_ML_TRAIN_ACT_ADJUST = 1, PES6_ML_TRAIN_ACT_FULL_REST = 2 };
int  pes6_ml_dev_train_available(void);
int  pes6_ml_dev_train_used(void);
/* Apply the chosen session to the user's squad; returns 1 when it was applied and saved,
 * 0 outside the negotiation weeks, if this week was already used, or on bad input. */
int  pes6_ml_dev_train_action(int action);
/* Change one of the user's players' training category (0..11) during the period; persists
 * in the MLD7 footer. Returns 1 when saved, 0 if not allowed. */
int  pes6_ml_dev_train_set_category(uint32_t id, int category);

/* The players developed by the last match, for the post-match screen. */
int      pes6_ml_dev_last_count(void);
uint32_t pes6_ml_dev_last_id(int index);

/* The same list with what the screen needs: name (ASCII, as the database has it), age,
 * curve, EXP and the stat points this match added. Returns how many were filled. */
#include "ml_dev.h"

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
