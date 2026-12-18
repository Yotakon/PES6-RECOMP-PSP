/* PES6PORT — editable logos/crests/flags: P6PAK container and PNG overlays (docs/80).
 *
 * The runtime prefers the own container <root>/assets/logos.p6pak (P6PAK v1, two
 * type=5 CREST entries: id 2350 = the full 64x64 .flg bank and id 2347 = the
 * 32x32 .flg bank) and lays their banks over the disc as they are (CRC checked).
 * A mod can still carry mods/<id>/logos/<id>.png (or mods/logos for the original):
 * id 0..114 flags, 115..285 crests (115 + the crest group entry id); those PNGs
 * rebuild the banks in memory from the container/afs/disc base, quantising all
 * flags+crests into the one shared 255-colour palette per bank (transparent
 * alpha < 128 = index 0). PES6_LOGOS=0 disables all of it; PES6_LOGOS=<file.p6pak>
 * or <png dir> overrides the container/directory. */
#ifndef PES6_LOGOS_H
#define PES6_LOGOS_H

#define PES6_LOGOS_MAX_ID 285

/* Read <root>/assets/logos.p6pak and/or mods/<id>/logos (id "" = original) and lay
 * the 32x32/64x64 banks over the disc. Returns the number of banks (0..2) laid. */
int pes6_logos_init(const char *mods, const char *id, const char *root);

#endif
