/* PES6PORT — mallas del mod en contenedor propio P6M1 (caras/pelo de 2021).
 *
 * Formato (ver docs/49-cara-2021-pes6.md):
 *   "P6M1" u32 version=1 u32 nverts u32 ntris
 *   vertice 32 B: f32 x,y,z,u,v,nx,ny,nz
 *   triangulo 12 B: u32 a,b,c
 * Rígido: sin pesos; cada malla va a un hueso (cara/pelo -> cabeza).
 * La textura va aparte: <nombre>.png (RGBA; el .pam de antes sigue valiendo).
 */
#ifndef PES6_MESH_H
#define PES6_MESH_H

#include <stdint.h>

#define PES6_MORPHS 15   /* gestos de una cara: los mismos en PC, PS2 y PSP */

typedef struct pes6_mesh {
    float *v;            /* 8 floats por vértice */
    uint32_t nv;
    uint32_t *idx;       /* 3 índices por triángulo */
    uint32_t nt;
    uint32_t part[3];    /* triangulos de ojos, cuencas y boca, al final y en ese orden; cada
                          * pieza se pinta con la textura que el juego pone a la suya */
    int id;              /* id de jugador si el nombre es <id>.mesh, si no -1 */
    int is_hair;         /* viene de hair/: no es la cabeza de nadie */
    int alpha;           /* pelo: tarjetas con alfa (alpha test al dibujar) */
    float *morph;        /* <nombre>.morf: PES6_MORPHS * nv * 3 desplazamientos, o NULL */
    const struct pes6_mesh *hair;   /* hair/ o <nombre>_pelo.mesh, dibujada en el mismo sitio */
    uint32_t *px;        /* textura en memoria (.bin de PC); NULL: <nombre>.png */
    int tw, th;
    char path[512];
} pes6_mesh;

/* Carga un .mesh; 0 = bien. */
int pes6_mesh_load(const char *path, pes6_mesh *m);
void pes6_mesh_free(pes6_mesh *m);

/* Recorre las carpetas faces y hair de los mods (ficheros .mesh) y devuelve cuantos cargo
 * y las deja en memoria (el dibujo se engancha después). */
int pes6_mesh_scan(const char *mods);
int pes6_mesh_count(void);
const pes6_mesh *pes6_mesh_get(int i);
/* La malla de un jugador (id de la ficha, de <id>.mesh o de map.txt), o NULL. */
const pes6_mesh *pes6_mesh_for_player(int id);

/* Textura del mesh (<nombre>.png, o .pam) tal cual (0xAABBGGRR texels); deja su tamano
 * en *w, *h y devuelve NULL si no hay. Se lee una vez y se guarda. */
const uint32_t *pes6_mesh_texture(const pes6_mesh *m, int *w, int *h);

#endif
