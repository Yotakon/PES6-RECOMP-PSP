/* PES6PORT -- puente P6M -> mallas del GE para estadios nativos (docs/58, docs/P6M_FORMAT.md).
 *
 * Carga `stadium_XX_slotNN.p6m` del indice assets.c y los convierte a pes6_ge_mesh
 * (GEOM+MATL+TEX embebidos), agrupados por textura+estado de dibujo y con uid estable para
 * que el GE los guarde una vez en buffers fijos (Vulkan). Se selecciona un estadio por
 * indice PS2; el GE lo dibuja en la escena 3D con la camara del juego.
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
    struct p6mesh_crowd { int mesh; uint8_t side, pal; int8_t fix; } *crowd;  /* publico; fix >= 0: cuadro fijo */
    int ncrowd, capcrowd;
    struct p6mesh_stripes { uint32_t *src, *px; int n, mesh; uint8_t lo, hi; uint32_t key; } *stripes;
    int nstripes;                                   /* franjas del cesped (0x2724) */
    int ntris, nsections;
} p6mesh_set;

/* Carga las mallas del estadio `stadium` (slot 8 principal, 11 auxiliar, 0..7 publico,
 * 9..10 vallas del paquete PS2 base+10, separado del modelo base+8) del banco assets y
 * las convierte a pes6_ge_mesh. Las vallas sin textura en PS2 no se inventan. 1 si hay alguna. */
int pes6_p6mesh_load_stadium(p6mesh_set *s, int stadium);
/* Carga una variante PS2 concreta (0 dia despejado, 1 dia lluvia, 2 dia nieve...); si no
 * existe cae a la 0. */
int pes6_p6mesh_load_variant(p6mesh_set *s, int stadium, int variant);
void pes6_p6mesh_free(p6mesh_set *s);

/* Registra el callback de escena en la GE y prepara el estado. */
void pes6_p6mesh_init(void);
/* 1 si el banco assets trae la malla principal del estadio `stadium`. */
int pes6_p6mesh_has_stadium(int stadium);
/* Pide a la GE usar el estadio nativo `stadium` (-1: volver al del juego). */
void pes6_p6mesh_select(int stadium);

/* Mallas del estadio activo con la visibilidad, publico, pantalla y vallas ya actualizados
 * para este cuadro (la misma salida que usa el callback de escena del GE). `camera` es la
 * vista 4x3 empaquetada como la pasa ge.c (columnas 0..2 y traslacion). */
const pes6_ge_mesh *pes6_p6mesh_scene(const float camera[12], int *count);

#endif
