/* PES6PORT -- stadiums of the mods (docs/45): <mods>/stadiums/<name>/[1_day_fine/]stad1_main.bin, a
 * PSP stadium as PES-PSP's pes6-kitserver builds them (entry 9583, or the whole entry 55 package). */
#ifndef PES6_STADIUMS_H
#define PES6_STADIUMS_H

#include <stdint.h>

/* Lists the folders and the last choice; the number of stadiums. */
int pes6_stadiums_init(const char *root);
int pes6_stadiums_count(void);
/* The chosen one's folder name, NULL for the game's own. */
const char *pes6_stadiums_name(void);
/* Indice PS2 del estadio nativo P6M aplicado, o -1 si no hay uno nativo activo. */
int pes6_stadiums_current_ps2(void);
/* Rejilla/blob de sombras PS2 del estadio base de la PSP (9581..9584) si esta activo. */
int pes6_stadiums_base_shadow(const uint8_t **grid, uint32_t *grid_sz,
                              const uint8_t **blob, uint32_t *blob_sz);
/* The next (+1) or previous (-1) one; the game's own sits between the last and the first. */
void pes6_stadiums_step(int dir);
/* With the game running: puts the choice in place if it changed. The game reads the stadium on
 * entering its menus, so a change made there counts from the next time. */
void pes6_stadiums_apply(void);
/* Clima del partido (0 despejado, 1 lluvia, 2 nieve) para las paletas PS2 de red/banderin. */
void pes6_stadiums_set_weather(int kind);

#endif
