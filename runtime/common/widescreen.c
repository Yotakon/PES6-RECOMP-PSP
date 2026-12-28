/* PES6PORT — the match in the screen's own shape. See widescreen.h and docs/31. */
#include "widescreen.h"

#include "ge.h"
#include "pes6_game.h"

#include <psprecomp/hle.h>

static int g_width = 480;             /* the match frame's width in PSP pixels */
static int g_set;                     /* the camera's screen is ours (to give back after the match) */
void pes6_widescreen_frame(void);
static int g_ps2;                     /* the PS2 view: a 384-high camera screen */
static float g_aspect = 480.0f / 272.0f;
#define CAMERA_SCREEN_H 0x089D65A8u

void pes6_widescreen_set_ps2_view(int on) {
    static int added;
    g_ps2 = on;
    if (on && !added) { added = 1; psp_add_vblank_task(pes6_widescreen_frame); }   /* also on a 16:9 screen */
}

int pes6_widescreen_width(void) { return g_width; }

void pes6_widescreen_set_aspect(float aspect) {
    int w = aspect > 0.0f ? (int)(272.0f * aspect + 0.5f) & ~1 : 480;
    g_width = w < 480 ? 480 : w > 1024 ? 1024 : w;
    g_aspect = aspect > 0.0f && aspect >= 480.0f / 272.0f ? aspect : 480.0f / 272.0f;
    pes6_ge_gl_set_wide_max(g_width);
}

void pes6_widescreen_frame(void) {
    const uint32_t scene = pes6_scene();
    const int match = (scene == PES6_SCENE_MATCH || scene == PES6_SCENE_WIRELESS) && pes6_game_ovl_loaded();
    if (g_ps2) {                                       /* the PS2 view: 384 high, 384 x aspect wide */
        const int tm = match || (scene == PES6_SCENE_TRAINING && pes6_game_ovl_loaded());
        const float k = tm ? 1.0f : 0.0f;       /* as the PS2: one projection for every camera of the match */
        const float hf = 272.0f + 112.0f * k;
        const uint32_t h = (uint32_t)(hf + 0.5f);
        const uint32_t w = (uint32_t)((int)(hf * g_aspect + 0.5f) & ~1);
        if (psp_read32(PES6_CAMERA_SCREEN_W) != w || psp_read32(CAMERA_SCREEN_H) != h) {
            psp_write32(PES6_CAMERA_SCREEN_W, w);
            psp_write32(CAMERA_SCREEN_H, h);
            psp_write8(PES6_CAMERA_DIRTY, 1);
        }
        pes6_ge_gl_set_wide(g_width);
        return;
    }
    const int w = match && g_width > 480 ? g_width : 480;   /* the camera's screen */
    const uint32_t now = psp_read32(PES6_CAMERA_SCREEN_W);
    if (w > 480 && now != (uint32_t)w) {               /* the match: a wider camera */
        psp_write32(PES6_CAMERA_SCREEN_W, (uint32_t)w);
        psp_write8(PES6_CAMERA_DIRTY, 1);
        g_set = 1;
    } else if (w == 480 && g_set) {                    /* out of it: 480 again */
        if (now == (uint32_t)g_width) {
            psp_write32(PES6_CAMERA_SCREEN_W, 480);
            psp_write8(PES6_CAMERA_DIRTY, 1);
        }
        g_set = 0;
    }
    pes6_ge_gl_set_wide(g_width);       /* menus too: backdrops across, the rest in the middle */
}
