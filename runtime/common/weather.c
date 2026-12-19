/* PES6PORT -- the match's weather. See weather.h and docs/52.
 *
 * The numbers of the rain and the snow are those of PES 6 PS2 (SLES-543.62): rain at 0x184A60 /
 * 0x185050, snow at 0x183F10 / 0x1845E0 / 0x184200. Units are the game's, y grows downwards and the
 * pitch is at y = 0. */
#include "weather.h"

#include "ge.h"
#include "stadiums.h"
#include "pes6_game.h"
/* rules.c holds the pointer of every hook (pes6_hooks.h) */
extern void (*psp_hook_scene3d_set_flags)(void);
void psp_orig_scene3d_set_flags(void);

#include <psprecomp/cpu.h>

#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* the match's configuration and the weather it ends up with */
#define CFG_WEATHER  0x08A2F3CFu     /* 0 clear, 1 rain, 2 snow, 3 random */
#define CFG_SEASON   0x08A2F3D0u     /* 0 summer, else winter */
#define CFG_MODE     0x08A2F415u     /* 0: exhibition */
#define RUN_WEATHER  0x089F5F75u

#define OVERCAST_PERCENT 15

enum { CLEAR, RAIN, SNOW, OVERCAST };

/* Written by the game's thread, read by the GE's: kind | heavy << 8. */
static volatile int g_now;

static struct { int rolled, kind, heavy, was_match, match_heavy; } R;

static int forced(int *kind, int *heavy) {
    const char *e = getenv("PES6_WEATHER");
    if (!e || !*e) return 0;
    *kind = !strncmp(e, "rain", 4) ? RAIN : !strncmp(e, "snow", 4) ? SNOW : OVERCAST;
    *heavy = strstr(e, "light") == NULL;
    return 1;
}

static void roll(int winter) {
    if (!forced(&R.kind, &R.heavy)) {
        const int r = rand() % 100;
        if (r < OVERCAST_PERCENT) R.kind = OVERCAST;
        else if (winter) R.kind = rand() & 1 ? SNOW : RAIN;
        else R.kind = rand() & 1 ? RAIN : CLEAR;   /* en verano tambien llueve (no nieva) */
        R.heavy = rand() & 1;
    }
    R.rolled = 1;
    fprintf(stderr, "[weather] %s exhibition: %s%s\n", winter ? "winter" : "summer",
            R.kind == RAIN ? "rain" : R.kind == SNOW ? "snow" : R.kind == OVERCAST ? "overcast" : "clear",
            R.kind == OVERCAST || R.kind == CLEAR ? "" : R.heavy ? ", heavy" : ", light");
}

/* The setter the match's loading calls with the configured weather. The menus and the loading keep
 * resetting that configuration, so the roll goes in here. En invierno nunca queda despejado; en
 * verano puede salir despejado, lluvia o cubierto (el PES 6 de PS2 tiene lluvia de verano). */
static void set_flags(void) {
    const int winter = psp_read8(CFG_SEASON) != 0;
    const int exhibition = psp_read8(CFG_MODE) == 0;
    int stadium_weather = 0;
    if (exhibition) {
        if (!R.rolled) roll(winter);
        const uint8_t w = R.kind == RAIN ? 1 : R.kind == SNOW ? 2 : 0;
        psp_cpu.r[5] = w;
        psp_write8(CFG_WEATHER, w);
        stadium_weather = w;
    } else {
        R.rolled = 0;
    }
    psp_orig_scene3d_set_flags();
    if (!exhibition) {
        const uint8_t cw = psp_read8(CFG_WEATHER);
        stadium_weather = cw == 1 ? 1 : cw == 2 ? 2 : 0;
    }
    pes6_stadiums_set_weather(stadium_weather);
}

void pes6_weather_frame(void) {
    static int seeded;
    if (!seeded) { srand((unsigned)time(NULL)); seeded = 1; }
    const uint32_t scene = pes6_scene();
    const int match = scene == PES6_SCENE_MATCH && pes6_game_ovl_loaded();

    if (R.was_match && scene == PES6_SCENE_MENU) R.rolled = R.was_match = 0;  /* the next one anew */

    if (!match) { if (scene != PES6_SCENE_MATCH) g_now = CLEAR; return; }
    if (!R.was_match) { R.was_match = 1; R.match_heavy = rand() & 1; }
    const int w = psp_read8(RUN_WEATHER);
    int kind = w == 1 ? RAIN : w == 2 ? SNOW : CLEAR, heavy = R.match_heavy;
    if (R.rolled && kind == (R.kind == OVERCAST ? CLEAR : R.kind)) { heavy = R.heavy; kind = R.kind; }
    g_now = kind | heavy << 8;
}

int pes6_weather_kind(void) { return g_now & 0xFF; }

/* ---- drawing (the GE's thread) ------------------------------------------- */

#define DROPS       72       /* 0x184A60: the rain at full */
#define FLAKES      42       /* 0x183F10: the snow's slots and its heavy count */
#define LIGHT_FLAKES 16      /* 0x184530 */

static struct {
    int kind, heavy;
    uint32_t vblank;
    float drop[DROPS][3], tail[DROPS][3];
    int varying, target, count, ramp, timer;     /* the rain's intensity (0x185670) */
    float flake[FLAKES][3];
    int delay[FLAKES];
    float wind[4][3], origin[3];
    unsigned seed;
} W = { .seed = 0x2545F491u };

static float rnd(float n) {
    W.seed ^= W.seed << 13; W.seed ^= W.seed >> 17; W.seed ^= W.seed << 5;
    return (float)(W.seed >> 8) * (1.0f / 16777216.0f) * n;
}

typedef struct { float pos[3], right[3], up[3], fwd[3]; } camera;

static void camera_from(const float *v, camera *c) {
    for (int j = 0; j < 3; j++) {
        c->pos[j] = -(v[j * 3] * v[9] + v[j * 3 + 1] * v[10] + v[j * 3 + 2] * v[11]);
        c->right[j] = v[j * 3];
        c->up[j] = -v[j * 3 + 1];             /* the game's view space: y down, z forward */
        c->fwd[j] = v[j * 3 + 2];
    }
}

/* 0x1857f0..0x185670: the two boxes, 7000 (far) and 2000 (near) ahead of the camera, never
 * aimed below the horizon (y grows down). */
static const float RAIN_AHEAD[2] = { 7000.0f, 2000.0f };
static const float RAIN_HALF[2][3] = { { 4000, 3800, 4000 }, { 1500, 1300, 1500 } };
static const float RAIN_VEL[3] = { 8, 160, 8 }, RAIN_TAIL[3] = { -9, -180, -9 };
enum { FAR_BOX, NEAR_BOX };

static void rain_box(const camera *c, int b, float centre[3]) {
    for (int j = 0; j < 3; j++) {
        const float f = j == 1 && c->fwd[1] > 0.0f ? 0.0f : c->fwd[j];
        centre[j] = c->pos[j] + f * RAIN_AHEAD[b];
    }
}

static int in_box(const camera *c, int b, const float *p) {
    float m[3];
    rain_box(c, b, m);
    return fabsf(p[0] - m[0]) <= RAIN_HALF[b][0] && fabsf(p[1] - m[1]) <= RAIN_HALF[b][1] &&
           fabsf(p[2] - m[2]) <= RAIN_HALF[b][2];
}

static void rain_tail(int i) {
    for (int j = 0; j < 3; j++) W.tail[i][j] = W.drop[i][j] + RAIN_TAIL[j];
}

/* 0x185050: a drop out of the far box or on the ground waits (1 in 4 a step) to start again at
 * the top of the near box; the PS2 picks with rand(1), which is always the near one. */
static void rain_step(const camera *c) {
    for (int i = 0; i < DROPS; i++) {
        float *p = W.drop[i];
        const int inside = in_box(c, FAR_BOX, p) && p[1] < 0.0f;
        if ((!inside || !in_box(c, NEAR_BOX, p)) && (int)rnd(4.0f) == 0) {
            float m[3];
            rain_box(c, NEAR_BOX, m);
            p[0] = m[0] + rnd(2.0f * RAIN_HALF[NEAR_BOX][0]) - RAIN_HALF[NEAR_BOX][0];
            p[2] = m[2] + rnd(2.0f * RAIN_HALF[NEAR_BOX][2]) - RAIN_HALF[NEAR_BOX][2];
            p[1] = m[1] - RAIN_HALF[NEAR_BOX][1];
        } else if (!inside && p[1] >= 0.0f) {      /* lies on the ground, no length */
            p[1] = 0.0f;
            memcpy(W.tail[i], p, sizeof W.tail[i]);
            continue;
        } else {
            for (int j = 0; j < 3; j++) p[j] += RAIN_VEL[j];
        }
        rain_tail(i);
    }
}

/* 0x185670: a varying rain goes between full and none, a drop more or less each 61 steps, and
 * turns round every 2 or 3 minutes. */
static void rain_ramp(void) {
    if (W.varying && --W.timer < 0) {
        W.timer = ((int)rnd(2.0f) + 2) * 3600;
        W.target = W.count == 0 ? DROPS : 0;
    }
    if (W.count == W.target) return;
    if (W.ramp < 60) { W.ramp++; return; }
    W.ramp = 0;
    W.count += W.target < W.count ? -1 : 1;
}

static void snow_origin(const camera *c, float o[3]) {
    o[0] = c->pos[0] + c->fwd[0] * 2200.0f - 800.0f;
    o[1] = c->pos[1] + c->fwd[1] * 2200.0f - 300.0f;
    o[2] = c->pos[2] + c->fwd[2] * 2200.0f - 800.0f;
    if (o[1] > -900.0f) o[1] = -900.0f;
}

static float wrap(float x, float n) { x = fmodf(x, n); return x < 0.0f ? x + n : x; }

/* 0x1845e0 */
static void snow_step(const camera *c, int most) {
    float o[3], shift[3];
    snow_origin(c, o);
    for (int j = 0; j < 3; j++) {                /* parallax as the camera moves */
        shift[j] = (W.origin[j] - o[j]) * (j == 1 ? 0.6f : 0.3f);
        W.origin[j] = o[j];
    }
    int falling = 0;
    for (int i = 0; i < FLAKES; i++) {
        if (W.delay[i]) continue;
        float *p = W.flake[i];
        for (int j = 0; j < 3; j++) p[j] += W.wind[i & 3][j] + shift[j];
        if (p[1] > 900.0f) { W.delay[i] = 1 + (int)rnd(60.0f); continue; }
        if (p[1] < 0.0f) p[1] += 900.0f;
        if (p[0] < 0.0f) p[0] += 1600.0f; else if (p[0] > 1600.0f) p[0] -= 1600.0f;
        if (p[2] < 0.0f) p[2] += 1600.0f; else if (p[2] > 1600.0f) p[2] = 0.0f;
        falling++;
    }
    for (int i = 0; i < FLAKES; i++)
        if (W.delay[i] && falling < most && !--W.delay[i]) {
            W.flake[i][0] = rnd(1600.0f); W.flake[i][1] = 0.0f; W.flake[i][2] = rnd(1600.0f);
            falling++;
        }
}

/* a wind across: -1.5..1.5, pushed away from 0 */
static float wind(void) {
    float v = rnd(3.0f) - 1.5f;
    if (v >= 0.0f && v < 1.0f) v += 1.0f;
    else if (v > -1.0f && v < 0.0f) v -= 1.0f;
    return v;
}

static void reset(const camera *c, int heavy) {
    /* 0x184a60: full rain; the heavy one stays so, the light one is the PS2's varying rain */
    W.varying = !heavy; W.count = W.target = DROPS; W.ramp = W.timer = 0;
    float m[3];
    rain_box(c, FAR_BOX, m);
    for (int i = 0; i < DROPS; i++) {
        for (int j = 0; j < 3; j++)
            W.drop[i][j] = m[j] - RAIN_HALF[FAR_BOX][j] + rnd(2.0f * RAIN_HALF[FAR_BOX][j]) - RAIN_HALF[FAR_BOX][j];
        rain_tail(i);
    }
    for (int i = 0; i < FLAKES; i++) {           /* 0x1843c0 */
        W.flake[i][0] = rnd(1600.0f); W.flake[i][1] = rnd(900.0f); W.flake[i][2] = rnd(1600.0f);
        W.delay[i] = 0;
    }
    for (int i = 0; i < 4; i++) {
        W.wind[i][0] = wind();
        W.wind[i][1] = 2.5f + (float)i;
        W.wind[i][2] = wind();
    }
    snow_origin(c, W.origin);
}

typedef struct { pes6_ge_pt *v; int n, max; } mesh;

static void tri(mesh *m, const float *a, uint32_t ca, const float *b, uint32_t cb, const float *c, uint32_t cc) {
    if (m->n + 3 > m->max) return;
    const float *p[3] = { a, b, c };
    const uint32_t col[3] = { ca, cb, cc };
    for (int i = 0; i < 3; i++, m->n++) {
        m->v[m->n].x = p[i][0]; m->v[m->n].y = p[i][1]; m->v[m->n].z = p[i][2];
        m->v[m->n].rgba = col[i];
    }
}

/* A line from a to b, `half` units thick to each side, facing the camera. */
static void streak(mesh *m, const camera *c, const float *a, const float *b, float half, uint32_t ca, uint32_t cb) {
    const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    const float *f = c->fwd;
    float s[3] = { d[1] * f[2] - d[2] * f[1], d[2] * f[0] - d[0] * f[2], d[0] * f[1] - d[1] * f[0] };
    const float len = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (len <= 0.0f) return;
    float q[4][3];
    for (int j = 0; j < 3; j++) {
        const float o = s[j] * half / len;
        q[0][j] = a[j] - o; q[1][j] = a[j] + o; q[2][j] = b[j] - o; q[3][j] = b[j] + o;
    }
    tri(m, q[0], ca, q[1], ca, q[2], cb);
    tri(m, q[1], ca, q[3], cb, q[2], cb);
}

/* A soft round flake of radius r. */
static void puff(mesh *m, const camera *c, const float *at, float r, uint32_t centre, uint32_t edge) {
    static const float HEX[7][2] = { { 1, 0 }, { .5f, .866f }, { -.5f, .866f }, { -1, 0 },
                                     { -.5f, -.866f }, { .5f, -.866f }, { 1, 0 } };
    float ring[7][3];
    for (int k = 0; k < 7; k++)
        for (int j = 0; j < 3; j++)
            ring[k][j] = at[j] + r * (HEX[k][0] * c->right[j] + HEX[k][1] * c->up[j]);
    for (int k = 0; k < 6; k++) tri(m, at, centre, ring[k], edge, ring[k + 1], edge);
}

static int draw(const float view[12], pes6_ge_pt *out, int max) {
    const int now = g_now, kind = now & 0xFF, heavy = now >> 8;
    if (kind == CLEAR) { W.kind = CLEAR; return 0; }
    camera c;
    camera_from(view, &c);
    const uint32_t vblank = psp_display_vblanks();
    if (kind != W.kind || heavy != W.heavy) {
        W.kind = kind; W.heavy = heavy; W.vblank = vblank;
        reset(&c, heavy);
    }
    uint32_t steps = vblank - W.vblank;          /* PS2 moves them 60 times a second */
    if (steps > 4) steps = 4;
    W.vblank = vblank;
    if (psp_read8(PES6_PAUSED)) steps = 0;

    for (uint32_t s = 0; s < steps; s++) {
        if (kind == RAIN) { rain_ramp(); rain_step(&c); }
        else if (kind == SNOW) snow_step(&c, heavy ? FLAKES : LIGHT_FLAKES);
    }

    mesh m = { out, 0, max };
    if (kind == OVERCAST) {                      /* a grey veil just past the lens */
        float q[4][3];
        for (int k = 0; k < 4; k++)
            for (int j = 0; j < 3; j++)
                q[k][j] = c.pos[j] + 200.0f * c.fwd[j] + (k & 1 ? 600.0f : -600.0f) * c.right[j] +
                          (k & 2 ? 400.0f : -400.0f) * c.up[j];
        const uint32_t grey = 0x30605850u;
        tri(&m, q[0], grey, q[1], grey, q[2], grey);
        tri(&m, q[1], grey, q[3], grey, q[2], grey);
    } else if (kind == RAIN) {                   /* 0x184f10: lines a pixel wide, one colour */
        for (int i = 0; i < W.count; i++) {
            const float *p = W.drop[i];
            float depth = 0.0f;
            for (int j = 0; j < 3; j++) depth += (p[j] - c.pos[j]) * c.fwd[j];
            if (depth < 100.0f) continue;
            streak(&m, &c, p, W.tail[i], depth * (0.5f / 1430.0f), 0x60DBDBDBu, 0x60DBDBDBu);
        }
    } else if (kind == SNOW) {
        for (int i = 0; i < FLAKES; i++) {
            if (W.delay[i]) continue;
            const float at[3] = { W.flake[i][0] + W.origin[0], W.flake[i][1] + W.origin[1],
                                  W.flake[i][2] + W.origin[2] };
            puff(&m, &c, at, (float)(12 + 2 * (i & 3)) * 0.5f, 0xC8C8C8C8u, 0x00C8C8C8u);
        }
    }
    return m.n;
}

void pes6_weather_init(void) {
    pes6_ge_set_overlay(draw);
    psp_hook_scene3d_set_flags = set_flags;
}
