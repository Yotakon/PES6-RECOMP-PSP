#ifndef PES6_KSERV_H
#define PES6_KSERV_H
#include <stdint.h>
/* Kitserver-style mods (docs/45): sets the site hooks; root = the folder holding faces, hair and afs (legacy Kitserver .bin overrides). */
void pes6_kserv_init(const char *root);
/* Member `entry` of 0_text.afs served from virtual sector `lbn` (`len` bytes); len 0: the game's own. */
int pes6_kserv_toc_point(int entry, uint32_t lbn, uint32_t len);
/* The game's own hair id of a player in this match (AFS entry 3537 + id), or -1. */
int pes6_kserv_hair(int id);
#endif
