/* PES6PORT — qué piezas del cuerpo de PS2 ve cada jugador. */
#pragma once
#include <stdint.h>

/* o: el objeto de aspecto del jugador (al menos 0x20C bytes); p: lo que apunta o+0x14 (16 bytes).
 * Devuelve un bit por categoría visible en el nivel 0. Las botas (49-52) no entran. */
uint64_t pes6_ps2vis(const uint8_t *o, const uint8_t *p);
