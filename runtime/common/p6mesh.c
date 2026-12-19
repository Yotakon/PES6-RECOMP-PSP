/* PES6PORT -- puente P6M -> pes6_ge_mesh para estadios nativos (docs/58, docs/P6M_FORMAT.md).
 *
 * Carga `stadium_XX_slotNN.p6m` desde el indice assets.c (GEOM+MATL+TEX+MORPH en un unico
 * contenedor P6M). Agrupa secciones por textura + estado de dibujo (no por material: dos
 * materiales con la misma textura comparten un lote), reutiliza la textura decodificada entre
 * lotes y ordena los lotes por estado para reducir binds/cambios de estado en la GE. Cada lote
 * lleva un uid estable para que Vulkan lo guarde una vez en sus buffers fijos. */
#include "p6mesh.h"

#include "assets.h"
#include "p6m.h"
#include "pes6_game.h"
#include "weather.h"

#include <psprecomp/cpu.h>
#include <zlib.h>

#include <stdatomic.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Visibilidad del estadio: el juego PSP la decide cada cuadro sobre su tabla de 27 ranuras
 * (puntero en 0x089F5F6C, 96 B por ranura): byte +81 = ranura visible (E0B0/E078/E040) y
 * un byte por subnodo/categoria (+0x43 del trozo) escrito por 0882E000 -> 08815F6C, que en
 * el 9583 minimo (sin modelos PSP) se salta por tener el puntero de modelo a 0. Se engancha
 * 0882E000 para copiar esas escrituras a nuestra tabla (inicialmente todo 1, como 08814D84)
 * y se lee el byte +81 vivo de la tabla del juego; asi el P6M aplica exactamente las mismas
 * ocultaciones que aplicaria a un estadio PSP convertido, sin condiciones reimplementadas. */
extern void (*psp_hook_stadium_slot_subvis)(void);
extern void (*psp_hook_stadium_slots_reset)(void);
void psp_orig_stadium_slot_subvis(void);
void psp_orig_stadium_slots_reset(void);
#define STAD_SLOTS 27
#define STAD_SUBS 96
static uint8_t g_stad_subvis[STAD_SLOTS][STAD_SUBS];
static void stad_subvis_reset(void) { memset(g_stad_subvis, 1, sizeof g_stad_subvis); }
static void stad_slot_subvis_hook(void) {
    const uint32_t slot = psp_cpu.r[4], sub = psp_cpu.r[5], val = psp_cpu.r[6];
    if (slot < STAD_SLOTS && sub < STAD_SUBS) g_stad_subvis[slot][sub] = (uint8_t)val;
    psp_orig_stadium_slot_subvis();
}
static void stad_slots_reset_hook(void) {
    stad_subvis_reset();
    psp_orig_stadium_slots_reset();
}

static int push_ptr(void ***arr, int *n, int *cap, void *p) {
    if (*n == *cap) {
        int c = *cap ? *cap * 2 : 16;
        void **q = (void **)realloc(*arr, (size_t)c * sizeof(void *));
        if (!q) return 0;
        *arr = q; *cap = c;
    }
    (*arr)[(*n)++] = p;
    return 1;
}

/* Clasifica el alfa de la textura de una capa de estadio:
 * - semi: alfa real (decal de cesped/publico) -> mezcla en vez de recortar;
 * - line: atlas de lineas de campo (pocos texels, alfa baja, resto transparente). */
static void alpha_kind(const uint32_t *px, int w, int h, int *semi, int *line, int *alpha_any) {
    const size_t n = (size_t)w * (size_t)h;
    size_t nz = 0, opaque = 0;
    unsigned max_a = 0;
    int non_opaque = 0;
    for (size_t i = 0; i < n; i++) {
        const unsigned a = px[i] >> 24;
        if (a < 255) non_opaque = 1;
        if (!a) continue;
        nz++;
        if (a >= 250) opaque++;
        if (a > max_a) max_a = a;
    }
    *semi = nz && max_a > 128 && opaque * 2 < nz;
    *line = nz && max_a <= 80 && nz * 8 < n;
    *alpha_any = non_opaque;
}

/* Textura de solo alfa (RGB todo 0): mascara/sombra tipo 0x2724 cuyo patron no es la sombra
 * horneada del estadio (se dibujaria como rejilla oscura sobre el cesped); se omite. */
static int rx_texture_black(const p6m_tex *t) {
    if (!t || !t->data || t->w <= 0 || t->h <= 0) return 1;
    const size_t n = (size_t)t->w * (size_t)t->h;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *q = t->data + i * 4;
        if (q[0] | q[1] | q[2]) return 0;
    }
    return 1;
}

/* Textura practicamente transparente (alfa maximo <= 8): no se veria; se omite. */
static int rx_texture_alpha_only(const p6m_tex *t) {
    if (!t || !t->data || t->w <= 0 || t->h <= 0) return 1;
    const size_t n = (size_t)t->w * (size_t)t->h;
    uint32_t max_a = 0;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *q = t->data + i * 4;
        if (q[3] > max_a) max_a = q[3];
    }
    return max_a <= 8;
}

static uint32_t *rx_texture_px(const p6m_tex *t, int *w, int *h) {
    *w = t->w; *h = t->h;
    uint32_t *px = (uint32_t *)malloc((size_t)t->w * (size_t)t->h * sizeof *px);
    if (!px) return NULL;
    const size_t n = (size_t)t->w * (size_t)t->h;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *q = t->data + i * 4;   /* P6M TEX RGBA8 lineal (R,G,B,A) */
        px[i] = (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
    }
    return px;
}

/* Textura YA decodificada una vez por archivo/indice de TEX, y compartida por todos los lotes
 * que la usan. El hash se calcula una sola vez al cargar: la GE lo usa como identidad de
 * contenido y evita rehacer tex_hash(48 muestras) en cada lote y cada cuadro. */
typedef struct {
    int loaded, ok, added, w, h, semi, line, alpha_any;
    uint32_t *px;
    uint32_t hash;
} tex_info;

static int tex_info_get(const p6m_model *M, tex_info *ti, uint32_t k, uint32_t tid, int weather, int winter) {
    tex_info *t = &ti[k];
    if (t->loaded) return t->ok;
    t->loaded = 1;
    t->ok = 0;
    if (k >= M->ntex) return 0;
    const p6m_tex *tx = &M->tex[k];
    if (rx_texture_black(tx) || rx_texture_alpha_only(tx)) return 0;
    int w = 1, h = 1;
    uint32_t *px = rx_texture_px(tx, &w, &h);
    if (!px) return 0;
    /* Cesped PS2 (0x2710): la paleta base de la textura (118/140/86...) recibe el ajuste
     * aditivo que el juego PS2 deja en la CLUT (GS dumps SLES-543.62). Lluvia: (-10,-10,0)
     * en verano y en invierno (misma paleta, sin depender de la estacion). Despejado:
     * verano (-5,+5,0) verde; invierno (+10,-5,+10) apagado (la paleta del dump de nieve
     * es la de invierno, no exclusiva de nieve). Nieve usa la de invierno. Las bandas de
     * siega siguen como overlay en add_grass_stripes(). */
    if ((tid & 0x00FFFFFFu) == 0x2710u) {
        int d[3];
        if (weather == 1) { d[0] = -10; d[1] = -10; d[2] = 0; }       /* lluvia: cualquier estacion */
        else if (winter || weather == 2) { d[0] = 10; d[1] = -5; d[2] = 10; }
        else { d[0] = -5; d[1] = 5; d[2] = 0; }
        const int n = w * h;
        for (int i = 0; i < n; i++) {
            const uint32_t v = px[i];
            int r = (int)(v & 0xFFu) + d[0];
            int g = (int)((v >> 8) & 0xFFu) + d[1];
            int b = (int)((v >> 16) & 0xFFu) + d[2];
            if (r < 0) r = 0; else if (r > 255) r = 255;
            if (g < 0) g = 0; else if (g > 255) g = 255;
            if (b < 0) b = 0; else if (b > 255) b = 255;
            px[i] = (v & 0xFF000000u) | (uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16;
        }
    }
    alpha_kind(px, w, h, &t->semi, &t->line, &t->alpha_any);
    uint64_t hs = 1469598103934665603ull;
    const uint8_t *b = (const uint8_t *)px;
    const size_t nb = (size_t)w * (size_t)h * 4;
    for (size_t i = 0; i < nb; i++) { hs ^= b[i]; hs *= 1099511628211ull; }
    t->hash = (uint32_t)(hs ^ (hs >> 32));
    if (!t->hash) t->hash = 1;
    t->px = px;
    t->w = w; t->h = h;
    t->ok = 1;
    return 1;
}

/* ---- pantalla gigante dinamica PS2 (material 0x2752): marcador dibujado en RGBA 0xAABBGGRR ---- */
static const uint8_t k_font[][5] = {
    /* A-Z, 0-9, space, '-', ':', '!' */
    {0x0E,0x11,0x11,0x1F,0x11},{0x1E,0x11,0x11,0x1E,0x10},{0x0E,0x11,0x10,0x11,0x0E},{0x1E,0x11,0x11,0x1E,0x10},
    {0x1F,0x10,0x1E,0x10,0x1F},{0x1F,0x10,0x1E,0x10,0x10},{0x0E,0x11,0x17,0x11,0x0E},{0x11,0x11,0x1F,0x11,0x11},
    {0x1F,0x04,0x04,0x04,0x1F},{0x07,0x02,0x02,0x12,0x0C},{0x11,0x12,0x1C,0x12,0x11},{0x10,0x10,0x10,0x10,0x1F},
    {0x11,0x1B,0x15,0x11,0x11},{0x11,0x19,0x15,0x13,0x11},{0x0E,0x11,0x11,0x11,0x0E},{0x1E,0x11,0x1E,0x10,0x10},
    {0x0E,0x11,0x11,0x15,0x0E},{0x1E,0x11,0x1E,0x12,0x11},{0x0F,0x10,0x0E,0x01,0x1E},{0x1F,0x04,0x04,0x04,0x04},
    {0x11,0x11,0x11,0x11,0x0E},{0x11,0x11,0x11,0x0A,0x04},{0x11,0x11,0x15,0x1B,0x11},{0x11,0x0A,0x04,0x0A,0x11},
    {0x11,0x0A,0x04,0x04,0x04},{0x1F,0x01,0x0E,0x10,0x1F},
    {0x0E,0x11,0x13,0x15,0x0E},{0x04,0x0C,0x04,0x04,0x0E},{0x0E,0x11,0x02,0x04,0x1F},{0x1E,0x01,0x0E,0x01,0x1E},
    {0x02,0x06,0x0A,0x1F,0x02},{0x1F,0x10,0x1E,0x01,0x1E},{0x06,0x08,0x1E,0x11,0x0E},{0x1F,0x01,0x02,0x04,0x08},
    {0x0E,0x11,0x0E,0x11,0x0E},{0x0E,0x11,0x0F,0x02,0x0C},
    {0,0,0,0,0},{0x08,0x08,0x08,0,0x08},{0,0x04,0,0x04,0},{0x04,0x04,0x1F,0x04,0x04}
};
static int k_font_idx(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= '0' && c <= '9') return 26 + c - '0';
    if (c == ' ') return 36;
    if (c == '-') return 37;
    if (c == ':') return 38;
    if (c == '!') return 39;
    return 36;
}
static uint32_t scr_px(int r, int g, int b) {
    return (uint32_t)(r < 0 ? 0 : r > 255 ? 255 : r) | (uint32_t)(g < 0 ? 0 : g > 255 ? 255 : g) << 8 |
           (uint32_t)(b < 0 ? 0 : b > 255 ? 255 : b) << 16 | 0xFF000000u;
}
static void scr_rect(uint32_t *p, int w, int h, int x0, int y0, int x1, int y1, uint32_t col) {
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > w) x1 = w; if (y1 > h) y1 = h;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) p[y * w + x] = col;
}
static void scr_text(uint32_t *p, int w, int h, int x, int y, const char *s, int sc, uint32_t col) {
    for (; *s; s++) {
        const int fi = k_font_idx(*s);
        for (int cx = 0; cx < 5; cx++) {
            const uint8_t bits = k_font[fi][cx];
            for (int cy = 0; cy < 7; cy++) if (bits & (1u << cy)) {
                for (int dy = 0; dy < sc; dy++) for (int dx = 0; dx < sc; dx++) {
                    const int px = x + cx * sc + dx;
                    const int yy = y + cy * sc + dy;
                    if (px >= 0 && px < w && yy >= 0 && yy < h) p[yy * w + px] = col;
                }
            }
        }
        x += 6 * sc;
    }
}
static int scr_text_w(const char *s, int sc) { int n = 0; for (; *s; s++) n++; return n * 6 * sc; }
static void scr_team_name(int side, char *out, int cap) {
    out[0] = 0;
    int k = 0;
    if (side == 0 || side == 1) {
        const uint32_t team = pes6_match_team(side);
        const uint32_t at = team < 296 ? psp_read32(0x089AA89Cu + team * 16u) : 0;
        if (at) {
            for (; k + 1 < cap; k++) {
                const uint8_t c = psp_read8(at + (uint32_t)k);
                if (!c) break;
                out[k] = (char)((c >= 'a' && c <= 'z') ? c - 32 : c);
            }
        }
    }
    if (!k) {
        const char *d = side == 1 ? "AWAY" : "HOME";
        for (; d[k] && k + 1 < cap; k++) out[k] = d[k];
    }
    out[k] = 0;
}
static int g_scr_prev[2] = { -1, -1 };
static double g_scr_flash_until;
static void render_screen_texture(uint32_t *p, int w, int h, int secs, int g0, int g1, double now, int force) {
    static int last_secs = -1, last_goals[2] = { -1, -1 };
    static int last_flash;
    const int flashing = now < g_scr_flash_until;
    if (!force && secs == last_secs && g0 == last_goals[0] && g1 == last_goals[1] && flashing == last_flash) return;
    last_secs = secs; last_goals[0] = g0; last_goals[1] = g1; last_flash = flashing;
    const uint32_t bg = scr_px(8, 14, 28), panel = scr_px(0, 92, 48), panel2 = scr_px(0, 62, 34);
    const uint32_t white = scr_px(245, 245, 245), yellow = scr_px(250, 230, 80), red = scr_px(220, 30, 35);
    scr_rect(p, w, h, 0, 0, w, h, bg);
    const int pw = 64;
    scr_rect(p, w, h, 0, 6, pw, h - 6, panel);
    scr_rect(p, w, h, w - pw, 6, w, h - 6, panel);
    scr_rect(p, w, h, 0, 6, pw, 26, panel2); scr_rect(p, w, h, 0, h - 26, pw, h - 6, panel2);
    scr_rect(p, w, h, w - pw, 6, w, 26, panel2); scr_rect(p, w, h, w - pw, h - 26, w, h - 6, panel2);
    scr_rect(p, w, h, 0, 6, w, 9, white); scr_rect(p, w, h, 0, h - 9, w, h - 6, white);
    scr_rect(p, w, h, pw, 6, pw + 2, h - 6, white); scr_rect(p, w, h, w - pw - 2, 6, w - pw, h - 6, white);
    const char *kn = "KONAMI";
    const int kw = scr_text_w(kn, 2);
    scr_text(p, w, h, (pw - kw) / 2 + 1, 20, kn, 2, white);
    scr_text(p, w, h, w - pw + (pw - kw) / 2 + 1, 20, kn, 2, white);
    scr_text(p, w, h, (pw - kw) / 2 + 1, 100, kn, 2, white);
    scr_text(p, w, h, w - pw + (pw - kw) / 2 + 1, 100, kn, 2, white);
    if (flashing) {
        const int gw = scr_text_w("GOAL!", 3);
        scr_text(p, w, h, (w - gw) / 2, 48, "GOAL!", 3, ((int)(now * 8.0) & 1) ? yellow : white);
    } else {
        char th[17], ta[17], sc[16], tm[16];
        scr_team_name(0, th, sizeof th); scr_team_name(1, ta, sizeof ta);
        snprintf(sc, sizeof sc, "%d-%d", g0, g1);
        snprintf(tm, sizeof tm, "%02d:%02d", (secs / 60) % 100, secs % 60);
        if (strlen(th) > 12) th[12] = 0;
        if (strlen(ta) > 12) ta[12] = 0;
        const int cw = w - 2 * pw;
        scr_text(p, w, h, pw + (cw - scr_text_w(th, 1)) / 2, 14, th, 1, white);
        scr_text(p, w, h, pw + (cw - scr_text_w(sc, 3)) / 2, 34, sc, 3, white);
        scr_text(p, w, h, pw + (cw - scr_text_w(ta, 1)) / 2, 68, ta, 1, white);
        scr_text(p, w, h, pw + (cw - scr_text_w(tm, 2)) / 2, 96, tm, 2, ((int)(now * 2.0) & 1) ? yellow : white);
        /* barra de actividad en movimiento */
        const int barw = 30, bx = pw + 8 + (int)((now * 30.0)) % (cw - 8 - barw + 1);
        scr_rect(p, w, h, bx, 122, bx + barw, 126, red);
    }
}

typedef struct {
    uint32_t ti;        /* indice de TEX en el modelo */
    uint32_t tid;       /* nombre tex_XXXX del material (informativo) */
    int blend;          /* mat.blend */
    int overlay;        /* sombra/decal con color de vertice negro y alfa */
    int flat;           /* todos los vertices del trozo en el plano del campo (|y| <= 2) */
    int anim;           /* valla PS2 animada (uv_scale.y == 0.25, textura 256x128) */
    float phase;        /* fila inicial (uv_offset.y) */
    uint8_t slot;       /* ranura PSP (section.node; 0..26) para la visibilidad */
    uint8_t cat;        /* subnodo/categoria del trozo (section.cat, +0x43) */
    uint32_t *idx;
    uint32_t n, cap;
} group;

static uint32_t mat_tex_id(const p6m_mat *mt) {
    uint32_t id = 0;
    if (mt && sscanf(mt->name, "tex_%x", &id) == 1) return id;
    return 0;
}

/* Orden de dibujo: opacas, luego mezcla, luego decales de suelo; dentro de cada grupo, el mismo
 * estado de pipeline (mezcla/bilinear/alfa) y la misma textura quedan contiguos. */
static int mesh_draw_order(const pes6_ge_mesh *m) {
    return m->ground_decal ? 2 : (m->blend ? 1 : 0);
}

static int mesh_cmp(const void *a, const void *b) {
    const pes6_ge_mesh *x = (const pes6_ge_mesh *)a, *y = (const pes6_ge_mesh *)b;
    int k;
    if (x->sky != y->sky) return y->sky - x->sky;   /* el cielo (0x2718), primero */
    if ((k = mesh_draw_order(x) - mesh_draw_order(y)) != 0) return k;
    if ((k = x->layer - y->layer) != 0) return k;  /* capas de suelo en orden de trozo PS2 */
    if ((k = x->blend - y->blend) != 0) return k;
    if ((k = x->ground_decal - y->ground_decal) != 0) return k;
    if ((k = x->line_layer - y->line_layer) != 0) return k;
    if ((k = x->atest_ref - y->atest_ref) != 0) return k;
    if ((k = x->bilinear - y->bilinear) != 0) return k;
    if ((k = x->tw - y->tw) != 0) return k;
    if ((k = x->th - y->th) != 0) return k;
    const uintptr_t px = (uintptr_t)x->px, py = (uintptr_t)y->px;
    return px < py ? -1 : px > py ? 1 : 0;
}

/* Bandas de siega del cesped (claro/oscuras, como la referencia dia despejado): overlay
 * transparente sobre la misma malla del cesped (0x2710) con una textura 256x8 que solo
 * oscurece (negro con alfa) las bandas impares; la U se recalcula desde la X del mundo
 * para que las bandas recorran el ancho del campo. Se ordena antes que sombra y lineas. */
static int add_grass_stripes(p6mesh_set *s, const float *v, const uint32_t *idx, uint32_t nv, uint32_t nt,
                             uint8_t vis_slot, uint8_t vis_cat) {
    enum { SW = 256, SH = 8, NSTRIPE = 20 };
    float xmin = 1e30f, xmax = -1e30f;
    for (uint32_t q = 0; q < nt * 3; q++) {
        const uint32_t vi = idx[q];
        if (vi >= nv) return 0;
        const float x = v[(size_t)vi * 8];
        if (x < xmin) xmin = x;
        if (x > xmax) xmax = x;
    }
    if (!(xmax > xmin + 1e-3f)) return 0;
    float *v2 = (float *)malloc((size_t)nv * 8 * sizeof(float));
    uint32_t *col2 = (uint32_t *)malloc((size_t)nv * sizeof(uint32_t));
    uint32_t *idx2 = (uint32_t *)malloc((size_t)nt * 3 * sizeof(uint32_t));
    uint32_t *px = (uint32_t *)malloc((size_t)SW * SH * sizeof(uint32_t));
    if (!v2 || !col2 || !idx2 || !px) { free(v2); free(col2); free(idx2); free(px); return 0; }
    memcpy(v2, v, (size_t)nv * 8 * sizeof(float));
    for (uint32_t i = 0; i < nv; i++) {
        const float norm = (v[(size_t)i * 8] - xmin) / (xmax - xmin);
        v2[(size_t)i * 8 + 3] = norm;
        v2[(size_t)i * 8 + 4] = 0.5f;
        col2[i] = 0xFFFFFFFFu;
    }
    memcpy(idx2, idx, (size_t)nt * 3 * sizeof(uint32_t));
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            const int k = (x * NSTRIPE) / SW;
            const unsigned a = (k & 1) ? 12u : 0u;      /* ~4.7% de oscurecimiento en bandas impares (GS dump PS2 day: claro ~108/128/78, oscuro ~103/122/75) */
            px[y * SW + x] = a << 24;
        }
    uint64_t hs = 1469598103934665603ull;
    const uint8_t *pb = (const uint8_t *)px;
    for (size_t i = 0; i < (size_t)SW * SH * 4; i++) { hs ^= pb[i]; hs *= 1099511628211ull; }
    uint32_t hash = (uint32_t)(hs ^ (hs >> 32));
    if (!hash) hash = 1;
    if (s->n == s->cap) {
        int c = s->cap ? s->cap * 2 : 16;
        pes6_ge_mesh *nm = (pes6_ge_mesh *)realloc(s->m, (size_t)c * sizeof *nm);
        if (!nm) { free(v2); free(col2); free(idx2); free(px); return 0; }
        s->m = nm; s->cap = c;
    }
    struct p6mesh_tex *nts = (struct p6mesh_tex *)realloc(s->texs, (size_t)(s->ntexs + 1) * sizeof *nts);
    if (!nts) { free(v2); free(col2); free(idx2); free(px); return 0; }
    s->texs = nts;
    if (!push_ptr((void ***)&s->vv, &s->nvv, &s->capv, v2)) {
        free(v2); free(col2); free(idx2); free(px); return 0;
    }
    if (!push_ptr((void ***)&s->colv, &s->ncol, &s->capcol, col2)) {
        s->nvv--; free(v2); free(col2); free(idx2); free(px); return 0;
    }
    if (!push_ptr((void ***)&s->idxv, &s->nidx, &s->capidx, idx2)) {
        s->nvv--; s->ncol--; free(v2); free(col2); free(idx2); free(px); return 0;
    }
    s->texs[s->ntexs].id = 0xFFFF2710u;
    s->texs[s->ntexs].px = px;
    s->texs[s->ntexs].w = SW;
    s->texs[s->ntexs].h = SH;
    s->ntexs++;
    pes6_ge_mesh *m = &s->m[s->n++];
    memset(m, 0, sizeof *m);
    m->v = v2; m->col = col2; m->nv = nv;
    m->idx = idx2; m->nt = nt;
    m->px = px; m->tw = SW; m->th = SH;
    m->tex_hash = hash;
    m->scale = 1.0f;
    m->game_uv = 0;
    m->atest_ref = 1;
    m->blend = 1;
    m->bilinear = 1;
    m->line_layer = -1;
    m->ground_decal = 1;
    m->vis_slot = vis_slot;
    m->vis_cat = vis_cat;
    m->hidden = 0;
    static _Atomic uint64_t stripe_uid = 1;
    uint64_t u = atomic_fetch_add_explicit(&stripe_uid, 1, memory_order_relaxed);
    m->uid = (1ull << 63) | (u << 32) | 0x53545250u;
    return 1;
}

/* Textura sintetica de publico 0x27d8/0x27d9: el publico si forma parte del estadio
 * (las texturas dinamicas del PS2 no existen como archivo en 0_text.afs). Las tiras de
 * grada 0x2b03 no se dibujan (ver add_mesh); las vallas 0x283c..0x286a sin TEX tampoco:
 * en PS2 viven en el paquete base+10 (slots 9/10) y sus texturas se generan del banco. */
static int synth_texture(p6m_model *M, uint32_t tid) {
    tid &= 0x00FFFFFFu;
    if (tid == 0x27d8u || tid == 0x27d9u) {
        enum { W = 128, H = 128 };
        uint8_t *px = (uint8_t *)malloc((size_t)W * H * 4);
        if (!px) return 0;
        uint32_t s = tid == 0x27d8u ? 0x13579BDFu : 0x2468ACE1u;
        for (size_t i = 0; i < (size_t)W * H; i++) {
            s = s * 1664525u + 1013904223u;
            const uint8_t a = (uint8_t)((s >> 24) & 0x5F);
            uint8_t *q = px + i * 4;
            q[0] = 8; q[1] = 10; q[2] = 18; q[3] = a;
        }
        const int idx = p6m_add_tex_rgba(M, px, W, H);
        free(px);
        return idx >= 0;
    }
    return 0;
}

/* Carga una malla P6M de estadio (archivo suelto o entrada P6PAK v1 con CRC), agrupa
 * secciones por textura+estado y crea una pes6_ge_mesh por grupo. Devuelve cuantas mallas
 * anyadio. */
static int add_mesh(p6mesh_set *s, const pes6_p6m_asset *a, int slot, int weather, int winter) {
    p6m_model M;
    char err[128] = "";
    int r;
    if (a->entry_size) {
        uint8_t *buf = NULL;
        FILE *f = fopen(a->path, "rb");
        if (f) {
            if (fseek(f, (long)a->entry_off, SEEK_SET) == 0) {
                buf = (uint8_t *)malloc(a->entry_size);
                if (buf && fread(buf, 1, a->entry_size, f) != a->entry_size) { free(buf); buf = NULL; }
            }
            fclose(f);
        }
        if (!buf) {
            fprintf(stderr, "[p6mesh] %s: no puedo leer %s entrada P6PAK\n", a->path, a->file);
            return 0;
        }
        if (a->entry_crc && (uint32_t)crc32(0L, buf, (uInt)a->entry_size) != a->entry_crc) {
            fprintf(stderr, "[p6mesh] %s: %s CRC P6PAK malo\n", a->path, a->file);
            free(buf);
            return 0;
        }
        r = p6m_model_load(buf, a->entry_size, &M, err, sizeof err);
        free(buf);
        if (r != 0) fprintf(stderr, "[p6mesh] %s: %s\n", a->file, err);
    } else {
        r = p6m_file_load(a->path, &M, err, sizeof err);
        if (r != 0) fprintf(stderr, "[p6mesh] %s: %s\n", a->path, err);
    }
    if (r != 0) return 0;
    if (!M.nv || !M.nt || !M.idx || !M.pos || !M.nrm || !M.uv || !M.sec || !M.nsec) {
        p6m_model_free(&M);
        return 0;
    }
    /* El publico 0x27d8/0x27d9 (paquete auxiliar base+9 y modelos de publico) usa
     * texturas dinamicas PS2 ausentes en disco: se rellena con la sintetica compartida y
     * blend. Las bandas de grada 0x2b03 (tiras solidas gris/azul) no son parte del estadio
     * y se omiten mas abajo. Las vallas 0x283c..0x286a sin TEX quedan con tex=-1 y sus
     * secciones se omiten: no se inventan anuncios dentro del modelo del estadio. */
    int crowd_tex[2];
    crowd_tex[0] = crowd_tex[1] = -1;
    for (uint32_t mi = 0; mi < M.nmats; mi++) {
        p6m_mat *mt = &M.mats[mi];
        if (mt->tex >= 0 && (uint32_t)mt->tex < M.ntex) continue;
        const uint32_t tid = mat_tex_id(mt) & 0x00FFFFFFu;
        if (tid == 0x27d8u || tid == 0x27d9u) {
            const int k = tid == 0x27d8u ? 0 : 1;
            if (crowd_tex[k] < 0) {
                if (!synth_texture(&M, tid)) continue;
                crowd_tex[k] = (int)M.ntex - 1;
            }
            mt->tex = crowd_tex[k];
            mt->blend = 1;
        }
    }
    const uint32_t nv = M.nv, nt = M.nt, ns = M.nsec;
    float *v = (float *)malloc((size_t)nv * 8 * sizeof(float));
    uint32_t *col = (uint32_t *)malloc((size_t)nv * sizeof(uint32_t));
    if (!v || !col) { free(v); free(col); p6m_model_free(&M); return 0; }
    for (uint32_t i = 0; i < nv; i++) {
        float *o = v + (size_t)i * 8;
        o[0] = M.pos[3*i]; o[1] = M.pos[3*i+1]; o[2] = M.pos[3*i+2];
        o[3] = M.uv[2*i]; o[4] = M.uv[2*i+1];
        o[5] = M.nrm[3*i]; o[6] = M.nrm[3*i+1]; o[7] = M.nrm[3*i+2];
        const uint8_t *c = M.rgba ? M.rgba + 4ull * i : NULL;
        col[i] = c ? ((uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24) : 0xFFFFFFFFu;
    }
    group *gr = NULL; int ngr = 0, capgr = 0;
    uint8_t *mat_state = NULL;            /* 0 desconocido, 1 omitido, 2 valido */
    uint32_t *mat_ti = NULL, *mat_tid = NULL;
    uint8_t *mat_blend = NULL, *mat_anim = NULL;
    float *mat_phase = NULL;
    tex_info *ti_inf = NULL;
    if (M.nmats) {
        mat_state = (uint8_t *)calloc(M.nmats, 1);
        mat_ti = (uint32_t *)calloc(M.nmats, sizeof *mat_ti);
        mat_tid = (uint32_t *)calloc(M.nmats, sizeof *mat_tid);
        mat_blend = (uint8_t *)calloc(M.nmats, 1);
        mat_anim = (uint8_t *)calloc(M.nmats, 1);
        mat_phase = (float *)calloc(M.nmats, sizeof *mat_phase);
    }
    if (M.ntex) ti_inf = (tex_info *)calloc(M.ntex, sizeof *ti_inf);
    if ((M.nmats && (!mat_state || !mat_ti || !mat_tid || !mat_blend || !mat_anim || !mat_phase)) || (M.ntex && !ti_inf)) {
        free(v); free(col); free(gr); free(mat_state); free(mat_ti); free(mat_tid); free(mat_blend);
        free(mat_anim); free(mat_phase); free(ti_inf);
        p6m_model_free(&M);
        return 0;
    }
    int nsec = 0;
    for (uint32_t k = 0; k < ns; k++) {
        const p6m_section *sec = &M.sec[k];
        if (sec->mat >= M.nmats || !M.mats) continue;
        if ((uint64_t)sec->first_index + sec->index_count > (uint64_t)nt * 3) continue;
        uint32_t ec = sec->index_count - sec->index_count % 3;
        if (ec < 3) continue;
        if (!mat_state[sec->mat]) {
            mat_state[sec->mat] = 1;               /* omitido hasta comprobar textura */
            const p6m_mat *mt = &M.mats[sec->mat];
            const uint32_t tid = mat_tex_id(mt);
            /* Tiras solidas azul/gris de grada (0x2b03, UV en las filas gris y azul de la
             * paleta 16x16): no son parte del estadio; el publico 0x27d8/0x27d9 si se
             * conserva. */
            if ((tid & 0x00FFFFFFu) == 0x2b03u) continue;
            const int ti = mt->tex;
            if (ti < 0 || (uint32_t)ti >= M.ntex || !ti_inf) continue;
            if (!tex_info_get(&M, ti_inf, (uint32_t)ti, tid, weather, winter)) continue;
            mat_ti[sec->mat] = (uint32_t)ti;
            mat_tid[sec->mat] = tid;
            mat_blend[sec->mat] = mt->blend ? 1 : 0;
            mat_anim[sec->mat] = (fabsf(mt->uv_scale[1] - 0.25f) < 1e-4f &&
                                   M.tex[ti].h == 128) ? 1 : 0;
            mat_phase[sec->mat] = mt->uv_offset[1];
            mat_state[sec->mat] = 2;
        }
        if (mat_state[sec->mat] != 2) continue;
        const uint32_t ti = mat_ti[sec->mat];
        const int blend = mat_blend[sec->mat];
        const int ovl = (sec->flags & 1u) ? 1 : 0;
        const int anim = mat_anim[sec->mat];
        const float phase = anim ? mat_phase[sec->mat] : 0.0f;
        const uint32_t mtid = mat_tex_id(&M.mats[sec->mat]) & 0x00FFFFFFu;
        const int snow_mat = mtid == 0x2712u || mtid == 0x2713u || mtid == 0x273cu || mtid == 0x273du;
        int flat = 0;
        if (snow_mat) {
            flat = 1;
            for (uint32_t q = 0; q < ec; q++) {
                const uint32_t vi = M.idx[sec->first_index + q];
                if (vi >= nv || fabsf(M.pos[3ull * vi + 1]) > 2.0f) { flat = 0; break; }
            }
        }
        int g = 0;
        const uint8_t vis_slot = (uint8_t)(sec->node < STAD_SLOTS ? sec->node : 0);
        const uint8_t vis_cat = (uint8_t)(sec->cat < STAD_SUBS ? sec->cat : 0);
        while (g < ngr && (gr[g].ti != ti || gr[g].blend != blend || gr[g].overlay != ovl ||
                           gr[g].flat != flat ||
                           gr[g].anim != anim || fabsf(gr[g].phase - phase) > 1e-4f ||
                           gr[g].slot != vis_slot || gr[g].cat != vis_cat)) g++;
        if (g == ngr) {
            if (ngr == capgr) {
                int c = capgr ? capgr * 2 : 16;
                group *q = (group *)realloc(gr, (size_t)c * sizeof *q);
                if (!q) break;
                gr = q; capgr = c;
            }
            memset(&gr[ngr], 0, sizeof gr[ngr]);
            gr[ngr].ti = ti; gr[ngr].tid = mat_tid[sec->mat]; gr[ngr].blend = blend;
            gr[ngr].overlay = ovl; gr[ngr].flat = flat; gr[ngr].anim = anim; gr[ngr].phase = phase;
            gr[ngr].slot = vis_slot; gr[ngr].cat = vis_cat;
            ngr++;
        }
        group *q = &gr[g];
        if (q->n + ec > q->cap) {
            uint32_t c = q->cap ? q->cap : 64;
            while (c < q->n + ec) c *= 2;
            uint32_t *ni = (uint32_t *)realloc(q->idx, (size_t)c * sizeof *ni);
            if (!ni) break;
            q->idx = ni; q->cap = c;
        }
        memcpy(q->idx + q->n, M.idx + sec->first_index, (size_t)ec * sizeof *q->idx);
        q->n += ec;
        nsec++;
    }
    s->nsections += nsec;

    int valid_gr = 0;
    for (int g = 0; g < ngr; g++) if (gr[g].idx && gr[g].n >= 3) valid_gr++;
    int added = 0;
    int pushed_v = 0, pushed_col = 0;
    if (valid_gr) {
        if (!push_ptr((void ***)&s->vv, &s->nvv, &s->capv, v)) goto done;
        pushed_v = 1;
        if (!push_ptr((void ***)&s->colv, &s->ncol, &s->capcol, col)) {
            s->nvv--; pushed_v = 0;
            goto done;
        }
        pushed_col = 1;
        for (int g = 0; g < ngr; g++) {
            if (!gr[g].idx || gr[g].n < 3) { free(gr[g].idx); gr[g].idx = NULL; continue; }
            tex_info *ti = &ti_inf[gr[g].ti];
            if (!ti->ok || !ti->px) { free(gr[g].idx); gr[g].idx = NULL; continue; }
            int any_alpha = 0, any_vis = 0;
            for (uint32_t q = 0; q < gr[g].n; q++) {
                const uint32_t vi = gr[g].idx[q];
                if (vi >= nv) continue;
                const uint32_t a = col[vi] >> 24;
                if (a) any_vis = 1;
                if (a < 255) any_alpha = 1;
            }
            if (!any_vis) { free(gr[g].idx); gr[g].idx = NULL; continue; }
            if (s->n == s->cap) {
                int c = s->cap ? s->cap * 2 : 16;
                pes6_ge_mesh *nm = (pes6_ge_mesh *)realloc(s->m, (size_t)c * sizeof *nm);
                if (!nm) { free(gr[g].idx); gr[g].idx = NULL; continue; }
                s->m = nm; s->cap = c;
            }
            struct p6mesh_tex *nts = s->texs;
            if (!ti->added) {
                nts = (struct p6mesh_tex *)realloc(s->texs, (size_t)(s->ntexs + 1) * sizeof *nts);
                if (!nts) { free(gr[g].idx); gr[g].idx = NULL; continue; }
                s->texs = nts;
            }
            if (!push_ptr((void ***)&s->idxv, &s->nidx, &s->capidx, gr[g].idx)) {
                free(gr[g].idx); gr[g].idx = NULL; continue;
            }
            if (!ti->added) {
                s->texs[s->ntexs].id = gr[g].tid ? gr[g].tid : gr[g].ti;
                s->texs[s->ntexs].px = ti->px;
                s->texs[s->ntexs].w = ti->w;
                s->texs[s->ntexs].h = ti->h;
                s->ntexs++;
                ti->added = 1;
            }
            pes6_ge_mesh *m = &s->m[s->n++];
            memset(m, 0, sizeof *m);
            m->v = v; m->col = col; m->nv = nv;
            m->idx = gr[g].idx; m->nt = gr[g].n / 3;
            gr[g].idx = NULL;                      /* ya lo libera pes6_p6mesh_free via s->idxv */
            m->px = ti->px; m->tw = ti->w; m->th = ti->h;
            m->tex_hash = ti->hash;
            m->scale = 1.0f;
            m->game_uv = 0;
            const uint32_t tid_m = gr[g].tid & 0x00FFFFFFu;
            const int field = (slot == 8);   /* paquete principal: capas del campo */
            const int snow = tid_m == 0x2712u || tid_m == 0x2713u || tid_m == 0x273cu || tid_m == 0x273du;
            int ground = gr[g].flat;
            if (!snow) {
                ground = 1;
                for (uint32_t q = 0; q < gr[g].n; q++) {
                    const uint32_t vi = m->idx[q];
                    if (vi >= nv || fabsf(v[(size_t)vi * 8 + 1]) > 2.0f) { ground = 0; break; }
                }
            }
            m->atest_ref = 1;                 /* solo descarta alfa 0 (lineas, recortes, publico) */
            /* El GS de PS2 dibuja las capas del campo (cesped, lineas, desgaste, nieve) en
             * orden de trozo, con ZTST=ALWAYS y ABE=1 (src-over); las capas de nieve
             * 0x2712/0x273c/0x273d mezclan con el cesped y 0x2713 lo cubre opaca. La base
             * 0x2710 va opaca y con z-test/write normal. */
            m->blend = gr[g].blend || ti->semi || ti->line || gr[g].overlay || any_alpha ||
                       (snow && ground && ti->alpha_any);
            m->line_layer = ti->line;
            m->bilinear = 1;
            m->ad_anim = gr[g].anim;
            m->ad_phase = gr[g].phase;
            m->ad_ov = gr[g].phase;
            m->ad_screen = (tid_m == 0x2752u) ? 1 : 0;
            m->sky = (tid_m == 0x2718u) ? 1 : 0;
            if (snow)
                m->ground_decal = ground;
            else
                m->ground_decal = ground && (ti->semi || ti->line || gr[g].overlay || any_alpha);
            m->layer = !m->ground_decal ? 0 : (field ? (g + 1) : 1000);
            m->vis_slot = gr[g].slot;
            m->vis_cat = gr[g].cat;
            m->hidden = 0;
            static _Atomic uint64_t uid_seq = 1;
            uint64_t u = atomic_fetch_add_explicit(&uid_seq, 1, memory_order_relaxed);
            m->uid = (1ull << 63) | u;         /* rigido P6M: identidad unica por carga para los buffers fijos */
            s->ntris += (int)m->nt;
            added++;
            /* Cesped: overlay de bandas de siega claro/oscuras (solo la malla base, no decales) */
            if ((gr[g].tid & 0x00FFFFFFu) == 0x2710u && !gr[g].overlay && !m->blend && m->nt >= 3)
                add_grass_stripes(s, v, m->idx, nv, m->nt, gr[g].slot, gr[g].cat);
        }
        if (!added) {
            if (pushed_col) s->ncol--;
            if (pushed_v) s->nvv--;
        }
    }
done:
    if (!added) { free(v); free(col); }
    if (ti_inf) {
        for (uint32_t k = 0; k < M.ntex; k++)
            if (ti_inf[k].px && !ti_inf[k].added) free(ti_inf[k].px);
    }
    for (int g = 0; g < ngr; g++) free(gr[g].idx);
    free(gr);
    free(mat_state); free(mat_ti); free(mat_tid); free(mat_blend); free(mat_anim); free(mat_phase);
    free(ti_inf);
    p6m_model_free(&M);
    (void)slot;
    return added;
}

int pes6_p6mesh_load_variant(p6mesh_set *s, int stadium, int variant) {
    memset(s, 0, sizeof *s);
    if (variant < 0 || variant > 7) variant = 0;
    const int weather = (variant == 1 || variant == 4) ? 1 : (variant == 2 || variant == 5) ? 2 : 0;
    const int winter = pes6_weather_winter();
    int eff = variant;
    /* Si la variante pedida no existe para el estadio, se usa la 0 (dia despejado). */
    if (eff && !pes6_assets_find_variant(stadium, eff, 8)) eff = 0;
    /* Teselas del estadio: principal (8), auxiliar base+9 con publico (11), vallas (9/10)
     * y muros/estructuras de los paquetes de publico (0 y 4; 1..3 y 5..7 repiten su
     * estructura y su publico usa texturas ausentes). El publico 0x27d8/0x27d9 del slot 11
     * si se carga; las tiras de grada 0x2b03 de ese paquete se omiten en add_mesh. Cada slot
     * de la variante cae a la 0 si falta. */
    static const int slots[] = { 8, 11, 9, 10, 0, 4 };
    int ok = 0;
    for (size_t i = 0; i < sizeof slots / sizeof slots[0]; i++) {
        const pes6_p6m_asset *a = pes6_assets_find_variant(stadium, eff, slots[i]);
        if (!a && eff) a = pes6_assets_find_variant(stadium, 0, slots[i]);
        if (a) ok += add_mesh(s, a, slots[i], weather, winter);
    }
    if (ok && s->n > 1) qsort(s->m, (size_t)s->n, sizeof *s->m, mesh_cmp);
    if (ok) {
        if (eff > 0)
            fprintf(stderr, "[p6mesh] estadio %d v%d: %d mallas, %d secciones, %d triangulos, %d texturas\n",
                    stadium, eff, ok, s->nsections, s->ntris, s->ntexs);
        else
            fprintf(stderr, "[p6mesh] estadio %d: %d mallas, %d secciones, %d triangulos, %d texturas\n",
                    stadium, ok, s->nsections, s->ntris, s->ntexs);
    }
    if (!ok) pes6_p6mesh_free(s);
    return ok > 0;
}

int pes6_p6mesh_load_stadium(p6mesh_set *s, int stadium) {
    return pes6_p6mesh_load_variant(s, stadium, 0);
}

void pes6_p6mesh_free(p6mesh_set *s) {
    if (!s) return;
    free(s->m);
    for (int i = 0; i < s->nidx; i++) free(s->idxv[i]);
    free(s->idxv);
    for (int i = 0; i < s->nvv; i++) free(s->vv[i]);
    free(s->vv);
    for (int i = 0; i < s->ncol; i++) free(s->colv[i]);
    free(s->colv);
    for (int i = 0; i < s->ntexs; i++) free(s->texs[i].px);
    free(s->texs);
    memset(s, 0, sizeof *s);
}

int pes6_p6mesh_has_stadium(int stadium) {
    if (stadium < 0) return 0;
    return pes6_assets_has_stadium(stadium);
}

/* ---- callback de escena para ge.c ----------------------------------------- */

static _Atomic int g_pending = -1, g_current = -2;
static p6mesh_set g_set;
static double g_anim_t0;

static const pes6_ge_mesh *scene_cb(const float camera[12], int *count) {
    (void)camera;
    if (count) *count = 0;
    const int pend = atomic_load_explicit(&g_pending, memory_order_acquire);
    /* Variante PS2 del estadio segun el clima: 0 dia despejado, 1 dia lluvia, 2 dia nieve. */
    int variant = 0;
    const int wk = pes6_weather_kind();
    if (wk == 1) variant = 1;                  /* lluvia: variante PS2 day_rain */
    else if (wk == 2) variant = 2;              /* nieve: variante PS2 day_snow */
    /* La paleta del cesped depende de la estacion: incluirla en la clave para recargar
     * al cambiar verano/invierno aunque el clima y el estadio no cambien. */
    const int key = pend < 0 ? -1 : pend * 16 + variant + (pes6_weather_winter() ? 8 : 0);
    if (key != atomic_load_explicit(&g_current, memory_order_relaxed)) {
        if (g_set.n) pes6_p6mesh_free(&g_set);
        g_anim_t0 = 0.0;
        atomic_store_explicit(&g_current, key, memory_order_relaxed);
        if (pend >= 0) {
            if (pes6_p6mesh_load_variant(&g_set, pend, variant))
                fprintf(stderr, "[p6mesh] estadio nativo %d activo (variante %d)\n", pend, variant);
            else
                fprintf(stderr, "[p6mesh] estadio %d no disponible en assets\n", pend);
        }
    }
    if (!g_set.n) return NULL;
    const uint32_t sc = pes6_scene();
    if (sc != PES6_SCENE_MATCH && sc != PES6_SCENE_TRAINING && sc != PES6_SCENE_DEMO &&
        sc != PES6_SCENE_WIRELESS) return NULL;
    /* Visibilidad exacta del estadio PSP: ranura visible (+81 de la tabla viva) y subnodo
     * (categoria del trozo; flags capturados de 0882E000). */
    {
        const uint32_t tbl = psp_read32(0x089F5F6Cu);
        const int tbl_ok = tbl >= 0x08000000u && tbl < 0x0A000000u;
        uint8_t slot_vis[STAD_SLOTS];
        for (int s = 0; s < STAD_SLOTS; s++)
            slot_vis[s] = (!tbl_ok || psp_read8(tbl + (uint32_t)s * 96u + 81u)) ? 1 : 0;
        int nhidden = 0;
        for (int i = 0; i < g_set.n; i++) {
            pes6_ge_mesh *m = &g_set.m[i];
            const int sl = m->vis_slot, ct = m->vis_cat;
            const int show = (sl < 0 || sl >= STAD_SLOTS) ? 1 :
                             (slot_vis[sl] && ct >= 0 && ct < STAD_SUBS && g_stad_subvis[sl][ct]);
            m->hidden = !show;
            if (!show) nhidden++;
        }
        static int last_slot_mask = -2, last_hidden = -1;
        if (getenv("PES6_STADIUM_VIS")) {
            int mask = 0;
            for (int s = 0; s < STAD_SLOTS; s++) if (slot_vis[s]) mask |= 1 << s;
            if (mask != last_slot_mask || nhidden != last_hidden) {
                last_slot_mask = mask; last_hidden = nhidden;
                fprintf(stderr, "[p6mesh] visibilidad estadio: slots visibles %07X, mallas ocultas %d/%d\n",
                        (unsigned)mask, nhidden, g_set.n);
            }
        }
        (void)last_hidden;
    }
    /* Vallas promocionales animadas (flag!=0): PS2 SLES_543.62 FUN_001897f0. Cada 18 s
     * (1080 cuadros a 60 Hz; 900 a 50 Hz) la ventana V de 0.25 avanza una fila durante 50
     * cuadros (~0.833 s a 60 Hz, +0.005 por cuadro) y desliza el anuncio siguiente desde
     * abajo: el V de muestreo crece, el anuncio viejo sale por el borde superior y el nuevo
     * entra por el inferior (el mapa usa la fila 0 al cargar y espera un periodo antes del
     * primer cambio). */
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const double now = (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
    if (g_anim_t0 <= 0.0) g_anim_t0 = now;
    double el = now - g_anim_t0;
    if (el < 0.0) el = 0.0;
    const double period = 18.0, trans = 50.0 / 60.0;
    const double cyc = floor(el / period);
    double off = 0.0;
    if (cyc >= 1.0) {
        const double ph = el - cyc * period;
        const double step = ph < trans ? ph / trans : 1.0;
        off = (cyc - 1.0 + step) * 0.25;
    }
    const float anim = (float)(off - floor(off));
    for (int i = 0; i < g_set.n; i++)
        if (g_set.m[i].ad_anim) g_set.m[i].ad_ov = g_set.m[i].ad_phase + anim;
    int have_screen = 0;
    for (int i = 0; i < g_set.n; i++) if (g_set.m[i].ad_screen) have_screen = 1;
    if (have_screen) {
        int g0 = pes6_team_goals(0), g1 = pes6_team_goals(1);
        if (g0 < 0) g0 = 0; if (g1 < 0) g1 = 0;
        if (g_scr_prev[0] >= 0 && (g0 != g_scr_prev[0] || g1 != g_scr_prev[1])) g_scr_flash_until = now + 2.5;
        g_scr_prev[0] = g0; g_scr_prev[1] = g1;
        const int secs = (int)el;
        const int tick = (int)(now * 4.0);
        for (int i = 0; i < g_set.n; i++) if (g_set.m[i].ad_screen && g_set.m[i].px) {
            uint32_t *sp = (uint32_t *)(uintptr_t)g_set.m[i].px;
            static int last_tick = -1, last_g[2] = { -1, -1 }, last_fl;
            const int fl = now < g_scr_flash_until;
            if (tick == last_tick && g0 == last_g[0] && g1 == last_g[1] && fl == last_fl) continue;
            last_tick = tick; last_g[0] = g0; last_g[1] = g1; last_fl = fl;
            render_screen_texture(sp, g_set.m[i].tw, g_set.m[i].th, secs, g0, g1, now, 1);
            static uint32_t hgen = 1;
            g_set.m[i].tex_hash = (hgen += 2);
        }
    }
    if (count) *count = g_set.n;
    return g_set.m;
}

void pes6_p6mesh_init(void) {
    atomic_store(&g_pending, -1);
    atomic_store(&g_current, -2);
    stad_subvis_reset();
    psp_hook_stadium_slot_subvis = stad_slot_subvis_hook;
    psp_hook_stadium_slots_reset = stad_slots_reset_hook;
    pes6_ge_set_scene(scene_cb);
}

void pes6_p6mesh_select(int stadium) {
    atomic_store_explicit(&g_pending, stadium, memory_order_release);
}
