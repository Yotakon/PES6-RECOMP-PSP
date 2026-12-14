#ifndef PES6_BALLS_H
#define PES6_BALLS_H

#include <stdint.h>
/* Kitserver 6's ballserver map (docs/45): balls/map.txt, "name","model","texture". The first line is
 * served for every ball of the game. `root` is the mods folder (the one holding balls/). */
void pes6_balls_init(const char *root);

/* The ball of the map: its name (for the label of the strip screen), NULL without a map. */
const char *pes6_balls_name(void);      /* NULL: the game's own */
int pes6_balls_count(void);
void pes6_balls_step(int dir);
/* From the menus: serves the chosen ball if it changed. */
void pes6_balls_apply(void);

/* A line in <mods>/balls_log.txt (why the ball did or did not draw). */
void pes6_balls_debug(const char *line);
#endif
