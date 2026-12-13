#ifndef PES6_BALLS_H
#define PES6_BALLS_H

#include <stdint.h>
/* Kitserver 6's ballserver map (docs/45): balls/map.txt, "name","model","texture". The first line is
 * served for every ball of the game. `root` is the mods folder (the one holding balls/). */
void pes6_balls_init(const char *root);

/* The ball of the map: its name (for the label of the strip screen), NULL without a map. */
const char *pes6_balls_name(void);

/* The ball turning on its own axis for the strip screen: the frames of <texture>.pv
 * (tools/balls/pes6_balls.py preview), 0xAABBGGRR texels. 1 and the frame `frame` when there is one. */
int pes6_balls_preview(const uint32_t **px, int *side, int *frames, int *turn_ms, int frame);
#endif
