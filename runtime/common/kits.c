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
#include "vifmods.h"

#include "ge.h"
#include "pes6_game.h"
#include "png.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <ctype.h>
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
    pes6_img tex, gloves;
    pes6_img small[3];                /* 256x128, 128x64, 64x128 */
    int small_ok[3];
    pes6_img num, font, num_shorts;   /* already at the game's sizes (256x128, 256x64) */
    int num_state, font_state;        /* 0 not tried, 1 loaded, -1 none */
    pes6_img shorts, socks, mask, overlay;   /* the parts of a Kitserver kit (optional) */
    int parts_state;                  /* 0 not tried, 1 read, -1 none */
} kit;

typedef struct { uint32_t addr; int w, h, team, slot, kind, part; } bindmap;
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
    int pend_team, pend_slot, pend_kind;   /* the entry whose textures are about to be bound */
    struct nref { int ok, idx; uint32_t colour; } nref[TEAMS * 4], last_nref;  /* a digit of the numbers
                                          entry and its colour: tells the shirt binds from the shorts */
    uint32_t scene;
    struct { int team, slot; } side[2];    /* the mini-kits: the older team read, then the newer */
    int nside;
    int64_t afs_off;                  /* 0_text.afs in the image */
    afs_ent *tab;
    uint32_t ntab;
} K = { .pend_team = -1, .pend_slot = -1, .pend_kind = -1 };

static char g_log_path[700];                    /* <mods>/kits_log.txt */

static void kits_log(const char *line) {
    FILE *f = g_log_path[0] ? fopen(g_log_path, "a") : NULL;
    if (!f) return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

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

static void cfg_line(kitcfg *c, char *line, int slot) {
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
        } else if (!strcmp(key, "shorts.num-pal")) {
            snprintf(c->shorts_pal, sizeof c->shorts_pal, "%s", val);
        } else if (!strncmp(key, "shorts.num-pal.", 15) && !strcmp(key + 15, SLOTS[slot])) {
            snprintf(c->shorts_pal, sizeof c->shorts_pal, "%s", val);
        }
        /* *.folder, mask, overlay, description: not used yet */
    }
}

/* A config.txt of the mod. */
static void cfg_read(kitcfg *c, const char *path, int slot) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) cfg_line(c, line, slot);
    fclose(f);
}

/* PES6_KIT_INFO="key=value;key=value": the same keys from the environment, over the config.txt (to
 * try attributes without editing the mod; the CI's KITINFO test uses it). */
static void cfg_env(kitcfg *c, int slot) {
    const char *e = getenv("PES6_KIT_INFO");
    if (!e || !*e) return;
    char buf[512];
    snprintf(buf, sizeof buf, "%s", e);
    for (char *save, *tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(NULL, ";", &save)) cfg_line(c, tok, slot);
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

static int file_ok(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static int kit_cfg_load(int team, int slot) {
    kit *k = &K.kits[team * 4 + slot];
    if (k->cfg_loaded) return 1;
    k->cfg_loaded = 1;
    const char *folder = team_folder(team);
    if (!folder) return 0;
    char path[900];
    snprintf(path, sizeof path, "%s/%s/%s/config.txt", K.dir, folder, SLOTS[slot]);
    cfg_read(&k->cfg, path, slot);
    cfg_env(&k->cfg, slot);
    /* PES6_PS2BODY=1: qué modelo PS2 pide este kit (el `model` de Kitserver) y si está cargado.
     * Prueba de la carga "según lo que pida el juego", sin depender de que haya kit (docs/48). */
    if (getenv("PES6_PS2BODY")) {
        int ids[2] = { 996 + k->cfg.model, k->cfg.model };
        const char *found = "ausente";
        char want[32];
        for (int c = 0; c < 2 && found[0] == 'a'; c++) {
            if (ids[c] < 0) continue;
            snprintf(want, sizeof want, "body%04d.vif", ids[c]);
            for (int i = 0; i < pes6_vif_model_count(); i++) {
                const char *name = NULL;
                pes6_vif_model_get(i, &name);
                if (name && !strcasecmp(name, want)) { found = "cargado"; break; }
            }
        }
        fprintf(stderr, "[ps2body] equipo %d %s: model %d -> body%04d.vif %s\n",
                team, SLOTS[slot], k->cfg.model, 996 + k->cfg.model, found);
    }
    return 1;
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
        snprintf(path, sizeof path, "%s/%s/%s/%s", K.dir, folder, SLOTS[slot], names[i]);
        if (!file_ok(path)) continue;
        k->tex.px = pes6_png_load(path, &k->tex.w, &k->tex.h);
        ok = k->tex.px != NULL;
    }
    if (!ok) {
        if (K.log) fprintf(stderr, "[kits] team %d: no image for %s\n", team, SLOTS[slot]);
        return 0;
    }
    if (slot < 2) {                                  /* keepers: the gloves, if the mod brings them */
        static const char *const gnames[] = { "shirt-gloves.png", "all-gloves.png", "gloves.png" };
        for (int i = 0; i < 3 && !k->gloves.px; i++) {
            snprintf(path, sizeof path, "%s/%s/%s/%s", K.dir, folder, SLOTS[slot], gnames[i]);
            if (file_ok(path)) k->gloves.px = pes6_png_load(path, &k->gloves.w, &k->gloves.h);
        }
    }
    k->state = 1;
    if (K.log)
        fprintf(stderr, "[kits] team %d %s: %dx%d image%s\n", team, SLOTS[slot], k->tex.w, k->tex.h,
                k->gloves.px ? " + gloves" : "");
    return 1;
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
    if (!folder) return 0;
    char path[900], sub[400];
    const char *slot = SLOTS[k->slot];
    snprintf(sub, sizeof sub, "%s/%s", folder, *k->cfg.shorts_folder ? k->cfg.shorts_folder : slot);
    part_load(sub, "shorts", &k->shorts);
    snprintf(sub, sizeof sub, "%s/%s", folder, *k->cfg.socks_folder ? k->cfg.socks_folder : slot);
    part_load(sub, "socks", &k->socks);
    if (*k->cfg.mask) {
        mod_path(path, sizeof path, folder, slot, k->cfg.mask);
        if (!file_ok(path)) snprintf(path, sizeof path, "%s/masks/%s", K.dir, k->cfg.mask);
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
    kit *k = &K.kits[team * 4 + slot];
    if (!kit_load(team, slot)) return NULL;
    const pes6_img *src = part == PART_GLOVES ? &k->gloves : &k->tex;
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

/* The digits of the numbers image, coloured with `colour` (the rest untouched). */
static int tint_copy(const pes6_img *src, pes6_img *dst, uint32_t colour) {
    uint32_t *px = malloc((size_t)src->w * src->h * 4);
    if (!px) return 0;
    for (int i = 0; i < src->w * src->h; i++) {
        const uint32_t c = src->px[i];
        px[i] = (c >> 24) ? ((c & 0xFF000000u) | (colour & 0xFFFFFFu)) : c;
    }
    dst->w = src->w;
    dst->h = src->h;
    dst->px = px;
    return 1;
}

/* Numbers (256x128, 4 bits in the game) and font (256x64): the mod's PNG at the size the game
 * binds, the shorts numbers with the shorts palette's colour when there is one. */
static const uint32_t *numbers_image(int team, int slot, int shorts) {
    kit *k = &K.kits[team * 4 + slot];
    const char *folder = team_folder(team);
    if (!folder) return NULL;
    kit_cfg_load(team, slot);
    if (!k->num_state) {
        k->num_state = -1;
        char path[900];
        pes6_img src = { 0 };
        if (*k->cfg.numbers) {                       /* the key names the file (any path) */
            mod_path(path, sizeof path, folder, SLOTS[slot], k->cfg.numbers);
            if (file_ok(path)) src.px = pes6_png_load(path, &src.w, &src.h);
        } else {
            snprintf(path, sizeof path, "%s/%s/%s/numbers.png", K.dir, folder, SLOTS[slot]);
            if (file_ok(path)) src.px = pes6_png_load(path, &src.w, &src.h);
        }
        if (src.px) {
            k->num_state = pes6_img_resize(&src, &k->num, 256, 128) ? 1 : -1;
            free(src.px);
        }
    }
    if (k->num_state < 0) return NULL;
    if (!shorts) return k->num.px;
    if (!k->num_shorts.px) {
        uint32_t colour = 0;
        if (*k->cfg.shorts_pal) {
            char path[900];
            pes6_img pal = { 0 };
            mod_path(path, sizeof path, folder, SLOTS[slot], k->cfg.shorts_pal);
            if (file_ok(path)) pal.px = pes6_png_load(path, &pal.w, &pal.h);
            colour = dominant(&pal);
            free(pal.px);
        }
        if (!colour) return k->num.px;               /* no palette: the digits keep their colour */
        if (!tint_copy(&k->num, &k->num_shorts, colour)) return k->num.px;
    }
    return k->num_shorts.px;
}

static const uint32_t *font_image(int team, int slot) {
    kit *k = &K.kits[team * 4 + slot];
    const char *folder = team_folder(team);
    if (!folder) return NULL;
    if (!k->font_state) {
        k->font_state = -1;
        static const char *const names[] = { "font.png", "name.png", "letters.png" };
        char path[900];
        pes6_img src = { 0 };
        for (int i = 0; i < 3 && !src.px; i++) {
            snprintf(path, sizeof path, "%s/%s/%s/%s", K.dir, folder, SLOTS[slot], names[i]);
            if (file_ok(path)) src.px = pes6_png_load(path, &src.w, &src.h);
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
    if (K.log) fprintf(stderr, "[kits] KITINFO team %d written\n", team);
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

/* psprecomp's io layer calls this for every read of the disc image (hle/iofilemgr.c). */
/* Which two kits the strip screen is showing: a new team pushes the older one out, the same team with
 * another strip stays on its side. */
static void side_note(int team, int slot) {
    if (pes6_scene() > 5) return;                    /* a match loading reads all of them */
    int i = 0;
    while (i < K.nside && K.side[i].team != team) i++;
    if (i == K.nside) {
        if (K.nside == 2) K.side[0] = K.side[1];
        else K.nside++;
        i = K.nside - 1;
    } else if (K.side[i].slot == slot) {
        return;
    }
    K.side[i].team = team;
    K.side[i].slot = slot;
    char line[80];
    snprintf(line, sizeof line, "minikit side %d: team %d %s", i, team, SLOTS[slot]);
    kits_log(line);
}

int pes6_kits_minikit(int side, const pes6_img **shirt, const pes6_img **shorts, const pes6_img **socks,
                      int *model, int *key) {
    if (!K.on || side < 0 || side >= K.nside) return 0;
    const int team = K.side[side].team, slot = K.side[side].slot;
    if (!kit_load(team, slot)) return 0;
    kit *k = &K.kits[team * 4 + slot];
    parts_load(k);
    *shirt = &k->tex;
    *shorts = &k->shorts;
    *socks = &k->socks;
    const uint32_t db = team_db(team);               /* no `model` in config.txt: the one the game uses */
    *model = (k->cfg.set & CFG_MODEL) ? k->cfg.model
             : db ? (int)psp_read8(db + (uint32_t)slot_index(slot) * 62u + KI_MODEL) : -1;
    *key = team * 4 + slot;
    return 1;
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
    if (kind == KIND_KIT && slot >= 2 && slot < 4) side_note(team, slot);
    K.pend_team = team;
    K.pend_slot = slot;
    K.pend_kind = kind;
    if (K.log) fprintf(stderr, "[kits] read entry %d: team %d %s%s\n", entry, team, SLOTS[slot],
                       kind == KIND_NUM ? " numbers" : kind == KIND_FONT ? " font" : "");
}

/* ---- the texture swap (ge.c) ------------------------------------------- */

static void map_clear(void) { K.nmap = 0; }

static bindmap *map_find(uint32_t addr, int w, int h) {
    for (int i = 0; i < K.nmap; i++)
        if (K.map[i].addr == addr && K.map[i].w == w && K.map[i].h == h) return &K.map[i];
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

/* Is this bind of the numbers with the game's own palette (shirt) or another one (shorts)? */
static int numbers_shorts(int team, int slot) {
    const struct nref *ref = &K.nref[team * 4 + slot];
    if (!ref->ok) return 0;
    const uint32_t c = pes6_ge_tex_clut(ref->idx);
    const uint32_t p = ref->colour;
    return ((c ^ p) & 0xF8F8F8u) != 0;                   /* 5 bits a channel, as the palettes */
}

/* La ultima trama de la escena 4 que dibujo una textura de equipacion o de numeros. */
static uint32_t g_menu_kit_frame;

int pes6_kits_menu_active(void) {
    if (pes6_scene() != PES6_SCENE_MENU || !g_menu_kit_frame) return 0;
    /* + 1: the stored value has bit 0 set, so it can be one ahead of an even frame counter */
    return pes6_scene_frame() - g_menu_kit_frame + 1u < 5u;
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
    if (kind < 0) return NULL;
    if (scene == PES6_SCENE_MENU) g_menu_kit_frame = pes6_scene_frame() | 1u;   /* docs/45: la pantalla de uniformes */
    bindmap *e = map_find(addr, w, h);
    if (!e) {
        if (K.pend_team < 0 || K.pend_kind != kind) return NULL;   /* not the texture just read */
        if (K.nmap == (int)(sizeof K.map / sizeof K.map[0])) return NULL;
        e = &K.map[K.nmap++];
        e->addr = addr;
        e->w = w;
        e->h = h;
        e->team = K.pend_team;
        e->slot = K.pend_slot;
        e->kind = kind;
        e->part = part;
    }
    if (e->kind == KIND_NUM) return numbers_image(e->team, e->slot, numbers_shorts(e->team, e->slot));
    if (e->kind == KIND_FONT) return font_image(e->team, e->slot);
    return kit_image(e->team, e->slot, e->part, w, h, base);
}

/* ---- init --------------------------------------------------------------- */

void pes6_kits_init(const char *mods_dir, const char *id) {
    if (K.inited) return;
    K.inited = 1;
    const char *off = getenv("PES6_KITS");
    if (off && *off == '0') return;
    K.log = getenv("PES6_KIT_LOG") != NULL;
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
    {   /* <mods>/kits_log.txt: what was found, readable on the phone */
        snprintf(g_log_path, sizeof g_log_path, "%s/kits_log.txt", base);
        FILE *f = fopen(g_log_path, "w");
        if (f) {
            fprintf(f, "version \"%s\": %d team(s) in %s\n", id ? id : "", K.nteams, K.nteams ? K.dir : "(no uni/map.txt)");
            fclose(f);
        }
    }
    if (!K.nteams) return;
    K.on = 1;
    K.pend_team = K.pend_slot = K.pend_kind = -1;
    K.scene = pes6_scene();
    pes6_ge_add_tex_swap(kits_swap);
    fprintf(stderr, "[kits] %s: %d team(s)\n", K.dir, K.nteams);
}
