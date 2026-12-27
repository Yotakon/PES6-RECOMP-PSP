/* PES6PORT -- manga interna (inner) por jugador, elegida en Editar (docs/87). */
#ifndef PES6_INNER_H
#define PES6_INNER_H

#include <stdint.h>
#include "p6m.h"

void pes6_inner_init(const char *dir);   /* carga <dir>/config/inner.txt: un id de jugador por linea */
int  pes6_inner_get(int player);
int  pes6_inner_set(int player, int on); /* guarda; 0 si pudo escribir */
int  pes6_inner_any(void);

/* Piel que tapa el inner: 3/31 (brazo) -> 54 y 34/35 (muñeca) -> 55 (nodo 0x65 de los P6M de PC).
 * La muneca deja en la piel su tramo junto a la mano (INNER_WRIST_SKIN).
 * Deja en *bits la piel restante y devuelve las categorias del inner (0: nada que tapar). */
uint64_t pes6_inner_split(uint64_t *bits);
/* Prepara un cuerpo de PC recien cargado: la pieza 55 (muneca) se corta recta en |x| = INNER_CUFF,
 * la piel que queda hasta la mano pasa a la categoria INNER_WRIST_SKIN y las piezas 54/55 reciben
 * UV cilindricas para la textura de arrugas. 0 si el modelo no trae el inner (queda igual). */
#define INNER_CUFF 298.0f
#define INNER_WRIST_SKIN 56
int pes6_inner_prepare(p6m_model *m);
#define INNER_TW 128
#define INNER_TH 256
/* Textura INNER_TW x INNER_TH del inner: el color de la manga sombreado por las arrugas. */
void pes6_inner_texture(uint32_t color, uint32_t *out);
/* Color (0xFFBBGGRR) mas repetido de n texeles, agrupados a 4 bits por canal. */
uint32_t pes6_inner_dominant(const uint32_t *texel, uint32_t n);

#endif
