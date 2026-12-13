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
 *   texture a .bin in balls/ (tools/balls/pes6_balls.py build turns a PNG into it)
 *
 * The port has no ball selector, so the first line is used for every one of the 48 entries: the mod
 * ball is drawn whatever ball the game asks for. The other lines load and are ignored (logged).
 */
#include "balls.h"

#include "afs_mods.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define BALL_ENTRIES 49
#define NOT_A_BALL   38
#define GAME_BALLS   24

static struct {
    char name[48];
    int  game_model;                 /* >= 0: "@N"; -1: the file in model */
    char model[512];
    char texture[512];
    uint32_t *pv;                    /* the frames of the preview, 0xAABBGGRR */
    int pv_side, pv_frames, pv_turn;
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
    snprintf(out, cap, "%s/balls/%s%s", root, sub, rel);
    if (exists(out)) return 1;
    const size_t n = strlen(out);
    if (n > 4 && (!strcasecmp(out + n - 4, ".png") || !strcasecmp(out + n - 4, ".bmp"))) {
        snprintf(out + n - 4, cap - (n - 4), ".bin");
        if (exists(out)) return 1;
    }
    return 0;
}

/* <texture>.pv: "PBA1" | u16 side | u16 frames | u16 turn_ms | u16 (the tool writes it). */
static void preview_load(void) {
    char path[600];
    snprintf(path, sizeof path, "%s", B.texture);
    char *dot = strrchr(path, '.');
    if (!dot) return;
    snprintf(dot, sizeof path - (size_t)(dot - path), ".pv");
    FILE *f = fopen(path, "rb");
    if (!f) return;
    struct { char magic[4]; uint16_t side, frames, turn, spare; } h;
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "PBA1", 4) || h.side < 8 || h.side > 512 ||
        h.frames < 2 || h.frames > 256) {
        fprintf(stderr, "[balls] %s: not a preview\n", path);
        fclose(f);
        return;
    }
    const size_t bytes = (size_t)h.side * h.side * 4u * h.frames;
    uint32_t *px = (uint32_t *)malloc(bytes);
    if (!px || fread(px, 1, bytes, f) != bytes) {
        fprintf(stderr, "[balls] %s: cannot read %zu bytes\n", path, bytes);
        free(px);
        fclose(f);
        return;
    }
    fclose(f);
    B.pv = px;
    B.pv_side = h.side;
    B.pv_frames = h.frames;
    B.pv_turn = h.turn ? h.turn : 4000;
    fprintf(stderr, "[balls] preview %s: %d frames of %d, %.1f s a turn\n", path, h.frames, h.side, B.pv_turn / 1000.0);
}

const char *pes6_balls_name(void) { return B.name[0] ? B.name : NULL; }

int pes6_balls_preview(const uint32_t **px, int *side, int *frames, int *turn_ms, int frame) {
    if (!B.pv) return 0;
    if (frame < 0) frame = 0;
    if (frame >= B.pv_frames) frame %= B.pv_frames;
    *px = B.pv + (size_t)frame * (size_t)B.pv_side * (size_t)B.pv_side;
    *side = B.pv_side;
    *frames = B.pv_frames;
    *turn_ms = B.pv_turn;
    return 1;
}

void pes6_balls_init(const char *root) {
    memset(&B, 0, sizeof B);
    B.game_model = -1;
    char path[700];
    snprintf(path, sizeof path, "%s/balls/map.txt", root);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[1024];
    int lines = 0, have = 0;
    while (fgets(line, sizeof line, f)) {
        char *fd[3];
        if (quoted(line, fd, 3) < 3) continue;
        lines++;
        if (have) continue;                       /* the first line is the one served */
        if (!fd[0][0]) continue;
        if (fd[1][0] == '@') {
            char *end;
            const long n = strtol(fd[1] + 1, &end, 10);
            if (*end || n < 0 || n >= GAME_BALLS) {
                fprintf(stderr, "[balls] model \"%s\": use @0 to @%d\n", fd[1], GAME_BALLS - 1);
                continue;
            }
            B.game_model = (int)n;
        } else {
            if (!resolve(root, "mdl/", fd[1], B.model, sizeof B.model)) {
                fprintf(stderr, "[balls] model not found: %s/balls/mdl/%s\n", root, fd[1]);
                continue;
            }
            B.game_model = -1;
        }
        if (!resolve(root, "", fd[2], B.texture, sizeof B.texture)) {
            fprintf(stderr, "[balls] texture not found: %s/balls/%s (build it: python3 tools/balls/pes6_balls.py build --root %s)\n",
                    root, fd[2], root);
            continue;
        }
        snprintf(B.name, sizeof B.name, "%s", fd[0]);
        have = 1;
    }
    fclose(f);
    if (!have) {
        if (lines) fprintf(stderr, "[balls] %s: %d line(s), none usable\n", path, lines);
        return;
    }

    preview_load();
    int served = 0, failed = 0;
    const int gm = B.game_model >= 0 ? game_model_entry(B.game_model) : -1;
    for (int e = 0; e < BALL_ENTRIES; e++) {
        if (e == NOT_A_BALL) continue;
        int ok;
        if (is_model_entry(e)) ok = gm >= 0 ? pes6_afs_entry_point("0_text", e, gm)
                                            : pes6_afs_entry_file("0_text", e, B.model);
        else ok = pes6_afs_entry_file("0_text", e, B.texture);
        if (ok) served++; else failed++;
    }
    fprintf(stderr, "[balls] \"%s\": %d of the %d ball entries served (%s, %s)%s\n", B.name, served,
            BALL_ENTRIES - 1, gm >= 0 ? "game model" : B.model, B.texture, failed ? ", some failed" : "");
    if (lines > 1)
        fprintf(stderr, "[balls] %d more line(s) in the map: the port serves the first one for every ball\n", lines - 1);
}
