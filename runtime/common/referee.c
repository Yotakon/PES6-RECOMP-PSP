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
 * Returns 0..6 (1 and 4/5/6 are fouls; 2/3 are rejected claims).
 *
 * Verified in the PES 6 PSP ISO with the CWCheat code cave (tools/referee_pes5):
 * for the same injected type-3 ticket and ball state, PES 6 returns 3 (no whistle)
 * while the PES 5 decision returns 1 (immediate foul). */
static int pes5_foul_decision(void) {
    const uint32_t ball = R32(PES6_BALL);
    if (!ball) return 0;
    if (RS16(0x090BAC38u) == 0) return 0;

    const uint8_t b32 = R8(0x090BAC32u), b33 = R8(0x090BAC33u);
    const int idx32 = idx23(b32), idx33 = idx23(b33);
    const uint8_t side32 = R8(PES6_PLAYERS + (uint32_t)idx32 * 0x240u + 0x13u);
    const uint8_t side33 = R8(PES6_PLAYERS + (uint32_t)idx33 * 0x240u + 0x13u);
    const uint32_t rec33 = PES6_PLAYERS + (uint32_t)idx33 * 0x240u;
    const int iVar7 = idx33 * 0x240;             /* record offset used by the PSP globals */
    const uint8_t b31 = R8(0x090BAC31u), b30 = R8(0x090BAC30u);

    uint32_t lim = ((uint32_t)R8(0x08A2F3F0u) << 2) / 3u;
    if (lim < R8(0x090BAC3Eu)) W8(0x090BAC3Eu, (uint8_t)lim);

    if (RS16(0x090BAC38u) != 1 && G1(0x08DCF318u) == 0) {
        const int16_t t = RS16(0x090BAC38u);
        if (t == 0) return 0;
        W16(0x090BAC38u, (uint16_t)(t - 1));
        return 0;
    }

    const int idx_mapped = idx23(R8((uint32_t)side33 * 2u + 0x08A2F64Fu));
    W16(0x090BAC38u, 0);                         /* consume the pending ticket */
    uint32_t u15 = 0, u14 = 0, sum = 0, p = 0x08A2F600u;
    do {
        u14 = u15; u15 = u14 + 1;
        sum += R32(p + 0x24u);
        p += 4;
    } while (sum < R32(0x090BAC40u) && u15 < 0x100u);

    /* PES 5 decision 1: type > 2 calls 00BDCFC0 (card/bookkeeping + c1da40), which
     * returns 1/2 in a normal match -> immediate foul. PES 6 only special-cases
     * type 3 with a card flag and type 4. */
    if (b31 > 2) { W16(0x090BAC38u, 0); return 1; }

    const int mode_ok = R8(0x08A2F415u) != 5 || G1(0x08F43520u) != 0;
    const int16_t touch = RS16(ball + 0x84u);
    const uint8_t last619 = R8(0x08A2F619u);
    const uint8_t last64c = R8(0x08A2F64Cu);

    /* Decision 2: shot/ball state 4, last toucher is the challenge target, no advantage. */
    if (mode_ok && (touch == 4 || (RS16(ball + 0xA4u) == 4 &&
            (uint32_t)(R32(ball + 0x88u) + R32(ball + 0xB8u)) < (uint32_t)R8(0x08A2F3F0u))) &&
        b30 != 1 && last619 == b33) {
        const int r = (int)G(0x08FCE288u, (uint32_t)R8(0x090B9C10u));
        if (G1(0x088FBFD4u) == 0) return 2;
        if ((r < 0 ? -r : r) < 0x31 || ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 2;
    }

    /* Decision 3: other ball contacts (2/3, or 1 with height/speed condition). */
    if (mode_ok) {
        const int c3 = touch == 2 || touch == 3 ||
            (touch == 1 && RF(ball + 0x14u) < -256.0f) ||
            (touch == 1 && R32((uint32_t)iVar7 + 0x08A2BEE0u) > 0xA90000u);
        if (c3 && b30 != 1 && last619 == b33) {
            const int r = (int)G(0x08FCE288u, (uint32_t)R8(0x090B9C10u));
            if (G1(0x088FBFD4u) == 0) return 3;
            if ((r < 0 ? -r : r) < 0x31 || ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 3;
        }
    }

    /* Did the ball/contact ticket list already mention this player? */
    int seen = 0;
    if ((int)u15 > 1) {
        int k = 1;
        if ((int)u14 >= 9) {
            int iv = 0x08A2F601;
            do {
                k += 8;
                seen |= R8((uint32_t)iv + 0x19u) == b33 || R8((uint32_t)iv + 0x1Au) == b33 ||
                        R8((uint32_t)iv + 0x1Bu) == b33 || R8((uint32_t)iv + 0x1Cu) == b33 ||
                        R8((uint32_t)iv + 0x1Du) == b33 || R8((uint32_t)iv + 0x1Eu) == b33 ||
                        R8((uint32_t)iv + 0x1Fu) == b33 || R8((uint32_t)iv + 0x20u) == b33;
                iv += 8;
            } while (k < (int)u14 - 7);
        }
        while (k < (int)u15) {
            seen |= R8(0x08A2F600u + (uint32_t)k + 0x19u) == b33;
            k++;
        }
    }

    /* Decision 4: header/loose-ball contact with a geometric/orientation test. */
    if (mode_ok) {
        const int th = RS16(ball + 0x84u);
        int go4 = 0;
        if ((th == 1 || th == 8) && last619 == b33) {
            go4 = 1;                             /* PES 5: exact last-toucher equality */
        } else {
            if (last619 != 0 && last619 < 0x17) {
                const int i1 = idx23(last619);
                if (R8(PES6_PLAYERS + (uint32_t)i1 * 0x240u + 0x13u) == side33 && seen) {
                    if (b33 != R8(PES6_PLAYERS + (uint32_t)i1 * 0x240u + 0x49u)) go4 = 1;
                }
            }
            if (!go4 && last64c != 0 && last64c < 0x17) {
                const int i2 = idx23(last64c);
                if (R8(PES6_PLAYERS + (uint32_t)i2 * 0x240u + 0x13u) == side33 && seen) {
                    const int j = idx23(last619);
                    if (b33 != R8(PES6_PLAYERS + (uint32_t)j * 0x240u + 0x49u)) go4 = 1;
                }
            }
            if (!go4 && (th == 0xb || th == 10 || th == 0xe || th == 0xf) && b31 < 3) {
                if (G(0x08E25098u, rec33) == 0) go4 = 1;
            }
        }
        if (go4 && G3(0x08FACE40u, (uint32_t)side33, 0, 0) != 0 && RS16(0x090BAEB8u) == 0) {
            int geo_ok = 1;
            if (b31 > 4 && R8(0x08A2F6FDu + (uint32_t)side32) == 0) {
                const int i1 = idx23(last619);
                const int i49 = idx23(R8(PES6_PLAYERS + (uint32_t)i1 * 0x240u + 0x49u));
                const int16_t a = RS16(PES6_PLAYERS + (uint32_t)i1 * 0x240u + 0x14u);
                const int b = (int)G3(0x08FE6168u,
                                      R32(PES6_PLAYERS + (uint32_t)i49 * 0x240u + 0xE0u),
                                      R32(PES6_PLAYERS + (uint32_t)i49 * 0x240u + 0xE8u), 0);
                geo_ok = (a == b && RS16(ball + 0x84u) == 1);
            }
            if (geo_ok && G1(0x08FACA48u) != 0) {
                const int r = (int)G(0x08FCE288u, (uint32_t)R8(0x090B9C10u));
                if (G1(0x088FBFD4u) == 0) return 4;
                if ((r < 0 ? -r : r) < 0x15 ||
                    ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 4;
            }
        }
    }

    /* Decision 5: ball in the danger/penalty area with a legal challenge window. */
    if (mode_ok) {
        const int th = RS16(ball + 0x84u);
        const uint8_t st = R8(rec33 + 0x16u);
        int go5 = 0;
        if (last64c != 0 && last64c < 0x17 &&
            R8(PES6_PLAYERS + (uint32_t)idx23(last64c) * 0x240u + 0x13u) == side33)
            go5 = 1;
        if (!go5) {
            if (th == 0 || th == 0xb || th == 5) {
                if (st == 0x14) {
                    if (R8(PES6_PLAYERS + (uint32_t)idx_mapped * 0x240u) == b33) go5 = 1;
                } else if (last619 == b33 || R8(0x08A2F61Au) == b33) {
                    go5 = 1;
                } else if (R8(PES6_PLAYERS + (uint32_t)idx_mapped * 0x240u) == b33) {
                    go5 = 1;
                }
            } else {
                if (st == 0x0e) {
                    if (last619 == b33 || R8(0x08A2F61Au) == b33) go5 = 1;
                    else if (R8(PES6_PLAYERS + (uint32_t)idx_mapped * 0x240u) == b33) go5 = 1;
                } else if (R8(PES6_PLAYERS + (uint32_t)idx_mapped * 0x240u) == b33) {
                    go5 = 1;
                }
            }
        }
        if (go5 && G3(0x08FACE40u, (uint32_t)side33, 0, 0) != 0) {
            int clean = 1;
            uint32_t n = (uint32_t)R8(0x08A2F3F0u) >> 1;
            const uint32_t rnd = G(0x08916D3Cu, 0xE0u);
            if ((int)rnd < (int)n) n = G(0x08916D3Cu, 0xE0u);
            for (uint32_t k = 0; k < n; k++) {
                const float ax = fabsf(RF(ball + 0x47Cu + k * 4u));
                const float az = fabsf(RF(ball + 0xB7Cu + k * 4u));
                if (ax > 13465.0f || az > 8729.0f) clean = 0;
            }
            if (clean && RS16(0x090BAEB8u) == 0 &&
                (b31 < 5 || R8(0x08A2F6FDu + (uint32_t)side32) != 0) &&
                G1(0x08FAC0C0u) != 0) {
                const int r = (int)G(0x08FCE288u, (uint32_t)R8(0x090B9C10u));
                if (G1(0x088FBFD4u) == 0) return 5;
                if ((r < 0 ? -r : r) < 0x15 ||
                    ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 5;
            }
        }
    }

    /* Decision 6 / fallback: final goal-side check. */
    if (R8(0x08A2F415u) == 5 && G1(0x08F43520u) == 0) return 1;
    if (G3(0x08FACE40u, (uint32_t)side33, 1, 0) == 0 || RS16(0x090BAEB8u) != 0 ||
        G1(0x08FABA78u) == 0) return 1;
    return 6;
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
