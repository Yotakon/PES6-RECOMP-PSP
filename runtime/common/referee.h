/* PES6-RECOMP: port rules on top of the PES 6 referee (referee.c). */
#ifndef PES6_REFEREE_H
#define PES6_REFEREE_H

/* The hooked game.ovl contact ticket entry (0x08FAEC80). */
void pes6_referee_contact_ticket(void);
/* The hooked game.ovl contact force resolver (0x08FB0B70). */
void pes6_referee_contact_resolver(void);

#endif
