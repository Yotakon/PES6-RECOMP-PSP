/* PES6PORT — kits from the mods (kits.c, docs/45). */
#ifndef PES6_KITS_H
#define PES6_KITS_H

#include <stdint.h>

#include "png.h"

/* Load mods/<id>/uni (map.txt + the kit folders) and take part in the texture binds. Call once,
 * after the game version is chosen (main.c). PES6_KITS=0 leaves everything as it is. */
void pes6_kits_init(const char *mods_dir, const char *id);

/* The digit of the numbers entry just read: its palette index and colour (0 if there is none).
 * The shorts numbers bind the same texels with another palette: this is how they are told apart. */
int pes6_kits_numbers_ref(uint32_t *index, uint32_t *colour);

/* 1 mientras la escena 4 dibuja texturas de equipacion: la pantalla de uniformes (docs/45). */
int pes6_kits_menu_active(void);

/* The mini-kit of one side of the strip screen (0 left, 1 right), from the last two teams whose
 * outfield kits the game read. 0 when that side's team has no mod image. The pointers stay valid;
 * `key` changes with the team or strip shown. */
int pes6_kits_minikit(int side, const pes6_img **shirt, const pes6_img **shorts, const pes6_img **socks,
                      int *model, int *key);

#endif
