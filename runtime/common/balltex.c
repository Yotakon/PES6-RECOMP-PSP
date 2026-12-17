#include "balltex.h"

#include "png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define SIDE     256
#define PAL_AT   0x40
#define PX_AT    0x440
#define QBITS    5
#define QSIZE    (1u << (3 * QBITS))

/* The header of the game's ball textures (read from entry 1 of the disc's 0_text.afs). */
static const uint8_t tex_header[0x40] = {
    0x94, 0x72, 0x85, 0x29, 0x01, 0x00, 0x00, 0x00, 0x40, 0x04, 0x01, 0x00, 0x8c, 0x00, 0x00, 0x00,
    0x40, 0x04, 0x40, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x05, 0x08, 0x08, 0x01, 0x03, 0x00, 0x01,
    0x00, 0x10, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x05, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
};

/* Indices in linear order -> the GPU's swizzle (blocks of 16 x 8). */
static void swizzle(const uint8_t *lin, uint8_t *out) {
    int i = 0;
    for (int by = 0; by < SIDE; by += 8)
        for (int bx = 0; bx < SIDE; bx += 16)
            for (int y = 0; y < 8; y++) {
                memcpy(out + i, lin + (by + y) * SIDE + bx, 16);
                i += 16;
            }
}

typedef struct { uint32_t n, r, g, b; } qbin;
typedef struct { uint16_t lo, hi; } qbox;

static const qbin *g_bins;
static int g_ch;

static int bin_cmp(const void *pa, const void *pb) {
    const qbin *a = &g_bins[*(const uint16_t *)pa], *b = &g_bins[*(const uint16_t *)pb];
    const uint32_t va = g_ch == 0 ? a->r / (a->n ? a->n : 1) : g_ch == 1 ? a->g / (a->n ? a->n : 1)
                                                                      : a->b / (a->n ? a->n : 1);
    const uint32_t vb = g_ch == 0 ? b->r / (b->n ? b->n : 1) : g_ch == 1 ? b->g / (b->n ? b->n : 1)
                                                                      : b->b / (b->n ? b->n : 1);
    return va < vb ? -1 : va > vb;
}

/* 256x256 texels (0xAABBGGRR) -> the decoded texture: the header, the palette and the swizzled
 * indices. 5 bits a channel histogram and a median cut to at most 256 boxes. */
void pes6_balltex_encode(const uint32_t *px, uint8_t *tex) {
    qbin *bins = (qbin *)calloc(QSIZE, sizeof *bins);
    uint16_t *occ = (uint16_t *)malloc(QSIZE * sizeof *occ);
    uint8_t *palof = (uint8_t *)malloc(QSIZE);
    uint8_t *lin = (uint8_t *)malloc(SIDE * SIDE);
    if (!bins || !occ || !palof || !lin) { free(bins); free(occ); free(palof); free(lin); return; }
    memset(palof, 0xFF, QSIZE);

    int nocc = 0;
    for (int i = 0; i < SIDE * SIDE; i++) {
        const uint32_t v = px[i];
        const unsigned r = v & 0xFF, g = (v >> 8) & 0xFF, b = (v >> 16) & 0xFF;
        const uint16_t k = (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
        if (!bins[k].n) occ[nocc++] = k;
        bins[k].n++;
        bins[k].r += r; bins[k].g += g; bins[k].b += b;
    }
    g_bins = bins;

    qbox bx[256];
    uint8_t dead[256];
    uint32_t pal[256];
    memset(dead, 0, sizeof dead);
    int nb = 1;
    bx[0].lo = 0; bx[0].hi = (uint16_t)nocc;

    while (nb < 256) {
        /* The box with the most bins that can still be cut along a channel. */
        int pick = -1, ch = 0, best = 0;
        for (int i = 0; i < nb; i++) {
            if (dead[i] || bx[i].hi - bx[i].lo < 2) continue;
            for (int c = 0; c < 3; c++) {
                uint32_t lo = 255, hi = 0;
                for (int k = bx[i].lo; k < bx[i].hi; k++) {
                    const qbin *q = &bins[occ[k]];
                    const uint32_t v = (c == 0 ? q->r : c == 1 ? q->g : q->b) / q->n;
                    if (v < lo) lo = v;
                    if (v > hi) hi = v;
                }
                if ((int)(hi - lo) > best) { best = (int)(hi - lo); ch = c; pick = i; }
            }
        }
        if (pick < 0) break;                       /* nothing left to cut */
        if (best <= 0) { dead[pick] = 1; continue; }
        const int lo = bx[pick].lo, hi = bx[pick].hi;
        g_ch = ch;
        qsort(occ + lo, (size_t)(hi - lo), sizeof *occ, bin_cmp);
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
        bx[pick].lo = (uint16_t)lo; bx[pick].hi = (uint16_t)cut;
        bx[nb].lo = (uint16_t)cut; bx[nb].hi = (uint16_t)hi;
        nb++;
    }

    /* The palette: the mean colour of each box; the indices: the box of each pixel's bin. */
    memset(pal, 0, sizeof pal);
    for (int i = 0; i < nb; i++) {
        uint64_t n = 0, r = 0, g = 0, b = 0;
        for (int k = bx[i].lo; k < bx[i].hi; k++) {
            const qbin *q = &bins[occ[k]];
            n += q->n; r += q->r; g += q->g; b += q->b;
            palof[occ[k]] = (uint8_t)i;
        }
        const uint32_t nn = (uint32_t)(n ? n : 1);
        const unsigned rr = (unsigned)((r + nn / 2) / nn), gg = (unsigned)((g + nn / 2) / nn),
                       bb = (unsigned)((b + nn / 2) / nn);
        pal[i] = (rr & 0xFF) | ((gg & 0xFF) << 8) | ((bb & 0xFF) << 16) | 0xFF000000u;
    }

    memcpy(tex, tex_header, sizeof tex_header);
    for (int i = 0; i < 256; i++) {
        const uint32_t c = pal[i];
        tex[PAL_AT + 4 * i + 0] = (uint8_t)(c & 0xFF);
        tex[PAL_AT + 4 * i + 1] = (uint8_t)((c >> 8) & 0xFF);
        tex[PAL_AT + 4 * i + 2] = (uint8_t)((c >> 16) & 0xFF);
        tex[PAL_AT + 4 * i + 3] = 255;
    }
    for (int i = 0; i < SIDE * SIDE; i++) {
        const uint32_t v = px[i];
        const unsigned r = v & 0xFF, g = (v >> 8) & 0xFF, b = (v >> 16) & 0xFF;
        lin[i] = palof[((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)];
    }
    swizzle(lin, tex + PX_AT);
    free(bins);
    free(occ);
    free(palof);
    free(lin);
}

int pes6_balltex_wrap(const uint8_t *tex, uint8_t **out, uint32_t *len) {
    uLongf clen = compressBound(PES6_BALLTEX_BYTES);
    const size_t room = 0x20 + (size_t)clen + 2048;
    uint8_t *blob = (uint8_t *)malloc(room);
    if (!blob) return 0;
    memset(blob, 0, room);
    blob[0] = 0; blob[1] = 0; blob[2] = 1; blob[3] = 0;      /* the entry's own header */
    if (compress2(blob + 0x20, &clen, tex, PES6_BALLTEX_BYTES, 9) != Z_OK) {
        free(blob);
        fprintf(stderr, "[balltex] zlib failed\n");
        return 0;
    }
    const uint32_t c32 = (uint32_t)clen;
    blob[4] = (uint8_t)(c32 & 0xFF); blob[5] = (uint8_t)((c32 >> 8) & 0xFF);
    blob[6] = (uint8_t)((c32 >> 16) & 0xFF); blob[7] = (uint8_t)((c32 >> 24) & 0xFF);
    blob[8] = (uint8_t)(PES6_BALLTEX_BYTES & 0xFF); blob[9] = (uint8_t)((PES6_BALLTEX_BYTES >> 8) & 0xFF);
    blob[10] = (uint8_t)((PES6_BALLTEX_BYTES >> 16) & 0xFF); blob[11] = (uint8_t)((PES6_BALLTEX_BYTES >> 24) & 0xFF);
    size_t total = 0x20 + (size_t)clen;
    total = (total + 2047u) & ~(size_t)2047u;
    *out = blob;
    *len = (uint32_t)total;
    return 1;
}

/* Any size -> 256x256, bilinear (a PNG larger than the texture keeps its detail instead of the
 * nearest-neighbour look pes6_img_resize gives when the factor is not whole). */
static void resize_bilinear(const uint32_t *src, int w, int h, uint32_t *dst) {
    for (int y = 0; y < SIDE; y++) {
        const float fy = ((float)y + 0.5f) * (float)h / SIDE - 0.5f;
        int y0 = (int)fy;
        if (fy < 0.0f) y0 = 0;
        if (y0 > h - 1) y0 = h - 1;
        const int y1 = y0 + 1 < h ? y0 + 1 : h - 1;
        const float wy = fy < 0.0f ? 0.0f : (fy > (float)(h - 1) ? 1.0f : fy - (float)y0);
        for (int x = 0; x < SIDE; x++) {
            const float fx = ((float)x + 0.5f) * (float)w / SIDE - 0.5f;
            int x0 = (int)fx;
            if (fx < 0.0f) x0 = 0;
            if (x0 > w - 1) x0 = w - 1;
            const int x1 = x0 + 1 < w ? x0 + 1 : w - 1;
            const float wx = fx < 0.0f ? 0.0f : (fx > (float)(w - 1) ? 1.0f : fx - (float)x0);
            float c[3];
            for (int k = 0; k < 3; k++) {
                const int sh = 8 * k;
                const float a = (float)((src[y0 * w + x0] >> sh) & 0xFF);
                const float b = (float)((src[y0 * w + x1] >> sh) & 0xFF);
                const float c2 = (float)((src[y1 * w + x0] >> sh) & 0xFF);
                const float d = (float)((src[y1 * w + x1] >> sh) & 0xFF);
                c[k] = (a * (1 - wx) + b * wx) * (1 - wy) + (c2 * (1 - wx) + d * wx) * wy;
            }
            dst[y * SIDE + x] = (uint32_t)(c[0] + 0.5f) | ((uint32_t)(c[1] + 0.5f) << 8)
                              | ((uint32_t)(c[2] + 0.5f) << 16) | 0xFF000000u;
        }
    }
}

int pes6_balltex_from_px(const uint32_t *px, int w, int h, uint8_t **out, uint32_t *len) {
    if (!px || w <= 0 || h <= 0) return 0;
    uint32_t *scaled = NULL;
    const uint32_t *src = px;
    if (w != SIDE || h != SIDE) {
        scaled = (uint32_t *)malloc((size_t)SIDE * SIDE * sizeof *scaled);
        if (!scaled) return 0;
        resize_bilinear(px, w, h, scaled);
        src = scaled;
    }
    uint8_t *tex = (uint8_t *)calloc(1, PES6_BALLTEX_BYTES);
    int ok = 0;
    if (tex) {
        pes6_balltex_encode(src, tex);
        ok = pes6_balltex_wrap(tex, out, len);
        free(tex);
    }
    free(scaled);
    return ok;
}

int pes6_balltex_from_png(const char *path, uint8_t **out, uint32_t *len) {
    int w = 0, h = 0;
    uint32_t *px = pes6_png_load(path, &w, &h);
    if (!px) return 0;
    const int ok = pes6_balltex_from_px(px, w, h, out, len);
    free(px);
    return ok;
}
