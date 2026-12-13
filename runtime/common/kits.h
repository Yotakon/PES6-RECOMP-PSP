/* PES6PORT — kits from the mods (kits.c, docs/45). */
#ifndef PES6_KITS_H
#define PES6_KITS_H

#include <stdint.h>

/* Load mods/<id>/uni (map.txt + the kit folders) and take part in the texture binds. Call once,
 * after the game version is chosen (main.c). PES6_KITS=0 leaves everything as it is. */
void pes6_kits_init(const char *mods_dir, const char *id);

/* The digit of the numbers entry just read: its palette index and colour (0 if there is none).
 * The shorts numbers bind the same texels with another palette: this is how they are told apart. */
int pes6_kits_numbers_ref(uint32_t *index, uint32_t *colour);

/* 1 mientras la escena 4 dibuja texturas de equipacion: la pantalla de uniformes (docs/45). */
int pes6_kits_menu_active(void);

#endif
