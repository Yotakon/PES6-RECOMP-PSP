/* PES6PORT — native referee selector (Gameplay): PES 6 or PES 5 foul system.
 *
 * The PES 5 mode is a C port of the PES 5 game.ovl foul decision (Ghidra: 0x00BDED10,
 * dispatched by 0x00BDFF20, called from referee_frame 0x009C9ED0). It runs over the
 * PES 6 PSP match state and reuses PES 6's own helper routines through the dispatcher,
 * so nothing writes to the guest's code and the rest of the game stays untouched. */
#include "referee.h"

#include "pes6_game.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>

#include <math.h>
#include <stdint.h>
#include <string.h>

extern void psp_orig_foul_check(void);

static int g_pes5;

void pes6_referee_set_mode(int referee_pes5) { g_pes5 = referee_pes5 != 0; }
int  pes6_referee_is_pes5(void) { return g_pes5; }

/* Call a recompiled guest routine with the MIPS o32 argument registers (a0..a3) and
 * return its v0. The caller's CPU state is restored. */
static uint32_t guest_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    if (!fn) return 0;
    psp_cpu_state saved = psp_cpu;
    psp_cpu.r[4] = a0; psp_cpu.r[5] = a1; psp_cpu.r[6] = a2; psp_cpu.r[7] = a3;
    psp_cpu.r[29] = (saved.r[29] - 0x200u) & ~15u;
    psp_cpu.r[31] = 0;
    psp_dispatch(fn);
    const uint32_t ret = psp_cpu.r[2];
    psp_cpu = saved;
    return ret;
}

#define G(fn, a0)        guest_call((fn), (a0), 0, 0, 0)
#define G1(fn)           guest_call((fn), 0, 0, 0, 0)
#define G3(fn, a0, a1, a2) guest_call((fn), (a0), (a1), (a2), 0)

static inline uint8_t  R8(uint32_t a)  { return psp_read8(a); }
static inline uint16_t R16(uint32_t a) { return psp_read16(a); }
static inline int16_t  RS16(uint32_t a){ return (int16_t)psp_read16(a); }
static inline uint32_t R32(uint32_t a) { return psp_read32(a); }
static inline float RF(uint32_t a) { uint32_t w = psp_read32(a); float f; memcpy(&f, &w, 4); return f; }
static inline void W8(uint32_t a, uint8_t v)  { psp_write8(a, v); }
static inline void W16(uint32_t a, uint16_t v){ psp_write16(a, v); }

static inline int idx23(uint8_t v) { return v == 0xff ? 1 : (int)v % 0x17; }

#define PES6_BALL       0x089C43F4u
#define PES6_PLAYERS    0x08A2BDD0u
#define PES6_STATE      0x090BABE0u

/* PES 5 foul decision (0x00BDED10). Follows the PES 5 code structure over PES 6's state:
 *   bRam090bac31 = severity/type (PES5 ca8f11), bRam090bac32/33 = player indices
 *   (PES5 ca8f19/ca8f1a), bRam090bac30 = advantage flag, sRam090bac38 = pending timer.
 * Returns 0..6 (1 and 4/5/6 are fouls; 2/3 are rejected claims). */
static int pes5_foul_decision(void) {
    const uint32_t ball = R32(PES6_BALL);
    if (!ball || RS16(0x090BAC38u) == 0) return 0;

    const uint8_t b32 = R8(0x090BAC32u);
    const int idx32 = idx23(b32);
    const uint8_t side32 = R8(PES6_PLAYERS + (uint32_t)idx32 * 0x240u + 0x13u);

    uint32_t lim = ((uint32_t)R8(0x08A2F3F0u) << 2) / 3u;
    if (lim < R8(0x090BAC3Eu)) W8(0x090BAC3Eu, (uint8_t)lim);

    if (RS16(0x090BAC38u) != 1 && G1(0x08DCF318u) == 0) {
        const int16_t t = RS16(0x090BAC38u);
        if (t == 0) return 0;
        W16(0x090BAC38u, (uint16_t)(t - 1));
        return 0;
    }

    const uint8_t b33 = R8(0x090BAC33u);
    const int idx33 = idx23(b33);
    const uint32_t rec33 = PES6_PLAYERS + (uint32_t)idx33 * 0x240u;
    const int iVar7 = idx33 * 0x240;             /* record offset used by the PSP globals */
    const uint8_t b31 = R8(0x090BAC31u);
    const uint8_t b30 = R8(0x090BAC30u);
    const int idx_mapped = idx23(R8((uint32_t)R8(rec33 + 0x13u) * 2u + 0x08A2F64Fu));

    W16(0x090BAC38u, 0);                         /* consume the pending ticket */
    uint32_t u15 = 0, u14 = 0, sum = 0, p = 0x08A2F600u;
    do {
        u14 = u15;
        u15 = u14 + 1;
        sum += R32(p + 0x24u);
        p += 4;
    } while (sum < R32(0x090BAC40u) && u15 < 128);
    /* PES 5/PES 6 keep the tick count in the ticket list; 128 is only a safety cap. */

    /* Type 3 with a booking/severity flag, and type 4: direct foul. */
    if (b31 == 3) {
        const uint32_t slot = R8(PES6_PLAYERS + (uint32_t)idx32 * 0x240u + 0x11u);
        const uint32_t team = R8(PES6_PLAYERS + (uint32_t)idx32 * 0x240u + 0x12u);
        if (R8(slot * 0x348u + team * 0x6900u + 0x08A3022Du) != 0) {
            W16(0x090BAC38u, 0);
            return 1;
        }
    }
    if (b31 == 4) { W16(0x090BAC38u, 0); return 1; }

    const int mode_ok = R8(0x08A2F415u) != 5 || G1(0x08F43520u) != 0;
    const int16_t touch = RS16(ball + 0x84u);
    const uint8_t last = R8(0x08A2F64Cu);

    /* Decision 2: shot/ball state 4, last toucher is the challenge target, no advantage. */
    if (mode_ok && (touch == 4 || (RS16(ball + 0xA4u) == 4 &&
            (uint32_t)(R32(ball + 0x88u) + R32(ball + 0xB8u)) < (uint32_t)R8(0x08A2F3F0u))) &&
        b30 != 1 && R8(0x08A2F619u) == b33) {
        const int r = (int)G(0x08FCE288u, (uint32_t)R8(0x090B9C10u));
        if (G1(0x088FBFD4u) == 0) return 2;
        if ((r < 0 ? -r : r) < 0x31 || ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 2;
    }

    /* Decision 3: other ball contacts (2/3, or 1 with height/speed condition). */
    if (mode_ok) {
        const int c3 = touch == 2 || touch == 3 ||
            (touch == 1 && RF(ball + 0x14u) < -256.0f) ||
            (touch == 1 && R32((uint32_t)iVar7 + 0x08A2BEE0u) > 0xA90000u);
        if (c3 && b30 != 1 && R8(0x08A2F619u) == b33) {
            const int r = (int)G(0x08FCE288u, (uint32_t)R8(0x090B9C10u));
            if (G1(0x088FBFD4u) == 0) return 3;
            if ((r < 0 ? -r : r) < 0x31 || ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 3;
        }
    }

    /* Did the ball/contact ticket list already mention this player? (PES 5 scan of the list). */
    int seen = 0;
    if ((int)u15 > 1) {
        int k = 1;
        int tail = 0;
        if ((int)u14 < 9) tail = k < (int)u15;
        else {
            const int iv = 0x08A2F601;
            do {
                k += 8;
                seen |= R8((uint32_t)iv + 0x19u) == b33 || R8((uint32_t)iv + 0x1Au) == b33 ||
                        R8((uint32_t)iv + 0x1Bu) == b33 || R8((uint32_t)iv + 0x1Cu) == b33 ||
                        R8((uint32_t)iv + 0x1Du) == b33 || R8((uint32_t)iv + 0x1Eu) == b33 ||
                        R8((uint32_t)iv + 0x1Fu) == b33 || R8((uint32_t)iv + 0x20u) == b33;
            } while (k < (int)u14 - 7);
            tail = k < (int)u15;
            if (tail) {
                int iv = 0x08A2F600 + k;
                do { k++; seen |= R8((uint32_t)iv + 0x19u) == b33; iv++; } while (k < (int)u15);
                tail = 0;
            }
        }
        if (tail) {
            int iv = 0x08A2F600 + k;
            do { k++; seen |= R8((uint32_t)iv + 0x19u) == b33; iv++; } while (k < (int)u15);
        }
    }

    /* Decision 4: header/loose-ball contact with a geometric/orientation test. */
    if (mode_ok) {
        const int th = RS16(ball + 0x84u);
        int cond = 0;
        int side = side32;
        if ((th == 1 || th == 8) && R8(0x08A2F619u) >= 1 && R8(0x08A2F619u) < 0x17) {
            const uint8_t p619 = R8(0x08A2F619u);
            const int i619 = idx23(p619);
            if (R8(rec33 + 0x13u) == R8(PES6_PLAYERS + (uint32_t)i619 * 0x240u + 0x13u))
                side = R8(rec33 + 0x13u);
        }
        if (side == side32) {
            /* The analogue of PES 5's BDEBE0(team,0,0) / PES 6 08FACE40(team,0,0). */
            if (G3(0x08FACE40u, (uint32_t)side, 0, 0) != 0 && RS16(0x090BAEB8u) == 0) {
                const uint8_t p619 = R8(0x08A2F619u);
                const int i619 = idx23(p619);
                const uint8_t p49 = R8(PES6_PLAYERS + (uint32_t)i619 * 0x240u + 0x49u);
                const int i49 = idx23(p49);
                const int card_ok = b31 < 5 || R8(0x08A2F6FDu + (uint32_t)side32) != 0;
                int geo_ok = 0;
                if (!card_ok) {
                    const int16_t a = RS16(PES6_PLAYERS + (uint32_t)i619 * 0x240u + 0x14u);
                    const int b = (int)G3(0x08FE6168u, R32(PES6_PLAYERS + (uint32_t)i49 * 0x240u + 0xE0u),
                                          R32(PES6_PLAYERS + (uint32_t)i49 * 0x240u + 0xE8u), 0);
                    geo_ok = (a == b && RS16(ball + 0x84u) == 1);
                } else geo_ok = 1;
                (void)p619;
                if (geo_ok && G1(0x08FACA48u) != 0) {
                    const int r = (int)G(0x08FCE288u, (uint32_t)R8(0x090B9C10u));
                    if (G1(0x088FBFD4u) == 0) return 4;
                    if ((r < 0 ? -r : r) < 0x15 /* PES5 threshold for code 4 */ ||
                        ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 4;
                }
            }
        }
    }

    (void)seen;
    /* Decision 5: ball in the danger/penalty area with a legal challenge window. */
    if (mode_ok) {
        const int th = RS16(ball + 0x84u);
        int route = 0;
        int side = side32;
        if (last == 0 || last > 0x16 || R8(rec33 + 0x13u) == R8(PES6_PLAYERS + (uint32_t)idx23(last) * 0x240u + 0x13u)) {
            const uint8_t st = R8(rec33 + 0x16u);
            if (th == 0) route = (st == 0x14);
            else if (th == 0x0B || th == 5) route = (st == 0x14 || st == 0x0E);
            else route = (st == 0x0E);
            if (th == 0) {
                if (R8(0x08A2F619u) != b33 && R8(0x08A2F61Au) != b33) route = 0;
            }
        } else {
            if (R8(rec33 + 0x13u) != R8(PES6_PLAYERS + (uint32_t)idx23(last) * 0x240u + 0x13u)) {
                const uint8_t st = R8(rec33 + 0x16u);
                if (th == 0) route = (st == 0x14);
                else if (th == 0x0B || th == 5) route = (st == 0x14 || st == 0x0E);
                else route = (st == 0x0E);
                if (th == 0 && R8(0x08A2F619u) != b33 && R8(0x08A2F61Au) != b33) route = 0;
            } else side = R8(rec33 + 0x13u);
        }
        if (!route) {
            if (R8(PES6_PLAYERS + (uint32_t)idx_mapped * 0x240u) != b33) side = -1;
        }
        if (side >= 0 && G3(0x08FACE40u, (uint32_t)side, 0, 0) != 0) {
            int clean = 1;
            uint32_t n = (uint32_t)R8(0x08A2F3F0u) >> 1;
            const uint32_t rnd = G(0x08916D3Cu, 0xE0u);
            if ((int)rnd < (int)n) n = rnd;
            for (uint32_t k = 0; k < n; k++) {
                const float ax = fabsf(RF(ball + 0x47Cu + k * 4u));
                const float az = fabsf(RF(ball + 0xB7Cu + k * 4u));
                if (ax > 13465.0f || az > 8729.0f) clean = 0;
            }
            if (clean && RS16(0x090BAEB8u) == 0 && (b31 < 5 || R8(0x08A2F6FDu + (uint32_t)side32) != 0) &&
                G1(0x08FAC0C0u) != 0) {
                const int r = (int)G(0x08FCE288u, (uint32_t)R8(0x090B9C10u));
                if (G1(0x088FBFD4u) == 0) return 5;
                if ((r < 0 ? -r : r) < 0x14 /* PES5 threshold: 20, PES6 uses 21 */ ||
                    ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 5;
            }
        }
    }

    /* Decision 6 / fallback: final goal-side check. */
    if (R8(0x08A2F415u) == 5 && G1(0x08F43520u) == 0) return 1;
    {
        const int side = R8(rec33 + 0x13u);
        const int ok = G3(0x08FACE40u, (uint32_t)side, 1, 0);
        if (ok == 0 || RS16(0x090BAEB8u) != 0 || G1(0x08FABA78u) == 0) return 1;
        return 6;
    }
}

/* Replacement for foul_check (0x08FAEC18) when the PES 5 referee is selected. */
void pes6_referee_foul_check(void) {
    if (!g_pes5) { psp_orig_foul_check(); return; }

    /* Same per-frame state upkeep as the original wrapper: timer, frame counter and the two
     * event feeders (08FAEB10, 08FAE5C0) that maintain the foul ticket. */
    const uint8_t t = R8(0x090BAC3Eu);
    if (t) W8(0x090BAC3Eu, (uint8_t)(t - 1));
    psp_write32(0x090BAC40u, R32(0x090BAC40u) + 1);
    G1(0x08FAEB10u);
    G1(0x08FAE5C0u);

    const int code = pes5_foul_decision();
    const uint32_t ret = guest_call(0x08FACF88u, (uint32_t)code, PES6_STATE, 0, 0);
    psp_cpu.r[2] = ret;
}
