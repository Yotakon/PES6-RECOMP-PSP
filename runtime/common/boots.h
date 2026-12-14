/* PES6PORT -- per-player boots (docs/45): <mods>/boots/map.txt, <player id>,"file.png" (Kitserver 6's
 * bootserver; the PNG is 170x256 or a multiple, or a 256x256 PS2 boot map). */
#ifndef PES6_BOOTS_H
#define PES6_BOOTS_H

#include <stdint.h>

/* Reads <root>/boots/map.txt; the number of players with boots. */
int pes6_boots_init(const char *root);

/* Game thread, before a player's model is drawn: loads his PNG and finds the game's boot textures.
 * The handle to give to pes6_boots_swap, or -1 (no boots of his own). */
int pes6_boots_prepare(int player);

/* GE thread, at a texture bind: his boots' texels (w x h, the HD ones through pes6_ge_swap_hd) if the
 * game's boot texture at `addr` is being bound, else NULL. */
const uint32_t *pes6_boots_swap(int boot, int w, int h, uint32_t addr);

#endif
