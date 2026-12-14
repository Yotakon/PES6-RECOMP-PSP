/* PES6PORT — the pre-game menu's lettering (Montserrat, ui_font.h) laid out for the overlay:
 * where each glyph sits in the atlas and on screen. main.c draws with it, and so does a preview. */
#ifndef PES6_UI_LAYOUT_H
#define PES6_UI_LAYOUT_H

#include <math.h>
#include "ui_font.h"

#define UI_CELL_W 64
#define UI_CELL_H 56
#define UI_CELL_COLS 6                          /* 384 wide, as FLOW's atlas */
#define UI_ICON_CELLS 18                        /* the layers of the menu's button pictures */
#define UI_ATLAS_H (((UI_GLYPH_COUNT + UI_ICON_CELLS + UI_CELL_COLS - 1) / UI_CELL_COLS) * UI_CELL_H)

/* Codes 1..8 in a string are the pre-game menu's buttons (launcher.c, button_icon and dpad_icon):
 * square, triangle, circle, cross, then the d-pad's up, down, left, right. Each is three layers --
 * black edge, gold face, black symbol -- and takes UI_ICON_ADV capital heights of the line. */
#define UI_ICON_ADV 1.85f
#define UI_ICON_R   22.0f                       /* the face's radius in its cell, pixels */

static inline int ui_icon_cell(int code, int layer) {       /* the cell, counted after the glyphs */
    if (code <= 4) return layer == 0 ? 0 : layer == 1 ? 1 : 1 + code;
    return 6 + layer * 4 + (code - 5);
}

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
    while (*s) {
        const unsigned cp = ui_next(&s);
        w += cp >= 1 && cp <= 8 ? UI_ICON_ADV * cap : UI_GLYPHS[ui_index(cp)].adv * cap / UI_FONT_CAP;
    }
    return w;
}

static inline float ui_seg(float x, float y, float ax, float ay, float bx, float by) {
    const float dx = bx - ax, dy = by - ay;
    float t = ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(x - ax - dx * t, y - ay - dy * t);
}

/* How far inside (positive) icon cell `cell` the point (x, y) is, pixels from the icon's centre. */
static inline float ui_icon_dist(int cell, float x, float y) {
    const float r = UI_ICON_R, t = r * 0.1f;
    if (cell == 0) return r + t - hypotf(x, y);
    if (cell == 1) return r - t - hypotf(x, y);
    if (cell == 2)                                                              /* square */
        return t - fminf(fminf(ui_seg(x, y, -.36f * r, -.36f * r, .36f * r, -.36f * r), ui_seg(x, y, -.36f * r, .36f * r, .36f * r, .36f * r)),
                         fminf(ui_seg(x, y, -.36f * r, -.36f * r, -.36f * r, .36f * r), ui_seg(x, y, .36f * r, -.36f * r, .36f * r, .36f * r)));
    if (cell == 3)                                                              /* triangle */
        return t - fminf(ui_seg(x, y, 0, -.46f * r, -.46f * r, .32f * r),
                         fminf(ui_seg(x, y, -.46f * r, .32f * r, .46f * r, .32f * r), ui_seg(x, y, .46f * r, .32f * r, 0, -.46f * r)));
    if (cell == 4) return t - fabsf(hypotf(x, y) - .44f * r);                   /* circle */
    if (cell == 5)                                                              /* cross */
        return t - fminf(ui_seg(x, y, -.38f * r, -.38f * r, .38f * r, .38f * r), ui_seg(x, y, .38f * r, -.38f * r, -.38f * r, .38f * r));
    /* a d-pad key, turned: up, down, left, right */
    static const float KEY[10] = { -.8f, -.9f, .8f, -.9f, .8f, .25f, 0, .95f, -.8f, .25f };
    static const float TRI[6] = { 0, -.55f, -.42f, .05f, .42f, .05f };
    const int dir = (cell - 6) % 4, layer = (cell - 6) / 4;
    const float u = dir == 0 ? x : dir == 1 ? -x : dir == 2 ? -y : y;            /* back to "up" */
    const float v = dir == 0 ? y : dir == 1 ? -y : dir == 2 ? x : -x;
    const float *p = layer == 2 ? TRI : KEY;
    const int n = layer == 2 ? 3 : 5;
    float d = 1e9f;
    int in = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        const float ax = p[2 * i] * r, ay = p[2 * i + 1] * r, bx = p[2 * j] * r, by = p[2 * j + 1] * r;
        d = fminf(d, ui_seg(u, v, ax, ay, bx, by));
        if ((ay > v) != (by > v) && u < (bx - ax) * (v - ay) / (by - ay) + ax) in ^= 1;
    }
    if (layer == 2) return t - d;                                                /* its outline */
    return (in ? d : -d) + (layer ? -t : t);
}

/* The glyphs and the icons into an R8 atlas UI_CELL_COLS cells wide. */
static inline void ui_atlas(unsigned char *a, int stride) {
    for (int i = 0; i < UI_GLYPH_COUNT; i++) {
        const ui_glyph *g = &UI_GLYPHS[i];
        for (int y = 0; y < g->h; y++)
            for (int x = 0; x < g->w; x++)
                a[(y + i / UI_CELL_COLS * UI_CELL_H) * stride + i % UI_CELL_COLS * UI_CELL_W + x] =
                    UI_SDF[g->off + (unsigned)(y * g->w + x)];
    }
    for (int i = 0; i < UI_ICON_CELLS; i++) {
        const int at = UI_GLYPH_COUNT + i;
        for (int y = 0; y < UI_CELL_H; y++)
            for (int x = 0; x < UI_CELL_W; x++) {
                const float v = 0.5f + ui_icon_dist(i, x + 0.5f - UI_CELL_W / 2, y + 0.5f - UI_CELL_H / 2) /
                                       (2.0f * UI_FONT_SPREAD);
                a[(y + at / UI_CELL_COLS * UI_CELL_H) * stride + at % UI_CELL_COLS * UI_CELL_W + x] =
                    (unsigned char)(v <= 0 ? 0 : v >= 1 ? 255 : v * 255);
            }
    }
}

#endif
