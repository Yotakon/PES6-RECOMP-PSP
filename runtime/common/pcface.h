/* PES6PORT — caras y pelos .bin de PES 6 PC (Kitserver) a P6M1, en el propio telefono (docs/49). */
#ifndef PES6_PCFACE_H
#define PES6_PCFACE_H

/* Convierte los .bin de PC de <mods>/faces y <mods>/hair (y de cada <mods>/<version>/...) en
 * .mesh, .morf y .png junto a ellos, y cambia en map.txt "x.bin" por "x.mesh". Devuelve cuantos
 * convirtio; en *failed, cuantos .bin no eran de PC o no se pudieron escribir. */
int pes6_pcface_convert(const char *mods, int *failed);

#include "mesh.h"

/* 1 si el archivo es un .bin de cara o pelo de PC (no del juego). */
int pes6_pcface_is_pc(const char *path);
/* Carga un .bin de PC directamente como malla, con gestos, piezas y textura; 0 = bien. */
int pes6_pcface_mesh(const char *path, pes6_mesh *m);

#endif
