#include "inner.h"
#include "confdir.h"
#include "inner_shade.h"
#include <math.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define PLAYERS 8192
static uint8_t g_has[PLAYERS / 8];
static int g_count;
static char g_path[800];

static int valid(int p) { return p > 0 && p < PLAYERS; }
int pes6_inner_get(int p) { return valid(p) && (g_has[p >> 3] >> (p & 7) & 1); }
int pes6_inner_any(void) { return g_count > 0; }

static void mark(int p, int on) {
    if (!valid(p) || pes6_inner_get(p) == !!on) return;
    g_has[p >> 3] ^= (uint8_t)(1 << (p & 7));
    g_count += on ? 1 : -1;
}

void pes6_inner_init(const char *dir) {
    memset(g_has, 0, sizeof g_has);
    g_count = 0;
    pes6_config_move_old(dir, "inner.txt", "inner.txt");
    pes6_config_path(g_path, sizeof g_path, dir, "inner.txt");
    FILE *f = fopen(g_path, "r");
    if (!f) return;
    int p;
    while (fscanf(f, "%d", &p) == 1) mark(p, 1);
    fclose(f);
}

int pes6_inner_set(int player, int on) {
    if (!valid(player)) return -1;
    mark(player, on);
    char tmp[816];
    snprintf(tmp, sizeof tmp, "%s.tmp", g_path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    for (int p = 1; p < PLAYERS; p++)
        if (pes6_inner_get(p)) fprintf(f, "%d\n", p);
    if (fclose(f)) return -1;
    return rename(tmp, g_path);
}

uint64_t pes6_inner_split(uint64_t *bits) {
    const uint64_t arm = (1ull << 3) | (1ull << 31), wrist = (1ull << 34) | (1ull << 35);
    uint64_t in = 0;
    if (*bits & arm) in |= 1ull << 54;
    if (*bits & wrist) in |= 1ull << 55;
    const int cuff = (*bits & wrist) != 0;
    *bits &= ~(arm | wrist);
    if (cuff) *bits |= 1ull << INNER_WRIST_SKIN;
    return in;
}

static uint32_t bin(uint32_t c) { return (c >> 4 & 0xF) | (c >> 8 & 0xF0) | (c >> 12 & 0xF00); }

uint32_t pes6_inner_dominant(const uint32_t *texel, uint32_t n) {
    static uint16_t hist[4096];
    uint32_t best = 0, top = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t b = bin(texel[i]);
        if (++hist[b] > top) { top = hist[b]; best = b; }
    }
    uint32_t r = 0, g = 0, bl = 0, k = 0;
    for (uint32_t i = 0; i < n; i++)
        if (bin(texel[i]) == best) { r += texel[i] & 255; g += texel[i] >> 8 & 255; bl += texel[i] >> 16 & 255; k++; }
    for (uint32_t i = 0; i < n; i++) hist[bin(texel[i])] = 0;
    return k ? 0xFF000000u | bl / k << 16 | g / k << 8 | r / k : 0;
}

/* ---- corte del puno y UV de las arrugas (docs/87) ---- */
#define KNOTS 7
typedef struct { float lo, hi, mean[3], cy[KNOTS], cz[KNOTS]; } arm_frame;

/* Eje del brazo (x, el otro brazo se refleja) y centro de la seccion en KNOTS puntos. */
static int arm_axis(const p6m_model *m, const uint8_t *use, arm_frame *f) {
    float sum[3] = {0};
    uint32_t n = 0;
    f->lo = 1e9f; f->hi = -1e9f;
    for (uint32_t v = 0; v < m->nv; v++) {
        if (!use[v]) continue;
        const float x = fabsf(m->pos[3 * v]);
        sum[0] += x; sum[1] += m->pos[3 * v + 1]; sum[2] += m->pos[3 * v + 2];
        if (x < f->lo) f->lo = x;
        if (x > f->hi) f->hi = x;
        n++;
    }
    if (!n || f->hi - f->lo < 1.0f) return 0;
    for (int k = 0; k < 3; k++) f->mean[k] = sum[k] / (float)n;
    for (int k = 0; k < KNOTS; k++) {
        float mn[2] = {1e9f, 1e9f}, mx[2] = {-1e9f, -1e9f};
        for (uint32_t v = 0; v < m->nv; v++) {
            const float t = (fabsf(m->pos[3 * v]) - f->lo) / (f->hi - f->lo);
            if (!use[v] || fabsf(t - (float)k / (KNOTS - 1)) >= 0.11f) continue;
            for (int j = 0; j < 2; j++) {
                const float q = m->pos[3 * v + 1 + j] - f->mean[1 + j];
                if (q < mn[j]) mn[j] = q;
                if (q > mx[j]) mx[j] = q;
            }
        }
        const int any = mn[0] <= mx[0];
        f->cy[k] = f->mean[1] + (any ? (mn[0] + mx[0]) / 2 : 0);
        f->cz[k] = f->mean[2] + (any ? (mn[1] + mx[1]) / 2 : 0);
    }
    return 1;
}

static void arm_uv(const arm_frame *f, const float *p, float *u, float *v) {
    float t = (fabsf(p[0]) - f->lo) / (f->hi - f->lo);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    int k = (int)(t * (KNOTS - 1));
    if (k > KNOTS - 2) k = KNOTS - 2;
    const float s = t * (KNOTS - 1) - (float)k;
    const float cy = f->cy[k] + s * (f->cy[k + 1] - f->cy[k]), cz = f->cz[k] + s * (f->cz[k + 1] - f->cz[k]);
    *u = atan2f(cy - p[1], p[2] - cz) / 6.2831853f + 0.5f;
    *v = t;
}

/* Vertices y triangulos que se agregan al modelo. */
typedef struct { p6m_model *m; uint32_t nv, cap, ni, icap; int ok; } builder;

static int grow(void *array, size_t n, size_t size) {
    void **p = array, *q = realloc(*p, n * size);
    if (!q) return 0;
    *p = q;
    return 1;
}

/* Vertice nuevo entre a y b (s de 0 a 1), con su peso repartido en los 4 huesos que mas pesan. */
static uint32_t mix(builder *b, uint32_t a, uint32_t c, float s) {
    p6m_model *m = b->m;
    if (b->nv == b->cap) {
        const uint32_t cap = b->cap * 2;
        if (!(grow(&m->pos, cap, 3 * sizeof(float)) && grow(&m->nrm, cap, 3 * sizeof(float)) &&
              grow(&m->uv, cap, 2 * sizeof(float)) && grow(&m->rgba, cap, 4) &&
              grow(&m->joints, cap, 4) && grow(&m->weights, cap, 4))) { b->ok = 0; return a; }
        b->cap = cap;
    }
    const uint32_t v = b->nv++;
    for (int k = 0; k < 3; k++) {
        m->pos[3 * v + k] = m->pos[3 * a + k] + s * (m->pos[3 * c + k] - m->pos[3 * a + k]);
        m->nrm[3 * v + k] = m->nrm[3 * a + k] + s * (m->nrm[3 * c + k] - m->nrm[3 * a + k]);
    }
    for (int k = 0; k < 2; k++) m->uv[2 * v + k] = m->uv[2 * a + k] + s * (m->uv[2 * c + k] - m->uv[2 * a + k]);
    for (int k = 0; k < 4; k++)
        m->rgba[4 * v + k] = (uint8_t)(m->rgba[4 * a + k] + s * (float)(m->rgba[4 * c + k] - m->rgba[4 * a + k]) + 0.5f);
    uint8_t bone[8];
    float w[8];
    int n = 0;
    for (int e = 0; e < 2; e++)
        for (int k = 0; k < 4; k++) {
            const uint32_t src = e ? c : a;
            const float q = (float)m->weights[4 * src + k] * (e ? s : 1.0f - s);
            if (q <= 0) continue;
            int j = 0;
            while (j < n && bone[j] != m->joints[4 * src + k]) j++;
            if (j == n) { bone[n] = m->joints[4 * src + k]; w[n++] = 0; }
            w[j] += q;
        }
    float total = 0;
    int pick[4], np = 0;
    for (; np < 4 && np < n; np++) {
        int best = -1;
        for (int j = 0; j < n; j++) {
            int used = 0;
            for (int i = 0; i < np; i++) used |= pick[i] == j;
            if (!used && (best < 0 || w[j] > w[best])) best = j;
        }
        pick[np] = best;
        total += w[best];
    }
    int left = 128;
    for (int k = 0; k < 4; k++) { m->joints[4 * v + k] = 0; m->weights[4 * v + k] = 0; }
    for (int k = np - 1; k >= 0; k--) {
        const int q = k ? (int)(w[pick[k]] * 128.0f / total) : left;
        m->joints[4 * v + k] = bone[pick[k]];
        m->weights[4 * v + k] = (uint8_t)q;
        left -= q;
    }
    return v;
}

static void push(builder *b, uint32_t a, uint32_t c, uint32_t d) {
    if (b->ni + 3 > b->icap) {
        const uint32_t cap = b->icap * 2;
        if (!grow(&b->m->idx, cap, sizeof *b->m->idx)) { b->ok = 0; return; }
        b->icap = cap;
    }
    b->m->idx[b->ni++] = a; b->m->idx[b->ni++] = c; b->m->idx[b->ni++] = d;
}

/* Triangulos de la seccion del lado del hombro (hand = 0) o de la mano (hand = 1) del plano del puno. */
static void clip(builder *b, const p6m_section *sec, int hand) {
    for (uint32_t t = 0; t + 2 < sec->index_count; t += 3) {
        uint32_t tri[3], poly[4];
        int n = 0;
        memcpy(tri, b->m->idx + sec->first_index + t, sizeof tri);
        for (int k = 0; k < 3; k++) {
            const uint32_t i = tri[k], j = tri[(k + 1) % 3];
            const float xi = fabsf(b->m->pos[3 * i]), xj = fabsf(b->m->pos[3 * j]);
            const int in = hand ? xi >= INNER_CUFF : xi <= INNER_CUFF;
            const int next = hand ? xj >= INNER_CUFF : xj <= INNER_CUFF;
            if (in) poly[n++] = i;
            if (in != next && xi != INNER_CUFF && xj != INNER_CUFF)
                poly[n++] = mix(b, i, j, (INNER_CUFF - xi) / (xj - xi));
        }
        for (int k = 1; k + 1 < n; k++) push(b, poly[0], poly[k], poly[k + 1]);
    }
}

int pes6_inner_prepare(p6m_model *m) {
    if (!m->pos || !m->nrm || !m->uv || !m->rgba || !m->joints || !m->weights) return 0;
    uint32_t ni = 0;
    int inner = 0, wrist = 0;
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p6m_section *sec = &m->sec[s];
        if ((uint64_t)sec->first_index + sec->index_count > (uint64_t)m->nt * 3) return 0;
        if (sec->first_index + sec->index_count > ni) ni = sec->first_index + sec->index_count;
        if (sec->node != 0x65) continue;
        if (sec->cat == 54 || sec->cat == 55) inner = 1;
        if (sec->cat == 34 || sec->cat == 35) wrist++;
        if (sec->cat == INNER_WRIST_SKIN) return 0;   /* ya preparado */
    }
    if (!inner) return 0;
    uint8_t *use = calloc(m->nv, 1);
    if (!use) return 0;
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p6m_section *sec = &m->sec[s];
        if (sec->node == 0x65 && (sec->cat == 3 || sec->cat == 31 || sec->cat == 34 || sec->cat == 35))
            for (uint32_t i = 0; i < sec->index_count; i++)
                if (m->idx[sec->first_index + i] < m->nv) use[m->idx[sec->first_index + i]] = 1;
    }
    arm_frame f;
    const int ok = arm_axis(m, use, &f);
    free(use);
    p6m_section *sec = ok ? realloc(m->sec, (m->nsec + (size_t)wrist + 1) * sizeof *sec) : NULL;
    if (!sec) return 0;
    m->sec = sec;
    builder b = { m, m->nv, m->nv, ni, (uint32_t)m->nt * 3, 1 };
    const uint32_t count = m->nsec;
    for (uint32_t s = 0; s < count && b.ok; s++) {
        const p6m_section src = m->sec[s];
        if (src.node != 0x65) continue;
        if (src.cat == 34 || src.cat == 35) {           /* piel entre el puno y la mano */
            p6m_section *o = &m->sec[m->nsec];
            const uint32_t first = b.ni;
            clip(&b, &src, 1);
            *o = src;
            o->cat = INNER_WRIST_SKIN; o->first_index = first; o->index_count = b.ni - first;
            if (o->index_count) m->nsec++;
        }
        if (src.cat != 54 && src.cat != 55) continue;
        const uint32_t first = b.ni;
        clip(&b, &src, 0);
        /* UV propias por triangulo: en la costura u pasa de 1 (la textura se repite) */
        for (uint32_t t = first; b.ok && t + 2 < b.ni; t += 3) {
            float u[3], v[3], lo = 1e9f, hi = -1e9f;
            for (int k = 0; k < 3; k++) {
                arm_uv(&f, m->pos + 3 * m->idx[t + k], &u[k], &v[k]);
                if (u[k] < lo) lo = u[k];
                if (u[k] > hi) hi = u[k];
            }
            for (int k = 0; k < 3; k++) {
                const uint32_t nv = mix(&b, m->idx[t + k], m->idx[t + k], 0);
                m->uv[2 * nv] = u[k] + (hi - lo > 0.5f && u[k] < 0.5f ? 1.0f : 0.0f);
                m->uv[2 * nv + 1] = v[k];
                m->idx[t + k] = nv;
            }
        }
        m->sec[s].first_index = first;
        m->sec[s].index_count = b.ni - first;
    }
    m->nv = b.nv;
    m->nt = b.ni / 3;
    return b.ok;
}

void pes6_inner_texture(uint32_t color, uint32_t *out) {
    for (int i = 0; i < INNER_TW * INNER_TH; i++) {
        const uint32_t s = inner_shade[i];          /* 160 = sin cambio */
        uint32_t c = 0xFF000000u;
        for (int k = 0; k < 24; k += 8) {
            const uint32_t q = (color >> k & 255) * s / 160;
            c |= (q > 255 ? 255 : q) << k;
        }
        out[i] = c;
    }
}
