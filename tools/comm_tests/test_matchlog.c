/* Registro de jugadas falso -> análisis de defensas y medios. Con un volcado de RAM como argumento, lista los resultados reales. */
#include <stdio.h>
#include "../../runtime/common/comm/matchlog.h"
#include "../../runtime/common/comm/mem.h"
#include "game_support.h"

static unsigned g_n, g_off;
static void ev(unsigned type, unsigned player, unsigned b1, unsigned pos, unsigned b5) {
    const uint32_t r = ML_RECORDS + g_n * 4u, d = ML_DATA + g_off;
    poke16(r, (uint16_t)g_off); poke8(r + 2u, (uint8_t)type); poke8(r + 3u, (uint8_t)player);
    poke8(d, (uint8_t)type); poke8(d + 1u, (uint8_t)b1); poke16(d + 2u, (uint16_t)pos); poke8(d + 5u, (uint8_t)b5);
    g_off += 16u; poke16(ML_COUNT, (uint16_t)++g_n);
}
static void lineup(unsigned team) {                 /* evento 0x1E: 11 huecos, portero y papel 1 */
    const uint32_t d = ML_DATA + g_off;
    ev(0x1E, 0, team, 0, 0);
    for (unsigned i = 0; i < 11; i++) poke8(d + 4u + i, (uint8_t)(i ? 0x20u | i : 0u));   /* el 0 es portero */
}


static int g_kickoff_first;
static void reset(void) {
    static const uint8_t play[18] = { 0x02, 0x0A, 0x0B, 0x0D, 0x0E, 0x14, 0x15, 0x1A, 0x0F, 0x0C, 0x10, 0x11, 0x12, 0x13, 0x16, 0x17, 0x18, 0x19 };
    g_n = g_off = 0; poke16(ML_COUNT, 0);
    for (unsigned i = 0; i < 18; i++) poke8(ML_T_PLAY + i, play[i]);
    static const uint8_t after[9] = { 0x02, 0x0A, 0x0B, 0x0D, 0x0E, 0x14, 0x15, 0x1A, 0x0F };
    static const uint8_t cut[9] = { 3, 4, 5, 6, 7, 8, 9, 0x1C, 0x22 };
    for (unsigned i = 0; i < 9; i++) { poke8(ML_T_AFTER + i, after[i]); poke8(ML_T_CUT + i, cut[i]); }
    poke8(ML_T_STOP, 0x0A); poke8(ML_T_STOP + 1u, 0x0B);
    for (unsigned i = 0; i < 0x40; i++) poke8(ML_LINEUP + i, (uint8_t)((i & 31u) < 11 ? i & 31u : 0xFFu));
    if (g_kickoff_first) ev(1, 0, 0, 0, 0);
    lineup(0); lineup(1);
    if (!g_kickoff_first) ev(1, 0, 0, 0, 0);
}

int main(int argc, char **argv) {
    ram_reset();
    if (argc > 1) {                                  /* volcado desde 0x08800000 */
        FILE *f = fopen(argv[1], "rb");
        if (!f || !fread(pes6_host_ram, 1, PES6_RAM_END - PES6_RAM_START, f)) return 1;
        fclose(f);
        for (unsigned t = 0; t < 2; t++)
            for (unsigned i = 0; i < 11; i++) {
                const unsigned p = t << 5 | i;
                printf("eq%u j%u toques=%d tipo4=%d x370000=%d x36ffa0=%d\n", t, i, ml_touches(p), ml_has_type4(p), ml_midfield_won(p), ml_deep_pass(p));
            }
        return 0;
    }
    reset(); ev(0x0B, 3, 0, 10, 0); ev(0x0C, 0x23, 0, 20, 0);      /* tiro desde x=-12599, lo recoge el rival */
    CHECK(ml_midfield_won(3)); CHECK(!ml_midfield_won(4));
    reset(); ev(0x0B, 3, 0, 100, 0); ev(0x0C, 0x23, 0, 20, 0);     /* x=-4806: no pasa el filtro */
    CHECK(!ml_midfield_won(3));
    reset(); ev(0x0B, 3, 0, 10, 0); ev(0x0C, 4, 0, 20, 0);         /* la recoge un compañero */
    CHECK(!ml_midfield_won(3));
    reset(); ev(7, 3, 0, 40, 0); ev(2, 3, 0, 0, 1);                /* x=-10001 */
    CHECK(ml_deep_pass(3)); CHECK(!ml_deep_pass(4));
    reset(); ev(7, 3, 0, 200, 0); ev(2, 3, 0, 0, 1);               /* x=+3853 */
    CHECK(!ml_deep_pass(3));
    reset(); ev(0x0B, 3, 0, 0, 0); ev(0x0C, 3, 0, 0, 0); ev(0x0B, 0x23, 0, 0, 0); ev(0x0B, 3, 0, 0, 0); ev(4, 3, 0, 0, 0);
    CHECK(ml_touches(3) == 2); CHECK(ml_has_type4(3)); CHECK(!ml_has_type4(4));
    /* portero 0 del equipo 0; rival 0x29 */
    reset(); ev(0x0A, 0x29, 0, 213, 0); ev(3, 0x29, 0, 0, 0);       /* x=+-4979 */
    const int far_a = ml_gk_long_shot(0);
    reset(); ev(0x0A, 0x29, 0, 98, 0); ev(3, 0x29, 0, 0, 0); const int far_b = ml_gk_long_shot(0);
    CHECK(far_a + far_b == 1);                                     /* solo un lado del campo está a 3840..7680 */
    reset(); ev(0x0A, 0x29, 0, far_a ? 213 : 98, 0); ev(3, 0x28, 0, 0, 0); CHECK(!ml_gk_long_shot(0));
    reset(); ev(0x0C, 5, 0, 0, 0); ev(0x14, 0, 0, 0, 0); ev(0x0A, 0x29, 0, 0, 0); CHECK(ml_gk_action_shot(0));
    reset(); ev(0x14, 0, 0, 0, 0); ev(0x0C, 5, 0, 0, 0); CHECK(!ml_gk_action_shot(0));
    reset(); ev(0x0C, 5, 0, 0, 0); ev(0x0B, 0, 0, 0, 0); ev(0x0C, 0x29, 0, 0, 0); CHECK(ml_gk_shot_lost(0));
    reset(); ev(0x0C, 5, 0, 0, 0); ev(0x0B, 0, 0, 0, 0); ev(0x0C, 5, 0, 0, 0); CHECK(!ml_gk_shot_lost(0));
    reset(); ev(0x0C, 0, 0, 0, 0); ev(0x0F, 0, 0, 0, 0); ev(0x0C, 5, 0, 0, 0); CHECK(!ml_gk_bad_kick(0));     /* sin la marca 0x10 */
    poke8(ML_DATA + mem_r16(ML_RECORDS + (g_n - 2u) * 4u) + 4u, 0x10); CHECK(ml_gk_bad_kick(0));
    /* delanteros: jugador 9 del equipo 0 */
    reset(); ev(0x0B, 9, 0, 213, 0); ev(0x0C, 5, 0, 0, 0); ev(0x0A, 5, 0, 0, 0); CHECK(ml_fw_linked(9)); CHECK(!ml_fw_linked(8));
    reset(); ev(0x0C, 2, 0, 0, 0); ev(0x0B, 9, 0, 0, 0); ev(0x0A, 5, 0, 0, 0); CHECK(ml_fw_assisted_last(9)); CHECK(!ml_fw_assisted_last(8));
    int deep = 0, miss = 0;                                         /* solo un lado del campo cuenta */
    for (unsigned col = 30; col < 300; col += 240) {                /* x=+-10867, z=0 */
        reset(); ev(0x0C, 2, 0, 0, 0); ev(0x0B, 9, 0, 312 * 104 + col, 0); ev(0x0A, 5, 0, 0, 0); deep += ml_fw_assisted_deep(9);
        reset(); ev(0x0A, 9, 0, 312 * 104 + col, 0); miss += ml_fw_missed(9);
        reset(); ev(0x0A, 9, 0, 312 * 104 + col, 0); ev(3, 9, 0, 0, 0); CHECK(!ml_fw_missed(9));   /* fue gol */
    }
    CHECK(deep == 1); CHECK(miss == 1);
    g_kickoff_first = 1;   /* orden real de la PSP: el saque antes que las alineaciones; el titular no consta al principio, como en 0x2C4960 */
    reset(); ev(0x0B, 3, 0, 10, 0); ev(0x0C, 0x23, 0, 20, 0); CHECK(!ml_midfield_won(3));
    printf("test_matchlog: %s\n", g_failures ? "FALLA" : "bien");
    return g_failures != 0;
}
