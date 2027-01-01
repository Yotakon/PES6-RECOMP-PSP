/* PES6PORT -- the match's weather. See weather.h and docs/52.
 *
 * The numbers of the rain and the snow are those of PES 6 PS2 (SLES-543.62): rain at 0x184A60 /
 * 0x185050, snow at 0x183F10 / 0x1845E0 / 0x184200. Units are the game's, y grows downwards and the
 * pitch is at y = 0. */
#include "weather.h"
#include "skillclip.h"
#include "weather_ps2_data.h"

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
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* the match's configuration and the weather it ends up with */
#define CFG_WEATHER  0x08A2F3CFu     /* 0 clear, 1 rain, 2 snow, 3 random */
#define CFG_SEASON   0x08A2F3D0u     /* 0 summer, else winter */
#define CFG_MODE     0x08A2F415u     /* 0: exhibition */
#define RUN_WEATHER  0x089F5F75u

enum { CLEAR, RAIN, SNOW };

/* Written by the game's thread, read by the GE's: kind | light << 8 | forced << 9. */
static _Atomic int g_now;

static struct { int rolled, forced, kind, light, was_match; } R;
static int g_test_night;      /* PES6_TEST_NIGHT: fuerza 0x089F5F76 para probar la noche */

/* PES6_WEATHER only forces the climate for tests; it does not touch CFG_SEASON, so a winter
 * clear match still runs the game's winter rules (long sleeves, temperature...). */
static int forced(int *kind, int *light) {
    const char *e = getenv("PES6_WEATHER");
    if (!e || !*e) return 0;
    *light = 0;
    if (!strcmp(e, "clear")) *kind = CLEAR;
    else if (!strcmp(e, "rain")) *kind = RAIN;
    else if (!strcmp(e, "rain_light")) { *kind = RAIN; *light = 1; }
    else if (!strcmp(e, "snow")) *kind = SNOW;
    else if (!strcmp(e, "snow_light")) { *kind = SNOW; *light = 1; }
    else {
        fprintf(stderr, "[weather] PES6_WEATHER no valido '%s' (clear|rain|rain_light|snow|snow_light)\n", e);
        return 0;
    }
    return 1;
}

/* PES 6 PS2 has rainy summer days and no snow in summer; in winter clear, rain and snow are
 * possible. The season bytes are left untouched. */
static void roll(int winter) {
    if (!forced(&R.kind, &R.light)) {
        const int r = rand() % (winter ? 3 : 2);
        R.forced = 0;
        R.kind = winter ? (r == 0 ? CLEAR : r == 1 ? RAIN : SNOW) : (r == 0 ? CLEAR : RAIN);
    } else {
        R.forced = 1;
    }
    R.rolled = 1;
    fprintf(stderr, "[weather] %s exhibition: %s%s\n", winter ? "winter" : "summer",
            R.kind == RAIN ? "rain" : R.kind == SNOW ? "snow" : "clear",
            R.light ? " (light)" : "");
}

/* The setter the match's loading calls with the configured weather. The menus and the loading keep
 * resetting that configuration, so the roll goes in here. */
static void set_flags(void) {
    if (g_test_night) psp_write8(0x089F5F76u, 1);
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
    if (g_test_night) psp_write8(0x089F5F76u, 1);
    static int seeded;
    if (!seeded) { srand((unsigned)time(NULL)); seeded = 1; }
    const uint32_t scene = pes6_scene();
    const int match = scene == PES6_SCENE_MATCH && pes6_game_ovl_loaded();

    if (R.was_match && scene == PES6_SCENE_MENU) R.rolled = R.was_match = 0;  /* the next one anew */

    if (!match) {
        if (scene != PES6_SCENE_MATCH) atomic_store_explicit(&g_now, CLEAR, memory_order_relaxed);
        return;
    }
    if (!R.was_match) R.was_match = 1;
    const int w = psp_read8(RUN_WEATHER);
    int kind = w == 1 ? RAIN : w == 2 ? SNOW : CLEAR;
    int light = 0, force = 0;
    if (R.rolled && kind == R.kind) { light = R.light; force = R.forced; }
    atomic_store_explicit(&g_now, kind | light << 8 | force << 9, memory_order_relaxed);
}

int pes6_weather_kind(void) { return atomic_load_explicit(&g_now, memory_order_relaxed) & 0xFF; }
int pes6_weather_winter(void) { return psp_read8(CFG_SEASON) != 0; }
int pes6_weather_night(void) { return psp_read8(0x089F5F76u) != 0; }

/* ---- drawing (the GE's thread) ------------------------------------------- */

#define DROPS       72       /* 0x184A60: the rain at full */
#define FLAKES      42       /* 0x183F10: the snow's slots and its heavy count */
#define LIGHT_FLAKES 16      /* 0x184530 */

static struct {
    int kind, light;
    uint32_t vblank;
    float clock;                                 /* fRam003e9d40: frames of match time */
    float drop[DROPS][3], tail[DROPS][3];
    int varying, target, count, ramp, timer;     /* the rain's intensity (0x185670) */
    float flake[FLAKES][3];
    int delay[FLAKES], active;                   /* PS2 0x1845E0: delays and active count */
    float wind[4][3], origin[3];
    unsigned seed;                               /* xorshift of the rain/snow port */
    uint32_t prng;                               /* LCG de PS2 (FUN_00151cf0/00151ea0) */
} W = { .seed = 0x2545F491u, .prng = 0x2545F491u };

static float rnd(float n) {
    W.seed ^= W.seed << 13; W.seed ^= W.seed >> 17; W.seed ^= W.seed << 5;
    return (float)(W.seed >> 8) * (1.0f / 16777216.0f) * n;
}
static float wx_randf(float max);
static uint32_t wx_rand_int(uint32_t max);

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

/* 0x1845E0: ojo + 2200*adelante - (800,300,800) en coordenadas LOGICAS PS2.
 * camera_from() devuelve el ojo/adelante del mundo PSP (-0.2*x, 0.2*y, 0.2*z):
 * se invierte esa transformacion (x espejada) antes de aplicar la formula PS2. */
static void snow_origin(const camera *c, float o[3]) {
    const float ex = -5.0f * c->pos[0], ey = 5.0f * c->pos[1], ez = 5.0f * c->pos[2];
    const float fx = -c->fwd[0], fy = c->fwd[1], fz = c->fwd[2];
    o[0] = ex + fx * 2200.0f - 800.0f;
    o[1] = ey + fy * 2200.0f - 300.0f;
    o[2] = ez + fz * 2200.0f - 800.0f;
    if (o[1] > -900.0f) o[1] = -900.0f;
}

/* 0x1845e0: actualizacion exacta de la nieve, en coordenadas logicas PS2. Mantiene
 * el wrap de Z a 0 pasado 1600 y el tope de 16 copos de nieve leve. */
static void snow_step(const camera *c, int most) {
    float o[3], shift[3];
    snow_origin(c, o);
    for (int j = 0; j < 3; j++) {                /* paralaje al mover la camara */
        shift[j] = (W.origin[j] - o[j]) * (j == 1 ? 0.6f : 0.3f);
        W.origin[j] = o[j];
    }
    W.active = 0;
    for (int i = 0; i < FLAKES; i++) {
        if (W.delay[i]) continue;
        float *p = W.flake[i];
        for (int j = 0; j < 3; j++) p[j] += W.wind[i & 3][j] + shift[j];
        if (p[1] > 900.0f) { W.delay[i] = 1 + (int)wx_rand_int(60.0f); continue; }
        if (p[1] < 0.0f) p[1] += 900.0f;
        if (p[0] < 0.0f) p[0] += 1600.0f; else if (p[0] > 1600.0f) p[0] -= 1600.0f;
        if (p[2] < 0.0f) p[2] += 1600.0f; else if (p[2] > 1600.0f) p[2] = 0.0f;
        W.active++;
    }
    for (int i = 0; i < FLAKES; i++) {
        if (!W.delay[i] || W.active >= most) continue;
        W.delay[i]--;
        if (!W.delay[i]) {
            W.flake[i][1] = 0.0f;
            W.flake[i][0] = wx_randf(1.0f) * 1600.0f;
            W.flake[i][2] = wx_randf(1.0f) * 1600.0f;
            W.active++;
        }
    }
}

/* 0x183F10: viento -1.5..1.5 con el RNG de PS2, empujado lejos de 0. */
static float wind(void) {
    float v = wx_randf(3.0f) - 1.5f;
    if (v >= 0.0f && v < 1.0f) v += 1.0f;
    else if (v > -1.0f && v < 0.0f) v -= 1.0f;
    return v;
}

static void reset(const camera *c, int light, int force) {
    /* 0x184a60: full rain; mode 1 (variable) with rand(3) != 0, mode 0 constant. A forced test
     * "rain" stays at 72 for CI, "rain_light" uses the varying mode. */
    W.varying = force ? light : ((int)rnd(3.0f) != 0);
    W.count = W.target = DROPS; W.ramp = W.timer = 0;
    float m[3];
    rain_box(c, FAR_BOX, m);
    for (int i = 0; i < DROPS; i++) {
        for (int j = 0; j < 3; j++)
            W.drop[i][j] = m[j] - RAIN_HALF[FAR_BOX][j] + rnd(2.0f * RAIN_HALF[FAR_BOX][j]) - RAIN_HALF[FAR_BOX][j];
        rain_tail(i);
    }
    for (int i = 0; i < 4; i++) {                /* 0x183F10: vientos antes de los copos */
        W.wind[i][0] = wind();
        W.wind[i][1] = 2.5f + (float)i;
        W.wind[i][2] = wind();
    }
    for (int i = 0; i < FLAKES; i++) {           /* 0x183F10/0x1843C0: todos los copos activos al entrar */
        W.flake[i][1] = wx_randf(1.0f) * 900.0f;
        W.flake[i][0] = wx_randf(1.0f) * 1600.0f;
        W.flake[i][2] = wx_randf(1.0f) * 1600.0f;
        W.delay[i] = 0;
    }
    if (light) {                                 /* nieve leve (0x184530): 16 activos; el resto espera su turno */
        for (int i = LIGHT_FLAKES; i < FLAKES; i++) W.delay[i] = 1 + (int)wx_rand_int(60.0f);
    }
    W.active = light ? LIGHT_FLAKES : FLAKES;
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

/* ---- wider than PS2 ------------------------------------------------------- */

/* PES 6 PS2 makes its rain and snow for a 4:3 picture. On a wider one the same field is repeated to
 * the sides (the simulation, the drop sizes and the density stay PS2's): `half` is half the field's
 * width, `wide` how much wider than 4:3 the camera is. off[] gets the x, z shifts at which to draw
 * the element at p: always none, plus the copies that fall in the side bands. */
#define WIDE_COPIES 25
static int wide_copies(const camera *c, const float centre[3], float half, float wide, const float p[3],
                       float off[WIDE_COPIES][2]) {
    off[0][0] = off[0][1] = 0.0f;
    int n = 1;
    const float len = sqrtf(c->right[0] * c->right[0] + c->right[2] * c->right[2]);
    if (wide <= 1.0f || len <= 0.0f) return n;
    const float rx = c->right[0] / len, rz = c->right[2] / len;
    for (int a = -2; a <= 2; a++)
        for (int b = -2; b <= 2; b++) {
            if (!a && !b) continue;
            const float dx = (float)a * 2.0f * half, dz = (float)b * 2.0f * half;
            const float x = p[0] + dx - centre[0], z = p[2] + dz - centre[2];
            const float side = fabsf(x * rx + z * rz), ahead = fabsf(z * rx - x * rz);
            if (side <= half || side > half * wide || ahead > half) continue;
            off[n][0] = dx; off[n][1] = dz; n++;
        }
    return n;
}

/* ---- salpicaduras (0x18E140 / 0x18DB60) ----------------------------------- */

#define SPLASH_N 12
typedef struct { float x, z, life, dx, dz, h[6]; } splash_slot;
static splash_slot S[SPLASH_N];
static const float SPLASH_H[6][2] = {
    { 0.0f, 1.0f }, { -0.866f, 0.5f }, { -0.866f, -0.5f },
    { 0.0f, -1.0f }, { 0.866f, -0.5f }, { 0.866f, 0.5f },
};
#define PS2_TO_WORLD 0.2f   /* logica PS2 -> mundo P6M (docs/78) */

static uint32_t wx_rand_next(void) {
    uint32_t s = W.prng;
    s ^= s << 17;
    s ^= s >> 15;
    W.prng = s;
    return s;
}
/* FUN_00151cf0: uniforme [0,max) en float (xorshift + 2^-32). */
static float wx_randf(float max) {
    if (max == 0.0f) return 0.0f;
    const uint32_t s = wx_rand_next();
    const float f = (float)s * 2.3283064e-10f;
    const float v = max * f;
    return v <= max ? v : max;
}
/* FUN_00151ea0: entero [0,max) con la misma secuencia. */
static uint32_t wx_rand_int(uint32_t max) {
    if (!max) return 0;
    const uint32_t s = wx_rand_next();
    const float f = (float)s * 2.3283064365e-10f;
    int r = (int)((float)max * f);
    if (r < 0) r = 0;
    uint32_t u = (uint32_t)r;
    if (u >= max) u = max - 1;
    return u;
}

static void wx_norm3(float out[3], const float in[3]) {
    if (in[0] == 0.0f && in[1] == 0.0f && in[2] == 0.0f) {
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    const float l2 = in[2] * in[2] + in[0] * in[0] + in[1] * in[1];
    const float len = sqrtf(l2);
    if (len == 0.0f) { out[0] = out[1] = out[2] = 0.0f; return; }
    const float inv = 1.0f / len;
    out[0] = in[0] * inv; out[1] = in[1] * inv; out[2] = in[2] * inv;
}

/* Escala de 0x99F490: floor(|d|) / floor(sqrt(512)), tope 1.5 y minimo 0.2. */
static float wx_dir_scale(const float d[3]) {
    const int len = (int)sqrtf(d[2] * d[2] + d[0] * d[0] + d[1] * d[1]);
    const int den = (int)sqrtf(512.0f);
    const float ratio = (float)len / (float)den;
    float s = ratio < 1.5f ? ratio : 1.5f;
    if (!(0.2f < s)) s = 0.2f;
    return s;
}

/* 0x18E140: crea la primera ranura libre. Centro y direccion ya normalizada, en
 * coordenadas logicas PS2 (x, y=0, z). */
static void splash_spawn(float scale, const float center[3], const float dir[3]) {
    int w = -1;
    for (int i = 0; i < SPLASH_N; i++) if (S[i].life <= 0.0f) { w = i; break; }
    if (w < 0) return;
    S[w].x = center[0];
    S[w].z = center[2];
    S[w].life = 1.0f;
    S[w].dx = dir[0];
    S[w].dz = dir[2];
    for (int i = 0; i < 6; i++) {
        float f = 1.0f + dir[1] + dir[0] * SPLASH_H[i][0] + dir[2] * SPLASH_H[i][1];
        if (f < 0.0f) f = 0.0f; else if (f > 2.0f) f = 2.0f;
        S[w].h[i] = f * scale * 50.0f;
    }
}

/* 0x18E080: la vida baja 0.062 por paso (FUN_001cdaa0==0). */
static void splash_update(int steps) {
    if (steps <= 0) return;
    for (int s = 0; s < steps; s++)
        for (int i = 0; i < SPLASH_N; i++) S[i].life -= 0.062f;
}

/* 0x99FC30: salpicadura del balon. prev/cur en coordenadas logicas PS2. */
static void splash_ball(const float prev[3], const float cur_in[3]) {
    float cur[3] = { cur_in[0], cur_in[1], cur_in[2] };
    if (cur[1] < -28.0f) return;
    const float dx = cur[0] - prev[0], dz = cur[2] - prev[2];
    const int idx = (int)dx, idz = (int)dz;
    if (idx * idx + idz * idz == 0) return;
    if (!(cur[1] - prev[1] > 0.0f)) return;
    const float dy2 = 2.0f * (cur[1] - prev[1]);
    const int den = (int)sqrtf(2700.0f);
    const int num = (int)sqrtf(dz * dz + dx * dx + dy2 * dy2);
    float sc = (float)num / (float)den;
    if (sc >= 1.8f || dy2 >= 36.0f) sc = 1.8f;
    if (dy2 < 12.0f) sc = (sc * 90.0f) / 100.0f - (12.0f - dy2) / 15.0f;
    if (sc < 0.3f) return;
    const float d[3] = { dx, dy2, dz };
    float unit[3];
    wx_norm3(unit, d);
    const float center[3] = { cur[0], 0.0f, cur[2] };
    splash_spawn(sc, center, unit);
}

/* Tabla de seno de game.ovl 0xcb16c0 (FUN_00bbb990/bbb9c0). */
static int wx_trig990(uint32_t a, int n) {
    const uint32_t idx = ((((a & 0xffffu) - 0x4000u) & 0xffffu) >> 7);
    return (n * (int)WX_TRIG[idx & 511u]) >> 12;
}
static int wx_trig9c0(uint32_t a, int n) {
    const uint32_t idx = ((a & 0xffffu) >> 7);
    return (n * (int)WX_TRIG[idx & 511u]) >> 12;
}
/* 0x9b30b0: diferencia angular absoluta en unidades de 1/128 de vuelta. */
static uint32_t wx_angle_diff(uint16_t a, uint16_t b) {
    uint32_t d = (((uint32_t)b & 0xffffu) - ((uint32_t)a & 0xffffu) + 0x10000u) & 0xffffu;
    if (d < 0x8001u) return d >> 8;
    int32_t e = -(int32_t)d + 0x10000;
    if (e < 0) e = -(int32_t)d + 0x100ff;
    return ((uint32_t)e >> 8) & 0xffffu;
}

static float wx_rdf(uint32_t addr) {
    float v = 0.0f;
    const void *p = psp_mem_ptr(addr, 4);
    if (p) memcpy(&v, p, 4);
    return v;
}

/* 0x207920: progreso 0..10000 dentro del tramo pb[1]..pb[2] del motion. */
static uint16_t wx_anim_progress(uint32_t anim, uint32_t pb) {
    const uint16_t motion = psp_read16(anim + 0x30);
    const int frame = (int)wx_rdf(anim + 0x38);
    const int start = (int)psp_read8(pb + 1) << 1;
    if (frame > start) {
        const int pb2 = psp_read8(pb + 2);
        int fallback_end = (motion < 1555u) ? (int)WX_MOTION_FRAMES[motion] : 0;
        const int end = pb2 ? (pb2 << 1) : fallback_end;
        if (end == 0 || frame < end) {
            const int dur = pb2 ? (pb2 - (int)psp_read8(pb + 1)) * 2
                                : fallback_end - start;
            if (dur != 0) return (uint16_t)(((frame - start) * 10000) / dur);
            return 0;
        }
        return 10000;
    }
    return 0;
}

/* 0x207d80: comprueba que el frame actual esta en la ventana de 2*pb[2]. */
static int wx_anim_207d80(uint32_t anim, int param) {
    if (psp_read16(anim + 0x30) == 0) return 0;
    const uint8_t c4c = psp_read8(anim + 0x4c), c4d = psp_read8(anim + 0x4d), c51 = psp_read8(anim + 0x51);
    if (!((c4c == 0 || c4d != 0) && (c51 == 0 || c4d != 0))) return 0;
    const float half = wx_rdf(anim + 0x28) * 0.5f;
    const float diff = wx_rdf(anim + 0x38) - (float)param;
    return !(half <= diff || diff < -half);
}

/* Estado previo de 0x99F490: posiciones por personaje (0x59238c) y del balon (0x592380). */
static struct {
    int started;
    uint32_t parity;                             /* uRam00591dc4 & 1 */
    float pa_prev[PES6_CHARAS][3];
    int pa_valid[PES6_CHARAS];
    float ball_prev[3];
    int ball_valid;
} P;

static int wx_chara_pos(int i, float out[3]) {
    const pes6_chara *c = pes6_chara_at(i);
    if (!c || !isfinite(c->pos.x) || !isfinite(c->pos.y) || !isfinite(c->pos.z)) return 0;
    out[0] = c->pos.x; out[1] = c->pos.y; out[2] = c->pos.z;
    return 1;
}
static int wx_ball_pos(float out[3]) {
    const pes6_ball *b = pes6_ball_obj();
    if (!b || !isfinite(b->pos.x) || !isfinite(b->pos.y) || !isfinite(b->pos.z)) return 0;
    out[0] = b->pos.x; out[1] = b->pos.y; out[2] = b->pos.z;
    return 1;
}

/* ---- captura de la pose del modelo (model_render, hilo del juego) --------- */
typedef struct {
    unsigned mask;                               /* 1 = matriz boca (bone 16), 2 = pie 12, 4 = pie 13 */
    float M[16];                                 /* node * bone16, columnas */
    float mouth[4];                              /* M * (50,-10,0,1) */
    float foot[2][3];                            /* huesos 12/13 en mundo PSP */
} wx_pose;
static wx_pose VC[PES6_CHARAS];
static _Atomic uint32_t g_cap_seq[PES6_CHARAS];

static void mat4_mul_col(float out[16], const float A[16], const float B[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) sum += A[k * 4 + r] * B[c * 4 + k];
            out[c * 4 + r] = sum;
        }
}
static void mat4_vec4(float out[4], const float M[16], const float v[4]) {
    for (int r = 0; r < 4; r++) {
        float sum = 0.0f;
        for (int c = 0; c < 4; c++) sum += M[c * 4 + r] * v[c];
        out[r] = sum;
    }
}
static void wx_pose_store(int i, const float node[16], const float *b12, const float *b13, const float *b16) {
    float M[16]; memset(M, 0, sizeof M);
    wx_pose np; memset(&np, 0, sizeof np);
    if (b16) {
        float v[4] = { 50.0f, -10.0f, 0.0f, 1.0f };
        mat4_mul_col(M, node, b16);
        mat4_vec4(np.mouth, M, v);
        memcpy(np.M, M, sizeof M);
        np.mask |= 1u;
    }
    if (b12 || b13) {
        float T[16];
        if (b12) { mat4_mul_col(T, node, b12); memcpy(np.foot[0], &T[12], 3 * sizeof(float)); np.mask |= 2u; }
        if (b13) { mat4_mul_col(T, node, b13); memcpy(np.foot[1], &T[12], 3 * sizeof(float)); np.mask |= 4u; }
    }
    if (!np.mask) return;
    uint32_t s = atomic_load_explicit(&g_cap_seq[i], memory_order_relaxed);
    atomic_store_explicit(&g_cap_seq[i], s + 1u, memory_order_release);
    VC[i] = np;
    atomic_store_explicit(&g_cap_seq[i], s + 2u, memory_order_release);
}
static void wx_pose_read(int i, wx_pose *out) {
    for (int tries = 0; tries < 4; tries++) {
        const uint32_t s = atomic_load_explicit(&g_cap_seq[i], memory_order_acquire);
        if (s & 1u) continue;
        *out = VC[i];
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&g_cap_seq[i], memory_order_acquire) == s) return;
    }
    *out = VC[i];
}

static float g_feet[PES6_CHARAS][2][16];
/* Matrices de los tobillos (huesos 12/13) del personaje `i`, como se dibujaron la ultima vez. */
int pes6_chara_feet(int i, float out[2][16]) {
    if (i < 0 || i >= PES6_CHARAS || g_feet[i][0][15] == 0.0f) return 0;
    memcpy(out, g_feet[i], sizeof g_feet[i]);
    return 1;
}

/* model_render(model, instance, node+0x50): guarda la pose de huesos 12/13/16 del
 * personaje dueno del nodo. En PSP, instance+0x1c es el numero de huesos; el rig vivo
 * esta en RIG_STRUCT (0x089AFF10): puntero a 19 matrices 4x4 (t1_00..t1_18). */
void pes6_weather_model_render(uint32_t node, uint32_t instance, uint32_t matrix) {
    if (!matrix) return;
    /* training and WIRELESS play on the pitch too: the feints need the boots there; the breath is the match's */
    const uint32_t scene = pes6_scene();
    if (scene != PES6_SCENE_MATCH && scene != PES6_SCENE_TRAINING && scene != PES6_SCENE_WIRELESS) return;
    int idx = -1;
    for (int i = 0; i < PES6_CHARAS; i++)
        if (pes6_chara_render_node(i) == node) { idx = i; break; }
    if (idx < 0) return;
    const float *nm = (const float *)psp_mem_ptr(matrix, 64);
    if (!nm) return;
    /* The boots, for the feints: the instance's own bone array (+0x1c), which gives them where they are on the
     * pitch; the live rig's translations do not. */
    const uint32_t own = instance ? psp_read32(instance + 0x1cu) : 0u;
    const float *f12 = own ? (const float *)psp_mem_ptr(own + 12u * 64u, 64) : NULL;
    const float *f13 = own ? (const float *)psp_mem_ptr(own + 13u * 64u, 64) : NULL;
    if (f12 && f13) { mat4_mul_col(g_feet[idx][0], nm, f12); mat4_mul_col(g_feet[idx][1], nm, f13); }
    if (scene != PES6_SCENE_MATCH) return;
    const uint32_t mats = psp_read32(0x089AFF10u);
    if (!mats) return;
    const float *b12 = (const float *)psp_mem_ptr(mats + 12u * 64u, 64);
    const float *b13 = (const float *)psp_mem_ptr(mats + 13u * 64u, 64);
    const float *b16 = (const float *)psp_mem_ptr(mats + 16u * 64u, 64);
    wx_pose_store(idx, nm, b12, b13, b16);
}

/* 0x99F490: disparadores de pies y balon en vivo. */
static void splash_triggers(int steps) {
    (void)steps;
    const uint32_t scene = pes6_scene();
    if (scene != PES6_SCENE_MATCH || !pes6_game_ovl_loaded() || psp_read8(PES6_PAUSED)) {
        P.started = 0;
        P.ball_valid = 0;
        for (int i = 0; i < PES6_CHARAS; i++) P.pa_valid[i] = 0;
        return;
    }
    if (!P.started) {
        for (int i = 0; i < PES6_CHARAS; i++)
            P.pa_valid[i] = wx_chara_pos(i, P.pa_prev[i]);
        P.ball_valid = wx_ball_pos(P.ball_prev);
        P.started = 1;
        P.parity ^= 1u;
        return;
    }
    const uint32_t parity = P.parity & 1u;

    /* 0x99FAF0: 0x2871c0(&cur live) y 0x592380 (previo) -> 0x99fc30(prev, cur). */
    float cur_ball[3];
    const int have_ball = wx_ball_pos(cur_ball);
    if (have_ball) {
        if (P.ball_valid) splash_ball(P.ball_prev, cur_ball);
        memcpy(P.ball_prev, cur_ball, sizeof P.ball_prev);
        P.ball_valid = 1;
    } else {
        P.ball_valid = 0;
    }

    for (int i = 0; i < PES6_CHARAS; i++) {
        const pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim) continue;
        const uint32_t anim = c->anim;
        const uint32_t obj = psp_read32(anim);
        if (!obj) continue;
        if (psp_read8(anim + 0x2c) == 0) continue;
        if (psp_read8(obj + 3) == 1) continue;
        const float cur[3] = { c->pos.x, c->pos.y, c->pos.z };
        if (!(cur[1] >= 0.0f)) continue;
        if ((parity) != ((uint32_t)i & 1u)) continue;
        if (!P.pa_valid[i]) continue;
        const float prev[3] = { P.pa_prev[i][0], P.pa_prev[i][1], P.pa_prev[i][2] };
        const int dix = (int)(cur[0] - prev[0]);
        const int diz = (int)(cur[2] - prev[2]);
        if ((uint32_t)(dix * dix + diz * diz) == 0) continue;
        const uint32_t pb = psp_read32(anim + 4);
        if (!pb) continue;
        int bVar4 = 0;
        if (psp_read8(pb) & 1u) {
            bVar4 = 1;
        } else {
            const unsigned cat = (unsigned)psp_read8(pb + 0xd) >> 1;
            if (cat <= 2) {
                const float frame = wx_rdf(anim + 0x38);
                const int pb1 = (int)psp_read8(pb + 1), pb2 = (int)psp_read8(pb + 2);
                if (frame >= (float)(pb1 << 1) && frame <= (float)(pb2 << 1) &&
                    wx_angle_diff(c->facing, c->heading) < 9u)
                    bVar4 = 1;
            }
        }
        if (bVar4) {
            const int prog = (int)wx_anim_progress(anim, pb);
            int allowed = 1;
            if (prog < 0x2648 && 200 < prog)
                allowed = (prog > 0x12bf && prog < 0x1451);
            if (!allowed) continue;
            if (wx_rand_int(100u) < 0x42u) {
                const uint32_t a = (uint32_t)c->facing - 0x8000u;
                const float center[3] = {
                    cur[0] + (float)wx_trig990(a, 32), 0.0f,
                    cur[2] + (float)wx_trig9c0(a, 32)
                };
                const float dir[3] = { prev[0] - cur[0], prev[1] - cur[1], prev[2] - cur[2] };
                float unit[3]; wx_norm3(unit, dir);
                splash_spawn(wx_dir_scale(dir), center, unit);
            }
        } else {
            const int pb2 = (int)psp_read8(pb + 2);
            if (pb2) {
                const unsigned cat = (unsigned)psp_read8(pb + 0xd) >> 1;
                if (cat == 3 || cat == 4) {
                    if (wx_anim_207d80(anim, pb2 << 1)) {
                        const int bi = psp_read8(anim + 0x2d) == 0 ? 0 : 1;
                        wx_pose cap; wx_pose_read(i, &cap);
                        if (cap.mask & (bi ? 4u : 2u)) {
                            const float center[3] = { -5.0f * cap.foot[bi][0], 0.0f, 5.0f * cap.foot[bi][2] };
                            const float dir[3] = { 0.0f, 16.0f, 0.0f };
                            float unit[3]; wx_norm3(unit, dir);
                            splash_spawn(wx_dir_scale(dir), center, unit);
                        }
                    }
                } else if (cat == 10 || cat == 5) {
                    if (wx_anim_207d80(anim, pb2 << 1)) {
                        const float center[3] = { cur[0], 0.0f, cur[2] };
                        const float dir[3] = { prev[0] - cur[0], prev[1] - cur[1], prev[2] - cur[2] };
                        float unit[3]; wx_norm3(unit, dir);
                        splash_spawn(wx_dir_scale(dir), center, unit);
                    }
                }
            }
        }
    }

    /* final de 0x99F490: guarda las posiciones actuales para el cuadro siguiente. */
    for (int i = 0; i < PES6_CHARAS; i++)
        P.pa_valid[i] = wx_chara_pos(i, P.pa_prev[i]);
    if (have_ball) { memcpy(P.ball_prev, cur_ball, sizeof P.ball_prev); P.ball_valid = 1; }
    P.parity ^= 1u;
}

/* ---- vaho (0x2b82b0 / 0x2b8430 / 0x2b86f0 / 0x2b7f40) ------------------- */
static struct {
    int active;
    float start;                                 /* p[0] */
    float tcap;                                  /* p[1] */
    float initial[4];                            /* p[4]  (byte 0x10) */
    float capture[4];                            /* p[8]  (byte 0x20) */
    float last[4];                               /* p[0xc] (byte 0x30) */
    float cur[4];                                /* p[0x10] (byte 0x40) */
    float vel[5][4];                             /* p[0x14 + 4i] (byte 0x50) */
    float ang[5];                                /* p[0x28 + i] (byte 0xA0) */
} V[PES6_CHARAS];
static const float VAHO_ROT[5] = { -0.02f, 0.02f, 0.01f, -0.03f, 0.02f };

static int wx_vaho_excluded(uint32_t anim, uint32_t obj, uint32_t node, uint16_t motion) {
    (void)anim;
    if (psp_read8(obj + 3) != 0) return 1;
    if (psp_read8(obj + 0x1ba) != 1) return 1;   /* PSP: LOD cercano = 1 (PS2: 0) */
    if (motion >= 1555u) return 1;
    if ((WX_MOTION_NO_BREATH[motion >> 3] >> (motion & 7)) & 1u) return 1;
    const uint32_t a = psp_read32(node + 0x18);
    if (a) {
        const uint32_t b = psp_read32(a + 8);
        if (b) {
            const uint32_t cp = psp_read32(b + 0x18);
            const float *f = cp ? (const float *)psp_mem_ptr(cp, 16) : NULL;
            if (f && f[0] < 0.15f && f[2] < 0.55f && f[3] < 0.59f) return 1;
        }
    }
    return 0;
}

/* 0x2b82b0 + 0x2b8430: crea/actualiza el estado de vaho de cada personaje. */
static void wx_vaho_update(float now) {
    for (int i = 0; i < PES6_CHARAS; i++) {
        const pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim) continue;
        const uint32_t anim = c->anim;
        const uint32_t obj = psp_read32(anim);
        if (!obj) continue;
        if (psp_read8(anim + 0x2c) == 0) continue;
        if (psp_read8(obj + 1) != 2) continue;
        const uint32_t node = psp_read32(obj + 0x10);
        if (!node || psp_read32(node + 0x18) == 0) continue;
        wx_pose cap; wx_pose_read(i, &cap);
        if (V[i].active) {
            const float age = now - V[i].start;
            if (age < 0.0f || age > 160.0f) { V[i].active = 0; continue; }
            if (age < 20.0f) {
                if (cap.mask & 1u) {
                    for (int k = 0; k < 4; k++) V[i].cur[k] = V[i].last[k] = cap.mouth[k];
                }
            } else {
                if (age < V[i].tcap) {
                    if (cap.mask & 1u) {
                        for (int k = 0; k < 4; k++) V[i].capture[k] = cap.mouth[k];
                        V[i].tcap = age;
                    }
                }
                const float pw = powf(0.95f, (age - 20.0f) + 1.0f);
                const float kf = ((0.95f - pw) / 0.050000012f) / V[i].tcap;
                for (int k = 0; k < 4; k++)
                    V[i].cur[k] = V[i].last[k] + (V[i].capture[k] - V[i].initial[k]) * kf;
            }
            V[i].cur[0] += 0.1f * age;
        } else {
            if (wx_vaho_excluded(anim, obj, node, psp_read16(anim + 0x30))) continue;
            if (!(cap.mask & 1u)) continue;
            V[i].start = now;
            V[i].tcap = 100.0f;
            for (int k = 0; k < 4; k++)
                V[i].initial[k] = V[i].capture[k] = V[i].last[k] = V[i].cur[k] = cap.mouth[k];
            const float v5[4] = { 5.0f, 0.0f, 0.0f, 0.0f };
            float base[4];
            mat4_vec4(base, cap.M, v5);
            for (int k = 0; k < 5; k++) {
                const float f = (float)(5 - k) / 5.0f;
                for (int j = 0; j < 3; j++)
                    V[i].vel[k][j] = base[j] * f + wx_randf(0.1f);
                V[i].vel[k][3] = base[3] * f;
                V[i].ang[k] = wx_randf(6.28318548f);
            }
            V[i].active = 1;
        }
    }
}

/* ---- dibujo texturado (salpicaduras y vaho) ------------------------------ */
#define WX_TEX26_W 32
#define WX_TEX26_H 32
#define WX_TEX2B_W 64
#define WX_TEX2B_H 32
#define WX_TEX2BT_W 128
#define WX_TEX2BT_H 8
#define WX_BATCH 144
static uint32_t g_wx_tex26[WX_TEX26_W * WX_TEX26_H];
static uint32_t g_wx_tex2b[WX_TEX2B_W * WX_TEX2B_H];
static uint32_t g_wx_tex_top[WX_TEX2BT_W * WX_TEX2BT_H];
static int g_wx_tex_ok;
static pes6_ge_tpt g_wx_buf[WX_BATCH];
static int g_wx_n;
static const uint32_t *g_wx_px;
static int g_wx_w, g_wx_h;

static uint8_t wx_texel4(const uint8_t *idx, uint32_t i) {
    const uint8_t b = idx[i >> 1];
    return (uint8_t)((i & 1u) ? (b >> 4) : (b & 15u));
}
static void wx_tex_init(void) {
    if (g_wx_tex_ok) return;
    g_wx_tex_ok = 1;
    for (uint32_t i = 0; i < WX_TEX26_W * WX_TEX26_H; i++)
        g_wx_tex26[i] = WX_TEX_26F2_PAL[wx_texel4(WX_TEX_26F2_IDX, i)];
    for (uint32_t i = 0; i < WX_TEX2B_W * WX_TEX2B_H; i++)
        g_wx_tex2b[i] = WX_TEX_2B01_PAL[wx_texel4(WX_TEX_2B01_IDX, i)];
    for (uint32_t i = 0; i < WX_TEX2BT_W * WX_TEX2BT_H; i++)
        g_wx_tex_top[i] = WX_TEX_2B01_PAL[wx_texel4(WX_TEX_2B01_TOP8_IDX, i)];
}
static void wx_buf_begin(const uint32_t *px, int w, int h) {
    g_wx_px = px; g_wx_w = w; g_wx_h = h; g_wx_n = 0;
}
static void wx_buf_flush(void) {
    if (g_wx_n >= 3) pes6_ge_overlay_tex(g_wx_px, g_wx_w, g_wx_h, g_wx_buf, g_wx_n);
    g_wx_n = 0;
}
static void wx_buf_tri(const pes6_ge_tpt *a, const pes6_ge_tpt *b, const pes6_ge_tpt *c) {
    if (g_wx_n + 3 > WX_BATCH) wx_buf_flush();
    g_wx_buf[g_wx_n++] = *a;
    g_wx_buf[g_wx_n++] = *b;
    g_wx_buf[g_wx_n++] = *c;
}

/* Color de vertice PS2 (componentes GS 0..128 y alfa de byte crudo) a 0xAABBGGRR del
 * overlay PSP: el GS escala por 128, el rasterizador FPGA/PSP por 255. */
static uint32_t wx_ps2_color(unsigned gs_rgb, unsigned alpha_byte) {
    const unsigned c = gs_rgb > 128u ? 128u : gs_rgb;
    const unsigned psp_c = c >= 128u ? 255u : c * 2u;
    const unsigned gs_a = (alpha_byte == 0xffu) ? 0x80u : (alpha_byte >> 1);
    const unsigned psp_a = gs_a >= 128u ? 255u : gs_a * 2u;
    return (psp_a << 24) | (psp_c << 16) | (psp_c << 8) | psp_c;
}

/* 0x18DB60 / 0x1D01C0: tira de 14 vertices (anillo exterior + interior, copia del
 * primer par al final), textura 0x2B01, UV estaticos y colores por altura. */
static void splash_draw(void) {
    wx_tex_init();
    wx_buf_begin(g_wx_tex2b, WX_TEX2B_W, WX_TEX2B_H);
    for (int i = 0; i < SPLASH_N; i++) {
        if (!(S[i].life > 0.0f)) continue;
        const float life = S[i].life;
        const float grow = (1.4f - life * life) * 1.7f;
        const int fVar7 = (int)(life * 230.0f);
        pes6_ge_tpt v[14];
        memset(v, 0, sizeof v);
        for (int k = 0; k < 6; k++) {
            const float h = S[i].h[k];
            const float ox = grow * (S[i].dx + SPLASH_H[k][0]) * 100.0f + S[i].x;
            const float oz = grow * (S[i].dz + SPLASH_H[k][1]) * 100.0f + S[i].z;
            const float oy = -h * life;
            const float raw = (float)(fVar7 & 0xff) * h;
            const int ai = h < 100.0f ? (int)(raw / 100.0f) : fVar7;
            const uint8_t ab = (uint8_t)(ai & 0xff);
            const uint32_t col = wx_ps2_color(0x78u, ab);
            const float ix = grow * 0.23f * SPLASH_H[k][0] * 100.0f + S[i].x;
            const float iz = grow * 0.23f * SPLASH_H[k][1] * 100.0f + S[i].z;
            const int vi_o = k * 2, vi_i = k * 2 + 1;
            v[vi_o].x = -PS2_TO_WORLD * ox; v[vi_o].y = PS2_TO_WORLD * oy; v[vi_o].z = PS2_TO_WORLD * oz;
            v[vi_o].u = (float)((vi_o >> 1) & 1); v[vi_o].v = (float)(vi_o & 1); v[vi_o].rgba = col;
            v[vi_i].x = -PS2_TO_WORLD * ix; v[vi_i].y = 0.0f; v[vi_i].z = PS2_TO_WORLD * iz;
            v[vi_i].u = (float)((vi_i >> 1) & 1); v[vi_i].v = (float)(vi_i & 1); v[vi_i].rgba = col;
        }
        v[12] = v[0]; v[13] = v[1];
        for (int t = 0; t < 12; t++) wx_buf_tri(&v[t], &v[t + 1], &v[t + 2]);
    }
    wx_buf_flush();
}

/* 0x2B7F40 / 0x1D3650: 5 quads billboard por personaje, textura 0x26F2 en la CLUT
 * 0x3CEC del GS de nieve, tamano/angulo/alfa de la edad y ROT de 0x3AC1B0. */
static void vaho_draw(const float view[12]) {
    wx_tex_init();
    wx_buf_begin(g_wx_tex26, WX_TEX26_W, WX_TEX26_H);
    const float rx[3] = { view[0], view[3], view[6] };
    const float ry[3] = { view[1], view[4], view[7] };   /* eje Y de vista (hacia abajo) */
    for (int i = 0; i < PES6_CHARAS; i++) {
        if (!V[i].active) continue;
        const pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim) continue;
        const uint32_t anim = c->anim;
        const uint32_t obj = psp_read32(anim);
        if (!obj) continue;
        if (psp_read8(anim + 0x2c) == 0) continue;
        if (psp_read8(obj + 1) != 2) continue;
        if (psp_read8(obj + 3) != 0) continue;
        const float age = W.clock - V[i].start;
        const float pw = powf(0.995f, age + 1.0f);
        const float travel = (1.0f - pw) / 0.004999995f;
        for (int k = 0; k < 5; k++) {
            const float t = age - 5.0f * (float)k;
            const float af = (t < 20.0f) ? (2.0f * t) : (80.0f - 2.0f * t);
            if (af < 0.0f) continue;
            const float size = (0.5f * (5.0f + t) <= 10.0f) ? 0.5f * (5.0f + t) : 10.0f;
            if (size < 0.0f) continue;
            const uint8_t ab = (uint8_t)((int)af & 0xff);
            const uint32_t col = wx_ps2_color(0x80u, ab);
            const float pos[3] = {
                V[i].cur[0] + V[i].vel[k][0] * travel,
                V[i].cur[1] + V[i].vel[k][1] * travel,
                V[i].cur[2] + V[i].vel[k][2] * travel
            };
            const float ang = age * VAHO_ROT[k] + V[i].ang[k];
            /* normalizacion a [-0.5,0.5] vueltas de FUN_001d3650 */
            const float turns = ang * 0.15915494f;
            float frac = turns - (float)(int)turns;
            if (frac > 0.5f) frac -= 1.0f;
            const float a = frac * 2.0f * 3.1415927f;
            const float ca = cosf(a), sa = sinf(a);
            const float hw = size * 0.5f, hh = size * 0.5f;
            static const float cx[4] = { -1, 1, 1, -1 };
            static const float cy[4] = { -1, -1, 1, 1 };
            static const float uu[4] = { 0, 1, 1, 0 };
            static const float vv[4] = { 0, 0, 1, 1 };
            pes6_ge_tpt q[4];
            for (int j = 0; j < 4; j++) {
                const float lx = cx[j] * hw, ly = cy[j] * hh;
                const float qx = ca * lx - sa * ly;
                const float qy = sa * lx + ca * ly;
                for (int d = 0; d < 3; d++)
                    (&q[j].x)[d] = pos[d] + qx * rx[d] + qy * ry[d];
                q[j].u = uu[j]; q[j].v = vv[j]; q[j].rgba = col;
            }
            wx_buf_tri(&q[0], &q[1], &q[2]);
            wx_buf_tri(&q[0], &q[2], &q[3]);
        }
    }
    wx_buf_flush();
}

/* 0x184200 / 0x1D3FF0: copos como quads texturados 0x2B01 (UV 0x397110: 0.9375..1,
 * 0..0.0625; el indice impar voltea U), tamano (i&3)*2+12 en unidades logicas (x0.2 en
 * vista) y color 200 -> GS 100 -> 0xC8 normalizado. */
static void snow_draw(const float view[12], float wide) {
    camera cam;
    camera_from(view, &cam);
    const float centre[3] = { -PS2_TO_WORLD * (W.origin[0] + 800.0f), 0.0f, PS2_TO_WORLD * (W.origin[2] + 800.0f) };
    float off[WIDE_COPIES][2];
    wx_tex_init();
    wx_buf_begin(g_wx_tex_top, WX_TEX2BT_W, WX_TEX2BT_H);
    const float rx[3] = { view[0], view[3], view[6] };
    const float ry[3] = { view[1], view[4], view[7] };
    static const float UV[2][8] = {
        { 0.9375f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0625f, 0.9375f, 0.0625f },
        { 1.0f, 0.0f, 0.9375f, 0.0f, 0.9375f, 0.0625f, 1.0f, 0.0625f },
    };
    const uint32_t col = 0xC8C8C8C8u;
    for (int i = 0; i < FLAKES; i++) {
        if (W.delay[i]) continue;
        const float lx = W.flake[i][0] + W.origin[0];
        const float ly = W.flake[i][1] + W.origin[1];
        const float lz = W.flake[i][2] + W.origin[2];
        const float cx = -PS2_TO_WORLD * lx, cy = PS2_TO_WORLD * ly, cz = PS2_TO_WORLD * lz;
        const float half = 0.1f * (float)(12 + 2 * (i & 3));   /* 0.2 * (size/2) */
        static const float cxv[4] = { -1, 1, 1, -1 };
        static const float cyv[4] = { -1, -1, 1, 1 };
        const float *uv = UV[i & 1];
        const float at[3] = { cx, cy, cz };
        const int copies = wide_copies(&cam, centre, 800.0f * PS2_TO_WORLD, wide, at, off);
        for (int k = 0; k < copies; k++) {
        pes6_ge_tpt q[4];
        for (int j = 0; j < 4; j++) {
            const float ox = cxv[j] * half, oy = cyv[j] * half;
            for (int d = 0; d < 3; d++)
                (&q[j].x)[d] = (d == 0 ? cx + off[k][0] : d == 1 ? cy : cz + off[k][1]) + ox * rx[d] + oy * ry[d];
            q[j].u = uv[j * 2];
            q[j].v = uv[j * 2 + 1] * 16.0f;                    /* tira superior de 8 filas */
            q[j].rgba = col;
        }
        wx_buf_tri(&q[0], &q[1], &q[2]);
        wx_buf_tri(&q[0], &q[2], &q[3]);
        }
    }
    wx_buf_flush();
}

static int draw(const float view[12], pes6_ge_pt *out, int max) {
    const int now = atomic_load_explicit(&g_now, memory_order_relaxed);
    const int kind = now & 0xFF, light = (now >> 8) & 1, force = (now >> 9) & 1;
    camera c;
    camera_from(view, &c);
    const uint32_t vblank = psp_display_vblanks();
    if (!W.vblank) W.vblank = vblank;
    if (kind != W.kind || light != W.light) {
        if (kind != CLEAR) reset(&c, light, force);
        W.kind = kind; W.light = light; W.vblank = vblank;
    }
    uint32_t steps = vblank - W.vblank;          /* PS2 moves them 60 times a second */
    if (steps > 4) steps = 4;
    W.vblank = vblank;
    if (psp_read8(PES6_PAUSED)) steps = 0;
    W.clock += (float)steps;

    if (kind == RAIN) {
        for (uint32_t s = 0; s < steps; s++) { rain_ramp(); rain_step(&c); }
        splash_update((int)steps);
        splash_triggers((int)steps);
    } else if (kind == SNOW) {
        for (uint32_t s = 0; s < steps; s++) snow_step(&c, light ? LIGHT_FLAKES : FLAKES);
        memset(S, 0, sizeof S);
    } else {
        memset(S, 0, sizeof S);
    }

    const int match = pes6_scene() == PES6_SCENE_MATCH && pes6_game_ovl_loaded();
    const int winter = pes6_weather_winter();
    if (!match || !winter) {
        for (int i = 0; i < PES6_CHARAS; i++) V[i].active = 0;
    } else {
        wx_vaho_update(W.clock);
    }

    mesh m = { out, 0, max };
    const float wide = pes6_ge_overlay_aspect() / (4.0f / 3.0f);     /* PS2's picture is 4:3 */
    if (kind == RAIN) {                          /* 0x184f10: lines a pixel wide, one colour */
        for (int i = 0; i < W.count; i++) {
            const float *p = W.drop[i];
            float depth = 0.0f;
            for (int j = 0; j < 3; j++) depth += (p[j] - c.pos[j]) * c.fwd[j];
            if (depth < 100.0f) continue;
            float centre[3], off[WIDE_COPIES][2];
            rain_box(&c, NEAR_BOX, centre);
            const int copies = wide_copies(&c, centre, RAIN_HALF[NEAR_BOX][0], wide, p, off);
            for (int k = 0; k < copies; k++) {
                const float a[3] = { p[0] + off[k][0], p[1], p[2] + off[k][1] };
                const float b[3] = { W.tail[i][0] + off[k][0], W.tail[i][1], W.tail[i][2] + off[k][1] };
                streak(&m, &c, a, b, depth * (0.5f / 1430.0f), 0x60DBDBDBu, 0x60DBDBDBu);
            }
        }
    }
    if (kind == RAIN) splash_draw();
    if (kind == SNOW) snow_draw(view, wide);
    if (match && winter) vaho_draw(view);
    if (m.n < max) m.n += pes6_skill_debug_overlay(out + m.n, max - m.n);
    return m.n;
}

void pes6_weather_init(void) {
    const char *tn = getenv("PES6_TEST_NIGHT");
    g_test_night = tn && *tn && *tn != '0';
    wx_tex_init();
    pes6_ge_set_overlay(draw);
    psp_hook_scene3d_set_flags = set_flags;
}
