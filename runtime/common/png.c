/* PES6PORT — PNG decoding for the mods' images (png.h, docs/45). */
#include "png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int32_t paeth(int a, int b, int c) {
    const int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return (pa <= pb && pa <= pc) ? a : (pb <= pc) ? b : c;
}

/* Undo the per-row filters of `raw` (1 + stride per row) into `out` (stride per row); `bpp` is the
 * filters' pixel step, 1 for palettes under 8 bits. */
static int unfilter(uint8_t *out, const uint8_t *raw, int stride, int h, int bpp) {
    for (int y = 0; y < h; y++) {
        const uint8_t f = *raw++;
        const uint8_t *r = raw;
        uint8_t *o = out + (size_t)y * stride, *u = y ? o - stride : NULL;
        for (int x = 0; x < stride; x++) {
            const int a = x >= bpp ? o[x - bpp] : 0;
            const int b = u ? u[x] : 0;
            const int c = (u && x >= bpp) ? u[x - bpp] : 0;
            int v;
            switch (f) {
            case 0:  v = r[x]; break;
            case 1:  v = r[x] + a; break;
            case 2:  v = r[x] + b; break;
            case 3:  v = r[x] + ((a + b) >> 1); break;
            case 4:  v = r[x] + paeth(a, b, c); break;
            default: return 0;
            }
            o[x] = (uint8_t)v;
        }
        raw += stride;
    }
    return 1;
}

uint32_t *pes6_png_load(const char *path, int *ow, int *oh) {
    return pes6_png_load_indexed(path, ow, oh, NULL, NULL);
}

static uint32_t *png_load_fp(FILE *f, const char *path, int *ow, int *oh, uint8_t **index, uint32_t palette[256]) {
    if (index) *index = NULL;
    uint8_t sig[8];
    if (fread(sig, 1, 8, f) != 8 || memcmp(sig, "\x89PNG\r\n\x1a\n", 8)) {
        fprintf(stderr, "[png] %s: not a PNG\n", path);
        fclose(f);
        return NULL;
    }
    int w = 0, h = 0, depth = 0, ctype = -1, interlace = 0;
    uint8_t pal[256][3], trns[256];
    int npal = 0, has_trns = 0;
    uint8_t *idat = NULL;
    size_t nidat = 0, cap = 0;
    uint32_t *px = NULL;
    for (;;) {
        uint8_t head[8];
        if (fread(head, 1, 8, f) != 8) break;      /* no IEND */
        const uint32_t len = be32(head);
        const uint8_t *type = head + 4;
        uint8_t *data = malloc(len ? len : 1);
        if (!data || (len && fread(data, 1, len, f) != len)) { free(data); break; }
        fseek(f, 4, SEEK_CUR);                     /* CRC */
        if (!memcmp(type, "IHDR", 4) && len >= 13) {
            w = (int)be32(data);
            h = (int)be32(data + 4);
            depth = data[8];
            ctype = data[9];
            interlace = data[12];
        } else if (!memcmp(type, "PLTE", 4)) {
            npal = (int)len / 3;
            if (npal > 256) npal = 256;
            memcpy(pal, data, (size_t)npal * 3);
        } else if (!memcmp(type, "tRNS", 4)) {
            const int n = (int)len > 256 ? 256 : (int)len;
            memset(trns, 255, sizeof trns);
            memcpy(trns, data, (size_t)n);
            has_trns = 1;
        } else if (!memcmp(type, "IDAT", 4)) {
            if (nidat + len > cap) {
                cap = (nidat + len) * 2;
                uint8_t *n = realloc(idat, cap);
                if (!n) { free(data); break; }
                idat = n;
            }
            memcpy(idat + nidat, data, len);
            nidat += len;
        } else if (!memcmp(type, "IEND", 4)) {
            free(data);
            break;
        }
        free(data);
    }
    int chans = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    if (!w || !h || w > 4096 || h > 4096 || !chans || interlace || (depth != 8 && !(ctype == 3 && depth >= 1))) {
        fprintf(stderr, "[png] %s: unsupported (%dx%d depth %d type %d interlace %d)\n", path, w, h, depth, ctype,
                interlace);
        free(idat);
        return NULL;
    }
    const int bpp = (chans * depth + 7) / 8;
    const int stride = (w * chans * depth + 7) / 8;   /* bytes, not pixels: 4 bits is half a byte */
    const size_t rawlen = (size_t)h * (1 + (size_t)stride);
    uint8_t *raw = malloc(rawlen), *rows = malloc((size_t)stride * h);
    if (!raw || !rows || !idat) { free(raw); free(rows); free(idat); return NULL; }
    uLongf outlen = (uLongf)rawlen;
    if (uncompress(raw, &outlen, idat, (uLong)nidat) != Z_OK || outlen != rawlen || !unfilter(rows, raw, stride, h, bpp)) {
        fprintf(stderr, "[png] %s: bad image data\n", path);
        free(raw); free(rows); free(idat);
        return NULL;
    }
    free(raw);
    free(idat);
    uint32_t *base = px = malloc((size_t)w * h * 4);
    if (!px) { free(rows); return NULL; }
    uint8_t *ids = NULL;
    if (ctype == 3 && index && palette && (ids = malloc((size_t)w * h))) {
        for (int i = 0; i < 256; i++)
            palette[i] = i < npal ? (uint32_t)pal[i][0] | (uint32_t)pal[i][1] << 8 | (uint32_t)pal[i][2] << 16 |
                                    (uint32_t)(has_trns ? trns[i] : 255) << 24 : 0;
        *index = ids;
    }
    for (int y = 0; y < h; y++) {
        const uint8_t *r = rows + (size_t)y * stride;
        for (int x = 0; x < w; x++, px++) {
            int R, G, B, A = 255;
            switch (ctype) {
            case 0: R = G = B = r[x]; break;
            case 2: R = r[3 * x]; G = r[3 * x + 1]; B = r[3 * x + 2]; break;
            case 3: {
                int idx;
                if (depth == 8) idx = r[x];
                else {
                    const int per = 8 / depth, bit = (x % per) * depth;
                    idx = (r[(size_t)x * depth / 8] >> (8 - depth - bit)) & ((1 << depth) - 1);
                }
                if (idx >= npal) idx = 0;
                if (ids) ids[(size_t)y * w + x] = (uint8_t)idx;
                R = pal[idx][0]; G = pal[idx][1]; B = pal[idx][2];
                A = (has_trns && idx < 256) ? trns[idx] : 255;
                break;
            }
            case 4: R = G = B = r[2 * x]; A = r[2 * x + 1]; break;
            default: R = r[4 * x]; G = r[4 * x + 1]; B = r[4 * x + 2]; A = r[4 * x + 3]; break;
            }
            *px = (uint32_t)R | (uint32_t)G << 8 | (uint32_t)B << 16 | (uint32_t)A << 24;
        }
    }
    free(rows);
    *ow = w;
    *oh = h;
    return base;
}

int pes6_img_resize(const pes6_img *src, pes6_img *dst, int dw, int dh) {
    if (!src || !src->px || !dst || dw <= 0 || dh <= 0 || src->w <= 0 || src->h <= 0) return 0;
    const long sw = src->w, sh = src->h;
    uint32_t *out = malloc((size_t)dw * (size_t)dh * sizeof *out);
    if (!out) return 0;
    const long fx = sw / dw, fy = sh / dh;            /* whole factors: box average */
    const int box = fx >= 2 && fy >= 2 && sw % dw == 0 && sh % dh == 0;
    for (long y = 0; y < dh; y++) {
        for (long x = 0; x < dw; x++) {
            unsigned r = 0, g = 0, b = 0, a = 0, n = 0;
            if (box) {
                long y1 = (y + 1) * fy, x1 = (x + 1) * fx;
                if (y1 > sh) y1 = sh;
                if (x1 > sw) x1 = sw;
                for (long sy = y * fy; sy < y1; sy++)
                    for (long sx = x * fx; sx < x1; sx++) {
                        const uint32_t v = src->px[sy * sw + sx];
                        r += v & 0xFF; g += (v >> 8) & 0xFF; b += (v >> 16) & 0xFF; a += v >> 24; n++;
                    }
            } else {
                const long sx = x * sw / dw, sy = y * sh / dh;
                const uint32_t v = src->px[sy * sw + sx];
                r = v & 0xFF; g = (v >> 8) & 0xFF; b = (v >> 16) & 0xFF; a = v >> 24; n = 1;
            }
            out[y * dw + x] = (r / n) | (g / n) << 8 | (b / n) << 16 | (a / n) << 24;
        }
    }
    dst->w = dw;
    dst->h = dh;
    dst->px = out;
    return 1;
}

/* ---- escritura (volcado de texturas, docs/16 §7) ---- */
uint32_t *pes6_png_load_indexed(const char *path, int *ow, int *oh, uint8_t **index, uint32_t palette[256]) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "[png] cannot open %s\n", path); return NULL; }
    uint32_t *r = png_load_fp(f, path, ow, oh, index, palette);
    fclose(f);
    return r;
}

uint32_t *pes6_png_load_indexed_mem(const uint8_t *data, size_t len, int *ow, int *oh,
                                    uint8_t **index, uint32_t palette[256]) {
    if (index) *index = NULL;
    if (!data || !len) return NULL;
    FILE *f = fmemopen((void *)data, len, "rb");
    if (!f) return NULL;
    uint32_t *r = png_load_fp(f, "mem", ow, oh, index, palette);
    fclose(f);
    return r;
}

uint32_t *pes6_png_load_mem(const uint8_t *data, size_t len, int *ow, int *oh) {
    return pes6_png_load_indexed_mem(data, len, ow, oh, NULL, NULL);
}

static void be32w(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static void chunk(FILE *f, const char *type, const uint8_t *data, size_t n) {
    uint8_t len[4];
    be32w(len, (uint32_t)n);
    fwrite(len, 1, 4, f);
    fwrite(type, 1, 4, f);
    if (n) fwrite(data, 1, n, f);
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, (const Bytef *)type, 4);
    if (n) crc = crc32(crc, data, (uInt)n);
    uint8_t c[4];
    be32w(c, (uint32_t)crc);
    fwrite(c, 1, 4, f);
}

int pes6_png_save(const char *path, const uint32_t *px, int w, int h) {
    if (!path || !px || w <= 0 || h <= 0) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    static const uint8_t sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13];
    be32w(ihdr, (uint32_t)w); be32w(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    chunk(f, "IHDR", ihdr, sizeof ihdr);
    const size_t row = (size_t)w * 4, raw = (row + 1) * (size_t)h;
    uint8_t *buf = malloc(raw);
    if (!buf) { fclose(f); return -1; }
    for (int y = 0; y < h; y++) {                 /* filtro 0 y los texeles tal cual (RGBA en LE) */
        buf[(row + 1) * (size_t)y] = 0;
        memcpy(buf + (row + 1) * (size_t)y + 1, px + (size_t)y * w, row);
    }
    uLongf zlen = compressBound((uLong)raw);
    uint8_t *z = malloc(zlen);
    if (!z || compress2(z, &zlen, buf, (uLong)raw, 6) != Z_OK) { free(z); free(buf); fclose(f); return -1; }
    chunk(f, "IDAT", z, (size_t)zlen);
    chunk(f, "IEND", NULL, 0);
    free(z); free(buf);
    fclose(f);
    return 0;
}

typedef struct { uint8_t *p; size_t n, cap; int bad; } pngbuf;
static void pb_bytes(pngbuf *b, const void *d, size_t n) {
    if (b->bad) return;
    if (b->n + n > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 4096;
        while (c < b->n + n) c *= 2;
        uint8_t *q = realloc(b->p, c);
        if (!q) { b->bad = 1; return; }
        b->p = q; b->cap = c;
    }
    if (n) memcpy(b->p + b->n, d, n);
    b->n += n;
}

static void pb_chunk(pngbuf *b, const char *type, const uint8_t *data, size_t n) {
    uint8_t len[4];
    be32w(len, (uint32_t)n);
    pb_bytes(b, len, 4);
    pb_bytes(b, type, 4);
    if (n) pb_bytes(b, data, n);
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, (const Bytef *)type, 4);
    if (n) crc = crc32(crc, data, (uInt)n);
    uint8_t c[4];
    be32w(c, (uint32_t)crc);
    pb_bytes(b, c, 4);
}

int pes6_png_encode(const uint32_t *px, int w, int h, uint8_t **out, size_t *outlen) {
    if (out) *out = NULL;
    if (outlen) *outlen = 0;
    if (!out || !outlen || !px || w <= 0 || h <= 0) return -1;
    const size_t row = (size_t)w * 4, raw = (row + 1) * (size_t)h;
    uint8_t *buf = malloc(raw);
    if (!buf) return -1;
    for (int y = 0; y < h; y++) {                 /* filtro 0 y los texeles tal cual (RGBA en LE) */
        buf[(row + 1) * (size_t)y] = 0;
        memcpy(buf + (row + 1) * (size_t)y + 1, px + (size_t)y * w, row);
    }
    uLongf zlen = compressBound((uLong)raw);
    uint8_t *z = malloc(zlen);
    if (!z || compress2(z, &zlen, buf, (uLong)raw, 6) != Z_OK) { free(z); free(buf); return -1; }
    pngbuf b = { 0 };
    static const uint8_t sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    pb_bytes(&b, sig, 8);
    uint8_t ihdr[13];
    be32w(ihdr, (uint32_t)w); be32w(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    pb_chunk(&b, "IHDR", ihdr, sizeof ihdr);
    pb_chunk(&b, "IDAT", z, (size_t)zlen);
    pb_chunk(&b, "IEND", NULL, 0);
    free(z); free(buf);
    if (b.bad) { free(b.p); return -1; }
    *out = b.p;
    *outlen = b.n;
    return 0;
}
