/* PES6PORT — the player's settings. See settings.h. */
#include "settings.h"
#include "pes6_addrs.h"
#include "confdir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULTS { MOVE_STICK, 1, HAND_RIGHT, 1, CTRL_CLASSIC, RES_AUTO, QUALITY_NORMAL, SCREEN_FULL, GFX_GL, MATCH_60, "", "", "", 100, 100, 100, 0, LATENCY_NORMAL, 1, { 0 }, CHANNEL_ASK, GAME_CTRL_PS2, BAR_PS2, 0, 1 }

pes6_settings pes6_settings_current = DEFAULTS;

/* Android's AKEYCODE_BUTTON_*: A, B, X, Y, L1, R1, START, SELECT. */
static const int PAD_KEY[PADMAP_COUNT] = { 96, 97, 99, 100, 102, 103, 108, 109 };
static const unsigned PAD_PSP[PADMAP_COUNT] = { 0x4000, 0x2000, 0x8000, 0x1000, 0x0100, 0x0200, 0x0008, 0x0001 };

int pes6_padmap_key(const pes6_settings *s, int i) { return s->padmap[i] ? s->padmap[i] : PAD_KEY[i]; }

unsigned pes6_padmap_psp(const pes6_settings *s, int key) {
    unsigned b = 0;
    for (int i = 0; i < PADMAP_COUNT; i++)
        if (pes6_padmap_key(s, i) == key) b |= PAD_PSP[i];
    /* The dedicated triggers (Android AKEYCODE_BUTTON_L2/R2, a PlayStation's L2/R2 or an
     * Xbox's LT/RT) are not R/L: they are the game's real L2/R2, which input.c makes from the
     * stick (PES6_PAD_TRIGGERS). Mapping them to R/L made R2 sprint instead of low-speed
     * dribbling. An explicit padmap for the key still wins. The stick clicks are AKEYCODE_BUTTON_THUMBL/R
     * (106/107): they go to the PS2 pad record as L3/R3 (R3 clicks the right stick for manual pass). */
    if (!b) b = key == 104 ? PES6_PAD_L2 : key == 105 ? PES6_PAD_R2 :
                key == 106 ? PES6_PAD_L3 : key == 107 ? PES6_PAD_R3 : 0;
    return b;
}

void pes6_padmap_assign(pes6_settings *s, int i, int key) {
    const int old = pes6_padmap_key(s, i);
    for (int j = 0; j < PADMAP_COUNT; j++)
        if (j != i && pes6_padmap_key(s, j) == key) s->padmap[j] = old;
    s->padmap[i] = key;
}

static int percent(const char *v, int max) {
    const int n = atoi(v);
    return n < 0 ? 0 : n > max ? max : n;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void pes6_settings_load(pes6_settings *s, const char *io_root) {
    const pes6_settings defaults = DEFAULTS;
    *s = defaults;
    char path[1024], line[256];
    int seen_layout = 0;
    const char *root = io_root && *io_root ? io_root : ".";
    pes6_config_move_old(root, "settings.txt", "settings.txt");
    pes6_config_path(path, sizeof path, root, "settings.txt");
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *v = eq + 1;
        v[strcspn(v, "\r\n")] = 0;
        if (!strcmp(line, "move")) s->move = clampi(atoi(v), MOVE_STICK, MOVE_DPAD);
        else if (!strcmp(line, "edge_run")) s->rim_run = atoi(v) != 0;   /* "rim_run" was derived from the scheme: ignored */
        else if (!strcmp(line, "hand")) s->hand = clampi(atoi(v), HAND_RIGHT, HAND_LEFT);
        else if (!strcmp(line, "gpu")) s->gpu = atoi(v) != 0;
        else if (!strcmp(line, "controls")) s->controls = clampi(atoi(v), 0, CTRL_COUNT - 1);
        else if (!strcmp(line, "res")) s->res = clampi(atoi(v), 0, RES_COUNT - 1);
        else if (!strcmp(line, "quality")) s->quality = clampi(atoi(v), 0, QUALITY_COUNT - 1);
        else if (!strcmp(line, "pad_on")) s->pad = atoi(v) != 0;
        else if (!strcmp(line, "controls") && atoi(v) == 6) { s->controls = CTRL_CLASSIC; s->pad = 0; }   /* "Ocultar mando" was a scheme */
        else if (!strcmp(line, "screen")) s->screen = clampi(atoi(v), 0, SCREEN_COUNT - 1);
        else if (!strcmp(line, "layout")) seen_layout = atoi(v) >= 2;   /* an older file than that: the default */
        else if (!strcmp(line, "camera")) {}   /* removed setting: old files still load */
        else if (!strcmp(line, "gfx")) s->gfx = v[0] == 'v' ? GFX_VK : GFX_GL;
        else if (!strcmp(line, "vol")) s->vol = percent(v, 100);
        else if (!strcmp(line, "vol_music")) s->vol_music = percent(v, 100);
        else if (!strcmp(line, "vol_amb")) s->vol_amb = percent(v, 100);
        else if (!strcmp(line, "pad")) {
            const char *p = v;
            for (int i = 0; i < PADMAP_COUNT && p; i++, p = strchr(p, ','), p = p ? p + 1 : NULL) s->padmap[i] = atoi(p);
        }
        else if (!strcmp(line, "channel")) s->channel = clampi(atoi(v), CHANNEL_ASK, CHANNEL_BETA);
        else if (!strcmp(line, "mono")) s->mono = atoi(v) != 0;
        else if (!strcmp(line, "latency")) { const int n = atoi(v); s->latency = n >= 0 && n < LATENCY_COUNT ? n : LATENCY_NORMAL; }
        else if (!strcmp(line, "rate")) {}     /* el partido va siempre a 60: un 30 guardado no cuenta */
        else if (!strcmp(line, "version")) snprintf(s->version, sizeof s->version, "%s", v);
        else if (!strcmp(line, "net_name")) snprintf(s->net_name, sizeof s->net_name, "%s", v);
        else if (!strcmp(line, "lobby")) snprintf(s->lobby, sizeof s->lobby, "%s", v);
        else if (!strcmp(line, "power_bar")) s->power_bar = clampi(atoi(v), 0, BAR_COUNT - 1);
        else if (!strcmp(line, "shirt_physics")) s->shirt_physics = atoi(v) != 0;
        else if (!strcmp(line, "commentary")) s->commentary = atoi(v) != 0;
        else if (!strcmp(line, "game_controls")) s->game_controls = clampi(atoi(v), 0, GAME_CTRL_COUNT - 1);
    }
    fclose(f);
    if ((unsigned char)s->net_name[0] < ' ') s->net_name[0] = 0;   /* a bad default once saved a control byte */
    if (!seen_layout) s->controls = CTRL_CLASSIC;        /* once: older files get the default scheme */
    pes6_settings_set_controls(s, s->controls);
}

void pes6_settings_set_controls(pes6_settings *s, int controls) {
    s->controls = clampi(controls, 0, CTRL_COUNT - 1);
    if (s->controls == CTRL_RETIRED) s->controls = CTRL_CLASSIC;
    s->move = s->controls == CTRL_DPAD ? MOVE_DPAD : MOVE_STICK;
}

int pes6_settings_gpu_cap = 3;

/* The highest internal scale a GPU keeps at 30 fps in the widescreen match (docs/32 §9).
 * Measured: Adreno 610 (Redmi Note 13) has margin at x2 since the fill-rate work (docs/32 §10);
 * Mali-G57 MC4 (moto g35, which reports a bare "Mali-G57") is clean at x3. The rest is graded from those two by class;
 * an unknown GPU gets x2. */
int pes6_gpu_scale_cap(const char *renderer) {
    if (!renderer) return 2;
    const char *p;
    if ((p = strstr(renderer, "Adreno"))) {
        while (*p && (*p < '0' || *p > '9')) p++;
        const int n = atoi(p);
        if (n <= 0) return 2;
        return n < 610 ? 1 : n < 650 ? 2 : 3;          /* 5xx | 610-649 | 650+, 7xx (docs/32 §10) */
    }
    if ((p = strstr(renderer, "Mali"))) {
        if (strstr(p, "Mali-T") || strstr(p, "Mali-4")) return 1;
        const char *g = strstr(p, "-G");
        const int gen = g ? atoi(g + 2) : 0;
        const char *mc = strstr(p, "MC");
        const int cores = mc ? atoi(mc + 2) : 0;
        if (gen == 31 || gen == 51 || gen == 52) return 1;
        if (gen == 57) return cores && cores < 4 ? 2 : 3;   /* the moto g35 reports a bare "Mali-G57" */
        if (gen >= 68) return cores && cores < 4 ? 2 : 3;   /* G68-G78 and G610-G720 */
        return 2;
    }
    if (strstr(renderer, "Immortalis")) return 3;
    if (strstr(renderer, "PowerVR")) return strstr(renderer, "GE8") ? 1 : 2;
    return 2;
}

int pes6_settings_scale(const pes6_settings *s, int screen_h) {
    if (s->res >= RES_1X && s->res <= RES_4X) return s->res;   /* 4x = 1920x1088, about 1080p */
    int k = screen_h / 272;                  /* RES_AUTO: as many times 272 as the screen has, */
    if (k > pes6_settings_gpu_cap) k = pes6_settings_gpu_cap;   /* as far as the GPU keeps up */
    return k < 1 ? 1 : k > 3 ? 3 : k;
}

int pes6_settings_save(const pes6_settings *s, const char *io_root) {
    char path[1024];
    const char *root = io_root && *io_root ? io_root : ".";
    pes6_config_move_old(root, "settings.txt", "settings.txt");
    pes6_config_path(path, sizeof path, root, "settings.txt");
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "layout=2\nmove=%d\nedge_run=%d\nhand=%d\ngpu=%d\ncontrols=%d\nres=%d\nquality=%d\nscreen=%d\ngfx=%s\nrate=%d\nversion=%s\nnet_name=%s\nlobby=%s\nvol=%d\nvol_music=%d\nvol_amb=%d\nmono=%d\nlatency=%d\npad_on=%d\npad=%d,%d,%d,%d,%d,%d,%d,%d\nchannel=%d\ngame_controls=%d\npower_bar=%d\nshirt_physics=%d\ncommentary=%d\n",
            s->move, s->rim_run, s->hand, s->gpu, s->controls, s->res, s->quality, s->screen,
            s->gfx == GFX_VK ? "vk" : "gl", s->rate, s->version, s->net_name, s->lobby,
            s->vol, s->vol_music, s->vol_amb, s->mono, s->latency, s->pad,
            s->padmap[0], s->padmap[1], s->padmap[2], s->padmap[3], s->padmap[4], s->padmap[5], s->padmap[6], s->padmap[7], s->channel,
            s->game_controls, s->power_bar, s->shirt_physics, s->commentary);
    return fclose(f) == 0 ? 0 : -1;
}

/* PSP: cross 0x4000, circle 0x2000, square 0x8000, triangle 0x1000. */
unsigned pes6_pad_face(int south, int east, int west, int north) {
    return (south ? 0x4000u : 0) | (east ? 0x2000u : 0) | (west ? 0x8000u : 0) | (north ? 0x1000u : 0);
}
