/* PES6PORT — the pre-game menu: settings, the Chilean league switch and a Play button. See launcher.h.
 *
 * A plain system menu in the manner of the PS2's own (docs/19 §6), apart from the game's look:
 * a deep blue backdrop, one big row per setting ("Label   < value >", the focused one on a
 * translucent blue bar), a line that explains the focused choice, and PLAY below -- the only
 * way into the game. Sized for a phone: a tap on a row's left half steps its value back, on the
 * right half forward; a pad or keyboard moves with up/down, changes with left/right and presses
 * with cross. On Android, CONTROLES opens a second page (docs/19 §9): the schemes, a picture of
 * the chosen one, its description and EDITAR. Text comes from a 5x7 bitmap font smoothed when
 * scaled; nothing is taken from the game's data. Its words are in the phone's language (lang.h). */
#include "assetconv.h"
#include "boots_import.h"
#include "launcher.h"
#include "launcher_icons.h"
#include "flow_icons.h"
#include "lang.h"
#include "patch.h"
#include "online.h"
#include "product.h"
#include "p6m.h"
#include "p6m_view.h"

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "settings.h"
#include "ui_font.h"
#include "ui_bg.h"
#include "ui_logo.h"

#define W 480              /* the layout is in 480x272 units... */
#define H 272
static float clampf_(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static int K = 1;          /* ...drawn K times larger (pes6_launcher_draw), so it is sharp */
/* The canvas follows the screen's shape (pes6_launcher_scale_for): wider than 480 on long phones,
 * taller than 272 on tablets. EX and EY are the extra room at each side; OX and OY move whatever is
 * drawn next: 0 keeps it on the left (top) edge, EX centred, 2*EX on the right (bottom) edge. */
static int CW = W, CH = H;
static float OX, OY;
#define EX ((float)(CW - W) / 2)
#define EY ((float)(CH - H) / 2)
static void at(float x, float y) { OX = x; OY = y; }
#define BW (CW * K)
#define BH (CH * K)
#define STAMP (K | CW << 4 | CH << 16)   /* what the cached pictures were made for */
#define RAW(r, g, b) ((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16) | 0xFF000000u)
/* The look is black and gold. The layout code names its colours in the old blues; any blue-ish
 * colour comes out gold of the same brightness (greys, whites, greens and reds are left alone). */
static uint32_t themed(int r, int g, int b) {
    if (b < r + 12 || b < g) return RAW(r, g, b);
    const float v = (float)b, sat = clampf_((float)(b - r) / v * 1.5f, 0, 1);
    const float gr = v * 0.93f, gg = v * 0.80f, gb = v * 0.52f;       /* a grey with a warm cast */
    const float or_ = v * 1.00f, og = v * 0.74f, ob = v * 0.20f;      /* the gold */
    return RAW((int)(gr + (or_ - gr) * sat), (int)(gg + (og - gg) * sat), (int)(gb + (ob - gb) * sat));
}
#define RGB(r, g, b) themed(r, g, b)

#define BTN_UP     0x0010u
#define BTN_RIGHT  0x0020u
#define BTN_DOWN   0x0040u
#define BTN_LEFT   0x0080u
#define BTN_CROSS  0x4000u
#define BTN_CIRCLE 0x2000u
#define BTN_L      0x0100u
#define BTN_R      0x0200u
#define BTN_TRIANGLE 0x1000u
#define BTN_SQUARE 0x8000u
#define BTN_START  0x0008u

/* A 5x7 font of our own, rows top to bottom, bit 4 = leftmost column. */
static const struct { char c; uint8_t row[7]; } FONT[] = {
    {'A', {14,17,17,31,17,17,17}}, {'B', {30,17,17,30,17,17,30}}, {'C', {14,17,16,16,16,17,14}},
    {'D', {30,17,17,17,17,17,30}}, {'E', {31,16,16,30,16,16,31}}, {'F', {31,16,16,30,16,16,16}},
    {'G', {14,17,16,23,17,17,15}}, {'H', {17,17,17,31,17,17,17}}, {'I', {14,4,4,4,4,4,14}},
    {'J', {7,2,2,2,2,18,12}},      {'K', {17,18,20,24,20,18,17}}, {'L', {16,16,16,16,16,16,31}},
    {'M', {17,27,21,21,17,17,17}}, {'N', {17,17,25,21,19,17,17}}, {'O', {14,17,17,17,17,17,14}},
    {'P', {30,17,17,30,16,16,16}}, {'Q', {14,17,17,17,21,18,13}}, {'R', {30,17,17,30,20,18,17}},
    {'S', {15,16,16,14,1,1,30}},   {'T', {31,4,4,4,4,4,4}},       {'U', {17,17,17,17,17,17,14}},
    {'V', {17,17,17,17,17,10,4}},  {'W', {17,17,17,21,21,21,10}}, {'X', {17,17,10,4,10,17,17}},
    {'Y', {17,17,17,10,4,4,4}},    {'Z', {31,1,2,4,8,16,31}},
    {'a', {0,0,14,1,15,17,15}},    {'b', {16,16,22,25,17,17,30}}, {'c', {0,0,14,16,16,17,14}},
    {'d', {1,1,13,19,17,17,15}},   {'e', {0,0,14,17,31,16,14}},   {'f', {6,9,8,28,8,8,8}},
    {'g', {15,17,17,17,15,1,14}},   {'h', {16,16,22,25,17,17,17}}, {'i', {4,0,12,4,4,4,14}},
    {'j', {2,0,6,2,2,18,12}},      {'k', {16,16,18,20,24,20,18}}, {'l', {12,4,4,4,4,4,14}},
    {'m', {0,0,26,21,21,17,17}},   {'n', {0,0,22,25,17,17,17}},   {'o', {0,0,14,17,17,17,14}},
    {'p', {30,17,17,17,30,16,16}},   {'q', {15,17,17,17,15,1,1}},     {'r', {0,0,22,25,16,16,16}},
    {'s', {0,0,14,16,14,1,30}},    {'t', {8,8,28,8,8,9,6}},       {'u', {0,0,17,17,17,19,13}},
    {'v', {0,0,17,17,17,10,4}},    {'w', {0,0,17,17,21,21,10}},   {'x', {0,0,17,10,4,10,17}},
    {'y', {17,17,17,19,13,1,14}},    {'z', {0,0,31,2,4,8,31}},
    {'0', {14,17,19,21,25,17,14}}, {'1', {4,12,4,4,4,4,14}},      {'2', {14,17,1,2,4,8,31}},
    {'3', {31,2,4,2,1,17,14}},     {'4', {2,6,10,18,31,2,2}},     {'5', {31,16,30,1,1,17,14}},
    {'6', {6,8,16,30,17,17,14}},   {'7', {31,1,2,4,8,8,8}},       {'8', {14,17,17,14,17,17,14}},
    {'9', {14,17,17,15,1,2,12}},
    {'(', {2,4,8,8,8,4,2}},        {')', {8,4,2,2,2,4,8}},        {'-', {0,0,0,31,0,0,0}},
    {'.', {0,0,0,0,0,12,12}},      {':', {0,12,12,0,12,12,0}},    {'/', {1,1,2,4,8,16,16}},
    {'?', {14,17,1,2,4,0,4}},      {'!', {4,4,4,4,4,0,4}},
    {'_', {0,0,0,0,0,0,31}},       {'&', {12,18,20,8,21,18,13}},  /* patch file names, "Brackley & Brooking" */
    {'\'', {4,4,8,0,0,0,0}},       {'>', {8,4,2,1,2,4,8}},        {',', {0,0,0,0,12,4,8}},
    {';', {0,12,12,0,12,4,8}},
    {'<', {2,4,8,16,8,4,2}},       {'+', {0,4,4,31,4,4,0}},       {'=', {0,0,31,0,31,0,0}},
    {'\x01', {31,17,17,17,17,17,31}}, {'\x02', {4,4,10,10,17,17,31}},   /* PSP square, triangle */
    {'\x03', {14,17,17,17,17,17,14}}, {'\x04', {17,17,10,4,10,17,17}},  /* circle, cross */
    {'\x05', {4,14,21,4,4,4,4}},      {'\x06', {4,4,4,4,21,14,4}},      /* arrows: up, down */
    {'\x07', {0,4,8,31,8,4,0}},       {'\x08', {0,4,2,31,2,4,0}},       /* left, right */
};

static const uint8_t *glyph(char c) {
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < sizeof FONT / sizeof FONT[0]; i++)
            if (FONT[i].c == c) return FONT[i].row;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    }
    return NULL;                                  /* space and anything unknown: blank */
}

/* UTF-8 -> code points; with `upper` everything is in capitals (accents kept). */
static unsigned next_cp(const unsigned char **pp, int upper) {
    const unsigned char *p = *pp;
    unsigned c = *p++;
    if (c >= 0xC0 && (*p & 0xC0) == 0x80) {
        if (c < 0xE0) { c = ((c & 0x1F) << 6) | (*p++ & 0x3F); }
        else if (c < 0xF0 && (p[1] & 0xC0) == 0x80) { c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2; }
        else { c = '?'; while ((*p & 0xC0) == 0x80) p++; }
    }
    if (upper) {                                  /* a-z, Latin-1 and Latin Extended-A letters */
        if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7)) c -= 32;
        else if (c == 0xFF) c = 0x178;
        else if ((c >= 0x100 && c <= 0x137 && (c & 1)) || (c >= 0x14A && c <= 0x177 && (c & 1)) ||
                 (c >= 0x139 && c <= 0x148 && !(c & 1)) || (c >= 0x179 && c <= 0x17E && !(c & 1))) c--;
    }
    *pp = p;
    return c;
}

static const ui_glyph *ui_find(unsigned cp) {
    for (int i = 0; i < UI_GLYPH_COUNT; i++)
        if (UI_GLYPHS[i].code == cp) return &UI_GLYPHS[i];
    return NULL;
}

/* ---- pixels --------------------------------------------------------------- */

static uint32_t mix(uint32_t d, uint32_t s, float a) {
    if (a <= 0) return d;
    if (a >= 1) return s | 0xFF000000u;
    uint32_t o = 0xFF000000u;
    for (int k = 0; k < 24; k += 8) {
        const float v = (float)((d >> k) & 255) * (1 - a) + (float)((s >> k) & 255) * a;
        o |= (uint32_t)(v + 0.5f) << k;
    }
    return o;
}

static uint32_t lerp_rgb(uint32_t a, uint32_t b, float t) { return mix(a | 0xFF000000u, b, t); }

static void fill(uint32_t *px, int x, int y, int w, int h, uint32_t c) {
    x = (int)(((float)x + OX) * K); y = (int)(((float)y + OY) * K); w *= K; h *= K;
    for (int j = y < 0 ? 0 : y; j < y + h && j < BH; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < BW; i++) px[j * BW + i] = c;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* A disc (or ring, with inner > 0) of radius r around (cx, cy), antialiased. */
static void disc(uint32_t *px, float cx, float cy, float r, float inner, uint32_t c, float alpha) {
    cx = (cx + OX) * K; cy = (cy + OY) * K; r *= K; inner *= K;
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++)
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            if (x < 0 || y < 0 || x >= BW || y >= BH) continue;
            const float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
            float a = clampf(r - d + 0.5f, 0, 1);
            if (inner > 0) a *= clampf(d - inner + 0.5f, 0, 1);
            px[y * BW + x] = mix(px[y * BW + x], c, a * alpha);
        }
}

/* ---- text ----------------------------------------------------------------- */

typedef struct {
    float cap;          /* capital height in pixels */
    float aspect;       /* glyph cell width / height: < 1 is condensed */
    float slant;        /* italic: x shift per pixel of height */
    float weight;       /* 0.5 regular; lower is bolder (threshold of the smoothed glyph) */
    float spacing;      /* extra advance, in cells */
    int upper;
} font_style;

/* The 5x7 glyph as a smooth field: bilinear over the cells, 0 outside. */
static float glyph_field(const uint8_t *g, float u, float v) {
    u -= 0.5f; v -= 0.5f;
    const int i = (int)floorf(u), j = (int)floorf(v);
    const float fu = u - (float)i, fv = v - (float)j;
    float s = 0;
    for (int b = 0; b < 2; b++)
        for (int a = 0; a < 2; a++) {
            const int x = i + a, y = j + b;
            const float on = (x >= 0 && x < 5 && y >= 0 && y < 7 && (g[y] & (16 >> x))) ? 1.0f : 0.0f;
            s += on * (a ? fu : 1 - fu) * (b ? fv : 1 - fv);
        }
    return s;
}

/* Montserrat as a signed-distance atlas (ui_font.h): the same glyphs at any size, a little bolder or
 * outlined by moving the threshold. Codes 1..8 (the PSP's buttons and arrows) stay the old 5x7 shapes. */
static void disc(uint32_t *px, float cx, float cy, float r, float inner, uint32_t c, float alpha);
static void stroke(uint32_t *px, float x0, float y0, float x1, float y1, float w, uint32_t c, float alpha);
static void rrect(uint32_t *px, float x, float y, float w, float h, float r, float ring, uint32_t c, float alpha);

/* The PSP's face buttons (codes 1..4: square, triangle, circle, cross) are drawn as icons, not letters:
 * a yellow disc with the symbol in white. All in layout units, centred on (cx, cy), radius r. */
static void button_icon(uint32_t *px, int code, float cx, float cy, float r) {
    const uint32_t black = RAW(0, 0, 0);
    const float t = fmaxf(0.45f, r * 0.1f);                      /* the d-pad keys' line */
    disc(px, cx, cy, r, 0, RAW(240, 215, 50), 1);
    disc(px, cx, cy, r + t, r - t, black, 1);                    /* the black edge, as on the d-pad keys */
    switch (code) {
    case 1: for (int i = -1; i <= 1; i += 2) {                   /* four strokes: an open square */
                stroke(px, cx - r * 0.36f, cy + i * r * 0.36f, cx + r * 0.36f, cy + i * r * 0.36f, t, black, 1);
                stroke(px, cx + i * r * 0.36f, cy - r * 0.36f, cx + i * r * 0.36f, cy + r * 0.36f, t, black, 1);
            } break;
    case 2: stroke(px, cx, cy - r * 0.46f, cx - r * 0.46f, cy + r * 0.32f, t, black, 1);
            stroke(px, cx - r * 0.46f, cy + r * 0.32f, cx + r * 0.46f, cy + r * 0.32f, t, black, 1);
            stroke(px, cx + r * 0.46f, cy + r * 0.32f, cx, cy - r * 0.46f, t, black, 1); break;
    case 3: disc(px, cx, cy, r * 0.44f + t, r * 0.44f - t, black, 1); break;
    default: stroke(px, cx - r * 0.38f, cy - r * 0.38f, cx + r * 0.38f, cy + r * 0.38f, t, black, 1);
             stroke(px, cx + r * 0.38f, cy - r * 0.38f, cx - r * 0.38f, cy + r * 0.38f, t, black, 1); break;
    }
}

/* A filled polygon in layout units, antialiased by 3x3 sampling. */
static void fill_poly(uint32_t *px, const float *pt, int n, uint32_t c) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < n; i++) {
        x0 = fminf(x0, pt[2 * i]); x1 = fmaxf(x1, pt[2 * i]); y0 = fminf(y0, pt[2 * i + 1]); y1 = fmaxf(y1, pt[2 * i + 1]);
    }
    for (int py = (int)((y0 + OY) * K) - 1; py <= (int)((y1 + OY) * K) + 1; py++)
        for (int qx = (int)((x0 + OX) * K) - 1; qx <= (int)((x1 + OX) * K) + 1; qx++) {
            if (qx < 0 || py < 0 || qx >= BW || py >= BH) continue;
            int in = 0;
            for (int sy = 0; sy < 3; sy++)
                for (int sx = 0; sx < 3; sx++) {
                    const float fx = ((float)qx + (sx + 0.5f) / 3) / K - OX, fy = ((float)py + (sy + 0.5f) / 3) / K - OY;
                    int cross = 0;
                    for (int i = 0, j = n - 1; i < n; j = i++) {
                        const float ax = pt[2 * i], ay = pt[2 * i + 1], bx = pt[2 * j], by = pt[2 * j + 1];
                        if ((ay > fy) != (by > fy) && fx < (bx - ax) * (fy - ay) / (by - ay) + ax) cross ^= 1;
                    }
                    in += cross;
                }
            if (in) px[py * BW + qx] = mix(px[py * BW + qx], c, (float)in / 9);
        }
}

/* The PSP's direction keys (codes 5..8: up, down, left, right): a yellow key, flat on the outside and
 * pointed towards the middle of the pad, with a white triangle on it. */
static void dpad_icon(uint32_t *px, int code, float cx, float cy, float r) {
    static const float KEY[10] = { -0.8f, -0.9f, 0.8f, -0.9f, 0.8f, 0.25f, 0.0f, 0.95f, -0.8f, 0.25f };
    static const float TRI[6] = { 0.0f, -0.55f, -0.42f, 0.05f, 0.42f, 0.05f };
    const float ang = code == 5 ? 0.0f : code == 6 ? 3.14159265f : code == 7 ? -1.5707963f : 1.5707963f;
    const float ca = cosf(ang), sa = sinf(ang);
    float key[10], tri[6];
    for (int i = 0; i < 5; i++) { key[2 * i] = cx + r * (KEY[2 * i] * ca - KEY[2 * i + 1] * sa); key[2 * i + 1] = cy + r * (KEY[2 * i] * sa + KEY[2 * i + 1] * ca); }
    for (int i = 0; i < 3; i++) { tri[2 * i] = cx + r * (TRI[2 * i] * ca - TRI[2 * i + 1] * sa); tri[2 * i + 1] = cy + r * (TRI[2 * i] * sa + TRI[2 * i + 1] * ca); }
    fill_poly(px, key, 5, RAW(240, 215, 50));
    const float t = fmaxf(0.45f, r * 0.1f);
    for (int i = 0; i < 5; i++)                                 /* the key's edge, in white too */
        stroke(px, key[2 * i], key[2 * i + 1], key[2 * ((i + 1) % 5)], key[2 * ((i + 1) % 5) + 1], t, RAW(0, 0, 0), 1);
    for (int i = 0; i < 3; i++) stroke(px, tri[2 * i], tri[2 * i + 1], tri[2 * ((i + 1) % 3)], tri[2 * ((i + 1) % 3) + 1], t, RAW(0, 0, 0), 1);
}

static float ui_scale(const font_style *f) { return f->cap / UI_FONT_CAP; }       /* logical units per atlas pixel */

static float text_width(const char *s, const font_style *f) {
    float w = 0;
    const float sc = ui_scale(f);
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        const unsigned cp = next_cp(&p, f->upper);
        if (cp >= 1 && cp <= 8 && f->cap >= 6) { w += 1.24f * f->cap + 2; continue; }
        if (cp < 9) { w += (6 + f->spacing) * f->cap / 7; continue; }
        const ui_glyph *g = ui_find(cp);
        if (!g) g = ui_find('?');
        w += (g->adv + f->spacing * 1.2f) * sc * f->aspect;
    }
    return w + f->slant * f->cap;
}

static int g_canvas_h;     /* text_draw's height in pixels when it draws off screen; 0: the screen's */

static int g_clip0, g_clip1;   /* text_marquee: the columns text_draw may touch; g_clip1 0: all */
static float sdf_at(const ui_glyph *g, float u, float v) {      /* u, v in atlas pixels from the glyph's cell */
    u -= 0.5f; v -= 0.5f;
    const int i = (int)floorf(u), j = (int)floorf(v);
    const float fu = u - (float)i, fv = v - (float)j;
    float s = 0;
    for (int b = 0; b < 2; b++)
        for (int a = 0; a < 2; a++) {
            const int x = i + a, y = j + b;
            const float val = (x >= 0 && x < g->w && y >= 0 && y < g->h) ? (float)UI_SDF[g->off + y * g->w + x] : 0.0f;
            s += val * (a ? fu : 1 - fu) * (b ? fv : 1 - fv);
        }
    return s;
}

/* Draw `s` with its capitals' top-left at (x, y); `grow` (in cells of cap/7) fattens the strokes, for
 * an outline drawn first in another colour. Colour runs from `top` to `bottom` over the capital height. */
static void text_draw(uint32_t *px, float x, float y, const char *s, const font_style *logical,
                      uint32_t top, uint32_t bottom, float grow) {
    font_style scaled = *logical;
    const font_style *f = &scaled;
    scaled.cap *= K;
    x = (x + OX) * K;
    y = (y + OY) * K;
    const float sc = ui_scale(f);                       /* pixels per atlas pixel */
    const float base = y + f->cap;                      /* the baseline */
    const float bold = (0.5f - f->weight) * 0.16f * f->cap + grow * f->cap / 7;   /* threshold shift, in pixels */
    const int maxh = g_canvas_h ? g_canvas_h : BH;
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        const unsigned cp = next_cp(&p, f->upper);
        if (cp >= 1 && cp <= 8 && logical->cap >= 6) {  /* a face button or a direction key: an icon (not inside the picture of the touch buttons) */
            const float rl = logical->cap * 0.62f;
            if (g_clip1 && (x < g_clip0 || x + 2 * rl * K > g_clip1)) {}   /* an icon is never drawn in half */
            else if (cp <= 4) button_icon(px, (int)cp, x / K - OX + rl, y / K - OY + logical->cap / 2, rl);
            else dpad_icon(px, (int)cp, x / K - OX + rl, y / K - OY + logical->cap / 2, rl);
            x += (2 * rl + 2) * K;
            continue;
        }
        if (cp < 9) {                                   /* an arrow: the 5x7 shape */
            const uint8_t *g5 = glyph((char)cp);
            const float ch = f->cap / 7;
            if (g5) {
                const int pad = (int)(grow * ch * 2) + 2;
                for (int py = (int)y - pad; py <= (int)(y + f->cap) + pad; py++) {
                    if (py < 0 || py >= maxh) continue;
                    const uint32_t c = lerp_rgb(top, bottom, clampf(((float)py - y) / f->cap, 0, 1));
                    for (int qx = (int)x - pad; qx <= (int)(x + 5 * ch) + pad; qx++) {
                        if (qx < 0 || qx >= BW || (g_clip1 && (qx < g_clip0 || qx >= g_clip1))) continue;
                        int cov = 0;
                        for (int sy = 0; sy < 3; sy++)
                            for (int sx = 0; sx < 3; sx++)
                                cov += glyph_field(g5, ((float)qx + (sx + 0.5f) / 3 - x) / ch,
                                                   ((float)py + (sy + 0.5f) / 3 - y) / ch) > 0.5f - grow;
                        if (cov) px[py * BW + qx] = mix(px[py * BW + qx], c, (float)cov / 9);
                    }
                }
            }
            x += (6 + f->spacing) * ch;
            continue;
        }
        const ui_glyph *g = ui_find(cp);
        if (!g) g = ui_find('?');
        if (g->w) {
            const float gx = x + (float)g->ox * sc * f->aspect, gy = base + (float)g->oy * sc;
            const int x0 = (int)gx - 1, x1 = (int)(gx + g->w * sc * f->aspect + f->slant * f->cap) + 2;
            const int y0 = (int)gy - 1, y1 = (int)(gy + g->h * sc) + 2;
            for (int py = y0; py <= y1; py++) {
                if (py < 0 || py >= maxh) continue;
                const uint32_t c = lerp_rgb(top, bottom, clampf(((float)py - y) / f->cap, 0, 1));
                const float v = ((float)py + 0.5f - gy) / sc;
                for (int qx = x0; qx <= x1; qx++) {
                    if (qx < 0 || qx >= BW || (g_clip1 && (qx < g_clip0 || qx >= g_clip1))) continue;
                    const float u = ((float)qx + 0.5f - gx - f->slant * (base - (float)py)) / (sc * f->aspect);
                    const float d = ((sdf_at(g, u, v) - 128.0f) / 127.0f * UI_FONT_SPREAD) * sc;   /* + inside, px */
                    const float a = clampf(d + bold + 0.5f, 0, 1);
                    if (a > 0) px[py * BW + qx] = mix(px[py * BW + qx], c, a);
                }
            }
        }
        x += (g->adv + f->spacing * 1.2f) * sc * f->aspect;
    }
}

/* A text in at most `maxw` units. One that does not fit slides slowly inside that box, never outside
 * it: a rest at the start, along to its end, a rest, and back. g_moving: something slid in this
 * picture, so a page that caches itself has to be painted again. */
#define SLIDE_SPEED 18.0       /* units a second */
#define SLIDE_REST  1.2        /* seconds at each end */
static int g_moving;
static void text_marquee(uint32_t *px, float x, float y, float maxw, const char *s, const font_style *f, uint32_t col) {
    const float over = text_width(s, f) - maxw;
    if (over <= 0 || maxw <= 0) { text_draw(px, x, y, s, f, col, col, 0); return; }
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const double run = over / SLIDE_SPEED, t = fmod((double)ts.tv_sec + ts.tv_nsec * 1e-9, 2 * (run + SLIDE_REST));
    double d = t < SLIDE_REST ? 0 : t < SLIDE_REST + run ? (t - SLIDE_REST) * SLIDE_SPEED
             : t < 2 * SLIDE_REST + run ? over : over - (t - 2 * SLIDE_REST - run) * SLIDE_SPEED;
    g_clip0 = (int)((x + OX) * K);
    g_clip1 = (int)((x + OX + maxw) * K);
    text_draw(px, x - (float)d, y, s, f, col, col, 0);
    g_clip1 = 0;
    g_moving = 1;
}

/* ---- the screen ------------------------------------------------------------ */

static const font_style SUB   = { 7, 0.82f, 0.0f, 0.44f, 0.5f, 1 };
static const font_style LABEL = { 10, 0.84f, 0.0f, 0.42f, 0.2f, 0 };
static const font_style VALUE = { 10, 0.84f, 0.0f, 0.38f, 0.2f, 0 };
static const font_style HELP  = { 7, 0.82f, 0.0f, 0.44f, 0.2f, 0 };
static const font_style PLAY  = { 14, 0.88f, 0.0f, 0.36f, 0.7f, 1 };
static const font_style BODY  = { 8, 0.80f, 0.0f, 0.42f, 0.2f, 0 };     /* the schemes' descriptions */
static const font_style TINY  = { 4.5f, 0.84f, 0.0f, 0.36f, 0.2f, 1 };  /* inside the picture's small controls */

/* Layout, in 480x272 units. */
#define ROW_X     36
#define ROW_W     408
#define ROW_Y0    52         /* top of the first row */
#define ROW_WX    (ROW_W + EX)           /* a list row on this canvas */
#define VALUE_R   (ROW_X + ROW_W - 14)   /* right edge of a row's "< value >" */
#define VALUE_W   150        /* the value's box: chevrons at both ends */
#define PLAY_W    170
#define PLAY_H    32
#define PLAY_X    ((W - PLAY_W) / 2)
#define PLAY_Y    214
#define SIDE_W    104        /* CONTROLES (Android), right of JUGAR, and EDITAR in its page */
#define SIDE_H    26
#define OPEN_X    (ROW_X + ROW_W - SIDE_W)
#define OPEN_Y    (PLAY_Y + (PLAY_H - SIDE_H) / 2)
#define PATCH_X   ROW_X      /* PARCHES, left of JUGAR (docs/38) */

/* The Controls page: back and the schemes on the left, the picture and its text on the right. */
#define BACK_X    ROW_X
#define BACK_Y    10
#define BACK_W    30
#define BACK_H    24
#define LIST_W    150
#define LIST_Y    58
#define LIST_DY   18
#define LIST_H    18
#define N_SCHEMES 5          /* the ones offered (SCHEMES) */
#define RUN_Y     (LIST_Y + N_SCHEMES * LIST_DY + 1)    /* the switch "Correr al borde" (settings.rim_run) */
#define RUN_H     20
#define SEL_RUN   (CTRL_COUNT + 1)                     /* ctl_sel: Edge sprint */
#define EDIT_Y    196
#define EDIT_H    28
#define PV_X      190
#define PV_Y      10
#define PV_W      266
#define PV_H      120        /* about the phones' 20:9 */
#define TEXT_Y    (PV_Y + PV_H + 6)
#define TEXT_H    (244 - TEXT_Y)
#define TEXT_PAD  8
#define TEXT_LINE 13.0f
#define BAR_W     3          /* the scroll bar */
static const int SCHEMES[N_SCHEMES] = { CTRL_CLASSIC, CTRL_DPAD, CTRL_PRO, CTRL_PRO_KEYS, CTRL_FLOW };

/* The hub's look (below), which every page shares. */
#define GOLD_HI   RAW(250, 230, 40)
#define GOLD_LO   RAW(190, 150, 20)
#define GOLD_INK  RAW(0, 0, 0)
#define GOLD_TXT  RAW(240, 215, 50)
#define CREAM     RAW(250, 240, 190)
#define HUB_X     28
#define FB_ROWS   6          /* filas visibles del navegador de carpetas */
#define FB_DY     20         /* alto de fila en unidades 480x272 */
static int g_fb_n;             /* carpetas listadas */
static char g_models_dir[800]; /* carpeta de modelos elegida (se conserva al salir) */
static void models_set_dir(const char *dir);
static void gold_bar(uint32_t *px, float x, float y, float w, float h, int focus);
static void header(uint32_t *px, const char *title);
static void info_bar(uint32_t *px, const char *text);
static float about_scroll_max(void);
static void hints(uint32_t *px, const char *a, const char *b, const char *c);
#define BACK_BTN_W 92
#define BACK_BTN_H 24
#define BACK_BTN_X (HUB_X + 428 - BACK_BTN_W)
#define BACK_BTN_Y 244

/* The backdrop, made once per scale: deep blue fading to black, a cool glow up on the right,
 * a faint horizon line with its bloom and a few slow diagonal light bands -- the PS2's
 * system screens, not the game's menus. */
static void bg_sample(float u, float v, float *r, float *g, float *b) {   /* the photo, bilinear; u, v in 0..1 */
    float x = clampf(u, 0, 1) * (UI_BG_W - 1), y = clampf(v, 0, 1) * (UI_BG_H - 1);
    const int x0 = (int)x, y0 = (int)y, x1 = x0 + 1 < UI_BG_W ? x0 + 1 : x0, y1 = y0 + 1 < UI_BG_H ? y0 + 1 : y0;
    const float fx = x - (float)x0, fy = y - (float)y0;
    const int xs[4] = { x0, x1, x0, x1 }, ys[4] = { y0, y0, y1, y1 };
    const float wt[4] = { (1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy };
    *r = *g = *b = 0;
    for (int i = 0; i < 4; i++) {
        const unsigned c = UI_BG[(ys[i] * UI_BG_W + xs[i]) * 2] | (UI_BG[(ys[i] * UI_BG_W + xs[i]) * 2 + 1] << 8);
        *r += (float)((c >> 11) * 255 / 31) * wt[i];
        *g += (float)(((c >> 5) & 63) * 255 / 63) * wt[i];
        *b += (float)((c & 31) * 255 / 31) * wt[i];
    }
}

/* The backdrop, made once per scale, canvas and kind: the hub shows the photo (a little darker to
 * the left, under the list); inside a category it is dimmed, still there so you know you are in
 * a menu. The photo always fills the height and stays on the right edge, where the player is, so he
 * is never cut. The left of the picture is only the stadium out of focus: a screen narrower than
 * 16:9 loses some of it, a wider one gets it mirrored. */
static const uint32_t *backdrop(int dim) {
    static uint32_t *bgs[2];
    static int made[2];                        /* the STAMP each was made for */
    if (made[dim] == STAMP && bgs[dim]) return bgs[dim];
    free(bgs[dim]);
    uint32_t *bg = bgs[dim] = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)BW * (size_t)BH);
    if (!bg) { made[dim] = 0; return NULL; }
    made[dim] = STAMP;
    const float pw = (float)CH * (float)UI_BG_W / (float)UI_BG_H;   /* the photo's width on this canvas */
    for (int py = 0; py < BH; py++)
        for (int qx = 0; qx < BW; qx++) {
            const float x = ((float)qx + 0.5f) / K, y = ((float)py + 0.5f) / K;     /* canvas units */
            float r, g, b;
            bg_sample(fabsf((x - (CW - pw)) / pw), y / CH, &r, &g, &b);             /* < 0: mirrored */
            float k = dim ? 0.38f : 0.92f;                                          /* brightness */
            const float side = clampf(1.0f - (x - 20 - EX / 2) / 230.0f, 0, 1);     /* shade under the list */
            k *= 1.0f - side * (dim ? 0.30f : 0.55f);
            const float vx = x / CW - 0.5f, vy = y / CH - 0.5f;
            k *= 1.0f - clampf((vx * vx + vy * vy) * 0.9f, 0, 0.5f);
            const float lum = (r + g + b) / 3;                                      /* a little warmth to match the gold */
            r = (r * 0.8f + lum * 0.2f + 6) * k; g = (g * 0.8f + lum * 0.2f + 4) * k; b = (b * 0.8f + lum * 0.2f) * k;
            bg[py * BW + qx] = RAW((int)clampf(r, 0, 255), (int)clampf(g, 0, 255), (int)clampf(b, 0, 255));
        }
    return bg;
}

/* A rounded rectangle, filled (`ring` 0) or as a `ring`-unit outline, antialiased;
 * its colour runs from `c` at the top to `c2` at the bottom. */
static void rrect2(uint32_t *px, float x, float y, float w, float h, float r, float ring, uint32_t c, uint32_t c2,
                   float alpha) {
    x = (x + OX) * K; y = (y + OY) * K; w *= K; h *= K; r *= K; ring *= K;
    for (int py = (int)y - 1; py <= (int)(y + h) + 1; py++)
        for (int qx = (int)x - 1; qx <= (int)(x + w) + 1; qx++) {
            if (qx < 0 || py < 0 || qx >= BW || py >= BH) continue;
            const float cx = clampf((float)qx + 0.5f, x + r, x + w - r), cy = clampf((float)py + 0.5f, y + r, y + h - r);
            const float dx = (float)qx + 0.5f - cx, dy = (float)py + 0.5f - cy;
            const float d = sqrtf(dx * dx + dy * dy) - r;             /* < 0 inside */
            float a = clampf(0.5f - d, 0, 1);
            if (ring > 0) a *= clampf(d + ring + 0.5f, 0, 1);
            if (a > 0) px[py * BW + qx] = mix(px[py * BW + qx], c == c2 ? c : lerp_rgb(c, c2, clampf(((float)py - y) / h, 0, 1)),
                                              a * alpha);
        }
}

static void rrect(uint32_t *px, float x, float y, float w, float h, float r, float ring, uint32_t c, float alpha) {
    rrect2(px, x, y, w, h, r, ring, c, c, alpha);
}

/* ---- the rows ------------------------------------------------------------ */

enum { ROW_ISO, ROW_VERSION, ROW_RENDER, ROW_HAND, ROW_SCREEN, ROW_RATE, ROW_RES,
       ROW_CTLPAGE, ROW_PADMAP, ROW_PATCHES, ROW_ONLINE, ROW_VOL, ROW_VOLMUS, ROW_VOLAMB, ROW_OUTPUT, ROW_LATENCY, ROW_PAD, ROW_CHANNEL, ROW_CONV, ROW_MODELS, ROW_BOOTS,
       ROW_COMMENTARY, ROW_KINDS };
enum { CAT_GFX, CAT_CTL, CAT_AUD, CAT_SYS, CAT_N };   /* the hub's categories */

/* The rows of the category l->cat (1-based; 0 is the hub), top to bottom. */
static int rows(const pes6_launcher *l, int *kind) {
    int n = 0;
    switch (l->cat - 1) {
    case CAT_GFX:                        /* picture, fit and match speed */
        kind[n++] = ROW_RES;
        if (l->android) kind[n++] = ROW_SCREEN;
                                                        /* PES6-RECOMP: no camera row, the original game's */
        break;
    case CAT_CTL:                        /* Hide pad, right under the virtual pad it hides */
        if (l->android) { kind[n++] = ROW_HAND; kind[n++] = ROW_CTLPAGE; kind[n++] = ROW_PAD; kind[n++] = ROW_PADMAP; } break;
    case CAT_AUD:
        kind[n++] = ROW_VOL; kind[n++] = ROW_VOLMUS; kind[n++] = ROW_VOLAMB;
        kind[n++] = ROW_OUTPUT; kind[n++] = ROW_LATENCY;
        kind[n++] = ROW_COMMENTARY;
        break;
    case CAT_SYS:
        if (l->iso) kind[n++] = ROW_ISO;
        if (l->n > 1) kind[n++] = ROW_VERSION;
        kind[n++] = ROW_CONV;
        kind[n++] = ROW_MODELS;
        kind[n++] = ROW_BOOTS;
        if (l->android) kind[n++] = ROW_CHANNEL;
        break;
    default: break;
    }
    return n;
}
static int is_button(int kind) {
    return kind == ROW_ISO || kind == ROW_CTLPAGE || kind == ROW_PADMAP || kind == ROW_PATCHES || kind == ROW_ONLINE || kind == ROW_CONV || kind == ROW_MODELS || kind == ROW_BOOTS;
}


/* The product's version row is a switch (docs/29): the patch, [0], or the original, [1]. */
static int league_switch(const pes6_launcher *l) {
    return PES6_PRODUCT_VERSION[0] && l->n == 2 && !strcmp(l->v[0].id, PES6_PRODUCT_VERSION) &&
           !strcmp(l->v[1].id, "original");
}

static const char *row_label(const pes6_launcher *l, int kind) {
    switch (kind) {
    case ROW_ISO:     return "ISO";
    case ROW_VERSION: return league_switch(l) ? L("Chilean league", "Liga chilena") : L("Version", "Versión");
    case ROW_RENDER:  return L("Engine", "Motor");
    case ROW_HAND:    return L("Hand", "Mano");
    case ROW_SCREEN:  return L("Screen", "Pantalla");
    case ROW_RATE:    return L("Match", "Partido");
    case ROW_RES:     return L("Resolution", "Resolución");
    case ROW_CTLPAGE: return L("Virtual pad", "Mando virtual");
    case ROW_PAD:     return L("Hide virtual pad", "Ocultar mando virtual");
    case ROW_PADMAP:  return L("Gamepad buttons", "Mando físico");
    case ROW_PATCHES: return L("Patches", "Parches");
    case ROW_CONV:    return L("Conversion", "Conversión");
    case ROW_MODELS:  return L("3D models", "Modelos 3D");
    case ROW_BOOTS:   return L("Import boots", "Importar botines");
    case ROW_ONLINE:  return "Online";
    case ROW_VOL:     return L("Volume", "Volumen");
    case ROW_VOLMUS:  return L("Music", "Música");
    case ROW_VOLAMB:  return L("Crowd", "Ambiente");
    case ROW_OUTPUT:  return L("Output", "Salida");
    case ROW_LATENCY: return L("Latency", "Latencia");
    case ROW_COMMENTARY: return L("Commentary language", "Idioma de comentarios");
    case ROW_CHANNEL: return L("Update channel", "Canal de actualización");
    default:          return "";
    }
}

/* "Name (detail)" -> the name, for the version row. */
static void option_name(const char *title, char *out, size_t cap) {
    snprintf(out, cap, "%s", title);
    char *paren = strstr(out, " (");
    if (paren) *paren = 0;
}

static int *volume_of(pes6_settings *s, int kind) {
    return kind == ROW_VOL ? &s->vol : kind == ROW_VOLMUS ? &s->vol_music : &s->vol_amb;
}

/* El comentarista necesita los dos archivos del jugador (comm/game.c). */
static int commentary_files(const pes6_launcher *l) {
    static const char *const names[] = { "s_sound.afs", "commentary.ps2" };
    for (int i = 0; i < 2; i++) {
        char path[800];
        struct stat st;
        snprintf(path, sizeof path, "%s/assets/comm/%s", l->io_root, names[i]);
        if (stat(path, &st) != 0) return 0;
    }
    return 1;
}

/* A row's choices, and which one is set. */
static int row_choices(const pes6_launcher *l, int kind, const char **out, int *current) {
    static char names[4][48];
    const pes6_settings *s = l->s;
    switch (kind) {
    case ROW_ISO:      out[0] = l->iso ? l->iso : ""; *current = 0; return 1;
    case ROW_CTLPAGE: case ROW_PADMAP: out[0] = ""; *current = 0; return 1;      /* the row is the button */
    case ROW_CHANNEL:
        out[0] = L("Stable", "Estable"); out[1] = "Beta"; out[2] = L("Not chosen", "Sin elegir");
        *current = s->channel == CHANNEL_ASK ? 2 : s->channel - CHANNEL_STABLE;
        return s->channel == CHANNEL_ASK ? 3 : 2;
    case ROW_PAD:      out[0] = L("No", "No"); out[1] = L("Yes", "Sí"); *current = s->pad ? 0 : 1; return 2;
    case ROW_COMMENTARY:
        if (!commentary_files(l)) { out[0] = L("Files missing", "Faltan archivos"); *current = 0; return 1; }
        out[0] = L("No", "No"); out[1] = L("Spanish", "Español"); *current = s->commentary; return 2;
    case ROW_CONV:     out[0] = L("Open", "Abrir"); *current = 0; return 1;
    case ROW_MODELS:   out[0] = L("Open", "Abrir"); *current = 0; return 1;
    case ROW_BOOTS:    out[0] = L("Open", "Abrir"); *current = 0; return 1;
    case ROW_PATCHES: case ROW_ONLINE:
                       out[0] = L("Open", "Abrir"); *current = 0; return 1;
    case ROW_VERSION:
        if (league_switch(l)) { out[0] = L("Yes", "Si"); out[1] = "No"; *current = l->ver; return 2; }
        option_name(l->v[l->ver].title, names[0], sizeof names[0]);   /* any number of patches: */
        out[0] = names[0];                                             /* row_step walks them */
        *current = 0;
        return 1;
    case ROW_VOL: case ROW_VOLMUS: case ROW_VOLAMB:
        snprintf(names[1], sizeof names[1], "%d %%", *volume_of(l->s, kind));
        out[0] = names[1]; *current = 0; return 1;
    case ROW_OUTPUT:   out[0] = L("Stereo", "Estéreo"); out[1] = "Mono"; *current = s->mono; return 2;
    case ROW_LATENCY:  out[0] = L("Low", "Baja"); out[1] = "Normal"; out[2] = L("High", "Alta"); *current = s->latency; return LATENCY_COUNT;
    case ROW_RENDER:   out[0] = "GPU"; out[1] = "Software"; *current = !s->gpu; return 2;
    case ROW_SCREEN:   out[0] = L("Full", "Completa"); out[1] = "16:9"; *current = s->screen; return SCREEN_COUNT;
    case ROW_RATE:     out[0] = "30 fps"; out[1] = "60 fps"; *current = s->rate; return MATCH_RATE_COUNT;
    case ROW_HAND:     out[0] = L("Right", "Derecha"); out[1] = L("Left", "Izquierda"); *current = s->hand; return 2;
    case ROW_RES:      out[0] = "Auto"; out[1] = "1x  480x272"; out[2] = "2x  960x544"; out[3] = "3x  1440x816"; out[4] = "4x  1920x1088";
                       *current = s->res; return RES_COUNT;
    default: return 0;
    }
}

/* What the focused row says, one line under the rows: the ISO's state. */
static const char *row_help(const pes6_launcher *l, int kind) {
    switch (kind) {
    case ROW_ISO:     return l->iso_help ? l->iso_help : "";
    case ROW_CHANNEL: return L("What Update looks for: stable versions or the newest betas.", "Qué busca Actualizar: versiones estables o las betas más nuevas.");
    case ROW_VERSION: return L("Which game version or patch to start.", "Qué versión o parche del juego iniciar.");
    case ROW_RENDER:  return L("GPU draws on the graphics card; Software on the processor.", "GPU dibuja con la tarjeta gráfica; Software con el procesador.");
    case ROW_HAND:    return L("Which side the touch buttons sit on.", "De qué lado van los botones táctiles.");
    case ROW_SCREEN:  return L("Fill the screen or keep the PSP's 16:9.", "Llenar la pantalla o mantener el 16:9 de la PSP.");
    case ROW_RATE:    return L("60 fps needs a faster device.", "60 fps necesita un dispositivo más rápido.");
    case ROW_RES:     return L("Internal resolution; Auto fits the window.", "Resolución interna; Auto se ajusta a la ventana.");
    case ROW_CTLPAGE: return L("Pick a touch layout or move the buttons.", "Elige un esquema táctil o mueve los botones.");
    case ROW_PAD:     return L("For a controller: no touch buttons and the screen takes no touches.", "Mando físico: quita los botones táctiles y la pantalla deja de tomar toques.");
    case ROW_PADMAP:  return L("Choose which button of your controller does what.", "Elige qué botón de tu mando hace cada cosa.");
    case ROW_PATCHES: return L("Install, update or remove patches.", "Instala, actualiza o quita parches.");
    case ROW_COMMENTARY:
        if (!commentary_files(l)) return L("Copy s_sound.afs and commentary.ps2 to PES6Recomp/assets/comm.", "Copia s_sound.afs y commentary.ps2 en PES6Recomp/assets/comm.");
        return L("The PS2 PES6 commentator. Only Spanish for now.", "El comentarista del PES6 de PS2. De momento solo en español.");
    case ROW_CONV:    return L("Convert PC faces/balls and PES 2019-2021 faces to native assets.", "Convierte caras/balones de PC y caras PES 2019-2021 a assets nativos.");
    case ROW_MODELS:  return L("P6M 3D model viewer, converter and checker.", "Visor, conversión y validación de modelos 3D P6M.");
    case ROW_BOOTS:   return L("Import GDB/boots PNGs into assets/boots.p6pak.", "Importa los PNG de GDB/boots a assets/boots.p6pak.");
    case ROW_ONLINE:  return L("Rooms and matches with other players.", "Salas y partidos con otros jugadores.");
    case ROW_VOL:     return L("Everything the game plays, up to full scale.", "Todo lo que suena en el juego, hasta el máximo.");
    case ROW_VOLMUS:  return L("The menus' music.", "La música de los menús.");
    case ROW_VOLAMB:  return L("The stadium's background crowd.", "El público de fondo del estadio.");
    case ROW_OUTPUT:  return L("Stereo, or the same sound on both speakers.", "Estéreo, o el mismo sonido en los dos parlantes.");
    case ROW_LATENCY: return L("Low answers sooner; raise it if the sound crackles.", "Baja responde antes; súbela si el sonido se entrecorta.");
    default:          return "";
    }
}

static void row_set(pes6_launcher *l, int kind, int choice) {
    pes6_settings *s = l->s;
    switch (kind) {
    case ROW_VERSION:  l->ver = choice; break;
    case ROW_RENDER:   s->gpu = choice == 0; break;
    case ROW_HAND:     s->hand = choice; break;
    case ROW_SCREEN:   s->screen = choice; break;
    case ROW_RATE:     s->rate = choice; break;
    case ROW_OUTPUT:   s->mono = choice; break;
    case ROW_LATENCY:  s->latency = choice; break;
    case ROW_RES:      s->res = choice; break;
    case ROW_PAD:      s->pad = choice == 0; break;
    case ROW_CHANNEL:  s->channel = CHANNEL_STABLE + choice; break;
    case ROW_COMMENTARY: if (commentary_files(l)) s->commentary = choice; break;
    default: break;
    }
}

static void row_step(pes6_launcher *l, int kind, int d) {
    if (kind == ROW_VERSION && !league_switch(l)) { l->ver = (l->ver + l->n + d) % l->n; return; }
    if (kind == ROW_VOL || kind == ROW_VOLMUS || kind == ROW_VOLAMB) {       /* steps of 10, no wrap */
        int *v = volume_of(l->s, kind);
        const int max = 100, next = *v + 10 * d;    /* the output never over full scale (11/12/2026) */
        *v = next < 0 ? 0 : next > max ? max : next;
        return;
    }
    const char *names[8];
    int current = 0;
    const int n = row_choices(l, kind, names, &current);
    if (n > 0) row_set(l, kind, (current + n + d) % n);
}

void pes6_launcher_init(pes6_launcher *l, const pes6_version *v, int n, int ver, pes6_settings *s, int android) {
    memset(l, 0, sizeof *l);
    l->v = v;
    l->n = n;
    l->ver = ver >= 0 && ver < n ? ver : 0;
    l->s = s;
    l->android = android;
    l->hub_sel = 0;                               /* the hub, first category in focus */
    l->conv_eye_color = 1;                        /* iris marron (01_brown) */
    l->held = ~0u;                                /* whatever is down now must be let go first */
}

void pes6_launcher_set_root(pes6_launcher *l, const char *root) {
    snprintf(l->io_root, sizeof l->io_root, "%s", root && *root ? root : ".");
    if (!getenv("PES6_IO_ROOT")) setenv("PES6_IO_ROOT", l->io_root, 1);
    char mods[800];
    snprintf(mods, sizeof mods, "%s/mods", l->io_root);
    struct stat st;
    const int has_mods = stat(mods, &st) == 0 && S_ISDIR(st.st_mode);
    if (!l->conv_in[0]) snprintf(l->conv_in, sizeof l->conv_in, "%s", has_mods ? mods : l->io_root);
    if (!l->conv_out[0]) snprintf(l->conv_out, sizeof l->conv_out, "%s", has_mods ? mods : l->io_root);
}

void pes6_launcher_set_pad(pes6_launcher *l, const char *name) {
    snprintf(l->pad_name, sizeof l->pad_name, "%s", name ? name : "");
}

void pes6_launcher_set_iso(pes6_launcher *l, const char *value, const char *help, int ready) {
    l->iso = value;
    l->iso_help = help;
    l->iso_ready = ready;
}

int pes6_launcher_scale_for(int win_w, int win_h) {
    CW = W; CH = H;
    if (win_w > 0 && win_h > 0) {                  /* the canvas takes the window's shape */
        if (win_w * H > win_h * W) CW = (H * win_w / win_h) & ~1;
        else CH = (W * win_h / win_w) & ~1;
        CW = CW < W ? W : CW > PES6_LAUNCHER_MAX_W ? PES6_LAUNCHER_MAX_W : CW;
        CH = CH < H ? H : CH > PES6_LAUNCHER_MAX_H ? PES6_LAUNCHER_MAX_H : CH;
    }
    int h = win_w * CH / CW;                       /* the letterboxed picture's height */
    if (h > win_h) h = win_h;
    const int k = (h + CH - 1) / CH;
    return k < 1 ? 1 : k > PES6_LAUNCHER_MAX_SCALE ? PES6_LAUNCHER_MAX_SCALE : k;
}

void pes6_launcher_image_size(int scale, int *w, int *h) {
    *w = CW * scale;
    *h = CH * scale;
}

/* A chevron (< or >) of half-height r at (cx, cy), as two antialiased strokes. */
static void chevron(uint32_t *px, float cx, float cy, float r, int right, uint32_t c, float alpha) {
    for (float t = 0; t <= 1.0f; t += 0.05f) {
        const float dx = (right ? -1.0f : 1.0f) * r * 0.6f * (1 - t);
        disc(px, cx + dx, cy - r * (1 - t), 0.9f, 0, c, alpha);
        disc(px, cx + dx, cy + r * (1 - t), 0.9f, 0, c, alpha);
    }
}

/* ---- the Controls page -------------------------------------------------------- */

/* The schemes' names and what they do. Action names are the game's own, from its Command List
 * (docs/36). "# " starts a heading, "\n" a line; the rest wraps to the box. */
static const char *scheme_name(int i) {
    switch (i) {
    case CTRL_CLASSIC:  return L("Classic", "Clásico");
    case CTRL_DPAD:     return L("D-pad", "Cruceta");
    case CTRL_PRO:      return "Pro";
    case CTRL_PRO_KEYS: return L("Pro shortcuts", "Pro atajos");
    case CTRL_FLOW:     return "Flow";
    default:            return "";
    }
}

#define ES_BUTTONS \
    "# Con balón\n" \
    "\x01 Tiro   \x04 Pase corto\n\x03 Pase largo   \x02 Pase al hueco\n" \
    "L + \x01 Vaselina\nL + \x02 Pase al hueco por alto\n" \
    "# Sin balón\n" \
    "\x04 Marcar   \x01 Apoyo de un compañero\n\x03 Barrida   \x02 Salida del arquero\n" \
    "L Cambiar de jugador\n\x03 + \x02 Anular la carrera automática\n"
#define EN_BUTTONS \
    "# With the ball\n" \
    "\x01 Shoot   \x04 Short Pass\n\x03 Long Pass   \x02 Through Pass\n" \
    "L + \x01 Chip shot\nL + \x02 Through pass in the air\n" \
    "# Without the ball\n" \
    "\x04 Pressure 1   \x01 Pressure 2\n\x03 Sliding tackle   \x02 Rush forward\n" \
    "L Cursor change\n\x03 + \x02 Super cancel\n"
#define ES_ZONE \
    "# Movimiento\n" \
    "Palanca flotante: conducir el balón. Hacia el borde empiezas a correr: el teléfono vibra y la " \
    "perilla se pone naranja. Al volver hacia el centro dejas de correr. Con Correr al borde " \
    "apagado la palanca no corre: corres con R.\n"
#define EN_ZONE \
    "# Movement\n" \
    "Floating stick: Dribbling. Towards the rim you enter the Dash zone: the phone vibrates and the " \
    "knob turns orange. Back towards the centre you stop running. With Edge sprint off the stick " \
    "does not run: run with R.\n"
#define ES_SWIPE \
    "# Deslizar\n" \
    "Desliza mientras pulsas el botón:\n" \
    "\x05 sobre \x01 Vaselina\n\x05 sobre \x02 Pase al hueco por alto\n" \
    "\x06 sobre \x01 o \x02 añade R\n"
#define EN_SWIPE \
    "# Swipes\n" \
    "Swipe while you press the button:\n" \
    "\x05 on \x01 Chip shot\n\x05 on \x02 Through pass in the air\n" \
    "\x06 on \x01 or \x02 adds R\n"

/* The schemes' texts, [language][scheme]. Action names are the game's own, from its Command List
 * (docs/36), in English in both. "# " starts a heading, "\n" a line; the rest wraps to the box. */
static const char *const SCHEME_TEXT[PES6_LANG_COUNT][CTRL_COUNT] = {
    [PES6_LANG_EN] = {
        [CTRL_CLASSIC] = "# Movement\n"
                         "Floating stick: Dribbling; at the rim, Dash. There is also a small d-pad at the top, for "
                         "those who prefer it.\n" EN_BUTTONS,
        [CTRL_DPAD] = "# Movement\n"
                      "Fixed d-pad: Dribbling. Hold R to Dash.\n" EN_BUTTONS,
        [CTRL_PRO] = EN_ZONE EN_SWIPE EN_BUTTONS,
        [CTRL_PRO_KEYS] = EN_ZONE
                          "# Shortcuts\n"
                          "Four small buttons, no swiping:\n"
                          "L+\x01 Chip shot\nL+\x02 Through pass in the air\nR+\x01 and R+\x02\n" EN_BUTTONS,
        [CTRL_FLOW] = "The buttons stay in place: what they do changes with the play, and each one shows a picture of its action. "
                      "The colour tells the play: amber in attack, coral in defence.\n"
                      "# How to read them\n"
                      "The notches on the rim are the swipes you can make. An empty disc does nothing in that play.\n"
                      "# Left thumb\n"
                      "Centre of the stick, with the ball: Low-speed dribbling\nMiddle zone: Dribbling\n"
                      "Coloured rim: Dash, with vibration. With Edge sprint off, the Dash button, bottom right\n"
                      "1 tap: Quick stop\n2 taps: Stop ball, Quick stop and turn, Jump\n"
                      "Tap and drag: Turn around without touching the ball\n"
                      "# Attack\n"
                      "\x01 Shoot\n\x05 Chip shot   \x06 Controlled shot\n\x07 Kick dummy   \x08 Chip shot 2\n"
                      "\x04 Short Pass\n\x05 1-2 pass   \x06 Pass and follow\n"
                      "\x03 Long Pass\n\x05 Early cross   \x06 Cross along the ground\n\x07 Cross near side   \x08 Kick dummy\n"
                      "\x02 Through Pass\n\x05 Through pass in the air\n"
                      "Skill: Step over\n\x05 Marseille Roulette   \x06 Lift ball\n\x08 Step over 2\n"
                      "Tap out; while running, Kick far\n"
                      "# Receiving\n"
                      "The same four buttons, on the first touch and with no wait. The top two become Cursor change "
                      "and Super cancel.\n"
                      "# Defence\n"
                      "\x04 Pressure 1   \x01 Pressure 2\n\x03 Sliding tackle   \x02 Rush forward\n"
                      "Cursor change and Super cancel\n"
                      "# Set pieces\n"
                      "Each button shows its action. While kicking, the top two are Adjust left and Adjust right.\n"
                      "# Tactics\n"
                      "Hold Select: the stick picks a Strategy, and the top two are Defence-strong and Attack-strong.\n",
    },
    [PES6_LANG_ES] = {
        [CTRL_CLASSIC] = "# Movimiento\n"
                         "Palanca flotante: conducir el balón; en el borde, correr. También hay una cruceta pequeña "
                         "arriba, para quien la prefiera.\n" ES_BUTTONS,
        [CTRL_DPAD] = "# Movimiento\n"
                      "Cruceta fija: conducir el balón. Mantén R para correr.\n" ES_BUTTONS,
        [CTRL_PRO] = ES_ZONE ES_SWIPE ES_BUTTONS,
        [CTRL_PRO_KEYS] = ES_ZONE
                          "# Atajos\n"
                          "Cuatro botones pequeños, sin deslizar:\n"
                          "L+\x01 Vaselina\nL+\x02 Pase al hueco por alto\nR+\x01 y R+\x02\n" ES_BUTTONS,
        [CTRL_FLOW] = "Los botones no se mueven: cambia lo que hacen según la jugada, y cada uno muestra un dibujo de su "
                      "acción. El color indica la jugada: ámbar en ataque, coral en defensa.\n"
                      "# Cómo leerlos\n"
                      "Las muescas del borde son los deslizamientos posibles. Un disco vacío no tiene función en esa jugada.\n"
                      "# Pulgar izquierdo\n"
                      "Centro de la palanca, con balón: conducción lenta\nZona media: conducción normal\n"
                      "Borde de color: correr, con vibración. Con Correr al borde apagado, el botón de correr, abajo a la derecha\n"
                      "1 toque: frenar\n2 toques: pisar el balón, frenar y girar, saltar\n"
                      "Toque y arrastrar: girar sin tocar el balón\n"
                      "# Ataque\n"
                      "\x01 Tiro\n\x05 Vaselina   \x06 Tiro colocado\n\x07 Amague de tiro   \x08 Vaselina 2\n"
                      "\x04 Pase corto\n\x05 Pared   \x06 Pasar y acompañar\n"
                      "\x03 Pase largo\n\x05 Centro anticipado   \x06 Centro raso\n\x07 Centro al primer palo   \x08 Amague de tiro\n"
                      "\x02 Pase al hueco\n\x05 Pase al hueco por alto\n"
                      "REGATE: bicicleta\n\x05 Ruleta   \x06 Levantar el balón\n\x08 Bicicleta 2\n"
                      "TOQUE LARGO; en carrera, AUTOPASE\n"
                      "# Recepción\n"
                      "Los mismos cuatro botones, al primer toque y sin espera. Los dos de arriba pasan a CAMBIO y "
                      "ANULAR.\n"
                      "# Defensa\n"
                      "\x04 Marcar   \x01 Apoyo de un compañero\n\x03 Barrida   \x02 Salida del arquero\n"
                      "CAMBIO de jugador y ANULAR\n"
                      "# Balón parado\n"
                      "Cada botón muestra su acción. Al cobrar, los dos de arriba dan efecto a la izquierda y a la derecha.\n"
                      "# Táctica\n"
                      "Mantén Select: la palanca elige la estrategia, y los dos de arriba son DEFENDER y ATACAR.\n",
    },
};

/* The chosen scheme's text, wrapped once to the box. */
#define DESC_MAX 110
static struct { char s[96]; int head; } g_desc[DESC_MAX];
static int g_ndesc, g_desc_for = -1;

static void desc_line(const char *s, size_t n, int head) {
    if (g_ndesc >= DESC_MAX) return;
    if (n >= sizeof g_desc[0].s) n = sizeof g_desc[0].s - 1;
    memcpy(g_desc[g_ndesc].s, s, n);
    g_desc[g_ndesc].s[n] = 0;
    g_desc[g_ndesc++].head = head;
}

static void desc_wrap(int scheme) {
    if (g_desc_for == scheme) return;
    g_desc_for = scheme;
    g_ndesc = 0;
    const float width = PV_W - 2 * TEXT_PAD - BAR_W - 3;
    for (const char *p = SCHEME_TEXT[pes6_lang][scheme]; *p; ) {
        const char *end = strchr(p, '\n');
        if (!end) end = p + strlen(p);
        const int head = p[0] == '#' && p[1] == ' ';
        if (head) {
            if (g_ndesc) desc_line("", 0, 0);        /* a blank line above a heading */
            p += 2;
        }
        while (p < end) {                            /* the longest run of words that fits */
            const char *cut = end;
            char t[96];
            for (;;) {
                const size_t n = (size_t)(cut - p);
                if (n < sizeof t) {
                    memcpy(t, p, n);
                    t[n] = 0;
                    if (text_width(t, head ? &SUB : &BODY) <= width) break;
                }
                const char *q = cut - 1;
                while (q > p && *q != ' ') q--;
                if (q == p) break;                   /* one word wider than the box */
                cut = q;
            }
            desc_line(p, (size_t)(cut - p), head);
            p = cut;
            while (p < end && *p == ' ') p++;
        }
        p = *end ? end + 1 : end;
    }
}

static float scroll_max(const pes6_launcher *l) {
    if (l->page == 5) return about_scroll_max();
    desc_wrap(l->s->controls);
    const float m = (float)g_ndesc * TEXT_LINE + 2 * TEXT_PAD - TEXT_H;
    return m > 0 ? m : 0;
}

void pes6_launcher_scroll(pes6_launcher *l, float d) {
    if (l->page == 2) {                          /* Patches: a row of travel moves the list one row */
        l->pdrag += d;
        while (l->pdrag >= 28 && l->pfirst + 4 < l->n) { l->pfirst++; l->pdrag -= 28; }
        while (l->pdrag <= -28 && l->pfirst > 0) { l->pfirst--; l->pdrag += 28; }
        if (l->pdrag >= 28 || l->pdrag <= -28) l->pdrag = 0;
        return;
    }
    if (l->page == 7) {                          /* lista de carpetas: arrastre proporcional */
        const int max = g_fb_n > FB_ROWS ? g_fb_n - FB_ROWS : 0;
        if (g_fb_n <= 0) { l->fb_drag = 0; return; }
        l->fb_drag += d;
        while (l->fb_drag >= FB_DY && l->fb_first < max) { l->fb_first++; l->fb_drag -= FB_DY; }
        while (l->fb_drag <= -FB_DY && l->fb_first > 0) { l->fb_first--; l->fb_drag += FB_DY; }
        if (l->fb_first <= 0 && l->fb_drag < 0) l->fb_drag = 0;
        if (l->fb_first >= max && l->fb_drag > 0) l->fb_drag = 0;
        if (l->fb_first < 0) l->fb_first = 0;
        if (l->fb_first > max) l->fb_first = max;
        if (l->fb_sel < l->fb_first) l->fb_sel = l->fb_first;
        if (l->fb_sel >= l->fb_first + FB_ROWS) l->fb_sel = l->fb_first + FB_ROWS - 1;
        if (l->fb_sel >= g_fb_n) l->fb_sel = g_fb_n - 1;
        return;
    }
    l->scroll = clampf(l->scroll + d, 0, scroll_max(l));
}

void pes6_launcher_set_preview(pes6_launcher *l, const pes6_preview_control *c, int n) {
    if (n > PES6_PREVIEW_MAX) n = PES6_PREVIEW_MAX;
    l->npreview = n;
    if (n > 0) memcpy(l->preview, c, sizeof *c * (size_t)n);
}

/* A host that gives no controls (the desktop's tests of this page): the usual places. */
static int preview_generic(const pes6_launcher *l, pes6_preview_control *p) {
    static const pes6_preview_control BASE[] = {
        { 0.77f, 0.61f, 0.075f, PES6_PV_SQUARE },   { 0.84f, 0.78f, 0.075f, PES6_PV_CROSS },
        { 0.91f, 0.61f, 0.068f, PES6_PV_CIRCLE },   { 0.83f, 0.40f, 0.068f, PES6_PV_TRIANGLE },
        { 0.73f, 0.29f, 0.055f, PES6_PV_L },        { 0.94f, 0.28f, 0.055f, PES6_PV_R },
        { 0.485f, 0.93f, 0.03f, PES6_PV_SELECT },   { 0.56f, 0.93f, 0.03f, PES6_PV_START },
    };
    int n = (int)(sizeof BASE / sizeof BASE[0]);
    memcpy(p, BASE, sizeof BASE);
    const int c = l->s->controls;
    p[n++] = c == CTRL_DPAD ? (pes6_preview_control){ 0.20f, 0.62f, 0.12f, PES6_PV_DPAD }
                            : (pes6_preview_control){ 0.20f, 0.62f, 0.20f, PES6_PV_STICK };
    if (c == CTRL_CLASSIC) p[n++] = (pes6_preview_control){ 0.11f, 0.30f, 0.07f, PES6_PV_DPAD };
    return n;
}

static void centred(uint32_t *px, float x, float y, const char *s, const font_style *f, uint32_t c) {
    text_draw(px, x - text_width(s, f) / 2, y - f->cap / 2, s, f, c, c, 0);
}

/* The match's own touch controls, in the picture: the same distance functions as the overlay's
 * shader (runtime/android/main.c, OV_FS) -- dark glass, a light rim and the symbol in its colour. */
enum { MB_TRIANGLE = 1, MB_CIRCLE, MB_CROSS, MB_SQUARE, MB_L, MB_R, MB_SELECT, MB_START, MB_STICK, MB_KNOB,
       MB_ARROW, MB_COMBO };

static float mb_seg(float x, float y, float ax, float ay, float bx, float by) {
    const float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
    const float t = clampf((px * dx + py * dy) / (dx * dx + dy * dy), 0, 1);
    return hypotf(px - dx * t, py - dy * t);
}
static float mb_box(float x, float y, float hx, float hy) {
    const float qx = fabsf(x) - hx, qy = fabsf(y) - hy;
    return hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0);
}
static float mb_tri(float x, float y, float ax, float ay, float bx, float by, float cx, float cy) {
    return fminf(mb_seg(x, y, ax, ay, bx, by), fminf(mb_seg(x, y, bx, by, cx, cy), mb_seg(x, y, cx, cy, ax, ay)));
}
static float mb_face(int f, float x, float y) {
    if (f == MB_TRIANGLE) return mb_tri(x, y, 0, -0.50f, -0.47f, 0.33f, 0.47f, 0.33f);
    if (f == MB_CIRCLE) return fabsf(hypotf(x, y) - 0.44f);
    if (f == MB_CROSS) return fminf(mb_seg(x, y, -0.38f, -0.38f, 0.38f, 0.38f), mb_seg(x, y, -0.38f, 0.38f, 0.38f, -0.38f));
    return fabsf(mb_box(x, y, 0.38f, 0.38f));
}
static float mb_letter(int r, float x, float y) {          /* 0 L, 1 R */
    if (!r) return fminf(mb_seg(x, y, -0.17f, -0.40f, -0.17f, 0.40f), mb_seg(x, y, -0.17f, 0.40f, 0.23f, 0.40f));
    float g = mb_seg(x, y, -0.21f, -0.40f, -0.21f, 0.40f);
    g = fminf(g, fminf(mb_seg(x, y, -0.21f, -0.40f, 0.03f, -0.40f), mb_seg(x, y, -0.21f, 0, 0.03f, 0)));
    if (x >= 0.03f) g = fminf(g, fabsf(hypotf(x - 0.03f, y + 0.20f) - 0.20f));
    return fminf(g, mb_seg(x, y, 0.03f, 0, 0.24f, 0.40f));
}
static float mb_step(float a, float b, float v) {
    const float t = clampf((v - a) / (b - a), 0, 1);
    return t * t * (3 - 2 * t);
}

/* One control, (cx, cy) and half-sizes in layout units; col 0..1; asp as the shader's. */
static void match_button(uint32_t *px, float cx, float cy, float hw, float hh, int shape, const float *col, float asp,
                         float fade) {
    const float X = (cx + OX) * K, Y = (cy + OY) * K, W2 = hw * K, H2 = hh * K;
    const float aa = 1.3f / H2;
    for (int py = (int)(Y - H2 * 1.08f); py <= (int)(Y + H2 * 1.08f); py++)
        for (int qx = (int)(X - W2 * 1.08f); qx <= (int)(X + W2 * 1.08f); qx++) {
            if (qx < 0 || py < 0 || qx >= BW || py >= BH) continue;
            const float u = ((float)qx + 0.5f - X) / W2, v = ((float)py + 0.5f - Y) / H2;
            const int pill = shape == MB_SELECT || shape == MB_START;
            const float qxa = u * asp;
            const float body = pill ? mb_box(qxa, v, asp - 1, 0) - 1 : hypotf(u, v) - 1;
            const float in = 1 - mb_step(-aa, aa, body);
            const float rim = 1 - mb_step(0, aa * 1.5f, fabsf(body + 0.075f) - 0.03f);
            float g = 1e9f, w = 0.07f;
            if (shape <= MB_SQUARE) g = mb_face(shape, u, v);
            else if (shape == MB_L || shape == MB_R) { g = mb_letter(shape == MB_R, u, v); w = 0.048f; }
            else if (shape == MB_SELECT) { g = fabsf(mb_box(qxa, v, 0.55f, 0.20f)); w = 0.06f; }
            else if (shape == MB_START) { g = mb_tri(qxa, v, -0.35f, -0.40f, 0.45f, 0, -0.35f, 0.40f); w = 0.06f; }
            else if (shape == MB_COMBO) {
                const int code = (int)(asp + 0.5f);
                g = fminf(mb_face(code % 10, (u - 0.17f) / 0.60f, (v - 0.14f) / 0.60f) * 0.60f,
                          mb_letter(code / 10 - 1, (u + 0.40f) / 0.46f, (v + 0.36f) / 0.46f) * 0.46f);
                w = 0.055f;
            } else if (shape == MB_ARROW) {
                const int d = (int)(asp + 0.5f);
                const float rx = d == 1 ? v : d == 2 ? -u : d == 3 ? -v : u, ry = d == 1 ? -u : d == 2 ? -v : d == 3 ? u : v;
                g = mb_tri(rx, ry, 0, -0.42f, -0.40f, 0.22f, 0.40f, 0.22f);
            }
            float rgb[3] = { 0.04f, 0.05f, 0.07f }, a = 0.30f * in;
            if (shape == MB_STICK) a = 0.14f * in;
            else if (shape == MB_KNOB) {
                const float k = mb_step(0, 1.4f, hypotf(u + 0.25f, v + 0.30f));
                for (int j = 0; j < 3; j++) rgb[j] = col[j] * (1 - 0.55f * k);
                a = 0.62f * in;
            }
            for (int j = 0; j < 3; j++) rgb[j] += (1 - rgb[j]) * rim * 0.55f;
            a = fmaxf(a, rim * 0.55f * in);
            const float gm = (1 - mb_step(w - aa, w + aa, g)) * in;
            for (int j = 0; j < 3; j++) rgb[j] += (col[j] - rgb[j]) * gm;
            a = fmaxf(a, gm * 0.95f) * fade;
            if (a <= 0.003f) continue;
            uint32_t *dst = &px[(size_t)py * BW + qx];
            *dst = mix(*dst, RAW((int)(rgb[0] * 255), (int)(rgb[1] * 255), (int)(rgb[2] * 255)), a);
        }
}

static void preview_control(uint32_t *px, const pes6_preview_control *c, int rim, int flicks) {
    const float x = PV_X + c->x * PV_W, y = PV_Y + c->y * PV_H, r = c->r * PV_H;
    static const float PINK[3] = { 0.95f, 0.56f, 0.86f }, BLUE[3] = { 0.48f, 0.66f, 1.00f },
                       RED[3] = { 0.98f, 0.40f, 0.40f }, GREEN[3] = { 0.30f, 0.86f, 0.66f },
                       WHITE[3] = { 1, 1, 1 }, PALE[3] = { 0.92f, 0.92f, 0.92f }, KNOB[3] = { 0.88f, 0.90f, 0.94f };
    switch (c->kind) {
    case PES6_PV_SQUARE: case PES6_PV_TRIANGLE: {
        const int sq = c->kind == PES6_PV_SQUARE;
        match_button(px, x, y, r, r, sq ? MB_SQUARE : MB_TRIANGLE, sq ? PINK : GREEN, 1, 1);
        if (flicks) {                                    /* the swipes: L above, R below */
            const float h = r * 0.30f;
            match_button(px, x, y - r - h * 1.2f, h, h, MB_L, WHITE, 1, 0.45f);
            match_button(px, x, y + r + h * 1.2f, h, h, MB_R, WHITE, 1, 0.45f);
        }
        break;
    }
    case PES6_PV_CROSS:  match_button(px, x, y, r, r, MB_CROSS, BLUE, 1, 1); break;
    case PES6_PV_CIRCLE: match_button(px, x, y, r, r, MB_CIRCLE, RED, 1, 1); break;
    case PES6_PV_L:      match_button(px, x, y, r, r, MB_L, WHITE, 1, 1); break;
    case PES6_PV_R:      match_button(px, x, y, r, r, MB_R, WHITE, 1, 1); break;
    case PES6_PV_L_SQUARE:   match_button(px, x, y, r, r, MB_COMBO, PINK, 14, 1); break;
    case PES6_PV_R_SQUARE:   match_button(px, x, y, r, r, MB_COMBO, PINK, 24, 1); break;
    case PES6_PV_L_TRIANGLE: match_button(px, x, y, r, r, MB_COMBO, GREEN, 11, 1); break;
    case PES6_PV_R_TRIANGLE: match_button(px, x, y, r, r, MB_COMBO, GREEN, 21, 1); break;
    case PES6_PV_UP: case PES6_PV_RIGHT: case PES6_PV_DOWN: case PES6_PV_LEFT:
        match_button(px, x, y, r, r, MB_ARROW, PALE, (float)(c->kind - PES6_PV_UP), 1);
        break;
    case PES6_PV_DPAD: {                                 /* the stand-in picture: arm = 1.25 r */
        const float a = r * 1.25f, b = r * 0.82f;
        static const float DX[4] = { 0, 1, 0, -1 }, DY[4] = { -1, 0, 1, 0 };
        for (int d = 0; d < 4; d++) match_button(px, x + DX[d] * a, y + DY[d] * a, b, b, MB_ARROW, PALE, (float)d, 1);
        break;
    }
    case PES6_PV_SELECT: case PES6_PV_START:
        match_button(px, x, y, r * (6.0f / 2.6f), r, c->kind == PES6_PV_SELECT ? MB_SELECT : MB_START, PALE, 6.0f / 2.6f, 1);
        break;
    case PES6_PV_STICK:
        match_button(px, x, y, r, r, MB_STICK, WHITE, 1, 1);
        if (rim)                                         /* the Dash zone's dashed ring */
            for (int i = 0; i < 28; i += 2) {
                const float a = (float)i * 6.2831853f / 28;
                disc(px, x + cosf(a) * r * 0.80f, y + sinf(a) * r * 0.80f, 0.6f, 0, RAW(255, 255, 255), 0.55f);
            }
        match_button(px, x, y, r * 0.36f, r * 0.36f, MB_KNOB, KNOB, 1, 1);
        break;
    default: break;
    }
}

/* FLOW's controls in the picture, drawn as the match draws them (docs/37 §9), in the attack's amber. */
#define FLOW_AMBER RGB(242, 184, 74)

static void stroke(uint32_t *px, float x0, float y0, float x1, float y1, float w, uint32_t c, float alpha) {
    const int n = (int)(fmaxf(fabsf(x1 - x0), fabsf(y1 - y0)) * 2) + 1;
    for (int i = 0; i <= n; i++)
        disc(px, x0 + (x1 - x0) * (float)i / (float)n, y0 + (y1 - y0) * (float)i / (float)n, w, 0, c, alpha);
}

static void flow_label(uint32_t *px, float x, float y, float room, const char *a, const char *b) {
    font_style f = TINY;
    f.cap = 3.3f;
    const float wide = fmaxf(text_width(a, &f), b ? text_width(b, &f) : 0);
    if (wide > room) f.cap *= room / wide;
    const uint32_t ink = RGB(247, 249, 255);
    centred(px, x, b ? y - f.cap * 0.68f : y, a, &f, ink);
    if (b) centred(px, x, y + f.cap * 0.68f, b, &f, ink);
}

static void flow_icon(uint32_t *px, float cx, float cy, float half, int icon) {      /* as ov_icon */
    const float X = (cx + OX) * K, Y = (cy + OY) * K, H2 = half * K;
    for (int py = (int)(Y - H2); py <= (int)(Y + H2); py++)
        for (int qx = (int)(X - H2); qx <= (int)(X + H2); qx++) {
            if (qx < 0 || py < 0 || qx >= BW || py >= BH) continue;
            const float d = pes6_icon_dist(icon, ((float)qx + 0.5f - X) / H2 * 1.15f, ((float)py + 0.5f - Y) / H2 * 1.15f);
            const float a = clampf(0.5f - d * H2 / 1.15f, 0, 1);
            if (a > 0) px[(size_t)py * BW + qx] = mix(px[(size_t)py * BW + qx], RAW(247, 249, 255), a);
        }
}

static void flow_control(uint32_t *px, const pes6_preview_control *c, int rim, int icons) {
    const float x = PV_X + c->x * PV_W, y = PV_Y + c->y * PV_H, r = c->r * PV_H;
    const uint32_t glass = RGB(16, 34, 34), ink = RGB(238, 244, 236);
    if (c->kind == PES6_PV_STICK) {
        disc(px, x, y, r, 0, glass, 0.40f);
        if (rim) disc(px, x, y, r, r * 0.80f, FLOW_AMBER, 0.30f);   /* the Dash zone */
        disc(px, x, y, r, r - 0.6f, FLOW_AMBER, 0.95f);
        disc(px, x, y, r * 0.80f + 0.25f, r * 0.80f - 0.25f, ink, 0.55f);
        disc(px, x, y, r * 0.42f + 0.25f, r * 0.42f - 0.25f, ink, 0.40f);
        for (int i = 0; i < 8; i++) {
            const float a = (float)i * 0.7853982f, dx = cosf(a), dy = sinf(a);
            stroke(px, x + dx * r * 0.86f, y + dy * r * 0.86f, x + dx * r * 0.95f, y + dy * r * 0.95f, 0.35f, ink, 0.8f);
        }
        const float kx = x + r * 0.55f, ky = y - r * 0.24f, kr = r * 0.40f;   /* the knob, under way */
        disc(px, kx, ky, kr, 0, glass, 0.85f);
        disc(px, kx, ky, kr, kr - 0.7f, FLOW_AMBER, 0.95f);
        return;
    }
    if (c->kind == PES6_PV_DASH) {                    /* the Dash button, with the edge's sprint off */
        disc(px, x, y, r, 0, glass, 0.86f);
        disc(px, x, y, r * 0.925f + 0.5f, r * 0.925f - 0.5f, FLOW_AMBER, 1);
        if (icons) flow_icon(px, x, y, r * 0.70f, FI_RUN);
        else flow_label(px, x, y, r * 1.36f, L("Dash", "Correr"), NULL);
        return;
    }
    if (c->kind > PES6_PV_R) { preview_control(px, c, 0, 0); return; }
    /* slots: the labels and the notches of the attack: up, down, left, right */
    static const struct { const char *a, *b, *es_a, *es_b; int notch; } SLOT[6] = {
        { "Shoot", NULL, "Tiro", NULL, 15 }, { "Short", "Pass", "Pase", "corto", 3 }, { "Long", "Pass", "Pase", "largo", 15 },
        { "Through", "Pass", "Al", "hueco", 1 }, { "Skill", NULL, "Regate", NULL, 11 }, { "Tap", "out", "Toque", "largo", 0 },
    };
    static const int ICON[6] = { FI_SHOOT, FI_PASS, FI_CROSS, FI_THROUGH, FI_SKILL, FI_PUSH };
    const int es = pes6_lang == PES6_LANG_ES;
    disc(px, x, y, r, 0, glass, 0.86f);
    disc(px, x, y, r * 0.925f + 0.5f, r * 0.925f - 0.5f, FLOW_AMBER, 1);
    static const float DX[4] = { 0, 0, -1, 1 }, DY[4] = { -1, 1, 0, 0 };
    for (int i = 0; i < 4; i++)
        if (SLOT[c->kind].notch >> i & 1)
            stroke(px, x + DX[i] * r * 0.74f, y + DY[i] * r * 0.74f, x + DX[i] * r * 0.88f, y + DY[i] * r * 0.88f, 0.4f, FLOW_AMBER, 1);
    if (icons) flow_icon(px, x, y, r * 0.70f, ICON[c->kind]);
    else flow_label(px, x, y, r * 1.36f, es ? SLOT[c->kind].es_a : SLOT[c->kind].a, es ? SLOT[c->kind].es_b : SLOT[c->kind].b);
}

static void preview_draw(const pes6_launcher *l, uint32_t *px) {
    rrect2(px, PV_X, PV_Y, PV_W, PV_H, 5, 0, RAW(38, 84, 40), RAW(24, 58, 28), 1);            /* the pitch */
    fill(px, PV_X + PV_W / 2, PV_Y + 1, 1, PV_H - 2, RAW(78, 122, 78));
    disc(px, PV_X + PV_W / 2.0f, PV_Y + PV_H / 2.0f, 22, 21.3f, RAW(255, 255, 255), 0.22f);
    rrect(px, PV_X, PV_Y, PV_W, PV_H, 5, 0.8f, RAW(210, 180, 35), 0.8f);
    if (!l->s->pad) return;                            /* hidden pad: the pitch, nothing over it */
    pes6_preview_control generic[PES6_PREVIEW_MAX];
    const pes6_preview_control *c = l->npreview ? l->preview : generic;
    const int n = l->npreview ? l->npreview : preview_generic(l, generic);
    for (int i = 0; i < n; i++) {
        if (l->s->controls == CTRL_FLOW) flow_control(px, &c[i], l->s->rim_run, 1);
        else preview_control(px, &c[i], l->s->rim_run, l->s->controls == CTRL_PRO);
    }
}

/* The whole description, drawn once off screen on the box's colour, so that scrolling only copies
 * rows: text is the menu's dearest drawing, and a phone redraws all of this every frame. */
#define TEXT_BG RAW(6, 6, 6)
static uint32_t *g_text_px;
static int g_text_rows, g_text_scheme = -1, g_text_k;

static void description_render(int scheme) {
    if (g_text_scheme == scheme && g_text_k == STAMP && g_text_px) return;
    desc_wrap(scheme);
    const int rows = (int)(((float)g_ndesc * TEXT_LINE + 2 * TEXT_PAD) * (float)K);
    free(g_text_px);
    g_text_px = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)BW * (size_t)rows);
    if (!g_text_px) { g_text_scheme = -1; return; }
    g_text_scheme = scheme;
    g_text_k = STAMP;
    g_text_rows = rows;
    for (size_t i = 0; i < (size_t)BW * (size_t)rows; i++) g_text_px[i] = TEXT_BG;
    g_canvas_h = rows;
    const float ox = OX, oy = OY;
    at(0, 0);
    for (int i = 0; i < g_ndesc; i++) {
        const uint32_t c = g_desc[i].head ? GOLD_TXT : CREAM;
        text_draw(g_text_px, PV_X + TEXT_PAD, TEXT_PAD + (float)i * TEXT_LINE, g_desc[i].s,
                  g_desc[i].head ? &SUB : &BODY, c, c, 0);
    }
    g_canvas_h = 0;
    at(ox, oy);
}

static void description_draw(const pes6_launcher *l, uint32_t *px) {
    at(1.5f * EX, EY);
    description_render(l->s->controls);
    if (!g_text_px) return;
    const float max = scroll_max(l);
    const int x0 = (PV_X + 2) * K, w = (PV_W - 4) * K, y0 = (TEXT_Y + 2) * K, y1 = (TEXT_Y + TEXT_H - 2) * K;
    const int offset = 2 * K + (int)(l->scroll * (float)K);
    for (int y = y0; y < y1; y++) {
        const int src = y - y0 + offset;
        uint32_t *dst = px + (size_t)(y + (int)(OY * K)) * BW + x0 + (int)(OX * K);
        if (src < g_text_rows) memcpy(dst, g_text_px + (size_t)src * BW + x0, sizeof(uint32_t) * (size_t)w);
        else for (int x = 0; x < w; x++) dst[x] = TEXT_BG;
    }
    if (max > 0) {                                /* the bar: the box's share of the whole text */
        const float track = TEXT_H - 12, knob = track * TEXT_H / (TEXT_H + max);
        const float kx = PV_X + PV_W - BAR_W - 3, ky = TEXT_Y + 6 + (track - knob) * l->scroll / max;
        rrect(px, kx, TEXT_Y + 6, BAR_W, track, 1.5f, 0, RAW(80, 68, 18), 0.7f);
        rrect(px, kx, ky, BAR_W, knob, 1.5f, 0, GOLD_TXT, 0.95f);
    }
}

static void controls_static(const pes6_launcher *l, uint32_t *px);

/* Everything but the text changes only with the choice, so it is drawn once per change. */
typedef struct { int scheme, edit, run, run_focus, n; pes6_preview_control c[PES6_PREVIEW_MAX]; } page_key;

static void controls_draw(const pes6_launcher *l, uint32_t *px) {
    static uint32_t *page;
    static int page_k;
    static page_key was;
    page_key now;
    memset(&now, 0, sizeof now);
    now.scheme = l->s->controls + 1;                 /* never 0, what `was` starts as */
    now.edit = l->ctl_sel == CTRL_COUNT;
    now.run = l->s->rim_run;
    now.run_focus = l->ctl_sel == SEL_RUN;
    now.n = l->npreview;
    memcpy(now.c, l->preview, sizeof now.c);
    if (page_k != STAMP) {
        free(page);
        page = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        page_k = page ? STAMP : 0;
        was.scheme = 0;
    }
    if (page && !memcmp(&was, &now, sizeof was)) {
        memcpy(px, page, sizeof(uint32_t) * (size_t)BW * (size_t)BH);
    } else {
        controls_static(l, px);
        if (page) memcpy(page, px, sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        was = now;
    }
    description_draw(l, px);
}

static void controls_pick(pes6_launcher *l, int scheme);

/* The stick's edge sprints, or R does (and FLOW gets a Dash button): a switch under the schemes.
 * The d-pad scheme has no stick, so there it is greyed out. */
static void page_switch(uint32_t *px, float y, const char *label, int on, int usable, int focus) {
    const float a = usable ? 1.0f : 0.4f;
    gold_bar(px, HUB_X, y, LIST_W, RUN_H, focus);
    const uint32_t ink = focus ? GOLD_INK : usable ? GOLD_TXT : RAW(120, 108, 45);
    text_draw(px, HUB_X + 10, y + (RUN_H - LABEL.cap) / 2, label, &LABEL, ink, ink, 0);
    const float pw = 22, ph = 11, pxl = HUB_X + LIST_W - pw - 8, py = y + (RUN_H - ph) / 2;
    rrect(px, pxl, py, pw, ph, ph / 2, 0, on ? GOLD_HI : RAW(40, 38, 28), a);
    rrect(px, pxl, py, pw, ph, ph / 2, 0.7f, focus ? GOLD_INK : GOLD_LO, a);
    disc(px, on ? pxl + pw - ph / 2 : pxl + ph / 2, py + ph / 2, ph / 2 - 1.5f, 0, on ? GOLD_INK : CREAM, a);
}

static void run_toggle(pes6_launcher *l) {
    if (l->s->controls != CTRL_DPAD) l->s->rim_run = !l->s->rim_run;
}

/* Up and down through the schemes, the two switches and EDITAR. */
static void controls_step(pes6_launcher *l, int d) {
    int order[N_SCHEMES + 4], n = 0, at = 0;
    for (int i = 0; i < N_SCHEMES; i++) order[n++] = SCHEMES[i];
    order[n++] = SEL_RUN;
    order[n++] = CTRL_COUNT;
    for (int i = 0; i < n; i++) if (order[i] == l->ctl_sel) at = i;
    at = (at + d + n) % n;
    if (order[at] < CTRL_COUNT) controls_pick(l, order[at]);
    else l->ctl_sel = order[at];
}

static void controls_static(const pes6_launcher *l, uint32_t *px) {
    header(px, L("Controls", "Controles"));
    at(0.5f * EX, EY);
    for (int i = 0; i < N_SCHEMES; i++) {
        const float y = LIST_Y + i * LIST_DY;
        const int on = SCHEMES[i] == l->s->controls;           /* the chosen scheme is the lit one */
        gold_bar(px, HUB_X, y, LIST_W, LIST_H, on);
        const uint32_t c = on ? GOLD_INK : GOLD_TXT;
        text_draw(px, HUB_X + 10, y + (LIST_H - LABEL.cap) / 2, scheme_name(SCHEMES[i]), &LABEL, c, c, 0);
    }
    const int stick = l->s->controls != CTRL_DPAD, flow = l->s->controls == CTRL_FLOW;
    page_switch(px, RUN_Y, L("Edge sprint", "Correr al borde"), l->s->rim_run && stick, stick, l->ctl_sel == SEL_RUN);
    const int ef = l->ctl_sel == CTRL_COUNT;
    gold_bar(px, HUB_X, EDIT_Y, LIST_W, EDIT_H, ef);
    const char *edit = L("Edit buttons", "Editar botones");
    const uint32_t ec = ef ? GOLD_INK : GOLD_TXT;
    text_draw(px, HUB_X + (LIST_W - text_width(edit, &LABEL)) / 2, EDIT_Y + (EDIT_H - LABEL.cap) / 2, edit, &LABEL, ec, ec, 0);
    at(1.5f * EX, EY);
    preview_draw(l, px);
    rrect(px, PV_X, TEXT_Y, PV_W, TEXT_H, 5, 0, TEXT_BG, 1);
    rrect(px, PV_X, TEXT_Y, PV_W, TEXT_H, 5, 0.8f, RAW(210, 180, 35), 0.8f);
    hints(px, L("\x05\x06 Select", "\x05\x06 Seleccionar"), L("L R Scroll", "L R Leer más"), L("\x03 Back", "\x03 Atrás"));
}

static void controls_pick(pes6_launcher *l, int scheme) {
    l->ctl_sel = scheme;
    if (scheme >= CTRL_COUNT || scheme == l->s->controls) return;
    pes6_settings_set_controls(l->s, scheme);
    l->scroll = 0;
}

static int inside(float x, float y, float rx, float ry, float rw, float rh, float slack) {
    return x >= rx - slack && x < rx + rw + slack && y >= ry - slack && y < ry + rh + slack;
}

static int controls_update(pes6_launcher *l, uint32_t buttons, uint32_t pressed, int tap, float x, float y) {
    if (tap) {
        if (y < 60 && x < HUB_X + 150) { l->page = 0; return -1; }                      /* the title: back */
        y -= EY;
        x -= 0.5f * EX;                                  /* the left column */
        if (inside(x, y, HUB_X, EDIT_Y, LIST_W, EDIT_H, 4)) { l->ctl_sel = CTRL_COUNT; return PES6_LAUNCHER_EDIT_CONTROLS; }
        if (inside(x, y, HUB_X, RUN_Y, LIST_W, RUN_H, 1)) { l->ctl_sel = SEL_RUN; run_toggle(l); }
        for (int i = 0; i < N_SCHEMES; i++)
            if (inside(x, y, HUB_X, LIST_Y + i * LIST_DY, LIST_W, LIST_DY, 0)) controls_pick(l, SCHEMES[i]);
    }
    if (pressed & BTN_CIRCLE) { l->page = 0; return -1; }
    if (pressed & BTN_UP)   controls_step(l, -1);
    if (pressed & BTN_DOWN) controls_step(l, 1);
    if (l->ctl_sel == SEL_RUN && (pressed & BTN_CROSS)) run_toggle(l);
    if (l->ctl_sel == CTRL_COUNT && (pressed & BTN_CROSS)) return PES6_LAUNCHER_EDIT_CONTROLS;
    /* L and R scroll the text: a line per press, then steadily while held. */
    const float d = ((pressed & BTN_R) ? TEXT_LINE : 0) - ((pressed & BTN_L) ? TEXT_LINE : 0) +
                    ((buttons & ~pressed & BTN_R) ? 2.5f : 0) - ((buttons & ~pressed & BTN_L) ? 2.5f : 0);
    if (d != 0) pes6_launcher_scroll(l, d);
    return -1;
}

/* ---- the Patches page (docs/38 §6) --------------------------------------------------------- */

#define P_LIST_Y  56
#define P_ROW_H   28
#define P_ROWS    4           /* rows seen at once; the list follows the focus and the finger */
#define P_MSG_Y   204
#define P_BTN_W   104
#define P_BTN_H   28
#define P_IMPORT_X (HUB_X + 428 - P_BTN_W)
#define P_DELETE_X (P_IMPORT_X - P_BTN_W - 8)
#define P_W       (428 + EX)

static pes6_patch g_pinfo[PES6_PATCH_MAX];
static int g_npinfo;

static void patches_follow(pes6_launcher *l);

static void patches_read(pes6_launcher *l) {
    g_npinfo = l->mods ? pes6_patch_list(l->mods, g_pinfo, PES6_PATCH_MAX) : 0;
}

static const pes6_patch *patch_info(const char *id) {
    for (int i = 0; i < g_npinfo; i++)
        if (!strcmp(g_pinfo[i].id, id)) return &g_pinfo[i];
    return NULL;
}

/* The versions again (after an import or a delete), keeping the chosen one by its id. */
static void patches_reload(pes6_launcher *l, const char *want) {
    char keep[64];
    snprintf(keep, sizeof keep, "%s", want && *want ? want : l->v[l->ver].id);
    patches_read(l);
    if (!l->vbuf) return;
    l->n = pes6_versions_list(l->mods, l->vbuf, l->vcap);
    l->v = l->vbuf;
    const int i = pes6_version_find(l->v, l->n, keep);
    l->ver = i >= 0 ? i : 0;
    if (l->psel >= l->n) l->psel = l->n - 1;
}

void pes6_launcher_set_patches(pes6_launcher *l, const char *mods, pes6_version *vbuf, int cap,
                               int can_import) {
    l->mods = mods;
    l->vbuf = vbuf;
    l->vcap = cap;
    l->can_import = can_import;
    if (mods) pes6_patch_clean(mods);
    patches_read(l);
}

void pes6_launcher_patches_done(pes6_launcher *l, const char *msg, const char *id) {
    if (msg) snprintf(l->pmsg, sizeof l->pmsg, "%s", msg);
    patches_reload(l, id);
    if (id && *id) l->psel = l->ver;
    patches_follow(l);
    l->pconfirm = 0;
}

static void patches_open(pes6_launcher *l) {
    l->page = 2;
    l->psel = l->ver;
    l->pconfirm = 0;
    l->pmsg[0] = 0;
    l->pfirst = 0;
    l->pdrag = 0;
    patches_read(l);
    patches_follow(l);
}

/* The first visible row: the focus stays in view. */
static int patches_first(const pes6_launcher *l) {
    const int last = l->n > P_ROWS ? l->n - P_ROWS : 0;
    return l->pfirst < 0 ? 0 : l->pfirst > last ? last : l->pfirst;
}

static void patches_follow(pes6_launcher *l) {                 /* the focus stays in view */
    const int focus = l->psel < l->n ? l->psel : l->n - 1;
    l->pfirst = patches_first(l);
    if (focus < l->pfirst) l->pfirst = focus;
    if (focus >= l->pfirst + P_ROWS) l->pfirst = focus - P_ROWS + 1;
}

/* Up to two lines of `s` from (x, y), wrapped at word ends to `room`. */
static void wrap2(uint32_t *px, float x, float y, float room, const char *s, uint32_t c) {
    char line[200];
    const char *p = s;
    for (int row = 0; row < 2 && *p; row++) {
        size_t best = 0, n = 0;
        while (p[n] && n + 1 < sizeof line) {
            n++;
            if (p[n] && p[n] != ' ') continue;
            memcpy(line, p, n);
            line[n] = 0;
            if (text_width(line, &HELP) > room && best) break;
            best = n;
        }
        if (!best) best = n;
        memcpy(line, p, best);
        line[best] = 0;
        if (row == 1 && p[best]) snprintf(line + (best > 3 ? best - 3 : 0), 4, "...");
        text_draw(px, x, y + row * 11.0f, line, &HELP, c, c, 0);
        p += best;
        while (*p == ' ') p++;
    }
}

static void size_text(int64_t bytes, char *out, size_t cap) {
    if (bytes >= 1000ll << 20) snprintf(out, cap, "%.1f GB", (double)bytes / (1024.0 * 1048576.0));
    else if (bytes >= 1 << 20) snprintf(out, cap, "%d MB", (int)((bytes + (1 << 19)) >> 20));
    else snprintf(out, cap, "%d KB", (int)((bytes + 1023) >> 10));
}

static void patches_paint(const pes6_launcher *l, uint32_t *px);
static void page_button(uint32_t *px, float x, float y, float w, float h, const char *label, int focus, int on);

/* Drawn again only when something on it changed (the text is costly at the screen's resolution). */
static void patches_draw(const pes6_launcher *l, uint32_t *px) {
    static uint32_t *page;
    static int page_k;
    static char was[640];
    char now[640];
    snprintf(now, sizeof now, "%d|%d|%d|%d|%d|%d|%d|%s|%s|%s|%s", K, patches_first(l), l->psel, l->ver, l->pconfirm, l->n, g_npinfo,
             l->busy ? l->busy : "", l->pmsg, l->v[l->n - 1].id, l->v[l->ver].id);
    if (page_k != STAMP) {
        free(page);
        page = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        page_k = page ? STAMP : 0;
        was[0] = 0;
    }
    if (page && !strcmp(was, now)) {
        memcpy(px, page, sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        return;
    }
    g_moving = 0;
    patches_paint(l, px);
    if (page) { memcpy(page, px, sizeof(uint32_t) * (size_t)BW * (size_t)BH); snprintf(was, sizeof was, "%s", g_moving ? "" : now); }
}

static void patches_paint(const pes6_launcher *l, uint32_t *px) {
    header(px, L("Patches", "Parches"));
    const int deletable = l->psel < l->n && strcmp(l->v[l->psel].id, "original");
    at(2 * EX, 0);
    page_button(px, P_DELETE_X, 10, P_BTN_W, P_BTN_H, L("Delete", "Borrar"), 0, deletable);
    page_button(px, P_IMPORT_X, 10, P_BTN_W, P_BTN_H, l->busy ? l->busy : L("Import", "Importar"), 0, 1);

    at(0.5f * EX, EY);
    const int first = patches_first(l);
    for (int r = 0; r < P_ROWS && first + r < l->n; r++) {
        const int i = first + r;
        const float y = P_LIST_Y + r * P_ROW_H, my = y + P_ROW_H / 2.0f;
        const int focus = i == l->psel, on = i == l->ver;
        gold_bar(px, HUB_X, y + 1, P_W, P_ROW_H - 3, focus);
        const uint32_t ink = focus ? GOLD_INK : GOLD_TXT;
        disc(px, HUB_X + 12, my, 4.5f, on ? 0 : 3.4f, ink, 1);
        text_marquee(px, HUB_X + 24, my - LABEL.cap / 2, P_W - 24 - 160, l->v[i].title, &LABEL, ink);
        char detail[160];
        const pes6_patch *p = patch_info(l->v[i].id);
        if (!strcmp(l->v[i].id, "original")) {
            snprintf(detail, sizeof detail, "%s", L("factory game", "juego de fábrica"));
        } else if (p) {
            char size[24];
            size_text(p->bytes, size, sizeof size);
            snprintf(detail, sizeof detail, "%s%s%s%s%s", p->author, p->author[0] ? "  " : "", p->version,
                     p->version[0] ? "  " : "", size);
        } else {
            detail[0] = 0;
        }
        if (l->pconfirm == i + 1) snprintf(detail, sizeof detail, "%s", L("Delete? Press again", "¿Borrar? Pulsa otra vez"));
        const uint32_t dc = focus ? GOLD_INK : l->pconfirm == i + 1 ? RAW(255, 170, 150) : CREAM;
        text_draw(px, HUB_X + P_W - 10 - text_width(detail, &HELP), my - HELP.cap / 2, detail, &HELP, dc, dc, 0);
    }
    if (l->n > P_ROWS) {                              /* where the list is */
        const float h = P_ROWS * P_ROW_H, bar = h * P_ROWS / l->n;
        rrect(px, HUB_X + P_W + 4, P_LIST_Y + (h - bar) * first / (l->n - P_ROWS), 3, bar, 1.5f, 0, GOLD_TXT, 0.8f);
    }

    if (l->pmsg[0]) wrap2(px, HUB_X + 4, P_MSG_Y, P_W - 8, l->pmsg, CREAM);

    const pes6_patch *p = l->psel < l->n ? patch_info(l->v[l->psel].id) : NULL;
    const char *text = p && p->desc[0] ? p->desc
                     : l->psel < l->n && !strcmp(l->v[l->psel].id, "original") ? L("PES6 as it came on the disc.", "El PES6 tal como viene en el disco.")
                     : L("Choose the version to play.", "Elige la versión que vas a jugar.");
    char one[96];                                     /* the bar holds one line */
    snprintf(one, sizeof one, "%s", text);
    if (strlen(text) >= sizeof one) strcpy(one + sizeof one - 4, "...");
    info_bar(px, one);
    hints(px, L("\x04 Use", "\x04 Usar"), L("\x02 Import   \x01 Delete", "\x02 Importar   \x01 Borrar"), L("\x03 Back", "\x03 Atrás"));
}

static int patches_delete(pes6_launcher *l) {
    if (l->psel >= l->n || !strcmp(l->v[l->psel].id, "original") || !l->mods) return -1;
    if (l->pconfirm != l->psel + 1) { l->pconfirm = l->psel + 1; return -1; }
    char id[64], title[96];
    snprintf(id, sizeof id, "%s", l->v[l->psel].id);
    snprintf(title, sizeof title, "%s", l->v[l->psel].title);
    const int rc = pes6_patch_delete(l->mods, id);
    snprintf(l->pmsg, sizeof l->pmsg, rc == 0 ? L("Deleted: %s. Its saves are kept.", "Borrado: %s. Sus guardados se conservan.")
                                              : L("%s could not be deleted.", "No se pudo borrar %s."), title);
    l->pconfirm = 0;
    patches_reload(l, l->v[l->ver].id);
    if (l->psel >= l->n) l->psel = l->n - 1;          /* the row above the one deleted */
    return -1;
}

static int patches_import(pes6_launcher *l) {
    l->pconfirm = 0;
    if (l->busy) return -1;
    if (!l->can_import) {
        snprintf(l->pmsg, sizeof l->pmsg, "%s", L("On a computer: tools/pes6patch import (docs/38).", "En el computador: pes6patch import (docs/38)."));
        return -1;
    }
    l->pmsg[0] = 0;
    return PES6_LAUNCHER_IMPORT;
}

static int patches_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    if (tap) {
        const int was = l->pconfirm;
        if (y < 56 && x < HUB_X + 170) { l->page = 0; return -1; }          /* the title: back */
        if (inside(x - 2 * EX, y, P_IMPORT_X, 10, P_BTN_W, P_BTN_H, 4)) return patches_import(l);
        if (inside(x - 2 * EX, y, P_DELETE_X, 10, P_BTN_W, P_BTN_H, 4)) return patches_delete(l);
        y -= EY;
        const float xm = x - 0.5f * EX;
        const int first = patches_first(l);
        for (int r = 0; r < P_ROWS && first + r < l->n; r++)
            if (inside(xm, y, HUB_X, P_LIST_Y + r * P_ROW_H, P_W, P_ROW_H, 0)) {
                l->psel = l->ver = first + r;          /* a tap uses it */
                l->pmsg[0] = 0;
                if (was) l->pconfirm = 0;
            }
        return -1;
    }
    if (pressed & BTN_CIRCLE) { l->page = 0; return -1; }
    if (pressed & (BTN_UP | BTN_DOWN)) {
        l->psel = (l->psel + ((pressed & BTN_UP) ? l->n - 1 : 1)) % l->n;
        l->pconfirm = 0;
        l->pmsg[0] = 0;
        patches_follow(l);
    }
    if (pressed & BTN_TRIANGLE) return patches_import(l);
    if (pressed & BTN_SQUARE) return patches_delete(l);
    if (pressed & BTN_CROSS) {
        l->ver = l->psel;
        l->pconfirm = 0;
    }
    return -1;
}

/* ---- the Online page (docs/41) ------------------------------------------------------------ *
 * The lobby server's rooms; in a room, its members and how this phone reaches each. The match
 * itself is the game's WIRELESS mode: after Play, MATCH > WIRELESS shows the room's members. */

#define O_TOP_Y   10
#define O_STAT_Y  58
#define O_LIST_Y  70
#define O_ROW_H   28
#define O_ROWS    4
#define O_BTN_Y   186
#define O_BTN_W   104
#define O_BTN_H   28
#define O_W       (428 + EX)             /* the list, as the categories' rows */
#define O_NAME_W  160
#define O_NAME_X  (HUB_X + 428 - O_NAME_W)
static pes6_online_view g_ov;                   /* refreshed every update */

void pes6_launcher_set_online(pes6_launcher *l) { l->online = 1; }

static void online_identity(const pes6_launcher *l) {
    pes6_online_set_identity(l->s->net_name, l->s->rate == MATCH_60, l->v[l->ver].id);
}

static int online_ask(pes6_launcher *l, int want) {
    l->text_want = want;
    l->text_live[0] = 0;
    if (want == 1) snprintf(l->text_live, sizeof l->text_live, "%s", l->s->net_name);
    if (want == 1) {
        snprintf(l->text_title, sizeof l->text_title, "%s", L("Your name in the lobby", "Tu nombre en las salas"));
        snprintf(l->text_initial, sizeof l->text_initial, "%s", l->s->net_name);
    } else if (want == 2) {
        snprintf(l->text_title, sizeof l->text_title, "%s", L("Name of the new room", "Nombre de la sala nueva"));
        snprintf(l->text_initial, sizeof l->text_initial, "%s", l->s->net_name);
    } else {
        snprintf(l->text_title, sizeof l->text_title, "%s", L("The room's password", "La clave de la sala"));
        l->text_initial[0] = 0;
    }
    return PES6_LAUNCHER_TEXT;
}

void pes6_launcher_text_live(pes6_launcher *l, const char *text) {
    if (l->text_want == 1) snprintf(l->text_live, sizeof l->text_live, "%s", text);
}

void pes6_launcher_text_done(pes6_launcher *l, int ok, const char *text) {
    const int want = l->text_want;
    l->text_want = 0;
    if (!ok || !text) return;
    char t[32];
    size_t n = 0;
    for (const char *p = text; *p && n + 1 < sizeof t; p++)       /* what the server keeps of a name */
        if ((unsigned char)*p >= ' ' && *p != '|' && *p != '=') t[n++] = *p;
    t[n] = 0;
    if (want == 1 && n) {
        snprintf(l->s->net_name, sizeof l->s->net_name, "%s", t);
        if (pes6_online_active()) online_identity(l);
        else pes6_online_start(l->s->lobby, l->s->net_name, l->s->rate == MATCH_60, l->v[l->ver].id);
    } else if (want == 2 && n) {
        pes6_online_create(t, "");
    } else if (want == 3) {
        pes6_online_join(l->text_room, t);
    }
}

static int online_open(pes6_launcher *l) {
    l->page = 3;
    l->osel = 0;
    l->ofirst = 0;
    if (!l->s->net_name[0]) return online_ask(l, 1);            /* a name first */
    if (!pes6_online_active()) pes6_online_start(l->s->lobby, l->s->net_name, l->s->rate == MATCH_60, l->v[l->ver].id);
    else { online_identity(l); pes6_online_refresh(); }
    return -1;
}

/* Rows of the list: rooms outside a room, members inside one. Then the buttons. */
static int online_rows(void) { return g_ov.room_id[0] ? g_ov.nmembers : g_ov.nrooms; }
static int online_buttons(void) { return g_ov.room_id[0] ? 2 : 3; }   /* the last one is Play */
#define O_PLAY_X  (ROW_X + ROW_W - O_BTN_W)

/* Play from the Online page: the same as the first page's Play (the room is kept). */
static int online_play(pes6_launcher *l) {
    if (pes6_online_active()) online_identity(l);
    return l->iso && !l->iso_ready ? PES6_LAUNCHER_PICK_ISO : l->ver;
}

/* Play, at the right of the buttons' row: brighter than the others, as on the first page. */
/* A button of the page: the hub's bar with its label centred; `on` 0 greys it out. */
static void page_button(uint32_t *px, float x, float y, float w, float h, const char *label, int focus, int on) {
    gold_bar(px, x, y, w, h, focus);
    const uint32_t ink = focus ? GOLD_INK : on ? GOLD_TXT : RAW(120, 108, 45);
    text_draw(px, x + (w - text_width(label, &LABEL)) / 2, y + (h - LABEL.cap) / 2, label, &LABEL, ink, ink, 0);
}

static const char *member_state(const pes6_online_member *m) {
    return m->busy == 2 ? L("playing", "jugando") : m->busy == 1 ? L("in WIRELESS", "en WIRELESS") : L("in the menu", "en el menu");
}

static void online_paint(const pes6_launcher *l, uint32_t *px) {
    header(px, "Online");
    char name[64];
    snprintf(name, sizeof name, "%s", l->s->net_name[0] ? l->s->net_name : L("Your name", "Tu nombre"));
    at(2 * EX, 0);
    const int typing = l->text_want == 1;             /* the keyboard writes into this box */
    if (typing) snprintf(name, sizeof name, "%s|", l->text_live);
    page_button(px, O_NAME_X, O_TOP_Y, O_NAME_W, O_BTN_H, name, typing, 1);

    at(0.5f * EX, EY);
    /* the server */
    char st[200];
    uint32_t sc;
    if (g_ov.state == ONLINE_READY) {
        snprintf(st, sizeof st, L("Connected to the lobby (%d ms)%s%s", "Conectado a las salas (%d ms)%s%s"), g_ov.server_ping_ms,
                 g_ov.motd[0] ? "  -  " : "", g_ov.motd);
        sc = RGB(150, 230, 170);
    } else if (g_ov.state == ONLINE_CONNECTING) {
        snprintf(st, sizeof st, "%s %s", L("Connecting to", "Conectando con"), g_ov.server[0] ? g_ov.server : "...");
        sc = RGB(255, 226, 170);
    } else {
        snprintf(st, sizeof st, "%s", g_ov.error[0] ? g_ov.error : L("Not connected.", "Sin conexión."));
        sc = RGB(255, 170, 150);
    }
    disc(px, HUB_X + 4, O_STAT_Y + 3.5f, 2.5f, 0, sc, 1);
    text_draw(px, HUB_X + 12, O_STAT_Y, st, &HELP, sc, sc, 0);

    const int in_room = g_ov.room_id[0] != 0, rows_n = online_rows();
    if (in_room) {
        char head[96];
        snprintf(head, sizeof head, "%s: %s", L("Room", "Sala"), g_ov.room_name);
        text_draw(px, HUB_X + O_W - text_width(head, &HELP), O_STAT_Y, head, &HELP, GOLD_TXT, GOLD_TXT, 0);
    }
    for (int r = 0; r < O_ROWS && l->ofirst + r < rows_n; r++) {
        const int i = l->ofirst + r;
        const float y = O_LIST_Y + r * O_ROW_H, my = y + O_ROW_H / 2.0f;
        const int focus = i == l->osel;
        gold_bar(px, HUB_X, y + 1, O_W, O_ROW_H - 3, focus);
        char left[96], right[96];
        uint32_t rc = focus ? GOLD_INK : CREAM;
        if (in_room) {
            const pes6_online_member *m = &g_ov.members[i];
            /* Its menu's rate, and for the others the match against it: the lower one (docs/15 §18). */
            const int mine = l->s->rate == MATCH_60 ? 60 : 30;
            char fps[48] = "";
            if (m->you) snprintf(fps, sizeof fps, "  %d fps", mine);
            else if (m->rate == mine) snprintf(fps, sizeof fps, "  %d fps", m->rate);
            else if (m->rate) snprintf(fps, sizeof fps, L("  %d fps: match at 30", "  %d fps: partido a 30"), m->rate);
            snprintf(left, sizeof left, "%s%s%s", m->name, m->you ? L(" (you)", " (tu)") : "", fps);
            if (m->you) snprintf(right, sizeof right, "%s", member_state(m));
            else {
                char ping[24] = "";
                if (m->ping_ms >= 0 && m->route == ROUTE_DIRECT) snprintf(ping, sizeof ping, " %d ms", m->ping_ms);
                snprintf(right, sizeof right, "%s   %s%s", member_state(m),
                         m->route == ROUTE_DIRECT ? L("direct", "directo") : m->route == ROUTE_RELAY ? L("via the server", "por el servidor")
                                                                                         : L("connecting...", "conectando..."), ping);
                if (m->route == ROUTE_TRYING && !focus) rc = RGB(255, 226, 170);
            }
            disc(px, HUB_X + 12, my, 4.5f, m->you ? 0 : 3.4f, m->busy == 2 ? RGB(255, 170, 120) : RGB(150, 230, 170), 1);
        } else {
            const pes6_online_room *ro = &g_ov.rooms[i];
            snprintf(left, sizeof left, "%s", ro->name);
            snprintf(right, sizeof right, "%s%d/%d", ro->locked ? L("password  ", "con clave  ") : "", ro->members, ro->max);
            disc(px, HUB_X + 12, my, 4.5f, ro->members ? 0 : 3.4f, focus ? GOLD_INK : GOLD_TXT, 1);
        }
        const uint32_t lc = focus ? GOLD_INK : GOLD_TXT;
        text_marquee(px, HUB_X + 24, my - LABEL.cap / 2, O_W - 34 - text_width(right, &HELP) - 8, left, &LABEL, lc);
        text_draw(px, HUB_X + O_W - 10 - text_width(right, &HELP), my - HELP.cap / 2, right, &HELP, rc, rc, 0);
    }
    if (!rows_n && g_ov.state == ONLINE_READY)
        text_draw(px, HUB_X + 12, O_LIST_Y + 8, in_room ? "" : L("No rooms yet: create one.", "Aún no hay salas: crea una."), &HELP,
                  CREAM, CREAM, 0);

    const int b0 = rows_n;
    if (in_room) {
        page_button(px, HUB_X, O_BTN_Y, O_BTN_W, O_BTN_H, L("Leave room", "Salir de la sala"), l->osel == b0, 1);
    } else {
        page_button(px, HUB_X, O_BTN_Y, O_BTN_W, O_BTN_H, L("Create room", "Crear sala"), l->osel == b0, g_ov.state == ONLINE_READY);
        page_button(px, HUB_X + O_BTN_W + 8, O_BTN_Y, O_BTN_W, O_BTN_H, L("Refresh", "Recargar"), l->osel == b0 + 1, 1);
    }
    const int pf = l->osel == b0 + online_buttons() - 1;                      /* as the hub's JUGAR */
    gold_bar(px, HUB_X + O_W - O_BTN_W, O_BTN_Y - 3, O_BTN_W, O_BTN_H + 6, pf);
    const char *play = L("Play", "Jugar");
    const uint32_t ink = pf ? GOLD_INK : RAW(250, 230, 40);
    text_draw(px, HUB_X + O_W - O_BTN_W + (O_BTN_W - text_width(play, &PLAY)) / 2, O_BTN_Y + (O_BTN_H - PLAY.cap) / 2, play,
              &PLAY, ink, ink, 0);
    info_bar(px, g_ov.error[0] && g_ov.state == ONLINE_READY ? g_ov.error
                 : in_room ? L("Press Play, then MATCH > WIRELESS to challenge your room (30/60 fps play at 30).",
                               "Pulsa Jugar y entra en PARTIDO > WIRELESS para retar a tu sala (30/60 fps: a 30).")
                           : L("Join a room to play in the game's WIRELESS mode, with the same game version.",
                               "Entra en una sala para jugar en el modo WIRELESS, con la misma versión del juego."));
    hints(px, in_room ? L("\x01 Leave", "\x01 Salir") : L("\x04 Join   \x01 Create", "\x04 Entrar   \x01 Crear"),
          L("\x02 Name", "\x02 Nombre"), L("\x03 Back", "\x03 Atrás"));
}

static void online_draw(const pes6_launcher *l, uint32_t *px) {
    static uint32_t *page;
    static int page_k;
    static char was[160];
    char now[160];
    snprintf(now, sizeof now, "%d|%d|%d|%u|%s|%d|%d|%s", K, l->osel, l->ofirst, g_ov.serial, l->s->net_name, g_ov.state,
             l->text_want, l->text_live);
    if (page_k != STAMP) {
        free(page);
        page = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        page_k = page ? STAMP : 0;
        was[0] = 0;
    }
    if (page && !strcmp(was, now)) {
        memcpy(px, page, sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        return;
    }
    g_moving = 0;
    online_paint(l, px);
    if (page) { memcpy(page, px, sizeof(uint32_t) * (size_t)BW * (size_t)BH); snprintf(was, sizeof was, "%s", g_moving ? "" : now); }
}

static int online_act(pes6_launcher *l, int i) {
    const int rows_n = online_rows();
    if (i == rows_n + online_buttons() - 1) return online_play(l);
    if (g_ov.room_id[0]) {
        if (i == rows_n) pes6_online_leave();
        return -1;
    }
    if (i < rows_n) {
        const pes6_online_room *r = &g_ov.rooms[i];
        if (r->locked) { snprintf(l->text_room, sizeof l->text_room, "%s", r->id); return online_ask(l, 3); }
        pes6_online_join(r->id, "");
    } else if (i == rows_n && g_ov.state == ONLINE_READY) {
        return online_ask(l, 2);
    } else if (i == rows_n + 1) {
        pes6_online_refresh();
    }
    return -1;
}

static int online_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    pes6_online_get(&g_ov);
    const int rows_n = online_rows(), total = rows_n + online_buttons();
    if (l->osel >= total) l->osel = total - 1;
    if (l->osel < 0) l->osel = 0;
    if (tap) {
        if (y < 60 && x < HUB_X + 150) { l->page = 0; return -1; }                      /* the title: back */
        if (inside(x - 2 * EX, y, O_NAME_X, O_TOP_Y, O_NAME_W, O_BTN_H, 6)) return online_ask(l, 1);
        y -= EY;
        x -= 0.5f * EX;                                  /* the list and its buttons */
        if (inside(x, y, HUB_X + O_W - O_BTN_W, O_BTN_Y, O_BTN_W, O_BTN_H, 4)) return online_play(l);
        if (inside(x, y, HUB_X, O_BTN_Y, O_BTN_W, O_BTN_H, 4)) { l->osel = rows_n; return online_act(l, rows_n); }
        if (!g_ov.room_id[0] && inside(x, y, HUB_X + O_BTN_W + 8, O_BTN_Y, O_BTN_W, O_BTN_H, 4)) {
            l->osel = rows_n + 1;
            return online_act(l, rows_n + 1);
        }
        for (int r = 0; r < O_ROWS && l->ofirst + r < rows_n; r++)
            if (inside(x, y, HUB_X, O_LIST_Y + r * O_ROW_H, O_W, O_ROW_H, 0)) {
                l->osel = l->ofirst + r;
                return online_act(l, l->osel);
            }
        return -1;
    }
    if (pressed & BTN_CIRCLE) { l->page = 0; return -1; }
    if (pressed & BTN_TRIANGLE) return online_ask(l, 1);
    if (pressed & BTN_START) return online_play(l);
    if (pressed & BTN_SQUARE) return online_act(l, rows_n);        /* create, or leave */
    if (pressed & BTN_UP) l->osel = (l->osel + total - 1) % total;
    if (pressed & BTN_DOWN) l->osel = (l->osel + 1) % total;
    if (l->osel < rows_n) {                                          /* the focus stays in view */
        if (l->osel < l->ofirst) l->ofirst = l->osel;
        if (l->osel >= l->ofirst + O_ROWS) l->ofirst = l->osel - O_ROWS + 1;
    }
    if (l->ofirst > (rows_n > O_ROWS ? rows_n - O_ROWS : 0)) l->ofirst = rows_n > O_ROWS ? rows_n - O_ROWS : 0;
    if (pressed & BTN_CROSS) return online_act(l, l->osel);
    return -1;
}

/* ---- the hub: seven categories, an info bar and the pad's hints ------------------------------------- */

#define HUB_W     206
#define HUB_Y0    58         /* under the page title, accents and tails included */
#define CAT_DY    26         /* a category's rows: six of them end above the info bar */
#define HUB_DY    22
#define HUB_H     20
#define INFO_Y    218
#define INFO_H    24
#define HUB_PLAY_W 150
#define HUB_PLAY_H 30
#define HUB_PLAY_X 300
#define HUB_PLAY_Y 172
#define HUB_ONL_Y  132                      /* Online: the button above Play */
#define HUB_N(l)   (CAT_N + 1 + ((l)->online ? 1 : 0))   /* the categories, Play and (if there is one) Online */
#define HUB_UPD    (CAT_N + 2)              /* Actualizar (Android): the entry under the categories */
#define HUB_ABT    (CAT_N + 3)              /* Acerca de: under Update */
#ifndef PES6_APP_VERSION
#define PES6_APP_VERSION "1.0.0"
#endif
/* The About page's lines: (English, Spanish). A line starting with "!" is a heading. */
static const char *const ABOUT[][2] = {
    { "Static recompilation of PES 6 (PSP) for Android: the game's code is translated to C and compiled for ARM64. It is not an emulator.",
      "Recompilación estática de PES 6 (PSP) para Android: el código del juego se traduce a C y se compila para ARM64. No es un emulador." },
    { "Author: Yotakon", "Autor: Yotakon" },
    { "Based on the original project by Havenii (PES6ANDROIDPORT).", "Basado en el proyecto original de Havenii (PES6ANDROIDPORT)." },
    { "!Thanks", "!Agradecimientos" },
    { "- Havenii, for opening the way.", "- Havenii, por abrir el camino." },
    { "- PECH, for the Chilean league data.", "- PECH, por los datos de la liga chilena." },
    { "- sp00nznet, for psprecomp, the recompiler this port grew from.", "- sp00nznet, por psprecomp, el recompilador del que parte este port." },
    { "- John-K, for pspdecrypt.", "- John-K, por pspdecrypt." },
    { "- The PPSSPP team, for being the reference every frame is checked against.", "- Al equipo de PPSSPP, por ser la referencia con la que se comprueba cada fotograma." },
    { "- Everyone who plays it and reports what is wrong.", "- A quienes lo juegan y cuentan lo que falla." },
    { "!License", "!Licencia" },
    { "GPL-3.0. No game data is included: you bring your own ISO.", "GPL-3.0. No incluye datos del juego: cada uno pone su ISO." },
};
#define ABOUT_N ((int)(sizeof ABOUT / sizeof ABOUT[0]))
#define ABT_X   HUB_X
#define ABT_Y   74
#define ABT_W   428
#define ABT_H   134
#define ABT_LINE 14.0f
#define ABT_PAD  6

static void controls_open(pes6_launcher *l);

static const char *cat_name(int c) {
    switch (c) {
    case CAT_GFX:  return L("Graphics", "Gráficos");
    case CAT_CTL:  return L("Controls", "Controles");
    case CAT_AUD:  return L("Audio", "Audio");
    default:       return L("Data", "Datos");
    }
}
static const char *cat_info(int c) {
    switch (c) {
    case CAT_GFX:  return L("Resolution, quality and screen fit.", "Resolución, calidad y ajuste de pantalla.");
    case CAT_CTL:  return L("Touch layouts, hand and button editor.", "Esquemas táctiles, mano y editor de botones.");
    case CAT_AUD:  return L("Volume, stereo or mono, latency and commentary.", "Volumen, estéreo o mono, latencia y comentarios.");
    default:       return L("Game version, ISO and update channel.", "Versión del juego, ISO y canal de actualización.");
    }
}

/* A filled icon (128x128 coverage mask, launcher_icons.h) tinted, `sz` units square. */
static void icon_blit(uint32_t *px, const unsigned char *a, float x, float y, float sz, uint32_t col) {
    const int x0 = (int)((x + OX) * K), y0 = (int)((y + OY) * K), n = (int)(sz * K);
    for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
        if (x0 + i < 0 || y0 + j < 0 || x0 + i >= BW || y0 + j >= BH) continue;
        int sum = 0;
        for (int v = 0; v < 2; v++) for (int u = 0; u < 2; u++)
            sum += a[(int)((j + 0.25f + 0.5f * v) * 128 / n) * 128 + (int)((i + 0.25f + 0.5f * u) * 128 / n)];
        const float al = sum / 1020.0f;
        uint32_t *d = &px[(y0 + j) * BW + x0 + i];
        const int r = (int)((col & 255) * al + (*d & 255) * (1 - al)), g = (int)(((col >> 8) & 255) * al + ((*d >> 8) & 255) * (1 - al)),
                  b = (int)(((col >> 16) & 255) * al + ((*d >> 16) & 255) * (1 - al));
        *d = RAW(r, g, b);
    }
}
static const unsigned char *cat_icon(int c) {
    return c == CAT_GFX ? IC_GFX : c == CAT_CTL ? IC_CTL : c == CAT_AUD ? IC_AUD : IC_DATA;
}

static void gold_bar(uint32_t *px, float x, float y, float w, float h, int focus) {
    if (focus) {
        rrect(px, x - 2, y - 2, w + 4, h + 4, 6, 0, RAW(250, 225, 40), 0.28f);
        rrect2(px, x, y, w, h, 4, 0, GOLD_HI, GOLD_LO, 1);
        rrect(px, x, y, w, h, 4, 0.7f, RAW(255, 245, 150), 0.9f);
    } else {
        rrect2(px, x, y, w, h, 4, 0, RAW(8, 8, 8), RAW(0, 0, 0), 0.78f);
        rrect(px, x, y, w, h, 4, 0.6f, RAW(190, 160, 30), 0.55f);
    }
}

static void info_bar(uint32_t *px, const char *text) {
    at(0, 2 * EY);
    rrect2(px, HUB_X, INFO_Y, 428 + 2 * EX, INFO_H, 5, 0, RAW(10, 10, 10), RAW(0, 0, 0), 0.92f);
    rrect(px, HUB_X, INFO_Y, 428 + 2 * EX, INFO_H, 5, 0.8f, RAW(210, 180, 35), 0.8f);
    disc(px, HUB_X + 14, INFO_Y + INFO_H / 2, 5.5f, 4.4f, RAW(240, 215, 45), 1);
    rrect(px, HUB_X + 13.4f, INFO_Y + INFO_H / 2 - 0.5f, 1.2f, 3.6f, 0.4f, 0, RAW(240, 215, 45), 1);
    disc(px, HUB_X + 14, INFO_Y + INFO_H / 2 - 2.6f, 0.7f, 0, RAW(240, 215, 45), 1);
    text_marquee(px, HUB_X + 28, INFO_Y + (INFO_H - HELP.cap) / 2, 428 + 2 * EX - 36, text, &HELP, RAW(250, 240, 190));
}

static void hints(uint32_t *px, const char *a, const char *b, const char *c) {
    static const font_style H8 = { 7, 0.82f, 0.0f, 0.44f, 0.2f, 0 };
    const char *t[3] = { a, b, NULL };                    /* the third, Back, is a button to touch */
    float total = 0;
    for (int i = 0; i < 3; i++) if (t[i]) total += text_width(t[i], &H8) + 22;
    float x = HUB_X + 428 - total + 22 - (c ? BACK_BTN_W + 14 : 0);
    at(2 * EX, 2 * EY);
    for (int i = 0; i < 3; i++) {
        if (!t[i]) continue;
        text_draw(px, x, 252, t[i], &H8, RAW(240, 215, 50), RAW(240, 215, 50), 0);
        x += text_width(t[i], &H8) + 22;
    }
    if (c) {
        gold_bar(px, BACK_BTN_X, BACK_BTN_Y, BACK_BTN_W, BACK_BTN_H, 0);
        text_draw(px, BACK_BTN_X + (BACK_BTN_W - text_width(c, &VALUE)) / 2, BACK_BTN_Y + (BACK_BTN_H - VALUE.cap) / 2, c,
                  &VALUE, GOLD_TXT, GOLD_TXT, 0);
    }
}

/* The PES 6 logo (ui_logo.h, premultiplied RGBA), `h` layout units tall with its top-left at (x, y). */
static void logo_draw(uint32_t *px, float x, float y, float h) {
    const float sc = h * K / UI_LOGO_H;                         /* output pixels per logo pixel */
    const int x0 = (int)((x + OX) * K), y0 = (int)((y + OY) * K), w = (int)(UI_LOGO_W * sc), hh = (int)(UI_LOGO_H * sc);
    for (int py = 0; py < hh; py++) {
        if (y0 + py < 0 || y0 + py >= BH) continue;
        for (int qx = 0; qx < w; qx++) {
            if (x0 + qx < 0 || x0 + qx >= BW) continue;
            const float fx = clampf(((float)qx + 0.5f) / sc - 0.5f, 0, UI_LOGO_W - 1.001f);
            const float fy = clampf(((float)py + 0.5f) / sc - 0.5f, 0, UI_LOGO_H - 1.001f);
            const int ix = (int)fx, iy = (int)fy;
            const float ux = fx - (float)ix, uy = fy - (float)iy;
            float c[4] = { 0, 0, 0, 0 };
            for (int k = 0; k < 4; k++) {
                const int sx = ix + (k & 1), sy = iy + (k >> 1);
                const float wgt = ((k & 1) ? ux : 1 - ux) * ((k >> 1) ? uy : 1 - uy);
                const unsigned char *q = &UI_LOGO[(sy * UI_LOGO_W + sx) * 4];
                for (int j = 0; j < 4; j++) c[j] += (float)q[j] * wgt;
            }
            if (c[3] < 0.5f) continue;
            uint32_t *d = &px[(y0 + py) * BW + x0 + qx];
            const float ia = 1 - c[3] / 255;                      /* premultiplied: out = src + dst * (1 - a) */
            const int r = (int)(c[0] + (float)(*d & 255) * ia), g = (int)(c[1] + (float)((*d >> 8) & 255) * ia),
                      bl = (int)(c[2] + (float)((*d >> 16) & 255) * ia);
            *d = RAW(r > 255 ? 255 : r, g > 255 ? 255 : g, bl > 255 ? 255 : bl);
        }
    }
}

static void header(uint32_t *px, const char *title) {
    at(0, 0);
    rrect2(px, HUB_X - 4, 4, 112, 30, 6, 0, RAW(236, 214, 160), RAW(150, 118, 60), 0.30f);   /* the logo's black needs a light plate */
    logo_draw(px, HUB_X, 6, 26);
    static const font_style PAGE = { 12, 0.86f, 0.0f, 0.40f, 0.2f, 0 };
    text_draw(px, HUB_X, 38, title, &PAGE, RAW(255, 248, 232), RAW(236, 222, 190), 0);
}

/* ---- the hub: a grid of tiles against the left edge, Update on the right --------------------- */

/* The tile of an entry (hub_sel) in units from the top left of the centred 272-high area; 0 if absent. */
static int hub_tile(const pes6_launcher *l, int e, float *x, float *y, float *w) {
    *w = 72; *x = 24; *y = 87;
    if (e == CAT_N) { *y = 44; *w = 150; return 1; }
    if (e == CAT_N + 1) return l->online;
    if (e == CAT_GFX) { *x = 102; return 1; }
    if (e == CAT_CTL) { *y = 130; return 1; }
    if (e == CAT_AUD) { *x = 102; *y = 130; return 1; }
    if (e == CAT_SYS) { *y = 173; return 1; }
    if (e == HUB_ABT) { *x = 102; *y = 173; return 1; }
    if (e == HUB_UPD) { *x = 318 + 2 * EX; *y = 173; *w = 138; return l->android; }
    return 0;
}

static void hub_draw(const pes6_launcher *l, uint32_t *px) {
    header(px, "");
    at(0, EY);
    for (int e = 0; e <= HUB_ABT; e++) {
        float x, y, w;
        if (e == HUB_UPD || !hub_tile(l, e, &x, &y, &w)) continue;
        const int focus = l->hub_sel == e;
        const uint32_t ink = focus ? GOLD_INK : RAW(240, 215, 50);
        const unsigned char *ic = e == CAT_N ? IC_PLAY : e == CAT_N + 1 ? IC_ONLINE : e == HUB_ABT ? IC_ABT : cat_icon(e);
        const char *name = e == CAT_N ? L("Play", "Jugar") : e == CAT_N + 1 ? "Online" : e == HUB_ABT ? L("About", "Acerca de") : cat_name(e);
        gold_bar(px, x, y, w, 40, focus);
        if (e == CAT_N) {
            const float all = 26 + text_width(name, &PLAY), x0 = x + (w - all) / 2;
            icon_blit(px, ic, x0, y + 10, 20, ink);
            text_draw(px, x0 + 26, y + (40 - PLAY.cap) / 2, name, &PLAY, ink, ink, 0);
        } else {
            icon_blit(px, ic, x + w / 2 - 9, y + 4, 18, ink);
            const float tw = fminf(text_width(name, &LABEL), w - 6);
            text_marquee(px, x + (w - tw) / 2, y + 25, tw, name, &LABEL, ink);
        }
    }
    float x, y, w;
    if (hub_tile(l, HUB_UPD, &x, &y, &w)) {            /* gold, with a still glow, when there is one */
        const int up = l->upd, focus = l->hub_sel == HUB_UPD;
        if (up) for (int i = 6; i >= 1; i--) rrect(px, x - i, y - i, w + 2 * i, 40 + 2 * i, 5 + i, 0, RAW(250, 215, 40), 0.07f);
        gold_bar(px, x, y, w, 40, up);
        if (focus) rrect(px, x - 3, y - 3, w + 6, 46, 7, 1.4f, RAW(255, 250, 200), 1);
        const uint32_t ink = up ? GOLD_INK : focus ? GOLD_TXT : RAW(170, 156, 80);
        icon_blit(px, IC_UPD, x + 9, y + 9, 22, ink);
        const char *a = up ? L("Update", "Actualización") : L("Check for", "Buscar");
        const char *b = up ? L("available", "disponible") : L("updates", "actualización");
        text_draw(px, x + 37, y + 10, a, &LABEL, ink, ink, 0);
        text_draw(px, x + 37, y + 24, b, &HELP, ink, ink, 0);
    }
    const int s = l->hub_sel;
    info_bar(px, s < CAT_N ? cat_info(s) : s == HUB_UPD ? (l->upd ? L("There is a newer version. Press to download it.", "Hay una versión nueva. Púlsalo para descargarla.") : L("Look for a newer version of the app and download it.", "Busca una versión nueva de la app y la descarga.")) : s == HUB_ABT ? L("The project, its author and those it stands on.", "El proyecto, su autor y aquellos sobre los que se apoya.") : s == CAT_N + 1 ? L("Rooms and matches with other players.", "Salas y partidos con otros jugadores.") : L("Start the game.", "Iniciar el juego."));
    hints(px, L("\x05\x06\x07\x08 Select", "\x05\x06\x07\x08 Seleccionar"), L("\x04 Confirm", "\x04 Confirmar"), NULL);
}

/* A category is a window over the hub. */
#define WIN_X     52
#define WIN_Y     18
#define WIN_W     376
#define WIN_H     236
#define WIN_ROW0  54
#define WIN_CTL_X 222                    /* where a row's control starts */
#define WIN_R     (WIN_X + WIN_W - 12)   /* and ends */
#define WIN_BAR_W 140
#define WIN_BACK_X 190
#define WIN_BACK_Y 231
#define WIN_BACK_W 100
#define WIN_BACK_H 18

static int is_level(int kind) { return kind == ROW_VOL || kind == ROW_VOLMUS || kind == ROW_VOLAMB; }

/* The dimmed hub behind a category's window is painted once: it only follows the hub's own state. */
static void cat_under(const pes6_launcher *l, uint32_t *px) {
    static uint32_t *page;
    static int page_k, was[5];
    const int now[5] = { pes6_lang, l->hub_sel, l->upd, l->online, l->android };
    if (page_k != STAMP) {
        free(page);
        page = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        page_k = page ? STAMP : 0;
        was[0] = -1;
    }
    if (page && !memcmp(was, now, sizeof was)) {
        memcpy(px, page, sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        return;
    }
    hub_draw(l, px);
    at(0, 0);
    rrect(px, 0, 0, CW, CH, 0, 0, RAW(0, 0, 0), 0.74f);
    g_moving = 0;                                   /* nothing slides behind the window */
    if (page) { memcpy(page, px, sizeof(uint32_t) * (size_t)BW * (size_t)BH); memcpy(was, now, sizeof was); }
}

static void cat_draw(const pes6_launcher *l, uint32_t *px) {
    cat_under(l, px);
    at(EX, EY);
    rrect2(px, WIN_X, WIN_Y, WIN_W, WIN_H, 10, 0, RAW(26, 25, 22), RAW(12, 12, 11), 0.98f);
    rrect(px, WIN_X, WIN_Y, WIN_W, WIN_H, 10, 0.8f, RAW(210, 180, 35), 0.8f);
    icon_blit(px, cat_icon(l->cat - 1), WIN_X + 16, WIN_Y + 8, 18, GOLD_TXT);
    text_draw(px, WIN_X + 40, WIN_Y + 12, cat_name(l->cat - 1), &PLAY, RAW(255, 248, 232), RAW(236, 222, 190), 0);
    rrect(px, WIN_X + 16, WIN_Y + 31, WIN_W - 32, 1.2f, 0, 0, RAW(240, 215, 45), 1);
    int kind[ROW_KINDS];
    const int nrows = rows(l, kind);
    if (!nrows)
        text_draw(px, WIN_X + 16, WIN_ROW0 + 8, L("Nothing to change here on this device.", "Aquí no hay nada que cambiar en este dispositivo."),
                  &LABEL, GOLD_TXT, GOLD_TXT, 0);
    for (int i = 0; i < nrows; i++) {
        const float y = WIN_ROW0 + i * CAT_DY, cy = y + 12;
        const int focus = i == l->sel;
        if (focus) {
            rrect(px, WIN_X + 8, y, WIN_W - 16, CAT_DY - 2, 4, 0, RAW(240, 215, 45), 0.14f);
            rrect(px, WIN_X + 8, y, WIN_W - 16, CAT_DY - 2, 4, 0.7f, RAW(240, 215, 45), 0.7f);
        }
        text_marquee(px, WIN_X + 16, cy - LABEL.cap / 2, WIN_CTL_X - WIN_X - 24, row_label(l, kind[i]), &LABEL, GOLD_TXT);
        const char *names[8];
        int current = 0;
        const int n = row_choices(l, kind[i], names, &current);
        if (n <= 0) continue;
        const char *v = names[current < n ? current : 0];
        if (is_button(kind[i])) {
            const float tw = fminf(text_width(v, &VALUE), WIN_R - WIN_CTL_X);
            text_marquee(px, WIN_R - tw, cy - VALUE.cap / 2, tw, v, &VALUE, GOLD_TXT);
        } else if (is_level(kind[i])) {
            const int *pv = volume_of(l->s, kind[i]);
            const float f = (float)(*pv > 100 ? 100 : *pv) / 100.0f, by = cy - 3.5f;
            rrect(px, WIN_CTL_X, by, WIN_BAR_W, 7, 3.5f, 0, RAW(40, 38, 28), 1);
            if (f > 0.01f) rrect(px, WIN_CTL_X, by, WIN_BAR_W * f, 7, 3.5f, 0, GOLD_HI, 1);
            rrect(px, WIN_CTL_X, by, WIN_BAR_W, 7, 3.5f, 0.8f, GOLD_LO, 1);
            disc(px, WIN_CTL_X + WIN_BAR_W * f, cy, 5, 0, CREAM, 1);
            text_draw(px, WIN_R - text_width(v, &VALUE), cy - VALUE.cap / 2, v, &VALUE, GOLD_TXT, GOLD_TXT, 0);
        } else if (n <= 3) {                                /* every choice in sight */
            const float cw = (WIN_R - WIN_CTL_X - (n - 1) * 4) / (float)n;
            for (int k = 0; k < n; k++) {
                const float x = WIN_CTL_X + k * (cw + 4);
                gold_bar(px, x, y + 3, cw, 18, k == current);
                const uint32_t ink = k == current ? GOLD_INK : GOLD_TXT;
                const float tw = fminf(text_width(names[k], &VALUE), cw - 1);
                text_marquee(px, x + (cw - tw) / 2, cy - VALUE.cap / 2, tw, names[k], &VALUE, ink);
            }
        } else {
            const float box = WIN_R - WIN_CTL_X - 24, tw = fminf(text_width(v, &VALUE), box);
            text_marquee(px, WIN_CTL_X + 12 + (box - tw) / 2, cy - VALUE.cap / 2, tw, v, &VALUE, GOLD_TXT);
            chevron(px, WIN_CTL_X + 4, cy, 5, 0, GOLD_TXT, 1);
            chevron(px, WIN_R - 4, cy, 5, 1, GOLD_TXT, 1);
        }
    }
    const char *help = nrows && l->sel < nrows && row_help(l, kind[l->sel])[0] ? row_help(l, kind[l->sel]) : cat_info(l->cat - 1);
    text_marquee(px, WIN_X + 16, 217, WIN_W - 32, help, &HELP, RAW(250, 240, 190));
    gold_bar(px, WIN_BACK_X, WIN_BACK_Y, WIN_BACK_W, WIN_BACK_H, 0);
    const char *back = L("\x03 Back", "\x03 Atrás");
    text_draw(px, WIN_BACK_X + (WIN_BACK_W - text_width(back, &VALUE)) / 2, WIN_BACK_Y + (WIN_BACK_H - VALUE.cap) / 2, back,
              &VALUE, GOLD_TXT, GOLD_TXT, 0);
}

static int play_now(pes6_launcher *l) {
    if (pes6_online_active()) online_identity(l);
    return l->iso && !l->iso_ready ? PES6_LAUNCHER_PICK_ISO : l->ver;
}

/* ---- About: the project, who made it and what it stands on (scripts scroll the text) ---- */

/* The About text wrapped to its box, built on each use: lines[] and whether each is a heading. */
#define ABT_ROWS 48
static int about_lines(char lines[ABT_ROWS][128], uint8_t head[ABT_ROWS]) {
    int n = 0;
    for (int i = 0; i < ABOUT_N; i++) {
        const char *p = L(ABOUT[i][0], ABOUT[i][1]);
        const int h = p[0] == '!';
        if (h) p++;
        const font_style *st = h ? &LABEL : &BODY;
        while (*p && n < ABT_ROWS) {
            size_t best = 0, k = 0;
            while (p[k] && k + 1 < 128) {
                k++;
                if (p[k] && p[k] != ' ') continue;
                memcpy(lines[n], p, k);
                lines[n][k] = 0;
                if (text_width(lines[n], st) > ABT_W - 24 && best) break;
                best = k;
            }
            if (!best) best = k;
            memcpy(lines[n], p, best);
            lines[n][best] = 0;
            head[n++] = (uint8_t)h;
            p += best;
            while (*p == ' ') p++;
        }
    }
    return n;
}

static float about_scroll_max(void) {
    char lines[ABT_ROWS][128];
    uint8_t head[ABT_ROWS];
    const float rows = (float)(about_lines(lines, head) + 1) * ABT_LINE + 2 * ABT_PAD;   /* the version line too */
    const float m = rows - ABT_H;
    return m > 0 ? m : 0;
}

static void about_open(pes6_launcher *l) { l->page = 5; l->scroll = 0; }

static void about_draw(const pes6_launcher *l, uint32_t *px) {
    header(px, L("About", "Acerca de"));
    at(0.5f * EX, EY);
    char first[64];
    snprintf(first, sizeof first, "PES6 Recomp %s", PES6_APP_VERSION);
    rrect2(px, ABT_X, ABT_Y, ABT_W, ABT_H, 5, 0, RAW(8, 8, 8), RAW(0, 0, 0), 0.86f);
    rrect(px, ABT_X, ABT_Y, ABT_W, ABT_H, 5, 0.7f, RAW(190, 160, 30), 0.5f);
    const float off = l->scroll;
    const float base = ABT_Y + ABT_PAD;
    char lines[ABT_ROWS][128];
    uint8_t head[ABT_ROWS];
    const int n = about_lines(lines, head);
    for (int i = 0; i <= n; i++) {                       /* 0: the version */
        const float y = base + (float)i * ABT_LINE - off;
        if (y < ABT_Y + 2 || y + ABT_LINE > ABT_Y + ABT_H) continue;     /* whole lines only */
        const int h = i == 0 || head[i - 1];
        const uint32_t ink = i == 0 ? RAW(255, 240, 170) : h ? GOLD_TXT : CREAM;
        text_draw(px, ABT_X + 10, y, i == 0 ? first : lines[i - 1], h ? &LABEL : &BODY, ink, ink, 0);
    }
    const float max = about_scroll_max();
    if (max > 0) {
        const float track = ABT_H - 12, knob = track * ABT_H / (ABT_H + max);
        const float kx = ABT_X + ABT_W - 6, ky = ABT_Y + 6 + (track - knob) * l->scroll / max;
        rrect(px, kx, ABT_Y + 6, 3, track, 1.5f, 0, RAW(80, 68, 18), 0.7f);
        rrect(px, kx, ky, 3, knob, 1.5f, 0, GOLD_TXT, 0.95f);
    }
    info_bar(px, L("The project, its author and those it stands on.", "El proyecto, su autor y aquellos sobre los que se apoya."));
    hints(px, L("\x05\x06 Scroll", "\x05\x06 Desplazar"), NULL, L("\x03 Back", "\x03 Atrás"));
}

static int about_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    if (tap && y < 60 && x < HUB_X + 150) { l->page = 0; return -1; }     /* the title: back */
    if (pressed & BTN_CIRCLE) { l->page = 0; return -1; }
    const float max = about_scroll_max();
    if (max > 0) {
        const float step = ABT_LINE * 2;
        if (pressed & BTN_DOWN) l->scroll = clampf(l->scroll + step, 0, max);
        if (pressed & BTN_UP)   l->scroll = clampf(l->scroll - step, 0, max);
    }
    return -1;
}

void pes6_launcher_set_update(pes6_launcher *l, const char *title, const char *notes) {
    l->upd = title != NULL;
    snprintf(l->upd_title, sizeof l->upd_title, "%s", title ? title : "");
    snprintf(l->upd_notes, sizeof l->upd_notes, "%s", notes ? notes : "");
}

/* Actualizar looks at the chosen channel's releases; the first time it asks which one. */
static int channel_ask(pes6_launcher *l) {
    if (l->s->channel == CHANNEL_STABLE) return PES6_LAUNCHER_CHECK_STABLE;
    if (l->s->channel == CHANNEL_BETA) return PES6_LAUNCHER_CHECK_BETA;
    pes6_launcher_notice(l, NOTICE_CHANNEL, L("Update channel", "Canal de actualización"),
                         L("Stable: the tested version.\nBeta: the newest changes, it may fail.\nYou can change it later in Data.",
                           "Estable: la versión probada.\nBeta: lo más nuevo, puede fallar.\nDespués se cambia en Datos."));
    return -1;
}

static int hub_act(pes6_launcher *l, int e) {
    l->hub_sel = e;
    if (e == HUB_UPD) {
        if (!l->upd) return channel_ask(l);
        pes6_launcher_notice(l, NOTICE_DOWNLOAD, l->upd_title, l->upd_notes);
        return -1;
    }
    if (e == HUB_ABT) { about_open(l); return -1; }
    if (e == CAT_N) return play_now(l);
    if (e == CAT_N + 1) return online_open(l);
    l->cat = e + 1;
    l->sel = 0;
    return -1;
}

static int hub_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    if (tap)
        for (int e = 0; e <= HUB_ABT; e++) {
            float tx, ty, w;
            if (hub_tile(l, e, &tx, &ty, &w) && inside(x, y - EY, tx, ty, w, 40, 1.5f)) return hub_act(l, e);
        }
    /* The pad goes through the grid as it is seen. */
    static const int GRID[4][3] = { { CAT_N, -1, -1 }, { CAT_N + 1, CAT_GFX, -1 }, { CAT_CTL, CAT_AUD, -1 }, { CAT_SYS, HUB_ABT, HUB_UPD } };
    int g[4][3], n[4] = { 0, 0, 0, 0 }, r = 0, c = 0;
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 3; i++) {
            float tx, ty, w;
            if (GRID[j][i] >= 0 && hub_tile(l, GRID[j][i], &tx, &ty, &w)) {
                if (GRID[j][i] == l->hub_sel) { r = j; c = n[j]; }
                g[j][n[j]++] = GRID[j][i];
            }
        }
    if (pressed & BTN_UP)    r = (r + 3) % 4;
    if (pressed & BTN_DOWN)  r = (r + 1) % 4;
    if (c >= n[r]) c = n[r] - 1;
    if (pressed & BTN_LEFT)  c = (c + n[r] - 1) % n[r];
    if (pressed & BTN_RIGHT) c = (c + 1) % n[r];
    if (pressed & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) l->hub_sel = g[r][c];
    if (pressed & BTN_CROSS) return hub_act(l, l->hub_sel);
    return -1;
}

static void conv_open(pes6_launcher *l);
static void models_open(pes6_launcher *l);
static void boots_open(pes6_launcher *l);


static int row_act(pes6_launcher *l, int kind) {
    switch (kind) {
    case ROW_ISO:     return PES6_LAUNCHER_PICK_ISO;
    case ROW_CTLPAGE: controls_open(l); return -1;
    case ROW_PATCHES: patches_open(l); return -1;
    case ROW_PADMAP:  l->page = 4; l->msel = 0; l->capture = 0; return -1;
    case ROW_ONLINE:  return online_open(l);
    case ROW_CONV:    conv_open(l); return -1;
    case ROW_MODELS:  models_open(l); return -1;
    case ROW_BOOTS:   boots_open(l); return -1;
    default:          return -1;
    }
}

static int cat_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    int kind[ROW_KINDS];
    const int nrows = rows(l, kind);
    if (tap) {
        x -= EX;
        y -= EY;
        if (!inside(x, y, WIN_X, WIN_Y, WIN_W, WIN_H, 0) || inside(x, y, WIN_BACK_X, WIN_BACK_Y, WIN_BACK_W, WIN_BACK_H, 4)) {
            l->cat = 0; l->pconfirm = 0; l->pmsg[0] = 0; return -1;                  /* Back, or outside the window */
        }
        for (int i = 0; i < nrows; i++) {
            if (!inside(x, y, WIN_X + 8, WIN_ROW0 + i * CAT_DY, WIN_W - 16, CAT_DY - 2, 0)) continue;
            l->drag_row = 0;
            if (l->sel != i) { l->pconfirm = 0; l->pmsg[0] = 0; }
            l->sel = i;
            if (is_button(kind[i])) return row_act(l, kind[i]);
            const char *names[8];
            int current = 0;
            const int n = row_choices(l, kind[i], names, &current);
            if (is_level(kind[i])) {
                if (x >= WIN_CTL_X - 6 && x <= WIN_CTL_X + WIN_BAR_W + 6) {    /* the bar: to there, and drag */
                    const float f = (x - WIN_CTL_X) / WIN_BAR_W;
                    *volume_of(l->s, kind[i]) = (int)((f < 0 ? 0 : f > 1 ? 1 : f) * 100 + 0.5f);
                    l->drag_row = kind[i];
                }
            } else if (n > 0 && n <= 3) {
                const float cw = (WIN_R - WIN_CTL_X - (n - 1) * 4) / (float)n;
                for (int k = 0; k < n; k++)
                    if (x >= WIN_CTL_X + k * (cw + 4) - 3 && x < WIN_CTL_X + k * (cw + 4) + cw + 3) row_set(l, kind[i], k);
            } else if (x >= WIN_CTL_X - 20) {
                row_step(l, kind[i], x < (WIN_CTL_X + WIN_R) / 2 ? -1 : 1);
            }
            return -1;
        }
        return -1;
    }
    if (pressed & (BTN_CIRCLE | BTN_UP | BTN_DOWN)) { l->pconfirm = 0; l->pmsg[0] = 0; }
    if (pressed & BTN_CIRCLE) { l->cat = 0; return -1; }
    if (!nrows) return -1;
    if (l->sel >= nrows) l->sel = nrows - 1;
    if (pressed & BTN_UP)   l->sel = (l->sel + nrows - 1) % nrows;
    if (pressed & BTN_DOWN) l->sel = (l->sel + 1) % nrows;
    if (pressed & (BTN_LEFT | BTN_RIGHT | BTN_CROSS)) {
        if (is_button(kind[l->sel])) { if (pressed & BTN_CROSS) return row_act(l, kind[l->sel]); }
        else row_step(l, kind[l->sel], (pressed & BTN_LEFT) ? -1 : 1);
    }
    return -1;
}

/* A finger just put down: on a volume bar it takes hold of it, so the same stroke drags it. */
static void models_pointer_down(pes6_launcher *l, float tx, float ty);
static void models_pointer_drag(pes6_launcher *l, float tx, float ty);

void pes6_launcher_press(pes6_launcher *l, float tx, float ty) {
    l->drag_row = 0;
    if (l->page == 8) { models_pointer_down(l, tx, ty); return; }
    if (l->notice || l->page || !l->cat) return;
    int kind[ROW_KINDS];
    const int nrows = rows(l, kind);
    const float x = tx * CW - EX, y = ty * CH - EY;
    for (int i = 0; i < nrows; i++) {
        if (!is_level(kind[i])) continue;
        if (!inside(x, y, WIN_CTL_X - 8, WIN_ROW0 + i * CAT_DY, WIN_BAR_W + 16, CAT_DY - 2, 0)) continue;
        l->drag_row = kind[i];
        l->sel = i;
        pes6_launcher_drag(l, tx, ty);
    }
}

/* A finger moving with the screen still down: a volume bar follows it. */
void pes6_launcher_drag(pes6_launcher *l, float tx, float ty) {
    if (l->page == 8) { models_pointer_drag(l, tx, ty); return; }
    (void)ty;
    if (!l->drag_row) return;
    int *v = volume_of(l->s, l->drag_row);
    if (!v) return;
    const float f = (tx * CW - EX - WIN_CTL_X) / WIN_BAR_W;          /* tx: 0..1 of the picture */
    *v = (int)((f < 0 ? 0 : f > 1 ? 1 : f) * 100 + 0.5f);
}

/* ---- the gamepad page: which key of a physical controller is each PSP button ------------------ */

#define M_Y0     58
#define M_DY     33
#define M_H      30
#define M_W      ((428 + EX - 8) / 2)        /* two columns as wide, together, as the other pages' rows */
#define M_X2     (HUB_X + M_W + 8)

static const char *key_name(int key, char *buf, size_t cap) {
    static const struct { int key; const char *name; } K[] = {
        { 96, "A" }, { 97, "B" }, { 98, "C" }, { 99, "X" }, { 100, "Y" }, { 101, "Z" }, { 102, "L1" }, { 103, "R1" },
        { 104, "L2" }, { 105, "R2" }, { 106, "L3" }, { 107, "R3" }, { 108, "Start" }, { 109, "Select" }, { 110, "Mode" },
    };
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++)
        if (K[i].key == key) return K[i].name;
    snprintf(buf, cap, "%s %d", L("Button", "Botón"), key >= 188 && key <= 203 ? key - 187 : key);
    return buf;
}

static void padmap_draw(const pes6_launcher *l, uint32_t *px) {
    static const char *const NAME[PADMAP_COUNT] = { "\x04", "\x03", "\x01", "\x02", "L", "R", "Start", "Select" };
    header(px, L("Gamepad", "Mando físico"));
    at(0.5f * EX, EY);
    for (int i = 0; i < PADMAP_COUNT; i++) {
        const float x = i < 4 ? HUB_X : M_X2, y = M_Y0 + (i % 4) * M_DY;
        const int focus = l->msel == i;
        gold_bar(px, x, y, M_W, M_H, focus);
        const uint32_t ink = focus ? GOLD_INK : GOLD_TXT;
        text_draw(px, x + 14, y + (M_H - LABEL.cap) / 2, NAME[i], &LABEL, ink, ink, 0);
        char buf[32];
        const char *v = l->capture == i + 1 ? L("Press...", "Pulsa...") : key_name(pes6_padmap_key(l->s, i), buf, sizeof buf);
        text_draw(px, x + M_W - 14 - text_width(v, &VALUE), y + (M_H - VALUE.cap) / 2, v, &VALUE, ink, ink, 0);
    }
    at(2 * EX, 0);                                     /* where Online has the name */
    page_button(px, O_NAME_X, O_TOP_Y, O_NAME_W, O_BTN_H, L("Reset", "Restablecer"), l->msel == PADMAP_COUNT, 1);
    info_bar(px, l->capture ? L("Press the button on your controller. Touch the screen to cancel.", "Pulsa el botón en tu mando. Toca la pantalla para cancelar.")
                            : L("Touch an action, then press the button you want for it.", "Toca una acción y pulsa en el mando el botón que quieras."));
    hints(px, L("\x04 Change", "\x04 Cambiar"), L("\x01 Reset", "\x01 Restablecer"), L("\x03 Back", "\x03 Atrás"));
}

void pes6_launcher_pad_key(pes6_launcher *l, int key) {
    if (!l->capture || key <= 0) return;
    pes6_padmap_assign(l->s, l->capture - 1, key);
    l->capture = 0;
    l->held = ~0u;                                /* the same press does nothing else */
}

static int padmap_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    if (l->capture) {                             /* the pad's presses arrive by pes6_launcher_pad_key */
        if (tap || (pressed & BTN_CIRCLE)) l->capture = 0;
        return -1;
    }
    if (tap) {
        if (inside(x - 2 * EX, y, O_NAME_X, O_TOP_Y, O_NAME_W, O_BTN_H, 6)) { memset(l->s->padmap, 0, sizeof l->s->padmap); return -1; }
        y -= EY;
        x -= 0.5f * EX;
        for (int i = 0; i < PADMAP_COUNT; i++)
            if (inside(x, y, i < 4 ? HUB_X : M_X2, M_Y0 + (i % 4) * M_DY, M_W, M_H, 2)) { l->msel = i; l->capture = i + 1; }
        return -1;
    }
    if (pressed & BTN_CIRCLE) { l->page = 0; return -1; }
    if (pressed & BTN_UP)   l->msel = (l->msel + PADMAP_COUNT) % (PADMAP_COUNT + 1);
    if (pressed & BTN_DOWN) l->msel = (l->msel + 1) % (PADMAP_COUNT + 1);
    if ((pressed & (BTN_LEFT | BTN_RIGHT)) && l->msel < PADMAP_COUNT) l->msel = (l->msel + 4) % 8;
    if (pressed & BTN_SQUARE) memset(l->s->padmap, 0, sizeof l->s->padmap);
    if (pressed & BTN_CROSS) {
        if (l->msel == PADMAP_COUNT) memset(l->s->padmap, 0, sizeof l->s->padmap);
        else l->capture = l->msel + 1;
    }
    return -1;
}


/* ---- la pagina de Conversion (Datos > Conversion) ------------------------------------------- */

static const char *conv_name(int t) {
    switch (t) {
    case PES6_CONV_PCFACE: return L("PC faces and hair", "Caras y pelos PC");
    case PES6_CONV_PCBALL: return L("PC balls", "Balones PC");
    case PES6_CONV_PES2021: return L("PES 19/20/21 faces", "Caras PES 19/20/21");
    default: return "";
    }
}

static void short_path(char *out, size_t cap, const char *path) {
    const size_t n = strlen(path);
    if (n < cap) { snprintf(out, cap, "%s", path); return; }
    if (cap < 5) { snprintf(out, cap, "%s", path); return; }
    snprintf(out, cap, "...%s", path + n - (cap - 4));
}

/* ---- selector de carpeta / archivo dt00 ---------------------------------------------- */
#define FB_MAX 256
#define FB_Y   70
typedef struct { char name[128]; unsigned char file; } FbEntry;
static FbEntry g_fb[FB_MAX];

static int fb_cmp(const void *a, const void *b) {
    const FbEntry *x = (const FbEntry *)a, *y = (const FbEntry *)b;
    if (x->file != y->file) return x->file ? 1 : -1;
    return strcasecmp(x->name, y->name);
}

static int fb_is_dir(const char *p) {
    struct stat st;
    return p && *p && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int fb_ends_cpk(const char *s) {
    const size_t n = strlen(s);
    return n >= 4 && !strcasecmp(s + n - 4, ".cpk");
}

static void fb_join(const char *base, const char *name, char *out, size_t cap) {
    if (!strcmp(base, "/")) snprintf(out, cap, "/%s", name);
    else snprintf(out, cap, "%s/%s", base, name);
}

static void fb_scan(const char *path, int files) {
    g_fb_n = 0;
    DIR *d = opendir(path);
    if (!d) return;
    if (strcmp(path, "/") != 0) {
        snprintf(g_fb[g_fb_n].name, sizeof g_fb[0].name, "..");
        g_fb[g_fb_n++].file = 0;
    }
    struct dirent *e;
    while ((e = readdir(d)) != NULL && g_fb_n < FB_MAX) {
        if (e->d_name[0] == '.') continue;         /* ocultas (.nearby, .temp...) fuera de la lista */
        char full[1200];
        snprintf(full, sizeof full, "%s/%s", path, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (!S_ISDIR(st.st_mode) && (!files || !S_ISREG(st.st_mode) || !fb_ends_cpk(e->d_name))) continue;
        snprintf(g_fb[g_fb_n].name, sizeof g_fb[0].name, "%s", e->d_name);
        g_fb[g_fb_n++].file = S_ISREG(st.st_mode) ? 1 : 0;
    }
    closedir(d);
    if (g_fb_n > 1) qsort(g_fb + 1, (size_t)(g_fb_n - 1), sizeof g_fb[0], fb_cmp);
}

static int fb_back_page(const pes6_launcher *l) {
    return l->fb_for == 3 ? 9 : l->fb_for == 4 ? 8 : 6;
}

static void fb_enter(pes6_launcher *l, const char *name) {
    if (l->fb_for == 2 && l->fb_sel >= 0 && l->fb_sel < g_fb_n && g_fb[l->fb_sel].file) {
        fb_join(l->fb_path, name, l->conv_dt00, sizeof l->conv_dt00);
        setenv("PES6_DT00", l->conv_dt00, 1);
        l->page = 6;
        return;
    }
    char np[700];
    if (!strcmp(name, "..")) {
        snprintf(np, sizeof np, "%s", l->fb_path);
        char *s = strrchr(np, '/');
        if (s && s != np) *s = 0;
        else if (s == np) np[1] = 0;
        else snprintf(np, sizeof np, "/");
    } else if (!strcmp(l->fb_path, "/")) {
        snprintf(np, sizeof np, "/%s", name);
    } else {
        snprintf(np, sizeof np, "%s/%s", l->fb_path, name);
    }
    snprintf(l->fb_path, sizeof l->fb_path, "%s", np);
    l->fb_sel = 0; l->fb_first = 0; l->fb_drag = 0;
    fb_scan(l->fb_path, l->fb_for == 2);
}

static void fb_open(pes6_launcher *l, int which) {
    l->fb_for = which;
    if (which == 2) {
        char start[700] = "";
        if (l->conv_dt00[0]) {
            snprintf(start, sizeof start, "%s", l->conv_dt00);
            char *s = strrchr(start, '/');
            if (s) { if (s == start) start[1] = 0; else *s = 0; }
        }
        if (!fb_is_dir(start) && fb_is_dir("/storage/emulated/0/Download"))
            snprintf(start, sizeof start, "%s", "/storage/emulated/0/Download");
        if (!fb_is_dir(start) && fb_is_dir(l->conv_in)) snprintf(start, sizeof start, "%s", l->conv_in);
        if (!fb_is_dir(start) && fb_is_dir(l->io_root)) snprintf(start, sizeof start, "%s", l->io_root);
        if (!fb_is_dir(start)) snprintf(start, sizeof start, "/");
        snprintf(l->fb_path, sizeof l->fb_path, "%s", start);
    } else if (which == 4) {
        char start[700] = "", sub[800];
        const char *ir = l->io_root[0] ? l->io_root : ".";
        snprintf(sub, sizeof sub, "%s/models", ir);
        if (g_models_dir[0] && fb_is_dir(g_models_dir)) snprintf(start, sizeof start, "%s", g_models_dir);
        else if (fb_is_dir(sub)) snprintf(start, sizeof start, "%s", sub);
        else if (fb_is_dir(ir)) snprintf(start, sizeof start, "%s", ir);
        else snprintf(start, sizeof start, "%s", ir);
        if (!fb_is_dir(start) && fb_is_dir("/storage/emulated/0")) snprintf(start, sizeof start, "/storage/emulated/0");
        if (!fb_is_dir(start)) snprintf(start, sizeof start, "/");
        snprintf(l->fb_path, sizeof l->fb_path, "%s", start);
    } else if (which == 3) {
        char start[700] = "";
        const char *env = getenv("PES6_BOOTS_GDB");
        if (l->boots_in[0] && fb_is_dir(l->boots_in)) snprintf(start, sizeof start, "%s", l->boots_in);
        else if (env && *env && fb_is_dir(env)) snprintf(start, sizeof start, "%s", env);
        else if (fb_is_dir("/storage/emulated/0/PSP/PLUGINS/pes6_kitserver/GDB/boots"))
            snprintf(start, sizeof start, "%s", "/storage/emulated/0/PSP/PLUGINS/pes6_kitserver/GDB/boots");
        else if (fb_is_dir("/storage/emulated/0/PSP/PLUGINS/pes6_kitserver/GDB"))
            snprintf(start, sizeof start, "%s", "/storage/emulated/0/PSP/PLUGINS/pes6_kitserver/GDB");
        else if (fb_is_dir("/storage/emulated/0")) snprintf(start, sizeof start, "%s", "/storage/emulated/0");
        else if (fb_is_dir(l->io_root)) snprintf(start, sizeof start, "%s", l->io_root);
        if (!start[0]) snprintf(start, sizeof start, "/");
        snprintf(l->fb_path, sizeof l->fb_path, "%s", start);
    } else {
        snprintf(l->fb_path, sizeof l->fb_path, "%s", which ? l->conv_out : l->conv_in);
        if (!l->fb_path[0]) snprintf(l->fb_path, sizeof l->fb_path, "%s", l->io_root[0] ? l->io_root : "/");
    }
    l->fb_sel = 0; l->fb_first = 0; l->fb_drag = 0;
    fb_scan(l->fb_path, which == 2);
    l->page = 7;
}

static void fb_use(pes6_launcher *l) {
    if (l->fb_for == 2) { l->page = 6; return; }
    if (l->fb_for == 4) {
        models_set_dir(l->fb_path);
        l->page = 8;
        return;
    }
    if (l->fb_for == 3) {
        snprintf(l->boots_in, sizeof l->boots_in, "%s", l->fb_path);
        l->boots_msg[0] = 0;
        l->page = 9;
        return;
    }
    if (l->fb_for) snprintf(l->conv_out, sizeof l->conv_out, "%s", l->fb_path);
    else snprintf(l->conv_in, sizeof l->conv_in, "%s", l->fb_path);
    l->page = 6;
}

static void fb_draw(const pes6_launcher *l, uint32_t *px) {
    header(px, l->fb_for == 2 ? L("Choose dt00_x64.cpk", "Elegir dt00_x64.cpk")
                  : l->fb_for == 3 ? L("Choose GDB boots folder", "Elegir carpeta GDB/boots")
                  : l->fb_for == 4 ? L("Choose models folder", "Elegir carpeta de modelos")
                  : L("Choose folder", "Elegir carpeta"));
    at(0.5f * EX, EY);
    text_marquee(px, HUB_X, 58, 428 + EX, l->fb_path, &HELP, CREAM);
    for (int i = 0; i < FB_ROWS; i++) {
        const int k = l->fb_first + i;
        if (k >= g_fb_n) break;
        const float y = FB_Y + i * FB_DY;
        const int focus = k == l->fb_sel;
        gold_bar(px, HUB_X, y, 428 + EX, FB_DY - 2, focus);
        const uint32_t ink = focus ? GOLD_INK : GOLD_TXT;
        text_marquee(px, HUB_X + 12, y + (FB_DY - 2 - LABEL.cap) / 2, 428 + EX - 24, g_fb[k].name, &LABEL, ink);
    }
    if (g_fb_n > FB_ROWS) {                      /* barra: posicion dentro de la carpeta */
        const int max = g_fb_n - FB_ROWS;
        const float x = HUB_X + 428 + EX + 5, y0 = FB_Y + 2, track = FB_ROWS * FB_DY - 6;
        const float th = track * FB_ROWS / (float)g_fb_n < 12.0f ? 12.0f : track * FB_ROWS / (float)g_fb_n;
        const float ty = y0 + (track - th) * (max > 0 ? (float)l->fb_first / (float)max : 0);
        rrect(px, x, y0, 4, track, 2, 0, RAW(70, 60, 20), 0.8f);
        rrect(px, x, ty, 4, th, 2, 0, GOLD_TXT, 1);
    }
    page_button(px, HUB_X, 194, 428 + EX, 22,
                l->fb_for == 2 ? L("Cancel", "Cancelar") : L("Use this folder", "Usar esta carpeta"), 0, 1);
    info_bar(px, l->fb_for == 2 ? L("PES 2021 common data file (dt00_x64.cpk).", "Archivo de datos comunes de PES 2021 (dt00_x64.cpk).")
            : l->fb_for == 3 ? L("Folder with map.txt and the boot PNGs (GDB/boots).", "Carpeta con map.txt y los PNG de botines (GDB/boots).")
            : l->fb_for == 4 ? L("Folder with .p6m/.mesh/.obj/.gltf/.glb models.", "Carpeta con modelos .p6m/.mesh/.obj/.gltf/.glb.")
            : l->fb_for ? L("Choose the output folder.", "Elige la carpeta de salida.")
                        : L("Choose the input folder.", "Elige la carpeta de entrada."));
    hints(px, L("\x05\x06 Select", "\x05\x06 Elegir"), L("\x04 Open", "\x04 Abrir"), L("\x03 Back", "\x03 Atrás"));
}

static int fb_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    if (pressed & BTN_CIRCLE) { l->page = fb_back_page(l); return -1; }
    if (tap && y < 52 && x < HUB_X + 170) { l->page = fb_back_page(l); return -1; }
    const float lx = x - 0.5f * EX, ly = y - EY;
    const int maxf = g_fb_n > FB_ROWS ? g_fb_n - FB_ROWS : 0;
    if (pressed & BTN_UP)   { l->fb_sel = (l->fb_sel + g_fb_n - 1) % (g_fb_n ? g_fb_n : 1); l->fb_drag = 0; }
    if (pressed & BTN_DOWN) { l->fb_sel = (l->fb_sel + 1) % (g_fb_n ? g_fb_n : 1); l->fb_drag = 0; }
    if (pressed & BTN_CROSS) {
        if (g_fb_n) fb_enter(l, g_fb[l->fb_sel].name);
        return -1;
    }
    if (pressed & BTN_SQUARE) { if (l->fb_for != 2) fb_use(l); return -1; }
    if (tap) {
        if (inside(lx, ly, HUB_X, 194, 428 + 2 * EX, 22, 3)) { fb_use(l); return -1; }
        for (int i = 0; i < FB_ROWS; i++) {
            const int k = l->fb_first + i;
            if (k >= g_fb_n) break;
            if (inside(lx, ly, HUB_X, FB_Y + i * FB_DY, 428 + EX, FB_DY - 2, 1)) {
                l->fb_sel = k;
                fb_enter(l, g_fb[k].name);
                return -1;
            }
        }
    }
    if (l->fb_sel < l->fb_first) l->fb_first = l->fb_sel;
    if (l->fb_sel >= l->fb_first + FB_ROWS) l->fb_first = l->fb_sel - FB_ROWS + 1;
    if (l->fb_first < 0) l->fb_first = 0;
    if (l->fb_first > maxf) l->fb_first = maxf;
    return -1;
}

/* ---- conversion ----------------------------------------------------------------------- */
#define CV_Y0 58
#define CV_DY 30
#define CV_H  26
#define CV_W  (428 + EX)

static void conv_open(pes6_launcher *l) {
    l->page = 6;
    l->conv_sel = 0;
    if (!l->conv_dt00[0]) pes6_conv_find_dt00(l->conv_in, l->conv_dt00, sizeof l->conv_dt00);
}

static void conv_start(pes6_launcher *l) {
    if (l->conv_running) return;
    if (l->conv_type == PES6_CONV_PES2021 && !l->conv_dt00[0]) {
        if (!pes6_conv_find_dt00(l->conv_in, l->conv_dt00, sizeof l->conv_dt00)) {
            snprintf(l->conv_msg, sizeof l->conv_msg, "%s",
                     L("Choose dt00_x64.cpk first.", "Elige primero dt00_x64.cpk."));
            l->conv_done = l->conv_total = l->conv_failed = 0;
            l->conv_sel = 3;
            fb_open(l, 2);
            return;
        }
    }
    l->conv_done = l->conv_total = l->conv_failed = 0;
    if (!pes6_conv_bg_start(l->conv_type, l->conv_in, l->conv_out, l->conv_eye_color,
                            l->conv_type == PES6_CONV_PES2021 ? l->conv_dt00 : NULL)) {
        snprintf(l->conv_msg, sizeof l->conv_msg, "%s", L("Error", "Error"));
        return;
    }
    l->conv_running = 1;
    snprintf(l->conv_msg, sizeof l->conv_msg, "%s", L("Reading the file list...", "Leyendo la lista de archivos..."));
}

static void conv_progress(pes6_launcher *l) {
    if (!l->conv_running) return;
    char msg[sizeof l->conv_msg] = "";
    const int state = pes6_conv_bg_poll(&l->conv_done, &l->conv_total, &l->conv_failed, msg, sizeof msg);
    if (msg[0]) snprintf(l->conv_msg, sizeof l->conv_msg, "%s", msg);
    if (state == 1) return;
    const int d = l->conv_done, t = l->conv_total, f = l->conv_failed;
    l->conv_running = 0;
    if (state < 0) return;                              /* msg dice por que */
    if (!t) snprintf(l->conv_msg, sizeof l->conv_msg, "%s",
                     l->conv_type == PES6_CONV_PES2021 ? L("No PES 2019-2021 faces", "No hay caras PES 2019-2021")
                                                       : L("No .bin files", "No hay archivos .bin"));
    else snprintf(l->conv_msg, sizeof l->conv_msg, L("Done: %d processed, %d failed", "Listo: %d procesados, %d fallos"), d, f);
}

static int conv_rows(const pes6_launcher *l) {
    return l->conv_type == PES6_CONV_PES2021 ? 6 : 4;
}
static void conv_row_box(const pes6_launcher *l, int i, float *y, float *h) {
    if (conv_rows(l) == 6) { *y = 52 + i * 18; *h = 16; }
    else { *y = CV_Y0 + i * CV_DY; *h = CV_H; }
}
static const char *conv_eye_name(int v) {
    static const char *const EN[11] = { "00 dark brown", "01 brown", "02 light brown", "03 amber", "04 dark gray",
        "05 gray", "06 light gray", "07 blue", "08 hazel", "09 green", "10 violet" };
    static const char *const ES[11] = { "00 marrón osc.", "01 marrón", "02 marrón claro", "03 ámbar", "04 gris osc.",
        "05 gris", "06 gris claro", "07 azul", "08 avellana", "09 verde", "10 violeta" };
    if (v < 0 || v > 10) v = 0;
    return L(EN[v], ES[v]);
}
static void conv_cycle_eye(pes6_launcher *l, int d) {
    int x = l->conv_eye_color;
    if (x < 0 || x > 10) x = 0;
    l->conv_eye_color = (x + d + 11) % 11;
}

static void conv_draw(const pes6_launcher *l, uint32_t *px) {
    header(px, L("Conversion", "Conversión"));
    at(0.5f * EX, EY);
    const int rows = conv_rows(l);
    const int last = rows - 1;
    const char *labels[6] = { L("Conversion", "Conversión"), L("Input", "Entrada"), L("Output", "Salida"),
                              rows == 6 ? "dt00_x64.cpk" : "",
                              rows == 6 ? L("Eye color", "Color de ojos") : "", "" };
    for (int i = 0; i < rows; i++) {
        float y, h; conv_row_box(l, i, &y, &h);
        const int focus = l->conv_sel == i;
        if (i == last) {
            page_button(px, HUB_X, y, CV_W, h, l->conv_running ? L("Converting...", "Convirtiendo...") : L("Convert", "Convertir"), focus, !l->conv_running);
            continue;
        }
        gold_bar(px, HUB_X, y, CV_W, h, focus);
        const uint32_t ink = focus ? GOLD_INK : GOLD_TXT;
        text_marquee(px, HUB_X + 14, y + (h - LABEL.cap) / 2, CV_W - 14 - 210 - 22, labels[i], &LABEL, ink);
        char sp[1024];
        if (i == 0) snprintf(sp, sizeof sp, "%s", conv_name(l->conv_type));
        else if (i == 1) snprintf(sp, sizeof sp, "%s", l->conv_in);
        else if (i == 2) snprintf(sp, sizeof sp, "%s", l->conv_out);
        else if (rows == 6 && i == 3)
            snprintf(sp, sizeof sp, "%s", l->conv_dt00[0] ? l->conv_dt00 : L("Choose file", "Elegir archivo"));
        else snprintf(sp, sizeof sp, "%s", conv_eye_name(l->conv_eye_color));
        const float vw = text_width(sp, &VALUE);
        const float vx0 = HUB_X + CV_W - 14 - 210;
        const float shown = fminf(vw, 210 - 24);
        text_marquee(px, vx0 + (210 - shown) / 2, y + (h - VALUE.cap) / 2, shown, sp, &VALUE, ink);
        if (i == 0 || (rows == 6 && i == 4)) chevron(px, vx0 + 4, y + h / 2, 5, 0, ink, 1);
        if (i != 1 && i != 2) chevron(px, HUB_X + CV_W - 14 - 4, y + h / 2, 5, 1, ink, 1);
    }
    if (l->conv_running || l->conv_total > 0) {
        const int pct = l->conv_total > 0 ? l->conv_done * 100 / l->conv_total : 0;
        char info[160];
        snprintf(info, sizeof info, "%s %d/%d (%d%%)  %s %d", L("Progress", "Progreso"), l->conv_done, l->conv_total, pct,
                 L("failed", "fallos"), l->conv_failed);
        text_draw(px, HUB_X, 180, info, &HELP, CREAM, CREAM, 0);
        rrect(px, HUB_X, 192, CV_W, 10, 5, 0, RAW(40, 38, 28), 1);
        const float f = l->conv_total > 0 ? (float)l->conv_done / (float)l->conv_total : 0;
        if (f > 0.01f) rrect(px, HUB_X, 192, CV_W * f, 10, 5, 0, GOLD_HI, 1);
        rrect(px, HUB_X, 192, CV_W, 10, 5, 0.8f, GOLD_LO, 1);
    }
    if (l->conv_msg[0]) {
        char sp[96];
        short_path(sp, sizeof sp, l->conv_msg);
        text_draw(px, HUB_X, 205, sp, &HELP, CREAM, CREAM, 0);
    }
    const char *help = l->conv_sel == 0 ? L("Choose the conversion type.", "Elige el tipo de conversión.")
                       : l->conv_sel == 1 ? L("Folder with the files to convert (face mod folder, or folder with mod folders).",
                                               "Carpeta con los archivos a convertir (carpeta de un mod o con carpetas de mods).")
                       : l->conv_sel == 2 ? L("Folder where converted assets are saved.", "Carpeta donde se guardan los assets convertidos.")
                       : l->conv_type == PES6_CONV_PES2021 && l->conv_sel == 3
                           ? L("PES 2021 common data file (dt00_x64.cpk): eyes, mouth and eyelashes.",
                               "Archivo de datos comunes de PES 2021 (dt00_x64.cpk): ojos, boca y pestañas.")
                       : l->conv_type == PES6_CONV_PES2021 && l->conv_sel == 4
                           ? L("Iris color of the common eyes (eye_color_sub from dt00).", "Color de iris de los ojos comunes (eye_color_sub de dt00).")
                       : L("Start the conversion.", "Iniciar la conversión.");
    info_bar(px, help);
    hints(px, L("\x05\x06 Select", "\x05\x06 Elegir"), L("\x07\x08 Change", "\x07\x08 Cambiar"), L("\x03 Back", "\x03 Atrás"));
}

static int conv_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    if (l->conv_running) return -1;                    /* la barra de progreso manda */
    if (pressed & BTN_CIRCLE) { l->page = 0; return -1; }
    if (tap && y < 52 && x < HUB_X + 170) { l->page = 0; return -1; }
    const float lx = x - 0.5f * EX, ly = y - EY;
    const int rows = conv_rows(l), last = rows - 1;
    if (pressed & BTN_UP)   l->conv_sel = (l->conv_sel + rows - 1) % rows;
    if (pressed & BTN_DOWN) l->conv_sel = (l->conv_sel + 1) % rows;
    int delta = 0;
    if (pressed & BTN_RIGHT) delta = 1;
    else if (pressed & BTN_LEFT) delta = -1;
    if (delta) {
        if (l->conv_sel == 0) l->conv_type = (l->conv_type + delta + PES6_CONV_COUNT) % PES6_CONV_COUNT;
        else if (l->conv_type == PES6_CONV_PES2021 && l->conv_sel == 4) conv_cycle_eye(l, delta);
    }
    if (pressed & BTN_CROSS) {
        if (l->conv_sel == 0) l->conv_type = (l->conv_type + 1) % PES6_CONV_COUNT;
        else if (l->conv_sel == 1) fb_open(l, 0);
        else if (l->conv_sel == 2) fb_open(l, 1);
        else if (l->conv_type == PES6_CONV_PES2021 && l->conv_sel == 3) fb_open(l, 2);
        else if (l->conv_type == PES6_CONV_PES2021 && l->conv_sel == 4) conv_cycle_eye(l, 1);
        else conv_start(l);
        return -1;
    }
    if (tap) {
        for (int i = 0; i < rows; i++) {
            float ry, rh; conv_row_box(l, i, &ry, &rh);
            if (!inside(lx, ly, HUB_X, ry, CV_W, rh, 2)) continue;
            l->conv_sel = i;
            if (i == 0) l->conv_type = (l->conv_type + 1) % PES6_CONV_COUNT;
            else if (i == 1) fb_open(l, 0);
            else if (i == 2) fb_open(l, 1);
            else if (l->conv_type == PES6_CONV_PES2021 && i == 3) fb_open(l, 2);
            else if (l->conv_type == PES6_CONV_PES2021 && i == 4) conv_cycle_eye(l, 1);
            else if (i == last) conv_start(l);
            break;
        }
    }
    (void)ly;
    return -1;
}

/* ---- pagina Importar botines (Datos > Importar botines, docs/90) --------------------------- */
#define BO_Y0 62
#define BO_ROW_H 28
#define BO_BTN_Y 118

static void boots_open(pes6_launcher *l) {
    l->page = 9;
    l->boots_sel = 0;
    l->boots_msg[0] = 0;
    if (!l->boots_in[0]) {
        const char *env = getenv("PES6_BOOTS_GDB");
        if (env && *env && fb_is_dir(env)) snprintf(l->boots_in, sizeof l->boots_in, "%s", env);
        else if (fb_is_dir("/storage/emulated/0/PSP/PLUGINS/pes6_kitserver/GDB/boots"))
            snprintf(l->boots_in, sizeof l->boots_in, "%s", "/storage/emulated/0/PSP/PLUGINS/pes6_kitserver/GDB/boots");
    }
}

static void boots_import_run(pes6_launcher *l) {
    if (!l->boots_in[0] || !fb_is_dir(l->boots_in)) {
        snprintf(l->boots_msg, sizeof l->boots_msg, "%s", L("Choose the GDB/boots folder first.", "Elige primero la carpeta GDB/boots."));
        return;
    }
    char out[1100];
    snprintf(out, sizeof out, "%s/assets/boots.p6pak", l->io_root[0] ? l->io_root : ".");
    int nt = 0, np = 0, nsk = 0;
    char emsg[200] = "";
    if (pes6_boots_import_folder(l->boots_in, out, &nt, &np, &nsk, emsg, sizeof emsg) != 0) {
        snprintf(l->boots_msg, sizeof l->boots_msg, "%s", emsg[0] ? emsg : L("No se pudo importar.", "No se pudo importar."));
        return;
    }
    if (nsk)
        snprintf(l->boots_msg, sizeof l->boots_msg,
                 L("Imported: %d textures, %d players (%d skipped)", "Importado: %d texturas, %d jugadores (%d omitidos)"),
                 nt, np, nsk);
    else
        snprintf(l->boots_msg, sizeof l->boots_msg,
                 L("Imported: %d textures, %d players", "Importado: %d texturas, %d jugadores"), nt, np);
}

static void boots_draw(const pes6_launcher *l, uint32_t *px) {
    header(px, L("Import boots", "Importar botines"));
    at(0.5f * EX, EY);
    const float w = 428 + EX;
    const int f0 = l->boots_sel == 0, f1 = l->boots_sel == 1;
    gold_bar(px, HUB_X, BO_Y0, w, BO_ROW_H, f0);
    const uint32_t ink = f0 ? GOLD_INK : GOLD_TXT;
    text_draw(px, HUB_X + 14, BO_Y0 + (BO_ROW_H - LABEL.cap) / 2, L("GDB boots folder", "Carpeta GDB/boots"), &LABEL, ink, ink, 0);
    char sp[700];
    if (l->boots_in[0]) short_path(sp, sizeof sp, l->boots_in);
    else snprintf(sp, sizeof sp, "%s", L("Choose folder", "Elegir carpeta"));
    text_marquee(px, HUB_X + w - 14 - 250, BO_Y0 + (BO_ROW_H - VALUE.cap) / 2, 250, sp, &VALUE, ink);
    page_button(px, HUB_X, BO_BTN_Y, w, BO_ROW_H, L("Import", "Importar"), f1, 1);
    char outp[1024];
    snprintf(outp, sizeof outp, "%s: assets/boots.p6pak", l->io_root[0] ? l->io_root : ".");
    short_path(sp, sizeof sp, outp);
    text_draw(px, HUB_X + 2, 158, sp, &HELP, CREAM, CREAM, 0);
    if (l->boots_msg[0]) wrap2(px, HUB_X + 2, 176, w - 6, l->boots_msg, CREAM);
    const char *help = f0 ? L("GDB/boots folder with map.txt and the PNGs; player names use playerlist.txt.",
                              "Carpeta GDB/boots con map.txt y los PNG; los nombres usan playerlist.txt.")
                          : L("Build assets/boots.p6pak (textures 256x128 and player map).",
                              "Genera assets/boots.p6pak (texturas 256x128 y mapa de jugadores).");
    info_bar(px, help);
    hints(px, L("\x05\x06 Select", "\x05\x06 Elegir"), L("\x04 Open / Import", "\x04 Abrir / Importar"), L("\x03 Back", "\x03 Atrás"));
}

static int boots_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    if (pressed & BTN_CIRCLE) { l->page = 0; return -1; }
    if (tap && y < 56 && x < HUB_X + 170) { l->page = 0; return -1; }
    if (pressed & (BTN_UP | BTN_DOWN)) l->boots_sel ^= 1;
    if (pressed & BTN_CROSS) {
        if (l->boots_sel == 0) fb_open(l, 3);
        else boots_import_run(l);
        return -1;
    }
    if (tap) {
        const float lx = x - 0.5f * EX, ly = y - EY;
        const float w = 428 + EX;
        if (inside(lx, ly, HUB_X, BO_Y0, w, BO_ROW_H, 2)) { l->boots_sel = 0; fb_open(l, 3); }
        else if (inside(lx, ly, HUB_X, BO_BTN_Y, w, BO_ROW_H, 2)) { l->boots_sel = 1; boots_import_run(l); }
    }
    return -1;
}

/* ---- the notice, over whatever page is open -------------------------------------------------- */

#define N_W      360
#define N_X      60
#define N_LINE   11
#define N_LINES  9
#define N_BTN_W  104
#define N_BTN_H  28

void pes6_launcher_notice(pes6_launcher *l, int kind, const char *title, const char *body) {
    l->notice = kind;
    l->nsel = 0;
    snprintf(l->ntitle, sizeof l->ntitle, "%s", title ? title : "");
    snprintf(l->nbody, sizeof l->nbody, "%s", body ? body : "");
}

/* The body in lines of at most `room`, wrapped at word ends; returns how many. */
static int notice_lines(const char *p, float room, char out[N_LINES][128]) {
    int rows_n = 0, item = 0;                     /* item: the row where the last "- " began */
    while (*p && rows_n < N_LINES) {
        size_t best = 0, n = 0;
        if (*p == '-') item = rows_n;
        while (p[n] && p[n] != '\n' && n + 1 < 128) {
            n++;
            if (p[n] && p[n] != ' ' && p[n] != '\n') continue;
            memcpy(out[rows_n], p, n);
            out[rows_n][n] = 0;
            if (text_width(out[rows_n], &HELP) > room && best) break;
            best = n;
        }
        if (!best) best = n;
        memcpy(out[rows_n], p, best);
        out[rows_n][best] = 0;
        p += best;
        while (*p == ' ') p++;
        if (*p == '\n') p++;
        rows_n++;
    }
    if (*p && rows_n) {                          /* more than fits: whole items only, and say so */
        rows_n = item > 0 ? item : rows_n - 1;
        snprintf(out[rows_n++], 128, "%s", L("And more changes on GitHub.", "Y más cambios en GitHub."));
    }
    return rows_n;
}

/* The panel's height and where its buttons sit, in the 480x272 units. */
static void notice_box(const pes6_launcher *l, float *y, float *h, float *by) {
    char lines[N_LINES][128];
    const int n = notice_lines(l->nbody, N_W - 32, lines);
    *h = 38 + (n ? n * N_LINE + 8 : 0) + N_BTN_H + 12;
    *y = (272 - *h) / 2;
    *by = *y + *h - N_BTN_H - 10;
}

static int notice_buttons(const pes6_launcher *l) {
    return l->notice == NOTICE_CHANNEL ? 3 : l->notice == NOTICE_DOWNLOAD ? 2 : 1;
}

static float notice_btn_x(const pes6_launcher *l, int i) {
    const int n = notice_buttons(l);
    return N_X + (N_W - n * N_BTN_W - (n - 1) * 12) / 2.0f + i * (N_BTN_W + 12);
}


/* ---- pagina Modelos 3D (Datos > Modelos 3D): P6M unico (docs/59) ---------------------------- */
#include <time.h>
static struct {
    char names[64][128], selpath[900];
    int n, sel, first, panel, playing, preset;
    p6m_model model;
    int loaded;
    p6m_view view;
    char msg[180];
    uint32_t *buf;
    int bw, bh;
    int drag; float lx, ly;
} M = { .panel = 0, .view = { .yaw = 35, .pitch = -20, .dist = 2.8f, .mode = P6M_VIEW_TEXTURE, .anim = -1, .fps = 30 } };

/* Geometria de la pagina: dibujo y toques usan la misma. */
#define MD_M     10
#define MD_Y     42                                         /* bajo el titulo */
#define MD_H     186
#define MD_LW    140                                        /* lista */
#define MD_VX    (MD_M + MD_LW + 6)                         /* visor */
#define MD_VW    ((int)(CW - MD_M - MD_VX))
#define MD_BY    234                                        /* botones */
#define MD_BH    30
#define MD_BGAP  5
#define MD_BW    ((CW - 2 * MD_M - 7 * MD_BGAP) / 8.0f)
#define MD_ROW0  (MD_Y + 56)
#define MD_ROW   22
#define MD_ROWS  5
#define MD_PICK_X (MD_VX + MD_VW / 2 - 70)
#define MD_PICK_Y (MD_Y + 126)
static void md_fit(char *out, size_t cap, const char *in, float w, const font_style *f) {
    snprintf(out, cap, "%s", in);
    size_t n = strlen(out);
    if (text_width(out, f) <= w) return;
    while (n > 1) {                                          /* recorta sin partir un caracter UTF-8 */
        do n--; while (n && ((unsigned char)out[n] & 0xC0) == 0x80);
        snprintf(out + n, cap - n, "...");
        if (text_width(out, f) <= w) return;
    }
}
static int model_ext_ok(const char *n) {
    const char *e = strrchr(n, '.');
    return e && (!strcasecmp(e, ".p6m") || !strcasecmp(e, ".mesh") || !strcasecmp(e, ".obj") ||
                 !strcasecmp(e, ".gltf") || !strcasecmp(e, ".glb"));
}
static int model_cmp(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }
static void models_scan(void) {
    M.n = 0;
    DIR *d = opendir(g_models_dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && M.n < 64) {
        if (e->d_name[0] == '.' || !model_ext_ok(e->d_name)) continue;
        struct stat st; char p[1400]; snprintf(p, sizeof p, "%s/%s", g_models_dir, e->d_name);
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        snprintf(M.names[M.n++], 128, "%s", e->d_name);
    }
    closedir(d);
    qsort(M.names, (size_t)M.n, 128, model_cmp);
    if (M.sel >= M.n) M.sel = M.n ? 0 : -1;
}
static void models_load(pes6_launcher *l, int i) {
    if (i < 0 || i >= M.n) return;
    M.sel = i;
    char path[1600]; snprintf(path, sizeof path, "%s/%s", g_models_dir, M.names[i]);
    if (M.loaded) { p6m_model_free(&M.model); M.loaded = 0; }
    char err[200] = "";
    if (p6m_import_file(path, &M.model, err, sizeof err) != 0) {
        snprintf(M.msg, sizeof M.msg, "%s", err[0] ? err : "error");
        return;
    }
    M.loaded = 1;
    p6m_view_default(&M.view);
    M.view.anim = -1; M.playing = 0;
    M.preset = 0; p6m_view_preset(&M.view, 0);           /* front */
    M.view.dist = p6m_view_fit(&M.model, &M.view, MD_VW - 8, MD_H - 8);
    snprintf(M.selpath, sizeof M.selpath, "%s", path);
    snprintf(M.msg, sizeof M.msg, "%s: %u v, %u tri, %u mat, %u tex, %u huesos, %u anim",
             M.names[i], M.model.nv, M.model.nt, M.model.nmats, M.model.ntex, M.model.nbones, M.model.nanims);
    (void)l;
}
/* The folder the user chose is kept in <root>/models_dir.txt. */
static char g_models_cfg[760];
static void models_set_dir(const char *dir) {
    if (g_models_cfg[0] && dir && *dir) {
        FILE *f = fopen(g_models_cfg, "w");
        if (f) { fputs(dir, f); fclose(f); }
    }
    snprintf(g_models_dir, sizeof g_models_dir, "%s", dir && *dir ? dir : ".");
    M.sel = -1; M.first = 0; M.msg[0] = 0;
    if (M.loaded) { p6m_model_free(&M.model); M.loaded = 0; }
    models_scan();
}
static void models_open(pes6_launcher *l) {
    l->page = 8;
    if (l->io_root[0]) snprintf(g_models_cfg, sizeof g_models_cfg, "%s/models_dir.txt", l->io_root);
    if (!g_models_dir[0] && g_models_cfg[0]) {
        FILE *f = fopen(g_models_cfg, "r");
        if (f) { if (fgets(g_models_dir, sizeof g_models_dir, f)) g_models_dir[strcspn(g_models_dir, "\r\n")] = 0; fclose(f); }
    }
    if (!g_models_dir[0] || !fb_is_dir(g_models_dir)) {
        const char *ir = l->io_root[0] ? l->io_root : ".";
        char sub[800];
        snprintf(sub, sizeof sub, "%s/models", ir);
        snprintf(g_models_dir, sizeof g_models_dir, "%s", fb_is_dir(sub) ? sub : ir);
        M.sel = -1; M.first = 0;
    }
    models_scan();
    M.first = 0;
}
static void models_convert(pes6_launcher *l) {
    (void)l;
    if (!M.loaded) { snprintf(M.msg, sizeof M.msg, "Sin modelo cargado"); return; }
    char out[1700]; snprintf(out, sizeof out, "%s", M.selpath);
    char *dot = strrchr(out, '.');
    if (dot && !strcasecmp(dot, ".p6m")) { snprintf(M.msg, sizeof M.msg, "Ya es P6M"); return; }
    if (dot) snprintf(dot, sizeof out - (size_t)(dot - out), ".p6m"); else snprintf(out + strlen(out), sizeof out - strlen(out), ".p6m");
    char err[160] = "";
    if (p6m_file_save(out, &M.model, err, sizeof err) != 0) snprintf(M.msg, sizeof M.msg, "%s", err);
    else { snprintf(M.msg, sizeof M.msg, "Convertido a P6M: %s", strrchr(out, '/') ? strrchr(out, '/') + 1 : out); models_scan(); }
}
static void models_pointer_down(pes6_launcher *l, float tx, float ty) {
    (void)l;
    const float x = tx * CW, y = ty * CH - EY;
    M.drag = y >= MD_Y && y <= MD_Y + MD_H ? (x >= MD_VX && x <= MD_VX + MD_VW ? 1 : x >= MD_M && x <= MD_M + MD_LW ? 2 : 0) : 0;
    M.lx = x; M.ly = y;
}
static void models_pointer_drag(pes6_launcher *l, float tx, float ty) {
    (void)l;
    if (!M.drag) return;
    const float x = tx * CW, y = ty * CH - EY;
    if (M.drag == 2) {                                  /* the list follows the finger */
        const int rows_moved = (int)((M.ly - y) / MD_ROW);
        if (rows_moved) {
            M.first += rows_moved;
            if (M.first > M.n - MD_ROWS) M.first = M.n - MD_ROWS;
            if (M.first < 0) M.first = 0;
            M.ly -= rows_moved * MD_ROW;
        }
        return;
    }
    M.view.yaw += (x - M.lx) * 0.7f;
    M.view.pitch += (y - M.ly) * 0.7f;
    if (M.view.pitch < -89) M.view.pitch = -89; if (M.view.pitch > 89) M.view.pitch = 89;
    M.lx = x; M.ly = y;
}
static const char *view_mode_name(int m) {
    return m == P6M_VIEW_SOLID ? "Solido" : m == P6M_VIEW_TEXTURE ? "Textura" : m == P6M_VIEW_WIRE ? "Wireframe" :
           m == P6M_VIEW_NORMALS ? "Normales" : m == P6M_VIEW_SKELETON ? "Esqueleto" : "UV";
}
static void models_button(uint32_t *px, float x, float y, float w, float h, const char *label, int gold) {
    gold_bar(px, x, y, w, h, gold);
    const uint32_t ink = gold ? GOLD_INK : GOLD_TXT;
    text_draw(px, x + (w - text_width(label, &LABEL)) / 2, y + (h - LABEL.cap) / 2, label, &LABEL, ink, ink, 0);
}
static void models_draw(const pes6_launcher *l, uint32_t *px) {
    static const font_style PAGE = { 12, 0.86f, 0.0f, 0.40f, 0.2f, 0 };
    header(px, "");
    at(0, EY);
    text_draw(px, 150, 16, L("3D models", "Modelos 3D"), &PAGE, RAW(255, 248, 232), RAW(236, 222, 190), 0);
    /* folder and files */
    rrect(px, MD_M, MD_Y, MD_LW, MD_H, 6, 0, RAW(14, 13, 11), 0.94f);
    gold_bar(px, MD_M + 6, MD_Y + 6, MD_LW - 12, 28, 1);
    icon_blit(px, IC_DATA, MD_M + 14, MD_Y + 12, 16, GOLD_INK);
    text_draw(px, MD_M + 36, MD_Y + 6 + (28 - LABEL.cap) / 2, L("Choose folder", "Elegir carpeta"), &LABEL, GOLD_INK, GOLD_INK, 0);
    const char *folder = strrchr(g_models_dir, '/');
    text_marquee(px, MD_M + 8, MD_Y + 42, MD_LW - 16, folder && folder[1] ? folder + 1 : g_models_dir, &HELP, RAW(150, 140, 100));
    for (int i = 0; i < MD_ROWS && M.first + i < M.n; i++) {
        const int k = M.first + i;
        const float y = MD_ROW0 + i * MD_ROW;
        if (k == M.sel) {
            rrect(px, MD_M + 6, y, MD_LW - 12, MD_ROW - 1, 4, 0, RAW(240, 215, 45), 0.22f);
            rrect(px, MD_M + 6, y, MD_LW - 12, MD_ROW - 1, 4, 0.8f, GOLD_HI, 1);
        }
        text_marquee(px, MD_M + 14, y + (MD_ROW - LABEL.cap) / 2, MD_LW - 26, M.names[k], &LABEL, k == M.sel ? GOLD_TXT : CREAM);
    }
    if (!M.n) text_draw(px, MD_M + 8, MD_ROW0 + 4, L("No models here", "No hay modelos aquí"), &HELP, CREAM, CREAM, 0);
    /* viewer */
    rrect(px, MD_VX, MD_Y, MD_VW, MD_H, 6, 0, RAW(42, 46, 54), 1);
    if (M.loaded) {                                         /* rendered at the screen's resolution */
        const int w = (MD_VW - 8) * K, h = (MD_H - 8) * K;
        if (!M.buf || M.bw != w || M.bh != h) { free(M.buf); M.buf = malloc((size_t)w * h * 4); M.bw = w; M.bh = h; }
        if (M.playing && M.view.anim >= 0 && (uint32_t)M.view.anim < M.model.nanims) {
            static int tick; tick++;
            if (tick % 2 == 0) p6m_view_advance(&M.view, &M.model, 1.0f / 30.0f);
        }
        if (M.buf) {
            p6m_view_render(&M.model, &M.view, M.buf, w, h);
            const int x0 = (int)((MD_VX + 4 + OX) * K), y0 = (int)((MD_Y + 4 + OY) * K);
            for (int j = 0; j < h && y0 + j < BH; j++)
                memcpy(&px[(y0 + j) * BW + x0], M.buf + j * w, (size_t)(x0 + w <= BW ? w : BW - x0) * 4);
        }
        if (!M.panel) text_draw(px, MD_VX + 10, MD_Y + MD_H - 14, L("Drag to turn", "Arrastra para girar"), &HELP, CREAM, CREAM, 0);
    } else {
        icon_blit(px, IC_DATA, MD_VX + MD_VW / 2 - 24, MD_Y + 40, 48, RAW(150, 130, 50));
        const char *t = M.n ? L("Touch a file to see it", "Toca un archivo para verlo")
                            : L("Choose the folder that holds your models", "Elige la carpeta donde están tus modelos");
        text_draw(px, MD_VX + (MD_VW - text_width(t, &LABEL)) / 2, MD_Y + 104, t, &LABEL, CREAM, CREAM, 0);
        if (!M.n) models_button(px, MD_PICK_X, MD_PICK_Y, 140, 30, L("Choose folder", "Elegir carpeta"), 1);
    }
    if (M.panel && M.loaded) {
        rrect(px, MD_VX + 4, MD_Y + 4, MD_VW - 8, MD_H - 8, 4, 0, RAW(8, 10, 14), 0.88f);
        float ty = MD_Y + 10;
        char line[128];
        snprintf(line, sizeof line, "V %u  T %u  M %u  TEX %u  B %u  A %u", M.model.nv, M.model.nt, M.model.nmats,
                 M.model.ntex, M.model.nbones, M.model.nanims);
        text_draw(px, MD_VX + 10, ty, line, &HELP, CREAM, CREAM, 0); ty += 14;
        if (M.panel == 1) {
            snprintf(line, sizeof line, "Materiales (%u):", M.model.nmats); text_draw(px, MD_VX + 10, ty, line, &HELP, GOLD_HI, GOLD_HI, 0); ty += 12;
            for (uint32_t i = 0; i < M.model.nmats && i < 8; i++, ty += 11) {
                snprintf(line, sizeof line, "%u %s tex=%d a=%d/%d", i, M.model.mats[i].name, M.model.mats[i].tex,
                         M.model.mats[i].atest, M.model.mats[i].atest_ref);
                text_draw(px, MD_VX + 10, ty, line, &HELP, CREAM, CREAM, 0);
            }
            for (uint32_t i = 0; i < M.model.ntex && ty < MD_Y + MD_H - 14; i++, ty += 11) {
                snprintf(line, sizeof line, "TEX %u: %dx%d RGBA", i, M.model.tex[i].w, M.model.tex[i].h);
                text_draw(px, MD_VX + 10, ty, line, &HELP, CREAM, CREAM, 0);
            }
        } else if (M.panel == 2) {
            snprintf(line, sizeof line, "Huesos (%u)  Morphs (%u):", M.model.nbones, M.model.nmorph);
            text_draw(px, MD_VX + 10, ty, line, &HELP, GOLD_HI, GOLD_HI, 0); ty += 12;
            for (uint32_t i = 0; i < M.model.nbones && i < 10; i++, ty += 11) {
                snprintf(line, sizeof line, "%u %s padre=%d", i, M.model.bones[i].name,
                         M.model.bones[i].parent == 0xFFFFFFFFu ? -1 : (int)M.model.bones[i].parent);
                text_draw(px, MD_VX + 10, ty, line, &HELP, CREAM, CREAM, 0);
            }
            for (uint32_t i = 0; i < M.model.nmorph && ty < MD_Y + MD_H - 25; i++, ty += 22) {
                snprintf(line, sizeof line, "MORPH %s: %u verts", M.model.morph[i].name, M.model.morph[i].count);
                text_draw(px, MD_VX + 10, ty, line, &HELP, CREAM, CREAM, 0);
                if (M.model.morph[i].count) {
                    snprintf(line, sizeof line, "  V0=(%.1f,%.1f,%.1f)", M.model.morph[i].dv[0], M.model.morph[i].dv[1], M.model.morph[i].dv[2]);
                    text_draw(px, MD_VX + 10, ty + 11, line, &HELP, CREAM, CREAM, 0);
                }
            }
        } else {
            snprintf(line, sizeof line, "Animaciones (%u):", M.model.nanims); text_draw(px, MD_VX + 10, ty, line, &HELP, GOLD_HI, GOLD_HI, 0); ty += 12;
            for (uint32_t i = 0; i < M.model.nanims && i < 8; i++, ty += 12) {
                snprintf(line, sizeof line, "%u %s dur=%.2f canales=%u", i, M.model.anims[i].name, M.model.anims[i].duration, M.model.anims[i].nch);
                text_draw(px, MD_VX + 10, ty, line, &HELP, CREAM, CREAM, 0);
            }
            snprintf(line, sizeof line, "Vista: %s  Modo: %s", view_mode_name(M.view.mode),
                     M.view.anim < 0 ? "reposo" : "anim"); text_draw(px, MD_VX + 10, ty + 6, line, &HELP, CREAM, CREAM, 0);
        }
    }
    /* bottom bar: without a model only Back answers */
    const char *top[8] = { L("View", "Vista"), L("Mode", "Modo"), L("Data", "Datos"), L("Animate", "Animar"), "Zoom -", "Zoom +",
                           L("Convert", "Convertir"), L("\x03 Back", "\x03 Atrás") };
    static const char *const VIEW_ES[4] = { "Frente", "Lado", "Arriba", "Atrás" }, *const VIEW_EN[4] = { "Front", "Side", "Top", "Back" };
    for (int i = 0; i < 8; i++) {
        const float x = MD_M + i * (MD_BW + MD_BGAP);
        const char *val = !M.loaded ? NULL : i == 0 ? L(VIEW_EN[M.preset], VIEW_ES[M.preset]) : i == 1 ? view_mode_name(M.view.mode) : NULL;
        gold_bar(px, x, MD_BY, MD_BW, MD_BH, 0);
        const uint32_t ink = M.loaded || i == 7 ? GOLD_TXT : RAW(100, 92, 50);
        text_draw(px, x + (MD_BW - text_width(top[i], &HELP)) / 2, MD_BY + (val ? 6 : (MD_BH - HELP.cap) / 2), top[i], &HELP, ink, ink, 0);
        if (val) {
            const float tw = fminf(text_width(val, &VALUE), MD_BW - 4);
            text_marquee(px, x + (MD_BW - tw) / 2, MD_BY + 17, tw, val, &VALUE, ink);
        }
    }
    if (M.msg[0] && !M.panel) {                             /* inside the viewer, above the model */
        char sp[200]; md_fit(sp, sizeof sp, M.msg, MD_VW - 20, &HELP);
        text_draw(px, MD_VX + 10, MD_Y + 8, sp, &HELP, CREAM, CREAM, 0);
    }
    (void)l;
}
static void models_next_mode(void) {
    const int m = M.view.mode;
    M.view.mode = m == P6M_VIEW_TEXTURE ? P6M_VIEW_SOLID : m == P6M_VIEW_SOLID ? P6M_VIEW_WIRE :
                  m == P6M_VIEW_WIRE ? P6M_VIEW_NORMALS : m == P6M_VIEW_NORMALS ? P6M_VIEW_SKELETON :
                  m == P6M_VIEW_SKELETON ? P6M_VIEW_UV : P6M_VIEW_TEXTURE;
}
static int models_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    const float lx = x, ly = y - EY;
    if (pressed & BTN_CIRCLE) { l->page = 0; return -1; }
    if (pressed & BTN_UP) {
        if (M.n) { M.sel = (M.sel + M.n - 1) % M.n; models_load(l, M.sel); if (M.sel < M.first) M.first = M.sel; }
        return -1;
    }
    if (pressed & BTN_DOWN) {
        if (M.n) { M.sel = (M.sel + 1) % M.n; models_load(l, M.sel); if (M.sel >= M.first + MD_ROWS) M.first = M.sel - MD_ROWS + 1; }
        return -1;
    }
    if (pressed & BTN_CROSS) { models_load(l, M.sel); return -1; }
    if (pressed & BTN_LEFT) { M.view.yaw -= 15; return -1; }
    if (pressed & BTN_RIGHT) { M.view.yaw += 15; return -1; }
    if (pressed & BTN_TRIANGLE) { M.preset = 0; p6m_view_preset(&M.view, 0); return -1; }
    if (pressed & BTN_SQUARE) { models_next_mode(); return -1; }
    if (tap) {
        if (inside(lx, ly, MD_M + 6, MD_Y + 6, MD_LW - 12, 28, 3) ||
            (!M.n && inside(lx, ly, MD_PICK_X, MD_PICK_Y, 140, 30, 3))) { fb_open(l, 4); return -1; }
        if (lx >= MD_M && lx <= MD_M + MD_LW && ly >= MD_ROW0 && ly < MD_ROW0 + MD_ROWS * MD_ROW) {
            const int row = (int)((ly - MD_ROW0) / MD_ROW) + M.first;
            if (row >= 0 && row < M.n) models_load(l, row);
            return -1;
        }
        if (ly >= MD_BY && ly <= MD_BY + MD_BH + 4 && lx >= MD_M) {
            const int b = (int)((lx - MD_M) / (MD_BW + MD_BGAP));
            if (b == 7) { l->page = 0; return -1; }
            if (b < 0 || b > 6 || !M.loaded) return -1;
            switch (b) {
            case 0: M.preset = (M.preset + 1) % 4; p6m_view_preset(&M.view, M.preset);
                    M.view.dist = p6m_view_fit(&M.model, &M.view, MD_VW - 8, MD_H - 8); break;
            case 1: models_next_mode(); break;
            case 2: M.panel = (M.panel + 1) % 4; break;
            case 3:
                if (!M.model.nanims) snprintf(M.msg, sizeof M.msg, "%s", L("No animations", "Sin animaciones"));
                else if (M.view.anim < 0) { M.view.anim = 0; M.view.time = 0; M.playing = 1; }
                else { if ((uint32_t)++M.view.anim >= M.model.nanims) { M.view.anim = -1; M.playing = 0; } M.view.time = 0; }
                break;
            case 4: M.view.dist *= 1.22f; if (M.view.dist > 12.0f) M.view.dist = 12.0f; break;
            case 5: M.view.dist *= 0.82f; if (M.view.dist < 0.3f) M.view.dist = 0.3f; break;
            case 6: models_convert(l); break;
            }
            return -1;
        }
    }
    return -1;
}

static void notice_draw(const pes6_launcher *l, uint32_t *px) {
    for (size_t i = 0, n = (size_t)BW * (size_t)BH; i < n; i++)       /* the page, dimmed */
        px[i] = ((px[i] >> 2) & 0x003F3F3Fu) | 0xFF000000u;
    float y, h, by;
    notice_box(l, &y, &h, &by);
    at(EX, EY);
    rrect2(px, N_X, y, N_W, h, 7, 0, RAW(18, 16, 8), RAW(0, 0, 0), 0.98f);
    rrect(px, N_X, y, N_W, h, 7, 1.0f, RAW(210, 180, 35), 0.9f);
    rrect2(px, N_X + 8, y + 8, N_W - 16, 22, 4, 0, GOLD_HI, GOLD_LO, 1);
    text_draw(px, N_X + (N_W - text_width(l->ntitle, &LABEL)) / 2, y + 8 + (22 - LABEL.cap) / 2, l->ntitle, &LABEL,
              GOLD_INK, GOLD_INK, 0);
    char lines[N_LINES][128];
    const int n = notice_lines(l->nbody, N_W - 32, lines);
    for (int i = 0; i < n; i++) text_draw(px, N_X + 16, y + 38 + i * N_LINE, lines[i], &HELP, CREAM, CREAM, 0);
    if (l->notice == NOTICE_CHANNEL) {
        const char *t[3] = { L("Stable", "Estable"), "Beta", L("Back", "Atrás") };
        for (int i = 0; i < 3; i++)
            page_button(px, notice_btn_x(l, i), by, N_BTN_W, N_BTN_H, t[i], l->nsel == i, 1);
    } else if (l->notice == NOTICE_DOWNLOAD) {
        page_button(px, notice_btn_x(l, 0), by, N_BTN_W, N_BTN_H, L("Download", "Descargar"), l->nsel == 0, 1);
        page_button(px, notice_btn_x(l, 1), by, N_BTN_W, N_BTN_H, L("Cancel", "Cancelar"), l->nsel == 1, 1);
    } else {
        page_button(px, notice_btn_x(l, 0), by, N_BTN_W, N_BTN_H,
                    l->notice == NOTICE_WAIT ? L("Cancel", "Cancelar") : L("OK", "Aceptar"), 1, 1);
    }
}

static int notice_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y) {
    const int kind = l->notice, n = notice_buttons(l);
    int act = -1;                                            /* the button pressed */
    if (tap) {
        float ny, h, by;
        notice_box(l, &ny, &h, &by);
        for (int i = 0; i < n; i++)
            if (inside(x - EX, y - EY, notice_btn_x(l, i), by, N_BTN_W, N_BTN_H, 4)) act = i;
    }
    if (pressed & BTN_LEFT) l->nsel = (l->nsel + n - 1) % n;
    if (pressed & BTN_RIGHT) l->nsel = (l->nsel + 1) % n;
    if (pressed & BTN_CROSS) act = l->nsel;
    if (pressed & BTN_CIRCLE) act = n - 1;                   /* the last one is the way back */
    if (act < 0) return -1;
    l->notice = NOTICE_NONE;
    if (kind == NOTICE_CHANNEL) {
        if (act > 1) return -1;                              /* Back: asked again next time */
        l->s->channel = act ? CHANNEL_BETA : CHANNEL_STABLE;
        return act ? PES6_LAUNCHER_CHECK_BETA : PES6_LAUNCHER_CHECK_STABLE;
    }
    return kind == NOTICE_DOWNLOAD && act == 0 ? PES6_LAUNCHER_DOWNLOAD : -1;
}

static void page_draw(const pes6_launcher *l, uint32_t *px);
static void models_draw(const pes6_launcher *l, uint32_t *px);
static void home_draw(const pes6_launcher *l, uint32_t *px);
static int models_update(pes6_launcher *l, uint32_t pressed, int tap, float x, float y);

void pes6_launcher_draw(const pes6_launcher *l, uint32_t *px, int scale) {
    K = scale < 1 ? 1 : scale > PES6_LAUNCHER_MAX_SCALE ? PES6_LAUNCHER_MAX_SCALE : scale;
    at(0, 0);
    const uint32_t *bg = backdrop(l->page != 0);
    if (bg) memcpy(px, bg, sizeof(uint32_t) * (size_t)BW * (size_t)BH);
    page_draw(l, px);
    if (l->notice) notice_draw(l, px);
}

static void page_draw(const pes6_launcher *l, uint32_t *px) {
    if (l->page == 9) { boots_draw(l, px); return; }
    if (l->page == 8) { models_draw(l, px); return; }
    if (l->page == 7) { fb_draw(l, px); return; }
    if (l->page == 6) { conv_draw(l, px); return; }
    if (l->page == 5) { about_draw(l, px); return; }
    if (l->page == 4) { padmap_draw(l, px); return; }
    if (l->page == 3) { online_draw(l, px); return; }
    if (l->page == 2) { patches_draw(l, px); return; }
    if (l->page) { controls_draw(l, px); return; }
    home_draw(l, px);
}

/* The hub and its windows are painted again only when something in them changes (or a long text
 * is sliding): painting them on every frame is what made the menu slow. */
static void home_draw(const pes6_launcher *l, uint32_t *px) {
    static uint32_t *page;
    static int page_k, valid;
    static struct { pes6_launcher l; pes6_settings s; int lang; char iso[256], help[256]; } was, now;
    memset(&now, 0, sizeof now);
    memcpy(&now.l, l, sizeof now.l);
    memcpy(&now.s, l->s, sizeof now.s);
    now.lang = pes6_lang;
    if (l->iso) snprintf(now.iso, sizeof now.iso, "%s", l->iso);
    if (l->iso_help) snprintf(now.help, sizeof now.help, "%s", l->iso_help);
    if (page_k != STAMP) {
        free(page);
        page = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        page_k = page ? STAMP : 0;
        valid = 0;
    }
    if (page && valid && !memcmp(&was, &now, sizeof was)) {
        memcpy(px, page, sizeof(uint32_t) * (size_t)BW * (size_t)BH);
        return;
    }
    g_moving = 0;
    if (l->cat) cat_draw(l, px); else hub_draw(l, px);
    if (page) { memcpy(page, px, sizeof(uint32_t) * (size_t)BW * (size_t)BH); memcpy(&was, &now, sizeof was); valid = !g_moving; }
}

/* ---- the touch controls' editor ------------------------------------------------------------ */

static const struct { const char *en, *es; float x, w; } EDITOR_BTN[PES6_EDITOR_BUTTONS] = {
    { "-", "-", 220, 30 }, { "+", "+", 256, 30 }, { "Reset", "Restablecer", 292, 100 }, { "Done", "Listo", 398, 46 },
};
#define EDITOR_BTN_Y 12
#define EDITOR_BTN_H 22

void pes6_launcher_draw_editor(uint32_t *px, int scale, const char *help, int focus) {
    K = scale < 1 ? 1 : scale > PES6_LAUNCHER_MAX_SCALE ? PES6_LAUNCHER_MAX_SCALE : scale;
    at(0, 0);
    const uint32_t *bg = backdrop(1);
    if (bg) memcpy(px, bg, sizeof(uint32_t) * (size_t)BW * (size_t)BH);
    header(px, L("Edit", "Editar"));
    at(EX, 0);                                            /* the editor's bar stays centred */
    for (int i = 0; i < PES6_EDITOR_BUTTONS; i++) {
        const float x = EDITOR_BTN[i].x, w = EDITOR_BTN[i].w;
        const int lit = i == focus || i == PES6_EDITOR_DONE;
        gold_bar(px, x, EDITOR_BTN_Y, w, EDITOR_BTN_H, lit);
        const char *label = L(EDITOR_BTN[i].en, EDITOR_BTN[i].es);
        const uint32_t ink = lit ? GOLD_INK : GOLD_TXT;
        text_draw(px, x + (w - text_width(label, &VALUE)) / 2, EDITOR_BTN_Y + (EDITOR_BTN_H - VALUE.cap) / 2, label,
                  &VALUE, ink, ink, 0);
    }
    if (help && help[0]) {
        const float w = text_width(help, &HELP) + 16, x = 456 - w;
        rrect(px, x, 40, w, 16, 4, 0, RAW(0, 0, 0), 0.85f);
        rrect(px, x, 40, w, 16, 4, 0.7f, RAW(210, 180, 35), 0.8f);
        text_draw(px, x + 8, 40 + (16 - HELP.cap) / 2, help, &HELP, CREAM, CREAM, 0);
    }
}

int pes6_launcher_editor_hit(float tx, float ty) {
    const float x = tx * CW - EX, y = ty * CH;
    for (int i = 0; i < PES6_EDITOR_BUTTONS; i++)
        if (x >= EDITOR_BTN[i].x - 3 && x < EDITOR_BTN[i].x + EDITOR_BTN[i].w + 3 &&
            y >= EDITOR_BTN_Y - 6 && y < EDITOR_BTN_Y + EDITOR_BTN_H + 6) return i;
    return -1;
}

static void controls_open(pes6_launcher *l) {
    l->page = 1;
    l->ctl_sel = l->s->controls;
    l->scroll = 0;
}

int pes6_launcher_update(pes6_launcher *l, uint32_t buttons, int tap, float tx, float ty) {
    uint32_t pressed = buttons & ~l->held;
    l->held = buttons;
    if (l->notice) return notice_update(l, pressed, tap, tx * CW, ty * CH);
    if (tap && l->page && l->page != 8 &&     /* el visor y las ventanas llevan su propio Atras */
        inside(tx * CW - 2 * EX, ty * CH - 2 * EY, BACK_BTN_X, BACK_BTN_Y, BACK_BTN_W, BACK_BTN_H, 5)) {
        pressed |= BTN_CIRCLE;                            /* the Back button, as circle */
        tap = 0;
    }
    if (l->conv_running) {
        conv_progress(l);
        if (l->conv_running) return -1;
    }
    if (l->page == 9) return boots_update(l, pressed, tap, tx * CW, ty * CH);
    if (l->page == 8) return models_update(l, pressed, tap, tx * CW, ty * CH);
    if (l->page == 7) return fb_update(l, pressed, tap, tx * CW, ty * CH);
    if (l->page == 6) return conv_update(l, pressed, tap, tx * CW, ty * CH);
    if (l->page == 5) return about_update(l, pressed, tap, tx * CW, ty * CH);
    if (l->page == 4) return padmap_update(l, pressed, tap, tx * CW, ty * CH);
    if (l->page == 3) return online_update(l, pressed, tap, tx * CW, ty * CH);
    if (l->page == 2) return patches_update(l, pressed, tap, tx * CW, ty * CH);
    if (l->page) return controls_update(l, buttons, pressed, tap, tx * CW, ty * CH);
    return l->cat ? cat_update(l, pressed, tap, tx * CW, ty * CH) : hub_update(l, pressed, tap, tx * CW, ty * CH);
}

void pes6_launcher_window_point(float x, float y, int win_w, int win_h, float *tx, float *ty) {
    int w = win_w, h = win_w * CH / CW;
    if (h > win_h) { h = win_h; w = win_h * CW / CH; }
    *tx = (x - (float)(win_w - w) / 2) / (float)(w ? w : 1);
    *ty = (y - (float)(win_h - h) / 2) / (float)(h ? h : 1);
}
