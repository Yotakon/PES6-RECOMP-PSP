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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void psp_orig_foul_check(void);
extern void psp_orig_contact_ticket(void);

static int g_pes5;

void pes6_referee_set_mode(int referee_pes5) { g_pes5 = referee_pes5 != 0; }
int  pes6_referee_is_pes5(void) { return g_pes5; }

/* Test-only guest-call overrides (active only while PES6_REF_TEST=1 runs its checks). */
#define REF_MOCK_MAX 16
struct ref_mock {
    uint32_t fn, a0, a1, ret, hits;
    uint8_t a0_check, a1_check;
};
static struct ref_mock g_ref_mocks[REF_MOCK_MAX];
static int g_ref_mock_n;

/* Call a recompiled guest routine with the MIPS o32 argument registers (a0..a3) and
 * return its v0. The caller's CPU state is restored. */
static uint32_t guest_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    if (!fn) return 0;
    if (g_ref_mock_n) {
        for (int i = 0; i < g_ref_mock_n; i++) {
            struct ref_mock *m = &g_ref_mocks[i];
            if (m->fn == fn && (!m->a0_check || m->a0 == a0) && (!m->a1_check || m->a1 == a1)) {
                m->hits++;
                return m->ret;
            }
        }
    }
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

/* Six GPR arguments: PSP o32 passes args 5 and 6 in $t0/$t1 (a4/a5). */
static uint32_t guest_call6(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2,
                            uint32_t a3, uint32_t a4, uint32_t a5) {
    psp_cpu_state saved = psp_cpu;
    psp_cpu.r[4] = a0; psp_cpu.r[5] = a1; psp_cpu.r[6] = a2; psp_cpu.r[7] = a3;
    psp_cpu.r[8] = a4; psp_cpu.r[9] = a5;
    psp_cpu.r[29] = (saved.r[29] - 0x200u) & ~15u;
    psp_cpu.r[31] = 0;
    psp_dispatch(fn);
    const uint32_t ret = psp_cpu.r[2];
    psp_cpu = saved;
    return ret;
}

static void ref_mock_reset(void) { g_ref_mock_n = 0; }
static void ref_mock_add2(uint32_t fn, int a0_check, uint32_t a0, int a1_check,
                          uint32_t a1, uint32_t ret) {
    if (g_ref_mock_n >= REF_MOCK_MAX) return;
    struct ref_mock *m = &g_ref_mocks[g_ref_mock_n++];
    m->fn = fn; m->a0 = a0; m->a1 = a1; m->ret = ret; m->hits = 0;
    m->a0_check = (uint8_t)(a0_check != 0);
    m->a1_check = (uint8_t)(a1_check != 0);
}
static void ref_mock_add(uint32_t fn, int a1_check, uint32_t a1, uint32_t ret) {
    ref_mock_add2(fn, 0, 0, a1_check, a1, ret);
}
static void ref_mock_add_a0(uint32_t fn, uint32_t a0, uint32_t ret) {
    ref_mock_add2(fn, 1, a0, 0, 0, ret);
}
static uint32_t ref_mock_hits(uint32_t fn, int a1_check, uint32_t a1) {
    for (int i = 0; i < g_ref_mock_n; i++) {
        struct ref_mock *m = &g_ref_mocks[i];
        if (m->fn == fn && (!m->a1_check || !a1_check || m->a1 == a1)) return m->hits;
    }
    return 0;
}
static uint32_t ref_mock_a0_hits(uint32_t fn, uint32_t a0) {
    for (int i = 0; i < g_ref_mock_n; i++) {
        struct ref_mock *m = &g_ref_mocks[i];
        if (m->fn == fn && m->a0_check && m->a0 == a0) return m->hits;
    }
    return 0;
}

static inline uint8_t  R8(uint32_t a)  { return psp_read8(a); }
static inline uint16_t R16(uint32_t a) { return psp_read16(a); }
static inline int16_t  RS16(uint32_t a){ return (int16_t)psp_read16(a); }
static inline uint32_t R32(uint32_t a) { return psp_read32(a); }
static inline float RF(uint32_t a) { uint32_t w = psp_read32(a); float f; memcpy(&f, &w, 4); return f; }
static inline uint32_t FB(float f) { uint32_t w; memcpy(&w, &f, 4); return w; }
static inline void W8(uint32_t a, uint8_t v)  { psp_write8(a, v); }
static inline void W16(uint32_t a, uint16_t v){ psp_write16(a, v); }
static inline void W32(uint32_t a, uint32_t v){ psp_write32(a, v); }

static inline int idx23(uint8_t v) { return v == 0xff ? 1 : (int)v % 0x17; }

#define PES6_BALL       0x089C43F4u
#define PES6_PLAYERS    0x08A2BDD0u
#define PES6_STATE      0x090BABE0u

/* PES 5 card bookkeeping (0x00BDFF20/0x00BDD160) and availability check (0x00C1D730/
 * 0x00C1DA40) over PES 6's real match-sheet fields.  PES 5/PES 6 mapping confirmed from
 * the decompiled game.ovl code:
 *   sheet +0x42 (on field)          -> PES 6 +0xD4
 *   +0xCD yellow / +0xCE red        -> PES 6 +0xD5 / +0xD6
 *   +0xE8 int condition (00278380)  -> PES 6 +0xF0 byte condition (088E12B0(ptr,0))
 *   +0x105 / +0x107 flags           -> PES 6 +0xF8 / +0xF9 (cf. 00C073D0 vs 09035FA8)
 *   +0x14 / +0xCF flags             -> PES 6 +0x14 / +0xD7 (cf. 09038210/09033B88)
 *   PES 5 00273A60(0,0) lineup/condition fix-up -> PES 6 088DDD10(0,0)
 *   lineup block 0x55CC40 + team*0xDE -> 0892DE48(team) + team*0xF0, slots at +0x8C
 *   subs count/start 0x55D14A/14C   -> 0x08A2F6F6/6F8[team]; entries 0x08A2F2B0 +
 *                                      team*0x8B + n*8 (+0x52/+0x53 players)
 *   max subs 0x55CE13               -> 0x08A2F3DB; total lineup 00298170 -> 088FC130
 *   is_net_match 002CD500           -> 0893E9B0 */
#define PES6_SHEETS 0x08A30158u

static inline uint32_t pes5_sheet(uint8_t team, uint8_t slot) {
    return PES6_SHEETS + (uint32_t)team * 0x6900u + (uint32_t)slot * 0x348u;
}

static int pes5_c1d730(int team) {
    const uint32_t lineup = G(0x0892DE48u, (uint32_t)team);
    if (!lineup) return 0;
    const uint32_t sheet_base = PES6_SHEETS + (uint32_t)team * 0x6900u;
    int pi[11];
    int iVar11 = 0;
    for (int i = 0; i < 11; i++) {
        const uint8_t slot = R8(lineup + 0x8Cu + (uint32_t)i);
        pi[i] = 0;
        const uint32_t sh = sheet_base + (uint32_t)slot * 0x348u;
        if (R8(sh + 0xD4u) == 0 && R8(sh + 0xD6u) == 0 && R8(sh + 0xD5u) < 2) {
            const uint32_t cond = guest_call(0x088E12B0u, sh + 0xF0u, 0, 0, 0);
            if (cond == 1 || cond == 0) {
                if (R8(sh + 0xF8u) != 0) pi[i] = 1;
            } else if (cond == 2) {
                pi[i] = 1;
            }
        }
        if (R8(sh + 0xD4u) == 0) {
            if (pi[i] != 0) {
                const uint32_t cnt = R8((uint32_t)team + 0x08A2F6F6u);
                if (cnt != 0) {
                    uint32_t e = 0x08A2F2B0u + (uint32_t)team * 0x8Bu +
                                 (uint32_t)R8((uint32_t)team + 0x08A2F6F8u) * 8u;
                    for (uint32_t j = 0; j < cnt; j++, e += 8u) {
                        if (slot == R8(e + 0x53u)) {
                            iVar11++;
                            break;
                        }
                    }
                }
            }
        } else {
            iVar11++;
        }
    }
    if (iVar11 >= 7) return 0;
    if (G1(0x0893E9B0u) != 0) return 1;          /* is_net_match() != 0 */
    int unavailable = 0;
    for (int i = 0; i < 11; i++) if (pi[i] != 0) unavailable++;
    if (unavailable == 0) return 1;
    int count = 0;
    const int rem = (int)R8(0x08A2F3DBu) - (int)R8((uint32_t)team + 0x08A2F6F8u);
    const int total = (int)(G1(0x088FC130u) & 0xFFu);
    if (total > 11) {
        for (int i = 11; i < total; i++) {
            const uint8_t slot = R8(lineup + 0x8Cu + (uint32_t)i);
            const uint32_t sh = sheet_base + (uint32_t)slot * 0x348u;
            if (R8(sh + 0xD4u) != 0 && R8(sh + 0x14u) == 0 && R8(sh + 0xD7u) == 0)
                count++;
        }
    }
    if (rem <= count) count = rem;
    return count < 1 ? 1 : 2;
}

static int pes5_c1da40(void) {
    const int a = pes5_c1d730(0);
    const int b = pes5_c1d730(1);
    if (a == 1 || b == 1) return 1;
    if (a == 2 || b == 2) return 2;
    return 0;
}

/* 0x00BDCFC0 probe used by 0x00BDED10: temporarily apply the card, run 00C1DA40, restore. */
static int pes5_card_probe(uint32_t rec, uint8_t type) {
    if (type != 3 && type != 4) return pes5_c1da40();
    const uint8_t slot = R8(rec + 0x11u), team = R8(rec + 0x12u);
    if (slot >= 32 || team >= 2) return pes5_c1da40();
    const uint32_t sh = pes5_sheet(team, slot);
    const uint8_t saved_active = R8(sh + 0xD4u);
    const uint8_t saved_y = R8(sh + 0xD5u), saved_r = R8(sh + 0xD6u);
    if (type == 4) {
        W8(sh + 0xD6u, (uint8_t)(saved_r + 1u));
        W8(sh + 0xD4u, 0);
    } else {
        const uint8_t y = (uint8_t)(saved_y + 1u);
        W8(sh + 0xD5u, y);
        if (y > 1) W8(sh + 0xD4u, 0);
    }
    const int res = pes5_c1da40();
    W8(sh + 0xD4u, saved_active);
    W8(sh + 0xD5u, saved_y);
    W8(sh + 0xD6u, saved_r);
    return res;
}

/* 0x00BDD160 booking: PES 6 card callbacks (09003040/06340/06780) use 08FAB6E8 +
 * 08FAB4F8, copy sheet+0xE6 to +0xE4, run 088DDD10 and the 08DB50B8/08FE5C18/
 * 08DB52A0/088E20FC presentation check, and publish FF05/06/07.  HUD request
 * 0x00B4F8B0(0) has the same bit layout as 08F3FEE8(0).  The PES 5 phase_set(1,6)
 * and network card callbacks are covered by PES 6's stoppage_start (08DFDEA0(1,10)
 * and 08FAB160 snapshot) inside pes6_whistle_present(). */
static void pes5_bdd160_book(uint32_t rec, uint8_t type) {
    guest_call(0x08F3FEE8u, 0, 0, 0, 0);
    const uint8_t slot = R8(rec + 0x11u), team = R8(rec + 0x12u);
    if (slot < 32 && team < 2) {
        const uint32_t sh = pes5_sheet(team, slot);
        W16(sh + 0xE4u, R16(sh + 0xE6u));
        if (type == 3 || type == 4) {
            guest_call(0x08FAB6E8u, rec, type, 0, 0);
            guest_call(0x08FAB4F8u, rec, 0, 0, 0);
            if (guest_call(0x08DB50B8u, rec, 0, 0, 0) != 0 &&
                guest_call(0x08FE5C18u, rec, 0, 0, 0) == 0) {
                const uint32_t v = guest_call(0x08DB52A0u, rec, 0, 0, 0);
                guest_call(0x088E20FCu, v, 0, 0, 0);
            }
            W8(0x08A2FF05u, 1);
            W8(0x08A2FF06u, team);
            W8(0x08A2FF07u, slot);
        }
    }
    /* PES 5 00BDD160 calls 00273A60(0,0) unconditionally (PES 6 088DDD10(0,0)). */
    guest_call(0x088DDD10u, 0, 0, 0, 0);
    W8(0x08A2F5DCu, 1);
}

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

    /* PES 5 decision 1: type > 2 calls 00BDCFC0 (temporary card + 00C1DA40 probe);
     * only a 1/2 result (team short of players / abandonment condition) returns 1. */
    if (b31 > 2) {
        const int c1 = pes5_card_probe(PES6_PLAYERS + (uint32_t)idx32 * 0x240u, b31);
        if (c1 == 1 || c1 == 2) { W16(0x090BAC38u, 0); return 1; }
    }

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

static inline int player_side(uint8_t p) {
    return R8(PES6_PLAYERS + (uint32_t)idx23(p) * 0x240u + 0x13u);
}

/* PES 6 whistle presentation (same calls as 0x08FACF88's whistle tail). */
static uint32_t pes6_whistle_present(void) {
    if (R8(0x08A2FFB8u) != 0) {
        const uint32_t p = G(0x088E1C2Cu, R32(0x08A2FFB9u));
        if (p) W8(p + 7u, 0);
    }
    const uint32_t u = G(0x09009118u, 4u);
    guest_call(0x090091B8u, 4u, u, 0, 0);
    if (G1(0x0893E9B0u) != 0)
        guest_call(0x08C45FF0u, 0xFFFFFFF7u, 0x08FAB160u, 0x08C46E00u, 6u);
    return 1;
}

/* PES 5 dispatcher (0x00BDFF20) over PES 6's state block 0x090BABE0.
 * Field offsets match 00BDD530/00BDD420 and 08FAB8E0/08FAB7D8:
 *   +0 active, +2 type, +4/+5 players, +0x14 holder, +0x15 ball state,
 *   +0x16/17/18 change flags, +0x1c code, +0x20 whistle, +0x22 cancelled,
 *   +0x34 frame counter.  PES 5 globals are mapped to the PES 6 decision block:
 *   ca8f10->bac30, ca8f11->bac31, ca8f19->bac32, ca8f1a->bac33,
 *   ca8f1b->bac34, ca8f1c->bac3e, ca8f14->bac38 (0 instead of 0x7fff sentinel),
 *   ca9548->090baeb8 (0), ca8f04->STATE+0x34, ca8f08->090bac18 (unused by PES 6). */
static uint32_t pes5_dispatch(uint32_t code) {
    if (code == 1 || code == 4 || code == 5 || code == 6) {
        W8(PES6_STATE + 0x22u, 0);
        W8(PES6_STATE + 0x20u, 0);
        psp_write32(PES6_STATE + 0x34u, 0);
    }
    if (code == 1) {
        pes5_bdd160_book(PES6_PLAYERS + (uint32_t)idx23(R8(0x090BAC32u)) * 0x240u,
                         R8(0x090BAC31u));
        return pes6_whistle_present();
    }
    if (code == 4 || code == 5 || code == 6)
        guest_call(0x08FAB8E0u, PES6_STATE, code, 0, 0);
    if (R8(PES6_STATE) == 0) return 0;

    const uint32_t phase = G1(0x08DCF318u);
    const uint32_t frame = R32(PES6_STATE + 0x34u) + 1u;
    psp_write32(PES6_STATE + 0x34u, frame);
    const uint32_t ml = R8(0x08A2F3F0u);
    const uint32_t mode = R8(0x08A2F415u);
    if (frame == ml / 6u && (mode != 5 || G1(0x08F43E60u) != 0 || G1(0x08F43CD0u) != 0)) {
        W8(0x090BAC18u, (uint8_t)ml);
        /* PES 5 00B4F7D0(0) + 00B4F7A0() -> PES 6 HUD request API (08F3FE80 / 08F3FEE8). */
        guest_call(0x08F3FE80u, 0, 0, 0, 0);
        guest_call(0x08F3FEE8u, 0, 0, 0, 0);
    }

    const uint32_t ball = R32(PES6_BALL);
    const uint8_t holder = R8(0x08A2F619u);
    const uint8_t last = R8(0x08A2F64Cu);
    const int ball_state = ball ? (int)RS16(ball + 0x84u) : 0;
    if (R8(PES6_STATE + 0x14u) != holder) W8(PES6_STATE + 0x16u, 1);
    if (last != 0) W8(PES6_STATE + 0x17u, 1);
    if ((int)R8(PES6_STATE + 0x15u) != ball_state) W8(PES6_STATE + 0x18u, 1);

    int bVar4 = 1;
    {
        int same = 0;
        if (RS16(0x090BAC38u) != 0) {
            const uint8_t target = R8(0x090BAC33u);
            const uint8_t st5 = R8(PES6_STATE + 5u);
            same = player_side(target) == player_side(st5);
        }
        if (!same) bVar4 = 0;
    }
    const int bVar3 = (phase == 7 || phase == 8);
    if (bVar4 || bVar3) {
        guest_call(0x08F3FE80u, 7, 0, 0, 0);   /* 00B4F7D0(7) */
        W8(PES6_STATE + 0x22u, 0);
        W8(PES6_STATE, 0);
        return 0;
    }

    int cancel = 0;
    const uint8_t st5 = R8(PES6_STATE + 5u);
    if (player_side(holder) == player_side(st5)) {
        const int f18 = R8(PES6_STATE + 0x18u) != 0, f16 = R8(PES6_STATE + 0x16u) != 0;
        if (((f18 || f16) && (ball_state == 1 || ball_state == 2 || ball_state == 3 ||
                              ball_state == 4 || ball_state == 8)) ||
            (f18 && (ball_state == 0 || ball_state == 5) && (ml >> 1) < R32(0x08A2F624u))) {
            cancel = 1;
        } else if (!f18 && (ball_state == 0 || ball_state == 5) && (ml >> 1) < frame) {
            if (last != 0 && player_side(last) == player_side(st5)) cancel = 1;
        }
    }
    if (!cancel && ml * 10u + ml < frame) cancel = 1;
    if (cancel) {
        W8(PES6_STATE + 0x22u, 1);
        W8(PES6_STATE, 0);
        return 0;
    }

    int whistle = 0;
    if (last != 0 && last < 0x17 && player_side(last) != player_side(st5)) whistle = 1;
    if (!whistle && R32(PES6_STATE + 0x1c) != 6 && player_side(holder) == player_side(R8(PES6_STATE + 4u))) {
        const int special_ball = (ball_state != 0xb && ball_state != 10 &&
                                  (uint32_t)(ball_state - 0x0e) > 1u);
        if (special_ball || R8(PES6_STATE + 2u) > 2) {
            whistle = 1;
        } else {
            const uint8_t p5 = R8(PES6_STATE + 5u);
            const uint32_t rec = PES6_PLAYERS + (uint32_t)idx23(p5) * 0x240u;
            if (G(0x08E25098u, rec) != 0) whistle = 1;
        }
    }
    if (!whistle && (R32(PES6_STATE + 0x1c) == 6 || R8(PES6_STATE + 0x16u) ||
                     R8(PES6_STATE + 0x17u) || R8(PES6_STATE + 0x18u) || frame <= ml * 10u)) {
        if (R32(PES6_STATE + 0x1c) == 6 &&
            player_side(holder) == player_side(R8(PES6_STATE + 4u)) &&
            (R8(PES6_STATE + 0x18u) || R8(PES6_STATE + 0x16u)))
            whistle = 1;
        if (!whistle && RS16(0x090BAEB8u) == 0 && phase == 0) return 0;
    }
    if (!whistle) return 0;

    W8(PES6_STATE + 0x20u, 1);
    W16(0x090BAC38u, 0);
    W16(0x090BAEB8u, 0);
    W8(PES6_STATE, 0);
    guest_call(0x08F3FE80u, 7, 0, 0, 0);       /* 00B4F7D0(7) */
    guest_call(0x08FAB7D8u, 1u, PES6_STATE, 0, 0);
    pes5_bdd160_book(PES6_PLAYERS + (uint32_t)idx23(R8(0x090BAC32u)) * 0x240u,
                     R8(0x090BAC31u));
    return pes6_whistle_present();
}

/* Deterministic native self-test for CI (PES6_REF_TEST=1): injects tickets and uses
 * local guest-call overrides only around helper-dependent branches.  It checks the PES 6
 * and PES 5 decisions (normal, red, second yellow, decisions 4/5/6), the under-7 path of
 * 00C1DA40, card booking for first yellow and red, and pes5_dispatch() codes 1/4/5/6
 * (early cancel, HUD clock request, whistle and the two-frame code 6 path).  Every touched
 * byte/global and override is restored before normal play continues. */
static void pes5_ref_test_inject(uint32_t ball, uint8_t type, uint8_t yellow) {
    W8(0x090BAC30u, 0);
    W8(0x090BAC31u, type);
    W8(0x090BAC32u, 1);
    W8(0x090BAC33u, 2);
    W8(0x08A2F619u, 2);
    W8(0x08A2F61Au, 0);
    W16(ball + 0x84u, 2);
    W8(0x08A3FC53u, 0);                 /* 088FBFD4() == 0 */
    const uint8_t slot = R8(PES6_PLAYERS + 0x240u + 0x11u);
    const uint8_t team = R8(PES6_PLAYERS + 0x240u + 0x12u);
    if (slot < 32 && team < 2) W8(pes5_sheet(team, slot) + 0xD5u, yellow);
    psp_write32(0x090BAC40u, 0);        /* ticket list loop -> u15=1, seen=0 */
    W16(0x090BAC38u, 1);
}

static void pes5_ref_test_clear_state(uint32_t ball, uint16_t pend) {
    for (uint32_t a = 0x090BABE0u; a < 0x090BAC20u; a += 4u) psp_write32(a, 0);
    W8(0x090BAC30u, 0);
    W8(0x090BAC31u, 0);
    W8(0x090BAC32u, 2);
    W8(0x090BAC33u, 2);
    W8(0x090BAC34u, 0);
    W16(0x090BAC38u, pend);
    W16(0x090BAEB8u, 0);
    W8(0x08A2F619u, 2);                 /* holder */
    W8(0x08A2F64Cu, 0);                 /* last toucher */
    W8(0x08A2F3F0u, 6);                 /* clock unit: frame 1 == ml/6 */
    W8(0x08A2F415u, 0);                 /* mode 0: mode_ok true without helper */
    W16(ball + 0x84u, 1);               /* special_ball -> whistle */
    W16(ball + 0xA4u, 0);
}

static void pes5_ref_test_dispatch_mocks(void) {
    ref_mock_reset();
    ref_mock_add_a0(0x08F3FE80u, 0, 0);
    ref_mock_add_a0(0x08F3FE80u, 7, 0);
    ref_mock_add_a0(0x08F3FEE8u, 0, 0);
    ref_mock_add(0x08FAB7D8u, 0, 0, 0);
    ref_mock_add(0x09009118u, 0, 0, 0);
    ref_mock_add(0x090091B8u, 0, 0, 0);
    ref_mock_add(0x0893E9B0u, 0, 0, 0);
    ref_mock_add(0x08DCF318u, 0, 0, 0);
    ref_mock_add(0x08F43E60u, 0, 0, 1);
    ref_mock_add(0x08F43CD0u, 0, 0, 1);
    ref_mock_add(0x088DDD10u, 0, 0, 0);
}

/* PES 5 00BE08A0 -> PES 6 08FAEC80 (Phase 1: fall-ticket thresholds).
 *
 * Replaces the PES 6 ticket generator only in PES5 mode, keeping the PES 6 state block,
 * guards and helpers but using the PES 5 accumulation thresholds from Ghidra:
 *   f(stat) = (49.5 - stat) / 49.5
 *   PES 5: 0x23+int(f(E)*17.5*0.3), 0x32+int(f(F)*25*0.3),
 *          100+int(f(10)*50*0.3), 100+int(f(11)*50*0.3),
 *          level-4 gate int(f(11)*45*0.3)+0x5A
 *   PES 6 (original): the same formulas with 0.5 and gate int(f(11)*50*0.5)+100.
 * PES 5 00BE08A0 uses 00C0DE70/00BF1B00/00C2B990/009B1A50; here the PES 6 equivalents
 * 08FCE288/08FBC2F0/08FE6168/08DBD0F8 are used.  The helper 08FE6168 is pure float math. */
static int pes6_contact_dir(float x, float z) {
    if (fabsf(z) < 5160.0f && 9241.0f < fabsf(x)) return x > 0.0f ? 1 : -1;
    return 0;
}

void pes6_referee_contact_ticket(void) {
    if (!g_pes5) { psp_orig_contact_ticket(); return; }

    const uint32_t p1 = psp_cpu.r[4];
    const uint32_t p2 = psp_cpu.r[5];
    const int32_t side = (int32_t)psp_cpu.r[6];
    int16_t force = (int16_t)psp_cpu.r[7];
    const int16_t timer = (int16_t)psp_cpu.r[8];
    const int32_t flag6 = (int32_t)psp_cpu.r[9];
    const uint8_t old44 = R8(0x090BAC44u);
    W8(0x090BAC44u, 0);

    if (force < 1) { psp_cpu.r[2] = 0; return; }
    if (R8(0x08A2FEFDu) != 0 || R16(0x090BAC38u) != 0 || R16(0x090BAEB8u) != 0) {
        psp_cpu.r[2] = 0;
        return;
    }

    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
    if (side == 1) {
        cx = RF(p1 + 0xE0u); cy = RF(p1 + 0xE4u); cz = RF(p1 + 0xE8u);
    } else if (side == 0 || side == 2 || side == 3) {
        cx = RF(p2 + 0xE0u); cy = RF(p2 + 0xE4u); cz = RF(p2 + 0xE8u);
    }
    const uint8_t id1 = R8(p1);
    const uint8_t id2 = R8(p2);

    const int rnd = (int)guest_call(0x08FCE288u,
                                    (uint32_t)(int32_t)(int8_t)R8(0x090B9C10u), 0, 0, 0);
    if (rnd != 0) {
        const int sgn = R8(p1 + 0x12u) == 0 ? 1 : -1;
        const int q = (int16_t)((rnd * sgn) / 9);
        const int adj = (int)((float)q * 2.5f);
        force = (int16_t)(force - adj);
        if (force < 0) force = 0;
    }
    if (force < 0x14) {
        const int16_t face = RS16(p1 + 0x14u);
        const int dir = pes6_contact_dir(cx, cz);
        if (-(int)face == dir) {
            const uint32_t sptr = guest_call(0x08FBC2F0u, 0, 0, 0, 0);
            const int rr = (int)guest_call(0x08FCE288u, 99u, 0, 0, 0);
            if ((int)R8(sptr + 0x12u) < rr || force < 9) force = (int16_t)(force - 10);
            if (force < 0) force = 0;
        }
    }
    if (R8(0x08A2F415u) == 5) {
        if (guest_call(0x08F438D0u, 0, 0, 0, 0) == 0) { psp_cpu.r[2] = 0; return; }
        force = 1;
    }
    if (force < 1) { psp_cpu.r[2] = 0; return; }

    if (flag6 == 0 || side != 0) {
        if (side == 0) {
            W8(0x090BAC20u, 0);
            W8(0x090BAC28u, 1);
        } else {
            W8(0x090BAC20u, 0);
            W8(0x090BAC28u, 0);
            W16(0x090BAC38u, (uint16_t)timer);
        }
    } else {
        W8(0x090BAC20u, 1);
        W8(0x090BAC28u, 0);
    }
    W32(0x090BAC24u, 0);
    W32(0x090BAC2Cu, 0);

    if (old44 == 0) {
        W8(0x090BAC35u, 0);
        const uint32_t idx = id2 == 0xff ? 1u : (uint32_t)id2 % 0x17u;
        const uint32_t team_ptr = R32(0x08A2BDD4u + idx * 0x240u);
        const uint32_t team_info = R32(team_ptr + 4u);
        W8(0x090BAC36u, R8(team_info + 0xCu));
    }
    W8(0x090BAC30u, (uint8_t)side);
    W8(0x090BAC34u, 0);
    for (uint32_t i = 0; i < 8u; i++) {
        if (id2 == R8(0x08A2FFE4u + i * 0x28u + 0x10u)) {
            W8(0x090BAC34u, (uint8_t)(R8(0x08A2FFE4u + i * 0x28u) + 1u));
            break;
        }
    }
    W32(0x08A2F658u, FB(cx));
    W32(0x08A2F65Cu, FB(cy));
    W32(0x08A2F660u, FB(cz));
    W8(0x090BAC32u, id1);
    W8(0x090BAC33u, id2);

    const uint32_t stab = guest_call(0x08FBC2F0u, 0, 0, 0, 0);
    const float f_e = (49.5f - (float)R8(stab + 0x0Eu)) / 49.5f;
    const int16_t t1 = (int16_t)((int)(f_e * 17.5f * 0.3f) + 0x23);
    const float f_f = (49.5f - (float)R8(stab + 0x0Fu)) / 49.5f;
    const int16_t b2 = (int16_t)((int)(f_f * 25.0f * 0.3f));
    const int16_t t2 = (int16_t)(b2 + 0x32);
    const float f_10 = (49.5f - (float)R8(stab + 0x10u)) / 49.5f;
    const int16_t b3 = (int16_t)((int)(f_10 * 50.0f * 0.3f));
    const int16_t t3 = (int16_t)(b3 + 100);
    const float f_11 = (49.5f - (float)R8(stab + 0x11u)) / 49.5f;
    const int16_t b4 = (int16_t)((int)(f_11 * 50.0f * 0.3f));
    const int16_t t4 = (int16_t)(b4 + 100);

    const uint32_t pm = (uint32_t)R8(p1 + 0x11u) * 0x348u +
                        (uint32_t)R8(p1 + 0x12u) * 0x6900u;
    const int16_t meter = RS16(0x08A3023Cu + pm);
    int16_t acc = (int16_t)((int)force + (int)meter);
    uint8_t sev = 1;

    const uint8_t mode2 = R8(0x08A2F5D9u);
    int do_level2 = (mode2 == 0);
    if (mode2 == 1) {
        const int r2 = (int)guest_call(0x08DBD0F8u, 0, 0, 0, 0);
        do_level2 = (uint32_t)(r2 * 0x0F) < R32(0x08A2F60Cu);
    }
    if (do_level2 && meter < t1 && t1 <= acc && acc < t2 &&
        (int16_t)((int)(f_e * 5.0f * 0.3f) + 10) < force) {
        sev = 2;
    }

    const uint8_t card = R8(0x08A3022Du + pm);
    if (card == 0) {
        if (meter < t2 && t2 <= acc && acc < t4) {
            if ((int16_t)((int)(f_f * 20.0f * 0.3f) + 0x28) < force) sev = 3;
            else acc = (int16_t)(b2 + 0x31);
        }
    } else if (meter < t3 && t3 <= acc) {
        if ((int16_t)((int)(f_10 * 20.0f * 0.3f) + 0x28) < force) sev = 3;
        else acc = (int16_t)(b3 + 99);
    }
    if (meter < t4 && t4 <= acc) {
        if ((int16_t)((int)(f_11 * 45.0f * 0.3f) + 0x5A) < force) sev = 4;
        else {
            if (card == 0) sev = 3;
            acc = (int16_t)(b4 + 99);
        }
    }
    if (R8(0x08A2F415u) == 5) sev = 1;
    if (sev == 0 || sev > 4) sev = 1;
    W8(0x090BAC31u, sev);
    W16(0x08A3023Eu + pm, (uint16_t)acc);
    W32(0x090BAC40u, 0);
    W8(0x090BAC3Eu, (uint8_t)(((uint32_t)R8(0x08A2F3F0u) << 2) / 3u));
    psp_cpu.r[2] = 1;
}

static void pes5_ref_test_log(const char *tag) {
    fprintf(stderr, "[refp5test] %s\n", tag);
    fflush(stderr);
}

/* Apples-to-apples test of the Phase 1 body hook: same controlled PES 6 state and force,
 * PES 6 original vs PES 5 ported thresholds.  Uses player record 1 with stats 0 and the
 * real PES 6 helpers (seed 0 makes 08FCE288 return 0 without touching the RNG state we keep). */
static void pes5_contact_test(int *out_p6_41, int *out_p5_41, int *out_p6_118, int *out_p5_118,
                              int *out_meter_ok, int *out_timer_ok, int *out_guard_ok) {
    const uint32_t p1 = PES6_PLAYERS + 0x240u;
    const uint32_t p2 = PES6_PLAYERS + 0x480u;
    const uint32_t pm = 0x348u;                 /* slot 1, team 0 */
    const uint32_t meter_a = 0x08A3023Cu + pm;
    const uint32_t meter_w = 0x08A3023Eu + pm;
    const uint32_t card_a = 0x08A3022Du + pm;
    uint8_t snap_g[0x50];
    for (uint32_t i = 0; i < sizeof snap_g; i++) snap_g[i] = R8(0x090BAC20u + i);
    const uint32_t s_f658 = R32(0x08A2F658u), s_f65c = R32(0x08A2F65Cu), s_f660 = R32(0x08A2F660u);
    const uint8_t s_seed = R8(0x090B9C10u), s_mode = R8(0x08A2F415u);
    const uint8_t s_fefd = R8(0x08A2FEFDu), s_f5d9 = R8(0x08A2F5D9u);
    const uint32_t s_rand = R32(0x090BAE60u);
    const uint32_t stab = (uint32_t)guest_call(0x08FBC2F0u, 0, 0, 0, 0);
    uint8_t snap_stab[8];
    for (uint32_t i = 0; i < sizeof snap_stab; i++) snap_stab[i] = R8(stab + 0xEu + i);
    uint8_t snap_pm[0x16];
    for (uint32_t i = 0; i < sizeof snap_pm; i++) snap_pm[i] = R8(0x08A3022Cu + pm + i);
    /* Player fields used by the ticket: id byte, slot/team bytes, facing short, x/y/z. */
    const uint8_t p1_0 = R8(p1), p1_11 = R8(p1 + 0x11u), p1_12 = R8(p1 + 0x12u);
    const uint16_t p1_14 = R16(p1 + 0x14u);
    const uint32_t p1_e0 = R32(p1 + 0xE0u), p1_e4 = R32(p1 + 0xE4u), p1_e8 = R32(p1 + 0xE8u);
    const uint8_t p2_0 = R8(p2), p2_11 = R8(p2 + 0x11u), p2_12 = R8(p2 + 0x12u);
    const uint16_t p2_14 = R16(p2 + 0x14u);
    const uint32_t p2_e0 = R32(p2 + 0xE0u), p2_e4 = R32(p2 + 0xE4u), p2_e8 = R32(p2 + 0xE8u);

    const int saved_g = g_pes5;

    /* Controlled player/table values. */
    W8(p1, 1); W8(p1 + 0x11u, 1); W8(p1 + 0x12u, 0); W16(p1 + 0x14u, 0);
    W32(p1 + 0xE0u, 0); W32(p1 + 0xE4u, 0); W32(p1 + 0xE8u, 0);
    W8(p2, 2); W8(p2 + 0x11u, 2); W8(p2 + 0x12u, 0); W16(p2 + 0x14u, 0);
    W32(p2 + 0xE0u, 0); W32(p2 + 0xE4u, 0); W32(p2 + 0xE8u, 0);
    for (uint32_t i = 0; i < 5u; i++) W8(stab + 0xEu + i, 0);   /* stats E..12 = 0 */
    W8(0x090B9C10u, 0);

    /* Run one ticket with the PES 6 original (g_pes5=0) or the PES 5 hook (g_pes5=1). */
    #define CONTACT_RUN(pes5, force, sev, meter, timer_ret, ret) do { \
        for (uint32_t _i = 0; _i < sizeof snap_g; _i++) W8(0x090BAC20u + _i, 0); \
        W8(0x090BAC44u, 1); \
        W8(0x08A2FEFDu, 0); W16(0x090BAC38u, 0); W16(0x090BAEB8u, 0); \
        W8(0x08A2F5D9u, 0); W8(0x08A2F415u, 0); \
        W8(card_a, 0); W16(meter_a, 0); W16(meter_w, 0); \
        g_pes5 = (pes5); \
        (ret) = guest_call6(0x08FAEC80u, p1, p2, 1u, (uint32_t)(uint16_t)(force), 100u, 0u); \
        (sev) = R8(0x090BAC31u); \
        (meter) = R16(meter_w); \
        (timer_ret) = R16(0x090BAC38u); \
        g_pes5 = saved_g; \
    } while (0)

    int r6 = 0, r5 = 0;
    uint8_t sev6 = 0, sev5 = 0;
    uint16_t m6 = 0, m5 = 0, t6 = 0, t5 = 0;
    CONTACT_RUN(0, 41, sev6, m6, t6, r6);
    *out_p6_41 = sev6;
    CONTACT_RUN(1, 41, sev5, m5, t5, r5);
    *out_p5_41 = sev5;

    uint8_t sev6b = 0, sev5b = 0;
    uint16_t m6b = 0, m5b = 0, t6b = 0, t5b = 0;
    int r6b = 0, r5b = 0;
    CONTACT_RUN(0, 118, sev6b, m6b, t6b, r6b);
    *out_p6_118 = sev6b;
    CONTACT_RUN(1, 118, sev5b, m5b, t5b, r5b);
    *out_p5_118 = sev5b;

    *out_meter_ok = (r6 == 1 && r5 == 1 && r6b == 1 && r5b == 1 &&
                     m6 == 41 && m5 == 41 && m6b == 118 && m5b == 118);
    *out_timer_ok = (t6 == 100 && t5 == 100 && t6b == 100 && t5b == 100);

    /* Guard path: active match flag makes the hook return 0 without writing a ticket. */
    for (uint32_t i = 0; i < sizeof snap_g; i++) W8(0x090BAC20u + i, 0);
    W8(0x08A2FEFDu, 1);
    W8(card_a, 0); W16(meter_a, 0); W16(meter_w, 0);
    g_pes5 = 1;
    const uint32_t rg = guest_call6(0x08FAEC80u, p1, p2, 1u, 118u, 100u, 0u);
    g_pes5 = saved_g;
    *out_guard_ok = (rg == 0 && R8(0x090BAC31u) == 0 && R16(meter_w) == 0);

    #undef CONTACT_RUN

    /* Restore everything touched. */
    W8(p1, p1_0); W8(p1 + 0x11u, p1_11); W8(p1 + 0x12u, p1_12); W16(p1 + 0x14u, p1_14);
    W32(p1 + 0xE0u, p1_e0); W32(p1 + 0xE4u, p1_e4); W32(p1 + 0xE8u, p1_e8);
    W8(p2, p2_0); W8(p2 + 0x11u, p2_11); W8(p2 + 0x12u, p2_12); W16(p2 + 0x14u, p2_14);
    W32(p2 + 0xE0u, p2_e0); W32(p2 + 0xE4u, p2_e4); W32(p2 + 0xE8u, p2_e8);
    for (uint32_t i = 0; i < sizeof snap_stab; i++) W8(stab + 0xEu + i, snap_stab[i]);
    for (uint32_t i = 0; i < sizeof snap_pm; i++) W8(0x08A3022Cu + pm + i, snap_pm[i]);
    psp_write32(0x08A2F658u, s_f658); psp_write32(0x08A2F65Cu, s_f65c);
    psp_write32(0x08A2F660u, s_f660);
    W8(0x090B9C10u, s_seed); W8(0x08A2F415u, s_mode);
    W8(0x08A2FEFDu, s_fefd); W8(0x08A2F5D9u, s_f5d9);
    psp_write32(0x090BAE60u, s_rand);
    for (uint32_t i = 0; i < sizeof snap_g; i++) W8(0x090BAC20u + i, snap_g[i]);
    ref_mock_reset();
}

static void pes5_ref_test_run(void) {
    const uint32_t ball = R32(PES6_BALL);
    if (!ball) return;
    uint8_t snap_state[0x40], snap_engine[0x40];
    for (uint32_t i = 0; i < sizeof snap_state; i++) snap_state[i] = R8(0x090BAC30u + i);
    for (uint32_t i = 0; i < sizeof snap_engine; i++) snap_engine[i] = R8(0x090BABE0u + i);
    const uint8_t s619 = R8(0x08A2F619u), s61a = R8(0x08A2F61Au), s64c = R8(0x08A2F64Cu);
    const uint8_t s3fc = R8(0x08A3FC53u), s_ml = R8(0x08A2F3F0u), s_mode = R8(0x08A2F415u);
    const uint32_t s_f658 = R32(0x08A2F658u), s_f65c = R32(0x08A2F65Cu), s_f660 = R32(0x08A2F660u);
    const uint32_t s_bx = R32(ball + 0x10u), s_b9ce8 = R32(0x090B9CE8u);
    const uint16_t stouch = R16(ball + 0x84u), stouch_a4 = R16(ball + 0xA4u), seb8 = R16(0x090BAEB8u);
    const uint8_t rec_slot = R8(PES6_PLAYERS + 0x240u + 0x11u);
    const uint8_t rec_team = R8(PES6_PLAYERS + 0x240u + 0x12u);
    const int rec_valid = rec_slot < 32 && rec_team < 2;
    const uint32_t rec_sh = rec_valid ? pes5_sheet(rec_team, rec_slot) : 0;
    const uint8_t orig_d4 = rec_valid ? R8(rec_sh + 0xD4u) : 0;
    const uint8_t orig_d5 = rec_valid ? R8(rec_sh + 0xD5u) : 0;
    const uint8_t orig_d6 = rec_valid ? R8(rec_sh + 0xD6u) : 0;
    const uint8_t orig_e4 = rec_valid ? R8(rec_sh + 0xE4u) : 0;
    const uint8_t orig_e5 = rec_valid ? R8(rec_sh + 0xE5u) : 0;
    const uint8_t orig_e6 = rec_valid ? R8(rec_sh + 0xE6u) : 0;
    const uint8_t orig_5dc = R8(0x08A2F5DCu), orig_ff05 = R8(0x08A2FF05u);
    const uint8_t orig_ff06 = R8(0x08A2FF06u), orig_ff07 = R8(0x08A2FF07u);
    const uint8_t orig_gflag = R8(0x090B9CE4u);

    ref_mock_reset();
    pes5_ref_test_inject(ball, 3, 0);
    const int pes6_code = (int)G1(0x08FAD8C0u);
    pes5_ref_test_inject(ball, 3, 0);
    const int pes5_code = pes5_foul_decision();
    const int cardflag_restore_ok = !rec_valid || R8(rec_sh + 0xD5u) == 0;

    pes5_ref_test_inject(ball, 4, 0);
    const int pes6_red = (int)G1(0x08FAD8C0u);
    int pes5_red = -1, pes5_2y = -1;
    int probe_restore = 1;
    if (rec_valid) {
        pes5_ref_test_inject(ball, 4, 0);
        W8(rec_sh + 0xD4u, 1); W8(rec_sh + 0xD5u, 0); W8(rec_sh + 0xD6u, 0);
        pes5_red = pes5_foul_decision();
        probe_restore &= R8(rec_sh + 0xD4u) == 1 && R8(rec_sh + 0xD5u) == 0 &&
                         R8(rec_sh + 0xD6u) == 0 && RS16(0x090BAC38u) == 0;
    }
    pes5_ref_test_inject(ball, 3, 1);
    const int pes6_2y = (int)G1(0x08FAD8C0u);
    if (rec_valid) {
        pes5_ref_test_inject(ball, 3, 1);
        W8(rec_sh + 0xD4u, 1); W8(rec_sh + 0xD5u, 1); W8(rec_sh + 0xD6u, 0);
        pes5_2y = pes5_foul_decision();
        probe_restore &= R8(rec_sh + 0xD4u) == 1 && R8(rec_sh + 0xD5u) == 1 &&
                         R8(rec_sh + 0xD6u) == 0 && RS16(0x090BAC38u) == 0;
    }

    /* Decision 4: state 8 + exact last toucher; helpers return positive. */
    ref_mock_reset();
    ref_mock_add(0x08F43520u, 0, 0, 1);
    ref_mock_add(0x08FACE40u, 1, 0, 1);
    ref_mock_add(0x08FACA48u, 0, 0, 1);
    ref_mock_add(0x08FCE288u, 0, 0, 0);
    pes5_ref_test_inject(ball, 0, 0);
    W16(ball + 0x84u, 8); W16(ball + 0xA4u, 0);
    W8(0x08A2F619u, 2); W8(0x08A2F64Cu, 0); W16(0x090BAEB8u, 0);
    const int pes5_d4 = pes5_foul_decision();

    /* Decision 5: last-64c same side, clean trajectory with n=0, helpers positive. */
    ref_mock_reset();
    ref_mock_add(0x08F43520u, 0, 0, 1);
    ref_mock_add(0x08FACE40u, 1, 0, 1);
    ref_mock_add(0x08916D3Cu, 0, 0, 0);
    ref_mock_add(0x08FAC0C0u, 0, 0, 1);
    ref_mock_add(0x08FCE288u, 0, 0, 0);
    pes5_ref_test_inject(ball, 0, 0);
    W16(ball + 0x84u, 0); W16(ball + 0xA4u, 0);
    W8(0x08A2F619u, 0); W8(0x08A2F64Cu, 2); W16(0x090BAEB8u, 0);
    const int pes5_d5 = pes5_foul_decision();

    /* Decision 6: decision 5 helper (side,0) returns 0; final (side,1)+00bdd7c0 pass. */
    ref_mock_reset();
    ref_mock_add(0x08F43520u, 0, 0, 1);
    ref_mock_add(0x08FACE40u, 1, 0, 0);
    ref_mock_add(0x08FACE40u, 1, 1, 1);
    ref_mock_add(0x08FABA78u, 0, 0, 1);
    ref_mock_add(0x08FCE288u, 0, 0, 0);
    pes5_ref_test_inject(ball, 0, 0);
    W16(ball + 0x84u, 0); W16(ball + 0xA4u, 0);
    W8(0x08A2F619u, 0); W8(0x08A2F64Cu, 0); W16(0x090BAEB8u, 0);
    const int pes5_d6 = pes5_foul_decision();
    ref_mock_reset();

    int pes5_short = -1;
    const uint32_t lineup = G(0x0892DE48u, (uint32_t)rec_team);
    if (lineup && rec_team < 2) {
        uint8_t lin_snap[5];
        for (int i = 0; i < 5; i++) lin_snap[i] = R8(lineup + 0x8Cu + (uint32_t)i);
        const uint32_t d4x = pes5_sheet(rec_team, 31) + 0xD4u;
        const uint8_t d4_snap = R8(d4x);
        W8(d4x, 0);
        for (int i = 0; i < 5; i++) W8(lineup + 0x8Cu + (uint32_t)i, 31);
        pes5_ref_test_inject(ball, 3, 0);
        pes5_short = pes5_foul_decision();
        for (int i = 0; i < 5; i++) W8(lineup + 0x8Cu + (uint32_t)i, lin_snap[i]);
        W8(d4x, d4_snap);
    }

    int card_ok = 0, red_ok = 0;
    uint8_t y_before = 0, y_after = 0, r_before = 0, r_after = 0, a_after = 1;
    uint8_t g_ff05 = 0, g_ff06 = 0, g_ff07 = 128;
    if (rec_valid) {
        const uint32_t sh = rec_sh;
        W8(sh + 0xD5u, 0);
        y_before = R8(sh + 0xD5u);
        pes5_bdd160_book(PES6_PLAYERS + 0x240u, 3);
        y_after = R8(sh + 0xD5u);
        g_ff05 = R8(0x08A2FF05u); g_ff06 = R8(0x08A2FF06u); g_ff07 = R8(0x08A2FF07u);
        card_ok = y_after == 1 && g_ff05 == 1 && g_ff06 == rec_team && g_ff07 == rec_slot;
        W8(sh + 0xD4u, orig_d4); W8(sh + 0xD5u, orig_d5); W8(sh + 0xD6u, orig_d6);
        W8(sh + 0xE4u, orig_e4); W8(sh + 0xE5u, orig_e5); W8(sh + 0xE6u, orig_e6);
        W8(0x08A2F5DCu, orig_5dc); W8(0x08A2FF05u, orig_ff05);
        W8(0x08A2FF06u, orig_ff06); W8(0x08A2FF07u, orig_ff07);
        W8(0x090B9CE4u, orig_gflag);

        uint8_t tb[2][0x8Bu];
        for (int t = 0; t < 2; t++)
            for (uint32_t i = 0; i < 0x8Bu; i++) tb[t][i] = R8(0x08A2F2B0u + (uint32_t)t * 0x8Bu + i);
        const uint8_t s6fc = R8(0x08A2F6FCu);
        W8(sh + 0xD4u, 1); W8(sh + 0xD5u, 0); W8(sh + 0xD6u, 0);
        r_before = R8(sh + 0xD6u);
        pes5_bdd160_book(PES6_PLAYERS + 0x240u, 4);
        r_after = R8(sh + 0xD6u);
        a_after = R8(sh + 0xD4u);
        red_ok = r_after == 1 && a_after == 0 &&
                 R8(0x08A2FF05u) == 1 && R8(0x08A2FF06u) == rec_team &&
                 R8(0x08A2FF07u) == rec_slot;
        for (int t = 0; t < 2; t++)
            for (uint32_t i = 0; i < 0x8Bu; i++) W8(0x08A2F2B0u + (uint32_t)t * 0x8Bu + i, tb[t][i]);
        W8(0x08A2F6FCu, s6fc);
    }

    int dispatch_code1 = -1;
    if (rec_valid) {
        ref_mock_reset();
        pes5_ref_test_inject(ball, 0, 0);
        dispatch_code1 = (int)pes5_dispatch(1u);
        ref_mock_reset();
    }

    /* Dispatcher 4/5/6: early-cancel path (pending ticket -> bVar4). */
    int disp_cancel_ok = 1;
    for (int ci = 0; ci < 3; ci++) {
        const uint32_t code = ci == 0 ? 4u : (ci == 1 ? 5u : 6u);
        ref_mock_reset();
        pes5_ref_test_clear_state(ball, 1);
        pes5_ref_test_dispatch_mocks();
        const uint32_t ret = pes5_dispatch(code);
        if (ret != 0 || R8(PES6_STATE) != 0 || R8(PES6_STATE + 0x22u) != 0 ||
            ref_mock_a0_hits(0x08F3FE80u, 7) != 1) disp_cancel_ok = 0;
        ref_mock_reset();
    }

    /* Dispatcher 4 and 5: full clock HUD (08F3FE80(0)/08F3FEE8(0)) and whistle tail. */
    int disp_wh4_ok = 1, disp_wh5_ok = 1;
    for (int ci = 0; ci < 2; ci++) {
        const uint32_t code = ci == 0 ? 4u : 5u;
        ref_mock_reset();
        pes5_ref_test_clear_state(ball, 0);
        pes5_ref_test_dispatch_mocks();
        const uint32_t ret = pes5_dispatch(code);
        const int ok = ret == 1 && R8(PES6_STATE) == 0 && R8(PES6_STATE + 0x20u) == 1 &&
                       ref_mock_a0_hits(0x08F3FE80u, 0) == 1 &&
                       ref_mock_a0_hits(0x08F3FE80u, 7) == 1 &&
                       ref_mock_a0_hits(0x08F3FEE8u, 0) == 2 && /* clock request + card booking */
                       ref_mock_hits(0x08FAB7D8u, 0, 0) == 1 &&
                       ref_mock_hits(0x09009118u, 0, 0) == 1 &&
                       ref_mock_hits(0x090091B8u, 0, 0) == 1 &&
                       ref_mock_hits(0x088DDD10u, 0, 0) == 1;
        if (ci == 0) disp_wh4_ok = ok; else disp_wh5_ok = ok;
        ref_mock_reset();
    }

    /* Dispatcher code 6 persists state on frame 1; frame 2 (dispatch code 0) with a
     * changed ball state sets +0x18 and takes the code-6 whistle tail. */
    int disp6_ok = 0;
    ref_mock_reset();
    pes5_ref_test_clear_state(ball, 0);
    pes5_ref_test_dispatch_mocks();
    const uint32_t c6r1 = pes5_dispatch(6u);
    const int c6_active = R8(PES6_STATE) == 1;
    W16(ball + 0x84u, 6);
    const uint32_t c6r2 = pes5_dispatch(0u);
    disp6_ok = c6r1 == 0 && c6_active && c6r2 == 1 &&
               R8(PES6_STATE) == 0 && R8(PES6_STATE + 0x20u) == 1 &&
               ref_mock_a0_hits(0x08F3FE80u, 7) == 1 &&
               ref_mock_hits(0x08FAB7D8u, 0, 0) == 1;
    ref_mock_reset();

    /* Real integration (no guest-call overrides): force real 08FACE40 via f658/f660/
     * ball.x, real 08FACA48/08FAC0C0 via last64c same side, and 08FABA78 false via
     * touch=4.  These run on the actual PES 6 helper routines. */
    int pes5_d4_real = -1, pes5_d5_real = -1, pes5_d6_real = -1;
    pes5_ref_test_log("stage=real_start");
    {
        const uint8_t side33 = R8(PES6_PLAYERS + (uint32_t)idx23(2) * 0x240u + 0x13u);
        const float bx = side33 == 0 ? 10000.0f : -10000.0f;
        W8(0x08A2F415u, 0);
        W16(0x090BAEB8u, 0);
        psp_write32(0x08A2F660u, FB(0.0f));
        psp_write32(0x08A2F658u, FB(0.0f));          /* bVar4 true */
        psp_write32(ball + 0x10u, FB(bx));             /* bVar1 true */
        pes5_ref_test_inject(ball, 0, 0);
        W16(ball + 0x84u, 8); W16(ball + 0xA4u, 0);
        W8(0x08A2F619u, 2); W8(0x08A2F64Cu, 2);
        pes5_d4_real = pes5_foul_decision();
        pes5_ref_test_log("stage=real_d4_done");

        W8(0x08A2F3F0u, 0);                           /* trajectory n=0 */
        pes5_ref_test_inject(ball, 0, 0);
        W16(ball + 0x84u, 0); W16(ball + 0xA4u, 0);
        W8(0x08A2F619u, 0); W8(0x08A2F64Cu, 2);
        pes5_d5_real = pes5_foul_decision();
        pes5_ref_test_log("stage=real_d5_done");

        W8(0x08A2F3F0u, 6);
        psp_write32(0x08A2F658u, FB(bx));              /* bVar4 false, bVar1 true */
        pes5_ref_test_inject(ball, 0, 0);
        W16(ball + 0x84u, 4); W16(ball + 0xA4u, 0);   /* 08FABA78=false */
        W8(0x08A2F619u, 0); W8(0x08A2F64Cu, 0);
        pes5_d6_real = pes5_foul_decision();
        pes5_ref_test_log("stage=real_d6_done");
    }
    int disp_cancel_real = 1, disp_wh4_real = 1, disp_code6_real = 1;
    {
        const uint32_t codes[3] = { 4u, 5u, 6u };
        for (int ci = 0; ci < 3; ci++) {
            ref_mock_reset();
            pes5_ref_test_clear_state(ball, 1);
            const uint32_t ret = pes5_dispatch(codes[ci]);
            if (ret != 0 || R8(PES6_STATE) != 0 || R8(PES6_STATE + 0x22u) != 0 ||
                R32(0x090B9CE8u) != 7u || (R8(0x090B9CE4u) & 3u) != 3u) disp_cancel_real = 0;
        }
        pes5_ref_test_log("stage=real_cancel_done");
        /* Real dispatch core/HUD/booking, but only the presentation helpers are
         * overridden to avoid calling stoppage_start a second time in the same frame. */
        ref_mock_reset();
        ref_mock_add(0x09009118u, 0, 0, 0);
        ref_mock_add(0x090091B8u, 0, 0, 0);
        ref_mock_add(0x0893E9B0u, 0, 0, 0);
        pes5_ref_test_clear_state(ball, 0);
        const uint32_t ret = pes5_dispatch(4u);
        if (ret != 1 || R8(PES6_STATE) != 0 || R8(PES6_STATE + 0x20u) != 1 ||
            R8(0x090BAC18u) != 6u || R32(0x090B9CE8u) != 7u ||
            (R8(0x090B9CE4u) & 3u) != 1u) disp_wh4_real = 0;
        pes5_ref_test_log("stage=real_wh4_done");

        ref_mock_reset();
        ref_mock_add(0x09009118u, 0, 0, 0);
        ref_mock_add(0x090091B8u, 0, 0, 0);
        ref_mock_add(0x0893E9B0u, 0, 0, 0);
        pes5_ref_test_clear_state(ball, 0);
        const uint32_t c6r1 = pes5_dispatch(6u);
        const int c6_active = R8(PES6_STATE) == 1;
        W16(ball + 0x84u, 6);
        const uint32_t c6r2 = pes5_dispatch(0u);
        if (c6r1 != 0 || !c6_active || c6r2 != 1 || R8(PES6_STATE) != 0 ||
            R8(PES6_STATE + 0x20u) != 1 || R32(0x090B9CE8u) != 7u) disp_code6_real = 0;
        pes5_ref_test_log("stage=real_code6_done");
    }
    ref_mock_reset();
    int contact_p6_41 = -1, contact_p5_41 = -1, contact_p6_118 = -1, contact_p5_118 = -1;
    int contact_meter_ok = 0, contact_timer_ok = 0, contact_guard_ok = 0;
    pes5_contact_test(&contact_p6_41, &contact_p5_41, &contact_p6_118, &contact_p5_118,
                      &contact_meter_ok, &contact_timer_ok, &contact_guard_ok);
    const int contact_ok = contact_p6_41 == 1 && contact_p5_41 == 2 &&
                           contact_p6_118 == 3 && contact_p5_118 == 4 &&
                           contact_meter_ok && contact_timer_ok && contact_guard_ok;
    pes5_ref_test_log("stage=contact_done");
    pes5_ref_test_log("stage=all_done");

    if (rec_valid) {
        W8(rec_sh + 0xD4u, orig_d4); W8(rec_sh + 0xD5u, orig_d5); W8(rec_sh + 0xD6u, orig_d6);
        W8(rec_sh + 0xE4u, orig_e4); W8(rec_sh + 0xE5u, orig_e5); W8(rec_sh + 0xE6u, orig_e6);
    }
    W8(0x08A2F5DCu, orig_5dc); W8(0x08A2FF05u, orig_ff05);
    W8(0x08A2FF06u, orig_ff06); W8(0x08A2FF07u, orig_ff07);
    W8(0x090B9CE4u, orig_gflag); psp_write32(0x090B9CE8u, s_b9ce8);
    W8(0x08A2F3F0u, s_ml); W8(0x08A2F64Cu, s64c);
    W8(0x08A2F415u, s_mode);
    psp_write32(0x08A2F658u, s_f658); psp_write32(0x08A2F65Cu, s_f65c);
    psp_write32(0x08A2F660u, s_f660); psp_write32(ball + 0x10u, s_bx);
    for (uint32_t i = 0; i < sizeof snap_state; i++) W8(0x090BAC30u + i, snap_state[i]);
    for (uint32_t i = 0; i < sizeof snap_engine; i++) W8(0x090BABE0u + i, snap_engine[i]);
    W8(0x08A2F619u, s619); W8(0x08A2F61Au, s61a); W8(0x08A3FC53u, s3fc);
    W16(ball + 0x84u, stouch); W16(ball + 0xA4u, stouch_a4); W16(0x090BAEB8u, seb8);
    fprintf(stderr, "[refp5test] pes6_code=%d pes5_code=%d pes6_red=%d pes5_red=%d pes6_2y=%d pes5_2y=%d pes5_short_code=%d probe_restore=%d card_ok=%d red_ok=%d card_yellow=%u->%u card_red=%u->%u card_active=%u card_globals=%u/%u/%u\n",
            pes6_code, pes5_code, pes6_red, pes5_red, pes6_2y, pes5_2y, pes5_short,
            probe_restore && cardflag_restore_ok, card_ok, red_ok,
            (unsigned)y_before, (unsigned)y_after, (unsigned)r_before, (unsigned)r_after,
            (unsigned)a_after, (unsigned)g_ff05, (unsigned)g_ff06, (unsigned)g_ff07);
    fprintf(stderr, "[refp5test] pes5_d4=%d pes5_d5=%d pes5_d6=%d dispatch_code1=%d disp_cancel=%d disp_wh4=%d disp_wh5=%d disp6=%d\n",
            pes5_d4, pes5_d5, pes5_d6, dispatch_code1, disp_cancel_ok, disp_wh4_ok, disp_wh5_ok, disp6_ok);
    fprintf(stderr, "[refp5test] real d4=%d d5=%d d6=%d cancel=%d wh4=%d code6=%d\n",
            pes5_d4_real, pes5_d5_real, pes5_d6_real, disp_cancel_real, disp_wh4_real, disp_code6_real);
    fprintf(stderr, "[refp5test] contact p41_p6=%d p41_p5=%d p118_p6=%d p118_p5=%d meter=%d timer=%d guard=%d ok=%d\n",
            contact_p6_41, contact_p5_41, contact_p6_118, contact_p5_118,
            contact_meter_ok, contact_timer_ok, contact_guard_ok, contact_ok);
    fprintf(stderr, "[refp5test] done %s\n",
            (pes6_code == 3 && pes5_code == 3 && pes6_red == 1 && pes5_red == 3 &&
             pes6_2y == 1 && pes5_2y == 3 && pes5_d4 == 4 && pes5_d5 == 5 && pes5_d6 == 6 &&
             pes5_d4_real == 4 && pes5_d5_real == 5 && pes5_d6_real == 1 &&
             disp_cancel_real && disp_wh4_real && disp_code6_real &&
             (pes5_short == 1 || pes5_short == 2) && probe_restore && cardflag_restore_ok &&
             card_ok && red_ok && dispatch_code1 == 1 && disp_cancel_ok && disp_wh4_ok &&
             disp_wh5_ok && disp6_ok && contact_ok) ? "PASS" : "FAIL");
    fflush(stderr);
}

/* Replacement for foul_check (0x08FAEC18) when the PES 5 referee is selected. */
void pes6_referee_foul_check(void) {
    if (!g_pes5) { psp_orig_foul_check(); return; }

    /* CI native self-test (env.txt PES6_REF_TEST=1): once, after the match is running. */
    static int8_t ref_test = -1;
    if (ref_test < 0) {
        const char *e = getenv("PES6_REF_TEST");
        ref_test = (e && *e == '1') ? 1 : 0;
    }
    if (ref_test == 1) {
        static int test_frames;
        if (++test_frames >= 60 && R32(PES6_BALL) != 0) {
            pes5_ref_test_run();
            ref_test = 2;
        }
    }

    /* PES 5 timers decremented at the top of 0x00BDED10: 0055D4E8 (PES 6 08A2FA94,
     * the same timer read by 08DCF318) and 00CA8F08 (PES 6 unused slot 090BAC18). */
    const uint8_t t4 = R8(0x08A2FA94u);
    if (t4) W8(0x08A2FA94u, (uint8_t)(t4 - 1));
    const uint8_t t8 = R8(0x090BAC18u);
    if (t8) W8(0x090BAC18u, (uint8_t)(t8 - 1));

    /* Per-frame wrapper upkeep and event feeders. */
    const uint8_t t = R8(0x090BAC3Eu);
    if (t) W8(0x090BAC3Eu, (uint8_t)(t - 1));
    psp_write32(0x090BAC40u, R32(0x090BAC40u) + 1u);
    G1(0x08FAEB10u);
    G1(0x08FAE5C0u);

    const int code = pes5_foul_decision();
    const uint32_t ret = pes5_dispatch((uint32_t)code);
    psp_cpu.r[2] = ret;
}
