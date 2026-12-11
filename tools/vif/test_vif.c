/* Prueba del lector VIF del port: lee un bloque de modelo de PS2 ya extraido y
 * saca las mismas cuentas que tools/pes6_ps2model.py (modelos_ps2_vif.md).
 *
 *   clang -O2 -Wall -Wextra -o test_vif test_vif.c ../../runtime/common/vif.c
 *   ./test_vif bloque.bin [salida.obj]
 *
 * Referencia (PS2 0_text, modelo 71, bloque 0 = LOD alto):
 *   87 trozos, 366 grupos, 3820 vertices, 1055 rachas, 4622 triangulos,
 *   nweights {0:108, 2:164, 4:73, 6:21}.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../runtime/common/vif.h"

static unsigned char *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return NULL; }
    unsigned char *p = malloc((size_t)n);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); fclose(f); return NULL; }
    fclose(f);
    *size = (size_t)n;
    return p;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "uso: %s bloque.bin [salida.obj]\n", argv[0]);
        return 2;
    }
    size_t size = 0;
    unsigned char *data = read_file(argv[1], &size);
    if (!data) { fprintf(stderr, "no puedo leer %s\n", argv[1]); return 1; }
    pes6_vif_model m;
    if (pes6_vif_load_entry(data, size, 0, &m) != 0) {
        fprintf(stderr, "ERROR: %s\n", m.err);
        free(data);
        return 1;
    }
    int groups = 0, verts = 0, runs = 0, tris = 0, hist[7] = { 0 };
    for (int i = 0; i < m.nchunks; i++) {
        const pes6_vif_chunk *c = &m.chunks[i];
        groups += c->ngroups;
        verts += c->nverts;
        runs += c->nruns;
        tris += c->ntris;
        for (int g = 0; g < c->ngroups; g++) {
            int nw = c->groups[g].nweights;
            if (nw >= 0 && nw < 7) hist[nw]++;
        }
    }
    printf("bloque %zu B, %d nodos, %d trozos, %d grupos, %d vertices, %d rachas, %d triangulos\n",
           size, m.nnodes, m.nchunks, groups, verts, runs, tris);
    printf("nweights:");
    for (int i = 0; i < 7; i++) if (hist[i]) printf(" %d:%d", i, hist[i]);
    printf("\n");
    for (int i = 0; i < m.nchunks && i < 12; i++) {
        const pes6_vif_chunk *c = &m.chunks[i];
        printf("  trozo %2d nodo=%d (0x%X) cat=%2d grupos=%d verts=%d rachas=%d tris=%d\n",
               i, c->node, c->node_id, c->cat, c->ngroups, c->nverts, c->nruns, c->ntris);
    }

    if (argc >= 3) {
        FILE *o = fopen(argv[2], "w");
        if (!o) { fprintf(stderr, "no puedo escribir %s\n", argv[2]); pes6_vif_free(&m); free(data); return 1; }
        fprintf(o, "# VIF: %s\n", argv[1]);
        int base = 0;
        for (int i = 0; i < m.nchunks; i++) {
            const pes6_vif_chunk *c = &m.chunks[i];
            fprintf(o, "# trozo %d nodo 0x%X cat %d\n", i, c->node_id, c->cat);
            for (int v = 0; v < c->nverts; v++)
                fprintf(o, "v %d %d %d\n", c->verts[v].pos[0], c->verts[v].pos[1], c->verts[v].pos[2]);
            for (int v = 0; v < c->nverts; v++)
                fprintf(o, "vt %.5f %.5f\n", c->verts[v].uv[0] / 4096.0, 1.0 - c->verts[v].uv[1] / 4096.0);
            for (int r = 0; r < c->nruns; r++) {
                const pes6_vif_run *run = &c->runs[r];
                for (int k = 0; k + 2 < run->count; k++) {
                    int a = base + c->run_idx[run->first + k];
                    int b2 = base + c->run_idx[run->first + k + 1];
                    int d = base + c->run_idx[run->first + k + 2];
                    if (k & 1) { int t = a; a = b2; b2 = t; }   /* tira: la cara alterna */
                    fprintf(o, "f %d/%d %d/%d %d/%d\n", a + 1, a + 1, b2 + 1, b2 + 1, d + 1, d + 1);
                }
            }
            base += c->nverts;
        }
        fclose(o);
        printf("escrito %s\n", argv[2]);
    }
    pes6_vif_free(&m);
    free(data);
    return 0;
}
