/* PES6PORT — editable logo banks (logos.h, docs/80).
 *
 * Reads the disc's .flg banks (0_text.afs slots 2347 32x32 and 2350 64x64), overlays
 * mods/<id>/logos/<id>.png, quantises all flags+crests to the single shared palette the
 * PSP uses, recompresses every entry and lays the rebuilt banks over the disc image. */
#include "logos.h"

#include "afs_mods.h"
#include "png.h"

#include <psprecomp/hle.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>

#define BASE      0x20
#define AFS_SLOT  0x8000
#define SLOT_32   2347
#define SLOT_64   2350
#define BANK_MAX  (4u << 20)
#define P6PK_MAX  (16u << 20)
#define P6PK_CREST 5u
#define QBITS     5
#define QSIZE     (1u << (3 * QBITS))

typedef struct {
    uint16_t id;
    uint32_t zlen;
    uint8_t *z;
} Bent;

typedef struct {
    uint32_t count, pal_off, psize, pal_len;
    Bent *ents;
    const uint8_t *pal;
} Bgroup;

typedef struct {
    const uint8_t *raw;
    uint32_t len;
    int w, h, imgsz;
    Bgroup g[3];
} Bank;

typedef struct {
    int id, w, h;
    uint32_t *px;                      /* 0xAABBGGRR */
} LogoPng;

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void wr16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static int swidx(int i) {
    return (i & ~0x18) | ((i & 8) << 1) | ((i & 16) >> 1);
}

/* ---- .flg bank ---------------------------------------------------------------------------- */

static void bank_free(Bank *b) {
    for (int g = 0; g < 3; g++) {
        for (uint32_t i = 0; i < b->g[g].count; i++) free(b->g[g].ents[i].z);
        free(b->g[g].ents);
        b->g[g].ents = NULL;
        b->g[g].count = 0;
    }
    memset(b, 0, sizeof *b);
}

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
        b->g[g].ents = calloc(b->g[g].count ? b->g[g].count : 1, sizeof *b->g[g].ents);
        if (!b->g[g].ents) { bank_free(b); return 0; }
        for (uint32_t i = 0; i < b->g[g].count; i++) {
            Bent *e = &b->g[g].ents[i];
            e->id = (uint16_t)d[p] | (uint16_t)d[p + 1] << 8;
            e->zlen = (uint32_t)d[p + 2] | (uint32_t)d[p + 3] << 8;
            const uint32_t off = rd32(d + p + 4);
            p += 8;
            if (!e->zlen || BASE + off + e->zlen > total) { bank_free(b); return 0; }
            e->z = malloc(e->zlen);
            if (!e->z) { bank_free(b); return 0; }
            memcpy(e->z, d + BASE + off, e->zlen);
        }
    }
    return 1;
}

/* Logical palette entry of a group (the PSP stores each run of 32 entries with its 2nd and
 * 3rd groups of 8 swapped). Index 0 is transparent; the others are opaque colours. */
static uint32_t bank_color(const Bgroup *g, unsigned idx) {
    if (idx == 0 || idx > 255) return 0;
    const uint8_t *p = g->pal + 4 * swidx((int)idx);
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
}

static uint8_t *decode_entry(const Bank *b, const Bent *e) {
    uint8_t *out = malloc((size_t)b->imgsz);
    if (!out) return NULL;
    uLongf n = (uLongf)b->imgsz;
    if (uncompress(out, &n, e->z, e->zlen) != Z_OK || n != (uLongf)b->imgsz) { free(out); return NULL; }
    return out;
}

/* ---- PNG overrides ------------------------------------------------------------------------ */

static int png_cmp(const void *a, const void *b) {
    return ((const LogoPng *)a)->id - ((const LogoPng *)b)->id;
}

static int find_png(const LogoPng *pngs, int n, int id) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (pngs[mid].id == id) return mid;
        if (pngs[mid].id < id) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

static int load_pngs(const char *dir, LogoPng **out) {
    *out = NULL;
    DIR *d = opendir(dir);
    if (!d) return 0;
    LogoPng *v = NULL;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char *end;
        const long id = strtol(e->d_name, &end, 10);
        if (end == e->d_name || strcasecmp(end, ".png") || id < 0 || id > PES6_LOGOS_MAX_ID) {
            fprintf(stderr, "[logos] %s/%s: ignored (expected <0..%d>.png)\n", dir, e->d_name, PES6_LOGOS_MAX_ID);
            continue;
        }
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        int w = 0, h = 0;
        uint32_t *px = pes6_png_load(path, &w, &h);
        if (!px) {
            fprintf(stderr, "[logos] %s: unreadable PNG, ignored\n", path);
            continue;
        }
        LogoPng *nv = realloc(v, sizeof *nv * (size_t)(n + 1));
        if (!nv) { free(px); break; }
        v = nv;
        v[n++] = (LogoPng){ (int)id, w, h, px };
    }
    closedir(d);
    if (n > 1) qsort(v, (size_t)n, sizeof *v, png_cmp);
    *out = v;
    return n;
}

static uint32_t *png_resized(const LogoPng *p, int w, int h, int *owned) {
    if (p->w == w && p->h == h) { *owned = 0; return p->px; }
    const pes6_img src = { p->w, p->h, p->px };
    pes6_img dst = { 0, 0, NULL };
    if (!pes6_img_resize(&src, &dst, w, h)) return NULL;
    *owned = 1;
    return dst.px;
}

/* ---- shared palette: 5-bit histogram + median cut to <=255 opaque colours ------------------ */

typedef struct { uint32_t n, r, g, b; } qbin;
typedef struct { uint16_t lo, hi; } qbox;

static const qbin *g_qbins;
static int g_qch;

static int qbin_cmp(const void *pa, const void *pb) {
    const qbin *a = &g_qbins[*(const uint16_t *)pa], *b = &g_qbins[*(const uint16_t *)pb];
    const uint32_t va = g_qch == 0 ? a->r / (a->n ? a->n : 1) : g_qch == 1 ? a->g / (a->n ? a->n : 1)
                                                                         : a->b / (a->n ? a->n : 1);
    const uint32_t vb = g_qch == 0 ? b->r / (b->n ? b->n : 1) : g_qch == 1 ? b->g / (b->n ? b->n : 1)
                                                                         : b->b / (b->n ? b->n : 1);
    return va < vb ? -1 : va > vb;
}

typedef struct {
    qbin *bins;
    uint16_t *occ;
    uint8_t *palof;
    uint8_t pal[255][3];
    int nocc, nb;
} Quant;

static int quant_init(Quant *q) {
    memset(q, 0, sizeof *q);
    q->bins = calloc(QSIZE, sizeof *q->bins);
    q->occ = malloc(QSIZE * sizeof *q->occ);
    q->palof = malloc(QSIZE);
    if (!q->bins || !q->occ || !q->palof) {
        free(q->bins); free(q->occ); free(q->palof);
        memset(q, 0, sizeof *q);
        return 0;
    }
    memset(q->palof, 0xFF, QSIZE);
    return 1;
}

static void quant_free(Quant *q) {
    free(q->bins);
    free(q->occ);
    free(q->palof);
    memset(q, 0, sizeof *q);
}

static void quant_add(Quant *q, unsigned r, unsigned g, unsigned b) {
    const uint16_t k = (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
    if (!q->bins[k].n) q->occ[q->nocc++] = k;
    q->bins[k].n++;
    q->bins[k].r += r;
    q->bins[k].g += g;
    q->bins[k].b += b;
}

static void quant_add_pixel(Quant *q, uint32_t v) {
    if ((v >> 24) < 128) return;
    quant_add(q, v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF);
}

static void quant_finish(Quant *q) {
    if (!q->nocc) return;
    qbin *bins = q->bins;
    uint16_t *occ = q->occ;
    g_qbins = bins;
    qbox bx[255];
    uint8_t dead[255];
    memset(dead, 0, sizeof dead);
    int nb = 1;
    bx[0].lo = 0;
    bx[0].hi = (uint16_t)q->nocc;
    while (nb < 255) {
        int pick = -1, ch = 0, best = 0;
        for (int i = 0; i < nb; i++) {
            if (dead[i] || bx[i].hi - bx[i].lo < 2) continue;
            for (int c = 0; c < 3; c++) {
                uint32_t lo = 255, hi = 0;
                for (int k = bx[i].lo; k < bx[i].hi; k++) {
                    const qbin *b = &bins[occ[k]];
                    const uint32_t v = (c == 0 ? b->r : c == 1 ? b->g : b->b) / (b->n ? b->n : 1);
                    if (v < lo) lo = v;
                    if (v > hi) hi = v;
                }
                if ((int)(hi - lo) > best) { best = (int)(hi - lo); ch = c; pick = i; }
            }
        }
        if (pick < 0) break;
        if (best <= 0) { dead[pick] = 1; continue; }
        const int lo = bx[pick].lo, hi = bx[pick].hi;
        g_qch = ch;
        qsort(occ + lo, (size_t)(hi - lo), sizeof *occ, qbin_cmp);
        uint64_t total = 0;
        for (int k = lo; k < hi; k++) total += bins[occ[k]].n;
        uint64_t acc = 0;
        int cut = lo + 1;
        for (int k = lo; k < hi - 1; k++) {
            acc += bins[occ[k]].n;
            cut = k + 1;
            if (acc * 2 >= total) break;
        }
        if (cut <= lo) cut = lo + 1;
        if (cut >= hi) cut = hi - 1;
        bx[pick].lo = (uint16_t)lo;
        bx[pick].hi = (uint16_t)cut;
        bx[nb].lo = (uint16_t)cut;
        bx[nb].hi = (uint16_t)hi;
        nb++;
    }
    for (int i = 0; i < nb; i++) {
        uint64_t n = 0, r = 0, g = 0, b = 0;
        for (int k = bx[i].lo; k < bx[i].hi; k++) {
            const qbin *bq = &bins[occ[k]];
            n += bq->n; r += bq->r; g += bq->g; b += bq->b;
            q->palof[occ[k]] = (uint8_t)(i + 1);
        }
        const uint32_t nn = (uint32_t)(n ? n : 1);
        q->pal[i][0] = (uint8_t)((r + nn / 2) / nn);
        q->pal[i][1] = (uint8_t)((g + nn / 2) / nn);
        q->pal[i][2] = (uint8_t)((b + nn / 2) / nn);
    }
    q->nb = nb;
}

static uint8_t quant_map(const Quant *q, uint32_t v) {
    if ((v >> 24) < 128) return 0;
    const unsigned r = v & 0xFF, g = (v >> 8) & 0xFF, b = (v >> 16) & 0xFF;
    const uint32_t k = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
    const uint8_t p = q->palof[k];
    return p == 0xFF ? 0 : p;
}

static void store_palette(const Quant *q, uint8_t *out) {
    memset(out, 0, 1024);
    for (int i = 1; i <= q->nb; i++) {
        const int j = swidx(i);
        out[4 * j] = q->pal[i - 1][0];
        out[4 * j + 1] = q->pal[i - 1][1];
        out[4 * j + 2] = q->pal[i - 1][2];
        out[4 * j + 3] = 0x80;
    }
}

/* ---- rebuild a bank ----------------------------------------------------------------------- */

static int logo_id_of(const Bent *e, int group) {
    return group == 0 ? (int)e->id : 115 + (int)e->id;
}

static int quantise_entry(Quant *q, const Bank *b, int gi, uint32_t ei, const LogoPng *pngs, int npngs) {
    const Bent *e = &b->g[gi].ents[ei];
    const int pi = find_png(pngs, npngs, logo_id_of(e, gi));
    if (pi >= 0) {
        int owned = 0;
        uint32_t *px = png_resized(&pngs[pi], b->w, b->h, &owned);
        if (!px) return 0;
        for (int i = 0; i < b->imgsz; i++) quant_add_pixel(q, px[i]);
        if (owned) free(px);
        return 1;
    }
    uint8_t *idx = decode_entry(b, e);
    if (!idx) return 0;
    for (int i = 0; i < b->imgsz; i++) {
        if (!idx[i]) continue;
        const uint32_t c = bank_color(&b->g[gi], idx[i]);
        quant_add(q, c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF);
    }
    free(idx);
    return 1;
}

static int rebuild_entry(const Bank *b, int gi, uint32_t ei, const Quant *q, const LogoPng *pngs, int npngs) {
    Bent *e = &b->g[gi].ents[ei];
    uint8_t *out = malloc((size_t)b->imgsz);
    if (!out) return 0;
    const int pi = find_png(pngs, npngs, logo_id_of(e, gi));
    if (pi >= 0) {
        int owned = 0;
        uint32_t *px = png_resized(&pngs[pi], b->w, b->h, &owned);
        if (!px) { free(out); return 0; }
        for (int i = 0; i < b->imgsz; i++) out[i] = quant_map(q, px[i]);
        if (owned) free(px);
    } else {
        uint8_t *idx = decode_entry(b, e);
        if (!idx) { free(out); return 0; }
        for (int i = 0; i < b->imgsz; i++) {
            if (!idx[i]) { out[i] = 0; continue; }
            const uint32_t c = bank_color(&b->g[gi], idx[i]);
            out[i] = quant_map(q, c | 0xFF000000u);
        }
        free(idx);
    }
    uLongf zl = compressBound((uLong)b->imgsz);
    uint8_t *zb = malloc((size_t)zl);
    if (!zb || compress2(zb, &zl, out, (uLong)b->imgsz, 9) != Z_OK || zl > 0xFFFFu) {
        free(out);
        free(zb);
        return 0;
    }
    free(out);
    free(e->z);
    e->z = zb;
    e->zlen = (uint32_t)zl;
    return 1;
}

static uint8_t *bank_build(const Bank *b, const uint8_t pal[1024], uint32_t *outlen) {
    uint32_t counts = 0;
    for (int g = 0; g < 3; g++) counts += b->g[g].count;
    const uint32_t tables_end = 0x50 + counts * 8;
    uint32_t pos = tables_end - BASE;
    uint32_t *offs = calloc(counts ? counts : 1, sizeof *offs);
    if (!offs) return NULL;
    uint32_t k = 0;
    for (int g = 0; g < 3; g++)
        for (uint32_t i = 0; i < b->g[g].count; i++, k++) {
            offs[k] = pos;
            if (pos > 0xFFFFFFu || b->g[g].ents[i].zlen > 0xFFFFFFu) { free(offs); return NULL; }
            pos = (pos + b->g[g].ents[i].zlen + 15u) & ~15u;
        }
    const uint32_t pal_len[3] = { 1024, 1024, b->g[2].pal_len };
    const uint64_t total64 = (uint64_t)BASE + pos + pal_len[0] + pal_len[1] + pal_len[2];
    if (total64 > BANK_MAX) { free(offs); return NULL; }
    const uint32_t total = (uint32_t)total64;
    uint8_t *out = calloc(1, total);
    if (!out) { free(offs); return NULL; }
    memcpy(out, b->raw, 0x50);
    wr32(out + 4, total - BASE);
    uint32_t pal_rel = pos;
    for (int g = 0; g < 3; g++) {
        wr32(out + 0x2c + 12 * g, b->g[g].count);
        wr32(out + 0x30 + 12 * g, pal_rel);
        wr32(out + 0x34 + 12 * g, b->g[g].psize);
        pal_rel += pal_len[g];
    }
    uint32_t p = 0x50;
    k = 0;
    for (int g = 0; g < 3; g++)
        for (uint32_t i = 0; i < b->g[g].count; i++, k++) {
            wr16(out + p, b->g[g].ents[i].id);
            wr16(out + p + 2, b->g[g].ents[i].zlen);
            wr32(out + p + 4, offs[k]);
            p += 8;
            memcpy(out + BASE + offs[k], b->g[g].ents[i].z, b->g[g].ents[i].zlen);
        }
    const uint32_t p2 = BASE + pos;
    memcpy(out + p2, pal, 1024);
    memcpy(out + p2 + 1024, pal, 1024);
    memcpy(out + p2 + 2048, b->g[2].pal, pal_len[2]);
    free(offs);
    *outlen = total;
    return out;
}

static int bank_rebuild(const uint8_t *base, uint32_t len, const LogoPng *pngs, int npngs, uint8_t **out,
                        uint32_t *outlen) {
    Bank b;
    if (!bank_parse(base, len, &b)) return 0;
    Quant q;
    int ok = quant_init(&q);
    for (int gi = 0; ok && gi < 2; gi++)
        for (uint32_t i = 0; ok && i < b.g[gi].count; i++)
            if (!quantise_entry(&q, &b, gi, i, pngs, npngs)) ok = 0;
    if (ok) quant_finish(&q);
    uint8_t pal[1024];
    if (ok) store_palette(&q, pal);
    for (int gi = 0; ok && gi < 2; gi++)
        for (uint32_t i = 0; ok && i < b.g[gi].count; i++)
            if (!rebuild_entry(&b, gi, i, &q, pngs, npngs)) ok = 0;
    uint8_t *built = ok ? bank_build(&b, pal, outlen) : NULL;
    if (!built) ok = 0;
    if (ok) *out = built;
    quant_free(&q);
    bank_free(&b);
    return ok;
}

/* ---- disc / mod I/O ----------------------------------------------------------------------- */

static uint8_t *read_file_all(const char *path, uint32_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    const long n = ftell(f);
    if (n < 0x50 || n > (long)P6PK_MAX || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *d = malloc((size_t)n);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    if (d) *len = (uint32_t)n;
    return d;
}

/* A bank from the own P6PAK v1 container (docs/56, docs/80): entries type=5 CREST,
 * id 2350/2347, payload = the complete .flg bank; CRC32 checked. NULL if missing/bad. */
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
        const uint32_t id = rd32(e), type = rd32(e + 4), flags = rd32(e + 8);
        const uint32_t off = rd32(e + 12), size = rd32(e + 16), crc = rd32(e + 20);
        const uint32_t ver = rd32(e + 24);
        (void)flags;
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

static uint8_t *load_base_bank(const char *mods, const char *id, int slot, uint32_t *len) {
    char path[1200];
    if (id && *id) {
        snprintf(path, sizeof path, "%s/%s/afs/0_text.afs/%d.bin", mods, id, slot);
        uint8_t *d = read_file_all(path, len);
        if (d) return d;
    }
    const char *archive = "PSP_GAME/USRDIR/0_text.afs";
    uint8_t head[8];
    const int64_t at = (int64_t)slot * AFS_SLOT;
    if (psp_io_disc_read(archive, at, head, 8) != 0) return NULL;
    const uint32_t total = BASE + rd32(head + 4);
    if (total < 0x50 || total > BANK_MAX) return NULL;
    uint8_t *d = malloc(total);
    if (!d) return NULL;
    if (psp_io_disc_read(archive, at, d, total) != 0) { free(d); return NULL; }
    *len = total;
    return d;
}

int pes6_logos_init(const char *mods, const char *id, const char *root) {
    const char *env = getenv("PES6_LOGOS");
    if (env && *env == '0') return 0;
    if (!mods || !*mods) mods = "mods";
    if (!root || !*root) root = ".";
    char dir[1200], container[1200] = "";
    if (id && *id) snprintf(dir, sizeof dir, "%s/%s/logos", mods, id);
    else snprintf(dir, sizeof dir, "%s/logos", mods);
    if (env && *env) {
        struct stat st;
        if (stat(env, &st) == 0 && S_ISDIR(st.st_mode)) snprintf(dir, sizeof dir, "%s", env);
        else snprintf(container, sizeof container, "%s", env);
    }
    if (!container[0]) snprintf(container, sizeof container, "%s/assets/logos.p6pak", root);
    struct stat csb;
    const int have_container = container[0] && stat(container, &csb) == 0 && S_ISREG(csb.st_mode);
    LogoPng *pngs = NULL;
    const int npngs = load_pngs(dir, &pngs);
    if (npngs <= 0) { free(pngs); pngs = NULL; }
    if (npngs <= 0 && !have_container) return 0;
    static const int slots[2] = { SLOT_32, SLOT_64 };
    int applied = 0;
    for (int s = 0; s < 2; s++) {
        const int slot = slots[s];
        const int want_w = slot == SLOT_32 ? 32 : 64;
        uint32_t clen = 0;
        uint8_t *cont = have_container ? container_bank(container, slot, &clen) : NULL;
        if (!cont && npngs <= 0) continue;
        uint8_t *base = cont;
        uint32_t blen = clen;
        if (!base) base = load_base_bank(mods, id, slot, &blen);
        if (!base) {
            if (npngs > 0) fprintf(stderr, "[logos] %s: bank %d not found on the disc\n", dir, slot);
            continue;
        }
        Bank check;
        if (!bank_parse(base, blen, &check)) {
            fprintf(stderr, "[logos] %s: bank %d is not a PSP .flg bank\n", cont ? container : dir, slot);
            bank_free(&check);
            free(base);
            continue;
        }
        const int bw = check.w, bh = check.h;
        bank_free(&check);
        if (bw != want_w || bh != want_w) {
            fprintf(stderr, "[logos] %s: bank %d is %dx%d, expected %dx%d\n",
                    cont ? container : dir, slot, bw, bh, want_w, want_w);
            free(base);
            continue;
        }
        if (npngs <= 0) {                              /* container bank as-is: exact, CRC checked */
            if (pes6_afs_slot_data("0_text.afs", (uint32_t)slot, base, blen)) applied++;
            else fprintf(stderr, "[logos] %s: bank %d could not be laid over the disc\n", container, slot);
            free(base);
            continue;
        }
        uint8_t *built = NULL;
        uint32_t outlen = 0;
        if (bank_rebuild(base, blen, pngs, npngs, &built, &outlen)) {
            if (pes6_afs_slot_data("0_text.afs", (uint32_t)slot, built, outlen)) applied++;
            else fprintf(stderr, "[logos] %s: bank %d could not be laid over the disc\n", dir, slot);
            free(built);
        } else {
            fprintf(stderr, "[logos] %s: bank %d could not be rebuilt\n", dir, slot);
        }
        free(base);
    }
    if (pngs) {
        for (int i = 0; i < npngs; i++) free(pngs[i].px);
        free(pngs);
    }
    if (applied)
        fprintf(stderr, "[logos] %d PNG(s), container %s: %d bank(s) applied\n",
                npngs, have_container ? container : "(none)", applied);
    return applied;
}
