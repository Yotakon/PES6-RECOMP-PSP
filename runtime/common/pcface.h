/* PES6PORT — caras y pelos .bin de PES 6 PC (Kitserver) a P6M, en el propio telefono (docs/49). */
#ifndef PES6_PCFACE_H
#define PES6_PCFACE_H

/* Mejoras de compatibilidad PES 6 PC/P6M1 (activas por defecto; env.txt PES6_PCFACE_*=0 las apaga):
 *  PART3      escribe MATL.flags P6M_MATF_PART3 (part[3] por ranuras con texturas del juego)
 *  HAIR_P6M1  escribe MATL.flags P6M_MATF_HAIR_P6M1 + blend (pelo a dos pasadas como P6M1)
 *  MAP_MERGE  une cara+pelo por faces/map.txt y hair/map.txt en una sola cabeza <id>.p6m */
enum { PES6_PCFACE_PART3 = 1u << 0,
       PES6_PCFACE_HAIR_P6M1 = 1u << 1,
       PES6_PCFACE_MAP_MERGE = 1u << 2 };
unsigned pes6_pcface_opciones(void);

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
