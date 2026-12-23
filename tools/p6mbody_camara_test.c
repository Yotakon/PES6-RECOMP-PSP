/* Girar la camara con el jugador quieto no mueve la tela; correr si (docs/86).
 *   p6mbody_camara_test body.p6m...   Los huesos llegan relativos a la camara, como en el juego. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "p6m.h"
#include "p6mbody.h"

static void mul4(float *o, const float *a, const float *b) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++)
            o[4 * c + r] = a[r] * b[4 * c] + a[4 + r] * b[4 * c + 1] + a[8 + r] * b[4 * c + 2] + a[12 + r] * b[4 * c + 3];
}
static int inv4(float *o, const float *m) {     /* afin */
    const float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (fabsf(det) < 1e-12f) return 0;
    const float r[9] = { (e * i - f * h) / det, (f * g - d * i) / det, (d * h - e * g) / det,
                         (c * h - b * i) / det, (a * i - c * g) / det, (b * g - a * h) / det,
                         (b * f - c * e) / det, (c * d - a * f) / det, (a * e - b * d) / det };
    memcpy(o, r, 12); o[3] = 0; memcpy(o + 4, r + 3, 12); o[7] = 0; memcpy(o + 8, r + 6, 12); o[11] = 0;
    for (int k = 0; k < 3; k++) o[12 + k] = -(o[k] * m[12] + o[4 + k] * m[13] + o[8 + k] * m[14]);
    o[15] = 1;
    return 1;
}

/* la vista del partido capturada en el emulador, girada `yaw` sobre la vertical y desplazada */
static void camera(float *v, float yaw, float pan) {
    static const float base[16] = { -1, 0, 0, 0, 0, .447214f, .894427f, 0, 0, .894427f, -.447214f, 0, 0, 0, 2236.07f, 1 };
    const float ry[16] = { cosf(yaw), 0, -sinf(yaw), 0, 0, 1, 0, 0, sinf(yaw), 0, cosf(yaw), 0, pan, 0, 0, 1 };
    mul4(v, base, ry);
}

/* cm que se desplaza la tela en `frames` cuadros; `give_view` = 0 es el comportamiento anterior */
static float run(pes6_p6mbody *b, const float *world, float spin, float speed, int give_view, int frames,
                 uint32_t who) {
    float *ref = NULL, top = 0;
    for (int f = 0; f < frames; f++) {
        float v[16], rig[19 * 16];
        camera(v, spin * f, 3.0f * spin * 60.0f * f);
        for (int k = 0; k < 19; k++) {
            float w[16];
            memcpy(w, world + 16 * k, sizeof w);
            w[12] += speed * f;
            mul4(rig + 16 * k, v, w);
        }
        const pes6_ge_mesh *m = pes6_p6mbody_mesh_rig(b, -1, ~0ull, NULL, rig, who * 100000u + (uint32_t)f);
        if (!m) return -1;
        pes6_p6mbody_cloth(b, m, who, 0, give_view ? v : NULL, 1000 + (uint64_t)f);
        if (f == 2) { ref = malloc((size_t)m->nv * 32); memcpy(ref, m->v, (size_t)m->nv * 32); }
        if (f > 2)
            for (uint32_t i = 0; i < m->nv; i++) {
                const float *p = m->v + 8 * (size_t)i, *q = ref + 8 * (size_t)i;
                const float d = sqrtf((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) +
                                      (p[2] - q[2]) * (p[2] - q[2])) * 100.0f / 419.515f;
                if (d > top) top = d;
            }
    }
    free(ref);
    return top;
}

int main(int argc, char **argv) {
    setenv("PES6_CLOTH_SYNC", "1", 1);
    int fails = 0;
    float worst_still = 0, worst_old = 0, least_run = 1e9f;
    for (int a = 1; a < argc; a++) {
        char err[200];
        p6m_model M;
        pes6_p6mbody *b = NULL;
        if (p6m_file_load(argv[a], &M, err, sizeof err) || pes6_p6mbody_load(argv[a], &b, err, sizeof err)) {
            fprintf(stderr, "FAIL %s: %s\n", argv[a], err); fails++; continue;
        }
        const float c = 263.0f / 2048.0f;
        float world[19 * 16] = {0};
        for (uint32_t i = 0; i < M.nbones; i++) {
            int k = -1;
            if (sscanf(M.bones[i].name, "t1_%d", &k) != 1 || k < 0 || k >= 19) continue;
            float *L = world + 16 * k;
            inv4(L, M.bones[i].inv_bind);
            for (int col = 0; col < 3; col++) for (int r = 0; r < 3; r++) L[4 * col + r] *= c * 2048.0f;
            for (int r = 0; r < 3; r++) L[12 + r] *= c;
        }
        /* mitad de vuelta en 6 s con el jugador quieto; luego corriendo a ~6 m/s */
        const float still = run(b, world, 3.14159f / 360.0f, 0, 1, 360, 1);
        const float old = run(b, world, 3.14159f / 360.0f, 0, 0, 360, 2);
        const float moving = run(b, world, 0, 5.5f, 1, 120, 3);
        if (still < 0 || still > 0.05f || (old > 0 && moving < 1.0f)) {   /* old = 0: cuerpo sin tela */
            fprintf(stderr, "FAIL %s: girando %.3f cm, corriendo %.2f cm\n", argv[a], still, moving);
            fails++;
        }
        if (still > worst_still) worst_still = still;
        if (old > worst_old) worst_old = old;
        if (old > 0 && moving < least_run) least_run = moving;
        if (old == 0) printf("sin tela: %s\n", argv[a]);
        pes6_p6mbody_free(b);
        p6m_model_free(&M);
    }
    printf("%s: %d cuerpo(s); camara girando: antes hasta %.2f cm, ahora hasta %.3f cm; corriendo al menos %.2f cm\n",
           fails ? "FAIL" : "PASS", argc - 1, worst_old, worst_still, least_run);
    return fails != 0;
}
