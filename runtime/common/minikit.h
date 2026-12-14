/* PES6PORT -- the 2D mini-kits of the strip screen from the mod's PNG (docs/45). */
#ifndef PES6_MINIKIT_H
#define PES6_MINIKIT_H

#include "png.h"

/* The canvas box of a mini-kit (Kitserver's units): x -3..113, y 0..225. */
#define PES6_MINIKIT_CW 116
#define PES6_MINIKIT_CH 225

/* Draw one mini-kit into `out` (w x h, 0xAABBGGRR, alpha 0 outside), `stride` texels a row.
 * `model` is the kit's KITINFO model (-1: not given). shorts/socks may be NULL (the shirt's). */
void pes6_minikit_draw(uint32_t *out, int stride, int w, int h, int model,
                       const pes6_img *shirt, const pes6_img *shorts, const pes6_img *socks);

#endif
