/* PES6PORT — caras y pelos .bin de PES 6 PC (Kitserver) a P6M, en el propio telefono (docs/49). */
#ifndef PES6_PCFACE_H
#define PES6_PCFACE_H

/* Convierte los .bin de PC de <mods>/faces y <mods>/hair (y de cada <mods>/<version>/...) en
 * un unico .p6m junto a ellos (GEOM + MATL + TEX embebida + MORPH), y cambia en map.txt
 * "x.bin" por "x.p6m". Devuelve cuantos convirtio; en *failed, cuantos .bin no eran de PC o no
 * se pudieron escribir. */
int pes6_pcface_convert(const char *mods, int *failed);
/* Convierte un unico .bin a <out_stem>.p6m; 1 ok, -1 error. */
int pes6_pcface_convert_bin(const char *in_bin, const char *out_stem);
/* Cara + pelo (hair_bin puede ser NULL) en una sola cabeza <out_stem>.p6m; 1 ok, 2 ok sin el pelo (no se leyo), -1 error. */
int pes6_pcface_convert_head(const char *face_bin, const char *hair_bin, const char *out_stem);

#endif
