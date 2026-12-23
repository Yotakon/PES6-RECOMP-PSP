#include "adx.h"

#include <math.h>
#include <string.h>

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

int adx_open(adx_stream *s, FILE *f, uint32_t offset, uint32_t size) {
    uint8_t h[32];
    memset(s, 0, sizeof *s);
    if (!f || size < 0x20) return -1;
    if (fseek(f, (long)offset, SEEK_SET) || fread(h, 1, sizeof h, f) != sizeof h) return -1;
    if (h[0] != 0x80 || h[1] != 0) return -1;
    const uint32_t data = be16(h + 2) + 4u;               /* pasada la marca "(c)CRI" */
    const int enc = h[4], blk = h[5], bits = h[6], ch = h[7];
    const uint32_t sr = be32(h + 8), total = be32(h + 12), hp = be16(h + 16);
    if (enc != 3 || blk != 18 || bits != 4 || ch < 1 || ch > 2 || !sr || !total || data >= size) return -1;
    /* coeficientes de predicción como los calcula el PS2 (FUN_00159EC8): en float y truncando hacia cero */
    const float x = 1.4142135f - cosf(((float)hp * 6.283185f) / (float)sr);
    const float z = (x - sqrtf((x + 0.41421354f) * (x - 0.41421354f))) / 0.41421354f;
    s->f = f;
    s->next = offset + data;
    s->end = offset + size;
    s->rate = sr;
    s->total = total;
    s->ch = ch;
    s->c1 = (int16_t)(int)((z + z) * 4096.0f);
    s->c2 = (int16_t)(int)(-z * z * 4096.0f);
    return 0;
}

/* Descodifica el siguiente bloque (32 muestras por canal) en s->pcm. 0 si ya no hay más. */
static int next_block(adx_stream *s) {
    const uint32_t need = 18u * (uint32_t)s->ch;
    if (s->done || s->produced >= s->total) return 0;
    if (s->buf_i + need > s->buf_n) {                      /* rellenar el búfer */
        uint32_t left = s->end > s->next ? s->end - s->next : 0;
        if (left < need) { s->done = 1; return 0; }
        uint32_t want = left < ADX_READ_BUF ? left : ADX_READ_BUF;
        want -= want % need;
        if (fseek(s->f, (long)s->next, SEEK_SET) || fread(s->buf, 1, want, s->f) != want) { s->done = 1; return 0; }
        s->next += want;
        s->buf_n = want;
        s->buf_i = 0;
    }
    int32_t acc[32];
    memset(acc, 0, sizeof acc);
    for (int c = 0; c < s->ch; c++) {                      /* clips estéreo: mezcla a mono */
        const uint8_t *b = s->buf + s->buf_i + (uint32_t)c * 18u;
        const int head = be16(b);
        if (head & 0x8000) { s->done = 1; return 0; }      /* marca de fin */
        const int scale = (head & 0x1FFF) + 1;             /* FUN_0015AA80 (los clips no van cifrados: clave 0) */
        for (int k = 0; k < 32; k++) {
            int nib = (b[2 + k / 2] >> (k & 1 ? 0 : 4)) & 15;
            if (nib & 8) nib -= 16;
            int v = nib * scale + ((s->c1 * s->h1[c] + s->c2 * s->h2[c]) >> 12);
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            s->h2[c] = s->h1[c];
            s->h1[c] = v;
            acc[k] += v;
        }
    }
    s->buf_i += need;
    for (int k = 0; k < 32; k++) s->pcm[k] = (int16_t)(acc[k] / s->ch);
    s->pcm_n = 32;
    s->pcm_i = 0;
    return 1;
}

int adx_read(adx_stream *s, int16_t *out, int n) {
    int got = 0;
    while (got < n) {
        if (s->pcm_i >= s->pcm_n && !next_block(s)) break;
        int take = s->pcm_n - s->pcm_i;
        if (take > n - got) take = n - got;
        if (s->produced + (uint32_t)take > s->total) take = (int)(s->total - s->produced);
        if (take <= 0) break;
        memcpy(out + got, s->pcm + s->pcm_i, (size_t)take * sizeof(int16_t));
        s->pcm_i += take;
        s->produced += (uint32_t)take;
        got += take;
    }
    return got;
}
