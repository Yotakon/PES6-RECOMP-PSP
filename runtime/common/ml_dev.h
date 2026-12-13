/* PES6PORT — Master League player development: EXP, growth curves and stats.
 *
 * The PSP build has no player development: the PS2 engine kept it in fantasista.ovl
 * (curves at 0xBC5D40, 6 curves x 30 ages) and masterleague.ovl (training EXP, one point
 * per 100). This module is the port's own store and calculator (docs/50); the screen is
 * the game's "Puntos de experiencia": every ability has its own experience bar and every
 * 100% gives that ability one point.
 *
 * Sidecar: <io root>/ml_dev.bin
 *   "MLD3" u32 count, then per player:
 *   u32 id, u8 age, u8 age0, u8 curve, u8 pad, u8 base[26], u8 pts[26], u8 exp[26]
 */
#ifndef PES6_ML_DEV_H
#define PES6_ML_DEV_H

#include <stdint.h>

#define PES6_ML_STATS   26
#define PES6_ML_CURVES   6      /* the six development curves of PES6 */
#define PES6_ML_AGES    30      /* the table's ages: 15..44 */
#define PES6_ML_AGE_MIN 15
#define PES6_ML_AGE_MAX 44
#define PES6_ML_EXP_MAX 99      /* a bar goes 0..99: at 100 the ability wins a point */
#define PES6_ML_YOUTH_ID0 0x1372u   /* the Master League's own cast: their curve starts at 17 */
#define PES6_ML_YOUTH_ID1 0x1422u

typedef struct {
    uint32_t id;                /* player's database id (pes6_db_player index) */
    uint8_t  age;               /* 15..44, follows the game's own age (DB +0x71) */
    uint8_t  age0;              /* the age when the record was created: the curve's base */
    uint8_t  curve;             /* 0..5, the growth curve */
    uint8_t  base[PES6_ML_STATS];   /* his stats when first seen: growth goes on top */
    uint8_t  pts[PES6_ML_STATS];    /* points won by experience, one per 100% */
    uint8_t  exp[PES6_ML_STATS];    /* the bar of that ability, 0..99 */
} pes6_ml_dev;

/* Load/save the sidecar. An absent file is an empty table, not an error. 0 = ok. */
int  pes6_ml_dev_load(const char *io_root);
int  pes6_ml_dev_save(const char *io_root);

/* The record of a player, or NULL. add() creates it (age/curve clamped; `base` may be
 * NULL) and returns the existing one when the id is already there. */
pes6_ml_dev       *pes6_ml_dev_find(uint32_t id);
const pes6_ml_dev *pes6_ml_dev_get(int index);
int                pes6_ml_dev_count(void);
pes6_ml_dev       *pes6_ml_dev_add(uint32_t id, int age, int curve, const uint8_t *base);

/* Add experience to every ability (0..99 each): 100 fills a bar and gives that ability one
 * point. `amount` may be negative (a bad match takes experience away). The one with a
 * position gives less to the abilities that position does not train — a keeper keeps on the
 * goal, an outfielder gets nothing for the keeper's — which is how the game blocks them.
 * The weights are 0..100 (ml_dev.c: EXP_WEIGHT). */
int pes6_ml_dev_add_exp(pes6_ml_dev *r, int amount);
int pes6_ml_dev_add_exp_pos(pes6_ml_dev *r, int amount, int pos);

/* Cumulative growth for a curve up to an age, in hundredths of a stat point.
 * This is the sum of the per-age entries (the PS2's 0xB471E0), so a negative
 * entry later in life is a decline. */
int pes6_ml_dev_curve_sum(int curve, int age);

/* The points the age curve has added between age0 and age, one per ability. */
int pes6_ml_dev_curve_points(const pes6_ml_dev *r);

/* base + the curve since age0 + the points won, clamped to 1..99 (the PS2's 0xB46FA0). */
void pes6_ml_dev_target(const pes6_ml_dev *r, uint8_t out[PES6_ML_STATS]);

/* The points won by experience (summed over the abilities), for the log. */
int pes6_ml_dev_growth(const pes6_ml_dev *r);

/* The PS2 curve table, for tools and the screen (6 x 30 int16). */
const int16_t *pes6_ml_dev_curve(int curve);

#endif
