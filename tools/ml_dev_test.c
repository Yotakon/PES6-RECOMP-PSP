/* Host test for the Master League development rules (no PSP/game needed).
 * Usage: tools/ml_dev_test [--help]
 * Compile: gcc -std=c11 -I runtime/common tools/ml_dev_test.c runtime/common/ml_dev.c -lz -o ml_dev_test
 */
#include "ml_dev.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

    /* Rest/training (AF46E0): +2 hundredths per developing ability; keeper only for keepers. */
    pes6_ml_dev *q = pes6_ml_dev_add(2, 20, 0, NULL);
    CHECK(q != NULL);
    memset(q->acc, 0, sizeof q->acc);
    pes6_ml_dev_rest(q, 0);
    CHECK(q->acc[0] == 2 && q->acc[PES6_ML_KEEPING] == 0);
    pes6_ml_dev_rest(q, 1);
    CHECK(q->acc[0] == 4 && q->acc[PES6_ML_KEEPING] == 2);

    /* AF46E0 condition class 0: PSP form bits 1-3 <= 2 (PS2 0x94B400 / 0x277360). */
    CHECK(pes6_ml_dev_psp_cond_zero(0x00u) == 1);
    CHECK(pes6_ml_dev_psp_cond_zero(0x06u) == 0);   /* form 3 */
    CHECK(pes6_ml_dev_psp_cond_zero(0xFCu) == 0);   /* form 6 */

    /* Free agent half-season (AF3840): +22 for reborn, penalty when the curve falls. */
    CHECK(pes6_ml_free_half(0, 0, 17, 0) == 73);
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("ml_dev_test: OK");
    return 0;
}
