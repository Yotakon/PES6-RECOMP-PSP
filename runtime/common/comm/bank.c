#include "bank.h"
#include "smallio.h"

#include <stdlib.h>
#include <string.h>

int bank_open(bank_t *b, const char *path) {
    memset(b, 0, sizeof *b);
    FILE *f = pes6_fopen(path, "rb", 4096);
    if (!f) return -1;
    uint8_t h[8];
    if (fread(h, 1, 8, f) != 8 || memcmp(h, "AFS", 4)) { fclose(f); return -1; }
    const uint32_t n = (uint32_t)h[4] | (uint32_t)h[5] << 8 | (uint32_t)h[6] << 16 | (uint32_t)h[7] << 24;
    if (!n || n > 100000) { fclose(f); return -1; }
    uint32_t *tab = malloc((size_t)n * 8);
    if (!tab) { fclose(f); return -1; }
    if (fread(tab, 8, n, f) != n) { free(tab); fclose(f); return -1; }
    b->f = f;
    b->count = n;
    b->tab = tab;
    return 0;
}

void bank_close(bank_t *b) {
    if (b->f) fclose(b->f);
    free(b->tab);
    memset(b, 0, sizeof *b);
}
