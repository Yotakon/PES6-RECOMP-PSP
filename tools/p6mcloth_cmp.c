/* Compara p6mcloth con la vista previa en Python, paso a paso y con las mismas entradas.
 *   p6mcloth_cmp cuerpo.p6m volcado.bin camisa_por_fuera(0|1)
 * Volcado: u32 n, pos[n][3], peso[n]; por paso: t, velocidad, aire[3], x0[n][3], acc[n][3], q[n][3]. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "p6mcloth.h"

#define S 419.515f

int main(int argc, char **argv) {
    p6m_model m;
    char err[200];
    FILE *f = argc > 3 ? fopen(argv[2], "rb") : NULL;
    if (!f || p6m_file_load(argv[1], &m, err, sizeof err)) return 2;
    p6mcloth_subdivide(&m);
    p6mcloth *c = p6mcloth_build(&m, atoi(argv[3]));
    p6mcloth_state *st = p6mcloth_state_new(c);
    uint32_t n;
    if (fread(&n, 4, 1, f) != 1) return 2;
    float (*pos)[3] = malloc(n * 12), (*x)[3] = malloc(n * 12), (*a)[3] = malloc(n * 12), (*q)[3] = malloc(n * 12);
    float *wt = malloc(n * 4);
    if (fread(pos, 12, n, f) != n || fread(wt, 4, n, f) != n) return 2;
    const uint32_t nn = p6mcloth_nodes(c);
    uint32_t *map = malloc(nn * 4);
    float (*cx)[3] = calloc(nn, 12), (*ca)[3] = calloc(nn, 12);
    float dw = 0;
    uint32_t found = 0, moving = 0;
    for (uint32_t i = 0; i < nn; i++) {
        const float *p = m.pos + 3 * p6mcloth_node_vertex(c, i);
        float best = 1e9f;
        for (uint32_t j = 0; j < n; j++) {
            const float d = fabsf(p[0] - pos[j][0]) + fabsf(p[1] - pos[j][1]) + fabsf(p[2] - pos[j][2]);
            if (d < best) { best = d; map[i] = j; }
        }
        if (best > 0.05f) { map[i] = UINT32_MAX; continue; }
        const float d = fabsf(p6mcloth_node_weight(c, i) - wt[map[i]]);
        if (d > dw) dw = d;
    }
    for (uint32_t j = 0; j < n; j++) {
        if (wt[j] <= 0.02f) continue;
        moving++;
        for (uint32_t i = 0; i < nn; i++) if (map[i] == j) { found++; break; }
    }
    float head[5], last = 0, worst = 0, top = 0;
    int steps = 0;
    while (fread(head, 4, 5, f) == 5 && fread(x, 12, n, f) == n && fread(a, 12, n, f) == n && fread(q, 12, n, f) == n) {
        for (uint32_t i = 0; i < nn; i++) {
            if (map[i] == UINT32_MAX) {       /* manga que la previa ocultaba: quieta */
                memcpy(cx[i], m.pos + 3 * p6mcloth_node_vertex(c, i), 12);
                continue;
            }
            memcpy(cx[i], x[map[i]], 12);
            for (int k = 0; k < 3; k++) ca[i][k] = -a[map[i]][k];   /* la previa guarda la inercia, ya negada */
        }
        p6mcloth_env e = { .h = steps ? head[0] - last : head[0], .t = head[0], .unit = S, .speed = head[1],
                           .winding = 1, .up = { 0, 1, 0 }, .air = { head[2], head[3], head[4] } };
        p6mcloth_substep(c, st, (const float (*)[3])cx, (const float (*)[3])ca, &e);
        last = head[0];
        const float *mine = p6mcloth_q(st);
        for (uint32_t i = 0; i < nn; i++) {
            if (map[i] == UINT32_MAX) continue;
            float d = 0, l = 0;
            for (int k = 0; k < 3; k++) {
                d += (mine[3 * i + k] - q[map[i]][k]) * (mine[3 * i + k] - q[map[i]][k]);
                l += q[map[i]][k] * q[map[i]][k];
            }
            if (sqrtf(d) > worst) worst = sqrtf(d);
            if (sqrtf(l) > top) top = sqrtf(l);
        }
        steps++;
    }
    printf("puntos con tela %u de %u; peso distinto max %.4f; pasos %d; movimiento max %.2f cm; diferencia max %.4f cm\n",
           found, moving, dw, steps, top / S * 100, worst / S * 100);
    return 0;
}
