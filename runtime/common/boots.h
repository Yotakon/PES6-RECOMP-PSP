/* PES6PORT -- texturas de botines desde assets/boots.p6pak (docs/90).
 *
 * El contenedor P6PAK v1 guarda texturas de botin ya compuestas al tamano del juego (256x128,
 * tres paneles iguales: el juego elige el panel con su escala/desplazamiento de UV) y el mapa
 * jugador -> textura. No se leen PNG sueltos ni mods/boots/map.txt: se genera el p6pak con
 * tools/boots_pack.py.
 */
#ifndef PES6_BOOTS_H
#define PES6_BOOTS_H

#include <stdint.h>

/* Carga <root>/assets/boots.p6pak (o PES6_BOOTS_PAK). Devuelve cuantos jugadores tienen botin
 * asignado (0 si no hay contenedor). PES6_BOOTS=0 lo apaga. */
int pes6_boots_init(const char *root);

/* Numero de jugadores con botin propio (para activar el seguimiento del jugador en faces.c). */
int pes6_boots_count(void);

/* Hilo del juego, antes de dibujar a un jugador: carga su textura si hace falta y localiza las
 * texturas de botin del juego. Devuelve el indice de textura, o -1 si el jugador no tiene botin
 * propio. */
int pes6_boots_prepare(int player);

/* Hilo del GE, al enlazar una textura: devuelve los texeles del botin del jugador en curso si
 * la textura es una de las de botin del juego (ids 0x514..0x519 del hash 0x089E84B8), o NULL. */
const uint32_t *pes6_boots_swap(int boot, int w, int h, uint32_t addr);

#endif
