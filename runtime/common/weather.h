/* PES6PORT -- the match's weather (docs/52).
 *
 * The PSP game keeps PES 6 PS2's choice of weather but draws none of it. This picks it for an
 * exhibition: summer clear or rain, winter clear, rain or snow (the season itself is not touched,
 * so the game's winter logic still applies); it follows the game's own choice in the other modes
 * and draws rain, splashes and snow as the PES 6 PS2 code does. */
#ifndef PES6_WEATHER_H
#define PES6_WEATHER_H

#include <stdint.h>

/* Registers the drawing with the GE. Call once, after pes6_ge_init(). */
void pes6_weather_init(void);
/* Once per vblank, with the game running. */
void pes6_weather_frame(void);
/* Clima actual del partido: 0 despejado, 1 lluvia, 2 nieve. */
int pes6_weather_kind(void);
/* Estacion del partido: 0 verano, 1 invierno (CFG_SEASON != 0). */
int pes6_weather_winter(void);
/* model_render(model, instance, node+0x50): captura la boca (hueso 16) y los pies
 * (huesos 12/13) del personaje dueno del nodo para el vaho y las salpicaduras. */
void pes6_weather_model_render(uint32_t node, uint32_t instance, uint32_t matrix);

#endif
