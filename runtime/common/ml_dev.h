/* PES6PORT — Master League player development, with the rules of PES6 on PS2 (docs/50).
 *
 * PS2's masterleague.ovl keeps, for every player of the user's squad, what each ability has
 * earned in hundredths of a point, and on top of it applies the age curve of that player
 * (256 curves, one int16 per age from 17). This module is that store and arithmetic.
 *
 * Sidecar: <io root>/ml_dev.bin
 *   "MLD6" u32 count, u32 week, then per player:
 *   u32 id, u8 age, u8 curve, u8 joined, u8 pad, u8 base[26], s16 acc[26], u8 join[26]
 * Curves (the user's own disc, not in the repo): <io root>/ml_curves.bin, 256 x 30 int16
 *   (tools/ps2_ml_curves.py --export). Without it only the first six are available.
 */
#ifndef PES6_ML_DEV_H
#define PES6_ML_DEV_H

#include <stdint.h>

#define PES6_ML_STATS   26
#define PES6_ML_CURVES 256      /* PES6 PS2 has 256 development curves */
#define PES6_ML_AGES    30      /* a curve's entries: ages 17..46 */
#define PES6_ML_AGE_MIN 15
#define PES6_ML_AGE_MAX 46
#define PES6_ML_CURVE_AGE 17    /* the age of a curve's first entry */
#define PES6_ML_LIMIT 9900      /* hundredths: 99.00 */
#define PES6_ML_KEEPING 25      /* the goalkeeping ability: only a keeper develops it */

typedef struct {
    uint32_t id;                /* player's database id (pes6_db_player index) */
    uint8_t  age;               /* 15..46, follows the game's own age (DB +0x71) */
    uint8_t  curve;             /* 0..255, the growth curve */
    uint8_t  base[PES6_ML_STATS];   /* his stats on the disc: growth goes on top */
    int16_t  acc[PES6_ML_STATS];    /* the user's squad: hundredths earned per ability */
    uint8_t  joined;                /* 1 while he is in the user's squad */
    uint8_t  join[PES6_ML_STATS];   /* his abilities the day he joined it */
    uint8_t  own;               /* he has been in the user's squad: `acc` is his from then on */
} pes6_ml_dev;

/* Load/save the sidecar. An absent file is an empty table, not an error. 0 = ok. */
int  pes6_ml_dev_load(const char *io_root);
int  pes6_ml_dev_save(const char *io_root);

/* The last league week that was applied (0 = none), kept in the sidecar. */
int  pes6_ml_dev_last_week(void);
void pes6_ml_dev_set_week(int week);

/* The record of a player, or NULL. add() creates it (age/curve clamped; `base` may be
 * NULL) and returns the existing one when the id is already there. */
pes6_ml_dev       *pes6_ml_dev_find(uint32_t id);
const pes6_ml_dev *pes6_ml_dev_get(int index);
int                pes6_ml_dev_count(void);
pes6_ml_dev       *pes6_ml_dev_add(uint32_t id, int age, int curve, const uint8_t *base);

/* Whether an ability develops: PS2 has 23, all but agility (7), aggression (23) and
 * mentality (24). */
int pes6_ml_dev_develops(int stat);

/* The age curve's value for one ability, hundredths per year (PS2 0xAF4A60): the technical
 * abilities lose a quarter of a decline. */
int pes6_ml_dev_curve_at(int curve, int age, int stat);

/* One match of a player of the user's squad (0xAF5910): 10 hundredths per ability, one more
 * for being among his three best, one for a win and 1..3 for a rating of 60/65/70, a
 * quarter of that bonus above 94. rating 0 = no rating, no bonus. */
void pes6_ml_dev_match(pes6_ml_dev *r, int keeper, int rating, int won);

/* One league week of a player of the user's squad (0xAF3C70): a 44th of his curve. */
void pes6_ml_dev_week(pes6_ml_dev *r, int keeper, int week);

/* One week of a player of a computer team (0xAF3C70), one accumulator for all abilities. */
int pes6_ml_other_week(int acc, int curve, int age, int week, int reborn);

/* Weeks 15 and 36, a player with no team (0xAF3840). */
int pes6_ml_free_half(int acc, int curve, int age, int reborn);

/* His abilities now: the user's squad (0xAF4C90, per-ability accumulators)... */
void pes6_ml_dev_target(const pes6_ml_dev *r, uint8_t out[PES6_ML_STATS]);
/* ...and everyone else (the same function, one accumulator plus his years and the week). */
void pes6_ml_other_target(const pes6_ml_dev *r, int acc, int years, int week, int keeper,
                          uint8_t out[PES6_ML_STATS]);

/* Entering the user's squad takes note of his abilities (the "Joined" column of PS2's
 * development sheet); leaving it forgets them. */
void pes6_ml_dev_squad(pes6_ml_dev *r, int in_squad);

/* squad() in a career in play. The first time he joins, every ability starts from the one
 * accumulator he had elsewhere (`other`). Selling him changes nothing: he keeps each ability
 * as he left, and goes on at a computer team's pace (away_week). */
void pes6_ml_dev_transfer(pes6_ml_dev *r, int keeper, int in_squad, int other);

/* One week of a player who was the user's and no longer is: a 44th of his curve, with a club,
 * whether he plays or not; without one, half a season at weeks 15 and 36. */
void pes6_ml_dev_away_week(pes6_ml_dev *r, int keeper, int week, int free_agent);

/* What really happened to him: points gained over the disc's abilities, one sample per league
 * week played, the last PES6_ML_HIST of them. Kept in <io root>/ml_hist.bin. */
#define PES6_ML_HIST 90         /* two seasons */
void pes6_ml_hist_push(uint32_t id, int points);
int  pes6_ml_hist(uint32_t id, const int16_t **out);    /* how many, oldest first */
void pes6_ml_hist_clear(void);                          /* another career was loaded */

/* Progress towards the next point of an ability, 0..99: PS2's "EXP %". */
int pes6_ml_dev_exp(const pes6_ml_dev *r, int stat);

/* Hundredths earned summed over the abilities, in points, for the screen and the log. */
int pes6_ml_dev_growth(const pes6_ml_dev *r);

/* A curve's 30 entries. */
const int16_t *pes6_ml_dev_curve(int curve);

/* 1 once ml_curves.bin has been loaded: the player's own curve can be used. */
int pes6_ml_dev_full_curves(void);

#endif
