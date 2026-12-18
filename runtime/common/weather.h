/* PES6PORT -- the match's weather (docs/52).
 *
 * The PSP game keeps PES 6 PS2's choice of weather but draws none of it. This picks it for an
 * exhibition: in winter never clear (rain or snow, light or heavy, now and then only overcast) and
 * in summer clear, rain or overcast (PES 6 PS2 has rainy summer days, no snow); it follows the
 * game's own in the other modes and draws rain, splashes and snow as the PS2 code does. */
#ifndef PES6_WEATHER_H
#define PES6_WEATHER_H

/* Registers the drawing with the GE. Call once, after pes6_ge_init(). */
void pes6_weather_init(void);
/* Once per vblank, with the game running. */
void pes6_weather_frame(void);
/* Clima actual del partido: 0 despejado, 1 lluvia, 2 nieve, 3 cubierto. */
int pes6_weather_kind(void);
/* 1 si el partido es de noche (tercer byte que guarda scene3d_set_flags en 0x089F5F76). */
int pes6_weather_night(void);

#endif
