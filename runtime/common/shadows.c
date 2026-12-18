/* PES6PORT -- sombras dinamicas de PES 6 PS2 (docs/66, docs/78).
 *
 * Evidencia PS2 (GS dump g033 de Nou Camp, docs/66): una sola pasada sin textura, color negro
 * y mezcla multiplicativa con alfa por vertice 0..128; 4 copias de una plantilla humanoide de
 * 18 vertices/28 triangulos por jugador (estrella/X en los pies) y 4 copias de la malla del
 * balon. El alfa base por altura es ~10 en los pies, ~4..5 a media altura y 0 en la cabeza; un
 * factor por distancia a camara lo multiplica (jugador lejano ~1, cercano ~2.2).
 *
 * En el port se dibuja despues de la escena (ge.c llama al callback de sombras antes del overlay
 * de clima), con color por vertice RGBA negro+alfa y blend source-over, que con Cs=0 es
 * Cd*(1-As/255), equivalente a la mezcla PS2 Cd*(1-As/128). Z-test GEQUAL contra el cesped y sin
 * escribir profundidad: los pixeles tapados por jugadores se descartan.
 *
 * Unidades del juego: y negativa hacia arriba, cesped en y=0. La altura de un jugador es ~650 u
 * (cabeza a 600..680 en docs/21 y bbox del cuerpo PS2 y -18..674 en docs/76); el balon r=30 u. */
#include "shadows.h"

#include "ge.h"
#include "pes6_game.h"

#include <psprecomp/hle.h>

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* El runtime nativo trabaja en las unidades del mundo P6M/GE (1 u = 2 cm: pitch x +-2693,
 * z +-1746, jugador ~86 u), mientras que chara->pos y ball->pos estan en unidades de logica
 * (campo x +-13465 -> 2693 = x0.2; docs/21, docs/66, docs/78). */
#define LOGIC_TO_WORLD  0.2f
#define SHADOW_H        86.0f    /* altura del maniqui PS2 en unidades de mundo (~1.72 m) */
#define BALL_R          6.4f     /* radio del balon: 32 u de logica -> 6.4 de mundo */
#define GROUND_LIFT     (-1.5f)  /* ligeramente sobre el cesped (y negativa = arriba) */
#define BALL_GROUND_Y   32.0f    /* pos.y de logica en reposo: -32 */

/* 4 focos de estadio (desplazamiento horizontal por unidad de altura del maniqui). En el GS
 * de PS2 (docs/66) cada brazo mide ~0.6..1.1 veces la altura del jugador; direcciones
 * repartidas en los 4 cuadrantes, dos hacia +x y dos hacia -x. */
static const float LIGHT_DIR[4][2] = {
    {  0.82f,  0.22f },
    {  0.55f, -0.78f },
    { -0.90f,  0.16f },
    { -0.48f, -0.82f },
};

/* Anillos del maniqui (3 x 6 = 18 vertices): pies, torso/hombros y cabeza. Silueta estrecha
 * (ancho total ~0.16 de la altura) para que las 4 copias se lean como brazos y no como una
 * mancha. El alfa es el alfa PS2 base (0..128) por altura: 10 abajo, ~5 a media altura, 0 arriba. */
enum { RINGS = 3, SIDES = 6 };
static const float RING_H[RINGS] = { 0.00f, 0.52f, 0.98f };
static const float RING_W[RINGS] = { 4.0f, 5.5f, 3.0f };   /* semiancho local x (hombros) */
static const float RING_D[RINGS] = { 2.5f, 3.5f, 2.5f };   /* semiprofundidad local z */
static const float RING_A[RINGS] = { 10.0f, 5.0f, 0.0f };
static float g_ring[RINGS][SIDES][2];                          /* elipse escalada por anillo */
static int g_ready;

static int enabled(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("PES6_SHADOWS");
        on = !(e && *e == '0');
    }
    return on;
}

static uint32_t shadow_col(float a_ps2, float factor) {
    float a = a_ps2 * factor * 255.0f / 128.0f;
    if (a <= 0.0f) return 0u;
    if (a > 255.0f) a = 255.0f;
    return (uint32_t)(a + 0.5f) << 24;          /* RGB negro; alfa en bits 24..31 */
}

static void add_tri(pes6_ge_pt *out, int *n, int max, const float p[3][3], const uint32_t c[3]) {
    if (*n + 3 > max) return;
    for (int k = 0; k < 3; k++, (*n)++) {
        out[*n].x = p[k][0];
        out[*n].y = p[k][1];
        out[*n].z = p[k][2];
        out[*n].rgba = c[k];
    }
}

static float camera_factor(const float view[12], float x, float y, float z) {
    const float depth = x * view[2] + y * view[5] + z * view[8] + view[11];
    if (!(depth > 20.0f)) return 0.0f;          /* detras de la camara o sin vista valida */
    float f = 3300.0f / depth;                  /* lejano (~3300) 1.0, cercano (~1500) 2.2 */
    if (f < 0.80f) f = 0.80f;
    if (f > 2.3f) f = 2.3f;
    return f;
}

static void player_shadow(pes6_ge_pt *out, int *n, int max, const pes6_chara *c, const float view[12]) {
    const float lx0 = c->pos.x, ly0 = c->pos.y, lz0 = c->pos.z;
    if (!isfinite(lx0) || !isfinite(ly0) || !isfinite(lz0)) return;
    if (fabsf(lx0) > 16000.0f || fabsf(lz0) > 10000.0f || ly0 > 100.0f || ly0 < -1200.0f) return;
    const float px = lx0 * LOGIC_TO_WORLD, py = ly0 * LOGIC_TO_WORLD, pz = lz0 * LOGIC_TO_WORLD;
    const float factor = camera_factor(view, px, py, pz);
    if (factor <= 0.0f) return;

    /* orientacion del cuerpo (facing 16 bits = vuelta completa) */
    const float ang = (float)c->facing * (6.28318530718f / 65536.0f);
    const float ca = cosf(ang), sa = sinf(ang);

    /* posicion de cada vertice del maniqui en el suelo y su altura sobre el cesped */
    float base[RINGS][SIDES][3];                /* x, z, altura sobre el suelo */
    for (int r = 0; r < RINGS; r++) {
        const float wy = py - RING_H[r] * SHADOW_H;      /* y negativa = arriba */
        float above = -wy;
        if (above < 0.0f) above = 0.0f;
        for (int k = 0; k < SIDES; k++) {
            const float lx = g_ring[r][k][0], lz = g_ring[r][k][1];
            base[r][k][0] = px + lx * ca - lz * sa;
            base[r][k][1] = pz + lx * sa + lz * ca;
            base[r][k][2] = above;
        }
    }

    for (int d = 0; d < 4; d++) {
        const float dx = LIGHT_DIR[d][0], dz = LIGHT_DIR[d][1];
        float p[RINGS][SIDES][3];
        uint32_t col[RINGS][SIDES];
        for (int r = 0; r < RINGS; r++) {
            const uint32_t cr = shadow_col(RING_A[r], factor);
            for (int k = 0; k < SIDES; k++) {
                p[r][k][0] = base[r][k][0] + base[r][k][2] * dx;
                p[r][k][1] = GROUND_LIFT;
                p[r][k][2] = base[r][k][1] + base[r][k][2] * dz;
                col[r][k] = cr;
            }
        }
        for (int r = 0; r + 1 < RINGS; r++) {
            for (int k = 0; k < SIDES; k++) {
                const int k1 = (k + 1) % SIDES;
                const float t0[3][3] = {
                    { p[r][k][0],   p[r][k][1],   p[r][k][2] },
                    { p[r][k1][0],  p[r][k1][1],  p[r][k1][2] },
                    { p[r+1][k][0], p[r+1][k][1], p[r+1][k][2] },
                };
                const float t1[3][3] = {
                    { p[r][k1][0],   p[r][k1][1],   p[r][k1][2] },
                    { p[r+1][k1][0], p[r+1][k1][1], p[r+1][k1][2] },
                    { p[r+1][k][0],  p[r+1][k][1],  p[r+1][k][2] },
                };
                const uint32_t c0[3] = { col[r][k], col[r][k1], col[r+1][k] };
                const uint32_t c1[3] = { col[r][k1], col[r+1][k1], col[r+1][k] };
                add_tri(out, n, max, t0, c0);
                add_tri(out, n, max, t1, c1);
            }
        }
    }
}

/* Sombra del balon: disco de 10 lados en el suelo, 4 copias desplazadas por la altura del centro
 * sobre el radio (en reposo las 4 coinciden, como en PS2; en el aire se separan). */
static void ball_shadow(pes6_ge_pt *out, int *n, int max, const pes6_ball *b, const float view[12]) {
    const float lbx = b->pos.x, lby = b->pos.y, lbz = b->pos.z;
    if (!isfinite(lbx) || !isfinite(lby) || !isfinite(lbz)) return;
    if (fabsf(lbx) > 16000.0f || fabsf(lbz) > 10000.0f || lby > 100.0f || lby < -1500.0f) return;
    const float bx = lbx * LOGIC_TO_WORLD, by = lby * LOGIC_TO_WORLD, bz = lbz * LOGIC_TO_WORLD;
    const float factor = camera_factor(view, bx, by, bz);
    if (factor <= 0.0f) return;
    /* altura del centro sobre el radio (en logica, como pos.y) -> unidades de mundo */
    float above = (-lby - BALL_GROUND_Y) * LOGIC_TO_WORLD;
    if (above < 0.0f) above = 0.0f;
    float fade = 1.0f / (1.0f + above / 180.0f);         /* suave si esta muy alto */
    const uint32_t cc = shadow_col(9.5f, factor * fade);
    if (!(cc >> 24)) return;

    enum { BALL_SIDES = 10 };
    for (int d = 0; d < 4; d++) {
        const float dx = LIGHT_DIR[d][0], dz = LIGHT_DIR[d][1];
        const float cx = bx + above * dx, cz = bz + above * dz;
        for (int k = 0; k < BALL_SIDES; k++) {
            const float a0 = (float)k * 6.28318530718f / (float)BALL_SIDES;
            const float a1 = (float)(k + 1) * 6.28318530718f / (float)BALL_SIDES;
            const float t[3][3] = {
                { cx, GROUND_LIFT, cz },
                { cx + cosf(a0) * BALL_R, GROUND_LIFT, cz + sinf(a0) * BALL_R },
                { cx + cosf(a1) * BALL_R, GROUND_LIFT, cz + sinf(a1) * BALL_R },
            };
            const uint32_t c[3] = { cc, cc, cc };
            add_tri(out, n, max, t, c);
        }
    }
}

static int draw(const float view[12], pes6_ge_pt *out, int max) {
    if (!enabled() || !out || max < 3) return 0;
    const uint32_t sc = pes6_scene();
    if (sc != PES6_SCENE_MATCH && sc != PES6_SCENE_TRAINING && sc != PES6_SCENE_WIRELESS)
        return 0;
    if (!pes6_game_ovl_loaded()) return 0;
    if (!g_ready) {
        for (int r = 0; r < RINGS; r++)
            for (int k = 0; k < SIDES; k++) {
                const float a = (float)k * 6.28318530718f / (float)SIDES + 0.5235987756f;
                g_ring[r][k][0] = cosf(a) * RING_W[r];
                g_ring[r][k][1] = sinf(a) * RING_D[r];
            }
        g_ready = 1;
    }

    int n = 0, players = 0;
    for (int i = 1; i < PES6_CHARAS; i++) {
        const pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim || !psp_read32(c->anim)) continue;
        const int before = n;
        player_shadow(out, &n, max, c, view);
        if (n > before) players++;
    }
    const pes6_ball *b = pes6_ball_obj();
    if (b) ball_shadow(out, &n, max, b, view);

    static int log = -1;
    if (log < 0) { const char *e = getenv("PES6_SHADOW_LOG"); log = e && *e && *e != '0'; }
    if (log) {
        static uint64_t last;
        const uint64_t vb = psp_display_vblanks();
        if (vb - last >= 600) {
            last = vb;
            fprintf(stderr, "[shadows] %d jugadores con sombra, %d vertices\n", players, n);
        }
    }
    return n;
}

void pes6_shadows_init(void) {
    g_ready = 0;
    if (!enabled()) {
        fprintf(stderr, "[shadows] desactivadas (PES6_SHADOWS=0)\n");
        return;
    }
    pes6_ge_set_shadow(draw);
    fprintf(stderr, "[shadows] sombras PS2: 4 proyecciones por jugador/balon (PES6_SHADOWS=0 apaga)\n");
}
