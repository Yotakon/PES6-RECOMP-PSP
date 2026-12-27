/* PES6PORT — the player's settings, chosen in the pre-game menu (launcher.c)
 * and kept in <io root>/config/settings.txt ("key=value" lines). See docs/19. */
#ifndef PES6_SETTINGS_H
#define PES6_SETTINGS_H

enum { MOVE_STICK = 0, MOVE_DPAD };          /* touch movement control */
enum { HAND_RIGHT = 0, HAND_LEFT };          /* touch layout */
/* Touch control schemes (Android, docs/19 §6). CLASSIC and DPAD are the first layouts (a stick
 * that sprints at its rim, or a d-pad, and the PSP diamond); PRO is made for two thumbs: a
 * proportional stick with a sprint zone, big buttons in the thumb's arc and a flick on a button
 * to add L (up) or R (down); PRO_KEYS is PRO with buttons for L+square, R+square, L+triangle,
 * R+triangle instead of the flicks. CTRL_RETIRED was PRO with a d-pad (redundant with CLASSIC):
 * its number stays so saved files keep meaning the same. The PRO schemes' controls can be moved and resized (layout.txt, docs/19 §7). */
enum { CTRL_CLASSIC = 0, CTRL_DPAD, CTRL_PRO, CTRL_PRO_KEYS, CTRL_RETIRED, CTRL_FLOW, CTRL_COUNT };
enum { RES_AUTO = 0, RES_1X, RES_2X, RES_3X, RES_4X, RES_COUNT };          /* internal resolution */
enum { QUALITY_LOW = 0, QUALITY_NORMAL, QUALITY_HIGH, QUALITY_COUNT };
enum { SCREEN_FULL = 0, SCREEN_169, SCREEN_COUNT };              /* the match: whole screen or PSP 16:9 */
enum { GFX_GL = 0, GFX_VK, GFX_COUNT };                           /* graphics engine */
enum { MATCH_30 = 0, MATCH_60, MATCH_RATE_COUNT };              /* the match's logic rate (docs/18 §5b) */

enum { CHANNEL_ASK, CHANNEL_STABLE, CHANNEL_BETA };
enum { GAME_CTRL_PS2 = 0, GAME_CTRL_PSP, GAME_CTRL_COUNT };
enum { BAR_PS2 = 0, BAR_PSP, BAR_COUNT };                      /* the kick's power per step at 60 Hz (docs/42 §6) */

typedef struct {
    int move;           /* touch movement: analog stick or d-pad, MOVE_* (Android) */
    int rim_run;        /* 1: pushing the touch stick to its rim also presses R (sprint); the Controls page's switch
                         * (kept as edge_run). 0: R does, and FLOW gets a Dash button */
    int hand;           /* touch layout, HAND_* (Android) */
    int gpu;            /* desktop window: 1 = GPU renderer, 0 = software */
    int controls;       /* touch scheme, CTRL_* (Android); sets move and rim_run */
    int res;            /* internal resolution, RES_*: 480x272 times 1-3, or by the screen */
    int quality;        /* legacy: read and saved, ignored. One picture now (main.c, 10/12/2026) */
    int screen;         /* SCREEN_*: the match fills a wide phone (docs/31) or keeps the PSP's 16:9 */
    int gfx;            /* GFX_*: the graphics engine (Android: OpenGL ES or Vulkan); read by loader.c too, as gfx=gl|vk */
    int rate;           /* always MATCH_60 (the launcher offers no 30); a WIRELESS opponent at 30 still brings it to 30 */
    char version[64];   /* game version id (docs/17), "" = the last one */
    char net_name[24];  /* the name in the online lobby (docs/41); "" until the player picks one */
    char lobby[80];     /* the lobby server host:port; "" the one built in (online.h) */
    int vol;            /* the whole output, percent (0..150) */
    int vol_music;      /* menu music, percent (0..100) */
    int vol_amb;        /* the stadium's ambient loop, percent (0..100) */
    int mono;           /* 1: both speakers play the same */
    int latency;        /* LATENCY_*: how much sound is kept queued */
    int pad;            /* 1: the touch pad (buttons and stick) is drawn and takes touches; 0 for a controller */
    int padmap[8];      /* the gamepad's key (Android keycode) for each PADMAP_*; 0 = the usual one */
    int channel;        /* CHANNEL_*: which releases Actualizar looks at; CHANNEL_ASK until the player says */
    int game_controls;  /* GAME_CTRL_*: PS2 or PSP control scheme (Gameplay category) */
    int power_bar;      /* BAR_*: at 60 Hz the PS2's power per step, or the PSP's own (twice as fast) */
    int shirt_physics;  /* 1: camiseta y pantaloneta con fisica en los cuerpos de PC (Jugabilidad) */
    int commentary;     /* 1: el comentarista habla (Audio); hace falta tener sus archivos */
} pes6_settings;
enum { PADMAP_CROSS, PADMAP_CIRCLE, PADMAP_SQUARE, PADMAP_TRIANGLE, PADMAP_L, PADMAP_R, PADMAP_START, PADMAP_SELECT, PADMAP_COUNT };
int      pes6_padmap_key(const pes6_settings *s, int i);              /* the key that is PADMAP i */
unsigned pes6_padmap_psp(const pes6_settings *s, int key);            /* what that key presses on the PSP */
void     pes6_padmap_assign(pes6_settings *s, int i, int key);        /* another button's key is swapped over */
enum { LATENCY_LOW, LATENCY_NORMAL, LATENCY_HIGH, LATENCY_COUNT };

/* Defaults, then whatever <io_root>/config/settings.txt says. */
int  pes6_settings_scale(const pes6_settings *s, int screen_h);    /* internal scale for RES_* */
/* RES_AUTO never goes above pes6_settings_gpu_cap (default 3), which the host sets from
 * pes6_gpu_scale_cap(GL_RENDERER): x1 on an Adreno 610, x3 on a Mali-G57 MC4 (docs/32 §9). */
extern int pes6_settings_gpu_cap;
int  pes6_gpu_scale_cap(const char *renderer);
void pes6_settings_set_controls(pes6_settings *s, int controls);   /* the scheme and what it implies */
void pes6_settings_load(pes6_settings *s, const char *io_root);
int  pes6_settings_save(const pes6_settings *s, const char *io_root);

/* The settings the hosts' input code reads (set by the host after the menu). */
extern pes6_settings pes6_settings_current;

/* A PSP button mask from a gamepad's face buttons, by position as on the PSP:
 * south/east/west/north = A/B/X/Y on an Xbox (XInput) pad = cross/circle/
 * square/triangle. */
unsigned pes6_pad_face(int south, int east, int west, int north);

#endif
