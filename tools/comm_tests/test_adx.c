/* Prueba del decodificador ADX en flujo contra:
 *  - un decodificador de referencia de clip entero, escrito aparte, que debe dar exactamente las mismas muestras;
 *  - un codificador de prueba que sigue el estado del decodificador, cuya reconstrucción también
 *    debe coincidir bit a bit. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../runtime/common/comm/adx.h"
#include "host_support.h"

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v & 0xFFFF); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* ---- referencia: un decodificador ADX de clip entero, escrito aparte del de src/adx.c (otra estructura: canal a canal sobre el clip completo y
 * mezcla al final), con la definición del formato: predictor de segundo orden con coeficientes derivados del corte del filtro paso alto ---- */
static int16_t *ref_decode(const uint8_t *d, uint32_t size, uint32_t *frames) {
    const uint32_t start = be16(d + 2) + 4u, frame = d[5];
    const unsigned chans = d[7];
    const uint32_t rate = be32(d + 8), count = be32(d + 12), cutoff = be16(d + 16);
    const double a = M_SQRT2 - cos(2.0 * M_PI * (double)cutoff / (double)rate), b = M_SQRT2 - 1.0;
    const double c = (a - sqrt((a + b) * (a - b))) / b;
    const int k1 = (int)floor(c * 8192.0), k2 = (int)floor(-(c * c) * 4096.0);
    const uint32_t nblocks = (size - start) / (frame * chans);
    int32_t *chan = calloc((size_t)nblocks * 32u * chans + 1, sizeof *chan);
    uint32_t got = (uint32_t)-1;
    for (unsigned ch = 0; ch < chans; ch++) {
        int p1 = 0, p2 = 0;
        for (uint32_t blk = 0; blk < nblocks; blk++) {
            const uint8_t *f = d + start + ((size_t)blk * chans + ch) * frame;
            const unsigned sc = (unsigned)f[0] << 8 | f[1];
            if (sc & 0x8000u) { if (blk * 32u < got) got = blk * 32u; break; }
            for (unsigned i = 0; i < 32; i++) {
                const unsigned byte = f[2 + i / 2];
                int q = (int)((i % 2 == 0) ? byte >> 4 : byte & 15u);
                if (q >= 8) q -= 16;
                int v = q * (int)sc + ((k1 * p1 + k2 * p2) >> 12);
                v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
                p2 = p1; p1 = v;
                chan[((size_t)ch * nblocks + blk) * 32u + i] = v;
            }
        }
    }
    if (got > nblocks * 32u) got = nblocks * 32u;
    if (got > count) got = count;
    int16_t *pcm = calloc(count ? count : 1, sizeof *pcm);
    for (uint32_t n = 0; n < got; n++) {
        int32_t sum = 0;
        for (unsigned ch = 0; ch < chans; ch++) sum += chan[(size_t)ch * nblocks * 32u + n];
        pcm[n] = (int16_t)(sum / (int32_t)chans);
    }
    free(chan);
    *frames = got;
    return pcm;
}

/* ---- codificador de prueba: mismo predictor, cuantiza el residuo ---- */
static uint8_t *encode(const int16_t *pcm[2], int ch, uint32_t total, uint32_t sr, uint32_t hp, uint32_t *out_size, int16_t **recon) {
    const double x = sqrt(2.0) - cos(2.0 * M_PI * hp / sr), y = sqrt(2.0) - 1.0;
    const double z = (x - sqrt((x + y) * (x - y))) / y;
    const int c1 = (int)floor(z * 8192.0), c2 = (int)floor(-(z * z) * 4096.0);
    const uint32_t blocks = (total + 31) / 32, head = 0x20;
    uint8_t *d = calloc(1, head + (size_t)blocks * 18 * ch + 36);
    d[0] = 0x80; d[1] = 0; put16(d + 2, head - 4);
    d[4] = 3; d[5] = 18; d[6] = 4; d[7] = (uint8_t)ch;
    put32(d + 8, sr); put32(d + 12, total); put16(d + 16, hp);
    memcpy(d + head - 6, "(c)CRI", 6);
    int h1[2] = {0}, h2[2] = {0};
    *recon = calloc(blocks * 32, sizeof(int16_t));
    for (uint32_t b = 0; b < blocks; b++) {
        int32_t acc[32] = {0};
        for (int c = 0; c < ch; c++) {
            uint8_t *o = d + head + ((size_t)b * ch + c) * 18;
            int pred[32], maxr = 0, h1s = h1[c], h2s = h2[c];
            (void)pred;
            /* escala: el mayor residuo (con el predictor sobre la señal real) entre 7 */
            for (int k = 0; k < 32; k++) {
                const int idx = (int)(b * 32 + k);
                const int s = idx < (int)total ? pcm[c][idx] : 0;
                const int p = (c1 * h1s + c2 * h2s) >> 12;
                int r = abs(s - p);
                if (r > maxr) maxr = r;
                h2s = h1s; h1s = s;
            }
            int scale = maxr / 7 + 1;
            if (scale > 0x7FFF) scale = 0x7FFF;
            put16(o, (unsigned)scale);
            for (int k = 0; k < 32; k++) {
                const int idx = (int)(b * 32 + k);
                const int s = idx < (int)total ? pcm[c][idx] : 0;
                const int p = (c1 * h1[c] + c2 * h2[c]) >> 12;
                int q = (int)lround((double)(s - p) / scale);
                if (q > 7) q = 7;
                if (q < -8) q = -8;
                int v = q * scale + p;
                if (v > 32767) v = 32767;
                if (v < -32768) v = -32768;
                h2[c] = h1[c]; h1[c] = v;
                acc[k] += v;
                o[2 + k / 2] |= (uint8_t)((q & 15) << (k & 1 ? 0 : 4));
            }
        }
        for (int k = 0; k < 32; k++) (*recon)[b * 32 + k] = (int16_t)(acc[k] / ch);
    }
    *out_size = head + (uint32_t)blocks * 18 * ch;
    return d;
}

static int run_case(const char *name, int ch, uint32_t total, uint32_t sr, uint32_t pad_before) {
    int16_t *l = malloc(total * sizeof *l), *r = malloc(total * sizeof *r);
    for (uint32_t i = 0; i < total; i++) {
        l[i] = (int16_t)(12000 * sin(i * 0.05) + 4000 * sin(i * 0.31));
        r[i] = (int16_t)(9000 * sin(i * 0.07 + 1.0));
    }
    const int16_t *pcm[2] = { l, r };
    uint32_t size;
    int16_t *recon;
    uint8_t *d = encode(pcm, ch, total, sr, 500, &size, &recon);

    /* el clip va dentro de un "AFS" de mentira: relleno delante y detrás */
    FILE *f = tmpfile();
    uint8_t *pad = calloc(1, pad_before + 1);
    fwrite(pad, 1, pad_before, f);
    fwrite(d, 1, size, f);
    fwrite(pad, 1, 100, f);
    fflush(f);

    uint32_t ref_n;
    int16_t *ref = ref_decode(d, size, &ref_n);
    CHECK_EQ(ref_n, total);

    adx_stream s;
    CHECK_EQ(adx_open(&s, f, pad_before, size), 0);
    CHECK_EQ(s.rate, sr);
    CHECK_EQ(s.total, total);
    int16_t *got = calloc(total + 64, sizeof *got);
    uint32_t n = 0;
    for (int chunk = 1; n < total + 64; chunk = chunk % 777 + 1) {       /* trozos de tamaños raros */
        const int m = adx_read(&s, got + n, chunk);
        if (m <= 0) break;
        n += (uint32_t)m;
    }
    CHECK_EQ(n, total);
    int bad_ref = 0, bad_enc = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (got[i] != ref[i]) bad_ref++;
        if (got[i] != recon[i]) bad_enc++;
    }
    CHECK_EQ(bad_ref, 0);
    CHECK_EQ(bad_enc, 0);
    /* la reconstrucción se parece a la señal original (el codificador de prueba no es bueno, pero no es ruido) */
    double err = 0, sig = 0;
    for (uint32_t i = 0; i < n; i++) {
        const double o = ch == 1 ? l[i] : (l[i] + r[i]) / 2;
        err += (got[i] - o) * (got[i] - o);
        sig += o * o;
    }
    printf("  %-28s %6u muestras, %d canal(es): idéntico a la referencia, SNR %.1f dB\n", name, n, ch, 10 * log10(sig / (err + 1)));
    CHECK(10 * log10(sig / (err + 1)) > 15.0);
    fclose(f);
    free(l); free(r); free(d); free(recon); free(ref); free(got); free(pad);
    return 0;
}

static void test_invalid(void) {
    FILE *f = tmpfile();
    uint8_t junk[64] = { 0x80, 0, 0, 0x20 };      /* cabecera sin sentido: tipo de codificación 0 */
    fwrite(junk, 1, sizeof junk, f);
    fflush(f);
    adx_stream s;
    CHECK(adx_open(&s, f, 0, sizeof junk) != 0);
    CHECK(adx_open(&s, f, 0, 8) != 0);            /* demasiado pequeño */
    fclose(f);
}

int main(void) {
    printf("test_adx\n");
    run_case("mono corto (< un búfer)", 1, 1000, 24000, 0);
    run_case("mono largo (cruza búferes)", 1, 20000, 24000, 4096 + 7);
    run_case("estéreo largo", 2, 15000, 24000, 123);
    run_case("mono 22,05 kHz, longitud rara", 1, 9999, 22050, 5);
    test_invalid();
    printf(g_failures ? "FALLÓ (%d)\n" : "OK\n", g_failures);
    return g_failures != 0;
}
