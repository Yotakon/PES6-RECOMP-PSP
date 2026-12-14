/* PES6PORT -- stadiums of the mods (docs/45).
 *
 * The match's stadium comes out of entry 55 of 0_text.afs, a package of 835 584 bytes holding
 * 9581-9584 among others, and the EBOOT's table at 0x089B1754 says which of those each match takes.
 * As pes6-kitserver does (PES-PSP): the package is served as zeros, so the game reads the loose
 * entry, the chosen stadium is served as 9583 and the table points all four at it. */
#include "stadiums.h"

#include "kserv.h"

#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PACK_ENTRY 55
#define LOOSE_ENTRY 9583
#define VLBN(i)    (0x00C00000u + (uint32_t)(i) * 0x400u)
#define PACK_BYTES 835584u
#define TABLE_ADDR 0x089B1754u
#define ID_9583    0x0001256Fu
#define MAX_STADIUMS 64

static struct {
    char root[600];
    char name[MAX_STADIUMS][96];
    char file[MAX_STADIUMS][800];
    int n, sel, applied;             /* -1: the game's own */
    uint32_t len[MAX_STADIUMS];      /* 0: not loaded yet */
} S = { .sel = -1, .applied = -1 };

static long size_of(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    const long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    fclose(f);
    return n;
}

static int by_name(const void *a, const void *b) { return strcmp(a, b); }

int pes6_stadiums_count(void) { return S.n; }
const char *pes6_stadiums_name(void) { return S.sel >= 0 ? S.name[S.sel] : NULL; }

int pes6_stadiums_init(const char *root) {
    char dir[700], path[800];
    snprintf(S.root, sizeof S.root, "%s", root);
    snprintf(dir, sizeof dir, "%s/stadiums", root);
    DIR *d = opendir(dir);
    struct dirent *e;
    S.n = 0;
    while (d && (e = readdir(d)) && S.n < MAX_STADIUMS) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof S.name[0]) continue;
        snprintf(path, sizeof path, "%s/%s/stad1_main.bin", dir, e->d_name);
        if (size_of(path) <= 0) snprintf(path, sizeof path, "%s/%s/1_day_fine/stad1_main.bin", dir, e->d_name);
        if (size_of(path) <= 0) continue;
        snprintf(S.name[S.n++], sizeof S.name[0], "%s", e->d_name);
    }
    if (d) closedir(d);
    qsort(S.name, (size_t)S.n, sizeof S.name[0], by_name);
    for (int i = 0; i < S.n; i++) {
        snprintf(S.file[i], sizeof S.file[i], "%s/%s/stad1_main.bin", dir, S.name[i]);
        if (size_of(S.file[i]) <= 0)
            snprintf(S.file[i], sizeof S.file[i], "%s/%s/1_day_fine/stad1_main.bin", dir, S.name[i]);
    }
    S.sel = -1;
    snprintf(path, sizeof path, "%s/last.txt", dir);
    FILE *f = fopen(path, "r");
    char last[96] = "";
    if (f && fgets(last, sizeof last, f)) last[strcspn(last, "\r\n")] = 0;
    if (f) fclose(f);
    for (int i = 0; i < S.n; i++)
        if (!strcmp(S.name[i], last)) S.sel = i;
    if (S.n) fprintf(stderr, "[stadiums] %d in %s\n", S.n, dir);
    return S.n;
}

void pes6_stadiums_step(int dir) {
    if (!S.n) return;
    S.sel = (S.sel + 1 + (dir > 0 ? 1 : S.n)) % (S.n + 1) - 1;
}

/* Stadium i's file as virtual sectors of its own, loaded the first time; the package of zeros,
 * which the game discards to read the loose 9583, after the last one. */
static int serve(int i) {
    if (S.len[i]) return 1;
    const long len = size_of(S.file[i]);
    if (len <= 0 || len > (long)PACK_BYTES) return 0;
    uint8_t *data = malloc((size_t)len);
    FILE *f = fopen(S.file[i], "rb");
    const int ok = data && f && fread(data, 1, (size_t)len, f) == (size_t)len &&
                   psp_io_disc_virtual(VLBN(i), data, (uint32_t)len) == 0;
    if (f) fclose(f);
    free(data);
    if (ok) S.len[i] = (uint32_t)len;
    return ok;
}

static int zeros(void) {
    static int done;
    if (done) return 1;
    uint8_t *z = calloc(1, PACK_BYTES);
    done = z && psp_io_disc_virtual(VLBN(MAX_STADIUMS), z, PACK_BYTES) == 0;
    free(z);
    return done;
}

void pes6_stadiums_apply(void) {
    if (S.sel == S.applied) return;
    /* the table as the EBOOT has it, or as this left it: anything else is not the game yet */
    const uint32_t now = psp_read32(TABLE_ADDR);
    if (now != ID_9583 && now != ID_9583 - 2u) return;
    const int i = S.sel;
    if (i >= 0 && (!serve(i) || !zeros())) {
        fprintf(stderr, "[stadiums] cannot use %s\n", S.file[i]);
        S.sel = S.applied;
        return;
    }
    /* A file of the package's size is a whole entry 55; a smaller one, a loose 9583. */
    const int whole = i >= 0 && S.len[i] == PACK_BYTES;
    int ok = pes6_kserv_toc_point(PACK_ENTRY, whole ? VLBN(i) : VLBN(MAX_STADIUMS), i >= 0 ? PACK_BYTES : 0);
    ok &= pes6_kserv_toc_point(LOOSE_ENTRY, i >= 0 ? VLBN(i) : 0, i >= 0 && !whole ? S.len[i] : 0);
    if (!ok) return;
    for (uint32_t k = 0; k < 4; k++) psp_write32(TABLE_ADDR + 4 * k, i >= 0 ? ID_9583 : ID_9583 - 2u + k);
    S.applied = i;
    char path[700];
    snprintf(path, sizeof path, "%s/stadiums/last.txt", S.root);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", pes6_stadiums_name() ? pes6_stadiums_name() : ""); fclose(f); }
    fprintf(stderr, "[stadiums] %s\n", pes6_stadiums_name() ? pes6_stadiums_name() : "the game's own");
}
