/* PES6PORT - densidad UV de un par de ojos: d u/dz y d v/dy por lado (z <= 0 / z > 0), ajustando
 * (u, v) = lineal(x, y, z) sobre sus vertices. v: x, y, z (unidades int16 del GE), u, v. */
#ifndef PES6_EYE_UV_H
#define PES6_EYE_UV_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

static inline void pes6_eye_uv_density(const float *v, uint32_t nv, uint32_t stride, float d[2][2]) {
    for (int lado = 0; lado < 2; lado++) {
        double A[4][6] = {{0}};
        for (uint32_t i = 0; i < nv; i++) {
            const float *p = v + (size_t)i * stride;
            if ((p[2] > 0) != lado) continue;
            const double r[6] = { p[0], p[1], p[2], 1.0, p[3], p[4] };
            for (int a = 0; a < 4; a++) for (int b = 0; b < 6; b++) A[a][b] += r[a] * r[b];
        }
        int ok = 1;
        for (int c = 0; c < 4 && ok; c++) {
            int m = c;
            for (int a = c + 1; a < 4; a++) if (fabs(A[a][c]) > fabs(A[m][c])) m = a;
            if (fabs(A[m][c]) < 1e-9) { ok = 0; break; }
            for (int b = 0; b < 6; b++) { const double t = A[c][b]; A[c][b] = A[m][b]; A[m][b] = t; }
            for (int a = 0; a < 4; a++) if (a != c) {
                const double f = A[a][c] / A[c][c];
                for (int b = c; b < 6; b++) A[a][b] -= f * A[c][b];
            }
        }
        d[lado][0] = ok ? (float)(A[2][4] / A[2][2]) : 0.0f;   /* du/dz */
        d[lado][1] = ok ? (float)(A[1][5] / A[1][1]) : 0.0f;   /* dv/dy */
    }
}
#endif
