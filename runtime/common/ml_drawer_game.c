/* PES6PORT — the Master League drawer's game side (ml_drawer.h): who is in the league block
 * today, who is on the market, and when the hub is on screen. */
#include "ml_drawer.h"
#include "ge.h"
#include "ml_dev_game.h"
#include "pes6_game.h"

#include <psprecomp/hle.h>
#include <stdio.h>
#include <string.h>

#define ML_ROOT_PTR     0x08C16080u
#define ML_USER_TEAM    0x49CA5u
#define ML_TEAM_STRUCT  0x4B57Cu   /* +0: the team table index; +0x1E4: its 32 entries */
#define ML_TEAM_STRIDE  0x4D4u
#define ML_ENTRIES      0x1E4u
#define ML_ENTRY        0x16u
#define ML_TEAMS        0x76u
#define ML_PLAYERS      0x7573Cu   /* 0x20 per id; +6 low six bits: his state */
#define TEAM_TABLE      0x089AA89Cu /* 16 B: name*, short*, u16 country, u16, u32 (docs/21 §2c) */
#define TEAM_COUNT      296
#define DB_IDS          0x12B0u
#define OVL_ML_AT       0x08E9B800u
#define OVL_ML_ID       23u

/* Ids that only exist for the league once it releases them (PSP 0x08EA4160): 0x1155..0x11F4 are
 * reset unless a squad has them, 0x11F5..0x12A5 are the retired greats and 0x12A6.. come back
 * after retiring. State 0 = not out yet. */
#define ID_HELD 0x1155u

static md_player g_players[MD_MAX];

static const char *team_name(int team) {
    static char names[TEAM_COUNT][32];           /* one each: sorting holds two at a time */
    if (team < 0 || team >= TEAM_COUNT) return NULL;
    char *name = names[team];
    if (name[0]) return name;
    const uint32_t at = psp_read32(TEAM_TABLE + (uint32_t)team * 16);
    if (!at) return NULL;
    size_t i = 0;
    for (; i + 1 < sizeof names[0]; i++) {
        const uint8_t ch = psp_read8(at + (uint32_t)i);
        if (!ch) break;
        name[i] = (char)ch;
    }
    name[i] = 0;
    return name;
}

static int history_of(int id, const int16_t **v) { return pes6_ml_hist((uint32_t)id, v); }

static const int16_t *curve_of(int c) {
    return pes6_ml_dev_full_curves() ? pes6_ml_dev_curve(c) : NULL;
}

static int collect(void) {
    const uint32_t root = psp_read32(ML_ROOT_PTR);
    if (!root) return 0;
    static uint16_t team_of[DB_IDS];
    static uint8_t mine[DB_IDS];
    memset(team_of, 0xFF, sizeof team_of);
    memset(mine, 0, sizeof mine);
    const unsigned user = psp_read8(root + ML_USER_TEAM);
    for (unsigned t = 0; t < ML_TEAMS; t++) {
        const uint32_t ts = root + ML_TEAM_STRUCT + t * ML_TEAM_STRIDE;
        const uint16_t table = psp_read16(ts);
        for (unsigned k = 0; k < 32; k++) {
            const uint16_t id = psp_read16(ts + ML_ENTRIES + k * ML_ENTRY);
            if (!id || id >= DB_IDS) continue;
            if (t == user) mine[id] = 1;
            if (table < TEAM_COUNT) team_of[id] = table;
        }
    }
    static pes6_ml_dev_row last[64];
    const int nlast = pes6_ml_dev_rows(last, 64);
    int n = 0;
    for (uint32_t id = 1; id < DB_IDS && n < MD_MAX; id++) {
        const pes6_db_player *p = pes6_db_player_at(id);
        if (!p || !p->name[0]) continue;
        if (team_of[id] == MD_NO_TEAM && id >= ID_HELD &&
            !(psp_read8(root + ML_PLAYERS + id * 0x20 + 6) & 0x3F)) continue;
        md_player *m = &g_players[n++];
        memset(m, 0, sizeof *m);
        m->id = (uint16_t)id;
        m->team = team_of[id];
        m->mine = mine[id];
        m->nat = p->nationality;
        m->league = m->team == MD_NO_TEAM ? MD_NO_LEAGUE
                                          : (uint8_t)psp_read16(TEAM_TABLE + (uint32_t)m->team * 16 + 8);
        m->age = (uint8_t)(((p->age >> 1) & 0x1F) + PES6_ML_AGE_MIN);
        m->pos = (uint8_t)(p->position >> 4);
        const uint8_t cv = ((const uint8_t *)p)[0x56];
        m->curve = cv ? (uint8_t)(cv - 1) : 0;
        size_t o = 0;
        for (int k = 0; k < 16 && p->name[k] && o + 4 < sizeof m->name; k++) {   /* UTF-16 into UTF-8 */
            const unsigned ch = p->name[k];
            if (ch < 32 || (ch >= 127 && ch < 160) || (ch >= 0xD800 && ch < 0xE000)) m->name[o++] = ' ';
            else if (ch < 128) m->name[o++] = (char)ch;
            else if (ch < 0x800) { m->name[o++] = (char)(0xC0 | ch >> 6); m->name[o++] = (char)(0x80 | (ch & 0x3F)); }
            else { m->name[o++] = (char)(0xE0 | ch >> 12); m->name[o++] = (char)(0x80 | (ch >> 6 & 0x3F));
                   m->name[o++] = (char)(0x80 | (ch & 0x3F)); }
        }
        const pes6_ml_dev *r = m->mine ? pes6_ml_dev_find(id) : NULL;
        if (r) {
            m->growth = (int16_t)pes6_ml_dev_growth(r);
            int cat = r->cat, fatigue = r->fatigue;
            if (m->mine && pes6_ml_dev_train_card_get(id, &cat, &fatigue)) {
                m->cat = (uint8_t)cat;
                m->fatigue = (uint8_t)fatigue;
            } else {
                m->cat = r->cat;
                m->fatigue = r->fatigue;
            }
        }
        for (int k = 0; k < nlast; k++)
            if (last[k].id == id) { m->played = 1; m->rating = last[k].rating; m->gain = last[k].gain; }
    }
    return n;
}

static int train_available(void) { return pes6_ml_dev_train_available(); }
static int train_used(void) { return pes6_ml_dev_train_used(); }
static int train_apply(int action) {
    const int ok = pes6_ml_dev_train_action(action);
    if (ok) collect();
    return ok;
}
static int train_set_cat(int id, int category) {
    const int ok = pes6_ml_dev_train_set_category((uint32_t)id, category);
    if (ok) collect();
    return ok;
}
static void train_refresh(void) { collect(); }

void pes6_md_open_game(int tab) {
    md_data d = { g_players, collect(), curve_of, team_name, history_of,
                  train_available, train_used, train_apply, train_set_cat, train_refresh };
    if (!d.n) return;
    pes6_md_open(&d);
    pes6_md_show(tab);
    fprintf(stderr, "[ml_drawer] open: %d players\n", d.n);
}

/* ---- the hub --------------------------------------------------------------- */

/* The hub is the screen that draws the Master League's menu icons (S_TEXT entry 298,
 * ml_mainmenu03, 128x128): known by the shape of its alpha, either way up. */
static uint32_t g_hub_frame;
static int g_hub_seen;

static const uint32_t *hub_watch(uint64_t name, int w, int h, uint32_t addr, const uint32_t *(*base)(void)) {
    (void)addr;
    if (w != 128 || h != 128 || pes6_scene() != PES6_SCENE_ML) return NULL;
    static uint64_t known[32];
    static uint8_t is_hub[32];
    static int nknown;
    int k = 0;
    while (k < nknown && known[k] != name) k++;
    if (k == nknown) {
        const uint32_t *px = base();
        uint32_t v = 2166136261u;
        for (int i = 0; px && i < 128 * 128; i++) v = (v ^ (uint32_t)((px[i] >> 24) > 64)) * 16777619u;
        if (nknown == 32) nknown = 0;
        k = nknown++;
        known[k] = name;
        is_hub[k] = v == 0x148BF539u || v == 0xD7F5EEC5u;
        fprintf(stderr, "[ml_drawer] 128x128 in the Master League: %016llx alpha %08X%s\n", (unsigned long long)name,
                v, is_hub[k] ? " = hub icons" : "");
    }
    if (is_hub[k]) {
        g_hub_frame = pes6_scene_frame() | 1u;
        g_hub_seen = 1;
    }
    return NULL;
}

void pes6_md_watch(void) { pes6_ge_add_tex_swap(hub_watch); }   /* adding twice does nothing */

/* The handle shows only on the Master League's main menu, while its icons are on screen. */
int pes6_md_hub(void) {
    if (!psp_mem.ram || pes6_scene() != PES6_SCENE_ML) return 0;
    if (psp_read32(OVL_ML_AT) != PES6_MWO3_MAGIC || psp_read32(OVL_ML_AT + 4) != OVL_ML_ID) return 0;
    if (!g_hub_seen) return 0;                    /* only where the hub's icons are being drawn */
    return pes6_scene_frame() - g_hub_frame + 1u < 8u;
}
