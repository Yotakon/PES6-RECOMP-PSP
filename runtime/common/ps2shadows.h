/* PES6PORT -- sombras dinamicas PS2 (jugadores y balon) sobre el overlay del GE.
 *
 * La captura de la pose del jugador se hace en el hilo del juego (faces.c ->
 * p6mbody.c) y se encola al hilo del GE con pes6_ge_post, igual que los rigs del cuerpo.
 * `pes6_ps2shadows_build` se llama en el hilo del GE al cerrar el 3D del cuadro; devuelve
 * triangulos en espacio de mundo (los mismos que usa el overlay de clima) con alfa negro.
 * No modifica la iluminacion ni el estado GE de los cuerpos: se dibuja despues del 3D. */
#ifndef PES6_PS2SHADOWS_H
#define PES6_PS2SHADOWS_H

#include <stdint.h>
#include "ge.h"

/* Hilo del juego: rig vivo del nodo (matriz node+0x50 se lee aqui, antes de que cambie). */
void pes6_ps2shadows_capture_node(uint32_t node, const float *t1, int low13);
/* Hilo del GE: modelo S.world y malla P6M del balon recien dibujados en este cuadro. */
void pes6_ps2shadows_capture_ball(const float model[12], const pes6_ge_mesh *bm);
/* Hilo del GE: construye las sombras del cuadro con la vista 4x3 del overlay. */
const pes6_ge_pt *pes6_ps2shadows_build(const float view[12], int *count);

#endif
