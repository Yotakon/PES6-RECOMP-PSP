/* PES6PORT — kits from the mods (kits.c, docs/45). */
#ifndef PES6_KITS_H
#define PES6_KITS_H

/* Load mods/<id>/uni (map.txt + the kit folders) and take part in the texture binds. Call once,
 * after the game version is chosen (main.c). PES6_KITS=0 leaves everything as it is. */
void pes6_kits_init(const char *mods_dir, const char *id);

#endif
