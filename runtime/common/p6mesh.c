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

#include <pthread.h>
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
extern void (*psp_hook_stadium_vis_restore)(void);
void psp_orig_stadium_slot_subvis(void);
void psp_orig_stadium_slots_reset(void);
void psp_orig_stadium_vis_restore(void);
#define STAD_SLOTS 27
#define STAD_SUBS 96
static uint8_t g_stad_subvis[STAD_SLOTS][STAD_SUBS];
static void stad_subvis_reset(void) { memset(g_stad_subvis, 1, sizeof g_stad_subvis); }
static void stad_slot_subvis_hook(void) {
    const uint32_t slot = psp_cpu.r[4], sub = psp_cpu.r[5], val = psp_cpu.r[6];
    if (slot < STAD_SLOTS && sub < STAD_SUBS) g_stad_subvis[slot][sub] = (uint8_t)val;
    psp_orig_stadium_slot_subvis();
}
/* 0888a7ac llama a 0882dd84 en cada cuadro (todo visible) y despues oculta segun la camara. */
static void stad_vis_restore_hook(void) {
    stad_subvis_reset();
    psp_orig_stadium_vis_restore();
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
 * - line: atlas de lineas de campo (pocos texels, alfa baja, resto transparente);
 * - partial: hay algun texel con alfa 1..254. El GS de PS2 dibuja los materiales del
 *   estadio con ABE=1 (source-over) y ATST GREATER ref 0: los texels 0 se descartan y los
 *   parciales se mezclan. Sin esto, las cristaleras/franjas de 0x272b/0x272f/0x2731 (alfa
 *   38/52) y el desgaste 0x2714/0x2715 salian opacos (banda verde y rayas marrones). */
static void alpha_kind(const uint32_t *px, int w, int h, int *semi, int *line, int *alpha_any,
                       int *partial) {
    const size_t n = (size_t)w * (size_t)h;
    size_t nz = 0, opaque = 0;
    unsigned max_a = 0;
    int non_opaque = 0, part = 0;
    for (size_t i = 0; i < n; i++) {
        const unsigned a = px[i] >> 24;
        if (a < 255) non_opaque = 1;
        if (a > 0 && a < 255) part = 1;
        if (!a) continue;
        nz++;
        if (a >= 250) opaque++;
        if (a > max_a) max_a = a;
    }
    *semi = nz && max_a > 128 && opaque * 2 < nz;
    *line = nz && max_a <= 80 && nz * 8 < n;
    *alpha_any = non_opaque;
    *partial = part;
}

/* Franjas del cesped PS2: el P6M trae R = grupo, G = lo, B = hi, A = alfa del archivo. */
#define STRIPE_TEX 0x2724u

/* Textura de solo alfa (RGB todo 0): mascara/sombra sin uso identificado; se omite. */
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
/* ---- publico animado ---------------------------------------------------------
 * SLES_543.62 0x18a380: 0x2774/0x2775 muestran el cuadro de las tribunas 0/1 y
 * 0x2776/0x2777 el de las tribunas 2/3; la paleta depende de la textura y la ranura
 * (0x18a210). 0x2778..0x277a son fijas. */
#define CROWD_FRAMES 32
#define CROWD_PALS   8                  /* 0x2928..0x292f */
#define CROWD_W      256
#define CROWD_H      64
#define CROWD_HDR    16u
#define CROWD_SIZE   (CROWD_HDR + CROWD_PALS * 1024u + CROWD_FRAMES * CROWD_W * CROWD_H)
/* Version 2 (datos de PC): 8 paletas base, plantillas 0x2925/6/7 y paleta de 0x2b03; 32 cuadros,
 * segunda capa 0x2930/1 (64x64) y los pixeles 16x16 de 0x2b03. */
#define CROWD2_PALS  12
#define CROWD2_L2    64
#define CROWD2_SIZE  (CROWD_HDR + CROWD2_PALS * 1024u + CROWD_FRAMES * CROWD_W * CROWD_H + \
                      2u * CROWD2_L2 * CROWD2_L2 + 256u)
#define FRAME_L2     CROWD_FRAMES           /* 32 y 33: segunda capa */
#define FRAME_STRIP  (CROWD_FRAMES + 2)     /* 0x2b03 */
#define PAL_STRIP    CROWD_PALS
#define STRIP_TEX    0x2b03u

static int crowd_side(uint32_t tid) { return tid >= 0x2774u && tid <= 0x2777u ? (int)(tid - 0x2774u) : -1; }

static int crowd_palette(uint32_t tid, int node) {
    if (tid == 0x2774u || tid == 0x2775u) {
        const int i = (int)(tid - 0x2774u);
        if (node == 15) return 0 + i;
        if (node == 16) return 6 + i;
        if (node == 17) return 4 + i;
    }
    if ((tid == 0x2776u || tid == 0x2777u) && node == 14) return 2 + (int)(tid - 0x2776u);
    return -1;
}

/* Solo el hilo de dibujo usa esta cache. */
static struct {
    int bank;                            /* -1 = nada cargado */
    uint32_t off, crc;
    char path[1024];
    uint8_t *data;
    int version;
    uint64_t teams;                      /* colores y niveles con que se compusieron */
    uint8_t lut[CROWD_PALS + 1][1024];
    uint32_t *px[CROWD_PALS + 1][FRAME_STRIP + 1];
    uint32_t hash[CROWD_PALS + 1][FRAME_STRIP + 1];
} g_crowd = { .bank = -1 };

static void crowd_drop_px(void) {
    for (int p = 0; p <= CROWD_PALS; p++)
        for (int f = 0; f <= FRAME_STRIP; f++) { free(g_crowd.px[p][f]); g_crowd.px[p][f] = NULL; }
}

static void crowd_drop(void) {
    crowd_drop_px();
    free(g_crowd.data);
    g_crowd.data = NULL;
    g_crowd.bank = -1;
}

static int crowd_bank_use(int bank) {
    const char *path;
    uint32_t off, size, crc;
    if (!pes6_assets_crowd(bank, &path, &off, &size, &crc)) { crowd_drop(); return 0; }
    if (g_crowd.bank == bank && g_crowd.off == off && g_crowd.crc == crc && !strcmp(g_crowd.path, path))
        return g_crowd.data != NULL;
    crowd_drop();
    g_crowd.bank = bank; g_crowd.off = off; g_crowd.crc = crc;
    snprintf(g_crowd.path, sizeof g_crowd.path, "%s", path);
    FILE *f = fopen(path, "rb");
    uint8_t *buf = size == CROWD_SIZE || size == CROWD2_SIZE ? (uint8_t *)malloc(size) : NULL;
    int ok = f && buf && fseek(f, (long)off, SEEK_SET) == 0 && fread(buf, 1, size, f) == size &&
             (uint32_t)crc32(0L, buf, (uInt)size) == crc && !memcmp(buf, "P6CR", 4) &&
             buf[4] == (size == CROWD_SIZE ? 1 : 2) && !buf[5];
    if (f) fclose(f);
    if (!ok) {
        free(buf);
        fprintf(stderr, "[p6mesh] banco de publico %d invalido en %s\n", bank, path);
        return 0;
    }
    g_crowd.data = buf;
    g_crowd.version = buf[4];
    g_crowd.teams = ~0ull;
    if (g_crowd.version == 1) memcpy(g_crowd.lut, buf + CROWD_HDR, CROWD_PALS * 1024u);
    fprintf(stderr, "[p6mesh] publico animado: banco %d de %s\n", bank, path);
    return 1;
}

/* Composicion de PES6.exe (008971a0 y 00897300). Indices logicos de paleta. */
static void crowd_compose(const uint8_t colour[2], const uint8_t level[2]) {
    static const int8_t adjust[CROWD_PALS] = { -3, -2, -3, -2, 1, 2, 0, 1 };   /* 00d3a9a0 */
    static const uint8_t pick[5][14] = {                                       /* 00d3a958 */
        { 0,1, 1,1, 2,2, 2,2, 2,2, 2,2, 2,2 }, { 0,1, 0,0, 1,1, 2,2, 2,2, 2,2, 2,2 },
        { 0,1, 0,0, 0,1, 1,1, 2,2, 2,2, 2,2 }, { 0,1, 0,1, 0,1, 0,1, 0,1, 1,1, 2,2 },
        { 0,1, 0,1, 0,1, 0,1, 0,0, 0,0, 1,2 } };
    const uint8_t *base = g_crowd.data + CROWD_HDR;
    const uint8_t *t25 = base + 8 * 1024u, *t26 = base + 9 * 1024u, *t27 = base + 10 * 1024u;
    for (int i = 0; i < CROWD_PALS; i++) {
        const int side = (i & ~1) == 2;
        const unsigned lo = colour[side] & 15u, hi = colour[side] >> 4;
        int lv = level[side] + adjust[i];
        lv = lv < 0 ? 0 : lv > 6 ? 6 : lv;
        unsigned n = (lo + hi + (unsigned)lv) % 10u;
        const unsigned col[2] = { lo, hi };
        uint8_t *d = g_crowd.lut[i];
        memcpy(d, base + (size_t)i * 1024u, 1024);
        memcpy(d + 4 * 0xC0, t27, 4 * 0x40);
        memcpy(d + 4 * 0xA0, t26 + 4 * 0xA0, 4 * 0x20);
        for (int g = 0; g < 5; g++, d += 4 * 32) {
            const int a = pick[g][2 * lv], b = pick[g][2 * lv + 1];
            if (a == 2) {
                memcpy(d, t26 + n * 64u, 64);
                memcpy(d + 64, t26 + n * 64u, 64);
                n = (n + 1) % 10u;
            } else {
                memcpy(d, t25 + col[a] * 64u, 64);
                memcpy(d + 64, t25 + col[b] * 64u, 64);
            }
        }
    }
    const unsigned strip[6] = { colour[0] & 15u, colour[0] >> 4, colour[0] & 15u,
                                colour[1] & 15u, colour[1] >> 4, colour[1] & 15u };
    memcpy(g_crowd.lut[PAL_STRIP], base + 11 * 1024u, 1024);
    for (int k = 0; k < 6; k++) memcpy(g_crowd.lut[PAL_STRIP] + k * 64, t25 + strip[k] * 64u, 64);
}

/* Recompone cuando el juego cambia los equipos. */
static void crowd_teams_update(void) {
    if (!g_crowd.data || g_crowd.version != 2) return;
    const uint8_t colour[2] = { psp_read8(PES6_CROWD_COLOUR), psp_read8(PES6_CROWD_COLOUR + 1) };
    const uint8_t level[2] = { psp_read8(PES6_CROWD_LEVEL), psp_read8(PES6_CROWD_LEVEL + 1) };
    const uint64_t key = (uint64_t)colour[0] | (uint64_t)colour[1] << 8 |
                         (uint64_t)level[0] << 16 | (uint64_t)level[1] << 24;
    if (key == g_crowd.teams) return;
    g_crowd.teams = key;
    crowd_drop_px();
    crowd_compose(colour, level);
    if (getenv("PES6_CROWD_LOG"))
        fprintf(stderr, "[p6mesh] publico: color %02x %02x nivel %u %u\n",
                colour[0], colour[1], level[0], level[1]);
}

/* Las franjas 0x2b03 solo se dibujan si el paquete trae su paleta por equipos (version 2). */
static int crowd_bank_has_strip(void) {
    const char *path;
    uint32_t off, size, crc;
    return pes6_assets_crowd(0, &path, &off, &size, &crc) && size == CROWD2_SIZE;
}

static const uint32_t *crowd_frame(int pal, int frame, uint32_t *hash) {
    if (!g_crowd.data) return NULL;
    uint32_t **px = &g_crowd.px[pal][frame];
    if (!*px) {
        const uint8_t *lut = g_crowd.lut[pal];
        const uint8_t *src = g_crowd.data + CROWD_HDR +
                             (size_t)(g_crowd.version == 2 ? CROWD2_PALS : CROWD_PALS) * 1024u;
        int count = CROWD_W * CROWD_H;
        if (frame < CROWD_FRAMES) src += (size_t)frame * CROWD_W * CROWD_H;
        else {
            src += (size_t)CROWD_FRAMES * CROWD_W * CROWD_H + (size_t)(frame - FRAME_L2) * CROWD2_L2 * CROWD2_L2;
            count = frame == FRAME_STRIP ? 256 : CROWD2_L2 * CROWD2_L2;
        }
        uint32_t *out = (uint32_t *)malloc((size_t)count * sizeof *out);
        if (!out) return NULL;
        uint64_t hs = 1469598103934665603ull;
        for (int i = 0; i < count; i++) {
            const uint8_t *q = lut + 4u * src[i];
            out[i] = (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
            for (int b = 0; b < 4; b++) { hs ^= q[b]; hs *= 1099511628211ull; }
        }
        const uint32_t h = (uint32_t)(hs ^ (hs >> 32));
        g_crowd.hash[pal][frame] = h ? h : 1;
        *px = out;
    }
    *hash = g_crowd.hash[pal][frame];
    return *px;
}

typedef struct {
    int loaded, ok, added, w, h, semi, line, alpha_any, partial;
    uint32_t *px;
    uint32_t hash;
} tex_info;

/* Ajuste de paleta que PS2 aplica al suelo al cargar (SLES_543.62 0x19E500/0x19E450),
 * guardado por el convertidor en el nombre del material: "_p" + verano RGBA + estacion RGBA,
 * RGB con signo (suma recortada) y A = factor (alfa*A)>>8, donde 0xFF con RGB != 0 es "sin
 * cambio". El P6M guarda alfa = min(255, 2 * alfa PS2). */
static void palette_adjust(uint32_t *px, size_t n, const char *name, uint32_t tid, int winter) {
    const char *p = strstr(name, "_p");
    unsigned v[2];
    if (!p || sscanf(p + 2, "%8x%8x", &v[0], &v[1]) != 2) return;
    const unsigned w = v[winter ? 1 : 0];
    const int add[3] = { (int8_t)(w >> 24), (int8_t)(w >> 16), (int8_t)(w >> 8) };
    const int alpha_only = (tid & 0x00FFFFFFu) != 0x2710u;
    for (size_t i = 0; i < n; i++) {
        uint32_t out = 0;
        for (int c = 0; c < 3; c++) {
            int x = (int)((px[i] >> (8 * c)) & 255u) + (alpha_only ? 0 : add[c]);
            out |= (uint32_t)(x < 0 ? 0 : x > 255 ? 255 : x) << (8 * c);
        }
        uint32_t a = px[i] >> 24;
        if (alpha_only) {
            const uint32_t ps2 = a == 255u ? 128u : a >> 1;
            a = ((ps2 * (w & 255u)) >> 8) * 2u;
            if (a > 255u) a = 255u;
        }
        px[i] = out | a << 24;
    }
}

static int tex_info_get(const p6m_model *M, tex_info *ti, uint32_t k, uint32_t tid, const char *mat_name,
                        int weather, int winter) {
    (void)weather;
    tex_info *t = &ti[k];
    if (t->loaded) return t->ok;
    t->loaded = 1;
    t->ok = 0;
    if (k >= M->ntex) return 0;
    const p6m_tex *tx = &M->tex[k];
    const int stripes = (tid & 0x00FFFFFFu) == STRIPE_TEX;
    if (!stripes && (rx_texture_black(tx) || rx_texture_alpha_only(tx))) return 0;
    int w = 1, h = 1;
    uint32_t *px = rx_texture_px(tx, &w, &h);
    if (!px) return 0;
    /* La textura se usa tal cual el paquete PS2 (paleta base y V4-8 ya en el P6M). El
     * ajuste aditivo de CLUT de 0x2710 que se aplicaba aqui era el de Nou Camp y no se
     * cumple en otros estadios: el GS de Kanji (noche despejado, entrada PS2 6982) usa la
     * paleta base exacta (181,187,174...). Aplicarlo a todos dejaba el cesped beige en
     * invierno/despejado; no se aproxima por estadio. */
    palette_adjust(px, (size_t)w * (size_t)h, mat_name, tid, winter);
    alpha_kind(px, w, h, &t->semi, &t->line, &t->alpha_any, &t->partial);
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

/* ---- pantalla gigante --------------------------------------------------------
 * La anima el propio juego: 08831648 avanza el programa de cuadros (tabla 0x089B082C,
 * identica en PC) y 0883183C aplica sobre el atlas 0x2751 la ventana UV y el fundido. Con
 * los modelos PSP vacios, 08831648 salia porque la ranura 12 no tiene modelo: se le
 * presta un puntero durante la llamada (solo lo compara con 0). */
#define SCR_DUR    0x089F60DCu   /* u16 cuadros transcurridos */
#define SCR_LEN    0x089F60DEu   /* u16 duracion del cuadro */
#define SCR_FLAGS  0x089F60E0u   /* u16: imagen, transicion, fundido */
#define SCR_U      0x089F60E4u   /* float */
#define SCR_V      0x089F60E8u   /* float */
#define SCR_WHITE  0x089B06B0u   /* RGB del fundido */

extern void (*psp_hook_stadium_screen_step)(void);
void psp_orig_stadium_screen_step(void);
static void stad_screen_step_hook(void) {
    const uint32_t tbl = psp_read32(0x089F5F6Cu);
    const uint32_t model = tbl + 12u * 96u;
    const int lend = tbl >= 0x08000000u && tbl < 0x0A000000u && psp_read32(model) == 0;
    if (lend) psp_write32(model, 1);
    psp_orig_stadium_screen_step();
    if (lend) psp_write32(model, 0);
}

static const uint32_t *g_scr_src;   /* atlas original */
static uint32_t *g_scr_buf;         /* atlas con el fundido aplicado */
static uint32_t g_scr_key;

static void screen_reset(void) {
    free(g_scr_buf);
    g_scr_buf = NULL; g_scr_src = NULL; g_scr_key = 0;
}

/* 08836318 / 0881D174 / 0881D098: c' = c + t*(destino - c)/T sobre la paleta (alfa intacto);
 * el fundido 0x500 pone toda la paleta en un color que va de blanco a negro. */
static void screen_fade(uint32_t flags, int t, int len, int *solid, int *to_white, int *num, int *den) {
    *solid = 0; *to_white = 0; *num = 0; *den = 1;
    switch (flags & 0xF00u) {
    case 0x600: *num = (t & 0x10) ? 20 : 0; *den = 100; break;
    case 0x500: *solid = 1; *num = t; *den = len; break;
    case 0x400: *to_white = 1; *num = t; *den = len; break;
    case 0x300: *num = t; *den = len; break;
    case 0x200: *num = len - t; *den = len; break;
    case 0x100: *num = 1; *den = 1; break;
    default: break;
    }
    if (*den <= 0) { *num = 0; *den = 1; }
}

static void screen_update(p6mesh_set *s) {
    const uint32_t flags = psp_read16(SCR_FLAGS);
    const int t = (int)psp_read16(SCR_DUR), len = (int)psp_read16(SCR_LEN);
    if (!len) return;                       /* el programa aun no arranco: atlas sin tocar */
    union { uint32_t u; float f; } cu, cv;
    cu.u = psp_read32(SCR_U); cv.u = psp_read32(SCR_V);
    const float f = (float)t / (float)len;
    float u = 0.0f, v = 0.0f, su = 1.0f, sv = 1.0f;
    switch (flags & 0xF0u) {
    case 0x30: v = f * 0.5f; break;
    case 0x20: u = v = 0.25f - f * 0.25f; su = sv = f; break;
    case 0x10: v = 0.25f - f * 0.25f; sv = f; break;
    default: break;
    }
    int solid, to_white, num, den;
    screen_fade(flags, t, len, &solid, &to_white, &num, &den);
    const uint32_t key = 0x80000000u | ((uint32_t)solid << 30) | ((uint32_t)to_white << 29) |
                         (uint32_t)((num * 4096) / den);
    for (int i = 0; i < s->n; i++) {
        pes6_ge_mesh *m = &s->m[i];
        if (!m->ad_screen || !m->px) continue;
        m->ad_su = su; m->ad_sv = sv; m->ad_ou = u + cu.f; m->ad_ov = v + cv.f;
        const size_t n = (size_t)m->tw * (size_t)m->th;
        if (!g_scr_src) {
            g_scr_src = m->px;
            g_scr_buf = (uint32_t *)malloc(n * 4);
            if (!g_scr_buf) { g_scr_src = NULL; return; }
            g_scr_key = 0;
        }
        if (key != g_scr_key) {
            const int white[3] = { psp_read8(SCR_WHITE), psp_read8(SCR_WHITE + 1), psp_read8(SCR_WHITE + 2) };
            for (size_t k = 0; k < n; k++) {
                const uint32_t c = g_scr_src[k];
                uint32_t out = c & 0xFF000000u;
                for (int ch = 0; ch < 3; ch++) {
                    int x = (int)((c >> (8 * ch)) & 255u);
                    if (solid) x = white[ch] + num * (0 - white[ch]) / den;
                    else x += num * ((to_white ? white[ch] : 0) - x) / den;
                    out |= (uint32_t)(x & 255) << (8 * ch);
                }
                g_scr_buf[k] = out;
            }
            g_scr_key = key;
        }
        m->px = g_scr_buf;
        uint32_t h = key * 2654435761u;
        m->tex_hash = h ? h : 1;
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

/* Las texturas 0x27d8/0x27d9/0x27da (pancartas de publico) y las publicas 0x2774..0x277a
 * ya se resuelven y embeben en el P6M desde el banco compartido PS2/PSP original; aqui no
 * se sintetiza ninguna textura: un material sin TEX se omite en add_mesh. */

/* Recorta el cesped (0x2710) en Z a [-2066, 2090] para que no se solape con las gradas
 * azules 0x2732 del paquete principal: el modelo PS2 extiende el cesped bajo el graderio
 * (sobre todo en la banda z<0) y con el z-buffer de 16 bits de la GE las dos superficies
 * z-fightean como lineas azules en el suelo. El borde queda 1 u antes del graderio; todo
 * el campo, vallas (|z|=1892) y zona de banda siguen dentro. UV/normal/color se interpolan. */
#define GRASS_ZMIN (-2066.0f)
#define GRASS_ZMAX ( 2090.0f)

typedef struct { float a[8]; uint32_t c; } grass_v;

static grass_v grass_lerp(const grass_v *p, const grass_v *q, float t) {
    grass_v o;
    for (int k = 0; k < 8; k++) o.a[k] = p->a[k] + (q->a[k] - p->a[k]) * t;
    const float cr = (float)((p->c >> 0) & 255) + ((float)((q->c >> 0) & 255) - (float)((p->c >> 0) & 255)) * t;
    const float cg = (float)((p->c >> 8) & 255) + ((float)((q->c >> 8) & 255) - (float)((p->c >> 8) & 255)) * t;
    const float cb = (float)((p->c >> 16) & 255) + ((float)((q->c >> 16) & 255) - (float)((p->c >> 16) & 255)) * t;
    const float ca = (float)((p->c >> 24) & 255) + ((float)((q->c >> 24) & 255) - (float)((p->c >> 24) & 255)) * t;
    o.c = (uint32_t)(cr + 0.5f) | (uint32_t)(cg + 0.5f) << 8 | (uint32_t)(cb + 0.5f) << 16 | (uint32_t)(ca + 0.5f) << 24;
    return o;
}

static int grass_clip_plane(const grass_v *in, int n, grass_v *out, float lim, int keep_ge) {
    int m = 0;
    for (int i = 0; i < n; i++) {
        const grass_v *a = &in[i], *b = &in[(i + 1) % n];
        const float da = keep_ge ? (a->a[2] - lim) : (lim - a->a[2]);
        const float db = keep_ge ? (b->a[2] - lim) : (lim - b->a[2]);
        const int ia = da >= 0.0f, ib = db >= 0.0f;
        if (ia && ib) out[m++] = *b;
        else if (ia && !ib) out[m++] = grass_lerp(a, b, da / (da - db));
        else if (!ia && ib) { out[m++] = grass_lerp(a, b, da / (da - db)); out[m++] = *b; }
        if (m >= 7) break;
    }
    return m;
}

static int clip_grass_z(const float *v, const uint32_t *col, const uint32_t *idx, uint32_t nv, uint32_t n,
                        float **ovp, uint32_t **ocp, uint32_t **oip, uint32_t *onvp, uint32_t *ontp) {
    if (n < 3 || (n % 3)) return 0;
    const uint32_t maxt = n / 3;
    const size_t capv = (size_t)maxt * 5 + 1;
    float *ov = (float *)malloc(capv * 8 * sizeof(float));
    uint32_t *oc = (uint32_t *)malloc(capv * sizeof(uint32_t));
    uint32_t *oi = (uint32_t *)malloc((size_t)maxt * 12 * sizeof(uint32_t));
    if (!ov || !oc || !oi) { free(ov); free(oc); free(oi); return 0; }
    size_t nvout = 0, niout = 0;
    for (uint32_t t = 0; t < maxt; t++) {
        grass_v in[3], tmp[8], cur[8];
        int ok = 1;
        for (int k = 0; k < 3; k++) {
            const uint32_t vi = idx[(size_t)t * 3 + k];
            if (vi >= nv) { ok = 0; break; }
            memcpy(in[k].a, v + (size_t)vi * 8, 8 * sizeof(float));
            in[k].c = col[vi];
        }
        if (!ok) continue;
        int m = grass_clip_plane(in, 3, tmp, GRASS_ZMIN, 1);
        if (m < 3) continue;
        m = grass_clip_plane(tmp, m, cur, GRASS_ZMAX, 0);
        if (m < 3) continue;
        const uint32_t base = (uint32_t)nvout;
        for (int k = 0; k < m; k++) {
            memcpy(ov + nvout * 8, cur[k].a, 8 * sizeof(float));
            oc[nvout++] = cur[k].c;
        }
        for (int k = 1; k + 1 < m; k++) {
            oi[niout++] = base;
            oi[niout++] = base + (uint32_t)k;
            oi[niout++] = base + (uint32_t)k + 1;
        }
    }
    if (!nvout || !niout) { free(ov); free(oc); free(oi); return 0; }
    *ovp = ov; *ocp = oc; *oip = oi;
    *onvp = (uint32_t)nvout; *ontp = (uint32_t)(niout / 3);
    return 1;
}

/* Carga una malla P6M de estadio (archivo suelto o entrada P6PAK v1 con CRC), agrupa
 * secciones por textura+estado y crea una pes6_ge_mesh por grupo. Devuelve cuantas mallas
 * anyadio. */
/* Las alfas de la paleta de 0x2724 como las calcula SLES_543.62 en 0x19E670 a partir de las
 * componentes |x| y |z| de la direccion de la camara. */
static void stripes_levels(int lo, int hi, float ax, float az, int lv[3]) {
    const int range = (hi - lo) & 255;
    lv[0] = (lo + (int)((float)range * ax)) & 255;
    lv[1] = (lo + (int)((float)range * az)) & 255;
    lv[2] = (int)((float)(lv[0] + lv[1]) * 0.9f);
    if (lv[0] + lv[1] >= 256 || lv[2] > 255) lv[2] = 255;
}

static void stripes_add(p6mesh_set *s, int mesh, const tex_info *ti, uint32_t col, int winter) {
    struct p6mesh_stripes *q = (struct p6mesh_stripes *)realloc(s->stripes,
                               (size_t)(s->nstripes + 1) * sizeof *q);
    if (!q) return;
    s->stripes = q;
    q += s->nstripes;
    const size_t n = (size_t)ti->w * (size_t)ti->h;
    q->src = (uint32_t *)malloc(n * 4);
    if (!q->src) return;
    const uint32_t *from = ti->px;
    for (int i = 0; i < s->nstripes; i++)          /* otra malla con la misma textura */
        if (s->stripes[i].px == ti->px) from = s->stripes[i].src;
    memcpy(q->src, from, n * 4);
    q->px = ti->px;
    q->n = (int)n;
    q->mesh = mesh;
    q->lo = winter ? (uint8_t)col : (uint8_t)(q->src[0] >> 8);
    q->hi = winter ? (uint8_t)(col >> 8) : (uint8_t)(q->src[0] >> 16);
    q->key = 0xFFFFFFFFu;
    memset(ti->px, 0, n * 4);              /* transparente hasta conocer la camara */
    s->nstripes++;
}

static void stripes_update(p6mesh_set *s, const float camera[12]) {
    /* direccion de la camara en el mundo (z de la vista), sin escala */
    const float x = camera[2], y = camera[5], z = camera[8];
    const float len = sqrtf(x * x + y * y + z * z);
    if (len <= 0.0f) return;
    for (int i = 0; i < s->nstripes; i++) {
        struct p6mesh_stripes *q = &s->stripes[i];
        int lv[3];
        stripes_levels(q->lo, q->hi, fabsf(x) / len, fabsf(z) / len, lv);
        const uint32_t key = (uint32_t)lv[0] | (uint32_t)lv[1] << 8 | (uint32_t)lv[2] << 16;
        if (key == q->key) continue;
        q->key = key;
        for (int k = 0; k < q->n; k++) {
            const uint32_t group = q->src[k] & 255u, a = q->src[k] >> 24;
            uint32_t out = group >= 1 && group <= 3 ? (a * (uint32_t)lv[group - 1]) >> 8 : 0;
            out *= 2;                      /* GS: 128 = opaco */
            q->px[k] = (out > 255 ? 255u : out) << 24;
        }
        static uint32_t gen = 0x57000001u;
        s->m[q->mesh].tex_hash = (gen += 2);
    }
}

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
    /* El publico 0x27d8/0x27d9/0x27da ya lleva su TEX original embebida en el P6M (la PSP
     * hornea 0x27d8 = PS2 9464/0x16e); las bandas de grada 0x2b03 se omiten mas abajo y
     * las vallas 0x283c..0x286a viven en base+10 (slots 9/10), ya con su TEX. */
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
            /* 0x2752 es una textura del estadio PSP que el juego solo muestra en el programa 2
             * de la pantalla; no existe en los datos PS2: no se dibuja nada en su lugar. */
            if ((tid & 0x00FFFFFFu) == 0x2752u) continue;
            /* Franjas de grada 0x2b03: PES6.exe las pinta con los colores de los equipos; sin
             * esa paleta (paquetes de PS2) no se dibujan. */
            if ((tid & 0x00FFFFFFu) == STRIP_TEX && !crowd_bank_has_strip()) continue;
            const int ti = mt->tex;
            if (ti < 0 || (uint32_t)ti >= M.ntex || !ti_inf) continue;
            if (!tex_info_get(&M, ti_inf, (uint32_t)ti, tid, mt->name, weather, winter)) continue;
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
                           /* cada textura de publico anima con su tribuna aunque el cuadro 0 coincida */
                           (crowd_side(mtid) >= 0 && (gr[g].tid & 0x00FFFFFFu) != mtid) ||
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
            m->fixed_lod = (tid_m == 0x2710u);
            if (tid_m == STRIPE_TEX) stripes_add(s, s->n - 1, ti, col[m->idx[0]], winter);
            int cpal = crowd_palette(tid_m, gr[g].slot), cside = crowd_side(tid_m), cfix = -1;
            int cw_ = CROWD_W, ch_ = CROWD_H;
            /* 00897c50: 0x2779/0x277a = patron 0x2930/1 con la paleta de la ranura. */
            if ((tid_m == 0x2779u || tid_m == 0x277au) && gr[g].slot >= 14 && gr[g].slot <= 17 &&
                crowd_bank_has_strip()) {
                static const uint8_t pal2[4] = { 3, 1, 7, 5 };      /* ranuras 14..17 */
                cpal = pal2[gr[g].slot - 14];
                cfix = FRAME_L2 + (int)(tid_m - 0x2779u);
                cw_ = ch_ = CROWD2_L2;
            } else if (tid_m == STRIP_TEX) {
                cpal = PAL_STRIP; cfix = FRAME_STRIP; cw_ = ch_ = 16;
            }
            if (cpal >= 0 && ti->w == cw_ && ti->h == ch_) {
                if (s->ncrowd == s->capcrowd) {
                    const int cap = s->capcrowd ? s->capcrowd * 2 : 8;
                    struct p6mesh_crowd *q = (struct p6mesh_crowd *)realloc(s->crowd, (size_t)cap * sizeof *q);
                    if (q) { s->crowd = q; s->capcrowd = cap; }
                }
                if (s->ncrowd < s->capcrowd)
                    s->crowd[s->ncrowd++] = (struct p6mesh_crowd){ s->n - 1, (uint8_t)(cfix < 0 ? cside : 0),
                                                                 (uint8_t)cpal, (int8_t)cfix };
            }
            if (slot == 8 && tid_m == 0x2710u) {
                float *cv = NULL; uint32_t *cc = NULL, *ci = NULL, cnv = 0, cnt = 0;
                if (clip_grass_z(v, col, m->idx, nv, gr[g].n, &cv, &cc, &ci, &cnv, &cnt)) {
                    if (push_ptr((void ***)&s->vv, &s->nvv, &s->capv, cv) &&
                        push_ptr((void ***)&s->colv, &s->ncol, &s->capcol, cc) &&
                        push_ptr((void ***)&s->idxv, &s->nidx, &s->capidx, ci)) {
                        m->v = cv; m->col = cc; m->nv = cnv; m->idx = ci; m->nt = cnt;
                    } else { free(cv); free(cc); free(ci); }
                }
            }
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
            /* El GS de PS2 dibuja TODOS los materiales del estadio con ABE=1 (src-over) y
             * ATST GREATER ref 0 (descarta alfa 0): cualquier texel con alfa parcial (1..254)
             * se mezcla. Las capas del campo (cesped, lineas, desgaste, nieve) van en orden
             * de trozo con ZTST=ALWAYS y ABE=1; la base 0x2710 es opaca. */
            const int vis_slot_m = gr[g].slot;
            m->blend = gr[g].blend || ti->semi || ti->partial || ti->line || gr[g].overlay || any_alpha ||
                       (snow && ground && ti->alpha_any);
            m->line_layer = ti->line;
            m->bilinear = 1;
            m->ad_anim = gr[g].anim;
            m->ad_phase = gr[g].phase;
            m->ad_ov = gr[g].phase;
            m->ad_screen = (tid_m == 0x2751u && (gr[g].slot == 12 || gr[g].slot == 2)) ? 1 : 0;
            m->ad_su = 1.0f; m->ad_ou = 0.0f; m->ad_sv = 0.25f;
            if (m->ad_screen) { m->ad_anim = 1; m->ad_ov = 0.0f; m->ad_sv = 1.0f; }
            /* Estados GS de las ranuras fijas del estadio PS2 (dumps SLES-543.62):
             * - ranura 0 (0x2718): cielo, primero y sin profundidad.
             * - ranura 1: modelo de fondo/cubierta, GS ATST=NEVER+AFail FB_ONLY y
             *   ZTST=ALWAYS sin escribir Z: se dibuja tras el cielo, sin prueba ni escritura
             *   de profundidad; si se dibuja normal tapa focos/interiores que la PS2 pinta
             *   encima.
             * - ranura 22: focos/halo (texturas 0x274d/0x2736), GS ATST=NEVER/AFail RGB_ONLY,
             *   ZTST=ALWAYS, sin niebla (FGE=0): se dibuja al final, sin profundidad. Si se
             *   respeta el z-buffer solo asoman puntos y el halo azul donde no tapa el techo. */
            if (tid_m == 0x2718u) m->sky = 2;
            else if (vis_slot_m == 1) m->sky = 1;
            if (vis_slot_m == 22) m->blend = 1;
            if (snow)
                m->ground_decal = ground;
            else if (vis_slot_m == 22)
                m->ground_decal = 1;
            else
                m->ground_decal = ground && (ti->semi || ti->partial || ti->line || gr[g].overlay ||
                                             any_alpha || (slot == 8 && tid_m == 0x274eu));
            m->layer = !m->ground_decal ? 0 : (vis_slot_m == 22 ? 2000 : (field ? (g + 1) : 1000));
            /* Banco de publico de PC: las mallas con mezcla se dibujan en orden de ranura, como el
             * original; si no, el cerco (ranura 24) escribe Z antes que el publico (14..17). */
            if (m->blend && !m->ground_decal && crowd_bank_has_strip()) m->layer = gr[g].slot + 1;
            /* El GS escribe Z (ZBUF.ZMSK=0) tambien en los materiales con ABE=1; solo el
             * fondo (ranura 1), el cielo, los decales y el halo de la ranura 22 lo omiten. */
            m->blend_zwrite = !(m->sky || m->ground_decal);
            /* Vallas (asset 9/10, nodos 21/7): siempre visibles; con las categorias de camara
             * del juego desaparecen las del fondo. */
            m->vis_slot = (slot == 9 || slot == 10) ? -1 : gr[g].slot;
            /* Publico animado de PC (0x2774..0x2778): 009647a0 lo apaga por subnodo en algunas camaras
             * (igual que la PSP); a peticion del usuario se deja encendido en partido y
             * repeticiones. Sigue la ocultacion por ranura. */
            m->vis_cat = (tid_m >= 0x2774u && tid_m <= 0x2778u && crowd_bank_has_strip()) ? -1 : gr[g].cat;
            m->hidden = 0;
            static _Atomic uint64_t uid_seq = 1;
            uint64_t u = atomic_fetch_add_explicit(&uid_seq, 1, memory_order_relaxed);
            m->uid = (1ull << 63) | u;         /* rigido P6M: identidad unica por carga para los buffers fijos */
            s->ntris += (int)m->nt;
            added++;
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

/* Nivel de publico PS2 0..3 (0 casi vacio, 3 lleno). Los P6M guardan las 4 gradas en los
 * slots 0..3 (lado este, nodo PSP 14) y 4..7 (oeste/sur/norte, nodos 15..17). Por defecto se
 * carga el nivel 3 (lleno, como la PSP); PES6_STADIUM_CROWD=0..3 elige otro. */
static int stadium_crowd_level(void) {
    const char *e = getenv("PES6_STADIUM_CROWD");
    if (!e || !*e) return 3;
    char *end = NULL;
    const long v = strtol(e, &end, 0);
    if (end && *end == 0 && v >= 0 && v <= 3) return (int)v;
    fprintf(stderr, "[p6mesh] PES6_STADIUM_CROWD invalido (%s); uso nivel 3 (lleno)\n", e);
    return 3;
}

static int stadium_key(int stadium, int variant, int winter, int crowd) {
    if (stadium < 0) return -1;
    return stadium * 64 + (variant & 7) + (winter ? 8 : 0) + ((crowd & 3) << 4);
}

/* El publico animado y las franjas guardan el numero de su malla: al ordenar las mallas hay que
 * seguirlas por su uid, o sus cuadros acaban pintados en otra (p. ej. publico sobre la cancha). */
static void sort_meshes(p6mesh_set *s) {
    const int n = s->ncrowd + s->nstripes;
    uint64_t *uid = n ? (uint64_t *)malloc((size_t)n * sizeof *uid) : NULL;
    if (n && !uid) return;                          /* sin memoria: sin ordenar, pero correcto */
    for (int i = 0; i < s->ncrowd; i++) uid[i] = s->m[s->crowd[i].mesh].uid;
    for (int i = 0; i < s->nstripes; i++) uid[s->ncrowd + i] = s->m[s->stripes[i].mesh].uid;
    qsort(s->m, (size_t)s->n, sizeof *s->m, mesh_cmp);
    for (int j = 0; j < s->n; j++)
        for (int i = 0; i < n; i++)
            if (s->m[j].uid == uid[i]) {
                if (i < s->ncrowd) s->crowd[i].mesh = j;
                else s->stripes[i - s->ncrowd].mesh = j;
            }
    free(uid);
}

int pes6_p6mesh_load_variant(p6mesh_set *s, int stadium, int variant) {
    memset(s, 0, sizeof *s);
    if (variant < 0 || variant > 7) variant = 0;
    const int weather = (variant == 1 || variant == 4) ? 1 : (variant == 2 || variant == 5) ? 2 : 0;
    const int winter = pes6_weather_winter();
    const int crowd = stadium_crowd_level();
    int eff = variant;
    /* Si la variante pedida no existe para el estadio, se usa la 0 (dia despejado). */
    if (eff && !pes6_assets_find_variant(stadium, eff, 8)) eff = 0;
    /* Teselas del estadio: principal (8), auxiliar base+9 (11), vallas (9/10) y publico del
     * nivel escogido: slot crowd (lado este, nodo 14) y slot 4+crowd (oeste/sur/norte,
     * nodos 15..17). Cada una incluye su estructura + publico; las tiras 0x2b03 se omiten en
     * add_mesh. Cada slot de la variante cae a la 0 si falta. */
    const int slots[] = { 8, 11, 9, 10, crowd, 4 + crowd };
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int ok = 0;
    for (size_t i = 0; i < sizeof slots / sizeof slots[0]; i++) {
        const pes6_p6m_asset *a = pes6_assets_find_variant(stadium, eff, slots[i]);
        if (!a && eff) a = pes6_assets_find_variant(stadium, 0, slots[i]);
        if (a) ok += add_mesh(s, a, slots[i], weather, winter);
    }
    if (ok && s->n > 1) sort_meshes(s);
    if (ok) {
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const double ms = (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) * 1e-6;
        if (eff > 0)
            fprintf(stderr, "[p6mesh] estadio %d v%d: %d mallas, %d secciones, %d triangulos, %d texturas (%.1f ms)\n",
                    stadium, eff, ok, s->nsections, s->ntris, s->ntexs, ms);
        else
            fprintf(stderr, "[p6mesh] estadio %d: %d mallas, %d secciones, %d triangulos, %d texturas (%.1f ms)\n",
                    stadium, ok, s->nsections, s->ntris, s->ntexs, ms);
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
    free(s->crowd);
    for (int i = 0; i < s->nstripes; i++) free(s->stripes[i].src);
    free(s->stripes);
    memset(s, 0, sizeof *s);
}

int pes6_p6mesh_has_stadium(int stadium) {
    if (stadium < 0) return 0;
    return pes6_assets_has_stadium(stadium);
}

/* ---- precarga en segundo plano al elegir estadio en el menu --------------------
 * El P6M se lee/decodifica fuera del hilo de dibujo para que la entrada al partido no
 * espere por el; las 3 variantes de clima del dia/noche actual se dejan listas y
 * scene_cb toma la que pida el juego. Si aun no esta lista, cae a la carga sincrona. */
static pthread_mutex_t g_pre_mu = PTHREAD_MUTEX_INITIALIZER;
static p6mesh_set g_pre[3];
static int g_pre_valid[3];
static int g_pre_key[3];
static _Atomic int g_pre_job = 0;

typedef struct { int job, stadium, winter, crowd, night; } preload_job;

static void pre_drop_all(void) {
    p6mesh_set old[3];
    int had[3] = { 0, 0, 0 };
    pthread_mutex_lock(&g_pre_mu);
    for (int v = 0; v < 3; v++) {
        if (g_pre_valid[v]) {
            old[v] = g_pre[v];
            memset(&g_pre[v], 0, sizeof g_pre[v]);
            g_pre_valid[v] = 0;
            g_pre_key[v] = 0;
            had[v] = 1;
        }
    }
    pthread_mutex_unlock(&g_pre_mu);
    for (int v = 0; v < 3; v++) if (had[v]) pes6_p6mesh_free(&old[v]);
}

static int pre_take(int key, p6mesh_set *out) {
    int got = 0;
    pthread_mutex_lock(&g_pre_mu);
    for (int v = 0; v < 3; v++) {
        if (g_pre_valid[v] && g_pre_key[v] == key) {
            *out = g_pre[v];
            memset(&g_pre[v], 0, sizeof g_pre[v]);
            g_pre_valid[v] = 0;
            g_pre_key[v] = 0;
            got = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_pre_mu);
    return got;
}

static void *preload_thread(void *arg) {
    preload_job *j = (preload_job *)arg;
    const int job = j->job;
    for (int weather = 0; weather < 3; weather++) {
        if (atomic_load_explicit(&g_pre_job, memory_order_acquire) != job) break;
        const int variant = weather + (j->night ? 3 : 0);
        p6mesh_set *s = (p6mesh_set *)calloc(1, sizeof *s);
        if (!s) break;
        const int ok = pes6_p6mesh_load_variant(s, j->stadium, variant);
        if (atomic_load_explicit(&g_pre_job, memory_order_acquire) != job || !ok) {
            if (ok) pes6_p6mesh_free(s);
            free(s);
            if (!ok) continue;
            break;
        }
        p6mesh_set old;
        int had = 0;
        pthread_mutex_lock(&g_pre_mu);
        if (atomic_load_explicit(&g_pre_job, memory_order_acquire) == job) {
            if (g_pre_valid[weather]) {
                old = g_pre[weather];
                memset(&g_pre[weather], 0, sizeof old);
                had = 1;
            }
            g_pre[weather] = *s;
            g_pre_valid[weather] = 1;
            g_pre_key[weather] = stadium_key(j->stadium, variant, j->winter, j->crowd);
        }
        pthread_mutex_unlock(&g_pre_mu);
        free(s);
        if (had) pes6_p6mesh_free(&old);
    }
    free(j);
    return NULL;
}

void pes6_p6mesh_preload(int stadium) {
    const int job = atomic_fetch_add_explicit(&g_pre_job, 1, memory_order_acq_rel) + 1;
    pre_drop_all();
    if (stadium < 0) return;
    const uint32_t sc = pes6_scene();
    if (sc == PES6_SCENE_MATCH || sc == PES6_SCENE_TRAINING ||
        sc == PES6_SCENE_DEMO || sc == PES6_SCENE_WIRELESS) return;
    preload_job *j = (preload_job *)malloc(sizeof *j);
    if (!j) return;
    j->job = job;
    j->stadium = stadium;
    j->winter = pes6_weather_winter();
    j->crowd = stadium_crowd_level();
    j->night = pes6_weather_night();
    pthread_t th;
    if (pthread_create(&th, NULL, preload_thread, j) == 0) pthread_detach(th);
    else free(j);
}

/* ---- callback de escena para ge.c ----------------------------------------- */

static _Atomic int g_pending = -1, g_current = -2;
static p6mesh_set g_set;
static double g_anim_t0;

static const pes6_ge_mesh *scene_cb(const float camera[12], int *count) {
    if (count) *count = 0;
    const int pend = atomic_load_explicit(&g_pending, memory_order_acquire);
    /* Variante PS2 del estadio: 0 dia despejado, 1 dia lluvia, 2 dia nieve, 3 noche
     * despejado, 4 noche lluvia, 5 noche nieve. El juego PSP elige el estadio con
     * tabla[2*clima + noche] en 0x088543E8; noche = byte 0x089F5F76. */
    const int wk = pes6_weather_kind();
    int variant = (wk >= 0 && wk <= 2) ? wk : 0;
    if (pes6_weather_night()) variant += 3;
    /* La paleta del cesped depende de la estacion y el publico del nivel: incluirlas en la
     * clave para recargar al cambiar aunque el clima y el estadio no cambien. */
    const int crowd = stadium_crowd_level();
    const int key = stadium_key(pend, variant, pes6_weather_winter(), crowd);
    if (key != atomic_load_explicit(&g_current, memory_order_relaxed)) {
        int ready = 0;
        if (pend >= 0) {
            p6mesh_set pre;
            if (pre_take(key, &pre)) {
                if (g_set.n) pes6_p6mesh_free(&g_set);
                g_set = pre;
                g_anim_t0 = 0.0;
                screen_reset();
                atomic_store_explicit(&g_current, key, memory_order_relaxed);
                ready = 1;
                fprintf(stderr, "[p6mesh] estadio nativo %d activo (variante %d, publico %d) [precargado]\n",
                        pend, variant, crowd);
            }
        }
        if (!ready) {
            if (g_set.n) pes6_p6mesh_free(&g_set);
            g_anim_t0 = 0.0;
            screen_reset();
            atomic_store_explicit(&g_current, key, memory_order_relaxed);
            if (pend >= 0) {
                if (pes6_p6mesh_load_variant(&g_set, pend, variant))
                    fprintf(stderr, "[p6mesh] estadio nativo %d activo (variante %d, publico %d)\n",
                            pend, variant, crowd);
                else
                    fprintf(stderr, "[p6mesh] estadio %d no disponible en assets\n", pend);
            }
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
                             (slot_vis[sl] && (ct < 0 || (ct < STAD_SUBS && g_stad_subvis[sl][ct])));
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
        if (g_set.m[i].ad_anim && !g_set.m[i].ad_screen) g_set.m[i].ad_ov = g_set.m[i].ad_phase + anim;
    stripes_update(&g_set, camera);
    /* Publico: el cuadro de cada tribuna lo calcula el propio juego. */
    if (g_set.ncrowd && crowd_bank_use(psp_read8(PES6_CROWD_BANK) ? 1 : 0)) {
        crowd_teams_update();
        static int log_left = -1;
        static uint32_t log_last = 0xFFFFFFFFu;
        if (log_left < 0) log_left = getenv("PES6_CROWD_LOG") ? 2000 : 0;
        if (log_left > 0) {
            const uint32_t now_frames = psp_read32(PES6_CROWD_FRAME);
            if (now_frames != log_last) {
                log_last = now_frames; log_left--;
                fprintf(stderr, "[p6mesh] publico: cuadros %u %u %u %u (escena %u)\n",
                        now_frames & 255u, (now_frames >> 8) & 255u, (now_frames >> 16) & 255u,
                        now_frames >> 24, (unsigned)pes6_scene_frame());
            }
        }
        for (int i = 0; i < g_set.ncrowd; i++) {
            const struct p6mesh_crowd *cw = &g_set.crowd[i];
            unsigned frame = psp_read8(PES6_CROWD_FRAME + cw->side);
            if (cw->fix >= 0) frame = (unsigned)cw->fix;
            else if (frame >= CROWD_FRAMES) continue;
            uint32_t hash;
            const uint32_t *px = crowd_frame(cw->pal, (int)frame, &hash);
            if (!px) continue;
            g_set.m[cw->mesh].px = px;
            g_set.m[cw->mesh].tex_hash = hash;
        }
    }
    screen_update(&g_set);
    if (count) *count = g_set.n;
    return g_set.m;
}

void pes6_p6mesh_init(void) {
    atomic_store(&g_pending, -1);
    atomic_store(&g_current, -2);
    stad_subvis_reset();
    psp_hook_stadium_slot_subvis = stad_slot_subvis_hook;
    psp_hook_stadium_slots_reset = stad_slots_reset_hook;
    psp_hook_stadium_vis_restore = stad_vis_restore_hook;
    psp_hook_stadium_screen_step = stad_screen_step_hook;
    pes6_ge_set_scene(scene_cb);
}

void pes6_p6mesh_select(int stadium) {
    atomic_store_explicit(&g_pending, stadium, memory_order_release);
    pes6_p6mesh_preload(stadium);
}

const pes6_ge_mesh *pes6_p6mesh_scene(const float camera[12], int *count) {
    return scene_cb(camera, count);
}
