/* PES6PORT — PNG de 8 bits a texels del GE (ver png.h).
 *
 * Lector mínimo sin dependencias nuevas: usa el zlib que ya enlaza el port
 * (`uncompress`). Soporta lo que llevan los atlas de los mods: 8 bits por
 * canal, sin entrelazar, en escala de grises (0), RGB (2), paleta (3), gris+alfa
 * (4) o RGBA (6), con PLTE y tRNS.
 */
#include "png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

typedef struct {
    unsigned char *data;
    size_t len, cap;
} buf;

static int bufp(const unsigned char *d, size_t n, size_t *off, unsigned char **out, size_t *outlen) {
    if (*off + 12 > n) return 0;
    const uint32_t l = ((uint32_t)d[*off] << 24) | ((uint32_t)d[*off + 1] << 16) |
                       ((uint32_t)d[*off + 2] << 8) | d[*off + 3];
    if (*off + 12 + l > n) return 0;
    *out = (unsigned char *)d + *off + 8;
    *outlen = l;
    *off += 12 + l;
    return 1;
}

static uint32_t be32(const unsigned char *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

uint32_t *pes6_png_load(const char *path, int *w, int *h) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 8 + 25) { fclose(f); return NULL; }
    rewind(f);
    unsigned char *d = malloc((size_t)n);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); fclose(f); return NULL; }
    fclose(f);
    static const unsigned char sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    if (memcmp(d, sig, 8) != 0) { free(d); return NULL; }

    int W = 0, H = 0, depth = 0, ctype = -1, inter = 0;
    unsigned char *plte = NULL, *trns = NULL;
    size_t plte_n = 0, trns_n = 0;
    buf idat = { 0 };
    size_t off = 8;
    while (off + 12 <= (size_t)n) {
        unsigned char *c;
        size_t cl;
        if (!bufp(d, (size_t)n, &off, &c, &cl)) break;
        if (!memcmp(c - 4, "IHDR", 4)) {
            if (cl < 13) break;
            W = (int)be32(c);
            H = (int)be32(c + 4);
            depth = c[8];
            ctype = c[9];
            inter = c[12];
        } else if (!memcmp(c - 4, "PLTE", 4)) {
            plte = c;
            plte_n = cl;
        } else if (!memcmp(c - 4, "tRNS", 4)) {
            trns = c;
            trns_n = cl;
        } else if (!memcmp(c - 4, "IDAT", 4)) {
            if (idat.len + cl > idat.cap) {
                size_t cap = idat.cap ? idat.cap : 65536;
                while (cap < idat.len + cl) cap *= 2;
                unsigned char *p = realloc(idat.data, cap);
                if (!p) break;
                idat.data = p;
                idat.cap = cap;
            }
            memcpy(idat.data + idat.len, c, cl);
            idat.len += cl;
        } else if (!memcmp(c - 4, "IEND", 4)) {
            break;
        }
    }
    if (W <= 0 || H <= 0 || W > 4096 || H > 4096 || depth != 8 || inter != 0 ||
        (ctype != 0 && ctype != 2 && ctype != 3 && ctype != 4 && ctype != 6) || !idat.len) {
        free(idat.data);
        free(d);
        return NULL;
    }
    const int ch = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : 4;
    const size_t stride = 1 + (size_t)W * ch;
    const size_t rawlen = stride * (size_t)H;
    unsigned char *raw = malloc(rawlen);
    uint32_t *px = malloc((size_t)W * (size_t)H * 4);
    if (!raw || !px) {
        free(raw);
        free(px);
        free(idat.data);
        free(d);
        return NULL;
    }
    uLongf out = (uLongf)rawlen;
    if (uncompress(raw, &out, idat.data, (uLong)idat.len) != Z_OK || out != rawlen) {
        free(raw);
        free(px);
        free(idat.data);
        free(d);
        return NULL;
    }
    free(idat.data);
    free(d);

    for (int y = 0; y < H; y++) {
        unsigned char *row = raw + (size_t)y * stride + 1;
        const unsigned char *prev = y ? raw + (size_t)(y - 1) * stride + 1 : NULL;
        const int ft = raw[(size_t)y * stride];
        for (size_t x = 0; x < (size_t)W * ch; x++) {
            const int a = x >= (size_t)ch ? row[x - ch] : 0;
            const int b = prev ? prev[x] : 0;
            const int c = (prev && x >= (size_t)ch) ? prev[x - ch] : 0;
            int v = row[x];
            switch (ft) {
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) >> 1; break;
            case 4: {
                const int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
                v += (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                break;
            }
            default: break;
            }
            row[x] = (unsigned char)v;
        }
        for (int x = 0; x < W; x++) {
            uint32_t r, g, bl, al = 255;
            const unsigned char *p = row + (size_t)x * ch;
            if (ctype == 0) {
                r = g = bl = p[0];
                if (trns_n >= 2 && p[0] == trns[1]) al = 0;
            } else if (ctype == 2) {
                r = p[0]; g = p[1]; bl = p[2];
                if (trns_n >= 6 && p[0] == trns[1] && p[1] == trns[3] && p[2] == trns[5]) al = 0;
            } else if (ctype == 3) {
                const unsigned i = p[0];
                if (!plte || (size_t)i * 3 + 2 >= plte_n) { r = g = bl = 0; }
                else { r = plte[i * 3]; g = plte[i * 3 + 1]; bl = plte[i * 3 + 2]; }
                if (trns_n && i < trns_n) al = trns[i];
            } else if (ctype == 4) {
                r = g = bl = p[0];
                al = p[1];
            } else {
                r = p[0]; g = p[1]; bl = p[2]; al = p[3];
            }
            px[(size_t)y * W + x] = r | (g << 8) | (bl << 16) | (al << 24);
        }
    }
    free(raw);
    *w = W;
    *h = H;
    return px;
}
