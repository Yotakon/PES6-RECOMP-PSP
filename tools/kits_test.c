/* PES6PORT — host test of the kits module (kits.c, docs/45, docs/82 and docs/84), outside the game.
 *
 *   cc -O1 -o /tmp/kits_test tools/kits_test.c runtime/common/kits.c runtime/common/png.c \
 *      -Iruntime/common -Ithird_party/psprecomp/include -lz
 *   /tmp/kits_test <0_text.afs> <afs_off> <afs_size> <mod dir> <team> <slot 0..3> ;;
 *                 [kit.pam] [numbers.pam] [shorts.pam] [font.pam]
 *
 * `<0_text.afs>` is the extracted PSP file (sector table) or the ISO with its AFS offset/size
 * (`tools/afs_dump.py where <iso> 0_text.afs`); `<mod dir>` is the port's mods root (with
 * `uni/map.txt` and kit folders) or a root whose `uni/` is directly there.
 *
 * Environment:
 *   PES6_IO_ROOT      root with assets/kits.p6pak (default: current directory)
 *   PES6_KITS_PAK     explicit kits.p6pak (otherwise <PES6_IO_ROOT>/assets/kits.p6pak)
 *   PES6_TEST_MODEL   KITINFO model byte to put in the fake team database before the bind;
 *                     the test checks that pes6_kits_bound_model() returns it
 *   PES6_TEST_GAME_KIT=1  accept that no mod/PAK kit replaces the texture (px NULL): lets the
 *                     model link be tested for a team that keeps the game's kit
 *
 * It fakes the 24 MB of guest RAM the game would have, feeds the module the same read the game
 * makes of one kit entry of 0_text.afs, decodes the PSP palette as the GE CLUT and asks for the
 * 256x128 texture the GE would bind, plus the far copy and the keeper gloves. The palette of the
 * bound PSP kit is what lets kits.c identify (team, slot); with assets/kits.p6pak the kit comes
 * from the PC PAK (types 8/9/10, HD offered) or the legacy PS2 PAK (type 7), and without it the
 * bind is left to the game. The rebuilt 4-bit numbers/font sheets are captured from the virtual
 * AFS and decoded to check their size and colours. */
#include "kits.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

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
static uint32_t g_clut[256];
int pes6_ge_tex_format(void) { return g_fmt; }
uint32_t pes6_ge_tex_clut(int index) { return g_clut[index & 0xFF]; }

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

/* Las entradas de numeros/fuentes reconstruidas por kits.c se guardan aqui (como el AFS virtual
 * del port) para poder comprobarlas sin el juego. */
#define VSHEETS 4096
#define VSHEET_MAX (16384u + 32u)
typedef struct { int entry; uint8_t *data; uint32_t len; } vsheet;
static vsheet g_vsh[VSHEETS];
static int g_nvsh;

int psp_io_disc_virtual(uint32_t lbn, const void *data, uint32_t len) {
    if (lbn < 0x00E00000u || len > VSHEET_MAX || !data) return -1;
    const int entry = 5606 + (int)((lbn - 0x00E00000u) / 8u);
    for (int i = 0; i < g_nvsh; i++)
        if (g_vsh[i].entry == entry) {
            free(g_vsh[i].data);
            g_vsh[i].data = malloc(len);
            if (!g_vsh[i].data) return -1;
            memcpy(g_vsh[i].data, data, len);
            g_vsh[i].len = len;
            return 0;
        }
    if (g_nvsh >= VSHEETS) return -1;
    g_vsh[g_nvsh].data = malloc(len);
    if (!g_vsh[g_nvsh].data) return -1;
    memcpy(g_vsh[g_nvsh].data, data, len);
    g_vsh[g_nvsh].len = len;
    g_vsh[g_nvsh].entry = entry;
    g_nvsh++;
    return 0;
}
int pes6_kserv_toc_point(int entry, uint32_t lbn, uint32_t len) {
    (void)lbn;
    if (!len) {                                      /* sheet_forget: vuelve la entrada del juego */
        for (int i = 0; i < g_nvsh; i++)
            if (g_vsh[i].entry == entry) {
                free(g_vsh[i].data);
                g_vsh[i] = g_vsh[--g_nvsh];
                break;
            }
        return 0;
    }
    return 1;
}

/* The disc: the real 0_text.afs (or ISO + AFS offset). psp_io_disc_extent says where 0_text.afs
 * lies and psp_io_disc_read reads an offset *inside* the file, as the runtime's io layer does. */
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

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* PSP kit entry (K XOR + zlib -> container -> image `img`) -> 256 CLUT entries RGBA as GE. */
static int load_psp_clut(FILE *f, int64_t afs, int entry, int img, uint32_t out[256]) {
    int64_t off;
    uint32_t len;
    if (!afs_entry_offset(f, afs, entry, &off, &len) || len > (1u << 18)) return 0;
    uint8_t *e = malloc(len);
    if (!e) return 0;
    if (fseek(f, (long)(afs + off), SEEK_SET) != 0 || fread(e, 1, len, f) != len) { free(e); return 0; }
    if (memcmp(e, "\x00\x06\x01\x00", 4) || le32(e + 4) > len - 32) { free(e); return 0; }
    const uint32_t k0 = le32(e + 0x10), k1 = le32(e + 0x14), k2 = le32(e + 0x18), k3 = le32(e + 0x1C);
    if (k0 | k1 | k2 | k3) {
        const uint32_t at[4] = { 0x20, 0x24, 0x2C, 0x34 };
        const uint32_t mask[4] = { (k2 + k3) & 0x2DD795ACu, (k3 - k1) & 0x5D54FC78u,
                                   (k1 & 0xF7B5B641u) + k0, k0 - (k2 & 0x78D50165u) };
        for (int i = 0; i < 4; i++) {
            uint32_t v = le32(e + at[i]) ^ mask[i];
            memcpy(e + at[i], &v, 4);
        }
    }
    const uint32_t orig = le32(e + 8), comp = le32(e + 4);
    uint8_t *pack = malloc(orig);
    if (!pack) { free(e); return 0; }
    uLongf n = orig;
    if (uncompress(pack, &n, e + 32, comp) != Z_OK || n != orig || orig < 16) { free(pack); free(e); return 0; }
    int ok = 0;
    const uint32_t nimg = le32(pack);
    if ((uint32_t)img < nimg && 12 + 4u * (uint32_t)img <= orig) {
        const uint32_t io = le32(pack + 8 + 4 * (uint32_t)img);
        if (io + 64 <= orig && !memcmp(pack + io, "\x94\x72\x85\x29", 4)) {
            uint16_t pal;
            memcpy(&pal, pack + io + 0x12, 2);
            if (io + pal + 1024u <= orig) {
                for (int k = 0; k < 256; k++) {
                    const uint8_t *c = pack + io + pal + 4 * k;
                    out[k] = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24;
                }
                ok = 1;
            }
        }
    }
    free(pack);
    free(e);
    return ok;
}

static void pam(const char *path, const uint32_t *px, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", w, h);
    fwrite(px, 4, (size_t)w * h, f);
    fclose(f);
    printf("wrote %s\n", path);
}

static uint32_t vle32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Decodifica la entrada 4 bits reconstruida por kits.c (contenedor -> imagen 0) a RGBA 0xAABBGGRR.
 * numbers (256x128) va con el swizzle 16x8 de la hoja de la PSP; font (256x64) es lineal. */
static int vsh_decode(int entry, int *ow, int *oh, uint32_t **opx, uint32_t pal16[16]) {
    const vsheet *v = NULL;
    for (int i = 0; i < g_nvsh; i++)
        if (g_vsh[i].entry == entry) { v = &g_vsh[i]; break; }
    if (!v) return 0;
    int ok = 0;
    uint8_t *pack = NULL;
    const uint32_t comp = vle32(v->data + 4), orig = vle32(v->data + 8);
    if (comp > v->len - 32 || orig > (1u << 16)) return 0;
    pack = malloc(orig);
    if (!pack) return 0;
    uLongf n = orig;
    if (uncompress(pack, &n, v->data + 32, comp) != Z_OK || n != orig) goto done;
    const uint32_t nimg = vle32(pack);
    if (!nimg || nimg > 3 || 12 > orig) goto done;
    const uint32_t off = vle32(pack + 8);
    if (off + 64 > orig) goto done;
    const uint8_t *im = pack + off;
    const uint16_t bits = (uint16_t)(im[0x10] | im[0x11] << 8);
    const uint16_t pal_at = (uint16_t)(im[0x12] | im[0x13] << 8);
    const uint16_t w = (uint16_t)(im[0x14] | im[0x15] << 8);
    const uint16_t h = (uint16_t)(im[0x16] | im[0x17] << 8);
    if (im[0x19] != 4 || w != 256 || (h != 128 && h != 64) || off + pal_at + 64u > orig ||
        off + bits + 128u * h > orig)
        goto done;
    const uint8_t *pal = im + pal_at;
    uint32_t cols[16];
    for (int k = 0; k < 16; k++) {
        cols[k] = (uint32_t)pal[4 * k] | (uint32_t)pal[4 * k + 1] << 8 | (uint32_t)pal[4 * k + 2] << 16 |
                  (uint32_t)pal[4 * k + 3] << 24;
        if (pal16) pal16[k] = cols[k];
    }
    uint32_t *px = malloc((size_t)w * h * 4);
    if (!px) goto done;
    const int swz = h == 128;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < 128; x++) {
            const uint32_t at = swz ? (uint32_t)((y / 8) * 8 + x / 16) * 128u + (y % 8) * 16u + x % 16
                                    : (uint32_t)y * 128u + x;
            const uint8_t b = im[bits + at];
            px[y * 256 + 2 * x] = cols[b & 15];
            px[y * 256 + 2 * x + 1] = cols[b >> 4];
        }
    *ow = w; *oh = h; *opx = px;
    ok = 1;
done:
    free(pack);
    return ok;
}

int main(int argc, char **argv) {
    if (argc < 7) {
        fprintf(stderr, "usage: %s <0_text.afs> <afs_off> <afs_size> <mod dir> <team> <slot 0..3> [out.pam...]\n", argv[0]);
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

    const char *root = getenv("PES6_IO_ROOT");
    if (!root || !*root) root = ".";
    const char *test_model = getenv("PES6_TEST_MODEL");
    const uint32_t db = team < 64 ? 0x0992E310u + 352u * (uint32_t)team : 0x09933B10u + 544u * (uint32_t)(team - 64);
    static const int idx[4] = { 0, 2, 1, 3 };
    const uint32_t k = db + 62u * (uint32_t)idx[slot];
    if (test_model) psp_write8(k + 0x3C, (uint8_t)atoi(test_model));

    char probe[900];
    snprintf(probe, sizeof probe, "%s/uni/map.txt", mod);
    if (access(probe, R_OK) == 0) pes6_kits_init(root, mod, "");
    else pes6_kits_init(root, mod, "test");
    if (!swap_fn) { fprintf(stderr, "the kits module did not register a swap\n"); return 1; }

    const int entry = 5606 + 12 * team + 3 * slot;      /* GA_KIT, GB_KIT, PA_SHIRT, PB_SHIRT */
    int64_t off;
    uint32_t len;
    if (!afs_entry_offset(iso, afs_off, entry, &off, &len)) { fprintf(stderr, "entry %d empty\n", entry); return 1; }
    printf("entry %d at 0x%llx, %u bytes\n", entry, (unsigned long long)off, len);

    psp_io_disc_read_notify(off, len);                  /* the game's read of the kit */

    if (!load_psp_clut(iso, afs_off, entry, 0, g_clut)) { fprintf(stderr, "cannot decode PSP kit palette\n"); return 1; }
    g_fmt = 5;
    g_hd = NULL; g_hd_w = g_hd_h = 0;
    const uint32_t *px = swap_fn(0, 256, 128, 0x09A89950u, &pes6_ge_swap_base);
    const int game_kit = getenv("PES6_TEST_GAME_KIT") != NULL && atoi(getenv("PES6_TEST_GAME_KIT")) != 0;
    if (!px && !game_kit) { fprintf(stderr, "no kit for the 256x128 texture\n"); return 1; }
    int model = pes6_kits_bound_model(0x09A89950u);
    const int want_model = psp_read8(k + 0x3C);      /* ya con el config.txt si el mod lo trae */
    printf("kit image: %s%s\n", px ? "256x128" : "none (game texture)",
           g_hd ? " (HD offered)" : "");
    printf("hd image: %dx%d\n", g_hd_w, g_hd_h);
    printf("bound model: %d (KITINFO %d)%s\n", model, want_model, model == want_model ? " ok" : " MISMATCH");
    if (model != want_model) return 1;
    if (px && argc > 7) pam(argv[7], px, 256, 128);
    if (px && g_hd && argc > 7) {
        char hdpath[1024];
        snprintf(hdpath, sizeof hdpath, "%s.hd.pam", argv[7]);
        pam(hdpath, g_hd, g_hd_w, g_hd_h);
    }

    /* the far copy the game decodes from the same entry (128x64), and the gloves (64x128, keepers) */
    load_psp_clut(iso, afs_off, entry, 1, g_clut);
    const uint32_t *far = swap_fn(0, 128, 64, 0x09D00000u, &pes6_ge_swap_base);
    printf("far image: 128x64 %s\n", far ? "ok" : "MISSING");
    load_psp_clut(iso, afs_off, entry, 2, g_clut);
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
        int vw = 0, vh = 0;
        uint32_t *vpx = NULL, vpal[16];
        if (!num && vsh_decode(num_entry, &vw, &vh, &vpx, vpal)) {
            printf("numbers: rebuilt %dx%d ok (palette[1]=%08x palette[15]=%08x)\n", vw, vh, vpal[1], vpal[15]);
            if (argc > 8) pam(argv[8], vpx, vw, vh);
        } else {
            printf("numbers: %s\n", num ? "ok" : "MISSING");
            if (num && argc > 8) pam(argv[8], num, 256, 128);
        }
        free(vpx);
        vpx = NULL;
        g_clut[ridx & 15] = 0x0000FFu;               /* another palette: the shorts numbers */
        const uint32_t *sh = swap_fn(0, 256, 128, 0x09E10000u, &pes6_ge_swap_base);
        printf("shorts numbers: %s\n", sh ? "ok" : (vsh_decode(num_entry, &vw, &vh, &vpx, vpal) ? "rebuilt ok" : "(none)"));
        if (sh && argc > 9) pam(argv[9], sh, 256, 128);
        free(vpx);
    }
    if (afs_entry_offset(iso, afs_off, font_entry, &off, &len)) {
        psp_io_disc_read_notify(off, len);
        g_fmt = 4;
        const uint32_t *fo = swap_fn(0, 256, 64, 0x09E20000u, &pes6_ge_swap_base);
        int vw = 0, vh = 0;
        uint32_t *vpx = NULL, vpal[16];
        if (!fo && vsh_decode(font_entry, &vw, &vh, &vpx, vpal)) {
            uint32_t best = 0;
            int bn = 0;
            for (int i = 0; i < vw * vh; i++) {
                const uint32_t c = vpx[i];
                if (!(c >> 24)) continue;
                const int l = (int)((c & 0xFF) + ((c >> 8) & 0xFF) + ((c >> 16) & 0xFF));
                if (l > bn) { bn = l; best = c; }
            }
            printf("font: rebuilt %dx%d ok (brightest fill colour %06x)\n", vw, vh, best & 0xFFFFFFu);
            if (argc > 10) pam(argv[10], vpx, vw, vh);
        } else {
            printf("font: %s\n", fo ? "ok" : "MISSING");
            if (fo && argc > 10) pam(argv[10], fo, 256, 64);
        }
        free(vpx);
    }

    /* the team database: KITPACKINFO of the team, 62 B a kit (gkHome, plHome, gkAway, plAway) */
    printf("KITINFO at 0x%08x: kitType=%d model=%d collar=%d radar=%04x shorts=%04x\n", k, psp_read8(k + 0x3A),
           psp_read8(k + 0x3C), psp_read8(k + 0x2A), psp_read16(k + 0x00), psp_read16(k + 0x0A));
    if (psp_read8(k + 0x3A) != 1 && game_kit) {
        /* no mod: the game database belongs to the game, not this module */
    }
    return 0;
}
