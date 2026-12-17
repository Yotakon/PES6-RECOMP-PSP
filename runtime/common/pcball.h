/* PES6PORT — balones de PES 6 PC (Ballserver) a P6M, en el propio telefono (docs/45). */
#ifndef PES6_PCBALL_H
#define PES6_PCBALL_H

#include <stddef.h>

/* Convierte los modelos .bin de PC que usan los map.txt de <mods>/balls (y de cada <mods>/<version>/balls)
 * a un .p6m por balón, con el nombre del selector convertido a <mapdir>/mdl/<nombre>.p6m y su textura
 * embebida; deja intacto el modelo original y apunta el map.txt de salida a ese .p6m. */
int pes6_pcball_convert(const char *mods, int *failed);
/* Convierte un .bin de PC a un .p6m concreto: 1 ok, 0 no es de PC, -1 error. */
int pes6_pcball_convert_bin(const char *in_bin, const char *out_p6m);

/* Ayudantes para el menu de conversion: detectar/countar un map de balones y procesarlo desde
 * in_root relativamente a map_rel (y sacar los .p6m+map a out_root). */
int pes6_pcball_is_map(const char *path);
int pes6_pcball_count_map(const char *path);
int pes6_pcball_convert_map_file(const char *in_root, const char *map_rel, const char *out_root,
                                 int *done, int *failed, char *last, size_t lastlen);

#endif
