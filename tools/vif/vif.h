/* PES6PORT — lector de modelos de PS2 en VIF (carga, no dibujo).
 *
 * Los cuerpos (y otras piezas) de PES 6 PS2 guardan la malla como cadenas de
 * paquetes VIF1 dentro de cada trozo del bloque: UNPACK V4/V3/V2-16 con
 * STCYCL, grupos de vertices con sus direcciones en la memoria de la VU1 y una
 * tabla de indices de 16 bits con el bit ADC. Esto lo lee al cargar el host y lo
 * deja en arrays normales; el dibujo lo hara el que lo use (GE / backend).
 *
 * Formato (medido con tools/pes6_ps2model.py y docs/modelos_ps2_vif.md):
 *   bloque  03 00 FF FF; +0x24 tabla de trozos; +0x38 n nodos; +0x3C offset.
 *   trozo   0xB0 cabecera; desde +0xB0 la cadena VIF; +0x34 indice de nodo;
 *           +0x43 categoria; +0x10 numero de indices.
 *   grupo   UNPACK V4-16 (0,0,inicio,fin) + UNPACK V4-16 (matrices) y
 *           UNPACK V2-16 (vertices, 2*(huesos-1)). Vertice = 4 quadwords:
 *           posicion V3-16, normal V3-16, pesos (2..4 valores de 12 bits) y
 *           UV V2-16 (4096 = 1,0; puede repetir textura).
 *   indices UNPACK V4-16 con cl=wl=1; u16 = direccion + bit 15 ADC (1 = no
 *           dibuja el triangulo que acaba en ese vertice).
 *
 * No sabe nada del juego: no mapea huesos ni texturas. Los pesos son los del
 * fichero (suman 4095) y las direcciones de matriz son las de la VU1, para que
 * el que lo cargue las traduzca a su esqueleto.
 */
#ifndef PES6_VIF_H
#define PES6_VIF_H

#include <stddef.h>
#include <stdint.h>

#define PES6_VIF_MAX_W 4            /* valores de peso por vertice (1..4) */

typedef struct {
    int addr;                       /* direccion en la VU1 (quadwords) */
    int16_t pos[3];
    int16_t nrm[3];
    int16_t uv[2];
    uint16_t w[PES6_VIF_MAX_W];
    uint8_t nw;                     /* cuantos valores de w son validos */
} pes6_vif_vert;

typedef struct {
    int start, end;                 /* quadwords de la VU1 (inicio, fin) */
    int nverts;
    int nweights;                   /* campo del fichero: 0/2/4/6 */
    int nbones;                     /* 1..4 */
    uint32_t bones[PES6_VIF_MAX_W]; /* direcciones de las matrices en la VU1 */
    int slots[PES6_VIF_MAX_W];      /* ranura de cada matriz: (direccion - bone_base) / 4 */
    int first_vert, vert_count;     /* rango en el array del trozo */
} pes6_vif_group;

typedef struct {
    int first, count;               /* indices en el array del trozo */
} pes6_vif_run;

typedef struct {
    int node;                       /* indice en la tabla de nodos (+0x34) */
    int bone_base;                  /* VU1: donde empiezan las matrices del trozo (fin de la cabecera raiz) */
    int n1, n2;                     /* huesos de tabla 1 y de tabla 2 (+0x1C,+0x24) */
    uint16_t *bone_list;            /* lista de +0x90: n1 indices de tabla 1 y luego n2 de tabla 2 */
    int node_id;                    /* id del nodo (p. ej. 0x65), -1 si no se sabe */
    int cat;                        /* categoria (+0x43) */
    pes6_vif_group *groups;
    int ngroups;
    pes6_vif_vert *verts;
    int nverts;
    int16_t *vgroup;                /* grupo de cada vertice (indice en groups), -1 si ninguno */
    int *idx;                       /* direcciones de vertice; bit 15 = ADC */
    int nidx;
    pes6_vif_run *runs;             /* rachas con la paridad ya aplicada */
    int nruns;
    int *run_idx;                   /* indices de vertice de todas las rachas */
    int nrun_idx;
    int ntris;
} pes6_vif_chunk;

typedef struct {
    pes6_vif_chunk *chunks;
    int nchunks;
    int t2_count;                   /* matrices locales de tabla 2 (+0x14) */
    int16_t *t2_pair;               /* t2_count pares (marco, padre) en +0x18 */
    float *t2_local;                /* t2_count matrices 4x4 en +0x1C */
    int nodes[64];
    int nnodes;
    char err[128];                  /* vacio si todo fue bien */
} pes6_vif_model;

/* Lee un bloque de modelo de PS2 (el que empieza por 03 00 FF FF). Devuelve 0
 * y llena `m`; -1 y deja el motivo en m->err. Liberar con pes6_vif_free. */
int pes6_vif_load(const uint8_t *data, size_t size, pes6_vif_model *m);

/* Igual, pero acepta tambien la entrada completa de un AFS de PS2: la envuelta
 * zlib (cabecera de 0x20) y el contenedor de N bloques. `block` elige el bloque
 * (0 = LOD alto de cuerpos y caras). */
int pes6_vif_load_entry(const uint8_t *data, size_t size, int block, pes6_vif_model *m);
void pes6_vif_free(pes6_vif_model *m);

/* Numero de triangulos de una racha (len - 2; 0 si es demasiado corta). */
static inline int pes6_vif_run_tris(const pes6_vif_run *r) {
    return r->count > 2 ? r->count - 2 : 0;
}

#endif
