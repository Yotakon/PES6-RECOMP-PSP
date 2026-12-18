/* PES6PORT — qué piezas del cuerpo de PS2 ve cada jugador. */
#pragma once
#include <stdint.h>

/* o: el objeto de aspecto del jugador (al menos 0x20C bytes); p: lo que apunta o+0x14 (16 bytes).
 * Devuelve un bit por categoría visible en el nivel 0. Las botas (49-52) no entran. */
uint64_t pes6_ps2vis(const uint8_t *o, const uint8_t *p);

/* Categorias de camisa recogida/suelta que el juego cambia en tiempo real con FUN_088490C8:
 * 19/20 (nodo 0x68), 15/29 (nodo 0x79, p[8]==2) y 11/26 (nodo 0x7c, p[0xC]==2). */
#define PES6_PS2VIS_SHIRT_MASK ((1ull << 0x0B) | (1ull << 0x0F) | (1ull << 0x13) | \
                                (1ull << 0x14) | (1ull << 0x1A) | (1ull << 0x1D))
/* Aplica la visibilidad real state[cat] del estado de la PSP (array de bytes por categoria,
 * al menos 30 B) sobre las categorias de camisa; el resto de bits queda igual. */
uint64_t pes6_ps2vis_live(uint64_t bits, const uint8_t *state_vis);
