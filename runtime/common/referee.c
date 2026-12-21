/* PES6-RECOMP: port rules on top of the PES 6 referee. The game's own code still decides every foul;
 * these hooks only change what it reads during the call, in matches (scenes 8 and 15):
 * contact resolver 08FB0B70 and fall ticket 08FAEC80 (docs/60-gameplay-nativo.md). */
#include "referee.h"

#include "pes6_game.h"

#include <psprecomp/cpu.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

extern void psp_orig_contact_ticket(void);
extern void psp_orig_contact_resolver(void);

static inline uint8_t  R8(uint32_t a)  { return psp_read8(a); }
static inline uint16_t R16(uint32_t a) { return psp_read16(a); }
static inline void W8(uint32_t a, uint8_t v)   { psp_write8(a, v); }
static inline void W16(uint32_t a, uint16_t v) { psp_write16(a, v); }

static int match_context(void) {
    const uint32_t sc = pes6_scene();
    return sc == PES6_SCENE_MATCH || sc == PES6_SCENE_WIRELESS;
}

/* PES6_REF_MATCH_LOG=1: one line per foul ticket, to check the port rules in a match. */
static int log_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("PES6_REF_MATCH_LOG");
        on = e && *e == '1';
    }
    return on;
}

/* PES 6 referee, port rule: every referee but Kazuki Ito (entry 78) judges contacts with at least
 * the middle value, 50 (the formulas pivot on 49.5).  090BAC96 is the match referee, a copy of
 * 36 bytes of the EBOOT table (089C51A4 + id * 0x68 + 0x3E, 81 entries).  Raised for the duration
 * of the call: 0, 1, 3, 4, 5 scale the contact force (08FB0B70); 0x0E..0x11 set the foul and card
 * thresholds and 0x12 the weak contact reduction (08FAEC80). */
static void pes6_strict_referee(void (*fn)(void)) {
    static const uint8_t off[10] = { 0, 1, 3, 4, 5, 0x0E, 0x0F, 0x10, 0x11, 0x12 };
    const uint32_t ref = 0x090BAC96u, ito = 0x089C51A4u + 78u * 0x68u + 0x3Eu;
    uint8_t old[10];
    unsigned i = 0;
    while (i < 36u && R8(ref + i) == R8(ito + i)) i++;
    if (i == 36u) { fn(); return; }
    for (i = 0; i < 10u; i++) {
        old[i] = R8(ref + off[i]);
        if (old[i] < 50u) W8(ref + off[i], 50);
    }
    fn();
    for (i = 0; i < 10u; i++) W8(ref + off[i], old[i]);
}

void pes6_referee_contact_resolver(void) {
    if (!match_context()) { psp_orig_contact_resolver(); return; }
    pes6_strict_referee(psp_orig_contact_resolver);
}

/* PES 6 referee, port rule: 08FAEC80 takes 10 off a weak contact (force < 20) seen from one
 * direction (08FAEE10..08FAEE7C), which can drop it altogether.  Skip that when the offender ($a0)
 * was not the last to touch the ball (08A2F619).  The only read of rec+0x14 in 08FAEC80 is that
 * direction test, -rec[0x14] == dir with dir in {-1, 0, 1}, so a 2 there makes it fail. */
static void pes6_ticket_ball_rule(void) {
    const uint32_t p1 = psp_cpu.r[4];
    if (R8(0x08A2F619u) == R8(p1)) { psp_orig_contact_ticket(); return; }
    const uint16_t face = R16(p1 + 0x14u);
    W16(p1 + 0x14u, 2);
    psp_orig_contact_ticket();
    W16(p1 + 0x14u, face);
}

/* PES 6 referee, port rule: no side bias.  08FAEC80 draws rand(090B9C10) and adds or takes force
 * from the offender according to his side (08FAED8C..08FAEE00).  With 0 there the game draws the
 * same random number and gets 0, so both sides are judged alike. */
static void pes6_ticket_no_side_bias(void) {
    const uint8_t bias = R8(0x090B9C10u);
    W8(0x090B9C10u, 0);
    pes6_ticket_ball_rule();
    W8(0x090B9C10u, bias);
}

void pes6_referee_contact_ticket(void) {
    if (!match_context()) { psp_orig_contact_ticket(); return; }
    const uint32_t p1 = psp_cpu.r[4];
    const int force = (int16_t)psp_cpu.r[7];
    pes6_strict_referee(pes6_ticket_no_side_bias);
    if (log_on() && psp_cpu.r[2])
        fprintf(stderr, "[ref6match] fuerza=%d tipo=%u infractor=%u victima=%u bando=%u toco=%d\n",
                force, R8(0x090BAC31u), R8(0x090BAC32u), R8(0x090BAC33u), R8(p1 + 0x12u),
                R8(0x08A2F619u) == R8(p1));
}
