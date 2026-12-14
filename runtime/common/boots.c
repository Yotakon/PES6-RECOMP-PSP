/* PES6PORT -- per-player boots (docs/45).
 *
 * The game has its boot textures in the texture hash table (0x089E84B8: 128 buckets; entry = next, id,
 * object; texels at object + 0x40): ids 0x514..0x516 (256x128) and 0x517..0x519 (64x32, far players),
 * each with three panels side by side, one per boot type (PES-PSP, pes6-kitserver, "GDB/boots"). The
 * PNG's boot panel (170x256 or a multiple, as on the PC; a 256x256 PS2 map has it at the left) goes into
 * the three panels, so the player's boot type does not matter. */
#include "boots.h"

#include "ge.h"
#include "png.h"

#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEX_HASH 0x089E84B8u
#define BOOT_ID  0x514u              /* 3 big, then 3 small */

typedef struct {
    char path[700];
    int state;                       /* 0 not loaded, 1 ready, -1 unreadable */
    int cw, ch;                      /* the three panels composed, cw = 2 * ch */
    uint32_t *canvas, *big, *small;  /* HD, 256x128, 64x32 */
} boot_file;

static struct {
    struct { int player, file; } *rule;
    boot_file *file;
    int nrules, nfiles;
    volatile uint32_t texels[6];
} B;

static int file_of(const char *path) {
    for (int i = 0; i < B.nfiles; i++) if (!strcmp(B.file[i].path, path)) return i;
    boot_file *n = realloc(B.file, sizeof *n * (size_t)(B.nfiles + 1));
    if (!n) return -1;
    B.file = n;
    memset(&n[B.nfiles], 0, sizeof *n);
    snprintf(n[B.nfiles].path, sizeof n->path, "%s", path);
    return B.nfiles++;
}

int pes6_boots_init(const char *root) {
    char path[700], line[512];
    snprintf(path, sizeof path, "%s/boots/map.txt", root);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        const char *p = strncmp(line, "\xEF\xBB\xBF", 3) ? line : line + 3;
        int id;
        char name[256], png[700];
        if (sscanf(p, " %d , \"%255[^\"]\"", &id, name) != 2 || id < 0 || strstr(name, "..")) continue;
        for (char *c = name; *c; c++) if (*c == '\\') *c = '/';
        int seen = 0;                                    /* a player's first line wins, as on the PC */
        for (int i = 0; i < B.nrules && !seen; i++) seen = B.rule[i].player == id;
        if (seen) continue;
        snprintf(png, sizeof png, "%s/boots/%s", root, name);
        const int file = file_of(png);
        void *n = realloc(B.rule, sizeof *B.rule * (size_t)(B.nrules + 1));
        if (file < 0 || !n) break;
        B.rule = n;
        B.rule[B.nrules].player = id;
        B.rule[B.nrules++].file = file;
    }
    if (f) fclose(f);
    if (B.nrules) fprintf(stderr, "[boots] %d player(s), %d file(s)\n", B.nrules, B.nfiles);
    return B.nrules;
}

/* w x h point samples of the canvas, at the game's own size. */
static uint32_t *shrink(const boot_file *b, int w, int h) {
    uint32_t *out = malloc((size_t)w * (size_t)h * 4);
    for (int y = 0; out && y < h; y++)
        for (int x = 0; x < w; x++)
            out[y * w + x] = b->canvas[(size_t)((2 * y + 1) * b->ch / (2 * h)) * (size_t)b->cw +
                                       (size_t)((2 * x + 1) * b->cw / (2 * w))];
    return out;
}

static int load(boot_file *b) {
    int w = 0, h = 0;
    uint32_t *px = pes6_png_load(b->path, &w, &h);
    if (!px || h < 64 || w < h * 170 / 256) {
        fprintf(stderr, "[boots] cannot use %s\n", b->path);
        free(px);
        return -1;
    }
    const int k = h / 128 < 1 ? 1 : h / 128 > 4 ? 4 : h / 128;
    const int pw = 85 * k, sw = (h * 170 + 128) / 256;
    b->cw = 256 * k;
    b->ch = 128 * k;
    b->canvas = malloc((size_t)b->cw * (size_t)b->ch * 4);
    if (b->canvas)
        for (int y = 0; y < b->ch; y++)
            for (int x = 0; x < b->cw; x++) {
                const int u = x < 3 * pw ? x % pw : pw - 1;      /* the last column of 256 */
                b->canvas[y * b->cw + x] = px[(size_t)((2 * y + 1) * h / (2 * b->ch)) * (size_t)w +
                                              (size_t)((2 * u + 1) * sw / (2 * pw))];
            }
    free(px);
    if (!b->canvas) return -1;
    b->big = shrink(b, 256, 128);
    b->small = shrink(b, 64, 32);
    return b->big && b->small ? 1 : -1;
}

static void find_texels(void) {
    for (uint32_t i = 0; i < 6; i++) {
        const uint32_t id = BOOT_ID + i;
        uint32_t e = psp_read32(TEX_HASH + 4u * (id & 0x7Fu)), found = 0;
        for (int guard = 0; guard < 256 && e >= 0x08800000u && e < 0x0A000000u; guard++) {
            if (psp_read32(e + 4) == id) {
                const uint32_t obj = psp_read32(e + 8);
                if (obj >= 0x08800000u && obj < 0x0A000000u) found = (obj + 0x40u) & 0x0FFFFFFFu;
                break;
            }
            e = psp_read32(e);
        }
        B.texels[i] = found;
    }
}

int pes6_boots_prepare(int player) {
    for (int i = 0; i < B.nrules; i++) {
        if (B.rule[i].player != player) continue;
        boot_file *b = &B.file[B.rule[i].file];
        if (!b->state) b->state = load(b);
        if (b->state < 0) return -1;
        find_texels();
        return B.rule[i].file;
    }
    return -1;
}

const uint32_t *pes6_boots_swap(int boot, int w, int h, uint32_t addr) {
    if (boot < 0 || boot >= B.nfiles) return NULL;
    const boot_file *b = &B.file[boot];
    const uint32_t a = addr & 0x0FFFFFFFu;
    if (b->state != 1 || !a) return NULL;
    const int big = w == 256 && h == 128, small = w == 64 && h == 32;
    for (int i = 0; i < 6; i++) {
        if (B.texels[i] != a || !(i < 3 ? big : small)) continue;
        if (b->cw > w) pes6_ge_swap_hd(b->canvas, b->cw, b->ch);
        return big ? b->big : b->small;
    }
    return NULL;
}
