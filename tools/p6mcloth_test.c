/* Prueba host del camino del juego de la fisica de tela (docs/86).
 *   p6mcloth_test cuerpo.p6m [...]                 todos los cuerpos con una pose que corre y frena
 *   p6mcloth_test --pose cuerpo.p6m pose.bin OUT   poses dadas (u32 n, u32 huesos, n*huesos*16 floats,
 *                                                  una cada 2 vblanks); escribe pos y desplazamientos */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "p6mcloth.h"

static void frame_out(const p6mcloth *c, const p6mcloth_state *st, const p6m_model *m, FILE *out) {
    for (uint32_t i = 0; i < m->nv; i++) {
        float d[3] = { 0, 0, 0 };
        const float *o = p6mcloth_offset(c, st, i);
        if (o) memcpy(d, o, sizeof d);
        fwrite(d, 4, 3, out);
    }
}

int main(int argc, char **argv) {
    p6m_model m;
    char err[200];
    if (argc == 6 && !strcmp(argv[1], "--pose")) {
        if (p6m_file_load(argv[2], &m, err, sizeof err)) return 2;
        p6mcloth_subdivide(&m);
        p6mcloth *c = p6mcloth_build(&m, atoi(argv[5]));
        p6mcloth_state *st = p6mcloth_state_new(c);
        FILE *in = fopen(argv[3], "rb"), *out = fopen(argv[4], "wb");
        uint32_t h[2];
        if (!in || !out || fread(h, 4, 2, in) != 2 || h[1] != m.nbones) return 2;
        fwrite(&m.nv, 4, 1, out);
        fwrite(m.pos, 4, 3 * (size_t)m.nv, out);
        float *pose = malloc(h[1] * 64);
        for (uint32_t f = 0; f < h[0] && fread(pose, 64, h[1], in) == h[1]; f++) {
            p6mcloth_step(c, st, pose, 1000 + 2 * f);
            frame_out(c, st, &m, out);
        }
        fclose(out);
        return 0;
    }
    int files = 0, fails = 0;
    float top = 0;
    for (int a = 1; a < argc; a++) {
        if (p6m_file_load(argv[a], &m, err, sizeof err)) { printf("FAIL %s: %s\n", argv[a], err); fails++; continue; }
        files++;
        p6mcloth_subdivide(&m);
        for (int loose = 0; loose < 2; loose++) {
            p6mcloth *c = p6mcloth_build(&m, loose);
            if (!c) continue;
            p6mcloth_state *st = p6mcloth_state_new(c);
            float *pose = calloc(m.nbones, 64);
            for (int f = 0; f < 240; f++) {
                const float z = f < 60 ? 0 : f < 180 ? (f - 60) / 60.0f * 5.0f * 419.515f * 0.5f : 5.0f * 419.515f;
                for (uint32_t b = 0; b < m.nbones; b++) {
                    float *P = pose + 16 * b;
                    P[0] = 0.5f; P[5] = -0.5f; P[10] = 0.5f; P[14] = z; P[15] = 1;
                }
                p6mcloth_step(c, st, pose, 1000 + f);
                const float *q = p6mcloth_q(st);
                for (uint32_t i = 0; i < p6mcloth_nodes(c); i++) {
                    const float l = sqrtf(q[3 * i] * q[3 * i] + q[3 * i + 1] * q[3 * i + 1] + q[3 * i + 2] * q[3 * i + 2]);
                    const float cm = l / (0.5f * 419.515f) * 100;
                    /* el tope de 14 cm es blando; la colision dura puede empujar hasta el
                     * margen de piel (0,75 u = 0,358 cm con la escala 0,5 de esta prueba). */
                    if (!isfinite(l) || cm > 14.01f * p6mcloth_node_weight(c, i) + 0.36f) fails++;
                    if (cm > top) top = cm;
                }
            }
            free(pose);
            p6mcloth_state_free(st);
            p6mcloth_free(c);
        }
        p6m_model_free(&m);
    }
    printf("cuerpos %d; movimiento max %.2f cm; fallos %d\n", files, top, fails);
    return fails != 0;
}
