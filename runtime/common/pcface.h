/* PES6PORT — caras y pelos .bin de PES 6 PC (Kitserver) a P6M1, en el propio telefono (docs/49). */
#ifndef PES6_PCFACE_H
#define PES6_PCFACE_H

/* Convierte los .bin de PC de <mods>/faces y <mods>/hair (y de cada <mods>/<version>/...) en
 * .mesh, .morf y .png junto a ellos, y cambia en map.txt "x.bin" por "x.mesh". Devuelve cuantos
 * convirtio; en *failed, cuantos .bin no eran de PC o no se pudieron escribir. */
int pes6_pcface_convert(const char *mods, int *failed);
/* Convierte un unico .bin a <out_stem>.mesh/.morf/.png; 1 ok, -1 error. */
int pes6_pcface_convert_bin(const char *in_bin, const char *out_stem);

#endif
