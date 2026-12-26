/* PES6PORT — logos/escudos/banderas desde assets/logos.p6pak (logos.h, docs/80).
 *
 * Lee el contenedor P6PAK v1 <root>/assets/logos.p6pak (o PES6_LOGOS=<archivo.p6pak>), con dos
 * entradas type=5 CREST: id 2350 = banco .flg completo de 64x64 e id 2347 = banco de 32x32.
 * Valida cabecera/CRC/tamano y pone cada banco sobre la imagen del disco (0_text.afs) tal cual.
 * No se leen PNG sueltos de mods: para editar logos se usa tools/logos_pack.py y se repone el
 * contenedor. PES6_LOGOS=0 lo apaga. */
#include "logos.h"

#include "afs_mods.h"

#include <psprecomp/hle.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

#define BASE      0x20
#define AFS_SLOT  0x8000
#define SLOT_32   2347
#define SLOT_64   2350
#define BANK_MAX  (4u << 20)
#define P6PK_MAX  (16u << 20)
#define P6PK_CREST 5u

typedef struct {
    uint32_t count, pal_off, psize, pal_len;
    const uint8_t *pal;
} Bgroup;

typedef struct {
    const uint8_t *raw;
    uint32_t len;
    int w, h, imgsz;
    Bgroup g[3];
} Bank;

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Valida la cabecera y las tablas del banco .flg (no descomprime sus entradas). */
static int bank_parse(const uint8_t *d, uint32_t len, Bank *b) {
    memset(b, 0, sizeof *b);
    if (len < 0x50 || rd32(d) != 0x500) return 0;
    const uint32_t total = rd32(d + 4) + BASE;
    if (total > len || total < 0x50) return 0;
    b->raw = d;
    b->len = len;
    b->w = d[0x24];
    b->h = d[0x25];
    b->imgsz = b->w * b->h;
    if (b->w < 8 || b->w > 64 || b->h != b->w || d[0x26] != d[0x24] || d[0x27] != d[0x25] ||
        (uint32_t)b->imgsz != rd32(d + 0x20))
        return 0;
    uint32_t counts = 0;
    for (int g = 0; g < 3; g++) {
        b->g[g].count = rd32(d + 0x2c + 12 * g);
        b->g[g].pal_off = rd32(d + 0x30 + 12 * g);
        b->g[g].psize = rd32(d + 0x34 + 12 * g);
        if (b->g[g].count > 512 || b->g[g].pal_off > total) return 0;
        counts += b->g[g].count;
    }
    const uint32_t tables_end = 0x50 + counts * 8;
    if (tables_end > total) return 0;
    for (int g = 0; g < 3; g++) {
        const uint32_t next = g < 2 ? b->g[g + 1].pal_off : total;
        if (next < b->g[g].pal_off) return 0;
        b->g[g].pal_len = next - b->g[g].pal_off;
        if (b->g[g].pal_len > 1024 || (g < 2 && b->g[g].pal_len < 1024)) return 0;
        b->g[g].pal = d + BASE + b->g[g].pal_off;
    }
    uint32_t p = 0x50;
    for (int g = 0; g < 3; g++) {
        for (uint32_t i = 0; i < b->g[g].count; i++) {
            const uint32_t zlen = (uint32_t)d[p + 2] | (uint32_t)d[p + 3] << 8;
            const uint32_t off = rd32(d + p + 4);
            p += 8;
            if (!zlen || BASE + off + zlen > total) return 0;
        }
    }
    return 1;
}

static uint8_t *read_file_all(const char *path, uint32_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    const long n = ftell(f);
    if (n < 16 || n > (long)P6PK_MAX || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *d = malloc((size_t)n);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    if (d) *len = (uint32_t)n;
    return d;
}

/* Un banco del contenedor P6PAK v1 (docs/56, docs/80): entrada type=5 CREST, id 2350/2347,
 * payload = el banco .flg completo; CRC32 comprobado. NULL si falta o esta mal. */
static uint8_t *container_bank(const char *path, int slot, uint32_t *len) {
    uint32_t flen = 0;
    uint8_t *f = read_file_all(path, &flen);
    if (!f) return NULL;
    uint8_t *out = NULL;
    if (flen < 16 || memcmp(f, "P6PK", 4) || rd32(f + 4) != 1) {
        fprintf(stderr, "[logos] %s: not a P6PAK v1 container\n", path);
        free(f);
        return NULL;
    }
    const uint32_t n = rd32(f + 8);
    const uint64_t idx_end = 16ull + (uint64_t)n * 32ull;
    if (n > 64 || idx_end > flen) {
        fprintf(stderr, "[logos] %s: bad P6PAK index\n", path);
        free(f);
        return NULL;
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = f + 16 + 32 * i;
        const uint32_t id = rd32(e), type = rd32(e + 4);
        const uint32_t off = rd32(e + 12), size = rd32(e + 16), crc = rd32(e + 20);
        const uint32_t ver = rd32(e + 24);
        if (id != (uint32_t)slot || type != P6PK_CREST) continue;
        if (ver != 1 || off < idx_end || (uint64_t)off + size > flen) {
            fprintf(stderr, "[logos] %s: CREST %d out of range\n", path, slot);
            free(f);
            return NULL;
        }
        uLong c = crc32(0L, Z_NULL, 0);
        c = crc32(c, f + off, (uInt)size);
        if ((uint32_t)c != crc) {
            fprintf(stderr, "[logos] %s: CREST %d bad CRC\n", path, slot);
            free(f);
            return NULL;
        }
        out = malloc(size);
        if (out) memcpy(out, f + off, size);
        if (out) *len = size;
        break;
    }
    free(f);
    return out;
}

int pes6_logos_init(const char *mods, const char *id, const char *root) {
    (void)mods; (void)id;
    const char *env = getenv("PES6_LOGOS");
    if (env && *env == '0') return 0;
    if (!root || !*root) root = ".";
    char container[1200];
    if (env && *env) {
        struct stat st;
        if (stat(env, &st) != 0 || !S_ISREG(st.st_mode)) {
            fprintf(stderr, "[logos] %s: solo se admite un archivo P6PAK de logos\n", env);
            return 0;
        }
        snprintf(container, sizeof container, "%s", env);
    } else {
        snprintf(container, sizeof container, "%s/assets/logos.p6pak", root);
    }
    struct stat csb;
    if (stat(container, &csb) != 0 || !S_ISREG(csb.st_mode)) return 0;
    static const int slots[2] = { SLOT_32, SLOT_64 };
    int applied = 0;
    for (int s = 0; s < 2; s++) {
        const int slot = slots[s];
        const int want_w = slot == SLOT_32 ? 32 : 64;
        uint32_t clen = 0;
        uint8_t *base = container_bank(container, slot, &clen);
        if (!base) continue;
        Bank check;
        if (!bank_parse(base, clen, &check)) {
            fprintf(stderr, "[logos] %s: bank %d is not a PSP .flg bank\n", container, slot);
            free(base);
            continue;
        }
        const int bw = check.w, bh = check.h;
        if (bw != want_w || bh != want_w) {
            fprintf(stderr, "[logos] %s: bank %d is %dx%d, expected %dx%d\n",
                    container, slot, bw, bh, want_w, want_w);
            free(base);
            continue;
        }
        if (pes6_afs_slot_data("0_text.afs", (uint32_t)slot, base, clen)) applied++;
        else fprintf(stderr, "[logos] %s: bank %d could not be laid over the disc\n", container, slot);
        free(base);
    }
    if (applied) fprintf(stderr, "[logos] container %s: %d bank(s) applied\n", container, applied);
    return applied;
}
