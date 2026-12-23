/* PES6PORT — match rules written in C on top of the game's own (docs/25 §3). */
#ifndef PES6_RULES_H
#define PES6_RULES_H

#include <stdio.h>
#include <stdint.h>

/* Turn on the rules named in <io_root>/rules.txt (one per line) and in PES6_RULES
 * ("no_offside,no_fouls"). Call before the game runs any code. */
void pes6_rules_init(const char *io_root);
void pes6_rules_report(FILE *out);
/* Gameplay selector (settings.h): PS2/PSP controls, native C. */
void pes6_gameplay_apply(int controls);

/* The match camera's distance to what it looks at, as a factor of the game's own (1 = as the
 * game has it; 1.3 sits it farther back, as the PS2 camera mods do). Only in a match. */
void pes6_camera_set_distance(float k);
/* Camera mode (the game's own camera type, docs/53): -1 off, 0 the PS2 view with the game's own camera option, 1 Corta, 2 Intermedia, 3 Larga (the PSP default), 4 Amplia, 5.. the game's extras. */
void pes6_camera_set_mode(int mode);
/* High LOD (Calidad alta): the game always loads the most detailed models and textures; the same
 * five pointers PES-PSP's patch_pes6_high_lod.py changes in the EBOOT, here in guest memory. */
void pes6_high_lod(int on);

/* The match at 60 Hz (always; PES6_SIM60=0 turns it off to compare): the game's own 60 fps
 * values every vblank (docs/18 §5b). The wish is for the whole run; 0 does nothing. */
void pes6_match_rate_60(int on);
void pes6_match_ps2_bar(int on);      /* 1: at 60 Hz the PS2's power per step (docs/42 §6) */
int pes6_match_wants_60(void);        /* the wish */
/* 0: the WIRELESS opponent plays at 30, so the next match is at 30 too (net.c, docs/15 §18). */
void pes6_match_rate_allow_60(int allow);
/* What the 60 Hz rules carry from step to step outside the game's RAM (shot power left over, R
 * presses): a rollback snapshot must save (set 0) and put it back (set 1) with the RAM, or the
 * re-simulation parts from the match (docs/27 §12). Returns its size; buf NULL just asks. */
size_t pes6_rules_state(void *buf, int set);
extern int pes6_match_at_60;          /* the rate of the match being played or the next one: 1 = 60 Hz.
                                       * It changes only while no match is loaded. */

/* The PS2 pad (docs/54). With a gamepad that has a right stick the game gets a PS2 report: real L2 / R2 / L3 / R3 and
 * the right stick, and its three analog stick Types read the sticks as on PS2 (the left moves, the right makes the
 * second vector: manual passes, Marseille roulette, lift ball). Without one nothing changes. Set by input.c each pad read. */
extern int pes6_ps2pad_on;
extern uint32_t pes6_ps2pad_right;      /* rx | ry << 8, 0x80 centred */
extern uint32_t pes6_ps2pad_left;       /* lx | ly << 8, the same */
extern uint32_t pes6_ps2pad_buttons;    /* PES6_PAD_L2 | R2 | L3 | R3 held at this read */

#endif
