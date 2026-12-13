/* vifdump: vuelca un modelo VIF de PS2 usando el MISMO lector que el port (runtime/common/vif.c)
 * para compararlo con el lector Python (kitserver11/tools/pes6_port/pes6_ps2model.py) sin el telefono.
 *
 * Uso: vifdump <fichero.vif|.bin> [trozo] [nverts]
 *   imprime por trozo: nodo, n1/n2, grupos, y los nverts primeros vertices con su direccion VU.
 *
 * Compilar: clang -O1 -Iruntime/common -o vifdump tools/vif/vifdump.c runtime/common/vif.c -lz
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vif.h"

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "uso: %s <modelo.vif|.bin> [trozo] [nverts]\n", argv[0]);
        return 2;
    }
    const int only = argc > 2 ? atoi(argv[2]) : -1;
    const int nshow = argc > 3 ? atoi(argv[3]) : 4;
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc((size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fprintf(stderr, "no puedo leer\n"); return 1; }
    fclose(f);

    pes6_vif_model m;
    if (pes6_vif_load_entry(buf, (size_t)n, 0, &m) != 0) {
        fprintf(stderr, "error: %s\n", m.err);
        return 1;
    }
    printf("modelo: %d trozos, tabla2 %d pares\n", m.nchunks, m.t2_count);
    for (int ci = 0; ci < m.nchunks; ci++) {
        const pes6_vif_chunk *ch = &m.chunks[ci];
        if (only >= 0 && ci != only) continue;
        printf("trozo %d: nodo %d cat %d n1 %d n2 %d lista:", ci, ch->node, ch->cat, ch->n1, ch->n2);
        for (int k = 0; k < ch->n1 + ch->n2; k++) printf(" %d", ch->bone_list ? ch->bone_list[k] : -1);
        printf("  grupos %d verts %d idx %d runs %d\n", ch->ngroups, ch->nverts, ch->nidx, ch->nruns);
        for (int g = 0; g < ch->ngroups && g < 6; g++)
            printf("  grupo %d: addr %d..%d nverts %d nw %d ranuras %d %d %d %d\n", g,
                   ch->groups[g].start, ch->groups[g].end, ch->groups[g].nverts, ch->groups[g].nweights,
                   ch->groups[g].slots[0], ch->groups[g].slots[1], ch->groups[g].slots[2], ch->groups[g].slots[3]);
        for (int v = 0; v < ch->nverts && v < nshow; v++) {
            const pes6_vif_vert *p = &ch->verts[v];
            printf("  v%d addr %d pos (%d %d %d) nrm (%d %d %d) uv (%d %d) nw %d w %d %d %d %d\n", v, p->addr,
                   p->pos[0], p->pos[1], p->pos[2], p->nrm[0], p->nrm[1], p->nrm[2], p->uv[0], p->uv[1],
                   p->nw, p->w[0], p->w[1], p->w[2], p->w[3]);
        }
    }
    pes6_vif_free(&m);
    free(buf);
    return 0;
}
