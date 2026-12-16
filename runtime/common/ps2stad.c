/* PES6PORT -- lector nativo de estadios de PES 6 PS2 -> entrada de estadio de PSP.
 * Ver ps2stad.h y docs/54-estadios-ps2.md. Algoritmo portado de las herramientas
 * de la rama pes6-kitserver de Yotakon/PES-PSP (estadio_vif.py, estadio_gpu.py,
 * estadio_tex.py, estadio_armar.py, GPL-3). */
#include "ps2stad.h"

#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define IMG_MAGIC 0x29857294u
#define VT_STAD   0x019Eu
#define LIM_PUBLICO_KANJI 0

static uint16_t r16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t r32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void w32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void seterr(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

typedef struct { uint8_t *d; size_t n, cap; } buf;
static int bgrow(buf *b, size_t add) {
    if (b->n + add <= b->cap) return 1;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->n + add) cap *= 2;
    uint8_t *p = (uint8_t *)realloc(b->d, cap);
    if (!p) return 0;
    b->d = p; b->cap = cap;
    return 1;
}
static int bput(buf *b, const void *p, size_t n) {
    if (!bgrow(b, n)) return 0;
    if (n) memcpy(b->d + b->n, p, n);
    b->n += n;
    return 1;
}
static int bzero(buf *b, size_t n) {
    if (!bgrow(b, n)) return 0;
    memset(b->d + b->n, 0, n); b->n += n;
    return 1;
}
static int bpad(buf *b, size_t align) { size_t r = b->n % align; return r ? bzero(b, align - r) : 1; }
static int bput32(buf *b, uint32_t v) { uint8_t t[4]; w32(t, v); return bput(b, t, 4); }

/* ---- entrada de 5 bloques --------------------------------------------------- */
typedef struct { uint8_t *d; size_t n; } blob;
typedef struct {
    uint8_t hdr[4][0x20];
    blob    blk[4];
    buf     raw4;                 /* bloque 4 tal cual (cabecera 0x20 + datos), como en estadio_armar.py */
} entry5;

static void entry_free(entry5 *e) {
    for (int i = 0; i < 4; i++) { free(e->blk[i].d); e->blk[i].d = NULL; e->blk[i].n = 0; }
    free(e->raw4.d); memset(&e->raw4, 0, sizeof e->raw4);
    memset(e, 0, sizeof *e);
}

static int zuncompress_buf(const uint8_t *src, size_t srclen, size_t orig, uint8_t **out, char *err, size_t errlen) {
    uint8_t *d = (uint8_t *)malloc(orig ? orig : 1);
    if (!d) { seterr(err, errlen, "sin memoria (zlib %zu)", orig); return 0; }
    uLongf got = (uLongf)orig;
    int z = uncompress(d, &got, src, (uLong)srclen);
    if (z != Z_OK || got != orig) {
        free(d);
        seterr(err, errlen, "zlib: error %d (%zu -> %lu/%zu)", z, orig, (unsigned long)got, orig);
        return 0;
    }
    *out = d;
    return 1;
}

/* Descompone una entrada de 0_text.afs (PSP o PS2): cabecera 0x20, contenedor de 5
 * bloques {5,8,offsets[5]}; bloques 0..3 con zlib 00 06 01 00; bloque 4 crudo. */
static int entry_parse(const uint8_t *raw, size_t len, entry5 *e, char *err, size_t errlen) {
    memset(e, 0, sizeof *e);
    if (len < 0x60) { seterr(err, errlen, "entrada corta"); return 0; }
    uint32_t used = r32(raw + 4);
    if (used < 0x60 || used > len) { seterr(err, errlen, "largo usado invalido (%u/%zu)", used, len); return 0; }
    const uint8_t *c = raw + 0x20;
    const size_t clen = used - 0x20;
    if (r32(c) != 5 || r32(c + 4) != 8) { seterr(err, errlen, "contenedor de bloques no valido"); return 0; }
    uint32_t offs[6];
    for (int i = 0; i < 5; i++) offs[i] = r32(c + 8 + 4 * i);
    offs[5] = (uint32_t)clen;
    for (int i = 0; i < 5; i++) {
        if (offs[i] > clen || offs[i + 1] < offs[i] || offs[i + 1] > clen) {
            seterr(err, errlen, "offsets de bloque fuera de rango"); return 0;
        }
    }
    for (int i = 0; i < 4; i++) {
        const uint8_t *b = c + offs[i];
        const size_t n = offs[i + 1] - offs[i];
        if (n < 0x20) { seterr(err, errlen, "bloque %d corto", i); entry_free(e); return 0; }
        memcpy(e->hdr[i], b, 0x20);
        uint32_t comp = r32(b + 4), orig = r32(b + 8);
        if (comp > n - 0x20) { seterr(err, errlen, "bloque %d comprimido no cabe", i); entry_free(e); return 0; }
        if (orig) {
            if (!zuncompress_buf(b + 0x20, comp, orig, &e->blk[i].d, err, errlen)) { entry_free(e); return 0; }
            e->blk[i].n = orig;
        } else {
            e->blk[i].d = (uint8_t *)malloc(comp ? comp : 1);
            if (!e->blk[i].d) { seterr(err, errlen, "sin memoria"); entry_free(e); return 0; }
            memcpy(e->blk[i].d, b + 0x20, comp);
            e->blk[i].n = comp;
        }
    }
    const uint8_t *b4 = c + offs[4];
    const size_t n4 = offs[5] - offs[4];
    if (n4 < 0x20) { seterr(err, errlen, "bloque 4 corto"); entry_free(e); return 0; }
    if (!bput(&e->raw4, b4, n4)) { seterr(err, errlen, "sin memoria"); entry_free(e); return 0; }
    return 1;
}

/* Bloques -> entrada 00060000 (contenedor de 5; 0..3 zlib, 4 crudo), rellenada a
 * sectores de 2048. */
static uint8_t *entry_build(const entry5 *e, size_t *outlen, char *err, size_t errlen) {
    buf body = {0}, out = {0};
    uint32_t offs[5];
    for (int i = 0; i < 4; i++) {
        offs[i] = (uint32_t)body.n;
        if (!bput(&body, e->hdr[i], 0x20)) goto oom;
        uLongf bound = compressBound((uLong)e->blk[i].n);
        uint8_t *z = (uint8_t *)malloc(bound ? bound : 1);
        if (!z) goto oom;
        uLongf zl = bound;
        int zr = compress2(z, &zl, e->blk[i].d, (uLong)e->blk[i].n, 9);
        if (zr != Z_OK) { free(z); seterr(err, errlen, "zlib compress bloque %d: %d", i, zr); goto fail; }
        w32(body.d + offs[i] + 4, (uint32_t)zl);
        w32(body.d + offs[i] + 8, (uint32_t)e->blk[i].n);
        if (!bput(&body, z, zl)) { free(z); goto oom; }
        free(z);
        if (!bpad(&body, 16)) goto oom;
    }
    offs[4] = (uint32_t)body.n;
    if (!bput(&body, e->raw4.d, e->raw4.n)) goto oom;
    uint8_t tab[0x20];
    memset(tab, 0, sizeof tab);
    w32(tab, 5); w32(tab + 4, 8);
    for (int i = 0; i < 5; i++) w32(tab + 8 + 4 * i, 0x20 + offs[i]);
    if (!bput(&out, tab, 0x20)) goto oom;
    if (!bput(&out, body.d, body.n)) goto oom;
    uint32_t used = 0x40u + (uint32_t)body.n;    /* cabecera 0x20 + contenedor (0x20 + bloques) */
    uint8_t hdr[0x20];
    memset(hdr, 0, sizeof hdr);
    hdr[1] = 6;                                  /* 00 06 00 00: bloque sin comprimir */
    w32(hdr + 4, used);
    memmove(out.d + 0x20, out.d, out.n);
    memcpy(out.d, hdr, 0x20);
    out.n += 0x20;
    if (!bpad(&out, 2048)) goto oom;
    *outlen = out.n;
    free(body.d);
    return out.d;
oom:
    seterr(err, errlen, "sin memoria");
fail:
    free(body.d); free(out.d);
    return NULL;
}

/* ---- contenedores {n, 8, offsets[n]} --------------------------------------- */
typedef struct { int n; uint32_t *offs; const uint8_t *base; size_t len; } cont;
static int cont_parse(const uint8_t *d, size_t len, cont *c) {
    c->n = 0; c->offs = NULL; c->base = d; c->len = len;
    if (len < 8) return 0;
    uint32_t n = r32(d), eight = r32(d + 4);
    if (eight != 8 || n > 1024 || 8 + 4 * n > len) return 0;
    uint32_t *offs = (uint32_t *)malloc((size_t)n * 4);
    if (!offs) return 0;
    for (uint32_t i = 0; i < n; i++) {
        offs[i] = r32(d + 8 + 4 * i);
        if (offs[i] > len) { free(offs); return 0; }
    }
    c->n = (int)n; c->offs = offs;
    return 1;
}
static void cont_free(cont *c) { free(c->offs); c->offs = NULL; }
/* Devuelve la ranura k (sin copia); *len recibe su longitud. 0 si vacia/invalida. */
static int cont_slot(const cont *c, int k, const uint8_t **p, size_t *len) {
    *p = NULL; *len = 0;
    if (!c || k < 0 || k >= c->n || !c->offs[k]) return 0;
    uint32_t s = c->offs[k], end = (uint32_t)c->len;
    for (int i = 0; i < c->n; i++) if (c->offs[i] > s && c->offs[i] < end) end = c->offs[i];
    *p = c->base + s; *len = (size_t)(end - s);
    return 1;
}
/* Copia las ranuras (NULL en las vacias) en un contenedor nuevo alineado a 16. */
static int cont_build(uint8_t *const *parts, const size_t *lens, int n, buf *out) {
    buf b = {0};
    size_t p = (8 + 4 * (size_t)n + 15) & ~(size_t)15;
    if (p < 8 + 4 * (size_t)n) return 0;
    if (!bzero(&b, p)) goto fail;
    for (int i = 0; i < n; i++) {
        if (!parts[i]) continue;
        w32(b.d + 8 + 4 * i, (uint32_t)b.n);
        if (!bput(&b, parts[i], lens[i])) goto fail;
        if (!bpad(&b, 16)) goto fail;
    }
    w32(b.d, (uint32_t)n); w32(b.d + 4, 8);
    *out = b;
    return 1;
fail:
    free(b.d); return 0;
}

/* ---- imagenes de estadio: PS2 (0x80/0x40) -> PSP 4 bits (0x40+paleta+texels) -- */
static int log2u(int n) { int r = 0; while ((1 << r) < n) r++; return r; }

static void psp_header4(uint8_t h[0x40], uint32_t ident, int w, int hh) {
    uint32_t v[16];
    memset(v, 0, sizeof v);
    v[0] = IMG_MAGIC; v[1] = 1; v[2] = (uint32_t)(0x80 + w * hh / 2); v[3] = ident;
    v[4] = 0x400080u; v[5] = ((uint32_t)hh << 16) | (uint32_t)w;
    v[6] = ((uint32_t)log2u(hh) << 24) | ((uint32_t)log2u(w) << 16) | 0x400u | (uint32_t)w;
    v[7] = 0x01100301u; v[8] = (uint32_t)(w * hh / 32); v[9] = 4;
    v[10] = ((uint32_t)hh << 16) | (uint32_t)w; v[11] = 0x400u | (uint32_t)w;
    v[15] = 1;
    for (int i = 0; i < 16; i++) w32(h + 4 * i, v[i]);
}

/* swizzle de la GPU de PSP: bloques de 16 bytes x 8 filas. `px` tiene w*h bytes. */
static void swizzle(const uint8_t *px, int w, int h, uint8_t *out) {
    size_t o = 0;
    for (int by = 0; by < h; by += 8)
        for (int bx = 0; bx < w; bx += 16)
            for (int y = 0; y < 8; y++) {
                const int yy = by + y;
                if (yy >= h) { memset(out + o, 0, 16); o += 16; continue; }
                for (int x = 0; x < 16; x++) {
                    const int xx = bx + x;
                    out[o + x] = xx < w ? px[yy * w + xx] : 0;
                }
                o += 16;
            }
}
static void swizzle4(const uint8_t *idx, int w, int h, uint8_t *out) {
    const int fila = w / 2;
    uint8_t *lin = (uint8_t *)calloc(1, (size_t)fila * h ? (size_t)fila * h : 1);
    if (!lin) return;
    for (int i = 0; i + 1 < w * h; i += 2) lin[i / 2] = (uint8_t)((idx[i] & 15) | ((idx[i + 1] & 15) << 4));
    swizzle(lin, fila, h, out);
    free(lin);
}

/* mipmaps de una textura PSP 4 bits de 64x64 (niveles 32,16,8,4; pitch 32, min 8 filas). */
static int mipmaps4(uint8_t **out, int *outn, const uint8_t *idx, int w, int h, const uint8_t pal[64]) {
    uint8_t *cur = (uint8_t *)malloc((size_t)w * h);
    if (!cur) return 0;
    memcpy(cur, idx, (size_t)w * h);
    buf b = {0};
    int cw = w, ch = h;
    for (int level = 0; level < 4; level++) {
        int nw = cw / 2, nh = ch / 2;
        uint8_t *nxt = (uint8_t *)malloc((size_t)nw * nh ? (size_t)nw * nh : 1);
        if (!nxt) { free(cur); free(b.d); return 0; }
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                double m[4] = {0, 0, 0, 0};
                for (int dy = 0; dy < 2; dy++)
                    for (int dx = 0; dx < 2; dx++) {
                        int i = cur[(2 * y + dy) * cw + 2 * x + dx] & 15;
                        for (int k = 0; k < 4; k++) m[k] += pal[4 * i + k];
                    }
                for (int k = 0; k < 4; k++) m[k] /= 4.0;
                int best = 0; double bd = 1e30;
                for (int i = 0; i < 16; i++) {
                    double d = 0;
                    for (int k = 0; k < 4; k++) { double q = pal[4 * i + k] - m[k]; d += q * q; }
                    if (d < bd) { bd = d; best = i; }
                }
                nxt[y * nw + x] = (uint8_t)best;
            }
        free(cur); cur = nxt; cw = nw; ch = nh;
        int pitch = cw > 32 ? cw : 32;
        int rows = ch > 8 ? ch : 8;
        uint8_t *bufm = (uint8_t *)calloc(1, (size_t)pitch * rows);
        if (!bufm) { free(cur); free(b.d); return 0; }
        for (int y = 0; y < ch; y++) memcpy(bufm + y * pitch, cur + y * cw, (size_t)cw);
        uint8_t *sw = (uint8_t *)calloc(1, (size_t)pitch * rows / 2);
        if (!sw) { free(bufm); free(cur); free(b.d); return 0; }
        swizzle4(bufm, pitch, rows, sw);
        free(bufm);
        if (!bput(&b, sw, (size_t)pitch * rows / 2)) { free(sw); free(cur); free(b.d); return 0; }
        free(sw);
    }
    free(cur);
    *out = b.d; *outn = (int)b.n;
    return 1;
}

static void median_cut(uint32_t *px, int n, uint8_t pal[64]) {
    /* cajas con rango [lo,hi) sobre px; se ordena px por el canal de mayor rango */
    typedef struct { int lo, hi; } box_t;
    box_t boxes[16];
    int nb = 1;
    boxes[0] = (box_t){0, n};
    while (nb < 16) {
        int best = -1; int bestch = 0;
        long bestrange = -1;
        for (int k = 0; k < nb; k++) {
            if (boxes[k].hi - boxes[k].lo < 2) continue;
            int mn[4] = {255, 255, 255, 255}, mx[4] = {0, 0, 0, 0};
            for (int i = boxes[k].lo; i < boxes[k].hi; i++) {
                uint32_t c = px[i];
                int v[4] = {(int)(c & 255), (int)((c >> 8) & 255), (int)((c >> 16) & 255), (int)((c >> 24) & 255)};
                for (int j = 0; j < 4; j++) {
                    if (v[j] < mn[j]) mn[j] = v[j];
                    if (v[j] > mx[j]) mx[j] = v[j];
                }
            }
            for (int j = 0; j < 4; j++) {
                long r = (long)mx[j] - mn[j];
                if (r > bestrange) { bestrange = r; best = k; bestch = j; }
            }
        }
        if (best < 0 || bestrange <= 0) break;
        /* particion por la mediana del canal bestch */
        int lo = boxes[best].lo, hi = boxes[best].hi, len = hi - lo;
        int mid = lo + len / 2;
        /* nth_element sencillo: ordenar por canal con qsort indirecto? insertion/quick */
        int shift = bestch * 8;
        /* quickselect in-place sobre px[lo:hi) */
        int l = lo, r = hi - 1;
        while (l < r) {
            uint32_t piv = px[(l + r) / 2];
            int pv = (int)((piv >> shift) & 255);
            int i = l, j = r;
            while (i <= j) {
                while ((int)((px[i] >> shift) & 255) < pv) i++;
                while ((int)((px[j] >> shift) & 255) > pv) j--;
                if (i <= j) { uint32_t t = px[i]; px[i] = px[j]; px[j] = t; i++; j--; }
            }
            if (mid <= j) r = j;
            else if (mid >= i) l = i;
            else break;
        }
        if (mid <= lo) mid = lo + 1;
        if (mid >= hi) mid = hi - 1;
        boxes[best].hi = mid;
        boxes[nb++] = (box_t){mid, hi};
    }
    memset(pal, 0, 64);
    for (int k = 0; k < nb && k < 16; k++) {
        double s[4] = {0, 0, 0, 0};
        int cnt = boxes[k].hi - boxes[k].lo;
        if (cnt <= 0) continue;
        for (int i = boxes[k].lo; i < boxes[k].hi; i++) {
            uint32_t c = px[i];
            s[0] += c & 255; s[1] += (c >> 8) & 255; s[2] += (c >> 16) & 255; s[3] += (c >> 24) & 255;
        }
        for (int j = 0; j < 4; j++) {
            int v = (int)(s[j] / cnt + 0.5);
            pal[k * 4 + j] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
}

static int quantize16(const uint32_t *rgba, int n, uint8_t pal[64], uint8_t *idx) {
    uint32_t *tmp = (uint32_t *)malloc((size_t)(n ? n : 1) * 4);
    if (!tmp) return 0;
    memcpy(tmp, rgba, (size_t)n * 4);
    median_cut(tmp, n, pal);
    free(tmp);
    int ncol = 0;
    for (int i = 0; i < 16; i++)
        if (pal[i * 4] || pal[i * 4 + 1] || pal[i * 4 + 2] || pal[i * 4 + 3]) ncol = i + 1;
    if (!ncol) ncol = 1;
    for (int i = 0; i < n; i++) {
        uint32_t c = rgba[i];
        int r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255, a = (c >> 24) & 255;
        int best = 0; long bd = LONG_MAX;
        for (int k = 0; k < ncol; k++) {
            long dr = r - pal[k * 4], dg = g - pal[k * 4 + 1], db = b - pal[k * 4 + 2], da = a - pal[k * 4 + 3];
            long d = dr * dr + dg * dg + db * db + da * da;
            if (d < bd) { bd = d; best = k; }
        }
        idx[i] = (uint8_t)best;
    }
    return 1;
}

static void downscale_rgba(uint32_t **px, int *w, int *h, int maxw, int maxh) {
    uint32_t *p = *px;
    while (*w > maxw || *h > maxh) {
        int nw = *w / 2, nh = *h / 2;
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
        uint32_t *q = (uint32_t *)malloc((size_t)nw * nh * 4);
        if (!q) return;
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                unsigned s[4] = {0, 0, 0, 0};
                int cnt = 0;
                for (int dy = 0; dy < 2; dy++)
                    for (int dx = 0; dx < 2; dx++) {
                        int xx = 2 * x + dx, yy = 2 * y + dy;
                        if (xx >= *w || yy >= *h) continue;
                        uint32_t c = p[yy * (*w) + xx];
                        s[0] += c & 255; s[1] += (c >> 8) & 255; s[2] += (c >> 16) & 255; s[3] += (c >> 24) & 255;
                        cnt++;
                    }
                if (!cnt) cnt = 1;
                q[y * nw + x] = (uint32_t)(s[0] / cnt) | ((uint32_t)(s[1] / cnt) << 8) |
                                ((uint32_t)(s[2] / cnt) << 16) | ((uint32_t)(s[3] / cnt) << 24);
            }
        free(p); p = q; *w = nw; *h = nh;
    }
    *px = p;
}

/* Convierte una imagen PS2 (8 o 4 bits) a textura PSP de 4 bits; devuelve bytes
 * malloc'd o NULL. */
static uint8_t *convert_texture4(const uint8_t *t, size_t len, uint32_t ident, size_t *outlen) {
    if (len < 0x40 || r32(t) != IMG_MAGIC) return NULL;
    const int w = (int)(r32(t + 0x14) & 0xFFFF);
    const int h = (int)(r32(t + 0x14) >> 16);
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024) return NULL;
    const uint32_t size = r32(t + 8);
    /* 8 bits PS2: cabecera 0x80 + paleta 256*4 + w*h */
    if (size == (uint32_t)(0x480 + w * h) && len >= (size_t)0x480 + (size_t)w * h) {
        uint8_t pal256[1024];
        for (int g = 0; g < 256; g += 32)
            for (int i = 0; i < 32; i++) {
                int j = (i >= 8 && i < 16) ? i + 8 : (i >= 16 && i < 24) ? i - 8 : i;
                const uint8_t *q = t + 0x80 + (g + j) * 4;
                int a = q[3] * 2; if (a > 255) a = 255;
                pal256[(g + i) * 4] = q[0]; pal256[(g + i) * 4 + 1] = q[1];
                pal256[(g + i) * 4 + 2] = q[2]; pal256[(g + i) * 4 + 3] = (uint8_t)a;
            }
        uint32_t *rgba = (uint32_t *)malloc((size_t)w * h * 4);
        if (!rgba) return NULL;
        const uint8_t *px = t + 0x480;
        for (int i = 0; i < w * h; i++) {
            const uint8_t *q = pal256 + (size_t)px[i] * 4;
            rgba[i] = q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
        }
        int nw = w, nh = h;
        downscale_rgba(&rgba, &nw, &nh, 128, 128);
        uint8_t pal16[64], *idx = (uint8_t *)malloc((size_t)nw * nh);
        if (!idx || !quantize16(rgba, nw * nh, pal16, idx)) { free(rgba); free(idx); return NULL; }
        free(rgba);
        uint8_t hdr[0x40];
        psp_header4(hdr, ident, nw, nh);
        size_t n = 0x80 + (size_t)nw * nh / 2;
        uint8_t *out = (uint8_t *)calloc(1, n);
        if (!out) { free(idx); return NULL; }
        memcpy(out, hdr, 0x40); memcpy(out + 0x40, pal16, 64);
        swizzle4(idx, nw, nh, out + 0x80);
        free(idx);
        *outlen = n;
        return out;
    }
    /* 4 bits PS2: cabecera 0x40 + paleta 16*4 + nibbles lineales */
    if (size == (uint32_t)(0x80 + w * h / 2) && len >= (size_t)0x80 + (size_t)w * h / 2) {
        int nw = w, nh = h;
        int maxw = (w > 128 || h > 128) ? 64 : 128;
        uint8_t *idx = (uint8_t *)malloc((size_t)w * h);
        if (!idx) return NULL;
        const uint8_t *px = t + 0x80;
        for (int i = 0; i < w * h / 2; i++) {
            idx[2 * i] = px[i] & 15;
            idx[2 * i + 1] = px[i] >> 4;
        }
        while (nw > maxw || nh > maxw) {
            int qw = nw / 2, qh = nh / 2;
            if (qw < 1) qw = 1;
            if (qh < 1) qh = 1;
            for (int y = 0; y < qh; y++)
                for (int x = 0; x < qw; x++)
                    idx[y * qw + x] = idx[(2 * y) * nw + 2 * x];
            nw = qw; nh = qh;
        }
        uint8_t pal[64];
        for (int i = 0; i < 16; i++) {
            const uint8_t *q = t + 0x40 + 4 * i;
            int a = q[3] * 2; if (a > 255) a = 255;
            pal[4 * i] = q[0]; pal[4 * i + 1] = q[1]; pal[4 * i + 2] = q[2]; pal[4 * i + 3] = (uint8_t)a;
        }
        uint8_t hdr[0x40];
        psp_header4(hdr, ident, nw, nh);
        size_t base = 0x80 + (size_t)nw * nh / 2;
        uint8_t *mm = NULL; int mmn = 0;
        if (nw == 64 && nh == 64) {
            if (!mipmaps4(&mm, &mmn, idx, nw, nh, pal)) { free(idx); return NULL; }
            w32(hdr + 11 * 4, r32(hdr + 11 * 4) | 0x40000000u);
            w32(hdr + 12 * 4, (0xA0u << 16) | 0x80u);
            w32(hdr + 13 * 4, (0xB8u << 16) | 0xB0u);
        }
        uint8_t *out = (uint8_t *)calloc(1, base + (size_t)mmn);
        if (!out) { free(idx); free(mm); return NULL; }
        memcpy(out, hdr, 0x40); memcpy(out + 0x40, pal, 64);
        swizzle4(idx, nw, nh, out + 0x80);
        if (mmn) memcpy(out + base, mm, (size_t)mmn);
        free(idx); free(mm);
        *outlen = base + (size_t)mmn;
        return out;
    }
    return NULL;
}

/* ---- geometria VIF de estadio ------------------------------------------------ */
typedef struct { int addr, vn, bits, n, usn; size_t off; } viop;

typedef struct {
    const uint8_t *m;
    size_t len;
    int32_t (*pos)[3];           /* indexado por direccion VU1 */
    uint16_t (*uv)[2];
    uint8_t *has_pos, *has_uv;
    int max_addr;
    int npos;
} chunk_vu;

typedef struct { int a, b, c; } tri_t;

static int walk_vif(const uint8_t *m, size_t p, size_t end, viop **ops_out, int *nops, char *err, size_t errlen) {
    viop *ops = NULL; int n = 0, cap = 0;
    while (p + 4 <= end) {
        uint32_t w = r32(m + p);
        uint32_t cmd = (w >> 24) & 0x7F, num = (w >> 16) & 0xFF, imm = w & 0xFFFF;
        if (cmd >= 0x60) {
            int vn = (int)(((cmd >> 2) & 3) + 1);
            static const int btab[4] = {32, 16, 8, 5};
            int bits = btab[cmd & 3];
            int cnt = (int)(num ? num : 256);
            size_t sz = ((size_t)bits * (size_t)vn * (size_t)cnt + 31) / 32 * 4;
            if (p + 4 + sz > end) break;
            if (n == cap) {
                cap = cap ? cap * 2 : 64;
                viop *q = (viop *)realloc(ops, (size_t)cap * sizeof *q);
                if (!q) { free(ops); seterr(err, errlen, "sin memoria (vif)"); return 0; }
                ops = q;
            }
            ops[n++] = (viop){(int)(imm & 0x3FF), vn, bits, cnt, (int)((imm >> 14) & 1), p + 4};
            p += 4 + sz;
        } else if (cmd == 0x20 || cmd == 0x30 || cmd == 0x31) {
            if (p + 20 > end) break;
            p += 20;
        } else if (cmd == 0x00 || cmd == 0x01 || cmd == 0x02 || cmd == 0x03 || cmd == 0x04 || cmd == 0x05 ||
                   cmd == 0x06 || cmd == 0x07 || cmd == 0x10 || cmd == 0x11 || cmd == 0x13 || cmd == 0x14 ||
                   cmd == 0x15 || cmd == 0x17) {
            p += 4;
        } else break;
    }
    *ops_out = ops; *nops = n;
    return 1;
}

static void chunk_free(chunk_vu *c) {
    free(c->pos); free(c->uv); free(c->has_pos); free(c->has_uv);
    memset(c, 0, sizeof *c);
}

typedef struct { uint16_t a; uint8_t adc; } idx_t;
typedef struct { int32_t p[3]; uint16_t u, v; } vert_ref_t;
typedef struct { uint8_t *idx; int n; int npos; uint32_t color_luz; int has_luz; } chunk_geom;

/* Decodifica un trozo PS2 de estadio: posiciones/UV/indices y color de luz V4-8. */
static int chunk_decode(const uint8_t *m, size_t c, size_t s, chunk_vu *vu, idx_t **idx_out, int *nidx,
                        chunk_geom *cg, char *err, size_t errlen) {
    memset(vu, 0, sizeof *vu); *idx_out = NULL; *nidx = 0;
    if (s < 0xB0 || c + s > 0) { /* c+s checked by caller */ }
    viop *ops = NULL; int nops = 0;
    if (!walk_vif(m, c + 0xB0, c + s, &ops, &nops, err, errlen)) return 0;
    int ini_idx = 100;
    for (int i = 0; i < nops; i++)
        if (ops[i].addr == 0 && ops[i].vn == 4 && ops[i].bits == 16 && ops[i].n == 2) {
            ini_idx = r16(m + ops[i].off + 12);           /* 3er u16 de la cabecera */
            break;
        }
    int maxa = 256;
    for (int i = 0; i < nops; i++) {
        const viop *o = &ops[i];
        if ((o->vn == 3 && o->bits == 32) || (o->vn == 2 && o->bits == 16)) {
            int last = o->addr + 4 * (o->n > 0 ? o->n - 1 : 0) + 4;
            if (last > maxa) maxa = last;
        }
    }
    if (maxa > 16384) { free(ops); seterr(err, errlen, "trozo VIF: direcciones fuera de rango"); return 0; }
    vu->m = m; vu->len = s;
    vu->pos = (int32_t (*)[3])calloc((size_t)maxa, sizeof *vu->pos);
    vu->uv = (uint16_t (*)[2])calloc((size_t)maxa, sizeof *vu->uv);
    vu->has_pos = (uint8_t *)calloc((size_t)maxa, 1);
    vu->has_uv = (uint8_t *)calloc((size_t)maxa, 1);
    if (!vu->pos || !vu->uv || !vu->has_pos || !vu->has_uv) { free(ops); chunk_free(vu); seterr(err, errlen, "sin memoria (vu)"); return 0; }
    int cap = 256, ni = 0;
    idx_t *ix = (idx_t *)malloc((size_t)cap * sizeof *ix);
    if (!ix) { free(ops); chunk_free(vu); seterr(err, errlen, "sin memoria (idx)"); return 0; }
    memset(cg, 0, sizeof *cg);
    for (int k = 0; k < nops; k++) {
        const viop *o = &ops[k];
        const uint8_t *d = m + o->off;
        if (o->vn == 3 && o->bits == 32 && o->addr >= 4 && o->n >= 1) {
            for (int i = 0; i < o->n; i++) {
                int a = o->addr + 4 * i;
                if (a < 0 || a >= maxa) continue;
                vu->pos[a][0] = (int32_t)r32(d + 12 * i);
                vu->pos[a][1] = (int32_t)r32(d + 12 * i + 4);
                vu->pos[a][2] = (int32_t)r32(d + 12 * i + 8);
                if (!vu->has_pos[a]) { vu->has_pos[a] = 1; vu->npos++; }
                if (a + 1 > vu->max_addr) vu->max_addr = a + 1;
            }
        } else if (o->vn == 2 && o->bits == 16 && o->addr >= 4 && o->n >= 1) {
            for (int i = 0; i < o->n; i++) {
                int a = o->addr + 4 * i;
                if (a < 0 || a >= maxa) continue;
                vu->uv[a][0] = r16(d + 4 * i);
                vu->uv[a][1] = r16(d + 4 * i + 2);
                vu->has_uv[a] = 1;
            }
        } else if (o->vn == 4 && o->bits == 16 && o->usn == 1 && o->addr != 0 && o->addr >= ini_idx) {
            for (int i = 0; i < o->n; i++) {
                for (int j = 0; j < 4; j++) {
                    if (ni == cap) {
                        cap *= 2;
                        idx_t *q = (idx_t *)realloc(ix, (size_t)cap * sizeof *q);
                        if (!q) { free(ops); free(ix); chunk_free(vu); seterr(err, errlen, "sin memoria (idx)"); return 0; }
                        ix = q;
                    }
                    uint16_t x = r16(d + 8 * i + 2 * j);
                    ix[ni].a = (uint16_t)(x & 0x7FFF);
                    ix[ni].adc = (uint8_t)(x >> 15);
                    ni++;
                }
            }
        } else if (o->vn == 4 && o->bits == 8 && o->n > 0 && !cg->has_luz) {
            /* tabla V4-8: un gris por tira; media x2 = luz horneada del trozo */
            long sum = 0;
            for (int i = 0; i < o->n; i++) sum += d[4 * i];
            int g = (int)(2.0 * (double)sum / o->n + 0.5);
            if (g > 255) g = 255;
            if (g < 0) g = 0;
            cg->color_luz = 0xFF000000u | (uint32_t)g * 0x010101u;
            cg->has_luz = 1;
        }
    }
    free(ops);
    *idx_out = ix; *nidx = ni;
    return 1;
}

static int tri_valid(const chunk_vu *vu, int a, int b, int c, int64_t *cr) {
    if (a == b || b == c || a == c) return 0;
    int addrs[3] = {a, b, c};
    for (int k = 0; k < 3; k++) {
        int x = addrs[k];
        if (x < 0 || x >= vu->max_addr || !vu->has_pos[x] || !vu->has_uv[x + 3]) return 0;
    }
    if (!memcmp(vu->pos[a], vu->pos[b], 12) || !memcmp(vu->pos[b], vu->pos[c], 12) ||
        !memcmp(vu->pos[a], vu->pos[c], 12)) return 0;
    int64_t u[3], v[3];
    for (int k = 0; k < 3; k++) { u[k] = (int64_t)vu->pos[b][k] - vu->pos[a][k]; v[k] = (int64_t)vu->pos[c][k] - vu->pos[a][k]; }
    cr[0] = u[1] * v[2] - u[2] * v[1];
    cr[1] = u[2] * v[0] - u[0] * v[2];
    cr[2] = u[0] * v[1] - u[1] * v[0];
    int64_t aa = cr[0] < 0 ? -cr[0] : cr[0], ab = cr[1] < 0 ? -cr[1] : cr[1], ac = cr[2] < 0 ? -cr[2] : cr[2];
    return aa + ab + ac != 0;
}

/* Triangulos de un trozo PS2 con la regla del GS y el giro de la tira (paridad). */
static int triangulate(const chunk_vu *vu, const idx_t *ix, int n, int suelo, tri_t **out, int *nout, char *err, size_t errlen) {
    tri_t *t = NULL; int nt = 0, cap = 0;
    for (int j = 2; j < n; j++) {
        if (ix[j].adc) continue;
        int a = ix[j - 2].a, b = ix[j - 1].a, c = ix[j].a;
        int64_t cr[3];
        if (!tri_valid(vu, a, b, c, cr)) continue;
        if (suelo) {
            int64_t aa = cr[0] < 0 ? -cr[0] : cr[0], ab = cr[1] < 0 ? -cr[1] : cr[1], ac = cr[2] < 0 ? -cr[2] : cr[2];
            if ((double)ab > 0.05 * (double)(aa + ab + ac)) {
                int64_t ux = (int64_t)vu->pos[b][0] - vu->pos[a][0], uz = (int64_t)vu->pos[b][2] - vu->pos[a][2];
                int64_t vx = (int64_t)vu->pos[c][0] - vu->pos[a][0], vz = (int64_t)vu->pos[c][2] - vu->pos[a][2];
                int64_t d = ux * vz - uz * vx;
                if (d < 0) { int q = b; b = c; c = q; }
                goto emit;
            }
        }
        if (j & 1) { int q = b; b = c; c = q; }
    emit:
        if (nt == cap) {
            cap = cap ? cap * 2 : 64;
            tri_t *q = (tri_t *)realloc(t, (size_t)cap * sizeof *q);
            if (!q) { free(t); seterr(err, errlen, "sin memoria (tri)"); return 0; }
            t = q;
        }
        t[nt++] = (tri_t){a, b, c};
    }
    *out = t; *nout = nt;
    return 1;
}

typedef struct { int n; uint32_t *raw; } psp_vert_word;

/* Puntero al vertice `k` del trozo PSP: [uv u16x2, color, x,y,z float] (VT 0x19E). */
typedef struct { uint16_t u, v; uint32_t color; float x, y, z; } __attribute__((packed)) pvtx;
typedef struct { int count; pvtx *v; } strip_verts;

typedef struct {
    buf verts;                    /* bytes pvtx */
    int *strips; int nstrips, capstrips;
} out_chunk_parts;

static int add_strip(out_chunk_parts *oc, const pvtx *v, int n) {
    if (oc->nstrips == oc->capstrips) {
        int cap = oc->capstrips ? oc->capstrips * 2 : 16;
        int *q = (int *)realloc(oc->strips, (size_t)cap * sizeof *q);
        if (!q) return 0;
        oc->strips = q; oc->capstrips = cap;
    }
    oc->strips[oc->nstrips++] = n;
    return bput(&oc->verts, v, (size_t)n * sizeof *v);
}

static int emit_chunk_psp(buf *out, const uint8_t base[0xC0], const uint8_t *m, size_t c,
                          const out_chunk_parts *oc, int nunicos, char *err, size_t errlen) {
    const int ncmd = 10 + oc->nstrips;
    const size_t datos = 0xC0 + 4 * (size_t)ncmd;
    const size_t nv = oc->verts.n / sizeof(pvtx);
    const size_t fin = datos + oc->verts.n;
    const size_t tam = (fin + 15) & ~(size_t)15;
    uint8_t h[0xC0];
    memcpy(h, base, 0xC0);
    w32(h + 0x00, (uint32_t)tam);
    w32(h + 0x08, (uint32_t)datos);
    w32(h + 0x0C, 0);
    w32(h + 0x10, (uint32_t)nv);
    w32(h + 0x2C, VT_STAD);
    w32(h + 0x34, r32(m + c + 0x34));
    w32(h + 0x40, r32(m + c + 0x40));
    w32(h + 0x5C, 0x140000u | ((uint32_t)nunicos & 0xFFFF));
    for (int i = 0x90 / 4; i < 0xB0 / 4; i++) w32(h + 4 * i, r32(m + c + 4 * i));
    uint32_t cmds_extra[8] = { 0x10000000u, 0x55000000u, 0x580000FFu, 0x56000000u, 0x57000000u,
                               0x12000000u | VT_STAD, 0x14000000u, 0x01000000u | (uint32_t)(datos - 0xD8) };
    buf b = {0};
    if (!bput(&b, h, 0xC0)) goto oom;
    for (int i = 0; i < 8; i++) if (!bput32(&b, cmds_extra[i])) goto oom;
    for (int i = 0; i < oc->nstrips; i++) if (!bput32(&b, 0x04040000u | (uint32_t)oc->strips[i])) goto oom;
    if (!bput32(&b, 0x13000000u) || !bput32(&b, 0x0B000000u)) goto oom;
    if (b.n != datos) { seterr(err, errlen, "datos de trozo PSP no cuadran (%zu/%zu)", b.n, datos); free(b.d); return 0; }
    if (!bput(&b, oc->verts.d, oc->verts.n)) goto oom;
    if (!bzero(&b, tam - b.n)) goto oom;
    if (!bput(out, b.d, b.n)) goto oom;
    free(b.d);
    return 1;
oom:
    free(b.d);
    seterr(err, errlen, "sin memoria (trozo)");
    return 0;
}

static pvtx make_pvtx(const chunk_vu *vu, int a, uint32_t color) {
    pvtx v;
    uint16_t u = vu->uv[a + 3][0], w = vu->uv[a + 3][1];
    v.u = (uint16_t)(0x8000u + u);
    v.v = (uint16_t)(0x8000u + w);
    v.color = color;
    v.x = (float)vu->pos[a][0] / 16.0f;
    v.y = (float)vu->pos[a][1] / 16.0f;
    v.z = (float)vu->pos[a][2] / 16.0f;
    return v;
}

typedef struct { int idx; int n; } strip_t;

static int add_pvtx_strip(out_chunk_parts *oc, const pvtx *tmp, int n) {
    return add_strip(oc, tmp, n);
}

/* Convierte un trozo de estadio PS2 a trozo PSP (con subdivision opcional). */
static int convert_chunk(const uint8_t *m, size_t c, size_t s, const uint8_t base[0xC0],
                         float lado, uint32_t color, int orientar, int suelo, int use_luz,
                         buf *out, int *emitted, char *err, size_t errlen) {
    chunk_vu vu; idx_t *ix = NULL; int nix = 0; chunk_geom cg;
    *emitted = 0;
    if (s < 0xB0) { seterr(err, errlen, "trozo PS2 invalido"); return 0; }
    if (!chunk_decode(m, c, s, &vu, &ix, &nix, &cg, err, errlen)) return 0;
    if (use_luz && cg.has_luz && color == 0xFFFFFFFFu) color = cg.color_luz;
    tri_t *tri = NULL; int ntri = 0;
    if (!triangulate(&vu, ix, nix, suelo, &tri, &ntri, err, errlen)) {
        free(ix); chunk_free(&vu); return 0;
    }
    out_chunk_parts oc = {0};
    int ok = 1;
    if (lado > 0.0f) {
        for (int ti = 0; ti < ntri && ok; ti++) {
            int a = tri[ti].a, b = tri[ti].b, cc = tri[ti].c;
            pvtx P[3];
            int ids[3] = {a, b, cc};
            for (int k = 0; k < 3; k++) {
                int id = ids[k];
                P[k].x = (float)vu.pos[id][0] / 16.0f;
                P[k].y = (float)vu.pos[id][1] / 16.0f;
                P[k].z = (float)vu.pos[id][2] / 16.0f;
                P[k].u = vu.uv[id + 3][0];
                P[k].v = vu.uv[id + 3][1];
                P[k].color = color;
            }
            if (orientar) {
                float d = (P[1].x - P[0].x) * (P[2].z - P[0].z) - (P[1].z - P[0].z) * (P[2].x - P[0].x);
                if (d < 0) { pvtx q = P[1]; P[1] = P[2]; P[2] = q; }
            }
            double e0 = hypot(hypot(P[1].x - P[0].x, P[1].y - P[0].y), P[1].z - P[0].z);
            double e1 = hypot(hypot(P[2].x - P[1].x, P[2].y - P[1].y), P[2].z - P[1].z);
            double e2 = hypot(hypot(P[0].x - P[2].x, P[0].y - P[2].y), P[0].z - P[2].z);
            double L = e0 > e1 ? (e0 > e2 ? e0 : e2) : (e1 > e2 ? e1 : e2);
            int nn = (int)ceil(L / (double)lado);
            if (nn < 1) nn = 1;
            if (nn > 128) nn = 128;                       /* proteccion: el original nunca pasa de 6 */
            pvtx A = P[0], B = P[2], C = P[1];            /* B y C intercambiados como en estadio_gpu.py */
            for (int j = 0; j < nn && ok; j++) {
                int len = 2 * (nn - j) + 1;
                pvtx *tmp = (pvtx *)malloc((size_t)len * sizeof *tmp);
                if (!tmp) { ok = 0; break; }
                int p = 0;
                for (int i = 0; i < nn - j; i++) {
                    for (int q = 0; q < 2; q++) {
                        int ii = i, jj = j + q;
                        float fi = (float)ii / (float)nn, fj = (float)jj / (float)nn;
                        pvtx v;
                        v.x = A.x + (B.x - A.x) * fi + (C.x - A.x) * fj;
                        v.y = A.y + (B.y - A.y) * fi + (C.y - A.y) * fj;
                        v.z = A.z + (B.z - A.z) * fi + (C.z - A.z) * fj;
                        v.u = (uint16_t)(0x8000u + (int)lround(A.u + (B.u - A.u) * fi + (C.u - A.u) * fj));
                        v.v = (uint16_t)(0x8000u + (int)lround(A.v + (B.v - A.v) * fi + (C.v - A.v) * fj));
                        v.color = color;
                        tmp[p++] = v;
                    }
                }
                {
                    int ii = nn - j, jj = j;
                    float fi = (float)ii / (float)nn, fj = (float)jj / (float)nn;
                    pvtx v;
                    v.x = A.x + (B.x - A.x) * fi + (C.x - A.x) * fj;
                    v.y = A.y + (B.y - A.y) * fi + (C.y - A.y) * fj;
                    v.z = A.z + (B.z - A.z) * fi + (C.z - A.z) * fj;
                    v.u = (uint16_t)(0x8000u + (int)lround(A.u + (B.u - A.u) * fi + (C.u - A.u) * fj));
                    v.v = (uint16_t)(0x8000u + (int)lround(A.v + (B.v - A.v) * fi + (C.v - A.v) * fj));
                    v.color = color;
                    tmp[p++] = v;
                }
                if (p != len || !add_pvtx_strip(&oc, tmp, len)) ok = 0;
                free(tmp);
            }
        }
    } else {
        /* agrupar triangulos consecutivos en tiras respetando la paridad de la GE */
        typedef struct { int *v; int n, cap; } st;
        st *ts = NULL; int nts = 0, capts = 0;
        for (int ti = 0; ti < ntri && ok; ti++) {
            int a = tri[ti].a, b = tri[ti].b, cc = tri[ti].c;
            int added = 0;
            if (nts > 0) {
                st *t = &ts[nts - 1];
                int k = t->n - 2;
                if (((k % 2 == 0) && t->v[t->n - 2] == a && t->v[t->n - 1] == b) ||
                    ((k % 2 == 1) && t->v[t->n - 1] == a && t->v[t->n - 2] == b)) {
                    if (t->n == t->cap) {
                        int cap = t->cap ? t->cap * 2 : 16;
                        int *q = (int *)realloc(t->v, (size_t)cap * sizeof *q);
                        if (!q) { ok = 0; break; }
                        t->v = q; t->cap = cap;
                    }
                    t->v[t->n++] = cc; added = 1;
                }
            }
            if (!added) {
                if (nts == capts) {
                    int cap = capts ? capts * 2 : 16;
                    st *q = (st *)realloc(ts, (size_t)cap * sizeof *q);
                    if (!q) { ok = 0; break; }
                    ts = q; capts = cap;
                }
                ts[nts].v = (int *)malloc(16 * sizeof(int));
                if (!ts[nts].v) { ok = 0; break; }
                ts[nts].cap = 16; ts[nts].n = 0;
                ts[nts].v[ts[nts].n++] = a; ts[nts].v[ts[nts].n++] = b; ts[nts].v[ts[nts].n++] = cc;
                nts++;
            }
        }
        for (int k = 0; k < nts && ok; k++) {
            int n = ts[k].n;
            pvtx *tmp = (pvtx *)malloc((size_t)n * sizeof *tmp);
            if (!tmp) { ok = 0; break; }
            for (int i = 0; i < n; i++) tmp[i] = make_pvtx(&vu, ts[k].v[i], color);
            if (!add_pvtx_strip(&oc, tmp, n)) ok = 0;
            free(tmp);
        }
        for (int k = 0; k < nts; k++) free(ts[k].v);
        free(ts);
    }
    if (ok && oc.nstrips > 0) {
        ok = emit_chunk_psp(out, base, m, c, &oc, vu.npos, err, errlen);
        if (ok) *emitted = 1;
    }
    free(oc.verts.d); free(oc.strips);
    free(tri); free(ix); chunk_free(&vu);
    return ok;
}

/* Convierte un modelo de estadio PS2 -> PSP. Devuelve bytes malloc'd. */
static uint8_t *convert_model(const uint8_t *m, size_t mlen, const uint8_t base[0xC0],
                              float lado, uint32_t color, int orientar, int suelo, int use_luz,
                              size_t *outlen, int *nchunks_out, char *err, size_t errlen) {
    if (mlen < 0x40 || r32(m) != 0xFFFF0003u) { seterr(err, errlen, "modelo PS2: firma invalida"); return NULL; }
    uint32_t c = r32(m + 0x24);
    if (c < 0x38 || c > mlen) { seterr(err, errlen, "modelo PS2: trozos fuera de rango"); return NULL; }
    size_t headlen = c;
    uint8_t *head = (uint8_t *)malloc(headlen ? headlen : 1);
    if (!head) { seterr(err, errlen, "sin memoria"); return NULL; }
    memcpy(head, m, headlen);
    buf out = {0};
    int nch = 0;
    uint32_t pos = c;
    while (pos + 4 <= mlen) {
        uint32_t sz = r32(m + pos);
        if (!sz || pos + sz > mlen) break;
        int emitted = 0;
        if (!convert_chunk(m, pos, sz, base, lado, color, orientar, suelo, use_luz, &out, &emitted, err, errlen)) {
            free(head); free(out.d); return NULL;
        }
        if (emitted) nch++;
        pos += sz;
    }
    w32(head + 0x20, (uint32_t)nch);
    uint32_t fin = (uint32_t)(headlen + out.n);
    w32(head + 0x2C, fin);
    w32(head + 0x34, fin);
    if (headlen >= 0x68) w32(head + 0x64, 0x60);
    buf res = {0};
    if (!bput(&res, head, headlen) || !bput(&res, out.d, out.n)) {
        free(head); free(out.d); free(res.d); seterr(err, errlen, "sin memoria (modelo)"); return NULL;
    }
    free(head); free(out.d);
    *outlen = res.n;
    if (nchunks_out) *nchunks_out = nch;
    return res.d;
}

/* ---- utilidades de modelos y texturas --------------------------------------- */
static int model_texlist(uint8_t *m, size_t len, uint32_t **out, int *n_out) {
    if (len < 0x40) return 0;
    uint32_t n = r32(m + 0x38), p = r32(m + 0x3C);
    if (!(n > 0 && n < 256 && p >= 0x80 && p + 4 * n <= len)) return 0;
    *out = (uint32_t *)(m + p);
    *n_out = (int)n;
    return 1;
}
static const uint8_t *model_texlist_const(const uint8_t *m, size_t len, int *n_out) {
    if (len < 0x40) return NULL;
    uint32_t n = r32(m + 0x38), p = r32(m + 0x3C);
    if (!(n > 0 && n < 256 && p >= 0x80 && p + 4 * n <= len)) return NULL;
    *n_out = (int)n;
    return m + p;
}

static uint32_t color_dominante(const uint8_t *m, size_t len) {
    uint32_t c0 = r32(m + 0x24);
    if (c0 < 0x38 || c0 > len) return 0xFFFFFFFFu;
    uint32_t col = 0xFFFFFFFFu; int best = 0;
    uint32_t pos = c0;
    while (pos + 4 <= len) {
        uint32_t sz = r32(m + pos);
        if (!sz || pos + sz > len) break;
        uint32_t nv = r32(m + pos + 0x10), vt = r32(m + pos + 0x2C);
        if (nv && nv < 1000000) {
            /* tam_vertice de estadio_psp.py */
            int szb[4] = {0, 1, 2, 4};
            int tex = vt & 3, cw = (vt >> 2) & 7, nor = (vt >> 5) & 3, psz = (vt >> 7) & 3, wt = (vt >> 9) & 3;
            int nw = ((vt >> 14) & 7) + 1;
            int off = 0, mx = 1;
            if (wt) { int a = szb[wt]; off = (off + a - 1) / a * a + a * nw; if (a > mx) mx = a; }
            if (tex) { int a = szb[tex], n = tex == 1 ? 2 : tex == 2 ? 4 : 8; off = (off + a - 1) / a * a + n; if (a > mx) mx = a; }
            if (cw) { int csz = cw == 7 ? 4 : 2, n = cw >= 4 ? 2 : 0; off = (off + csz - 1) / csz * csz + n; if (csz > mx) mx = csz; }
            if (nor) { int a = szb[nor], n = nor == 1 ? 3 : nor == 2 ? 6 : 12; off = (off + a - 1) / a * a + n; if (a > mx) mx = a; }
            if (psz) { int a = szb[psz], n = psz == 1 ? 3 : psz == 2 ? 6 : 12; off = (off + a - 1) / a * a + n; if (a > mx) mx = a; }
            int vsz = (off + mx - 1) / mx * mx;
            uint32_t p = pos + 0xB0;
            while (p + 4 <= pos + sz && (r32(m + p) >> 24) != 0x0B) p += 4;
            uint32_t dat = p + 4;
            if (vsz >= 20 && (uint64_t)dat + (uint64_t)nv * vsz <= (uint64_t)pos + sz) {
                /* color en +4 para VT 0x19E; contar aproximado con mapa pequeno */
                static struct { uint32_t c; int n; } tab[64];
                int nt = 0;
                for (uint32_t i = 0; i < nv; i++) {
                    if (dat + (size_t)vsz * i + 8 > len) break;
                    uint32_t c = r32(m + dat + (size_t)vsz * i + 4);
                    int k = 0; while (k < nt && tab[k].c != c) k++;
                    if (k < nt) tab[k].n++;
                    else if (nt < 64) { tab[nt].c = c; tab[nt].n = 1; nt++; }
                }
                for (int k = 0; k < nt; k++) if (tab[k].n > best) { best = tab[k].n; col = tab[k].c; }
            }
        }
        pos += sz;
    }
    return col;
}

/* Extrae el modelo 0 (o idx) de una entrada de publico (envuelta zlib -> contenedor). */
static uint8_t *publico_model(const uint8_t *raw, size_t len, int which, size_t *outlen, char *err, size_t errlen) {
    if (len < 0x40) return NULL;
    uint32_t type = r32(raw), comp = r32(raw + 4), orig = r32(raw + 8);
    (void)type;
    if (!orig || comp > len - 0x20) return NULL;
    uint8_t *d = NULL;
    if (!zuncompress_buf(raw + 0x20, comp, orig, &d, err, errlen)) return NULL;
    cont c;
    if (!cont_parse(d, orig, &c)) { free(d); return NULL; }
    const uint8_t *p; size_t n;
    if (!cont_slot(&c, which, &p, &n)) { cont_free(&c); free(d); return NULL; }
    uint8_t *m = (uint8_t *)malloc(n);
    if (m) memcpy(m, p, n);
    cont_free(&c); free(d);
    if (m) *outlen = n;
    return m;
}

/* Extrae los dos modelos de vallas (entrada ko+2: contenedor -> bloque con 3 modelos). */
static int vallas_models(const uint8_t *raw, size_t len, uint8_t **m21, size_t *l21, uint8_t **m7, size_t *l7,
                         char *err, size_t errlen) {
    *m21 = *m7 = NULL; *l21 = *l7 = 0;
    if (len < 0x50) return 0;
    uint32_t used = r32(raw + 4);
    if (used < 0x50 || used > len) return 0;
    const uint8_t *c = raw + 0x20;
    uint32_t o0 = r32(c + 8);
    if (o0 + 0x20 + 16 > used - 0x20) return 0;
    const uint8_t *b = c + o0 + 0x20;
    uint32_t q = r32(b + 8);
    if (q + 0x20 > used - 0x20 - o0 - 0x20) return 0;
    uint32_t comp = r32(b + q + 4), orig = r32(b + q + 8);
    if (!orig || comp > used) return 0;
    uint8_t *r = NULL;
    if (!zuncompress_buf(b + q + 0x20, comp, orig, &r, err, errlen)) return 0;
    cont cr;
    if (!cont_parse(r, orig, &cr)) { free(r); return 0; }
    int found[2] = {0, 0};
    const uint8_t *ps[2]; size_t ls[2] = {0, 0};
    if (cont_slot(&cr, 0, &ps[0], &ls[0])) found[0] = 1;
    if (cont_slot(&cr, 1, &ps[1], &ls[1])) found[1] = 1;
    if (found[0]) { *m21 = (uint8_t *)malloc(ls[0]); if (*m21) { memcpy(*m21, ps[0], ls[0]); *l21 = ls[0]; } }
    if (found[1]) { *m7 = (uint8_t *)malloc(ls[1]); if (*m7) { memcpy(*m7, ps[1], ls[1]); *l7 = ls[1]; } }
    cont_free(&cr); free(r);
    return *m21 && *m7;
}

/* ---- conversion principal --------------------------------------------------- */
int pes6_ps2stad_is_ps2(const uint8_t *raw, size_t len) {
    entry5 e;
    char err[64];
    if (!entry_parse(raw, len, &e, err, sizeof err)) return 0;
    int yes = 0;
    for (int b = 0; b < 2 && !yes; b++) {
        cont c;
        if (!cont_parse(e.blk[b].d, e.blk[b].n, &c)) continue;
        for (int k = 0; k < c.n && !yes; k++) {
            const uint8_t *p; size_t n;
            if (!cont_slot(&c, k, &p, &n) || n < 0x20) continue;
            if (r32(p) != IMG_MAGIC) continue;
            uint8_t fmt = p[0x19];
            if (fmt == 19 || fmt == 20) yes = 1;
            uint32_t sz = r32(p + 8);
            if (sz == (uint32_t)(0x80 + (uint32_t)((r32(p + 0x14) & 0xFFFF) * (r32(p + 0x14) >> 16) / 2))) yes = 1;
        }
        cont_free(&c);
    }
    entry_free(&e);
    return yes;
}

typedef struct { uint8_t *d; size_t n; } owned;
typedef struct { owned *a; int n, cap; } owned_list;
static int ol_add(owned_list *l, uint8_t *d, size_t n) {
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 64;
        owned *q = (owned *)realloc(l->a, (size_t)cap * sizeof *q);
        if (!q) return 0;
        l->a = q; l->cap = cap;
    }
    l->a[l->n++] = (owned){d, n};
    return 1;
}
static void ol_free(owned_list *l) {
    for (int i = 0; i < l->n; i++) free(l->a[i].d);
    free(l->a); l->a = NULL; l->n = l->cap = 0;
}

/* ranura de textura de plantilla -> indice de bloque/ranura segun id (0x2710/0x2724) */
static int tex_slot_of(uint32_t id, int *blk, int *slot) {
    if (id < 0x2710) return 0;
    if (id < 0x2724) { *blk = 0; *slot = (int)(id - 0x2710); return 1; }
    *blk = 1; *slot = (int)(id - 0x2724); return 1;
}

typedef struct { int dst, org, pub; } pair_t;

uint8_t *pes6_ps2stad_convert(const pes6_ps2stad_in *in, size_t *out_len, size_t *decomp,
                              char *err, size_t errlen) {
    entry5 ps2, tmpl;
    memset(&ps2, 0, sizeof ps2); memset(&tmpl, 0, sizeof tmpl);
    uint8_t *result = NULL;
    owned_list owned = {0};
    pair_t *pares = NULL;
    uint8_t ***parts = NULL;
    size_t **lens = NULL;
    uint8_t **mp = NULL, **mo = NULL;
    size_t *mpl = NULL, *mol = NULL;
    uint8_t *pub_open[4] = {0}; size_t pub_open_l[4] = {0};
    uint8_t *vm21 = NULL, *vm7 = NULL; size_t vl21 = 0, vl7 = 0;
    if (!in || !in->ps2 || !in->tmpl) { seterr(err, errlen, "faltan datos"); return NULL; }
    if (!entry_parse(in->ps2, in->ps2_len, &ps2, err, errlen)) return NULL;
    if (!entry_parse(in->tmpl, in->tmpl_len, &tmpl, err, errlen)) { entry_free(&ps2); return NULL; }

    /* contenedores de los 5 bloques */
    cont bo[5], bt[5];
    memset(bo, 0, sizeof bo); memset(bt, 0, sizeof bt);
    for (int i = 0; i < 5; i++) {
        if (i < 4) {
            if (!cont_parse(ps2.blk[i].d, ps2.blk[i].n, &bo[i])) { seterr(err, errlen, "contenedor PS2 bloque %d", i); goto done; }
            if (!cont_parse(tmpl.blk[i].d, tmpl.blk[i].n, &bt[i])) { seterr(err, errlen, "contenedor plantilla bloque %d", i); goto done; }
        } else {
            /* bloque 4: datos crudos; no se parsea (se copia de la plantilla) */
        }
    }
    /* copias de trabajo de las ranuras de bloques 0..3 de la plantilla */
    int ns[4] = { bt[0].n, bt[1].n, bt[2].n, bt[3].n };
    if (!ns[0] || !ns[1] || !ns[2] || !ns[3]) { seterr(err, errlen, "plantilla PSP: bloque vacio"); goto done; }
    parts = (uint8_t ***)calloc(4, sizeof *parts);
    lens = (size_t **)calloc(4, sizeof *lens);
    if (!parts || !lens) { seterr(err, errlen, "sin memoria"); goto done; }
    for (int b = 0; b < 4; b++) {
        parts[b] = (uint8_t **)calloc((size_t)(ns[b] ? ns[b] : 1), sizeof **parts);
        lens[b] = (size_t *)calloc((size_t)(ns[b] ? ns[b] : 1), sizeof **lens);
        if (!parts[b] || !lens[b]) { seterr(err, errlen, "sin memoria"); goto done; }
        for (int k = 0; k < ns[b]; k++) {
            const uint8_t *p; size_t n;
            if (cont_slot(&bt[b], k, &p, &n)) {
                parts[b][k] = (uint8_t *)malloc(n); lens[b][k] = n;
                if (!parts[b][k]) { seterr(err, errlen, "sin memoria"); goto done; }
                memcpy(parts[b][k], p, n);
                if (!ol_add(&owned, parts[b][k], n)) { seterr(err, errlen, "sin memoria"); goto done; }
            }
        }
    }
    /* lista de ranuras de modelos de plantilla y PS2 */
    int nmp = ns[2], nmo = bo[2].n;
    int nmo_cap = nmo + 8;
    mp = (uint8_t **)calloc((size_t)(nmp ? nmp : 1), sizeof *mp);
    mpl = (size_t *)calloc((size_t)(nmp ? nmp : 1), sizeof *mpl);
    mo = (uint8_t **)calloc((size_t)(nmo_cap ? nmo_cap : 1), sizeof *mo);
    mol = (size_t *)calloc((size_t)(nmo_cap ? nmo_cap : 1), sizeof *mol);
    if (!mp || !mpl || !mo || !mol) { seterr(err, errlen, "sin memoria"); goto done; }
    for (int k = 0; k < nmp; k++) {
        const uint8_t *p; size_t n;
        if (cont_slot(&bt[2], k, &p, &n)) { mp[k] = (uint8_t *)p; mpl[k] = n; }
    }
    for (int k = 0; k < nmo; k++) {
        const uint8_t *p; size_t n;
        if (cont_slot(&bo[2], k, &p, &n)) { mo[k] = (uint8_t *)p; mol[k] = n; }
    }

    /* base de trozo PSP (cabecera 0xC0): primer trozo del modelo de la ranura 5 de la plantilla */
    uint8_t base[0xC0];
    int base_ok = 0;
    if (nmp > 5 && mp[5] && mpl[5] >= 0x40) {
        uint32_t c = r32(mp[5] + 0x24);
        if (c + 0x40 <= mpl[5] && r32(mp[5]) == 0xFFFF0003u) {
            uint32_t s = r32(mp[5] + c);
            if (s >= 0xC0 && c + 0xC0 <= mpl[5]) { memcpy(base, mp[5] + c, 0xC0); base_ok = 1; }
        }
    }
    if (!base_ok) { seterr(err, errlen, "plantilla PSP sin cabecera de trozo (ranura 5)"); goto done; }

    /* pares (destino, origen): todas las ranuras PS2 presentes -> misma ranura PSP */
    int npares = 0, cappares = 0;
#define ADD_PAIR(D,O,P) do { \
        if (npares == cappares) { cappares = cappares ? cappares * 2 : 32; pair_t *q = (pair_t *)realloc(pares, (size_t)cappares * sizeof *q); if (!q) goto pair_oom; pares = q; } \
        pares[npares++] = (pair_t){(D),(O),(P)}; } while (0)
    int ranuras_ps2[64], nran = 0;
    for (int k = 0; k < nmo && k < 27; k++) if (mo[k]) { ranuras_ps2[nran++] = k; }
    for (int i = 0; i < nran; i++) ADD_PAIR(ranuras_ps2[i], ranuras_ps2[i], 0);
    /* publico opcional: 14..17 */
    if (in->publico[0] && in->publico[1] && in->publico[2] && in->publico[3]) {
        uint8_t *pm[4] = {0}; size_t pl[4] = {0};
        int okpub = 1;
        pm[0] = publico_model(in->publico[0], in->publico_len[0], 0, &pl[0], err, errlen);
        for (int i = 1; i < 4; i++) pm[i] = publico_model(in->publico[i], in->publico_len[i], i - 1, &pl[i], err, errlen);
        for (int i = 0; i < 4; i++) if (!pm[i]) okpub = 0;
        if (okpub) {
            for (int i = 0; i < 4; i++) {
                if (nmo >= nmo_cap) {
                    nmo_cap *= 2;
                    uint8_t **q1 = (uint8_t **)realloc(mo, (size_t)nmo_cap * sizeof *q1);
                    size_t *q2 = (size_t *)realloc(mol, (size_t)nmo_cap * sizeof *q2);
                    if (!q1 || !q2) { okpub = 0; break; }
                    mo = q1; mol = q2;
                }
                mo[nmo] = pm[i]; mol[nmo] = pl[i];
                pub_open[i] = pm[i]; pub_open_l[i] = pl[i];
                ADD_PAIR(14 + i, nmo, 1);
                nmo++;
            }
        } else {
            for (int i = 0; i < 4; i++) free(pm[i]);
        }
    }
    /* vallas opcionales: ranuras 21 y 7 */
    int tiene_vallas = 0;
    if (in->vallas && in->vallas_len) {
        if (vallas_models(in->vallas, in->vallas_len, &vm21, &vl21, &vm7, &vl7, err, errlen)) {
            tiene_vallas = 1;
            if (nmo + 2 > nmo_cap) {
                nmo_cap = nmo + 8;
                uint8_t **q1 = (uint8_t **)realloc(mo, (size_t)nmo_cap * sizeof *q1);
                size_t *q2 = (size_t *)realloc(mol, (size_t)nmo_cap * sizeof *q2);
                if (q1) mo = q1;
                if (q2) mol = q2;
            }
            mo[nmo] = vm21; mol[nmo] = vl21; ADD_PAIR(21, nmo, 0); nmo++;
            mo[nmo] = vm7; mol[nmo] = vl7; ADD_PAIR(7, nmo, 0); nmo++;
        }
    }
    /* quitar de la plantilla: gradas PSP 14-17, y las 8-13 ausentes en PS2; vallas 7/21 si no vienen de PS2 */
    int quitar[32], nquitar = 0;
    quitar[nquitar++] = 14; quitar[nquitar++] = 15; quitar[nquitar++] = 16; quitar[nquitar++] = 17;
    for (int s = 8; s <= 13; s++) {
        int occ = 0;
        for (int i = 0; i < nran; i++) if (ranuras_ps2[i] == s) occ = 1;
        if (!occ) quitar[nquitar++] = s;
    }
    if (!tiene_vallas) { quitar[nquitar++] = 7; quitar[nquitar++] = 21; }
    for (int i = 0; i < nquitar; i++) {
        int q = quitar[i];
        if (q >= 0 && q < nmp) { mp[q] = NULL; mpl[q] = 0; }
    }

    /* ids de la plantilla */
    uint8_t tiene[4096]; memset(tiene, 0, sizeof tiene);
    uint8_t usadas_orig[4096]; memset(usadas_orig, 0, sizeof usadas_orig);
    for (int b = 0; b < 2; b++)
        for (int k = 0; k < ns[b]; k++)
            if (parts[b][k] && lens[b][k] >= 0x10) {
                uint32_t id = r32(parts[b][k] + 0x0C);
                if (id >= 0x2710 && id < 0x3710) tiene[id - 0x2710] = 1;
            }
    for (int k = 0; k < nmp; k++) {
        int nt = 0; const uint8_t *tl = model_texlist_const(mp[k], mpl[k], &nt);
        if (!tl) continue;
        for (int i = 0; i < nt; i++) {
            uint32_t id = r32(tl + 4 * i);
            if (id >= 0x2710 && id < 0x3710) usadas_orig[id - 0x2710] = 1;
        }
    }
    /* conservar: ids de modelos PSP que no se sustituyen + las de la plantilla que ningun modelo PSP usa */
    uint8_t conservar[4096]; memset(conservar, 0, sizeof conservar);
    for (int k = 0; k < nmp; k++) {
        int dest = 0;
        for (int i = 0; i < npares; i++) if (pares[i].dst == k) dest = 1;
        if (dest) continue;
        int nt = 0; const uint8_t *tl = model_texlist_const(mp[k], mpl[k], &nt);
        if (!tl) continue;
        for (int i = 0; i < nt; i++) {
            uint32_t id = r32(tl + 4 * i);
            if (id >= 0x2710 && id < 0x3710) conservar[id - 0x2710] = 1;
        }
    }
    for (int i = 0; i < 4096; i++)
        if (tiene[i] && !usadas_orig[i]) conservar[i] = 1;
    /* texturas PS2 por id */
    uint8_t *ps2_tex[4096]; size_t ps2_tex_l[4096]; memset(ps2_tex, 0, sizeof ps2_tex); memset(ps2_tex_l, 0, sizeof ps2_tex_l);
    for (int b = 0; b < 2; b++)
        for (int k = 0; k < bo[b].n; k++) {
            const uint8_t *p; size_t n;
            if (!cont_slot(&bo[b], k, &p, &n) || n < 0x10) continue;
            if (r32(p) != IMG_MAGIC) continue;
            uint32_t id = r32(p + 0x0C);
            if (id >= 0x2710 && id < 0x3710) { ps2_tex[id - 0x2710] = (uint8_t *)p; ps2_tex_l[id - 0x2710] = n; }
        }
    uint8_t pedidas[4096]; memset(pedidas, 0, sizeof pedidas);
    for (int i = 0; i < npares; i++) {
        int nt = 0; const uint8_t *tl = model_texlist_const(mo[pares[i].org], mol[pares[i].org], &nt);
        if (!tl) continue;
        for (int j = 0; j < nt; j++) {
            uint32_t id = r32(tl + 4 * j);
            if (id >= 0x2710 && id < 0x3710) pedidas[id - 0x2710] = 1;
        }
    }
    /* remap de ids PS2 que chocan con texturas de la plantilla que hay que conservar */
    uint8_t remap_used[4096]; memset(remap_used, 0, sizeof remap_used);
    struct { uint32_t from, to; } remap[256]; int nremap = 0;
    /* modelos convertidos */
    for (int pi = 0; pi < npares; pi++) {
        int dst = pares[pi].dst, org = pares[pi].org, ispub = pares[pi].pub;
        uint8_t *src = mo[org]; size_t sl = mol[org];
        if (!src) continue;
        uint32_t color = 0xFFFFFFFFu;
        if ((dst == 4 || dst == 5) && dst < nmp && mp[dst]) color = color_dominante(mp[dst], mpl[dst]);
        float lado = dst == 4 ? 330.0f : dst == 5 ? 1400.0f : 0.0f;
        int orientar = (dst == 4 || dst == 5);
        int suelo = (dst == 1 || dst == 6);
        size_t nlen = 0; int nch = 0;
        uint8_t *nuevo = convert_model(src, sl, base, lado, color, orientar, suelo, 1, &nlen, &nch, err, errlen);
        if (!nuevo) { seterr(err, errlen, "modelo PS2 ranura %d: conversion fallida", dst); goto done; }
        if (nlen < 0x40 || r32(nuevo) != 0xFFFF0003u) { free(nuevo); seterr(err, errlen, "modelo convertido invalido"); goto done; }
        /* +0x64 = 0x60 (solo se dibuja con textura) */
        if (nlen >= 0x68) w32(nuevo + 0x64, 0x60);
        if (ispub) {
            int nt = 0; uint32_t *tl = NULL;
            if (model_texlist(nuevo, nlen, &tl, &nt)) {
                static const uint32_t mapa[][2] = {
                    {0x2776, 0x2774}, {0x2777, 0x2775}, {0x2779, 0x2778}, {0x277a, 0x2778},
                    {0x27d9, 0x27d8}, {0x27da, 0x27d8}
                };
                for (int k = 0; k < nt; k++) {
                    uint32_t id = tl[k];
                    for (size_t m = 0; m < sizeof mapa / sizeof mapa[0]; m++)
                        if (id == mapa[m][0]) { w32(nuevo + 0x3C + 4 * k, mapa[m][1]); break; }
                }
            }
        } else {
            int nt = 0; uint32_t *tl = NULL;
            if (model_texlist(nuevo, nlen, &tl, &nt)) {
                for (int k = 0; k < nt; k++) {
                    uint32_t id = tl[k];
                    if (id >= 0x2710 && id < 0x3710 && conservar[id - 0x2710] && ps2_tex[id - 0x2710]) {
                        int found = -1;
                        for (int r = 0; r < nremap; r++) if (remap[r].from == id) { found = r; break; }
                        if (found < 0) {
                            int libres = -1;
                            for (int r = 0; r < ns[1]; r++) {
                                uint32_t nid = 0x2724u + (uint32_t)r;
                                if (parts[1][r] || nid < 0x2710 || nid >= 0x3710) continue;
                                if (conservar[nid - 0x2710] || pedidas[nid - 0x2710] || remap_used[nid - 0x2710]) continue;
                                libres = r; break;
                            }
                            if (libres < 0) { free(nuevo); seterr(err, errlen, "no hay ranura libre de textura para %#x", id); goto done; }
                            uint32_t nid = 0x2724u + (uint32_t)libres;
                            remap[nremap].from = id; remap[nremap].to = nid;
                            remap_used[nid - 0x2710] = 1;
                            ps2_tex[nid - 0x2710] = ps2_tex[id - 0x2710];
                            ps2_tex_l[nid - 0x2710] = ps2_tex_l[id - 0x2710];
                            nremap++;
                            found = nremap - 1;
                        }
                        w32(nuevo + 0x3C + 4 * k, remap[found].to);
                    }
                }
                /* convertir texturas que pide este modelo */
                for (int k = 0; k < nt; k++) {
                    uint32_t id = tl[k];
                    if (id < 0x2710 || id >= 0x3710) continue;
                    uint8_t *t = ps2_tex[id - 0x2710];
                    if (!t) continue;
                    int tb, slot;
                    if (!tex_slot_of(id, &tb, &slot) || slot < 0 || slot >= ns[tb]) continue;
                    size_t cl = 0;
                    uint8_t *c = convert_texture4(t, ps2_tex_l[id - 0x2710], id, &cl);
                    if (!c) continue;
                    w32(c + 0x0C, id);
                    parts[tb][slot] = c; lens[tb][slot] = cl;
                    if (!ol_add(&owned, c, cl)) { seterr(err, errlen, "sin memoria"); free(nuevo); goto done; }
                }
            }
        }
        if (dst < nmp) { mp[dst] = nuevo; mpl[dst] = nlen; }
        else {
            /* ranura nueva (por ejemplo 22/23/26): ampliar mp si hace falta */
            if (dst >= nmp) {
                int old = nmp; nmp = dst + 1;
                uint8_t **q1 = (uint8_t **)realloc(mp, (size_t)nmp * sizeof *q1);
                size_t *q2 = (size_t *)realloc(mpl, (size_t)nmp * sizeof *q2);
                if (q1) mp = q1; if (q2) mpl = q2;
                for (int k = old; k < nmp; k++) { mp[k] = NULL; mpl[k] = 0; }
            }
            mp[dst] = nuevo; mpl[dst] = nlen;
        }
        if (!ol_add(&owned, nuevo, nlen)) { seterr(err, errlen, "sin memoria"); goto done; }
    }
    free(vm21); vm21 = NULL; free(vm7); vm7 = NULL;
    for (int i = 0; i < 4; i++) { free(pub_open[i]); pub_open[i] = NULL; }
    /* los modelos convertidos de mp/mpl son los que van al bloque 2 de salida */
    if (nmp > ns[2]) {
        uint8_t **q1 = (uint8_t **)realloc(parts[2], (size_t)nmp * sizeof *q1);
        size_t *q2 = (size_t *)realloc(lens[2], (size_t)nmp * sizeof *q2);
        if (!q1 || !q2) { seterr(err, errlen, "sin memoria (ranuras)"); goto done; }
        parts[2] = q1; lens[2] = q2; ns[2] = nmp;
    }
    for (int k = 0; k < nmp; k++) { parts[2][k] = mp[k]; lens[2][k] = mpl[k]; }

    /* podar texturas de plantilla que ningun modelo pide (solo ids de estadio 0x2710..0x2763) */
    {
        uint8_t quedan[4096]; memset(quedan, 0, sizeof quedan);
        for (int k = 0; k < nmp; k++) {
            int nt = 0; const uint8_t *tl = model_texlist_const(mp[k], mpl[k], &nt);
            if (!tl) continue;
            for (int j = 0; j < nt; j++) {
                uint32_t id = r32(tl + 4 * j);
                if (id >= 0x2710 && id < 0x3710) quedan[id - 0x2710] = 1;
            }
        }
        for (int b = 0; b < 2; b++)
            for (int r = 0; r < ns[b]; r++) {
                if (!parts[b][r] || lens[b][r] < 0x10) continue;
                uint32_t id = r32(parts[b][r] + 0x0C);
                if (id >= 0x2710 && id < 0x2764 && !quedan[id - 0x2710] && !conservar[id - 0x2710]) {
                    parts[b][r] = NULL; lens[b][r] = 0;   /* el original sigue en `owned` y se libera al final */
                }
            }
    }
    /* reconstruir bloques 0,1,2 y bloques 3 (params PS2) */
    buf b0 = {0}, b1 = {0}, b2 = {0}, b3 = {0};
    if (!cont_build(parts[0], lens[0], ns[0], &b0) || !cont_build(parts[1], lens[1], ns[1], &b1) ||
        !cont_build(parts[2], lens[2], nmp, &b2)) { seterr(err, errlen, "sin memoria (bloques)"); free(b0.d); free(b1.d); free(b2.d); goto done; }
    /* bloque 3: copiar plantilla y sustituir su ultima ranura por la ultima del bloque 3 de PS2 */
    {
        uint8_t **p3 = parts[3]; size_t *l3 = lens[3];
        int n3 = ns[3];
        uint8_t **q3 = (uint8_t **)calloc((size_t)(n3 ? n3 : 1), sizeof *q3);
        size_t *ql3 = (size_t *)calloc((size_t)(n3 ? n3 : 1), sizeof *ql3);
        if (!q3 || !ql3) { free(q3); free(ql3); seterr(err, errlen, "sin memoria"); free(b0.d); free(b1.d); free(b2.d); goto done; }
        for (int i = 0; i < n3; i++) { q3[i] = p3[i]; ql3[i] = l3[i]; }
        const uint8_t *pp; size_t pn;
        uint8_t *param = NULL; size_t paramlen = 0;
        if (bo[3].n > 0 && cont_slot(&bo[3], bo[3].n - 1, &pp, &pn) && pn == 416) {
            param = (uint8_t *)malloc(pn); paramlen = pn;
            if (param) memcpy(param, pp, pn);
        }
        if (param && n3 > 0) {
            int last = n3 - 1;
            /* liberar la vieja solo si es copia del owned; para no liberar doble, sustituimos por copia nueva y dejamos owned antiguo */
            q3[last] = param; ql3[last] = paramlen;
            if (!ol_add(&owned, param, paramlen)) { free(param); }
        } else free(param);
        int okb = cont_build(q3, ql3, n3, &b3);
        free(q3); free(ql3);
        if (!okb) { seterr(err, errlen, "sin memoria (bloque 3)"); free(b0.d); free(b1.d); free(b2.d); goto done; }
    }
    /* armar entry5 de salida */
    entry5 out;
    memset(&out, 0, sizeof out);
    for (int i = 0; i < 4; i++) memcpy(out.hdr[i], tmpl.hdr[i], 0x20);
    out.blk[0] = (blob){b0.d, b0.n};
    out.blk[1] = (blob){b1.d, b1.n};
    out.blk[2] = (blob){b2.d, b2.n};
    out.blk[3] = (blob){b3.d, b3.n};
    if (!bput(&out.raw4, tmpl.raw4.d, tmpl.raw4.n)) { seterr(err, errlen, "sin memoria"); }
    size_t sum = 0;
    for (int i = 0; i < 4; i++) sum += out.blk[i].n;
    sum += tmpl.raw4.n;
    if (decomp) *decomp = sum;
    result = entry_build(&out, out_len, err, errlen);
    free(b0.d); free(b1.d); free(b2.d); free(b3.d); free(out.raw4.d);
    goto done;

pair_oom:
    seterr(err, errlen, "sin memoria");
done:
    free(pares);
    free(vm21); free(vm7);
    for (int i = 0; i < 4; i++) free(pub_open[i]);
    if (parts) {
        for (int b = 0; b < 4; b++) free(parts[b]);
        free(parts);
    }
    if (lens) {
        for (int b = 0; b < 4; b++) free(lens[b]);
        free(lens);
    }
    free(mp); free(mpl); free(mo); free(mol);
    for (int i = 0; i < 5; i++) { cont_free(&bo[i]); cont_free(&bt[i]); }
    ol_free(&owned);
    entry_free(&ps2); entry_free(&tmpl);
    return result;
}
