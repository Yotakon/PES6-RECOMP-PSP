/* PES6PORT — editable logos/crests/flags by PNG (docs/80).
 *
 * A mod (or the original version) can carry
 *
 *   mods/<id>/logos/<id>.png
 *
 * where id follows the game's emblem table: 0..114 flags and 115..285 crests
 * (115 + the crest entry id of the .flg banks in 0_text.afs slots 2347/2350).
 * The PNG may be any size (64x64 is the natural size; 32/128/256/512 also resize
 * cleanly): transparent pixels (alpha < 128) keep index 0, the rest are
 * quantised into one shared 255-colour palette, and both .flg banks are rebuilt
 * in memory at startup from the disc's own banks (or the mod's afs bank when it
 * has one) and laid over the disc. PES6_LOGOS=0 disables it. */
#ifndef PES6_LOGOS_H
#define PES6_LOGOS_H

#define PES6_LOGOS_MAX_ID 285

/* Load mods/<id>/logos (or mods/logos for the original, id "") and lay the rebuilt
 * 32x32/64x64 banks over the disc. No logos directory: does nothing. Returns the
 * number of banks (0..2) laid over the disc. */
int pes6_logos_init(const char *mods, const char *id);

#endif
