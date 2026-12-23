/* Host test for the Master League drawer's training tab (no PSP/game needed).
 * Usage: tools/ml_drawer_test [--help]
 * Compile: gcc -std=c11 -I runtime/common tools/ml_drawer_test.c runtime/common/ml_drawer.c -lm -o ml_drawer_test
 */
#include "ml_drawer.h"
#include "lang.h"
#include <stdio.h>
#include <string.h>

int pes6_lang = PES6_LANG_ES;
int pes6_ml_dev_rows(pes6_ml_dev_row *out, int max) { (void)out; (void)max; return 0; }

static md_player players[2];
static int available = 1, used, applies, last_action, setcats;
static float rects, texts;

static int t_available(void) { return available; }
static int t_used(void) { return used; }
static int t_set_cat(int id, int cat) {
    setcats++;
    for (int i = 0; i < 2; i++) if (players[i].id == id) players[i].cat = (uint8_t)cat;
    return 1;
}
static int t_apply(int action) { applies++; last_action = action; used = 1; return 1; }
static void t_refresh(void) {}
static void ui_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a; rects++;
}
static float ui_text(float x, float y, float cap, const char *s, float r, float g, float b, float a) {
    (void)x; (void)y; (void)cap; (void)s; (void)r; (void)g; (void)b; (void)a; texts++; return 10;
}
static float ui_tw(const char *s, float cap) { (void)s; (void)cap; return 10; }

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); failures++; } } while (0)

static void reset_drawer(void) {
    memset(players, 0, sizeof players);
    strcpy(players[0].name, "A"); players[0].id = 10; players[0].mine = 1; players[0].cat = 1; players[0].fatigue = 20;
    strcpy(players[1].name, "B"); players[1].id = 11; players[1].mine = 1; players[1].cat = 0; players[1].fatigue = 40;
    md_data d = { players, 2, NULL, NULL, NULL, t_available, t_used, t_apply, t_set_cat, t_refresh };
    pes6_md_open(&d);
    pes6_md_show(MD_TAB_TRAIN);
}

int main(int argc, char **argv) {
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        puts("ml_drawer_test [--help]");
        puts("Runs the host checks of the Master League drawer's training tab.");
        return 0;
    }
    ml_dev_ui ui = { ui_rect, ui_text, ui_tw, 480, 272 };
    available = 1;
    reset_drawer();
    CHECK(pes6_md_rows() == 2);
    pes6_md_draw(&ui);
    CHECK(rects > 100 && texts > 20);              /* includes our own icon rectangles */
    /* Adjust: right selects Ajustar, X enters, right changes category, X applies. */
    pes6_md_input(0x0020u);
    pes6_md_input(0x4000u);
    pes6_md_input(0x0020u);
    CHECK(setcats == 1 && players[0].cat == 2);
    pes6_md_input(0x4000u);
    CHECK(applies == 1 && last_action == PES6_ML_TRAIN_ACT_ADJUST && used == 1);
    pes6_md_input(0x4000u);
    CHECK(applies == 1);                           /* one session per week */
    /* Auto. */
    used = applies = 0; last_action = -1;
    reset_drawer();
    pes6_md_input(0x4000u);
    CHECK(applies == 1 && last_action == PES6_ML_TRAIN_ACT_AUTO);
    /* Full Rest. */
    used = applies = 0; last_action = -1;
    reset_drawer();
    pes6_md_input(0x0020u); pes6_md_input(0x0020u);
    pes6_md_input(0x4000u);
    CHECK(applies == 1 && last_action == PES6_ML_TRAIN_ACT_FULL_REST);
    /* Tap on category 4 in the 2x6 grid (row 2, col 0): x=4+278+20, y=3+70+2*23+10. */
    used = setcats = 0;
    reset_drawer();
    pes6_md_input(0x0020u); pes6_md_input(0x4000u);
    pes6_md_tap(4.0f + 278.0f + 20.0f, 3.0f + 70.0f + 2.0f * 23.0f + 10.0f, 480, 272);
    CHECK(setcats == 1 && players[0].cat == 4);
    /* Outside negotiations the tab is hidden and showing it falls back to Results. */
    available = 0;
    reset_drawer();
    CHECK(pes6_md_rows() == 0);
    pes6_md_draw(&ui);
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("ml_drawer_test: OK");
    return 0;
}
