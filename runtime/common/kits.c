/* PES6PORT — kits from the mods, the way Kitserver 6 does it (docs/45).
 *
 * A version may carry, next to the game's own files:
 *
 *   mods/<id>/uni/map.txt                 <team id>,"<folder>"
 *   mods/<id>/uni/<folder>/<pa|pb|ga|gb>/ all.png | shirt.png   (the kit, any size; 512x256 is the
 *                                          Kitserver layout, the game's is 256x128: it is reduced)
 *                                          [shirt|all-gloves.png: the keeper's gloves]
 *                                          [numbers.png: the shirt numbers, 256x128 4-bit in the game]
 *                                          [font.png: the name letters, 256x64 4-bit in the game]
 *                                          config.txt      (the keys of Kitserver 6: model, collar,
 *                                                           radar.color, shorts.color, name.*,
 *                                                           *.number.location, logo.location,
 *                                                           numbers, shorts.num-pal[.<slot>])
 *
 * As in Kitserver, no game file is touched: the images are put in place of the texels the game
 * binds (ge.c asks its swap hooks at every bind) and the kit attributes go into the team database
 * in RAM (KITPACKINFO, 62 B a kit, the same record as the PC's).
 *
 * Which texture is which: the port sees the 0_text.afs reads (psp_io_disc_read_notify), so an
 * entry 5606 + 12*team + 3*slot + {0 kit, 1 numbers, 2 font} tells it. The size (with the texture
 * format: 4 bits for numbers and fonts, 8 for kits) chooses the image, and the combination
 * address+size is remembered (Kitserver's kservProcessKit does the same with its decBuf), so later
 * frames need no state.
 *
 * Numbers, as in Kitserver: the game's pack has the digits and two extra 16-colour palettes for the
 * shorts numbers. The shorts binds (same texels, other CLUT) are recognised by comparing the bound
 * palette with the game's own: a mod's shorts palette (shorts.num-pal) colours them instead. */
#include "kits.h"
#include "kserv.h"

#include "ge.h"
#include "pes6_game.h"
#include "png.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <ctype.h>
#include <dirent.h>
#include <strings.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define KIT_FIRST   5606             /* 0_text.afs: 12 entries a team, 277 teams (docs/45) */
#define FILES_TEAM  12
#define TEAMS       277
#define DB_NAT      0x0992E310u      /* team database in RAM: 64 of 352 B, then 140 of 544 B */
#define DB_NAT_SIZE 352u
#define DB_CLUB     0x09933B10u
#define DB_CLUB_SIZE 544u
#define DB_CLUB_MAX 204
#define AFS_PATH    "PSP_GAME/USRDIR/0_text.afs"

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
    char numbers[200];                /* the numbers image, relative to the kit folder */
    char shorts_pal[200];             /* shorts.num-pal of this kit */
    char shirt_pal[200];              /* shirt.num-pal */
    char description[48];             /* the label of an extra kit on the strip screen */
    char shirt_folder[120], shorts_folder[120], socks_folder[120];   /* *.folder of Kitserver */
    char mask[200], overlay[200];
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
enum { KIND_KIT = 0, KIND_NUM, KIND_FONT };

typedef struct {
    int team, slot;                   /* slot 0..3 = ga, gb, pa, pb */
    int state;                        /* 0 not tried, 1 loaded, -1 no image */
    int cfg_loaded;
    kitcfg cfg;
    int source;                       /* 1 = PNG de mods/uni, 2 = kit licenciado de kits.p6pak */
    pes6_img tex, far_img, gloves;
    int far_state, gloves_state;      /* 0 not tried, 1 loaded, -1 none (PAK por parte) */
    pes6_img small[3];                /* 256x128, 128x64, 64x128 */
    int small_ok[3];
    pes6_img font;                    /* already at the game's size (256x64) */
    uint8_t *num_idx;                 /* the numbers, 256x128 palette indices */
    uint32_t num_pal[2][16];          /* their colours on the shirt and on the shorts */
    int num_state, font_state;        /* 0 not tried, 1 loaded, -1 none */
    char name[64];                    /* its folder: ga, gb, pa, pb or an extra one */
    pes6_img shorts, socks, mask, overlay;   /* the parts of a Kitserver kit (optional) */
    int parts_state;                  /* 0 not tried, 1 read, -1 none */
} kit;

#define EXTRAS 16
/* A team of map.txt. Its extra kits are the folders p* (players) and g* (keepers) besides pa, pb, ga
 * and gb, as in Kitserver 6; `pick` is the one chosen on the strip screen (0: the game's). */
typedef struct {
    int id;
    char folder[224];
    int scanned, n[2], pick[2], strip;                 /* [0] players, [1] keepers */
    char extra[2][EXTRAS][64];
    kit *alt[2][EXTRAS][2];                           /* loaded when first chosen: 1st and 2nd slot */
    struct { int ok; uint8_t orig[62], written[62]; } db[4];
} mteam;

typedef struct { uint32_t addr; int w, h, team, slot, kind, part; uint32_t sig; int model; } bindmap;
typedef struct { uint32_t off, len; } afs_ent;      /* a member of 0_text.afs, from its directory */

/* Entradas de assets/kits.p6pak (P6PAK v1, docs/82 y docs/84):
 *   7 KIT       legado PS2: P6TX fmt=8 (partes 0 kit, 1 lejos, 2 guantes).
 *   8 KIT_PNG   PC: bytes PNG exactos (partes 0 kit, 2 guantes).
 *   9 KIT_CFG   config.txt original del kit (texto).
 *  10 KIT_ASSET PNG exacto de fuente, numeros, paletas, mascara u overlay (rol en los 4 bits bajos). */
typedef struct { uint32_t id, type, flags, off, size, crc, res; } pak_kit;
#define KIT_PAK "P6PK"
#define KIT_PAK_TYPE 7u
#define KIT_PNG_TYPE 8u
#define KIT_CFG_TYPE 9u
#define KIT_ASSET_TYPE 10u
#define KIT_PAK_ID(team, slot, part) ((KIT_PAK_TYPE << 24) | ((uint32_t)(team) << 12) | ((uint32_t)(slot) << 4) | (uint32_t)(part))
#define KIT_PNG_ID(team, slot, part) ((KIT_PNG_TYPE << 24) | ((uint32_t)(team) << 12) | ((uint32_t)(slot) << 4) | (uint32_t)(part))
#define KIT_CFG_ID(team, slot) ((KIT_CFG_TYPE << 24) | ((uint32_t)(team) << 12) | ((uint32_t)(slot) << 4))
#define KIT_ASSET_ID(team, slot, role) ((KIT_ASSET_TYPE << 24) | ((uint32_t)(team) << 12) | ((uint32_t)(slot) << 4) | (uint32_t)(role))
enum { KIT_ASSET_FONT = 0, KIT_ASSET_NUMBERS, KIT_ASSET_SHIRT_PAL, KIT_ASSET_SHORTS_PAL, KIT_ASSET_MASK, KIT_ASSET_OVERLAY };

static struct {
    int inited, on, log;
    unsigned char applied[TEAMS];     /* its KITINFO was written for this match */
    char dir[600];                    /* mods/<id>/uni */
    char pak_path[1200];              /* assets/kits.p6pak (o PES6_KITS_PAK) */
    pak_kit *pak;
    uint32_t npak;                    /* entradas type=7 del PAK */
    mteam *teams;
    int nteams;
    kit kits[TEAMS * 4];              /* by team*4 + slot; only touched when the map has the team */
    bindmap map[64];
    int nmap;
    int pend_team, pend_slot, pend_kind;   /* the entry whose textures are about to be bound */
    struct nref { int ok, idx; uint32_t colour; } nref[TEAMS * 4], last_nref;  /* a digit of the numbers
                                          entry and its colour: tells the shirt binds from the shorts */
    uint32_t scene;
    uint32_t bound_addr;              /* textura de kit enlazada por el GE (VRAM & 0x1FFFFF) */
    int bound_model;                  /* modelo KITINFO de ese kit, -1 si no es kit */
    int64_t afs_off;                  /* 0_text.afs in the image */
    afs_ent *tab;
    uint32_t ntab;
} K = { .pend_team = -1, .pend_slot = -1, .pend_kind = -1, .bound_model = -1 };


static const char *const SLOTS[4] = { "ga", "gb", "pa", "pb" };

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

/* A path of a config.txt (Windows backslashes and "..") inside the mod, from the kit folder. */
static void mod_path(char *out, size_t cap, const char *folder, const char *slot, const char *rel) {
    char base[700];
    snprintf(base, sizeof base, "%s/%s/%s", K.dir, folder, slot);
    snprintf(out, cap, "%s/%s", base, rel);
    for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
    for (;;) {                                   /* resolve "/../" */
        char *up = strstr(out, "/../");
        if (!up) break;
        char *start = up;
        while (start > out && start[-1] != '/') start--;
        if (start == out) break;
        memmove(start, up + 4, strlen(up + 4) + 1);
    }
    char *dot = strstr(out, "/./");
    if (dot) memmove(dot, dot + 2, strlen(dot + 2) + 1);
}

/* ---- config.txt --------------------------------------------------------- */

static void cfg_line(kitcfg *c, char *line, const char *kitname) {
    {
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *eq = strchr(line, '=');
        if (!eq) return;
        *eq = 0;
        char *key = trim(line), *val = trim(eq + 1);
        if (!*key || !*val) return;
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
        } else if (!strcmp(key, "shirt.folder")) {
            snprintf(c->shirt_folder, sizeof c->shirt_folder, "%s", val);
        } else if (!strcmp(key, "shorts.folder")) {
            snprintf(c->shorts_folder, sizeof c->shorts_folder, "%s", val);
        } else if (!strcmp(key, "socks.folder")) {
            snprintf(c->socks_folder, sizeof c->socks_folder, "%s", val);
        } else if (!strcmp(key, "mask")) {
            snprintf(c->mask, sizeof c->mask, "%s", val);
        } else if (!strcmp(key, "overlay")) {
            snprintf(c->overlay, sizeof c->overlay, "%s", val);
        } else if (!strcmp(key, "numbers")) {
            snprintf(c->numbers, sizeof c->numbers, "%s", val);
        } else if (!strcmp(key, "shirt.num-pal")) {
            snprintf(c->shirt_pal, sizeof c->shirt_pal, "%s", val);
        } else if (!strcmp(key, "description")) {
            snprintf(c->description, sizeof c->description, "%s", val);
        } else if (!strcmp(key, "shorts.num-pal")) {
            snprintf(c->shorts_pal, sizeof c->shorts_pal, "%s", val);
        } else if (!strncmp(key, "shorts.num-pal.", 15) && !strcmp(key + 15, kitname)) {
            snprintf(c->shorts_pal, sizeof c->shorts_pal, "%s", val);
        }
    }
}

/* A config.txt of the mod. */
static void cfg_read(kitcfg *c, const char *path, const char *kitname) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) cfg_line(c, line, kitname);
    fclose(f);
}

/* El mismo parser sobre un buffer (config.txt del kit PC dentro del PAK). */
static void cfg_parse_buf(kitcfg *c, char *buf, const char *kitname) {
    for (char *p = buf; p && *p;) {
        char *line = p;
        char *nl = strchr(p, '\n');
        if (nl) { *nl = 0; p = nl + 1; }
        else p += strlen(p);
        cfg_line(c, line, kitname);
    }
}

/* PES6_KIT_INFO="key=value;key=value": the same keys from the environment, over the config.txt (to
 * try attributes without editing the mod; the CI's KITINFO test uses it). */
static void cfg_env(kitcfg *c, const char *kitname) {
    const char *e = getenv("PES6_KIT_INFO");
    if (!e || !*e) return;
    char buf[512];
    snprintf(buf, sizeof buf, "%s", e);
    for (char *save, *tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(NULL, ";", &save)) cfg_line(c, tok, kitname);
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
        if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;          /* the BOM of a Windows editor */
        while (*p == ' ' || *p == '\t') p++;
        if (*p < '0' || *p > '9') continue;
        const int id = atoi(p);
        char *comma = strchr(p, ',');
        if (!comma || id < 0 || id >= TEAMS) continue;
        char *folder = trim(comma + 1);
        if (!*folder) continue;
        for (char *q = folder; *q; q++) if (*q == '\\') *q = '/';   /* Kitserver maps use backslashes */
        if (K.nteams == cap) {
            cap = cap ? cap * 2 : 64;
            void *n = realloc(K.teams, sizeof *K.teams * (size_t)cap);
            if (!n) break;
            K.teams = n;
        }
        memset(&K.teams[K.nteams], 0, sizeof *K.teams);
        K.teams[K.nteams].strip = -1;
        K.teams[K.nteams].id = id;
        snprintf(K.teams[K.nteams].folder, sizeof K.teams[0].folder, "%s", folder);
        K.nteams++;
    }
    fclose(f);
    fprintf(stderr, "[kits] %d team(s) from %s\n", K.nteams, path);
}

static mteam *team_row(int team) {
    for (int i = 0; i < K.nteams; i++)
        if (K.teams[i].id == team) return &K.teams[i];
    return NULL;
}

static const char *team_folder(int team) {
    const mteam *t = team_row(team);
    return t ? t->folder : NULL;
}

static int file_ok(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static int cmp_name(const void *a, const void *b) { return strcasecmp(a, b); }

static void extras_scan(mteam *t) {
    if (t->scanned) return;
    t->scanned = 1;
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", K.dir, t->folder);
    DIR *d = opendir(path);
    if (!d) return;
    for (struct dirent *e; (e = readdir(d)); ) {
        const char *n = e->d_name;
        const int group = n[0] == 'p' ? 0 : n[0] == 'g' ? 1 : -1;
        if (group < 0 || strlen(n) >= sizeof t->extra[0][0] || t->n[group] == EXTRAS) continue;
        if (!strcmp(n, "pa") || !strcmp(n, "pb") || !strcmp(n, "ga") || !strcmp(n, "gb")) continue;
        static const char *const must[] = { "config.txt", "shirt.png", "all.png" };
        for (int i = 0; i < 3; i++) {
            snprintf(path, sizeof path, "%s/%s/%s/%s", K.dir, t->folder, n, must[i]);
            if (!file_ok(path)) continue;
            strcpy(t->extra[group][t->n[group]++], n);
            break;
        }
    }
    closedir(d);
    for (int g = 0; g < 2; g++) qsort(t->extra[g], (size_t)t->n[g], sizeof t->extra[g][0], cmp_name);
}

/* The kit the mod gives one of the four slots of a team now: its own folder or the extra one chosen. */
static kit *kit_of(int team, int slot) {
    kit *k = &K.kits[team * 4 + slot];
    mteam *t = team_row(team);
    const int group = slot < 2, pick = t ? t->pick[group] : 0;
    if (pick) {
        kit **alt = &t->alt[group][pick - 1][slot & 1];
        if (!*alt) *alt = calloc(1, sizeof **alt);
        if (*alt) k = *alt;
    }
    if (!*k->name) {
        k->team = team;
        k->slot = slot;
        snprintf(k->name, sizeof k->name, "%s", pick && k != &K.kits[team * 4 + slot] ? t->extra[group][pick - 1]
                                                                                      : SLOTS[slot]);
    }
    return k;
}

static int pak_cfg_read(int team, int slot, kitcfg *c, const char *kitname);

static int kit_cfg_load(int team, int slot) {
    kit *k = kit_of(team, slot);
    if (k->cfg_loaded) return 1;
    k->cfg_loaded = 1;
    const char *folder = team_folder(team);
    if (folder) {
        char path[900];
        snprintf(path, sizeof path, "%s/%s/%s/config.txt", K.dir, folder, k->name);
        cfg_read(&k->cfg, path, k->name);
    } else {
        pak_cfg_read(team, slot, &k->cfg, k->name);
    }
    cfg_env(&k->cfg, k->name);
    return 1;
}

/* ---- kits licenciados de PS2: assets/kits.p6pak (docs/82) ---------------- */

static uint32_t kit_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void pak_index_load(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return; }
    const long flen = ftell(f);
    uint8_t h[16];
    if (flen < 16 || fseek(f, 0, SEEK_SET) != 0 || fread(h, 1, 16, f) != 16 ||
        memcmp(h, "P6PK", 4) || kit_rd32(h + 4) != 1) {
        fprintf(stderr, "[kits] %s: no es un P6PAK v1 valido\n", path);
        fclose(f);
        return;
    }
    const uint32_t n = kit_rd32(h + 8);
    const uint64_t idx_end = 16ull + (uint64_t)n * 32ull;
    if (n > 65536u || idx_end > (uint64_t)flen) {
        fprintf(stderr, "[kits] %s: indice P6PAK invalido\n", path);
        fclose(f);
        return;
    }
    uint8_t *idx = n ? malloc((size_t)n * 32u) : NULL;
    if (n && (!idx || fread(idx, 1, (size_t)n * 32u, f) != (size_t)n * 32u)) {
        fprintf(stderr, "[kits] %s: no puedo leer el indice P6PAK\n", path);
        free(idx);
        fclose(f);
        return;
    }
    pak_kit *list = NULL;
    uint32_t cnt = 0, cap = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = idx + 32u * i;
        const uint32_t id = kit_rd32(e), type = kit_rd32(e + 4), flags = kit_rd32(e + 8);
        const uint32_t off = kit_rd32(e + 12), size = kit_rd32(e + 16), crc = kit_rd32(e + 20);
        const uint32_t ver = kit_rd32(e + 24), res = kit_rd32(e + 28);
        if (type != KIT_PAK_TYPE && type != KIT_PNG_TYPE && type != KIT_CFG_TYPE && type != KIT_ASSET_TYPE)
            continue;
        if (ver != 1 || (flags & ~1u) || off < idx_end || (uint64_t)off + size > (uint64_t)flen || !size) {
            fprintf(stderr, "[kits] %s: entrada de kit %08X invalida\n", path, id);
            continue;
        }
        if (cnt == cap) {
            const uint32_t nc = cap ? cap * 2 : 1024;
            pak_kit *q = realloc(list, (size_t)nc * sizeof *q);
            if (!q) break;
            list = q;
            cap = nc;
        }
        list[cnt].id = id;
        list[cnt].type = type;
        list[cnt].flags = flags;
        list[cnt].off = off;
        list[cnt].size = size;
        list[cnt].crc = crc;
        list[cnt].res = res;
        cnt++;
    }
    free(idx);
    fclose(f);
    free(K.pak);
    K.pak = list;
    K.npak = cnt;
    snprintf(K.pak_path, sizeof K.pak_path, "%s", path);
    if (!cnt) fprintf(stderr, "[kits] %s: sin entradas de kit\n", path);
}

static const pak_kit *pak_find(uint32_t id) {
    for (uint32_t i = 0; i < K.npak; i++)
        if (K.pak[i].id == id) return &K.pak[i];
    return NULL;
}

/* Lee una entrada del PAK (CRC, zlib si flags&1) y devuelve un buffer con NUL final. */
static int pak_load_data(const pak_kit *e, uint8_t **out, uint32_t *outlen) {
    if (out) *out = NULL;
    if (outlen) *outlen = 0;
    if (!e || !K.pak_path[0] || !e->size) return 0;
    uint8_t *buf = malloc((size_t)e->size + 1u);
    if (!buf) return 0;
    FILE *f = fopen(K.pak_path, "rb");
    if (!f || fseek(f, (long)e->off, SEEK_SET) != 0 || fread(buf, 1, e->size, f) != e->size) {
        if (f) fclose(f);
        free(buf);
        return 0;
    }
    fclose(f);
    uLong c = crc32(0L, Z_NULL, 0);
    c = crc32(c, buf, (uInt)e->size);
    if ((uint32_t)c != e->crc) {
        fprintf(stderr, "[kits] kits.p6pak: CRC malo en %08X\n", e->id);
        free(buf);
        return 0;
    }
    uint32_t dlen = e->size;
    if (e->flags & 1u) {
        if (!e->res || e->res > (64u << 20)) { free(buf); return 0; }
        uint8_t *raw = malloc((size_t)e->res + 1u);
        if (!raw) { free(buf); return 0; }
        uLongf n = e->res;
        if (uncompress(raw, &n, buf, (uLong)e->size) != Z_OK || n != e->res) {
            fprintf(stderr, "[kits] kits.p6pak: zlib malo en %08X\n", e->id);
            free(buf);
            free(raw);
            return 0;
        }
        free(buf);
        buf = raw;
        dlen = e->res;
    }
    buf[dlen] = 0;
    if (out) *out = buf; else free(buf);
    if (outlen) *outlen = dlen;
    return 1;
}

static int pak_cfg_read(int team, int slot, kitcfg *c, const char *kitname) {
    const pak_kit *e = pak_find(KIT_CFG_ID(team, slot));
    uint8_t *data = NULL;
    uint32_t len = 0;
    if (!e || !pak_load_data(e, &data, &len)) return 0;
    cfg_parse_buf(c, (char *)data, kitname);
    free(data);
    return 1;
}

static int pak_asset_data(int team, int slot, int role, uint8_t **data, uint32_t *len) {
    const pak_kit *e = pak_find(KIT_ASSET_ID(team, slot, role));
    if (!e) return 0;
    return pak_load_data(e, data, len);
}

static int pak_asset_png(int team, int slot, int role, pes6_img *out) {
    uint8_t *data = NULL;
    uint32_t len = 0;
    if (!pak_asset_data(team, slot, role, &data, &len)) return 0;
    uint32_t *px = pes6_png_load_mem(data, len, &out->w, &out->h);
    free(data);
    if (!px) return 0;
    out->px = px;
    return 1;
}

static int pak_part_is_png(int team, int slot, int part) {
    return pak_find(KIT_PNG_ID(team, slot, part)) != NULL;
}

/* Una parte del kit del PAK -> RGBA 0xAABBGGRR.  PC: PNG exacto (partes 0 kit, 2 guantes).
 * Legado PS2: P6TX fmt=8 (0 = 512x256, 1 = 256x128, 2 = 64x128, docs/82). */
static int pak_part_image(int team, int slot, int part, pes6_img *out) {
    if (part < PART_KIT || part > PART_GLOVES || !K.pak_path[0]) return 0;
    const pak_kit *png = pak_find(KIT_PNG_ID(team, slot, part));
    if (png) {
        uint8_t *data = NULL;
        uint32_t len = 0;
        if (!pak_load_data(png, &data, &len)) return 0;
        uint32_t *px = pes6_png_load_mem(data, len, &out->w, &out->h);
        free(data);
        if (!px) {
            fprintf(stderr, "[kits] kits.p6pak: PNG invalido en %08X\n", png->id);
            return 0;
        }
        out->px = px;
        return 1;
    }
    const pak_kit *e = pak_find(KIT_PAK_ID(team, slot, part));
    if (!e) return 0;
    static const int ew[3] = { 512, 256, 64 }, eh[3] = { 256, 128, 128 };
    uint8_t *data = NULL;
    uint32_t dlen = 0;
    if (!pak_load_data(e, &data, &dlen)) return 0;
    if (dlen < 32 + 1024 || memcmp(data, "P6TX", 4) || kit_rd32(data + 4) != 1 ||
        kit_rd32(data + 8) != (uint32_t)ew[part] || kit_rd32(data + 12) != (uint32_t)eh[part] ||
        kit_rd32(data + 16) != 8 || kit_rd32(data + 20) != 0 || kit_rd32(data + 24) != 256 ||
        dlen != 32u + 1024u + (uint32_t)ew[part] * (uint32_t)eh[part]) {
        fprintf(stderr, "[kits] kits.p6pak: P6TX invalido en %08X\n", e->id);
        free(data);
        return 0;
    }
    {
        const int w = ew[part], h = eh[part];
        uint32_t *px = malloc((size_t)w * h * 4u);
        if (!px) { free(data); return 0; }
        const uint8_t *pal = data + 32, *ix = data + 32 + 1024;
        for (size_t i = 0; i < (size_t)w * h; i++) {
            const uint8_t *c4 = pal + 4u * ix[i];
            px[i] = (uint32_t)c4[0] | (uint32_t)c4[1] << 8 | (uint32_t)c4[2] << 16 | (uint32_t)c4[3] << 24;
        }
        out->w = w;
        out->h = h;
        out->px = px;
    }
    free(data);
    return 1;
}

static int kit_load(int team, int slot) {
    kit *k = kit_of(team, slot);
    if (k->state) return k->state > 0;
    k->state = -1;
    const char *folder = team_folder(team);
    if (!folder) {
        kit_cfg_load(team, slot);
        if (pak_part_image(team, slot, PART_KIT, &k->tex)) {
            k->source = 2;
            k->state = 1;
            if (K.log)
                fprintf(stderr, "[kits] team %d %s: %s %dx%d (kits.p6pak)\n", team, SLOTS[slot],
                        pak_part_is_png(team, slot, PART_KIT) ? "PC" : "PS2", k->tex.w, k->tex.h);
            return 1;
        }
        return 0;
    }
    kit_cfg_load(team, slot);
    static const char *const names[] = { "shirt.png", "all.png" };
    char path[900];
    int ok = 0;
    for (int i = 0; i < 2 && !ok; i++) {
        snprintf(path, sizeof path, "%s/%s/%s/%s", K.dir, folder, *k->cfg.shirt_folder ? k->cfg.shirt_folder : k->name, names[i]);
        if (!file_ok(path)) continue;
        k->tex.px = pes6_png_load(path, &k->tex.w, &k->tex.h);
        ok = k->tex.px != NULL;
    }
    if (ok) {
        k->source = 1;
        if (slot < 2) {                              /* keepers: the gloves, if the mod brings them */
            static const char *const gnames[] = { "shirt-gloves.png", "all-gloves.png", "gloves.png" };
            for (int i = 0; i < 3 && !k->gloves.px; i++) {
                snprintf(path, sizeof path, "%s/%s/%s/%s", K.dir, folder, k->name, gnames[i]);
                if (file_ok(path)) k->gloves.px = pes6_png_load(path, &k->gloves.w, &k->gloves.h);
            }
        }
        k->state = 1;
        if (K.log)
            fprintf(stderr, "[kits] team %d %s: %dx%d image%s\n", team, SLOTS[slot], k->tex.w, k->tex.h,
                    k->gloves.px ? " + gloves" : "");
        return 1;
    }
    if (pak_part_image(team, slot, PART_KIT, &k->tex)) {
        k->source = 2;
        k->state = 1;
        if (K.log)
            fprintf(stderr, "[kits] team %d %s: %s %dx%d (kits.p6pak)\n", team, SLOTS[slot],
                    pak_part_is_png(team, slot, PART_KIT) ? "PC" : "PS2", k->tex.w, k->tex.h);
        return 1;
    }
    if (K.log) fprintf(stderr, "[kits] team %d: no image for %s\n", team, SLOTS[slot]);
    return 0;
}

/* ---- shorts, socks, mask and overlay (the parts of a Kitserver kit) ------ */

/* The colours Kitserver's masks use to mark the regions of the kit texture (applyKitMask). */
static int is_blue(uint32_t c) { return ((c >> 16) & 0xFF) > 200 && (c & 0xFF) < 60 && ((c >> 8) & 0xFF) < 60; }
static int is_yellow(uint32_t c) { return (c & 0xFF) > 200 && ((c >> 8) & 0xFF) > 200 && ((c >> 16) & 0xFF) < 60; }

/* One part: "shorts.png" in the kit folder or in *.folder. all.png is *not* a part (it is the whole
 * kit, and Kitserver only takes it as the mask); with no part there is nothing to mix. */
static uint32_t *part_load(const char *folder, const char *suffix, pes6_img *out) {
    char path[900], name[64];
    snprintf(name, sizeof name, "%s.png", suffix);
    snprintf(path, sizeof path, "%s/%s/%s", K.dir, folder, name);
    if (file_ok(path)) out->px = pes6_png_load(path, &out->w, &out->h);
    return out->px;
}

static int parts_load(kit *k) {
    if (k->parts_state) return k->parts_state > 0;
    k->parts_state = 1;
    const char *folder = team_folder(k->team);
    if (!folder) {
        /* Kit PC del PAK: overlay/mascara opcionales (los kits del GDB son all.png). */
        pak_asset_png(k->team, k->slot, KIT_ASSET_OVERLAY, &k->overlay);
        pak_asset_png(k->team, k->slot, KIT_ASSET_MASK, &k->mask);
        k->parts_state = k->overlay.px ? 1 : -1;
        if (K.log && k->parts_state > 0)
            fprintf(stderr, "[kits] team %d %s: parts%s\n", k->team, k->name, k->overlay.px ? " overlay" : "");
        return k->parts_state > 0;
    }
    char path[900], sub[400];
    const char *slot = k->name;
    snprintf(sub, sizeof sub, "%s/%s", folder, *k->cfg.shorts_folder ? k->cfg.shorts_folder : slot);
    part_load(sub, "shorts", &k->shorts);
    snprintf(sub, sizeof sub, "%s/%s", folder, *k->cfg.socks_folder ? k->cfg.socks_folder : slot);
    part_load(sub, "socks", &k->socks);
    if (k->shorts.px || k->socks.px) {                /* Kitserver: the kit's mask, else masks/mask.png */
        *path = 0;
        if (*k->cfg.mask) {
            mod_path(path, sizeof path, folder, slot, k->cfg.mask);
            if (!file_ok(path)) snprintf(path, sizeof path, "%s/masks/%s", K.dir, k->cfg.mask);
        }
        if (!file_ok(path)) snprintf(path, sizeof path, "%s/masks/mask.png", K.dir);
        if (file_ok(path)) k->mask.px = pes6_png_load(path, &k->mask.w, &k->mask.h);
    }
    if (*k->cfg.overlay) {
        mod_path(path, sizeof path, folder, slot, k->cfg.overlay);
        if (file_ok(path)) k->overlay.px = pes6_png_load(path, &k->overlay.w, &k->overlay.h);
    }
    k->parts_state = (k->shorts.px || k->socks.px || k->overlay.px) ? 1 : -1;
    if (K.log && k->parts_state > 0)
        fprintf(stderr, "[kits] team %d %s: parts%s%s%s\n", k->team, slot, k->shorts.px ? " shorts" : "",
                k->socks.px ? " socks" : "", k->overlay.px ? " overlay" : "");
    return k->parts_state > 0;
}

/* The kit at w x h: the shirt, the shorts and socks where the game's texels (or the mask) mark the
 * regions, and the overlay blended on top. Kitserver's applyKitMask/applyOverlay. */
static int kit_compose(kit *k, const pes6_img *shirt, int w, int h, const uint32_t *(*base)(void), pes6_img *out) {
    if (!pes6_img_resize(shirt, out, w, h)) return 0;
    const uint32_t *mark = NULL;
    int mark_owned = 0;
    if (k->mask.px) {
        pes6_img m = { 0 };
        if (pes6_img_resize(&k->mask, &m, w, h)) { mark = m.px; mark_owned = 1; }
        else return 1;
    } else if (base) {
        mark = base();                                   /* the game's own kit: its palette marks them */
    }
    if (mark && (k->shorts.px || k->socks.px)) {
        pes6_img sh = { 0 }, so = { 0 };
        const int ok_sh = k->shorts.px && pes6_img_resize(&k->shorts, &sh, w, h);
        const int ok_so = k->socks.px && pes6_img_resize(&k->socks, &so, w, h);
        for (int i = 0; i < w * h; i++) {
            if (ok_sh && is_blue(mark[i])) out->px[i] = sh.px[i];
            else if (ok_so && is_yellow(mark[i])) out->px[i] = so.px[i];
        }
        free(sh.px);
        free(so.px);
        if (mark_owned) free((void *)mark);
    }
    if (k->overlay.px) {
        pes6_img ov = { 0 };
        if (pes6_img_resize(&k->overlay, &ov, w, h)) {
            for (int i = 0; i < w * h; i++) {
                const uint32_t c = ov.px[i];
                const unsigned a = c >> 24;
                if (!a) continue;
                const uint32_t d = out->px[i];
                if (a == 255) { out->px[i] = (c & 0xFFFFFFu) | (d & 0xFF000000u); continue; }
                uint32_t r = ((c & 0xFF) * a + (d & 0xFF) * (255 - a)) / 255;
                uint32_t g = (((c >> 8) & 0xFF) * a + ((d >> 8) & 0xFF) * (255 - a)) / 255;
                uint32_t b = (((c >> 16) & 0xFF) * a + ((d >> 16) & 0xFF) * (255 - a)) / 255;
                out->px[i] = r | g << 8 | b << 16 | (d & 0xFF000000u);
            }
            free(ov.px);
        }
    }
    return 1;
}

/* The image of one of the kit's textures, at the size the game binds it. */
static const uint32_t *kit_image(int team, int slot, int part, int w, int h, const uint32_t *(*base)(void)) {
    kit *k = kit_of(team, slot);
    if (!kit_load(team, slot)) return NULL;
    const pes6_img *src = &k->tex;
    if (part == PART_GLOVES) {
        if (k->source == 2 && !k->gloves_state)
            k->gloves_state = pak_part_image(team, slot, PART_GLOVES, &k->gloves) ? 1 : -1;
        src = &k->gloves;
    } else if (part == PART_FAR && k->source == 2) {
        if (!k->far_state)
            k->far_state = pak_part_image(team, slot, PART_FAR, &k->far_img) ? 1 : -1;
        if (k->far_img.px) src = &k->far_img;
    }
    if (!src->px) return NULL;
    const int mixed = part != PART_GLOVES && parts_load(k);
    if (!mixed && src->w == w && src->h == h) return src->px;
    if (!k->small_ok[part]) {
        memset(&k->small[part], 0, sizeof k->small[part]);
        k->small_ok[part] = mixed ? kit_compose(k, src, w, h, base, &k->small[part])
                                  : pes6_img_resize(src, &k->small[part], w, h);
        if (!k->small_ok[part]) return NULL;
    }
    /* the GPU path draws the mod's own image at its size (a 512x256 kit is HD, not a 2:1 reduction) */
    if (!mixed && src->w > w && src->h >= h) pes6_ge_swap_hd(src->px, src->w, src->h);
    return k->small[part].px;
}

/* The most used colour of an image (alpha 0 left out): the colour a palette image gives. */
static uint32_t dominant(const pes6_img *img) {
    if (!img || !img->px) return 0;
    struct { uint32_t c; int n; } top[8] = { 0 };
    for (int i = 0; i < img->w * img->h; i++) {
        const uint32_t c = img->px[i];
        if (!(c >> 24)) continue;
        const uint32_t q = c & 0xF8F8F8u;            /* 5 bits a channel, as the palettes */
        int j;
        for (j = 0; j < 8; j++) if (top[j].n && top[j].c == q) { top[j].n++; break; }
        if (j == 8) for (j = 0; j < 8; j++) if (!top[j].n) { top[j].c = q; top[j].n = 1; break; }
    }
    uint32_t best = 0;
    int bn = 0;
    for (int j = 0; j < 8; j++) if (top[j].n > bn) { bn = top[j].n; best = top[j].c; }
    return best | 0xFF000000u;
}

/* The palette indices of a w*h image with 16 colours at most: the colours of the PNG, the
 * transparent one first; beyond 16, the nearest one kept. */
static void sheet_quantize(const uint32_t *px, int n, uint32_t pal[16], uint8_t *idx) {
    int used = 1;
    memset(pal, 0, 16 * sizeof *pal);
    for (int i = 0; i < n; i++) {
        const uint32_t c = px[i] >> 24 ? px[i] : 0;
        int best = -1;
        long bd = 0;
        for (int k = 0; k < used; k++) {
            long d = 0;
            for (int sh = 0; sh < 32; sh += 8) {
                const long x = (long)((c >> sh) & 0xFF) - (long)((pal[k] >> sh) & 0xFF);
                d += x * x;
            }
            if (best < 0 || d < bd) { best = k; bd = d; }
        }
        if (bd && used < 16) { pal[used] = c; best = used++; }
        idx[i] = (uint8_t)best;
    }
}

/* Orden de la paleta de las hojas de letras del juego: 0 transparente, despues el borde suavizado
 * (alfa creciente) y por ultimo los opacos desde el color del borde hasta el del relleno, seguidos. El juego compone la textura de cada jugador con los indices de la hoja. */
static void font_order(uint32_t pal[16], uint8_t *idx, int n) {
    uint8_t seen[16] = { 0 }, remap[16] = { 0 };
    for (int i = 0; i < n; i++) seen[idx[i] & 15] = 1;
    uint32_t edge = 0;                               /* color del borde: el translucido de mas alfa */
    for (int k = 0; k < 16; k++)
        if (seen[k] && (pal[k] >> 24) && (pal[k] >> 24) < 255 && (pal[k] >> 24) > (edge >> 24)) edge = pal[k];
    long key[16];
    int nt = 0, no = 0, tr[16], op[16];
    for (int k = 0; k < 16; k++) {
        const uint32_t a = pal[k] >> 24;
        if (!seen[k] || !a) continue;
        if (a < 255) { key[k] = (long)a; tr[nt++] = k; continue; }
        long d = 0;
        for (int sh = 0; sh < 24; sh += 8) {
            const long x = (long)((pal[k] >> sh) & 0xFF) - (long)((edge >> sh) & 0xFF);
            d += x * x;
        }
        key[k] = d; op[no++] = k;
    }
    for (int i = 1; i < nt; i++)
        for (int j = i; j > 0 && key[tr[j]] < key[tr[j - 1]]; j--) { const int t = tr[j]; tr[j] = tr[j - 1]; tr[j - 1] = t; }
    for (int i = 1; i < no; i++)
        for (int j = i; j > 0 && key[op[j]] < key[op[j - 1]]; j--) { const int t = op[j]; op[j] = op[j - 1]; op[j - 1] = t; }
    uint32_t out[16] = { 0 };
    if (1 + nt + no > 16) return;
    for (int i = 0; i < nt; i++) { out[1 + i] = pal[tr[i]]; remap[tr[i]] = (uint8_t)(1 + i); }
    for (int i = 0; i < no; i++) { out[1 + nt + i] = pal[op[i]]; remap[op[i]] = (uint8_t)(1 + nt + i); }
    for (int i = 0; i < n; i++) idx[i] = remap[idx[i] & 15];
    memcpy(pal, out, sizeof out);
}

/* shirt.num-pal / shorts.num-pal: the palette of that image replaces the numbers' own, index by
 * index, as Kitserver does. */
static void num_palette(const kit *k, const char *folder, const char *rel, uint32_t pal[16]) {
    if (!*rel) return;
    char path[900];
    mod_path(path, sizeof path, folder, k->name, rel);
    if (!file_ok(path)) return;
    int w, h;
    uint8_t *idx = NULL;
    uint32_t own[256];
    uint32_t *px = pes6_png_load_indexed(path, &w, &h, &idx, own);
    if (idx) memcpy(pal, own, 16 * sizeof *pal);
    free(idx);
    free(px);
}

/* La misma paleta, para el kit PC guardado en el PAK (asset PNG exacto). */
static void num_palette_pak(int team, int slot, int role, uint32_t pal[16]) {
    uint8_t *data = NULL;
    uint32_t len = 0;
    if (!pak_asset_data(team, slot, role, &data, &len)) return;
    int w, h;
    uint8_t *idx = NULL;
    uint32_t own[256];
    uint32_t *px = pes6_png_load_indexed_mem(data, len, &w, &h, &idx, own);
    free(data);
    if (idx) memcpy(pal, own, 16 * sizeof *pal);
    free(idx);
    free(px);
}

/* The numbers sheet (256x128, 4 bits in the game) and the colours of shirt and shorts. */
static int numbers_load(int team, int slot) {
    kit *k = kit_of(team, slot);
    const char *folder = team_folder(team);
    kit_cfg_load(team, slot);
    if (k->num_state) return k->num_state > 0;
    k->num_state = -1;
    int w, h;
    uint8_t *idx = NULL;
    uint32_t own[256];
    pes6_img src = { 0 };
    if (folder) {
        char path[900];
        if (*k->cfg.numbers)                         /* the key names the file (any path) */
            mod_path(path, sizeof path, folder, k->name, k->cfg.numbers);
        else
            snprintf(path, sizeof path, "%s/%s/%s/numbers.png", K.dir, folder, k->name);
        if (!file_ok(path)) return 0;
        src.px = pes6_png_load_indexed(path, &src.w, &src.h, &idx, own);
    } else {
        uint8_t *data = NULL;
        uint32_t len = 0;
        if (!pak_asset_data(team, slot, KIT_ASSET_NUMBERS, &data, &len)) return 0;
        src.px = pes6_png_load_indexed_mem(data, len, &src.w, &src.h, &idx, own);
        free(data);
    }
    if (!src.px) return 0;
    w = src.w;
    h = src.h;
    int indexed = idx && w == 256 && h == 128;
    for (int i = 0; indexed && i < w * h; i++) indexed = idx[i] < 16;
    if (indexed) {
        k->num_idx = idx;
        memcpy(k->num_pal[0], own, 16 * sizeof *own);
    } else {
        free(idx);
        pes6_img at = { 0 };
        k->num_idx = malloc(256 * 128);
        if (k->num_idx && pes6_img_resize(&src, &at, 256, 128))
            sheet_quantize(at.px, 256 * 128, k->num_pal[0], k->num_idx);
        else { free(k->num_idx); k->num_idx = NULL; }
        free(at.px);
    }
    free(src.px);
    if (!k->num_idx) return 0;
    memcpy(k->num_pal[1], k->num_pal[0], sizeof k->num_pal[0]);
    if (folder) {
        num_palette(k, folder, k->cfg.shirt_pal, k->num_pal[0]);
        num_palette(k, folder, k->cfg.shorts_pal, k->num_pal[1]);
    } else {
        num_palette_pak(team, slot, KIT_ASSET_SHIRT_PAL, k->num_pal[0]);
        num_palette_pak(team, slot, KIT_ASSET_SHORTS_PAL, k->num_pal[1]);
    }
    k->num_state = 1;
    return 1;
}

static const uint32_t *font_image(int team, int slot) {
    kit *k = kit_of(team, slot);
    const char *folder = team_folder(team);
    if (!k->font_state) {
        k->font_state = -1;
        pes6_img src = { 0 };
        if (folder) {
            static const char *const names[] = { "font.png", "name.png", "letters.png" };
            char path[900];
            for (int i = 0; i < 3 && !src.px; i++) {
                snprintf(path, sizeof path, "%s/%s/%s/%s", K.dir, folder, k->name, names[i]);
                if (file_ok(path)) src.px = pes6_png_load(path, &src.w, &src.h);
            }
        } else {
            pak_asset_png(team, slot, KIT_ASSET_FONT, &src);
        }
        if (src.px) {
            k->font_state = pes6_img_resize(&src, &k->font, 256, 64) ? 1 : -1;
            free(src.px);
        }
    }
    return k->font_state > 0 ? k->font.px : NULL;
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

/* Modelo KITINFO (+0x3C) del kit: el de config.txt (mod o PAK PC) si lo trae, si no el de la base. */
static int kit_model(int team, int slot) {
    if (team < 0 || team >= TEAMS) return -1;
    kit *k = kit_of(team, slot);
    kit_cfg_load(team, slot);
    if (k->cfg.set & CFG_MODEL) return k->cfg.model;
    const uint32_t db = team_db(team);
    if (!db) return -1;
    return (int)psp_read8(db + (uint32_t)slot_index(slot) * 62u + KI_MODEL);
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

static int afs_table(void);
static void map_clear(void);

/* ---- numbers and names: the mod's sheets as disc entries --------------- */

/* The game does not draw these sheets: it composes a texture for every player from them (names, shirt
 * numbers), so swapping a bound texture is of no use. The entry itself is rebuilt with the mod's PNG
 * and the game's table of 0_text.afs is pointed at it (as with the balls, docs/45). */
#define VLBN_SHEET(entry) (0x00E00000u + (uint32_t)((entry) - KIT_FIRST) * 8u)
#define SHEET_MAX 16384u

static struct { int entry; uint32_t len; } g_sheets[TEAMS * 8];
static int g_nsheets;

/* 1 if the entry was rebuilt from `img` (256 x h) and the game's table points at it. */
static int sheet_point(int entry, const uint8_t *idx, const uint32_t pal[16], const uint32_t shorts[16], int h,
                       int swizzled) {
    for (int i = 0; i < g_nsheets; i++)
        if (g_sheets[i].entry == entry) return pes6_kserv_toc_point(entry, VLBN_SHEET(entry), g_sheets[i].len);
    if (!idx || !afs_table() || entry < 0 || (uint32_t)entry >= K.ntab) return 0;
    const uint32_t len = K.tab[entry].len;
    if (len < 0x40 || len > SHEET_MAX) return 0;
    static uint8_t enc[SHEET_MAX], pack[1u << 16], out[SHEET_MAX + 32];
    uint32_t comp, orig, off;
    if (psp_io_disc_read(AFS_PATH, K.tab[entry].off, enc, len) != 0) return 0;
    memcpy(&comp, enc + 4, 4);
    memcpy(&orig, enc + 8, 4);
    if (comp > len - 32 || orig > sizeof pack) return 0;
    uLongf n = orig;
    if (uncompress(pack, &n, enc + 32, comp) != Z_OK || n != orig) return 0;
    uint32_t nimg;
    memcpy(&nimg, pack, 4);
    memcpy(&off, pack + 8, 4);
    if (!nimg || nimg > 3 || off > orig - 64) return 0;
    uint8_t *im = pack + off;
    uint16_t bits, pal_at, w, ih;
    memcpy(&bits, im + 0x10, 2);
    memcpy(&pal_at, im + 0x12, 2);
    memcpy(&w, im + 0x14, 2);
    memcpy(&ih, im + 0x16, 2);
    if (im[0x19] != 4 || w != 256 || ih != h || off + pal_at + 64u > orig || off + bits + 128u * h > orig)
        return 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < 128; x++) {                     /* 4 bits, low nibble first */
            const uint32_t at = swizzled ? (uint32_t)((y / 8) * 8 + x / 16) * 128u + (y % 8) * 16u + x % 16
                                         : (uint32_t)y * 128u + x;
            im[bits + at] = (uint8_t)(idx[y * 256 + 2 * x] | idx[y * 256 + 2 * x + 1] << 4);
        }
    memcpy(im + pal_at, pal, 64);
    for (uint32_t i = 1; i < nimg && 12 + 4 * i <= orig; i++) {  /* the other palettes: the shorts' */
        uint32_t o;
        uint16_t at;
        memcpy(&o, pack + 8 + 4 * i, 4);
        if (o > orig - 64) continue;
        memcpy(&at, pack + o + 0x12, 2);
        if (o + at + 64u > orig) continue;
        memcpy(pack + o + at, shorts, 64);
    }
    uLongf out_len = SHEET_MAX;
    memcpy(out, enc, 32);
    if (compress2(out + 32, &out_len, pack, orig, 9) != Z_OK) return 0;
    comp = (uint32_t)out_len;
    memcpy(out + 4, &comp, 4);
    if (psp_io_disc_virtual(VLBN_SHEET(entry), out, 32 + comp) != 0) return 0;
    if (!pes6_kserv_toc_point(entry, VLBN_SHEET(entry), 32 + comp)) return 0;
    if (g_nsheets < TEAMS * 8) { g_sheets[g_nsheets].entry = entry; g_sheets[g_nsheets++].len = 32 + comp; }
    if (K.log) fprintf(stderr, "[kits] entry %d rebuilt from the mod (%u bytes, the game's %u)\n", entry,
                       32 + comp, len);
    return 1;
}

/* Back to the game's own entry: another kit is chosen and it may not bring this sheet. */
static void sheet_forget(int entry) {
    for (int i = 0; i < g_nsheets; i++)
        if (g_sheets[i].entry == entry) {
            pes6_kserv_toc_point(entry, 0, 0);
            g_sheets[i] = g_sheets[--g_nsheets];
            return;
        }
}

static void sheets_apply(int team) {
    if (team < 0 || team >= TEAMS) return;
    for (int slot = 0; slot < 4; slot++) {
        const int entry = KIT_FIRST + team * FILES_TEAM + slot * 3;
        if (numbers_load(team, slot)) {
            const kit *k = kit_of(team, slot);
            sheet_point(entry + KIND_NUM, k->num_idx, k->num_pal[0], k->num_pal[1], 128, 1);
        }
        if (font_image(team, slot)) {
            static uint8_t idx[256 * 64];
            uint32_t pal[16];
            sheet_quantize(kit_of(team, slot)->font.px, 256 * 64, pal, idx);
            font_order(pal, idx, 256 * 64);
            sheet_point(entry + KIND_FONT, idx, pal, pal, 64, 0);
        }
    }
}

/* Atributos del equipo (mods/uni o config.txt del PAK PC); las imagenes se leen al enlazarlas. */
static void db_apply(int team) {
    mteam *t = team_row(team);
    const uint32_t base = team_db(team);
    int wrote = 0;
    for (int slot = 0; slot < 4; slot++) {
        kit_cfg_load(team, slot);
        kit *k = kit_of(team, slot);
        /* Sin mod, solo se toca el KITINFO si el PAK trae config del kit (no equipos sin kit PC). */
        if (!t && !k->cfg.set) continue;
        const uint32_t at = base + (uint32_t)slot_index(slot) * 62u;
        if (t && base) {
            uint8_t now[62];
            for (int i = 0; i < 62; i++) now[i] = psp_read8(at + i);
            if (!t->db[slot].ok || memcmp(now, t->db[slot].written, 62)) memcpy(t->db[slot].orig, now, 62);
            for (int i = 0; i < 62; i++) psp_write8(at + i, t->db[slot].orig[i]);
        }
        kitinfo_write(team, slot, &k->cfg);
        wrote = 1;
        if (t && base) {
            for (int i = 0; i < 62; i++) t->db[slot].written[i] = psp_read8(at + i);
            t->db[slot].ok = 1;
        }
    }
    sheets_apply(team);
    if (K.log && wrote) fprintf(stderr, "[kits] KITINFO team %d written\n", team);
}

/* ---- the extra kits (Kitserver's px-..., g...) -------------------------- */

static void extra_set(mteam *t, int group, int pick) {
    if (t->pick[group] == pick) return;
    t->pick[group] = pick;
    for (int slot = group ? 0 : 2; slot < (group ? 2 : 4); slot++) {
        const int entry = KIT_FIRST + t->id * FILES_TEAM + slot * 3;
        sheet_forget(entry + KIND_NUM);
        sheet_forget(entry + KIND_FONT);
    }
    map_clear();
    db_apply(t->id);
    K.applied[t->id] = 1;
}

/* The team of one side of the strip screen. Changing its 1st/2nd strip in the game's screen goes
 * back to the game's kits, as in Kitserver. */
static mteam *side_team(int side) {
    if (!K.on || side < 0 || side > 1 || !pes6_menu_strip()) return NULL;
    mteam *t = team_row((int)pes6_match_team(side));
    if (!t) return NULL;
    extras_scan(t);
    const int second = (pes6_menu_strip_choice() & (side ? 1u : 2u)) != 0;
    if (t->strip >= 0 && t->strip != second) extra_set(t, 0, 0);
    t->strip = second;
    return t;
}

int pes6_kits_extra_count(int side, int keeper) {
    const mteam *t = side_team(side);
    return t ? t->n[keeper != 0] : 0;
}

const char *pes6_kits_extra_name(int side, int keeper) {
    mteam *t = side_team(side);
    const int group = keeper != 0;
    if (!t || !t->pick[group]) return NULL;
    const int slot = group ? 0 : 2;
    kit_cfg_load(t->id, slot);
    const kit *k = kit_of(t->id, slot);
    return *k->cfg.description ? k->cfg.description : k->name;
}

void pes6_kits_extra_step(int side, int keeper, int dir) {
    mteam *t = side_team(side);
    const int group = keeper != 0;
    if (!t || !t->n[group]) return;
    const int n = t->n[group] + 1;
    extra_set(t, group, (t->pick[group] + (dir < 0 ? n - 1 : 1)) % n);
}

/* PES6_KIT_EXTRA="84:px-blue;85:g-pink": extra kits chosen from the start (tests on the desktop,
 * which has no strip screen selector). */
static void extra_env(void) {
    const char *e = getenv("PES6_KIT_EXTRA");
    if (!e) return;
    char buf[512];
    snprintf(buf, sizeof buf, "%s", e);
    for (char *save, *tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(NULL, ";", &save)) {
        char *colon = strchr(tok, ':');
        if (!colon) continue;
        mteam *t = team_row(atoi(tok));
        if (!t) continue;
        extras_scan(t);
        for (int g = 0; g < 2; g++)
            for (int i = 0; i < t->n[g]; i++)
                if (!strcmp(t->extra[g][i], colon + 1)) t->pick[g] = i + 1;
    }
}

/* ---- 0_text.afs: which entry a disc read is ----------------------------- */

static int afs_table(void) {
    if (K.tab) return 1;
    int64_t size;
    if (psp_io_disc_extent(AFS_PATH, &K.afs_off, &size) != 0) return 0;
    static uint8_t head[0x8000];
    uint32_t first = 0;
    const int cap = 16;                                  /* the directory: up to 16 x 32 KB */
    afs_ent *tab = NULL;
    uint32_t n = 0;
    for (int slot = 0; slot < cap; slot++) {
        if (psp_io_disc_read(AFS_PATH, (int64_t)slot * sizeof head, head, sizeof head) != 0) break;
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

/* The game's numbers pack: a digit's palette index and its colour (to tell the shirt binds from
 * the shorts ones: the shorts binds use another palette, as Kitserver's images 1 and 2). */
static void numbers_ref(int entry, int team, int slot) {
    struct nref *ref = &K.nref[team * 4 + slot];
    ref->ok = 0;
    K.last_nref.ok = 0;
    if (!afs_table() || entry < 0 || (uint32_t)entry >= K.ntab) return;
    if (K.tab[entry].len > 4096) return;
    static uint8_t enc[4096];
    if (psp_io_disc_read(AFS_PATH, K.tab[entry].off, enc, K.tab[entry].len) != 0) return;
    uint32_t comp, orig;
    memcpy(&comp, enc + 4, 4);
    memcpy(&orig, enc + 8, 4);
    if (comp > K.tab[entry].len - 32 || orig > (1u << 20)) return;
    uint8_t *pack = malloc(orig);
    if (!pack) return;
    uLongf n = orig;
    if (uncompress(pack, &n, enc + 32, comp) != Z_OK || n != orig) { free(pack); return; }
    const uint8_t *im = pack + 8;                        /* toc[0] is at +8 (u32 n, u32 8, offsets) */
    uint32_t off;
    memcpy(&off, pack + 8, 4);
    im = pack + off;
    uint16_t bits, pal, w, h;
    memcpy(&bits, im + 0x10, 2);
    memcpy(&pal, im + 0x12, 2);
    memcpy(&w, im + 0x14, 2);
    memcpy(&h, im + 0x16, 2);
    if (im[0x19] != 4 || !w || !h || pal + 64 > orig || bits + (uint32_t)w * h / 2 > orig) { free(pack); return; }
    int idx = 0;
    for (uint32_t i = 0; i < (uint32_t)w * h / 2 && !idx; i++) {
        if (im[bits + i] & 0x0F) idx = im[bits + i] & 0x0F;
        else if (im[bits + i] >> 4) idx = im[bits + i] >> 4;
    }
    if (idx) {
        const uint8_t *c = im + pal + 4 * idx;
        ref->ok = 1;
        ref->idx = idx;
        ref->colour = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16;
        K.last_nref = *ref;
    }
    free(pack);
}

int pes6_kits_numbers_ref(uint32_t *index, uint32_t *colour) {
    if (index) *index = (uint32_t)K.last_nref.idx;
    if (colour) *colour = K.last_nref.colour;
    return K.last_nref.ok;
}

/* ---- whose texture is bound: by its palette ----------------------------- */

/* The game reads the four kits of a match one after another and binds them later, so "the last entry
 * read" gave every texture to one team. The palette of every image of each entry read is kept and the
 * bound CLUT is looked up among them. */
#define PALS 96
static struct { int used, team, slot, kind, img, ncol; uint32_t pal[256]; } g_pal[PALS];
static int g_npal;

/* K entries (kits) have four words of the zlib stream XORed with a key at +0x10 (EBOOT 0x088453A4,
 * docs/45); numbers and fonts carry a zero key, which leaves them as they are. */
static void palette_ref(int entry, int team, int slot, int kind) {
    if (!afs_table() || entry < 0 || (uint32_t)entry >= K.ntab) return;
    const uint32_t len = K.tab[entry].len;
    if (len < 0x40 || len > (1u << 17)) return;
    uint8_t *enc = malloc(len), *pack = NULL;
    uint32_t comp = 0, orig = 0, k[4];
    if (!enc || psp_io_disc_read(AFS_PATH, K.tab[entry].off, enc, len) != 0) goto out;
    memcpy(&comp, enc + 4, 4);
    memcpy(&orig, enc + 8, 4);
    if (comp > len - 32 || orig > (1u << 20) || orig < 16) goto out;
    memcpy(k, enc + 16, 16);
    if (k[0] | k[1] | k[2] | k[3]) {
        const uint32_t at[4] = { 0x20, 0x24, 0x2C, 0x34 };
        const uint32_t mask[4] = { (k[2] + k[3]) & 0x2DD795ACu, (k[3] - k[1]) & 0x5D54FC78u,
                                   (k[1] & 0xF7B5B641u) + k[0], k[0] - (k[2] & 0x78D50165u) };
        for (int i = 0; i < 4; i++) {
            uint32_t v;
            memcpy(&v, enc + at[i], 4);
            v ^= mask[i];
            memcpy(enc + at[i], &v, 4);
        }
    }
    pack = malloc(orig);
    uLongf n = orig;
    if (!pack || uncompress(pack, &n, enc + 32, comp) != Z_OK || n != orig) goto out;
    uint32_t nimg;
    memcpy(&nimg, pack, 4);
    for (uint32_t i = 0; i < nimg && i < 3 && 12 + 4 * i <= orig; i++) {
        uint32_t off;
        uint16_t pal;
        memcpy(&off, pack + 8 + 4 * i, 4);
        if (off > orig - 64) continue;
        memcpy(&pal, pack + off + 0x12, 2);
        const int ncol = pack[off + 0x19] == 4 ? 16 : 256;
        if ((uint64_t)off + pal + 4u * (unsigned)ncol > orig) continue;
        int at = 0;
        while (at < PALS && g_pal[at].used && !(g_pal[at].team == team && g_pal[at].slot == slot &&
                                                 g_pal[at].kind == kind && g_pal[at].img == (int)i)) at++;
        if (at == PALS) at = g_npal++ % PALS;
        g_pal[at].used = 1;
        g_pal[at].team = team;
        g_pal[at].slot = slot;
        g_pal[at].kind = kind;
        g_pal[at].img = (int)i;
        g_pal[at].ncol = ncol;
        memcpy(g_pal[at].pal, pack + off + pal, 4u * (unsigned)ncol);
    }
out:
    free(enc);
    free(pack);
}

static uint32_t clut_sig(void) {
    uint32_t h = 2166136261u;
    for (int i = 1; i < 16; i++) h = (h ^ (pes6_ge_tex_clut(i) & 0xF8F8F8u)) * 16777619u;
    return h;
}

/* The entry whose palette is the bound one: 1 and its team and slot, or 0. A tie (two teams with the
 * same numbers) goes to the last entry read, as before. */
static int palette_owner(int kind, int *team, int *slot) {
    int best = 0, found = 0;
    for (int i = 0; i < PALS; i++) {
        if (!g_pal[i].used || g_pal[i].kind != kind) continue;
        const int allowed = g_pal[i].ncol / 16;
        int diff = 0;
        for (int c = 0; c < g_pal[i].ncol && diff <= allowed; c++)
            diff += ((pes6_ge_tex_clut(c) ^ g_pal[i].pal[c]) & 0xF8F8F8u) != 0;
        if (diff > allowed) continue;                    /* most are another texture: out early */
        const int same = g_pal[i].ncol - diff;
        const int score = same * 2 + (g_pal[i].team == K.pend_team && g_pal[i].slot == K.pend_slot);
        if (score > best) { best = score; found = 1; *team = g_pal[i].team; *slot = g_pal[i].slot; }
    }
    return found;
}

/* psprecomp's io layer calls this for every read of the disc image (hle/iofilemgr.c). */
int pes6_kits_minikit(int side, const pes6_img **shirt, const pes6_img **shorts, const pes6_img **socks,
                      int *model, int *key) {
    if (!K.on || side < 0 || side > 1 || !pes6_menu_strip()) return 0;
    /* The strip screen's two teams are already in the match teams (same ids as the 0_text.afs
     * blocks); the screen's strip choice picks 1st (pa, slot 2) or 2nd (pb, slot 3) per side. */
    const int team = (int)pes6_match_team(side);
    if (team < 0 || team >= TEAMS) return 0;
    const uint32_t choice = pes6_menu_strip_choice() & 3u;        /* 0..3: home/away 1st/2nd */
    const int second = (choice & (side ? 1u : 2u)) != 0;         /* bit 0 away, bit 1 home */
    int slot = second ? 3 : 2;                                   /* 2 pa (1st), 3 pb (2nd) */
    if (!kit_load(team, slot)) {
        /* si la equipación elegida no está en mods/uni, la otra del equipo (antes que el minikit del juego) */
        const int alt = slot == 3 ? 2 : 3;
        if (!kit_load(team, alt)) return 0;
        slot = alt;
    }
    kit *k = kit_of(team, slot);
    parts_load(k);
    *shirt = &k->tex;
    *shorts = &k->shorts;
    *socks = &k->socks;
    const uint32_t db = team_db(team);               /* no `model` in config.txt: the one the game uses */
    *model = (k->cfg.set & CFG_MODEL) ? k->cfg.model
             : db ? (int)psp_read8(db + (uint32_t)slot_index(slot) * 62u + KI_MODEL) : -1;
    const mteam *t = team_row(team);
    *key = team * 4 + slot + (t ? t->pick[0] * 4096 : 0);
    return 1;
}

/* El equipo de un lado tiene algún kit en mods/uni (pa/pb/ga/gb con imagen): se oculta el minikit
 * del sistema aunque el kit elegido no se haya podido cargar. Si no tiene kit, se queda el original. */
int pes6_kits_has_kit(int side) {
    mteam *t = side_team(side);
    if (!t) return 0;
    for (int slot = 0; slot < 4; slot++)
        if (kit_load(t->id, slot)) return 1;
    return 0;
}

void psp_io_disc_read_notify(int64_t pos, size_t n) {
    if (!K.on || !n) return;
    const int entry = afs_entry(pos);
    if (entry >= 1129 && entry <= 1144 && getenv("PES6_BODY_READ"))
        fprintf(stderr, "[bodyread] entrada %d (modelo %d)\n", entry, entry - 1129);
    if (entry < KIT_FIRST || entry > KIT_FIRST + TEAMS * FILES_TEAM - 1) return;
    const int rel = entry - KIT_FIRST, team = rel / FILES_TEAM, slot = rel % FILES_TEAM / 3, kind = rel % 3;
    if (team >= 0 && team < TEAMS && !K.applied[team]) {   /* the attributes, before this match's kits */
        K.applied[team] = 1;
        db_apply(team);
    }
    if (kind == KIND_NUM) {
        numbers_ref(entry, team, slot);
        if (K.log && K.last_nref.ok)
            fprintf(stderr, "[kits] numbers entry %d: digit index %d colour %06x\n", entry, K.last_nref.idx,
                    K.last_nref.colour);
    }
    palette_ref(entry, team, slot, kind);
    K.pend_team = team;
    K.pend_slot = slot;
    K.pend_kind = kind;
    if (K.log) fprintf(stderr, "[kits] read entry %d: team %d %s%s\n", entry, team, SLOTS[slot],
                       kind == KIND_NUM ? " numbers" : kind == KIND_FONT ? " font" : "");
}

/* ---- the texture swap (ge.c) ------------------------------------------- */

static void map_clear(void) { K.nmap = 0; }

/* The game uploads the kits of both teams to one address, so the palette is part of the key. */
static bindmap *map_find(uint32_t addr, int w, int h, uint32_t sig) {
    for (int i = 0; i < K.nmap; i++)
        if (K.map[i].addr == addr && K.map[i].w == w && K.map[i].h == h && K.map[i].sig == sig) return &K.map[i];
    return NULL;
}

/* What the bound texture can be, from its size and format (4 bits: numbers and fonts; 8: kits). */
static void classify(int w, int h, int fmt, int *kind, int *part) {
    *kind = *part = -1;
    if (w == 256 && h == 128) {
        *kind = fmt == 4 ? KIND_NUM : KIND_KIT;
        *part = PART_KIT;
    } else if (w == 128 && h == 64) {
        *kind = KIND_KIT;
        *part = PART_FAR;
    } else if (w == 64 && h == 128) {
        *kind = KIND_KIT;
        *part = PART_GLOVES;
    } else if (w == 256 && h == 64 && fmt == 4) {
        *kind = KIND_FONT;
        *part = PART_KIT;
    }
}

static const uint32_t *kits_swap(uint64_t name, int w, int h, uint32_t addr, const uint32_t *(*base)(void)) {
    (void)name;
    K.bound_model = -1;
    K.bound_addr = 0;
    if (!K.on) return NULL;
    const uint32_t scene = pes6_scene();
    if (scene != K.scene) {
        /* Leaving for a menu or the kit load of another match: what was learnt there is not valid.
         * Inside the match (8, or 15 in WIRELESS) the textures keep their addresses. */
        if (scene < 8 || (scene > 8 && scene != 15)) {
            map_clear();
            if (scene <= 5) memset(K.applied, 0, sizeof K.applied);
        }
        /* The match copies the four KITINFO records into its own structure when it is set up
         * (game.ovl, 0x08AB7588): write them before that, at the team and strip screens. */
        if (scene == 4 || scene == 5) {
            for (int i = 0; i < K.nteams; i++) {
                db_apply(K.teams[i].id);
                K.applied[K.teams[i].id] = 1;
            }
        }
        K.scene = scene;
    }
    int kind, part;
    classify(w, h, pes6_ge_tex_format(), &kind, &part);
    /* Only kits are swapped here: numbers and names go in as disc entries (sheets_apply). */
    if (kind != KIND_KIT) return NULL;
    const uint32_t sig = clut_sig();
    bindmap *e = map_find(addr, w, h, sig);
    if (!e) {
        int team = -1, slot = -1;
        /* A kit is only a kit if its palette says so: hair, faces and boots share its sizes. */
        if (!palette_owner(kind, &team, &slot)) return NULL;
        if (K.nmap == (int)(sizeof K.map / sizeof K.map[0])) return NULL;
        e = &K.map[K.nmap++];
        e->addr = addr;
        e->w = w;
        e->h = h;
        e->sig = sig;
        e->team = team;
        e->slot = slot;
        e->kind = kind;
        e->part = part;
        e->model = kit_model(team, slot);
    }
    K.bound_addr = addr & 0x001FFFFFu;
    K.bound_model = e->model;
    return kit_image(e->team, e->slot, e->part, w, h, base);
}

int pes6_kits_bound_model(uint32_t texaddr) {
    if (!K.on || K.bound_model < 0) return -1;
    if ((texaddr & 0x001FFFFFu) != K.bound_addr) return -1;
    return K.bound_model;
}

/* ---- init --------------------------------------------------------------- */

void pes6_kits_init(const char *root, const char *mods_dir, const char *id) {
    if (K.inited) return;
    K.inited = 1;
    const char *off = getenv("PES6_KITS");
    if (off && *off == '0') return;
    K.log = getenv("PES6_KIT_LOG") != NULL;
    /* Kits licenciados de PS2: <raiz>/assets/kits.p6pak (docs/82). */
    const char *rt = root && *root ? root : ".";
    const char *envpak = getenv("PES6_KITS_PAK");
    char pak[1400];
    if (envpak && *envpak) snprintf(pak, sizeof pak, "%s", envpak);
    else snprintf(pak, sizeof pak, "%s/assets/kits.p6pak", rt);
    pak_index_load(pak);
    /* A patch's own kits are in mods/<id>/uni; otherwise mods/uni, next to balls/ and faces/. The
     * original game's id is "original" (version.c), not empty. */
    const char *base = mods_dir && *mods_dir ? mods_dir : "mods";
    if (id && *id) {
        snprintf(K.dir, sizeof K.dir, "%s/%s/uni", base, id);
        teams_read();
    }
    if (!K.nteams) {
        snprintf(K.dir, sizeof K.dir, "%s/uni", base);
        teams_read();
    }
    {
        uint32_t npc = 0, nps2 = 0, ncfg = 0, nass = 0;
        for (uint32_t i = 0; i < K.npak; i++) {
            if (K.pak[i].type == KIT_PNG_TYPE) npc++;
            else if (K.pak[i].type == KIT_PAK_TYPE) nps2++;
            else if (K.pak[i].type == KIT_CFG_TYPE) ncfg++;
            else if (K.pak[i].type == KIT_ASSET_TYPE) nass++;
        }
        fprintf(stderr, "[kits] version \"%s\": %d team(s) in %s; %u entrada(s) PC (%u KIT_PNG, "
                "%u config, %u asset) y %u PS2 en %s\n",
                id ? id : "", K.nteams, K.nteams ? K.dir : "(no uni/map.txt)",
                npc + ncfg + nass, npc, ncfg, nass, nps2, K.npak ? K.pak_path : "(sin kits.p6pak)");
    }
    K.on = 1;
    extra_env();
    K.pend_team = K.pend_slot = K.pend_kind = -1;
    K.scene = pes6_scene();
    K.bound_model = -1;
    pes6_ge_add_tex_swap(kits_swap);
}
