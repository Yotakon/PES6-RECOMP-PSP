/* PES6PORT — kits from the mods, the way Kitserver 6 does it (docs/45).
 *
 * A version may carry, next to the game's own files:
 *
 *   mods/<id>/uni/map.txt                 <team id>,"<folder>"
 *   mods/<id>/uni/<folder>/<pa|pb|ga|gb>/ all.png | shirt.png   (the kit, any size; 512x256 is the
 *                                          Kitserver layout, the game's is 256x128: it is reduced)
 *                                          [<name>-gloves.png: the keeper's gloves]
 *                                          config.txt      (the keys of Kitserver 6: model, collar,
 *                                                           radar.color, shorts.color, name.*,
 *                                                           *.number.location, logo.location)
 *
 * As in Kitserver, no game file is touched: the images are put in place of the texels the game
 * binds (ge.c asks its swap hooks at every bind) and the kit attributes go into the team database
 * in RAM (KITPACKINFO, 62 B a kit, the same record as the PC's).
 *
 * Which kit a texture is: the port sees the 0_text.afs reads (psp_io_disc_read_notify), so an
 * entry 5606 + 12*team + 3*slot tells the kit, and the next textures bound at that moment (the
 * 256x128 kit, its 128x64 far copy, the 64x128 gloves) are that kit's. The address is remembered
 * (Kitserver's kservProcessKit does the same with its decBuf), so later frames need no state.
 *
 * Numbers and fonts (entries +1/+2 of each slot, with the shorts palettes) are phase 2. */
#include "kits.h"

#include "ge.h"
#include "pes6_game.h"
#include "png.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KIT_FIRST   5606             /* 0_text.afs: 12 entries a team, 277 teams (docs/45) */
#define FILES_TEAM  12
#define TEAMS       277
#define DB_NAT      0x0992E310u      /* team database in RAM: 64 of 352 B, then 140 of 544 B */
#define DB_NAT_SIZE 352u
#define DB_CLUB     0x09933B10u
#define DB_CLUB_SIZE 544u
#define DB_CLUB_MAX 204

/* KITINFO (62 B, kserv.h of Kitserver 6). */
#define KI_SHIRT0  0x00              /* shirtColors[0]: the radar colour */
#define KI_SHORTS0 0x0A              /* shortsColors[0]: the shorts colour */
#define KI_COLLAR  0x2A
#define KI_NAME_LOC    0x32
#define KI_NAME_SHAPE  0x34
#define KI_SHIRT_NUM   0x36
#define KI_SHORTS_NUM  0x37
#define KI_LOGO        0x38
#define KI_KITTYPE     0x3A
#define KI_MODEL       0x3C

typedef struct {
    int set;                          /* which keys the config.txt defined */
    int model, collar;
    int radar[3], shorts[3];
    int name_loc, name_shape, shirt_num, shorts_num, logo;
} kitcfg;

#define CFG_MODEL 1
#define CFG_COLLAR 2
#define CFG_RADAR 4
#define CFG_SHORTS 8
#define CFG_NAME_LOC 16
#define CFG_NAME_SHAPE 32
#define CFG_SHIRT_NUM 64
#define CFG_SHORTS_NUM 128
#define CFG_LOGO 256

enum { PART_KIT = 0, PART_FAR, PART_GLOVES };

typedef struct {
    int team, slot;                   /* slot 0..3 = ga, gb, pa, pb */
    int state;                        /* 0 not tried, 1 loaded, -1 no image */
    int cfg_loaded;
    kitcfg cfg;
    pes6_img tex, gloves;
    pes6_img small[3];                /* 256x128, 128x64, 64x128 */
    int small_ok[3];
} kit;

typedef struct { uint32_t addr; int w, h, team, slot, part; } bindmap;
typedef struct { uint32_t off, len; } afs_ent;      /* a member of 0_text.afs, from its directory */

static struct {
    int inited, on, log;
    unsigned char applied[TEAMS];     /* its KITINFO was written for this match */
    char dir[600];                    /* mods/<id>/uni */
    struct { int id; char folder[224]; } *teams;
    int nteams;
    kit kits[TEAMS * 4];              /* by team*4 + slot; only touched when the map has the team */
    bindmap map[64];
    int nmap;
    int pend_team, pend_slot;         /* the kit whose entries were just read */
    uint32_t scene;
    int64_t afs_off;                  /* 0_text.afs in the image */
    afs_ent *tab;
    uint32_t ntab;
} K = { .pend_team = -1, .pend_slot = -1 };

/* ---- small helpers ------------------------------------------------------ */

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
    if (*s == '"') {                            /* "value" */
        s++;
        e = strchr(s, '"');
        if (e) *e = 0;
    }
    return s;
}

static int hexcolor(const char *v, int c[3]) {
    unsigned r, g, b;
    if (sscanf(v, "%2x%2x%2x", &r, &g, &b) != 3) return 0;
    c[0] = (int)r; c[1] = (int)g; c[2] = (int)b;
    return 1;
}

/* 0x8000 | red | green << 5 | blue << 10: what Kitserver's SetKitInfo writes (kserv_std.cpp). */
static uint16_t kit_color(const int c[3]) {
    return (uint16_t)(0x8000u | ((unsigned)c[0] >> 3) | (((unsigned)c[1] >> 3) << 5) | (((unsigned)c[2] >> 3) << 10));
}

/* ---- config.txt --------------------------------------------------------- */

static void cfg_read(kitcfg *c, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = trim(line), *val = trim(eq + 1);
        if (!*key || !*val) continue;
        if (!strcmp(key, "model") && isdigit((unsigned char)*val)) {
            c->model = atoi(val);
            c->set |= CFG_MODEL;
        } else if (!strcmp(key, "collar")) {
            c->collar = strcmp(val, "yes") ? 1 : 0;      /* Kitserver: 0 only for "yes" */
            c->set |= CFG_COLLAR;
        } else if (!strcmp(key, "radar.color") && hexcolor(val, c->radar)) {
            c->set |= CFG_RADAR;
        } else if (!strcmp(key, "shorts.color") && hexcolor(val, c->shorts)) {
            c->set |= CFG_SHORTS;
        } else if (!strcmp(key, "name.location")) {
            c->name_loc = !strcmp(val, "top") ? 1 : !strcmp(val, "bottom") ? 2 : 0;
            c->set |= CFG_NAME_LOC;
        } else if (!strcmp(key, "name.shape")) {
            c->name_shape = !strcmp(val, "type2") ? 1 : !strcmp(val, "type3") ? 2 : 0;
            c->set |= CFG_NAME_SHAPE;
        } else if (!strcmp(key, "shirt.number.location")) {
            c->shirt_num = !strcmp(val, "center") ? 1 : !strcmp(val, "topright") ? 2 : 0;
            c->set |= CFG_SHIRT_NUM;
        } else if (!strcmp(key, "shorts.number.location")) {
            c->shorts_num = !strcmp(val, "left") ? 1 : !strcmp(val, "right") ? 2 : !strcmp(val, "both") ? 3 : 0;
            c->set |= CFG_SHORTS_NUM;
        } else if (!strcmp(key, "logo.location")) {
            c->logo = !strcmp(val, "top") ? 1 : !strcmp(val, "bottom") ? 2 : 0;
            c->set |= CFG_LOGO;
        }
        /* numbers, *.folder, mask, overlay, description: phase 2 (or not used yet) */
    }
    fclose(f);
}

/* ---- uni/map.txt and the kit images ------------------------------------- */

static void teams_read(void) {
    char path[700];
    snprintf(path, sizeof path, "%s/map.txt", K.dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[400];
    int cap = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p < '0' || *p > '9') continue;
        const int id = atoi(p);
        char *comma = strchr(p, ',');
        if (!comma || id < 0 || id >= TEAMS) continue;
        char *folder = trim(comma + 1);
        if (!*folder) continue;
        if (K.nteams == cap) {
            cap = cap ? cap * 2 : 64;
            void *n = realloc(K.teams, sizeof *K.teams * (size_t)cap);
            if (!n) break;
            K.teams = n;
        }
        K.teams[K.nteams].id = id;
        snprintf(K.teams[K.nteams].folder, sizeof K.teams[0].folder, "%s", folder);
        K.nteams++;
    }
    fclose(f);
    fprintf(stderr, "[kits] %d team(s) from %s\n", K.nteams, path);
}

static const char *team_folder(int team) {
    for (int i = 0; i < K.nteams; i++)
        if (K.teams[i].id == team) return K.teams[i].folder;
    return NULL;
}

/* The kit's image: all.png or shirt.png (Kitserver's order: shirt first, then all). */
static int kit_cfg_load(int team, int slot) {
    kit *k = &K.kits[team * 4 + slot];
    if (k->cfg_loaded) return 1;
    k->cfg_loaded = 1;
    const char *folder = team_folder(team);
    if (!folder) return 0;
    char path[900];
    snprintf(path, sizeof path, "%s/%s/%s/config.txt", K.dir, folder, (const char *[]){ "ga", "gb", "pa", "pb" }[slot]);
    cfg_read(&k->cfg, path);
    return 1;
}

static int file_ok(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static int kit_load(int team, int slot) {
    kit *k = &K.kits[team * 4 + slot];
    if (k->state) return k->state > 0;
    k->state = -1;
    k->team = team;
    k->slot = slot;
    const char *folder = team_folder(team);
    if (!folder) return 0;
    kit_cfg_load(team, slot);
    static const char *const names[] = { "shirt.png", "all.png" };
    char path[900];
    int ok = 0;
    for (int i = 0; i < 2 && !ok; i++) {
        snprintf(path, sizeof path, "%s/%s/%s/%s", K.dir, folder, (const char *[]){ "ga", "gb", "pa", "pb" }[slot],
                 names[i]);
        if (!file_ok(path)) continue;
        k->tex.px = pes6_png_load(path, &k->tex.w, &k->tex.h);
        ok = k->tex.px != NULL;
    }
    if (!ok) {
        if (K.log) fprintf(stderr, "[kits] team %d: no image for %s\n", team,
                           (const char *[]){ "ga", "gb", "pa", "pb" }[slot]);
        return 0;
    }
    if (slot < 2) {                                  /* keepers: the gloves, if the mod brings them */
        static const char *const gnames[] = { "shirt-gloves.png", "all-gloves.png", "gloves.png" };
        for (int i = 0; i < 3 && !k->gloves.px; i++) {
            snprintf(path, sizeof path, "%s/%s/%s/%s", K.dir, folder,
                     (const char *[]){ "ga", "gb", "pa", "pb" }[slot], gnames[i]);
            if (file_ok(path)) k->gloves.px = pes6_png_load(path, &k->gloves.w, &k->gloves.h);
        }
    }
    k->state = 1;
    if (K.log)
        fprintf(stderr, "[kits] team %d %s: %dx%d image%s\n", team, (const char *[]){ "ga", "gb", "pa", "pb" }[slot],
                k->tex.w, k->tex.h, k->gloves.px ? " + gloves" : "");
    return 1;
}

/* The image of one of the kit's textures, at the size the game binds it. */
static const uint32_t *kit_image(int team, int slot, int part, int w, int h) {
    kit *k = &K.kits[team * 4 + slot];
    if (!kit_load(team, slot)) return NULL;
    const pes6_img *src = part == PART_GLOVES ? &k->gloves : &k->tex;
    if (!src->px) return NULL;
    if (src->w == w && src->h == h) return src->px;
    if (!k->small_ok[part]) {
        memset(&k->small[part], 0, sizeof k->small[part]);
        k->small_ok[part] = pes6_img_resize(src, &k->small[part], w, h);
        if (!k->small_ok[part]) return NULL;
    }
    return k->small[part].px;
}

/* ---- the team database: KITPACKINFO ------------------------------------- */

static int slot_index(int slot) {                     /* KITPACKINFO order: gkHome, plHome, gkAway, plAway */
    static const int idx[4] = { 0, 2, 1, 3 };
    return idx[slot & 3];
}

static uint32_t team_db(int team) {
    if (team < 64) return DB_NAT + (uint32_t)team * DB_NAT_SIZE;
    if (team < DB_CLUB_MAX) return DB_CLUB + (uint32_t)(team - 64) * DB_CLUB_SIZE;
    return 0;
}

static void kitinfo_write(int team, int slot, const kitcfg *c) {
    const uint32_t base = team_db(team);
    if (!base) return;
    uint32_t at = base + (uint32_t)slot_index(slot) * 62u;
    psp_write8(at + KI_KITTYPE, 1);                     /* the game treats it as an edited kit */
    if (c->set & CFG_MODEL) psp_write8(at + KI_MODEL, (uint8_t)c->model);
    if (c->set & CFG_COLLAR) psp_write8(at + KI_COLLAR, (uint8_t)c->collar);
    if (c->set & CFG_NAME_LOC) psp_write8(at + KI_NAME_LOC, (uint8_t)c->name_loc);
    if (c->set & CFG_NAME_SHAPE) psp_write8(at + KI_NAME_SHAPE, (uint8_t)c->name_shape);
    if (c->set & CFG_SHIRT_NUM) psp_write8(at + KI_SHIRT_NUM, (uint8_t)c->shirt_num);
    if (c->set & CFG_SHORTS_NUM) psp_write8(at + KI_SHORTS_NUM, (uint8_t)c->shorts_num);
    if (c->set & CFG_LOGO) psp_write8(at + KI_LOGO, (uint8_t)c->logo);
    if (c->set & CFG_RADAR) {
        const uint16_t v = kit_color(c->radar);
        psp_write8(at + KI_SHIRT0, (uint8_t)(v & 0xFF));
        psp_write8(at + KI_SHIRT0 + 1, (uint8_t)(v >> 8));
    }
    if (c->set & CFG_SHORTS) {
        const uint16_t v = kit_color(c->shorts);
        psp_write8(at + KI_SHORTS0, (uint8_t)(v & 0xFF));
        psp_write8(at + KI_SHORTS0 + 1, (uint8_t)(v >> 8));
    }
}

/* A team of the map: its attributes (the images are read when the game binds them). */
static void db_apply(int team) {
    if (!team_folder(team)) return;
    for (int slot = 0; slot < 4; slot++) {
        kit_cfg_load(team, slot);
        kitinfo_write(team, slot, &K.kits[team * 4 + slot].cfg);
    }
}

/* ---- 0_text.afs: which entry a disc read is ----------------------------- */

static int afs_table(void) {
    if (K.tab) return 1;
    int64_t size;
    if (psp_io_disc_extent("PSP_GAME/USRDIR/0_text.afs", &K.afs_off, &size) != 0) return 0;
    uint8_t head[0x8000];
    uint32_t first = 0;
    const int cap = 16;                                  /* the directory: up to 16 x 32 KB */
    afs_ent *tab = NULL;
    uint32_t n = 0;
    for (int slot = 0; slot < cap; slot++) {
        if (psp_io_disc_read("PSP_GAME/USRDIR/0_text.afs", (int64_t)slot * sizeof head, head, sizeof head) != 0) break;
        for (int i = 0; i + 8 <= (int)sizeof head; i += 8) {
            uint32_t s, l;
            memcpy(&s, head + i, 4);
            memcpy(&l, head + i + 4, 4);
            if (!l) continue;
            if (!first) first = s;
            void *p = realloc(tab, sizeof *tab * (n + 1));
            if (!p) { free(tab); return 0; }
            tab = p;
            tab[n].off = s * 2048u;
            tab[n].len = l * 2048u;
            n++;
        }
        if (first && (uint32_t)(slot + 1) * sizeof head >= first * 2048u) break;
    }
    K.tab = tab;
    K.ntab = n;
    return n > 0;
}

/* The entry a read belongs to, or -1. */
static int afs_entry(int64_t pos) {
    if (!afs_table()) return -1;
    const int64_t rel = pos - K.afs_off;
    if (rel < 0) return -1;
    uint32_t lo = 0, hi = K.ntab;
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (K.tab[mid].off <= (uint32_t)rel) lo = mid + 1;
        else hi = mid;
    }
    if (!lo) return -1;
    const uint32_t i = lo - 1;
    return ((uint64_t)rel < (uint64_t)K.tab[i].off + K.tab[i].len) ? (int)i : -1;
}

/* psprecomp's io layer calls this for every read of the disc image (hle/iofilemgr.c). */
void psp_io_disc_read_notify(int64_t pos, size_t n) {
    if (!K.on || !n) return;
    const int entry = afs_entry(pos);
    if (entry < KIT_FIRST || entry > KIT_FIRST + TEAMS * FILES_TEAM - 1) return;
    const int rel = entry - KIT_FIRST, team = rel / FILES_TEAM, slot = rel % FILES_TEAM / 3, kind = rel % 3;
    if (team >= 0 && team < TEAMS && !K.applied[team]) {   /* the attributes, before this match's kits */
        K.applied[team] = 1;
        db_apply(team);
    }
    if (kind) return;                                      /* numbers and fonts: phase 2 */
    K.pend_team = team;
    K.pend_slot = slot;
    if (K.log) fprintf(stderr, "[kits] read entry %d: team %d %s\n", entry, team,
                       (const char *[]){ "ga", "gb", "pa", "pb" }[slot]);
}

/* ---- the texture swap (ge.c) ------------------------------------------- */

static void map_clear(void) { K.nmap = 0; }

static bindmap *map_find(uint32_t addr, int w, int h) {
    for (int i = 0; i < K.nmap; i++)
        if (K.map[i].addr == addr && K.map[i].w == w && K.map[i].h == h) return &K.map[i];
    return NULL;
}

static int part_of(int w, int h) {
    if (w == 256 && h == 128) return PART_KIT;
    if (w == 128 && h == 64) return PART_FAR;
    if (w == 64 && h == 128) return PART_GLOVES;
    return -1;
}

static const uint32_t *kits_swap(uint64_t name, int w, int h, uint32_t addr, const uint32_t *(*base)(void)) {
    (void)name;
    (void)base;
    if (!K.on) return NULL;
    const uint32_t scene = pes6_scene();
    if (scene != K.scene) {
        /* Leaving for a menu or the kit load of another match: what was learnt there is not valid.
         * Inside the match (8, or 15 in WIRELESS) the textures keep their addresses. */
        if (scene < 8 || (scene > 8 && scene != 15)) {
            map_clear();
            if (scene <= 5) memset(K.applied, 0, sizeof K.applied);
        }
        K.scene = scene;
    }
    const int part = part_of(w, h);
    if (part < 0) return NULL;
    bindmap *e = map_find(addr, w, h);
    if (!e) {
        if (K.pend_team < 0) return NULL;
        if (K.nmap == (int)(sizeof K.map / sizeof K.map[0])) return NULL;
        e = &K.map[K.nmap++];
        e->addr = addr;
        e->w = w;
        e->h = h;
        e->team = K.pend_team;
        e->slot = K.pend_slot;
        e->part = part;
    }
    return kit_image(e->team, e->slot, e->part, w, h);
}

/* ---- init --------------------------------------------------------------- */

void pes6_kits_init(const char *mods_dir, const char *id) {
    if (K.inited) return;
    K.inited = 1;
    const char *off = getenv("PES6_KITS");
    if (off && *off == '0') return;
    K.log = getenv("PES6_KIT_LOG") != NULL;
    if (!id || !*id) return;                             /* the original game: no mods of its own */
    snprintf(K.dir, sizeof K.dir, "%s/%s/uni", mods_dir && *mods_dir ? mods_dir : "mods", id);
    teams_read();
    if (!K.nteams) return;
    K.on = 1;
    K.pend_team = K.pend_slot = -1;
    K.scene = pes6_scene();
    pes6_ge_add_tex_swap(kits_swap);
    fprintf(stderr, "[kits] %s: %d team(s)\n", K.dir, K.nteams);
}
