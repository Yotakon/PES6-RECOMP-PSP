/* PES6PORT -- puente P6PAK (assets nativos) -> mallas del GE (Fase 2, docs/58).
 *
 * Convierte las mallas P6M2 y texturas P6TX del banco assets/ a pes6_ge_mesh,
 * listas para el rasterizador nativo (ge.c). Se selecciona un estadio por indice
 * PS2; el GE lo dibuja en la escena 3D con la camara del juego.
 */
#ifndef PES6_P6MESH_H
#define PES6_P6MESH_H

#include <stdint.h>
#include "ge.h"

typedef struct {
    pes6_ge_mesh *m;
    int n, cap;
    float **vv;      int nvv, capv;
    uint32_t **idxv; int nidx, capidx;
    uint32_t **colv; int ncol, capcol;
    struct p6mesh_tex { uint32_t id; uint32_t *px; int w, h; } *texs;
    int ntexs;
    int ntris, nsections;
} p6mesh_set;

/* Carga las mallas del estadio `stadium` (slots 8 principal, 0..7 publico,
 * 9..10 vallas) del banco assets y las convierte a pes6_ge_mesh. 1 si hay alguna. */
int pes6_p6mesh_load_stadium(p6mesh_set *s, int stadium);
void pes6_p6mesh_free(p6mesh_set *s);

/* Registra el callback de escena en la GE y prepara el estado. */
void pes6_p6mesh_init(void);
/* 1 si el banco assets trae la malla principal del estadio `stadium`. */
int pes6_p6mesh_has_stadium(int stadium);
/* Pide a la GE usar el estadio nativo `stadium` (-1: volver al del juego). */
void pes6_p6mesh_select(int stadium);

#endif
