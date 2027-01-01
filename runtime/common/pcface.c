/* PES6PORT — conversor de caras y pelos de PES 6 PC a P6M (la misma logica que tools/cara/pc_face.py).
 *
 * El .bin: 32 bytes y zlib; dentro, partes. La 0 es la malla de mas detalle (vertices de 32 bytes:
 * posicion, normal, UV; indices en tiras) con los 15 gestos detras de los vertices; la imagen lleva
 * la firma 94 72 85 29. Unidades: las de la PSP entre 16. Salida: un unico .p6m con GEOM, MATL,
 * TEX embebida (atlas 512) y MORPH (15 gestos + part[3]); ya no se escriben P6M1/P6MF/PNG. */
#include "pcface.h"
#include "p6m.h"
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

/* Opciones de compatibilidad PES 6 PC/P6M1: por defecto activas; se pueden apagar desde env.txt
 * (PES6_PCFACE_PART3=0, PES6_PCFACE_PELO_P6M1=0, PES6_PCFACE_FUSION=0) para dejar el P6M normal. */
unsigned pes6_pcface_opciones(void) {
    static unsigned opciones;
    static int leido;
    if (!leido) {
        unsigned o = PES6_PCFACE_PART3 | PES6_PCFACE_HAIR_P6M1 | PES6_PCFACE_MAP_MERGE;
        const char *e;
        if ((e = getenv("PES6_PCFACE_PART3")) && e[0] == '0') o &= ~PES6_PCFACE_PART3;
        if ((e = getenv("PES6_PCFACE_PELO_P6M1")) && e[0] == '0') o &= ~PES6_PCFACE_HAIR_P6M1;
        if ((e = getenv("PES6_PCFACE_FUSION")) && e[0] == '0') o &= ~PES6_PCFACE_MAP_MERGE;
        opciones = o;
        leido = 1;
    }
    return opciones;
}

static uint32_t r32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t r16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }

/* Los gestos de boca (0-6 y 14) van al 50 % de los de PC: es la apertura que se eligio viendolo en el
 * juego (con Falcao, 45 unidades en lo mas abierto). Los parpados y las cejas, enteros. */
#define BOCA 0.5f
/* Par de labios (arriba, abajo): depende de la numeracion de cada malla (511/513/514/515 vertices). */
static const uint16_t LABIOS[][2] = { { 372, 441 }, { 335, 359 }, { 415, 443 }, { 419, 310 },
                                      { 370, 457 }, { 372, 450 }, { 370, 423 }, { 370, 449 } };
#define MANDIBULA    1

typedef struct {
    uint32_t nv, nt, part[3];
    float *v;                       /* nv * 8: posicion, normal, uv (unidades de PC) */
    uint32_t *idx;                  /* nt * 3 */
    float *morph;                   /* MORPHS * nv * 3, o NULL */
    uint32_t *tex; int tw, th;
} pcmodel;

static void pc_free(pcmodel *m) { free(m->v); free(m->idx); free(m->morph); free(m->tex); memset(m, 0, sizeof *m); }

/* Hay .bin de mods con los tamanos de la cabecera mal (comprimido u original, de mas o de menos) o
 * con el final del zlib cortado: se descomprime lo que haya en el archivo y los limites de pc_load
 * deciden si la malla y la textura estan enteras. No se rellena nada. */
static uint8_t *unpack(const char *path, size_t *out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    const size_t cap = 0x400000;
    uint8_t *in = malloc(cap), *z = malloc(cap);
    size_t n = in ? fread(in, 1, cap, f) : 0, got = 0;
    fclose(f);
    z_stream s = { 0 };
    if (z && n > 40 && inflateInit(&s) == Z_OK) {
        s.next_in = in + 32; s.avail_in = (uInt)(n - 32);
        s.next_out = z; s.avail_out = (uInt)cap;
        const int r = inflate(&s, Z_FINISH);
        if (r == Z_STREAM_END || r == Z_BUF_ERROR) got = s.total_out;
        inflateEnd(&s);
    }
    free(in);
    if (got < 64) { free(z); return NULL; }
    *out = got;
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

/* un PNG con el mismo nombre que el .bin sustituye a su textura (como en Kitserver y en los
 * scripts de Blender); las UV son las del .bin. */
static void png_override(const char *bin, pcmodel *m) {
    char p[900];
    const size_t n = strlen(bin);
    if (n < 4 || n >= sizeof p) return;
    memcpy(p, bin, n + 1);
    memcpy(p + n - 4, ".png", 4);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    fclose(f);
    pes6_img img = { 0, 0, NULL };
    img.px = pes6_png_load(p, &img.w, &img.h);
    if (!img.px) return;
    if (img.w > 512 || img.h > 512) {                   /* tope de textura del runtime */
        const int big = img.w > img.h ? img.w : img.h;
        pes6_img small = { 0, 0, NULL };
        if (!pes6_img_resize(&img, &small, img.w * 512 / big, img.h * 512 / big)) { free(img.px); return; }
        free(img.px);
        img = small;
    }
    free(m->tex);
    m->tex = img.px; m->tw = img.w; m->th = img.h;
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
    const uint32_t nv = r16(p + vb + 8), stride = p[vb + 10], k = r16(p + ib);
    if (nv < 3 || nv > 8000 || stride < 32 || stride > 64 || k < 3 || (size_t)ib + 2 + 2 * (size_t)k > len ||
        (size_t)vb + 16 + (size_t)nv * stride > len) goto end;

    /* la textura: la primera parte con la firma */
    for (uint32_t i = 1; i < n && !m->tex; i++) {
        const uint32_t o = r32(z + 8 + 4 * i);
        if (o < zn && zn - o > 4 && !memcmp(z + o, "\x94\x72\x85\x29", 4)) image(z + o, zn - o, m);
    }
    png_override(path, m);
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
    uint32_t largo[8], tira_tv[8], tira_tf[8], nl = 0;
    {
        size_t hdr_end = r32(p + 4);
        if (hdr_end > len || hdr_end > vb || tabla >= hdr_end) hdr_end = vb;
        uint8_t tried[256] = { 0 };
        for (size_t pos = tabla; pos + 10 <= hdr_end && !nl; pos++) {
            const uint8_t m = p[pos + 1];
            if (p[pos] != 0x07 || !m || tried[m]) continue;
            tried[m] = 1;
            uint32_t tmp_l[8], tmp_v[8], tmp_f[8], n = 0, sum_tl = 0, sum_tv = 0;
            int dentro = 1;                 /* cada grupo usa solo vertices de su rango */
            for (size_t q = tabla; q + 10 <= hdr_end && n < 8; q++) {
                if (p[q] != 0x07 || p[q + 1] != m) continue;
                const uint32_t tl = r16(p + q + 2), vsr = r16(p + q + 4), tv = r16(p + q + 6), tf = r16(p + q + 8);
                if (tl && tl <= k && tv && vsr + tv <= nv) {
                    for (uint32_t i = sum_tl; i < sum_tl + tl && i < k; i++)
                        if (ix[i] < vsr || ix[i] >= vsr + tv) dentro = 0;
                    tmp_l[n] = tl; tmp_v[n] = tv; tmp_f[n] = tf; n++;
                    sum_tl += tl; sum_tv += tv;
                    q += 9;
                }
            }
            /* en muchos pelos los grupos comparten vertices: ahi las sumas de tv pasan de nv */
            if (n && sum_tl == k && (sum_tv == nv || dentro)) {
                memcpy(largo, tmp_l, n * sizeof *largo);
                memcpy(tira_tv, tmp_v, n * sizeof *tira_tv);
                memcpy(tira_tf, tmp_f, n * sizeof *tira_tf);
                nl = n;
            }
        }
    }
    if (!nl) { nl = 1; largo[0] = k; tira_tv[0] = nv; tira_tf[0] = (k > 2) ? k - 2 : 1; }

    /* 15 gestos detras de los vertices. El contador u32(base) viene corrupto en algunos .bin
     * del GDB (Cech, Scholes, Howard, GrayMichael, StubbsAlan: 0 o basura de float); las 15
     * cabeceras que empiezan en base+4 siguen siendo validas y se reconocen por si mismas. */
    const size_t base = (size_t)vb + 16 + (size_t)nv * stride;
    int hay_morph = base + 4 + 12 * MORPHS <= len && r32(p + base) == MORPHS;
    if (!hay_morph && base + 4 + 12 * MORPHS <= len) {
        uint32_t visto = 0;
        hay_morph = 1;
        for (int t = 0; t < MORPHS && hay_morph; t++) {
            const uint8_t *h = p + base + 4 + 12 * t;
            const uint32_t g = r16(h), num = r16(h + 2), iv = r32(h + 4), dv = r32(h + 8);
            if (g >= MORPHS || (visto & (1u << g)) ||
                base + iv + 2 * (size_t)num > len || base + dv + 12 * (size_t)num > len) hay_morph = 0;
            else visto |= 1u << g;
        }
        if (visto != (1u << MORPHS) - 1) hay_morph = 0;
    }
    if (hay_morph) {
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

    /* triangulos por tira, y el orden de la malla: cabeza, ojos, parpados con orejas, boca.
     * Las caras PC vienen en varios ordenes (y con la cabeza partida en dos tiras en las de
     * 511 vertices): cada tira se reconoce por su recuento de triangulos/vertices, no por su
     * posicion. El pelo no se reordena ni se trocea: sus tiras son arbitrarias. */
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
    {
        int ojos = -1, parpados = -1, boca = -1, cabezas[8], ncab = 0;
        if (m->morph) {                 /* las caras PC traen los 15 gestos; el pelo no */
            for (uint32_t s = 0; s < nl; s++) {
                const uint32_t tv = tira_tv[s], tf = tira_tf[s];
                if (tf > 60 || (tf >= 40 && tv < 90)) cabezas[ncab++] = (int)s;       /* cabeza (1 o 2 tiras) */
                else if (tf >= 30) parpados = (int)s;
                else if (tf >= 9) ojos = (int)s;
                else boca = (int)s;
            }
        }
        if (ojos >= 0 && parpados >= 0 && boca >= 0 && ncab > 0) {
            uint32_t w = 0;
            for (int k = 0; k < ncab; k++) {
                memcpy(m->idx + 3 * (size_t)w, tmp + 3 * (size_t)first[cabezas[k]], (size_t)count[cabezas[k]] * 12);
                w += count[cabezas[k]];
            }
            const int orden[3] = { ojos, parpados, boca };
            for (int k = 0; k < 3; k++) {
                memcpy(m->idx + 3 * (size_t)w, tmp + 3 * (size_t)first[orden[k]], (size_t)count[orden[k]] * 12);
                w += count[orden[k]];
            }
            m->part[0] = count[ojos]; m->part[1] = count[parpados]; m->part[2] = count[boca];
            /* los dientes: las cuatro UV que la textura de la PSP tiene en otro sitio */
            static const float D[4][4] = { { .7856f, .884f, .6328125f, .671875f }, { .8336f, .884f, .71875f, .671875f },
                                           { .7872f, .9592f, .64453125f, .828125f }, { .8376f, .9592f, .71484375f, .828125f } };
            uint8_t *hecho = calloc(nv, 1);
            for (uint32_t i = 3 * first[boca]; hecho && i < 3 * (first[boca] + count[boca]); i++) {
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
    }
    free(tmp);

    if (m->morph) {
        /* La boca cerrada en reposo, con el gesto de la mandibula (514 y 511 vertices: los indices
         * de los labios son los mismos; el tope 514 anterior saltaba los ajustes en Adebayor). */
        /* vale el par que el gesto de la mandibula mueve como labios (el de arriba sube, el de abajo
         * baja) y que estan en el mismo punto de ancho y fondo; si ninguno, queda la pose del .bin */
        const float *d = m->morph + (size_t)MANDIBULA * nv * 3;
        for (size_t i = 0; i < sizeof LABIOS / sizeof *LABIOS; i++) {
            const uint32_t u = LABIOS[i][0], l = LABIOS[i][1];
            if (u >= nv || l >= nv || d[3 * u + 1] >= -0.3f || d[3 * l + 1] <= 4.0f ||
                fabsf(m->v[8 * u] - m->v[8 * l]) >= 2.0f || fabsf(m->v[8 * u + 2] - m->v[8 * l + 2]) >= 1.5f)
                continue;
            const float hueco = m->v[8 * l + 1] - m->v[8 * u + 1], abre = d[3 * l + 1] - d[3 * u + 1];
            if (hueco > 0 && hueco < 200.0f)
                for (uint32_t v = 0; v < nv; v++)
                    for (int a = 0; a < 3; a++) m->v[8 * (size_t)v + a] -= d[3 * (size_t)v + a] * (hueco / abre);
            break;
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

/* el atlas ampliado (hasta 512), con filtro bilineal: el .bin no trae mas detalle */
static uint32_t *make_atlas(const pcmodel *m, int *w_out, int *h_out) {
    int k = 512 / (m->tw > m->th ? m->tw : m->th);
    if (k > 4) k = 4;
    if (k < 1) k = 1;
    const int w = m->tw * k, h = m->th * k;
    uint32_t *px = malloc((size_t)w * h * 4);
    if (!px) return NULL;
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
    *w_out = w; *h_out = h;
    return px;
}

/* Añade una pieza (cara o pelo) a la cabeza: vertices, indices, seccion, material y atlas. */
static int add_piece(p6m_model *M, const pcmodel *m, const char *mat_name, uint32_t node) {
    const uint32_t base = M->nv, first = M->nt * 3, k = M->nsec;
    for (uint32_t i = 0; i < m->nv; i++) {
        const float *s = m->v + 8 * (size_t)i;
        const uint32_t o = base + i;
        float n = sqrtf(s[3] * s[3] + s[4] * s[4] + s[5] * s[5]);
        if (n < 1e-9f) n = 1e-9f;
        M->pos[3*o] = s[0] * UNIT; M->pos[3*o+1] = s[1] * UNIT; M->pos[3*o+2] = s[2] * UNIT;
        M->uv[2*o] = s[6]; M->uv[2*o+1] = s[7];
        M->nrm[3*o] = s[3] / n; M->nrm[3*o+1] = s[4] / n; M->nrm[3*o+2] = s[5] / n;
        M->rgba[4*o] = M->rgba[4*o+1] = M->rgba[4*o+2] = M->rgba[4*o+3] = 255;
    }
    for (size_t i = 0; i < (size_t)m->nt * 3; i++) M->idx[first + i] = m->idx[i] + base;
    M->nv += m->nv; M->nt += m->nt;
    p6m_mat mat;
    p6m_mat_default(&mat);
    snprintf(mat.name, sizeof mat.name, "%s", mat_name);
    const unsigned op = pes6_pcface_opciones();
    if (node == 0x9002 && (op & PES6_PCFACE_HAIR_P6M1)) {
        mat.flags |= P6M_MATF_HAIR_P6M1;
        mat.blend = 1;                      /* pelo P6M1: dos pasadas en ge.c */
    }
    int aw = 0, ah = 0;
    uint32_t *atlas = make_atlas(m, &aw, &ah);
    if (!atlas) return 0;
    mat.tex = p6m_add_tex_rgba(M, (const uint8_t *)atlas, aw, ah);
    free(atlas);
    if (mat.tex < 0 || p6m_add_mat(M, &mat) < 0) return 0;
    M->sec[k].node = node; M->sec[k].mat = k;
    M->sec[k].first_index = first; M->sec[k].index_count = m->nt * 3;
    M->nsec = k + 1;
    return 1;
}

/* <stem>.p6m: la cara sola (hair == NULL y !is_hair), el pelo solo (is_hair) o la cabeza completa,
 * con materiales "cara" y "pelo" (la misma estructura que tools/cara/pc_face.py --pelo). */
static int write_p6m(const char *stem, const pcmodel *m, const pcmodel *hair, int is_hair) {
    p6m_model M;
    p6m_model_init(&M);
    const size_t nv = (size_t)m->nv + (hair ? hair->nv : 0), nt = (size_t)m->nt + (hair ? hair->nt : 0);
    M.pos = malloc(nv * 3 * sizeof(float));
    M.nrm = malloc(nv * 3 * sizeof(float));
    M.uv = malloc(nv * 2 * sizeof(float));
    M.rgba = malloc(nv * 4);
    M.joints = calloc(nv, 4);
    M.weights = calloc(nv, 4);
    M.idx = malloc(nt * 3 * sizeof(uint32_t));
    M.sec = calloc(2, sizeof(p6m_section));
    /* La cara sola (sin pelo en hair/map.txt o sin pelo legible) sigue siendo material "cara"
     * en la ranura 0x9001, igual que con pelo: asi el visor y el runtime la reconocen como cara. */
    const char *mname = is_hair ? "pelo" : "cara";
    const uint32_t mnode = is_hair ? 0x9002u : 0x9001u;
    if (!M.pos || !M.nrm || !M.uv || !M.rgba || !M.joints || !M.weights || !M.idx || !M.sec ||
        !add_piece(&M, m, mname, mnode) ||
        (hair && !add_piece(&M, hair, "pelo", 0x9002))) {
        p6m_model_free(&M); return 0;
    }
    if (m->morph) {                     /* los gestos son solo de la cara (sus vertices van primero) */
        if (pes6_pcface_opciones() & PES6_PCFACE_PART3) {
            M.part[0] = m->part[0]; M.part[1] = m->part[1]; M.part[2] = m->part[2];
        }
        M.morph = calloc(MORPHS, sizeof(p6m_morph_chan));
        if (M.morph) {
            for (int g = 0; g < MORPHS; g++) {
                const float *q = m->morph + (size_t)g * m->nv * 3;
                p6m_morph_chan *c = &M.morph[g];
                uint32_t cnt = 0;
                for (uint32_t v = 0; v < m->nv; v++)
                    cnt += q[3*v] != 0 || q[3*v+1] != 0 || q[3*v+2] != 0;
                snprintf(c->name, sizeof c->name, "gesture_%d", g);
                c->count = cnt; c->flags = P6M_MORPH_POS; c->weight = 0.0f;
                c->vidx = malloc((size_t)cnt * sizeof(uint32_t));
                c->dv = malloc((size_t)cnt * 3 * sizeof(float));
                if (cnt && (!c->vidx || !c->dv)) { p6m_model_free(&M); return 0; }
                uint32_t k = 0;
                for (uint32_t v = 0; v < m->nv && k < cnt; v++) {
                    if (q[3*v] == 0 && q[3*v+1] == 0 && q[3*v+2] == 0) continue;
                    c->vidx[k] = v;
                    c->dv[3*k] = q[3*v] * UNIT; c->dv[3*k+1] = q[3*v+1] * UNIT; c->dv[3*k+2] = q[3*v+2] * UNIT;
                    k++;
                }
                M.nmorph = (uint32_t)g + 1;
            }
        }
    }
    M.profile = hair ? P6M_PROFILE_FULL : P6M_PROFILE_SIMPLE;
    /* Marca de origen: mesh.c solo aplica el troceo part[3] (texturas del juego para ojos,
     * cuencas y boca) a las caras PES 6 PC convertidas por este conversor o por pc_face.py. */
    snprintf(M.source, sizeof M.source, "pcface:pes6pc:%s", stem);
    char path[960], err[160] = "";
    snprintf(path, sizeof path, "%s.p6m", stem);
    int rc = p6m_file_save(path, &M, err, sizeof err);
    if (rc != 0) fprintf(stderr, "[pcface] %s: %s\n", path, err);
    p6m_model_free(&M);
    return rc == 0;
}

/* map.txt: "x.bin" -> "x.p6m" para los convertidos */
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
                snprintf(full, sizeof full, "%s/%s.p6m", dir, name);
                FILE *t = fopen(full, "rb");
                if (t) {
                    fclose(t);
                    fprintf(out, "%.*s.p6m%s", (int)(dot - line), line, dot + 4);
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

static int convert_dir(const char *dir, int depth, int *failed, int is_hair) {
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
            if (depth < 2) done += convert_dir(path, depth + 1, failed, is_hair);   /* subcarpetas de Kitserver */
            continue;
        }
        pcmodel m;
        if (!pc_load(path, &m)) { (*failed)++; fprintf(stderr, "[pcface] %s: no es un .bin de PC\n", path); continue; }
        path[strlen(path) - 4] = 0;
        if (write_p6m(path, &m, NULL, is_hair)) {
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
        done += convert_dir(dir, 0, &bad, s == 1);
    }
    DIR *top = opendir(mods);
    if (top) {
        struct dirent *e;
        while ((e = readdir(top)) != NULL) {
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "faces") || !strcmp(e->d_name, "hair")) continue;
            for (int s = 0; s < 2; s++) {
                snprintf(dir, sizeof dir, "%s/%s/%s", mods, e->d_name, SUB[s]);
                done += convert_dir(dir, 0, &bad, s == 1);
            }
        }
        closedir(top);
    }
    if (failed) *failed = bad;
    return done;
}

static int ruta_en_hair(const char *p) {
    while (p && *p) {
        const char *s = p;
        while (*p && *p != '/' && *p != '\\') p++;
        const size_t n = (size_t)(p - s);
        if (n == 4 && !strncasecmp(s, "hair", 4)) return 1;
        while (*p == '/' || *p == '\\') p++;
    }
    return 0;
}

int pes6_pcface_convert_bin(const char *in_bin, const char *out_stem) {
    pcmodel m;
    if (!pc_load(in_bin, &m)) return -1;
    const int ok = write_p6m(out_stem, &m, NULL, ruta_en_hair(in_bin));
    if (ok) fprintf(stderr, "[pcface] %s -> %s.p6m\n", in_bin, out_stem);
    pc_free(&m);
    return ok ? 1 : -1;
}

int pes6_pcface_convert_head(const char *face_bin, const char *hair_bin, const char *out_stem) {
    pcmodel face, hair;
    if (!pc_load(face_bin, &face)) return -1;
    /* un pelo que falta o no se lee no descarta la cara */
    int bad_hair = 0;
    if (hair_bin && !pc_load(hair_bin, &hair)) {
        fprintf(stderr, "[pcface] pelo no leido: %s\n", hair_bin);
        hair_bin = NULL; bad_hair = 1;
    }
    const int ok = write_p6m(out_stem, &face, hair_bin ? &hair : NULL, 0);
    if (ok) fprintf(stderr, "[pcface] %s + %s -> %s.p6m\n", face_bin, hair_bin ? hair_bin : "(sin pelo)", out_stem);
    pc_free(&face);
    if (hair_bin) pc_free(&hair);
    return ok ? (bad_hair ? 2 : 1) : -1;
}
