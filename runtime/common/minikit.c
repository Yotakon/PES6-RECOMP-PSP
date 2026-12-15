/* PES6PORT -- the 2D mini-kits of the strip screen (docs/45): Kitserver 6's polygons drawn from the
 * mod's kit PNG at the screen's own resolution, not through a 128x128 game texture. */
#include "minikit.h"
#include "minikit_data.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t *out; int stride, w, h; float sx, sy; } canvas;

static int in_list(const unsigned char *l, size_t n, int m) {
    for (size_t i = 0; i < n; i++) if (l[i] == m) return 1;
    return 0;
}

/* kserv.cfg: wide-backs 0, narrow-backs 1, squashed-with-logo 2, any other 3; no model: 0. */
static int template_of(int model) {
    static const unsigned char wide[] = { 0, 1, 2, 3, 4, 9, 10, 11, 12, 13, 14, 15, 17, 24, 26, 34, 36, 37, 38, 39,
        44, 51, 55, 57, 59, 60, 62, 64, 77, 78, 80, 86, 87, 88, 93, 94, 100, 101, 102, 103, 104, 105, 106, 107, 114 };
    static const unsigned char squashed[] = { 18, 19, 20, 21, 49, 54, 61, 68, 69, 70, 74, 91, 115, 116, 117, 118,
        124, 125, 126, 127, 128, 129, 132, 134, 137, 138, 139, 140, 146, 147, 148 };
    if (model < 0 || in_list(wide, sizeof wide, model)) return 0;
    if (model == 8) return 1;
    return in_list(squashed, sizeof squashed, model) ? 2 : 3;
}

/* (u, v) in texels of a 512x256 kit -> the image at its own size, bilinear, opaque. */
typedef struct { float u0, u1, v0, v1; } uvbox;
/* Sampling stays inside the polygon's own part of the kit (u0..u1, v0..v1): the next part of the
 * atlas does not bleed into its edge. */
static int g_wedge;                                  /* shorts of templates 0-1: skip the kit's black corner wedges */
static uint32_t sample_at(const pes6_img *t, float u, float v, const uvbox *b);
static uint32_t sample(const pes6_img *t, float u, float v, const uvbox *b) {
    return sample_at(t, u, g_wedge && v > 243.0f && ((u > 9.0f && u < 28.0f) || (u > 147.0f && u < 168.0f)) ? 243.0f : v, b);      /* the hem's last row, held */
}
static uint32_t sample_at(const pes6_img *t, float u, float v, const uvbox *b) {
    const float fx = (float)t->w / 512.0f, fy = (float)t->h / 256.0f;
    float x = u * fx, y = v * fy;
    const float xl = b->u0 * fx + 0.5f, xh = b->u1 * fx - 0.5f, yl = b->v0 * fy + 0.5f, yh = b->v1 * fy - 0.5f;
    x = (xl < xh ? (x < xl ? xl : x > xh ? xh : x) : x) - 0.5f;
    y = (yl < yh ? (y < yl ? yl : y > yh ? yh : y) : y) - 0.5f;
    x = x < 0 ? 0 : x > (float)(t->w - 1) ? (float)(t->w - 1) : x;
    y = y < 0 ? 0 : y > (float)(t->h - 1) ? (float)(t->h - 1) : y;
    const int x0 = (int)x, y0 = (int)y, x1 = x0 + 1 < t->w ? x0 + 1 : x0, y1 = y0 + 1 < t->h ? y0 + 1 : y0;
    const float ax = x - (float)x0, ay = y - (float)y0;
    uint32_t out = 0xFF000000u;
    for (int s = 0; s < 24; s += 8) {
        const float a = (float)((t->px[y0 * t->w + x0] >> s) & 0xFF), b = (float)((t->px[y0 * t->w + x1] >> s) & 0xFF);
        const float c = (float)((t->px[y1 * t->w + x0] >> s) & 0xFF), d = (float)((t->px[y1 * t->w + x1] >> s) & 0xFF);
        out |= (uint32_t)((a + (b - a) * ax) * (1 - ay) + (c + (d - c) * ax) * ay + 0.5f) << s;
    }
    return out;
}

static void tri(const canvas *cv, const pes6_img *t, float dx, const int16_t *a, const int16_t *b, const int16_t *c) {
    const int16_t *q[3] = { a, b, c };
    float X[3], Y[3];
    for (int i = 0; i < 3; i++) {
        X[i] = ((float)q[i][0] + dx + 3.0f) * cv->sx;
        Y[i] = (float)q[i][1] * cv->sy;
    }
    uvbox bx = { 1e9f, -1e9f, 1e9f, -1e9f };
    for (int i = 0; i < 3; i++) {
        bx.u0 = fminf(bx.u0, q[i][2]); bx.u1 = fmaxf(bx.u1, q[i][2]);
        bx.v0 = fminf(bx.v0, q[i][3]); bx.v1 = fmaxf(bx.v1, q[i][3]);
    }
    const float den = (Y[1] - Y[2]) * (X[0] - X[2]) + (X[2] - X[1]) * (Y[0] - Y[2]);
    if (fabsf(den) < 1e-6f) return;
    const int x0 = (int)fmaxf(0, floorf(fminf(X[0], fminf(X[1], X[2]))));
    const int x1 = (int)fminf((float)(cv->w - 1), ceilf(fmaxf(X[0], fmaxf(X[1], X[2]))));
    const int y0 = (int)fmaxf(0, floorf(fminf(Y[0], fminf(Y[1], Y[2]))));
    const int y1 = (int)fminf((float)(cv->h - 1), ceilf(fmaxf(Y[0], fmaxf(Y[1], Y[2]))));
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            const float px = (float)x + 0.5f, py = (float)y + 0.5f;
            const float l0 = ((Y[1] - Y[2]) * (px - X[2]) + (X[2] - X[1]) * (py - Y[2])) / den;
            const float l1 = ((Y[2] - Y[0]) * (px - X[2]) + (X[0] - X[2]) * (py - Y[2])) / den;
            const float l2 = 1.0f - l0 - l1;
            if (l0 < -0.001f || l1 < -0.001f || l2 < -0.001f) continue;
            cv->out[y * cv->stride + x] = sample(t, l0 * q[0][2] + l1 * q[1][2] + l2 * q[2][2],
                                                    l0 * q[0][3] + l1 * q[1][3] + l2 * q[2][3], &bx);
        }
}

static void strip(const canvas *cv, const pes6_img *t, float dx, const int16_t (*p)[4], int n) {
    for (int i = 0; i + 2 < n; i++) tri(cv, t, dx, p[i], p[i + 1], p[i + 2]);
}

/* A black outline about one canvas unit wide. */
static void line(const canvas *cv, float dx, const int16_t (*p)[2], int n) {
    const int thick = (int)(cv->sx + 0.5f) > 1 ? (int)(cv->sx + 0.5f) : 1;
    for (int i = 0; i + 1 < n; i++) {
        const float x0 = ((float)p[i][0] + dx + 3.0f) * cv->sx, y0 = (float)p[i][1] * cv->sy;
        const float x1 = ((float)p[i + 1][0] + dx + 3.0f) * cv->sx, y1 = (float)p[i + 1][1] * cv->sy;
        const int steps = (int)fmaxf(fabsf(x1 - x0), fabsf(y1 - y0)) + 1;
        for (int k = 0; k <= steps; k++) {
            const int cx = (int)(x0 + (x1 - x0) * (float)k / (float)steps) - thick / 2;
            const int cy = (int)(y0 + (y1 - y0) * (float)k / (float)steps) - thick / 2;
            for (int y = cy; y < cy + thick; y++)
                for (int x = cx; x < cx + thick; x++)
                    if (x >= 0 && y >= 0 && x < cv->w && y < cv->h) cv->out[y * cv->stride + x] = 0xFF000000u;
        }
    }
}

static void draw_at(uint32_t *out, int stride, int w, int h, int model,
                    const pes6_img *shirt, const pes6_img *shorts, const pes6_img *socks) {
    for (int y = 0; y < h; y++) memset(out + y * stride, 0, (size_t)w * 4);
    const canvas cv = { out, stride, w, h, (float)w / PES6_MINIKIT_CW, (float)h / PES6_MINIKIT_CH };
    const int t = template_of(model);
    const pes6_img *sh = shorts && shorts->px ? shorts : shirt, *so = socks && socks->px ? socks : shirt;
    strip(&cv, shirt, 0, MK_SLV_L[t], 4);
    strip(&cv, shirt, 0, MK_SLV_R[t], 4);
    line(&cv, 0, MK_O_SLV_L[t], 5);
    line(&cv, 0, MK_O_SLV_R[t], 5);
    strip(&cv, shirt, 0, MK_SHIRT_L[t], 6);          /* over the start of the sleeves */
    strip(&cv, shirt, 0, MK_SHIRT_R[t], 6);
    line(&cv, 0, MK_O_SHIRT[t], 8);
    /* The kits' own bottom rows (v 245-255) hold black corner wedges the hem is not meant to show. */
    int16_t s1[4][4], s2[4][4];
    memcpy(s1, MK_SHORTS[t], sizeof s1);
    memcpy(s2, MK_SHORTS2[t], sizeof s2);
    g_wedge = t < 2;
    strip(&cv, sh, 0, (const int16_t (*)[4])s1, 4);
    strip(&cv, sh, 0, (const int16_t (*)[4])s2, 4);
    g_wedge = 0;
    line(&cv, 0, MK_O_SHORTS[t], 5);
    line(&cv, 0, MK_O_SHORTS2[t], 5);
    /* Kitserver's template 3 reads the side of the sock here; its front, with the badge, is at v = 202. */
    const int dv = t == 3 ? -25 : 0;
    int16_t shin[4][4], foot[7][4];
    memcpy(shin, MK_SHIN[t], sizeof shin);
    memcpy(foot, MK_FOOT[t], sizeof foot);
    for (int i = 0; i < 4; i++) shin[i][3] = (int16_t)(shin[i][3] + dv);
    shin[1][0] = shin[3][0] = 50;                    /* the outline's edge: 51 bleeds past it */
    for (int i = 0; i < 7; i++) foot[i][3] = (int16_t)(foot[i][3] + dv);
    int16_t edge[10][2];                             /* the ankle step (x 52) stuck out of the sock: 50 */
    memcpy(edge, MK_O_SOCK[t], sizeof edge);
    for (int i = 0; i < 7; i++) if (foot[i][0] == 52) foot[i][0] = 50;
    for (int i = 0; i < 10; i++) if (edge[i][0] == 52) edge[i][0] = 50;
    for (int s = 0; s <= 32; s += 32) {              /* both socks: SOCK_SHIFT */
        if (t == 3) shin[2][2] = s ? 402 : 412;      /* Kitserver's right sock reads u 402 there (g_2Dkit_socks_shin_right) */
        strip(&cv, so, (float)s, (const int16_t (*)[4])shin, 4);
        for (int i = 1; i + 1 < 7; i++) tri(&cv, so, (float)s, foot[0], foot[i], foot[i + 1]);
        line(&cv, (float)s, (const int16_t (*)[2])edge, 10);
    }
}

/* Se dibuja al doble de tamaño y se reduce: los bordes diagonales (mangas, contornos) salen suavizados
 * en vez de dentados. El alfa es recto (color de los píxeles cubiertos, alfa = cobertura). */
void pes6_minikit_draw(uint32_t *out, int stride, int w, int h, int model,
                       const pes6_img *shirt, const pes6_img *shorts, const pes6_img *socks) {
    if (!out || !shirt || !shirt->px || w <= 0 || h <= 0) return;
    uint32_t *big = (uint32_t *)malloc((size_t)w * h * 4 * 4);
    if (!big) { draw_at(out, stride, w, h, model, shirt, shorts, socks); return; }
    draw_at(big, 2 * w, 2 * w, 2 * h, model, shirt, shorts, socks);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned n = 0, c[3] = { 0, 0, 0 };
            for (int k = 0; k < 4; k++) {
                const uint32_t q = big[(2 * y + k / 2) * 2 * w + 2 * x + k % 2];
                if (!(q >> 24)) continue;
                n++;
                for (int s = 0; s < 3; s++) c[s] += (q >> (8 * s)) & 0xFF;
            }
            out[y * stride + x] = n ? ((n * 255 / 4) << 24) | ((c[2] / n) << 16) | ((c[1] / n) << 8) | (c[0] / n) : 0;
        }
    free(big);
}
