/* Host harness for runtime/common/logos.c (docs/80, tools/logos_test.sh):
 * replaces the disc/HLE calls so the rebuilt banks can be checked without the game.
 *
 *   logos_host <base banks dir> <mods dir> <mod id> <output dir> <root>
 *
 * <base banks dir>/bank2347.flg and bank2350.flg stand in for the ISO's 0_text.afs banks;
 * <root>/assets/logos.p6pak es el contenedor P6PAK que lee el runtime; los bancos aplicados
 * se escriben en <output dir>/out2347.flg y out2350.flg. No se usan PNG sueltos de mods. */
#include "logos.h"

#include <psprecomp/hle.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_base;
static const char *g_out;

int psp_io_disc_read(const char *path, int64_t at, void *buf, uint32_t n) {
    if (strcmp(path, "PSP_GAME/USRDIR/0_text.afs")) return -1;
    if (at % 0x8000) return -1;
    const int slot = (int)(at / 0x8000);
    char file[1024];
    snprintf(file, sizeof file, "%s/bank%d.flg", g_base, slot);
    FILE *f = fopen(file, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    const long len = ftell(f);
    /* the real ISO read is at slot*32 KB inside 0_text.afs; here the file IS the member */
    if (n > (uint32_t)len || fseek(f, 0, SEEK_SET) != 0 || fread(buf, 1, n, f) != n) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

int pes6_afs_slot_data(const char *archive, uint32_t slot, const void *data, uint32_t len) {
    if (strcmp(archive, "0_text.afs")) return 0;
    char file[1024];
    snprintf(file, sizeof file, "%s/out%u.flg", g_out, slot);
    FILE *f = fopen(file, "wb");
    if (!f) return 0;
    const int ok = fwrite(data, 1, len, f) == len;
    fclose(f);
    return ok ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc != 6) {
        fprintf(stderr, "usage: %s <base banks dir> <mods dir> <mod id> <output dir> <root>\n", argv[0]);
        return 2;
    }
    g_base = argv[1];
    g_out = argv[4];
    const int n = pes6_logos_init(argv[2], argv[3], argv[5]);
    printf("banks applied: %d\n", n);
    return n == 2 ? 0 : 1;
}
