/* PES6PORT — the post-match "experience points" page (docs/50) and the little it needs from the
 * host: rectangles and lettering, in screen pixels. Android's main.c gives it the overlay's
 * primitives; a test can give it a recorder of calls.
 */
#ifndef PES6_ML_DEV_SCREEN_H
#define PES6_ML_DEV_SCREEN_H

#include "ml_dev_game.h"

typedef struct {
    /* A filled rectangle at (x, y), w x h pixels, in 0..1 colour with alpha. */
    void (*rect)(float x, float y, float w, float h, float r, float g, float b, float a);
    /* Uppercase text with its top left at (x, y), `cap` pixels of cap height. Returns the width. */
    float (*text)(float x, float y, float cap, const char *s, float r, float g, float b, float a);
    /* What text() would use, to centre a line. */
    float (*text_width)(const char *s, float cap);
    int w, h;                    /* the screen, in pixels */
} ml_dev_ui;

/* The page: the players on the left (position, name, the match's score), the selected one's
 * twenty-six abilities on the right (value, its experience bar, the experience in orange). */
void ml_dev_screen_draw(const ml_dev_ui *ui, const pes6_ml_dev_row *rows, int n, int sel);

/* A tap on the page: -1 the OK pill, -2 nothing, else the player of that row. */
int ml_dev_screen_tap(float x, float y, int w, int h, int n, int sel);

#endif
