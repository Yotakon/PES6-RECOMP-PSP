/* PES6PORT — the small drawing interface the port's own overlay pages use (ml_drawer,
 * savemenu): filled rectangles and uppercase lettering, in screen pixels. Android's main.c
 * gives it the overlay's primitives; a test can give it a recorder of calls. */
#ifndef PES6_OVERLAY_UI_H
#define PES6_OVERLAY_UI_H

typedef struct {
    /* A filled rectangle at (x, y), w x h pixels, in 0..1 colour with alpha. */
    void (*rect)(float x, float y, float w, float h, float r, float g, float b, float a);
    /* Uppercase text with its top left at (x, y), `cap` pixels of cap height. Returns the width. */
    float (*text)(float x, float y, float cap, const char *s, float r, float g, float b, float a);
    /* What text() would use, to centre a line. */
    float (*text_width)(const char *s, float cap);
    int w, h;                    /* the screen, in pixels */
} ml_dev_ui;

#endif
