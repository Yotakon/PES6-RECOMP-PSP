/* PES6PORT -- manga interna (inner) por jugador, elegida en Editar (docs/87). */
#ifndef PES6_INNER_H
#define PES6_INNER_H

void pes6_inner_init(const char *dir);   /* carga <dir>/inner.txt: un id de jugador por linea */
int  pes6_inner_get(int player);
int  pes6_inner_set(int player, int on); /* guarda; 0 si pudo escribir */
int  pes6_inner_any(void);

#endif
