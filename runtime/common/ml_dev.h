/* PES6PORT — Master League player development: EXP, growth curves and stats.
 *
 * The PSP build has no player development: the PS2 engine kept it in fantasista.ovl
 * (curves at 0xBC5D40, 6 curves x 30 ages) and masterleague.ovl (training EXP at
 * [record+0x10], capped 650; level = EXP/100, 0..5). This module is the port's own
 * store and calculator; the caller supplies the player's id, age and curve, and the
 * stats to grow. See docs/37 §8 and the PS2 analysis in AGENTS/docs.
 *
 * Sidecar: <io root>/ml_dev.bin
 *   "MLD1" u32 count, then count x { u32 id, u8 age, u8 curve, u16 exp }
 */
#ifndef PES6_ML_DEV_H
#define PES6_ML_DEV_H

#include <stdint.h>

#define PES6_ML_STATS   26
#define PES6_ML_CURVES   6      /* the six development curves of PES6 */
#define PES6_ML_AGES    30      /* the table's ages: 15..44 */
#define PES6_ML_AGE_MIN 15
#define PES6_ML_AGE_MAX 44
#define PES6_ML_EXP_MAX 650     /* masterleague.ovl: training EXP capped at 650 */
#define PES6_ML_LEVELS   6      /* level 0..5, every 100 EXP */

typedef struct {
    uint32_t id;                /* player's database id (the ML squad id) */
    uint8_t  age;               /* 15..44 */
    uint8_t  curve;             /* 0..5, the growth curve */
    uint16_t exp;               /* training EXP, 0..650 */
} pes6_ml_dev;

/* Load/save the sidecar. An absent file is an empty table, not an error. 0 = ok. */
int  pes6_ml_dev_load(const char *io_root);
int  pes6_ml_dev_save(const char *io_root);

/* The record of a player, or NULL. add() creates it (age/curve clamped). */
pes6_ml_dev       *pes6_ml_dev_find(uint32_t id);
const pes6_ml_dev *pes6_ml_dev_get(int index);
int                pes6_ml_dev_count(void);
pes6_ml_dev       *pes6_ml_dev_add(uint32_t id, int age, int curve);

/* Level from EXP: 0..5, one level every 100 points (the PS2's 0xB23B90). */
int pes6_ml_dev_level(uint16_t exp);

/* Add training EXP (clamped to 0..650). 0 = ok. */
int pes6_ml_dev_add_exp(uint32_t id, int amount);

/* Cumulative growth for a curve up to an age, in hundredths of a stat point.
 * This is the sum of the per-age entries (the PS2's 0xB471E0), so a negative
 * entry later in life is a decline. */
int pes6_ml_dev_curve_sum(int curve, int age);

/* The growth this record applies now: the curve sum plus the training level,
 * in hundredths of a stat point. */
int pes6_ml_dev_growth(const pes6_ml_dev *r);

/* Apply the growth to a copy of 26 stats: stat + growth/100, clamped to 1..99
 * (the PS2's 0xB46FA0). `stats` is not changed if it is NULL. */
void pes6_ml_dev_apply(const pes6_ml_dev *r, uint8_t stats[PES6_ML_STATS]);

/* The PS2 curve table, for tools and the screen (6 x 30 int16). */
const int16_t *pes6_ml_dev_curve(int curve);

#endif
