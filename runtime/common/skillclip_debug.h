/* skillclip_debug: overlay 3D de depuracion de fintas SkillClipSpec (PES6_SKILL_DEBUG=1).
 * Estado y dibujo independientes de weather.c; se registra en el GE solo cuando hay un
 * manifiesto activo con debug. Ver docs/95-fintas-skillclip.md y docs/feints-calibration.md. */
#ifndef PES6_SKILLCLIP_DEBUG_H
#define PES6_SKILLCLIP_DEBUG_H

#include <stdint.h>

/* Puntos en unidades de campo, y=arriba. foot_state: 1 lock dentro de limite (verde),
 * -1 slip sobre maxAllowedSlip (rojo), 0 sin footLock activo (sin marca). */
void skillclip_debug_clear(void);
void skillclip_debug_set(float ball_x, float ball_z, float exp_x, float exp_z,
                         float imp_x, float imp_z, float foot_x, float foot_z, int foot_state);
/* Devuelve triangulos (pes6_ge_pt: x,y,z,rgba) en out; 0 sin debug. */
int pes6_skill_debug_overlay(void *out, int max);
int pes6_skill_debug_active(void);

#endif
