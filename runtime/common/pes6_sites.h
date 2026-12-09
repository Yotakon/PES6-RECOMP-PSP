/* PES6PORT -- site hooks: PES6_SITE(name, program, address, what)
 *
 * Like Kitserver 6 patching a code address of pes6.exe: the recompiler (ALLEGREX_HOOKS, a line
 * "<addr> <name> site" written by tools/names/tunables.py) makes psp_site_<name>() run just before the
 * instruction at `address`, when the host set it. It sees the game's registers (psp_cpu) and memory
 * and may change them. One macro per line. docs/45. */

/* sub_088D992C copies a player's record to the match structure: just before "sb a1,0x33(s0)" a1 is
 * the face type (0 created, 1 special, 2 normal), s0 the destination, a0 the source (+0x11 slot, +0x12 team) */
PES6_SITE(player_face_store, "EBOOT.elf", 0x088D9B00u, "player record copy: face type about to be stored")
