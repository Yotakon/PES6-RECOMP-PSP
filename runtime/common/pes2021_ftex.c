/* PES6PORT — FTEX de PES 2019/2020/2021 (DXT1/DXT5/BC7) y retoques de color de cara.
 *
 * La cabecera FTEX (0x40 B): u32 en 0x08 = (ancho<<16)|formato, u32 en 0x0C = alto (16 bits).
 * Formatos: 2 = DXT1/BC1, 4 = DXT5/BC3 (bloques zlib de 16 KiB, mip base al final),
 * 11 = BC7 (un flujo zlib por mip o cadena troceada de PES 2020; mip base al final).
 * BC1/BC3/BC7 se decodifican con bcdec (dominio publico, third_party/bcdec/bcdec.h). */
#include "pes2021_ftex.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define BCDEC_STATIC
#define BCDEC_IMPLEMENTATION
#include "../../third_party/bcdec/bcdec.h"

void p21_image_free(p21_image *im) {
    if (!im) return;
    free(im->rgba);
    im->rgba = NULL; im->w = im->h = 0;
}

static void seterr(char *err, size_t n, const char *s) {
    if (err && n) snprintf(err, n, "%s", s && *s ? s : "error");
}

/* ---- flujos zlib del FTEX ------------------------------------------------------------- */
typedef struct { uint8_t *p; size_t n; } p21_flow;

static int flows_push(p21_flow **v, int *n, int *cap, uint8_t *p, size_t len) {
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 8;
        p21_flow *q = (p21_flow *)realloc(*v, (size_t)nc * sizeof *q);
        if (!q) return 0;
        *v = q; *cap = nc;
    }
    (*v)[*n].p = p; (*v)[*n].n = len; (*n)++;
    return 1;
}

static void flows_free(p21_flow *v, int n) {
    for (int i = 0; i < n; i++) free(v[i].p);
    free(v);
}

/* Busca flujos zlib completos desde 0x40 (como flujos_zlib de ftex_png.py). */
static int ftex_flows(const uint8_t *d, size_t len, p21_flow **out, int *nout, char *err, size_t errlen) {
    p21_flow *v = NULL; int n = 0, cap = 0;
    size_t i = 0x40;
    while (i + 2 < len) {
        if (d[i] == 0x78 && (d[i + 1] == 0x9C || d[i + 1] == 0xDA || d[i + 1] == 0x01)) {
            z_stream z; memset(&z, 0, sizeof z);
            if (inflateInit(&z) == Z_OK) {
                size_t chunk = 65536, total = 0;
                uint8_t *buf = (uint8_t *)malloc(chunk);
                int ok = 0;
                if (!buf) { inflateEnd(&z); flows_free(v, n); seterr(err, errlen, "sin memoria"); return 0; }
                z.next_in = (Bytef *)(d + i); z.avail_in = (uInt)(len - i);
                for (;;) {
                    if (total == chunk) {
                        chunk *= 2;
                        uint8_t *q = (uint8_t *)realloc(buf, chunk);
                        if (!q) break;
                        buf = q;
                    }
                    z.next_out = buf + total; z.avail_out = (uInt)(chunk - total);
                    int rc = inflate(&z, Z_NO_FLUSH);
                    total += (chunk - total) - z.avail_out;
                    if (rc == Z_STREAM_END) { ok = 1; break; }
                    if (rc != Z_OK && rc != Z_BUF_ERROR) break;
                    if (rc == Z_BUF_ERROR && z.avail_in == 0) break;
                }
                size_t consumed = (len - i) - z.avail_in;
                inflateEnd(&z);
                if (ok && consumed > 0) {
                    if (!flows_push(&v, &n, &cap, buf, total)) { free(buf); flows_free(v, n); seterr(err, errlen, "sin memoria"); return 0; }
                    i += consumed;
                    continue;
                }
                free(buf);
            }
        }
        i++;
    }
    *out = v; *nout = n;
    return 1;
}

/* ---- decodificadores ---------------------------------------------------------------- */
static int decode_blocks(const uint8_t *dat, size_t nbytes, int w, int h, int bc7, int bc3, p21_image *im) {
    const int bw = (w + 3) / 4, bh = (h + 3) / 4;
    const size_t bsz = (bc7 || bc3) ? 16 : 8;
    const size_t need = (size_t)bw * (size_t)bh * bsz;
    if (nbytes < need) return 0;
    uint8_t *rgba = (uint8_t *)malloc((size_t)w * h * 4);
    if (!rgba) return 0;
    const uint8_t *src = dat;
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++) {
            uint8_t out[4 * 4 * 4];
            if (bc7) bcdec_bc7(src, out, 4 * 4);
            else if (bc3) bcdec_bc3(src, out, 4 * 4);
            else bcdec_bc1(src, out, 4 * 4);
            src += bsz;
            for (int y = 0; y < 4; y++) {
                int yy = by * 4 + y;
                if (yy >= h) continue;
                for (int x = 0; x < 4; x++) {
                    int xx = bx * 4 + x;
                    if (xx >= w) continue;
                    memcpy(rgba + ((size_t)yy * w + xx) * 4, out + (y * 4 + x) * 4, 4);
                }
            }
        }
    im->w = w; im->h = h; im->rgba = rgba;
    return 1;
}

int p21_ftex_load_mem(const uint8_t *d, size_t len, p21_image *im, int *bc7_troceado,
                      char *err, size_t errlen) {
    memset(im, 0, sizeof *im);
    if (bc7_troceado) *bc7_troceado = 0;
    if (len < 0x40 || memcmp(d, "FTEX", 4)) { seterr(err, errlen, "no es FTEX"); return -1; }
    const uint32_t wf = d[8] | (uint32_t)d[9] << 8 | (uint32_t)d[10] << 16 | (uint32_t)d[11] << 24;
    const uint32_t hh = d[12] | (uint32_t)d[13] << 8 | (uint32_t)d[14] << 16 | (uint32_t)d[15] << 24;
    const int w = (int)(wf >> 16), h = (int)(hh & 0xFFFF), fmt = (int)(wf & 0xFFFF);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) { seterr(err, errlen, "FTEX de tamano invalido"); return -1; }
    p21_flow *fl = NULL; int nf = 0;
    if (!ftex_flows(d, len, &fl, &nf, err, errlen)) return -1;
    int rc = -1;
    if (fmt == 2) {                          /* DXT1: mip base = ultimo tramo */
        size_t total = 0;
        for (int i = 0; i < nf; i++) total += fl[i].n;
        uint8_t *raw = (uint8_t *)malloc(total);
        size_t at = 0;
        for (int i = 0; i < nf; i++) { memcpy(raw + at, fl[i].p, fl[i].n); at += fl[i].n; }
        size_t base = (size_t)((w + 3) / 4) * ((h + 3) / 4) * 8;
        if (raw && total >= base && decode_blocks(raw + total - base, base, w, h, 0, 0, im)) rc = 0;
        else seterr(err, errlen, "DXT1 incompleto");
        free(raw);
    } else if (fmt == 4) {                   /* DXT5: bloques zlib de 16384 B */
        int nb = 0;
        for (int i = 0; i < nf; i++) if (fl[i].n == 16384) nb++;
        size_t base_bytes = (size_t)((w + 3) / 4) * ((h + 3) / 4) * 16;
        if (base_bytes % 16384 == 0) {
            int need = (int)(base_bytes / 16384);
            if (nb >= need && need > 0) {
                uint8_t *raw = (uint8_t *)malloc(base_bytes);
                int k = nb - need, at = 0;
                for (int i = 0; i < nf; i++) if (fl[i].n == 16384) {
                    if (k-- > 0) continue;
                    memcpy(raw + (size_t)at * 16384, fl[i].p, 16384); at++;
                }
                if (raw && decode_blocks(raw, base_bytes, w, h, 0, 1, im)) rc = 0;
                else seterr(err, errlen, "DXT5 invalido");
                free(raw);
            } else seterr(err, errlen, "faltan bloques DXT5");
        } else {
            /* cadena de mips cuadrada: tamano base = bloques totales menos mips menores */
            int base = 0;
            for (int cand = 1; cand <= 8192; cand *= 4) {
                int t = cand + cand / 4 + cand / 16 + cand / 64;
                if (t == nb) { base = cand; break; }
            }
            if (base > 0) {
                int k = nb - base, at = 0;
                uint8_t *raw = (uint8_t *)malloc((size_t)base * 16384);
                for (int i = 0; i < nf; i++) if (fl[i].n == 16384) {
                    if (k-- > 0) continue;
                    if (at < base) memcpy(raw + (size_t)at * 16384, fl[i].p, 16384);
                    at++;
                }
                int side = (int)lroundf(sqrtf((float)base)) * 128;
                if (raw && decode_blocks(raw, (size_t)base * 16384, side, side, 0, 1, im)) rc = 0;
                else seterr(err, errlen, "DXT5 invalido");
                free(raw);
            } else seterr(err, errlen, "bloques DXT5 inesperados");
        }
    } else if (fmt == 11) {                  /* BC7 */
        const size_t esperado = (size_t)w * h;
        const uint8_t *block = NULL; size_t blen = 0;
        uint8_t *raw = NULL;
        int ex = 0;
        for (int i = 0; i < nf; i++) if (fl[i].n == esperado) { block = fl[i].p; blen = fl[i].n; ex = 1; break; }
        if (ex) {
            if (bc7_troceado) *bc7_troceado = 0;
        } else {
            if (bc7_troceado) *bc7_troceado = 1;
            size_t total = 0;
            for (int i = 0; i < nf; i++) total += fl[i].n;
            raw = (uint8_t *)malloc(total);
            size_t at = 0;
            for (int i = 0; i < nf; i++) { memcpy(raw + at, fl[i].p, fl[i].n); at += fl[i].n; }
            size_t cadena[64]; int nc = 0;
            int cw = w, ch = h;
            cadena[nc++] = (size_t)cw * ch;
            while (cw > 4 || ch > 4) {
                cw = cw / 2 > 4 ? cw / 2 : 4;
                ch = ch / 2 > 4 ? ch / 2 : 4;
                cadena[nc++] = (size_t)cw * ch;
            }
            int niveles = -1; size_t sum = 0;
            for (int nv = 1; nv <= nc; nv++) {
                sum += cadena[nv - 1];
                if (sum == total) { niveles = nv; break; }
                if (sum > total) break;
            }
            if (niveles < 1) seterr(err, errlen, "no encuentro el flujo BC7 del mip 0");
            else {
                block = raw + (total - esperado);
                blen = esperado;
            }
        }
        if (block && blen == esperado && decode_blocks(block, blen, w, h, 1, 0, im)) rc = 0;
        else if (!*err) seterr(err, errlen, "BC7 invalido");
        free(raw);
    } else seterr(err, errlen, "formato FTEX no soportado");
    flows_free(fl, nf);
    return rc;
}

int p21_ftex_load_file(const char *path, p21_image *im, int *bc7_troceado, char *err, size_t errlen) {
    memset(im, 0, sizeof *im);
    FILE *f = fopen(path, "rb");
    if (!f) { if (err && errlen) snprintf(err, errlen, "no puedo abrir %s", path); return -1; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 64 * 1024 * 1024) { fclose(f); seterr(err, errlen, "FTEX demasiado grande"); return -1; }
    uint8_t *d = (uint8_t *)malloc((size_t)sz);
    if (!d || fread(d, 1, (size_t)sz, f) != (size_t)sz) { free(d); fclose(f); seterr(err, errlen, "lectura FTEX"); return -1; }
    fclose(f);
    int rc = p21_ftex_load_mem(d, (size_t)sz, im, bc7_troceado, err, errlen);
    free(d);
    return rc;
}

/* ---- Lanczos (solo para texturas > 1024) --------------------------------------------- */
static double lanczos(double x, double a) {
    if (x < 0) x = -x;
    if (x < 1e-8) return 1.0;
    if (x >= a) return 0.0;
    const double pi = 3.14159265358979323846;
    return a * sin(pi * x) * sin(pi * x / a) / (pi * pi * x * x);
}

static uint8_t *resize_lanczos(const uint8_t *src, int sw, int sh, int dw, int dh) {
    uint8_t *tmp = (uint8_t *)malloc((size_t)dw * sh * 4);
    uint8_t *dst = (uint8_t *)malloc((size_t)dw * dh * 4);
    if (!tmp || !dst) { free(tmp); free(dst); return NULL; }
    const double a = 3.0, sx = (double)sw / dw, sy = (double)sh / dh;
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < dw; x++) {
            double cx = (x + 0.5) * sx - 0.5, sum[4] = {0,0,0,0}, wsum = 0;
            const double fsx = sx > 1.0 ? sx : 1.0;
            int lo = (int)floor(cx - a * fsx), hi = (int)ceil(cx + a * fsx);
            for (int k = lo; k <= hi; k++) {
                int xx = k < 0 ? 0 : k >= sw ? sw - 1 : k;
                double w = lanczos((k - cx) / fsx, a);
                wsum += w;
                for (int c = 0; c < 4; c++) sum[c] += w * src[((size_t)y * sw + xx) * 4 + c];
            }
            for (int c = 0; c < 4; c++) {
                double v = wsum ? sum[c] / wsum : 0;
                tmp[((size_t)y * dw + x) * 4 + c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5);
            }
        }
    for (int y = 0; y < dh; y++) {
        double cy = (y + 0.5) * sy - 0.5;
        const double fsy = sy > 1.0 ? sy : 1.0;
        int lo = (int)floor(cy - a * fsy), hi = (int)ceil(cy + a * fsy);
        for (int x = 0; x < dw; x++) {
            double sum[4] = {0,0,0,0}, wsum = 0;
            for (int k = lo; k <= hi; k++) {
                int yy = k < 0 ? 0 : k >= sh ? sh - 1 : k;
                double w = lanczos((k - cy) / fsy, a);
                wsum += w;
                for (int c = 0; c < 4; c++) sum[c] += w * tmp[((size_t)yy * dw + x) * 4 + c];
            }
            for (int c = 0; c < 4; c++) {
                double v = wsum ? sum[c] / wsum : 0;
                dst[((size_t)y * dw + x) * 4 + c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5);
            }
        }
    }
    free(tmp);
    return dst;
}

int p21_image_limit(p21_image *im, int max_side) {
    int m = im->w > im->h ? im->w : im->h;
    if (m <= max_side) return 0;
    /* fmdl_cabeza.py: si max(size) > 1024 -> resize((1024, 1024), LANCZOS) */
    int nw = max_side, nh = max_side;
    uint8_t *nr = resize_lanczos(im->rgba, im->w, im->h, nw, nh);
    if (!nr) return -1;
    free(im->rgba);
    im->rgba = nr; im->w = nw; im->h = nh;
    return 0;
}

/* ---- coloriza_ojos (coloriza_ojos de fmdl_cabeza.py) -------------------------------- */
void p21_coloriza_ojos(p21_image *base, const p21_image *color) {
    if (!base || !base->rgba || !color || !color->rgba) return;
    const int w = base->w, h = base->h;
    p21_image col = { color->w, color->h, NULL };
    const p21_image *src = color;
    if (color->w != w || color->h != h) {
        uint8_t *r = resize_lanczos(color->rgba, color->w, color->h, w, h);
        if (!r) return;
        col.rgba = r; col.w = w; col.h = h; src = &col;
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            double dx = (x - (w - 1) * 0.5) / (w * 0.5);
            double dy = (y - (h - 1) * 0.5) / (h * 0.5);
            double r = sqrt(dx * dx + dy * dy);
            double al = (0.53 - r) / 0.08;
            if (al < 0) al = 0; else if (al > 1) al = 1;
            uint8_t *p = base->rgba + ((size_t)y * w + x) * 4;
            const uint8_t *q = src->rgba + ((size_t)y * w + x) * 4;
            for (int c = 0; c < 3; c++) {
                double v = p[c] * (1.0 - al) + q[c] * al;
                p[c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
        }
    free(col.rgba);
}

/* ---- tono de piel PES 6 (tono_piel.py) ------------------------------------------------ */
static const float TONOS_PIEL[4][3] = {
    { 192.0f, 137.0f, 120.0f },
    { 179.0f, 127.0f, 101.0f },
    { 131.0f,  91.0f,  66.0f },
    {  83.0f,  61.0f,  47.0f },
};

static inline float smooth01(float x, float a, float b) {
    float t = (x - a) / (b - a);
    if (t < 0) t = 0; else if (t > 1) t = 1;
    return t * t * (3.0f - 2.0f * t);
}

static void rgb_hsv(float r, float g, float b, float *h, float *s, float *v) {
    const float mx = fmaxf(fmaxf(r, g), b), mn = fminf(fminf(r, g), b), df = mx - mn;
    float hh = 0;
    if (df > 1e-6f) {
        if (mx == r) { hh = fmodf((g - b) / df, 6.0f); if (hh < 0) hh += 6.0f; }
        else if (mx == g) hh = (b - r) / df + 2.0f;
        else hh = (r - g) / df + 4.0f;
        hh /= 6.0f;
    }
    *h = hh; *s = mx > 0 ? df / (mx > 1e-6f ? mx : 1e-6f) : 0; *v = mx;
}

static int cmp_float(const void *a, const void *b) {
    const float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

int p21_aplica_tono_piel(p21_image *im, int tono) {
    if (!im || !im->rgba || tono < 0 || tono > 3) return -1;
    const size_t n = (size_t)im->w * im->h;
    float *hh = (float *)malloc(n * sizeof(float));
    float *ss = (float *)malloc(n * sizeof(float));
    float *vv = (float *)malloc(n * sizeof(float));
    float *ww = (float *)malloc(n * sizeof(float));
    if (!hh || !ss || !vv || !ww) { free(hh); free(ss); free(vv); free(ww); return -1; }
    size_t seeds = 0;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *p = im->rgba + i * 4;
        rgb_hsv(p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, &hh[i], &ss[i], &vv[i]);
        if (hh[i] > 0.025f && hh[i] < 0.095f && ss[i] > 0.15f && ss[i] < 0.75f &&
            vv[i] > 0.28f && vv[i] < 0.98f) seeds++;
    }
    const int wide = seeds < 64;
    size_t ns = 0;
    for (size_t i = 0; i < n; i++) {
        const int ok = wide ? (hh[i] > 0.015f && hh[i] < 0.11f && ss[i] > 0.08f &&
                               vv[i] > 0.18f && vv[i] < 0.99f)
                            : (hh[i] > 0.025f && hh[i] < 0.095f && ss[i] > 0.15f &&
                               ss[i] < 0.75f && vv[i] > 0.28f && vv[i] < 0.98f);
        if (ok) ns++;
    }
    if (!ns) { free(hh); free(ss); free(vv); free(ww); return -1; }
    float *sh = (float *)malloc(ns * sizeof(float));
    float *sg = (float *)malloc(ns * sizeof(float));
    float *sv = (float *)malloc(ns * sizeof(float));
    if (!sh || !sg || !sv) { free(sh); free(sg); free(sv); free(hh); free(ss); free(vv); free(ww); return -1; }
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        const int ok = wide ? (hh[i] > 0.015f && hh[i] < 0.11f && ss[i] > 0.08f &&
                               vv[i] > 0.18f && vv[i] < 0.99f)
                            : (hh[i] > 0.025f && hh[i] < 0.095f && ss[i] > 0.15f &&
                               ss[i] < 0.75f && vv[i] > 0.28f && vv[i] < 0.98f);
        if (ok) { sh[k] = hh[i]; sg[k] = ss[i]; sv[k] = vv[i]; k++; }
    }
    qsort(sh, ns, sizeof(float), cmp_float);
    qsort(sg, ns, sizeof(float), cmp_float);
    qsort(sv, ns, sizeof(float), cmp_float);
    const float h0 = sh[ns / 2], s0 = sg[ns / 2], v0 = sv[ns / 2];
    free(sh); free(sg); free(sv);
    for (size_t i = 0; i < n; i++) {
        float dh = fabsf(hh[i] - h0); if (dh > 0.5f) dh = 1.0f - dh;
        ww[i] = (1.0f - smooth01(dh, 0.014f, 0.032f)) *
                smooth01(vv[i], 0.30f * v0, 0.55f * v0) *
                smooth01(ss[i], 0.25f * s0, 0.55f * s0);
    }
    double hist[3][256]; memset(hist, 0, sizeof hist);
    double wsum[3] = {0, 0, 0};
    size_t nsel = 0;
    for (size_t i = 0; i < n; i++) {
        if (ww[i] <= 0.5f) continue;
        nsel++;
        for (int c = 0; c < 3; c++) {
            const int v = im->rgba[i * 4 + c];
            hist[c][v] += ww[i];
            wsum[c] += ww[i];
        }
    }
    if (nsel < 16) { free(hh); free(ss); free(vv); free(ww); return -1; }
    float src[3];
    for (int c = 0; c < 3; c++) {
        double acc = 0;
        src[c] = 0;
        for (int v = 0; v < 256; v++) {
            if (hist[c][v] <= 0) continue;
            acc += hist[c][v];
            if (acc >= wsum[c] * 0.5) { src[c] = (float)v; break; }
        }
    }
    const float gain[3] = { TONOS_PIEL[tono][0] / src[0], TONOS_PIEL[tono][1] / src[1],
                            TONOS_PIEL[tono][2] / src[2] };
    for (size_t i = 0; i < n; i++) {
        const float w = ww[i];
        if (w <= 0.0f) continue;
        uint8_t *p = im->rgba + i * 4;
        for (int c = 0; c < 3; c++) {
            float q = p[c] * gain[c]; if (q > 255.0f) q = 255.0f;
            const float v = p[c] * (1.0f - w) + q * w;
            const int iv = (int)lrintf(v);
            p[c] = (uint8_t)(iv < 0 ? 0 : iv > 255 ? 255 : iv);
        }
    }
    free(hh); free(ss); free(vv); free(ww);
    return 0;
}

void p21_image_putalpha255(p21_image *im) {
    if (!im || !im->rgba) return;
    const size_t n = (size_t)im->w * im->h;
    for (size_t i = 0; i < n; i++) im->rgba[i * 4 + 3] = 255;
}
