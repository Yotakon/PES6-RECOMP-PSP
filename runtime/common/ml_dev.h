/* PES6PORT — Master League player development, with the rules of PES6 on PS2 (docs/50).
 *
 * PS2's masterleague.ovl keeps, for every player of the user's squad, what each ability has
 * earned in hundredths of a point, and on top of it applies the age curve of that player
 * (256 curves, one int16 per age from 17). This module is that store and arithmetic.
 *
 * Persistence: the development records, weekly history and last match's rows travel inside
 * the Master League DATA.BIN (0xC3C00 bytes) as a zlib-compressed footer ("MLD7", trailer at
 * the end), so every saved career keeps its own growth and curve. The old root sidecars
 * <io root>/ml_dev.bin ("MLD6") and <io root>/ml_hist.bin ("MLH1") are only read once to
 * migrate and then removed; they are never written again.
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
#define PES6_ML_KEEPING 25      /* goalkeeping ability (training adds it to all, as PS2 does) */
#define PES6_ML_TRAIN_CATS 12   /* PS2 0xB7D4E0: 12 training categories (0 = Descanso) */
#define PES6_ML_TRAIN_REST 0
#define PES6_ML_FATIGUE_MAX 99  /* PS2 card byte +2, 0..99 */
#define PES6_ML_FATIGUE_STEP 25 /* PS2 B68E70/B69030: +0x19 per training session */
#define PES6_ML_INJURY_MIN_FATIGUE 61 /* PS2 B68940: fatigue >= 0x3D */
#define PES6_ML_INJURY_SHORT_DAYS 10 /* B68940: 10 days */
#define PES6_ML_INJURY_LONG_DAYS 15 /* B68940: '\x0f' */
#define PES6_ML_INJURY_LAST_WEEK 44 /* B68940: 0x229B70() < 0x2C */

typedef struct {
    uint32_t id;                /* player's database id (pes6_db_player index) */
    uint8_t  age;               /* 15..46, follows the game's own age (DB +0x71) */
    uint8_t  curve;             /* 0..255, the growth curve */
    uint8_t  base[PES6_ML_STATS];   /* his stats on the disc: growth goes on top */
    int16_t  acc[PES6_ML_STATS];    /* the user's squad: hundredths earned per ability */
    uint8_t  joined;                /* 1 while he is in the user's squad */
    uint8_t  join[PES6_ML_STATS];   /* his abilities the day he joined it */
    uint8_t  cat;                   /* training category 0..11 (PS2 card byte 0 high nibble) */
    uint8_t  fatigue;               /* training fatigue 0..99 (PS2 card byte +2) */
    uint8_t  rest;                  /* PS2 card byte +3 bits 5..7 (rest/recovery stage 0..7) */
} pes6_ml_dev;

/* The players developed by the last match, for the post-match screen and the Results tab. */
#define PES6_ML_LAST_MAX 64
typedef struct {
    uint32_t id;
    char     name[20];
    uint8_t  age, curve, pos;                   /* pos: registered position 0..12 */
    uint8_t  stats[PES6_ML_STATS];              /* his stats now (base + growth) */
    uint8_t  exp[PES6_ML_STATS];                /* each ability's bar, 0..99 */
    uint8_t  rating;                            /* the match's score, in tenths: 60 = 6.0 */
    int16_t  gain;                              /* points won by this match */
} pes6_ml_dev_row;

/* Load curves and any legacy sidecar (for migration); save into the current Master League
 * DATA.BIN (footer "MLD7") so every save keeps its own development, curve and results.
 * An absent file is an empty table, not an error. 0 = ok. */
int  pes6_ml_dev_load(const char *io_root);
int  pes6_ml_dev_save(const char *io_root);
/* HLE savedata observer (kind 0 load, 1 save, 2 delete): reads/attaches the footer in the
 * Master League DATA.BIN (0xC3C00 bytes) and migrates/removes old root sidecars. */
void pes6_ml_dev_on_savedata(int kind, const char *path, uint32_t result);
/* The last match's rows, persisted with the career. */
void pes6_ml_last_set(const pes6_ml_dev_row *rows, int n);
int  pes6_ml_last_get(pes6_ml_dev_row *out, int max);
void pes6_ml_last_clear(void);

/* The last league week that was applied (0 = none), kept in the ML save footer. */
int  pes6_ml_dev_last_week(void);
void pes6_ml_dev_set_week(int week);

/* The league week whose off-season training session was applied (0 = none), in the footer. */
int  pes6_ml_dev_train_week(void);
void pes6_ml_dev_set_train_week(int week);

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

/* One match of a player of the user's squad (0xAF5910): on PS2 states 0x1C/0x20 also adds a
 * 44th of the positive curve (doubled in week 1), then 10 hundredths per ability, one more for
 * being among his three best, one for a win and 1..3 for a rating of 60/65/70, a quarter above
 * 94. rating 0 = no rating, no bonus. */
void pes6_ml_dev_match(pes6_ml_dev *r, int keeper, int rating, int won, int week);

/* One league week of a player of the user's squad (0xAF3C70): a 44th of his curve. */
void pes6_ml_dev_week(pes6_ml_dev *r, int keeper, int week);

/* A retired player back at 17 (PS2 0xAF1F50): his new base at 17 is derived from the old
 * base, curve and age he had; the accumulator starts again at zero. */
int  pes6_ml_dev_reborn_stat(const pes6_ml_dev *r, int stat, int keeper);
void pes6_ml_dev_reborn(pes6_ml_dev *r, int keeper);

/* Off-season rest/training (PS2 0xAF46E0): +2 hundredths in each of the 23 developing
 * abilities (all except agility/aggression/mentality, as the PS2 loop does). */
void pes6_ml_dev_rest(pes6_ml_dev *r, int keeper);

/* Training categories (PS2 0xB7D4E0): bit s (0..25, PES6_ML_STATS order) is set when the
 * category trains ability s. Category 0 (Descanso) has no abilities. */
uint32_t pes6_ml_dev_train_mask(int category);

/* PS2 0xAF4440: +8 hundredths in each ability of the player's category (r->cat), if active
 * and category != Descanso. Caller checks the condition class/eligibility. */
void pes6_ml_dev_train_adjust(pes6_ml_dev *r, int keeper, int active);

/* PS2 B69EC0/B68E70 (0x29 Auto Training) and B6A090/B69030 (0x2C Adjust Training, after
 * the category is written): active players add +8 (adjust, via r->cat) or +2 (auto) and
 * accumulate +25 fatigue; inactive players or Rest take the rest recovery (0x94CFE0).
 * team_flag is 0x225B20(team) (PSP 0x8897AA8: team block byte +2 in 1..32) and phase is
 * 0x93DAA0() (PSP 0x8D5A5E0: 3, or when mode 0x8A2F415 == 4 the 3 bits 5..3 of root+0x4795). */
void pes6_ml_dev_train_auto(pes6_ml_dev *r, int keeper, int active, int team_flag, int phase);
void pes6_ml_dev_train_adjust_menu(pes6_ml_dev *r, int keeper, int active, int team_flag, int phase);

/* PS2 0x2B Full Rest (B69CF0/B68D70): sets rest stage 7 and rests every player. */
void pes6_ml_dev_train_full_rest(pes6_ml_dev *r, int team_flag, int phase);

/* Fatigue helpers (100-scale): add capped at 99; rest recovery of 0x94CFE0 with its real
 * variants (team_flag/phase and rest stage 1/2/3), and the default team_flag=1, phase=3. */
void pes6_ml_dev_fatigue_add(pes6_ml_dev *r, int amount);
void pes6_ml_dev_fatigue_rest_variant(pes6_ml_dev *r, int team_flag, int phase);
void pes6_ml_dev_fatigue_rest(pes6_ml_dev *r);

/* PSP 0x8820554 rand_below(n): xorshift over *state and float scaling; state is the
 * game's global 0x089B00F4 when syncing the PSP ficha. */
uint32_t pes6_ml_dev_psp_rng(uint32_t *state, uint32_t n);
/* PS2 0x94D930 / PSP 0x8D69A68: condition percentage 60..100 derived from fatigue
 * (card +2) into card +1. enabled is the result of 0x227DA0/0x8899930 being non-zero;
 * when zero it is 100. Uses psp_rng on *state when enabled. */
int  pes6_ml_dev_cond_pct(int fatigue, int enabled, uint32_t *psp_state);

/* PS2 0x94B400 / 0x277360 and PSP 0x08D676B8: condition class 0, 1 or 2 from the
 * three bytes of a condition record (+4 factor index, +5 row, +6 column). Byte +6 == 2
 * is class 0 directly; otherwise class 0 when factor*table == 0, 1 when < 0x15 and 2
 * when >= 0x15. */
int  pes6_ml_dev_cond_class(unsigned c0, unsigned c1, unsigned c2);

/* PS2 0x151EA0 PRNG (xorshift): uniform 0..n-1; seed() restarts it for tests. */
void pes6_ml_dev_rng_seed(uint32_t seed);
uint32_t pes6_ml_dev_rng(uint32_t n);

/* PS2 B68940 injury roll: fatigue >= 61, class 0, no condition record yet and a
 * non-Descanso category are checked by the caller; db_bits is bits 6-7 of the player's
 * DB byte +0x50 (PS2 0x970870 +0x1C). week is 0x229B70() (1..45). Returns 0, 10 or 15
 * days and consumes the same rand(100) draws as B68940. */
int  pes6_ml_dev_injury_days(int fatigue, int db_bits, int week);

/* Forget the current career (a new/other Master League save, not a season change). */
void pes6_ml_dev_reset(void);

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

/* squad() in a career in play, with PS2's arithmetic on the accumulator of those who are not
 * the user's (*other). `live` is his abilities as he arrives. Joining (0xAF6B00): each ability
 * takes what he is over the disc, plus *other's hundredths. Leaving (0xAF6680): *other gains
 * the average of what he grew while there (22 abilities, 23 for a goalkeeper). */
void pes6_ml_dev_transfer(pes6_ml_dev *r, int keeper, int in_squad, int *other,
                          const uint8_t live[PES6_ML_STATS]);

/* What really happened to him: points gained over the disc's abilities, one sample per league
 * week played, the last PES6_ML_HIST of them. Kept in the Master League DATA.BIN footer. */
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
