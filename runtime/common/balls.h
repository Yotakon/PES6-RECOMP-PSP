#ifndef PES6_BALLS_H
#define PES6_BALLS_H
/* Kitserver 6's ballserver map (docs/45): balls/map.txt, "name","model","texture". The first line is
 * served for every ball of the game. `root` is the mods folder (the one holding balls/). */
void pes6_balls_init(const char *root);
#endif
