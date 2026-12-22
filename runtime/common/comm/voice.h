/* La voz del comentarista: un clip a la vez, sumado a la mezcla del juego.
 *
 * El director (hilo del juego) pide un clip; voice_play lo lee del banco y lo descodifica entero, así el hilo de
 * audio no toca el disco: solo remuestrea de la frecuencia del clip a 44,1 kHz y lo suma en voice_mix.
 * Misma interfaz que la voz del plugin pes6comm (su director se porta sin cambios). */
#ifndef PES6_VOICE_H
#define PES6_VOICE_H

#include <stdint.h>
#include "bank.h"

/* Activa la voz con `volume` 0..100. voice_stop la apaga y libera el clip. */
void voice_start(int volume);
void voice_stop(void);

/* 1 si está activada. */
int voice_active(void);
/* Prioridad de lo que suena ahora, 0 si calla. */
int voice_speaking(void);
int voice_can_accept(void);
/* Pide un clip. 0 si no se pudo (voz apagada, clip vacío o ilegible). Sustituye al que suene. */
int voice_play(const bank_t *b, uint32_t clip, int prio);
/* Pausa la voz (menú de pausa) sin perder el sitio del clip; con 0 sigue donde iba. */
void voice_pause(int on);
/* El corte de la raíz 0 (orden 0xD): baja lo que suena en 6 pasos de 1/60 s y calla. El corte suave de la raíz 1
 * (orden 0xE) no toca la frase que está sonando, solo lo pendiente: eso es de la cola del director, no de la voz. */
void voice_fade(void);
/* Lo que le queda por sonar, en muestras a 24 kHz (0 si calla): la resta FUN_00252570 - FUN_00252550 del PS2. */
int voice_left_24k(void);

/* Hilo de audio: suma la voz a `mix` (estéreo a 44,1 kHz, `frames` pares, en 32 bits). */
void voice_mix(int *mix, int frames);

#endif
