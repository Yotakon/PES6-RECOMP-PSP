/* PES6PORT -- texturas de botines por jugador desde assets/boots.p6pak (docs/90).
 *
 * El juego tiene sus texturas de botin en la tabla hash 0x089E84B8 (id en +4, objeto en +8,
 * texeles en objeto+0x40): ids 0x514..0x516 (256x128, cerca) y 0x517..0x519 (64x32, lejos).
 * Cada textura de 256x128 tiene tres paneles side by side (85x128 cada uno); el juego elige el
 * panel segun el tipo de botin con la escala/desplazamiento de UV del GE. tools/boots_pack.py
 * compone la textura 256x128 repitiendo el panel del PNG en los tres, igual que el antiguo
 * boots.c, y la guarda como PNG dentro del P6PAK para no leer PNG sueltos en runtime.
 *
 * P6PAK v1 (docs/56, docs/90), entradas nuevas:
 *   type 13 BOOT_TEX  id = (13 << 24) | boot_id, payload = PNG 256x128 (RGBA)
 *   type 14 BOOT_MAP  id = (14 << 24) | player_id, payload = u32 LE boot_id
 * */
#include "boots.h"

#include "png.h"

#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#define TYPE_BOOT_TEX 13u
#define TYPE_BOOT_MAP 14u
#define MAX_PLAYER    8192
#define MAX_BOOT_TEX  MAX_PLAYER            /* cada jugador puede tener el suyo */
#define MAX_PAK       (512L << 20)
#define TEX_HASH      0x089E84B8u
#define BOOT_ID       0x514u

typedef struct {
    uint32_t id;                     /* boot_id (24 bits bajos) */
    uint32_t off, size, crc;
    int state;                       /* 0 sin cargar, 1 lista, -1 fallo */
    int sw, sh;                      /* tamano de small (64x32) */
    uint32_t *big, *small;           /* 256x128 y 64x32, 0xAABBGGRR */
} boot_tex;

static struct {
    int inited, on, nrules;
    char path[1200];
    boot_tex *tex;                   /* ordenadas por boot_id */
    int ntex;
    int16_t *player;                 /* indice en tex, o -1 */
    volatile uint32_t texels[6];
} B;

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int cmp_boot(const void *a, const void *b) {
    const uint32_t x = ((const boot_tex *)a)->id, y = ((const boot_tex *)b)->id;
    return x < y ? -1 : x > y;
}

static int find_boot(uint32_t id) {
    const boot_tex key = { .id = id };
    const boot_tex *t = B.ntex ? bsearch(&key, B.tex, (size_t)B.ntex, sizeof *B.tex, cmp_boot) : NULL;
    return t ? (int)(t - B.tex) : -1;
}

/* Lee una entrada del PAK a memoria (malloc, sin NUL). Valida rango y CRC32. */
static uint8_t *pak_read(const char *path, uint32_t off, uint32_t size, uint32_t crc) {
    if (size > (16u << 20)) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *buf = malloc(size ? size : 1);
    if (!buf || fseek(f, (long)off, SEEK_SET) != 0 || fread(buf, 1, size, f) != size) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    uLong c = crc32(0L, Z_NULL, 0);
    c = crc32(c, buf, (uInt)size);
    if ((uint32_t)c != crc) {
        free(buf);
        return NULL;
    }
    return buf;
}

static int load_tex(boot_tex *t) {
    if (t->state) return t->state > 0;
    t->state = -1;
    uint8_t *data = pak_read(B.path, t->off, t->size, t->crc);
    if (!data) {
        fprintf(stderr, "[boots] textura %u: no se pudo leer o CRC malo\n", t->id);
        return 0;
    }
    int w = 0, h = 0;
    uint32_t *px = pes6_png_load_mem(data, t->size, &w, &h);
    free(data);
    if (!px || w != 256 || h != 128) {
        fprintf(stderr, "[boots] textura %u: se esperaba PNG 256x128, hay %dx%d\n", t->id, w, h);
        free(px);
        return 0;
    }
    const pes6_img src = { w, h, px };
    pes6_img dst = { 0, 0, NULL };
    if (!pes6_img_resize(&src, &dst, 64, 32) || !dst.px) {
        fprintf(stderr, "[boots] textura %u: no se pudo reducir a 64x32\n", t->id);
        free(px);
        free(dst.px);
        return 0;
    }
    t->big = px;
    t->small = dst.px;
    t->sw = 64;
    t->sh = 32;
    t->state = 1;
    return 1;
}

static void find_texels(void) {
    for (uint32_t i = 0; i < 6; i++) {
        const uint32_t id = BOOT_ID + i;
        uint32_t e = psp_read32(TEX_HASH + 4u * (id & 0x7Fu));
        for (int guard = 0; guard < 256 && e >= 0x08800000u && e < 0x0A000000u; guard++) {
            if (psp_read32(e + 4) == id) {
                const uint32_t obj = psp_read32(e + 8);
                if (obj >= 0x08800000u && obj < 0x0A000000u)
                    B.texels[i] = (obj + 0x40u) & 0x0FFFFFFFu;
                break;
            }
            e = psp_read32(e);
        }
    }
}

int pes6_boots_init(const char *root) {
    if (B.inited) return B.nrules;
    B.inited = 1;
    B.ntex = 0;
    B.nrules = 0;
    const char *off = getenv("PES6_BOOTS");
    if (off && *off == '0') return 0;
    const char *env = getenv("PES6_BOOTS_PAK");
    if (env && *env) snprintf(B.path, sizeof B.path, "%s", env);
    else snprintf(B.path, sizeof B.path, "%s/assets/boots.p6pak", root && *root ? root : ".");
    FILE *f = fopen(B.path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    const long flen = ftell(f);
    if (flen < 16 || flen > MAX_PAK || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    uint8_t head[16];
    if (fread(head, 1, 16, f) != 16 || memcmp(head, "P6PK", 4) || rd32(head + 4) != 1) {
        fprintf(stderr, "[boots] %s: no es un P6PAK v1 valido\n", B.path);
        fclose(f);
        return 0;
    }
    const uint32_t n = rd32(head + 8);
    const uint64_t idx_end = 16ull + (uint64_t)n * 32ull;
    if (n > 65536u || idx_end > (uint64_t)flen) {
        fprintf(stderr, "[boots] %s: indice P6PAK invalido\n", B.path);
        fclose(f);
        return 0;
    }
    uint8_t *index = n ? malloc((size_t)n * 32) : NULL;
    const int read_ok = !n || (index && fread(index, 32, n, f) == n);
    fclose(f);
    if (!read_ok) { free(index); return 0; }
    typedef struct { uint32_t id, type, off, size, crc; } ent;
    ent *ents = n ? calloc(n, sizeof *ents) : NULL;
    B.tex = n ? calloc(MAX_BOOT_TEX, sizeof *B.tex) : NULL;
    if (n && (!ents || !B.tex)) { free(ents); free(index); free(B.tex); B.tex = NULL; return 0; }
    uint32_t ne = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *raw = index + 32 * (size_t)i;
        const uint32_t id = rd32(raw), type = rd32(raw + 4), flags = rd32(raw + 8);
        const uint32_t o = rd32(raw + 12), sz = rd32(raw + 16), crc = rd32(raw + 20);
        const uint32_t ver = rd32(raw + 24);
        if (type != TYPE_BOOT_TEX && type != TYPE_BOOT_MAP) continue;
        if (ver != 1 || flags || o < idx_end || (uint64_t)o + sz > (uint64_t)flen || !sz) {
            fprintf(stderr, "[boots] %s: entrada %08X invalida\n", B.path, id);
            continue;
        }
        ents[ne++] = (ent){ id, type, o, sz, crc };
    }
    /* Texturas primero. */
    for (uint32_t i = 0; i < ne; i++) {
        if (ents[i].type != TYPE_BOOT_TEX) continue;
        if ((ents[i].id >> 24) != TYPE_BOOT_TEX || B.ntex >= MAX_BOOT_TEX) continue;
        boot_tex *t = &B.tex[B.ntex++];
        memset(t, 0, sizeof *t);
        t->id = ents[i].id & 0xFFFFFFu;
        t->off = ents[i].off; t->size = ents[i].size; t->crc = ents[i].crc;
    }
    free(index);
    if (B.ntex) qsort(B.tex, (size_t)B.ntex, sizeof *B.tex, cmp_boot);
    int16_t *player = malloc(MAX_PLAYER * sizeof *player);
    if (!player) { free(ents); free(B.tex); B.tex = NULL; B.ntex = 0; return 0; }
    memset(player, 0xFF, MAX_PLAYER * sizeof *player);
    B.player = player;
    for (uint32_t i = 0; i < ne; i++) {
        if (ents[i].type != TYPE_BOOT_MAP) continue;
        if ((ents[i].id >> 24) != TYPE_BOOT_MAP) continue;
        const uint32_t pid = ents[i].id & 0xFFFFFFu;
        if (pid >= MAX_PLAYER) continue;
        if (ents[i].size != 4) continue;
        uint8_t *p = pak_read(B.path, ents[i].off, ents[i].size, ents[i].crc);
        if (!p) {
            fprintf(stderr, "[boots] jugador %u: entrada de mapa con CRC malo\n", pid);
            continue;
        }
        const uint32_t bid = rd32(p);
        free(p);
        const int ti = find_boot(bid);
        if (ti < 0) {
            fprintf(stderr, "[boots] jugador %u: textura de botin %u inexistente\n", pid, bid);
            continue;
        }
        if (B.player[pid] < 0) {
            B.player[pid] = (int16_t)ti;
            B.nrules++;
        }
    }
    free(ents);
    if (!B.nrules) {
        fprintf(stderr, "[boots] %s: sin asignaciones jugador->botin\n", B.path);
        B.on = 1;                    /* texturas presentes pero sin reglas: no hace nada */
        return 0;
    }
    B.on = 1;
    fprintf(stderr, "[boots] %d textura(s), %d jugador(es) en %s\n", B.ntex, B.nrules, B.path);
    return B.nrules;
}

int pes6_boots_count(void) { return B.nrules; }

int pes6_boots_prepare(int player) {
    if (!B.on || player <= 0 || player >= MAX_PLAYER || !B.player) return -1;
    const int ti = B.player[player];
    if (ti < 0 || ti >= B.ntex) return -1;
    if (!load_tex(&B.tex[ti])) return -1;
    if (!B.texels[0] || !B.texels[1] || !B.texels[2] ||
        !B.texels[3] || !B.texels[4] || !B.texels[5])
        find_texels();
    return ti;
}

const uint32_t *pes6_boots_swap(int boot, int w, int h, uint32_t addr) {
    if (!B.on || boot < 0 || boot >= B.ntex) return NULL;
    boot_tex *t = &B.tex[boot];
    if (t->state != 1) return NULL;
    const uint32_t a = addr & 0x0FFFFFFFu;
    if (!a) return NULL;
    const int big = w == 256 && h == 128, small = w == 64 && h == 32;
    if (!big && !small) return NULL;
    if (!B.texels[0] || !B.texels[1] || !B.texels[2] ||
        !B.texels[3] || !B.texels[4] || !B.texels[5])
        find_texels();
    for (int i = 0; i < 6; i++)
        if (B.texels[i] == a && (i < 3 ? big : small))
            return big ? t->big : t->small;
    return NULL;
}
