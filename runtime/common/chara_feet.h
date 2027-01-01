/* chara_feet.h -- captura de tobillos t1_12/t1_13 dibujados por model_render para las fintas.
 * Independiente del clima (weather.c): guarda las matrices de mundo PSP de los huesos 12/13
 * del personaje que se esta dibujando, tal como las ve el render. */
#ifndef PES6_CHARA_FEET_H
#define PES6_CHARA_FEET_H

#include <stdint.h>

/* Llamar tras cada model_render(model, instance, node+0x50) en escenas de campo
 * (partido, entrenamiento, WIRELESS). */
void pes6_chara_feet_capture(uint32_t node, uint32_t instance, uint32_t matrix);
/* Matrices 4x4 de los tobillos (bone12 R, bone13 L) del personaje `i` como se dibujaron
 * por ultima vez, en mundo PSP. 1 si existen. */
int pes6_chara_feet(int i, float out[2][16]);

#endif
