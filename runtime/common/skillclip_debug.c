/* skillclip_debug.c — overlay de debug de fintas dedicado (nunca pasa por weather.c).
 * Solo se registra en el GE cuando rules.c llama a skillclip_debug_set() con un
 * manifiesto SkillClipSpec activo y PES6_SKILL_DEBUG=1; skillclip_debug_clear() lo quita. */
#include "skillclip_debug.h"
#include <math.h>
#include <string.h>
#ifndef PES6_SKILL_NO_GE
#include "ge.h"
#endif

static struct {
    int on, state;
    float bx, bz, ex, ez, ix, iz, fx, fz;
} g_dbg;

#ifndef PES6_SKILL_NO_GE
static int g_dbg_registered;

/* Quad horizontal pequeno (2 triangulos) en (x,z) a la altura y. */
static int quad(pes6_ge_pt *o, int n, int max, float x, float z, float r, uint32_t rgba) {
    if (n + 6 > max) return n;
    pes6_ge_pt a = { x - r, 3.0f, z - r, rgba }, b = { x + r, 3.0f, z - r, rgba };
    pes6_ge_pt c = { x + r, 3.0f, z + r, rgba }, d = { x - r, 3.0f, z + r, rgba };
    o[n++] = a; o[n++] = b; o[n++] = c;
    o[n++] = a; o[n++] = c; o[n++] = d;
    return n;
}
static int line_thick(pes6_ge_pt *o, int n, int max, float x0, float z0, float x1, float z1,
                      float r, uint32_t rgba) {
    float dx = x1 - x0, dz = z1 - z0, len = sqrtf(dx * dx + dz * dz);
    if (len < 1e-4f) return n;
    float nx = -dz / len * r, nz = dx / len * r;
    if (n + 6 > max) return n;
    pes6_ge_pt a = { x0 - nx, 3.0f, z0 - nz, rgba }, b = { x0 + nx, 3.0f, z0 + nz, rgba };
    pes6_ge_pt c = { x1 + nx, 3.0f, z1 + nz, rgba }, d = { x1 - nx, 3.0f, z1 - nz, rgba };
    o[n++] = a; o[n++] = b; o[n++] = c;
    o[n++] = a; o[n++] = c; o[n++] = d;
    return n;
}

static int skill_debug_ge_cb(const float view[12], pes6_ge_pt *out, int max) {
    (void)view;
    return pes6_skill_debug_overlay(out, max);
}
#endif

int pes6_skill_debug_active(void) { return g_dbg.on; }

void skillclip_debug_clear(void) {
#ifndef PES6_SKILL_NO_GE
    if (g_dbg_registered) {
        pes6_ge_remove_overlay(skill_debug_ge_cb);
        g_dbg_registered = 0;
    }
#endif
    memset(&g_dbg, 0, sizeof g_dbg);
}

void skillclip_debug_set(float ball_x, float ball_z, float exp_x, float exp_z,
                         float imp_x, float imp_z, float foot_x, float foot_z, int foot_state) {
    g_dbg.bx = ball_x; g_dbg.bz = ball_z;
    g_dbg.ex = exp_x; g_dbg.ez = exp_z;
    g_dbg.ix = imp_x; g_dbg.iz = imp_z;
    g_dbg.fx = foot_x; g_dbg.fz = foot_z;
    g_dbg.state = foot_state;
    g_dbg.on = 1;
#ifndef PES6_SKILL_NO_GE
    if (!g_dbg_registered && pes6_ge_add_overlay(skill_debug_ge_cb) == 0) g_dbg_registered = 1;
#endif
}

#ifndef PES6_SKILL_NO_GE
int pes6_skill_debug_overlay(void *out, int max) {
    if (!g_dbg.on || !out || max < 6) return 0;
    pes6_ge_pt *o = (pes6_ge_pt *)out;
    int n = 0;
    /* trayectoria esperada (amarillo) balon actual (verde) a destino; impulso (cian) */
    n = line_thick(o, n, max, g_dbg.bx, g_dbg.bz, g_dbg.ex, g_dbg.ez, 2.0f, 0xFFFFFF00u);
    n = quad(o, n, max, g_dbg.bx, g_dbg.bz, 7.0f, 0xFF00FF00u);
    n = quad(o, n, max, g_dbg.ex, g_dbg.ez, 5.0f, 0xFFFFFF00u);
    n = line_thick(o, n, max, g_dbg.bx, g_dbg.bz, g_dbg.bx + g_dbg.ix * 25.0f, g_dbg.bz + g_dbg.iz * 25.0f,
                   2.5f, 0xFF00FFFFu);
    /* marca footLock solo con bloqueo activo: verde = locked dentro de maxAllowedSlip,
     * rojo = slip por encima del limite; state 0 = sin footLock activo */
    if (g_dbg.state != 0) {
        uint32_t fc = (g_dbg.state < 0) ? 0xFFFF0000u : 0xFF00FF00u;
        n = quad(o, n, max, g_dbg.fx, g_dbg.fz, 6.0f, fc);
    }
    return n;
}
#else
int pes6_skill_debug_overlay(void *out, int max) { (void)out; (void)max; return 0; }
#endif
