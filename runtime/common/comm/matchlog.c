#include "matchlog.h"
#include "mem.h"

static uint32_t ml_end(void) { return ML_RECORDS + mem_r16(ML_COUNT) * 4u; }      /* FUN_00C137F0 */
static uint32_t ml_data(uint32_t e) { return ML_DATA + mem_r16(e); }              /* FUN_00C13280 */
static unsigned ml_type(uint32_t e) { return mem_r8(e + 2u); }
static unsigned ml_player(uint32_t e) { return mem_r8(e + 3u); }
static unsigned ml_team(unsigned p) { return p >> 5 & 1u; }

static int ml_in(unsigned type, uint32_t table, int n) {
    while (n-- > 0) if (mem_r8(table + (uint32_t)n) == type) return 1;
    return 0;
}

static uint32_t ml_next_play(uint32_t e) {                                        /* FUN_00C13640 */
    for (e += 4u; e < ml_end(); e += 4u) if (ml_in(ml_type(e), ML_T_PLAY, 18)) return e;
    return 0;
}
static uint32_t ml_prev_play(uint32_t e) {                                        /* FUN_00C135B0 */
    while (e - 4u >= ML_RECORDS) { e -= 4u; if (ml_in(ml_type(e), ML_T_PLAY, 18)) return e; }
    return 0;
}
static uint32_t ml_prev_type(uint32_t e, unsigned type) {                         /* FUN_00C136E0 */
    while (e - 4u >= ML_RECORDS) { e -= 4u; if (ml_type(e) == type) return e; }
    return 0;
}

/* FUN_002C5D30: desde dónde cuenta el jugador (su entrada, evento 0x1D, o el principio). */
static uint32_t ml_since(unsigned p) {
    for (uint32_t e = ML_RECORDS; e < ml_end(); e += 4u) {
        if (ml_type(e) != 0x1Du) continue;
        const uint32_t d = ml_data(e);
        if ((mem_r8(d + 1u) >> 5 & 1u) == ml_team(p) && (mem_r8(d + 2u) & 0x1Fu) == (p & 0x1Fu)) return e;
    }
    return ML_RECORDS;
}

static int ml_in_lineup(unsigned p) { return mem_r8(ML_LINEUP + ml_team(p) * 0x20u + (p & 0x1Fu)) != 0xFFu; }

/* FUN_002C4960: papel (0..3) del jugador en el momento x; 4 si ya no está o no consta. */
static unsigned ml_role(uint32_t x, unsigned p) {
    if (!ml_in_lineup(p)) return 4;
    uint32_t off = ml_end();
    for (uint32_t e = ML_RECORDS; e < ml_end(); e += 4u) {                        /* predicado 0x2BE980 */
        const unsigned t = ml_type(e);
        if (ml_player(e) != p) continue;
        if (t == 0x1Du || ((t == 7u || t == 8u) && (mem_r8(ml_data(e) + 5u) & 4u))) { off = e; break; }
    }
    if (off < x) return 4;
    uint32_t list = 0;                                                            /* FUN_00C32A60: última alineación hasta x */
    for (uint32_t e = ML_RECORDS; e <= x && e < ml_end(); e += 4u)
        if (ml_type(e) == 0x1Eu && mem_r8(ml_data(e) + 1u) == ml_team(p)) list = e;
    if (!list) return 4;
    unsigned slot = 0;                                                            /* FUN_002C4A80 */
    while (slot < 11u && (mem_r8(ml_data(list) + 4u + slot) & 0x1Fu) != (p & 0x1Fu)) slot++;
    if (slot == 11u) return 4;
    for (uint32_t e = x < ml_end() ? x : ml_end() - 4u; e >= ML_RECORDS; e -= 4u) {   /* FUN_002C4840 */
        const unsigned t = ml_type(e);
        if ((t != 0x1Eu && t != 0x1Fu) || mem_r8(ml_data(e) + 1u) != ml_team(p)) continue;
        if (t == 0x1Fu) return mem_r32(ml_data(e) + 4u) >> (slot * 2u) & 3u;
        return mem_r8(ml_data(e) + 4u + slot) >> 5 & 3u;
    }
    return 4;
}

/* FUN_002C4B50: signo del campo para ese equipo en el periodo del evento. */
static float ml_side(uint32_t e, unsigned team) {
    if (ml_type(e) != 1u) {
        uint32_t k = ml_prev_type(e, 1u);
        if (!k) for (k = ML_RECORDS; k + 4u < ml_end() && ml_type(k) != 1u; k += 4u) {}
        e = k;
    }
    const unsigned period = mem_r8(ml_data(e) + 1u);
    const unsigned side = mem_r8(ML_SIDES + (((period & 0x7Fu) / 15u - (period >> 7)) & 0xFFu));
    return (side + team) & 1u ? -1.0f : 1.0f;
}

static float ml_x(uint32_t e, float side) { return side * ((float)(mem_r16(ml_data(e) + 2u) % 0x138u) * 86.59164f - 13465.0f); }

int ml_midfield_won(unsigned p) {
    if (!ml_in_lineup(p)) return 0;
    const uint32_t since = ml_since(p), end = ml_end();
    const float side = ml_side(end, ml_team(p));
    const uint32_t before = ml_prev_play(since), x = before ? before : since;
    if (ml_role(x, p) > 2u) return 0;
    for (uint32_t e = end - 4u; e >= x && e < end; e -= 4u) {                     /* del último tiro al primero */
        if (ml_type(e) != 0x0Bu || ml_player(e) != p) continue;
        const uint32_t after = ml_next_play(e);
        if (!after) return 0;
        if (ml_team(ml_player(after)) != ml_team(p) && ml_x(e, side) < -6732.5f) return 1;
    }
    return 0;
}

int ml_deep_pass(unsigned p) {
    if (!ml_in_lineup(p)) return 0;
    for (uint32_t e = ml_since(p); e < ml_end(); e += 4u) {                       /* FUN_00C13110 con FUN_00C12860 */
        const unsigned t = ml_type(e);
        if (!((ml_in(t, ML_T_STOP, 2) && (mem_r8(ml_data(e) + 5u) & 3u)) || t == 2u || t == 0x21u)) continue;
        const unsigned f = mem_r8(ml_data(e) + 5u) & 3u;                          /* solo cuenta el primero */
        const uint32_t k = f == 1u || f == 3u ? ml_prev_type(e, 7u) : 0;
        return k && ml_player(k) == p && ml_x(k, ml_side(k, ml_team(p))) < -5145.0f;
    }
    return 0;
}

int ml_has_type4(unsigned p) {
    for (uint32_t e = ML_RECORDS; e < ml_end(); e += 4u) if (ml_type(e) == 4u && ml_player(e) == p) return 1;
    return 0;
}

int ml_touches(unsigned p) {                                                      /* predicado 0x2BEBF0 */
    int n = 0;
    unsigned last = 0xFFu;
    for (uint32_t e = ML_RECORDS; e < ml_end(); e += 4u) {
        if (!ml_in(ml_type(e), ML_T_PLAY, 18) || ml_player(e) == last) continue;
        n += ml_player(e) == p;
        last = ml_player(e);
    }
    return n;
}
