/* PES6PORT -- sombras reales de jugador y balon en PES 6 (docs/78).
 *
 * La evidencia PS2 (docs/66) tiene tres formas: una silueta proyectada en diagonal en dia
 * despejado (`g035`), cuatro proyecciones en estrella de noche (`g033`) y una sombra de punto
 * en lluvia/nublado (`g037`). La PS2 dibuja la silueta de los jugadores con una plantilla de
 * baja poligonizacion; aqui se sustituye esa plantilla por la malla real que el GE acaba de
 * dibujar (con su skinning y su pose del cuadro), proyectada sobre el cesped y=-1.5 con color
 * negro y mezcla multiplicativa.
 *
 * Captura: ge.c llama a nuestro callback `caster` con los triangulos skineados en espacio de
 * mundo que dibuja en el cuadro (primitiva del juego o malla PS2 reemplazada). Solo se capturan
 * los jugadores mas cercanos a camara (PES6_SHADOWS_PLAYERS, 4 por defecto), igual que en el GS
 * de PS2 los jugadores del fondo no llevan sombra. El dibujo va al final del 3D, antes del clima,
 * con z-test GEQUAL contra la escena y sin escribir profundidad: asi la sombra queda bajo el
 * jugador y los pixeles tapados por su cuerpo se descartan.
 *
 * Direcciones: PES6_SHADOWS_LIGHTS="dx,dz[;dx,dz...]" (desplazamiento horizontal por unidad de
 * altura, en unidades de mundo). Sin esa variable se usan las direcciones de 4 cuadrantes que
 * estaban documentadas en docs/78. PES6_SHADOWS_STYLE=auto|day|night|point elige 1 proyeccion,
 * 4 en estrella o la vertical de contacto; auto usa dia con clima despejado y punto con
 * lluvia/nieve. PES6_SHADOWS=0 desactiva el modulo.
 *
 * Unidades: el mundo del GE tiene y negativa hacia arriba y el cesped en y=0; el balon usa la
 * posicion logica PS2 convertida con x=-0.2*x_logica, z=+0.2*z_logica (docs/78). */
#include "shadows.h"

#include "ge.h"
#include "pes6_game.h"
#include "weather.h"

#include <psprecomp/hle.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOGIC_TO_WORLD  0.2f
#define SHADOW_H        86.0f    /* altura del jugador en unidades de mundo (~1.72 m) */
#define BALL_R          6.4f     /* radio del balon: 32 u de logica -> 6.4 de mundo */
#define GROUND_LIFT     (-1.5f)  /* ligeramente sobre el cesped (y negativa = arriba) */
#define BALL_GROUND_Y   32.0f    /* pos.y de logica en reposo: -32 */
#define BASE_ALPHA      10.0f    /* alfa PS2 en los pies (0..128); decae linealmente con la altura */
#define MAX_LIGHTS      4
#define CAST_MAX_TRIS   65536
#define EMIT_CHUNK      6144     /* multiplo de 3: puntos por llamada a pes6_ge_emit_shadow */

/* 4 focos en los 4 cuadrantes (docs/78): dx,dz por unidad de altura sobre el cesped. */
static const float DEFAULT_LIGHT[MAX_LIGHTS][2] = {
    {  0.82f,  0.22f },
    {  0.55f, -0.78f },
    { -0.90f,  0.16f },
    { -0.48f, -0.82f },
};

enum { STYLE_DAY = 0, STYLE_NIGHT = 1, STYLE_POINT = 2 };

typedef struct { float p[9]; uint8_t pid; } ctri;

static int g_enabled;
static int g_style_req = -1;                 /* -1 auto, si no STYLE_* */
static float g_light[MAX_LIGHTS][2];
static int g_nlight;
static int g_players = 4;

static ctri *g_cap;
static int g_cap_n, g_cap_cap;
static int g_cap_drop;
static uint32_t g_sel_mask;                  /* jugadores a capturar en el siguiente cuadro */
static uint32_t g_node_cache;
static int g_pid_cache = -1, g_cur_pid = -1;

typedef struct { int ok; float x, y, z, depth, factor; } pinfo;
static pinfo g_pn[PES6_CHARAS];

static pes6_ge_pt g_emit[EMIT_CHUNK];
static int g_emit_n;
static int g_emit_tris;
static uint64_t g_dbg_want, g_dbg_pid, g_dbg_mask, g_dbg_tri;
static uint32_t g_dbg_node;
static int g_dbg_lastpid;

/* ---- configuracion ------------------------------------------------------- */

static int parse_style(const char *s) {
    if (!s || !*s || !strcmp(s, "auto")) return -1;
    if (!strcmp(s, "day") || !strcmp(s, "dia")) return STYLE_DAY;
    if (!strcmp(s, "night") || !strcmp(s, "noche") || !strcmp(s, "star")) return STYLE_NIGHT;
    if (!strcmp(s, "point") || !strcmp(s, "punto") || !strcmp(s, "rain")) return STYLE_POINT;
    fprintf(stderr, "[shadows] PES6_SHADOWS_STYLE invalido '%s' (auto|day|night|point)\n", s);
    return -1;
}

static void parse_lights(const char *s) {
    int n = 0;
    const char *p = s;
    while (p && *p && n < MAX_LIGHTS) {
        float dx, dz;
        char *end = NULL;
        dx = strtof(p, &end);
        if (end == p || *end != ',') break;
        p = end + 1;
        dz = strtof(p, &end);
        if (end == p || !isfinite(dx) || !isfinite(dz)) break;
        g_light[n][0] = dx; g_light[n][1] = dz; n++;
        p = end;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == ';') p++;
        else break;
    }
    if (n > 0) {
        g_nlight = n;
        fprintf(stderr, "[shadows] luces propias (%d):", n);
        for (int i = 0; i < n; i++) fprintf(stderr, " (%.2f,%.2f)", g_light[i][0], g_light[i][1]);
        fputc('\n', stderr);
    } else {
        fprintf(stderr, "[shadows] PES6_SHADOWS_LIGHTS invalido, se usan las direcciones por defecto\n");
    }
}

static int enabled(void) { return g_enabled; }

static void init_config(void) {
    const char *e = getenv("PES6_SHADOWS");
    g_enabled = !(e && *e == '0');
    if (!g_enabled) return;
    g_style_req = parse_style(getenv("PES6_SHADOWS_STYLE"));
    memcpy(g_light, DEFAULT_LIGHT, sizeof g_light);
    g_nlight = MAX_LIGHTS;
    const char *l = getenv("PES6_SHADOWS_LIGHTS");
    if (l && *l) parse_lights(l);
    const char *n = getenv("PES6_SHADOWS_PLAYERS");
    if (n && *n) {
        int v = atoi(n);
        if (v < 1) v = 1;
        if (v > PES6_CHARAS - 1) v = PES6_CHARAS - 1;
        g_players = v;
    }
}

/* ---- captura de la malla skineada dibujada por el GE -------------------- */

static void caster_reset(void *ctx) {
    (void)ctx;
    g_cap_n = 0;
}

static int caster_want(void *ctx) {
    (void)ctx;
    g_dbg_want++;
    if (!enabled()) return 0;
    const uint32_t sc = pes6_scene();
    if (sc != PES6_SCENE_MATCH && sc != PES6_SCENE_TRAINING && sc != PES6_SCENE_WIRELESS) return 0;
    if (!pes6_game_ovl_loaded()) return 0;
    const uint32_t node = pes6_ge_node();
    g_dbg_node = node;
    if (node != g_node_cache) {
        g_node_cache = node;
        g_pid_cache = -1;
        if (node) {
            for (int i = 1; i < PES6_CHARAS; i++)
                if (pes6_chara_render_node(i) == node) { g_pid_cache = i; break; }
        }
    }
    const int pid = g_pid_cache;
    g_dbg_lastpid = pid;
    if (pid <= 0 || pid >= PES6_CHARAS) return 0;
    g_dbg_pid++;
    if (!(g_sel_mask & (1u << pid))) return 0;
    g_dbg_mask++;
    g_cur_pid = pid;
    return 1;
}

static void caster_tri(const float p[9], void *ctx) {
    (void)ctx;
    const int pid = g_cur_pid;
    if (pid <= 0 || pid >= PES6_CHARAS) return;
    g_dbg_tri++;
    if (g_cap_n >= g_cap_cap) {
        if (g_cap_cap >= CAST_MAX_TRIS) { g_cap_drop++; return; }
        int nc = g_cap_cap ? g_cap_cap * 2 : 4096;
        if (nc > CAST_MAX_TRIS) nc = CAST_MAX_TRIS;
        ctri *q = realloc(g_cap, (size_t)nc * sizeof *q);
        if (!q) { g_cap_drop++; return; }
        g_cap = q; g_cap_cap = nc;
    }
    ctri *t = &g_cap[g_cap_n++];
    memcpy(t->p, p, 9 * sizeof(float));
    t->pid = (uint8_t)pid;
}

/* ---- proyeccion y emision ------------------------------------------------ */

static uint32_t shadow_col(float a_ps2, float factor) {
    float a = a_ps2 * factor * 255.0f / 128.0f;
    if (a <= 0.0f) return 0u;
    if (a > 255.0f) a = 255.0f;
    return (uint32_t)(a + 0.5f) << 24;          /* RGB negro; alfa en bits 24..31 */
}

static void flush_emit(void) {
    if (g_emit_n >= 3) pes6_ge_emit_shadow(g_emit, g_emit_n);
    g_emit_n = 0;
}

static void push_tri(const float p[3][3], const uint32_t c[3]) {
    if (g_emit_n + 3 > EMIT_CHUNK) flush_emit();
    for (int k = 0; k < 3; k++, g_emit_n++) {
        g_emit[g_emit_n].x = p[k][0];
        g_emit[g_emit_n].y = p[k][1];
        g_emit[g_emit_n].z = p[k][2];
        g_emit[g_emit_n].rgba = c[k];
    }
    g_emit_tris++;
}

/* Un vertice de la malla real: altura sobre el cesped h=-y; se proyecta a lo largo de la
 * direccion (dx,dz) por unidad de altura. Alfa PS2 por altura: 10 en los pies, 0 en la cabeza. */
static void project_vertex(const float src[3], float dx, float dz, float factor,
                           float out[3], uint32_t *col) {
    float h = -src[1];
    if (h < 0.0f) h = 0.0f;
    out[0] = src[0] + h * dx;
    out[1] = GROUND_LIFT;
    out[2] = src[2] + h * dz;
    const float a = BASE_ALPHA * (1.0f - h / SHADOW_H);
    *col = shadow_col(a > 0.0f ? a : 0.0f, factor);
}

/* El GE del juego envia vista identidad y las matrices de hueso ya en espacio de camara
 * (ge.c lo documenta en overlay_mark: "the bones carry the camera"). La geometria capturada
 * esta, por tanto, en espacio de vista; se devuelve a mundo invirtiendo la vista principal
 * (rotacion traspuesta y traslacion) antes de proyectarla sobre el cesped. */
static void view_to_world(const float view[12], const float in[3], float out[3]) {
    const float dx = in[0] - view[9], dy = in[1] - view[10], dz = in[2] - view[11];
    out[0] = dx * view[0] + dy * view[1] + dz * view[2];
    out[1] = dx * view[3] + dy * view[4] + dz * view[5];
    out[2] = dx * view[6] + dy * view[7] + dz * view[8];
}

static void emit_mesh_tri(const ctri *t, const float view[12], float dx, float dz, float factor) {
    float p[3][3];
    uint32_t col[3];
    for (int k = 0; k < 3; k++) {
        float w[3];
        view_to_world(view, &t->p[k * 3], w);
        project_vertex(w, dx, dz, factor, p[k], &col[k]);
    }
    if (!((col[0] | col[1] | col[2]) >> 24)) return;
    push_tri(p, col);
}

static float camera_factor(const float view[12], float x, float y, float z) {
    const float depth = x * view[2] + y * view[5] + z * view[8] + view[11];
    if (!(depth > 20.0f)) return 0.0f;
    float f = 3300.0f / depth;                  /* lejano (~3300) 1.0, cercano (~1500) 2.2 */
    if (f < 0.80f) f = 0.80f;
    if (f > 2.3f) f = 2.3f;
    return f;
}

static void update_pnodes(const float view[12]) {
    memset(g_pn, 0, sizeof g_pn);
    for (int i = 1; i < PES6_CHARAS; i++) {
        const pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim || !psp_read32(c->anim)) continue;
        const uint32_t node = pes6_chara_render_node(i);
        const float *m = node ? (const float *)psp_mem_ptr(node + PES6_NODE_MATRIX, 0x40) : NULL;
        if (!m) continue;
        const float x = m[12], y = m[13], z = m[14];
        if (!isfinite(x) || !isfinite(y) || !isfinite(z)) continue;
        const float depth = x * view[2] + y * view[5] + z * view[8] + view[11];
        if (!(depth > 20.0f)) continue;
        float f = 3300.0f / depth;
        if (f < 0.80f) f = 0.80f;
        if (f > 2.3f) f = 2.3f;
        g_pn[i].ok = 1; g_pn[i].x = x; g_pn[i].y = y; g_pn[i].z = z;
        g_pn[i].depth = depth; g_pn[i].factor = f;
    }
}

static void select_players(void) {
    uint32_t mask = 0;
    uint8_t used[PES6_CHARAS] = {0};
    for (int n = 0; n < g_players; n++) {
        int best = 0;
        float bd = 1e30f;
        for (int i = 1; i < PES6_CHARAS; i++) {
            if (!g_pn[i].ok || used[i]) continue;
            if (g_pn[i].depth < bd) { bd = g_pn[i].depth; best = i; }
        }
        if (!best) break;
        used[best] = 1;
        mask |= 1u << best;
    }
    g_sel_mask = mask;
}

/* Sombra del balon: disco de 10 lados en el suelo, replicando las proyecciones PS2 (una en dia,
 * cuatro en noche, vertical en punto). En reposo las copias de noche coinciden, como el GS. */
static void ball_shadow(const float view[12], int style, int ndir, const float dirs[MAX_LIGHTS][2]) {
    const pes6_ball *b = pes6_ball_obj();
    if (!b) return;
    const float lx = b->pos.x, ly = b->pos.y, lz = b->pos.z;
    if (!isfinite(lx) || !isfinite(ly) || !isfinite(lz)) return;
    if (fabsf(lx) > 16000.0f || fabsf(lz) > 10000.0f || ly > 100.0f || ly < -1500.0f) return;
    const float bx = -LOGIC_TO_WORLD * lx, by = LOGIC_TO_WORLD * ly, bz = LOGIC_TO_WORLD * lz;
    const float factor = camera_factor(view, bx, by, bz);
    if (factor <= 0.0f) return;
    float above = (-ly - BALL_GROUND_Y) * LOGIC_TO_WORLD;
    if (above < 0.0f) above = 0.0f;
    const float fade = 1.0f / (1.0f + above / 180.0f);
    const uint32_t cc = shadow_col(9.5f, factor * fade);
    if (!(cc >> 24)) return;

    enum { BALL_SIDES = 10 };
    const int nproj = style == STYLE_POINT ? 1 : ndir;
    for (int d = 0; d < nproj; d++) {
        const float dx = style == STYLE_POINT ? 0.0f : dirs[d][0];
        const float dz = style == STYLE_POINT ? 0.0f : dirs[d][1];
        const float cx = bx + above * dx, cz = bz + above * dz;
        for (int k = 0; k < BALL_SIDES; k++) {
            const float a0 = (float)k * 6.28318530718f / (float)BALL_SIDES;
            const float a1 = (float)(k + 1) * 6.28318530718f / (float)BALL_SIDES;
            const float p[3][3] = {
                { cx, GROUND_LIFT, cz },
                { cx + cosf(a0) * BALL_R, GROUND_LIFT, cz + sinf(a0) * BALL_R },
                { cx + cosf(a1) * BALL_R, GROUND_LIFT, cz + sinf(a1) * BALL_R },
            };
            const uint32_t c[3] = { cc, cc, cc };
            push_tri(p, c);
        }
    }
}

static void draw(const float view[12]) {
    if (!enabled()) return;
    const uint32_t sc = pes6_scene();
    if (sc != PES6_SCENE_MATCH && sc != PES6_SCENE_TRAINING && sc != PES6_SCENE_WIRELESS) return;
    if (!pes6_game_ovl_loaded()) return;

    update_pnodes(view);
    const int style = g_style_req >= 0 ? g_style_req :
                      (pes6_weather_kind() == 0 ? STYLE_DAY : STYLE_POINT);
    const int nproj = style == STYLE_DAY ? 1 : style == STYLE_NIGHT ? g_nlight : 1;
    const float (*dirs)[2] = g_light;

    g_emit_n = 0;
    g_emit_tris = 0;

    /* La malla capturada es la de los jugadores elegidos en el cuadro anterior; se dibuja con
     * la vista y el factor de camara actuales. */
    for (int i = 0; i < g_cap_n; i++) {
        const ctri *t = &g_cap[i];
        const pinfo *pn = &g_pn[t->pid];
        if (!pn->ok) continue;
        const float factor = pn->factor;
        if (style == STYLE_POINT) {
            emit_mesh_tri(t, view, 0.0f, 0.0f, factor);
        } else {
            for (int d = 0; d < nproj; d++)
                emit_mesh_tri(t, view, dirs[d][0], dirs[d][1], factor);
        }
    }
    ball_shadow(view, style, nproj, dirs);
    flush_emit();

    select_players();              /* jugadores a capturar en el siguiente cuadro */

    static uint64_t last_log;
    const uint64_t vb = psp_display_vblanks();
    if (vb - last_log >= 600) {
        last_log = vb;
        static const char *const SN[3] = { "dia", "noche", "punto" };
        int sel = 0;
        for (int i = 1; i < PES6_CHARAS; i++) if (g_sel_mask & (1u << i)) sel++;
        uint64_t cs[3] = {0,0,0};
        pes6_ge_caster_stats(cs);
        fprintf(stderr, "[shadows] estilo=%s dirs=%d jugadores=%d/%d tris_malla=%d tris_sombra=%d%s"
                " dbg wt=%llu raw=%llu mesh=%llu want=%llu pid=%llu mask=%llu tri=%llu node=%08X pid_last=%d sel=%06X\n",
                SN[style], nproj, sel, g_players, g_cap_n, g_emit_tris,
                g_cap_drop ? " (limite de captura)" : "",
                (unsigned long long)cs[0], (unsigned long long)cs[1], (unsigned long long)cs[2],
                (unsigned long long)g_dbg_want, (unsigned long long)g_dbg_pid,
                (unsigned long long)g_dbg_mask, (unsigned long long)g_dbg_tri,
                g_dbg_node, g_dbg_lastpid, g_sel_mask);
        g_cap_drop = 0;
    }
}

void pes6_shadows_init(void) {
    init_config();
    if (!enabled()) {
        fprintf(stderr, "[shadows] desactivadas (PES6_SHADOWS=0)\n");
        return;
    }
    static const pes6_ge_caster caster = { caster_reset, caster_want, caster_tri, NULL };
    pes6_ge_set_caster(&caster);
    pes6_ge_set_shadow(draw);
    fprintf(stderr, "[shadows] sombras reales del mesh: %d jugadores cercanos, estilo=%s, %d luces (PES6_SHADOWS=0 apaga)\n",
            g_players, g_style_req < 0 ? "auto" : g_style_req == STYLE_DAY ? "dia" : g_style_req == STYLE_NIGHT ? "noche" : "punto",
            g_nlight);
}
