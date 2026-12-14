/* PES6PORT — the pre-game menu's lettering (Montserrat, ui_font.h) laid out for the overlay:
 * where each glyph sits in the atlas and on screen. main.c draws with it, and so does a preview. */
#ifndef PES6_UI_LAYOUT_H
#define PES6_UI_LAYOUT_H

#include "ui_font.h"

#define UI_CELL_W 64
#define UI_CELL_H 56
#define UI_CELL_COLS 6                          /* 384 wide, as FLOW's atlas */
#define UI_ATLAS_H (((UI_GLYPH_COUNT + UI_CELL_COLS - 1) / UI_CELL_COLS) * UI_CELL_H)

/* The next character of a UTF-8 string; a byte that is not UTF-8 counts as Latin-1. */
static inline unsigned ui_next(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p++;
    if (c >= 0xC2 && c < 0xE0 && (*p & 0xC0) == 0x80) c = (c & 0x1F) << 6 | (*p++ & 0x3F);
    else if (c >= 0xE0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) {
        c = (c & 0x0F) << 12 | (p[0] & 0x3F) << 6 | (p[1] & 0x3F);
        p += 2;
    }
    *s = (const char *)p;
    return c;
}

static inline int ui_index(unsigned cp) {
    int q = 0;
    for (int i = 0; i < UI_GLYPH_COUNT; i++) {
        if (UI_GLYPHS[i].code == cp) return i;
        if (UI_GLYPHS[i].code == '?') q = i;
    }
    return q;
}

static inline float ui_width(const char *s, float cap) {
    float w = 0;
    while (*s) w += UI_GLYPHS[ui_index(ui_next(&s))].adv * cap / UI_FONT_CAP;
    return w;
}

/* The glyphs into an R8 atlas UI_CELL_COLS cells wide. */
static inline void ui_atlas(unsigned char *a, int stride) {
    for (int i = 0; i < UI_GLYPH_COUNT; i++) {
        const ui_glyph *g = &UI_GLYPHS[i];
        for (int y = 0; y < g->h; y++)
            for (int x = 0; x < g->w; x++)
                a[(y + i / UI_CELL_COLS * UI_CELL_H) * stride + i % UI_CELL_COLS * UI_CELL_W + x] =
                    UI_SDF[g->off + (unsigned)(y * g->w + x)];
    }
}

#endif
