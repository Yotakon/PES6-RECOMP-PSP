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

/* The league data block (docs/23): the user's team and every team's 32-man squad. */
#define ML_ROOT_PTR     0x08C16080u
#define ML_USER_TEAM    0x49CA5u
#define ML_SQUADS       0x4B760u
#define ML_SQUAD_STRIDE 0x4D4u
#define ML_ENTRY        0x16u
#define ML_ENTRY_ID     0u
#define ML_TEAMS        0x76u
#define ML_WEEK         0x1FD83u    /* u8, 1..45: the byte the game's weekly job reads */
#define ML_PLAYERS      0x7573Cu    /* 0x20 bytes per id: +6 state, +8 s16, +0xC years */
#define ML_PLAYER_SIZE  0x20u
#define ML_LINEUP       0x2CDu      /* from the entries: slot -> entry (PSP 0x08896B90) */
#define ML_RESULT_PTR   0x089C1804u
#define ML_RESULT_OFF   0x08A874B0u /* non-zero: the game hides the result block */
#define ML_IDS          0x12B0u     /* the database's players */
#define ML_MIN_SQUAD    7       /* this many of one side must be in the squad to trust it */

static int g_on = -1;           /* PES6_ML_DEV, decided on the first frame */
static int g_log;               /* PES6_ML_DEV_LOG */

static int      g_collecting;   /* a Master League match started and has not ended */
static int      g_in_ml;        /* the last hub seen was the Master League, not the main menu */
static uint32_t g_frames;       /* vblanks spent in the match */
static uint32_t g_scene;        /* last frame's scene */
static uint32_t g_played[MAX_PLAYED];
static int      g_nplayed;
static pes6_ml_dev_row g_rows[MAX_PLAYED];
static int      g_rows_n;
static uint8_t  g_team[MAX_PLAYED];         /* each played player's side (0/1) */
static uint8_t  g_goals_team[2];            /* the score, as the match went */
static int      g_goal_was;                 /* goal_flag last frame */
static unsigned g_frames_hub;
static int      g_applied;                  /* the database holds the grown stats */
static int      g_reload;                   /* a Master League save was just loaded */
static int      g_ficha_push;               /* a save was loaded: push its records into the fichas */
static int      g_left_career;              /* we went back to the main menu since the last ML */

static uint8_t g_rating[2][ML_IDS];
static uint8_t g_goals[ML_IDS];                  /* goals scored by each player in this match */
static uint8_t g_mine[ML_IDS], g_club[ML_IDS];   /* in the user's squad / in any team */

static void ficha_push_all(uint32_t root);

static void read_env(void) {
    const char *e = getenv("PES6_ML_DEV");
    g_on = !(e && *e && *e == '0');
    e = getenv("PES6_ML_DEV_LOG");
    g_log = e && *e && *e != '0';
}

/* The player's curve. PS2 reads it from the database record (+0x22 of its 72 bytes, which
 * are +0x56 here), and so does the port when ml_curves.bin is there. Without the file only
 * six curves exist, and they are given by registered position. */
static int curve_for(const pes6_db_player *p) {
    if (pes6_ml_dev_full_curves()) {
        const uint8_t v = ((const uint8_t *)p)[0x56];
        return v ? v - 1 : 0;
    }
    switch (p->position >> 4) {
    case 0:            return 0;    /* GK */
    case 2: case 3:    return 3;    /* SW, CB */
    case 4: case 6:    return 2;    /* SB, WB */
    case 5: case 7:    return 3;    /* DMF, CMF */
    case 8: case 9:    return 1;    /* SMF, AMF */
    default:           return 5;    /* WF, SS, CF */
    }
}

static int db_age(const pes6_db_player *p) { return ((p->age >> 1) & 0x1F) + PES6_ML_AGE_MIN; }

/* The record of a player, created the first time he is developed with the stats he has
 * now (7 low bits each) as the base. NULL when the database has no such player. */
static pes6_ml_dev *record_for(pes6_db_player *p, uint32_t id) {
    pes6_ml_dev *r = pes6_ml_dev_find(id);
    if (r) return r;
    uint8_t base[PES6_ML_STATS];
    for (int i = 0; i < PES6_ML_STATS; i++) base[i] = p->attr[i] & 0x7F;
    return pes6_ml_dev_add(id, db_age(p), curve_for(p), base);
}

/* Who is where today, from the league block's squads. */
static int read_squads(uint32_t root) {
    memset(g_mine, 0, sizeof g_mine);
    memset(g_club, 0, sizeof g_club);
    const unsigned user = psp_read8(root + ML_USER_TEAM);
    int n = 0;
    for (unsigned t = 0; t < ML_TEAMS; t++)
        for (unsigned k = 0; k < 32; k++) {
            const uint16_t id = psp_read16(root + ML_SQUADS + t * ML_SQUAD_STRIDE +
                                           k * ML_ENTRY + ML_ENTRY_ID);
            if (!id || id >= ML_IDS) continue;
            g_club[id] = 1;
            if (t == user) { g_mine[id] = 1; n++; }
        }
    return n >= ML_MIN_SQUAD;
}

/* The accumulator of a player who is not the user's, in the game's own saved record. */
static int other_acc(uint32_t root, uint32_t id) {
    const int v = (int16_t)psp_read16(root + ML_PLAYERS + id * ML_PLAYER_SIZE + 8);
    return v < -PES6_ML_LIMIT || v > PES6_ML_LIMIT ? 0 : v;
}

static int reborn(uint32_t root, uint32_t id) {
    return (psp_read8(root + ML_PLAYERS + id * ML_PLAYER_SIZE + 6) & 0x40) != 0;
}

/* The game's own accumulator +8 of every player (and of the legends): zero on a new career. */
static void clear_native_acc(uint32_t root) {
    for (uint32_t id = 1; id < ML_IDS; id++)
        psp_write16(root + ML_PLAYERS + id * ML_PLAYER_SIZE + 8, 0);
    for (uint32_t id = 0x7000u; id < 0x7020u; id++)
        psp_write16(root + ML_PLAYERS + id * ML_PLAYER_SIZE + 8, 0);
}

/* His abilities now, by where he is. A retiree back at 17 already had his base rebuilt by
 * sync_player() (PS2 0xAF1F50) and his accumulator cleared. */
static void target_of(uint32_t root, const pes6_ml_dev *r, const pes6_db_player *p,
                      uint8_t out[PES6_ML_STATS]) {
    if (r->id >= ML_IDS || g_mine[r->id]) { pes6_ml_dev_target(r, out); return; }
    if (reborn(root, r->id)) { memcpy(out, r->base, PES6_ML_STATS); return; }
    const int years = (int8_t)psp_read8(root + ML_PLAYERS + r->id * ML_PLAYER_SIZE + 0xC);
    pes6_ml_other_target(r, other_acc(root, r->id), years,
                         psp_read8(root + ML_WEEK), (p->position >> 4) == 0, out);
}

/* Into or out of the user's squad. The accumulator is only written when the week says it is
 * the career the sidecar was following. */
static void set_squad(uint32_t root, pes6_ml_dev *r, const pes6_db_player *p, uint32_t id, int mine) {
    if (id >= ML_IDS || !mine == !r->joined) return;
    const int keeper = (p->position >> 4) == 0, before = other_acc(root, id);
    const int week = psp_read8(root + ML_WEEK), last = pes6_ml_dev_last_week();
    uint8_t live[PES6_ML_STATS];
    memcpy(live, r->base, sizeof live);
    if (mine && !reborn(root, id))
        pes6_ml_other_target(r, before, (int8_t)psp_read8(root + ML_PLAYERS + id * ML_PLAYER_SIZE + 0xC),
                             week, keeper, live);
    int acc = before;
    pes6_ml_dev_transfer(r, keeper, mine, &acc, live);
    if (acc != before && (week == last || week == last + 1 || (last >= 44 && week == 1)))
        psp_write16(root + ML_PLAYERS + id * ML_PLAYER_SIZE + 8, (uint16_t)acc);
}

/* Points over the disc's abilities today. */
static int points_now(uint32_t root, const pes6_ml_dev *r, const pes6_db_player *p) {
    uint8_t out[PES6_ML_STATS];
    target_of(root, r, p, out);
    int n = 0;
    for (int i = 0; i < PES6_ML_STATS; i++) n += out[i] - r->base[i];
    return n;
}

/* The growth into the live database, keeping each byte's high bit (the game's mark). */
static void write_stats(uint32_t root, pes6_ml_dev *r, pes6_db_player *p) {
    uint8_t out[PES6_ML_STATS];
    target_of(root, r, p, out);
    for (int i = 0; i < PES6_ML_STATS; i++)
        p->attr[i] = (uint8_t)((p->attr[i] & 0x80) | (out[i] & 0x7F));
    g_applied = 1;
}

/* His age follows the game's: when the season turns, the database has the new one. */
static void refresh(pes6_ml_dev *r, pes6_db_player *p) {
    const int age = db_age(p);
    if (age >= PES6_ML_AGE_MIN && age <= PES6_ML_AGE_MAX) r->age = (uint8_t)age;
    r->curve = (uint8_t)curve_for(p);
}

static void sync_player(uint32_t root, pes6_ml_dev *r, pes6_db_player *p, uint32_t id);

static void refresh_all(void) {
    const uint32_t root = psp_read32(ML_ROOT_PTR);
    if (!root || !read_squads(root)) return;
    if (g_ficha_push) { ficha_push_all(root); g_ficha_push = 0; }
    for (int i = 0; i < pes6_ml_dev_count(); i++) {
        const uint32_t id = pes6_ml_dev_get(i)->id;
        pes6_db_player *p = id < MAX_DB_ID ? pes6_db_player_at(id) : NULL;
        if (!p) continue;
        pes6_ml_dev *r = pes6_ml_dev_find(id);
        sync_player(root, r, p, id);
        set_squad(root, r, p, id, id < ML_IDS && g_mine[id]);
        write_stats(root, r, p);
    }
}

/* Outside the Master League the players are as the game has them. */
static void restore_all(void) {
    for (int i = 0; i < pes6_ml_dev_count(); i++) {
        const pes6_ml_dev *r = pes6_ml_dev_get(i);
        pes6_db_player *p = r && r->id < MAX_DB_ID ? pes6_db_player_at(r->id) : NULL;
        if (!p) continue;
        for (int k = 0; k < PES6_ML_STATS; k++)
            p->attr[k] = (uint8_t)((p->attr[k] & 0x80) | r->base[k]);
    }
    g_applied = 0;
}

/* Detect a retirement/re-birth done by the game (record +6 bit 6, DB age back to 17) before
 * refresh() copies the new age, and rebuild this player's base with PS2 0xAF1F50. */
static void sync_player(uint32_t root, pes6_ml_dev *r, pes6_db_player *p, uint32_t id) {
    const int keeper = (p->position >> 4) == 0;
    if (r->id < ML_IDS && reborn(root, id) && r->age > PES6_ML_CURVE_AGE) {
        const uint8_t old_age = r->age;
        pes6_ml_dev_reborn(r, keeper);
        psp_write16(root + ML_PLAYERS + id * ML_PLAYER_SIZE + 8, 0);
        if (g_log) fprintf(stderr, "[ml_dev] reborn %u age %u -> 17\n", id, (unsigned)old_age);
    }
    refresh(r, p);
}

/* ---- PSP ficha and condition table (docs/50, phase 4) ----------------------
 * The team entries are 32 x 0x16 bytes at root+0x4B760+team*0x4D4 (entry +0 is the
 * player id). Their 4-byte ficha is entry+0xC, the same layout as PS2's 0x224520():
 *   +0 high nibble: training category (PS2 B76DE0 / PSP 0x08F06CF0); low nibble is PSP's
 *      condition state 0..4 read by 0x08896414 (preserved when writing the category)
 *   +1 condition % 60..100 (PS2 0x94D930 / PSP 0x08D69A68; 100 after rest when fatigue=0)
 *   +2 fatigue 0..99 (PS2 0x224520 +2, PSP 0x08896508 +2)
 *   +3 bits 5..7 rest/recovery stage 0..7 (PS2 B68D70/B68E70/B69030; PSP 0x08D691C0)
 *      bit 4 temporary-condition flag set by PSP 0x08D4F550 when record+8 > 15
 * Condition records are 0x1A bytes at root+0x49CA4+0x25298: +0 u16 id, +2 u8 team,
 * +4..+6 the three PS2-style condition bytes, +8/+9 counters, +0xA..+0x19 four 4-byte
 * PSP form slots. */
#define ML_COND_CARD    0x49CA4u
#define ML_COND_RECORDS 0x25298u
#define ML_COND_SIZE    0x1Au
#define ML_CARD_OFF     0x0Cu
#define ML_FICHA_FATIGUE 0x0Eu
#define ML_FICHA_REST   0x0Fu
#define ML_FICHA_COND   0x0Du
#define ML_PSP_MODE     0x08A2F415u  /* DAT_08a2f415 */
#define ML_PSP_STATE_OFF 0x0Eu       /* 0x088985d4: *(0x08C16080)+0xC+2 */
#define ML_TEAM_STRUCT   0x4B57Cu    /* 0x0889807C base; team +2: 0x08897AA8 rest flag */
#define ML_REST_PHASE    0x4795u     /* root+0x4790+5 bits 5..3: 0x088987C4 */
#define ML_COND_PCT_FLAG 0x4791u     /* root+0x4790+1: 0x08899930 */
#define ML_PSP_RNG_STATE 0x089B00F4u /* xorshift state of 0x08820554 */
#define ML_MATCH_STATE   0x08A0C99Cu /* 0x0888D214: match state (1/2) */
#define ML_CALLLIST      0xFF20u     /* 0x0889A4C8: base of the four player lists */

static uint32_t user_team_entries(uint32_t root) {
    const unsigned user = psp_read8(root + ML_USER_TEAM);
    if (user >= ML_TEAMS) return 0;
    return root + ML_SQUADS + (uint32_t)user * ML_SQUAD_STRIDE;
}

static uint32_t user_entry_by_id(uint32_t root, uint32_t id) {
    const uint32_t team = user_team_entries(root);
    if (!team) return 0;
    for (unsigned k = 0; k < 32; k++) {
        const uint32_t e = team + k * ML_ENTRY;
        if (psp_read16(e + ML_ENTRY_ID) == id) return e;
    }
    return 0;
}

/* 0x225B20(team) / PSP 0x8897AA8: team block byte +2 in 1..0x20. */
static int rest_team_flag(uint32_t root, unsigned team) {
    if (!root || team >= ML_TEAMS) return 0;
    const unsigned v = psp_read8(root + ML_TEAM_STRUCT + team * ML_SQUAD_STRIDE + 2u);
    return v >= 1u && v <= 0x20u;
}

/* 0x93DAA0() / PSP 0x8D5A5E0: 3, or in mode 4 the bits 5..3 of root+0x4795. */
static int rest_phase(uint32_t root) {
    if (psp_read8(ML_PSP_MODE) != 4) return 3;
    return root ? (int)((psp_read8(root + ML_REST_PHASE) >> 3) & 7u) : 0;
}

/* 0x210DF0()==2 && 0xAFDD10(id, team)==1 / PSP 0x888D214()==2 && 0x8EA6EA0(): the rest
 * call (0x94CFE0 / 0x8D691C0) returns without touching fatigue nor card[1] for a player
 * present in one of the four call-up lists of the league block. */
static int rest_blocked(uint32_t root, uint32_t id, unsigned team) {
    const uint32_t st = psp_read32(ML_MATCH_STATE);
    if (st != 1u && st != 2u) return 0;
    if (st != 2u || !root) return 0;
    const uint32_t base = root + ML_CALLLIST;
    for (unsigned i = 0; i < 4; i++) {
        if (psp_read16(base + 0x39A0Eu + i * 2u) == 0xFFFFu) continue;
        for (unsigned k = 0; k < 32; k++) {
            if (psp_read16(base + 0x3960Eu + i * 0x40u + k * 2u) == id &&
                psp_read8(base + 0x39A18u + i * 0x20u + k) == (uint8_t)team)
                return 1;
        }
    }
    return 0;
}

static uint32_t cond_record(uint32_t root, uint32_t idx) {
    return root + ML_COND_CARD + ML_COND_RECORDS + idx * ML_COND_SIZE;
}

static int cond_single_mode(void) { return psp_read8(ML_PSP_MODE) == 4; }

/* PSP 0x0889ef88(state): form slot value for a phase. */
static int cond_ef88(unsigned state) {
    const unsigned mode = psp_read8(ML_PSP_MODE);
    if (mode == 0x01) {
        static const uint8_t map[11] = { 4, 2, 2, 5, 2, 5, 2, 3, 2, 4, 2 };
        return state >= 0x0F && state <= 0x19 ? map[state - 0x0F] : 2;
    }
    if (mode == 0x00 || mode == 0x05 || mode == 0x07 || mode == 0x08) return 0;
    return 2;
}

/* PSP 0x08D9F478 (mode 4) / 0x08D9F1F0 (normal): default form for one of the four
 * condition slots when a record is freed or allocated. */
static void cond_slot_reset(uint32_t root, uint32_t idx, int slot) {
    unsigned state = 0x1A;
    if (!cond_single_mode() && root) {
        state = psp_read8(root + ML_PSP_STATE_OFF);
        switch (state) {
        case 0x0B: case 0x0C: if (slot == 0) state = 0x0B; else if (slot == 1) state = 0x0C; break;
        case 0x0D: case 0x0E: if (slot == 0) state = 0x0D; else if (slot == 1) state = 0x0E; break;
        case 0x0F: case 0x10: case 0x11:
            if (slot == 0) state = 0x0F; else if (slot == 1) state = 0x11; break;
        case 0x12: case 0x13: if (slot == 0) state = 0x12; else if (slot == 1) state = 0x13; break;
        case 0x14: case 0x15: if (slot == 0) state = 0x14; else if (slot == 1) state = 0x15; break;
        case 0x16: case 0x17: if (slot == 0) state = 0x16; else if (slot == 1) state = 0x17; break;
        case 0x18: case 0x19: if (slot == 0) state = 0x18; else if (slot == 1) state = 0x19; break;
        default: break;
        }
    }
    const uint32_t at = cond_record(root, idx) + 0x0Au + (uint32_t)slot * 4u;
    psp_write8(at, 0);
    psp_write8(at + 1, (uint8_t)cond_ef88(state));
    psp_write8(at + 2, 0);
    psp_write8(at + 3, (uint8_t)(psp_read8(at + 3) & 0x40u));
}

/* PS2 0x94BB70 / PSP 0x08D67E00: free a condition record and reset its four slots. */
static void cond_free_record(uint32_t root, uint32_t idx) {
    const uint32_t rec = cond_record(root, idx);
    psp_write16(rec, 0);
    psp_write8(rec + 2, 0xFF);
    psp_write8(rec + 4, 0);
    psp_write8(rec + 5, 0);
    psp_write8(rec + 6, 0);
    psp_write8(rec + 8, 0);
    psp_write8(rec + 9, 0);
    for (int slot = 0; slot < 4; slot++) cond_slot_reset(root, idx, slot);
}

/* PS2 0x94B510 / PSP 0x08D677C8: first free condition record. */
static uint32_t cond_find_free(uint32_t root) {
    const int single = cond_single_mode();
    for (uint32_t idx = 0; idx < 0x400u; idx++) {
        const uint32_t rec = cond_record(root, idx);
        if (psp_read16(rec) == 0 && (single || psp_read8(rec + 2) == 0xFF)) return idx;
    }
    return 0x400u;
}

/* PS2 0x94B600 / PSP 0x08D678B8: condition record of a player. Checks the index in the
 * squad entry (+6 bits 5..15), invalidates it when the record does not match and then
 * scans the 1024 records. 0x400 = none. */
static uint32_t cond_index_for(uint32_t root, unsigned user, uint32_t entry, uint32_t id,
                               uint32_t *rec_out) {
    const int single = cond_single_mode();
    const uint32_t idx = psp_read16(entry + 6u) >> 5;
    if (idx < 0x400u) {
        const uint32_t rec = cond_record(root, idx);
        if (psp_read16(rec) == id && (single || psp_read8(rec + 2) == (uint8_t)user)) {
            if (rec_out) *rec_out = rec;
            return idx;
        }
    }
    psp_write16(entry + 6u, (uint16_t)((psp_read16(entry + 6u) & 0x1Fu) | 0x8000u));
    for (uint32_t i = 0; i < 0x400u; i++) {
        const uint32_t rec = cond_record(root, i);
        if (psp_read16(rec) == id && (single || psp_read8(rec + 2) == (uint8_t)user)) {
            if (rec_out) *rec_out = rec;
            return i;
        }
    }
    if (rec_out) *rec_out = 0;
    return 0x400u;
}

/* PS2 0x94B400 / PSP 0x08D676B8: condition class 0/1/2. */
static int user_cond_class(uint32_t root, unsigned user, uint32_t entry, uint32_t id,
                           uint32_t *idx_out, uint32_t *rec_out) {
    uint32_t rec = 0;
    const uint32_t idx = cond_index_for(root, user, entry, id, &rec);
    if (idx_out) *idx_out = idx;
    if (rec_out) *rec_out = rec;
    if (idx >= 0x400u) return 0;
    return pes6_ml_dev_cond_class(psp_read8(rec + 4), psp_read8(rec + 5), psp_read8(rec + 6));
}

static void card_read(uint32_t entry, pes6_ml_dev *r) {
    const uint32_t card = entry + ML_CARD_OFF;
    const unsigned cat = (psp_read8(card) >> 4) & 0x0Fu;
    r->cat = cat < PES6_ML_TRAIN_CATS ? (uint8_t)cat : (uint8_t)PES6_ML_TRAIN_REST;
    const unsigned f = psp_read8(card + 2);
    r->fatigue = f > PES6_ML_FATIGUE_MAX ? PES6_ML_FATIGUE_MAX : (uint8_t)f;
    r->rest = (uint8_t)((psp_read8(card + 3) >> 5) & 7u);
}

static void card_write(uint32_t entry, const pes6_ml_dev *r) {
    const uint32_t card = entry + ML_CARD_OFF;
    const uint8_t b0 = psp_read8(card);
    psp_write8(card, (uint8_t)((b0 & 0x0Fu) | ((r->cat & 0x0Fu) << 4)));
    psp_write8(card + 2, r->fatigue);
    const uint8_t b3 = psp_read8(card + 3);
    psp_write8(card + 3, (uint8_t)((b3 & 0x1Fu) | ((r->rest & 7u) << 5)));
}

/* PSP 0x08D69A68 / PS2 0x94D930 after a rest: card +1 from the new fatigue. */
static void card_update_condition(uint32_t root, uint32_t entry, const pes6_ml_dev *r) {
    int pct = 100;
    if (root && psp_read8(root + ML_COND_PCT_FLAG) != 0) {
        uint32_t state = psp_read32(ML_PSP_RNG_STATE);
        pct = pes6_ml_dev_cond_pct(r->fatigue, 1, &state);
        psp_write32(ML_PSP_RNG_STATE, state);
    }
    psp_write8(entry + ML_FICHA_COND, (uint8_t)pct);
}

/* Push every record of the user's squad into its PSP ficha (after loading a footer). */
static void ficha_push_all(uint32_t root) {
    const uint32_t team = user_team_entries(root);
    if (!team) return;
    for (unsigned k = 0; k < 32; k++) {
        const uint32_t e = team + k * ML_ENTRY;
        const uint32_t id = psp_read16(e + ML_ENTRY_ID);
        if (!id || id >= ML_IDS) continue;
        pes6_ml_dev *r = pes6_ml_dev_find(id);
        if (r) {
            const uint8_t old_fatigue = psp_read8(e + ML_FICHA_FATIGUE);
            card_write(e, r);
            if (old_fatigue != r->fatigue) card_update_condition(root, e, r);
        }
    }
}

/* Pull the live PSP fichas into the records (before the game saves its career). */
static void ficha_pull_all(uint32_t root) {
    if (g_ficha_push) return;
    const uint32_t team = user_team_entries(root);
    if (!team) return;
    for (unsigned k = 0; k < 32; k++) {
        const uint32_t e = team + k * ML_ENTRY;
        const uint32_t id = psp_read16(e + ML_ENTRY_ID);
        if (!id || id >= ML_IDS) continue;
        pes6_ml_dev *r = pes6_ml_dev_find(id);
        if (r) card_read(e, r);
    }
}

static void ensure_ficha_pushed(uint32_t root) {
    if (!g_ficha_push) return;
    ficha_push_all(root);
    g_ficha_push = 0;
}

/* PS2 B68940 injury pass over the training object's players (same order as the lineup
 * slots): existing records without a countdown are freed; players with no condition record,
 * fatigue >= 61, condition class 0 and a non-rest category roll for an injury. The PSP
 * itself counts the record +8/+9 counters down to 0 (0x08D67428 from 0x08D672F0/0x08D673E0
 * on match results and calendar advances), so the port does not decay them again. */
struct train_slot { uint32_t entry, id; pes6_db_player *p; };

static void injury_pass(uint32_t root, unsigned user, const struct train_slot *list, int n,
                        int week) {
    for (int i = 0; i < n; i++) {
        const struct train_slot *t = &list[i];
        pes6_ml_dev *r = pes6_ml_dev_find(t->id);
        if (!r) continue;
        const uint32_t card = t->entry + ML_CARD_OFF;
        uint32_t idx = 0, rec = 0;
        const int cls = user_cond_class(root, user, t->entry, t->id, &idx, &rec);
        const unsigned cat = (psp_read8(card) >> 4) & 0x0Fu;
        if (r->fatigue < PES6_ML_INJURY_MIN_FATIGUE || cls != 0 || idx < 0x400u || cat == 0) {
            /* PS2 0x930CE0: free stale records with no countdown (record +8 == 0). */
            if (idx < 0x400u && psp_read8(rec + 8) == 0) cond_free_record(root, idx);
            continue;
        }
        const uint32_t newidx = cond_find_free(root);
        if (newidx >= 0x400u) return;              /* PS2 94B510: no free record, stop */
        const int db_bits = (t->p->_unk_50[0] >> 6) & 3;
        const int days = pes6_ml_dev_injury_days(r->fatigue, db_bits, week);
        if (days <= 0) continue;
        const uint32_t nrec = cond_record(root, newidx);
        psp_write8(nrec + 4, 0);
        psp_write8(nrec + 5, 0);
        psp_write8(nrec + 6, 0);
        psp_write8(nrec + 8, 0);
        psp_write8(nrec + 9, 0);
        psp_write16(nrec, (uint16_t)t->id);
        psp_write8(nrec + 2, (uint8_t)user);
        for (int slot = 0; slot < 4; slot++) cond_slot_reset(root, newidx, slot);
        psp_write8(nrec + 4, 0x18);                /* 0x18, 4, 3 -> product 10 (class 1) */
        psp_write8(nrec + 5, 4);
        psp_write8(nrec + 6, 3);
        psp_write8(nrec + 8, (uint8_t)days);       /* B68940 overwrites both counters */
        psp_write8(nrec + 9, (uint8_t)days);
        psp_write16(t->entry + 6u,
                    (uint16_t)((psp_read16(t->entry + 6u) & 0x1Fu) |
                               ((newidx & 0x7FFu) << 5)));
    }
}

#define ML_TRAIN_FIRST_WEEK 37
#define ML_TRAIN_LAST_WEEK  44
#define ML_TRAIN_AUTO_FATIGUE_LIMIT 0x23  /* PS2 AF46E0: card byte +2 < 35 */

static int train_week_now(void) {
    const uint32_t root = psp_read32(ML_ROOT_PTR);
    return root ? (int)psp_read8(root + ML_WEEK) : 0;
}

int pes6_ml_dev_train_available(void) {
    const int week = train_week_now();
    return week >= ML_TRAIN_FIRST_WEEK && week <= ML_TRAIN_LAST_WEEK;
}

int pes6_ml_dev_train_used(void) {
    const int week = train_week_now();
    return week >= ML_TRAIN_FIRST_WEEK && week <= ML_TRAIN_LAST_WEEK &&
           pes6_ml_dev_train_week() == week;
}

int pes6_ml_dev_train_card_get(uint32_t id, int *category, int *fatigue) {
    if (g_ficha_push) return 0;
    const uint32_t root = psp_read32(ML_ROOT_PTR);
    if (!root) return 0;
    const uint32_t e = user_entry_by_id(root, id);
    if (!e) return 0;
    const unsigned cat = (psp_read8(e + ML_CARD_OFF) >> 4) & 0x0Fu;
    if (category) *category = cat < PES6_ML_TRAIN_CATS ? (int)cat : (int)PES6_ML_TRAIN_REST;
    if (fatigue) {
        const unsigned f = psp_read8(e + ML_FICHA_FATIGUE);
        *fatigue = f > PES6_ML_FATIGUE_MAX ? PES6_ML_FATIGUE_MAX : (int)f;
    }
    return 1;
}

int pes6_ml_dev_train_set_category(uint32_t id, int category) {
    if (category < 0 || category >= PES6_ML_TRAIN_CATS) return 0;
    if (!pes6_ml_dev_train_available() || pes6_ml_dev_train_used()) return 0;
    const uint32_t root = psp_read32(ML_ROOT_PTR);
    if (!root || id >= ML_IDS || !read_squads(root) || !g_mine[id]) return 0;
    pes6_db_player *p = pes6_db_player_at(id);
    if (!p || !p->name[0]) return 0;
    ensure_ficha_pushed(root);
    const uint32_t entry = user_entry_by_id(root, id);
    if (!entry) return 0;
    pes6_ml_dev *r = record_for(p, id);
    if (!r) return 0;
    card_read(entry, r);
    r->cat = (uint8_t)category;
    card_write(entry, r);
    pes6_ml_dev_save(psp_io_root());
    return 1;
}

/* The players of the training object, in lineup-slot order (PS2 B695E0/PSP 0x08F06F38). */
static int collect_train_slots(uint32_t root, struct train_slot *out, int max) {
    const uint32_t team = user_team_entries(root);
    if (!team) return 0;
    uint8_t seen[32] = { 0 };
    int n = 0;
    for (unsigned slot = 0; slot < 32 && n < max; slot++) {
        const unsigned ei = psp_read8(team + ML_LINEUP + slot);
        if (ei >= 32u || seen[ei]) continue;
        seen[ei] = 1;
        const uint32_t e = team + (uint32_t)ei * ML_ENTRY;
        const uint32_t id = psp_read16(e + ML_ENTRY_ID);
        if (!id || id >= ML_IDS || !g_mine[id]) continue;
        pes6_db_player *p = pes6_db_player_at(id);
        if (!p || !p->name[0]) continue;
        out[n].entry = e; out[n].id = id; out[n].p = p; n++;
    }
    for (unsigned ei = 0; ei < 32 && n < max; ei++) {
        if (seen[ei]) continue;
        const uint32_t e = team + (uint32_t)ei * ML_ENTRY;
        const uint32_t id = psp_read16(e + ML_ENTRY_ID);
        if (!id || id >= ML_IDS || !g_mine[id]) continue;
        pes6_db_player *p = pes6_db_player_at(id);
        if (!p || !p->name[0]) continue;
        out[n].entry = e; out[n].id = id; out[n].p = p; n++;
    }
    return n;
}

int pes6_ml_dev_train_action(int action) {
    if (action < PES6_ML_TRAIN_ACT_AUTO || action > PES6_ML_TRAIN_ACT_FULL_REST) return 0;
    if (!pes6_ml_dev_train_available() || pes6_ml_dev_train_used()) return 0;
    const uint32_t root = psp_read32(ML_ROOT_PTR);
    if (!root || !read_squads(root)) return 0;
    ensure_ficha_pushed(root);
    const unsigned user = psp_read8(root + ML_USER_TEAM);
    if (user >= ML_TEAMS) return 0;
    struct train_slot list[32];
    const int n = collect_train_slots(root, list, 32);
    if (!n) return 0;
    const int week = (int)psp_read8(root + ML_WEEK);
    const int team_flag = rest_team_flag(root, user);
    const int phase = rest_phase(root);
    for (int i = 0; i < n; i++) {
        const uint32_t id = list[i].id, entry = list[i].entry;
        pes6_db_player *p = list[i].p;
        pes6_ml_dev *r = record_for(p, id);
        if (!r) continue;
        card_read(entry, r);
        const int cond0 = user_cond_class(root, user, entry, id, NULL, NULL) == 0;
        const int keeper = (p->position >> 4) == 0;
        const int blocked = rest_blocked(root, id, user);
        int did_rest = 0;
        if (action == PES6_ML_TRAIN_ACT_FULL_REST) {
            if (blocked) {
                r->rest = 7;                   /* B68D70 sets stage before 94CFE0 */
            } else {
                pes6_ml_dev_train_full_rest(r, team_flag, phase);
                did_rest = 1;
            }
        } else if (action == PES6_ML_TRAIN_ACT_AUTO) {
            const int active = cond0 && r->fatigue < ML_TRAIN_AUTO_FATIGUE_LIMIT;
            if (!active && blocked) {
                r->rest = 0;                   /* B68E70 clears flags before 94CFE0 */
            } else {
                pes6_ml_dev_train_auto(r, keeper, active, team_flag, phase);
                did_rest = !active;
            }
        } else {
            /* PS2 B76DE0 clears the category nibble for condition class 1/2. */
            if (!cond0) r->cat = PES6_ML_TRAIN_REST;
            const int rest_cat = !cond0 || r->cat == PES6_ML_TRAIN_REST ||
                                 r->cat >= PES6_ML_TRAIN_CATS;
            if (rest_cat && blocked) {
                r->rest = 0;                   /* B69030 clears flags before 94CFE0 */
            } else {
                pes6_ml_dev_train_adjust_menu(r, keeper, cond0, team_flag, phase);
                did_rest = rest_cat;
            }
        }
        write_stats(root, r, p);
        card_write(entry, r);
        if (did_rest) card_update_condition(root, entry, r);
    }
    if (action != PES6_ML_TRAIN_ACT_FULL_REST)
        injury_pass(root, user, list, n, week);
    pes6_ml_dev_set_train_week(week);
    pes6_ml_dev_save(psp_io_root());
    if (g_log) fprintf(stderr, "[ml_dev] training action %d week %d\n", action, week);
    return 1;
}

/* One league week for every player of the database. */
static void apply_week(uint32_t root, int week) {
    for (uint32_t id = 1; id < ML_IDS; id++) {
        pes6_db_player *p = pes6_db_player_at(id);
        if (!p || !p->name[0]) continue;
        pes6_ml_dev *r = record_for(p, id);
        if (!r) continue;
        sync_player(root, r, p, id);
        set_squad(root, r, p, id, g_mine[id]);
        if (g_mine[id]) {
            pes6_ml_dev_week(r, (p->position >> 4) == 0, week);
        } else {
            int acc = other_acc(root, id);
            const int rb = reborn(root, id);
            if (g_club[id]) {
                if (!rb) acc = pes6_ml_other_week(acc, r->curve, r->age, week, 0);
            } else if (week == 15 || week == 36) {
                /* PS2 0xAF3840: the +22 for a reborn player is skipped only in states 1/5. */
                const int st = psp_read8(root + ML_PLAYERS + id * ML_PLAYER_SIZE + 6) & 0x3f;
                acc = pes6_ml_free_half(acc, r->curve, r->age, rb && st != 1 && st != 5);
            }
            psp_write16(root + ML_PLAYERS + id * ML_PLAYER_SIZE + 8, (uint16_t)acc);
        }
        write_stats(root, r, p);
        pes6_ml_hist_push(id, points_now(root, r, p));
    }
}

/* The week the league is in moved on since the last look: apply it. A bigger jump is
 * another saved career: take note and nothing else. */
static void check_week(void) {
    const uint32_t root = psp_read32(ML_ROOT_PTR);
    if (!root) return;
    const int week = psp_read8(root + ML_WEEK), last = pes6_ml_dev_last_week();
    if (week < 1 || week > 45 || week == last) return;
    if (!read_squads(root)) return;
    const int season_end = last >= 44 && week == 1;
    const int next = week == last + 1 || season_end;
    if (next) {
        if (season_end) pes6_ml_dev_set_train_week(0);   /* a new off-season starts fresh */
        pes6_ml_dev_set_week(week);
        apply_week(root, week);
    } else {
        /* A jump that is not a season change is another/new career (or the first look at
         * a save without footer): forget the old accumulators and the native +8 as well. */
        pes6_ml_dev_reset();
        pes6_ml_dev_set_week(week);
        clear_native_acc(root);
        g_rows_n = 0;
        refresh_all();
    }
    pes6_ml_dev_save(psp_io_root());
    if (g_log) fprintf(stderr, "[ml_dev] week %d%s\n", week, next ? " applied" : " reset");
}

/* Which of the two sides is the user's: the one most of whose players are in the squad of
 * the team the league block names. Marks them in `mine`; returns 0 if neither side fits
 * (the block is not where expected: better nobody than the rivals too). */
static int own_players(uint8_t mine[MAX_PLAYED]) {
    memset(mine, 0, MAX_PLAYED);
    const uint32_t root = psp_read32(ML_ROOT_PTR);
    if (!root) return 0;
    const uint32_t squad = root + ML_SQUADS + psp_read8(root + ML_USER_TEAM) * ML_SQUAD_STRIDE;
    int hits[2] = { 0, 0 };
    for (int i = 0; i < g_nplayed; i++)
        for (int k = 0; k < 32; k++)
            if (psp_read16(squad + k * ML_ENTRY + ML_ENTRY_ID) == g_played[i]) {
                mine[i] = 1;
                hits[g_team[i] & 1]++;
                break;
            }
    const int side = hits[1] > hits[0];
    if (hits[side] < ML_MIN_SQUAD) return 0;
    for (int i = 0; i < g_nplayed; i++) if ((g_team[i] & 1) != side) mine[i] = 0;
    return 1;
}

/* The score, for the win bonus: counted once, on the goal flag's rising edge. */
static void sample_goal(void) {
    const int flag = pes6_goal_flag();
    if (flag && !g_goal_was) {
        const int team = pes6_goal_team() & 1;
        if (g_goals_team[team] < 250) g_goals_team[team]++;
        const int who = pes6_last_touch();
        if (who > 0 && who < PES6_CHARAS) {
            const pes6_sheet *s = pes6_chara_sheet(pes6_chara_at(who));
            const uint32_t id = s ? s->db_id : 0;
            if (id && id < ML_IDS && g_goals[id] < 250) g_goals[id]++;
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
            g_played[g_nplayed++] = id;
        }
    }
}

/* The rating the game itself gives (0..100; PSP 0x08EA1BB8 reads it to keep each player's
 * average): one block per side of the match, one entry per slot of the team's line-up. */
static void sample_ratings(void) {
    const uint32_t root = psp_read32(ML_ROOT_PTR), res = psp_read32(ML_RESULT_PTR);
    if (!root || !res || psp_read32(ML_RESULT_OFF)) return;
    const unsigned user = psp_read8(root + ML_USER_TEAM);
    if (user >= ML_TEAMS) return;
    const uint32_t team = root + ML_SQUADS + user * ML_SQUAD_STRIDE;
    for (unsigned slot = 0; slot < 32; slot++) {
        const unsigned at = psp_read8(team + ML_LINEUP + slot);
        if (at >= 32) continue;
        const unsigned id = psp_read16(team + at * ML_ENTRY + ML_ENTRY_ID);
        if (!id || id >= ML_IDS) continue;
        for (int side = 0; side < 2; side++) {
            const unsigned v = psp_read8(res + (uint32_t)side * 0x280u + slot * 0x14u + 0x5Fu);
            if (v && v <= 100) g_rating[side][id] = (uint8_t)v;
        }
    }
}

/* The match is over and the Master League is back: everyone of the user's squad who
 * played earns what PS2 gives for a match. */
static void after_match(void) {
    g_rows_n = 0;
    if (g_frames < MIN_MATCH_FRAMES) return;
    uint8_t mine[MAX_PLAYED];
    if (!own_players(mine)) {
        fprintf(stderr, "[ml_dev] the user's squad was not found: nobody develops\n");
        return;
    }
    for (int i = 0; i < g_nplayed; i++) {
        if (!mine[i]) continue;
        const uint32_t id = g_played[i];
        pes6_db_player *p = pes6_db_player_at(id);
        if (!p) continue;
        pes6_ml_dev *r = record_for(p, id);
        if (!r) continue;
        /* The game's own rating. Unseen = 0: the match counts, with no rating bonus. */
        const int us = g_team[i] & 1, them = us ^ 1;
        int rating = id < ML_IDS ? g_rating[us][id] : 0;
        if (!rating) {
            int r10 = 60 + 5 * (id < ML_IDS ? g_goals[id] : 0);
            if (g_goals_team[us] > g_goals_team[them]) r10 += 5;
            else if (g_goals_team[us] < g_goals_team[them]) r10 -= 5;
            if (r10 < 0) r10 = 0;
            if (r10 > 100) r10 = 100;
            rating = r10;
        }
        const int before = pes6_ml_dev_growth(r);
        const uint32_t root = psp_read32(ML_ROOT_PTR);
        if (id < ML_IDS) g_mine[id] = 1;
        sync_player(root, r, p, id);
        set_squad(root, r, p, id, 1);      /* before adding: joining resets the accumulators */
        pes6_ml_dev_match(r, (p->position >> 4) == 0, rating,
                          g_goals_team[us] > g_goals_team[them],
                          root ? psp_read8(root + ML_WEEK) : 0);
        write_stats(root, r, p);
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
            row->rating = (uint8_t)rating;
            pes6_ml_dev_target(r, row->stats);
            for (int j = 0; j < PES6_ML_STATS; j++)
                row->exp[j] = (uint8_t)((r->acc[j] % 100 + 100) % 100);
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
    if (g_rows_n) {
        pes6_ml_last_set(g_rows, g_rows_n);
        pes6_ml_dev_save(psp_io_root());
        if (g_log) fprintf(stderr, "[ml_dev] %d players after %u frames\n", g_rows_n, g_frames);
    }
}

void pes6_ml_dev_frame(void) {
    if (g_on < 0) read_env();
    if (!g_on) return;
    const uint32_t scene = pes6_scene();
    if (scene == PES6_SCENE_ML) g_in_ml = 1;
    else if (scene == PES6_SCENE_MENU) {
        g_in_ml = g_collecting = 0;                                    /* left the career */
        g_left_career = 1;
    }
    if (scene == PES6_SCENE_MATCH && g_in_ml) {
        if (!g_collecting) {
            g_collecting = 1; g_frames = 0; g_nplayed = 0;
            g_goals_team[0] = g_goals_team[1] = 0;
            g_goal_was = 0;
            memset(g_rating, 0, sizeof g_rating);
            memset(g_goals, 0, sizeof g_goals);
        }
        g_frames++;
        sample_played();
        sample_goal();
        sample_ratings();
    } else if (g_collecting && scene == PES6_SCENE_ML) {
        g_collecting = 0;
        after_match();
    }
    /* Entering the Master League after the game reloaded its data: put the growth back and
     * bring back the last match's rows stored with the career. */
    if (scene == PES6_SCENE_ML && (g_scene != PES6_SCENE_ML || g_reload)) {
        const uint32_t root = psp_read32(ML_ROOT_PTR);
        if (!g_reload && g_left_career) {
            /* Back from the main menu without loading a save: a new career (or one without
             * footer). Do it before refresh_all() writes anything from the old records. */
            pes6_ml_dev_reset();
            if (root) clear_native_acc(root);
            g_rows_n = 0;
            pes6_ml_dev_set_week(0);
        }
        g_left_career = 0;
        refresh_all();
        g_rows_n = pes6_ml_last_get(g_rows, MAX_PLAYED);
        g_reload = 0;
    }
    if (scene == PES6_SCENE_ML && g_frames_hub++ % 30 == 0) check_week();
    else if (scene == PES6_SCENE_MENU && g_applied) restore_all();
    g_scene = scene;
}

int pes6_ml_dev_rows(pes6_ml_dev_row *out, int max) {
    int n = g_rows_n < max ? g_rows_n : max;
    for (int i = 0; i < n; i++) out[i] = g_rows[i];
    return n;
}

static void ml_savedata_notify(int kind, const char *path, uint32_t result) {
    if (kind == 1 && result == 0) {             /* the game just wrote DATA.BIN */
        const uint32_t root = psp_read32(ML_ROOT_PTR);
        if (root) ficha_pull_all(root);         /* keep the footer in step with the fichas */
    }
    pes6_ml_dev_on_savedata(kind, path, result);
    if (kind == 0 && result == 0) {             /* another career (or the same one) was loaded */
        g_rows_n = pes6_ml_last_get(g_rows, MAX_PLAYED);
        g_reload = 1;
        g_ficha_push = pes6_ml_dev_count() > 0;
    }
}

void pes6_ml_dev_init(void) {
    read_env();
    if (!g_on) return;
    if (pes6_ml_dev_load(psp_io_root()) != 0)
        fprintf(stderr, "[ml_dev] cannot read the legacy sidecar: starting empty\n");
    g_rows_n = pes6_ml_last_get(g_rows, MAX_PLAYED);
    psp_savedata_notify = ml_savedata_notify;
    psp_add_vblank_task(pes6_ml_dev_frame);
}
