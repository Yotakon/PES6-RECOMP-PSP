/* PES6PORT — the Master League drawer (docs/50): at the hub, a tab that slides open with the last
 * match's growth, the squad's curves and the players on the market with theirs.
 *
 * ml_drawer.c is state, input and drawing (no game memory, so a test can drive it);
 * ml_drawer_game.c fills the list from the game and knows when the hub is on screen. */
#ifndef PES6_ML_DRAWER_H
#define PES6_ML_DRAWER_H

#include <stdint.h>

#include "overlay_ui.h"                /* ml_dev_ui */
#include "ml_dev_game.h"                /* pes6_ml_dev_row, training API */

#define MD_MAX 5200
#define MD_NO_TEAM 0xFFFFu
#define MD_NO_LEAGUE 255

typedef struct {
    uint16_t id, team;          /* team: the game's team table index, MD_NO_TEAM = free */
    uint8_t  nat, league;       /* country numbers: his, and his club's */
    uint8_t  age, curve, pos, mine, played;
    uint8_t  rating;            /* last match */
    uint8_t  cat, fatigue;      /* PS2 training category 0..11 and fatigue 0..99 */
    int16_t  gain, growth;      /* points: last match, and in all */
    char     name[56];          /* UTF-8, up to 16 letters */
} md_player;

/* What the host knows and the drawer asks for. */
typedef struct {
    const md_player *players;
    int n;
    const int16_t *(*curve)(int curve);     /* 30 entries, ages 17..46; NULL without the curves */
    const char *(*team_name)(int team);
    int (*history)(int id, const int16_t **points);     /* what really happened, week by week; may be NULL */
    /* Off-season training (weeks 37..44); all may be NULL in tests. */
    int  (*train_available)(void);
    int  (*train_used)(void);
    int  (*train_apply)(int action);            /* PES6_ML_TRAIN_ACT_*; 1 if applied */
    int  (*train_set_cat)(int id, int category);/* 1 if saved */
    void (*train_refresh)(void);                /* update players' cat/fatigue in place */
} md_data;

enum { MD_TAB_RESULTS, MD_TAB_CURVE, MD_TAB_MARKET, MD_TAB_TRAIN, MD_TABS };
enum { MD_F_REGION, MD_F_NATION, MD_F_LEAGUE, MD_F_CLUB, MD_FILTERS };
#define MD_ALL (-1)

void pes6_md_open(const md_data *d);       /* on the last match's results */
void pes6_md_show(int tab);
void pes6_md_close(void);
int  pes6_md_is_open(void);
/* `pressed`: PSP button bits that went down now. */
void pes6_md_input(uint32_t pressed);
void pes6_md_tap(float x, float y, int w, int h);
void pes6_md_draw(const ml_dev_ui *ui);
/* The two closed tabs at the foot of the hub: SELECT opens the results, L + SELECT the growth.
 * A tap gives 1 or 2 (tab + 1), 0 outside. */
void pes6_md_draw_handle(const ml_dev_ui *ui);
int  pes6_md_handle_hit(float x, float y, int w, int h);

/* For tests. */
int  pes6_md_rows(void);
int  pes6_md_row(int i);                    /* index into md_data.players */
void pes6_md_set_filter(int filter, int value);

/* The game side (ml_drawer_game.c). */
int  pes6_md_hub(void);                     /* the Master League hub is on screen */
void pes6_md_watch(void);                   /* each vblank: hooks the hub's detection */
void pes6_md_open_game(int tab);

#endif
