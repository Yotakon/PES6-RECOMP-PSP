/* PES6PORT -- fisica de la camiseta y la pantaloneta (docs/86).
 *
 * Es la misma de la vista previa aprobada (pc_jugador_guantes), con sus mismos valores:
 * subdivision por punto medio, peso de tela segun la altura, muelle 1.7 Hz, amortiguacion 0.11,
 * alcance 14 cm, inercia 0.55, aire al correr, aleteo y gravedad (sin el viento de la previa). La tela no entra hacia
 * el cuerpo. Como en la vista previa, no hay colision con brazos ni piernas.
 * Los pesos de tela los definimos nosotros: el modelo no los trae.
 */
#include "p6mcloth.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define UNITS_PER_M 419.515f          /* escala de los cuerpos (docs/85) */
#define HZ          1.7f
#define ZETA        0.11f
#define RANGE_M     0.14f
#define INERTIA     0.55f
#define SUB_HZ      120.0f
#define SETTLE_STEPS 60
#define TELEPORT_M  1.0f
#define STILL_M 0.001f          /* 1 mm */
#define MAX_CATCHUP 6u                /* vblanks; mas es un corte: se reinicia */
#define PI          3.14159265358979f
/* Colision de la tela con la piel del cuerpo (tronco, brazos, piernas) por triangulos:
 * malla reducida a los vertices del nodo 0x65 y rejilla espacial en espacio de mundo. */
#define COL_CELL    32.0f
#define COL_GRID    4096u
#define COL_MARGIN  0.75f

struct p6mcloth {
    const p6m_model *m;
    uint64_t uid;                     /* distinto en cada p6mcloth_build */
    uint32_t nn, ne, nt, nshirt;      /* nodos, aristas, triangulos (los primeros, camiseta) */
    uint32_t *vert;                   /* vertice del modelo de cada nodo de tela */
    float *wt;                        /* 0 = sigue al cuerpo */
    uint32_t (*edge)[2], (*tri)[3];
    int32_t *of_vertex;               /* vertice del modelo -> nodo, o -1 */
    uint32_t ncv, nct;                /* vertices y triangulos de colision */
    uint32_t *cv;                     /* indice en el modelo de cada vertice de colision */
    uint32_t (*ct)[3];                /* triangulos sobre cv */
    int8_t *ct_sign;                  /* +1: cross(a,b,c) es normal exterior */
};

struct p6mcloth_state {
    float (*q)[3], (*qv)[3];          /* desplazamiento y velocidad respecto al cuerpo (mundo) */
    float (*t)[3], (*vel)[3], (*acc)[3], (*x)[3], (*n)[3], (*push)[3], (*old)[3];
    float *len, *cnt;
    float (*off)[3];                  /* desplazamiento en reposo, por nodo */
    float (*from)[3];                 /* posiciones del paso anterior (p6mcloth_prepare) */
    uint64_t vblank, seen;            /* ultimo paso simulado y ultima vez que se dibujo */
    double time;
    int live, moving;
    float (*cp)[3];                   /* posicion de mundo de los vertices de colision */
    int8_t *cws;                      /* signo del determinante de la piel: +1 o -1 */
    float (*tn)[3], *td;              /* normal exterior y plano de cada triangulo */
    float (*tlo)[3], (*thi)[3];       /* caja de cada triangulo (mundo) */
    int32_t *ghead;                   /* rejilla espacial (hash) de triangulos */
    int32_t *gtri, *gnext;
    uint32_t gn, gcap;
};

static int same_pos(const float *a, const float *b) {
    return fabsf(a[0] - b[0]) + fabsf(a[1] - b[1]) + fabsf(a[2] - b[2]) < 0.01f;
}
static float clip01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static int in_cats(const p6m_section *s, int loose) {
    if (s->node != 0x68) return 0;
    switch (s->cat) {
    case 0: case 3: case 4: case 23: case 31: case 32: case 33: case 39: return 1;
    case 20: return loose;
    case 19: return !loose;
    default: return 0;
    }
}
static int is_sleeve(uint32_t cat) {
    return cat == 3 || cat == 4 || cat == 23 || cat == 31 || cat == 32 || cat == 33 || cat == 39;
}
static int is_subdivided(const p6m_section *s) { return in_cats(s, 0) || in_cats(s, 1); }

/* ---- subdivision ----------------------------------------------------------- */

typedef struct { uint32_t a, b, v; } midp;

static uint32_t midpoint(p6m_model *m, midp *tab, uint32_t mask, uint32_t a, uint32_t b) {
    if (a > b) { const uint32_t x = a; a = b; b = x; }
    uint32_t h = (a * 2654435761u ^ b * 40503u) & mask;
    for (; tab[h].v; h = (h + 1) & mask)
        if (tab[h].a == a && tab[h].b == b) return tab[h].v - 1;
    const uint32_t v = m->nv++;
    for (int k = 0; k < 3; k++) m->pos[3 * v + k] = (m->pos[3 * a + k] + m->pos[3 * b + k]) * 0.5f;
    if (m->nrm) {
        float n[3], l = 0;
        for (int k = 0; k < 3; k++) { n[k] = m->nrm[3 * a + k] + m->nrm[3 * b + k]; l += n[k] * n[k]; }
        l = sqrtf(l);
        for (int k = 0; k < 3; k++) m->nrm[3 * v + k] = l > 0 ? n[k] / l : m->nrm[3 * a + k];
    }
    if (m->uv) for (int k = 0; k < 2; k++) m->uv[2 * v + k] = (m->uv[2 * a + k] + m->uv[2 * b + k]) * 0.5f;
    if (m->rgba) for (int k = 0; k < 4; k++) m->rgba[4 * v + k] = (uint8_t)((m->rgba[4 * a + k] + m->rgba[4 * b + k]) / 2);
    /* los cuatro huesos de mas peso de la media */
    uint8_t id[8];
    float w[8];
    int n = 0;
    const uint32_t ends[2] = { a, b };
    for (int e = 0; e < 2; e++)
        for (int k = 0; k < 4; k++) {
            const uint8_t wg = m->weights[4 * ends[e] + k], j = m->joints[4 * ends[e] + k];
            if (!wg) continue;
            int i = 0;
            while (i < n && id[i] != j) i++;
            if (i == n) { id[n] = j; w[n++] = 0; }
            w[i] += wg * 0.5f;
        }
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && w[j] > w[j - 1]; j--) {
            const float tw = w[j]; w[j] = w[j - 1]; w[j - 1] = tw;
            const uint8_t ti = id[j]; id[j] = id[j - 1]; id[j - 1] = ti;
        }
    if (n > 4) n = 4;
    float tot = 0;
    for (int i = 0; i < n; i++) tot += w[i];
    int sum = 0;
    for (int k = 0; k < 4; k++) {
        const int q = k < n && tot > 0 ? (int)(w[k] * 128.0f / tot + 0.5f) : 0;
        m->joints[4 * v + k] = k < n ? id[k] : 0;
        m->weights[4 * v + k] = (uint8_t)q;
        sum += q;
    }
    if (n) m->weights[4 * v] = (uint8_t)(m->weights[4 * v] + 128 - sum);   /* suman 128 */
    tab[h].a = a; tab[h].b = b; tab[h].v = v + 1;
    return v;
}

int p6mcloth_subdivide(p6m_model *m) {
    if (!m || !m->pos || !m->joints || !m->weights || m->nmorph) return 0;
    uint32_t nsub = 0;
    for (uint32_t s = 0; s < m->nsec; s++)
        if (is_subdivided(&m->sec[s])) nsub += m->sec[s].index_count / 3;
    if (!nsub) return 0;
    const uint32_t nv = m->nv + 3 * nsub, ni = m->nt * 3 + 9 * nsub;
    uint32_t cap = 64;
    while (cap < nsub * 8) cap *= 2;
    midp *tab = calloc(cap, sizeof *tab);
    uint32_t *idx = malloc((size_t)ni * sizeof *idx);
#define GROW(f, k) do { if (m->f) { void *p = realloc(m->f, (size_t)nv * (k) * sizeof *m->f); \
                         if (!p) goto fail; m->f = p; } } while (0)
    if (!tab || !idx) goto fail;
    GROW(pos, 3);
    GROW(nrm, 3);
    GROW(uv, 2);
    GROW(rgba, 4);
    GROW(joints, 4);
    GROW(weights, 4);
#undef GROW
    uint32_t o = 0;
    for (uint32_t s = 0; s < m->nsec; s++) {
        p6m_section *sec = &m->sec[s];
        const uint32_t first = o;
        const uint32_t *in = m->idx + sec->first_index;
        for (uint32_t i = 0; i + 2 < sec->index_count; i += 3) {
            const uint32_t a = in[i], b = in[i + 1], c = in[i + 2];
            if (!is_subdivided(sec)) { idx[o++] = a; idx[o++] = b; idx[o++] = c; continue; }
            const uint32_t ab = midpoint(m, tab, cap - 1, a, b), bc = midpoint(m, tab, cap - 1, b, c),
                           ca = midpoint(m, tab, cap - 1, c, a);
            const uint32_t t[12] = { a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca };
            memcpy(idx + o, t, sizeof t);
            o += 12;
        }
        sec->first_index = first;
        sec->index_count = o - first;
    }
    free(tab);
    free(m->idx);
    m->idx = idx;
    m->nt = o / 3;
    return 1;
fail:
    free(tab); free(idx);
    return 0;
}

/* ---- construccion ---------------------------------------------------------- */

static uint32_t root(uint32_t *par, uint32_t a) {
    while (par[a] != a) { par[a] = par[par[a]]; a = par[a]; }
    return a;
}

void p6mcloth_free(p6mcloth *c) {
    if (!c) return;
    free(c->vert); free(c->wt); free(c->edge); free(c->tri); free(c->of_vertex);
    free(c->cv); free(c->ct); free(c->ct_sign);
    free(c);
}

static int build_colliders(p6mcloth *c, const p6m_model *m) {
    int32_t *map = (int32_t *)malloc((size_t)(m->nv ? m->nv : 1) * sizeof *map);
    if (!map) return 0;
    for (uint32_t i = 0; i < m->nv; i++) map[i] = -1;
    uint32_t ncv = 0, capv = 0, nct = 0, capt = 0;
    uint32_t *cv = NULL;
    uint32_t (*ct)[3] = NULL;
    int8_t *sg = NULL;
    int ok = 1;
    for (uint32_t si = 0; si < m->nsec && ok; si++) {
        const p6m_section *sec = &m->sec[si];
        /* Solo piel del cuerpo: brazos y piernas (nodo 0x65). Las prendas (0x68) y el
         * pelo/botas/guantes no son obstaculo para la camiseta ni la pantaloneta. */
        if (sec->node != 0x65) continue;
        if ((uint64_t)sec->first_index + sec->index_count > (uint64_t)m->nt * 3u) continue;
        for (uint32_t k = 0; k + 2 < sec->index_count; k += 3) {
            const uint32_t in[3] = { m->idx[sec->first_index + k], m->idx[sec->first_index + k + 1],
                                     m->idx[sec->first_index + k + 2] };
            if (in[0] >= m->nv || in[1] >= m->nv || in[2] >= m->nv) continue;
            if (in[0] == in[1] || in[1] == in[2] || in[0] == in[2]) continue;
            uint32_t v[3];
            for (int j = 0; j < 3; j++) {
                if (map[in[j]] < 0) {
                    if (ncv == capv) {
                        const uint32_t nc = capv ? capv * 2 : 256;
                        uint32_t *q = (uint32_t *)realloc(cv, (size_t)nc * sizeof *cv);
                        if (!q) { ok = 0; break; }
                        cv = q; capv = nc;
                    }
                    map[in[j]] = (int32_t)ncv;
                    cv[ncv++] = in[j];
                }
                v[j] = (uint32_t)map[in[j]];
            }
            if (!ok) break;
            if (nct == capt) {
                const uint32_t nc = capt ? capt * 2 : 256;
                uint32_t (*q)[3] = (uint32_t (*)[3])realloc(ct, (size_t)nc * sizeof *ct);
                if (!q) { ok = 0; break; }
                ct = q;
                int8_t *q2 = (int8_t *)realloc(sg, (size_t)nc * sizeof *sg);
                if (!q2) { ok = 0; break; }
                sg = q2; capt = nc;
            }
            const float *p0 = m->pos + 3u * in[0], *p1 = m->pos + 3u * in[1], *p2 = m->pos + 3u * in[2];
            const float u[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
            const float w[3] = { p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2] };
            const float cr[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2],
                                  u[0] * w[1] - u[1] * w[0] };
            const float len2 = cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2];
            if (len2 < 1e-8f) continue;
            ct[nct][0] = v[0]; ct[nct][1] = v[1]; ct[nct][2] = v[2];
            int8_t sign = 1;
            if (m->nrm) {
                const float *n0 = m->nrm + 3u * in[0], *n1 = m->nrm + 3u * in[1], *n2 = m->nrm + 3u * in[2];
                const float nsum[3] = { n0[0] + n1[0] + n2[0], n0[1] + n1[1] + n2[1], n0[2] + n1[2] + n2[2] };
                const float dot = cr[0] * nsum[0] + cr[1] * nsum[1] + cr[2] * nsum[2];
                if (dot > 0.0f) sign = -1;       /* las normales P6M miran hacia dentro */
            }
            sg[nct++] = sign;
        }
    }
    free(map);
    if (!ok || !ncv || !nct) { free(cv); free(ct); free(sg); return ok; }
    c->cv = cv; c->ct = ct; c->ct_sign = sg; c->ncv = ncv; c->nct = nct;
    return 1;
}

p6mcloth *p6mcloth_build(const p6m_model *m, int loose) {
    if (!m || !m->pos || !m->joints || !m->weights) return NULL;
    const uint32_t nv = m->nv, nt = m->nt;
    uint32_t *weld = malloc((size_t)nv * sizeof *weld), *rep = malloc((size_t)nv * sizeof *rep);
    uint32_t *par = malloc((size_t)nv * sizeof *par), *node = malloc((size_t)nv * sizeof *node);
    uint32_t (*all)[3] = malloc((size_t)nt * sizeof *all);
    uint32_t *cat = malloc((size_t)nt * sizeof *cat);
    float *sumy = calloc(nv, sizeof *sumy), *wt = calloc(nv, sizeof *wt);
    uint32_t *num = calloc(nv, sizeof *num);
    uint8_t *mark = calloc(nv, 1);    /* 1 camiseta, 2 pantaloneta, 4 manga */
    p6mcloth *c = calloc(1, sizeof *c);
    int ok = 0;
    if (!weld || !rep || !par || !node || !all || !cat || !sumy || !wt || !num || !mark || !c) goto done;
    uint32_t nw = 0;
    for (uint32_t v = 0; v < nv; v++) {
        uint32_t w = 0;
        while (w < nw && !same_pos(m->pos + 3 * rep[w], m->pos + 3 * v)) w++;
        if (w == nw) rep[nw++] = v;
        weld[v] = w;
    }
    uint32_t n = 0;
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p6m_section *sec = &m->sec[s];
        if (!in_cats(sec, loose)) continue;
        for (uint32_t i = 0; i + 2 < sec->index_count && n < nt; i += 3, n++) {
            for (int k = 0; k < 3; k++) all[n][k] = weld[m->idx[sec->first_index + i + k]];
            cat[n] = sec->cat;
        }
    }
    /* componentes conectadas: la camiseta queda arriba (y media > 430) y la pantaloneta abajo */
    for (uint32_t w = 0; w < nw; w++) par[w] = w;
    for (uint32_t i = 0; i < n; i++) {
        if (cat[i] == 19) continue;
        par[root(par, all[i][0])] = root(par, all[i][1]);
        par[root(par, all[i][1])] = root(par, all[i][2]);
    }
    for (uint32_t i = 0; i < n; i++)
        if (cat[i] != 19) for (int k = 0; k < 3; k++) mark[all[i][k]] = 8;
    for (uint32_t w = 0; w < nw; w++)
        if (mark[w] == 8) { const uint32_t r = root(par, w); sumy[r] += m->pos[3 * rep[w] + 1]; num[r]++; mark[w] = 0; }
    c->tri = malloc((size_t)(n ? n : 1) * sizeof *c->tri);
    if (!c->tri) goto done;
    for (int pass = 0; pass < 2; pass++) {             /* 0 camiseta, 1 pantaloneta */
        for (uint32_t i = 0; i < n; i++) {
            int group;
            if (cat[i] == 19) group = 0;
            else {
                const uint32_t r = root(par, all[i][0]);
                const float y = sumy[r] / (float)num[r];
                group = y > 430 ? 0 : y > 150 ? 1 : -1;
            }
            if (group != pass) continue;
            memcpy(c->tri[c->nt++], all[i], sizeof all[i]);
            for (int k = 0; k < 3; k++) mark[all[i][k]] |= (uint8_t)((1 << pass) | (is_sleeve(cat[i]) ? 4 : 0));
        }
        if (!pass) c->nshirt = c->nt;
    }
    if (!c->nshirt) goto done;
    float top = -INFINITY, bot = INFINITY;
    for (uint32_t w = 0; w < nw; w++)
        if ((mark[w] & 3) == 2) {
            const float y = m->pos[3 * rep[w] + 1];
            if (y > top) top = y;
            if (y < bot) bot = y;
        }
    for (uint32_t w = 0; w < nw; w++) {
        const float y = m->pos[3 * rep[w] + 1];
        if (mark[w] & 1) {
            const float body = loose ? clip01((600 - y) / 200) : clip01((600 - y) / 130) * clip01((y - 445) / 45);
            wt[w] = body * clip01((545 - y) / 50);
        } else if (mark[w] & 2) wt[w] = clip01((top - 25 - y) / (top - 25 - bot));
        if (mark[w] & 4) wt[w] = 0;
    }
    /* nodos: solo los vertices de tela */
    c->m = m;
    c->vert = malloc((size_t)nw * sizeof *c->vert);
    c->wt = malloc((size_t)nw * sizeof *c->wt);
    c->edge = malloc((size_t)c->nt * 3 * sizeof *c->edge);
    c->of_vertex = malloc((size_t)nv * sizeof *c->of_vertex);
    if (!c->vert || !c->wt || !c->edge || !c->of_vertex) goto done;
    for (uint32_t w = 0; w < nw; w++) {
        node[w] = UINT32_MAX;
        if (!(mark[w] & 3)) continue;
        node[w] = c->nn;
        c->vert[c->nn] = rep[w];
        c->wt[c->nn++] = wt[w];
    }
    for (uint32_t i = 0; i < c->nt; i++) {
        for (int k = 0; k < 3; k++) c->tri[i][k] = node[c->tri[i][k]];
        for (int k = 0; k < 3; k++) {
            uint32_t a = c->tri[i][k], b = c->tri[i][(k + 1) % 3];
            if (a > b) { const uint32_t x = a; a = b; b = x; }
            uint32_t e = 0;
            while (e < c->ne && (c->edge[e][0] != a || c->edge[e][1] != b)) e++;
            if (e == c->ne) { c->edge[c->ne][0] = a; c->edge[c->ne][1] = b; c->ne++; }
        }
    }
    for (uint32_t v = 0; v < nv; v++) c->of_vertex[v] = node[weld[v]] == UINT32_MAX ? -1 : (int32_t)node[weld[v]];
    /* dorsal, nombre y parches siguen al vertice de tela mas cercano */
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p6m_section *sec = &m->sec[s];
        if (sec->node != 0x6A && sec->node != 0x79 && sec->node != 0x7C && sec->node != 0x6E) continue;
        for (uint32_t i = 0; i < sec->index_count; i++) {
            const uint32_t v = m->idx[sec->first_index + i];
            if (c->of_vertex[v] >= 0) continue;
            float best = INFINITY;
            for (uint32_t j = 0; j < c->nn; j++) {
                float d = 0;
                for (int k = 0; k < 3; k++) {
                    const float x = m->pos[3 * v + k] - m->pos[3 * c->vert[j] + k];
                    d += x * x;
                }
                if (d < best) { best = d; c->of_vertex[v] = (int32_t)j; }
            }
        }
    }
    /* Solo se calcula lo que puede cambiar algo: aristas y triangulos con un punto de tela libre y
     * sus vecinos. El resultado es el mismo y son muchos menos puntos. */
    {
        uint32_t *to = malloc((size_t)(c->nn ? c->nn : 1) * sizeof *to);
        if (!to) goto done;
        for (uint32_t i = 0; i < c->nn; i++) to[i] = UINT32_MAX;
        uint32_t ne = 0, ntri = 0, nshirt = 0, nn = 0;
        for (uint32_t e = 0; e < c->ne; e++) {
            const uint32_t a = c->edge[e][0], b = c->edge[e][1];
            if (c->wt[a] <= 0.02f && c->wt[b] <= 0.02f) continue;
            c->edge[ne][0] = a; c->edge[ne++][1] = b;
        }
        for (uint32_t i = 0; i < c->nt; i++) {
            if (c->wt[c->tri[i][0]] <= 0.02f && c->wt[c->tri[i][1]] <= 0.02f && c->wt[c->tri[i][2]] <= 0.02f)
                continue;
            if (i < c->nshirt) nshirt++;
            memmove(c->tri[ntri++], c->tri[i], sizeof c->tri[i]);
        }
        for (uint32_t i = 0; i < ntri; i++)
            for (int k = 0; k < 3; k++) to[c->tri[i][k]] = 0;
        for (uint32_t i = 0; i < c->nn; i++)
            if (to[i] != UINT32_MAX) {
                to[i] = nn;
                c->vert[nn] = c->vert[i];
                c->wt[nn++] = c->wt[i];
            }
        for (uint32_t e = 0; e < ne; e++) { c->edge[e][0] = to[c->edge[e][0]]; c->edge[e][1] = to[c->edge[e][1]]; }
        for (uint32_t i = 0; i < ntri; i++)
            for (int k = 0; k < 3; k++) c->tri[i][k] = to[c->tri[i][k]];
        for (uint32_t v = 0; v < nv; v++)
            if (c->of_vertex[v] >= 0)
                c->of_vertex[v] = to[c->of_vertex[v]] == UINT32_MAX ? -1 : (int32_t)to[c->of_vertex[v]];
        c->nn = nn; c->ne = ne; c->nt = ntri; c->nshirt = nshirt;
        free(to);
        if (!nn) goto done;
    }
    if (!build_colliders(c, m)) goto done;
    ok = 1;
    { static uint64_t next; c->uid = ++next; }
done:
    free(weld); free(rep); free(par); free(node); free(all); free(cat); free(sumy); free(wt); free(num); free(mark);
    if (!ok) { p6mcloth_free(c); return NULL; }
    return c;
}

uint32_t p6mcloth_nodes(const p6mcloth *c) { return c->nn; }
uint32_t p6mcloth_node_vertex(const p6mcloth *c, uint32_t i) { return c->vert[i]; }
float p6mcloth_node_weight(const p6mcloth *c, uint32_t i) { return c->wt[i]; }

void p6mcloth_state_free(p6mcloth_state *s) {
    if (!s) return;
    free(s->q); free(s->qv); free(s->t); free(s->vel); free(s->acc); free(s->x); free(s->n);
    free(s->push); free(s->old); free(s->len); free(s->cnt); free(s->off); free(s->from);
    free(s->cp); free(s->cws); free(s->tn); free(s->td); free(s->tlo); free(s->thi);
    free(s->ghead); free(s->gtri); free(s->gnext);
    free(s);
}

p6mcloth_state *p6mcloth_state_new(const p6mcloth *c) {
    p6mcloth_state *s = calloc(1, sizeof *s);
    if (!s) return NULL;
#define A(f) s->f = calloc(c->nn, sizeof *s->f)
    A(q); A(qv); A(t); A(vel); A(acc); A(x); A(n); A(push); A(old); A(cnt); A(off); A(from);
#undef A
    s->len = calloc(c->ne, sizeof *s->len);
    if (c->ncv) {
        s->cp = calloc(c->ncv, sizeof *s->cp);
        s->cws = (int8_t *)malloc(c->ncv * sizeof *s->cws);
        s->tn = calloc(c->nct, sizeof *s->tn);
        s->td = calloc(c->nct, sizeof *s->td);
        s->tlo = calloc(c->nct, sizeof *s->tlo);
        s->thi = calloc(c->nct, sizeof *s->thi);
        s->ghead = (int32_t *)malloc(COL_GRID * sizeof *s->ghead);
    }
    if (!s->q || !s->qv || !s->t || !s->vel || !s->acc || !s->x || !s->n || !s->push || !s->old ||
        !s->cnt || !s->off || !s->len || !s->from ||
        (c->ncv && (!s->cp || !s->cws || !s->tn || !s->td || !s->tlo || !s->thi || !s->ghead))) {
        p6mcloth_state_free(s);
        return NULL;
    }
    if (s->ghead) for (uint32_t i = 0; i < COL_GRID; i++) s->ghead[i] = -1;
    return s;
}

const float *p6mcloth_q(const p6mcloth_state *s) { return &s->q[0][0]; }

/* ---- un paso ---------------------------------------------------------------- */

static inline float col_dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
static void col_cross3(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}
/* Saca p (mundo) fuera de los triangulos de piel cercanos; usa la normal y la caja ya
 * calculadas en collide_update. */
static void collide_project(const p6mcloth *c, p6mcloth_state *s, float p[3]) {
    if (!c->nct || !s->gn || !s->ghead) return;
    const float inv = 1.0f / COL_CELL;
    const int cx = (int)floorf(p[0] * inv), cy = (int)floorf(p[1] * inv), cz = (int)floorf(p[2] * inv);
    const uint32_t h = (((uint32_t)cx * 73856093u) ^ ((uint32_t)cy * 19349663u) ^
                        ((uint32_t)cz * 83492791u)) & (COL_GRID - 1u);
    for (int32_t e = s->ghead[h]; e >= 0; e = s->gnext[e]) {
        const uint32_t t = (uint32_t)s->gtri[e];
        const float *lo = s->tlo[t], *hi = s->thi[t];
        if (p[0] < lo[0] - COL_MARGIN || p[0] > hi[0] + COL_MARGIN ||
            p[1] < lo[1] - COL_MARGIN || p[1] > hi[1] + COL_MARGIN ||
            p[2] < lo[2] - COL_MARGIN || p[2] > hi[2] + COL_MARGIN) continue;
        const float *n = s->tn[t];
        const float sd = p[0] * n[0] + p[1] * n[1] + p[2] * n[2] + s->td[t];
        if (sd >= COL_MARGIN) continue;
        const uint32_t *tri = c->ct[t];
        const float *a = s->cp[tri[0]], *b = s->cp[tri[1]], *d = s->cp[tri[2]];
        float pr[3] = { p[0] - n[0] * sd, p[1] - n[1] * sd, p[2] - n[2] * sd };
        /* proyeccion dentro del triangulo: tres lados con el mismo sentido que n */
        const float ea[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        const float eb[3] = { d[0] - b[0], d[1] - b[1], d[2] - b[2] };
        const float ec[3] = { a[0] - d[0], a[1] - d[1], a[2] - d[2] };
        const float qa[3] = { pr[0] - a[0], pr[1] - a[1], pr[2] - a[2] };
        const float qb[3] = { pr[0] - b[0], pr[1] - b[1], pr[2] - b[2] };
        const float qc[3] = { pr[0] - d[0], pr[1] - d[1], pr[2] - d[2] };
        float ca[3], cb[3], cc[3];
        col_cross3(ea, qa, ca); col_cross3(eb, qb, cb); col_cross3(ec, qc, cc);
        /* si el winding del modelo no coincide con la normal exterior, los tres cruces
         * apuntan al otro lado: se corrige con el mismo signo que la normal. */
        const float sgn = (float)(c->ct_sign[t] * s->cws[tri[0]]);
        if (sgn * col_dot3(ca, n) >= 0.0f && sgn * col_dot3(cb, n) >= 0.0f &&
            sgn * col_dot3(cc, n) >= 0.0f) {
            const float push = COL_MARGIN - sd;
            p[0] += n[0] * push; p[1] += n[1] * push; p[2] += n[2] * push;
            continue;
        }
        /* fuera del triangulo: lado/vertice mas cercano; si esta a menos del margen en 3D,
         * se empuja desde ese punto. */
        const float *vs[3] = { a, b, d };
        float best[3] = { 0, 0, 0 }, bd2 = INFINITY;
        for (int k = 0; k < 3; k++) {
            const float *v0 = vs[k], *v1 = vs[(k + 1) % 3];
            float ed[3] = { v1[0] - v0[0], v1[1] - v0[1], v1[2] - v0[2] };
            const float ll = col_dot3(ed, ed);
            float u = 0;
            if (ll > 1e-12f) {
                const float ap[3] = { p[0] - v0[0], p[1] - v0[1], p[2] - v0[2] };
                u = col_dot3(ap, ed) / ll;
                if (u < 0) u = 0; else if (u > 1) u = 1;
            }
            float cp[3] = { v0[0] + ed[0] * u, v0[1] + ed[1] * u, v0[2] + ed[2] * u };
            const float dp[3] = { p[0] - cp[0], p[1] - cp[1], p[2] - cp[2] };
            const float d2 = col_dot3(dp, dp);
            if (d2 < bd2) { bd2 = d2; best[0] = cp[0]; best[1] = cp[1]; best[2] = cp[2]; }
        }
        if (bd2 < COL_MARGIN * COL_MARGIN) {
            const float dist = sqrtf(bd2);
            if (dist > 1e-6f) {
                const float k = (COL_MARGIN - dist) / dist;
                p[0] += (p[0] - best[0]) * k;
                p[1] += (p[1] - best[1]) * k;
                p[2] += (p[2] - best[2]) * k;
            } else {
                p[0] = best[0] + n[0] * COL_MARGIN;
                p[1] = best[1] + n[1] * COL_MARGIN;
                p[2] = best[2] + n[2] * COL_MARGIN;
            }
        }
    }
}

void p6mcloth_substep(const p6mcloth *c, p6mcloth_state *s, const float (*x0)[3], const float (*acc)[3],
                      const p6mcloth_env *e) {
    const p6m_model *m = c->m;
    memset(s->n, 0, c->nn * sizeof *s->n);
    for (uint32_t i = 0; i < c->nt; i++) {
        const uint32_t a = c->tri[i][0], b = c->tri[i][1], d = c->tri[i][2];
        float u[3], v[3];
        for (int k = 0; k < 3; k++) { u[k] = x0[b][k] - x0[a][k]; v[k] = x0[d][k] - x0[a][k]; }
        const float n[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
        for (int k = 0; k < 3; k++) { s->n[a][k] += e->winding * n[k]; s->n[b][k] += e->winding * n[k]; s->n[d][k] += e->winding * n[k]; }
    }
    for (uint32_t i = 0; i < c->nn; i++) {
        const float l = sqrtf(s->n[i][0] * s->n[i][0] + s->n[i][1] * s->n[i][1] + s->n[i][2] * s->n[i][2]);
        for (int k = 0; k < 3; k++) s->n[i][k] /= l > 1e-9f ? l : 1e-9f;
    }
    for (uint32_t j = 0; j < c->ne; j++) {
        const uint32_t a = c->edge[j][0], b = c->edge[j][1];
        float d = 0;
        for (int k = 0; k < 3; k++) d += (x0[a][k] - x0[b][k]) * (x0[a][k] - x0[b][k]);
        s->len[j] = sqrtf(d);
    }
    const float h = e->h, om = 2 * PI * HZ, S = e->unit, t = e->t;
    const float run = e->speed / (4 * S) < 1 ? e->speed / (4 * S) : 1;
    for (uint32_t i = 0; i < c->nn; i++) {
        memcpy(s->old[i], s->q[i], sizeof s->old[i]);
        const float wt = c->wt[i];
        if (wt <= 0.02f) continue;
        const float *p0 = m->pos + 3 * c->vert[i], *n = s->n[i];
        const float na = n[0] * e->air[0] + n[1] * e->air[1] + n[2] * e->air[2];
        const float buzz = 0.25f * fabsf(na) * sinf(17 * t + p0[0] * 0.06f + p0[2] * 0.09f);
        const float flap = sinf(2 * PI * 3.2f * t + p0[1] * 0.045f + p0[0] * 0.05f) * run;
        for (int k = 0; k < 3; k++) {
            const float press = na * n[k] * 3.0f + e->up[k] * (buzz + flap * 1.6f * S - 9.81f * S) +
                                n[k] * (flap > 0 ? flap : 0) * 2.2f * S;
            s->qv[i][k] += h * (-acc[i][k] * INERTIA * wt + press * wt - om * om * s->q[i][k] -
                                2 * ZETA * om * s->qv[i][k]);
            s->q[i][k] += h * s->qv[i][k];
        }
    }
    for (int it = 0; it < 4; it++) {
        memset(s->push, 0, c->nn * sizeof *s->push);
        memset(s->cnt, 0, c->nn * sizeof *s->cnt);
        for (uint32_t j = 0; j < c->ne; j++) {
            const uint32_t a = c->edge[j][0], b = c->edge[j][1];
            float d[3], l = 0;
            for (int k = 0; k < 3; k++) { d[k] = x0[b][k] + s->q[b][k] - x0[a][k] - s->q[a][k]; l += d[k] * d[k]; }
            l = sqrtf(l);
            const float f = (l - s->len[j]) / (l > 1e-9f ? l : 1e-9f) * 0.5f * 0.45f;
            for (int k = 0; k < 3; k++) { s->push[a][k] += d[k] * f; s->push[b][k] -= d[k] * f; }
            s->cnt[a]++; s->cnt[b]++;
        }
        for (uint32_t i = 0; i < c->nn; i++) {
            float *q = s->q[i];
            const float *n = s->n[i];
            if (c->wt[i] > 0.02f)
                for (int k = 0; k < 3; k++) q[k] += 1.5f * s->push[i][k] / (s->cnt[i] > 1 ? s->cnt[i] : 1);
            const float in = q[0] * n[0] + q[1] * n[1] + q[2] * n[2];
            if (in < 0) for (int k = 0; k < 3; k++) q[k] -= in * n[k];
            const float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]), lim = RANGE_M * S * c->wt[i];
            if (l > lim) for (int k = 0; k < 3; k++) q[k] *= lim / (l > 1e-9f ? l : 1e-9f);
        }
    }
    if (c->nct && s->gn) {
        for (uint32_t i = 0; i < c->nn; i++) {
            if (c->wt[i] <= 0.02f) continue;
            float *q = s->q[i];
            float pw[3] = { x0[i][0] + q[0], x0[i][1] + q[1], x0[i][2] + q[2] };
            collide_project(c, s, pw);
            for (int k = 0; k < 3; k++) q[k] = pw[k] - x0[i][k];
        }
    }
    for (uint32_t i = 0; i < c->nn; i++)
        if (c->wt[i] > 0.02f)
            for (int k = 0; k < 3; k++) s->qv[i][k] = (s->q[i][k] - s->old[i][k]) / h;
}

/* posicion de mundo, parte lineal (column-major) de la mezcla de huesos */
static void skin(const p6m_model *m, const float *pose, uint32_t vi, float out[3], float lin[9]) {
    float M[16] = {0};
    float sum = 0;
    for (int k = 0; k < 4; k++) {
        const float w = m->weights[4 * (size_t)vi + k];
        const uint32_t b = m->joints[4 * (size_t)vi + k];
        if (w == 0 || b >= m->nbones) continue;
        for (int q = 0; q < 16; q++) M[q] += w * pose[16 * (size_t)b + q];
        sum += w;
    }
    if (sum > 0) for (int q = 0; q < 16; q++) M[q] /= sum;
    const float *p = m->pos + 3 * (size_t)vi;
    for (int r = 0; r < 3; r++) out[r] = M[r] * p[0] + M[4 + r] * p[1] + M[8 + r] * p[2] + M[12 + r];
    for (int col = 0; col < 3; col++)
        for (int r = 0; r < 3; r++) lin[col * 3 + r] = M[col * 4 + r];
}

/* d_reposo = lin^-1 * d_mundo (inversa exacta por cofactores) */
static int unskin(const float a[9], const float d[3], float out[3]) {
    const float c0[3] = { a[4] * a[8] - a[5] * a[7], a[5] * a[6] - a[3] * a[8], a[3] * a[7] - a[4] * a[6] };
    const float c1[3] = { a[7] * a[2] - a[8] * a[1], a[8] * a[0] - a[6] * a[2], a[6] * a[1] - a[7] * a[0] };
    const float c2[3] = { a[1] * a[5] - a[2] * a[4], a[2] * a[3] - a[0] * a[5], a[0] * a[4] - a[1] * a[3] };
    const float det = a[0] * c0[0] + a[1] * c0[1] + a[2] * c0[2];
    if (fabsf(det) < 1e-12f) return 0;
    out[0] = (c0[0] * d[0] + c0[1] * d[1] + c0[2] * d[2]) / det;
    out[1] = (c1[0] * d[0] + c1[1] * d[1] + c1[2] * d[2]) / det;
    out[2] = (c2[0] * d[0] + c2[1] * d[1] + c2[2] * d[2]) / det;
    return 1;
}

static void collide_update(const p6mcloth *c, p6mcloth_state *s, const float *pose) {
    if (!c->nct || !s->cp || !s->ghead) return;
    const p6m_model *m = c->m;
    for (uint32_t i = 0; i < c->ncv; i++) {
        float lin[9];
        skin(m, pose, c->cv[i], s->cp[i], lin);
        const float det = lin[0] * (lin[4] * lin[8] - lin[5] * lin[7]) -
                          lin[3] * (lin[1] * lin[8] - lin[2] * lin[7]) +
                          lin[6] * (lin[1] * lin[5] - lin[2] * lin[4]);
        s->cws[i] = det < 0.0f ? -1 : 1;
    }
    for (uint32_t i = 0; i < COL_GRID; i++) s->ghead[i] = -1;
    s->gn = 0;
    for (uint32_t t = 0; t < c->nct; t++) {
        const uint32_t *tr = c->ct[t];
        const float *a = s->cp[tr[0]], *b = s->cp[tr[1]], *d = s->cp[tr[2]];
        float lo[3], hi[3];
        int ok = 1;
        for (int k = 0; k < 3; k++) {
            lo[k] = fminf(fminf(a[k], b[k]), d[k]);
            hi[k] = fmaxf(fmaxf(a[k], b[k]), d[k]);
            s->tlo[t][k] = lo[k]; s->thi[t][k] = hi[k];
            if (!isfinite(lo[k]) || !isfinite(hi[k])) { ok = 0; break; }
        }
        if (!ok) continue;
        float e0[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        float e1[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
        float n[3];
        col_cross3(e0, e1, n);
        const float nl = sqrtf(col_dot3(n, n));
        if (nl < 1e-9f) continue;
        const float sg = (float)(c->ct_sign[t] * s->cws[tr[0]]);
        n[0] *= sg / nl; n[1] *= sg / nl; n[2] *= sg / nl;
        s->tn[t][0] = n[0]; s->tn[t][1] = n[1]; s->tn[t][2] = n[2];
        s->td[t] = -(a[0] * n[0] + a[1] * n[1] + a[2] * n[2]);
        for (int k = 0; k < 3; k++) { lo[k] -= COL_MARGIN; hi[k] += COL_MARGIN; }
        int x0 = (int)floorf(lo[0] / COL_CELL), x1 = (int)floorf(hi[0] / COL_CELL);
        int y0 = (int)floorf(lo[1] / COL_CELL), y1 = (int)floorf(hi[1] / COL_CELL);
        int z0 = (int)floorf(lo[2] / COL_CELL), z1 = (int)floorf(hi[2] / COL_CELL);
        if ((x1 - x0) > 64 || (y1 - y0) > 64 || (z1 - z0) > 64) continue;
        for (int z = z0; z <= z1; z++)
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++) {
                    if (s->gn == s->gcap) {
                        const uint32_t nc = s->gcap ? s->gcap * 2u : 2048u;
                        int32_t *qt = (int32_t *)realloc(s->gtri, (size_t)nc * sizeof *qt);
                        if (!qt) return;
                        s->gtri = qt;
                        int32_t *qn = (int32_t *)realloc(s->gnext, (size_t)nc * sizeof *qn);
                        if (!qn) return;
                        s->gnext = qn;
                        s->gcap = nc;
                    }
                    const uint32_t h = (((uint32_t)x * 73856093u) ^ ((uint32_t)y * 19349663u) ^
                                        ((uint32_t)z * 83492791u)) & (COL_GRID - 1u);
                    const uint32_t at = s->gn++;
                    s->gtri[at] = (int32_t)t;
                    s->gnext[at] = s->ghead[h];
                    s->ghead[h] = (int32_t)at;
                }
    }
}

/* Tras un corte la tela aparece ya caida por su peso, no cayendo (y rebotando) desde cero: parte del
 * equilibrio muelle-gravedad y lo ajusta a las aristas y al cuerpo sin velocidad. */
static void settle(const p6mcloth *c, p6mcloth_state *s, float unit, float winding) {
    const float om = 2 * PI * HZ;
    for (uint32_t i = 0; i < c->nn; i++)
        if (c->wt[i] > 0.02f) s->q[i][1] = 9.81f * unit * c->wt[i] / (om * om);   /* +Y abajo */
    const p6mcloth_env e = { .h = 1.0f / SUB_HZ, .unit = unit, .winding = winding, .up = { 0, -1, 0 } };
    memset(s->acc, 0, c->nn * sizeof *s->acc);
    for (int j = 0; j < SETTLE_STEPS; j++) {
        p6mcloth_substep(c, s, (const float (*)[3])s->t, (const float (*)[3])s->acc, &e);
        for (uint32_t i = 0; i < c->nn; i++)
            for (int k = 0; k < 3; k++) s->qv[i][k] *= 0.85f;
    }
}

/* Lo que decide cada paso (reinicio, pausa, aceleracion, reloj): va en la CPU tanto si los
 * subpasos se calculan aqui como en la GPU (cloth.comp). 0 = este vblank no se simula. */
int p6mcloth_prepare(const p6mcloth *c, p6mcloth_state *s, const float *pose, uint64_t vblank, p6mcloth_plan *pl) {
    if (s->live && vblank == s->seen) return 0;
    const p6m_model *m = c->m;
    /* corte = el jugador dejo de dibujarse; una pausa (pose igual) no lo es */
    int reset = !s->live || vblank - s->seen > MAX_CATCHUP, moved = 0;
    uint64_t passed = s->live ? vblank - s->vblank : 0;
    float unit = 0, winding = 1;
    for (uint32_t i = 0; i < c->nn; i++) {
        float tg[3], lin[9];
        skin(m, pose, c->vert[i], tg, lin);
        if (i == 0) {
            unit = UNITS_PER_M * sqrtf(lin[0] * lin[0] + lin[1] * lin[1] + lin[2] * lin[2]);
            const float det = lin[0] * (lin[4] * lin[8] - lin[5] * lin[7]) - lin[3] * (lin[1] * lin[8] - lin[2] * lin[7]) +
                              lin[6] * (lin[1] * lin[5] - lin[2] * lin[4]);
            winding = det < 0 ? -1.0f : 1.0f;      /* una pose en espejo invierte los triangulos */
        }
        float d2 = 0;
        for (int k = 0; k < 3; k++) d2 += (tg[k] - s->t[i][k]) * (tg[k] - s->t[i][k]);
        if (s->live && d2 > TELEPORT_M * TELEPORT_M * unit * unit) reset = 1;
        /* la pose en el campo sale de restar la camara en float: por debajo de esto es redondeo */
        if (d2 > STILL_M * STILL_M * unit * unit) moved = 1;
        memcpy(s->x[i], tg, sizeof tg);
    }
    s->seen = vblank;
    /* La tela solo se mueve porque el jugador se mueve: con la pose igual (cuadro repetido o
     * repeticion en pausa) queda como esta, gire lo que gire la camara. */
    if (!reset && !moved) return 0;
    if (passed > MAX_CATCHUP) { passed = 2; s->moving = 0; }   /* se reanuda tras una pausa */
    s->vblank = vblank;
    s->live = 1;
    memset(pl, 0, sizeof *pl);
    pl->reset = reset;
    pl->unit = unit;
    pl->winding = winding;
    if (reset) {
        memcpy(s->t, s->x, c->nn * sizeof *s->t);
        memcpy(s->from, s->x, c->nn * sizeof *s->from);
        memset(s->acc, 0, c->nn * sizeof *s->acc);
        s->moving = 0;
        s->time = (double)vblank / 60.0;
        pl->steps = SETTLE_STEPS;
        pl->h = 1.0f / SUB_HZ;
        return 1;
    }
    const float dt = (float)passed / 60.0f;
    float mean[3] = {0, 0, 0};
    for (uint32_t i = 0; i < c->nn; i++)
        for (int k = 0; k < 3; k++) {
            const float v = (s->x[i][k] - s->t[i][k]) / dt;
            s->acc[i][k] = s->moving ? (v - s->vel[i][k]) / dt : 0;
            s->vel[i][k] = v;
            mean[k] += v / (float)c->nn;
        }
    s->moving = 1;
    pl->steps = (int)(dt * SUB_HZ + 0.5f);
    pl->h = dt / (float)pl->steps;
    pl->time0 = s->time;
    for (int j = 0; j < pl->steps; j++) s->time += pl->h;
    pl->speed = sqrtf(mean[0] * mean[0] + mean[2] * mean[2]);
    for (int k = 0; k < 3; k++) pl->air[k] = -mean[k];       /* sin viento: solo el aire al moverse */
    memcpy(s->from, s->t, c->nn * sizeof *s->from);
    memcpy(s->t, s->x, c->nn * sizeof *s->t);
    return 1;
}

/* El entorno del siguiente subpaso de un plan; *time empieza en pl->time0 y avanza con cada uno. */
p6mcloth_env p6mcloth_plan_env(const p6mcloth_plan *pl, double *time) {
    p6mcloth_env e = { .h = pl->h, .unit = pl->unit, .winding = pl->winding,
                       .up = { 0, -1, 0 } };             /* en el juego +Y va hacia abajo */
    if (pl->reset) return e;
    *time += pl->h;
    e.t = (float)fmod(*time, 3600.0);
    e.speed = pl->speed;
    memcpy(e.air, pl->air, sizeof e.air);
    return e;
}

void p6mcloth_step(const p6mcloth *c, p6mcloth_state *s, const float *pose, uint64_t vblank) {
    p6mcloth_plan pl;
    if (!p6mcloth_prepare(c, s, pose, vblank, &pl)) return;
    collide_update(c, s, pose);
    if (pl.reset) {
        memset(s->q, 0, c->nn * sizeof *s->q);
        memset(s->qv, 0, c->nn * sizeof *s->qv);
        settle(c, s, pl.unit, pl.winding);
    } else {
        float (*at)[3] = malloc(c->nn * sizeof *at);
        if (at) {
            double time = pl.time0;
            for (int j = 1; j <= pl.steps; j++) {
                const float f = (float)j / (float)pl.steps;
                for (uint32_t i = 0; i < c->nn; i++)
                    for (int k = 0; k < 3; k++) at[i][k] = s->from[i][k] + (s->t[i][k] - s->from[i][k]) * f;
                const p6mcloth_env e = p6mcloth_plan_env(&pl, &time);
                p6mcloth_substep(c, s, (const float (*)[3])at, (const float (*)[3])s->acc, &e);
            }
        }
        free(at);
    }
    const p6m_model *m = c->m;
    for (uint32_t i = 0; i < c->nn; i++) {
        float tg[3], lin[9];
        skin(m, pose, c->vert[i], tg, lin);
        if (!unskin(lin, s->q[i], s->off[i])) memset(s->off[i], 0, sizeof s->off[i]);
    }
}

void p6mcloth_state_reset(p6mcloth_state *s) { s->live = 0; }
const float *p6mcloth_from(const p6mcloth_state *s) { return &s->from[0][0]; }
const float *p6mcloth_to(const p6mcloth_state *s) { return &s->t[0][0]; }
const float *p6mcloth_acc(const p6mcloth_state *s) { return &s->acc[0][0]; }

p6mcloth_data p6mcloth_get_data(const p6mcloth *c) {
    const p6mcloth_data d = { c->m, c->nn, c->ne, c->nt, c->vert, c->wt,
                              (const uint32_t *)c->edge, (const uint32_t *)c->tri, c->uid };
    return d;
}

int p6mcloth_node_of(const p6mcloth *c, uint32_t vi) { return vi < c->m->nv ? c->of_vertex[vi] : -1; }
const float *p6mcloth_offsets(const p6mcloth_state *s) { return &s->off[0][0]; }

const float *p6mcloth_offset(const p6mcloth *c, const p6mcloth_state *s, uint32_t vi) {
    if (vi >= c->m->nv || c->of_vertex[vi] < 0) return NULL;
    return s->off[c->of_vertex[vi]];
}
