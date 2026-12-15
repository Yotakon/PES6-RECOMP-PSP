/* PES6PORT — balones de PES 6 PC (Ballserver) a P6M1, en el propio telefono (docs/45). */
#ifndef PES6_PCBALL_H
#define PES6_PCBALL_H

/* Convierte los modelos .bin de PC que usan los map.txt de <mods>/balls (y de cada <mods>/<version>/balls)
 * en .mesh junto a ellos (balls/mdl) y cambia en map.txt "x.bin" por "x.mesh". Devuelve cuantos convirtio;
 * en *failed, cuantos modelos no se pudieron leer o escribir (los .bin del propio PSP se dejan). */
int pes6_pcball_convert(const char *mods, int *failed);

#endif
