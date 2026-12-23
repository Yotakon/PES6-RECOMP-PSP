/* PES6PORT -- manga interna (inner) por jugador, elegida en Editar (docs/87). */
#ifndef PES6_INNER_H
#define PES6_INNER_H

#include <stdint.h>

void pes6_inner_init(const char *dir);   /* carga <dir>/inner.txt: un id de jugador por linea */
int  pes6_inner_get(int player);
int  pes6_inner_set(int player, int on); /* guarda; 0 si pudo escribir */
int  pes6_inner_any(void);

/* Piel que tapa el inner: 3/31 (brazo) -> 54 y 34/35 (muñeca) -> 55 (nodo 0x65 de los P6M de PC).
 * Deja en *bits la piel restante y devuelve las categorias del inner (0: nada que tapar). */
uint64_t pes6_inner_split(uint64_t *bits);
/* Color (0xFFBBGGRR) mas repetido de n texeles, agrupados a 4 bits por canal. */
uint32_t pes6_inner_dominant(const uint32_t *texel, uint32_t n);

#endif
