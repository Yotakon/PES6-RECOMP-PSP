#define _POSIX_C_SOURCE 200809L
/* Host test for the Master League development rules (no PSP/game needed).
 * Usage: tools/ml_dev_test [--help]
 * Compile: gcc -std=c11 -I runtime/common tools/ml_dev_test.c runtime/common/ml_dev.c -lz -o ml_dev_test
 */
#include "ml_dev.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

int main(int argc, char **argv) {
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        puts("ml_dev_test [--help]");
        puts("Runs the host unit checks of the Master League development rules.");
        return 0;
    }
    /* Match growth: PS2 AF5910 adds curve/44 (x0.25 at 95+) and doubles it in week 1. */
    pes6_ml_dev *r = pes6_ml_dev_add(1, 17, 0, NULL);
    CHECK(r != NULL);
    for (int i = 0; i < PES6_ML_STATS; i++) r->base[i] = 70;
    pes6_ml_dev_match(r, 1, 0, 0, 1);
    CHECK(r->acc[0] == 16);               /* +3 curve, doubled in week 1, +10 fixed */
    memset(r->acc, 0, sizeof r->acc);
    pes6_ml_dev_match(r, 1, 0, 0,2);
    CHECK(r->acc[0] == 13);               /* +3 curve + 10 */

    /* Reborn base (AF1F50): old age/curve/base -> new base at 17; accumulator cleared. */
    r->age = 29; for (int i = 0; i < PES6_ML_STATS; i++) r->base[i] = 85;
    CHECK(pes6_ml_dev_reborn_stat(r, 0, 1) == 70);
    r->age = 18;
    CHECK(pes6_ml_dev_reborn_stat(r, 0, 1) == 83);
    r->age = 35;
    CHECK(pes6_ml_dev_reborn_stat(r, 0, 1) == 71);
    CHECK(pes6_ml_dev_reborn_stat(r, 7, 1) == 85);   /* agility does not develop */
    CHECK(pes6_ml_dev_reborn_stat(r, PES6_ML_KEEPING, 0) == 85); /* keeper stat for field player */
    r->acc[0] = 500; r->joined = 1; pes6_ml_dev_reborn(r, 1);
    CHECK(r->age == 17 && r->acc[0] == 0 && r->base[0] != 85);

    /* Rest/training (AF46E0): +2 hundredths to all 23 developing abilities, Goalkeeping
     * included (the PS2 loop walks all 23 record entries with no keeper filter). */
    pes6_ml_dev *q = pes6_ml_dev_add(2, 20, 0, NULL);
    CHECK(q != NULL);
    memset(q->acc, 0, sizeof q->acc);
    pes6_ml_dev_rest(q, 0);
    CHECK(q->acc[0] == 2 && q->acc[PES6_ML_KEEPING] == 2 && q->acc[7] == 0 &&
          q->acc[23] == 0 && q->acc[24] == 0);
    pes6_ml_dev_rest(q, 1);
    CHECK(q->acc[0] == 4 && q->acc[PES6_ML_KEEPING] == 4);

    /* Training categories (PS2 0xB7D4E0): the 11 non-rest groups, in PES6 attr order. */
    CHECK(pes6_ml_dev_train_mask(0) == 0u);
    CHECK(pes6_ml_dev_train_mask(1) == ((1u << 0) | (1u << 14) | (1u << 15) | (1u << 16)));
    CHECK(pes6_ml_dev_train_mask(2) == ((1u << 8) | (1u << 9)));
    CHECK(pes6_ml_dev_train_mask(3) == ((1u << 10) | (1u << 11) | (1u << 12) | (1u << 13)));
    CHECK(pes6_ml_dev_train_mask(4) == (1u << 1));
    CHECK(pes6_ml_dev_train_mask(5) == ((1u << 17) | (1u << 18)));
    CHECK(pes6_ml_dev_train_mask(6) == ((1u << 19) | (1u << 20)));
    CHECK(pes6_ml_dev_train_mask(7) == (1u << 2));
    CHECK(pes6_ml_dev_train_mask(8) == ((1u << 4) | (1u << 5)));
    CHECK(pes6_ml_dev_train_mask(9) == ((1u << 3) | (1u << 6)));
    CHECK(pes6_ml_dev_train_mask(10) == ((1u << 25) | (1u << 6)));
    CHECK(pes6_ml_dev_train_mask(11) == (1u << 21));
    CHECK(pes6_ml_dev_train_mask(12) == 0u && pes6_ml_dev_train_mask(-1) == 0u);

    /* Adjust Training (AF4440): +8 to the chosen category group, +25 fatigue (capped 99). */
    pes6_ml_dev *t = pes6_ml_dev_add(3, 20, 0, NULL);
    CHECK(t != NULL);
    memset(t->acc, 0, sizeof t->acc);
    t->fatigue = 90;
    t->cat = 2;                         /* Regate: 8, 9 */
    pes6_ml_dev_train_adjust_menu(t, 1, 1, 1, 3);
    CHECK(t->acc[8] == 8 && t->acc[9] == 8 && t->acc[0] == 0);
    CHECK(t->fatigue == PES6_ML_FATIGUE_MAX);
    memset(t->acc, 0, sizeof t->acc); t->fatigue = 10;
    t->cat = 10;                        /* Portero: 25 and 6, also for a field player */
    pes6_ml_dev_train_adjust_menu(t, 0, 1, 1, 3);
    CHECK(t->acc[25] == 8 && t->acc[6] == 8 && t->acc[0] == 0);
    CHECK(t->fatigue == 35);
    memset(t->acc, 0, sizeof t->acc); t->fatigue = 35;
    t->cat = 0;                         /* Descanso: no stats, fatigue rest */
    pes6_ml_dev_train_adjust_menu(t, 1, 1, 1, 3);
    CHECK(t->acc[0] == 0 && t->fatigue == 0);
    /* Inactive player on Adjust screen takes rest, no growth. */
    t->cat = 4; t->fatigue = 60;
    pes6_ml_dev_train_adjust_menu(t, 1, 0, 1, 3);
    CHECK(t->acc[1] == 0 && t->fatigue == 0);

    /* Auto Training (AF46E0): +2 to all 23 developing abilities and +25 fatigue. */
    memset(t->acc, 0, sizeof t->acc); t->fatigue = 50;
    pes6_ml_dev_train_auto(t, 0, 1, 1, 3);
    for (int i = 0; i < PES6_ML_STATS; i++)
        CHECK(t->acc[i] == (pes6_ml_dev_develops(i) ? 2 : 0));
    CHECK(t->fatigue == 75);
    /* Rest stage (ficha byte 3 bits 5-7): active sessions keep it, rest clears it, Full
     * Rest sets 7 (PS2 B68D70/B68E70/B69030). */
    t->rest = 5; t->fatigue = 10;
    pes6_ml_dev_train_auto(t, 1, 1, 1, 3);
    CHECK(t->rest == 5 && t->fatigue == 35);
    t->fatigue = 40;
    pes6_ml_dev_train_auto(t, 1, 0, 1, 3);
    CHECK(t->fatigue == 0 && t->rest == 0);
    t->rest = 4; t->fatigue = 10; t->cat = 5;
    pes6_ml_dev_train_adjust_menu(t, 1, 1, 1, 3);
    CHECK(t->rest == 4 && t->fatigue == 35);
    t->rest = 4; t->fatigue = 88; t->cat = 0;
    pes6_ml_dev_train_adjust_menu(t, 1, 1, 1, 3);
    CHECK(t->rest == 0 && t->fatigue == 0);
    t->rest = 2; t->fatigue = 88;
    pes6_ml_dev_train_full_rest(t, 1, 3);
    CHECK(t->rest == 7 && t->fatigue == 0);

    /* Rest recovery variants (0x94CFE0): by team flag (0x225B20) and phase (0x93DAA0):
     * phase 0-3 -> 99, 4-5 -> 80, 6 -> 70, 7 -> 0; team flag 0 -> rand(20)+30 (30..49);
     * stage 1/2 halves/quarters; stage 3 skips both the draw and the reduction. */
    t->fatigue = 99; t->rest = 0;
    pes6_ml_dev_fatigue_rest_variant(t, 1, 0);
    CHECK(t->fatigue == 0);
    t->fatigue = 99; t->rest = 0;
    pes6_ml_dev_fatigue_rest_variant(t, 1, 4);
    CHECK(t->fatigue == 19);
    t->fatigue = 99; t->rest = 0;
    pes6_ml_dev_fatigue_rest_variant(t, 1, 5);
    CHECK(t->fatigue == 19);
    t->fatigue = 99; t->rest = 0;
    pes6_ml_dev_fatigue_rest_variant(t, 1, 6);
    CHECK(t->fatigue == 29);
    t->fatigue = 99; t->rest = 0;
    pes6_ml_dev_fatigue_rest_variant(t, 1, 7);
    CHECK(t->fatigue == 99);
    t->fatigue = 99; t->rest = 1;
    pes6_ml_dev_fatigue_rest_variant(t, 1, 4);
    CHECK(t->fatigue == 59);
    t->fatigue = 99; t->rest = 2;
    pes6_ml_dev_fatigue_rest_variant(t, 1, 4);
    CHECK(t->fatigue == 79);
    t->fatigue = 99; t->rest = 3;
    pes6_ml_dev_fatigue_rest_variant(t, 1, 4);
    CHECK(t->fatigue == 99);
    pes6_ml_dev_rng_seed(777u);
    const int r20 = (int)pes6_ml_dev_rng(0x14);
    pes6_ml_dev_rng_seed(777u);
    t->fatigue = 99; t->rest = 0;
    pes6_ml_dev_fatigue_rest_variant(t, 0, 3);
    CHECK(r20 + 30 <= 99 ? t->fatigue == 99 - (r20 + 30) : t->fatigue == 0);
    pes6_ml_dev_rng_seed(777u);
    const int r20b = (int)pes6_ml_dev_rng(0x14);
    pes6_ml_dev_rng_seed(777u);
    t->fatigue = 50; t->rest = 3;
    pes6_ml_dev_fatigue_rest_variant(t, 0, 0);
    CHECK(t->fatigue == 50 && pes6_ml_dev_rng(0x14) == (uint32_t)r20b);

    /* Condition percentage (0x94D930 / 0x8D69A68): disabled or fatigue <5 -> 100; otherwise
     * 60..100 using the PSP rand_below state. */
    uint32_t pst = 0x12345678u;
    CHECK(pes6_ml_dev_cond_pct(0, 0, &pst) == 100);
    CHECK(pst == 0x12345678u);
    CHECK(pes6_ml_dev_cond_pct(99, 1, &pst) >= 60 && pes6_ml_dev_cond_pct(0, 1, &pst) == 100);
    pst = 0x12345678u;
    const int pct1 = pes6_ml_dev_cond_pct(99, 1, &pst);
    const uint32_t pst_after = pst;
    pst = 0x12345678u;
    CHECK(pes6_ml_dev_cond_pct(99, 1, &pst) == pct1 && pst == pst_after);
    CHECK(pes6_ml_dev_psp_rng(&pst, 0) == 0 && pst == pst_after);

    /* MLD7 round trip: category and fatigue travel in the DATA.BIN footer. */
    const char *td = getenv("TMPDIR");
    if (!td || !*td) td = "/tmp";
    char dir[512];
    snprintf(dir, sizeof dir, "%s/mldtestXXXXXX", td);
    CHECK(mkdtemp(dir) != NULL);
    CHECK(pes6_ml_dev_load(dir) == 0);
    pes6_ml_dev *p = pes6_ml_dev_add(123, 24, 3, NULL);
    CHECK(p != NULL);
    p->cat = 5; p->fatigue = 42; p->rest = 6; p->joined = 1; p->acc[17] = 77;
    pes6_ml_dev_set_week(7);
    pes6_ml_dev_set_train_week(41);
    char path[600];
    snprintf(path, sizeof path, "%s/DATA.BIN", dir);
    int fd = open(path, O_CREAT | O_RDWR, 0600);
    CHECK(fd >= 0);
    if (fd >= 0) {
        CHECK(ftruncate(fd, 0xC3C00) == 0);
        close(fd);
    }
    pes6_ml_dev_on_savedata(1, path, 0);
    pes6_ml_dev_reset();
    pes6_ml_dev_on_savedata(0, path, 0);
    const pes6_ml_dev *back = pes6_ml_dev_find(123);
    CHECK(back != NULL && back->cat == 5 && back->fatigue == 42 && back->rest == 6 &&
          back->acc[17] == 77);
    CHECK(pes6_ml_dev_last_week() == 7 && pes6_ml_dev_train_week() == 41);
    unlink(path);
    rmdir(dir);

    /* Condition class (PS2 0x94B400 / PSP 0x08D676B8): byte +6 == 2 and zero/out-of-range
     * rows are class 0; product 1..20 is class 1 and >= 21 class 2. */
    CHECK(pes6_ml_dev_cond_class(24, 4, 3) == 1);   /* 1.0 * 10 = 10 */
    CHECK(pes6_ml_dev_cond_class(24, 4, 2) == 0);   /* byte +6 == 2 direct 0 */
    CHECK(pes6_ml_dev_cond_class(10, 2, 4) == 2);   /* 1.8 * 15 = 27 -> truncated */
    CHECK(pes6_ml_dev_cond_class(0, 0, 3) == 1);    /* 0.9 * 2 = 1.8 -> 1 */
    CHECK(pes6_ml_dev_cond_class(24, 4, 0) == 0);   /* row value 0 */
    CHECK(pes6_ml_dev_cond_class(31, 0, 3) == 0);   /* out of table */

    /* Injury roll B68940: seeded xorshift 0x151EA0; week >= 44 never injures and still
     * consumes the first round(100); only weeks < 44 can return 10/15 days. */
    pes6_ml_dev_rng_seed(12345u);
    const uint32_t a1 = pes6_ml_dev_rng(100), a2 = pes6_ml_dev_rng(100);
    pes6_ml_dev_rng_seed(12345u);
    CHECK(pes6_ml_dev_rng(100) == a1 && pes6_ml_dev_rng(100) == a2);
    pes6_ml_dev_rng_seed(123u);
    CHECK(pes6_ml_dev_injury_days(99, 0, 44) == 0);
    pes6_ml_dev_rng_seed(123u);
    (void)pes6_ml_dev_rng(100);
    const uint32_t after = pes6_ml_dev_rng(100);
    pes6_ml_dev_rng_seed(123u);
    CHECK(pes6_ml_dev_injury_days(99, 0, 44) == 0 && pes6_ml_dev_rng(100) == after);
    int hit = 0;
    for (uint32_t seed = 1; seed < 500u && !hit; seed++) {
        pes6_ml_dev_rng_seed(seed);
        const int d = pes6_ml_dev_injury_days(99, 2, 38);
        CHECK(d == 0 || d == 10 || d == 15);
        if (d) hit = 1;
    }
    CHECK(hit == 1);
    /* Week 43 (44-43 < 2) returns 0 even when the roll passes; week 42 returns 10. */
    for (uint32_t seed = 1; seed < 500u; seed++) {
        pes6_ml_dev_rng_seed(seed);
        CHECK(pes6_ml_dev_injury_days(99, 2, 43) == 0);
    }
    int w42 = 0;
    for (uint32_t seed = 1; seed < 500u && !w42; seed++) {
        pes6_ml_dev_rng_seed(seed);
        const int d = pes6_ml_dev_injury_days(99, 2, 42);
        CHECK(d == 0 || d == 10);
        if (d == 10) w42 = 1;
    }
    CHECK(w42 == 1);

    /* Free agent half-season (AF3840): +22 for reborn, penalty when the curve falls. */
    CHECK(pes6_ml_free_half(0, 0, 17, 0) == 73);
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("ml_dev_test: OK");
    return 0;
}
