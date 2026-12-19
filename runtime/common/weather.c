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

/* ---- drawing (the GE's thread) ------------------------------------------- */

#define DROPS       72       /* 0x184A60: the rain at full */
#define FLAKES      42       /* 0x183F10: the snow's slots and its heavy count */
#define LIGHT_FLAKES 16      /* 0x184530 */

static struct {
    int kind, light;
    uint32_t vblank;
    float drop[DROPS][3], tail[DROPS][3];
    int varying, target, count, ramp, timer;     /* the rain's intensity (0x185670) */
    float flake[FLAKES][3];
    int delay[FLAKES], active;                   /* PS2 0x1845E0: delays and active count */
    float wind[4][3], origin[3];
    float prev_ball_dy;
    int ball_have, splash_cool;
    float pframe[PES6_CHARAS];
    int pside[PES6_CHARAS], pvalid[PES6_CHARAS];
    unsigned seed;
} W = { .seed = 0x2545F491u };

/* Salpicaduras PS2: 12 ranuras (0x18E140 crea, 0x18DB60 dibuja); 6 vertices hexagonales
 * (tabla 0x3975D0 de SLES_543.62). La vida baja 0.0614 por cuadro. */
#define SPLASH_N 12
static struct {
    float x, z, vx, vy, vz, scale, life, h[6];
} S[SPLASH_N];
static const float SPLASH_H[6][2] = {
    { 0.0f, 1.0f }, { -0.866f, 0.5f }, { -0.866f, -0.5f },
    { 0.0f, -1.0f }, { 0.866f, -0.5f }, { 0.866f, 0.5f },
};
#define PS2_TO_WORLD 0.2f   /* logica PS2 -> mundo P6M (docs/78) */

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

/* 0x1845e0: snow update exactly as the PS2, including the Z wrap to 0 past 1600 and the
 * 16-flake light cap. Al entrar al partido los copos ya estan activos (0x1843C0). */
static void snow_step(const camera *c, int most) {
    float o[3], shift[3];
    snow_origin(c, o);
    for (int j = 0; j < 3; j++) {                /* parallax as the camera moves */
        shift[j] = (W.origin[j] - o[j]) * (j == 1 ? 0.6f : 0.3f);
        W.origin[j] = o[j];
    }
    W.active = 0;
    for (int i = 0; i < FLAKES; i++) {
        if (W.delay[i]) continue;
        float *p = W.flake[i];
        for (int j = 0; j < 3; j++) p[j] += W.wind[i & 3][j] + shift[j];
        if (p[1] > 900.0f) { W.delay[i] = 1 + (int)rnd(60.0f); continue; }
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
            W.flake[i][0] = rnd(1600.0f);
            W.flake[i][2] = rnd(1600.0f);
            W.active++;
        }
    }
}

/* a wind across: -1.5..1.5, pushed away from 0 */
static float wind(void) {
    float v = rnd(3.0f) - 1.5f;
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
    for (int i = 0; i < FLAKES; i++) {           /* 0x183F10/0x1843C0: todos los copos activos al entrar */
        W.flake[i][0] = rnd(1600.0f); W.flake[i][1] = rnd(900.0f); W.flake[i][2] = rnd(1600.0f);
        W.delay[i] = 0;
    }
    if (light) {                                 /* nieve leve (0x184530): 16 activos; el resto espera su turno */
        for (int i = LIGHT_FLAKES; i < FLAKES; i++) W.delay[i] = 1 + (int)rnd(60.0f);
    }
    W.active = light ? LIGHT_FLAKES : FLAKES;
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

/* ---- salpicaduras (0x18E140 / 0x18DB60) ----------------------------------- */
static void splash_spawn(float scale, float x, float z, float dx, float dy, float dz) {
    const float len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!(len > 1e-5f)) return;
    int w = -1;
    for (int i = 0; i < SPLASH_N; i++) if (S[i].life <= 0.0f) { w = i; break; }
    if (w < 0) return;                           /* PS2 no recicla ranuras vivas */
    dx /= len; dy /= len; dz /= len;
    S[w].x = x; S[w].z = z; S[w].vx = dx; S[w].vy = dy; S[w].vz = dz;
    S[w].scale = scale; S[w].life = 1.0f;
    for (int i = 0; i < 6; i++) {
        float f = 1.0f + dy + dx * SPLASH_H[i][0] + dz * SPLASH_H[i][1];
        if (f < 0.0f) f = 0.0f; else if (f > 2.0f) f = 2.0f;
        S[w].h[i] = f * scale * 50.0f;           /* unidades PS2 (se pasan a mundo al dibujar) */
    }
}

static void splash_update(int steps) {
    if (steps <= 0) return;
    for (int i = 0; i < SPLASH_N; i++) if (S[i].life > 0.0f) {
        S[i].life -= 0.0614f * (float)steps;
        if (S[i].life < 0.0f) S[i].life = 0.0f;
    }
    if (W.splash_cool > 0) W.splash_cool -= steps;
    if (W.splash_cool < 0) W.splash_cool = 0;
}

/* Disparadores adaptados de game.ovl (0x99F8FC pies, 0x99FE10 balon). El balon usa la
 * escala exacta de 0x99FE10; los pies disparan al cerrar el ciclo de carrera con el pie
 * apoyado y la velocidad de la ficha, con el mismo 0x186470 -> 0x18E140. */
static void splash_triggers(int steps) {
    const uint32_t scene = pes6_scene();
    if (scene != PES6_SCENE_MATCH || !pes6_game_ovl_loaded() || psp_read8(PES6_PAUSED)) {
        W.ball_have = 0;
        for (int i = 0; i < PES6_CHARAS; i++) W.pvalid[i] = 0;
        return;
    }
    const float kstep = 1.0f / (pes6_step_30() > 0.01f ? pes6_step_30() : 1.0f);

    /* Balon: solo con el centro pegado al cesped. La escala y la direccion son las de
     * 0x99FE10 (desplazamiento por paso de 30 Hz normalizado a [0.3,1.8]). */
    const pes6_ball *b = pes6_ball_obj();
    if (b) {
        const float cx = b->pos.x, cy = b->pos.y, cz = b->pos.z;
        const float px = b->prev_pos.x, py = b->prev_pos.y, pz = b->prev_pos.z;
        if (isfinite(cx) && isfinite(cy) && isfinite(cz) && isfinite(px) && isfinite(py) && isfinite(pz) &&
            fabsf(cx) < 16000.0f && fabsf(cz) < 10000.0f && cy > -1600.0f && cy < 200.0f) {
            const float dx = (cx - px) * kstep, dy = (cy - py) * kstep, dz = (cz - pz) * kstep;
            const float dy2 = 2.0f * dy;
            float sc = sqrtf(dx * dx + dy2 * dy2 + dz * dz) / 51.0f;
            if (sc >= 1.8f || dy2 >= 36.0f) sc = 1.8f;
            if (dy2 < 12.0f) sc = 0.9f * sc - (12.0f - dy2) / 15.0f;
            const int bounce = W.ball_have && W.prev_ball_dy > 1.0f && dy < -1.0f && cy > -70.0f;
            if (bounce) {
                if (sc < 0.3f) sc = 0.3f; else if (sc > 1.5f) sc = 1.5f;
                if (W.splash_cool <= 0) {
                    splash_spawn(sc, -PS2_TO_WORLD * cx, PS2_TO_WORLD * cz, -dx, -dy, dz);
                    W.splash_cool = 3;
                }
            } else if (W.splash_cool <= 0 && cy > -44.0f && cy < 80.0f &&
                       (dx * dx + dz * dz) > 0.0f && sc >= 0.3f) {
                splash_spawn(sc, -PS2_TO_WORLD * cx, PS2_TO_WORLD * cz, -dx, -dy, dz);
                W.splash_cool = 3;
            }
            W.prev_ball_dy = dy;
            W.ball_have = 1;
        } else {
            W.ball_have = 0;
        }
    } else {
        W.ball_have = 0;
    }

    /* Pies: al completar el ciclo de animacion (frame vuelve al inicio) con el jugador
     * en el cesped y corriendo; alterna pie izquierdo/derecho. */
    for (int i = 1; i < PES6_CHARAS; i++) {
        const pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim || !psp_read32(c->anim) || c->pos.y > 60.0f || c->pos.y < -100.0f) {
            W.pvalid[i] = 0;
            continue;
        }
        const pes6_chara_anim *an = PES6_VIEW(pes6_chara_anim, c->anim);
        if (!an) { W.pvalid[i] = 0; continue; }
        const float sp = sqrtf(c->vel.x * c->vel.x + c->vel.z * c->vel.z) * kstep;
        const float fr = an->frame;
        if (!isfinite(fr) || !isfinite(sp)) { W.pvalid[i] = 0; continue; }
        if (W.pvalid[i] && sp > 8.0f && fr + 5.0f < W.pframe[i]) {
            const uint32_t node = pes6_chara_render_node(i);
            const float *m = node ? (const float *)psp_mem_ptr(node + PES6_NODE_MATRIX, 0x40) : NULL;
            float x, z;
            if (m && isfinite(m[12]) && isfinite(m[14])) { x = m[12]; z = m[14]; }
            else { x = -PS2_TO_WORLD * c->pos.x; z = PS2_TO_WORLD * c->pos.z; }
            const float ang = (float)c->heading * (6.28318530718f / 65536.0f);
            const float side = W.pside[i] ? 2.4f : -2.4f;
            W.pside[i] ^= 1;
            float sc = 0.25f + sp / 72.0f;
            if (sc < 0.2f) sc = 0.2f; else if (sc > 1.5f) sc = 1.5f;
            const float vx = -c->vel.x, vz = c->vel.z;
            splash_spawn(sc, x - sinf(ang) * side, z + cosf(ang) * side, vx, 0.0f, vz);
        }
        W.pframe[i] = fr;
        W.pvalid[i] = 1;
    }
    (void)steps;
}

static void splash_draw(mesh *m) {
    for (int i = 0; i < SPLASH_N; i++) {
        const float life = S[i].life;
        if (life <= 0.0f) continue;
        const float grow = (1.4f - life * life) * 1.7f;
        float ring[6][3];
        uint32_t col[6];
        const unsigned base_a = (unsigned)(life * 230.0f);
        for (int k = 0; k < 6; k++) {
            const float h = S[i].h[k];
            ring[k][0] = S[i].x + grow * (S[i].vx + SPLASH_H[k][0]) * 100.0f * PS2_TO_WORLD;
            ring[k][1] = -h * life * PS2_TO_WORLD;
            ring[k][2] = S[i].z + grow * (S[i].vz + SPLASH_H[k][1]) * 100.0f * PS2_TO_WORLD;
            unsigned a = h < 100.0f ? (unsigned)((float)base_a * h / 100.0f) : base_a;
            if (a > 255u) a = 255u;
            col[k] = (a << 24) | 0x00F0F0F0u;
        }
        const float ctr[3] = { S[i].x, 0.0f, S[i].z };
        unsigned ca = base_a > 255u ? 255u : base_a;
        const uint32_t cc = (ca << 24) | 0x00F0F0F0u;
        for (int k = 0; k < 6; k++) tri(m, ctr, cc, ring[k], col[k], ring[(k + 1) % 6], col[(k + 1) % 6]);
    }
}

static int draw(const float view[12], pes6_ge_pt *out, int max) {
    const int now = atomic_load_explicit(&g_now, memory_order_relaxed);
    const int kind = now & 0xFF, light = (now >> 8) & 1, force = (now >> 9) & 1;
    if (kind == CLEAR) {
        W.kind = CLEAR;
        memset(S, 0, sizeof S);
        W.ball_have = 0;
        W.splash_cool = 0;
        return 0;
    }
    camera c;
    camera_from(view, &c);
    const uint32_t vblank = psp_display_vblanks();
    if (kind != W.kind || light != W.light) {
        W.kind = kind; W.light = light; W.vblank = vblank;
        reset(&c, light, force);
    }
    uint32_t steps = vblank - W.vblank;          /* PS2 moves them 60 times a second */
    if (steps > 4) steps = 4;
    W.vblank = vblank;
    if (psp_read8(PES6_PAUSED)) steps = 0;

    for (uint32_t s = 0; s < steps; s++) {
        if (kind == RAIN) { rain_ramp(); rain_step(&c); }
        else if (kind == SNOW) snow_step(&c, light ? LIGHT_FLAKES : FLAKES);
    }
    if (kind == RAIN) {
        splash_update((int)steps);
        splash_triggers((int)steps);
    } else {
        memset(S, 0, sizeof S);
        W.ball_have = 0;
        W.splash_cool = 0;
    }

    mesh m = { out, 0, max };
    if (kind == RAIN) {                          /* 0x184f10: lines a pixel wide, one colour */
        for (int i = 0; i < W.count; i++) {
            const float *p = W.drop[i];
            float depth = 0.0f;
            for (int j = 0; j < 3; j++) depth += (p[j] - c.pos[j]) * c.fwd[j];
            if (depth < 100.0f) continue;
            streak(&m, &c, p, W.tail[i], depth * (0.5f / 1430.0f), 0x60DBDBDBu, 0x60DBDBDBu);
        }
        splash_draw(&m);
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
