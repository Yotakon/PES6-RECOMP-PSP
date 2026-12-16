/* PES6PORT — conversor de caras y pelos de PES 6 PC a P6M1 (la misma logica que tools/cara/pc_face.py).
 *
 * El .bin: 32 bytes y zlib; dentro, partes. La 0 es la malla de mas detalle (vertices de 32 bytes:
 * posicion, normal, UV; indices en tiras) con los 15 gestos detras de los vertices; la imagen lleva
 * la firma 94 72 85 29. Unidades: las de la PSP entre 16. */
#include "pcface.h"
#include "png.h"

#include <dirent.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#define UNIT 16.0f
#define MORPHS 15

static uint32_t r32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t r16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }

/* Los gestos de boca (0-6 y 14) van al 50 % de los de PC: es la apertura que se eligio viendolo en el
 * juego (con Falcao, 45 unidades en lo mas abierto). Los parpados y las cejas, enteros. */
#define BOCA 0.5f
#define LABIO_ARRIBA 372
#define LABIO_ABAJO  441
#define MANDIBULA    1

typedef struct {
    uint32_t nv, nt, part[3];
    float *v;                       /* nv * 8: posicion, normal, uv (unidades de PC) */
    uint32_t *idx;                  /* nt * 3 */
    float *morph;                   /* MORPHS * nv * 3, o NULL */
    uint32_t *tex; int tw, th;
} pcmodel;

static void pc_free(pcmodel *m) { free(m->v); free(m->idx); free(m->morph); free(m->tex); memset(m, 0, sizeof *m); }

static uint8_t *unpack(const char *path, size_t *out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t head[32], *in = NULL, *z = NULL;
    if (fread(head, 1, 32, f) != 32) goto end;
    const uint32_t comp = r32(head + 4), orig = r32(head + 8);
    if (comp < 8 || comp > 0x400000 || orig < 64 || orig > 0x400000) goto end;
    in = malloc(comp); z = malloc(orig);
    uLongf got = orig;
    if (!in || !z || fread(in, 1, comp, f) != comp || uncompress(z, &got, in, comp) != Z_OK) { free(z); z = NULL; goto end; }
    *out = got;
end:
    free(in);
    fclose(f);
    return z;
}

/* la imagen: paleta de 256 (con el orden de PS2) e indices; el alfa va a 0x80 */
static int image(const uint8_t *t, size_t size, pcmodel *m) {
    if (size < 0x18) return 0;
    const uint32_t px = r16(t + 0x10), pa = r16(t + 0x12), w = r16(t + 0x14), h = r16(t + 0x16);
    if (!w || !h || w > 512 || h > 512 || (size_t)pa + 1024 > size || (size_t)px + (size_t)w * h > size) return 0;
    uint32_t pal[256];
    for (int i = 0; i < 256; i++) {
        const uint8_t *c = t + pa + 4 * ((i & ~0x18) | (i & 8) << 1 | (i & 16) >> 1);
        const uint32_t a = c[3] * 2u > 255u ? 255u : c[3] * 2u;
        pal[i] = c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | a << 24;
    }
    m->tex = malloc((size_t)w * h * 4);
    if (!m->tex) return 0;
    for (size_t i = 0; i < (size_t)w * h; i++) m->tex[i] = pal[t[px + i]];
    m->tw = (int)w; m->th = (int)h;
    return 1;
}

static int pc_load(const char *path, pcmodel *m) {
    memset(m, 0, sizeof *m);
    size_t zn = 0;
    uint8_t *z = unpack(path, &zn);
    uint16_t *ix = NULL;
    int ok = 0;
    if (!z) return 0;
    const uint32_t n = r32(z);
    if (n < 2 || n > 16 || 8 + 4 * (size_t)n > zn) goto end;
    const uint32_t o0 = r32(z + 8), o1 = r32(z + 12);
    if (o0 >= o1 || o1 > zn || o1 - o0 < 0x40) goto end;
    const uint8_t *p = z + o0;
    const size_t len = o1 - o0;
    const uint32_t vb = r32(p + 0x10), ib = r32(p + 0x14), tabla = r32(p + 0x18);
    if (vb > len - 16 || ib > len - 2) goto end;
    const uint32_t nv = r16(p + vb + 8), stride = r16(p + vb + 10), k = r16(p + ib);
    if (nv < 3 || nv > 8000 || stride < 32 || stride > 64 || k < 3 || (size_t)ib + 2 + 2 * (size_t)k > len ||
        (size_t)vb + 16 + (size_t)nv * stride > len) goto end;

    /* la textura: la primera parte con la firma */
    for (uint32_t i = 1; i < n && !m->tex; i++) {
        const uint32_t o = r32(z + 8 + 4 * i);
        if (o < zn && zn - o > 4 && !memcmp(z + o, "\x94\x72\x85\x29", 4)) image(z + o, zn - o, m);
    }
    if (!m->tex) goto end;

    m->nv = nv;
    m->v = malloc((size_t)nv * 8 * sizeof(float));
    m->idx = malloc((size_t)k * 3 * sizeof(uint32_t));
    ix = malloc((size_t)k * sizeof *ix);
    if (!m->v || !m->idx || !ix) goto end;
    for (uint32_t i = 0; i < nv; i++) memcpy(m->v + 8 * (size_t)i, p + vb + 16 + (size_t)i * stride, 32);
    for (uint32_t i = 0; i < k; i++) ix[i] = (uint16_t)r16(p + ib + 2 + 2 * (size_t)i);

    /* Grupos de vertices: 07 <m> + 4 u16 (total_tlist, vert_start, total_verts, total_f). La
     * segunda byte no siempre es 05 y el bloque puede contener falsos 07 05 en otros datos; se
     * elige el marcador que cumple sum(total_tlist) == k y sum(total_verts) == nv. Un falso
     * positivo hacia que nl != 4 y la cara entera se dibujara con el atlas (sin las texturas del
     * juego para ojos, boca y orejas). */
    uint32_t largo[8], nl = 0;
    {
        size_t hdr_end = r32(p + 4);
        if (hdr_end > len || hdr_end > vb || tabla >= hdr_end) hdr_end = vb;
        uint8_t tried[256] = { 0 };
        for (size_t pos = tabla; pos + 10 <= hdr_end && !nl; pos++) {
            const uint8_t m = p[pos + 1];
            if (p[pos] != 0x07 || !m || tried[m]) continue;
            tried[m] = 1;
            uint32_t tmp_l[8], n = 0, sum_tl = 0, sum_tv = 0;
            for (size_t q = tabla; q + 10 <= hdr_end && n < 8; q++) {
                if (p[q] != 0x07 || p[q + 1] != m) continue;
                const uint32_t tl = r16(p + q + 2), vsr = r16(p + q + 4), tv = r16(p + q + 6);
                if (tl && tl <= k && tv && vsr + tv <= nv) {
                    tmp_l[n++] = tl; sum_tl += tl; sum_tv += tv;
                    q += 9;
                }
            }
            if (n && sum_tl == k && sum_tv == nv) { memcpy(largo, tmp_l, n * sizeof *largo); nl = n; }
        }
    }
    if (!nl) { nl = 1; largo[0] = k; }

    /* 15 gestos detras de los vertices */
    const size_t base = (size_t)vb + 16 + (size_t)nv * stride;
    if (base + 4 + 12 * MORPHS <= len && r32(p + base) == MORPHS) {
        m->morph = calloc((size_t)MORPHS * nv * 3, sizeof(float));
        if (!m->morph) goto end;
        for (int t = 0; t < MORPHS; t++) {
            const uint8_t *h = p + base + 4 + 12 * t;
            const uint32_t g = r16(h), num = r16(h + 2), iv = r32(h + 4), dv = r32(h + 8);
            if (g >= MORPHS || base + iv + 2 * (size_t)num > len || base + dv + 12 * (size_t)num > len) goto end;
            for (uint32_t j = 0; j < num; j++) {
                const uint32_t v = r16(p + base + iv + 2 * j);
                if (v < nv) memcpy(m->morph + ((size_t)g * nv + v) * 3, p + base + dv + 12 * (size_t)j, 12);
            }
        }
    }

    /* triangulos por tira, y el orden de la malla: cabeza, ojos, parpados con orejas, boca */
    uint32_t first[8], count[8], nt = 0, *tmp = malloc((size_t)k * 3 * sizeof *tmp);
    if (!tmp) goto end;
    for (uint32_t s = 0, at = 0; s < nl; at += largo[s], s++) {
        first[s] = nt;
        for (uint32_t i = 0; i + 2 < largo[s]; i++) {
            const uint32_t a = ix[at + i], b = ix[at + i + 1], c = ix[at + i + 2];
            if (a == b || b == c || a == c || a >= nv || b >= nv || c >= nv) continue;
            tmp[3 * nt] = i & 1 ? b : a; tmp[3 * nt + 1] = i & 1 ? a : b; tmp[3 * nt + 2] = c;
            nt++;
        }
        count[s] = nt - first[s];
    }
    m->nt = nt;
    if (nl == 4) {
        static const int orden[4] = { 3, 0, 2, 1 };      /* cabeza, ojos, parpados, boca */
        uint32_t w = 0;
        for (int s = 0; s < 4; s++) {
            memcpy(m->idx + 3 * (size_t)w, tmp + 3 * (size_t)first[orden[s]], (size_t)count[orden[s]] * 12);
            w += count[orden[s]];
        }
        m->part[0] = count[0]; m->part[1] = count[2]; m->part[2] = count[1];
        /* los dientes: las cuatro UV que la textura de la PSP tiene en otro sitio */
        static const float D[4][4] = { { .7856f, .884f, .6328125f, .671875f }, { .8336f, .884f, .71875f, .671875f },
                                       { .7872f, .9592f, .64453125f, .828125f }, { .8376f, .9592f, .71484375f, .828125f } };
        uint8_t *hecho = m->morph ? calloc(nv, 1) : NULL;          /* solo caras */
        for (uint32_t i = 3 * first[1]; hecho && i < 3 * (first[1] + count[1]); i++) {
            const uint32_t v = tmp[i];
            if (hecho[v]) continue;
            hecho[v] = 1;
            float *uv = m->v + 8 * (size_t)v + 6;
            const float u0 = uv[0], v0 = uv[1];
            for (int d = 0; d < 4; d++)
                if (fabsf(u0 - D[d][0]) <= 1.5f / 256 && fabsf(v0 - D[d][1]) <= 1.5f / 256) { uv[0] = D[d][2]; uv[1] = D[d][3]; }
        }
        free(hecho);
    } else {
        memcpy(m->idx, tmp, (size_t)nt * 12);
    }
    free(tmp);

    if (m->morph) {
        /* La boca cerrada en reposo, con el gesto de la mandibula (514 y 511 vertices: los indices
         * de los labios son los mismos; el tope 514 anterior saltaba los ajustes en Adebayor). */
        if (nv > LABIO_ABAJO) {
            const float *d = m->morph + (size_t)MANDIBULA * nv * 3;
            const float hueco = m->v[8 * LABIO_ABAJO + 1] - m->v[8 * LABIO_ARRIBA + 1];
            const float abre = d[3 * LABIO_ABAJO + 1] - d[3 * LABIO_ARRIBA + 1];
            if (hueco > 0 && hueco < 200.0f && abre > 0)
                for (uint32_t v = 0; v < nv; v++)
                    for (int a = 0; a < 3; a++) m->v[8 * (size_t)v + a] -= d[3 * (size_t)v + a] * (hueco / abre);
        }
        for (int g = 0; g < MORPHS; g++) {
            if (g > 6 && g != 14) continue;
            float *q = m->morph + (size_t)g * nv * 3;
            for (size_t i = 0; i < (size_t)nv * 3; i++) q[i] *= BOCA;
        }
    }
    ok = m->nt > 0;
end:
    free(ix);
    free(z);
    if (!ok) pc_free(m);
    return ok;
}

static int w32(FILE *f, uint32_t v) { return fwrite(&v, 4, 1, f) == 1; }

static int write_mesh(const char *stem, const pcmodel *m) {
    char path[960];
    snprintf(path, sizeof path, "%s.mesh", stem);
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fwrite("P6M1", 1, 4, f); w32(f, 1); w32(f, m->nv); w32(f, m->nt);
    for (uint32_t i = 0; i < m->nv; i++) {
        const float *s = m->v + 8 * (size_t)i;
        float n = sqrtf(s[3] * s[3] + s[4] * s[4] + s[5] * s[5]);
        if (n < 1e-9f) n = 1e-9f;
        const float o[8] = { s[0] * UNIT, s[1] * UNIT, s[2] * UNIT, s[6], s[7], s[3] / n, s[4] / n, s[5] / n };
        fwrite(o, 4, 8, f);
    }
    fwrite(m->idx, 12, m->nt, f);
    if (ferror(f) | fclose(f)) return 0;

    snprintf(path, sizeof path, "%s.morf", stem);
    if (!m->morph) { remove(path); return 1; }
    f = fopen(path, "wb");
    if (!f) return 0;
    fwrite("P6MF", 1, 4, f); w32(f, 1); w32(f, m->nv); w32(f, MORPHS);
    for (int g = 0; g < MORPHS; g++) {
        const float *q = m->morph + (size_t)g * m->nv * 3;
        uint32_t n = 0;
        for (uint32_t v = 0; v < m->nv; v++) n += q[3 * v] != 0 || q[3 * v + 1] != 0 || q[3 * v + 2] != 0;
        w32(f, n);
        for (uint32_t v = 0; v < m->nv; v++) {
            if (q[3 * v] == 0 && q[3 * v + 1] == 0 && q[3 * v + 2] == 0) continue;
            const float d[3] = { q[3 * v] * UNIT, q[3 * v + 1] * UNIT, q[3 * v + 2] * UNIT };
            w32(f, v); fwrite(d, 4, 3, f);
        }
    }
    if (m->part[0] + m->part[1] + m->part[2]) {
        w32(f, 0); fwrite("PART", 1, 4, f); fwrite(m->part, 4, 3, f);
    }
    return !(ferror(f) | fclose(f));
}

/* el atlas ampliado (hasta 512), con filtro bilineal: el .bin no trae mas detalle */
static int write_png(const char *stem, const pcmodel *m) {
    int k = 512 / (m->tw > m->th ? m->tw : m->th);
    if (k > 4) k = 4;
    if (k < 1) k = 1;
    const int w = m->tw * k, h = m->th * k;
    uint32_t *px = malloc((size_t)w * h * 4);
    if (!px) return 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float sx = (x + 0.5f) / k - 0.5f, sy = (y + 0.5f) / k - 0.5f;
            if (sx < 0) sx = 0;
            if (sy < 0) sy = 0;
            const int x0 = (int)sx, y0 = (int)sy;
            const int x1 = x0 + 1 < m->tw ? x0 + 1 : x0, y1 = y0 + 1 < m->th ? y0 + 1 : y0;
            const float fx = sx - x0, fy = sy - y0;
            uint32_t out = 0;
            for (int c = 0; c < 32; c += 8) {
                const float a = (m->tex[y0 * m->tw + x0] >> c & 255) * (1 - fx) + (m->tex[y0 * m->tw + x1] >> c & 255) * fx;
                const float b = (m->tex[y1 * m->tw + x0] >> c & 255) * (1 - fx) + (m->tex[y1 * m->tw + x1] >> c & 255) * fx;
                out |= (uint32_t)(a * (1 - fy) + b * fy + 0.5f) << c;
            }
            px[y * w + x] = out;
        }
    char path[960];
    snprintf(path, sizeof path, "%s.png", stem);
    const int rc = pes6_png_save(path, px, w, h);
    free(px);
    return rc == 0;
}

/* map.txt: "x.bin" -> "x.mesh" para los convertidos */
static void fix_map(const char *dir) {
    char path[700], tmp[720];
    snprintf(path, sizeof path, "%s/map.txt", dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *in = fopen(path, "rb");
    if (!in) return;
    FILE *out = fopen(tmp, "wb");
    if (!out) { fclose(in); return; }
    char line[600];
    int changed = 0;
    while (fgets(line, sizeof line, in)) {
        char *dot = NULL;
        for (char *c = line; *c; c++) if (!strncasecmp(c, ".bin", 4)) dot = c;
        if (dot && line[0] != '#' && line[0] != ';') {
            char *q = strchr(line, '"');
            char *start = q && q < dot ? q + 1 : strchr(line, ',');
            if (start && !(q && q < dot)) start++;
            if (start && start < dot) {
                while (*start == ' ') start++;
                char name[512], full[1300];
                snprintf(name, sizeof name, "%.*s", (int)(dot - start), start);
                for (char *c = name; *c; c++) if (*c == '\\') *c = '/';
                snprintf(full, sizeof full, "%s/%s.mesh", dir, name);
                FILE *t = fopen(full, "rb");
                if (t) {
                    fclose(t);
                    fprintf(out, "%.*s.mesh%s", (int)(dot - line), line, dot + 4);
                    changed = 1;
                    continue;
                }
            }
        }
        fputs(line, out);
    }
    fclose(in);
    if (fclose(out) == 0 && changed) rename(tmp, path);
    else remove(tmp);
}

static int convert_dir(const char *dir, int depth, int *failed) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    int done = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char path[900];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        const size_t n = strlen(e->d_name);
        if (n <= 4 || strcasecmp(e->d_name + n - 4, ".bin")) {
            if (depth < 2) done += convert_dir(path, depth + 1, failed);   /* subcarpetas de Kitserver */
            continue;
        }
        pcmodel m;
        if (!pc_load(path, &m)) { (*failed)++; fprintf(stderr, "[pcface] %s: no es un .bin de PC\n", path); continue; }
        path[strlen(path) - 4] = 0;
        if (write_png(path, &m) && write_mesh(path, &m)) {
            done++;
            fprintf(stderr, "[pcface] %s: %u vertices, %u triangulos%s\n", path, m.nv, m.nt, m.morph ? ", con gestos" : "");
        } else {
            (*failed)++;
            fprintf(stderr, "[pcface] %s: no se pudo escribir\n", path);
        }
        pc_free(&m);
    }
    closedir(d);
    fix_map(dir);
    return done;
}

int pes6_pcface_convert(const char *mods, int *failed) {
    int bad = 0, done = 0;
    char dir[700];
    static const char *const SUB[2] = { "faces", "hair" };
    for (int s = 0; s < 2; s++) {
        snprintf(dir, sizeof dir, "%s/%s", mods, SUB[s]);
        done += convert_dir(dir, 0, &bad);
    }
    DIR *top = opendir(mods);
    if (top) {
        struct dirent *e;
        while ((e = readdir(top)) != NULL) {
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "faces") || !strcmp(e->d_name, "hair")) continue;
            for (int s = 0; s < 2; s++) {
                snprintf(dir, sizeof dir, "%s/%s/%s", mods, e->d_name, SUB[s]);
                done += convert_dir(dir, 0, &bad);
            }
        }
        closedir(top);
    }
    if (failed) *failed = bad;
    return done;
}

int pes6_pcface_convert_bin(const char *in_bin, const char *out_stem) {
    pcmodel m;
    if (!pc_load(in_bin, &m)) return -1;
    const int ok = write_png(out_stem, &m) && write_mesh(out_stem, &m);
    if (ok) fprintf(stderr, "[pcface] %s -> %s.mesh\n", in_bin, out_stem);
    pc_free(&m);
    return ok ? 1 : -1;
}
