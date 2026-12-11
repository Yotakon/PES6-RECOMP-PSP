/* PES6PORT — host test of the kits module (kits.c, docs/45), outside the game.
 *
 *   cc -O1 -o /tmp/kits_test tools/kits_test.c runtime/common/kits.c runtime/common/png.c \
 *      -Iruntime/common -Ithird_party/psprecomp/include -lz
 *   read AFS_OFF AFS_SIZE <<< "$(python3 tools/afs_dump.py where <iso> 0_text.afs)"
 *   /tmp/kits_test <iso> $AFS_OFF $AFS_SIZE <mod dir> <team> <slot 0..3> ;;
 *                [kit.pam] [numbers.pam] [shorts.pam] [font.pam]
 *
 * It fakes the 24 MB of guest RAM the game would have, feeds the module the same read the game
 * makes of one kit entry of 0_text.afs, asks it for the 256x128 texture the GE would bind, and
 * checks the KITINFO bytes it wrote in the team database. The mod dir is one the port would see
 * (uni/map.txt + <folder>/<ga|gb|pa|pb>/{all.png|shirt.png,config.txt}). */
#include "kits.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RAM_BASE 0x08800000u
#define RAM_SIZE 0x1800000u

static uint8_t *ram;

static uint8_t *at(uint32_t a) {
    if (a < RAM_BASE || a >= RAM_BASE + RAM_SIZE) {
        fprintf(stderr, "kits_test: read outside the guest RAM: %08x\n", a);
        exit(2);
    }
    return ram + (a - RAM_BASE);
}

uint8_t psp_read8(uint32_t a) { return *at(a); }
uint16_t psp_read16(uint32_t a) { uint16_t v; memcpy(&v, at(a), 2); return v; }
uint32_t psp_read32(uint32_t a) { uint32_t v; memcpy(&v, at(a), 4); return v; }
void psp_write8(uint32_t a, uint8_t v) { *at(a) = v; }
void psp_write16(uint32_t a, uint16_t v) { memcpy(at(a), &v, 2); }
void psp_write32(uint32_t a, uint32_t v) { memcpy(at(a), &v, 4); }

/* The HD image a swap offers (ge_gl draws it at its own size). */
static const uint32_t *g_hd;
static int g_hd_w, g_hd_h;
void pes6_ge_swap_hd(const uint32_t *px, int w, int h) { g_hd = px; g_hd_w = w; g_hd_h = h; }

/* What ge.c tells a swap hook about the texture being bound. */
static int g_fmt = 5;
static uint32_t g_clut[16];
int pes6_ge_tex_format(void) { return g_fmt; }
uint32_t pes6_ge_tex_clut(int index) { return g_clut[index & 15]; }

/* The GE's swap list: kits.c adds its hook here; the test calls it. */
static const uint32_t *(*swap_fn)(uint64_t, int, int, uint32_t, const uint32_t *(*)(void));

void pes6_ge_add_tex_swap(const uint32_t *(*fn)(uint64_t, int, int, uint32_t, const uint32_t *(*)(void))) {
    swap_fn = fn;
}
/* What the game would draw: for the parts test, a texture whose palette marks the regions as
 * Kitserver's masks do (blue = shorts, yellow = socks). */
const uint32_t *pes6_ge_swap_base(void) {
    static uint32_t px[256 * 128];
    static int done;
    if (!done) {
        for (int y = 0; y < 128; y++)
            for (int x = 0; x < 256; x++)
                px[y * 256 + x] = (x < 128 ? 0x00FF0000u : 0x0000FFFFu) | 0xFF000000u;  /* 0xAABBGGRR */
        done = 1;
    }
    return px;
}

/* The runtime's side of the io hook (iofilemgr.c calls it for every disc read). */
void psp_io_disc_read_notify(int64_t pos, size_t n);

/* The disc: the real ISO. psp_io_disc_extent says where 0_text.afs lies in the image and
 * psp_io_disc_read reads an offset *inside* the file, as the runtime's io layer does. */
static FILE *iso;
static int64_t afs_off, afs_size;

int psp_io_disc_extent(const char *path, int64_t *off, int64_t *size) {
    (void)path;
    *off = afs_off;
    *size = afs_size;
    return 0;
}

int psp_io_disc_read(const char *path, int64_t off, void *buf, uint32_t n) {
    (void)path;
    if (off < 0 || off + (int64_t)n > afs_size) return -1;
    if (fseek(iso, (long)(afs_off + off), SEEK_SET) != 0 || fread(buf, 1, n, iso) != n) return -1;
    return 0;
}

/* The sector/length table of a PES 6 .afs (no magic): 8 bytes an entry, from the file's start. */
static int afs_entry_offset(FILE *f, int64_t afs, int entry, int64_t *off, uint32_t *len) {
    uint8_t e[8];
    if (fseek(f, (long)(afs + 8 * (int64_t)entry), SEEK_SET) != 0 || fread(e, 1, 8, f) != 8) return 0;
    uint32_t s, l;
    memcpy(&s, e, 4);
    memcpy(&l, e + 4, 4);
    *off = afs + (int64_t)s * 2048;
    *len = l * 2048;
    return l > 0;
}

static void pam(const char *path, const uint32_t *px, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", w, h);
    fwrite(px, 4, (size_t)w * h, f);
    fclose(f);
    printf("wrote %s\n", path);
}

int main(int argc, char **argv) {
    if (argc < 7) {
        fprintf(stderr, "usage: %s <iso> <afs_off> <afs_size> <mod dir> <team> <slot 0..3> [out.pam]\n", argv[0]);
        return 2;
    }
    afs_off = strtoll(argv[2], NULL, 0);
    afs_size = strtoll(argv[3], NULL, 0);
    const char *mod = argv[4];
    const int team = atoi(argv[5]), slot = atoi(argv[6]);
    if (team < 0 || team >= 277 || slot < 0 || slot > 3) return 2;
    ram = calloc(1, RAM_SIZE);
    if (!ram) return 1;
    iso = fopen(argv[1], "rb");
    if (!iso) { perror(argv[1]); return 1; }
    printf("0_text.afs at 0x%llx, %lld bytes\n", (unsigned long long)afs_off, (long long)afs_size);

    /* <mod dir>/uni, or <mod dir>/test/uni (the hand-made tree of the examples) */
    char probe[900];
    snprintf(probe, sizeof probe, "%s/uni/map.txt", mod);
    if (access(probe, R_OK) == 0) {
        char root[900];
        snprintf(root, sizeof root, "%s", mod);
        char *slash = strrchr(root, '/');
        const char *id = slash ? slash + 1 : mod;
        if (slash) *slash = 0;
        pes6_kits_init(slash ? root : ".", id);
    } else {
        pes6_kits_init(mod, "test");
    }
    if (!swap_fn) { fprintf(stderr, "the kits module did not register a swap\n"); return 1; }

    const int entry = 5606 + 12 * team + 3 * slot;      /* GA_KIT, GB_KIT, PA_SHIRT, PB_SHIRT */
    int64_t off;
    uint32_t len;
    if (!afs_entry_offset(iso, afs_off, entry, &off, &len)) { fprintf(stderr, "entry %d empty\n", entry); return 1; }
    printf("entry %d at 0x%llx, %u bytes\n", entry, (unsigned long long)off, len);

    psp_io_disc_read_notify(off, len);                  /* the game's read of the kit */

    /* the GE asks for the 256x128 the game decoded */
    static const uint32_t *base;
    const uint32_t *px = swap_fn(0, 256, 128, 0x09A89950u, &pes6_ge_swap_base);
    if (!px) { fprintf(stderr, "no kit for the 256x128 texture\n"); return 1; }
    printf("kit image: 256x128\n");
    printf("hd image: %dx%d\n", g_hd_w, g_hd_h);
    if (argc > 7) pam(argv[7], px, 256, 128);

    /* the far copy the game decodes from the same entry (128x64), and the gloves (64x128, keepers) */
    const uint32_t *far = swap_fn(0, 128, 64, 0x09D00000u, &pes6_ge_swap_base);
    printf("far image: 128x64 %s\n", far ? "ok" : "MISSING");
    const uint32_t *gl = swap_fn(0, 64, 128, 0x09D10000u, &pes6_ge_swap_base);
    printf("gloves: 64x128 %s\n", gl ? "ok" : "(none)");

    /* numbers (256x128, 4 bits) and the shorts variant (another CLUT, Kitserver's images 1/2) */
    const int num_entry = 5606 + 12 * team + 3 * slot + 1, font_entry = num_entry + 1;
    if (afs_entry_offset(iso, afs_off, num_entry, &off, &len)) {
        psp_io_disc_read_notify(off, len);
        g_fmt = 4;                                   /* the game's own palette: shirt numbers */
        uint32_t ridx = 0, rcol = 0;
        if (pes6_kits_numbers_ref(&ridx, &rcol))
            printf("numbers reference: index %u colour %06x\n", ridx, rcol);
        for (int i = 0; i < 16; i++) g_clut[i] = rcol;
        const uint32_t *num = swap_fn(0, 256, 128, 0x09E00000u, &pes6_ge_swap_base);
        printf("numbers: %s\n", num ? "ok" : "MISSING");
        if (num && argc > 8) pam(argv[8], num, 256, 128);
        g_clut[ridx & 15] = 0x0000FFu;               /* another palette: the shorts numbers */
        const uint32_t *sh = swap_fn(0, 256, 128, 0x09E10000u, &pes6_ge_swap_base);
        printf("shorts numbers: %s\n", sh ? "ok" : "(none)");
        if (sh && argc > 9) pam(argv[9], sh, 256, 128);
    }
    if (afs_entry_offset(iso, afs_off, font_entry, &off, &len)) {
        psp_io_disc_read_notify(off, len);
        g_fmt = 4;
        const uint32_t *fo = swap_fn(0, 256, 64, 0x09E20000u, &pes6_ge_swap_base);
        printf("font: %s\n", fo ? "ok" : "MISSING");
        if (fo && argc > 10) pam(argv[10], fo, 256, 64);
    }

    /* the team database: KITPACKINFO of the team, 62 B a kit (gkHome, plHome, gkAway, plAway) */
    const uint32_t db = team < 64 ? 0x0992E310u + 352u * (uint32_t)team : 0x09933B10u + 544u * (uint32_t)(team - 64);
    static const int idx[4] = { 0, 2, 1, 3 };
    const uint32_t k = db + 62u * (uint32_t)idx[slot];
    printf("KITINFO at 0x%08x: kitType=%d model=%d collar=%d radar=%04x shorts=%04x\n", k, psp_read8(k + 0x3A),
           psp_read8(k + 0x3C), psp_read8(k + 0x2A), psp_read16(k + 0x00), psp_read16(k + 0x0A));
    if (psp_read8(k + 0x3A) != 1) { fprintf(stderr, "kitType was not set\n"); return 1; }
    return 0;
}
