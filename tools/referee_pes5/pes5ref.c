/* PES5 referee decision on PES6 PSP state, as a CWCheat code cave for ULES00476.
 * Mode 0 -> original PES6 decision (0x08FAD8C0); mode 1 -> PES5 decision port.
 * Data block at 0x09E00000, code at 0x09E01000. */
typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;
typedef signed char s8;

#define DATA ((volatile u32 *)0x09E00000u)
#define R8(a)  (*(volatile u8 *)(u32)(a))
#define RS8(a) (*(volatile s8 *)(u32)(a))
#define R16(a) (*(volatile u16 *)(u32)(a))
#define RS16(a)(*(volatile s16 *)(u32)(a))
#define R32(a) (*(volatile u32 *)(u32)(a))
#define W8(a,v)  (*(volatile u8 *)(u32)(a) = (u8)(v))
#define W16(a,v) (*(volatile u16 *)(u32)(a) = (u16)(v))

typedef u32 (*fn4)(u32, u32, u32, u32);
static inline u32 call4(u32 fn, u32 a, u32 b, u32 c, u32 d) {
    return ((fn4)fn)(a, b, c, d);
}
#define C0(fn) call4((fn), 0, 0, 0, 0)
#define C1(fn,a) call4((fn), (a), 0, 0, 0)
#define C2(fn,a,b) call4((fn), (a), (b), 0, 0)
#define C3(fn,a,b,c) call4((fn), (a), (b), (c), 0)

static inline int idx23(u8 v) { return v == 0xff ? 1 : (int)v % 0x17; }
static inline u32 fbits(u32 a) { return R32(a); }
static inline int fabs_gt(u32 a, u32 limbits) {
    u32 b = R32(a) & 0x7fffffffu;
    return b > limbits;
}
static inline int float_lt_neg256(u32 a) {
    u32 b = R32(a);
    /* x < -256.0f, ignoring NaN: negative and magnitude > 256 (0x43800000) */
    return (b & 0x80000000u) && ((b & 0x7fffffffu) > 0x43800000u);
}

#define BALL 0x089C43F4u
#define PLAYERS 0x08A2BDD0u
#define STATE 0x090BABE0u

#define F_DCF318 0x08DCF318u
#define F_43520  0x08F43520u
#define F_CE288  0x08FCE288u
#define F_BFBFD4 0x088FBFD4u
#define F_CE40   0x08FACE40u
#define F_E6168  0x08FE6168u
#define F_CA48   0x08FACA48u
#define F_C0C0   0x08FAC0C0u
#define F_ABA78  0x08FABA78u
#define F_E25098 0x08E25098u
#define F_RAND   0x08916D3Cu
#define F_EB10   0x08FAEB10u
#define F_E5C0   0x08FAE5C0u
#define F_CF88   0x08FACF88u
#define F_D8C0   0x08FAD8C0u
#define F_DE48   0x0892DE48u  /* team lineup ptr = 0x08A80DF4 + team*0xF0 */
#define F_12B0   0x088E12B0u  /* condition status (sheet+0xF0, 1) */
#define F_C130   0x088FC130u  /* lineup/player count */
#define F_E9B0   0x0893E9B0u  /* is_net_match */

#define SHEETS 0x08A30158u

/* PES5 00C1D730 / 00C1DA40 over the PES6 PSP roster/sheets. */
static int pes5_c1d730(int team) {
    const u32 lineup = C1(F_DE48, (u32)team);
    if (!lineup) return 0;
    const u32 sheet_base = SHEETS + (u32)team * 0x6900u;
    int pi[11];
    int iVar11 = 0;
    for (int i = 0; i < 11; i++) {
        const u8 slot = R8(lineup + 0x8Cu + (u32)i);
        pi[i] = 0;
        const u32 sh = sheet_base + (u32)slot * 0x348u;
        if (R8(sh + 0xD4u) == 0 && R8(sh + 0xD6u) == 0 && R8(sh + 0xD5u) < 2) {
            const u32 cond = C2(F_12B0, sh + 0xF0u, 1);
            if (cond == 1 || cond == 0) {
                if (R8(sh + 0xF8u) != 0) pi[i] = 1;
            } else if (cond == 2) {
                pi[i] = 1;
            }
        }
        if (R8(sh + 0xD4u) == 0) {
            if (pi[i] != 0) {
                const u32 cnt = R8((u32)team + 0x08A2F6F6u);
                if (cnt != 0) {
                    u32 e = 0x08A2F2B0u + (u32)team * 0x8Bu +
                            (u32)R8((u32)team + 0x08A2F6F8u) * 8u;
                    for (u32 j = 0; j < cnt; j++, e += 8u) {
                        if (slot == R8(e + 0x52u) || slot == R8(e + 0x53u)) {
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
    if (C0(F_E9B0) != 0) return 1;
    int unavailable = 0;
    for (int i = 0; i < 11; i++) if (pi[i] != 0) unavailable++;
    if (unavailable == 0) return 1;
    int count = 0;
    const int rem = (int)R8(0x08A2F3DBu) - (int)R8((u32)team + 0x08A2F6F8u);
    const int total = (int)(C0(F_C130) & 0xFFu);
    if (total > 11) {
        for (int i = 11; i < total; i++) {
            const u8 slot = R8(lineup + 0x8Cu + (u32)i);
            const u32 sh = sheet_base + (u32)slot * 0x348u;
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

static int pes5_card_probe(u32 rec, u8 type) {
    if (type != 3 && type != 4) return pes5_c1da40();
    const u8 slot = R8(rec + 0x11u), team = R8(rec + 0x12u);
    if (slot >= 32 || team >= 2) return pes5_c1da40();
    const u32 sh = SHEETS + (u32)team * 0x6900u + (u32)slot * 0x348u;
    const u8 sa = R8(sh + 0xD4u), sy = R8(sh + 0xD5u), sr = R8(sh + 0xD6u);
    if (type == 4) {
        W8(sh + 0xD6u, (u8)(sr + 1u));
        W8(sh + 0xD4u, 0);
    } else {
        const u8 y = (u8)(sy + 1u);
        W8(sh + 0xD5u, y);
        if (y > 1) W8(sh + 0xD4u, 0);
    }
    const int res = pes5_c1da40();
    W8(sh + 0xD4u, sa);
    W8(sh + 0xD5u, sy);
    W8(sh + 0xD6u, sr);
    return res;
}

static u32 pes5_decision(void) {
    const u32 ball = R32(BALL);
    if (!ball) return 0;
    const s16 pend = RS16(0x090BAC38u);
    if (pend == 0) return 0;

    const u8 b32 = R8(0x090BAC32u), b33 = R8(0x090BAC33u);
    const int idx32 = idx23(b32), idx33 = idx23(b33);
    const u8 side32 = R8(PLAYERS + (u32)idx32 * 0x240u + 0x13u);
    const u8 side33 = R8(PLAYERS + (u32)idx33 * 0x240u + 0x13u);
    const u32 rec33 = PLAYERS + (u32)idx33 * 0x240u;
    const u8 b31 = R8(0x090BAC31u), b30 = R8(0x090BAC30u);

    u32 lim = ((u32)R8(0x08A2F3F0u) << 2) / 3u;
    if (lim < R8(0x090BAC3Eu)) W8(0x090BAC3Eu, (u8)lim);

    if (RS16(0x090BAC38u) != 1 && C0(F_DCF318) == 0) {
        const s16 t = RS16(0x090BAC38u);
        if (t == 0) return 0;
        W16(0x090BAC38u, (u16)(t - 1));
        return 0;
    }

    const int idx_mapped = idx23(R8((u32)side33 * 2u + 0x08A2F64Fu));

    W16(0x090BAC38u, 0);
    u32 u15 = 0, u14 = 0, sum = 0, p = 0x08A2F600u;
    do {
        u14 = u15; u15 = u14 + 1;
        sum += R32(p + 0x24u);
        p += 4;
    } while (sum < R32(0x090BAC40u) && u15 < 0x100u);

    /* PES5: type > 2 -> 00BDCFC0 temp-card probe + 00C1DA40; 1/2 -> immediate foul. */
    if (b31 > 2) {
        const int c1 = pes5_card_probe(PLAYERS + (u32)idx32 * 0x240u, b31);
        if (c1 == 1 || c1 == 2) { W16(0x090BAC38u, 0); return 1; }
    }

    const int mode_ok = R8(0x08A2F415u) != 5 || C0(F_43520) != 0;
    const s16 touch = RS16(ball + 0x84u);
    const u8 last619 = R8(0x08A2F619u);
    const u8 last64c = R8(0x08A2F64Cu);

    /* Decision 2 */
    if (mode_ok && (touch == 4 || (RS16(ball + 0xA4u) == 4 &&
            (u32)(R32(ball + 0x88u) + R32(ball + 0xB8u)) < (u32)R8(0x08A2F3F0u))) &&
        b30 != 1 && last619 == b33) {
        const int r = (int)C1(F_CE288, (u32)R8(0x090B9C10u));
        if (C0(F_BFBFD4) == 0) return 2;
        const int a = r < 0 ? -r : r;
        if (a < 0x31 || ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 2;
    }

    /* Decision 3 */
    if (mode_ok) {
        const int c3 = touch == 2 || touch == 3 ||
            (touch == 1 && float_lt_neg256(ball + 0x14u)) ||
            (touch == 1 && R32((u32)idx33 * 0x240u + 0x08A2BEE0u) > 0xA90000u);
        if (c3 && b30 != 1 && last619 == b33) {
            const int r = (int)C1(F_CE288, (u32)R8(0x090B9C10u));
            if (C0(F_BFBFD4) == 0) return 3;
            const int a = r < 0 ? -r : r;
            if (a < 0x31 || ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 3;
        }
    }

    /* Seen scan of the ticket list (PES5 lines 171-217). */
    int seen = 0;
    if ((int)u15 > 1) {
        int k = 1;
        if ((int)u14 < 9) {
            while (k < (int)u15) { seen |= R8(0x08A2F600u + (u32)k + 0x19u) == b33; k++; }
        } else {
            int iv = 0x08A2F601;
            do {
                k += 8;
                seen |= R8((u32)iv + 0x19u) == b33 || R8((u32)iv + 0x1Au) == b33 ||
                        R8((u32)iv + 0x1Bu) == b33 || R8((u32)iv + 0x1Cu) == b33 ||
                        R8((u32)iv + 0x1Du) == b33 || R8((u32)iv + 0x1Eu) == b33 ||
                        R8((u32)iv + 0x1Fu) == b33 || R8((u32)iv + 0x20u) == b33;
                iv += 8;
            } while (k < (int)u14 - 7);
            while (k < (int)u15) { seen |= R8(0x08A2F600u + (u32)k + 0x19u) == b33; k++; }
        }
    }

    /* Decision 4 */
    if (mode_ok) {
        const int th = (int)RS16(ball + 0x84u);
        int go4 = 0;
        if ((th == 1 || th == 8) && last619 == b33) {
            go4 = 1; /* PES5: exact last-toucher equality (PES6 uses same side) */
        } else {
            if (last619 != 0 && last619 < 0x17) {
                const int i1 = idx23(last619);
                if (R8(PLAYERS + (u32)i1 * 0x240u + 0x13u) == side33 && seen) {
                    if (b33 != R8(PLAYERS + (u32)i1 * 0x240u + 0x49u)) go4 = 1;
                }
            }
            if (!go4 && last64c != 0 && last64c < 0x17) {
                const int i2 = idx23(last64c);
                if (R8(PLAYERS + (u32)i2 * 0x240u + 0x13u) == side33 && seen) {
                    const u8 v19 = last619;
                    const int j = (v19 == 0xff) ? 1 : (int)v19 % 0x17;
                    if (b33 != R8(PLAYERS + (u32)j * 0x240u + 0x49u)) go4 = 1;
                }
            }
            if (!go4 && (th == 0xb || th == 10 || th == 0xe || th == 0xf) && b31 < 3) {
                if (C1(F_E25098, rec33) == 0) go4 = 1;
            }
        }
        if (go4) {
            if (C1(F_CE40, (u32)side33) != 0 && RS16(0x090BAEB8u) == 0) {
                int geo = 1;
                if (b31 > 4 && R8(0x08A2F6FDu + (u32)side32) == 0) {
                    const int i1 = idx23(last619);
                    const u32 v49 = R8(PLAYERS + (u32)i1 * 0x240u + 0x49u);
                    const int i49 = idx23((u8)v49);
                    const s16 a = RS16(PLAYERS + (u32)i1 * 0x240u + 0x14u);
                    const int b = (int)C2(F_E6168,
                        R32(PLAYERS + (u32)i49 * 0x240u + 0xE0u),
                        R32(PLAYERS + (u32)i49 * 0x240u + 0xE8u));
                    geo = (a == b && RS16(ball + 0x84u) == 1);
                }
                if (geo && C0(F_CA48) != 0) {
                    const int r = (int)C1(F_CE288, (u32)R8(0x090B9C10u));
                    if (C0(F_BFBFD4) == 0) return 4;
                    const int a = r < 0 ? -r : r;
                    if (a < 0x15 || ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 4;
                }
            }
        }
    }

    /* Decision 5 */
    if (mode_ok) {
        const int th = (int)RS16(ball + 0x84u);
        const u8 st = R8(rec33 + 0x16u);
        int go5 = 0;
        if (last64c != 0 && last64c < 0x17) {
            const int il = idx23(last64c);
            if (R8(PLAYERS + (u32)il * 0x240u + 0x13u) == side33) go5 = 1;
            else goto route5;
        } else goto route5;
        {
        route5:
            if (th == 0 || th == 0xb || th == 5) {
                if (st == 0x14) { /* to mapped check */ }
                else {
                    if (last619 == b33 || R8(0x08A2F61Au) == b33) go5 = 1;
                    else if (R8(PLAYERS + (u32)idx_mapped * 0x240u) != b33) go5 = 0;
                    else go5 = 1;
                }
                if (!go5 && st == 0x14 && R8(PLAYERS + (u32)idx_mapped * 0x240u) == b33) go5 = 1;
            } else {
                if (st == 0x0e) {
                    if (last619 == b33 || R8(0x08A2F61Au) == b33) go5 = 1;
                    else if (R8(PLAYERS + (u32)idx_mapped * 0x240u) == b33) go5 = 1;
                    else go5 = 0;
                } else {
                    if (R8(PLAYERS + (u32)idx_mapped * 0x240u) == b33) go5 = 1;
                    else go5 = 0;
                }
            }
        }
        if (go5) {
            if (C1(F_CE40, (u32)side33) != 0) {
                int clean = 1;
                u32 n = (u32)R8(0x08A2F3F0u) >> 1;
                const u32 rnd = C1(F_RAND, 0xE0u);
                if ((int)rnd < (int)n) n = C1(F_RAND, 0xE0u);
                for (u32 k = 0; k < n; k++) {
                    if (fabs_gt(ball + 0x47Cu + k * 4u, 0x45526000u) || /* 13465.0f */
                        fabs_gt(ball + 0xB7Cu + k * 4u, 0x46085999u)) /* 8729.0f */
                        clean = 0;
                }
                if (clean && RS16(0x090BAEB8u) == 0 &&
                    (b31 < 5 || R8(0x08A2F6FDu + (u32)side32) != 0) &&
                    C0(F_C0C0) != 0) {
                    const int r = (int)C1(F_CE288, (u32)R8(0x090B9C10u));
                    if (C0(F_BFBFD4) == 0) return 5;
                    const int a = r < 0 ? -r : r;
                    if (a < 0x15 || ((r > 0) != (R8(rec33 + 0x12u) != 0))) return 5;
                }
            }
        }
    }

    /* Decision 6 / fallback */
    if (R8(0x08A2F415u) == 5 && C0(F_43520) == 0) return 1;
    if (C2(F_CE40, (u32)side33, 1u) == 0) return 1;
    if (RS16(0x090BAEB8u) != 0) return 1;
    if (C0(F_ABA78) == 0) return 1;
    return 6;
}

unsigned int foul_hook(void) {
    /* wrapper upkeep like 0x08FAEC18 */
    u8 t = R8(0x090BAC3Eu);
    if (t) W8(0x090BAC3Eu, (u8)(t - 1));
    R32(0x090BAC40u) = R32(0x090BAC40u) + 1u;
    C0(F_EB10);
    C0(F_E5C0);

    DATA[1] = DATA[1] + 1u;
    DATA[10] = R8(0x090BAC31u);
    DATA[11] = R8(0x090BAC30u);
    DATA[12] = R8(0x090BAC32u);
    DATA[13] = R8(0x090BAC33u);
    DATA[14] = (u32)(s32)RS16(0x090BAC38u);
    {
        const u32 b = R32(BALL);
        DATA[15] = b ? (u32)(s32)RS16(b + 0x84u) : 0xffffu;
    }
    const u32 code = DATA[0] ? pes5_decision() : C0(F_D8C0);
    DATA[2] = code;
    if (code <= 6) DATA[3 + code] = DATA[3 + code] + 1u;
    return C2(F_CF88, code, STATE);
}
