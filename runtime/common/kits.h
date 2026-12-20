/* PES6PORT — kits from the mods (kits.c, docs/45). */
#ifndef PES6_KITS_H
#define PES6_KITS_H

#include <stdint.h>

#include "png.h"

/* Load <root>/assets/kits.p6pak (PC kits: types 8/9/10, docs/84; legacy PS2 type 7, docs/82)
 * and mods/<id>/uni (map.txt + the kit folders), and take part in the texture binds. Call once,
 * after the game version is chosen (main.c). The PNG files of a mod override the PAK kit of that
 * team/slot. PES6_KITS=0 leaves everything as it is. */
void pes6_kits_init(const char *root, const char *mods_dir, const char *id);

/* Modelo del kit (KITINFO +0x3C, o `model` de config.txt del mod/PAK) de la textura que el GE
 * acaba de enlazar en `texaddr`; -1 si esa textura no es de un kit. p6mbody.c lo usa para elegir
 * el cuerpo P6M PC (body0996+model) y su mapa UV de PC (docs/81, docs/83, docs/84). */
int pes6_kits_bound_model(uint32_t texaddr);

/* The digit of the numbers entry just read: its palette index and colour (0 if there is none).
 * The shorts numbers bind the same texels with another palette: this is how they are told apart. */
int pes6_kits_numbers_ref(uint32_t *index, uint32_t *colour);

/* The mini-kit of one side of the strip screen (0 left/home, 1 right/away), from the match teams
 * and the strip choice of the game's strip screen (docs/45). 0 when that side's team has no mod
 * image. The pointers stay valid; `key` changes with the team or strip shown. */
int pes6_kits_minikit(int side, const pes6_img **shirt, const pes6_img **shorts, const pes6_img **socks,
                      int *model, int *key);
/* El equipo de ese lado tiene algún kit en mods/uni (pa/pb/ga/gb): oculta su minikit del juego. */
int pes6_kits_has_kit(int side);

/* The extra kits of the team on one side of the strip screen (folders p... for players, g... for
 * keepers, besides pa/pb/ga/gb): how many, the label of the chosen one (NULL: the game's kit) and
 * one step through them. */
int pes6_kits_extra_count(int side, int keeper);
const char *pes6_kits_extra_name(int side, int keeper);
void pes6_kits_extra_step(int side, int keeper, int dir);

#endif
