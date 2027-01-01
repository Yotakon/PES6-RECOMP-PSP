/* PES6PORT — Android host: a NativeActivity (no Java) that runs the recompiled
 * game with the GPU rasterizer (ge_gl.c, OpenGL ES 3), AAudio output and
 * touch / gamepad input.
 *
 * The game's data is the user's own copy. Either put it in the app's external
 * files directory:
 *
 *   adb push build/EBOOT.elf /sdcard/Android/data/com.pes6port/files/EBOOT.elf
 *   adb push data/pes6.iso   /sdcard/Android/data/com.pes6port/files/pes6.iso
 *
 * or build an APK that carries it (`tools/android_build.sh bundle`): then
 * assets/EBOOT.elf and assets/pes6.iso are used instead of those files.
 * The ISO is stored uncompressed and read in place from the APK.
 *
 * The host's log (what the desktop build prints to stderr) goes to pes6.log in
 * the same directory.
 *
 * Touch layout (landscape; ov_draw() paints it over the picture):
 *   left 45%               floating analog stick: appears centred where the thumb lands;
 *                          at its rim (last 10% of travel) it also holds R (dash), in a match
 *   right, diamond         triangle (top) / circle (right) / cross (bottom) / square (left)
 *   right, by the diamond  L (change player);  top-right corner: a small R (menus only)
 *   bottom centre          SELECT / START
 */
#include <android_native_app_glue.h>
#include <android/api-level.h>
#include <android/asset_manager.h>
#include <android/configuration.h>
#include <android/log.h>
#include <android/window.h>
#include <aaudio/AAudio.h>
#ifdef PES6_USE_VK
/* The GE on Vulkan (docs/43-vulkan.md): no EGL. The names stay, so the lifecycle code below is the same;
 * g_surf is 1 while the window exists, and the buffer swap is ge_vk.c's. */
#include <android/native_window.h>
typedef int EGLDisplay, EGLSurface, EGLContext, EGLConfig;
#define EGL_NO_DISPLAY 0
#define EGL_NO_SURFACE 0
#define EGL_NO_CONTEXT 0
extern void *pes6_vk_window;
void pes6_vk_set_window(void *w);
void pes6_vk_swap(void);
void pes6_vk_overlay(const void *verts, int n, int w, int h);
void pes6_vk_overlay_font(const uint8_t *r8, int w, int h);
void pes6_vk_overlay_image(const uint32_t *rgba, int w, int h);
void pes6_vk_overlay_canvas(const uint32_t *rgba, int w, int h, int changed);
void pes6_vk_load_stats(uint64_t out[4]);
const char *pes6_vk_gpu_name(void);
void pes6_vk_set_cache(const char *path);
#define eglSwapBuffers(d, s) pes6_vk_swap()
#define eglMakeCurrent(d, s, r, c) ((void)0)
#else
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#endif

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include "comm/game.h"
#include "../desktop/overlays.h"
#include "../desktop/rbprobe.h"
#include "atrac.h"
#include "audio.h"
#include "dbgmem.h"
#include "widescreen.h"
#include "minikit.h"
#include "tuning.h"
#include "rules.h"
#include "faces.h"
#include "boots.h"
#include "ml_dev_game.h"
#include "overlay_ui.h"
#include "savemenu.h"
#include "ml_drawer.h"
#include "ui_layout.h"
#include "inner.h"
#include "confdir.h"
#include "p6mbody.h"
#include "kserv.h"
#include "kits.h"
#include "balls.h"
#include "playerlist.h"
#include "crash.h"
#include "prof.h"
#include "stadiums.h"
#include "weather.h"
#include "ball3d.h"
#include "assets.h"
#include "p6mesh.h"
#include "mesh.h"
#include "ge.h"
#include "mpeg.h"
#include "net.h"
#include "osk.h"
#include "online.h"
#include "pes6_addrs.h"
#include "pes6_game.h"
#include "iso_eboot.h"
#include "flow.h"
#include "flow_font.h"
#include "flow_icons.h"
#include "lang.h"
#include "launcher.h"
#include "product.h"
#include "version.h"
#include "afs_mods.h"
#include "patch.h"

#include <jni.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <dlfcn.h>
#include <sys/system_properties.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/system_properties.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "pes6port", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "pes6port", __VA_ARGS__)

#define MODULE_GP   PES6_MODULE_GP
#define GUEST_STACK PES6_HOST_STACK
#define ENTRY_ADDR  PES6_ENTRY

void psp_recomp_register(void);

/* The generated code calls this for an instruction the recompiler has no
 * translation for. */
void psp_unimplemented(uint32_t addr, const char *what) {
    static int logged;
    if (logged++ < 40) fprintf(stderr, "psprecomp: unimplemented %s at 0x%08X\n", what, addr);
}

static struct android_app *g_app;
static EGLDisplay g_dpy = EGL_NO_DISPLAY;
static EGLSurface g_surf = EGL_NO_SURFACE;
static EGLContext g_ctx = EGL_NO_CONTEXT;
static EGLConfig g_cfg;
static AAudioStream *g_audio;
static atomic_int g_audio_lost;     /* the output was closed under us (headphones in or out): open another */
static int g_paused;                 /* the activity is not in the foreground */
static int g_w, g_h;
static uint32_t g_touch_buttons, g_key_buttons;
/* A gamepad (XInput-style, docs/19): face buttons by position, then mapped by
 * the profile; its left stick, d-pad hat and triggers come as motion events. */
static uint8_t g_held[256];                   /* the gamepad's buttons held, by keycode */
static int g_last_key;                        /* the last one to go down, for the menu's gamepad page */
static int g_axis_l2, g_axis_r2;              /* the analog triggers, pressed */
static float g_pad_lx, g_pad_ly;              /* left stick, -1..1 */
static float g_pad_rx, g_pad_ry;              /* right stick, -1..1 (docs/54) */
static uint32_t g_pad_bits;                   /* hat d-pad and triggers, as PSP buttons */
static int g_pad_seen;
static char g_pad_name[64];                   /* a connected gamepad (Device.gamepad, polled), "" none */
static uint64_t g_last_touch_ms, g_last_pad_ms;   /* the touch controls hide while a pad is in use */
static int g_haptic_ms;                       /* a tick for the JNI thread to play (Device.vibrate) */
static int g_tap;                    /* a finger was lifted at (g_tap_x, g_tap_y): the launcher's taps */
static int g_press;                  /* ...and one was put down there, for the menu's sliders */
static float g_press_x, g_press_y;
static float g_tap_x, g_tap_y;
static int g_drag_ev;                /* a finger moved with the menu up: the launcher's sliders */
static float g_drag_x, g_drag_y;
static float g_drag_y, g_drag_sum;   /* the finger now on the screen: its last y, how far from where it landed */
static float g_scroll_px;            /* its vertical travel, not yet given to the Controls page */
static int g_back;                   /* Android's Back was pressed */
static uint32_t g_pixels[480 * 272];
static uint64_t g_frames;
static int g_worst_ms, g_hitches;           /* frame pacing over the last [fps] period */

/* ---- input ---------------------------------------------------------------- */

static uint64_t clock_ns(clockid_t id) {
    struct timespec t;
    clock_gettime(id, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

/* The JNI thread (wifi_thread) sleeps on this; it also plays the haptic ticks. */
static pthread_mutex_t g_wifi_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_wifi_cv = PTHREAD_COND_INITIALIZER;

static void haptic(int ms) {                  /* played by wifi_thread, which has JNI */
    pthread_mutex_lock(&g_wifi_mu);
    g_haptic_ms = ms;
    pthread_cond_signal(&g_wifi_cv);
    pthread_mutex_unlock(&g_wifi_mu);
}

/* The virtual stick is floating: it does not exist until a finger lands
 * anywhere in the left part of the screen, and that point becomes its centre.
 * Any deflection moves the player (full analog direction, plus the matching
 * d-pad bits); in the last tenth of its travel -- the rim -- it also holds R,
 * the game's dash button. */
#define STICK_ZONE 0.45f      /* the stick's share of the screen width */
#define STICK_R    0.20f      /* radius, as a fraction of the screen height */
#define STICK_DEAD 0.22f      /* fractions of the radius */
#define STICK_RUN  0.90f
static int32_t g_stick_id = -1;         /* pointer driving the stick, -1 = none */
static float g_stick_ox, g_stick_oy;    /* its centre, in pixels */
static float g_stick_x, g_stick_y;      /* deflection, -1..1 (0 = released) */

/* Scene 8 is a match and 14 training (the scene stack, docs/03-scenes.md). */
static int in_match(void) {
    if (!psp_mem.ram) return 0;             /* the menu: the game is not loaded yet */
    const uint32_t scene = psp_read32(PES6_SCENE_STACK);
    if (scene == PES6_SCENE_MATCH || scene == PES6_SCENE_TRAINING) return 1;
    /* A WIRELESS match runs inside scene 15: tell it from the lobby menus by
     * game.ovl ("MWo3", id 0x11) sitting at 0x08D4E800, where the menus keep
     * lobby.ovl / select.ovl. */
    return scene == PES6_SCENE_WIRELESS && psp_read32(PES6_OVL_GAME_AT) == PES6_MWO3_MAGIC &&
           psp_read32(PES6_OVL_GAME_AT + 4) == PES6_OVL_GAME_ID;
}

/* Left-handed layout (docs/19): stick on the right, buttons on the left --
 * the right-handed layout mirrored, except that the diamond keeps its own
 * order (circle right of square) and SELECT / START stay in the middle. */
static int lefty(void) { return pes6_settings_current.hand == HAND_LEFT; }
static float mirror_x(float x) { return lefty() ? 1.0f - x : x; }   /* 0..1 */

/* The touch d-pad (docs/19, "Cruceta"): where the stick would appear; a finger anywhere on its
 * side presses the direction it points to from its centre, eight ways. */
#define DPAD_X   0.17f        /* centre, right-handed, in widths */
#define DPAD_Y   0.62f        /* ...and heights */
#define DPAD_ARM 0.135f       /* centre to each arrow, in heights */
static int dpad_mode(void) { return pes6_settings_current.move == MOVE_DPAD; }

#define DIAMOND_X 0.84f       /* the CLASSIC / DPAD diamond: centre in widths, heights... */
#define DIAMOND_Y 0.58f
#define DIAMOND_D 0.135f      /* ...centre to each button, and their radius, in heights */
#define DIAMOND_R 0.072f
#define DIAMOND_LR_DX 0.21f   /* L and R: left and right of its centre, and above it, in heights */
#define DIAMOND_LR_DY 0.245f

/* The PRO schemes (settings.h, docs/19 §6): for two thumbs. PES6 reads the analog stick as a
 * direction only (measured: 25 % of its travel does nothing, 50 % moves exactly as 100 %), so
 * the stick's job is the direction and when to sprint; its sprint zone has hysteresis, and
 * starting a sprint ticks the phone. The buttons are big, in the PlayStation diamond with L and
 * R above it, placed from the screen's right edge in units of its height (mirrored for the left hand);
 * a finger takes the nearest button within 1.25 of its radius, so a touch between two
 * is never lost. In PRO a flick on square or triangle as it lands adds L (up) or R (down): the
 * chip shot is L+square, the lofted through ball L+triangle. The button is held back until
 * the flick is known (FLICK_MS) and then held as long as the finger was, so a shot's power is
 * the same. PRO_KEYS has buttons for those four pairs instead, with no wait. */
#define SPRINT_ON  0.80f      /* fractions of the stick's radius: sprint from here... */
#define SPRINT_OFF 0.65f      /* ...until it comes back inside this */
#define FLICK_DY   0.055f     /* a flick: this much of the screen's height up or down */
#define FLICK_MS   90         /* decided within this; then the button counts as plain */
#define TAP_MS     50         /* the shortest press the game is sure to see */
enum { OV_COMBO = 12 };       /* a button for L or R with a face button (PRO_KEYS) */
typedef struct { float a, b, r; uint32_t mask; int shape, flick; } pro_button;
/* the user's layout (2026-10-21): triangle, square, circle and cross in a diamond, L above on
 * the left, R above on the right */
static const pro_button PRO_BTN[] = {   /* indexed by C_* (below): 0..9, then C_DASH */
    { 0.51f, 0.61f, 0.075f, 0x8000, 4, 1 },      /* square: shoot */
    { 0.36f, 0.78f, 0.075f, 0x4000, 3, 0 },      /* cross: pass, press */
    { 0.20f, 0.61f, 0.068f, 0x2000, 2, 0 },      /* circle: cross, clear */
    { 0.37f, 0.40f, 0.068f, 0x1000, 1, 1 },      /* triangle: through ball */
    { 0.61f, 0.29f, 0.055f, 0x0100, 5, 0 },      /* L: change player, specials */
    { 0.14f, 0.28f, 0.055f, 0x0200, 6, 0 },      /* R: sprint (menus, set pieces) */
    { 0.65f, 0.47f, 0.045f, 0x8100, OV_COMBO, 0 },   /* PRO_KEYS: L+square (chip shot) */
    { 0.52f, 0.84f, 0.045f, 0x8200, OV_COMBO, 0 },   /*           R+square */
    { 0.50f, 0.33f, 0.045f, 0x1100, OV_COMBO, 0 },   /*           L+triangle (lofted through ball) */
    { 0.25f, 0.26f, 0.045f, 0x1200, OV_COMBO, 0 },   /*           R+triangle */
    [13] = { 0.14f, 0.85f, 0.062f, 0x0200, 6, 0 },   /* C_DASH: FLOW's Dash when the stick's edge does not sprint */
};
static int pro_mode(void) {
    const int c = pes6_settings_current.controls;
    return c == CTRL_PRO || c == CTRL_PRO_KEYS || c == CTRL_FLOW;
}
static int flow_mode(void) { return pes6_settings_current.controls == CTRL_FLOW; }
static int pad_off(void) { return !pes6_settings_current.pad; }
/* The stick's edge sprints (Controles' switch, settings.rim_run); off, R does, and FLOW gets a Dash
 * button of its own (the user's request, 2/11). */
static int edge_sprint(void) { return pes6_settings_current.rim_run; }
static int flow_dash(void) { return flow_mode() && !edge_sprint(); }
static int pro_flicks(void) { return pes6_settings_current.controls != CTRL_PRO_KEYS && !flow_mode(); }

/* The PRO schemes' layout (docs/19 §7): every control can be moved and resized by the player
 * (the editor, edit_controls), and <files>/layout.txt keeps it as "name x y size" lines. x and y
 * are fractions of the screen as if right-handed (the left hand mirrors them, except SELECT and
 * START, which stay where they are put); a control never moved sits where the defaults put it,
 * which follow the screen's shape: the diamond from the right edge in units of the height. */
enum { C_DPAD = 10, C_SELECT, C_START, C_DASH, C_COUNT };   /* 0..9 and C_DASH: PRO_BTN */
static const char *const C_NAME[C_COUNT] = { "square", "cross", "circle", "triangle", "l", "r", "l_square",
                                             "r_square", "l_triangle", "r_triangle", "dpad", "select", "start", "dash" };
static const char *const C_LABEL_ES[C_COUNT] = { "Cuadrado", "Equis", "Círculo", "Triángulo", "L", "R", "L + cuadrado",
                                                 "R + cuadrado", "L + triángulo", "R + triángulo", "Cruceta", "Select",
                                                 "Start", "Correr" };
static const char *const C_LABEL_EN[C_COUNT] = { "Square", "Cross", "Circle", "Triangle", "L", "R", "L + square",
                                                 "R + square", "L + triangle", "R + triangle", "D-pad", "Select",
                                                 "Start", "Dash" };
#define C_LABEL (pes6_lang == PES6_LANG_ES ? C_LABEL_ES : C_LABEL_EN)
static int is_btn(int c) { return c < C_DPAD || c == C_DASH; }     /* a PRO_BTN, not the d-pad or a pill */
/* The buttons a finger can take in this scheme. */
static int pro_used(int i) {
    if (i < 6) return 1;
    if (i < C_DPAD) return pes6_settings_current.controls == CTRL_PRO_KEYS;
    return i == C_DASH && flow_dash();
}
/* Three layouts, as their defaults differ: 0 CLASSIC, 1 the PRO schemes, 2 DPAD. */
static struct { int set; float x, y, s; } g_lays[3][C_COUNT];
#define g_lay (g_lays[pro_mode() ? 1 : dpad_mode() ? 2 : 0])
static const char *const LAYOUT_NAME[3] = { "classic", "pro", "dpad" };
static char g_layout_path[800];
#define PDPAD_A   0.25f       /* CLASSIC's d-pad: centre from the left edge, in heights... */
#define PDPAD_B   0.33f       /* ...and from the top */
#define PDPAD_ARM 0.085f      /* centre to each arrow, in heights */

static void ctl_default(int c, float *x, float *y) {
    const float W = (float)(g_w ? g_w : 1), H = (float)(g_h ? g_h : 1);
    if (c == C_DASH) { *x = (W - PRO_BTN[c].a * H) / W; *y = PRO_BTN[c].b; return; }
    if (c >= C_SELECT) { *x = c == C_SELECT ? 0.485f : 0.560f; *y = 0.93f; return; }
    if (pro_mode()) {
        if (c < C_DPAD) { *x = (W - PRO_BTN[c].a * H) / W; *y = PRO_BTN[c].b; }
        else { *x = PDPAD_A * H / W; *y = PDPAD_B; }
        return;
    }
    static const float dx[4] = { -1, 0, 1, 0 }, dy[4] = { 0, 1, 0, -1 };   /* square cross circle triangle */
    if (c < 4) { *x = DIAMOND_X + dx[c] * DIAMOND_D * H / W; *y = DIAMOND_Y + dy[c] * DIAMOND_D; }
    else if (c < C_DPAD) {        /* L and R as in PRO (the user's choice, 31/10): either side above the diamond */
        *x = DIAMOND_X + (c == 4 ? -DIAMOND_LR_DX : DIAMOND_LR_DX) * H / W;
        *y = DIAMOND_Y - DIAMOND_LR_DY;
    }
    else if (dpad_mode()) { *x = DPAD_X; *y = DPAD_Y; }
    else { *x = PDPAD_A * H / W; *y = PDPAD_B; }                                    /* CLASSIC's, above the stick */
}
static int ctl_mirrored(int c) { return lefty() && (c < C_SELECT || c == C_DASH); }
static float ctl_size(int c) { return g_lay[c].set ? g_lay[c].s : 1.0f; }
static void ctl_pos(int c, float *px, float *py) {           /* the centre, in pixels */
    float x, y;
    if (g_lay[c].set) { x = g_lay[c].x; y = g_lay[c].y; } else ctl_default(c, &x, &y);
    *px = (ctl_mirrored(c) ? 1.0f - x : x) * (float)g_w;
    *py = y * (float)g_h;
}
/* A button's radius in pixels: PRO's own sizes; CLASSIC's diamond, L and R. */
static float pro_r(int i) {
    float r = pro_mode() ? PRO_BTN[i].r : i < 4 ? DIAMOND_R : 0.062f;
    return r * (float)g_h * ctl_size(i);
}

/* layout.txt: "<layout>.<control> x y size" (a bare name is PRO's, as the first editor wrote). */
static void layout_load(const char *dir) {
    snprintf(g_layout_path, sizeof g_layout_path, "%s/layout.txt", dir);
    FILE *f = fopen(g_layout_path, "r");
    char name[48];
    float x, y, s;
    while (f && fscanf(f, "%47s %f %f %f", name, &x, &y, &s) == 4) {
        const char *dot = strchr(name, '.');
        const int k = !dot ? 1 : !strncmp(name, "classic.", 8) ? 0 : !strncmp(name, "dpad.", 5) ? 2 : 1;
        for (int c = 0; c < C_COUNT; c++)
            if (!strcmp(dot ? dot + 1 : name, C_NAME[c])) { g_lays[k][c].set = 1; g_lays[k][c].x = x; g_lays[k][c].y = y; g_lays[k][c].s = s; }
    }
    if (f) fclose(f);
}

static void layout_save(void) {
    FILE *f = fopen(g_layout_path, "w");
    if (!f) return;
    for (int k = 0; k < 3; k++)
        for (int c = 0; c < C_COUNT; c++)
            if (g_lays[k][c].set)
                fprintf(f, "%s.%s %.4f %.4f %.2f\n", LAYOUT_NAME[k], C_NAME[c], g_lays[k][c].x, g_lays[k][c].y, g_lays[k][c].s);
    fclose(f);
}

/* The button a finger takes: the nearest within reach -- 1.25 radii in PRO, more in CLASSIC,
 * whose diamond was zones once, so a touch between its buttons still takes the nearest. */
static int pro_hit(float px, float py) {
    int best = -1;
    float best_q = pro_mode() ? 1.25f : 1.9f;
    for (int i = 0; i < C_COUNT; i++) {
        if (!pro_used(i)) continue;
        float x, y;
        ctl_pos(i, &x, &y);
        const float q = sqrtf((px - x) * (px - x) + (py - y) * (py - y)) / pro_r(i);
        if (q < best_q) { best_q = q; best = i; }
    }
    return best;
}

/* The d-pad, small beside the stick (PRO_DPAD, CLASSIC) or in its place (DPAD): a finger near it
 * (DPAD: anywhere on its side) presses the way it points from the centre. */
static int has_dpad(void) { return dpad_mode() || pes6_settings_current.controls == CTRL_CLASSIC; }
static float pdpad_arm(void) { return (dpad_mode() ? DPAD_ARM : PDPAD_ARM) * (float)g_h * ctl_size(C_DPAD); }
static int pdpad_hit(float px, float py) {
    if (!has_dpad()) return 0;
    if (dpad_mode()) return mirror_x(px / (float)(g_w ? g_w : 1)) < STICK_ZONE;
    float x, y;
    ctl_pos(C_DPAD, &x, &y);
    const float r = pdpad_arm() * 1.8f;
    return (px - x) * (px - x) + (py - y) * (py - y) < r * r;
}
static uint32_t pdpad_dir(float px, float py) {
    float x, y;
    ctl_pos(C_DPAD, &x, &y);
    const float dx = px - x, dy = py - y, d = sqrtf(dx * dx + dy * dy);
    if (d < pdpad_arm() * 0.25f) return 0;
    uint32_t b = 0;
    if (dx > 0.38f * d) b |= 0x0020; else if (dx < -0.38f * d) b |= 0x0080;
    if (dy > 0.38f * d) b |= 0x0040; else if (dy < -0.38f * d) b |= 0x0010;
    return b;
}

/* SELECT / START: pills 12 x 5.2 % of the height, touched a good deal wider. */
static uint32_t pro_center_buttons(float px, float py) {
    for (int c = C_SELECT; c <= C_START; c++) {
        float x, y;
        ctl_pos(c, &x, &y);
        const float hw = 0.09f * (float)g_h * ctl_size(c), hh = 0.06f * (float)g_h * ctl_size(c);
        if (fabsf(px - x) < hw && fabsf(py - y) < hh) return c == C_SELECT ? 0x0001 : 0x0008;
    }
    return 0;
}

/* Captura para depurar graficos (ge_rec.c): el boton de la camara, a la derecha de START, o L3 + R3
 * mantenidos 3 s. Deja PES6Recomp/dumps/<fecha_hora>/ con pantalla.png y ge.p6gd. */
#define CAPTURE_HOLD_MS 3000
static const char *g_app_root;
static int32_t g_capture_finger = -1;

static void capture_pos(float *x, float *y) {
    ctl_pos(C_START, x, y);
    *x += 0.075f * (float)g_w;
}
static int capture_hit(float px, float py) {
    float x, y;
    capture_pos(&x, &y);
    return fabsf(px - x) < 0.06f * (float)g_h && fabsf(py - y) < 0.06f * (float)g_h;
}
static void capture_request(void) {
    if (!g_app_root || !psp_mem.ram) return;
    char dir[768], stamp[32];
    const time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", &tm);
    snprintf(dir, sizeof dir, "%s/dumps", g_app_root);
    mkdir(dir, 0775);
    snprintf(dir, sizeof dir, "%s/dumps/%s", g_app_root, stamp);
    if (pes6_ge_rec_request(dir) == 0) fprintf(stderr, "[captura] pedida: %s\n", dir);
}
/* Cada vuelta: una sola captura por pulsacion, hasta que se suelte alguno de los dos sticks. */
static void capture_combo(void) {
    static uint64_t since;
    static int fired;
    if (!g_held[AKEYCODE_BUTTON_THUMBL] || !g_held[AKEYCODE_BUTTON_THUMBR]) { since = 0; fired = 0; return; }
    if (!since) since = now_ms();
    if (!fired && now_ms() - since >= CAPTURE_HOLD_MS) { fired = 1; capture_request(); }
}
/* The fingers on the PRO buttons: each keeps the button it landed on. `variant`: -1 the flick
 * is not decided yet, 0 plain, 1 with L, 2 with R; the button is held from `t_dec` for as long
 * as the finger was down (t_up - t0, at least TAP_MS). */
static int g_sprinting;       /* PRO: the stick is in its sprint zone */
#define MAX_FINGERS 10
static struct {
    int used, down, btn, variant;
    int32_t id;
    uint64_t t0, t_dec, t_up;
    float y0, y, x0, x;
    const pes6_flow_control *flow;    /* FLOW: what the control meant when the finger landed */
    uint32_t held;                    /* FLOW: what the chosen action holds */
} g_fing[MAX_FINGERS];

/* FLOW (docs/37): the situation of the match, read once per pad read. The stick's centre, for a
 * player with the ball, is Low-speed dribbling. A short tap of the left thumb is R, and two the
 * game's R x 2; a finger that lands just after a tap and drags holds R (Turn around...). */
#define FLOW_SLOW     0.42f   /* the stick's centre zone, in its radius */
#define FLOW_TAP_MS   220     /* a tap: lifted within this... */
#define FLOW_TAP_MOVE 0.30f   /* ...and no further from where it landed, in the stick's radius */
#define FLOW_TWICE_MS 300     /* the next touch counts as the second one until this after a tap */
static pes6_flow_context g_flow_ctx = FLOW_OFF;
static uint64_t g_stick_t0, g_flow_tap_at;
static float g_stick_peak;
static int g_flow_rhold;

static void flow_decide(int i, int gesture, uint64_t when) {
    const int a = g_fing[i].flow->act[gesture] ? g_fing[i].flow->act[gesture] : g_fing[i].flow->act[FLOW_TAP];
    g_fing[i].variant = 0;
    g_fing[i].t_dec = when;
    g_fing[i].held = pes6_flow_held(a);
    pes6_flow_start(a);
}

static void pro_touch(int32_t id, float px, float py, uint64_t now) {
    for (int i = 0; i < MAX_FINGERS; i++)
        if (g_fing[i].used && g_fing[i].down && g_fing[i].id == id) { g_fing[i].y = py; g_fing[i].x = px; return; }
    const int b = pro_hit(px, py);
    if (b < 0) return;
    for (int i = 0; i < MAX_FINGERS; i++) {
        if (g_fing[i].used) continue;
        g_fing[i].used = g_fing[i].down = 1;
        g_fing[i].id = id;
        g_fing[i].btn = b;
        g_fing[i].flow = pes6_flow_control_at(g_flow_ctx, b);    /* never NULL, whatever the scheme (clamped) */
        g_fing[i].t0 = g_fing[i].t_dec = now;
        g_fing[i].variant = PRO_BTN[b].flick && pro_flicks() ? -1 : 0;
        g_fing[i].y0 = g_fing[i].y = py;
        g_fing[i].x0 = g_fing[i].x = px;
        if (b == C_DASH) {                                         /* plain R, no gestures */
            g_fing[i].variant = 0;
            g_fing[i].held = PRO_BTN[b].mask;
        } else if (flow_mode()) {
            g_fing[i].flow = pes6_flow_control_at(g_flow_ctx, b);
            g_fing[i].variant = -1;
            /* No gesture to wait for, or a first touch: the ball will not wait. */
            if (!pes6_flow_has_gestures(g_fing[i].flow) || (g_flow_ctx == FLOW_RECEIVE && !pes6_flow_at_feet()))
                flow_decide(i, FLOW_TAP, now);
        }
        return;
    }
}

/* Fingers no longer on the screen (not among the event's `ids`) are lifted now. */
static void pro_lift_missing(const int32_t *ids, int n, uint64_t now) {
    for (int i = 0; i < MAX_FINGERS; i++) {
        if (!g_fing[i].used || !g_fing[i].down) continue;
        int still = 0;
        for (int k = 0; k < n; k++) still |= ids[k] == g_fing[i].id;
        if (!still) { g_fing[i].down = 0; g_fing[i].t_up = now; }
    }
}

/* What the PRO buttons press now; `shown` gets the buttons to draw lit (with their L/R).
 * A state machine over g_fing: the game's thread only (touches arrive there too). The GE thread
 * draws from g_pro_lit, what the last call published: running it there as well raced pro_touch
 * and crashed on a finger whose `flow` was not set yet (2/11, Completa + 60 Hz). */
static _Atomic uint32_t g_pro_lit;
#define LIT_DASH 0x10000u     /* in g_pro_lit: FLOW's Dash button (its R is not B's) */
static int g_dash_down;       /* a finger holds FLOW's Dash (game thread) */
static uint32_t pro_buttons(uint32_t *shown) {
    const uint64_t now = now_ms();
    uint32_t b = 0, lit = 0;
    g_dash_down = 0;
    for (int i = 0; i < MAX_FINGERS; i++) {
        if (!g_fing[i].used) continue;
        const pro_button *p = &PRO_BTN[g_fing[i].btn];
        if (g_fing[i].variant < 0 && flow_mode() && !g_fing[i].flow)    /* landed under another scheme */
            g_fing[i].flow = pes6_flow_control_at(g_flow_ctx, g_fing[i].btn);
        if (g_fing[i].variant < 0 && flow_mode()) {
            const float dx = (g_fing[i].x - g_fing[i].x0) / (float)(g_h ? g_h : 1);
            const float dy = (g_fing[i].y - g_fing[i].y0) / (float)(g_h ? g_h : 1);
            const int side = fabsf(dx) > fabsf(dy);
            const int gesture = side ? (dx < 0 ? FLOW_LEFT : FLOW_RIGHT) : (dy < 0 ? FLOW_UP : FLOW_DOWN);
            if (fmaxf(fabsf(dx), fabsf(dy)) >= FLICK_DY && now - g_fing[i].t0 <= FLICK_MS + 40) {
                if (g_fing[i].flow->act[gesture]) haptic(40);
                flow_decide(i, gesture, now);
            } else if (!g_fing[i].down) {
                flow_decide(i, FLOW_TAP, g_fing[i].t_up);
            } else if (now - g_fing[i].t0 >= FLICK_MS) {
                flow_decide(i, FLOW_TAP, g_fing[i].t0 + FLICK_MS);
            }
        } else if (g_fing[i].variant < 0) {
            const float dy = (g_fing[i].y - g_fing[i].y0) / (float)(g_h ? g_h : 1);
            if (fabsf(dy) >= FLICK_DY && now - g_fing[i].t0 <= FLICK_MS + 40) {
                g_fing[i].variant = dy < 0 ? 1 : 2;
                g_fing[i].t_dec = now;
                haptic(40);
            } else if (!g_fing[i].down) {
                g_fing[i].variant = 0;
                g_fing[i].t_dec = g_fing[i].t_up;
            } else if (now - g_fing[i].t0 >= FLICK_MS) {
                g_fing[i].variant = 0;
                g_fing[i].t_dec = g_fing[i].t0 + FLICK_MS;
            }
        }
        if (g_fing[i].variant < 0) { lit |= p->mask; continue; }     /* deciding: shown, not pressed */
        uint64_t end = UINT64_MAX;
        if (!g_fing[i].down) {
            end = g_fing[i].t_up + (g_fing[i].t_dec - g_fing[i].t0);
            if (end < g_fing[i].t_dec + TAP_MS) end = g_fing[i].t_dec + TAP_MS;
        }
        if (now >= end) { g_fing[i].used = 0; continue; }
        uint32_t m = flow_mode() ? g_fing[i].held
                                 : p->mask | (g_fing[i].variant == 1 ? 0x0100u : g_fing[i].variant == 2 ? 0x0200u : 0);
        if (g_fing[i].btn == C_DASH) {
            if (g_fing[i].down) g_dash_down = 1;
            if (pes6_keeper_has_ball()) m = 0;                   /* R would put the ball down (docs/36 PT-05) */
        }
        b |= m;
        lit |= g_fing[i].btn == C_DASH ? LIT_DASH : flow_mode() ? p->mask : m;
    }
    if (shown) *shown = lit;
    atomic_store_explicit(&g_pro_lit, lit, memory_order_relaxed);
    return b;
}

/* CLASSIC / DPAD: what a finger presses where it is now (it may slide from one button to the next,
 * as on the old zones): SELECT / START, the d-pad, the nearest button. */
static uint32_t classic_touch(float px, float py) {
    const uint32_t c = pro_center_buttons(px, py);
    if (c) return c;
    if (pdpad_hit(px, py)) return pdpad_dir(px, py);
    if (mirror_x(px / (float)(g_w ? g_w : 1)) < STICK_ZONE) return 0;     /* the stick's side */
    const int i = pro_hit(px, py);
    return i < 0 ? 0 : PRO_BTN[i].mask;
}

/* The replay viewer (docs/19 §8): the game drives it with the d-pad (left / right rewind and play
 * fast, up / down zoom) and the stick (left / right: whom the camera follows). On a touch screen,
 * a finger that lands off the buttons drags instead: sideways and held there, back or forward;
 * up or down, or two fingers pinching, the zoom; a double tap follows the next one. */
#define REPLAY_DRAG   0.06f   /* of the screen height: a drag past this holds the way */
#define REPLAY_TAP_MS 250
static struct {
    int n, axis;                      /* fingers (up to 2); a single one's axis: 0 not yet, 1 x, 2 y */
    int32_t id[2];
    float x0[2], y0[2], x[2], y[2];
    int moved;                        /* it went past REPLAY_DRAG: not a tap */
    uint64_t t0, tap_at, next_until;  /* the finger's landing, the last tap, the stick's push */
} g_rp;

static int replay_viewer(void) {
    if (!in_match() || !psp_read32(PES6_REPLAY_ON) || psp_read8(PES6_REPLAY_BUSY)) return 0;
    const uint8_t m = psp_read8(PES6_REPLAY_MODE);
    return m == 0 || m == 4 || m == 7 || m == 8;
}

static int replay_finger(int32_t id) {
    for (int i = 0; i < g_rp.n; i++)
        if (g_rp.id[i] == id) return i;
    return -1;
}

static void replay_rebase(void) {     /* the fingers changed: measure from where they are now */
    for (int i = 0; i < g_rp.n; i++) { g_rp.x0[i] = g_rp.x[i]; g_rp.y0[i] = g_rp.y[i]; }
    g_rp.axis = 0;
}

static void replay_touch(int32_t id, float px, float py, uint64_t now) {
    int i = replay_finger(id);
    if (i < 0) {
        if (g_rp.n == 2) return;
        i = g_rp.n++;
        g_rp.id[i] = id;
        g_rp.x[i] = px;
        g_rp.y[i] = py;
        if (g_rp.n == 1) { g_rp.moved = 0; g_rp.t0 = now; }
        else g_rp.moved = 1;
        replay_rebase();
        return;
    }
    g_rp.x[i] = px;
    g_rp.y[i] = py;
    const float lim = REPLAY_DRAG * (float)g_h;
    if (fabsf(px - g_rp.x0[i]) > lim || fabsf(py - g_rp.y0[i]) > lim) g_rp.moved = 1;
}

/* Fingers no longer down are dropped; a short one that did not move is a tap, two a double tap. */
static void replay_lift_missing(const int32_t *ids, int n, uint64_t now) {
    for (int i = g_rp.n - 1; i >= 0; i--) {
        int still = 0;
        for (int k = 0; k < n; k++) still |= ids[k] == g_rp.id[i];
        if (still) continue;
        if (g_rp.n == 1 && !g_rp.moved && now - g_rp.t0 < REPLAY_TAP_MS) {
            if (now - g_rp.tap_at < 2 * REPLAY_TAP_MS) { g_rp.next_until = now + 120; g_rp.tap_at = 0; haptic(12); }
            else g_rp.tap_at = now;
        }
        g_rp.id[i] = g_rp.id[g_rp.n - 1];
        g_rp.x[i] = g_rp.x[g_rp.n - 1];
        g_rp.y[i] = g_rp.y[g_rp.n - 1];
        g_rp.n--;
        replay_rebase();
    }
}

static uint32_t replay_buttons(void) {
    if (!g_rp.n) return 0;
    const float lim = REPLAY_DRAG * (float)g_h;
    if (g_rp.n == 2) {                                 /* pinch: apart zooms in, together out */
        const float d0 = hypotf(g_rp.x0[0] - g_rp.x0[1], g_rp.y0[0] - g_rp.y0[1]);
        const float d = hypotf(g_rp.x[0] - g_rp.x[1], g_rp.y[0] - g_rp.y[1]);
        return d - d0 > lim ? 0x0010u : d0 - d > lim ? 0x0040u : 0;
    }
    const float dx = g_rp.x[0] - g_rp.x0[0], dy = g_rp.y[0] - g_rp.y0[0];
    if (!g_rp.axis && (fabsf(dx) > lim || fabsf(dy) > lim)) {
        g_rp.axis = fabsf(dx) >= fabsf(dy) ? 1 : 2;
        haptic(12);
    }
    if (g_rp.axis == 1) return dx > lim ? 0x0020u : dx < -lim ? 0x0080u : 0;
    if (g_rp.axis == 2) return dy < -lim ? 0x0010u : dy > lim ? 0x0040u : 0;
    return 0;
}

static uint32_t key_to_button(int32_t code) {
    switch (code) {
    case AKEYCODE_DPAD_UP: return 0x0010;      case AKEYCODE_DPAD_RIGHT: return 0x0020;
    case AKEYCODE_DPAD_DOWN: return 0x0040;    case AKEYCODE_DPAD_LEFT: return 0x0080;
    default: return 0;
    }
}

/* A gamepad button the player can reassign (settings.padmap): not the d-pad. */
static int pad_key(int32_t code) {
    return (code >= AKEYCODE_BUTTON_A && code <= AKEYCODE_BUTTON_MODE) ||
           (code >= AKEYCODE_BUTTON_1 && code <= AKEYCODE_BUTTON_16);
}

/* ---- the selector of the strip screen: balls and stadiums (docs/45) ------
 * A black drawer at the bottom edge, between the two mini kits and under the turning ball, with a
 * handle like Android's gesture line. It is pulled up and down with a finger, or with SELECT. In
 * units of a 272-line screen: 220 wide, 64 tall, 12 of them showing when closed. */
#define SEL_W    220.0f
#define SEL_PEEK 12.0f
static struct { int open, row; float t, alpha; } g_sel;
/* The finger that is on the drawer: it is not the game's. */
static struct { int32_t id; int tap, done; float y0; } g_grab = { -1, 0, 0, 0 };

/* The rows of the drawer: ball and stadium, and one for each team and kind that has extra kits
 * (uni/<team>/p..., g...). */
/* SEL_INNER y las que vengan despues son de Editar jugador: alli el cajon solo trae esas. */
enum { SEL_BALL, SEL_STADIUM, SEL_HOME, SEL_AWAY, SEL_HOME_GK, SEL_AWAY_GK, SEL_INNER, SEL_KINDS };
static int selector_rows(int rows[SEL_KINDS]) {
    int n = 0;
    if (!psp_mem.ram) return 0;
    if (pes6_edit_player() >= 0) { rows[n++] = SEL_INNER; return n; }
    if (!pes6_menu_strip()) return 0;
    if (pes6_balls_count() || pes6_stadiums_count()) { rows[n++] = SEL_BALL; rows[n++] = SEL_STADIUM; }
    for (int k = SEL_HOME; k < SEL_INNER; k++)
        if (pes6_kits_extra_count((k - SEL_HOME) & 1, k >= SEL_HOME_GK)) rows[n++] = k;
    return n;
}

static int selector_menu(void) {
    int rows[SEL_KINDS];
    return selector_rows(rows) > 0;
}

/* Height in lines of a 272-line screen: the handle and 25 for each row. */
static float selector_height(void) {
    int rows[SEL_KINDS];
    const int n = selector_rows(rows);
    static float last = 64.0f;                       /* kept while it fades out of the screen */
    if (n) last = 14.0f + 25.0f * (float)n;
    return last;
}

static void selector_step(int row, int dir) {
    int rows[SEL_KINDS];
    if (row < 0 || row >= selector_rows(rows)) return;
    const int k = rows[row];
    if (k == SEL_INNER) {
        const int p = pes6_edit_player();
        if (pes6_inner_set(p, !pes6_inner_get(p))) fprintf(stderr, "[inner] no se pudo guardar\n");
    } else if (k == SEL_BALL) pes6_balls_step(dir);
    else if (k == SEL_STADIUM) pes6_stadiums_step(dir);
    else pes6_kits_extra_step((k - SEL_HOME) & 1, k >= SEL_HOME_GK, dir);
    haptic(12);
}

/* What is under (px, py): 0 nothing of the drawer, 1 its handle, 2 / 3 ball back / on,
 * two numbers for each following row, SEL_PANEL the panel itself. */
#define SEL_PANEL 100
static int selector_hit(float px, float py) {
    if (!selector_menu()) return 0;
    const float W = (float)g_w, H = (float)g_h, u = H / 272.0f, x = (px - W * 0.5f) / u;
    if (fabsf(x) > SEL_W * 0.5f) return 0;
    if (!g_sel.open) return py > H - (SEL_PEEK + 1.0f) * u ? 1 : 0;
    const float y = (py - (H - selector_height() * u)) / u;
    if (y < 0) return 0;
    if (y < 14.0f) return 1;
    int rows[SEL_KINDS];
    const int n = selector_rows(rows);
    int row = (int)((y - 14.0f) / 25.0f);
    if (row >= n) row = n - 1;
    if (x < -70.0f) return 2 + 2 * row;
    if (x > 70.0f) return 3 + 2 * row;
    return SEL_PANEL;
}

/* Pulled up from the bottom it opens, pushed down it closes; a finger that does neither is a tap. */
static void selector_touch(int32_t what, int32_t id, float px, float py) {
    const float u = (float)g_h / 272.0f;
    if (what == AMOTION_EVENT_ACTION_DOWN || what == AMOTION_EVENT_ACTION_POINTER_DOWN) {
        if (g_grab.id >= 0 && what != AMOTION_EVENT_ACTION_DOWN) return;
        g_grab.id = -1;
        const int hit = selector_hit(px, py);
        /* a pull may start a little above the closed edge, where Android has no gesture of its own */
        const int low = selector_menu() && !g_sel.open && py > (float)g_h - 45.0f * u &&
                        fabsf(px - (float)g_w * 0.5f) < SEL_W * 0.5f * u;
        if (!hit && !low) return;
        g_grab.id = id; g_grab.tap = hit; g_grab.done = 0; g_grab.y0 = py;
        return;
    }
    if (id != g_grab.id) return;
    const float dy = (py - g_grab.y0) / u;
    if (what == AMOTION_EVENT_ACTION_MOVE) {
        if (!g_grab.done && fabsf(dy) > 14.0f && selector_menu()) {
            const int open = dy < 0;
            if (open != g_sel.open) { g_sel.open = open; haptic(12); }
            g_grab.done = 1;
        }
        return;
    }
    if (what != AMOTION_EVENT_ACTION_CANCEL && !g_grab.done && fabsf(dy) <= 14.0f) {
        const int hit = selector_hit(px, py);
        if (hit != g_grab.tap) return;
        if (hit == 1) { g_sel.open = !g_sel.open; haptic(12); }
        else if (hit >= 2 && hit < SEL_PANEL) selector_step((hit - 2) / 2, hit & 1 ? 1 : -1);
    }
}

/* The touch controls' editor (edit_controls): one finger drags a control or presses one of the
 * buttons along the top (launcher.c); the control last touched is the one - and + resize. */
static struct { int on, sel, drag, btn, done; float offx, offy; } g_ed = { 0, -1, 0, -1, 0, 0, 0 };

static int ctl_visible(int c) {
    if (c == C_DASH) return flow_dash();
    if (c < 6 || c >= C_SELECT) return 1;
    return c == C_DPAD ? has_dpad() : pes6_settings_current.controls == CTRL_PRO_KEYS;
}
static float ctl_reach(int c) {                  /* how near a finger must land to take it */
    if (is_btn(c)) return pro_r(c) * 1.2f;
    if (c == C_DPAD) return pdpad_arm() * 1.6f;
    return 0.09f * (float)g_h * ctl_size(c);
}
static void ctl_place(int c, float x, float y, float s) {    /* x, y in pixels as drawn */
    float fx = x / (float)(g_w ? g_w : 1), fy = y / (float)(g_h ? g_h : 1);
    fx = fx < 0.03f ? 0.03f : fx > 0.97f ? 0.97f : fx;
    fy = fy < 0.05f ? 0.05f : fy > 0.97f ? 0.97f : fy;
    g_lay[c].set = 1;
    g_lay[c].x = ctl_mirrored(c) ? 1.0f - fx : fx;
    g_lay[c].y = fy;
    g_lay[c].s = s;
}

static void editor_action(int b) {
    if (b == PES6_EDITOR_DONE) { g_ed.done = 1; return; }
    if (b == PES6_EDITOR_RESET) { memset(g_lay, 0, sizeof g_lay); g_ed.sel = -1; return; }
    if (g_ed.sel < 0) return;
    float s = ctl_size(g_ed.sel) + (b == PES6_EDITOR_BIGGER ? 0.1f : -0.1f), x, y;
    s = s < 0.6f ? 0.6f : s > 1.8f ? 1.8f : s;
    ctl_pos(g_ed.sel, &x, &y);
    ctl_place(g_ed.sel, x, y, s);
}

static void editor_touch(int32_t what, float px, float py) {
    float tx, ty;
    pes6_launcher_window_point(px, py, g_w, g_h, &tx, &ty);
    if (what == AMOTION_EVENT_ACTION_DOWN) {
        g_ed.btn = pes6_launcher_editor_hit(tx, ty);
        if (g_ed.btn >= 0) return;
        float best = 1e9f;
        for (int c = 0; c < C_COUNT; c++) {
            if (!ctl_visible(c)) continue;
            float x, y;
            ctl_pos(c, &x, &y);
            const float d = sqrtf((px - x) * (px - x) + (py - y) * (py - y));
            if (d < ctl_reach(c) && d < best) { best = d; g_ed.sel = c; g_ed.offx = x - px; g_ed.offy = y - py; }
        }
        g_ed.drag = best < 1e9f;
    } else if (what == AMOTION_EVENT_ACTION_MOVE) {
        if (g_ed.drag && g_ed.sel >= 0) ctl_place(g_ed.sel, px + g_ed.offx, py + g_ed.offy, ctl_size(g_ed.sel));
    } else if (what == AMOTION_EVENT_ACTION_UP || what == AMOTION_EVENT_ACTION_CANCEL) {
        if (g_ed.btn >= 0 && what == AMOTION_EVENT_ACTION_UP && pes6_launcher_editor_hit(tx, ty) == g_ed.btn)
            editor_action(g_ed.btn);
        g_ed.btn = -1;
        g_ed.drag = 0;
    }
}

static int32_t on_input(struct android_app *app, AInputEvent *ev) {
    (void)app;
    if (g_ed.on && AInputEvent_getType(ev) == AINPUT_EVENT_TYPE_MOTION &&
        (AInputEvent_getSource(ev) & AINPUT_SOURCE_TOUCHSCREEN) == AINPUT_SOURCE_TOUCHSCREEN) {
        editor_touch(AMotionEvent_getAction(ev) & AMOTION_EVENT_ACTION_MASK, AMotionEvent_getX(ev, 0),
                     AMotionEvent_getY(ev, 0));
        return 1;
    }
    if (AInputEvent_getType(ev) == AINPUT_EVENT_TYPE_MOTION &&
        (AInputEvent_getSource(ev) & AINPUT_SOURCE_CLASS_JOYSTICK) == AINPUT_SOURCE_CLASS_JOYSTICK) {
        /* A gamepad's sticks, hat and triggers. */
        const float lx = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_X, 0);
        const float ly = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_Y, 0);
        const float hx = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HAT_X, 0);
        const float hy = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HAT_Y, 0);
        const float lt = fmaxf(AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_LTRIGGER, 0),
                               AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_BRAKE, 0));
        const float rt = fmaxf(AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RTRIGGER, 0),
                               AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_GAS, 0));
        g_pad_lx = lx;
        g_pad_ly = ly;
        {   /* the right stick is Z / RZ on most pads (Xbox, PlayStation) and RX / RY on some */
            const float zx = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_Z, 0), zy = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RZ, 0);
            const float rx = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RX, 0), ry = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RY, 0);
            const int z = zx * zx + zy * zy >= rx * rx + ry * ry;
            g_pad_rx = z ? zx : rx;
            g_pad_ry = z ? zy : ry;
        }
        uint32_t b = 0;
        if (hy < -0.5f) b |= 0x0010;
        if (hx > 0.5f)  b |= 0x0020;
        if (hy > 0.5f)  b |= 0x0040;
        if (hx < -0.5f) b |= 0x0080;
        if (lt > 0.5f && !g_axis_l2) g_last_key = AKEYCODE_BUTTON_L2;      /* analog triggers: L2, R2 */
        if (rt > 0.5f && !g_axis_r2) g_last_key = AKEYCODE_BUTTON_R2;
        g_axis_l2 = lt > 0.5f;
        g_axis_r2 = rt > 0.5f;
        g_pad_bits = b;
        g_pad_seen = 1;
        g_last_pad_ms = now_ms();
        return 1;
    }
    if (AInputEvent_getType(ev) == AINPUT_EVENT_TYPE_MOTION) {
        const int32_t action = AMotionEvent_getAction(ev);
        const int32_t what = action & AMOTION_EVENT_ACTION_MASK;
        const size_t lifted = (size_t)((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                                       AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
        uint32_t b = 0;
        const int all_up = what == AMOTION_EVENT_ACTION_UP || what == AMOTION_EVENT_ACTION_CANCEL;
        if (what == AMOTION_EVENT_ACTION_DOWN) {
            g_drag_y = AMotionEvent_getY(ev, 0);
            g_drag_sum = 0;
            if (!psp_mem.ram) { g_press = 1; g_press_x = AMotionEvent_getX(ev, 0); g_press_y = g_drag_y; }
        } else if (what == AMOTION_EVENT_ACTION_MOVE) {
            const float y = AMotionEvent_getY(ev, 0);
            g_scroll_px += y - g_drag_y;
            g_drag_sum += y - g_drag_y;
            g_drag_y = y;
        }
        if (what == AMOTION_EVENT_ACTION_MOVE && !psp_mem.ram) {
            g_drag_x = AMotionEvent_getX(ev, 0);
            g_drag_y = AMotionEvent_getY(ev, 0);
            g_drag_ev = 1;
        }
        if (what == AMOTION_EVENT_ACTION_UP && fabsf(g_drag_sum) < 0.05f * (float)g_h) {   /* a drag is not a tap */
            g_tap = 1;
            g_tap_x = AMotionEvent_getX(ev, 0);
            g_tap_y = AMotionEvent_getY(ev, 0);
        }
        {
            const size_t n = AMotionEvent_getPointerCount(ev);
            for (size_t i = 0; i < n; i++) {
                if (what != AMOTION_EVENT_ACTION_MOVE && what != AMOTION_EVENT_ACTION_CANCEL && i != lifted) continue;
                selector_touch(what, AMotionEvent_getPointerId(ev, i), AMotionEvent_getX(ev, i), AMotionEvent_getY(ev, i));
            }
        }
        /* Controles: "Sin mando" (a controller): the screen takes no touches and nothing is drawn. */
        if (pad_off()) { g_touch_buttons = 0; g_stick_id = -1; g_stick_x = g_stick_y = 0; return 1; }
        /* A page of the port's own is up: its taps only, not the buttons hidden under it. */
        if (pes6_md_is_open()) {
            g_touch_buttons = 0; g_stick_id = -1; g_stick_x = g_stick_y = 0; return 1;
        }
        /* Before the game is loaded the menu only wants the tap and the drag above. The match's
         * controls below read the game's memory, which does not exist yet: that closed the app. */
        if (!psp_mem.ram) return 1;
        /* La camara: su dedo no cuenta para nada mas. */
        if (what == AMOTION_EVENT_ACTION_DOWN || what == AMOTION_EVENT_ACTION_POINTER_DOWN) {
            const size_t k = what == AMOTION_EVENT_ACTION_DOWN ? 0 : lifted;
            if (what == AMOTION_EVENT_ACTION_DOWN) g_capture_finger = -1;
            if (capture_hit(AMotionEvent_getX(ev, k), AMotionEvent_getY(ev, k))) {
                g_capture_finger = AMotionEvent_getPointerId(ev, k);
                capture_request();
            }
        }
        int stick_seen = 0;
        const uint64_t now = now_ms();
        int32_t ids[MAX_FINGERS + 2], rids[MAX_FINGERS + 2];
        int nids = 0, nrids = 0;
        const int viewer = replay_viewer();
        g_last_touch_ms = now;
        for (size_t i = 0; !all_up && i < AMotionEvent_getPointerCount(ev); i++) {
            if (what == AMOTION_EVENT_ACTION_POINTER_UP && i == lifted) continue;
            const int32_t id = AMotionEvent_getPointerId(ev, i);
            const float px = AMotionEvent_getX(ev, i), py = AMotionEvent_getY(ev, i);
            if (id == g_grab.id || selector_hit(px, py)) continue;     /* the drawer's, not the game's */
            if (id == g_capture_finger) continue;
            /* A finger that lands on the stick's side while there is no stick
             * creates one, centred where it touched. */
            const float nx = px / (float)(g_w ? g_w : 1);
            int on_button = 0;
            for (int k = 0; k < MAX_FINGERS; k++) on_button |= g_fing[k].used && g_fing[k].down && g_fing[k].id == id;
            const int fixed = pro_center_buttons(px, py) || pdpad_hit(px, py);
            /* In the replay viewer a finger off the buttons drags the replay instead of a stick. */
            /* ...but one landing on the stick's side is the stick: it changes whom the camera follows. */
            const int for_stick = !dpad_mode() && g_stick_id < 0 && !fixed && mirror_x(nx) < STICK_ZONE &&
                                  replay_finger(id) < 0;
            if (viewer && id != g_stick_id && !on_button && !for_stick &&
                (replay_finger(id) >= 0 || (!fixed && pro_hit(px, py) < 0))) {
                replay_touch(id, px, py, now);
                if (nrids < MAX_FINGERS + 2) rids[nrids++] = id;
                continue;
            }
            if (!dpad_mode() && g_stick_id < 0 && !on_button && mirror_x(nx) < STICK_ZONE && !fixed) {
                g_stick_id = id;
                g_stick_ox = px;
                g_stick_oy = py;
                g_stick_t0 = now;
                g_stick_peak = 0;
                g_flow_rhold = flow_mode() && now - g_flow_tap_at < FLOW_TWICE_MS;
            }
            if (id == g_stick_id) {
                /* It keeps driving the stick wherever it wanders afterwards. */
                const float rad = STICK_R * (float)g_h;
                float dx = (px - g_stick_ox) / rad, dy = (py - g_stick_oy) / rad;
                const float d = sqrtf(dx * dx + dy * dy);
                if (d > 1.0f) { dx /= d; dy /= d; }
                g_stick_x = dx;
                g_stick_y = dy;
                g_stick_peak = fmaxf(g_stick_peak, d);
                stick_seen = 1;
                continue;
            }
            if (pro_mode()) {                /* SELECT / START and the d-pad as ever; the rest by finger */
                const uint32_t c = pro_center_buttons(px, py);
                if (c) b |= c;
                else if (pdpad_hit(px, py) && !on_button) b |= pdpad_dir(px, py);
                else pro_touch(id, px, py, now);
                if (nids < MAX_FINGERS + 2) ids[nids++] = id;
                continue;
            }
            b |= classic_touch(px, py);
        }
        pro_lift_missing(ids, nids, now);
        if (all_up || (what == AMOTION_EVENT_ACTION_POINTER_UP && AMotionEvent_getPointerId(ev, lifted) == g_capture_finger))
            g_capture_finger = -1;
        replay_lift_missing(rids, nrids, now);
        if (!stick_seen) {
            if (g_stick_id >= 0 && flow_mode() && in_match() && !viewer && now - g_stick_t0 < FLOW_TAP_MS &&
                g_stick_peak < FLOW_TAP_MOVE) {
                pes6_flow_tap();
                g_flow_tap_at = now;
            }
            g_flow_rhold = 0;
            g_stick_id = -1;
            g_stick_x = g_stick_y = 0;
        }
        g_touch_buttons = b;
        return 1;
    }
    if (AInputEvent_getType(ev) == AINPUT_EVENT_TYPE_KEY) {
        /* Back would finish the activity (and the game with it). */
        if (AKeyEvent_getKeyCode(ev) == AKEYCODE_BACK) {
            if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_DOWN) g_back = 1;    /* the menu's pages use it */
            return 1;
        }
        const int32_t code = AKeyEvent_getKeyCode(ev);
        if (pad_key(code)) {
            if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_DOWN) {
                if (!g_held[code]) g_last_key = code;
                g_held[code] = 1;
            } else if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_UP) {
                g_held[code] = 0;
            }
            g_pad_seen = 1;
            g_last_pad_ms = now_ms();
            return 1;
        }
        const uint32_t b = key_to_button(AKeyEvent_getKeyCode(ev));
        if (!b) return 0;
        g_last_pad_ms = now_ms();
        if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_DOWN) g_key_buttons |= b;
        else if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_UP) g_key_buttons &= ~b;
        return 1;
    }
    return 0;
}

/* The pad itself is input.c's (shared with desktop, so PES6_INPUT scripts,
 * PES6_STOP_AT and captures work here too); this adds touch and gamepad. */
void pes6_input_init(void);
extern uint32_t (*pes6_input_extra_buttons)(void);

/* What the stick presses. On the pitch: the eight-way d-pad for as long as it
 * is deflected, plus R (dash) past STICK_RUN. In a menu a held direction would
 * race through the options at the game's key-repeat rate, so there the stick
 * steps instead: one press per push, and only after holding for a while a
 * slow repeat. */
static uint32_t stick_buttons(void) {
    const float dx = g_stick_x, dy = g_stick_y, d = sqrtf(dx * dx + dy * dy);
    /* In the replay viewer the d-pad winds and zooms: the stick goes only as a stick (android_analog). */
    if (replay_viewer()) return 0;
    if (in_match()) {
        if (pro_mode()) {                          /* PRO: the zone, with hysteresis and a tick */
            const int was = g_sprinting;
            g_sprinting = edge_sprint() && (d >= SPRINT_ON || (g_sprinting && d >= SPRINT_OFF));
            if (g_sprinting && !was) haptic(45);
        }
        if (d < STICK_DEAD) return 0;
        uint32_t b = pro_mode() ? (g_sprinting ? 0x0200u : 0)
                                : d >= STICK_RUN && pes6_settings_current.rim_run ? 0x0200u : 0;
        if (flow_mode()) {
            if (g_flow_rhold) b |= 0x0200u;
            else if (!g_sprinting && !g_dash_down && d < FLOW_SLOW && g_flow_ctx == FLOW_BALL &&
                     !pes6_flow_type3_active()) b |= PES6_PAD_R2;   /* Type 3: the stick is the gesture */
        }
        if (pes6_keeper_has_ball()) b &= ~(0x0200u | PES6_PAD_R2);   /* R would drop the ball at his feet */
        if (dx > 0.38f * d) b |= 0x0020; else if (dx < -0.38f * d) b |= 0x0080;
        if (dy > 0.38f * d) b |= 0x0040; else if (dy < -0.38f * d) b |= 0x0010;
        return b;
    }
    uint32_t dir = 0;                              /* four-way, the dominant axis */
    if (d >= 0.45f) dir = fabsf(dx) > fabsf(dy) ? (dx > 0 ? 0x0020u : 0x0080u) : (dy > 0 ? 0x0040u : 0x0010u);
    static uint32_t last;
    static uint64_t pressed_at, repeat_at;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const uint64_t now = (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
    if (dir != last) { last = dir; pressed_at = now; repeat_at = now + 480; }
    if (!dir) return 0;
    if (now >= repeat_at) { pressed_at = now; repeat_at = now + 230; }
    return now - pressed_at < 70 ? dir : 0;        /* a 70 ms tap */
}

/* The gamepad's buttons, face ones by the chosen profile; with `stick_dpad`
 * its left stick also pushes the d-pad (menus). */
static uint32_t pad_buttons(int stick_dpad) {
    uint32_t b = g_pad_bits;
    for (int k = AKEYCODE_BUTTON_A; k < 256; k++)
        if (g_held[k]) b |= pes6_padmap_psp(&pes6_settings_current, k);
    if (g_axis_l2) b |= pes6_padmap_psp(&pes6_settings_current, AKEYCODE_BUTTON_L2);
    if (g_axis_r2) b |= pes6_padmap_psp(&pes6_settings_current, AKEYCODE_BUTTON_R2);
    if (stick_dpad) {
        if (g_pad_ly < -0.6f) b |= 0x0010;
        if (g_pad_lx > 0.6f)  b |= 0x0020;
        if (g_pad_ly > 0.6f)  b |= 0x0040;
        if (g_pad_lx < -0.6f) b |= 0x0080;
    }
    return b;
}

/* There, the pad's SELECT opens the drawer; up / down pick the row and left / right change it. The
 * game sees none of them. */
static uint32_t selector_input(uint32_t b) {
    static uint32_t was;
    const uint32_t pressed = b & ~was;
    was = b;
    if (!selector_menu()) { g_sel.open = 0; return b; }
    if (pressed & 0x0001u) g_sel.open = !g_sel.open;
    if (!g_sel.open) return b & ~0x0001u;
    int rows[SEL_KINDS];
    const int n = selector_rows(rows);
    if (pressed & 0x0010u) g_sel.row--;
    if (pressed & 0x0040u) g_sel.row++;
    g_sel.row = g_sel.row < 0 ? 0 : g_sel.row >= n ? n - 1 : g_sel.row;
    if (pressed & 0x0080u) selector_step(g_sel.row, -1);
    if (pressed & 0x0020u) selector_step(g_sel.row, 1);
    return b & ~0x00F1u;
}

/* The Master League drawer (ml_drawer.h): SELECT at the hub opens it and while it is open the game
 * gets nothing; what was held when it closed stays unseen until released. */
static uint32_t android_buttons(void);

static uint32_t drawer_input(uint32_t b) {
    static uint32_t was, held;
    const uint32_t pressed = b & ~was;
    was = b;
    if (pes6_md_is_open()) {
        if (pressed & 0x0001u) pes6_md_close();
        else pes6_md_input(pressed);
        held = b;
        return 0;
    }
    held &= b;
    if (pes6_md_hub() && (pressed & 0x0001u)) {
        pes6_md_open_game(b & 0x0100u ? MD_TAB_CURVE : MD_TAB_RESULTS);      /* with L: growth */
        held = b;
        return 0;
    }
    return b & ~held;
}

/* Its taps, once per vblank; it closes by itself outside the Master League. */
static void drawer_frame(void) {
    pes6_md_watch();
    if (pes6_md_is_open()) {
        if (psp_mem.ram && pes6_scene() != PES6_SCENE_ML) pes6_md_close();
        else if (g_tap) pes6_md_tap(g_tap_x, g_tap_y, g_w, g_h);
        g_tap = 0;
        (void)android_buttons();                 /* the pad, even if the game is not reading it */
    } else if (g_tap) {
        const int hit = pes6_md_hub() ? pes6_md_handle_hit(g_tap_x, g_tap_y, g_w, g_h) : 0;
        if (hit) pes6_md_open_game(MD_TAB_RESULTS);
        g_tap = 0;
    }
}

static uint32_t android_buttons(void) {
    if (g_rp.n && !replay_viewer()) g_rp.n = 0;         /* the viewer closed under the fingers */
    if (flow_mode()) {
        int face = 0;
        for (int i = 0; i < MAX_FINGERS; i++) face |= g_fing[i].used && g_fing[i].down && g_fing[i].btn < 4;
        g_flow_ctx = in_match() ? pes6_flow_context_now(g_sprinting || g_dash_down, (g_touch_buttons & 1) != 0, face) : FLOW_OFF;
    }
    return drawer_input(selector_input(g_touch_buttons | g_key_buttons | stick_buttons() | pad_buttons(!in_match()) |
                                       replay_buttons() | (pro_mode() ? pro_buttons(NULL) : 0)));
}
extern uint32_t (*pes6_input_extra_analog)(void);
extern uint32_t (*pes6_input_right_stick)(void);
/* The PS2 pad's right stick: rx | ry << 8, or all ones with no gamepad seen (rules.c, docs/54). Only in a match: the menus ignore it. */
static uint32_t android_right_stick(void) {
    if (!g_pad_seen || !in_match()) return 0xFFFFFFFFu;
    const int rx = 128 + (int)(fmaxf(-1, fminf(1, g_pad_rx)) * 127.0f), ry = 128 + (int)(fmaxf(-1, fminf(1, g_pad_ry)) * 127.0f);
    return (uint32_t)rx | (uint32_t)ry << 8;
}
static uint32_t android_analog(void) {
    /* Any deflection past the dead zone is a full push in that direction:
     * speed is the dash button's job, not the stick's travel. */
    /* A gamepad's stick, proportional, wins when it is pushed. */
    if (in_match() && g_pad_lx * g_pad_lx + g_pad_ly * g_pad_ly > 0.2f * 0.2f) {
        const int lx = 128 + (int)(fmaxf(-1, fminf(1, g_pad_lx)) * 127.0f);
        const int ly = 128 + (int)(fmaxf(-1, fminf(1, g_pad_ly)) * 127.0f);
        return (uint32_t)(lx & 0xFF) | ((uint32_t)(ly & 0xFF) << 8);
    }
    if (now_ms() < g_rp.next_until) return 0x80FFu;       /* the replay's double tap: stick right */
    const float d = sqrtf(g_stick_x * g_stick_x + g_stick_y * g_stick_y);
    if (d < STICK_DEAD || !in_match()) return 0x8080u;       /* menus take the stepped d-pad only */
    const int lx = 128 + (int)(g_stick_x / d * 127.0f), ly = 128 + (int)(g_stick_y / d * 127.0f);
    return (uint32_t)(lx & 0xFF) | ((uint32_t)(ly & 0xFF) << 8);
}

/* Optional <files>/config/env.txt: KEY=VALUE lines, set as environment variables
 * before the runtime starts -- the way to pass the PES6_* switches on a
 * device (PES6_INPUT for a scripted run, PES6_FPS_LOG, ...). Migra el viejo
 * <files>/env.txt. */
static void load_env(const char *dir) {
    char path[768], line[4096];
    pes6_config_move_old(dir, "env.txt", "env.txt");
    pes6_config_path(path, sizeof path, dir, "env.txt");
    FILE *f = fopen(path, "r");
    if (!f) {                                    /* first run: leave a template to edit (all lines off) */
        f = fopen(path, "w");
        if (f) {
            fputs("# PES6Recomp: one KEY=VALUE per line; remove the # to turn a line on.\n"
                  "#PES6_GL_TIMING=1\n#PES6_SIM60=1\n#PES6_CAM_ORIG=1\n#PES6_CAMERA=1.3\n#PES6_ML_LOG=1\n#PES6_ML_DUMP=1\n#PES6_KSERV_LOG=1\n", f);
            fclose(f);
        }
        return;
    }
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#') continue;
        *eq = 0;
        setenv(line, eq + 1, 1);
        fprintf(stderr, "env: %s\n", line);
    }
    fclose(f);
}

/* ---- on-screen controls --------------------------------------------------- */

/* The touch controls (ov_layout), drawn over the picture. Each control
 * is one quad; the fragment shader draws it from signed distances -- a dark
 * glass body, a light rim and the button's symbol -- so edges are smooth at
 * any size and nothing needs a texture. */
typedef struct { float x, y, u, v, r, g, b, shape, pressed, aspect; } ov_vert;
#ifdef PES6_USE_VK
static struct { int prog, tex; ov_vert v[6 * 1200]; int n; } OV;
#else
static struct { GLuint prog, vao, vbo, tex, img, canvas, pic; GLint size, tex_at; ov_vert v[6 * 1200]; int n; } OV;
#endif

enum { OV_TRIANGLE = 1, OV_CIRCLE, OV_CROSS, OV_SQUARE, OV_L, OV_R, OV_SELECT, OV_START, OV_STICK, OV_KNOB,
       OV_ARROW, OV_TEXT = 13, OV_FLOW, OV_WELL = 16, OV_CAMERA = 18 };   /* OV_ARROW: d-pad arrow; its last parameter is the
                                       * direction 0..3 (up, right, down, left). OV_TEXT: a glyph of the distance
                                       * field. OV_FLOW, OV_WELL: FLOW's button and stick (docs/37 §9) */

static const char *OV_FS =
    "#version 300 es\nprecision highp float;\n"
    "in vec2 uv; in vec3 col; in vec3 prm; out vec4 o; uniform sampler2D tex; uniform sampler2D img;\n"
    "float seg(vec2 p, vec2 a, vec2 b) { vec2 pa = p - a, ba = b - a;\n"
    "  return length(pa - ba * clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0)); }\n"
    "float box(vec2 p, vec2 h) { vec2 q = abs(p) - h; return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0); }\n"
    "float gface(int f, vec2 p) {   /* 1 triangle, 2 circle, 3 cross, 4 square */\n"
    "  if (f == 1) return min(seg(p, vec2(0.0, -0.50), vec2(-0.47, 0.33)), min(seg(p, vec2(-0.47, 0.33), vec2(0.47, 0.33)), seg(p, vec2(0.47, 0.33), vec2(0.0, -0.50))));\n"
    "  if (f == 2) return abs(length(p) - 0.44);\n"
    "  if (f == 3) return min(seg(p, vec2(-0.38, -0.38), vec2(0.38, 0.38)), seg(p, vec2(-0.38, 0.38), vec2(0.38, -0.38)));\n"
    "  return abs(box(p, vec2(0.38))); }\n"
    "float gletter(int r, vec2 p) {  /* 0 L, 1 R */\n"
    "  if (r == 0) return min(seg(p, vec2(-0.17, -0.40), vec2(-0.17, 0.40)), seg(p, vec2(-0.17, 0.40), vec2(0.23, 0.40)));\n"
    "  vec2 c = vec2(0.03, -0.20); float g = seg(p, vec2(-0.21, -0.40), vec2(-0.21, 0.40));\n"
    "  g = min(g, min(seg(p, vec2(-0.21, -0.40), vec2(c.x, -0.40)), seg(p, vec2(-0.21, 0.0), vec2(c.x, 0.0))));\n"
    "  if (p.x >= c.x) g = min(g, abs(length(p - c) - 0.20));\n"
    "  return min(g, seg(p, vec2(c.x, 0.0), vec2(0.24, 0.40))); }\n"
    "void main() {\n"
    "  int shape = int(prm.x + 0.5); float pressed = prm.y, asp = prm.z;\n"
    "  if (shape == 22) {           /* an RGBA picture (the ball preview): texels as they are, asp scales the alpha */\n"
    "    vec4 c = texture(img, uv); o = vec4(c.rgb, c.a * asp); return; }\n"
    "  if (shape == 17) {           /* a flat panel or bar: asp is its alpha, the quad is the shape */\n"
    "    o = vec4(col, clamp(asp, 0.0, 1.0)); return; }\n"
    "  if (shape == 13) {           /* a letter, with a soft edge of shadow to lift it off the pitch */\n"
    "    float d = texture(tex, uv).r, e = max(fwidth(d) * 0.7, 0.012);\n"
    "    float ink = smoothstep(0.5 - e, 0.5 + e, d), sh = smoothstep(0.26, 0.5, d) * 0.55;\n"
    "    o = vec4(mix(vec3(0.0), col, ink), max(ink, sh) * asp); return; }\n"
    "  if (shape == 14) {           /* FLOW's button: smoked glass, a chalk ring in the play's colour; asp: 1 2 4 8\n"
    "                                  the gestures, as notches (up down left right); * 16 a PSP symbol */\n"
    "    float r = length(uv), e = fwidth(r) * 1.1, in1 = 1.0 - smoothstep(1.0 - e, 1.0, r);\n"
    "    vec3 c = mix(vec3(0.030, 0.070, 0.072), vec3(0.105, 0.165, 0.160), clamp(0.5 - uv.y * 0.5, 0.0, 1.0));\n"
    "    c = mix(c, col * 0.72, pressed * (0.85 - r * 0.40));\n"
    "    vec3 rc = mix(col, vec3(1.0), 0.16 - uv.y * 0.16);\n"
    "    float ring = 1.0 - smoothstep(0.020, 0.020 + e, abs(r - 0.925));\n"
    "    float hair = 1.0 - smoothstep(0.004, 0.004 + e, abs(r - 0.815));\n"
    "    float al = mix(0.52, 0.86, pressed) * in1;\n"
    "    c = mix(c, vec3(1.0), hair * 0.13);\n"
    "    c = mix(c, rc, ring); al = max(al, ring * in1);\n"
    "    int m = int(asp + 0.5), sym = m / 16;\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "      if ((m >> i & 1) == 0) continue;\n"
    "      vec2 d = i == 0 ? vec2(0.0, -1.0) : i == 1 ? vec2(0.0, 1.0) : i == 2 ? vec2(-1.0, 0.0) : vec2(1.0, 0.0);\n"
    "      float n = 1.0 - smoothstep(0.024, 0.024 + e, seg(uv, d * 0.74, d * 0.875));\n"
    "      c = mix(c, rc, n); al = max(al, n * in1); }\n"
    "    if (sym > 0) {\n"
    "      float g2 = sym <= 4 ? gface(sym, uv / 0.66) * 0.66 : gletter(sym - 5, uv / 0.66) * 0.66;\n"
    "      float n = 1.0 - smoothstep(0.042, 0.042 + e, g2);\n"
    "      c = mix(c, rc, n); al = max(al, n * in1); }\n"
    "    o = vec4(c, al); return; }\n"
    "  if (shape == 16) {           /* FLOW's stick: the same chalk; the Dash zone in the play's colour, the 8\n"
    "                                  ways it reads, and with asp > 0 the Low-speed zone. pressed 0: idle */\n"
    "    float r = length(uv), e = fwidth(r) * 1.1, in1 = 1.0 - smoothstep(1.0 - e, 1.0, r);\n"
    "    float ang = atan(uv.y, uv.x), k = floor(ang / 0.7853982 + 0.5) * 0.7853982;\n"
    "    vec3 c = vec3(0.030, 0.070, 0.072); float al = mix(0.07, 0.26, pressed) * in1;\n"
    "    float band = smoothstep(0.80 - e, 0.80 + e, r) * in1;\n"
    "    c = mix(c, col, band * 0.7); al = max(al, band * mix(0.10, 0.34, pressed));\n"
    "    float ring = (1.0 - smoothstep(0.012, 0.012 + e, abs(r - 0.975))) * in1;\n"
    "    c = mix(c, col, ring); al = max(al, ring * mix(0.34, 0.95, pressed));\n"
    "    float dash = step(0.42, fract(ang * 36.0 / 6.2831853));\n"
    "    float lim = (1.0 - smoothstep(0.007, 0.007 + e, abs(r - 0.80))) * dash;\n"
    "    c = mix(c, vec3(1.0), lim); al = max(al, lim * mix(0.16, 0.62, pressed));\n"
    "    if (asp > 0.0) { float s = (1.0 - smoothstep(0.006, 0.006 + e, abs(r - asp))) * dash;\n"
    "      c = mix(c, vec3(1.0), s); al = max(al, s * mix(0.10, 0.44, pressed)); }\n"
    "    float n = 1.0 - smoothstep(0.012, 0.012 + e, seg(uv, vec2(cos(k), sin(k)) * 0.86, vec2(cos(k), sin(k)) * 0.955));\n"
    "    c = mix(c, vec3(1.0), n); al = max(al, n * mix(0.26, 0.85, pressed));\n"
    "    o = vec4(c, al); return; }\n"
    "  vec2 p = uv; float aa = fwidth(uv.y) * 1.3;\n"
    "  bool pill = shape == 7 || shape == 8 || shape == 18;\n"
    "  vec2 q = vec2(p.x * asp, p.y);\n"
    "  float body = pill ? box(q, vec2(asp - 1.0, 0.0)) - 1.0 : length(p) - 1.0;\n"
    "  float inside = 1.0 - smoothstep(-aa, aa, body);\n"
    "  float rim = 1.0 - smoothstep(0.0, aa * 1.5, abs(body + 0.075) - 0.03);\n"
    "  float g = 1e9, w = 0.07;\n"
    "  if (shape == 1) g = min(seg(p, vec2(0.0, -0.50), vec2(-0.47, 0.33)), min(seg(p, vec2(-0.47, 0.33), vec2(0.47, 0.33)), seg(p, vec2(0.47, 0.33), vec2(0.0, -0.50))));\n"
    "  else if (shape == 2) g = abs(length(p) - 0.44);\n"
    "  else if (shape == 3) g = min(seg(p, vec2(-0.38, -0.38), vec2(0.38, 0.38)), seg(p, vec2(-0.38, 0.38), vec2(0.38, -0.38)));\n"
    "  else if (shape == 4) g = abs(box(p, vec2(0.38)));\n"
    "  else if (shape == 5) { g = min(seg(p, vec2(-0.17, -0.40), vec2(-0.17, 0.40)), seg(p, vec2(-0.17, 0.40), vec2(0.23, 0.40))); w = 0.048; }\n"
    "  else if (shape == 6) {      /* R: stem, a round bowl, a straight leg -- thin, geometric strokes */\n"
    "    vec2 c = vec2(0.03, -0.20); float rb = 0.20;\n"
    "    g = seg(p, vec2(-0.21, -0.40), vec2(-0.21, 0.40));\n"
    "    g = min(g, min(seg(p, vec2(-0.21, -0.40), vec2(c.x, -0.40)), seg(p, vec2(-0.21, 0.0), vec2(c.x, 0.0))));\n"
    "    if (p.x >= c.x) g = min(g, abs(length(p - c) - rb));\n"
    "    g = min(g, seg(p, vec2(c.x, 0.0), vec2(0.24, 0.40))); w = 0.048; }\n"
    "  else if (shape == 7) { g = abs(box(q, vec2(0.55, 0.20))); w = 0.06; }\n"
    "  else if (shape == 8) { g = min(seg(q, vec2(-0.35, -0.40), vec2(0.45, 0.0)), min(seg(q, vec2(0.45, 0.0), vec2(-0.35, 0.40)), seg(q, vec2(-0.35, 0.40), vec2(-0.35, -0.40)))); w = 0.06; }\n"
    "  else if (shape == 18) { g = min(abs(box(q - vec2(0.0, 0.05), vec2(0.50, 0.30))), min(abs(length(q - vec2(0.0, 0.06)) - 0.15), seg(q, vec2(-0.16, -0.38), vec2(0.16, -0.38)))); w = 0.06; }\n"
    "  else if (shape == 12) {      /* L or R with a face button: code = face + 10 * (1 L, 2 R) */\n"
    "    int code = int(asp + 0.5);\n"
    "    g = min(gface(code % 10, (p - vec2(0.17, 0.14)) / 0.60) * 0.60, gletter(code / 10 - 1, (p - vec2(-0.40, -0.36)) / 0.46) * 0.46);\n"
    "    w = 0.055; }\n"
    "  else if (shape == 11) {      /* d-pad arrow, turned to its direction */\n"
    "    int dir = int(asp + 0.5); vec2 r = dir == 1 ? vec2(p.y, -p.x) : dir == 2 ? -p : dir == 3 ? vec2(-p.y, p.x) : p;\n"
    "    g = min(seg(r, vec2(0.0, -0.42), vec2(-0.40, 0.22)), min(seg(r, vec2(-0.40, 0.22), vec2(0.40, 0.22)), seg(r, vec2(0.40, 0.22), vec2(0.0, -0.42)))); }\n"
    "  vec3 rgb = mix(vec3(0.04, 0.05, 0.07), vec3(0.92), pressed * 0.55);\n"
    "  float a = mix(0.30, 0.50, pressed) * inside;\n"
    "  if (shape == 9) {            /* stick base: faint well, rim, dashed walk/run boundary */\n"
    "    a = mix(0.14, 0.22, pressed) * inside;\n"
    "    float dash = step(0.5, fract(atan(p.y, p.x) * 14.0 / 6.2831853));\n"
    "    float ring = (1.0 - smoothstep(0.0, aa * 1.5, abs(length(p) - prm.z) - 0.012)) * dash;\n"
    "    rgb = mix(rgb, col, ring); a = max(a, ring * 0.55);\n"
    "  } else if (shape == 10) {    /* knob: a lit dome */\n"
    "    float l = length(p - vec2(-0.25, -0.30));\n"
    "    rgb = mix(col, col * 0.45, smoothstep(0.0, 1.4, l));\n"
    "    a = mix(0.62, 0.85, pressed) * inside;\n"
    "  }\n"
    "  float rs = shape == 14 ? 0.95 : 0.55;\n"
    "  rgb = mix(rgb, shape == 14 ? col : vec3(1.0), rim * rs); a = max(a, rim * rs * inside);\n"
    "  float gm = (1.0 - smoothstep(w - aa, w + aa, g)) * inside;\n"
    "  rgb = mix(rgb, col, gm); a = max(a, gm * 0.95);\n"
    "  if (shape == 5 || shape == 6) a *= mix(asp, 1.0, pressed);\n"
    "  o = vec4(rgb, a);\n"
    "}\n";

#ifdef PES6_USE_VK
static void ov_init(void) { OV.prog = 1; }          /* ge_vk.c made the pipeline with the swapchain */
#else
static void ov_init(void) {
    static const char *vs =
        "#version 300 es\nlayout(location=0) in vec2 a_p; layout(location=1) in vec2 a_uv;\n"
        "layout(location=2) in vec3 a_col; layout(location=3) in vec3 a_prm;\n"
        "uniform vec2 size; out vec2 uv; out vec3 col; out vec3 prm;\n"
        "void main() { uv = a_uv; col = a_col; prm = a_prm;\n"
        "  gl_Position = vec4(a_p.x / size.x * 2.0 - 1.0, 1.0 - a_p.y / size.y * 2.0, 0.0, 1.0); }\n";
    GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(v, 1, &vs, NULL); glCompileShader(v);
    glShaderSource(f, 1, &OV_FS, NULL); glCompileShader(f);
    GLint ok = 0;
    glGetShaderiv(f, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[512]; glGetShaderInfoLog(f, sizeof log, NULL, log); LOGE("overlay shader: %s", log); }
    OV.prog = glCreateProgram();
    glAttachShader(OV.prog, v); glAttachShader(OV.prog, f); glLinkProgram(OV.prog);
    OV.size = glGetUniformLocation(OV.prog, "size");
    OV.tex_at = glGetUniformLocation(OV.prog, "tex");
    glUseProgram(OV.prog);
    glUniform1i(glGetUniformLocation(OV.prog, "img"), 1);     /* the picture, always unit 1 */
    glGenVertexArrays(1, &OV.vao);
    glBindVertexArray(OV.vao);
    glGenBuffers(1, &OV.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, OV.vbo);
    for (int i = 0; i < 4; i++) glEnableVertexAttribArray((GLuint)i);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(ov_vert), (void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(ov_vert), (void *)(2 * sizeof(float)));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(ov_vert), (void *)(4 * sizeof(float)));
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(ov_vert), (void *)(7 * sizeof(float)));
}

#endif

/* One control: centre, half-size in pixels, shape, pressed, colour. `extra`
 * is the pill's width/height ratio, or the stick's run radius. */
static void ov_quad(float cx, float cy, float hw, float hh, int shape, int pressed,
                    float r, float g, float b, float extra) {
    if (OV.n + 6 > (int)(sizeof OV.v / sizeof OV.v[0])) return;
    static const float C[6][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    for (int i = 0; i < 6; i++) {
        /* A margin around the unit shape, so its smooth edge is not cut. */
        const float m = 1.08f;
        ov_vert *o = &OV.v[OV.n++];
        o->x = cx + C[i][0] * hw * m; o->y = cy + C[i][1] * hh * m;
        o->u = C[i][0] * m; o->v = C[i][1] * m;
        o->r = r; o->g = g; o->b = b;
        o->shape = (float)shape; o->pressed = (float)pressed; o->aspect = extra;
    }
}

/* FLOW's lettering: Barlow Condensed as a distance field (tools/flow_font.py), sharp at any size. */
/* The lettering's field and, under it, one cell per pictogram (flow_icons.h): the text shape draws both. */
#define ICON_CELL 64
#define ICON_COLS (FLOW_FONT_W / ICON_CELL)
#define ICON_SPAN 1.15f                       /* a cell goes from -ICON_SPAN to ICON_SPAN */
#define UI_Y      (FLOW_FONT_H + ICON_CELL * ((FI_COUNT + ICON_COLS - 1) / ICON_COLS))
#define ATLAS_H   (UI_Y + UI_ATLAS_H)        /* FLOW's letters, its icons, the menu's letters */

static unsigned char *atlas_make(void) {
    unsigned char *a = (unsigned char *)calloc(FLOW_FONT_W, ATLAS_H);
    if (!a) return NULL;
    memcpy(a, FLOW_FONT_PX, (size_t)FLOW_FONT_W * FLOW_FONT_H);
    for (int i = 0; i < FI_COUNT; i++)
        for (int y = 0; y < ICON_CELL; y++)
            for (int x = 0; x < ICON_CELL; x++) {
                const float u = (((float)x + 0.5f) / ICON_CELL * 2 - 1) * ICON_SPAN;
                const float v = (((float)y + 0.5f) / ICON_CELL * 2 - 1) * ICON_SPAN;
                const float d = 0.5f - pes6_icon_dist(i, u, v) * 2.0f;       /* 0.5 at the ink's edge */
                a[(size_t)(FLOW_FONT_H + i / ICON_COLS * ICON_CELL + y) * FLOW_FONT_W + i % ICON_COLS * ICON_CELL + x] =
                    (unsigned char)(d <= 0 ? 0 : d >= 1 ? 255 : d * 255);
            }
    ui_atlas(a + (size_t)UI_Y * FLOW_FONT_W, FLOW_FONT_W);
    return a;
}

#ifdef PES6_USE_VK
static void font_init(void) {
    unsigned char *a = atlas_make();
    if (!a) return;
    pes6_vk_overlay_font(a, FLOW_FONT_W, ATLAS_H);
    free(a);
    OV.tex = 1;
}
#else
static void font_init(void) {
    unsigned char *a = atlas_make();
    if (!a) return;
    glGenTextures(1, &OV.tex);
    glBindTexture(GL_TEXTURE_2D, OV.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, FLOW_FONT_W, ATLAS_H, 0, GL_RED, GL_UNSIGNED_BYTE, a);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    free(a);
}

#endif

/* One pictogram centred on (cx, cy), its cell `half` pixels each way. */
static void ov_icon(float cx, float cy, float half, int icon, float alpha) {
    static const float X[6] = { 0, 1, 0, 1, 1, 0 }, Y[6] = { 0, 0, 1, 0, 1, 1 };
    if (icon < 0 || icon >= FI_COUNT || OV.n + 6 > (int)(sizeof OV.v / sizeof OV.v[0])) return;
    const float u0 = (float)(icon % ICON_COLS * ICON_CELL) / FLOW_FONT_W;
    const float v0 = (float)(FLOW_FONT_H + icon / ICON_COLS * ICON_CELL) / ATLAS_H;
    for (int k = 0; k < 6; k++) {
        ov_vert *o = &OV.v[OV.n++];
        o->x = cx + (X[k] * 2 - 1) * half; o->y = cy + (Y[k] * 2 - 1) * half;
        o->u = u0 + X[k] * (float)ICON_CELL / FLOW_FONT_W;
        o->v = v0 + Y[k] * (float)ICON_CELL / ATLAS_H;
        o->r = o->g = o->b = 0.97f;
        o->shape = (float)OV_TEXT; o->pressed = 0; o->aspect = alpha;
    }
}

/* A flat rectangle: a panel, a bar's track or its fill (shape 17 in OV_FS / ov.frag). */
static void ov_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    static const float X[6] = { 0, 1, 0, 1, 1, 0 }, Y[6] = { 0, 0, 1, 0, 1, 1 };
    if (OV.n + 6 > (int)(sizeof OV.v / sizeof OV.v[0])) return;
    for (int k = 0; k < 6; k++) {
        ov_vert *o = &OV.v[OV.n++];
        o->x = x + X[k] * w; o->y = y + Y[k] * h;
        o->u = 0; o->v = 0;
        o->r = r; o->g = g; o->b = b;
        o->shape = 17; o->pressed = 0; o->aspect = a;
    }
}

/* Upper-case text with FLOW's distance-field lettering (flow_font.h: A-Z 0-9 +), `cap` pixels
 * tall, from (x, y) as the top left. Returns the width. Anything else advances as a space. */
static float ov_text(float x, float y, float cap, const char *s, float r, float g, float b, float a) {
    static const float X[6] = { 0, 1, 0, 1, 1, 0 }, Y[6] = { 0, 0, 1, 0, 1, 1 };
    const float cell_h = cap * (60.0f / 30.833f);          /* the cell that holds that cap */
    const float cell_w = cell_h * (48.0f / 60.0f);
    float pen = x;
    for (; *s; s++) {
        char c = *s;
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        const char *p = c == ' ' ? NULL : strchr(FLOW_FONT_CHARS, c);
        if (!p) { pen += cap * 0.34f; continue; }
        const int i = (int)(p - FLOW_FONT_CHARS);
        if (OV.n + 6 <= (int)(sizeof OV.v / sizeof OV.v[0])) {
            const float cx = pen + cell_w * 0.5f, cy = y + cell_h * 0.5f;
            const float u0 = (float)(i % FLOW_FONT_COLS * FLOW_FONT_CELL_W) / FLOW_FONT_W;
            const float v0 = (float)(i / FLOW_FONT_COLS * FLOW_FONT_CELL_H) / ATLAS_H;   /* the icons sit below */
            for (int k = 0; k < 6; k++) {
                ov_vert *o = &OV.v[OV.n++];
                o->x = cx + (X[k] * 2 - 1) * cell_w * 0.5f; o->y = cy + (Y[k] * 2 - 1) * cell_h * 0.5f;
                o->u = u0 + X[k] * (float)FLOW_FONT_CELL_W / FLOW_FONT_W;
                o->v = v0 + Y[k] * (float)FLOW_FONT_CELL_H / ATLAS_H;
                o->r = r; o->g = g; o->b = b;
                o->shape = (float)OV_TEXT; o->pressed = 0; o->aspect = a;
            }
        }
        pen += FLOW_FONT_ADVANCE[i] * cap;
    }
    return pen - x;
}

/* The width ov_text would use, to centre a line. */
static float ov_text_width(const char *s, float cap) {
    float w = 0;
    for (; *s; s++) {
        char c = *s;
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        const char *p = c == ' ' ? NULL : strchr(FLOW_FONT_CHARS, c);
        w += p ? FLOW_FONT_ADVANCE[(int)(p - FLOW_FONT_CHARS)] * cap : cap * 0.34f;
    }
    return w;
}

/* One cell of the menu's atlas, `w` x `h` pixels of it from its corner, drawn at (x, y) k times as big. */
static void ov_ui_cell(int cell, float x, float y, float w, float h, float ox, float oy, float k,
                       float r, float g, float b, float a) {
    static const float X[6] = { 0, 1, 0, 1, 1, 0 }, Y[6] = { 0, 0, 1, 0, 1, 1 };
    if (OV.n + 6 > (int)(sizeof OV.v / sizeof OV.v[0])) return;
    const float u0 = ((float)(cell % UI_CELL_COLS * UI_CELL_W) + ox) / FLOW_FONT_W;
    const float v0 = ((float)(UI_Y + cell / UI_CELL_COLS * UI_CELL_H) + oy) / ATLAS_H;
    for (int c = 0; c < 6; c++) {
        ov_vert *o = &OV.v[OV.n++];
        o->x = x + X[c] * w * k; o->y = y + Y[c] * h * k;
        o->u = u0 + X[c] * w / FLOW_FONT_W; o->v = v0 + Y[c] * h / ATLAS_H;
        o->r = r; o->g = g; o->b = b;
        o->shape = (float)OV_TEXT; o->pressed = 0; o->aspect = a;
    }
}

/* The pre-game menu's lettering and buttons (ui_layout.h), `cap` pixels of capital height from
 * (x, y) as the top left. */
static float ov_ui_text(float x, float y, float cap, const char *s, float r, float g, float b, float a) {
    const float k = cap / UI_FONT_CAP;
    float pen = x;
    while (*s) {
        const unsigned cp = ui_next(&s);
        if (cp >= 1 && cp <= 8) {
            const float ik = 1.6f * cap / (2.2f * UI_ICON_R);
            const float cx = pen + 0.5f * UI_ICON_ADV * cap, cy = y + 0.5f * cap;
            for (int l = 0; l < 3; l++)
                ov_ui_cell(UI_GLYPH_COUNT + ui_icon_cell((int)cp, l), cx - 0.5f * UI_CELL_W * ik, cy - 0.5f * UI_CELL_H * ik,
                           UI_CELL_W, UI_CELL_H, 0, 0, ik,
                           l == 1 ? 0.941f : 0.0f, l == 1 ? 0.843f : 0.0f, l == 1 ? 0.196f : 0.0f, a);
            pen += UI_ICON_ADV * cap;
            continue;
        }
        const int i = ui_index(cp);
        const ui_glyph *q = &UI_GLYPHS[i];
        if (q->w) ov_ui_cell(i, pen + (float)q->ox * k, y + cap + (float)q->oy * k, q->w, q->h, 0, 0, k, r, g, b, a);
        pen += q->adv * k;
    }
    return pen - x;
}

static void ov_submit(void);

/* ---- the ball preview of the strip screen (docs/45) ---------------------- */
#define MAX_SIDE_OV 320
/* A picture over the game: the ball that gives its own map's name, turning on its own axis, as the
 * Ballserver of Kitserver PC draws it. The frames come from tools/balls/pes6_balls.py preview
 * (<texture>.pv). Only the GL engine draws pictures: the Vulkan one skips it. */

static void ov_image_quad(float x, float y, float w, float h, float a) {
    static const float X[6] = { 0, 1, 0, 1, 1, 0 }, Y[6] = { 0, 0, 1, 0, 1, 1 };
    if (OV.n + 6 > (int)(sizeof OV.v / sizeof OV.v[0])) return;
    for (int k = 0; k < 6; k++) {
        ov_vert *o = &OV.v[OV.n++];
        o->x = x + X[k] * w; o->y = y + Y[k] * h;
        o->u = X[k]; o->v = Y[k];
        o->r = o->g = o->b = 1.0f;
        o->shape = 22; o->pressed = 0; o->aspect = a;
    }
}

#ifndef PES6_USE_VK
static void ov_image_upload(const uint32_t *px, int w, int h) {
    if (!OV.img) {
        glGenTextures(1, &OV.img);
        glBindTexture(GL_TEXTURE_2D, OV.img);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, OV.img);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

static void ov_canvas_upload(const uint32_t *px, int w, int h) {
    const GLuint ball = OV.img;                  /* ov_image_upload fills OV.img: borrow it */
    OV.img = OV.canvas;
    ov_image_upload(px, w, h);
    OV.canvas = OV.img;
    OV.img = ball;
}
#else
static void ov_image_upload(const uint32_t *px, int w, int h) { (void)px; (void)w; (void)h; }
#endif

/* A quad with the u0..u1 slice of the picture (the two mini-kits share one). */
static void ov_slice_quad(float x, float y, float w, float h, float u0, float u1) {
    const int at = OV.n;
    ov_image_quad(x, y, w, h, 1.0f);
    for (int k = at; k < OV.n; k++) OV.v[k].u = u0 + OV.v[k].u * (u1 - u0);
}

/* The mini-kits of the strip screen (docs/45): Kitserver's polygons from the mod's PNG, at the screen's
 * resolution, over the game's own two (PSP screen: left x 44-88, right x 391-435, y 142-225). */
static void minikit_draw(void) {
    const char *env = getenv("PES6_MINIKITS");
    if ((env && *env == '0') || !pes6_menu_strip()) { pes6_ge_hide_2d(NULL, 0); return; }
    const float u = fminf((float)g_w / 480.0f, (float)g_h / 272.0f);      /* the picture is letterboxed */
    const float ox = ((float)g_w - 480.0f * u) * 0.5f, oy = ((float)g_h - 272.0f * u) * 0.5f;
    const int w = (int)(44.0f * u + 0.5f), h = (int)(83.0f * u + 0.5f);
    static uint32_t *px;
    static int cw, ch, keys[2] = { -2, -2 };
    if (w < 8 || h < 8) return;
    int changed = 0;
    if (w != cw || h != ch) {
        free(px);
        px = (uint32_t *)calloc((size_t)w * 2 * (size_t)h, 4);
        if (!px) { cw = ch = 0; return; }
        cw = w; ch = h; keys[0] = keys[1] = -2; changed = 1;
    }
    for (int side = 0; side < 2; side++) {
        const pes6_img *shirt, *shorts, *socks;
        int model, key = -1;
        if (!pes6_kits_minikit(side, &shirt, &shorts, &socks, &model, &key)) key = -1;
        if (key == keys[side]) continue;
        keys[side] = key;
        changed = 1;
        if (key >= 0) pes6_minikit_draw(px + side * w, 2 * w, w, h, model, shirt, shorts, socks);
        else for (int y = 0; y < h; y++) memset(px + y * 2 * w + side * w, 0, (size_t)w * 4);
    }
    {   /* the game's own two mini-kits (PSP x 44-88 / 391-435, y 142-225) go under ours: hide them
         * for good whenever the team has a kit in assets/kits.p6pak; keep the system one if it has none */
        static const float box[2][4] = { { 36.0f, 136.0f, 96.0f, 232.0f }, { 383.0f, 136.0f, 443.0f, 232.0f } };
        float r[2][4];
        int n = 0;
        for (int side = 0; side < 2; side++)
            if (keys[side] >= 0 || pes6_kits_has_kit(side)) memcpy(r[n++], box[side], sizeof r[0]);
        pes6_ge_hide_2d((const float (*)[4])r, n);
    }
    if (keys[0] < 0 && keys[1] < 0) return;
    if (!OV.prog) ov_init();
#ifdef PES6_USE_VK
    pes6_vk_overlay_canvas(px, 2 * w, h, changed);
#else
    if (changed || !OV.canvas) ov_canvas_upload(px, 2 * w, h);
    OV.pic = OV.canvas;
#endif
    OV.n = 0;
    if (keys[0] >= 0) ov_slice_quad(ox + 44.0f * u, oy + 142.0f * u, (float)w, (float)h, 0.0f, 0.5f);
    if (keys[1] >= 0) ov_slice_quad(ox + 391.0f * u, oy + 142.0f * u, (float)w, (float)h, 0.5f, 1.0f);
    ov_submit();
    OV.n = 0;
#ifndef PES6_USE_VK
    OV.pic = 0;
#endif
}


/* On the strip screen (scene 4 or 7, menu screen 31 / subscreen 0), the native P6M ball
 * turns below the kits. PES6_BALL_PREVIEW=1 shows it on any scene-4 screen; =0 hides it. */
static void ball_preview_draw(void) {
    const char *env = getenv("PES6_BALL_PREVIEW");
    if (env && *env == '0') return;
    if (!pes6_balls_name() || !pes6_ball3d_ready()) return;
    const int force = env && *env == '1';
    if (force ? pes6_scene() != PES6_SCENE_MENU : !pes6_menu_strip()) return;
    const float W = (float)g_w, H = (float)g_h, u = H / 272.0f;
    const float s = 0.0444f * H;                      /* half the ball: 96 px across at 1080 lines */
    const float cy = 0.5556f * H;                     /* centred between the title tab and the gauge arc */
    /* El balon, en 3D y girando en tiempo real: el modelo del mapa con la textura de su PNG. */
    static uint32_t *px;
    static int side;
    if (!px) {
        side = 256;                          /* el balon se rinde a 256 y el overlay lo escala */
        px = (uint32_t *)malloc((size_t)side * side * 4);
        if (!px) { side = 0; return; }
    }
    static uint64_t t0, last;
    const uint64_t now = now_ms();
    if (!t0) t0 = now;
    if (!OV.prog) ov_init();
    if (!OV.tex) font_init();
    if (now - last >= 33 || !last) {                 /* 30 veces por segundo basta para el giro */
        const float angle = (float)((now - t0) % 4000u) * (6.2831853f / 4000.0f);
        pes6_ball3d_render(angle, side, px);
#ifndef PES6_USE_VK
        ov_image_upload(px, side, side);
#endif
        last = now;
    }
#ifdef PES6_USE_VK
    pes6_vk_overlay_image(px, side, side);   /* it holds for one overlay draw only */
#endif
    OV.n = 0;
    ov_image_quad(W * 0.5f - s, cy - s, 2 * s, 2 * s, 1.0f);
    ov_submit();                             /* apart from the text: Vulkan binds one picture a draw */
}

/* One row: title, the choice, and a button at each end. */
static void selector_row(float y, int lit, const char *title, const char *name, float a) {
    const float W = (float)g_w, u = (float)g_h / 272.0f, x = W * 0.5f - 106.0f * u;
    const char *label = name ? name : L("From the game", "Del juego");
    if (lit) ov_rect(x, y, 212.0f * u, 23.0f * u, 0.980f, 0.902f, 0.157f, a);        /* the menu's gold */
    else {
        ov_rect(x, y, 212.0f * u, 23.0f * u, 0.075f, 0.068f, 0.047f, a);
        ov_rect(x, y, 212.0f * u, u, 0.745f, 0.588f, 0.078f, a);
        ov_rect(x, y + 22.0f * u, 212.0f * u, u, 0.745f, 0.588f, 0.078f, a);
    }
    const float ir = lit ? 0.0f : 0.930f, ig = lit ? 0.0f : 0.910f, ib = lit ? 0.0f : 0.840f;
    ov_ui_text(W * 0.5f - 98.0f * u, y + 7.0f * u, 9.0f * u, "\x07", 1, 1, 1, a);
    ov_ui_text(W * 0.5f + 86.0f * u, y + 7.0f * u, 9.0f * u, "\x08", 1, 1, 1, a);
    ov_ui_text((W - ui_width(title, 4.8f * u)) * 0.5f, y + 3.0f * u, 4.8f * u, title,
               lit ? 0.0f : 0.745f, lit ? 0.0f : 0.588f, lit ? 0.0f : 0.078f, a);
    float cap = 7.0f * u;
    const float wide = ui_width(label, cap);
    if (wide > 150.0f * u) cap *= 150.0f * u / wide;
    ov_ui_text((W - ui_width(label, cap)) * 0.5f, y + 12.0f * u, cap, label, ir, ig, ib, a);
}

/* The drawer; the choices are put in place from the menus. Entering and leaving the screen it
 * fades, keeping the height it had. */
static void selector_draw(void) {
    const uint32_t scene = pes6_scene();
    if (scene == PES6_SCENE_TITLE || scene == PES6_SCENE_MENU || scene == PES6_SCENE_ML) {
        pes6_balls_apply();
        pes6_stadiums_apply();
    }
    static uint64_t last;
    const uint64_t now = now_ms();
    const float ms = fminf((float)(now - last), 50.0f);
    last = now;
    const int here = selector_menu();
    g_sel.alpha = here ? fminf(1.0f, g_sel.alpha + ms / 250.0f) : fmaxf(0.0f, g_sel.alpha - ms / 250.0f);
    if (here) g_sel.t = g_sel.open ? fminf(1.0f, g_sel.t + ms / 180.0f) : fmaxf(0.0f, g_sel.t - ms / 180.0f);
    else g_sel.open = 0;
    if (g_sel.alpha <= 0.0f) { g_sel.t = 0; return; }
    const float W = (float)g_w, H = (float)g_h, u = H / 272.0f, a = g_sel.alpha;
    const float ease = g_sel.t * g_sel.t * (3.0f - 2.0f * g_sel.t);
    const float top = H - (SEL_PEEK + (selector_height() - SEL_PEEK) * ease) * u, left = W * 0.5f - SEL_W * 0.5f * u;
    if (!OV.prog) ov_init();
    if (!OV.tex) font_init();
    OV.n = 0;
    /* black, its top corners rounded in steps */
    const float r = 8.0f * u;
    for (int i = 0; i < 8; i++) {
        const float k = 1.0f - ((float)i + 0.5f) / 8.0f, in = r * (1.0f - sqrtf(1.0f - k * k));
        ov_rect(left + in, top + (float)i * u, SEL_W * u - 2 * in, u, 0, 0, 0, a);
    }
    ov_rect(left, top + r, SEL_W * u, H - top - r, 0, 0, 0, a);
    /* the handle: a long line with round ends */
    ov_rect(W * 0.5f - 28.0f * u, top + 4.0f * u, 56.0f * u, 3.0f * u, 0.941f, 0.843f, 0.196f, a);
    ov_rect(W * 0.5f - 29.0f * u, top + 4.7f * u, u, 1.6f * u, 0.941f, 0.843f, 0.196f, a);
    ov_rect(W * 0.5f + 28.0f * u, top + 4.7f * u, u, 1.6f * u, 0.941f, 0.843f, 0.196f, a);
    if (g_sel.t > 0.0f) {
        int rows[SEL_KINDS];
        const int n = selector_rows(rows);
        for (int i = 0; i < n; i++) {
            const int k = rows[i];
            const char *title = k == SEL_BALL ? L("Ball", "Balón") : k == SEL_STADIUM ? L("Stadium", "Estadio")
                              : k == SEL_HOME ? L("Home kit", "Uniforme local")
                              : k == SEL_AWAY ? L("Away kit", "Uniforme visitante")
                              : k == SEL_HOME_GK ? L("Home keeper", "Portero local")
                              : k == SEL_INNER ? "Inner"
                                               : L("Away keeper", "Portero visitante");
            const char *name = k == SEL_BALL ? pes6_balls_name() : k == SEL_STADIUM ? pes6_stadiums_name()
                             : k == SEL_INNER ? (pes6_inner_get(pes6_edit_player()) ? L("On", "Puesto")
                                                                                  : L("Off", "Sin inner"))
                             : pes6_kits_extra_name((k - SEL_HOME) & 1, k >= SEL_HOME_GK);
            selector_row(top + (14.0f + 25.0f * (float)i) * u, g_sel.row == i, title, name, a);
        }
    }
    ov_submit();
    OV.n = 0;
}

/* A gamepad in use hides the touch controls: one is plugged in (or was just used) and the
 * screen has not been touched since its last button. A touch brings them back. */
static int pad_in_use(void) {
    return (g_pad_name[0] && g_last_pad_ms >= g_last_touch_ms) || (g_pad_seen && g_last_pad_ms > g_last_touch_ms);
}

/* The PRO buttons, lit as pro_buttons() says; in PRO, square and triangle carry a faint L above
 * and R below (the flicks), lit while one is held. */
/* FLOW's controls (docs/37 §9). The colour eases towards the play's, and a label that changes
 * cross-fades: nothing jumps under the thumb. */
#define FLOW_FADE_MS 170.0f
static float g_flow_col[3] = { 1, 1, 1 };

static void ov_flow(uint32_t lit) {
    static const char *was[FLOW_SLOTS], *now_label[FLOW_SLOTS];
    static uint64_t changed[FLOW_SLOTS];
    const pes6_flow_context ctx = g_ed.on ? FLOW_OFF : g_flow_ctx;
    const uint64_t now = now_ms();
    float want[3];
    pes6_flow_colour(ctx, want);
    for (int k = 0; k < 3; k++) g_flow_col[k] += (want[k] - g_flow_col[k]) * 0.16f;
    static const int SYM[FLOW_SLOTS] = { 4, 3, 2, 1, 5, 6 };
    for (int i = 0; i < FLOW_SLOTS; i++) {
        const pro_button *p = &PRO_BTN[i];
        const pes6_flow_control *c = pes6_flow_control_at(ctx, i);
        float x, y;
        ctl_pos(i, &x, &y);
        const float r = pro_r(i);
        if (c->label != now_label[i]) { was[i] = now_label[i]; now_label[i] = c->label; changed[i] = now; }
        const float t = fminf(1.0f, (float)(now - changed[i]) / FLOW_FADE_MS);
        int mask = 0;
        for (int g = FLOW_UP; g < FLOW_GESTURES; g++) mask |= c->act[g] ? 1 << (g - FLOW_UP) : 0;
        if (!c->label) mask += 16 * SYM[i];
        ov_quad(x, y, r, r, OV_FLOW, (lit & p->mask) == p->mask, g_flow_col[0], g_flow_col[1], g_flow_col[2], (float)mask);
        if (t < 1.0f) ov_icon(x, y, r * 0.70f, pes6_flow_icon(was[i]), 1.0f - t);
        ov_icon(x, y, r * 0.70f, pes6_flow_icon(c->label), t);
    }
    if (flow_dash()) {
        float x, y;
        ctl_pos(C_DASH, &x, &y);
        const float r = pro_r(C_DASH);
        ov_quad(x, y, r, r, OV_FLOW, (lit & LIT_DASH) != 0, g_flow_col[0], g_flow_col[1], g_flow_col[2], 0);
        ov_icon(x, y, r * 0.70f, FI_RUN, 1.0f);
    }
}

static void ov_pro(uint32_t lit) {
    if (flow_mode()) { ov_flow(lit); return; }
    for (int i = 0; i < C_DPAD; i++) {
        if (!pro_used(i)) continue;
        const pro_button *p = &PRO_BTN[i];
        float x, y;
        ctl_pos(i, &x, &y);
        const float r = pro_r(i);
        const uint32_t face = p->mask & 0xF000u;
        const float *c = face == 0x8000u ? (const float[3]){ 0.95f, 0.56f, 0.86f } :
                         face == 0x4000u ? (const float[3]){ 0.48f, 0.66f, 1.00f } :
                         face == 0x2000u ? (const float[3]){ 0.98f, 0.40f, 0.40f } :
                         face == 0x1000u ? (const float[3]){ 0.30f, 0.86f, 0.66f } : (const float[3]){ 1, 1, 1 };
        const int on = (lit & p->mask) == p->mask;
        if (p->shape == OV_COMBO) {
            const int code = (face == 0x8000u ? 4 : 1) + 10 * ((p->mask & 0x0100u) ? 1 : 2);
            ov_quad(x, y, r, r, OV_COMBO, on, c[0], c[1], c[2], (float)code);
        } else {
            ov_quad(x, y, r, r, p->shape, on, c[0], c[1], c[2], 1);
        }
        if (p->flick && pro_flicks()) {
            const float h = r * 0.30f;
            ov_quad(x, y - r - h * 1.2f, h, h, OV_L, (lit & (face | 0x0100u)) == (face | 0x0100u), 1, 1, 1, 0.45f);
            ov_quad(x, y + r + h * 1.2f, h, h, OV_R, (lit & (face | 0x0200u)) == (face | 0x0200u), 1, 1, 1, 0.45f);
        }
    }
}

static void ov_layout(uint32_t lit, int chosen);
static void ov_submit(void);

static void ov_draw(void) {
    if (pad_off()) return;                            /* Controles: "Sin mando", for a controller */
    if (!OV.prog) ov_init();
    if (flow_mode() && !OV.tex) font_init();
    if (pad_in_use()) return;
    const uint32_t held = g_touch_buttons;
    const float H = (float)g_h;
    OV.n = 0;

    /* stick: only while a finger holds it -- the well with its walk/run
     * boundary, then the knob under the thumb */
    const float sx = g_stick_ox, sy = g_stick_oy, sr = STICK_R * H;
    const int moving = g_stick_x != 0 || g_stick_y != 0;
    const int running = in_match() && (pro_mode() ? g_sprinting || (atomic_load_explicit(&g_pro_lit, memory_order_relaxed) & LIT_DASH) : pes6_settings_current.rim_run &&
                        sqrtf(g_stick_x * g_stick_x + g_stick_y * g_stick_y) >= STICK_RUN);
    if (flow_mode()) {                   /* the well in the same chalk as the buttons, faint until touched */
        const float ix = mirror_x(0.20f) * (float)g_w, iy = 0.62f * H;
        const float wx = g_stick_id >= 0 ? sx : ix, wy = g_stick_id >= 0 ? sy : iy;
        if (in_match() && !g_ed.on) {
            ov_quad(wx, wy, sr, sr, OV_WELL, g_stick_id >= 0, g_flow_col[0], g_flow_col[1], g_flow_col[2],
                    g_flow_ctx == FLOW_BALL ? FLOW_SLOW : 0.0f);
            if (g_stick_id >= 0)
                ov_quad(sx + g_stick_x * sr, sy + g_stick_y * sr, sr * 0.40f, sr * 0.40f, OV_FLOW, running,
                        g_flow_col[0], g_flow_col[1], g_flow_col[2], 0);
        }
    } else if (!dpad_mode() && g_stick_id < 0 && in_match() && !g_ed.on) {
        /* idle: the stick's well and knob faintly where the thumb is expected, so the control is always visible */
        const float ix = mirror_x(0.20f) * (float)g_w, iy = 0.62f * H;
        ov_quad(ix, iy, sr, sr, OV_STICK, 0, 1.0f, 1.0f, 1.0f, 2.0f);
        ov_quad(ix, iy, sr * 0.36f, sr * 0.36f, OV_KNOB, 0, 0.88f, 0.90f, 0.94f, 1);
    } else if (!dpad_mode() && g_stick_id >= 0) {
        /* the dashed walk/run ring only when the rim runs (radius > 1 hides it) */
        ov_quad(sx, sy, sr, sr, OV_STICK, moving, 1.0f, 1.0f, 1.0f,
                !edge_sprint() ? 2.0f : pro_mode() ? SPRINT_ON : STICK_RUN);
        if (running) ov_quad(sx + g_stick_x * sr, sy + g_stick_y * sr, sr * 0.36f, sr * 0.36f, OV_KNOB, 1, 1.0f, 0.62f, 0.20f, 1);
        else         ov_quad(sx + g_stick_x * sr, sy + g_stick_y * sr, sr * 0.36f, sr * 0.36f, OV_KNOB, moving, 0.88f, 0.90f, 0.94f, 1);
    }

    /* on the GE thread: what the game's thread decided last, never pro_buttons() itself */
    const uint32_t lit = pro_mode() ? atomic_load_explicit(&g_pro_lit, memory_order_relaxed) : 0;
    ov_layout(lit | held, -1);
    {   /* la camara de la captura, junto a START */
        float x, y;
        capture_pos(&x, &y);
        ov_quad(x, y, 0.06f * H, 0.026f * H, OV_CAMERA, g_capture_finger >= 0, 0.9f, 0.9f, 0.9f, 6.0f / 2.6f);
    }
    ov_submit();
}

/* Every control of the scheme where its layout puts it: the buttons (PRO's, or CLASSIC's diamond,
 * L and R -- R small and faint in the corner when the stick's rim sprints), the d-pad, SELECT and
 * START; `lit` as pressed, and the control `chosen` (the editor's) lit as well. */
static void ov_layout(uint32_t lit, int chosen) {
    const float u = (float)g_h * 0.01f;
    uint32_t show = lit;
    if (chosen >= 0 && chosen < C_DPAD) show |= PRO_BTN[chosen].mask;
    if (chosen == C_DASH) show |= LIT_DASH;
    if (pro_mode()) {
        ov_pro(show);
    } else {
        for (int i = 0; i < 6; i++) {
            float x, y;
            ctl_pos(i, &x, &y);
            const uint32_t m = PRO_BTN[i].mask;
            const float r = pro_r(i);
            const float *c = m == 0x8000u ? (const float[3]){ 0.95f, 0.56f, 0.86f } :
                             m == 0x4000u ? (const float[3]){ 0.48f, 0.66f, 1.00f } :
                             m == 0x2000u ? (const float[3]){ 0.98f, 0.40f, 0.40f } :
                             m == 0x1000u ? (const float[3]){ 0.30f, 0.86f, 0.66f } : (const float[3]){ 1, 1, 1 };
            ov_quad(x, y, r, r, PRO_BTN[i].shape, (show & m) != 0, c[0], c[1], c[2], 1.0f);
        }
    }
    if (has_dpad()) {
        float cx, cy;
        ctl_pos(C_DPAD, &cx, &cy);
        const float a = pdpad_arm(), r = (dpad_mode() ? 6.6f : 5.6f) * u * ctl_size(C_DPAD);
        const int all = chosen == C_DPAD;
        ov_quad(cx, cy - a, r, r, OV_ARROW, all || (lit & 0x0010), 0.92f, 0.92f, 0.92f, 0);
        ov_quad(cx + a, cy, r, r, OV_ARROW, all || (lit & 0x0020), 0.92f, 0.92f, 0.92f, 1);
        ov_quad(cx, cy + a, r, r, OV_ARROW, all || (lit & 0x0040), 0.92f, 0.92f, 0.92f, 2);
        ov_quad(cx - a, cy, r, r, OV_ARROW, all || (lit & 0x0080), 0.92f, 0.92f, 0.92f, 3);
    }
    for (int c = C_SELECT; c <= C_START; c++) {
        float x, y;
        ctl_pos(c, &x, &y);
        const float k = ctl_size(c);
        const uint32_t m = c == C_SELECT ? 0x0001u : 0x0008u;
        ov_quad(x, y, 6.0f * u * k, 2.6f * u * k, c == C_SELECT ? OV_SELECT : OV_START, chosen == c || (lit & m),
                0.9f, 0.9f, 0.9f, 6.0f / 2.6f);
    }
}

/* The quads gathered in OV, drawn over whatever is on the screen. */
#ifdef PES6_USE_VK
static void ov_submit(void) { pes6_vk_overlay(OV.v, OV.n, g_w, g_h); }
#else
static void ov_submit(void) {
    const float W = (float)g_w, H = (float)g_h;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, g_w, g_h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(OV.prog);
    glUniform2f(OV.size, W, H);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, OV.tex);
    glUniform1i(OV.tex_at, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, OV.pic ? OV.pic : OV.img);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(OV.vao);
    glBindBuffer(GL_ARRAY_BUFFER, OV.vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)OV.n * sizeof(ov_vert)), OV.v, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, OV.n);
}
#endif

/* ---- lifecycle, video ----------------------------------------------------- */

/* Leaving the app freezes the game; coming back resumes it. The EGL context
 * (and with it every texture and framebuffer) is kept; only the window
 * surface goes away and is made again. The actual waiting happens in
 * on_vblank(), on the scheduler's stack, so the guest is stopped at a clean
 * point. */
/* The surface's size, read again on every event pump: a window may first come
 * 1x1, or portrait, and be resized once the activity turns landscape. */
#ifdef PES6_USE_VK
static void surface_size(void) {
    if (!g_surf || !g_app->window) return;
    const int w = ANativeWindow_getWidth(g_app->window), h = ANativeWindow_getHeight(g_app->window);
    if (w != g_w || h != g_h)
        fprintf(stderr, "[window] %dx%d -> %dx%d\n", g_w, g_h, w, h);
    g_w = w;
    g_h = h;
}

static void surface_create(void) {
    if (g_surf || !g_app->window) return;
    g_surf = 1;
    /* The match is drawn at 60: say so, so a 90/120 Hz panel runs at 60 or a multiple of it and
     * every picture is shown the same number of refreshes (API 30; env.txt PES6_REFRESH=0 skips) */
    const char *rf = getenv("PES6_REFRESH");
    if (!rf || *rf != '0') {
        typedef int32_t (*set_fr_t)(ANativeWindow *, float, int8_t);
        set_fr_t set_fr = (set_fr_t)dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate");
        if (set_fr) set_fr(g_app->window, 60.0f, 1 /* FIXED_SOURCE */);
    }
    pes6_vk_set_window(g_app->window);
    surface_size();
}
#else
static void surface_size(void) {
    if (g_surf == EGL_NO_SURFACE) return;
    EGLint w = 0, h = 0;
    eglQuerySurface(g_dpy, g_surf, EGL_WIDTH, &w);
    eglQuerySurface(g_dpy, g_surf, EGL_HEIGHT, &h);
    g_w = w; g_h = h;
}

static void surface_create(void) {
    if (g_surf != EGL_NO_SURFACE || !g_app->window) return;
    g_surf = eglCreateWindowSurface(g_dpy, g_cfg, g_app->window, NULL);
    eglMakeCurrent(g_dpy, g_surf, g_surf, g_ctx);
    eglSwapInterval(g_dpy, 0);               /* pacing is the scheduler's job */
    surface_size();
}
#endif

static int g_immersive = 1;          /* the system bars are to be hidden (again): Device.immersive */
static int g_bars_req;               /* ...asked of the JNI thread once the game runs (wifi_thread) */
static int g_jni_thread;             /* wifi_thread is up */
static void immersive(void);

/* The context and the surface belong to the GE thread once it runs (docs/32 §11). */
#ifdef PES6_USE_VK
static void surface_destroy(void) {
    pes6_vk_set_window(NULL);
    g_surf = 0;
}

static void take_gl(void) {}
#else
static void surface_destroy(void) {
    eglMakeCurrent(g_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(g_dpy, g_surf);
    g_surf = EGL_NO_SURFACE;
}

static void take_gl(void) {
    if (g_surf != EGL_NO_SURFACE) eglMakeCurrent(g_dpy, g_surf, g_surf, g_ctx);
}
#endif

static void on_cmd(struct android_app *app, int32_t cmd) {
    (void)app;
    switch (cmd) {
    case APP_CMD_PAUSE:
        g_paused = 1;
        break;
    case APP_CMD_RESUME:
        g_paused = 0;
        g_immersive = 1;
        break;
    case APP_CMD_GAINED_FOCUS:
        g_immersive = 1;
        break;
    case APP_CMD_TERM_WINDOW:
#ifdef PES6_USE_VK
        if (g_surf) pes6_ge_call(surface_destroy);      /* no EGL display in this build: the old test never held */
#else
        if (g_dpy != EGL_NO_DISPLAY && g_surf != EGL_NO_SURFACE) pes6_ge_call(surface_destroy);
#endif
        break;
    case APP_CMD_INIT_WINDOW:
        if (g_ctx != EGL_NO_CONTEXT) pes6_ge_call(surface_create);
        g_immersive = 1;
        break;
    /* The window can change shape without being destroyed (leaving the ISO picker, returning
     * from portrait, split screen): the canvas and the swapchain must follow it. Vulkan remakes
     * its swapchain on the next present when the window no longer matches (ge_vk.c). */
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_CONFIG_CHANGED:
    case APP_CMD_CONTENT_RECT_CHANGED:
        surface_size();
        break;
    case APP_CMD_DESTROY:
        LOGI("activity destroyed after %llu vblanks, exiting", (unsigned long long)g_frames);
        fflush(stderr);
        _exit(0);
    default:
        break;
    }
}

static void pump_events(int wait_ms) {
    int events;
    struct android_poll_source *src;
    while (ALooper_pollOnce(wait_ms, NULL, &events, (void **)&src) >= 0) {
        if (src) src->process(g_app, src);
        wait_ms = 0;
    }
    /* Java only from a thread's own stack: in the menu this one, once the game runs (its
     * threads on stacks of their own, where pump_events also runs) the JNI thread. */
    if (g_immersive) {
        g_immersive = 0;
        if (!g_jni_thread) immersive();
        else { pthread_mutex_lock(&g_wifi_mu); g_bars_req = 1; pthread_cond_signal(&g_wifi_cv); pthread_mutex_unlock(&g_wifi_mu); }
    }
    surface_size();
}

#ifdef PES6_USE_VK
static int egl_init(void) {
    g_ctx = 1;
    surface_create();
    if (!g_surf) return -1;
    LOGI("window %dx%d (Vulkan)", g_w, g_h);
    return 0;
}
#else
static int egl_init(void) {
    const EGLint cfg_attr[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
    const EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    EGLint n = 0;
    g_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(g_dpy, NULL, NULL) || !eglChooseConfig(g_dpy, cfg_attr, &g_cfg, 1, &n) || n < 1) return -1;
    g_ctx = eglCreateContext(g_dpy, g_cfg, EGL_NO_CONTEXT, ctx_attr);
    if (g_ctx == EGL_NO_CONTEXT) return -1;
    surface_create();
    if (g_surf == EGL_NO_SURFACE) return -1;
    const int w = g_w, h = g_h;
    const char *gpu = (const char *)glGetString(GL_RENDERER);
    LOGI("EGL %dx%d, %s", w, h, gpu);
    pes6_settings_gpu_cap = pes6_gpu_scale_cap(gpu);       /* what Auto resolution may use (docs/32 §9) */
    fprintf(stderr, "gpu: %s -> automatic resolution up to x%d\n", gpu ? gpu : "?", pes6_settings_gpu_cap);
    return 0;
}
#endif

/* Once per guest vblank, on the scheduler's stack: events, picture, swap. */
/* One picture on its way to the screen: on the GE thread, behind the lists of its frame. */
static atomic_int g_shows;
static atomic_int g_ge_core = -1;    /* núcleo del hilo del GE en su última imagen ([waits]) */

static int this_core(void) {
    unsigned cpu = 0;
    return syscall(__NR_getcpu, &cpu, NULL, NULL) == 0 ? (int)cpu : -1;
}
static int core_mhz(int cpu) {
    char path[80];
    snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", cpu);
    FILE *f = cpu < 0 ? NULL : fopen(path, "r");
    long khz = 0;
    if (f) { if (fscanf(f, "%ld", &khz) != 1) khz = 0; fclose(f); }
    return (int)(khz / 1000);
}

/* The save list (savemenu.h): the copy the GE thread draws, written only when no picture is queued. */
static pes6_savemenu g_sm_draw;
static atomic_int g_sm_on;

static void save_menu_draw(void) {
    if (!OV.prog) ov_init();
    if (!OV.tex) font_init();
    OV.n = 0;
    const ml_dev_ui ui = { ov_rect, ov_ui_text, ui_width, g_w, g_h };
    pes6_savemenu_draw(&g_sm_draw, &ui);
    ov_submit();
    OV.n = 0;
}

static void drawer_draw(void) {
    const int open = pes6_md_is_open();
    if (!open && !pes6_md_hub()) return;
    if (!OV.prog) ov_init();
    if (!OV.tex) font_init();
    OV.n = 0;
    const ml_dev_ui ui = { ov_rect, ov_ui_text, ui_width, g_w, g_h };
    if (open) pes6_md_draw(&ui);
    else pes6_md_draw_handle(&ui);
    ov_submit();
    OV.n = 0;
}

static void rec_job(uint64_t fb_stride, uint64_t fmt) {
    pes6_ge_rec_frame((uint32_t)fb_stride, (uint32_t)(fb_stride >> 32), (int)fmt);
}
/* "Captura guardada", 2,5 s (hilo del GE). */
static void capture_notice(void) {
    static int done, failed, ok;
    static uint64_t until;
    const int d = pes6_ge_rec_done(), f = pes6_ge_rec_failed();
    if (d != done || f != failed) { ok = d != done; done = d; failed = f; until = now_ms() + 2500; }
    if (now_ms() >= until) return;
    if (!OV.prog) ov_init();
    if (!OV.tex) font_init();
    OV.n = 0;
    const char *msg = ok ? "CAPTURA GUARDADA" : "CAPTURA FALLIDA";
    const float cap = 0.035f * (float)g_h, w = ov_text_width(msg, cap), x = ((float)g_w - w) * 0.5f, y = 0.05f * (float)g_h;
    ov_rect(x - cap, y - cap * 0.6f, w + 2 * cap, cap * 2.6f, 0.04f, 0.05f, 0.07f, 0.75f);
    ov_text(x, y, cap, msg, 0.95f, 0.95f, 0.95f, 1.0f);
    ov_submit();
    OV.n = 0;
}

static void show_job(uint64_t fb_stride, uint64_t fmt_w_h) {
    const uint32_t fb = (uint32_t)fb_stride, stride = (uint32_t)(fb_stride >> 32);
    const int fmt = (int)(fmt_w_h & 0xFF), w = (int)((fmt_w_h >> 8) & 0xFFFFFF), h = (int)(fmt_w_h >> 32);
    if (!pes6_ge_gl_present(fb, w, h) && pes6_ge_read_rgba(g_pixels, fb, stride, fmt) == 0) {
        pes6_ge_gl_present_pixels(g_pixels, w, h);
    }
    if (atomic_load(&g_sm_on)) save_menu_draw();
    else if (pes6_md_is_open()) drawer_draw();
    else {
        if (!getenv("PES6_NO_OVERLAY")) ov_draw();
        minikit_draw();                      /* the mods' kits on the strip screen (docs/45) */
        ball_preview_draw();                 /* the ball of the mods, turning (docs/45) */
        selector_draw();                     /* balls and stadiums (docs/45) */
        drawer_draw();                       /* the Master League's tab (docs/50) */
    }
    capture_notice();
    atomic_store(&g_ge_core, this_core());
    eglSwapBuffers(g_dpy, g_surf);
    atomic_fetch_sub(&g_shows, 1);
}

/* ADPF (Android 13+, docs/32 §12): tell the system how long each game frame's work takes against
 * the time it has. Without it, a phone nobody touches drops its CPU clocks -- Android boosts them
 * only on touches -- and in a WIRELESS match the other phone's game slowed down while its player
 * was still (the user's report, 2/11: slow until both moved). Looked up at run time: the APK is
 * built for Android 8. */
typedef struct APerformanceHintManager APerformanceHintManager;
typedef struct APerformanceHintSession APerformanceHintSession;
static struct {
    APerformanceHintSession *session;
    int (*report)(APerformanceHintSession *, int64_t);
    int (*target)(APerformanceHintSession *, int64_t);
    int64_t target_ns;
    int tried;
} g_hint;
static _Atomic int32_t g_ge_tid;

static void note_ge_tid(void) { atomic_store(&g_ge_tid, (int32_t)gettid()); }

static void hint_open(void) {
    g_hint.tried = 1;
    void *lib = dlopen("libandroid.so", RTLD_NOW);
    APerformanceHintManager *(*get)(void) = lib ? (APerformanceHintManager * (*)(void)) dlsym(lib, "APerformanceHint_getManager") : NULL;
    APerformanceHintSession *(*create)(APerformanceHintManager *, const int32_t *, size_t, int64_t) =
        lib ? (APerformanceHintSession * (*)(APerformanceHintManager *, const int32_t *, size_t, int64_t))
                  dlsym(lib, "APerformanceHint_createSession") : NULL;
    g_hint.report = lib ? (int (*)(APerformanceHintSession *, int64_t))dlsym(lib, "APerformanceHint_reportActualWorkDuration") : NULL;
    g_hint.target = lib ? (int (*)(APerformanceHintSession *, int64_t))dlsym(lib, "APerformanceHint_updateTargetWorkDuration") : NULL;
    APerformanceHintManager *m = get ? get() : NULL;
    if (!m || !create || !g_hint.report) { fprintf(stderr, "[hint] no performance hints on this Android\n"); return; }
    if (pes6_ge_thread_on()) pes6_ge_call(note_ge_tid);
    int32_t tids[2] = { (int32_t)gettid(), atomic_load(&g_ge_tid) };
    g_hint.target_ns = 1000000000ll / 30;
    g_hint.session = create(m, tids, tids[1] ? 2 : 1, g_hint.target_ns);
    fprintf(stderr, "[hint] performance hint session %s (threads %d %d)\n", g_hint.session ? "on" : "refused", tids[0], tids[1]);
}

/* The process's resident memory, MB (the whole app: guest RAM is a reservation, the GPU side lives
 * in the driver). Next to the frame line, so a test says both "va bien" and "cuánta RAM". */
static double rss_mb(void) {
    FILE *f = fopen("/proc/self/statm", "r");
    if (!f) return 0.0;
    unsigned long size = 0, resident = 0;
    const int n = fscanf(f, "%lu %lu", &size, &resident);
    fclose(f);
    (void)size;
    return n == 2 ? (double)resident * 4096.0 / (1024.0 * 1024.0) : 0.0;
}

/* Once per game frame: how long it took, wall clock from the last one, against a frame at the
 * match's rate. The game thread's CPU time alone (the first try, 2/11) did not do it on the
 * second phone: the frame waits for the GE thread and the GPU too, and the system saw time to spare.
 * A frame on time reports the target; a late one more, and the system raises the clocks. */
static int g_spin;            /* the scheduler waits busy (psp_threadman_set_idle_spin) */
static int g_spin_auto;       /* this match fell behind with the hints alone: busy until it ends */
static void hint_frame(void) {
    static uint64_t seen, at;
    const uint64_t f = psp_display_flips();
    if (f == seen) return;
    seen = f;
    if (!g_hint.tried) hint_open();
    const uint64_t now = clock_ns(CLOCK_MONOTONIC);
    const int64_t want = 1000000000ll / (pes6_match_at_60 ? 60 : 30);
    int64_t took = at ? (int64_t)(now - at) : 0;
    at = now;
    if (took > 4 * want) took = 0;                /* a load or the menu's pause: not a frame's work */
    /* The busy wait (the "hint" the fork has always had): at 60 Hz on an Android without performance
     * hints the clocks fall when nobody touches the screen and the match loses frames at odd moments.
     * PES6_SPIN=0 turns it off, =1 on; without the variable it is on in a match at 60 Hz with no hint
     * session, and g_spin_auto adds it after three slow windows. */
    static int spin_env = -2;
    if (spin_env == -2) { const char *e = getenv("PES6_SPIN"); spin_env = e && *e ? atoi(e) : -1; }
    /* The busy wait between frames heats the phone more than it helps: it is only used when asked
     * explicitly (PES6_SPIN=1). The automatic "cores kept busy" of the 60 Hz matches and the three
     * slow windows are gone (the user: it must not heat so much). */
    const int spin = in_match() && spin_env == 1;
    if (spin != g_spin) {
        g_spin = spin;
        psp_threadman_set_idle_spin(spin);
        fprintf(stderr, "[hint] cores kept busy between frames: %s\n", spin ? "on" : "off");
    }
    if (!g_hint.session || took <= 0) return;
    if (want != g_hint.target_ns && g_hint.target) { g_hint.target(g_hint.session, want); g_hint.target_ns = want; }
    g_hint.report(g_hint.session, took);
}

/* What the other phone sees of this one, in its log (net.h): model, Android, hints, fps. */
static void net_status(double fps) {
    static char model[PROP_VALUE_MAX], sdk[PROP_VALUE_MAX];
    if (!model[0]) { __system_property_get("ro.product.model", model); __system_property_get("ro.build.version.sdk", sdk); }
    char line[48];
    snprintf(line, sizeof line, "%.16s sdk%s hint%c spin%c %dHz %.0ffps", model, sdk, g_hint.session ? '+' : '-',
             g_spin ? '+' : '-', pes6_match_at_60 ? 60 : 30, fps);
    pes6_net_set_status(line);
}

static void audio_watch(void);

static void on_vblank(void) {
    pump_events(0);
    {   /* A load holds the guest 40-60 ms (lineup, match start, the [load] bursts): a deeper audio
         * cushion for a few seconds there, so the ring does not run dry mid-block. */
        static uint32_t last_scene;
        const uint32_t sc = psp_read32(PES6_SCENE_STACK);
        if (sc != last_scene) {
            const uint32_t prev = last_scene;
            last_scene = sc;
            if (sc == 5 || sc == 8) pes6_audio_boost(5);
            /* Leaving a team/loading menu or a match: the old music/ambience tail on the ATRAC
             * channel must stop at once, not keep playing under the load or into the next track. */
            if (sc == 5 || sc == 8 || prev == 5 || prev == 8) pes6_audio_cut(5, 512);
        }
    }
    drawer_frame();
    static int hint = -1;                        /* env.txt PES6_HINT=0 turns the hints off */
    if (hint < 0) { const char *h = getenv("PES6_HINT"); hint = !(h && *h == '0'); }
    if (hint) hint_frame();
    audio_watch();
    if (g_paused || g_surf == EGL_NO_SURFACE) {
        /* In the background: stop the clock and the sound, and sit here until
         * the activity is in front again with a window to draw on. */
        psp_threadman_set_realtime(0);
        pes6_audio_set_sink(0);
        if (g_audio) AAudioStream_requestPause(g_audio);
        fprintf(stderr, "[android] paused\n");
        fflush(stderr);
        while (g_paused || g_surf == EGL_NO_SURFACE) pump_events(250);
        fprintf(stderr, "[android] resumed\n");
        fflush(stderr);
        if (g_audio && AAudioStream_requestStart(g_audio) != AAUDIO_OK) atomic_store(&g_audio_lost, 1);
        pes6_audio_set_sink(1);
        psp_threadman_set_realtime(1);
    }
    /* Present only when the game has shown a new buffer. On a tile-based
     * mobile GPU every switch away from the framebuffer being drawn makes
     * the driver store it and load it back; presenting at 60 Hz under a game
     * frame that takes several vblanks did that a dozen times per frame. */
    static uint64_t shown = ~0ull;
    const uint64_t flips = psp_display_flips();
    capture_combo();
    static uint32_t shown_touch;
    static float shown_sx, shown_sy;
    static int32_t shown_id = -1;
    static int slow_log = -1;
    if (slow_log < 0) slow_log = getenv("PES6_SLOW_LOG") != NULL;
    static unsigned slow_shown, slow_dropped;
    static uint64_t show_wall, show_cpu;         /* PES6_SLOW_LOG: spent presenting, since the last game frame */
    const int touched = g_touch_buttons != shown_touch || g_stick_x != shown_sx || g_stick_y != shown_sy ||
                        g_stick_id != shown_id;
    /* A new frame always goes; only the controls moving can wait for the GPU's next one. */
    if (flips != shown || ((touched || pes6_md_is_open()) && atomic_load(&g_shows) == 0)) {
        const uint64_t wall0 = slow_log ? clock_ns(CLOCK_MONOTONIC) : 0;
        const uint64_t cpu0 = slow_log ? clock_ns(CLOCK_THREAD_CPUTIME_ID) : 0;
        shown_sx = g_stick_x; shown_sy = g_stick_y; shown_id = g_stick_id;
        if (flips != shown)                       /* la captura va de un fotograma nuevo al siguiente */
            pes6_ge_post(rec_job, (uint64_t)psp_display_framebuffer() | (uint64_t)psp_display_stride() << 32,
                         (uint64_t)psp_display_format());
        shown = flips;
        shown_touch = g_touch_buttons;
        while (atomic_load(&g_shows) >= 2) usleep(200);      /* the GPU is two pictures behind */
        atomic_fetch_add(&g_shows, 1);
        pes6_ge_post(show_job, (uint64_t)psp_display_framebuffer() | (uint64_t)psp_display_stride() << 32,
                     (uint64_t)(psp_display_format() & 0xFF) | (uint64_t)(g_w & 0xFFFFFF) << 8 | (uint64_t)g_h << 32);
        if (slow_log) {
            show_wall += clock_ns(CLOCK_MONOTONIC) - wall0;
            show_cpu += clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu0;
        }
    }
    if (slow_log) {   /* where a late game frame went (docs/32 §11): the game, the GPU or the system */
        static uint64_t seen, at_wall, at_cpu;
        const uint64_t f = psp_display_flips();
        if (f != seen) {
            const uint64_t wall = clock_ns(CLOCK_MONOTONIC), cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
            const uint64_t all_wall = wall - at_wall, all_cpu = cpu - at_cpu;
            static uint64_t waited0, ge_cpu0;
            uint64_t ge_cpu, waited;
            pes6_ge_thread_stats(&ge_cpu, &waited);
            const double ge_wait = (double)(waited - waited0) / 1e6;
            static int slow_ms = -1;
            if (slow_ms < 0) { const char *v = getenv("PES6_SLOW_MS"); slow_ms = v && *v ? atoi(v) : 40; }
            if (at_wall && all_wall > (uint64_t)slow_ms * 1000000u) {
                /* Como maximo 12 lineas por ventana de 5 s: un log por cuadro en almacenamiento lento
                 * realimentaba los tirones (cada write del hilo del juego o del GE bloqueaba el cuadro). */
                if (slow_shown < 12) {
                    slow_shown++;
                    fprintf(stderr, "[slow] %.1f ms: game %.1f, waiting for the GE %.1f, present cpu %.1f, present blocked %.1f, other %.1f, GE thread busy %.1f (scene %u frame %u)\n",
                            all_wall / 1e6, (double)(all_cpu - show_cpu) / 1e6, ge_wait, show_cpu / 1e6, ((double)show_wall - (double)show_cpu) / 1e6,
                            ((double)all_wall - (double)all_cpu - ((double)show_wall - (double)show_cpu)) / 1e6 - ge_wait,
                            (double)(ge_cpu - ge_cpu0) / 1e6, psp_read32(PES6_SCENE_STACK), psp_read32(PES6_SCENE_FRAME));
                } else slow_dropped++;
            }
            /* A frame this late held the guest: keep a deeper audio cushion for a while, so the ring
             * does not run dry while it catches up (the crackle without a visible drop). */
            if (at_wall && all_wall > (uint64_t)slow_ms * 1000000u) pes6_audio_boost(2);
            seen = f; at_wall = wall; at_cpu = cpu; waited0 = waited;
            ge_cpu0 = ge_cpu;
            show_wall = show_cpu = 0;
        }
    }
    {   /* frame pacing: the longest wait between two game frames, and how many hitches (> 50 ms) */
        static uint64_t seen_flips;
        static struct timespec flip_at;
        const uint64_t f = psp_display_flips();
        if (f != seen_flips) {
            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (flip_at.tv_sec) {
                const int ms = (int)((now.tv_sec - flip_at.tv_sec) * 1000 + (now.tv_nsec - flip_at.tv_nsec) / 1000000);
                if (ms > g_worst_ms) g_worst_ms = ms;
                if (ms > 50) { g_hitches++; pes6_audio_boost(3); }
            }
            flip_at = now;
            seen_flips = f;
        }
    }
    if (++g_frames % 300 == 0) {             /* every ~5 s of game time */
        static uint64_t last_flips;
        static struct timespec last;
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        const double dt = (double)(now.tv_sec - last.tv_sec) + (double)(now.tv_nsec - last.tv_nsec) / 1e9;
        const uint64_t flips = psp_display_flips();
        static uint64_t ge_cpu0, ge_wait0;
        uint64_t ge_cpu, ge_wait;
        pes6_ge_thread_stats(&ge_cpu, &ge_wait);
        if (last.tv_sec) {
            const double fps = (double)(flips - last_flips) / dt;
            static int late;
            if (!in_match()) { g_spin_auto = 0; late = 0; }
            /* Three 5 s windows in a row below the target before pinning the cores: one hiccup (a load,
             * a goal) is not a reason to heat the device for the rest of the match. */
            else if (fps < (pes6_match_at_60 ? 57.0 : 28.5)) {
                if (!g_spin_auto && ++late >= 3) {
                    g_spin_auto = 1;
                    fprintf(stderr, "[hint] the match stayed at %.1f fps: cores kept busy until it ends\n", fps);
                }
            } else late = 0;
            net_status(fps);
            static uint64_t gpu0, screen0;
            uint64_t gpu_ns, screen_ns;
            pes6_ge_wait_stats(&gpu_ns, &screen_ns);
            if (in_match() && flips != last_flips) {
                const double n = (double)(flips - last_flips) * 1e6;
                const int core = this_core(), ge_core = atomic_load(&g_ge_core);
                fprintf(stderr, "[waits] ms/frame: gpu %.1f, screen %.1f; game thread cpu%d %d MHz, GE thread cpu%d %d MHz\n",
                        (double)(gpu_ns - gpu0) / n, (double)(screen_ns - screen0) / n,
                        core, core_mhz(core), ge_core, core_mhz(ge_core));
            }
            gpu0 = gpu_ns; screen0 = screen_ns;
        }
        pes6_prof_tick(in_match());
        if (last.tv_sec)
            fprintf(stderr, "[fps] %.1f  (scene %u frame %u) worst %d ms, %d over 50 ms; GE thread %.0f%%, game waits for it %.1f ms/frame; rss %.0f MB\n",
                    (double)(flips - last_flips) / dt, psp_read32(PES6_SCENE_STACK), psp_read32(PES6_SCENE_FRAME), g_worst_ms, g_hitches,
                    (double)(ge_cpu - ge_cpu0) / (dt * 1e7), flips != last_flips ? (double)(ge_wait - ge_wait0) / 1e6 / (double)(flips - last_flips) : 0.0,
                    rss_mb());
#ifdef PES6_USE_VK
        static uint64_t load0[4];
        uint64_t load[4];
        pes6_vk_load_stats(load);
        {   /* the vertex ring: a wrap waits the GPU; growing it only happens once */
            static unsigned w0, g0;
            unsigned w, g;
            pes6_ge_vb_stats(&w, &g);
            if (w != w0 || g != g0) {
                fprintf(stderr, "[vb] vertex ring: %u wraps, %u grows\n", w - w0, g - g0);
                w0 = w; g0 = g;
            }
        }
        pes6_ge_p6m_report(stderr);
        if (g_hitches && last.tv_sec)
            fprintf(stderr, "[load] %llu textures %.0f ms, %llu shaders %.0f ms\n",
                    (unsigned long long)(load[0] - load0[0]), (double)(load[1] - load0[1]) / 1000.0,
                    (unsigned long long)(load[2] - load0[2]), (double)(load[3] - load0[3]) / 1000.0);
        memcpy(load0, load, sizeof load0);
#endif
        static unsigned dry0;
        const unsigned dry = pes6_audio_underruns();
        if (dry != dry0) fprintf(stderr, "[audio] %u cuts (a channel ran dry)\n", dry - dry0);
        dry0 = dry;
        if (slow_dropped) { fprintf(stderr, "[slow] %u more omitted\n", slow_dropped); slow_dropped = 0; }
        slow_shown = 0;
        ge_cpu0 = ge_cpu; ge_wait0 = ge_wait;
        g_worst_ms = g_hitches = 0;
        last = now;
        last_flips = flips;
        fflush(stderr);                       /* una escritura cada 5 s, no una por linea/cuadro */
    }
}

/* ---- the save list -------------------------------------------------------- */

/* The game asked for a list of saves: it stays stopped here, its last picture on screen, until the
 * player loads, saves or goes back. Taps and the gamepad only; the touch controls are hidden. */
static int save_menu_run(int kind, const char *prefix, const char *file, const char (*names)[21], int n,
                         char pick[21]) {
    static pes6_savemenu m;
    pes6_savemenu_open(&m, kind, prefix, file, names, n);
    psp_threadman_set_realtime(0);
    pes6_audio_set_sink(0);
    if (g_audio) AAudioStream_requestPause(g_audio);
    uint32_t was = g_key_buttons | g_touch_buttons | pad_buttons(1);   /* held from the game: not a press */
    g_tap = g_back = 0;
    int state = SM_OPEN;
    while (state == SM_OPEN) {
        pump_events(16);
        if (g_paused || g_surf == EGL_NO_SURFACE) continue;
        const uint32_t now = g_key_buttons | pad_buttons(1) | (g_back ? 0x2000u : 0);
        const uint32_t pressed = now & ~was;
        was = now;
        g_back = 0;
        if (pressed) state = pes6_savemenu_input(&m, pressed);
        if (state == SM_OPEN && g_tap) state = pes6_savemenu_tap(&m, g_tap_x, g_tap_y, g_w, g_h);
        g_tap = 0;
        if (atomic_load(&g_shows) == 0) {
            g_sm_draw = m;
            atomic_store(&g_sm_on, 1);
            atomic_fetch_add(&g_shows, 1);
            pes6_ge_post(show_job, (uint64_t)psp_display_framebuffer() | (uint64_t)psp_display_stride() << 32,
                         (uint64_t)(psp_display_format() & 0xFF) | (uint64_t)(g_w & 0xFFFFFF) << 8 | (uint64_t)g_h << 32);
        }
    }
    /* the buttons that closed the list must not reach the game */
    while (g_key_buttons | g_touch_buttons | pad_buttons(1)) pump_events(16);
    while (atomic_load(&g_shows)) usleep(500);
    atomic_store(&g_sm_on, 0);
    g_tap = g_back = 0;
    if (g_audio && AAudioStream_requestStart(g_audio) != AAUDIO_OK) atomic_store(&g_audio_lost, 1);
    pes6_audio_set_sink(1);
    psp_threadman_set_realtime(1);
    if (state == SM_CHOSEN) {
        snprintf(pick, 21, "%s", m.chosen);
        return PSP_SAVEDATA_PICKED;
    }
    if (kind == SM_DELETE && m.deleted) return PSP_SAVEDATA_DONE;
    return kind == SM_LOAD && !m.rows ? PSP_SAVEDATA_EMPTY : PSP_SAVEDATA_CANCELLED;
}

/* ---- audio ---------------------------------------------------------------- */

static aaudio_data_callback_result_t on_audio(AAudioStream *s, void *user, void *data, int32_t frames) {
    (void)s; (void)user;
    pes6_audio_pull((int16_t *)data, frames);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

/* Android disconnects the stream when the output device changes. The stream can't be closed from
 * here, so on_vblank does it (audio_watch). */
static void on_audio_error(AAudioStream *s, void *user, aaudio_result_t error) {
    (void)s; (void)user;
    fprintf(stderr, "[audio] t=%.2f output lost: %s\n", pes6_audio_clock(), AAudio_convertResultToText(error));
    atomic_store(&g_audio_lost, 1);
}

static void audio_start(void) {
    AAudioStreamBuilder *b = NULL;
    AAudioStream *stream = NULL;
    atomic_store(&g_audio_lost, 0);
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) { atomic_store(&g_audio_lost, 1); return; }
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 2);
    AAudioStreamBuilder_setSampleRate(b, 44100);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setDataCallback(b, on_audio, NULL);
    AAudioStreamBuilder_setErrorCallback(b, on_audio_error, NULL);
    /* AAudio's mmap path (API 28+, PPSSPP's `AndroidAudioMMap`): the same buffer with less latency.
     * Resolved at run time: the APK is built for Android 8, where the call does not exist. */
    {
        int (*set_mmap)(AAudioStreamBuilder *, int32_t) =
            (int (*)(AAudioStreamBuilder *, int32_t))dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setMMapPolicy");
        const char *mm = getenv("PES6_AUDIO_MMAP");
        if (set_mmap && !(mm && *mm == '0')) {
            if (set_mmap(b, 1) == AAUDIO_OK) fprintf(stderr, "[audio] AAudio mmap: auto\n");   /* AAUDIO_MMAP_POLICY_AUTO */
        }
    }
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &stream);
    if (r == AAUDIO_OK) {
        /* More bursts in the output queue absorb a slow frame or a scheduling hiccup without an
         * AAudio underrun: low = 2 (~10 ms), normal = 4 (~20 ms), high = 8 (~40 ms). The ring in
         * audio.c is the deeper cushion; this one only protects the device callback itself. */
        const int32_t burst = AAudioStream_getFramesPerBurst(stream);
        const int32_t cap = AAudioStream_getBufferCapacityInFrames(stream);
        int mult = pes6_settings_current.latency == LATENCY_LOW ? 2
                 : pes6_settings_current.latency == LATENCY_HIGH ? 8 : 4;
        const char *bs = getenv("PES6_AUDIO_BURSTS");
        if (bs && *bs && atoi(bs) > 0) mult = atoi(bs);
        if (burst > 0) {
            int32_t want = burst * mult;
            if (cap > 0 && want > cap) want = cap;
            AAudioStream_setBufferSizeInFrames(stream, want);
        }
        pes6_audio_flush();
        r = AAudioStream_requestStart(stream);
        if (r == AAUDIO_OK) {
            g_audio = stream;
            pes6_audio_set_sink(1);
            fprintf(stderr, "[audio] t=%.2f started: burst %d, buffer %d (cap %d), xruns %d\n",
                    pes6_audio_clock(), burst, AAudioStream_getBufferSizeInFrames(stream), cap,
                    AAudioStream_getXRunCount(stream));
        } else {
            AAudioStream_close(stream);
        }
    }
    if (r != AAUDIO_OK) {
        fprintf(stderr, "[audio] no output: %s\n", AAudio_convertResultToText(r));
        atomic_store(&g_audio_lost, 1);
    }
    AAudioStreamBuilder_delete(b);
}

/* Once per vblank: replace a lost output. A failed attempt is repeated a second later. */
static void audio_watch(void) {
    static int wait, tick;
    static int32_t xruns_last = -1;
    /* not every device calls the error callback, above all for a paused stream */
    if (++tick % 60 == 0 && g_audio) {
        if (AAudioStream_getState(g_audio) == AAUDIO_STREAM_STATE_DISCONNECTED)
            atomic_store(&g_audio_lost, 1);
        else {
            const int32_t x = AAudioStream_getXRunCount(g_audio);
            if (xruns_last >= 0 && x > xruns_last)
                fprintf(stderr, "[audio] t=%.2f xruns +%d (total %d) scene %u frame %u\n",
                    pes6_audio_clock(), x - xruns_last, x,
                    psp_read32(PES6_SCENE_STACK), psp_read32(PES6_SCENE_FRAME));
            xruns_last = x;
        }
    }
    if (wait > 0) { wait--; return; }
    if (!atomic_load(&g_audio_lost)) return;
    pes6_audio_set_sink(0);
    if (g_audio) { AAudioStream_close(g_audio); g_audio = NULL; }
    audio_start();
    wait = 60;
}

/* ---- the game ------------------------------------------------------------- */

static int load_elf(const char *path, uint32_t *module_end) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char eh[52], ph[32];
    if (fread(eh, 1, sizeof eh, f) != sizeof eh || memcmp(eh, "\x7f" "ELF", 4)) { fclose(f); return -1; }
    const uint32_t phoff = eh[28] | (eh[29] << 8) | (eh[30] << 16) | ((uint32_t)eh[31] << 24);
    const uint32_t phentsize = eh[42] | (eh[43] << 8), phnum = eh[44] | (eh[45] << 8);
#define LE32(p) ((p)[0] | ((p)[1] << 8) | ((p)[2] << 16) | ((uint32_t)(p)[3] << 24))
    for (uint32_t i = 0; i < phnum; i++) {
        fseek(f, (long)(phoff + i * phentsize), SEEK_SET);
        if (fread(ph, 1, sizeof ph, f) != sizeof ph) break;
        if (LE32(ph) != 1) continue;                  /* PT_LOAD */
        const uint32_t off = LE32(ph + 4), vaddr = LE32(ph + 8), filesz = LE32(ph + 16), memsz = LE32(ph + 20);
        if (vaddr + memsz > *module_end) *module_end = vaddr + memsz;
        unsigned char *buf = (unsigned char *)malloc(filesz ? filesz : 1);
        fseek(f, (long)off, SEEK_SET);
        if (!buf || fread(buf, 1, filesz, f) != filesz || psp_mem_write_block(vaddr, buf, filesz) != 0) {
            free(buf); fclose(f); return -1;
        }
        free(buf);
    }
#undef LE32
    fclose(f);
    return 0;
}

static void rm_tree(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                char q[1400];
                snprintf(q, sizeof q, "%s/%s", path, e->d_name);
                rm_tree(q);
            }
            closedir(d);
        }
        rmdir(path);
    } else unlink(path);
}

static int has_mod_patch(const char *mods) {
    DIR *d = opendir(mods);
    if (!d) return 0;
    int found = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && !found) {
        if (e->d_name[0] == '.') continue;
        char q[1400];
        snprintf(q, sizeof q, "%s/%s/mod.json", mods, e->d_name);
        if (access(q, F_OK) == 0) found = 1;
        snprintf(q, sizeof q, "%s/%s/version.txt", mods, e->d_name);
        if (access(q, F_OK) == 0) found = 1;
    }
    closedir(d);
    return found;
}

/* Copia un archivo pequeno de la carpeta mods heredada a su nueva ubicacion si esta no existe. */
static void migrate_file(const char *from, const char *to) {
    if (access(from, R_OK) != 0 || access(to, F_OK) == 0) return;
    FILE *in = fopen(from, "rb"), *out = in ? fopen(to, "wb") : NULL;
    if (in && out) {
        char buf[256];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, out);
    }
    if (in) fclose(in);
    if (out) fclose(out);
}

/* Migra lo que aun tenia valor de la carpeta mods heredada antes de retirarla: ultimo balon,
 * ultimo estadio y la carpeta de modelos del visor (models/ en la raiz). */
static void migrate_legacy_mods(const char *root) {
    char a[900], b[900];
    snprintf(a, sizeof a, "%s/mods/balls/last.txt", root);
    snprintf(b, sizeof b, "%s/assets/balls/last.txt", root);
    migrate_file(a, b);
    snprintf(a, sizeof a, "%s/mods/stadiums/last.txt", root);
    snprintf(b, sizeof b, "%s/assets/stadiums/last.txt", root);
    migrate_file(a, b);
    snprintf(a, sizeof a, "%s/mods/models", root);
    snprintf(b, sizeof b, "%s/models", root);
    struct stat st;
    if (stat(a, &st) == 0 && S_ISDIR(st.st_mode) && access(b, F_OK) != 0)
        rename(a, b);
}

/* Game versions (docs/17). The APK may carry mods (tools/android_build.sh
 * bundle): assets/mods/index.txt lists "<path> <size> <sha1>" for every file
 * under assets/mods/; each is copied to <files>/mods/<path> unless already there
 * with that size and listed the same in the index of the last copy (kept as
 * <files>/mods/.index) -- so a phone gets them without adb, and a newer APK
 * updates what changed, even at the same size, and removes what it dropped. */
static void extract_mods(AAssetManager *am, const char *mods) {
    AAsset *ix = AAssetManager_open(am, "mods/index.txt", AASSET_MODE_BUFFER);
    const size_t len = ix ? (size_t)AAsset_getLength(ix) : 0;    /* no index: the APK has no mods */
    if (!ix || len == 0) {
        if (ix) AAsset_close(ix);
        /* La carpeta mods que generaban versiones anteriores ya no tiene funcion: se migra
         * el ultimo balon elegido y se borra si no contiene parches instalados por el usuario. */
        if (!has_mod_patch(mods)) {
            char root[800];
            snprintf(root, sizeof root, "%s", mods);
            char *sl = strrchr(root, '/');
            if (sl && !strcmp(sl, "/mods")) *sl = 0;
            migrate_legacy_mods(root);
            rm_tree(mods);
        }
        return;
    }
    char *list = malloc(len + 1);
    if (!list) { if (ix) AAsset_close(ix); return; }
    if (ix) { memcpy(list, AAsset_getBuffer(ix), len); AAsset_close(ix); }
    list[len] = 0;
    char last_path[1024], *last = NULL;
    snprintf(last_path, sizeof last_path, "%s/.index", mods);
    FILE *lf = fopen(last_path, "rb");
    if (lf) {
        fseek(lf, 0, SEEK_END);
        const long n = ftell(lf);
        fseek(lf, 0, SEEK_SET);
        last = n > 0 ? calloc(1, (size_t)n + 2) : NULL;
        if (last) { last[0] = '\n'; if (fread(last + 1, 1, (size_t)n, lf) != (size_t)n) last[1] = 0; }
        fclose(lf);
    }
    char *fresh = strdup(list);
    int copied = 0;
    for (char *save, *line = strtok_r(list, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char rel[512], dst[1024], src[600];
        long size = -1;
        if (sscanf(line, "%511s %ld", rel, &size) != 2) continue;
        snprintf(dst, sizeof dst, "%s/%s", mods, rel);
        struct stat st;
        char want[1100];
        snprintf(want, sizeof want, "\n%s\n", line);
        if (stat(dst, &st) == 0 && st.st_size == size && last && strstr(last, want)) continue;
        for (char *q = dst + 1; *q; q++)                       /* mkdir -p of its directory */
            if (*q == '/') { *q = 0; mkdir(dst, 0755); *q = '/'; }
        snprintf(src, sizeof src, "mods/%s", rel);
        AAsset *a = AAssetManager_open(am, src, AASSET_MODE_STREAMING);
        FILE *f = a ? fopen(dst, "wb") : NULL;
        char buf[65536];
        int n;
        while (f && (n = AAsset_read(a, buf, sizeof buf)) > 0) fwrite(buf, 1, (size_t)n, f);
        if (f) fclose(f);
        if (a) AAsset_close(a);
        copied++;
    }
    free(list);
    /* What an earlier APK brought and this one no longer carries goes (a version
     * dropped from the build leaves the launcher). Files put there by hand or by
     * adb were never in an index and stay. The version's saves are not touched. */
    int removed = 0;
    char *now = fresh ? malloc(strlen(fresh) + 2) : NULL;     /* "\n" + this APK's index */
    if (now) { now[0] = '\n'; strcpy(now + 1, fresh); }
    for (char *save, *line = last && now ? strtok_r(last + 1, "\n", &save) : NULL; line;
         line = strtok_r(NULL, "\n", &save)) {
        char rel[512], key[600], path[1024];
        if (sscanf(line, "%511s", rel) != 1 || strstr(rel, "..")) continue;
        snprintf(key, sizeof key, "\n%s ", rel);
        if (strstr(now, key)) continue;
        snprintf(path, sizeof path, "%s/%s", mods, rel);
        if (unlink(path) == 0) removed++;
        for (char *q = strrchr(path, '/'); q && q > path + strlen(mods); q = strrchr(path, '/')) {
            *q = 0;                                    /* and its directories, once empty */
            if (rmdir(path) != 0) break;
        }
    }
    free(now);
    free(last);
    if (removed) fprintf(stderr, "mods: %d file(s) no longer in the APK removed\n", removed);
    FILE *wf = fresh ? fopen(last_path, "wb") : NULL;
    if (wf) { fputs(fresh, wf); fclose(wf); }
    free(fresh);
    if (copied) fprintf(stderr, "mods: %d file(s) from the APK into %s\n", copied, mods);
}

/* ---- the player's own ISO, chosen in the menu (docs/35) -----------------------------------
 * Without the game inside the APK, the menu's ISO row opens the system's file picker
 * (java/com/pes6port/IsoPicker.java). The chosen file is checked in place (its EBOOT.BIN found,
 * decrypted and compared with the one this build was recompiled from: iso_eboot.c), and only
 * then copied into <files>/pes6.iso, in a thread, while the menu shows the progress. The
 * decrypted EBOOT goes to the app's private storage. */
enum { ISO_NONE, ISO_PICKING, ISO_COPYING, ISO_READY, ISO_FAILED };
static struct {
    int on;                       /* the menu has the ISO row */
    int state;
    int have;                     /* a valid ISO is installed (it stays after a wrong pick) */
    char iso[768], elf[768];      /* where the game is read from */
    char msg[128];                /* the reason of the last failure */
    char value[48];
    int fd;                       /* the chosen file, while it is copied */
    int64_t size;
    _Atomic int64_t copied;
    _Atomic int copy_done;        /* 1 copied, -1 failed */
    jclass cls;
} I = { .fd = -1 };

static JNIEnv *main_env(void) {
    static JNIEnv *env;
    if (!env) (*g_app->activity->vm)->AttachCurrentThread(g_app->activity->vm, &env, NULL);
    return env;
}

static void device_poll(JNIEnv *env, jobject activity, int vibrate_ms);

/* One of our classes (runtime/android/java), through the activity's class loader: FindClass on
 * a native thread only sees the system's. A global reference, or NULL. */
static jclass app_class(JNIEnv *env, const char *name) {
    jobject activity = g_app->activity->clazz;
    jclass act = (*env)->GetObjectClass(env, activity);
    jobject loader = (*env)->CallObjectMethod(env, activity,
        (*env)->GetMethodID(env, act, "getClassLoader", "()Ljava/lang/ClassLoader;"));
    jclass lc = (*env)->FindClass(env, "java/lang/ClassLoader");
    jclass c = (jclass)(*env)->CallObjectMethod(env, loader,
        (*env)->GetMethodID(env, lc, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;"),
        (*env)->NewStringUTF(env, name));
    if (!c || (*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return NULL; }
    return (jclass)(*env)->NewGlobalRef(env, c);
}

/* Full screen: the navigation buttons and the status bar hidden (Device.immersive). */
static void immersive(void) {
    static jclass cls;
    JNIEnv *env = main_env();
    if (!env || (!cls && !(cls = app_class(env, "com.pes6port.Device")))) return;
    (*env)->CallStaticVoidMethod(env, cls, (*env)->GetStaticMethodID(env, cls, "immersive", "(Landroid/app/Activity;)V"),
                                 g_app->activity->clazz);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
}

/* "Actualizar": Updater.java asks GitHub; its answer is drawn by the menu itself. */
static jclass updater_class(JNIEnv *env) {
    static jclass cls;
    return cls ? cls : (cls = app_class(env, "com.pes6port.Updater"));
}

static void check_update(pes6_launcher *l, int beta) {
    JNIEnv *env = main_env();
    jclass cls = env ? updater_class(env) : NULL;
    if (!cls) return;
    (*env)->CallStaticVoidMethod(env, cls, (*env)->GetStaticMethodID(env, cls, "check", "(Landroid/app/Activity;Z)V"),
                                 g_app->activity->clazz, (jboolean)beta);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return; }
    pes6_launcher_notice(l, NOTICE_WAIT, L("Looking for updates...", "Buscando actualizaciones..."), NULL);
}

/* The answer, when it has come: "<kind>\001<title>\001<notes>". Dropped if the notice was closed. */
static void update_step(pes6_launcher *l) {
    JNIEnv *env = main_env();
    jclass cls = env && l->notice == NOTICE_WAIT ? updater_class(env) : NULL;
    if (!cls) return;
    jstring js = (jstring)(*env)->CallStaticObjectMethod(env, cls,
        (*env)->GetStaticMethodID(env, cls, "take", "()Ljava/lang/String;"));
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return; }
    if (!js) return;
    const char *c = (*env)->GetStringUTFChars(env, js, NULL);
    if (c) {
        char text[800];
        snprintf(text, sizeof text, "%s", c);
        (*env)->ReleaseStringUTFChars(env, js, c);
        char *title = strchr(text, 1), *notes = title ? strchr(title + 1, 1) : NULL;
        if (title && notes) {
            *title++ = 0;
            *notes++ = 0;
            pes6_launcher_notice(l, text[0] == '1' ? NOTICE_DOWNLOAD : NOTICE_OK, title, notes);
        }
    }
    (*env)->DeleteLocalRef(env, js);
}

/* At the start (and when the channel changes) Updater.java is asked without a notice: only a
 * newer release is told to the menu. Returns 1 while the answer has not come. */
static int auto_check_start(int beta) {
    JNIEnv *env = main_env();
    jclass cls = env ? updater_class(env) : NULL;
    if (!cls) return 0;
    (*env)->CallStaticVoidMethod(env, cls, (*env)->GetStaticMethodID(env, cls, "check", "(Landroid/app/Activity;Z)V"),
                                 g_app->activity->clazz, (jboolean)beta);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return 0; }
    return 1;
}

static int auto_check_step(pes6_launcher *l) {
    JNIEnv *env = main_env();
    jclass cls = env ? updater_class(env) : NULL;
    if (!cls) return 0;
    jstring js = (jstring)(*env)->CallStaticObjectMethod(env, cls,
        (*env)->GetStaticMethodID(env, cls, "take", "()Ljava/lang/String;"));
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return 0; }
    if (!js) return 1;
    const char *c = (*env)->GetStringUTFChars(env, js, NULL);
    if (c) {
        char text[800];
        snprintf(text, sizeof text, "%s", c);
        (*env)->ReleaseStringUTFChars(env, js, c);
        char *title = strchr(text, 1), *notes = title ? strchr(title + 1, 1) : NULL;
        if (title && notes && text[0] == '1') {
            *title++ = 0;
            *notes++ = 0;
            pes6_launcher_set_update(l, title, notes);
        }
    }
    (*env)->DeleteLocalRef(env, js);
    return 0;
}

static void download_update(pes6_launcher *l) {
    JNIEnv *env = main_env();
    jclass cls = env ? updater_class(env) : NULL;
    if (!cls) return;
    const jboolean ok = (*env)->CallStaticBooleanMethod(env, cls,
        (*env)->GetStaticMethodID(env, cls, "download", "(Landroid/app/Activity;)Z"), g_app->activity->clazz);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    else if (!ok) pes6_launcher_notice(l, NOTICE_OK, L("No browser to download with.", "No hay navegador para descargar."), NULL);
}

static jclass iso_class(JNIEnv *env) {
    return I.cls ? I.cls : (I.cls = app_class(env, "com.pes6port.IsoPicker"));
}

static void *iso_copy_thread(void *arg) {
    (void)arg;
    char part[800];
    snprintf(part, sizeof part, "%s.part", I.iso);
    FILE *out = fopen(part, "wb");
    static uint8_t buf[1 << 20];
    int ok = out != NULL;
    for (int64_t off = 0; ok; ) {
        const ssize_t n = pread(I.fd, buf, sizeof buf, (off_t)off);
        if (n < 0) ok = 0;
        if (n <= 0) break;
        ok = fwrite(buf, 1, (size_t)n, out) == (size_t)n;
        off += n;
        I.copied = off;
    }
    if (out && fclose(out) != 0) ok = 0;
    if (ok && rename(part, I.iso) != 0) ok = 0;
    if (!ok) remove(part);
    close(I.fd);
    I.fd = -1;
    I.copy_done = ok ? 1 : -1;
    return NULL;
}

/* The chosen file: checked, its EBOOT decrypted, then copied in the background. */
static void iso_take(JNIEnv *env) {
    jobject activity = g_app->activity->clazz;
    I.have = access(I.iso, R_OK) == 0 && pes6_iso_eboot_valid(I.elf);
    const int fd = (*env)->CallStaticIntMethod(env, I.cls,
        (*env)->GetStaticMethodID(env, I.cls, "openFd", "(Landroid/app/Activity;)I"), activity);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (fd < 0) { snprintf(I.msg, sizeof I.msg, "%s", pes6_iso_eboot_message(ISO_EBOOT_READ)); I.state = ISO_FAILED; return; }
    const int rc = pes6_iso_eboot(fd, I.elf);
    fprintf(stderr, "[iso] chosen file: %s\n", pes6_iso_eboot_message(rc));
    if (rc != ISO_EBOOT_OK) {
        close(fd);
        snprintf(I.msg, sizeof I.msg, "%s", pes6_iso_eboot_message(rc));
        I.state = ISO_FAILED;
        return;
    }
    struct stat st;
    I.size = fstat(fd, &st) == 0 ? (int64_t)st.st_size : -1;
    struct statvfs fs;
    char dir[768];
    snprintf(dir, sizeof dir, "%s", I.iso);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = 0;
    if (I.size > 0 && statvfs(dir, &fs) == 0 && (int64_t)fs.f_bavail * (int64_t)fs.f_frsize < I.size + (64 << 20)) {
        close(fd);
        snprintf(I.msg, sizeof I.msg, L("Not enough room: the ISO takes %.1f GB.", "Falta espacio: la ISO ocupa %.1f GB."),
                 (double)I.size / 1e9);
        I.state = ISO_FAILED;
        return;
    }
    remove(I.iso);                                 /* the old copy, if any: room for the new one */
    I.fd = fd;
    I.copied = 0;
    I.copy_done = 0;
    pthread_t t;
    if (pthread_create(&t, NULL, iso_copy_thread, NULL) != 0) {
        close(fd);
        I.fd = -1;
        snprintf(I.msg, sizeof I.msg, "%s", L("The ISO could not be copied.", "No se pudo copiar la ISO."));
        I.state = ISO_FAILED;
        return;
    }
    pthread_detach(t);
    I.state = ISO_COPYING;
}

/* One menu frame: follow the picker and the copy, and fill the ISO row. */
static void iso_step(pes6_launcher *l, int want_pick) {
    JNIEnv *env = main_env();
    if (want_pick && I.state != ISO_PICKING && I.state != ISO_COPYING && iso_class(env)) {
        (*env)->CallStaticVoidMethod(env, I.cls,
            (*env)->GetStaticMethodID(env, I.cls, "pick", "(Landroid/app/Activity;)V"), g_app->activity->clazz);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        else I.state = ISO_PICKING;
    }
    if (I.state == ISO_PICKING) {
        const int s = (*env)->CallStaticIntMethod(env, I.cls, (*env)->GetStaticMethodID(env, I.cls, "state", "()I"));
        if (s == 2) iso_take(env);
        else if (s == 3) I.state = I.have ? ISO_READY : ISO_NONE;
    }
    if (I.state == ISO_COPYING && I.copy_done) {
        I.state = I.copy_done > 0 ? ISO_READY : ISO_FAILED;
        I.have = I.copy_done > 0;
        if (I.copy_done < 0) snprintf(I.msg, sizeof I.msg, "%s",
                                     L("The ISO could not be copied (room or permission).", "No se pudo copiar la ISO (espacio o permiso)."));
        fprintf(stderr, "[iso] copy %s: %s\n", I.copy_done > 0 ? "done" : "failed", I.iso);
    }
    const char *help;
    switch (I.state) {
    case ISO_READY:
        snprintf(I.value, sizeof I.value, "%s", L("PES6 ready", "PES6 lista"));
        help = L("Your copy of PES6 is ready. Tap to change it.", "Tu copia de PES6 esta lista. Toca para cambiarla.");
        break;
    case ISO_PICKING:
        snprintf(I.value, sizeof I.value, "%s", L("Choosing...", "Eligiendo..."));
        help = L("Choose the .iso file of your PES6 (Europe, ULES00476).", "Elige el archivo .iso de tu PES6 (Europa, ULES00476).");
        break;
    case ISO_COPYING:
        snprintf(I.value, sizeof I.value, L("Copying %d%%", "Copiando %d%%"),
                 I.size > 0 ? (int)(I.copied * 100 / I.size) : 0);
        help = L("Copying the ISO into the app. Do not close the app.", "Copiando la ISO a la app. No cierres la app.");
        break;
    case ISO_FAILED:                               /* a wrong pick keeps the copy there was */
        snprintf(I.value, sizeof I.value, "%s", I.have ? L("PES6 ready", "PES6 lista") : L("Choose ISO", "Elegir ISO"));
        help = I.msg;
        break;
    default:
        snprintf(I.value, sizeof I.value, "%s", L("Choose ISO", "Elegir ISO"));
        help = L("Choose your copy of PES6 (Europe, ULES00476) to play.", "Elige tu copia de PES6 (Europa, ULES00476) para jugar.");
        break;
    }
    pes6_launcher_set_iso(l, I.value, help, I.state == ISO_READY || (I.state == ISO_FAILED && I.have));
}

/* ---- patches, imported in the menu's Patches page (docs/38) --------------------------------
 * The page asks for a file (a patch); the same picker as the ISO
 * (IsoPicker.java) hands over a descriptor, and patch.c checks and installs it in a thread while
 * the page shows the progress. The disc it compares PSP archives with is the game's ISO. */
static char g_iso_path[768];             /* the ISO the game reads: <files>/pes6.iso or the APK's */
static struct {
    int state;                           /* 0 idle, 1 the picker is open, 2 importing */
    pes6_patch_job job;
    char busy[48];
} P;

static void patch_step(pes6_launcher *l, int want, const char *dir, const char *mods) {
    JNIEnv *env = main_env();
    if (want == PES6_LAUNCHER_IMPORT && P.state == 0 && I.state != ISO_PICKING &&
        I.state != ISO_COPYING && iso_class(env)) {
        (*env)->CallStaticVoidMethod(env, I.cls,
            (*env)->GetStaticMethodID(env, I.cls, "pick", "(Landroid/app/Activity;)V"), g_app->activity->clazz);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        else P.state = 1;
    }
    if (P.state == 1) {
        const int s = (*env)->CallStaticIntMethod(env, I.cls, (*env)->GetStaticMethodID(env, I.cls, "state", "()I"));
        if (s == 3) P.state = 0;
        if (s == 2) {
            char name[256] = "";
            jstring js = (jstring)(*env)->CallStaticObjectMethod(env, I.cls,
                (*env)->GetStaticMethodID(env, I.cls, "name", "()Ljava/lang/String;"));
            if (js) {
                const char *c = (*env)->GetStringUTFChars(env, js, NULL);
                if (c) { snprintf(name, sizeof name, "%s", c); (*env)->ReleaseStringUTFChars(env, js, c); }
            }
            const int fd = (*env)->CallStaticIntMethod(env, I.cls,
                (*env)->GetStaticMethodID(env, I.cls, "openFd", "(Landroid/app/Activity;)I"), g_app->activity->clazz);
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
            const char *off = getenv("PES6_DISC_ISO_OFFSET");
            const int have_disc = I.on ? I.have : access(g_iso_path, R_OK) == 0;
            char save[900];                          /* the original's system save: a PC option file goes over it */
            snprintf(save, sizeof save, "%s/SAVEDATA/ULES004760013000", dir);
            const pes6_disc disc = { have_disc ? g_iso_path : NULL, off && !I.on ? atoll(off) : 0, save };
            fprintf(stderr, "[patch] chosen: %s\n", name);
            const int rc = fd < 0 ? -1
                         : pes6_patch_import_start(&P.job, fd, name, mods, &disc);
            if (rc != 0) {
                if (fd >= 0) close(fd);
                pes6_launcher_patches_done(l, L("The file could not be read.", "No se pudo leer el archivo."), NULL);
                P.state = 0;
            } else {
                P.state = 2;
            }
        }
    }
    if (P.state == 2) {
        if (P.job.done) {
            l->busy = NULL;
            pes6_launcher_patches_done(l, P.job.msg, P.job.done > 0 ? P.job.id : NULL);
            P.state = 0;
        } else {
            const int64_t t = P.job.total;
            snprintf(P.busy, sizeof P.busy, L("%d%%", "%d%%"), t > 0 ? (int)(P.job.at * 100 / t) : 0);
            l->busy = P.busy;
        }
    }
}

/* The pre-game menu (launcher.c, docs/19): play, game version and settings,
 * drawn with the GPU presenter and driven by touch, a gamepad or the touch
 * controls. Skipped by a scripted run (PES6_INPUT) or PES6_MENU=0, which keep
 * the saved settings and PES6_VERSION. Returns the chosen version, or
 * NULL to quit; pes6_version_apply comes later, once the disc is open: a mod
 * patches the disc's banks (afs_mods.c: crests and more). */
/* The editor of the PRO layout (EDITAR in the Controls page, docs/19 §7): the controls over the
 * menu's backdrop, dragged where the player wants them; Listo (or circle on a pad, or Back) keeps
 * the layout. */
static int edit_controls(uint32_t *px) {
    if (!OV.prog) ov_init();
    if (flow_mode() && !OV.tex) font_init();
    memset(&g_ed, 0, sizeof g_ed);
    g_ed.sel = g_ed.btn = -1;
    g_ed.on = 1;
    g_back = 0;
    uint32_t held = ~0u;
    while (!g_ed.done) {
        pump_events(16);
        if (g_app->destroyRequested) { g_ed.on = 0; return -1; }
        const uint32_t b = g_key_buttons | pad_buttons(1), pressed = b & ~held;
        held = b;
        if ((pressed & 0x2008u) || g_back) g_ed.done = 1;     /* circle, START or Back */
        g_back = 0;
        if (g_surf == EGL_NO_SURFACE) continue;
        char help[128];
        if (g_ed.sel < 0)
            snprintf(help, sizeof help, "%s", L("Drag a button to move it. Tap one and use - and + for its size.",
                                                "Arrastra un botón para moverlo. Tócalo y usa - y + para su tamaño."));
        else snprintf(help, sizeof help, L("%s, size x%.1f: drag it, or - and + for the size.",
                                           "%s, tamaño x%.1f: arrástralo, o - y + para el tamaño."), C_LABEL[g_ed.sel],
                      ctl_size(g_ed.sel));
        const int k = pes6_launcher_scale_for(g_w, g_h);
        pes6_launcher_draw_editor(px, k, help, -1);
        int iw, ih;
        pes6_launcher_image_size(k, &iw, &ih);
        pes6_ge_gl_present_image(px, iw, ih, g_w, g_h);
        OV.n = 0;
        ov_layout(0, g_ed.sel);
        ov_submit();
        eglSwapBuffers(g_dpy, g_surf);
    }
    g_ed.on = 0;
    layout_save();
    return 0;
}

/* The Controls page's picture: the chosen scheme's controls where its layout really puts them. */
static void menu_preview(pes6_launcher *l, const pes6_settings *s) {
    pes6_preview_control p[PES6_PREVIEW_MAX];
    int n = 0;
    const float W = (float)(g_w ? g_w : 1), H = (float)(g_h ? g_h : 1);
    pes6_settings_current = *s;                      /* the layout helpers read it */
    for (int c = 0; c < C_COUNT; c++) {
        if (!ctl_visible(c)) continue;
        float x, y;
        ctl_pos(c, &x, &y);
        if (c == C_DPAD) {                           /* the four arrows, as ov_layout places them */
            const float a = pdpad_arm(), r = (dpad_mode() ? 0.066f : 0.056f) * ctl_size(c);
            static const float DX[4] = { 0, 1, 0, -1 }, DY[4] = { -1, 0, 1, 0 };
            for (int d = 0; d < 4; d++)
                p[n++] = (pes6_preview_control){ (x + DX[d] * a) / W, (y + DY[d] * a) / H, r, PES6_PV_UP + d };
            continue;
        }
        const float r = is_btn(c) ? pro_r(c) / H : 0.026f * ctl_size(c);
        p[n++] = (pes6_preview_control){ x / W, y / H, r, c == C_DASH ? PES6_PV_DASH : c };
    }
    if (!dpad_mode()) p[n++] = (pes6_preview_control){ mirror_x(0.20f), 0.62f, STICK_R, PES6_PV_STICK };
    pes6_launcher_set_preview(l, p, n);
}

static pes6_version g_versions[PES6_PATCH_MAX + 1];

/* The menu's own text prompts (the Online page's name and rooms, docs/41): the same keyboard
 * dialog as the game's (osk_prompt below), its answer kept here for the menu's loop. */
static void launcher_prompt(const pes6_launcher *l);
static void launcher_typing(pes6_launcher *l);
static _Atomic int g_ltext_state;                /* 0 none, 1 asked, 2 answered */
static int g_ltext_ok;
static char g_ltext[96];

static void restart_app(void) {
    JavaVM *vm = g_app->activity->vm;
    JNIEnv *env = NULL;
    if ((*vm)->AttachCurrentThread(vm, &env, NULL) != JNI_OK) return;
    jobject act = g_app->activity->clazz;
    jclass ac = (*env)->GetObjectClass(env, act);
    jobject pm = (*env)->CallObjectMethod(env, act, (*env)->GetMethodID(env, ac, "getPackageManager", "()Landroid/content/pm/PackageManager;"));
    jobject name = (*env)->CallObjectMethod(env, act, (*env)->GetMethodID(env, ac, "getPackageName", "()Ljava/lang/String;"));
    jclass pc = (*env)->GetObjectClass(env, pm);
    jobject in = (*env)->CallObjectMethod(env, pm, (*env)->GetMethodID(env, pc, "getLaunchIntentForPackage",
                 "(Ljava/lang/String;)Landroid/content/Intent;"), name);
    if (in) {
        jclass ic = (*env)->GetObjectClass(env, in);
        (*env)->CallObjectMethod(env, in, (*env)->GetMethodID(env, ic, "addFlags", "(I)Landroid/content/Intent;"), 0x10008000);
        (*env)->CallVoidMethod(env, act, (*env)->GetMethodID(env, ac, "startActivity", "(Landroid/content/Intent;)V"), in);
    }
    (*env)->ExceptionClear(env);
    _exit(0);
}

/* The compiled-shader cache on disk, shared by every run (the system's Vulkan driver only). */
#ifdef PES6_USE_VK
static void vk_cache_setup(const char *dir) {
    char cd[800], pc[820];
    snprintf(cd, sizeof cd, "%s/cache", dir);
    mkdir(cd, 0755);
    snprintf(pc, sizeof pc, "%s/cache/pipeline_cache.bin", dir);
    pes6_vk_set_cache(pc);
}
#endif

static const pes6_version *choose_version(const char *io_root, const char *mods) {
    pes6_version *v = g_versions;
    static pes6_settings settings;
    int n = pes6_versions_list(mods, v, PES6_PATCH_MAX + 1);
    if (n == 0) {                                    /* product.h: its version is the game */
        LOGE(PES6_PRODUCT_NAME ": %s/%s is missing", mods, PES6_PRODUCT_VERSION);
        return NULL;
    }
    pes6_settings_load(&settings, io_root);
    int i = pes6_version_find(v, n, getenv("PES6_VERSION"));
    const char *menu_env = getenv("PES6_MENU");
    const int menu = !getenv("PES6_INPUT") && !(menu_env && *menu_env == '0');
    if (menu) {
        static uint32_t *px;                         /* the menu at the screen's resolution */
        if (!px) px = (uint32_t *)malloc(sizeof(uint32_t) * PES6_LAUNCHER_MAX_PIXELS);
        if (!px) return NULL;
        pes6_launcher l;
        int last = i >= 0 ? i : pes6_version_find(v, n, settings.version);
        if (last < 0) last = 0;
        pes6_launcher_init(&l, v, n, last, &settings, 1);
        pes6_launcher_set_patches(&l, mods, v, PES6_PATCH_MAX + 1, 1);
        pes6_launcher_set_root(&l, io_root);
        pes6_launcher_set_online(&l);
        /* Beta unless the stable channel was chosen. */
        int checking = auto_check_start(settings.channel != CHANNEL_STABLE);
#if defined(__aarch64__)
#endif
#ifndef PES6_USE_VK
#endif
        g_tap = g_back = 0;
        if (I.on) iso_step(&l, 0);
        for (i = -1; i < 0; ) {
            pump_events(16);
            if (g_app->destroyRequested) return NULL;
            float tx = 0, ty = 0;
            const int tap = g_tap;
            if (tap) pes6_launcher_window_point(g_tap_x, g_tap_y, g_w, g_h, &tx, &ty);
            g_tap = 0;
            if (g_press) {
                float px0 = 0, py0 = 0;
                pes6_launcher_window_point(g_press_x, g_press_y, g_w, g_h, &px0, &py0);
                pes6_launcher_press(&l, px0, py0);
                g_press = 0;
            }
            if (g_drag_ev) {
                float dx = 0, dy = 0;
                pes6_launcher_window_point(g_drag_x, g_drag_y, g_w, g_h, &dx, &dy);
                pes6_launcher_drag(&l, dx, dy);
                g_drag_ev = 0;
            }
            {   /* the controller's name: the thread that polls it in play is not up yet */
                static time_t pads_at;
                JNIEnv *env = time(NULL) != pads_at ? main_env() : NULL;
                if (env) { pads_at = time(NULL); device_poll(env, g_app->activity->clazz, 0); }
            }
            pes6_launcher_set_pad(&l, g_pad_name[0] ? g_pad_name : g_pad_seen ? "-" : "");
            if (g_scroll_px != 0 && g_h > 0) {               /* the finger carries the text with it */
                float y0, y1, unused;
                pes6_launcher_window_point(0, 0, g_w, g_h, &unused, &y0);
                pes6_launcher_window_point(0, g_scroll_px, g_w, g_h, &unused, &y1);
                int cw, ch;
                pes6_launcher_image_size(1, &cw, &ch);
                if (l.page == 1 || l.page == 2 || l.page == 5 || l.page == 7) pes6_launcher_scroll(&l, -(y1 - y0) * (float)ch);
                g_scroll_px = 0;
            }
            const uint32_t back = g_back ? 0x2000u : 0;      /* Back as circle: the page's way out */
            g_back = 0;
            /* The match's touch controls are not drawn here, so a finger only taps: their
             * invisible buttons (g_touch_buttons) must not press things too. */
            memcpy(pes6_settings_current.padmap, settings.padmap, sizeof settings.padmap);
            if (l.capture && g_last_key) {
                pes6_launcher_pad_key(&l, g_last_key);
                pes6_settings_save(&settings, io_root);
                memcpy(pes6_settings_current.padmap, settings.padmap, sizeof settings.padmap);
            }
            g_last_key = 0;
            const int channel = settings.channel;
            i = pes6_launcher_update(&l, g_key_buttons | pad_buttons(1) | back, tap, tx, ty);
            if (settings.channel != channel) {
                pes6_settings_save(&settings, io_root);    /* kept at once */
                if (i != PES6_LAUNCHER_CHECK_STABLE && i != PES6_LAUNCHER_CHECK_BETA) {
                    pes6_launcher_set_update(&l, NULL, NULL);
                    checking = auto_check_start(settings.channel != CHANNEL_STABLE);
                }
            }
            /* The pad switch applies at once (it was read only when the menu closed): the touch
             * editor, the launcher's own preview and the next frame all see the new value. */
            if (settings.pad != pes6_settings_current.pad) {
                pes6_settings_current.pad = settings.pad;
                pes6_settings_save(&settings, io_root);
            }
            if (l.page == 1) menu_preview(&l, &settings);
            if (i == PES6_LAUNCHER_QUIT) { ANativeActivity_finish(g_app->activity); return NULL; }
            if (i == PES6_LAUNCHER_EDIT_CONTROLS) {         /* the layout of the scheme now chosen */
                pes6_settings_current = settings;
                if (edit_controls(px) != 0) return NULL;
                l.held = ~0u;
                g_tap = 0;
                i = -1;
                continue;
            }
            if (i == PES6_LAUNCHER_TEXT && !atomic_load(&g_ltext_state)) launcher_prompt(&l);
            if (i == PES6_LAUNCHER_TEXT) i = -1;
            launcher_typing(&l);
            if (atomic_load(&g_ltext_state) == 2) {
                atomic_store(&g_ltext_state, 0);
                pes6_launcher_text_done(&l, g_ltext_ok, g_ltext);
                pes6_settings_save(&settings, io_root);      /* the name, at once */
            }
            if (I.on) iso_step(&l, i == PES6_LAUNCHER_PICK_ISO);
            patch_step(&l, i, io_root, mods);
            if (i == PES6_LAUNCHER_CHECK_STABLE || i == PES6_LAUNCHER_CHECK_BETA) {
                check_update(&l, i == PES6_LAUNCHER_CHECK_BETA);
                i = -1;
            }
            if (i == PES6_LAUNCHER_DOWNLOAD) { download_update(&l); i = -1; }
            update_step(&l);
            if (checking && l.notice != NOTICE_WAIT) checking = auto_check_step(&l);
            if (i == PES6_LAUNCHER_PICK_ISO || i == PES6_LAUNCHER_IMPORT) i = -1;
            if (i >= 0 && P.state) i = -1;                   /* Play waits for an import to end */
            n = l.n;
            if (g_paused || g_surf == EGL_NO_SURFACE) continue;  /* paused (picker/background): nothing to draw on */
            const int k = pes6_launcher_scale_for(g_w, g_h);
            pes6_launcher_draw(&l, px, k);
            int iw, ih;
            pes6_launcher_image_size(k, &iw, &ih);
            pes6_ge_gl_present_image(px, iw, ih, g_w, g_h);
            eglSwapBuffers(g_dpy, g_surf);
        }
        snprintf(settings.version, sizeof settings.version, "%s", v[i].id);
        pes6_settings_save(&settings, io_root);
    }
    if (i < 0) i = 0;
    pes6_settings_current = settings;
    fprintf(stderr, "settings: touch %s%s, %s-handed\n",
            settings.move == MOVE_DPAD ? "d-pad" : "stick", settings.move == MOVE_STICK && settings.rim_run ? " (rim runs)" : "",
            settings.hand == HAND_LEFT ? "left" : "right");
    return &v[i];
}

/* Game data carried in the APK (tools/android_build.sh bundle). EBOOT.elf is
 * small: copied out to `out`. pes6.iso is stored uncompressed, so it is read
 * in place: the iofilemgr is pointed at the APK through an open descriptor,
 * with the asset's start and length (PES6_DISC_ISO_OFFSET / _SIZE). */
static int asset_elf(AAssetManager *am, const char *out) {
    AAsset *a = AAssetManager_open(am, "EBOOT.elf", AASSET_MODE_STREAMING);
    if (!a) return -1;
    FILE *f = fopen(out, "wb");
    char buf[65536];
    int n, ok = f != NULL;
    while (ok && (n = AAsset_read(a, buf, sizeof buf)) > 0) ok = fwrite(buf, 1, (size_t)n, f) == (size_t)n;
    if (f) fclose(f);
    AAsset_close(a);
    return ok ? 0 : -1;
}

static int asset_iso(AAssetManager *am, char *path, size_t cap) {
    AAsset *a = AAssetManager_open(am, "pes6.iso", AASSET_MODE_RANDOM);
    if (!a) return -1;
    off64_t start = 0, len = 0;
    const int fd = AAsset_openFileDescriptor64(a, &start, &len);   /* fails if compressed */
    AAsset_close(a);
    if (fd < 0) return -1;
    char v[32];
    snprintf(path, cap, "/proc/self/fd/%d", fd);   /* kept open for the whole run */
    snprintf(v, sizeof v, "%lld", (long long)start);
    setenv("PES6_DISC_ISO_OFFSET", v, 1);
    snprintf(v, sizeof v, "%lld", (long long)len);
    setenv("PES6_DISC_ISO_SIZE", v, 1);
    fprintf(stderr, "game data from the APK: ISO at offset %lld, %lld bytes\n",
            (long long)start, (long long)len);
    return 0;
}

/* WiFi power saving (docs/15 §9): with the screen on, Android still lets the
 * radio doze between beacons, and a datagram can then wait 100-300 ms -- the
 * game waits for the other side's every frame, so that is a stutter. While the
 * game is in an ad hoc group we hold a WifiLock (low latency from Android 10,
 * high performance before). JNI runs on a thread of its own: the game threads
 * are coroutines on borrowed stacks, and the hook must not block them. */
static int g_wifi_want = -1;

static void wifi_on_link(int connected) {
    pthread_mutex_lock(&g_wifi_mu);
    g_wifi_want = connected;
    pthread_cond_signal(&g_wifi_cv);
    pthread_mutex_unlock(&g_wifi_mu);
}

static jobject wifi_lock_new(JNIEnv *env, jobject activity) {
    char sdk[PROP_VALUE_MAX] = "0";
    __system_property_get("ro.build.version.sdk", sdk);
    const int mode = atoi(sdk) >= 29 ? 4 : 3;          /* FULL_LOW_LATENCY : FULL_HIGH_PERF */
    jclass act = (*env)->GetObjectClass(env, activity);
    jobject ctx = (*env)->CallObjectMethod(env, activity,
        (*env)->GetMethodID(env, act, "getApplicationContext", "()Landroid/content/Context;"));
    jclass ctxc = (*env)->GetObjectClass(env, ctx);
    jstring name = (*env)->NewStringUTF(env, "wifi");
    jobject wm = (*env)->CallObjectMethod(env, ctx,
        (*env)->GetMethodID(env, ctxc, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;"), name);
    if (!wm || (*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return NULL; }
    jclass wmc = (*env)->GetObjectClass(env, wm);
    jstring tag = (*env)->NewStringUTF(env, "pes6port:wireless");
    jobject lock = (*env)->CallObjectMethod(env, wm,
        (*env)->GetMethodID(env, wmc, "createWifiLock", "(ILjava/lang/String;)Landroid/net/wifi/WifiManager$WifiLock;"),
        mode, tag);
    if (!lock || (*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return NULL; }
    jclass lc = (*env)->GetObjectClass(env, lock);
    (*env)->CallVoidMethod(env, lock, (*env)->GetMethodID(env, lc, "setReferenceCounted", "(Z)V"), JNI_FALSE);
    LOGI("WiFi lock ready (mode %d)", mode);
    return (*env)->NewGlobalRef(env, lock);
}

/* Wi-Fi Direct (docs/15 §11, runtime/android/java/com/pes6port/WifiDirect.java):
 * from the first ad hoc group on, the phones also form a Wi-Fi Direct group, so
 * the game's datagrams go radio to radio -- with or without a router. It lives
 * through the lobby -> match switch (the game leaves one ad hoc group and joins
 * the next) and ends a minute after the last one.
 *   PES6_WIFI_DIRECT=auto|host|join|off      (env.txt; default auto)
 *   PES6_WIFI_DIRECT_NAME / _PASS            group credentials (default DIRECT-P6-PES6PORT / pes6port) */
#define WIFI_DIRECT_LINGER_SEC 60

static jobject wifi_direct_start(JNIEnv *env, jobject activity, const char *mode) {
    const char *name = getenv("PES6_WIFI_DIRECT_NAME"), *pass = getenv("PES6_WIFI_DIRECT_PASS");
    /* The app's class loader: FindClass on a native thread only sees the system's. */
    jclass act = (*env)->GetObjectClass(env, activity);
    jobject loader = (*env)->CallObjectMethod(env, activity,
        (*env)->GetMethodID(env, act, "getClassLoader", "()Ljava/lang/ClassLoader;"));
    jclass lc = (*env)->FindClass(env, "java/lang/ClassLoader");
    jstring cname = (*env)->NewStringUTF(env, "com.pes6port.WifiDirect");
    jclass wd = (jclass)(*env)->CallObjectMethod(env, loader,
        (*env)->GetMethodID(env, lc, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;"), cname);
    if (!wd || (*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env);
        fprintf(stderr, "[net] Wi-Fi Direct: class not in the APK\n");
        return NULL;
    }
    jobject obj = (*env)->CallStaticObjectMethod(env, wd,
        (*env)->GetStaticMethodID(env, wd, "start",
            "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Lcom/pes6port/WifiDirect;"),
        activity, (*env)->NewStringUTF(env, mode),
        (*env)->NewStringUTF(env, name && *name ? name : "DIRECT-P6-PES6PORT"),
        (*env)->NewStringUTF(env, pass && *pass ? pass : "pes6port"));
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env); obj = NULL; }
    fprintf(stderr, "[net] Wi-Fi Direct (%s) %s\n", mode, obj ? "started" : "unavailable on this phone");
    return obj ? (*env)->NewGlobalRef(env, obj) : NULL;
}

/* A String-returning method of the WifiDirect object, into buf ("" for null). */
static void wifi_direct_get(JNIEnv *env, jobject wd, const char *method, char *buf, size_t size) {
    jclass c = (*env)->GetObjectClass(env, wd);
    jstring s = (jstring)(*env)->CallObjectMethod(env, wd, (*env)->GetMethodID(env, c, method, "()Ljava/lang/String;"));
    buf[0] = 0;
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return; }
    if (s) {
        const char *u = (*env)->GetStringUTFChars(env, s, NULL);
        snprintf(buf, size, "%s", u);
        (*env)->ReleaseStringUTFChars(env, s, u);
        (*env)->DeleteLocalRef(env, s);
    }
    (*env)->DeleteLocalRef(env, c);
}

/* The game's on-screen keyboard (osk.c) as an Android dialog with the phone's
 * keyboard (java/com/pes6port/TextPrompt.java), shown from this same JNI
 * thread; the answer comes back through the native TextPrompt.done. */
static int g_osk_req;
static char g_osk_title[400], g_osk_initial[400];
static int g_osk_max;

static void osk_show(const char *title, const char *initial, int max_chars) {
    pthread_mutex_lock(&g_wifi_mu);
    snprintf(g_osk_title, sizeof g_osk_title, "%s", title);
    snprintf(g_osk_initial, sizeof g_osk_initial, "%s", initial);
    g_osk_max = max_chars;
    g_osk_req = 1;
    pthread_cond_signal(&g_wifi_cv);
    pthread_mutex_unlock(&g_wifi_mu);
}

/* The answer: to the game's keyboard, or to the menu when it asked (launcher_prompt). */
static void osk_reply(int ok, const uint16_t *buf, int len) {
    if (atomic_load(&g_ltext_state) == 1) {
        int n = 0;
        for (int i = 0; i < len && n + 4 < (int)sizeof g_ltext; i++) {     /* UTF-16 -> UTF-8 (the BMP) */
            const unsigned c = buf[i];
            if (c < 0x80) g_ltext[n++] = (char)c;
            else if (c < 0x800) { g_ltext[n++] = (char)(0xC0 | c >> 6); g_ltext[n++] = (char)(0x80 | (c & 0x3F)); }
            else { g_ltext[n++] = (char)(0xE0 | c >> 12); g_ltext[n++] = (char)(0x80 | ((c >> 6) & 0x3F)); g_ltext[n++] = (char)(0x80 | (c & 0x3F)); }
        }
        g_ltext[n] = 0;
        g_ltext_ok = ok;
        atomic_store(&g_ltext_state, 2);
        return;
    }
    pes6_osk_answer(ok, buf, len);
}

static void JNICALL osk_done(JNIEnv *env, jclass cls, jboolean ok, jstring text) {
    (void)cls;
    uint16_t buf[128];
    int len = 0;
    if (text) {
        len = (int)(*env)->GetStringLength(env, text);
        if (len > 128) len = 128;
        (*env)->GetStringRegion(env, text, 0, len, (jchar *)buf);
    }
    osk_reply(ok == JNI_TRUE, buf, len);
}

static jclass g_osk_cls;
static int g_osk_inline;                          /* only the keyboard: the menu draws the text */

static void osk_prompt(JNIEnv *env, jobject activity) {
    jclass cls = g_osk_cls;
    char title[400], initial[400];
    int max;
    pthread_mutex_lock(&g_wifi_mu);
    snprintf(title, sizeof title, "%s", g_osk_title);
    snprintf(initial, sizeof initial, "%s", g_osk_initial);
    max = g_osk_max;
    g_osk_req = 0;
    pthread_mutex_unlock(&g_wifi_mu);
    if (!cls) {
        jclass act = (*env)->GetObjectClass(env, activity);
        jobject loader = (*env)->CallObjectMethod(env, activity,
            (*env)->GetMethodID(env, act, "getClassLoader", "()Ljava/lang/ClassLoader;"));
        jclass lc = (*env)->FindClass(env, "java/lang/ClassLoader");
        jclass c = (jclass)(*env)->CallObjectMethod(env, loader,
            (*env)->GetMethodID(env, lc, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;"),
            (*env)->NewStringUTF(env, "com.pes6port.TextPrompt"));
        static const JNINativeMethod done = { "done", "(ZLjava/lang/String;)V", (void *)osk_done };
        if (!c || (*env)->ExceptionCheck(env) || (*env)->RegisterNatives(env, c, &done, 1) != 0) {
            (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env);
            fprintf(stderr, "[osk] no TextPrompt in the APK: answering \"%s\"\n", initial);
            uint16_t t[128];
            int n = 0;
            for (; initial[n] && n < 128; n++) t[n] = (uint8_t)initial[n];
            osk_reply(0, t, n);
            return;
        }
        cls = g_osk_cls = (jclass)(*env)->NewGlobalRef(env, c);
    }
    (*env)->CallStaticVoidMethod(env, cls,
        (*env)->GetStaticMethodID(env, cls, g_osk_inline ? "showInline" : "show",
                                  "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;I)V"),
        activity, (*env)->NewStringUTF(env, title), (*env)->NewStringUTF(env, initial), max);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env); }
}

static void launcher_prompt(const pes6_launcher *l) {
    pthread_mutex_lock(&g_wifi_mu);
    snprintf(g_osk_title, sizeof g_osk_title, "%s", l->text_title);
    snprintf(g_osk_initial, sizeof g_osk_initial, "%s", l->text_initial);
    g_osk_max = 22;
    pthread_mutex_unlock(&g_wifi_mu);
    atomic_store(&g_ltext_state, 1);
    g_osk_inline = l->text_want == 1;
    osk_prompt(main_env(), g_app->activity->clazz);       /* the menu runs before the helper thread starts */
    g_osk_inline = 0;
}

/* What is in the hidden field while the name is typed. */
static void launcher_typing(pes6_launcher *l) {
    JNIEnv *env = main_env();
    if (!env || !g_osk_cls || l->text_want != 1 || atomic_load(&g_ltext_state) != 1) return;
    jstring js = (jstring)(*env)->CallStaticObjectMethod(env, g_osk_cls,
        (*env)->GetStaticMethodID(env, g_osk_cls, "typed", "()Ljava/lang/String;"));
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return; }
    if (!js) return;
    const char *c = (*env)->GetStringUTFChars(env, js, NULL);
    if (c) { pes6_launcher_text_live(l, c); (*env)->ReleaseStringUTFChars(env, js, c); }
    (*env)->DeleteLocalRef(env, js);
}

/* com.pes6port.Device (java/com/pes6port/Device.java): the connected gamepad, the haptic tick. */
static jclass device_class(JNIEnv *env, jobject activity) {
    static jclass cls;
    static int tried;
    if (cls || tried) return cls;
    tried = 1;
    jclass act = (*env)->GetObjectClass(env, activity);
    jobject loader = (*env)->CallObjectMethod(env, activity,
        (*env)->GetMethodID(env, act, "getClassLoader", "()Ljava/lang/ClassLoader;"));
    jclass lc = (*env)->FindClass(env, "java/lang/ClassLoader");
    jclass c = (jclass)(*env)->CallObjectMethod(env, loader,
        (*env)->GetMethodID(env, lc, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;"),
        (*env)->NewStringUTF(env, "com.pes6port.Device"));
    if (!c || (*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        fprintf(stderr, "[input] no Device class in the APK: no vibration, pads seen only when used\n");
        return NULL;
    }
    cls = (jclass)(*env)->NewGlobalRef(env, c);
    return cls;
}

static void device_poll(JNIEnv *env, jobject activity, int vibrate_ms) {
    jclass c = device_class(env, activity);
    if (!c) return;
    if (vibrate_ms > 0) {
        (*env)->CallStaticVoidMethod(env, c, (*env)->GetStaticMethodID(env, c, "vibrate", "(Landroid/app/Activity;I)V"),
                                     activity, vibrate_ms);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        return;
    }
    jstring n = (jstring)(*env)->CallStaticObjectMethod(env, c,
        (*env)->GetStaticMethodID(env, c, "gamepad", "()Ljava/lang/String;"));
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return; }
    char name[64] = "";
    if (n) {
        const char *u = (*env)->GetStringUTFChars(env, n, NULL);
        snprintf(name, sizeof name, "%s", u);
        (*env)->ReleaseStringUTFChars(env, n, u);
        (*env)->DeleteLocalRef(env, n);
    }
    if (strcmp(name, g_pad_name)) {
        fprintf(stderr, "[input] gamepad %s%s\n", name[0] ? "connected: " : "disconnected", name);
        pthread_mutex_lock(&g_wifi_mu);
        snprintf(g_pad_name, sizeof g_pad_name, "%s", name);
        pthread_mutex_unlock(&g_wifi_mu);
    }
}

static void *wifi_thread(void *arg) {
    ANativeActivity *activity = arg;
    JNIEnv *env = NULL;
    if ((*activity->vm)->AttachCurrentThread(activity->vm, &env, NULL) != JNI_OK) return NULL;
    const char *mode = getenv("PES6_WIFI_DIRECT");
    if (!mode || !*mode) mode = "auto";
    const int direct = strcmp(mode, "off") && strcmp(mode, "0");
    jobject lock = NULL, wd = NULL;
    int held = 0;
    time_t left = 0;                     /* when the game left its last ad hoc group */
    char state[160] = "", owner[64] = "";
    time_t pads_at = 0;
    int route = 0, holding = 0;          /* how this match reached the other phone (pes6_net_route) */
    for (;;) {
        pthread_mutex_lock(&g_wifi_mu);
        {                                /* wake once a second: Wi-Fi Direct, the gamepad */
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_sec += 1;
            while ((g_wifi_want < 0 || g_wifi_want == held) && !g_osk_req && !g_haptic_ms && !g_bars_req)
                if (pthread_cond_timedwait(&g_wifi_cv, &g_wifi_mu, &until) != 0) break;
        }
        const int want = g_wifi_want < 0 ? held : g_wifi_want;
        const int osk = g_osk_req, tick = g_haptic_ms, bars = g_bars_req;
        g_haptic_ms = g_bars_req = 0;
        pthread_mutex_unlock(&g_wifi_mu);
        if (osk) osk_prompt(env, activity->clazz);
        if (bars && device_class(env, activity->clazz)) {
            jclass c = device_class(env, activity->clazz);
            (*env)->CallStaticVoidMethod(env, c, (*env)->GetStaticMethodID(env, c, "immersive", "(Landroid/app/Activity;)V"),
                                         activity->clazz);
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        }
        if (tick) device_poll(env, activity->clazz, tick);
        if (time(NULL) != pads_at) { pads_at = time(NULL); device_poll(env, activity->clazz, 0); }

        if (want != held) {
            if (!lock) lock = wifi_lock_new(env, activity->clazz);
            if (lock) {
                jclass lc = (*env)->GetObjectClass(env, lock);
                (*env)->CallVoidMethod(env, lock, (*env)->GetMethodID(env, lc, want ? "acquire" : "release", "()V"));
                if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env); }
                (*env)->DeleteLocalRef(env, lc);
                fprintf(stderr, "[net] WiFi lock %s\n", want ? "held (no power saving)" : "released");
            } else {
                LOGE("no WiFi lock: power saving stays on");
            }
            held = want;
            if (!want) left = time(NULL);
            if (want && direct && !wd) wd = wifi_direct_start(env, activity->clazz, mode);
        }
        if (!wd) continue;
        if (!held && time(NULL) - left >= WIFI_DIRECT_LINGER_SEC) {
            jclass c = (*env)->GetObjectClass(env, wd);
            (*env)->CallVoidMethod(env, wd, (*env)->GetMethodID(env, c, "stop", "()V"));
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
            (*env)->DeleteLocalRef(env, c);
            (*env)->DeleteGlobalRef(env, wd);
            wd = NULL;
            state[0] = owner[0] = 0;
            fprintf(stderr, "[net] Wi-Fi Direct stopped (out of WIRELESS for %d s)\n", WIFI_DIRECT_LINGER_SEC);
            continue;
        }
        char s[160], o[64];
        wifi_direct_get(env, wd, "state", s, sizeof s);
        wifi_direct_get(env, wd, "ownerAddress", o, sizeof o);
        if (strcmp(s, state)) { snprintf(state, sizeof state, "%s", s); fprintf(stderr, "[net] Wi-Fi Direct: %s\n", s); }
        if (strcmp(o, owner)) {
            snprintf(owner, sizeof owner, "%s", o);
            /* When we joined, the owner is the other phone: HELLO it directly too. */
            if (o[0] && strncmp(s, "host", 4)) pes6_net_hint_peer(o);
        }
        /* A match that started over the router: the group comes and goes every ~40 s while nobody
         * joins it, and each change costs frames and evens out the arrivals worse (3/11). Leave it
         * alone until the match ends. A match that started over Wi-Fi Direct keeps its group. */
        const int match = in_match();
        if (!match) route = 0;
        else if (!route && (route = pes6_net_route()) == 1)
            fprintf(stderr, "[net] the match goes through the router: Wi-Fi Direct waits until it ends\n");
        const int hold = match && route == 1;
        if (hold != holding) {
            holding = hold;
            jclass c = (*env)->GetObjectClass(env, wd);
            (*env)->CallVoidMethod(env, wd, (*env)->GetMethodID(env, c, "hold", "(Z)V"), hold ? JNI_TRUE : JNI_FALSE);
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
            (*env)->DeleteLocalRef(env, c);
        }
    }
    return NULL;
}

/* The app's root folder: /sdcard/PES6Recomp, with everything inside (settings, mods, audio, saves,
 * the log). It needs the storage permission: the player is taken to the system page once. If it is not
 * given, or the folder cannot be made, the app's own folder (Android/data/<package>/files) is used. */
static const char *pick_root(struct android_app *app) {
    static char root[] = "/storage/emulated/0/PES6Recomp";
    const char *fallback = app->activity->externalDataPath;
    JNIEnv *env = main_env();
    jclass cls = env ? app_class(env, "com.pes6port.Device") : NULL;
    if (!cls) return fallback;
    jmethodID ready = (*env)->GetStaticMethodID(env, cls, "storageReady", "(Landroid/app/Activity;)Z");
    jmethodID ask = (*env)->GetStaticMethodID(env, cls, "storageRequest", "(Landroid/app/Activity;)V");
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); return fallback; }
    int ok = (*env)->CallStaticBooleanMethod(env, cls, ready, app->activity->clazz);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); ok = 0; }
    if (!ok) {
        (*env)->CallStaticVoidMethod(env, cls, ask, app->activity->clazz);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        int left = 0;
        for (;;) {                                   /* until it is given, or the player comes back without giving it */
            pump_events(100);
            if (app->destroyRequested) return fallback;
            if (g_paused) left = 1;
            if (left || g_paused) {
                if (g_paused) continue;
                ok = (*env)->CallStaticBooleanMethod(env, cls, ready, app->activity->clazz);
                if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); ok = 0; }
                break;
            }
            ok = (*env)->CallStaticBooleanMethod(env, cls, ready, app->activity->clazz);
            if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); ok = 0; }
            if (ok) break;
        }
    }
    if (!ok) return fallback;
    mkdir(root, 0755);
    static const char *const sub[] = { "assets", "assets/stadiums", "audio", "cache" };
    char p[300];
    for (size_t i = 0; i < sizeof sub / sizeof sub[0]; i++) { snprintf(p, sizeof p, "%s/%s", root, sub[i]); mkdir(p, 0755); }
    if (access(root, W_OK) != 0) return fallback;
    return root;
}

void android_main(struct android_app *app) {
    g_app = app;
    app->onAppCmd = on_cmd;
    app->onInputEvent = on_input;
    /* The game has no pause yet: do not let the screen time out under it. */
    ANativeActivity_setWindowFlags(app->activity, AWINDOW_FLAG_KEEP_SCREEN_ON | AWINDOW_FLAG_FULLSCREEN, 0);

    const char *dir = pick_root(app);
    g_app_root = dir;
    char path[768];
    snprintf(path, sizeof path, "%s/pes6.log", dir);
    static char logbuf[1 << 16];
    if (freopen(path, "w", stderr)) setvbuf(stderr, logbuf, _IOFBF, sizeof logbuf);
    pes6_crash_init();                           /* una señal fatal deja la pila en pes6.log */
    pes6_watchdog_init(&g_frames);               /* y un bloqueo de 3 s, la pila de cada hilo */
    LOGI("data directory: %s", dir);
    load_env(dir);
    pes6_prof_init();                            /* despues de env.txt: PES6_PROF=0 */
    pes6_prof_thread();                          /* el hilo del juego; el del GE se apunta solo */
    layout_load(dir);
    {   /* the port's own screens in the phone's language (lang.h) */
        char lang[3] = { 0 };
        AConfiguration_getLanguage(app->config, lang);
        pes6_lang_init(lang);
    }

    while (!app->window) pump_events(100);
    if (egl_init() != 0) { LOGE("EGL / OpenGL ES 3 unavailable"); return; }

    char elf[768], iso[768];
    snprintf(elf, sizeof elf, "%s/EBOOT.elf", dir);
    snprintf(iso, sizeof iso, "%s/pes6.iso", dir);
    if (asset_iso(app->activity->assetManager, iso, sizeof iso) == 0) {   /* the APK's own copy wins */
        snprintf(elf, sizeof elf, "%s/EBOOT.elf", app->activity->internalDataPath);
        if (asset_elf(app->activity->assetManager, elf) != 0)
            snprintf(elf, sizeof elf, "%s/EBOOT.elf", dir);
    } else {
        /* The player's own ISO, chosen in the menu (docs/35): <files>/pes6.iso and the EBOOT
         * decrypted from it in private storage -- or one pushed by hand to <files>/EBOOT.elf. */
        I.on = 1;
        snprintf(I.iso, sizeof I.iso, "%s", iso);
        snprintf(I.elf, sizeof I.elf, "%s/EBOOT.elf", app->activity->internalDataPath);
        if (!pes6_iso_eboot_valid(I.elf) && pes6_iso_eboot_valid(elf)) snprintf(I.elf, sizeof I.elf, "%s", elf);
        I.have = access(I.iso, R_OK) == 0 && pes6_iso_eboot_valid(I.elf);
        I.state = I.have ? ISO_READY : ISO_NONE;
    }

    /* The menu comes before the game is loaded: in it the player may still choose the ISO.
     * First the window in its real, landscape size (it may come 1x1 for a moment). */
    for (int i = 0; i < 150 && (g_w < 64 || g_h < 64 || g_w < g_h); i++) pump_events(20);
    int scale = g_h / 272;
    if (scale > 3) scale = 3;
    if (scale < 1) scale = 1;
#ifdef PES6_USE_VK
    vk_cache_setup(dir);
#endif
    if (pes6_ge_gl_enable(scale) != 0) {
        LOGE("GPU rasterizer failed to start");
        return;
    }
#ifdef PES6_USE_VK
    {
        const char *gpu = pes6_vk_gpu_name();
        pes6_settings_gpu_cap = pes6_gpu_scale_cap(gpu);    /* what Auto resolution may use (docs/32 §9) */
        fprintf(stderr, "gpu: %s (Vulkan) -> automatic resolution up to x%d\n", gpu, pes6_settings_gpu_cap);
    }
#endif
    char mods[800];
    snprintf(mods, sizeof mods, "%s/mods", dir);
    extract_mods(app->activity->assetManager, mods);
    snprintf(g_iso_path, sizeof g_iso_path, "%s", iso);
    psp_io_set_root(dir);                       /* config/net_id (online.c) hangs from here */
    setenv("PES6_DISC_ISO", iso, 1);
    setenv("PES6_IO_ROOT", dir, 1);
    const pes6_version *version = choose_version(dir, mods);
    if (!version) return;
    if (I.on) snprintf(elf, sizeof elf, "%s", I.elf);

    uint32_t module_end = 0;
    FILE *probe = fopen(iso, "rb");
    if (psp_mem_init() != 0 || load_elf(elf, &module_end) != 0 || !probe) {
        LOGE("missing game data: need %s and %s", elf, iso);
        fprintf(stderr, "missing game data: need %s and %s\n", elf, iso);
        /* Red screen instead of a silent exit, so the cause is visible. */
        for (int i = 0; i < 300; i++) {
            pump_events(16);
#ifndef PES6_USE_VK
            glClearColor(0.5f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
#endif
            eglSwapBuffers(g_dpy, g_surf);
        }
        return;
    }
    fclose(probe);

    psp_hle_init();
    psp_io_set_root(dir);
    pes6_tuning_init(dir);                      /* gameplay parameters: <files>/tuning.txt (docs/25 §2) */
    pes6_tuning_apply_data("EBOOT.elf");
    pes6_comm_set_enabled(pes6_settings_current.commentary);
    pes6_rules_init(dir);                       /* <files>/rules.txt (docs/25 §3) */
    pes6_gameplay_apply(GAME_CTRL_PS2);
    pes6_kserv_init(mods);
    pes6_assets_init(dir);                       /* indice assets/stadiums/*.p6m (docs/P6M_FORMAT.md) */
    pes6_p6mesh_init();                          /* escena nativa P6M en el GE (docs/58, docs/69) */
    pes6_boots_init(dir);                        /* assets/boots.p6pak (docs/90) */
    pes6_faces_init();                          /* players' own faces (docs/28 §5) */
    pes6_ml_dev_init();                         /* Master League development (docs/50) */
    pes6_p6mbody_init(dir);                      /* cuerpos P6M nativos en assets/bodies (docs/81) */
    psp_sysmem_set_range((module_end + 0xFFu) & ~0xFFu, 0);
    psp_cpu_reset();
    psp_recomp_register();
    pes6_overlays_init();
    pes6_ge_init();
    pes6_weather_init();                         /* rain and snow in the match (docs/52) */
    pes6_input_init();
    pes6_input_extra_buttons = android_buttons;
    psp_savedata_chooser = save_menu_run;
    pes6_input_extra_analog = android_analog;
    pes6_input_right_stick = android_right_stick;
    pes6_mpeg_init();
    pes6_atrac_init();
    pes6_audio_init();
    pes6_net_init();
    pes6_osk_init();
    {   /* PES6_DEBUG_SERVER=1: read and poke the guest's memory from a PC on the same Wi-Fi */
        const char *e = getenv("PES6_DEBUG_SERVER");
        if (e && *e && *e != '0') {
            const char *p = getenv("PES6_DEBUG_PORT");
            pes6_dbgmem_start(p && *p ? atoi(p) : 8080);
        }
    }
    {
        pthread_t t;
        if (pthread_create(&t, NULL, wifi_thread, app->activity) == 0) {
            pthread_detach(t);
            g_jni_thread = 1;
            pes6_net_on_link = wifi_on_link;
            pes6_osk_show = osk_show;
        }
    }

    if (pes6_version_apply(version, dir, mods) != 0) { LOGE("cannot prepare the chosen version"); return; }
    pes6_afs_entries_load(mods);                 /* <mods>/afs/0_text/<entry>.bin, like Kitserver's AFS2FS */
    pes6_inner_init(dir);
    pes6_playerlist_init(dir);                   /* config/playerlist.txt (docs/45) */
    pes6_balls_init(dir);                        /* solo assets/balls/*.p6m nativos (docs/45) */
    pes6_kits_init(dir, mods, version && version->id ? version->id : "");   /* solo assets/kits.p6pak (docs/82/84) */
    pes6_stadiums_init(mods);                    /* <mods>/stadiums/: selected on the strip screen (docs/45) */
    pes6_mesh_scan_native(dir);                 /* assets/heads/<id>.p6m (nativo, docs/69) */
    {
        const pes6_settings *cs = &pes6_settings_current;      /* resolution (settings.h) */
        scale = pes6_settings_scale(cs, g_h);
        /* One picture, the faithful one (10/12/2026): the GE's own sharp texture filtering with mip
         * levels and a smooth blit to the panel. The old Low/Normal/High row only changed the samplers
         * and this LOD table; mipmaps, fog, dithering and lights are generated either way, so the
         * selector is gone. */
        pes6_ge_gl_configure(scale, 0, 1);
        /* High LOD (tabla de los 5 estados de los jugadores, 0x089B0C90) siempre activo: todos
         * los personajes usan el estado cercano a cualquier distancia. No se puede desactivar. */
        pes6_high_lod(1);
        const char *sim60 = getenv("PES6_SIM60");            /* env.txt PES6_SIM60=0|1 overrides the menu */
        pes6_match_rate_60(sim60 && *sim60 ? *sim60 != '0' : cs->rate == MATCH_60);   /* Partido: 60 fps (docs/18 §5b) */
        pes6_match_ps2_bar(1);          /* la potencia de PS2, fija */
        /* the match in the screen's shape (docs/31), unless the player keeps the PSP's 16:9
         * (Pantalla); env.txt PES6_WIDE=0 keeps it 480:272 too */
        const char *wide = getenv("PES6_WIDE");
        if (g_h > 0 && (float)g_w / (float)g_h > 480.0f / 272.0f + 0.01f && !(wide && *wide == '0') &&
            cs->screen == SCREEN_FULL) {
            pes6_widescreen_set_aspect((float)g_w / (float)g_h);
            psp_add_vblank_task(pes6_widescreen_frame);
            LOGI("widescreen match: %dx%d", g_w, g_h);
        }
    }
    psp_add_vblank_task(pes6_weather_frame);     /* docs/52 */
    pes6_rb_setup();                            /* PES6_RB: rollback study (docs/27 §12) */
    audio_start();
    psp_threadman_set_realtime(1);
    psp_set_vblank_hook(on_vblank);

    psp_cpu.r[PSP_REG_GP] = MODULE_GP;
    psp_cpu.r[PSP_REG_SP] = GUEST_STACK;
    psp_cpu.r[PSP_REG_RA] = 0;
    psp_cpu.r[PSP_REG_K0] = PES6_SCRATCH_K0;
    psp_cpu.r[PSP_REG_K1] = PES6_SCRATCH_K1;
    {   /* PES6_GE_ASYNC=0: the GE on the game's thread, as it was */
        const char *a = getenv("PES6_GE_ASYNC");
        if (!(a && *a == '0')) {
            eglMakeCurrent(g_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (pes6_ge_thread_start(take_gl) != 0) { take_gl(); LOGE("no GE thread: the GE stays on the game's"); }
            fprintf(stderr, "ge: %s\n", pes6_ge_thread_on() ? "on its own thread" : "on the game's thread");
        }
    }
    LOGI("starting the game");
    fprintf(stderr, "entry 0x%08X, internal resolution %dx%d\n", ENTRY_ADDR, 480 * scale, 272 * scale);
    psp_dispatch(ENTRY_ADDR);
    psp_threadman_run();
    LOGI("the game returned");
}
