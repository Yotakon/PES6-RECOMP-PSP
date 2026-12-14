/* PES6PORT -- balls (docs/45): balls/map.txt of the mods folder, Kitserver 6's ballserver map.
 *
 * In 0_text.afs the entries 0-48 are the game's balls, laid out as BSERV (NUM_BALL_FILES 49,
 * NOT_A_BALL_FILE 38): for ball b (0-18) entry 2b is the model and 2b+1 the texture; 38 is not a
 * ball; from 39 on the model is the odd entry and the texture the even one. 24 balls. The game
 * reads the model and the texture of the ball chosen in the options when the match loads, so a mod
 * ball is served by pointing those entries at the mod's files (afs_mods.c, over the image in memory
 * or at a virtual extent, docs/48).
 *
 *   balls/map.txt   "Nombre","modelo","textura"      (# comments)
 *   model   "@N" (the game's own model of ball N, 0-23) or a .bin in balls/mdl/
 *   texture a PNG, or a .bin in balls/ (tools/balls/pes6_balls.py build turns a PNG into it)
 *
 * Every line is a ball of the strip screen's selector. The chosen one is served for all 48 entries,
 * through the game's table of 0_text.afs in memory (kserv.c), so it can change between matches. The
 * choice is kept in balls/last.txt; without it, the first line.
 */
#include "balls.h"

#include "afs_mods.h"
#include "balltex.h"
#include "kserv.h"
#include "ball3d.h"

#include <psprecomp/hle.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define BALL_ENTRIES 49
#define NOT_A_BALL   38
#define GAME_BALLS   24

#define MAX_BALLS 64
#define VLBN_MODEL(i)   (0x00D00000u + (uint32_t)(i) * 0x400u)
#define VLBN_TEXTURE(i) (VLBN_MODEL(i) + 0x200u)
#define MAX_FILE        (0x200u * 2048u)

typedef struct {
    char name[48];
    int  game_model;                 /* >= 0: "@N"; -1: the file in model */
    char model[512];
    char texture[512];
    uint32_t model_lbn, model_len, tex_len;      /* model_len 0: not served yet */
} ball;

static struct {
    char root[600], log_path[600];
    ball b[MAX_BALLS];
    int n, sel, applied;             /* -1: the game's own */
} B;

/* The model entry of the game's ball N (0-23). */
static int game_model_entry(int n) { return n < 19 ? 2 * n : 39 + 2 * (n - 19); }

static int is_model_entry(int e) { return (e < NOT_A_BALL && (e & 1) == 0) || (e > NOT_A_BALL && (e & 1) == 1); }

/* "a","b","c" into up to max fields (the line is modified). 0 for a comment or a line without the
 * three quoted fields of Kitserver's map. */
static int quoted(char *line, char **out, int max) {
    int n = 0;
    char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '#' || *p == '\r' || *p == '\n' || *p == 0) return 0;
    while (n < max) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p != '"') break;
        char *a = ++p;
        char *b = strchr(p, '"');
        if (!b) break;
        *b = 0;
        out[n++] = a;
        p = b + 1;
    }
    return n;
}

/* The whole file, malloc'd, or NULL. */
static uint8_t *read_all(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    *len = ftell(f);
    if (*len <= 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *d = (uint8_t *)malloc((size_t)*len);
    if (d && fread(d, 1, (size_t)*len, f) != (size_t)*len) { free(d); d = NULL; }
    fclose(f);
    return d;
}

static int ends_with(const char *s, const char *tail) {
    const size_t n = strlen(s), m = strlen(tail);
    return n >= m && !strcmp(s + n - m, tail);
}

static int exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

/* A path from the map: separators as on the disc, and a PNG/BMP texture is the .bin it was built
 * into (tools/balls/pes6_balls.py build), because the game reads its own texture format. */
static int resolve(const char *root, const char *sub, const char *file, char *out, size_t cap) {
    char rel[400];
    snprintf(rel, sizeof rel, "%s", file);
    for (char *q = rel; *q; q++) if (*q == '\\') *q = '/';
    if (*sub && !strncasecmp(rel, sub, strlen(sub))) sub = "";     /* "mdl/x.bin" as well as "x.bin" */
    snprintf(out, cap, "%s/balls/%s%s", root, sub, rel);
    if (exists(out)) return 1;
    const size_t n = strlen(out);
    if (n > 4 && (!strcasecmp(out + n - 4, ".png") || !strcasecmp(out + n - 4, ".bmp"))) {
        snprintf(out + n - 4, cap - (n - 4), ".bin");
        if (exists(out)) return 1;
    }
    return 0;
}

int pes6_balls_count(void) { return B.n; }
const char *pes6_balls_name(void) { return B.sel >= 0 && B.sel < B.n ? B.b[B.sel].name : NULL; }

void pes6_balls_debug(const char *line) {
    if (!B.log_path[0]) return;
    FILE *f = fopen(B.log_path, "a");
    if (!f) return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

void pes6_balls_init(const char *root) {
    memset(&B, 0, sizeof B);
    B.sel = B.applied = -1;
    snprintf(B.root, sizeof B.root, "%s", root);
    snprintf(B.log_path, sizeof B.log_path, "%s/balls_log.txt", root);
    {
        const char *off = getenv("PES6_BALLS");
        if (off && *off == '0') { pes6_balls_debug("PES6_BALLS=0: balls off"); return; }
    }
    char path[700];
    snprintf(path, sizeof path, "%s/balls/map.txt", root);
    FILE *f = fopen(path, "r");
    if (!f) { pes6_balls_debug("no balls/map.txt"); return; }
    char line[1024];
    while (B.n < MAX_BALLS && fgets(line, sizeof line, f)) {
        char *fd[3];
        char *text = strncmp(line, "\xEF\xBB\xBF", 3) ? line : line + 3;   /* UTF-8 BOM (Notepad) */
        if (quoted(text, fd, 3) < 3 || !fd[0][0]) continue;
        ball *b = &B.b[B.n];
        memset(b, 0, sizeof *b);
        b->game_model = -1;
        if (fd[1][0] == '@') {
            char *end;
            const long n = strtol(fd[1] + 1, &end, 10);
            if (*end || n < 0 || n >= GAME_BALLS) {
                fprintf(stderr, "[balls] model \"%s\": use @0 to @%d\n", fd[1], GAME_BALLS - 1);
                continue;
            }
            b->game_model = (int)n;
        } else if (!resolve(root, "mdl/", fd[1], b->model, sizeof b->model)) {
            fprintf(stderr, "[balls] model not found: %s/balls/mdl/%s\n", root, fd[1]);
            char why[600];
            snprintf(why, sizeof why, "model not found: balls/mdl/%s", fd[1]);
            pes6_balls_debug(why);
            continue;
        }
        if (!resolve(root, "", fd[2], b->texture, sizeof b->texture)) {
            fprintf(stderr, "[balls] texture not found: %s/balls/%s\n", root, fd[2]);
            char why[600];
            snprintf(why, sizeof why, "texture not found: balls/%s", fd[2]);
            pes6_balls_debug(why);
            continue;
        }
        snprintf(b->name, sizeof b->name, "%s", fd[0]);
        B.n++;
    }
    fclose(f);
    if (!B.n) return;
    B.sel = 0;
    snprintf(path, sizeof path, "%s/balls/last.txt", root);
    f = fopen(path, "r");
    if (f) {
        char last[64] = "";
        if (fgets(last, sizeof last, f)) last[strcspn(last, "\r\n")] = 0;
        fclose(f);
        if (!last[0]) B.sel = -1;
        for (int i = 0; i < B.n; i++)
            if (!strcmp(B.b[i].name, last)) B.sel = i;
    }
    fprintf(stderr, "[balls] %d ball(s) in the map\n", B.n);
}

void pes6_balls_step(int dir) {
    if (!B.n) return;
    B.sel = (B.sel + 1 + (dir > 0 ? 1 : B.n)) % (B.n + 1) - 1;
}

/* The model and texture of ball i: read, shown in the preview, and put in virtual sectors. */
static int serve(int i) {
    ball *b = &B.b[i];
    uint8_t *model = NULL, *tex = NULL;
    uint32_t mlen = 0, tlen = 0;
    int64_t off = 0;
    if (b->game_model >= 0) {
        uint32_t len = 0;
        if (pes6_afs_entry_extent("0_text", game_model_entry(b->game_model), &off, &len) && len && len <= MAX_FILE) {
            model = (uint8_t *)malloc(len);
            if (model && psp_io_disc_read("PSP_GAME/USRDIR/0_text.afs", off, model, len) == 0) mlen = len;
        }
    } else {
        long l = 0;
        model = read_all(b->model, &l);
        if (model && l <= (long)MAX_FILE) mlen = (uint32_t)l;
    }
    const int png = ends_with(b->texture, ".png") || ends_with(b->texture, ".PNG");
    if (png) {
        if (!pes6_balltex_from_png(b->texture, &tex, &tlen)) tlen = 0;
    } else {
        long l = 0;
        tex = read_all(b->texture, &l);
        if (tex) tlen = (uint32_t)l;
    }
    int ok = mlen && tlen && tlen <= MAX_FILE;
    pes6_ball3d_init(ok && png ? model : NULL, mlen, b->texture);       /* no PNG: no preview */
    if (ok && !b->model_len) {
        if (b->game_model >= 0) {
            const int64_t afs = psp_io_disc_lbn("PSP_GAME/USRDIR/0_text.afs");
            ok = afs >= 0;
            b->model_lbn = (uint32_t)(afs + off / 2048);
        } else {
            b->model_lbn = VLBN_MODEL(i);
            ok = psp_io_disc_virtual(b->model_lbn, model, mlen) == 0;
        }
        ok = ok && psp_io_disc_virtual(VLBN_TEXTURE(i), tex, tlen) == 0;
        if (ok) { b->model_len = mlen; b->tex_len = tlen; }
    }
    free(model);
    free(tex);
    return ok;
}

void pes6_balls_apply(void) {
    if (B.sel == B.applied) return;
    const int i = B.sel;
    if (i >= 0 && !serve(i)) {
        fprintf(stderr, "[balls] \"%s\": model or texture not usable\n", B.b[i].name);
        B.sel = B.applied;
        return;
    }
    if (i < 0) pes6_ball3d_init(NULL, 0, NULL);
    for (int e = 0; e < BALL_ENTRIES; e++) {
        if (e == NOT_A_BALL) continue;
        const int m = is_model_entry(e);
        const uint32_t lbn = i < 0 ? 0 : m ? B.b[i].model_lbn : VLBN_TEXTURE(i);
        const uint32_t len = i < 0 ? 0 : m ? B.b[i].model_len : B.b[i].tex_len;
        if (!pes6_kserv_toc_point(e, lbn, len)) return;       /* the game's table is not there yet */
    }
    B.applied = i;
    char path[700];
    snprintf(path, sizeof path, "%s/balls/last.txt", B.root);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", pes6_balls_name() ? pes6_balls_name() : ""); fclose(f); }
    pes6_balls_debug(pes6_balls_name() ? pes6_balls_name() : "the game's own balls");
}
