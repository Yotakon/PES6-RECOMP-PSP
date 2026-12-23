/* El director: mira el partido en la memoria del juego, lo convierte en eventos ("gol", "falta", "córner"...) y juega para cada uno su raíz
 * del guion del PS2 (commentary.ps2), que decide qué clip del banco se dice, cuándo y si se calla. No hay otra fuente de frases (0.32). */
#ifndef PES6_DIRECTOR_H
#define PES6_DIRECTOR_H

#include <stdint.h>
#include "bank.h"

/* Prepara el director con el banco de voces. Devuelve 0. */
int director_init(const bank_t *bank, uint64_t seed, int log_events);
/* Carga el guion del PS2 (commentary.ps2) y el nivel del comentarista (0 a 3). Devuelve cuántas raíces trae, o -1 si no se pudo; sin
 * guion el director no dice nada. */
int director_load_script(const char *path, int level, uint64_t seed);
/* Una vez por vblank. */
void director_frame(void);
void director_set_enabled(int on);
/* Botones que se acaban de pulsar en este vblank (máscara de la PSP: START 0x8, círculo 0x2000, cruz 0x4000), para saber si
 * se salta la repetición de un gol (START) o la presentación del partido (START, cruz o círculo). */
void director_set_buttons(unsigned edges);
/* Frecuencia (0..100) del nombre del jugador que recibe el balón y espera en ms tras cargar el partido antes de la presentación. */
void director_set_options(int name_play, int intro_delay_ms);
/* Estadísticas para el registro. */
unsigned director_events(void);
unsigned director_lines_said(void);

#endif
