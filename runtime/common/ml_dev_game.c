/* PES6PORT — Master League development, wired to the game (see ml_dev_game.h, docs/50). */
#include "ml_dev_game.h"
#include "ml_dev.h"
#include "pes6_game.h"

#include <psprecomp/hle.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PLAYED 64           /* ids remembered from a match (22 players + subs) */
#define MIN_MATCH_FRAMES 900    /* a match must last 15 s: quitting at once grows nothing */
#define MAX_DB_ID 6000          /* the database's ids end near 4780 (docs/21 §2b-bis) */

static int g_on = -1;           /* PES6_ML_DEV, decided on the first frame */
static int g_log;               /* PES6_ML_DEV_LOG */
static int g_exp = 20;          /* PES6_ML_DEV_EXP */

static int      g_collecting;   /* a Master League match started and has not ended */
static uint32_t g_frames;       /* vblanks spent in the match */
static uint32_t g_scene;        /* last frame's scene */
static uint32_t g_played[MAX_PLAYED];
static int      g_nplayed;
static uint32_t g_last[MAX_PLAYED];   /* the last match's players, for the screen */
static int      g_last_n;
static pes6_ml_dev_row g_rows[MAX_PLAYED];
static int      g_rows_n;
static int      g_panel, g_panel_frames;   /* the post-match panel, and vblanks it has been up */
static int      g_sel;                     /* the player the right panel shows */
static uint8_t  g_team[MAX_PLAYED];         /* each played player's side (0/1) */
static uint8_t  g_goals[MAX_PLAYED];        /* goals he scored in the match */
static uint8_t  g_goals_team[2];            /* the score, as the match went */
static int      g_goal_was;                 /* goal_flag last frame */

static void read_env(void) {
    const char *e = getenv("PES6_ML_DEV");
    g_on = !(e && *e && *e == '0');
    e = getenv("PES6_ML_DEV_LOG");
    g_log = e && *e && *e != '0';
    e = getenv("PES6_ML_DEV_EXP");
    if (e && *e) {
        int n = atoi(e);
        if (n >= 0 && n <= PES6_ML_EXP_MAX) g_exp = n;
    }
}

/* The curve the port gives a player, from his registered position (DB +0x35 bits 4-7:
 * 0 GK, 2 SW, 3 CB, 4 SB, 5 DMF, 6 WB, 7 CMF, 8 SMF, 9 AMF, 10 WF, 11 SS, 12 CF).
 * The PS2 reads the curve from the fantasista record's +0x22, which the PSP database
 * does not carry, so this mapping is the port's own: keepers and defenders the steady
 * curves, midfielders the early one, forwards the late bloomers. The sidecar's curve can
 * be edited to change one player. */
static int curve_for(const pes6_db_player *p) {
    switch (p->position >> 4) {
    case 0:            return 0;    /* GK */
    case 2: case 3:    return 3;    /* SW, CB */
    case 4: case 6:    return 2;    /* SB, WB */
    case 5: case 7:    return 3;    /* DMF, CMF */
    case 8: case 9:    return 1;    /* SMF, AMF */
    default:           return 5;    /* WF, SS, CF */
    }
}

static int db_age(const pes6_db_player *p) { return (p->age >> 1) + PES6_ML_AGE_MIN; }

/* The record of a player, created the first time he is developed with the stats he has
 * now (7 low bits each) as the base. NULL when the database has no such player. */
static pes6_ml_dev *record_for(pes6_db_player *p, uint32_t id) {
    pes6_ml_dev *r = pes6_ml_dev_find(id);
    if (r) return r;
    uint8_t base[PES6_ML_STATS];
    for (int i = 0; i < PES6_ML_STATS; i++) base[i] = p->attr[i] & 0x7F;
    return pes6_ml_dev_add(id, db_age(p), curve_for(p), base);
}

/* base + growth into the live database, keeping each byte's high bit (the game's mark). */
static void write_stats(pes6_ml_dev *r, pes6_db_player *p) {
    uint8_t out[PES6_ML_STATS];
    pes6_ml_dev_target(r, out);
    for (int i = 0; i < PES6_ML_STATS; i++)
        p->attr[i] = (uint8_t)((p->attr[i] & 0x80) | (out[i] & 0x7F));
}

/* His age follows the game's: when the season turns, the database has the new one. */
static void refresh(pes6_ml_dev *r, pes6_db_player *p) {
    const int age = db_age(p);
    if (age >= PES6_ML_AGE_MIN && age <= PES6_ML_AGE_MAX) r->age = (uint8_t)age;
    write_stats(r, p);
}

static void refresh_all(void) {
    for (int i = 0; i < pes6_ml_dev_count(); i++) {
        const pes6_ml_dev *r = pes6_ml_dev_get(i);
        pes6_db_player *p = r && r->id < MAX_DB_ID ? pes6_db_player_at(r->id) : NULL;
        if (p) refresh(pes6_ml_dev_find(r->id), p);
    }
}

/* A goal: the scorer is whoever touched the ball last for the team that scored (the game
 * keeps both). Counted once, on the flag's rising edge. */
static void sample_goal(void) {
    const int flag = pes6_goal_flag();
    if (flag && !g_goal_was) {
        const int team = pes6_goal_team() & 1;
        if (g_goals_team[team] < 250) g_goals_team[team]++;
        const int who = pes6_last_touch();
        if (who > 0 && who < PES6_CHARAS) {
            const pes6_sheet *s = pes6_chara_sheet(pes6_chara_at(who));
            const uint32_t id = s ? s->db_id : 0;
            for (int i = 0; i < g_nplayed; i++)
                if (g_played[i] == id && g_goals[i] < 250) { g_goals[i]++; break; }
        }
    }
    g_goal_was = flag;
}

/* The 22 on the pitch, from the match sheets (the chara records point at them). */
static void sample_played(void) {
    for (int i = 1; i < PES6_CHARAS; i++) {
        const pes6_sheet *s = pes6_chara_sheet(pes6_chara_at(i));
        const uint32_t id = s ? s->db_id : 0;
        if (!id || id >= MAX_DB_ID) continue;
        int seen = 0;
        for (int k = 0; k < g_nplayed; k++) if (g_played[k] == id) { seen = 1; break; }
        if (!seen && g_nplayed < MAX_PLAYED) {
            const pes6_chara *c = pes6_chara_at(i);
            g_team[g_nplayed] = (uint8_t)(c ? (c->team & 1) : 0);
            g_goals[g_nplayed] = 0;
            g_played[g_nplayed++] = id;
        }
    }
}

/* The match is over and the Master League is back: the training EXP and the growth of
 * everyone who played, once every player record is refreshed with the new age. */
static void after_match(void) {
    g_last_n = g_rows_n = 0;
    g_panel = 0;
    if (g_frames < MIN_MATCH_FRAMES) return;
    for (int i = 0; i < g_nplayed; i++) {
        const uint32_t id = g_played[i];
        pes6_db_player *p = pes6_db_player_at(id);
        if (!p) continue;
        pes6_ml_dev *r = record_for(p, id);
        if (!r) continue;
        const int before = pes6_ml_dev_growth(r);
        pes6_ml_dev_add_exp_pos(r, g_exp, (int)(p->position >> 4));
        refresh(r, p);
        if (g_last_n < MAX_PLAYED) g_last[g_last_n++] = id;
        if (g_rows_n < MAX_PLAYED) {
            pes6_ml_dev_row *row = &g_rows[g_rows_n++];
            memset(row, 0, sizeof *row);
            row->id = id;
            int k = 0;
            for (; k < 19 && p->name[k]; k++) {
                const uint16_t ch = p->name[k];
                row->name[k] = (ch >= 32 && ch < 127) ? (char)ch : '?';
            }
            row->name[k] = 0;
            row->age = r->age; row->curve = r->curve; row->pos = (uint8_t)(p->position >> 4);
            {
                /* 6.0 to start; a goal is +0.5, and the result of his side +-0.5. */
                int tenths = 60 + 5 * (int)g_goals[i];
                const int mine = g_team[i] & 1, theirs = mine ^ 1;
                if (g_goals_team[mine] > g_goals_team[theirs]) tenths += 5;
                else if (g_goals_team[mine] < g_goals_team[theirs]) tenths -= 5;
                if (tenths < 0) tenths = 0;
                if (tenths > 100) tenths = 100;
                row->rating = (uint8_t)tenths;
            }
            pes6_ml_dev_target(r, row->stats);
            memcpy(row->exp, r->exp, PES6_ML_STATS);
            row->gain = (int16_t)(pes6_ml_dev_growth(r) - before);
        }
        if (g_log) {
            char name[48] = "?";
            for (int k = 0; k < 15 && p->name[k]; k++) name[k] = (char)p->name[k];
            name[15] = 0;
            fprintf(stderr, "[ml_dev] %u %s age %u curve %u pts %d: +%d -> +%d\n",
                    id, name, (unsigned)r->age, (unsigned)r->curve, pes6_ml_dev_growth(r),
                    before, pes6_ml_dev_growth(r));
        }
    }
    if (g_nplayed) {
        g_panel = g_rows_n > 0;
        g_panel_frames = 0;
        g_sel = 0;
        pes6_ml_dev_save(psp_io_root());
        if (g_log) fprintf(stderr, "[ml_dev] %d players after %u frames\n", g_nplayed, g_frames);
    }
}

void pes6_ml_dev_frame(void) {
    if (g_on < 0) read_env();
    if (!g_on) return;
    const uint32_t scene = pes6_scene();
    if (scene == PES6_SCENE_MATCH) {
        if (!g_collecting) {
            g_collecting = 1; g_frames = 0; g_nplayed = 0;
            g_goals_team[0] = g_goals_team[1] = 0;
            g_goal_was = 0;
        }
        g_frames++;
        sample_played();
        sample_goal();
    } else if (g_collecting && scene == PES6_SCENE_ML) {
        g_collecting = 0;
        after_match();
    }
    /* Entering the Master League after the game reloaded its data: put the growth back. */
    if (scene == PES6_SCENE_ML && g_scene != PES6_SCENE_ML) refresh_all();
    /* The panel goes away on its own so it can never trap the menu. */
    if (g_panel && ++g_panel_frames > 900) g_panel = 0;
    g_scene = scene;
}

int pes6_ml_dev_rows(pes6_ml_dev_row *out, int max) {
    int n = g_rows_n < max ? g_rows_n : max;
    for (int i = 0; i < n; i++) out[i] = g_rows[i];
    return n;
}

int pes6_ml_dev_panel(void) { return g_panel; }

void pes6_ml_dev_panel_hide(void) { g_panel = 0; }

int pes6_ml_dev_panel_sel(void) { return g_sel < g_rows_n ? g_sel : 0; }

void pes6_ml_dev_panel_move(int delta) {
    int s = g_sel + delta;
    if (s < 0) s = 0;
    if (g_rows_n && s > g_rows_n - 1) s = g_rows_n - 1;
    g_sel = s;
}

int pes6_ml_dev_last_count(void) { return g_last_n; }

uint32_t pes6_ml_dev_last_id(int index) {
    return index >= 0 && index < g_last_n ? g_last[index] : 0;
}

void pes6_ml_dev_init(void) {
    read_env();
    if (!g_on) return;
    if (pes6_ml_dev_load(psp_io_root()) != 0)
        fprintf(stderr, "[ml_dev] cannot read %s/ml_dev.bin: starting empty\n",
                psp_io_root() ? psp_io_root() : ".");
    psp_add_vblank_task(pes6_ml_dev_frame);
}
