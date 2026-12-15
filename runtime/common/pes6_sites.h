/* PES6PORT -- site hooks: PES6_SITE(name, program, address, what)
 *
 * Like Kitserver 6 patching a code address of pes6.exe: the recompiler (ALLEGREX_HOOKS, a line
 * "<addr> <name> site" written by tools/names/tunables.py) makes psp_site_<name>() run just before the
 * instruction at `address`, when the host set it. It sees the game's registers (psp_cpu) and memory
 * and may change them. One macro per line. docs/45. */

/* sub_088D992C copies a player's record to the match structure: just before "sb a1,0x33(s0)" a1 is
 * the face type (0 created, 1 special, 2 normal), s0 the destination, a0 the source (+0x11 slot, +0x12 team) */
PES6_SITE(player_face_store, "EBOOT.elf", 0x088D9B00u, "player record copy: face type about to be stored")

/* 0x0882EDF4 (a world point -> focal / depth, for the 2D layers drawn at a player): $f1 holds the focal just loaded */
PES6_SITE(layer_scale, "EBOOT.elf", 0x0882EE5Cu, "2D layer at a world point: the focal before dividing by the depth")

/* The PS2 cancels the action with R1+R2 (command word & 0xA00 == 0xA00, 17 places in its game.ovl); the PSP game
 * tests ○+△ (& 0x3000, these 24 places, the "andi" about to run). The hook runs before each andi and, with R1+R2
 * held, lets the 0x3000 bits through. The sixth column in the comment is the register the command word is in. */
PES6_SITE(cancel_00, "game.ovl", 0x08E1F614u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_01, "game.ovl", 0x08E1FA34u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_02, "game.ovl", 0x08E201F0u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_03, "game.ovl", 0x08E21770u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_04, "game.ovl", 0x08E22050u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_05, "game.ovl", 0x08E22768u, "andi 0x3000 on the command word in r17: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_06, "game.ovl", 0x08E22788u, "andi 0x3000 on the command word in r17: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_07, "game.ovl", 0x08E22E8Cu, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_08, "game.ovl", 0x08E22ED8u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_09, "game.ovl", 0x08E31050u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_10, "game.ovl", 0x08E5D9FCu, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_11, "game.ovl", 0x08E5DF74u, "andi 0x3000 on the command word in r6: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_12, "game.ovl", 0x08E5F150u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_13, "game.ovl", 0x08E87B90u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_14, "game.ovl", 0x08E8C298u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_15, "game.ovl", 0x08E977F0u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_16, "game.ovl", 0x08EB0C04u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_17, "game.ovl", 0x08EB0E38u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_18, "game.ovl", 0x08ED253Cu, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_19, "game.ovl", 0x08EE27E4u, "andi 0x3000 on the command word in r4: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_20, "game.ovl", 0x08EE3A3Cu, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_21, "game.ovl", 0x08EE442Cu, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_22, "game.ovl", 0x08EF4B84u, "andi 0x3000 on the command word in r3: the PS2 cancel (R1+R2)")
PES6_SITE(cancel_23, "game.ovl", 0x08F0166Cu, "andi 0x3000 on the command word in r4: the PS2 cancel (R1+R2)")
