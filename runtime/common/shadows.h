/* PES6PORT -- dynamic shadows of PES 6 PS2 (docs/66, docs/78).
 *
 * PES 6 PS2 draws one pass of black multiplicative silhouette shadows: for each player (and the
 * ball) four projections onto the pitch from four floodlights, using a low-poly mannequin whose
 * alpha fades from the feet (alpha 10 in PS2 0..128 units) to the head (0). The PSP game only
 * draws a simple texture under the player. This module rebuilds the PS2 4-arm star in world space
 * every frame from the live positions of the 23 match characters and the ball. */
#ifndef PES6_SHADOWS_H
#define PES6_SHADOWS_H

/* Registers the shadow pass with the GE. Call once, after pes6_ge_init().
 * PES6_SHADOWS=0 disables it. */
void pes6_shadows_init(void);

#endif
