/* PES6PORT -- dynamic shadows of players and ball (docs/66, docs/78).
 *
 * Real projected silhouettes of the skinned player meshes drawn by the GE, black multiplicative
 * with PS2 height alpha, keeping the PS2 forms: one diagonal projection in clear day, four
 * star projections at clear night, and a vertical contact projection in rain/snow. The ball
 * uses the PS2 ball shadow disk with the same directions. */
#ifndef PES6_SHADOWS_H
#define PES6_SHADOWS_H

/* Registers the shadow capture and draw callbacks with the GE. Call once, after pes6_ge_init().
 * PES6_SHADOWS=0 disables it; PES6_SHADOWS_STYLE=auto|day|night|point selects the form;
 * PES6_SHADOWS_LIGHTS="dx,dz;..." overrides the light directions;
 * PES6_SHADOWS_PLAYERS=N limits how many nearest players cast shadows (4 by default). */
void pes6_shadows_init(void);

#endif
