/* PES6PORT -- que la malla del mod se mueva con la cara del juego (docs/49).
 *
 * La cara deformable de PSP no usa huesos ni morphs del GE: el juego mueve los vertices en RAM. Mientras
 * el GE oculta esa cara se anota la posicion de cada vertice (se reconoce por su UV); la primera vez
 * queda como reposo y cada vertice de la malla del mod se ata a los MORPH_K mas cercanos. Despues la
 * malla suma el desplazamiento de esos vertices (con un cuadro de retraso). */
#ifndef PES6_MORPH_H
#define PES6_MORPH_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#define MORPH_REFS  512
#define MORPH_SLOTS 32
#define MORPH_K     4
#define MORPH_NEAR  (120.0f / 32768.0f)   /* hasta aqui el vertice se mueve entero */
#define MORPH_FAR   (320.0f / 32768.0f)   /* desde aqui no se mueve */

typedef struct {
    const void *key;                     /* la malla */
    uint32_t n, nv;                      /* vertices del juego vistos; vertices atados */
    uint32_t uv[MORPH_REFS];
    float rest[MORPH_REFS][3], cur[MORPH_REFS][3];
    uint16_t *ref;                       /* nv * MORPH_K */
    float *w;
} pes6_morph;

static inline pes6_morph *pes6_morph_get(const void *key) {
    static pes6_morph *slot[MORPH_SLOTS];
    for (int i = 0; i < MORPH_SLOTS; i++) {
        if (!slot[i]) {
            slot[i] = (pes6_morph *)calloc(1, sizeof **slot);
            if (slot[i]) slot[i]->key = key;
            return slot[i];
        }
        if (slot[i]->key == key) return slot[i];
    }
    return NULL;
}

/* Un vertice de la cara del juego tal como se iba a dibujar. */
static inline void pes6_morph_seen(pes6_morph *m, uint32_t uv, float x, float y, float z) {
    uint32_t i = 0;
    while (i < m->n && m->uv[i] != uv) i++;
    if (i == m->n) {
        if (m->n == MORPH_REFS || m->ref) return;   /* ya atada: no entran vertices nuevos */
        m->uv[i] = uv;
        m->rest[i][0] = x; m->rest[i][1] = y; m->rest[i][2] = z;
        m->n++;
    }
    m->cur[i][0] = x; m->cur[i][1] = y; m->cur[i][2] = z;
}

/* Ata los nv vertices de la malla (xyz, ya en el espacio del modelo del juego) al reposo. */
static inline void pes6_morph_bind(pes6_morph *m, const float *xyz, uint32_t nv) {
    if (m->ref || m->n < MORPH_K) return;
    m->ref = (uint16_t *)malloc((size_t)nv * MORPH_K * sizeof *m->ref);
    m->w = (float *)malloc((size_t)nv * MORPH_K * sizeof *m->w);
    if (!m->ref || !m->w) { free(m->ref); free(m->w); m->ref = NULL; m->w = NULL; return; }
    m->nv = nv;
    for (uint32_t v = 0; v < nv; v++) {
        const float *p = xyz + v * 3;
        float best[MORPH_K];
        uint16_t id[MORPH_K];
        for (int k = 0; k < MORPH_K; k++) { best[k] = 1e30f; id[k] = 0; }
        for (uint32_t i = 0; i < m->n; i++) {
            const float dx = p[0] - m->rest[i][0], dy = p[1] - m->rest[i][1], dz = p[2] - m->rest[i][2];
            const float d = dx * dx + dy * dy + dz * dz;
            int k = MORPH_K;
            while (k > 0 && d < best[k - 1]) k--;
            for (int j = MORPH_K - 1; j > k; j--) { best[j] = best[j - 1]; id[j] = id[j - 1]; }
            if (k < MORPH_K) { best[k] = d; id[k] = (uint16_t)i; }
        }
        float sum = 0.0f, *w = m->w + v * MORPH_K;
        for (int k = 0; k < MORPH_K; k++) {
            const float d = sqrtf(best[k]) + 1.0f / 32768.0f;
            w[k] = 1.0f / (d * d);
            sum += w[k];
            m->ref[v * MORPH_K + k] = id[k];
        }
        float fade = (MORPH_FAR - sqrtf(best[0])) / (MORPH_FAR - MORPH_NEAR);
        fade = fade < 0.0f ? 0.0f : fade > 1.0f ? 1.0f : fade;
        for (int k = 0; k < MORPH_K; k++) w[k] *= fade / sum;
    }
}

/* Suma a p el desplazamiento del vertice v. */
static inline void pes6_morph_apply(const pes6_morph *m, uint32_t v, float *p) {
    if (!m->ref || v >= m->nv) return;
    for (int k = 0; k < MORPH_K; k++) {
        const uint32_t i = m->ref[v * MORPH_K + k];
        const float w = m->w[v * MORPH_K + k];
        for (int a = 0; a < 3; a++) p[a] += w * (m->cur[i][a] - m->rest[i][a]);
    }
}

/* Tras dibujar: lo que no se vuelva a ver queda en reposo. */
static inline void pes6_morph_reset(pes6_morph *m) {
    for (uint32_t i = 0; i < m->n; i++)
        for (int a = 0; a < 3; a++) m->cur[i][a] = m->rest[i][a];
}

#endif
