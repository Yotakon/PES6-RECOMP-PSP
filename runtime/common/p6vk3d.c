/* PES6PORT — controlador de P6VK en los hosts (docs/92).
 * Por defecto (etapa 1) P6VK dibuja todo lo que manda el juego, 3D y 2D, en cualquier escena: ge.c
 * transforma y recorta, y los triangulos van a p6vk2d.c con su etapa de pixel. El GE no rasteriza.
 * PES6_P6VK_3D=assets: modo de los assets nuevos, donde el 3D del partido lo reconstruye el puente
 * (estadio P6M activo, cuerpos, balon) con runtime/render y del juego solo sale el 2D. */
#include "p6vk3d.h"

#include "render.h"
#include "render_bridge.h"
#include "p6vk2d.h"
#include "assets.h"
#include "stadiums.h"
#include "weather.h"
#include "pes6_game.h"
#include "widescreen.h"
#include "ge.h"

#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

static char g_root[1024];
static int g_enabled, g_owners, g_logged, g_assets;
static render_engine *g_e;
static pes6_render_bridge *g_b;
static int g_w, g_h, g_base_w;
static uint32_t g_last_sc, g_last_fr, g_last_fb;
static int g_have_px;
static int g_fail_log;

static int scene_3d(void) {
    if (!g_enabled || !psp_mem.ram) return 0;
    const uint32_t sc = pes6_scene();
    if (sc == PES6_SCENE_MATCH || sc == PES6_SCENE_TRAINING || sc == PES6_SCENE_DEMO) return 1;
    if (sc == PES6_SCENE_WIRELESS && pes6_game_ovl_loaded()) return 1;
    return 0;
}

/* Escudos del centro del campo: la rutina del juego que los pinta marca sus primitivas. */
extern void (*psp_hook_layer2d_draw_c_part_088356EC)(void);
void psp_orig_layer2d_draw_c_part_088356EC(void);
static void ground_layer_hook(void) {
    pes6_ge_set_ground_decal(1);
    psp_orig_layer2d_draw_c_part_088356EC();
    pes6_ge_set_ground_decal(0);
}

void pes6_p6vk3d_init(const char *root) {
    const char *e = getenv("PES6_P6VK");
    /* Apagado salvo PES6_P6VK=1: en el telefono (1.1.89-beta, Adreno 650) faltaba dibujo en el
     * arranque y el partido iba a 25-30 fps, porque transforma en CPU. */
    g_enabled = e && *e && *e != '0';
    g_owners = 0;
    if (!g_enabled) return;
    snprintf(g_root, sizeof g_root, "%s", root && *root ? root : ".");
    const char *m = getenv("PES6_P6VK_3D");
    g_assets = m && !strcmp(m, "assets");
    if (g_assets) psp_hook_layer2d_draw_c_part_088356EC = ground_layer_hook;
    /* En Android las capturas y el cuadro P6VK (show_job) van al hilo del GE, en serie con
     * sus dibujos; el hilo del juego sigue simulando. En escritorio sin ventana el render se
     * llama desde el hilo del juego, asi que el GE debe ir en ese mismo hilo. */
#ifndef __ANDROID__
    setenv("PES6_GE_ASYNC", "0", 1);
#endif
    if (root && *root) fprintf(stderr, "[p6vk3d] motor 3D propio activo (P6VK, %s)\n",
#ifdef __ANDROID__
                              "GE en hilo propio"
#else
                              "GE síncrono"
#endif
    );
}

void pes6_p6vk3d_shutdown(void) {
    if (g_b) { pes6_render_bridge_destroy(g_b); g_b = NULL; }
    if (g_e) { pes6_p6vk2d_release(g_e); render_engine_destroy(g_e); g_e = NULL; }
    g_w = g_h = 0;
    g_owners = 0; g_have_px = 0;
}

static int pick_stadium(void) {
    const char *e = getenv("PES6_P6VK_STADIUM");
    if (e && *e) {
        const int s = atoi(e);
        if (s >= 0 && s < 36 && pes6_assets_has_stadium(s)) return s;
    }
    int s = pes6_stadiums_current_ps2();
    if (s >= 0 && pes6_assets_has_stadium(s)) return s;
    if (pes6_assets_has_stadium(2)) return 2;
    for (int i = 0; i < 36; i++) if (pes6_assets_has_stadium(i)) return i;
    return -1;
}

static int ensure_engine(void) {
    int base_w = pes6_widescreen_width();
    if (base_w < 480) base_w = 480;
    if (base_w > 1024) base_w = 1024;
    if (g_b && base_w == g_base_w) return 1;
    if (g_b) pes6_p6vk3d_shutdown();
    if (!g_root[0]) return 0;
    int scale = 2;
    { const char *e = getenv("PES6_P6VK_SCALE"); if (e && *e) scale = atoi(e); }
    if (scale < 1) scale = 1;
    if (scale > 4) scale = 4;
    char err[512] = "";
#if defined(PES6_USE_VK) || defined(__ANDROID__)
    {   /* el dispositivo de ge_vk: el cuadro va a la pantalla sin pasar por memoria */
        void *i, *ph, *d, *q; unsigned fam;
        if (pes6_ge_vk_device(&i, &ph, &d, &q, &fam)) render_use_device(i, ph, d, q, fam);
    }
#endif
    render_engine *e = render_engine_create(base_w * scale, 272 * scale, err, sizeof err);
    if (!e) {
        if (g_fail_log++ < 3) fprintf(stderr, "[p6vk3d] no se pudo crear P6VK: %s\n", err);
        g_enabled = 0;
        return 0;
    }
    pes6_render_bridge *b = pes6_render_bridge_create(e, g_root, err, sizeof err);
    if (!b) {
        if (g_fail_log++ < 3) fprintf(stderr, "[p6vk3d] no se pudo crear el puente: %s\n", err);
        render_engine_destroy(e);
        g_enabled = 0;
        return 0;
    }
    g_e = e; g_b = b; g_base_w = base_w; g_w = base_w * scale; g_h = 272 * scale;
    fprintf(stderr, "[p6vk3d] P6VK %dx%d listo\n", g_w, g_h);
    return 1;
}

/* Flujo del juego: todo es de P6VK desde la primera primitiva; el GE solo sigue si el motor no
 * arranca. */
static int g_stream, g_no_engine, g_was_stream = -1;

int pes6_p6vk3d_base_game(void) {
    const char *m = getenv("PES6_P6VK_MODS");
    return g_enabled && !(m && *m && *m != '0');
}

int pes6_p6vk3d_match(void) { return scene_3d(); }

int pes6_p6vk3d_stream(void) {
    return g_enabled && !g_no_engine && psp_mem.ram && (!g_assets || !scene_3d());
}

int pes6_p6vk3d_view_wide(void) {
    const int w = pes6_widescreen_width();
    return w < 480 ? 480 : w > 1024 ? 1024 : w;
}

/* Reparto del tiempo por cuadro de P6VK, a pes6.log cada 300 cuadros: preparar los lotes (CPU),
 * dibujar y traer la imagen de la GPU (la CPU espera) y copiarla para mostrarla. */
static double ms_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static const uint8_t *render_stream(uint32_t fb, int *w, int *h) {
    static const float ident[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };
    static uint8_t *out;
    static size_t cap;
    g_have_px = 0;
    g_stream = 1; g_owners = 0;
    if (!ensure_engine()) { g_no_engine = 1; return NULL; }
    static double sum[3];
    static int frames;
    const double t0 = ms_now();
    /* sin primitivas ni contenido: el framebuffer es lo que escribio la CPU */
    if (!pes6_p6vk2d_submit(g_e, fb & 0x1FFFFF, g_base_w, 1, scene_3d())) return NULL;
    char err[512] = "";
    /* En el telefono la imagen va directa a la pantalla (PES6_P6VK_DIRECT=0: por memoria, como antes). */
#ifdef __ANDROID__
    static int direct = -1;
    if (direct < 0) { const char *v = getenv("PES6_P6VK_DIRECT"); direct = !(v && *v == '0'); }
#else
    const int direct = 0;                /* las capturas de PC leen los pixeles */
#endif
    const int to_screen = direct && render_engine_shared(g_e);
    render_engine_set_readback(g_e, !to_screen);
    const double t1 = ms_now();
    if (render_frame_scene_overlay(g_e, NULL, 0, ident, NULL, 0, err, sizeof err) != 0) {
        if (g_fail_log++ < 4) fprintf(stderr, "[p6vk3d] cuadro fallido: %s\n", err);
        return NULL;
    }
    const double t2 = ms_now();
    int ew = 0, eh = 0;
    const uint8_t *px = render_engine_pixels(g_e, &ew, &eh);
    if (!px || ew <= 0 || eh <= 0) return NULL;
    if (to_screen) {                     /* sin copia: show_job presenta la imagen */
        sum[0] += t1 - t0; sum[1] += t2 - t1;
        if (++frames == 300) {
            fprintf(stderr, "[p6vk] ms por cuadro (directo): lotes %.2f, GPU %.2f\n", sum[0] / frames, sum[1] / frames);
            sum[0] = sum[1] = sum[2] = 0; frames = 0;
        }
        if (w) *w = ew;
        if (h) *h = eh;
        return px;
    }
    /* el alfa del framebuffer PSP es el stencil: en pantalla va opaco */
    const size_t n = (size_t)ew * (size_t)eh * 4u;
    if (n > cap) { uint8_t *p = (uint8_t *)realloc(out, n); if (!p) return NULL; out = p; cap = n; }
    memcpy(out, px, n);
    for (size_t i = 3; i < n; i += 4) out[i] = 0xFF;
    sum[0] += t1 - t0; sum[1] += t2 - t1; sum[2] += ms_now() - t2;
    if (++frames == 300) {
        fprintf(stderr, "[p6vk] ms por cuadro: lotes %.2f, GPU %.2f, copia %.2f\n",
                sum[0] / frames, sum[1] / frames, sum[2] / frames);
        sum[0] = sum[1] = sum[2] = 0; frames = 0;
    }
    if (w) *w = ew;
    if (h) *h = eh;
    return out;
}

/* El cuadro recien dibujado esta en una imagen del mismo dispositivo que la pantalla. */
unsigned long long pes6_p6vk3d_image(void) {
    const char *v = getenv("PES6_P6VK_DIRECT");
    return !(v && *v == '0') && render_engine_shared(g_e) ? render_engine_color_image(g_e) : 0;
}

const uint8_t *pes6_p6vk3d_render(uint32_t fb, int *w, int *h) {
    if (w) *w = 0;
    if (h) *h = 0;
    const int stream = pes6_p6vk3d_stream();
    if (stream != g_was_stream) { pes6_p6vk2d_reset(); g_was_stream = stream; }
    if (stream) return render_stream(fb, w, h);
    if (!scene_3d()) { g_owners = 0; g_have_px = 0; return NULL; }
    g_stream = 0;
    const uint32_t sc = pes6_scene(), fr = psp_read32(PES6_SCENE_FRAME);
    if (!ensure_engine()) return NULL;
    if (g_have_px && sc == g_last_sc && fr == g_last_fr && (fb & 0x1FFFFF) == g_last_fb) {
        int ew = 0, eh = 0;
        const uint8_t *px = render_engine_pixels(g_e, &ew, &eh);
        if (px && ew > 0 && eh > 0) { if (w) *w = ew; if (h) *h = eh; return px; }
        g_have_px = 0;
    }
    const int st = pick_stadium();
    if (st < 0) {
        if (!g_logged) { g_logged = 1; fprintf(stderr, "[p6vk3d] sin estadio P6M en assets; sigue el GE\n"); }
        g_owners = 0;
        return NULL;
    }
    int var = pes6_weather_kind();
    if (var < 0 || var > 2) var = 0;
    if (pes6_weather_night()) var += 3;
    pes6_render_bridge_set_stadium(g_b, st, var);
    {   static int model_set = -1;
        if (model_set < 0) {
            const char *e = getenv("PES6_P6VK_BODY_MODEL");
            model_set = e && *e ? atoi(e) : -2;
            if (model_set >= 0) pes6_render_bridge_set_body_model(g_b, model_set);
        }
    }
    pes6_p6vk2d_submit(g_e, fb & 0x1FFFFF, g_base_w, 0, 1);
    char err[512] = "";
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (pes6_render_bridge_frame(g_b, err, sizeof err) != 0) {
        if (g_fail_log++ < 4) fprintf(stderr, "[p6vk3d] cuadro fallido: %s\n", err);
        g_owners = 0;
        return NULL;
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const double frame_ms = (double)(t1.tv_sec - t0.tv_sec) * 1000.0 +
                            (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
    {   static int log_on = -1, nlog;
        if (log_on < 0) log_on = getenv("PES6_P6VK_LOG") != NULL;
        if (log_on && (nlog++ % 120) == 0) {
            pes6_render_bridge_stats st;
            pes6_render_bridge_stats_get(g_b, &st);
            fprintf(stderr, "[p6vk3d] cuadro %u: jugadores %d cuerpos %d inner %d tela %d caras %d "
                    "orig %d balon %d sombras %d overlays %d draws %llu (%.2f ms)\n",
                    nlog, st.players, st.bodies, st.inner, st.cloth, st.faces, st.orig_heads, st.ball,
                    st.shadows, st.overlays, (unsigned long long)st.draws, frame_ms);
        }
    }
    int ew = 0, eh = 0;
    const uint8_t *px = render_engine_pixels(g_e, &ew, &eh);
    if (!px || ew <= 0 || eh <= 0) { g_owners = 0; return NULL; }
    g_owners = 1;
    g_last_sc = sc; g_last_fr = fr; g_last_fb = fb & 0x1FFFFF; g_have_px = 1;
    if (w) *w = ew;
    if (h) *h = eh;
    return px;
}

int pes6_p6vk3d_owns3d(void) {
    if (pes6_p6vk3d_stream()) return 0;
    return g_owners && !g_stream && scene_3d();
}
