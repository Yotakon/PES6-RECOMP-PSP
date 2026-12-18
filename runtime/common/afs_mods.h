/* PES6PORT — mods that replace members of the disc's .afs archives (docs/28):
 * mods/<id>/afs/<archive>/<slot>.bin. */
#ifndef PES6_AFS_MODS_H
#define PES6_AFS_MODS_H

#include <stdint.h>

/* Lay the members of mods/<id>/afs over the disc image. Needs the HLE's disc
 * set up (psp_hle_init). Returns how many members were replaced. */
int pes6_afs_mods_load(const char *mods_dir, const char *id);

/* Kitserver 6's AFS2FS: <root>/afs/<archive>/<entry>.bin (e.g. afs/0_text/1162.bin) replaces the
 * member NUMBER <entry> of <archive>.afs, laid over the disc image in memory. A file longer than the
 * member is moved to a virtual extent and the table's entry is rewritten (docs/48). Returns how many
 * were laid. */
int pes6_afs_entries_load(const char *root);

/* One member by number, for the maps that name entries rather than files (balls, docs/45): the same
 * way as above (in the image if it fits, moved to a virtual extent if not). `archive` is the file
 * name on the disc without the extension ("0_text"). Return 1 when the member is served. */
int pes6_afs_entry_file(const char *archive, int entry, const char *path);

/* Make member `entry` read the same sectors as member `from` (no copy): the balls map's "@N", the
 * game's own model of ball N, for every ball slot. Return 1 on success. */
int pes6_afs_entry_point(const char *archive, int entry, int from);

/* Bytes in memory for the member of <archive>.afs that starts at 32 KB slot `slot`
 * (e.g. 0_text.afs 2347/2350, the crest/flag banks; docs/80): laid in the image when
 * they fit in the member, else moved to a virtual extent and its ITOC entry rewritten.
 * Return 1 on success. */
int pes6_afs_slot_data(const char *archive, uint32_t slot, const void *data, uint32_t len);

/* Bytes in memory served for several members at once (the balls map's texture or model, shared by
 * the 24 slots): in the image when they fit in every one of them, else a single virtual extent.
 * Returns how many members are served (0 on failure). */
int pes6_afs_entries_data(const char *archive, const int *entries, int n, const void *data, uint32_t len);

/* Where member `entry` lies inside <archive>.afs (offset from the start of the file) and how many
 * bytes the game will read from it. Return 1 on success. */
int pes6_afs_entry_extent(const char *archive, int entry, int64_t *off, uint32_t *len);

/* Silence the PSP's own goal shout ("It's in! Yes!", the game's only voice: sceSas banks
 * 8941..8949 of 0_text.afs, one per language), at run time: each bank is read from the player's
 * disc, its VAG ADPCM zeroed but for the flags (length and loops unchanged) and laid over the image
 * in memory -- the ISO is not touched and nothing ships with the app. For a match with our
 * commentary on (docs/39 §2.1): Brackley's shout and the PSP's no longer speak over each other.
 * Returns the banks silenced (5), or -1. */
int pes6_afs_goal_voice_off(void);

#endif
