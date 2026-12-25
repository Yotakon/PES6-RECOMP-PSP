/* PES6PORT -- fisica de la camiseta y la pantaloneta (docs/86).
 *
 * Es la misma de la vista previa aprobada (pc_jugador_guantes), con sus mismos valores:
 * subdivision por punto medio, peso de tela segun la altura, muelle 1.7 Hz, amortiguacion 0.11,
 * alcance 14 cm, inercia 0.55, aire al correr, aleteo y gravedad (sin el viento de la previa). La tela no entra hacia
 * el cuerpo. La pantaloneta no se acerca a los huesos de las piernas mas de lo que ya esta sin
 * fisica; sin colision con los brazos.
 * El dorsal, el nombre y los parches copian el punto de tela que tienen debajo.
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
#define TELEPORT_M  1.0f
#define STILL_M 0.001f          /* 1 mm */
#define MAX_CATCHUP 6u                /* vblanks; mas es un corte: se reinicia */
#define PI          3.14159265358979f

struct p6mcloth {
    const p6m_model *m;
    uint32_t nn, ne, nt, nshirt;      /* nodos, aristas, triangulos (los primeros, camiseta) */
    uint32_t *vert;                   /* vertice del modelo de cada nodo de tela */
    float *wt;                        /* 0 = sigue al cuerpo */
    uint32_t (*edge)[2], (*tri)[3];
    uint8_t *lower;                   /* 1 = a la altura de la pantaloneta */
    uint32_t nd, (*dn)[3];            /* dorsal y parches: tres nodos de debajo (UINT32_MAX = fijo) */
    float (*dw)[3];                   /* y sus pesos baricentricos */
    int32_t *of_vertex;               /* vertice del modelo -> nodo, o -1 */
};

struct p6mcloth_state {
    float (*q)[3], (*qv)[3];          /* desplazamiento y velocidad respecto al cuerpo (mundo) */
    float (*t)[3], (*vel)[3], (*acc)[3], (*x)[3], (*n)[3], (*push)[3], (*old)[3];
    float *len, *cnt;
    float (*off)[3];                  /* desplazamiento en reposo, por nodo */
    float seg[4][2][3];               /* piernas en el paso anterior */
    int nseg;
    uint64_t vblank, seen;            /* ultimo paso simulado y ultima vez que se dibujo */
    double time;
    int live, moving;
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
static int is_decal(uint32_t node) { return node == 0x6A || node == 0x79 || node == 0x7C || node == 0x6E; }
/* lo que va pegado encima se parte igual que la tela de debajo */
static int is_subdivided(const p6m_section *s) { return in_cats(s, 0) || in_cats(s, 1) || is_decal(s->node); }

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

/* punto del triangulo abc mas cercano a p (Ericson, Real-Time Collision Detection 5.1.5):
 * devuelve la distancia al cuadrado y en w sus coordenadas baricentricas */
static float closest(const float *p, const float *a, const float *b, const float *c, float w[3]) {
    float ab[3], ac[3], ap[3], bp[3], cp[3];
    for (int k = 0; k < 3; k++) { ab[k] = b[k] - a[k]; ac[k] = c[k] - a[k]; ap[k] = p[k] - a[k];
                                  bp[k] = p[k] - b[k]; cp[k] = p[k] - c[k]; }
#define DOT(x, y) ((x)[0] * (y)[0] + (x)[1] * (y)[1] + (x)[2] * (y)[2])
    const float d1 = DOT(ab, ap), d2 = DOT(ac, ap), d3 = DOT(ab, bp), d4 = DOT(ac, bp),
                d5 = DOT(ab, cp), d6 = DOT(ac, cp);
    const float va = d3 * d6 - d5 * d4, vb = d5 * d2 - d1 * d6, vc = d1 * d4 - d3 * d2;
    float v = 0, u = 0;                 /* pesos de b y de c */
    if (d1 <= 0 && d2 <= 0) { }
    else if (d3 >= 0 && d4 <= d3) v = 1;
    else if (vc <= 0 && d1 >= 0 && d3 <= 0) v = d1 / (d1 - d3);
    else if (d6 >= 0 && d5 <= d6) u = 1;
    else if (vb <= 0 && d2 >= 0 && d6 <= 0) u = d2 / (d2 - d6);
    else if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) { u = (d4 - d3) / ((d4 - d3) + (d5 - d6)); v = 1 - u; }
    else { const float den = va + vb + vc; if (den != 0) { v = vb / den; u = vc / den; } }
#undef DOT
    w[0] = 1 - v - u; w[1] = v; w[2] = u;
    float d = 0;
    for (int k = 0; k < 3; k++) { const float e = ap[k] - v * ab[k] - u * ac[k]; d += e * e; }
    return d;
}

static uint32_t root(uint32_t *par, uint32_t a) {
    while (par[a] != a) { par[a] = par[par[a]]; a = par[a]; }
    return a;
}

void p6mcloth_free(p6mcloth *c) {
    if (!c) return;
    free(c->vert); free(c->wt); free(c->edge); free(c->tri); free(c->of_vertex); free(c->lower); free(c->dn); free(c->dw); free(c);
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
    c->lower = malloc((size_t)nw * sizeof *c->lower);
    if (!c->vert || !c->wt || !c->edge || !c->of_vertex || !c->lower) goto done;
    for (uint32_t w = 0; w < nw; w++) {
        node[w] = UINT32_MAX;
        if (!(mark[w] & 3)) continue;
        node[w] = c->nn;
        c->vert[c->nn] = rep[w];
        /* la pantaloneta y el borde de camiseta que cuelga sobre ella */
        c->lower[c->nn] = m->pos[3 * rep[w] + 1] <= top;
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
    /* dorsal, nombre y parches: el triangulo de tela mas cercano a cada vertice y el punto de el */
    c->dn = malloc((size_t)nv * sizeof *c->dn);
    c->dw = malloc((size_t)nv * sizeof *c->dw);
    int32_t *decal = malloc((size_t)nv * sizeof *decal);
    if (!c->dn || !c->dw || !decal) { free(decal); goto done; }
    for (uint32_t v = 0; v < nv; v++) decal[v] = -1;
    for (uint32_t s = 0; s < m->nsec; s++) {
        const p6m_section *sec = &m->sec[s];
        if (!is_decal(sec->node)) continue;
        for (uint32_t i = 0; i < sec->index_count; i++) {
            const uint32_t v = m->idx[sec->first_index + i];
            if (c->of_vertex[v] >= 0 || decal[v] >= 0) continue;
            float best = INFINITY, bw[3] = { 1, 0, 0 };
            uint32_t bt = 0;
            for (uint32_t t = 0; t < c->nt; t++) {
                float w[3];
                const float d = closest(m->pos + 3 * v, m->pos + 3 * c->vert[c->tri[t][0]],
                                        m->pos + 3 * c->vert[c->tri[t][1]], m->pos + 3 * c->vert[c->tri[t][2]], w);
                if (d < best) { best = d; bt = t; memcpy(bw, w, sizeof bw); }
            }
            if (!c->nt) continue;
            memcpy(c->dn[c->nd], c->tri[bt], sizeof c->dn[0]);
            memcpy(c->dw[c->nd], bw, sizeof bw);
            decal[v] = (int32_t)c->nd++;
        }
    }
    /* Solo se calcula lo que puede cambiar algo: aristas y triangulos con un punto de tela libre y
     * sus vecinos. El resultado es el mismo y son muchos menos puntos. */
    {
        uint32_t *to = malloc((size_t)(c->nn ? c->nn : 1) * sizeof *to);
        if (!to) { free(decal); goto done; }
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
                c->lower[nn] = c->lower[i];
                c->wt[nn++] = c->wt[i];
            }
        for (uint32_t e = 0; e < ne; e++) { c->edge[e][0] = to[c->edge[e][0]]; c->edge[e][1] = to[c->edge[e][1]]; }
        for (uint32_t i = 0; i < ntri; i++)
            for (int k = 0; k < 3; k++) c->tri[i][k] = to[c->tri[i][k]];
        for (uint32_t v = 0; v < nv; v++)
            if (c->of_vertex[v] >= 0)
                c->of_vertex[v] = to[c->of_vertex[v]] == UINT32_MAX ? -1 : (int32_t)to[c->of_vertex[v]];
        for (uint32_t i = 0; i < c->nd; i++)
            for (int k = 0; k < 3; k++) c->dn[i][k] = to[c->dn[i][k]];
        for (uint32_t v = 0; v < nv; v++)
            if (decal[v] >= 0) c->of_vertex[v] = (int32_t)(nn + (uint32_t)decal[v]);
        c->nn = nn; c->ne = ne; c->nt = ntri; c->nshirt = nshirt;
        free(to); free(decal);
        if (!nn) goto done;
    }
    ok = 1;
done:
    free(weld); free(rep); free(par); free(node); free(all); free(cat); free(sumy); free(wt); free(num); free(mark);
    if (!ok) { p6mcloth_free(c); return NULL; }
    return c;
}

uint32_t p6mcloth_nodes(const p6mcloth *c) { return c->nn; }
uint32_t p6mcloth_outputs(const p6mcloth *c) { return c->nn + c->nd; }
uint32_t p6mcloth_node_vertex(const p6mcloth *c, uint32_t i) { return c->vert[i]; }
float p6mcloth_node_weight(const p6mcloth *c, uint32_t i) { return c->wt[i]; }

void p6mcloth_state_free(p6mcloth_state *s) {
    if (!s) return;
    free(s->q); free(s->qv); free(s->t); free(s->vel); free(s->acc); free(s->x); free(s->n);
    free(s->push); free(s->old); free(s->len); free(s->cnt); free(s->off); free(s);
}

p6mcloth_state *p6mcloth_state_new(const p6mcloth *c) {
    p6mcloth_state *s = calloc(1, sizeof *s);
    if (!s) return NULL;
#define A(f) s->f = calloc(c->nn, sizeof *s->f)
    A(q); A(qv); A(t); A(vel); A(acc); A(x); A(n); A(push); A(old); A(cnt);
#undef A
    s->off = calloc((size_t)c->nn + c->nd, sizeof *s->off);
    s->len = calloc(c->ne, sizeof *s->len);
    if (!s->q || !s->qv || !s->t || !s->vel || !s->acc || !s->x || !s->n || !s->push || !s->old ||
        !s->cnt || !s->off || !s->len) {
        p6mcloth_state_free(s);
        return NULL;
    }
    return s;
}

const float *p6mcloth_q(const p6mcloth_state *s) { return &s->q[0][0]; }

/* ---- un paso ---------------------------------------------------------------- */

static float seg_point(const float p[3], const float s[2][3], float on[3]) {
    float ab[3], t = 0, l = 0, d = 0;
    for (int k = 0; k < 3; k++) { ab[k] = s[1][k] - s[0][k]; l += ab[k] * ab[k]; t += (p[k] - s[0][k]) * ab[k]; }
    t = l > 0 ? clip01(t / l) : 0;
    for (int k = 0; k < 3; k++) { on[k] = s[0][k] + t * ab[k]; d += (p[k] - on[k]) * (p[k] - on[k]); }
    return sqrtf(d);
}

/* La pantaloneta y el borde que cuelga sobre ella no se acercan a ningun hueso de pierna mas de lo que ya esta sin fisica; a los de la
 * otra pierna, ademas, le basta con su propio radio. Los radios salen del modelo en cada pose. */
static void legs(const p6mcloth *c, p6mcloth_state *s, const float (*x0)[3], const p6mcloth_env *e) {
    for (uint32_t i = 0; i < c->nn; i++) {
        if (!c->lower[i] || c->wt[i] <= 0.02f) continue;
        float rest[4], on[3], own = INFINITY;
        for (int j = 0; j < e->nseg; j++) {
            rest[j] = seg_point(x0[i], e->seg[j], on);
            if (rest[j] < own) own = rest[j];
        }
        for (int j = 0; j < e->nseg; j++) {
            float p[3];
            for (int k = 0; k < 3; k++) p[k] = x0[i][k] + s->q[i][k];
            const float d = seg_point(p, e->seg[j], on);
            const float r = rest[j] < own ? rest[j] : own;
            if (d < r && d > 1e-6f) for (int k = 0; k < 3; k++) s->q[i][k] += (p[k] - on[k]) * (r / d - 1);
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
        legs(c, s, x0, e);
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

/* cadera-rodilla y rodilla-tobillo de cada pierna en el esqueleto t1 (huesos 2-4-12 y 3-5-13) */
static int leg_segments(const p6m_model *m, const float *pose, float seg[4][2][3]) {
    static const uint8_t ends[4][2] = { { 2, 4 }, { 4, 12 }, { 3, 5 }, { 5, 13 } };
    if (!m->bones || m->nbones <= 13) return 0;
    for (int j = 0; j < 4; j++)
        for (int e = 0; e < 2; e++) {
            const float *ib = m->bones[ends[j][e]].inv_bind, *P = pose + 16 * (size_t)ends[j][e];
            const float a[9] = { ib[0], ib[1], ib[2], ib[4], ib[5], ib[6], ib[8], ib[9], ib[10] };
            const float t[3] = { -ib[12], -ib[13], -ib[14] };
            float rest[3];
            if (!unskin(a, t, rest)) return 0;
            for (int r = 0; r < 3; r++) seg[j][e][r] = P[r] * rest[0] + P[4 + r] * rest[1] + P[8 + r] * rest[2] + P[12 + r];
        }
    return 4;
}

/* Tras un corte la tela aparece ya caida por su peso, no cayendo (y rebotando) desde cero: parte del
 * equilibrio muelle-gravedad y lo ajusta a las aristas y al cuerpo sin velocidad. */
static void settle(const p6mcloth *c, p6mcloth_state *s, float unit, float winding, const float *pose) {
    const float om = 2 * PI * HZ;
    for (uint32_t i = 0; i < c->nn; i++)
        if (c->wt[i] > 0.02f) s->q[i][1] = 9.81f * unit * c->wt[i] / (om * om);   /* +Y abajo */
    p6mcloth_env e = { .h = 1.0f / SUB_HZ, .unit = unit, .winding = winding, .up = { 0, -1, 0 } };
    e.nseg = leg_segments(c->m, pose, e.seg);
    memset(s->acc, 0, c->nn * sizeof *s->acc);
    for (int j = 0; j < 60; j++) {
        p6mcloth_substep(c, s, (const float (*)[3])s->t, (const float (*)[3])s->acc, &e);
        for (uint32_t i = 0; i < c->nn; i++)
            for (int k = 0; k < 3; k++) s->qv[i][k] *= 0.85f;
    }
}

void p6mcloth_step(const p6mcloth *c, p6mcloth_state *s, const float *pose, uint64_t vblank) {
    if (s->live && vblank == s->seen) return;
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
    if (!reset && !moved) return;
    if (passed > MAX_CATCHUP) { passed = 2; s->moving = 0; }   /* se reanuda tras una pausa */
    s->vblank = vblank;
    s->live = 1;
    if (reset) {
        memcpy(s->t, s->x, c->nn * sizeof *s->t);
        memset(s->q, 0, c->nn * sizeof *s->q);
        memset(s->qv, 0, c->nn * sizeof *s->qv);
        s->moving = 0;
        s->time = (double)vblank / 60.0;
        settle(c, s, unit, winding, pose);
    } else {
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
        const int steps = (int)(dt * SUB_HZ + 0.5f);
        float seg[4][2][3];
        const int nseg = leg_segments(c->m, pose, seg);
        float (*from)[3] = malloc(c->nn * sizeof *from), (*to)[3] = malloc(c->nn * sizeof *to),
              (*at)[3] = malloc(c->nn * sizeof *at);
        if (from && to && at) {
            memcpy(from, s->t, c->nn * sizeof *from);
            memcpy(to, s->x, c->nn * sizeof *to);
            for (int j = 1; j <= steps; j++) {
                const float f = (float)j / (float)steps;
                for (uint32_t i = 0; i < c->nn; i++)
                    for (int k = 0; k < 3; k++) at[i][k] = from[i][k] + (to[i][k] - from[i][k]) * f;
                s->time += dt / (float)steps;
                const float t = (float)fmod(s->time, 3600.0);
                p6mcloth_env e = {
                    .h = dt / (float)steps, .t = t, .unit = unit, .winding = winding,
                    .up = { 0, -1, 0 },               /* en el juego +Y va hacia abajo */
                    .speed = sqrtf(mean[0] * mean[0] + mean[2] * mean[2]),
                    .air = { -mean[0], -mean[1], -mean[2] },   /* sin viento: solo el aire al moverse */
                    .nseg = s->nseg && nseg ? nseg : 0,
                };
                for (int a2 = 0; a2 < e.nseg * 6; a2++)
                    (&e.seg[0][0][0])[a2] = (&s->seg[0][0][0])[a2] + ((&seg[0][0][0])[a2] - (&s->seg[0][0][0])[a2]) * f;
                p6mcloth_substep(c, s, (const float (*)[3])at, (const float (*)[3])s->acc, &e);
            }
            memcpy(s->t, to, c->nn * sizeof *s->t);
        }
        free(from); free(to); free(at);
    }
    s->nseg = leg_segments(m, pose, s->seg);
    for (uint32_t i = 0; i < c->nn; i++) {
        float tg[3], lin[9];
        skin(m, pose, c->vert[i], tg, lin);
        if (!unskin(lin, s->q[i], s->off[i])) memset(s->off[i], 0, sizeof s->off[i]);
    }
    for (uint32_t i = 0; i < c->nd; i++) {
        float *o = s->off[c->nn + i];
        o[0] = o[1] = o[2] = 0;
        for (int v = 0; v < 3; v++)
            if (c->dn[i][v] != UINT32_MAX)
                for (int k = 0; k < 3; k++) o[k] += c->dw[i][v] * s->off[c->dn[i][v]][k];
    }
}

int p6mcloth_node_of(const p6mcloth *c, uint32_t vi) { return vi < c->m->nv ? c->of_vertex[vi] : -1; }
const float *p6mcloth_offsets(const p6mcloth_state *s) { return &s->off[0][0]; }

const float *p6mcloth_offset(const p6mcloth *c, const p6mcloth_state *s, uint32_t vi) {
    if (vi >= c->m->nv || c->of_vertex[vi] < 0) return NULL;
    return s->off[c->of_vertex[vi]];
}
