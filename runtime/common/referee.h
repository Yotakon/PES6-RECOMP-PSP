/* PES6PORT — native referee selector (Gameplay): PES 6 original or PES 5 ported foul system. */
#ifndef PES6_REFEREE_H
#define PES6_REFEREE_H

/* 0: the game's own foul_check; 1: the PES 5 decision/dispatch ported to C. */
void pes6_referee_set_mode(int referee_pes5);
int  pes6_referee_is_pes5(void);
/* The hooked game.ovl foul_check entry. */
void pes6_referee_foul_check(void);
/* The hooked game.ovl contact ticket entry (0x08FAEC80): PES 5 thresholds in PES5 mode. */
void pes6_referee_contact_ticket(void);
/* The hooked game.ovl contact force resolver entry (0x08FB0B70). */
void pes6_referee_contact_resolver(void);
/* The hooked game.ovl wrapper entries (08FB2EC8 / 08FB2DD8): reconstruct PES 5 param_4. */
void pes6_referee_contact_wrapper(void);
void pes6_referee_contact_wrapper_2dd8(void);

#endif
