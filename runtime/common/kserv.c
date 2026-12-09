/* PES6PORT -- Kitserver-style mods (docs/45): faces, hair, kits, boots and balls from the folders of
 * the root (uni, faces, hair, boots, balls, afs). The site hook player_face_store (pes6_sites.h) is the
 * game's own place where Kitserver 6 changes a player's face: it runs just before the face type is stored. */
#include "pes6_game.h"

#include <psprecomp/cpu.h>

#include <stdint.h>
#include <stdio.h>

#define PES6_SITE(name, prog, addr, what) void (*psp_site_##name)(void);
#include "pes6_sites.h"
#undef PES6_SITE

/* a0 = the game's source record (+0x11 slot, +0x12 team), s0 = destination, a1 = face type to store.
 * Not wired to the maps yet: it leaves the game as it is. */
static void kserv_face_store(void) {}

void pes6_kserv_init(const char *root) {
    (void)root;
    psp_site_player_face_store = kserv_face_store;
}
