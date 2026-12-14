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
#include "balltex.h"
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

static struct {
    char log_path[600];
    char name[48];
    int  game_model;                 /* >= 0: "@N"; -1: the file in model */
    char model[512];
    char texture[512];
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
    snprintf(out, cap, "%s/balls/%s%s", root, sub, rel);
    if (exists(out)) return 1;
    const size_t n = strlen(out);
    if (n > 4 && (!strcasecmp(out + n - 4, ".png") || !strcasecmp(out + n - 4, ".bmp"))) {
        snprintf(out + n - 4, cap - (n - 4), ".bin");
        if (exists(out)) return 1;
    }
    return 0;
}

const char *pes6_balls_name(void) { return B.name[0] ? B.name : NULL; }

void pes6_balls_debug(const char *line) {
    if (!B.log_path[0]) return;
    FILE *f = fopen(B.log_path, "a");
    if (!f) return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

void pes6_balls_init(const char *root) {
    memset(&B, 0, sizeof B);
    B.game_model = -1;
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
    int lines = 0, have = 0;
    while (fgets(line, sizeof line, f)) {
        char *fd[3];
        char *text = strncmp(line, "\xEF\xBB\xBF", 3) ? line : line + 3;   /* UTF-8 BOM (Notepad) */
        if (quoted(text, fd, 3) < 3) continue;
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
            fprintf(stderr, "[balls] texture not found: %s/balls/%s\n", root, fd[2]);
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

    /* El modelo del balon, para la previa en 3D en tiempo real (ball3d.c): el del juego (@N) o el
     * .bin de mdl/. La textura de la previa es el PNG del mapa, el mismo que se sirve al juego. */
    {
        uint8_t *model = NULL;
        uint32_t mlen = 0;
        if (B.game_model >= 0) {
            int64_t off = 0;
            uint32_t len = 0;
            if (pes6_afs_entry_extent("0_text", game_model_entry(B.game_model), &off, &len) && len && len < (1u << 20)) {
                model = (uint8_t *)malloc(len);
                if (!model || psp_io_disc_read("PSP_GAME/USRDIR/0_text.afs", off, model, len) != 0) {
                    free(model);
                    model = NULL;
                } else {
                    mlen = len;
                }
            }
            if (!model) fprintf(stderr, "[balls] ball %d: its model could not be read from the disc\n", B.game_model);
        } else {
            long l = 0;
            model = read_all(B.model, &l);
            mlen = (uint32_t)l;
        }
        if (model && ends_with(B.texture, ".png") && pes6_ball3d_init(model, mlen, B.texture))
            fprintf(stderr, "[balls] preview in 3D from %s\n", B.texture);
        else if (model)
            fprintf(stderr, "[balls] no 3D preview: the texture must be a PNG\n");
        free(model);
    }
    int mm[GAME_BALLS], tt[GAME_BALLS], nm = 0, nt = 0;
    for (int e = 0; e < BALL_ENTRIES; e++) {
        if (e == NOT_A_BALL) continue;
        if (is_model_entry(e)) mm[nm++] = e; else tt[nt++] = e;
    }
    int served = 0, failed = 0;
    if (B.game_model >= 0) {
        const int gm = game_model_entry(B.game_model);
        for (int i = 0; i < nm; i++) { if (pes6_afs_entry_point("0_text", mm[i], gm)) served++; else failed++; }
    } else {
        long len = 0;
        uint8_t *data = read_all(B.model, &len);
        if (data) {
            const int ok = pes6_afs_entries_data("0_text", mm, nm, data, (uint32_t)len);
            served += ok; failed += nm - ok;
            free(data);
        } else {
            failed += nm;
            fprintf(stderr, "[balls] model %s: not readable\n", B.model);
        }
    }
    /* La textura: el PNG del mapa (como en Kitserver PC) se convierte aqui mismo al formato del
     * juego; un .bin ya convertido se sirve tal cual. */
    {
        uint8_t *data = NULL;
        uint32_t len = 0;
        if (ends_with(B.texture, ".png") || ends_with(B.texture, ".PNG")) {
            if (!pes6_balltex_from_png(B.texture, &data, &len)) {
                failed += nt;
                fprintf(stderr, "[balls] %s: cannot be read as a PNG (256x256, 8 bits or palette)\n", B.texture);
            }
        } else if (ends_with(B.texture, ".bmp") || ends_with(B.texture, ".BMP")) {
            failed += nt;
            fprintf(stderr, "[balls] %s: save the texture as PNG (the port converts PNG, not BMP)\n", B.texture);
        } else {
            long l = 0;
            uint8_t *raw = read_all(B.texture, &l);
            if (raw) { data = raw; len = (uint32_t)l; }
            else fprintf(stderr, "[balls] %s: not readable\n", B.texture);
        }
        if (data) {
            const int ok = pes6_afs_entries_data("0_text", tt, nt, data, len);
            served += ok; failed += nt - ok;
            free(data);
        } else {
            failed += nt;
        }
    }
    fprintf(stderr, "[balls] \"%s\": %d of the %d ball entries served (%s, %s)%s\n", B.name, served,
            BALL_ENTRIES - 1, B.game_model >= 0 ? "game model" : B.model, B.texture, failed ? ", some failed" : "");
    {
        char line[900];
        snprintf(line, sizeof line, "map ok: \"%s\" model %s texture %s served %d/%d 3d %s",
                 B.name, B.game_model >= 0 ? "game" : B.model, B.texture, served, BALL_ENTRIES - 1,
                 pes6_ball3d_ready() ? "ready" : "NOT ready");
        pes6_balls_debug(line);
    }
    if (lines > 1)
        fprintf(stderr, "[balls] %d more line(s) in the map: the port serves the first one for every ball\n", lines - 1);
}
