/* PES6PORT -- sombras dinamicas de PES 6 PS2 (docs/66, docs/78).
 *
 * Evidencia PS2 (GS dumps de Nou Camp):
 * - Dia despejado (`g035`): UNA silueta proyectada en diagonal (262 tri/144 posiciones el
 *   jugador y la malla real del balon), sin textura, negro multiplicativo, alfa por altura.
 * - Noche despejada (`g033`): la sombra de estrella, 4 proyecciones de la plantilla 18v/28t
 *   por jugador (4 focos) y 4 copias de la malla del balon.
 * - Lluvia/nublado (`g037`): sombras de punto, quads con la mascara alfa 0x0081 de 0_text.afs
 *   (atlas 128x128: silueta diagonal, punto y estrella); aqui se dibujan como discos radiales
 *   sin textura (mas suaves que un blob cuadrado) bajo los objetos cercanos.
 * Ademas, en dia/noche hay quads de contacto con alfa reducido (`g036`/`g034`); se imitan con
 * un blob suave de alfa bajo.
 *
 * El pase se dibuja despues de la escena (ge.c llama al callback antes del clima) con color
 * por vertice RGBA negro+alfa y blend source-over, que con Cs=0 es Cd*(1-As/255), equivalente a
 * Cd*(1-As/128) de la PS2. En dia/noche ztest=0 (ZTST=ALWAYS) y antes de jugadores; en punto
 * se usa el mismo pase.
 *
 * Unidades: campo P6M/GE (1 u ~ 2 cm), jugador ~86 u (SHADOW_H), balon r=6.4 u. */
#include "shadows.h"

#include "ge.h"
#include "pes6_game.h"
#include "weather.h"

#include <psprecomp/hle.h>

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOGIC_TO_WORLD  0.2f
#define SHADOW_H        86.0f
#define BALL_R          6.4f
#define GROUND_LIFT     (-1.5f)
#define BALL_GROUND_Y   32.0f

/* 4 focos de estadio para la sombra de estrella (noche). */
static const float LIGHT_DIR[4][2] = {
    {  0.82f,  0.22f },
    {  0.55f, -0.78f },
    { -0.90f,  0.16f },
    { -0.48f, -0.82f },
};
/* Sol de dia: una sola proyeccion larga en diagonal (g035). */
static const float SUN_DIR[2] = { 1.15f, -0.95f };

enum { MODE_SUN, MODE_STAR, MODE_POINT };

/* Anillos del maniqui (3 x 6 = 18 vertices): pies, torso/hombros y cabeza. */
enum { RINGS = 3, SIDES = 6 };
static const float RING_H[RINGS] = { 0.00f, 0.52f, 0.98f };
static const float RING_W[RINGS] = { 4.0f, 5.5f, 3.0f };
static const float RING_D[RINGS] = { 2.5f, 3.5f, 2.5f };
static const float RING_A[RINGS] = { 10.0f, 5.0f, 0.0f };
static float g_ring[RINGS][SIDES][2];
static int g_ready;

static int enabled(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("PES6_SHADOWS");
        on = !(e && *e == '0');
    }
    return on;
}

static int shadow_mode(void) {
    static int forced = -1;
    if (forced < 0) {
        forced = -2;
        const char *e = getenv("PES6_SHADOW_MODE");
        if (e && *e) {
            if (!strcmp(e, "sun") || !strcmp(e, "sombra")) forced = MODE_SUN;
            else if (!strcmp(e, "star") || !strcmp(e, "estrella")) forced = MODE_STAR;
            else if (!strcmp(e, "point") || !strcmp(e, "punto")) forced = MODE_POINT;
        }
    }
    if (forced >= 0) return forced;
    const int wk = pes6_weather_kind();
    if (wk == 1 || wk == 2 || wk == 3) return MODE_POINT;   /* lluvia/nieve/cubierto */
    return pes6_weather_night() ? MODE_STAR : MODE_SUN;
}

static const char *mode_name(int m) {
    return m == MODE_SUN ? "silueta" : m == MODE_STAR ? "estrella" : "punto";
}

static uint32_t shadow_col(float a_ps2, float factor) {
    float a = a_ps2 * factor * 255.0f / 128.0f;
    if (a <= 0.0f) return 0u;
    if (a > 255.0f) a = 255.0f;
    return (uint32_t)(a + 0.5f) << 24;
}

static uint32_t scale_col(uint32_t c, float f) {
    float a = (float)(c >> 24) * f;
    if (a <= 0.0f) return 0u;
    if (a > 255.0f) a = 255.0f;
    return (uint32_t)(a + 0.5f) << 24;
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
    if (!(depth > 20.0f)) return 0.0f;
    float f = 3300.0f / depth;
    if (f < 0.80f) f = 0.80f;
    if (f > 2.3f) f = 2.3f;
    return f;
}

/* Blob radial (sombra de punto / contacto): 8 lados, 2 anillos, 24 triangulos = 72 vertices.
 * Centro con alfa maxima, anillo interior al 55% y borde exterior con alfa 0. */
static void point_blob(pes6_ge_pt *out, int *n, int max, float cx, float cz, float radius,
                       uint32_t center) {
    enum { PSIDES = 8 };
    if (!(center >> 24) || !(radius > 0.0f)) return;
    const uint32_t c_in = scale_col(center, 0.55f);
    const uint32_t c_out = 0u;
    float ix[PSIDES], iz[PSIDES], ox[PSIDES], oz[PSIDES];
    for (int k = 0; k < PSIDES; k++) {
        const float a = (float)k * 6.28318530718f / (float)PSIDES;
        const float ca = cosf(a), sa = sinf(a);
        ix[k] = cx + ca * radius * 0.55f;
        iz[k] = cz + sa * radius * 0.55f;
        ox[k] = cx + ca * radius;
        oz[k] = cz + sa * radius;
    }
    for (int k = 0; k < PSIDES; k++) {
        const int k1 = (k + 1) % PSIDES;
        const float t0[3][3] = {
            { cx, GROUND_LIFT, cz }, { ix[k], GROUND_LIFT, iz[k] }, { ix[k1], GROUND_LIFT, iz[k1] },
        };
        const uint32_t c0[3] = { center, c_in, c_in };
        add_tri(out, n, max, t0, c0);
        const float t1[3][3] = {
            { ix[k], GROUND_LIFT, iz[k] }, { ox[k], GROUND_LIFT, oz[k] }, { ix[k1], GROUND_LIFT, iz[k1] },
        };
        const uint32_t c1[3] = { c_in, c_out, c_in };
        add_tri(out, n, max, t1, c1);
        const float t2[3][3] = {
            { ix[k1], GROUND_LIFT, iz[k1] }, { ox[k], GROUND_LIFT, oz[k] }, { ox[k1], GROUND_LIFT, oz[k1] },
        };
        const uint32_t c2[3] = { c_in, c_out, c_out };
        add_tri(out, n, max, t2, c2);
    }
}

/* Escala efectiva logica -> mundo para el balon. */
static float g_scale_x = LOGIC_TO_WORLD, g_scale_z = LOGIC_TO_WORLD;

static void emit_player_shape(pes6_ge_pt *out, int *n, int max, float base[RINGS][SIDES][3],
                              float dx, float dz, float factor) {
    float p[RINGS][SIDES][3];
    uint32_t col[RINGS][SIDES];
    for (int r = 0; r < RINGS; r++) {
        const uint32_t cr = shadow_col(RING_A[r], factor);
        for (int k = 0; k < SIDES; k++) {
            col[r][k] = cr;
            p[r][k][0] = base[r][k][0] + base[r][k][2] * dx;
            p[r][k][1] = GROUND_LIFT;
            p[r][k][2] = base[r][k][1] + base[r][k][2] * dz;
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

static void player_shadow(pes6_ge_pt *out, int *n, int max, int idx, const pes6_chara *c,
                          const float view[12], int mode, int *used_node,
                          float node_w[3], float logic_out[3]) {
    const float lx0 = c->pos.x, ly0 = c->pos.y, lz0 = c->pos.z;
    if (!isfinite(lx0) || !isfinite(ly0) || !isfinite(lz0)) return;
    if (fabsf(lx0) > 16000.0f || fabsf(lz0) > 10000.0f || ly0 > 100.0f || ly0 < -1200.0f) return;

    float px = lx0 * g_scale_x, py = ly0 * LOGIC_TO_WORLD, pz = lz0 * g_scale_z;
    float ax = 1.0f, az = 0.0f;
    int from_node = 0;
    const uint32_t node = pes6_chara_render_node(idx);
    const float *m = node ? (const float *)psp_mem_ptr(node + PES6_NODE_MATRIX, 0x40) : NULL;
    if (m && isfinite(m[12]) && isfinite(m[13]) && isfinite(m[14])) {
        px = m[12]; py = m[13]; pz = m[14];
        float cx = m[0], cz = m[2], dx = m[8], dz = m[10];
        float lx = sqrtf(cx * cx + cz * cz), lz = sqrtf(dx * dx + dz * dz);
        if (lx > 1e-4f) { ax = cx / lx; az = cz / lx; }
        (void)lz;
        from_node = 1;
        if (fabsf(lx0) > 300.0f) {
            const float sx = px / lx0;
            if (isfinite(sx) && fabsf(sx) > 0.08f && fabsf(sx) < 0.5f) g_scale_x = sx;
        }
        if (fabsf(lz0) > 300.0f) {
            const float sz = pz / lz0;
            if (isfinite(sz) && fabsf(sz) > 0.08f && fabsf(sz) < 0.5f) g_scale_z = sz;
        }
    }
    if (used_node && !*used_node) { *used_node = from_node; node_w[0] = px; node_w[1] = py; node_w[2] = pz;
                                    logic_out[0] = lx0; logic_out[1] = ly0; logic_out[2] = lz0; }
    const float factor = camera_factor(view, px, py, pz);
    if (factor <= 0.0f) return;

    if (!from_node) {
        const float ang = (float)c->facing * (6.28318530718f / 65536.0f);
        ax = cosf(ang); az = sinf(ang);
    }

    /* Blob de punto/contacto: centro bajo los pies, radio ~0.45 de la altura del jugador. */
    float pf = factor / 2.3f;
    if (pf > 1.0f) pf = 1.0f;
    const float point_center = 62.0f * pf * pf;
    if (mode == MODE_POINT) {
        point_blob(out, n, max, px, pz, SHADOW_H * 0.45f, shadow_col(point_center, 1.0f));
        return;
    }

    float base[RINGS][SIDES][3];
    for (int r = 0; r < RINGS; r++) {
        const float wy = py - RING_H[r] * SHADOW_H;
        float above = -wy;
        if (above < 0.0f) above = 0.0f;
        for (int k = 0; k < SIDES; k++) {
            const float lx = g_ring[r][k][0], lz = g_ring[r][k][1];
            base[r][k][0] = px + lx * ax - lz * az;
            base[r][k][1] = pz + lx * az + lz * ax;
            base[r][k][2] = above;
        }
    }
    if (mode == MODE_SUN) {
        emit_player_shape(out, n, max, base, SUN_DIR[0], SUN_DIR[1], factor);
    } else {
        for (int d = 0; d < 4; d++)
            emit_player_shape(out, n, max, base, LIGHT_DIR[d][0], LIGHT_DIR[d][1], factor);
    }
    /* Contacto suave de dia/noche (los quads g036/g034 de PS2, con alfa menor). */
    const float contact = mode == MODE_SUN ? 0.55f : 0.40f;
    point_blob(out, n, max, px, pz, SHADOW_H * 0.45f, shadow_col(point_center * contact, 1.0f));
}

static void ball_shadow(pes6_ge_pt *out, int *n, int max, const pes6_ball *b,
                        const float view[12], int mode) {
    const float lbx = b->pos.x, lby = b->pos.y, lbz = b->pos.z;
    if (!isfinite(lbx) || !isfinite(lby) || !isfinite(lbz)) return;
    if (fabsf(lbx) > 16000.0f || fabsf(lbz) > 10000.0f || lby > 100.0f || lby < -1500.0f) return;
    const float bx = lbx * g_scale_x, by = lby * LOGIC_TO_WORLD, bz = lbz * g_scale_z;
    const float factor = camera_factor(view, bx, by, bz);
    if (factor <= 0.0f) return;
    float above = (-lby - BALL_GROUND_Y) * LOGIC_TO_WORLD;
    if (above < 0.0f) above = 0.0f;
    float fade = 1.0f / (1.0f + above / 180.0f);
    float pf = factor / 2.3f;
    if (pf > 1.0f) pf = 1.0f;

    if (mode == MODE_POINT) {
        const float a = 55.0f * pf * pf * fade;
        point_blob(out, n, max, bx, bz, BALL_R * 2.2f, shadow_col(a, 1.0f));
        return;
    }

    const uint32_t cc = shadow_col(9.5f, factor * fade);
    if (!(cc >> 24)) return;
    enum { BALL_SIDES = 10 };
    const int copies = mode == MODE_SUN ? 1 : 4;
    for (int d = 0; d < copies; d++) {
        const float dx = mode == MODE_SUN ? SUN_DIR[0] : LIGHT_DIR[d][0];
        const float dz = mode == MODE_SUN ? SUN_DIR[1] : LIGHT_DIR[d][1];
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
    const int mode = shadow_mode();
    if (!g_ready) {
        for (int r = 0; r < RINGS; r++)
            for (int k = 0; k < SIDES; k++) {
                const float a = (float)k * 6.28318530718f / (float)SIDES + 0.5235987756f;
                g_ring[r][k][0] = cosf(a) * RING_W[r];
                g_ring[r][k][1] = sinf(a) * RING_D[r];
            }
        g_ready = 1;
    }

    int n = 0, players = 0, used_node = 0;
    float node_w[3] = {0, 0, 0}, logic_out[3] = {0, 0, 0};
    for (int i = 1; i < PES6_CHARAS; i++) {
        const pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim || !psp_read32(c->anim)) continue;
        const int before = n;
        player_shadow(out, &n, max, i, c, view, mode, &used_node, node_w, logic_out);
        if (n > before) players++;
    }
    const pes6_ball *b = pes6_ball_obj();
    if (b) ball_shadow(out, &n, max, b, view, mode);

    static uint64_t last_log;
    const uint64_t vb = psp_display_vblanks();
    if (vb - last_log >= 600) {
        last_log = vb;
        fprintf(stderr, "[shadows] modo=%s %d jugadores, %d vertices; nodo=%d logica=(%.0f,%.0f,%.0f) mundo=(%.1f,%.1f,%.1f) escala=(%.3f,%.3f) balon=(%.0f,%.0f,%.0f)\n",
                mode_name(mode), players, n, used_node, logic_out[0], logic_out[1], logic_out[2],
                node_w[0], node_w[1], node_w[2], g_scale_x, g_scale_z,
                b ? b->pos.x : 0.0f, b ? b->pos.y : 0.0f, b ? b->pos.z : 0.0f);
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
    fprintf(stderr, "[shadows] sombras PS2: silueta (dia), estrella (noche) y punto (lluvia/nieve/cubierto); PES6_SHADOWS=0 apaga, PES6_SHADOW_MODE=sun|star|point fuerza\n");
}
