/* PES6PORT — match rules written in C on top of the game's own (docs/25 §3).
 *
 * A rule is a replacement for a game function listed in pes6_hooks.h: set its psp_hook_<name>
 * pointer and the game calls the replacement instead. To add a rule: write the function below,
 * add it to g_rules, and (if its game function is new) a PES6_HOOK line + refresh.sh --code.
 * A rule that needs the match state reads it through pes6_game.h. */
#include <stdio.h>
#include "rules.h"
#include "comm/game.h"

#include "pes6_game.h"
#include "referee.h"
#include "chara_feet.h"
#include "settings.h"
#include "skillclip.h"
#include "skillclip_debug.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/vfpu.h>

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* The pointers the generated code checks: NULL = the game's own code. */
#define PES6_HOOK(name, prog, addr, what) void (*psp_hook_##name)(void);
#include "pes6_hooks.h"
#include "widescreen.h"
#undef PES6_HOOK
/* ... and the game's own code, to call from a replacement. */
#define PES6_HOOK(name, prog, addr, what) void psp_orig_##name(void);
#include "pes6_hooks.h"
#undef PES6_HOOK
#define PES6_SITE(name, prog, addr, what) extern void (*psp_site_##name)(void);
#include "pes6_sites.h"
#undef PES6_SITE

/* ---- the rules ---------------------------------------------------------------------------- */

/* No offside: the referee never finds one. offside_check returns non-zero when it has blown
 * the whistle (docs/21 §0b); answering 0 without running it skips the check entirely. */
static void rule_no_offside(void) { psp_cpu.r[2] = 0; }

/* No fouls are given (the tackles still happen; only the whistle is skipped). Inferred from
 * referee_frame: foul_check is asked the same way as offside_check. */
static void rule_no_fouls(void) { psp_cpu.r[2] = 0; }

/* Not a rule one turns on: a mod version (PES6_MOD, docs/17) plays WIRELESS with its own data.
 * Entering the lobby the game rebuilds the factory player and team data over the loaded option
 * file, so a WIRELESS match of the Chilean patch had the original game's players (docs/29 §5c).
 * Both consoles run the same version, so they still agree. */
static void keep_mod_data(void) {
    const char *mod = getenv("PES6_MOD");
    if (pes6_scene() == PES6_SCENE_WIRELESS && mod && *mod) return;
    psp_orig_of_default_build();
}

/* Not a rule either: the match camera farther back (the launcher's Camara setting). The game
 * builds its view from an eye and the point it looks at (camera_build_view: mat4_look_at at
 * 0.2 of the eye's coordinates, the direction cached until the eye changes); the eye is moved
 * away from the target along the same line for that call only and put back, so the game's own
 * camera movement is untouched. Only in a match (training, WIRELESS): the menus' 3D stays. */
#define CAM_EYE    0x089F64E0u
#define CAM_TARGET 0x089F64F0u
#define CAM_FOCAL  0x089D6590u   /* the projection focal the game sets per camera */
static float g_cam_k = 1.0f;

static float rd_f(uint32_t a) { uint32_t w = psp_read32(a); float f; memcpy(&f, &w, 4); return f; }
static void wr_f(uint32_t a, float f) { uint32_t w; memcpy(&w, &f, 4); psp_write32(a, w); }

/* Goal kicks and corners taken by the player (the user's reports, 31/10 and 1/11): their camera
 * stands low behind the line, and pulled back it went under the pitch or behind the stand. The
 * height of the eye tells them from the rest, measured: 5800 in play, for shots and saves too,
 * 5000 in the cuts of a stoppage, 600 at a corner, about 260 at a goal kick. The game cuts between
 * them, so the factor follows the height with no easing and the change does not show. */
#define CAM_LOW  1500.0f      /* an eye this high or lower: the game's own distance */
#define CAM_HIGH 4000.0f      /* this high or more: the setting's distance */

/* 0 with the eye low (corner, goal kick), 1 at match height; the same ramp feeds the distance and
 * the focal, so low cameras get the PS2 field of view without moving the eye (which clipped). */
static float camera_t(float eye_y) {
    const float t = (-eye_y - CAM_LOW) / (CAM_HIGH - CAM_LOW);    /* y is negative upwards */
    return t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
}

/* The camera's mode (0x089F62E0, the one camera_clamp_by_mode reads): the match's cinematics (the
 * referee's card, the change, the ball being placed) are cameras of their own and must keep the
 * game's view. PES6_CAM_MODES=1,2,... lists the modes that do get it; empty (default) = all, which is
 * how it was before the list is known. */
#define CAM_MODE 0x089F62E0u
static int g_cam_modes[32];
static int g_ncam_modes = -1;             /* -1: every mode */

static void camera_modes_init(void) {
    const char *e = getenv("PES6_CAM_MODES");
    if (!e || !*e) { g_ncam_modes = -1; return; }
    g_ncam_modes = 0;
    while (*e && g_ncam_modes < 32) {
        char *end;
        const long v = strtol(e, &end, 10);
        if (end == e) break;
        g_cam_modes[g_ncam_modes++] = (int)v;
        e = *end == ',' ? end + 1 : end;
    }
    fprintf(stderr, "[cam] %d modes allowed (PES6_CAM_MODES):", g_ncam_modes);
    for (int i = 0; i < g_ncam_modes; i++) fprintf(stderr, " %d", g_cam_modes[i]);
    fprintf(stderr, "\n");
}

/* Who asks for the camera: the match camera and the cinematics (goal, card, substitution, replay) all
 * live in the match scene, so the scene cannot tell them apart. Each call is counted by its return
 * address, with the eye height it came with; PES6_CAM_LOG prints the table every 10 s. */
#define CAM_RA_MAX 32
static struct { uint32_t ra; uint32_t n; float eye; uint32_t scene; } g_cam_ra[CAM_RA_MAX];
static int g_cam_nra;

static void camera_note_ra(void) {
    const uint32_t ra = psp_cpu.r[31];
    const float eye = rd_f(CAM_EYE + 4u);
    for (int i = 0; i < g_cam_nra; i++)
        if (g_cam_ra[i].ra == ra) { g_cam_ra[i].n++; g_cam_ra[i].eye = eye; g_cam_ra[i].scene = pes6_scene(); return; }
    if (g_cam_nra < CAM_RA_MAX) {
        g_cam_ra[g_cam_nra].ra = ra;
        g_cam_ra[g_cam_nra].n = 1;
        g_cam_ra[g_cam_nra].eye = eye;
        g_cam_ra[g_cam_nra].scene = pes6_scene();
        g_cam_nra++;
    }
}

/* Callers whose camera is a cinematic (goal, card, substitution, replay): PES6_CAM_SKIP_RA with their
 * return addresses, comma separated, keeps the game's camera there and the match one in play. Empty by
 * default; the [cam] table says which addresses are which. */
static uint32_t g_cam_skip[8];
static int g_cam_nskip = -1;
static int camera_ra_skipped(void) {
    if (g_cam_nskip < 0) {
        g_cam_nskip = 0;
        const char *e = getenv("PES6_CAM_SKIP_RA");
        if (e && *e) {
            char buf[160];
            snprintf(buf, sizeof buf, "%s", e);
            for (char *p = strtok(buf, ","); p && g_cam_nskip < 8; p = strtok(NULL, ","))
                g_cam_skip[g_cam_nskip++] = (uint32_t)strtoul(p, NULL, 0);
        }
        if (g_cam_nskip) fprintf(stderr, "[camera] the game's camera for %d callers (cinematics)\n", g_cam_nskip);
    }
    for (int i = 0; i < g_cam_nskip; i++) if (psp_cpu.r[31] == g_cam_skip[i]) return 1;
    return 0;
}

/* The match's phase (docs/21 §0): level 0 = 4 while the match runs and level 1 says what is going on:
 * 1 ball in play, 10 ball just out, **12 the stoppage's pause (referee, celebration, card, replay)**,
 * 13 going to the restart, 14 preparing it. The game's own camera in 10 and 12; the match camera (and
 * the set piece focal) in 1, 13 and 14. PES6_CAM_GATE=0 keeps the old behaviour (everywhere). */
#define MATCH_PHASES 0x090B9C18u
static int g_cam_gate = -1;
static int camera_phase(void) {
    if (psp_read8(MATCH_PHASES) != 4) return -1;         /* not in the running match */
    return psp_read8(MATCH_PHASES + 1u);
}
/* How much of the match camera this call gets (docs/25 §2b): 1 all of it, 0 the game's own, in
 * between a blend. g_cam_ramp says whether the set piece focal (a low eye: corner, goal kick) applies. */

/* The focal the game gives its own match camera: it is the same in play and in the set pieces (1430 in
 * the PAL game), and **the game's cinematics change it** (5000 for a close-up, 425 for a wide shot, ...).
 * Learned in play, so it follows whatever the game's camera type is. docs/25 §2b. */
static float g_match_focal;
static int g_cam_ramp;
static int g_cam_ease;          /* 1: the change is eased (only the goal's entry) */

/* 1 while it is the match camera, fading to 0 by 20 % away from its focal. The game's **zooms are
 * gradual** (the pull-back at the start of the match, the short replay that closes in on the ball) and
 * the focal moves with them, so ours fades with them instead of cutting. A **cut** jumps the focal,
 * and then ours goes with the new camera at once, because the jump is the game's own. */
static float camera_weight(float fov) {
    if (g_match_focal <= 100.0f) return 1.0f;            /* not learned yet: as before */
    const float dev = fabsf(fov - g_match_focal) / g_match_focal;
    if (dev <= 0.02f) return 1.0f;                       /* the 2 % the game moves it in play */
    if (dev >= 0.20f) return 0.0f;
    return (0.20f - dev) / 0.18f;
}

static float camera_gate(void) {
    if (g_cam_gate < 0) {
        const char *e = getenv("PES6_CAM_GATE");
        g_cam_gate = !(e && *e == '0');
    }
    g_cam_ramp = 0;
    g_cam_ease = 0;
    if (!g_cam_gate) { g_cam_ramp = 1; return 1.0f; }    /* the old behaviour: everywhere */
    const int ph = camera_phase();
    const float fov = rd_f(CAM_FOCAL);
    if (ph == 1 || ph == 10) {                           /* ball in play and the ball just out: the
                                                          * match camera, always at the play height (a
                                                          * cut does not bring the camera closer) */
        if (fov > 100.0f) g_match_focal = fov;
        return 1.0f;
    }
    if (ph < 0) {                                        /* not a running match: */
        if (pes6_scene() == PES6_SCENE_TRAINING) {       /* the training ground: our camera with the ramp,
                                                          * so its corners and free kicks get the PS2 view
                                                          * (the user) */
            g_cam_ramp = 1;
            return 1.0f;
        }
        return 0.0f;                                     /* the match's own loading: the game's camera */
    }
    const int cause = ph == 12 ? psp_read8(0x08A2FEFEu) : -1;
    /* The goal (cause 2): the celebration and the replay are the game's cameras, with their close-ups and
     * their crane shots. It is **the only scene whose entry is eased** (5 % a frame): the camera goes from
     * the match's distance back to the game's little by little (the user). */
    if (cause == 2) { g_cam_ease = 1; return 0.0f; }
    /* The end of the half, of the match or of extra time (cause 1): the game cuts from the match camera to
     * a close-up of the players and back. The match camera keeps ours and the close-ups are the game's, at
     * the cut, with no easing at all (the cut is the game's, the user's report). */
    if (cause == 1) return (g_match_focal > 100.0f && fabsf(fov - g_match_focal) <= g_match_focal * 0.02f)
                             ? 1.0f : 0.0f;
    const int saque = psp_read8(0x08A2FEFFu);            /* the restart 0x08A2FEFF: 0 kickoff, 1 throw-in,
                                                          * 2 goal kick, 3 corner, 4 free kick... */
    /* The kickoff: our camera from the first frame of its animation (the game pulls the camera back as
     * the players walk in and, before, ours only came in when the ball was touched: a jump, the user). */
    if (ph >= 12 && saque == 0) return 1.0f;
    if (ph >= 12 && (saque == 2 || saque == 3)) {        /* the goal kick and the corner: the game's own
                                                          * low camera, which changes its focal; they keep
                                                          * our distance ramp and the PS2 low-eye focal
                                                          * with no focal weight at all (the user: with
                                                          * the weight the goal-kick camera and the corner
                                                          * lost our view) */
        g_cam_ramp = 1;
        return 1.0f;
    }
    /* The rest of the match: our camera on the match camera (the only one whose focal does not change)
     * and the game's on its cinematics (a card, a change) and on their close-ups and long shots, which
     * the game does not place for a farther eye. */
    if (ph == 13 || ph == 14) g_cam_ramp = 1;            /* the set pieces keep the low-eye focal */
    return camera_weight(fov);
}

static int camera_mode_ok(void) {
    if (g_ncam_modes < 0) return 1;
    const int m = (int)(psp_read32(CAM_MODE) & 0xFF);
    for (int i = 0; i < g_ncam_modes; i++) if (g_cam_modes[i] == m) return 1;
    return 0;
}

static float camera_distance(float eye_y) {
    return 1.0f + (g_cam_k - 1.0f) * camera_t(eye_y);
}

/* Our factor. The game's own cuts are cuts and its zooms are zooms: the weight below follows the focal
 * each frame, so a zoom takes our effect away (or brings it back) little by little and a cut takes it
 * away at once. There is no time smoothing on top: easing it made the game's cuts (the way out of a free
 * kick) look like an animated pull-back, which the game does not do (the user's report). */
static float g_k_eff = 1.0f, g_f_eff = 1.0f;

static void camera_farther(void) {
    camera_note_ra();
    float w = 0.0f;
    if (camera_ra_skipped()) g_cam_ramp = 0; else w = camera_gate();
    const uint32_t s = pes6_scene();
    if ((s != PES6_SCENE_MATCH && s != PES6_SCENE_TRAINING && s != PES6_SCENE_WIRELESS) || !camera_mode_ok()) {
        psp_orig_camera_build_view();
        return;
    }
    const float target = g_cam_ramp ? camera_distance(rd_f(CAM_EYE + 4u)) : g_cam_k;
    const float want = 1.0f + (target - 1.0f) * w;
    g_k_eff = (g_cam_ease && fabsf(want - 1.0f) < fabsf(g_k_eff - 1.0f))
                  ? g_k_eff + (want - g_k_eff) * 0.025f : want;     /* the goal's entry, 2.5 % a frame
                                                                     * (slower, the user) */
    const float k = g_k_eff;
    float eye[3];
    for (int i = 0; i < 3; i++) {
        eye[i] = rd_f(CAM_EYE + 4u * i);
        wr_f(CAM_EYE + 4u * i, rd_f(CAM_TARGET + 4u * i) + (eye[i] - rd_f(CAM_TARGET + 4u * i)) * k);
    }
    psp_orig_camera_build_view();
    for (int i = 0; i < 3; i++) wr_f(CAM_EYE + 4u * i, eye[i]);
}

/* The camera of the PS2 version, by default in a match ("camara maxima" of PES-PSP's patch_pes6.py, imm 0x3F35):
 * the distance of the camera is the same on both consoles, but the PSP's 480x272 screen with the same focal
 * sees less of the pitch than the PS2's. The focal (0x089D6590, 512 -> x0.7070) is scaled only while the
 * projection is built, in a match and training only (never the editor), and put back: the menus and the editor keep the original one. */
#define CAM_FOCAL_FACTOR  0.7070f
/* The PS2 view at a low eye (corner, goal kick): 0.707, the same focal as the "camara maxima" patch.
 * The goal-kick camera then sees the whole stadium and the GE thread is the wall; the fix has to be
 * the vertex path (hardware transform), not narrowing the view. PES6_CAM_LOW_FOCAL overrides it. */
static float g_low_focal = 0.7070f;   /* the PS2 view; PES6_CAM_LOW_FOCAL changes it */
/* The PS2 view (a camera screen taller than 272, widescreen.c): the game places the indicator, the names and
 * the culling with its own screen projections (0x089D6650 and the view x projection 0x089D6750, whose x/y
 * columns are f * x + 2048 * w, in pixels of a 272-high screen). The 3D itself divides by the camera's
 * screen, so those two are 272/H too large: the indicator sat 1.41x farther from the centre than the player.
 * Scale the f part of both columns (not the 2048 centre) by 272/H, after the game builds them. */
static void camera_screen_cols(uint32_t m, float k) {
    for (int c = 0; c < 2; c++) {
        for (int r = 0; r < 4; r++) {
            const uint32_t a = m + 16u * (uint32_t)r + 4u * (uint32_t)c;       /* row r, column c */
            const float w = rd_f(m + 16u * (uint32_t)r + 12u);                  /* the same row's w column */
            wr_f(a, k * rd_f(a) + (1.0f - k) * 2048.0f * w);
        }
    }
}
static void camera_ps2_matrices(void) {
    psp_orig_camera_update_matrices();
    const uint32_t h = psp_read32(0x089D65A8u);
    if (h <= 272 || h > 1024) return;
    const float k = 272.0f / (float)h;
    camera_screen_cols(0x089D6650u, k);
    camera_screen_cols(0x089D6750u, k);
}
static void camera_focal_wide(void) {
    const uint32_t s = pes6_scene();
    if ((s != PES6_SCENE_MATCH && s != PES6_SCENE_TRAINING && s != PES6_SCENE_WIRELESS) || !pes6_game_ovl_loaded()) {
        psp_orig_camera_update_matrices();
        return;
    }
    const float f = rd_f(CAM_FOCAL);
    wr_f(CAM_FOCAL, f * CAM_FOCAL_FACTOR);
    psp_orig_camera_update_matrices();
    wr_f(CAM_FOCAL, f);
}

/* With the eye low (corner 600, goal kick 260), the distance is left to the game and the PS2 field of
 * view is got from the focal instead: it widens the picture without moving the eye, so it cannot go
 * under the pitch or behind the stand. Blended with the height ramp, so the game's cuts don't show. */
static float low_focal(void) {
    static int read;
    if (!read) { const char *e = getenv("PES6_CAM_LOW_FOCAL"); read = 1; if (e && *e) { const float v = (float)atof(e); if (v > 0.3f && v <= 1.0f) g_low_focal = v; } }
    return g_low_focal;
}

static void camera_focal_ramp(void) {
    camera_note_ra();
    float w = 0.0f;
    if (camera_ra_skipped()) g_cam_ramp = 0; else w = camera_gate();
    const uint32_t s = pes6_scene();
    if ((s != PES6_SCENE_MATCH && s != PES6_SCENE_TRAINING && s != PES6_SCENE_WIRELESS) || !pes6_game_ovl_loaded() ||
        !camera_mode_ok()) {
        psp_orig_camera_update_matrices();
        return;
    }
    /* Our field of view: the PS2 wide focal at a low eye (corner, goal kick) and the game's elsewhere.
     * It follows the same weight as the distance: a zoom takes it back gradually, a cut at once. */
    float target = 1.0f;
    if (g_cam_ramp) {
        const float t = camera_t(rd_f(CAM_EYE + 4u));
        if (t < 1.0f) target = 1.0f + (low_focal() - 1.0f) * (1.0f - t);   /* match height: the distance does it */
    }
    const float want = 1.0f + (target - 1.0f) * w;
    g_f_eff = (g_cam_ease && fabsf(want - 1.0f) < fabsf(g_f_eff - 1.0f))
                  ? g_f_eff + (want - g_f_eff) * 0.025f : want;     /* the goal's entry, 2.5 % a frame */
    if (fabsf(g_f_eff - 1.0f) <= 0.002f) { g_f_eff = 1.0f; psp_orig_camera_update_matrices(); return; }
    const float f = rd_f(CAM_FOCAL);
    wr_f(CAM_FOCAL, f * g_f_eff);
    psp_orig_camera_update_matrices();
    wr_f(CAM_FOCAL, f);
}

/* PES6_VFPU_LOG=1 (docs/18): the VFPU operations of each second, by kind. It is the measurement that
 * decides what to rewrite (NEON, no copies): the micro-drops of a scrolling camera are the game thread
 * and the guest's vector maths is most of what it runs. */
static void vfpu_log_task(void) {
    static int on = -1;
    static uint64_t last[PSP_VFPU_OP_KINDS], last_frames;
    if (on < 0) on = getenv("PES6_VFPU_LOG") != NULL;
    if (!on) return;
    const uint64_t f = pes6_scene_frame();
    uint64_t now[PSP_VFPU_OP_KINDS];
    psp_vfpu_op_counts(now);
    if (f - last_frames >= 60) {
        static const char *const N[] = { "add", "sub", "mul", "dot", "scl", "vtfm", "vhtfm", "mmul",
                                         "mscl", "v4", "lv.q", "sv.q" };
        uint64_t total = 0;
        for (int i = 0; i < PSP_VFPU_OP_KINDS; i++) total += now[i] - last[i];
        const uint64_t per = f - last_frames ? f - last_frames : 1;
        fprintf(stderr, "[vfpu] %llu ops/frame:", (unsigned long long)(total / per));
        for (int i = 0; i < PSP_VFPU_OP_KINDS; i++)
            if (now[i] != last[i])
                fprintf(stderr, " %s %llu", N[i], (unsigned long long)((now[i] - last[i]) / per));
        fputc('\n', stderr);
        memcpy(last, now, sizeof last);
        last_frames = f;
    }
}

/* PES6_CAM_LOG=1: what the camera decides (eye height, ramp, distance, focal), at most five lines a
 * second: the camera moves every frame and a line per frame ended up writing to /sdcard 60 times a
 * second, which stalled the frame by itself (measured: 180-390 ms at a goal, docs/43). */
static int g_cam_log;
static uint32_t g_cam_log_last;
static void camera_log_task(void) {
    if (g_cam_log && g_cam_log_last && pes6_scene_frame() - g_cam_log_last < 12) return;
    g_cam_log_last = pes6_scene_frame();
    /* One line per change (a cut, a set piece, a card), not one per second: the cuts last a few
     * frames and the log has to show which camera each one used. */
    static uint32_t last_scene = ~0u;
    static float last_y = 1e9f, last_f = -1.0f;
    static int calm;
    if (!g_cam_log) return;
    const uint32_t sc = pes6_scene();
    const float y = rd_f(CAM_EYE + 4u), f = rd_f(CAM_FOCAL), t = camera_t(y);
    /* One line per cut, not per frame: a celebration moves the eye every frame and 60 lines a second
     * is a file write a frame (the log is on the phone's storage, docs/48). Two a second at most. */
    static uint64_t last_frame;
    const int moved = sc != last_scene || fabsf(y - last_y) > 200.0f || fabsf(f - last_f) > 2.0f;
    const uint64_t now_f = pes6_scene_frame();
    if (!moved) { if (++calm > 600) return; return; }
    if (now_f - last_frame < 30) return;
    last_frame = now_f;
    calm = 0;
    last_scene = sc; last_y = y; last_f = f;
    /* The camera object's mode (camera_clamp_by_mode reads it): the candidate for telling gameplay from
     * the match's cinematics (the PES 2011 research, kitserver11/HALLAZGOS.md and docs/25). */
    fprintf(stderr, "[cam] scene %u fase %d saque %d causa %d parada %d mode %u eye %.0f %.0f %.0f focal %.1f t %.2f distance %.2f focal x%.3f "
            "ra %08X view %s\n",
            sc, camera_phase(), psp_read8(0x08A2FEFFu), psp_read8(0x08A2FEFEu), psp_read8(0x08A2F724u),
            psp_read32(0x089F62E0u), rd_f(CAM_EYE), y, rd_f(CAM_EYE + 8u), f, t, camera_distance(y),
            1.0f + (low_focal() - 1.0f) * (1.0f - t), psp_cpu.r[31], psp_hook_camera_build_view ? "hook" : "game");
    {   /* every distinct camera caller once a second: printing it per change flooded the log (and the
         * log is a file on the phone: writing it costs the frame, docs/48) */
        static uint64_t last_t;
        const uint64_t now = pes6_scene_frame() / 60;
        if (g_cam_nra && now != last_t) {
            last_t = now;
            for (int i = 0; i < g_cam_nra; i++)
                fprintf(stderr, "[cam] caller %08X calls %u scene %u eye %.0f\n",
                        g_cam_ra[i].ra, g_cam_ra[i].n, g_cam_ra[i].scene, g_cam_ra[i].eye);
            g_cam_nra = 0;
            memset(g_cam_ra, 0, sizeof g_cam_ra);
        }
    }
}

/* PES6_CAM_DUMP=1: what the camera object holds (docs/25 §3: *0x089F62F4 has near, far, fov,
 * viewport and the view). One line a second, or when its first words change, so a goal, a card and a
 * substitution can be compared with normal play WITHOUT flooding the log. The field that only changes
 * in the cinematics is the gate: distance and focal must keep the game's view there. */
#define CAM_OBJ_PTR 0x089F62F4u
static void camera_dump_task(void) {
    static int on = -1;
    static uint32_t was[6];
    static uint64_t last_s;
    if (on < 0) on = getenv("PES6_CAM_DUMP") != NULL;
    if (!on) return;
    const uint32_t obj = psp_read32(CAM_OBJ_PTR);
    if (obj < 0x08800000u || obj > 0x09FF0000u) return;
    uint32_t now[6];
    for (int i = 0; i < 6; i++) now[i] = psp_read32(obj + (uint32_t)i * 4u);
    const uint64_t s = pes6_scene_frame() / 60;
    if (!memcmp(now, was, sizeof now) && s == last_s) return;
    memcpy(was, now, sizeof was);
    last_s = s;
    fprintf(stderr, "[camobj] %08X scene %u eye %.0f %.0f %.0f tgt %.0f %.0f %.0f fov %.3f:",
            obj, pes6_scene(), rd_f(CAM_EYE), rd_f(CAM_EYE + 4u), rd_f(CAM_EYE + 8u),
            rd_f(CAM_TARGET), rd_f(CAM_TARGET + 4u), rd_f(CAM_TARGET + 8u), rd_f(CAM_FOCAL));
    for (int i = 0; i < 24; i++) fprintf(stderr, " %08X", psp_read32(obj + (uint32_t)i * 4u));
    /* The match settings' block (the camera type is one of these: docs/21 §2, 0x090B30AC was the camera
     * target's x): while the pause menu changes "Tipo de camara" the word that moves is the type. */
    fprintf(stderr, " | tipo %u %u ang %08X | 90B30A0:",
            (unsigned)psp_read16(0x090B87E2u), (unsigned)psp_read16(0x090B87E4u),
            psp_read32(0x090BAE04u));
    for (int i = 0; i < 8; i++) fprintf(stderr, " %08X", psp_read32(0x090B30A0u + (uint32_t)i * 4u));
    fputc('\n', stderr);
}

/* Master League probe (PES6_ML_LOG=1): which growth candidates run, when, and with what arguments */
#define ML_PROBE(NAME, TAG) \
    static void NAME##_logged(void) { \
        fprintf(stderr, "[ml] " TAG " scene %u frame %u a0=%08x a1=%08x a2=%08x ra=%08x\n", pes6_scene(), pes6_scene_frame(), \
                psp_cpu.r[4], psp_cpu.r[5], psp_cpu.r[6], psp_cpu.r[31]); \
        psp_orig_##NAME(); \
    }
ML_PROBE(ml_cand_6C438, "cand_6C438")
ML_PROBE(ml_cand_6F318, "cand_6F318")
ML_PROBE(ml_cand_6D9B0, "cand_6D9B0")
ML_PROBE(ml_cand_6B9B8, "cand_6B9B8")

/* Master League data dump (PES6_ML_DUMP=1): the first 256 KB of the league block (*0x08C16080, docs/23) each time the
 * ML scene (7) is entered, to <root>/ml_dump_<n>.bin: the player table (26 bytes a player at +0x252A2) before and after a
 * match shows which bytes the game changes (growth, form), with no season to play */
static char g_ml_root[768];
static void ml_dump_task(void) {
    static uint32_t prev, n;
    const uint32_t s = pes6_scene();
    if (s == 7 && prev != 7) {
        const uint32_t root = psp_read32(0x08C16080u);
        if (root >= 0x08800000u && root < 0x09FF0000u) {
            char path[1024];
            snprintf(path, sizeof path, "%s/ml_dump_%u.bin", g_ml_root, n++);
            FILE *f = fopen(path, "wb");
            if (f) {
                for (uint32_t a = 0; a < 0x40000u; a += 4) { uint32_t w = psp_read32(root + a); fwrite(&w, 4, 1, f); }
                fclose(f);
                fprintf(stderr, "[ml] dump %s (root %08x, scene frames so far)\n", path, root);
            }
        }
    }
    prev = s;
}

/* The 2D layers placed at a world point (indicators, names, shadows) scale by focal / depth: 0x0882EDF4 returns it
 * from the focal variable, which is left as the game has it. In the wide view the 3D is drawn with the scaled focal,
 * so the same factor is applied there (just after the load of $f1), or they land farther from the centre than the
 * player and larger than the picture */
static void layer_scale_wide(void) {
    const uint32_t s = pes6_scene();
    if ((s == PES6_SCENE_MATCH || s == PES6_SCENE_TRAINING) && pes6_game_ovl_loaded())
        psp_cpu.f[1] *= CAM_FOCAL_FACTOR;      /* only with PES6_CAM_FOCAL=1 */
}

void pes6_camera_set_distance(float k) {
    g_cam_k = k;
    psp_hook_camera_build_view = k > 0.99f && k < 1.01f ? NULL : camera_farther;
    if (psp_hook_camera_build_view) fprintf(stderr, "[camera] match camera at %.2f of the game's distance\n", k);
}

/* Camera mode, the game's own: the PS2 camera types are already in the PSP game (docs/53): the camera
 * option byte (the saved options + 0x304 + 5, copied to 0x08A2FF4B at the start of a match) picks a row of the
 * table at 0x089C0E7C (0 Corta, 1 Intermedia, 2 Larga = the PSP's own, 3 Amplia, 4.. the game's extras) and the
 * game's own camera code (play, corners, free kicks, goal kicks) does the rest. So a mode is only that option:
 * no hook, no scaling, no cuts. 0 leaves the game's option alone; 1.. = type 0.. */
#define CAM_OPT_PTR   0x08A05A0Cu     /* pointer to the game's options block; the camera type is at +0x304+5 */
#define CAM_TYPE_NOW  0x08A2FF4Bu     /* the type the match camera runs */
#define CAM_TYPE_COPY 0x089C7306u
static int g_cam_type = -1;

static void camera_type_task(void) {
    if (g_cam_type < 0) return;
    const uint32_t opt = psp_read32(CAM_OPT_PTR);
    if (opt >= 0x08000000u && opt < 0x0A000000u) psp_write8(opt + 0x304u + 5u, (uint8_t)g_cam_type);
    const uint32_t s = pes6_scene();
    if (s == PES6_SCENE_MATCH || s == PES6_SCENE_TRAINING) {
        const uint8_t now = psp_read8(CAM_TYPE_NOW);
        if (now <= 3 && now != g_cam_type) {          /* only the player's own types; the game's special ones stay */
            psp_write8(CAM_TYPE_NOW, (uint8_t)g_cam_type);
            psp_write8(CAM_TYPE_COPY, (uint8_t)g_cam_type);
        }
    }
}

void pes6_camera_set_mode(int mode) {
    g_cam_type = mode >= 1 && mode <= 9 ? mode - 1 : -1;
    pes6_widescreen_set_ps2_view(mode >= 0);            /* the PS2 projection: 384-high camera screen */
    static int added;
    if (g_cam_type >= 0 && !added) { added = 1; psp_add_vblank_task(camera_type_task); }
    fprintf(stderr, "[camera] PS2 view, camera type %s\n", g_cam_type >= 0 ? "forced" : "the game's own option");
}

/* Eye movement. PS2 (SLES_543.62, 0x27AAB0) and PSP (0x088E4B3C) run the same code: only a chara at
 * level of detail 0 gets his eyes moved. PS2's closest level writes 0 to obj+0x1BA (handler 0x1AB380,
 * table 0x397C00); the PSP's writes 1 (0x08840618), so its eyes never move in the Edit preview.
 * The game's routine runs with those charas shown as 0, and the byte is put back. */
static void rule_eye_gaze(void) {
    uint32_t near[23];
    int n = 0;
    for (int i = 0; i < 23; i++) {
        const uint32_t anim = psp_read32(0x08A2BDD0u + (uint32_t)i * 0x240u + 4);
        if (anim < 0x08800000u || anim >= 0x0A000000u) continue;
        const uint32_t obj = psp_read32(anim);
        if (obj < 0x08800000u || obj >= 0x0A000000u || psp_read8(obj + 0x1BA) != 1) continue;
        psp_write8(obj + 0x1BA, 0);
        near[n++] = obj;
    }
    psp_orig_eye_gaze();
    while (n) psp_write8(near[--n] + 0x1BA, 1);
}

static const struct { const char *name; void (**hook)(void); void (*fn)(void); const char *what; } g_rules[] = {
    { "no_offside", &psp_hook_offside_check, rule_no_offside, "the referee never calls offside" },
    { "no_fouls",   &psp_hook_foul_check,    rule_no_fouls,   "the referee never calls a foul" },
};
enum { N_RULES = sizeof g_rules / sizeof g_rules[0] };

static void enable(const char *name, const char *from) {
    for (int i = 0; i < N_RULES; i++)
        if (!strcmp(g_rules[i].name, name)) { *g_rules[i].hook = g_rules[i].fn; return; }
    fprintf(stderr, "[rules] unknown rule '%s' (%s); see runtime/common/rules.c\n", name, from);
}

int pes6_match_at_60;

/* WIRELESS: how many frames after a state message the players still ease towards it
 * (PES6_NET_EASE_FRAMES). The game sets it during the match (1-4); its 4 is 133 ms at 30 Hz but 67 ms at 60, shorter than the
 * WiFi's late messages (p90 84 ms between two phones, 3/11): past it the players run free and
 * step when the next message lands. At 60 Hz the default doubles it, the same 133 ms.
 *   PES6_NET_EASE=frames   any rate (4 = the game's own, at 60 Hz too) */
static int g_ease_env = -1;
static void net_ease_task(void) {
    /* The EBOOT holds 3 and the game changes it during the match (1-4 seen on the Mac, 3/11): a value
     * that is not the one written here last is the game's own, and the base to scale. */
    static int game, written;
    const int was = pes6_net_ease_frames();
    if (was < 1 || was > 64) return;                     /* the EBOOT not loaded yet */
    if (was != written) game = was;
    const int want = g_ease_env > 0 ? g_ease_env : pes6_match_at_60 ? 2 * game : game;
    if (was == want) return;
    pes6_net_set_ease_frames(want);
    written = want;
    static int said_game;
    if (game != said_game) {
        said_game = game;
        fprintf(stderr, "[rules] WIRELESS: players ease towards each state message for %d frames (game: %d)\n", want, game);
    }
}

/* Frustum tests in the wide match frame (docs/32 §13). The game culls a model when its box is
 * outside |x| <= w in clip space: the PSP's 480. The wide frame (widescreen.c) shows
 * |x| <= w * width / 480, so a player entering the side strips vanished. Dividing the x row of
 * the matrix by that factor (2 % margin) widens the test; the matrix is restored bit for bit. */
static float cull_factor(void) {
    const uint32_t w = psp_read32(PES6_CAMERA_SCREEN_W);
    const uint32_t h = psp_read32(0x089D65A8u);
    const float wf = h > 272 && h <= 1024 ? (float)w * 272.0f / (float)h : (float)w;   /* the PS2 view: the frame's width */
    return wf > 480.0f && wf <= 1024.0f ? wf / 480.0f * 1.02f : 1.0f;
}

/* PES6_GAME_CULL=0: the tests always answer "visible", as before the VFPU branches were fixed
 * (diagnosis). What is culled changes the game's logic, and in WIRELESS each console culls with
 * its own camera; measured with tools/net_bench.sh it corrects no more than without culling
 * (docs/32 §13), so it stays on there too. */
static int cull_keep_all(void) {
    static int mode = -1;
    if (mode < 0) { const char *e = getenv("PES6_GAME_CULL"); mode = e && *e == '0' ? 1 : 0; }
    return mode;
}

static void frustum_cull_box_wide(void);
static void frustum_cull_box(void) { frustum_cull_box_wide(); if (cull_keep_all()) psp_cpu.r[2] = 0; }
static void frustum_cull_box_wide(void) {            /* matrix at $a0, column-major */
    const float k = cull_factor();
    if (k == 1.0f) { psp_orig_frustum_cull_box(); return; }
    const uint32_t a0 = psp_cpu.r[4];
    uint32_t keep[4];
    for (int c = 0; c < 4; c++) {
        keep[c] = psp_read32(a0 + 16u * (uint32_t)c);
        float v;
        memcpy(&v, &keep[c], 4);
        v /= k;
        uint32_t b;
        memcpy(&b, &v, 4);
        psp_write32(a0 + 16u * (uint32_t)c, b);
    }
    psp_orig_frustum_cull_box();
    for (int c = 0; c < 4; c++) psp_write32(a0 + 16u * (uint32_t)c, keep[c]);
}

/* M6 transposed (v56): the x row is v[24], v[56], v[88], v[120] (psp_vfpu_regs(56, 4)). */
static void cull_v56(void (*orig)(void)) {
    const float k = cull_factor();
    if (k == 1.0f) orig();
    else {
        static const int X[4] = { 24, 56, 88, 120 };
        float keep[4];
        for (int i = 0; i < 4; i++) { keep[i] = psp_cpu.v[X[i]]; psp_cpu.v[X[i]] = keep[i] / k; }
        orig();
        for (int i = 0; i < 4; i++) psp_cpu.v[X[i]] = keep[i];
    }
    if (cull_keep_all()) psp_cpu.r[2] = 0;
}
static void frustum_cull_v56(void) { cull_v56(psp_orig_frustum_cull_v56); }
static void frustum_cull_pt(void) { cull_v56(psp_orig_frustum_cull_pt); }

/* The match rate (docs/15 §18). The menu's choice is a wish; the rate a match is played at is
 * the lowest of this console's wish and its WIRELESS opponent's (net.c tells it through
 * pes6_match_rate_allow_60). It changes only while no match is loaded (game.ovl), so a match
 * starts and ends at one rate, and both consoles of a WIRELESS match play it at the same one. */
static int g_want_60;
static _Atomic int g_allow_60 = 1;

void pes6_match_rate_60(int on) {
    if (!on || g_want_60) return;
    g_want_60 = 1;
    fprintf(stderr, "[rules] match at 60 Hz (the menu's choice; a WIRELESS opponent at 30 brings it to 30)\n");
}
int pes6_match_wants_60(void) { return g_want_60; }
void pes6_match_rate_allow_60(int allow) { atomic_store(&g_allow_60, allow ? 1 : 0); }

/* Back to the PSP's own 30 Hz: what match_set_frame_rate (0x088E6CAC) writes for it, and the EBOOT's
 * clock table entry. The flip hold the game asks for itself on every match frame. */
static void sim_restore_30(void) {
    if (!psp_read32(PES6_MOTION_TABLE)) return;
    psp_write8(PES6_SIM_FPS, 30);
    psp_write8(PES6_CLOCK_UNITS, 30);
    if (psp_read8(PES6_CLOCK_UNIT) == 60) psp_write8(PES6_CLOCK_UNIT, 30);
    psp_write32(PES6_SPEED_DIVISOR, 0x43000000u);     /* 128.0f = 30 / 60 * 256 */
    psp_write32(psp_read32(PES6_MOTION_TABLE), 0x40000000u);   /* 2.0f = 60 / 30 */
}

static int g_ps2pad_log = -1;
static uint32_t g_r_hist[8];          /* command_r2_window: each pad's R presses, a bit a step */
/* R twice is R2 (controlled shot, slow dribble) when both presses fall in the game's last 16 steps
 * (chara_command_from_pad_r2): 533 ms at 30 Hz, half that at 60 (docs/42 §4). At 60 Hz this keeps
 * 32 steps of the pad's R presses and does the game's own swap, R (0x800) for R2 (0x200), when the
 * presses are in the 32 but not in the 16. */
#define USER_PAD_PRESSED 0x090B4050u   /* + pad * 0x18: the buttons pressed this step */
#define PAD_INPUT_OFF    0x08A2F5E5u   /* != 0: the game ignores the pressed buttons */
static int g_controls_psp;
static int ps2pad_effective(void) { return pes6_ps2pad_on && !g_controls_psp; }

static void command_r2_window(void) {
    const uint32_t ch = psp_cpu.r[4];
    const unsigned pad = psp_read8(ch + 0x47);
    /* PS2 controls, pad or touch: R2 is a button of its own, so R twice stays R twice (the PS2 has no such conversion).
     * Only the PSP controls keep it. The game counts the R presses (0x800) of the last 16 steps in 16 words at
     * 0x08A2FCCC + pad * 0x40: with the old ones cleared, the count of this step never reaches two. */
    if (!g_controls_psp && pad < 8)
        for (uint32_t k = 0; k < 16; k++) {
            const uint32_t a = 0x08A2FCCCu + pad * 0x40u + k * 4u;
            psp_write32(a, psp_read32(a) & ~0x800u);
        }
    psp_orig_chara_command_from_pad_r2();
    if (pad == 0 && g_ps2pad_log > 0) {
        static uint32_t last_cmd = ~0u;
        const uint32_t c = (psp_read32(ch + 0xB0) & 0xB00u) << 12 | (psp_read32(ch + 0xB4) & 0xB00u);
        if (c != last_cmd) { last_cmd = c; fprintf(stderr, "[ps2pad] player command held %03x pressed %03x\n", (unsigned)(c >> 12), (unsigned)(c & 0xFFFu)); }
    }
    uint32_t *hist = g_r_hist;
    if (pad > 7 || !g_controls_psp) return;
    const int r = !psp_read8(PAD_INPUT_OFF) && (psp_read32(USER_PAD_PRESSED + pad * 0x18u) & 0x800);
    hist[pad] = hist[pad] << 1 | (uint32_t)r;
    if (!pes6_match_at_60 || __builtin_popcount(hist[pad]) < 2 || __builtin_popcount(hist[pad] & 0xFFFFu) >= 2) return;
    for (uint32_t a = ch + 0xB0; a <= ch + 0xB4; a += 4) {
        const uint32_t w = psp_read32(a);
        if (w & 0x800) psp_write32(a, w - 0x600);
    }
}

size_t pes6_rules_state(void *buf, int set) {
    const size_t n = sizeof g_r_hist;
    if (!buf) return n;
    uint8_t *b = buf;
    if (set) memcpy(g_r_hist, b, sizeof g_r_hist);
    else memcpy(b, g_r_hist, sizeof g_r_hist);
    return n;
}

/* Fades in the match (docs/42 §5): screen_fade's second argument is a speed (of 256 a step). The
 * match mostly passes 0x3C0 / clock_unit, the same time at 60 Hz, but 33 calls pass a fixed speed
 * (25 in game.ovl: 0x10; 8 in the EBOOT: 0x10-0x2A), so those fades (the whistle's, the restarts')
 * took half the time at 60 Hz. They are known by their return address: tools found them scanning
 * game.ovl (image at its load address + 0x80) and the EBOOT for jal screen_fade with a constant a1. */
static const uint32_t FIXED_FADE_RA[] = {
    0x08DD3390u, 0x08DFFE44u, 0x08E0057Cu, 0x08E00944u, 0x08E017CCu, 0x08E01988u, 0x08E01E70u,
    0x08F42990u, 0x08F42B2Cu, 0x08F42F14u, 0x08F97D9Cu, 0x08FD8CB0u, 0x08FD8D2Cu, 0x08FD8DDCu,
    0x08FD9E30u, 0x08FDA80Cu, 0x08FDA97Cu, 0x08FDABDCu, 0x08FDBF60u, 0x08FDC00Cu, 0x08FF3E68u,
    0x08FF403Cu, 0x08FF9F6Cu, 0x0900740Cu, 0x09008ABCu,                                   /* game.ovl */
    0x0884B568u, 0x0884B8A8u, 0x08852C94u, 0x08853314u, 0x088DBC4Cu, 0x088DC064u, 0x088DC424u,
    0x08998198u,                                                                          /* EBOOT */
};
static void screen_fade_scaled(void) {
    const uint32_t speed = psp_cpu.r[5];
    if (pes6_match_at_60 && pes6_game_ovl_loaded() && speed > 1 && speed < 0xFF)
        for (size_t i = 0; i < sizeof FIXED_FADE_RA / sizeof *FIXED_FADE_RA; i++)
            if (psp_cpu.r[31] == FIXED_FADE_RA[i]) { psp_cpu.r[5] = speed / 2; break; }
    psp_orig_screen_fade();
}

/* PES6_SHOT_LOG=1 (diagnosis, docs/42 §5): one line a shot, what goes into the kick and what the
 * ball gets. No change to the game. */
static int g_shot_log;
static void shot_kick_logged(void) {
    const uint32_t ch = psp_cpu.r[4], a1 = psp_cpu.r[5], a2 = psp_cpu.r[6], a3 = psp_cpu.r[7];
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    const int power = psp_read8(ch + 0x4D), motion = psp_read16(psp_read32(ch + 4) + 0x30);
    const int state = psp_read8(ch + 0x16), human = psp_read8(ch + 0x24) == 0;
    const int speed = (int)psp_read32(ch + 0x1C);
    float x = rd_f(ch + 0xE0), z = rd_f(ch + 0xE8);
    psp_orig_shot_kick();
    fprintf(stderr, "[shot] hz %d f %u ch %u human %d state %02X motion %03X power %02X a1 %X a2 %04X a3 %d speed %d"
            " at %.0f %.0f -> energy %d lift %d power_used %02X\n",
            pes6_match_at_60 ? 60 : 30, pes6_scene_frame(), (ch - PES6_PLAYERS) / 0x240u, human, state, motion,
            power, a1 & 0xFFFF, a2 & 0xFFFF, (int)a3, speed, x, z, (int)psp_read32(ball + 0x50),
            (int)psp_read32(ball + 0x74), psp_read8(ch + 0x4D));
}

/* The kick's power per step (rec+0x4D): the PS2's own values at 60 Hz (pes6_tuning.h, docs/42 §6). */
extern uint32_t psp_tune_kick_step_32, psp_tune_kick_step_16, psp_tune_kick_step_8;
static int g_ps2_bar = 1;             /* Jugabilidad > Barra de potencia */
void pes6_match_ps2_bar(int on) { g_ps2_bar = on; }
static void kick_steps_set(int at_60) {
    at_60 = at_60 && g_ps2_bar;
    psp_tune_kick_step_32 = at_60 ? 16 : 32;
    psp_tune_kick_step_16 = at_60 ? 8 : 16;
    psp_tune_kick_step_8 = at_60 ? 4 : 8;
}

static void rate_task(void) {
    const int want = g_want_60 && atomic_load(&g_allow_60);
    if (want != pes6_match_at_60 && !pes6_game_ovl_loaded()) {
        pes6_match_at_60 = want;
        kick_steps_set(want);
        if (!want) sim_restore_30();
        fprintf(stderr, "[rules] matches now at %d Hz%s\n", want ? 60 : 30,
                g_want_60 && !want ? " (the WIRELESS opponent plays at 30)" : "");
    }
    if (pes6_match_at_60) pes6_sim_force_60();
}


/* ---- the PS2 pad (docs/54) -------------------------------------------------------------------------
 * ctrl_read gives the game a PS2 report from the PSP's pad: the right stick fixed at centre, and L2 / R2 made up from
 * the left stick at full push. With a gamepad that has a right stick (input.c sets pes6_ps2pad_on) the report gets the
 * real thing: L2, R2, L3, R3 and both sticks. The three analog stick Types read the pad blocks through a table the PSP
 * build changed (Types 2 and 3 move the player with the right stick, which the PSP does not have, and put the gestures on
 * the left): restored here to the PS2 reading, the left stick moves and the right makes the second vector. */
int pes6_ps2pad_on;
uint32_t pes6_ps2pad_right = 0x8080u;
uint32_t pes6_ps2pad_left = 0x8080u;
uint32_t pes6_ps2pad_buttons;

/* Double touch: a flick of the right stick towards a forward diagonal of where he runs (22.5 to 67.5 degrees either side,
 * the game's own diagonal sector), read from the pad's analog values. Stick angles are the game's: 0 = screen right,
 * 0x4000 = up, the same turn as a player's +0x26 (measured on the game's second stick vector). */
#define STICK_OUT  0.75f                 /* the flick's push */
#define STICK_REST 0.35f                 /* back at the centre */
#define DT_FLICK_STEPS 12                /* out and back within this many steps */
static int g_dt_eligible;                /* pad 0's man has the ball and may do it */
static uint16_t g_dt_facing;

static float stick_vector(uint32_t stick, int *delta, uint16_t facing) {
    const float x = (float)((int)(stick & 0xFFu) - 128), y = (float)(128 - (int)(stick >> 8 & 0xFFu));
    const uint16_t a = (uint16_t)(int)lroundf(atan2f(y, x) * (65536.0f / 6.2831853f));
    *delta = (int16_t)(uint16_t)(a - facing);
    return sqrtf(x * x + y * y) / 127.0f;
}
static float right_stick(int *delta, uint16_t facing) { return stick_vector(pes6_ps2pad_right, delta, facing); }
static int forward_diagonal(int delta) { const int d = delta < 0 ? -delta : delta; return d >= 0x1000 && d <= 0x3000; }

#define SOMBRERO_WALK_KMH  2.0f      /* the user's rule (docs/87): from a near standstill only, never from a jog */

static void ctrl_read_ps2(void) {
    const uint32_t out = psp_cpu.r[6];
    const int ps2 = ps2pad_effective();
    /* the game's own L2 / R2 from the stick at full left / right stay off: they come from the real triggers */
    if (ps2) psp_write32(PES6_PAD_TRIGGERS, 0);
    psp_orig_ctrl_read();
    if (!ps2 || !out) return;
    uint8_t lo = psp_read8(out + 2), hi = psp_read8(out + 3);     /* active low: SELECT L3 R3 START up right down left / L2 R2 L1 R1 tri cir cro squ */
    const uint32_t b = pes6_ps2pad_buttons;
    if (b & PES6_PAD_L3) lo &= (uint8_t)~0x02u;
    if (b & PES6_PAD_R3) lo &= (uint8_t)~0x04u;
    if (b & PES6_PAD_L2) hi &= (uint8_t)~0x01u;
    if (b & PES6_PAD_R2) hi &= (uint8_t)~0x02u;
    psp_write8(out + 2, lo);
    psp_write8(out + 3, hi);
    psp_write8(out + 4, (uint8_t)(pes6_ps2pad_right & 0xFFu));
    psp_write8(out + 5, (uint8_t)(pes6_ps2pad_right >> 8 & 0xFFu));
    int delta;                           /* a double touch in the making is not one of the game's own gestures */
    if (g_dt_eligible && (b & (PES6_PAD_L1 | PES6_PAD_L2)) && !(b & PES6_PAD_R3) && right_stick(&delta, g_dt_facing) >= STICK_REST &&
        (forward_diagonal(delta) || ((b & PES6_PAD_L1) && delta > -0x1000 && delta < 0x1000))) {
        psp_write8(out + 4, 0x80);
        psp_write8(out + 5, 0x80);
    }
}

/* Rainbow flick (PS2 pad): R3 twice with the ball, dribblers only (pes6_can_rainbow on the database values). The flight uses
 * ball_integrate's own step (position +v*dt/256, gravity 188 per step, air drag from 0x08A2F404); the vertical speed is solved
 * for a 3.5 m apex (1 unit = 0.385 cm, docs/21). Fields: ball +0x30 vy (negative up), +0x50 speed, +0x74 spin. */
#define RAINBOW_APEX_UNITS 909.1f     /* 3.50 m */
#define RAINBOW_SPEED      4886       /* 4.41 m/s */
#define RAINBOW_TAP_FRAMES 12         /* second R3 press within 0.4 s, PES 2021's click interval (docs/87 §11) */

static float rainbow_apex(float vy, int32_t speed, float dt, float drag) {
    float h = 0.0f;
    for (int i = 0; i < 600 && vy < 0.0f; i++) {
        h -= vy / 256.0f * dt;
        vy += dt * 188.0f;
        int32_t n = (int32_t)sqrtf(vy * vy + (float)(speed * speed));
        if (n >= 22529) n -= 9011;
        speed = (int32_t)((float)speed - dt * ((float)(int32_t)(n * speed) / drag));
        vy -= (float)n * vy / drag * dt;
    }
    return h;
}

/* The flick's body animation: a PSP motion (descriptor + 19-bone block at 30 keys/s) with the legacy roots/world positions resampled to 30 Hz,
 * loaded from PES6_FLICK_MOTION into guest memory above user RAM. Each clip has a motion id of its own, one of the ids the
 * game leaves empty, for good: the replay keeps only the id and the frame of every step. The player is kept in the dash-dribble state, so the
 * game neither passes nor restarts it. Without the file only the ball flies. */
#define FLICK_MOTION_ID    0x5A0u        /* + the move's row; 0x59A..0x5C9 are empty in the game's table */
#define FLICK_EVENTS_LIKE  0x367u        /* the first-time pass on the flying ball: its +4 entry serves our clips */
#define FLICK_MOTION_TABLE 0x089C11ACu   /* pointer; +6028 motion pointers, +12248 last frames (1/60 s) */
#define FLICK_LAST_MAX     140u           /* the longest move, 1/60 s units */
#define FLICK_RUN_MOTION   0x14u         /* the run he goes on with: a whole stride of 28 frames, feet swapped at 14 */
/* Frame units: every runtime field below (last, exit, plant, settle, contact, touch, from, blend) is a 60 Hz clip
 * frame. Raw PES 2021 hit_data / Animation.bin values cited in comments are 30 Hz: multiply by 2 (e.g. raw hits
 * 10 and 17 of feintrun_doubletouch_3_3_000_y0_in_in_ver21 are touch/contact 34 here). Legacy .mot files use 15 Hz keys;
 * the runtime plays these 30 Hz native clips (dense keys, reflection Y only on the root).
 * One row per move. The arcoiris (PES 2021 feintrun_heellift_3_3, 29 frames at 30 Hz): out at clip frame 26 (30 Hz), past its blend_start
 * (19); he keeps the pace he came with until the support foot is planted (the clip's pivot, frame 6) and has the clip's
 * own pace 1.5 frames later (measured on PES 2021 footage: 8.5 m/s in, 4-5 m/s during the lift); ball lifted at clip
 * frame 15. The double touch (feintrun_doubletouch_3_3_000_y0_in_in_ver21): 0..32 = its blend_start, out at 31, the
 * clip's own travel, touches at 10 and 17 (anim_infos hit_data); at 17 the game's own touch takes the ball on. */
typedef struct {
    const char *file, *env;
    uint32_t addr, last;
    float exit, plant, settle, contact;
    float from;                          /* clip frame the move starts at: what goes before it is left out */
    float turn;                          /* degrees he leaves at, towards the side axis */
    float blend;                         /* PES 2021's blend_start (60 Hz): the length its last-touch order counts */
    float rest_x, rest_z;                /* its root from the last hit to the clip's end, cm */
    float unit;                          /* field units per .root unit */
    float touch;                         /* the game's touch; past the clip's contacts the ball stays where the last one put it */
    int pitch;                           /* 1: ".ball" holds the clip's ball on the pitch from where the move began, in .root units */
    int lift;                            /* 1: the contact lifts the ball over him; 0: the game's touch only */
    uint32_t run_plain;                  /* frame of FLICK_RUN_MOTION he goes on at, unmirrored (mirrored: the other) */
    int state;                           /* 0 not tried, 1 loaded, -1 none */
    struct { float t, adv, lat; } root[80]; int roots;
    struct { float t, x, y, z; } ball[8]; int keys;
    struct { float f30, f60; int bone; float ox, oy, oz, rx, rz; } hit[8]; int hits;
    struct { float t, side, fwd; } foot[16]; int feet;
} flick_move;
#define FLICK_MODEL_SCALE 0.5626f    /* field units per model unit, measured in game on Ronaldinho's body */
/* Every move travels the metres of its PES 2021 clip. The pitch: the goal line is at x 13465 = 52.5 m (with it the
 * goal measures 7.32 x 2.44 m from its posts and bar, docs/21). Their .root tables hold 419.515453 units per metre. */
#define FLICK_PITCH_ROOT (13465.0f / 52.5f / 419.515453f)
static flick_move g_moves[14] = {
    { .file = "arcoiris.mot", .env = "PES6_FLICK_MOTION", .addr = 0x0A000000u, .last = 58u, .exit = 52.0f, .plant = 12.0f,
      .settle = 15.0f, .contact = 30.0f, .touch = 30.0f, .lift = 1, .run_plain = 14u, .unit = FLICK_PITCH_ROOT,
      /* PES 2021 feintrun_heellift_3_3_000: hits 20 and 30, blend_start 38 */
      .blend = 38.0f, .rest_x = -5.55629f, .rest_z = 41.66868f },
    { .file = "doble_toque.mot", .env = "PES6_DOUBLETOUCH_MOTION", .addr = 0x0A010000u, .last = 64u, .exit = 62.0f,
      .from = 10.0f,                 /* PES 2021's pivot_start: the support foot is down, the other one swings */
      .plant = -2.0f, .settle = -1.0f, .contact = 34.0f, .touch = 34.0f, .pitch = 1, .lift = 0, .run_plain = 0u, .unit = FLICK_PITCH_ROOT,
      .blend = 64.0f, .rest_x = 43.06155f, .rest_z = 243.81865f },
    /* The croqueta under Technique 90: PES 2021 feint_doubletouch_0_3_000 (anim 995): hits 10 and 21, blend_start 36,
     * end_move_angle -1.44. Its game files hold no run clip without the skill, so it is the one at a jog too. */
    { .file = "doble_toque_basico.mot", .env = "PES6_DOUBLETOUCH_BASIC_MOTION", .addr = 0x0A020000u, .last = 72u,
      .exit = 70.0f, .plant = -2.0f, .settle = -1.0f, .contact = 42.0f, .touch = 42.0f, .pitch = 1, .lift = 0,
      .run_plain = 0u, .unit = FLICK_PITCH_ROOT, .turn = -1.44086f, .blend = 72.0f, .rest_x = 54.90485f, .rest_z = 158.92495f },
    /* The special one standing: PES 2021 feint_doubletouch_0_3_000_y0_in_in_ver21 (anim 9329): hits 10 and 18,
     * blend_start 32, end_move_angle -1.38. */
    { .file = "doble_toque_parado.mot", .env = "PES6_DOUBLETOUCH_STAND_MOTION", .addr = 0x0A080000u, .last = 64u,
      .exit = 62.0f, .plant = -2.0f, .settle = -1.0f, .contact = 36.0f, .touch = 36.0f, .pitch = 1, .lift = 0,
      .run_plain = 0u, .unit = FLICK_PITCH_ROOT, .turn = -1.37516f, .blend = 64.0f, .rest_x = 64.28254f, .rest_z = 188.62764f },
    { .file = "doble_toque_salto.mot", .env = "PES6_DOUBLETOUCH_STEP_MOTION", .addr = 0x0A030000u, .last = 76u, .exit = 74.0f,
      .plant = -2.0f, .settle = -1.0f, .contact = 44.0f, .touch = 44.0f, .pitch = 1, .lift = 0, .run_plain = 0u, .unit = FLICK_PITCH_ROOT,
      .blend = 74.0f, .rest_x = 53.45135f, .rest_z = 153.48982f },
    /* The same at a jog: PES 2021 feintrun_doubletouch_3_3_000_sole (anim 5734): hits 10 and 20, blend_start 33. */
    { .file = "doble_toque_salto_trote.mot", .env = "PES6_DOUBLETOUCH_STEP_RUN_MOTION", .addr = 0x0A070000u, .last = 68u,
      .exit = 66.0f, .plant = -2.0f, .settle = -1.0f, .contact = 40.0f, .touch = 40.0f, .pitch = 1, .lift = 0,
      .run_plain = 0u, .unit = FLICK_PITCH_ROOT, .blend = 66.0f, .rest_x = 59.78448f, .rest_z = 172.48047f },
    /* Standing variants take the clip's travel from frame 0 (plant before it): the run-in pace is the running one's. */
    /* The arcoiris standing (PES 2021 commands 5B/5C and 7F/80, speed class 0): last = end_frame, contact = last hit,
     * plant = pivot start, out at blend_start, turn = end_move_angle; x2 for 1/60 s. */
    { .file = "arcoiris_parado.mot", .env = "PES6_FLICK_STAND_MOTION", .addr = 0x0A040000u, .last = 64u, .exit = 44.0f,
      .plant = -2.0f, .settle = -1.0f, .contact = 34.0f, .touch = 34.0f, .lift = 1, .run_plain = 14u, .unit = FLICK_PITCH_ROOT,
      .turn = -0.11884f, .blend = 44.0f, .rest_x = -5.39883f, .rest_z = 41.87765f },
    { .file = "arcoiris_flick.mot", .env = "PES6_FLICK_RAINBOW_MOTION", .addr = 0x0A050000u, .last = 92u, .exit = 56.0f,
      .plant = -2.0f, .settle = -1.0f, .contact = 28.0f, .touch = 28.0f, .lift = 1, .run_plain = 14u, .unit = FLICK_PITCH_ROOT,
      .turn = -14.42f,               /* sign as its .root goes: towards -side */
      .blend = 56.0f, .rest_x = -64.16739f, .rest_z = 69.54586f },
    { .file = "arcoiris_atras.mot", .env = "PES6_FLICK_BACK_MOTION", .addr = 0x0A060000u, .last = 132u, .exit = 112.0f,
      .plant = -2.0f, .settle = -1.0f, .contact = 50.0f, .touch = 50.0f, .lift = 1, .run_plain = 14u, .unit = FLICK_PITCH_ROOT,
      .turn = 175.11853f,           /* sign as its .root goes: towards +side */
      .blend = 112.0f, .rest_x = 47.26053f, .rest_z = -189.67653f },
    /* The nutmeg, PES 2021 command 0x10, types 0F/10: feint_nutmeg_0_4_000 (anim 972, standing) and
     * feintrun_nutmeg_3_4_000 (anim 982): one hit at 10, blend_start 29, end_move_angle -9.05 and -15.52. */
    { .file = "tunel_parado.mot", .env = "PES6_NUTMEG_STAND_MOTION", .addr = 0x0A090000u, .last = 60u, .exit = 58.0f,
      .plant = -2.0f, .settle = -1.0f, .contact = 20.0f, .touch = 20.0f, .pitch = 1, .lift = 0, .run_plain = 0u,
      .unit = FLICK_PITCH_ROOT, .turn = -9.05457f, .blend = 58.0f, .rest_x = 78.36281f, .rest_z = 236.09029f },
    { .file = "tunel_trote.mot", .env = "PES6_NUTMEG_RUN_MOTION", .addr = 0x0A0A0000u, .last = 60u, .exit = 58.0f,
      .plant = -2.0f, .settle = -1.0f, .contact = 20.0f, .touch = 20.0f, .pitch = 1, .lift = 0, .run_plain = 0u,
      .unit = FLICK_PITCH_ROOT, .turn = -15.51748f, .blend = 58.0f, .rest_x = 39.49099f, .rest_z = 244.29194f },
    /* The reception feints (the user's rules, docs/87): PES 2021 feint_trap_lift_0_0_000 sidemid_y0_toe (anim 8000),
     * y5_breast (7759), y4_thigh (7765) and feint_chapeau_meialua_0_3_180_sidenear_y4; one hit at 10 each. */
    { .file = "control_pie.mot", .env = "PES6_TRAP_LOW_MOTION", .addr = 0x0A0B0000u, .last = 52u, .exit = 32.0f,
      .plant = -2.0f, .settle = -1.0f, .contact = 20.0f, .touch = 20.0f, .pitch = 1, .lift = 0, .run_plain = 0u,
      .unit = FLICK_PITCH_ROOT, .turn = 92.43438f, .blend = 32.0f },
    { .file = "control_rodilla.mot", .env = "PES6_TRAP_KNEE_MOTION", .addr = 0x0A0D0000u, .last = 60u, .exit = 40.0f,
      .plant = -2.0f, .settle = -1.0f, .contact = 20.0f, .touch = 20.0f, .pitch = 1, .lift = 0, .run_plain = 0u,
      .unit = FLICK_PITCH_ROOT, .turn = 155.41657f, .blend = 40.0f },
    { .file = "sombrero_recibido.mot", .env = "PES6_TRAP_OVER_MOTION", .addr = 0x0A0E0000u, .last = 100u, .exit = 80.0f,
      .plant = -2.0f, .settle = -1.0f, .contact = 20.0f, .touch = 20.0f, .pitch = 1, .lift = 0, .run_plain = 0u,
      .unit = FLICK_PITCH_ROOT, .turn = -159.4751f, .blend = 80.0f },
};
enum { FLICK_ARCOIRIS, FLICK_DOUBLETOUCH, FLICK_DOUBLETOUCH_BASIC, FLICK_DOUBLETOUCH_STAND,
       FLICK_DOUBLETOUCH_STEP, FLICK_DOUBLETOUCH_STEP_RUN,
       FLICK_ARCOIRIS_STAND, FLICK_ARCOIRIS_FLICK, FLICK_ARCOIRIS_BACK,
       FLICK_NUTMEG_STAND, FLICK_NUTMEG_RUN,
       FLICK_TRAP_LOW, FLICK_TRAP_KNEE, FLICK_TRAP_OVER };
static int flick_is_trap(int m) { return m >= FLICK_TRAP_LOW && m <= FLICK_TRAP_OVER; }
static int flick_is_doubletouch(int m) { return m >= FLICK_DOUBLETOUCH && m <= FLICK_DOUBLETOUCH_STEP_RUN; }
static int flick_is_sole(int m) { return m == FLICK_DOUBLETOUCH_STEP || m == FLICK_DOUBLETOUCH_STEP_RUN; }
static int flick_is_nutmeg(int m) { return m == FLICK_NUTMEG_STAND || m == FLICK_NUTMEG_RUN; }
static flick_move *g_move = &g_moves[0];
static struct {
    int on, who, hopped, launched, mirror, grip;
    float ox, oy, oz;                   /* the dragged ball against the ankle that drags it */
    float reach;                        /* the sole: the furthest its boot has gone forward */
    uint16_t heading;                /* +0x26 he leaves the move with */
    float x0, z0, fx, fz, sx, sz;    /* where the move began and its axes */
    float bx0, by0, bz0;             /* the ball then */
    float px, pz;                    /* him one step before; during the move, where the hook last put him */
    float tx, tz;                    /* where he is this step */
    float rx, ry, rz, rf;            /* the carried ball the step before (against him once he grips it) and its frame */
    float sole_raw[2][3]; float sole_frame; int sole_ok; /* ultima pose cruda del pie para extrapolar flick_sole */
    float pace;                      /* his pace before the move, field units per motion frame */
    float gx, gz;                    /* what the game adds to his position after the handler */
    float adv[FLICK_LAST_MAX + 1];    /* forward travel at each motion frame, field units */
    float ritmo;                       /* PES 2021's playback rhythm of this move */
    float bsx, bsz;                    /* the ball where the last touch sends it from */
    int sprint, n1;                    /* the regate the last touch counted on: which one and the steps to its hit */
    float wx, wz;                      /* croqueta: how far he steps off the clip's way to meet the ball */
    int dash;                          /* R1 was held when the move was asked */
    int by;                            /* a reception: the passer, its last toucher up to the hit */
    int feet_ok; float foot_x[2], foot_z[2], foot_vx[2], foot_vz[2];   /* ankles and their speed last step */
} g_flick;
/* SkillClipSpec activo (opcional): se carga si existe assets/animations/feints/skillclips/<id>.json */
static skillclip_spec g_skill;
static int g_skill_ok;
static int g_skill_apply;                  /* PES6_SKILL_APPLY=1: aplica footLock/limite de destino; por defecto solo overlay */
static float g_skill_frame;
static int g_skill_debug;
static int g_skill_lock_ok[2];             /* footLock activo por pie: 0 = R (t1_12), 1 = L (t1_13) */
static float g_skill_lock_x[2], g_skill_lock_z[2];   /* ancla mundial del tobillo bloqueado, unidades de campo */
static float g_skill_off_x, g_skill_off_z; /* desplazamiento acumulado de raiz del footLock (persiste al salir) */
static float g_skill_slip;                 /* residual XZ del pie bloqueado, unidades de campo */
static float g_skill_tx, g_skill_tz;
/* Traza prelaunch de arcoiris (solo observacion; no altera el juego) */
typedef struct {
    int valid;
    float frame, snap_dist, dx, dz, dy, root_delta;
    int attach, ball_written, clip_hold, owner, last_touch, b62, b67, hopped, grip;
    char foot;
    float fl_w, fl_slip, fl_max;
    int apply;
} skill_trace_rec;
static skill_trace_rec g_trace_ring[3];
static int g_trace_n;
static int g_trace_prev_ok;
static float g_trace_pbx, g_trace_pby, g_trace_pbz, g_trace_prx, g_trace_prz;
static char g_trace_fl_foot;
static float g_trace_fl_w, g_trace_fl_slip, g_trace_fl_max;
static int flick_trace_clip(void) {
    return g_move == &g_moves[FLICK_ARCOIRIS] || g_move == &g_moves[FLICK_ARCOIRIS_STAND] ||
           g_move == &g_moves[FLICK_ARCOIRIS_FLICK] || g_move == &g_moves[FLICK_ARCOIRIS_BACK];
}
static void flick_trace_record(uint32_t ch, float frame, int ball_written) {
    if (!flick_trace_clip()) return;
    const uint32_t b = psp_read32(PES6_BALL_PTR);
    const float unit = 13465.0f / 52.5f;
    const float bx = b ? psp_read_f32(b + 0x10u) : 0.0f;
    const float by = b ? psp_read_f32(b + 0x14u) : 0.0f;
    const float bz = b ? psp_read_f32(b + 0x18u) : 0.0f;
    const float rx = psp_read_f32(ch + 0xE0u), rz = psp_read_f32(ch + 0xE8u);
    skill_trace_rec r;
    memset(&r, 0, sizeof r);
    r.valid = 1;
    r.frame = frame;
    if (g_trace_prev_ok) {
        r.dx = (bx - g_trace_pbx) / unit;
        r.dy = (by - g_trace_pby) / unit;
        r.dz = (bz - g_trace_pbz) / unit;
        r.snap_dist = hypotf(r.dx, r.dz);
        r.root_delta = hypotf(rx - g_trace_prx, rz - g_trace_prz) / unit;
    }
    g_trace_pbx = bx; g_trace_pby = by; g_trace_pbz = bz;
    g_trace_prx = rx; g_trace_prz = rz;
    g_trace_prev_ok = 1;
    r.owner = b ? (int)psp_read8(PES6_BALL_OWNER) : 0;
    r.last_touch = (int)psp_read8(PES6_LAST_TOUCH);
    r.b62 = b ? (int)psp_read8(b + 0x62u) : 0;
    r.b67 = b ? (int)psp_read8(b + 0x67u) : 0;
    r.attach = (r.owner == g_flick.who && !g_flick.launched) ? 1 : 0;
    r.ball_written = ball_written ? 1 : 0;
    r.clip_hold = (g_move->lift && !g_flick.launched) ? 1 : 0;
    r.hopped = g_flick.hopped ? 1 : 0;
    r.grip = g_flick.grip;
    r.foot = g_trace_fl_foot ? g_trace_fl_foot : '-';
    r.fl_w = g_trace_fl_w;
    r.fl_slip = g_trace_fl_slip;
    r.fl_max = g_trace_fl_max;
    r.apply = g_skill_apply ? 1 : 0;
    if (g_trace_n < 3) g_trace_ring[g_trace_n++] = r;
    else { g_trace_ring[0] = g_trace_ring[1]; g_trace_ring[1] = g_trace_ring[2]; g_trace_ring[2] = r; }
}
static void flick_trace_dump(void) {
    if (!flick_trace_clip()) return;
    for (int i = 0; i < g_trace_n; i++) {
        const skill_trace_rec *r = &g_trace_ring[i];
        if (!r->valid) continue;
        fprintf(stderr, "[skill] prelaunch %s f=%.0f snap_dist=%.4f dx=%.4f dz=%.4f dy=%.4f "
                        "root_delta=%.4f attach=%d ball_written=%d clip_hold=%d owner=%d last_touch=%d "
                        "b62=%d b67=%d hopped=%d grip=%d footLock=%c w=%.2f slip=%.3f max=%.3f apply=%d\n",
                g_move->file, r->frame, r->snap_dist, r->dx, r->dz, r->dy, r->root_delta,
                r->attach, r->ball_written, r->clip_hold, r->owner, r->last_touch, r->b62, r->b67,
                r->hopped, r->grip, r->foot, r->fl_w, r->fl_slip, r->fl_max, r->apply);
    }
}
static const char *const k_skill_ids[14] = {
    "arcoiris", "doble_toque", "doble_toque_basico", "doble_toque_parado", "doble_toque_salto",
    "doble_toque_salto_trote", "arcoiris_parado", "arcoiris_flick", "arcoiris_atras",
    "tunel_parado", "tunel_trote", "control_pie", "control_rodilla", "sombrero_recibido"
};
/* Each move's tables beside its .mot: ".root" the clip's root on the pitch (motion frame, forward, side, model units);
 * ".ball" the clip's ball on the contact keys (frame side up forward, up negative), in the motion's model space or, for the
 * double touches, on the pitch (anim_infos hit_data ball_pos);
 * ".foot" (optional) the support foot's ankle before the grip (frame, side, forward from the root). Frames in 1/60 s. */
#define FLICK_FOOT_CLEAR 69.0f       /* ball radius + half a boot, model units */

static void skill_end(void) {
    g_skill_ok = 0;
    g_skill_apply = 0;
    for (int i = 0; i < 2; i++) { g_skill_lock_ok[i] = 0; g_skill_lock_x[i] = g_skill_lock_z[i] = 0.0f; }
    g_skill_off_x = g_skill_off_z = 0.0f;
    g_skill_slip = 0.0f;
    g_trace_n = 0;
    g_trace_prev_ok = 0;
    g_trace_pbx = g_trace_pby = g_trace_pbz = g_trace_prx = g_trace_prz = 0.0f;
    g_trace_fl_foot = '-';
    g_trace_fl_w = g_trace_fl_slip = g_trace_fl_max = 0.0f;
    skillclip_debug_clear();
}

static void skill_begin(int move) {
    skill_end();
    const char *dis = getenv("PES6_SKILL");
    if (dis && *dis && *dis == '0') return;
    const char *dbg = getenv("PES6_SKILL_DEBUG");
    g_skill_debug = dbg && *dbg && *dbg != '0';
    const char *apply = getenv("PES6_SKILL_APPLY");
    g_skill_apply = apply && *apply && *apply != '0';
    char path[1024];
    const char *dir = getenv("PES6_SKILLCLIPS");
    if (dir && *dir) snprintf(path, sizeof path, "%s/%s.json", dir, k_skill_ids[move]);
    else {
        const char *root = psp_io_root();
        snprintf(path, sizeof path, "%s/assets/animations/feints/skillclips/%s.json",
                 root && *root ? root : ".", k_skill_ids[move]);
    }
    if (skillclip_load(&g_skill, path) == 0) {
        g_skill_ok = 1;
        if (g_skill_debug) fprintf(stderr, "[skill] %s cargado: %d contactos, snap %.2f m\n",
                                   g_skill.id, g_skill.n_contacts, g_skill.ball.max_snap_distance);
    }
}

static int flick_motion_load(flick_move *m) {
    if (!m->state) {
        m->state = -1;
        /* the move's variable, else the game folder's assets/animations/feints/ (the tables sit beside the .mot) */
        char found[1024];
        const char *path = getenv(m->env), *root = psp_io_root();
        if (!path || !*path) {
            snprintf(found, sizeof found, "%s/assets/animations/feints/%s", root && *root ? root : ".", m->file);
            path = found;
        }
        FILE *fp = fopen(path, "rb");
        if (fp) {
            char table[1100];
            snprintf(table, sizeof table, "%s.ball", path);
            FILE *tb = fopen(table, "r");
            while (tb && m->keys < 8 && fscanf(tb, "%f %f %f %f", &m->ball[m->keys].t, &m->ball[m->keys].x,
                                               &m->ball[m->keys].y, &m->ball[m->keys].z) == 4) m->keys++;
            if (tb) fclose(tb);
            snprintf(table, sizeof table, "%s.foot", path);
            tb = fopen(table, "r");
            while (tb && m->feet < 16 && fscanf(tb, "%f %f %f", &m->foot[m->feet].t, &m->foot[m->feet].side,
                                                &m->foot[m->feet].fwd) == 3) m->feet++;
            if (tb) fclose(tb);
            /* hit_data de PES 2021 (.hit): frame_30 frame_60 bone_id ox oy oz root_fin_x root_fin_z (offset local P6M en m) */
            snprintf(table, sizeof table, "%s.hit", path);
            tb = fopen(table, "r");
            if (tb) {
                char line[256];
                while (m->hits < 8 && fgets(line, sizeof line, tb)) {
                    if (line[0] == '#' || line[0] == '\n') continue;
                    float f30, f60, ox, oy, oz, rx, rz; int bone;
                    if (sscanf(line, "%f %f %d %f %f %f %f %f", &f30, &f60, &bone, &ox, &oy, &oz, &rx, &rz) == 8) {
                        m->hit[m->hits].f30 = f30; m->hit[m->hits].f60 = f60; m->hit[m->hits].bone = bone;
                        m->hit[m->hits].ox = ox; m->hit[m->hits].oy = oy; m->hit[m->hits].oz = oz;
                        m->hit[m->hits].rx = rx; m->hit[m->hits].rz = rz;
                        m->hits++;
                    }
                }
                fclose(tb);
            }
            snprintf(table, sizeof table, "%s.root", path);
            tb = fopen(table, "r");
            while (tb && m->roots < 80 && fscanf(tb, "%f %f %f", &m->root[m->roots].t, &m->root[m->roots].adv,
                                                 &m->root[m->roots].lat) == 3) m->roots++;
            if (tb) fclose(tb);
            int c, n = 0;
            while (n < 0x10000 && (c = fgetc(fp)) != EOF) psp_write8(m->addr + (uint32_t)n++, (uint8_t)c);
            fclose(fp);
            if (n > 0x38 && psp_read32(m->addr + 0x1Cu) == 0x20011119u) m->state = 1;
            if (m->hits > 0) fprintf(stderr, "[flick] %s hit_data=%d\n", m->file, m->hits);
        }
    }
    return m->state > 0;
}

/* The move runs as one of the game's own (state 0x40, substate 1): its handler moves the player, advances the
 * motion and calls the touch when the ball is within reach. The port only picks the motion, gives the touch its
 * lift on the clip's contact frame and puts the motion table back afterwards. */
#define FLICK_STATE         0x40u

static int flick_height(const pes6_sheet *sheet) {      /* cm: database record byte +0x58, as the option file */
    const pes6_db_player *db = pes6_db_player_at(sheet->db_id);
    return db ? (((const uint8_t *)db)[0x58] & 0x3F) + 148 : 180;
}
/* PES 2021's playback rhythm (0x1407d72c0; docs/87 s.7): 0.99375 + 0.75 * R(c) * 0.175 + 0.1 * a^2, a = (h - 40) / 59.
 * h is its attribute 0x17, here Dribble speed (user's decision). c is its body scale, clamped like the height; PES 6 has
 * no such value, the port takes height / 180. R: table 0x1425e3790. */
static float flick_height_rate(const pes6_sheet *sheet) {
    static const float r[31] = { 1.0f, .965f, .935f, .9f, .865f, .835f, .8f, .765f, .735f, .7f, .665f, .635f, .6f, .565f, .535f,
                                 .5f, .465f, .435f, .4f, .365f, .335f, .3f, .265f, .235f, .2f, .165f, .135f, .1f, .065f, .035f, 0.0f };
    const float c = (float)flick_height(sheet) / 180.0f;
    const float k = c <= 0.9166f ? 0.0f : c >= 1.0833f ? 1.0f : (c - 0.9166f) / 0.1667f;
    const int i = (int)(k * 30.0f);
    return r[i > 30 ? 30 : i];
}
static float flick_ritmo(const pes6_sheet *sheet) {
    if (!sheet) return 1.0f;
    const float a = fminf(1.0f, fmaxf(0.0f, ((float)pes6_attr(sheet->base_attr, PES6_ATTR_DRIBBLE_SPEED) - 40.0f) / 59.0f));
    return 0.99375f + 0.75f * flick_height_rate(sheet) * 0.175f + 0.1f * a * a;
}
/* Motion frames one simulation step moves his move by. */
static float flick_rate(void) {
    const float ritmo = g_skill_ok ? skillclip_clamp_play_rate(&g_skill, g_flick.ritmo) : g_flick.ritmo;
    return 2.0f * pes6_step_30() * ritmo;
}

/* Forward and side of the clip's root at a motion frame, field units. */
static void flick_clip_root(float frame, float *adv, float *lat) {
    *adv = *lat = 0.0f;
    if (g_move->roots < 2) return;
    int i = 1;
    while (i < g_move->roots - 1 && frame > g_move->root[i].t) i++;
    const float k = fminf(1.0f, (frame - g_move->root[i - 1].t) / (g_move->root[i].t - g_move->root[i - 1].t));
    *adv = (g_move->root[i - 1].adv + (g_move->root[i].adv - g_move->root[i - 1].adv) * k) * g_move->unit;
    *lat = (g_move->root[i - 1].lat + (g_move->root[i].lat - g_move->root[i - 1].lat) * k) * g_move->unit;
}
/* His travel for this move: the pace he came with (field units per motion frame), then the clip's. */
static void flick_travel(float pace) {
    g_flick.pace = pace;
    float a0, a1, lat;
    g_flick.adv[0] = 0.0f;
    flick_clip_root(0.0f, &a0, &lat);
    for (unsigned i = 0; i < g_move->last; i++) {
        const float mid = (float)i + 0.5f;
        const float w = fmaxf(0.0f, fminf(1.0f, (g_move->settle - mid) / (g_move->settle - g_move->plant)));
        flick_clip_root((float)(i + 1u), &a1, &lat);
        g_flick.adv[i + 1u] = g_flick.adv[i] + w * pace + (1.0f - w) * (a1 - a0);
        a0 = a1;
    }
}
/* Where he is at a motion frame; once out of the move he is back at the pace he came with. */
static void flick_root(float frame, float *adv, float *lat) {
    float unused;
    flick_clip_root(frame, &unused, lat);
    const unsigned i = frame >= (float)(g_move->last - 1u) ? g_move->last - 1u : frame > 0.0f ? (unsigned)frame : 0u;
    *adv = g_flick.adv[i] + (g_flick.adv[i + 1u] - g_flick.adv[i]) * (frame - (float)i);
    if (frame > g_move->exit) *adv = g_flick.adv[(unsigned)g_move->exit] + g_flick.pace * (frame - g_move->exit);
}

/* His average clip speed from a motion frame to the exit, in the game's speed units (x256 per step). */
static uint32_t flick_clip_speed(float frame) {
    float a0, l0, a1, l1;
    flick_root(frame, &a0, &l0);
    flick_root(g_move->exit, &a1, &l1);
    const float ticks = fmaxf(1.0f, (g_move->exit - frame) / flick_rate());
    return (uint32_t)lroundf(hypotf(a1 - a0, l1 - l0) / ticks * 256.0f);
}


/* A wait given in 30 Hz steps, in steps of the match being played. */
static uint32_t flick_steps(uint32_t at30) { return pes6_match_at_60 ? 2u * at30 : at30; }

/* Puts every loaded clip under its id, only in play and in replays (a replay may show any). The numbers are empty in
 * the match's table, but not the port's to hold: in the scenes (a card, say) they are left as the game has them, or
 * players and referee there play the feint clips. A number someone else filled is never written over. */
static void flick_table_set(void) {
    const uint32_t tab = psp_read32(FLICK_MOTION_TABLE);
    if (!tab) return;
    const int ours_now = (pes6_phase(0) == 4 && pes6_phase(1) == 1) || psp_read32(PES6_REPLAY_ON) != 0u;
    const uint32_t events = psp_read32(tab + 4u + 4u * FLICK_EVENTS_LIKE);
    for (uint32_t i = 0; i < sizeof g_moves / sizeof g_moves[0]; i++) {
        if (!flick_motion_load(&g_moves[i])) continue;
        const uint32_t id = FLICK_MOTION_ID + i, now = psp_read32(tab + 6028u + 4u * id);
        if (now && now != g_moves[i].addr) continue;                  /* the game's */
        if (!ours_now && !now) continue;
        psp_write32(tab + 4u + 4u * id, ours_now ? events : 0u);
        psp_write32(tab + 6028u + 4u * id, ours_now ? g_moves[i].addr : 0u);
        psp_write32(tab + 12248u + 4u * id, ours_now ? g_moves[i].last : 0u);
    }
}
static void flick_restore(void) { g_flick.on = 0; skill_end(); }

/* Turns a clip's root (quaternion and place, the first 20 bytes of each 164-byte key) about the vertical by `deg`,
 * keeping the bytes it had. */
static void flick_turn_keys(uint32_t clip, unsigned keys, float deg, uint8_t kept[][20]) {
    const float a = deg * (3.14159265f / 180.0f), s = sinf(a * 0.5f), c = cosf(a * 0.5f);
    for (unsigned k = 0; k < keys; k++) {
        const uint32_t at = clip + 0x38u + 164u * k;
        for (unsigned i = 0; i < 20u; i++) kept[k][i] = psp_read8(at + i);
        float q[4];
        for (unsigned i = 0; i < 4u; i++) q[i] = (float)(int16_t)psp_read16(at + 2u * i);
        const float t[4] = { c * q[0] + s * q[2], c * q[1] + s * q[3], c * q[2] - s * q[0], c * q[3] - s * q[1] };
        for (unsigned i = 0; i < 4u; i++)
            psp_write16(at + 2u * i, (uint16_t)(int16_t)lroundf(fminf(32767.0f, fmaxf(-32767.0f, t[i]))));
        const float x = psp_read_f32(at + 8u), z = psp_read_f32(at + 16u);
        psp_write_f32(at + 8u, cosf(a) * x + sinf(a) * z);
        psp_write_f32(at + 16u, cosf(a) * z - sinf(a) * x);
    }
}

/* The game blends a change of motion only for a player within 128 px of the middle of the screen (0x088E4F00); a
 * flick's first pose then jumped in one frame. Into and out of a flick it blends wherever he is. */
#define POSE_BLEND_ALWAYS 0x08A3D3BCu
static void flick_pose_build(void) {
    const uint32_t an = psp_read32(psp_cpu.r[4] + 4u);
    const uint32_t now = psp_read16(an + 0x30u) - FLICK_MOTION_ID, was = psp_read16(an + 0x3Cu) - FLICK_MOTION_ID;
    const uint32_t clips = sizeof g_moves / sizeof g_moves[0];
    if (now >= clips && was >= clips) { psp_orig_chara_pose_build(); return; }
    /* Out of a clip that turns him right round (the sombrero), his facing has already taken the turn while the pose blended from, the last one
     * drawn, has not: the body went round a second time. On that first build the game is made to decode the clip's
     * last pose again (+0x4D off and the buffer's motion forgotten, 0x088E4F84..90) with its root turned back. */
    const flick_move *from = now >= clips && was < clips && was != FLICK_ARCOIRIS && fabsf(g_moves[was].turn) > 90.0f
                             ? &g_moves[was] : NULL;
    static uint8_t kept[80][20]; uint8_t snapshot = 0;
    unsigned keys = 0;
    if (from) {
        const uint32_t obj = psp_read32(psp_read32(an) + 16u);
        const uint32_t buf = psp_read32(psp_read32(obj + 12u) + 4u + (psp_read8(obj + 9u) == 0 ? 8u : 0u));
        if (psp_read32(buf + 4u) == from->addr + 0x1Cu && from->last / 2.0f < 80.0f) {
            keys = (unsigned)(from->last / 2.0f) + 1u;
            snapshot = psp_read8(an + 0x4Du);
            psp_write8(an + 0x4Du, 0);
            psp_write32(buf + 4u, 0);
            flick_turn_keys(from->addr, keys, -from->turn, kept);
            /* it also swings the drawn facing over from the one it kept (+0x44) as the blend advances (0x088E5110) */
            psp_write16(an + 0x44u, psp_read16(psp_cpu.r[4] + 0x26u));
        }
    }
    const uint32_t old = psp_read32(POSE_BLEND_ALWAYS);
    psp_write32(POSE_BLEND_ALWAYS, 1u);
    psp_orig_chara_pose_build();
    psp_write32(POSE_BLEND_ALWAYS, old);
    if (keys) {
        psp_write8(an + 0x4Du, snapshot);
        for (unsigned k = 0; k < keys; k++)
            for (unsigned i = 0; i < 20u; i++) psp_write8(from->addr + 0x38u + 164u * k + i, kept[k][i]);
    }
}

/* The game's own change of motion (anim_blend_to), over the 8 frames its moves use. */
static void flick_blend_to(uint32_t an, uint32_t motion, uint32_t frame, int mirror) {
    const psp_cpu_state saved = psp_cpu;
    psp_cpu.r[4] = an; psp_cpu.r[5] = motion; psp_cpu.r[6] = frame; psp_cpu.r[7] = 8;
    psp_dispatch(0x088840A0u);
    psp_cpu = saved;
    psp_write8(an + 0x2Du, (uint8_t)mirror);
}
/* The regate PES 2021 adds to a feint's last touch, at its hit (frame 10): its root and ball there, cm. 590
 * (dribblerun_3_3_000_mid_out_ver2), or sprinting 4286 (record 4269 of HitData.bin). */
typedef struct { float rx, rz, bx, bz; } flick_regate;
static flick_regate flick_regate_of(int sprint) {
    return sprint ? (flick_regate){ -7.992f, 236.401f, -17.161f, 296.08f }
                  : (flick_regate){ 7.20813f, 147.96935f, 0.0f, 189.55009f };
}
static int flick_ball_lost(void);
static int flick_regate_frames(const pes6_sheet *sheet, int sprint);
/* The move carried him by writing his position, so the game's own speed (+0x1C: field units x 256 a step) is still the
 * one he went in with, none if he stood. PES 2021's last touch counts on him playing the regate next, up to its hit:
 * what is left of this clip up to blend_start, then n1 steps over which the regate's root covers its distance. He
 * goes at that pace for that long, while he stays free and the ball is still his. */
static struct { int who, left; uint32_t speed; } g_regate;
static void flick_regate_start(uint32_t ch) {
    const pes6_sheet *sheet = pes6_chara_sheet(pes6_chara_at(g_flick.who));
    if (!sheet || !g_flick.n1 || g_move == &g_moves[FLICK_ARCOIRIS]) return;   /* the running one keeps his run's speed */
    if (flick_ball_lost()) return;                                           /* the rival owns it: no exit run */
    const flick_regate r = flick_regate_of(g_flick.sprint);
    const float held = fminf(1.0833f, fmaxf(0.9166f, (float)flick_height(sheet) / 180.0f));
    const float step = hypotf(r.rx, r.rz) * 0.01f * held * (13465.0f / 52.5f) / (float)g_flick.n1;
    const float tail = fmaxf(0.0f, g_move->blend - g_move->exit) / g_flick.ritmo;
    g_regate.who = g_flick.who;
    g_regate.left = g_flick.n1 + (int)(tail + 0.5f);
    g_regate.speed = (uint32_t)(step * 256.0f);
    psp_write32(ch + 0x1Cu, g_regate.speed);
    fprintf(stderr, "[flick] regate %.2f m/s for %d steps\n", step * 60.0f / (13465.0f / 52.5f), g_regate.left);
}
static void flick_regate_step(void) {
    if (!g_regate.left || pes6_paused()) return;
    const uint32_t ch = PES6_PLAYERS + (uint32_t)g_regate.who * PES6_PLAYER_SIZE;
    const int state = psp_read8(ch + PES6_PLAYER_STATE);
    if (pes6_phase(0) != 4 || pes6_phase(1) != 1 || psp_read8(PES6_LAST_TOUCH) != g_regate.who ||
        !(state == 0x01 || state == 0x02 || state == 0x13 || state == 0x19)) { g_regate.left = 0; return; }
    g_regate.left--;
    psp_write32(ch + 0x1Cu, g_regate.speed);
}

/* Another player has touched or holds the ball: the move no longer owns it. The game's own feints go on
 * animating while the rival takes the ball (docs/87 rule 4); our scripted touches must stop at once and the
 * player goes back to the game (no heading or exit regate forced, no ball write). */
static int flick_ball_lost(void) {
    const uint8_t last = psp_read8(PES6_LAST_TOUCH), holder = psp_read8(PES6_BALL_OWNER);
    if (flick_is_trap((int)(g_move - g_moves)) && !g_flick.launched && (!last || last == g_flick.by)) return holder && holder != g_flick.who;
    return last != g_flick.who || (holder && holder != g_flick.who);
}

static void flick_watch(void) {
    flick_regate_step();
    flick_table_set();
    if (pes6_paused() || !g_flick.on) return;
    const uint32_t ch = PES6_PLAYERS + (uint32_t)g_flick.who * PES6_PLAYER_SIZE, an = psp_read32(ch + 4u);
    const int ours = psp_read32(an + 4u) == g_move->addr && psp_read8(ch + PES6_PLAYER_STATE) == FLICK_STATE;
    if (pes6_phase(0) != 4 || pes6_phase(1) != 1 || !ours) {       /* the game took him: his state stays */
        psp_write_f32(an + 0x28u, 1.0f);
        flick_restore();
        return;
    }
    if (flick_ball_lost()) {                                       /* the rival took it: release him to the game */
        fprintf(stderr, "[flick] taken from player %d at frame %.0f (last %u holder %u)\n", g_flick.who,
                psp_read_f32(an + 0x38u), (unsigned)psp_read8(PES6_LAST_TOUCH), (unsigned)psp_read8(PES6_BALL_OWNER));
        psp_write8(ch + PES6_PLAYER_STATE, 0x13u);
        psp_write16(ch + 0x18u, 0);
        psp_write_f32(an + 0x28u, 1.0f);
        flick_blend_to(an, FLICK_RUN_MOTION, g_flick.mirror ? 14u - g_move->run_plain : g_move->run_plain, 0);
        flick_restore();
        return;
    }
    if (psp_read_f32(an + 0x38u) >= g_move->exit) {                /* out as the game's moves do */
        if (g_move != &g_moves[FLICK_ARCOIRIS]) {    /* +0x28: the way he is turning to; an old one bent his run */
            psp_write16(ch + 0x26u, g_flick.heading);
            psp_write16(ch + 0x28u, g_flick.heading);
        }
        psp_write8(ch + PES6_PLAYER_STATE, 0x13u);
        psp_write16(ch + 0x18u, 0);
        flick_regate_start(ch);
        psp_write_f32(an + 0x28u, 1.0f);
        flick_blend_to(an, FLICK_RUN_MOTION, g_flick.mirror ? 14u - g_move->run_plain : g_move->run_plain, 0);
        flick_restore();
    }
}

static void flick_axes(uint32_t ch, float *fx, float *fz, float *sx, float *sz);
static int flick_ankles(float out[2][3]);
static int flick_boot_on_ball(void);
static void flick_predict(void);
static int flick_height(const pes6_sheet *sheet);
static float g_toe[2][2], g_toe_y[2];                        /* where each boot points: on the grass, and down */
/* PES 2021's second hit of the croqueta has the ball 18 cm from the ankle (hit_data: 17 ahead, 6 across). */
#define DT_TOE (16.0f * 13465.0f / 52.5f / 100.0f)       /* ankle bone to the boot's tip */
#define DT_HIT_REACH (14.0f * 13465.0f / 52.5f / 100.0f) /* the ball's radius and the boot's half width */
#define DT_HIT_WAIT 8.0f                              /* clip frames at most */

/* The trot croqueta (doble_toque.mot) plays as PES 2021 has it (the user's rule, 2026-12-29): the man takes the clip's
 * own travel, with no step added towards the ball; the first boot that meets it is the first hit. The values below were
 * measured in game on its drawn boots, on a man of DT_SECOND_CM. */
#define DT_SECOND_CM    188.0f
/* And where the other boot takes it: PES 2021's vector runs behind that boot on the port's body, so the ball is sent to
 * where the boot is on frame DT_SECOND_FRAME (cm from where the clip has him), still forward and across at once. */
#define DT_SECOND_SIDE  44.0f
#define DT_SECOND_FWD   28.0f
#define DT_SECOND_FRAME 31.0f

/* The distance from the ball's centre to a boot, the segment from the ankle to its tip, height included. */
static float flick_boot_gap(const float a[3], int k) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    const float d[3] = { g_toe[k][0], g_toe_y[k], g_toe[k][1] };
    const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(len > 0.0f)) return INFINITY;
    const float v[3] = { psp_read_f32(ball + 0x10u) - a[0], psp_read_f32(ball + 0x14u) - a[1], psp_read_f32(ball + 0x18u) - a[2] };
    const float t = fminf(DT_TOE, fmaxf(0.0f, (v[0] * d[0] + v[1] * d[1] + v[2] * d[2]) / len));
    const float ex = v[0] - t * d[0] / len, ey = v[1] - t * d[1] / len, ez = v[2] - t * d[2] / len;
    return sqrtf(ex * ex + ey * ey + ez * ez);
}

/* The trot croqueta's clip is played as it is, with no step added to the man. PES 6's jog ball runs ahead of it, so
 * the order slows the ball down to his feet (the user's rule, 2026-12-29): it rolls, in the game's own physics, to
 * where the first boot is on frame DT_FIRST_FRAME. Cm from where the clip has him, measured in game on the drawn boots
 * of a man of DT_SECOND_CM. */
#define DT_FIRST_SIDE  (-32.0f)
#define DT_FIRST_FWD   22.0f
#define DT_FIRST_FRAME 25.3f
static void flick_roll(uint32_t ball, float tx, float tz, int steps);

/* Asked again on every step up to the hit: the ball is only sent again if its path no longer ends there (the game
 * touched it), and it is left free for a rival to take. */
static void flick_brake(float frame) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    const pes6_sheet *sheet = pes6_chara_sheet(pes6_chara_at(g_flick.who));
    const int n = (int)lroundf((DT_FIRST_FRAME - frame) / flick_rate());
    if (!ball || n < 2 || n > 224) return;
    const float c = (sheet ? (float)flick_height(sheet) : DT_SECOND_CM) / DT_SECOND_CM * (13465.0f / 52.5f) / 100.0f;
    float adv, lat;
    flick_root(DT_FIRST_FRAME, &adv, &lat);
    const float tx = g_flick.x0 + g_flick.fx * adv + g_flick.sx * lat + c * (DT_FIRST_SIDE * g_flick.sx + DT_FIRST_FWD * g_flick.fx);
    const float tz = g_flick.z0 + g_flick.fz * adv + g_flick.sz * lat + c * (DT_FIRST_SIDE * g_flick.sz + DT_FIRST_FWD * g_flick.fz);
    flick_predict();
    if (hypotf(psp_read_f32(ball + 0x47Cu + 4u * (uint32_t)(n - 1)) - tx,
               psp_read_f32(ball + 0xB7Cu + 4u * (uint32_t)(n - 1)) - tz) <= 0.04f * (13465.0f / 52.5f)) return;
    flick_roll(ball, tx, tz, n);
    psp_write8(ball + 0x67u, 0);
}

static void flick_start(int who, int mirror, int move) {
    if (g_flick.on || !flick_motion_load(&g_moves[move])) return;
    g_move = &g_moves[move];
    skill_begin(move);
    g_skill_frame = g_move->from;
    const uint32_t ch = PES6_PLAYERS + (uint32_t)who * PES6_PLAYER_SIZE;
    const uint32_t an = psp_read32(ch + 4u);
    flick_table_set();
    if (psp_read32(psp_read32(FLICK_MOTION_TABLE) + 6028u + 4u * (FLICK_MOTION_ID + (uint32_t)move)) != g_move->addr) return;
    flick_blend_to(an, FLICK_MOTION_ID + (uint32_t)move, (uint32_t)g_move->from, mirror);   /* the clips are right-footed */
    g_flick.mirror = mirror;
    {                                                        /* the side axis is a turn clockwise: angles go down */
        const int turn = (int)lroundf(g_move->turn * (65536.0f / 360.0f));
        g_flick.heading = (uint16_t)(psp_read16(ch + 0x26u) + (mirror ? turn : -turn));
    }
    psp_write8(ch + PES6_PLAYER_STATE, FLICK_STATE);
    psp_write16(ch + 0x18u, 1);
    g_flick.who = who;
    g_flick.by = psp_read8(PES6_LAST_TOUCH);
    g_flick.launched = 0;
    g_flick.n1 = 0;
    g_flick.ritmo = flick_ritmo(pes6_chara_sheet(pes6_chara_at(who)));
    /* The croqueta plays the same whatever his Dribble Speed (the user's rule, 2026-12-29): only his height, as PES 2021
     * has it, is left in its rhythm. */
    if (flick_is_doubletouch(move)) {
        const pes6_sheet *sheet = pes6_chara_sheet(pes6_chara_at(who));
        g_flick.ritmo = sheet ? 0.99375f + 0.75f * flick_height_rate(sheet) * 0.175f : 1.0f;
    }
    fprintf(stderr, "[flick] rhythm %.3f\n", g_flick.ritmo);
    g_flick.hopped = 0;
    g_flick.grip = -1;
    g_flick.sole_ok = 0;
    g_flick.sole_frame = -1.0f;
    g_flick.feet_ok = 0;
    g_flick.dash = (psp_read32(ch + 0xB0u) & 0x800u) != 0;
    g_flick.rf = -1.0f;
    {
        const uint32_t ball = psp_read32(PES6_BALL_PTR);
        const float x = psp_read_f32(ch + 0xE0u), z = psp_read_f32(ch + 0xE8u);
        flick_axes(ch, &g_flick.fx, &g_flick.fz, &g_flick.sx, &g_flick.sz);
        if (mirror) { g_flick.sx = -g_flick.sx; g_flick.sz = -g_flick.sz; }
        g_flick.x0 = x; g_flick.z0 = z;
        /* one step moves the motion by the +0x28 frames set above */
        g_flick.gx = x - g_flick.px; g_flick.gz = z - g_flick.pz;
        flick_travel((g_flick.gx * g_flick.fx + g_flick.gz * g_flick.fz) / flick_rate());
        g_flick.tx = x; g_flick.tz = z;
        if (g_move->from > 0.0f) {      /* the clip's travel counts from where he is at that frame */
            float adv, lat;
            flick_root(g_move->from, &adv, &lat);
            g_flick.x0 = x - g_flick.fx * adv - g_flick.sx * lat;
            g_flick.z0 = z - g_flick.fz * adv - g_flick.sz * lat;
        }
        g_flick.px = x - g_flick.gx; g_flick.pz = z - g_flick.gz;
        g_flick.bx0 = psp_read_f32(ball + 0x10u);
        g_flick.by0 = psp_read_f32(ball + 0x14u);
        g_flick.bz0 = psp_read_f32(ball + 0x18u);
        /* The croqueta does not take the ball to the boot: he steps so that the clip's first hit falls where the ball
         * will be at that frame (the game's own prediction). */
        g_flick.wx = g_flick.wz = 0.0f;
        if (g_move->pitch && move != FLICK_DOUBLETOUCH &&
            (g_move->keys > 1 || flick_is_nutmeg(move) || flick_is_trap(move))) {
            int n = (int)lroundf((g_move->ball[0].t - g_move->from) / flick_rate());
            n = n < 1 ? 1 : n > 224 ? 224 : n;
            const float kx = g_move->ball[0].x * g_move->unit, kz = g_move->ball[0].z * g_move->unit;
            g_flick.wx = psp_read_f32(ball + 0x47Cu + 4u * (uint32_t)(n - 1)) - (g_flick.x0 + kx * g_flick.sx + kz * g_flick.fx);
            g_flick.wz = psp_read_f32(ball + 0xB7Cu + 4u * (uint32_t)(n - 1)) - (g_flick.z0 + kx * g_flick.sz + kz * g_flick.fz);
            fprintf(stderr, "[flick] steps to the ball %.2f m\n", hypotf(g_flick.wx, g_flick.wz) / (13465.0f / 52.5f));
        }
        if (move == FLICK_ARCOIRIS_BACK && g_move->keys > 1) {   /* the same for the sombrero: its ball lies where it is */
            float adv, lat;
            flick_root(g_move->ball[0].t, &adv, &lat);
            const float kx = lat + g_move->ball[0].x * FLICK_MODEL_SCALE, kz = adv + g_move->ball[0].z * FLICK_MODEL_SCALE;
            g_flick.wx = g_flick.bx0 - (x + kx * g_flick.sx + kz * g_flick.fx);
            g_flick.wz = g_flick.bz0 - (z + kx * g_flick.sz + kz * g_flick.fz);
            fprintf(stderr, "[flick] steps to the ball %.2f m\n", hypotf(g_flick.wx, g_flick.wz) / (13465.0f / 52.5f));
        }
    }
    g_flick.on = 1;
}

/* The player's forward and side axes on the pitch (+0x26, u16 angle). The drawn body's model x goes to the side
 * axis and model z to the forward one (checked against the drawn ball). */
static void flick_axes(uint32_t ch, float *fx, float *fz, float *sx, float *sz) {
    const float a = (float)psp_read16(ch + 0x26u) * (6.2831853f / 65536.0f);
    *fx = cosf(a); *fz = -sinf(a); *sx = sinf(a); *sz = cosf(a);
}

static void flick_predict(void) {
    psp_cpu.r[4] = psp_read8(0x08A2FEF4u);
    psp_dispatch(0x088EEF54u);                               /* the flight the other players read */
}

/* The spin PES 2021 gives a feint's last touch (0x14086c100, command type 6): 2 turns a second, topspin, on a ball of
 * radius 0.108686 m; in the units of the ball's +0x74 (those of its rolling speed, +0x50). */
static uint32_t flick_spin(void) {
    const float dt = psp_read_f32(psp_read32(PES6_MOTION_TABLE)), a_second = 60.0f / (2.0f * pes6_step_30());
    return (uint32_t)(2.0f * 6.2831853f * 0.108686f * (13465.0f / 52.5f) / a_second * 256.0f / dt);
}

/* The backward sombrero's flight to the second hit, from where the lifting foot lets go of it: as PES 2021 orders it
 * (0x1407df5e0, by the clip's ball displacement in the frames left), in the port's ball physics. */
/* The sombrero's second touch, on the boot (the user's exception, 2026-12-25): PES 2021's key leaves the ball over the
 * shin, so it is met on the instep of the right foot, further forward and a little lower. Model units, up negative. */
#define SOMBRERO_INSTEP_FWD 130.0f
#define SOMBRERO_INSTEP_Y  (-255.0f)
static void flick_hop(float frame) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    const float dt = psp_read_f32(psp_read32(PES6_MOTION_TABLE));
    const float drag = psp_read_f32(0x08A2F404u);
    if (!ball || g_flick.hopped || !(dt > 0.0f) || !(drag > 0.0f)) return;
    const int steps = (int)lroundf((g_move->touch - frame) / flick_rate());
    float adv, lat;
    const int end = g_move->keys - 1;
    flick_root(g_move->ball[end].t, &adv, &lat);
    const float kx = lat + g_move->ball[end].x * FLICK_MODEL_SCALE, kz = adv + (g_move->ball[end].z + SOMBRERO_INSTEP_FWD) * FLICK_MODEL_SCALE;
    const float dx = g_flick.x0 + g_flick.wx + kx * g_flick.sx + kz * g_flick.fx - psp_read_f32(ball + 0x10u);
    const float dz = g_flick.z0 + g_flick.wz + kx * g_flick.sz + kz * g_flick.fz - psp_read_f32(ball + 0x18u);
    const float rise = fmaxf(0.0f, psp_read_f32(ball + 0x14u) - SOMBRERO_INSTEP_Y * FLICK_MODEL_SCALE);
    const float dist = sqrtf(dx * dx + dz * dz);
    float lo_v = 0.0f, hi_v = 20000.0f, lo_s = 0.0f, hi_s = 20000.0f, vy = 0.0f, speed = 0.0f;
    for (int it = 0; it < 32; it++) {
        vy = -0.5f * (lo_v + hi_v);
        speed = 0.5f * (lo_s + hi_s);
        float h = 0.0f, d = 0.0f, v = vy, u = speed;
        for (int i = 0; i < steps; i++) {
            h -= v / 256.0f * dt;
            d += u / 256.0f * dt;
            v += dt * 188.0f;
            const float n = sqrtf(v * v + u * u);
            u -= dt * (n * u / drag);
            v -= n * v / drag * dt;
        }
        if (h < rise) lo_v = -vy; else hi_v = -vy;
        if (d < dist) lo_s = speed; else hi_s = speed;
    }
    psp_write8(ball + 0x62u, 1);
    psp_write_f32(ball + 0x30u, vy);
    psp_write32(ball + 0x50u, (uint32_t)speed);
    psp_write16(ball + 0x58u, (uint16_t)(int)lroundf(atan2f(-dz, dx) * (65536.0f / 6.2831853f)));
    psp_write32(ball + 0x74u, 0);                  /* let go softly: no spin until the second touch */
    psp_write8(ball + 0x67u, (uint8_t)((g_move->exit - frame) / flick_rate()));
    g_flick.hopped = 1;
    flick_predict();
    fprintf(stderr, "[flick] hop frame %.0f steps %d speed %.0f vy %.0f\n", frame, steps, speed, vy);
}

/* A touch of the croqueta: the boot sends the ball along the grass to (tx, tz), to be there `steps` steps on, and from
 * then it is the game's ball (PES 2021 orders each touch as destination and time, 0x1407df840): the speed found on the
 * port's own ball prediction, rolling without slipping. */
static float g_left[2], g_rolled[2];                  /* where the ball was left, and what its physics moves it in a step */
static void flick_roll(uint32_t ball, float tx, float tz, int steps) {
    const float dt = psp_read_f32(psp_read32(PES6_MOTION_TABLE));
    const float x = psp_read_f32(ball + 0x10u), z = psp_read_f32(ball + 0x18u);
    if (g_skill_ok && g_skill_apply) {
        int steered = 0;
        const float w = skillclip_limit_target(&g_skill, g_skill_frame / 60.0f, x, z, &tx, &tz, &steered);
        g_skill_tx = tx; g_skill_tz = tz;
        if (steered && g_skill_debug)
            fprintf(stderr, "[skill] steering correctivo (peso %.2f, snap max %.2f m)\n",
                    w, g_skill.ball.max_snap_distance);
    } else { g_skill_tx = tx; g_skill_tz = tz; }
    const float dx = tx - x, dz = tz - z, dist = sqrtf(dx * dx + dz * dz);
    if (!(dt > 0.0f)) return;
    if (steps < 2) steps = 2;
    if (steps > 224) steps = 224;
    float lo = 0.0f, hi = 4.0f * dist / (float)steps * 256.0f / dt;
    psp_write8(ball + 0x62u, 2);
    psp_write_f32(ball + 0x14u, -28.0f);
    psp_write_f32(ball + 0x30u, 0.0f);
    psp_write16(ball + 0x58u, (uint16_t)(int)lroundf(atan2f(-dz, dx) * (65536.0f / 6.2831853f)));
    for (int it = 0; it < 14; it++) {
        const float speed = 0.5f * (lo + hi);
        psp_write32(ball + 0x50u, (uint32_t)speed);
        psp_write32(ball + 0x74u, (uint32_t)speed);
        psp_cpu.r[4] = (uint32_t)steps;
        psp_dispatch(0x088EEF54u);
        const float px = psp_read_f32(ball + 0x47Cu + 4u * (uint32_t)(steps - 1)) - x;
        const float pz = psp_read_f32(ball + 0xB7Cu + 4u * (uint32_t)(steps - 1)) - z;
        if (sqrtf(px * px + pz * pz) < dist) lo = speed; else hi = speed;
    }
    psp_write8(ball + 0x67u, (uint8_t)(steps > 255 ? 255 : steps));
    if (dist > 0.0f) { g_rolled[0] = dx / dist * hi * dt / 256.0f; g_rolled[1] = dz / dist * hi * dt / 256.0f; }
    flick_predict();
    fprintf(stderr, "[flick] touch roll %.2f m in %d steps speed %.0f\n", dist / (13465.0f / 52.5f), steps, hi);
}

/* Up to the first key the ball rolls on the grass from where it was to the place where he grips it (the clip gives no
 * ball before that frame); then it follows the clip's keys, on his feet, until the contact frame. */
/* The ankle bones of the man doing the move, in field units. His own drawn character (g_flick.who is the
 * same character index chara_feet.c stores): another one stepping close must not be taken for his boots. */
static int flick_feet_raw(float out[2][16]) {
    if (g_flick.who <= 0) return 0;
    const uint32_t c = PES6_PLAYERS + (uint32_t)g_flick.who * PES6_PLAYER_SIZE;
    const float px = psp_read_f32(c + 0xE0u), pz = psp_read_f32(c + 0xE8u);
    float best = 400.0f, m[2][16];
    for (int i = 0; i < PES6_CHARAS; i++) {
        if (!pes6_chara_feet(i, m)) continue;
        const float d = hypotf(-5.0f * m[0][12] - px, 5.0f * m[0][14] - pz);
        if (d >= best) continue;
        best = d;
        memcpy(out, m, sizeof m);
    }
    return best < 400.0f;
}
static int flick_ankles(float out[2][3]) {
    float m[2][16];
    if (!flick_feet_raw(m)) return 0;
    for (int k = 0; k < 2; k++) {
        g_toe[k][0] = -m[k][0]; g_toe[k][1] = m[k][2]; g_toe_y[k] = m[k][1];
        out[k][0] = -5.0f * m[k][12]; out[k][1] = 5.0f * m[k][13]; out[k][2] = 5.0f * m[k][14];
    }
    return 1;
}
/* Posicion del balon para un toque hit_data: tobillo/rotacion vivos de t1_12/13 + offset local P6M (m). */
static int flick_hit_at(const flick_move *mv, int idx, float out[3]) {
    float m[2][16];
    if (!flick_feet_raw(m) || idx < 0 || idx >= mv->hits) return 0;
    const int k = (mv->hit[idx].bone == 12) ? 0 : 1;
    const float unit = 13465.0f / 52.5f;
    out[0] = -5.0f * m[k][12]; out[1] = 5.0f * m[k][13]; out[2] = 5.0f * m[k][14];
    const float o[3] = { mv->hit[idx].ox, mv->hit[idx].oy, mv->hit[idx].oz };
    for (int j = 0; j < 3; j++) {
        float v[3] = { -m[k][4 * j + 0], m[k][4 * j + 1], m[k][4 * j + 2] };
        const float len = sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
        if (len > 1e-9f) { v[0] /= len; v[1] /= len; v[2] /= len; }
        for (int q = 0; q < 3; q++) out[q] += v[q] * o[j] * unit;
    }
    return 1;
}
static int flick_hit_lerp(float frame, float *ox, float *oy, float *oz) {
    if (g_move->hits <= 0) return 0;
    int i = 0;
    if (frame >= g_move->hit[g_move->hits - 1].f60) i = g_move->hits - 1;
    else while (i < g_move->hits - 1 && frame > g_move->hit[i + 1].f60) i++;
    float out[3];
    if (i >= g_move->hits - 1 || frame <= g_move->hit[i].f60) {
        if (frame < g_move->hit[i].f60 && i == 0) return 0;
        if (!flick_hit_at(g_move, i, out)) return 0;
    } else {
        const float f0 = g_move->hit[i].f60, f1 = g_move->hit[i + 1].f60;
        const float k = (frame - f0) / (f1 - f0);
        float a[3], b[3];
        if (!flick_hit_at(g_move, i, a) || !flick_hit_at(g_move, i + 1, b)) return 0;
        for (int q = 0; q < 3; q++) out[q] = a[q] + (b[q] - a[q]) * k;
    }
    *ox = out[0]; *oy = out[1]; *oz = out[2];
    return 1;
}

/* The sombrero's first touch (the user's description, 2026-12-25): the boot takes the ball along, stuck to it, while it
 * rises (the clip's ankle peaks on frame 40), and lets it go there. */
#define SOMBRERO_DRAG_END 40.0f

/* A boot strikes the loose ball: it leaves as a rolling ball of the game with the speed the light touch gives and
 * the horizontal direction the foot was moving at the hit. A few steps of +0x67 (ball_collide_frame, 0x0906B970)
 * keep the same kicking boot from catching it again while it clears; after that any player can take it. */
#define FLICK_KICK_PROTECT 10

static int flick_drag(uint32_t ball) {
    float a[2][3];
    if (!flick_ankles(a)) return 0;
    const float x = psp_read_f32(ball + 0x10u), y = psp_read_f32(ball + 0x14u), z = psp_read_f32(ball + 0x18u);
    if (g_flick.grip < 0) {                                 /* the foot that has just reached it */
        g_flick.grip = hypotf(a[1][0] - x, a[1][2] - z) < hypotf(a[0][0] - x, a[0][2] - z);
        g_flick.ox = x - a[g_flick.grip][0]; g_flick.oy = y - a[g_flick.grip][1]; g_flick.oz = z - a[g_flick.grip][2];
    }
    const float *f = a[g_flick.grip];
    psp_write_f32(ball + 0x10u, f[0] + g_flick.ox);
    psp_write_f32(ball + 0x14u, fminf(-28.0f, f[1] + g_flick.oy));
    psp_write_f32(ball + 0x18u, f[2] + g_flick.oz);
    psp_write32(ball + 0x50u, 0);
    psp_write32(ball + 0x74u, 0);                           /* taken along softly: it does not turn */
    psp_write_f32(ball + 0x30u, 0.0f);
    psp_write8(ball + 0x62u, f[1] + g_flick.oy < -28.0f ? 1u : 2u);
    psp_write8(ball + 0x67u, 0);
    flick_predict();
    return 1;
}

/* The sole (PES 2021's doubletouch "sole"): from the first hit the boot on the ball takes it along the grass while the
 * boot still goes forward on the pitch, with the run the ball and the man carry; the step it starts back, the ball is
 * let go towards where the clip's second hit has it (hit_data). */
static int flick_sole(uint32_t ball, float frame) {
    float raw[2][3], a[2][3];
    if (!flick_ankles(raw)) return 0;
    const float unit = 13465.0f / 52.5f;
    const int extrap = g_flick.sole_ok && frame > g_flick.sole_frame && frame - g_flick.sole_frame < 3.0f;
    for (int k = 0; k < 2; k++)
        for (int j = 0; j < 3; j++)
            a[k][j] = extrap ? 2.0f * raw[k][j] - g_flick.sole_raw[k][j] : raw[k][j];
    for (int k = 0; k < 2; k++)
        for (int j = 0; j < 3; j++) g_flick.sole_raw[k][j] = raw[k][j];
    g_flick.sole_frame = frame; g_flick.sole_ok = 1;
    const float x = psp_read_f32(ball + 0x10u), z = psp_read_f32(ball + 0x18u);
    if (g_flick.grip < 0) {
        const float g0 = flick_boot_gap(a[0], 0), g1 = flick_boot_gap(a[1], 1);
        const float gap = fminf(g0, g1);
        if (gap > DT_HIT_REACH + 0.04f * unit) {   /* esperar a que la bota llegue al balon; no pegar desde lejos */
            if (g_skill_debug)
                fprintf(stderr, "[skill] sole f=%.0f espera gap=%.3f m ball=%.3f,%.3f footR=%.3f,%.3f footL=%.3f,%.3f\n",
                        frame, gap / unit, x / unit, z / unit, a[0][0] / unit, a[0][2] / unit,
                        a[1][0] / unit, a[1][2] / unit);
            return 1;
        }
        g_flick.grip = g1 < g0;
        g_flick.ox = x - a[g_flick.grip][0]; g_flick.oz = z - a[g_flick.grip][2];
        g_flick.reach = -INFINITY;
    }
    const float *f = a[g_flick.grip];
    const float ahead = f[0] * g_flick.fx + f[2] * g_flick.fz;
    if (g_skill_debug)
        fprintf(stderr, "[skill] sole f=%.0f grip=%d extrap=%d ahead=%.3f reach=%.3f ox=%.3f oz=%.3f "
                        "ball=%.3f,%.3f foot=%.3f,%.3f apply=%d\n",
                frame, g_flick.grip, extrap, ahead / unit, g_flick.reach / unit,
                g_flick.ox / unit, g_flick.oz / unit, x / unit, z / unit,
                f[0] / unit, f[2] / unit, g_skill_apply ? 1 : 0);
    if (ahead < g_flick.reach) return 0;
    g_flick.reach = ahead;
    const float nx = f[0] + g_flick.ox, nz = f[2] + g_flick.oz, dx = nx - x, dz = nz - z;
    const float dt = psp_read_f32(psp_read32(PES6_MOTION_TABLE));
    psp_write_f32(ball + 0x10u, nx);
    psp_write_f32(ball + 0x14u, -28.0f);
    psp_write_f32(ball + 0x18u, nz);
    psp_write32(ball + 0x50u, 0);
    psp_write_f32(ball + 0x30u, 0.0f);
    if (frame != g_flick.rf && dt > 0.0f && (dx != 0.0f || dz != 0.0f)) {     /* it turns as it is rolled */
        psp_write32(ball + 0x74u, (uint32_t)(int32_t)(sqrtf(dx * dx + dz * dz) * 256.0f / dt));
        psp_write16(ball + 0x58u, (uint16_t)(int)lroundf(atan2f(-dz, dx) * (65536.0f / 6.2831853f)));
        g_flick.rf = frame;
    }
    psp_write8(ball + 0x62u, 2u);
    psp_write8(ball + 0x67u, 0);
    flick_predict();
    return 1;
}

static void flick_hold(float frame) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    if (!ball || g_move->keys < 1) return;
    if (flick_is_trap((int)(g_move - g_moves))) {      /* it flies on its own up to the hit; his body leaves it be */
        if (frame < g_move->touch) psp_write8(ball + 0x67u, 4);
        return;
    }
    /* The backward sombrero, as PES 2021 (0x1407df5e0): the ball lies still until the first hit, that hit sends it to
     * be where the second one takes it, and in between it flies on its own. */
    if (g_move == &g_moves[FLICK_ARCOIRIS_BACK]) {
        if (frame < g_move->ball[0].t) psp_write8(ball + 0x67u, 8);             /* his own body does not nudge it */
        else if (g_flick.hopped || frame >= SOMBRERO_DRAG_END || !flick_drag(ball)) flick_hop(frame);
        return;
    }
    /* Arcoiris (lift, no sombrero): si hay sidecar .hit, el balon sigue el hueso del toque PES 2021
     * (t1_12/13) con su offset desde_hueso desde el primer toque hasta el launch; evita que la clave
     * absoluta .ball lo deje flotando dentro/tras el torso. */
    /* Los .mot legacy ya traen sus claves .ball relativas a la raiz; el .hit crudo de
     * PES 2021 (ejes de su esqueleto) descolocaba la toma y el lanzamiento del arcoiris. */
    if (!g_move->pitch && g_move->hits > 0 && g_move->keys < 1 && g_move != &g_moves[FLICK_ARCOIRIS_BACK] &&
        frame >= g_move->hit[0].f60 - 0.01f && frame <= g_move->touch + 3.0f) {
        float hx, hy, hz;
        if (flick_hit_lerp(frame, &hx, &hy, &hz)) {
            if (hy > -28.0f) hy = -28.0f;
            psp_write_f32(ball + 0x10u, hx);
            psp_write_f32(ball + 0x14u, hy);
            psp_write_f32(ball + 0x18u, hz);
            psp_write32(ball + 0x50u, 0);
            psp_write_f32(ball + 0x30u, 0.0f);
            psp_write8(ball + 0x62u, hy < -28.0f ? 1u : 2u);
            if (g_skill_debug) {
                const float unit = 13465.0f / 52.5f;
                fprintf(stderr, "[skill] hit_place %s f=%.0f ball=%.3f,%.3f,%.3f\n",
                        g_move->file, frame, hx / unit, hy / unit, hz / unit);
            }
            flick_predict();
            return;
        }
    }
    /* The croqueta's ball is a thing his boots hit, never part of the clip: it goes its own way until the first boot
     * reaches it, that touch rolls it to the other one, and the contact frame's is the game's. Only the sole's roll
     * carries it, while the boot is on top of it. */
    if (g_move->pitch) {
        const int trot = g_move == &g_moves[FLICK_DOUBLETOUCH];
        if (frame < (trot && !g_flick.hopped ? g_move->from + 1.0f : g_move->ball[0].t)) return;
        if (flick_is_nutmeg((int)(g_move - g_moves))) return;    /* one hit: the launch's */
        /* The standing special croqueta's first hit waits for the boot to reach the ball, as its second one does (the user's
         * rule: the foot plays it): on the port's bodies that is a frame or two after PES 2021's. */
        if (!g_flick.hopped && g_move == &g_moves[FLICK_DOUBLETOUCH_STAND] &&
            frame < g_move->ball[0].t + DT_HIT_WAIT && !flick_boot_on_ball()) return;
        if (!g_flick.hopped && flick_is_sole((int)(g_move - g_moves))) {
            if (frame <= g_move->touch && flick_sole(ball, frame)) return;
            if (frame >= g_move->touch) return;   /* en el toque no se lanza un flick_roll de 0 pasos */
        }
        {
            const int last = g_move->keys - 1;
            if (!g_flick.hopped) {
                float x = g_move->ball[last].x * g_move->unit, z = g_move->ball[last].z * g_move->unit;
                float tx = g_flick.x0 + g_flick.wx, tz = g_flick.z0 + g_flick.wz;
                if (trot) {
                    /* The first hit is the boot's: the first of the two that meets the ball. */
                    float a[2][3];
                    if (!flick_ankles(a)) return;
                    const float g0 = flick_boot_gap(a[0], 0), g1 = flick_boot_gap(a[1], 1);
                    if (fminf(g0, g1) > DT_HIT_REACH + 2.0f) { flick_brake(frame); return; }
                    g_flick.grip = g1 < g0;
                    fprintf(stderr, "[flick] first hit frame %.0f boot %d gap %.0f cm\n", frame, g_flick.grip, fminf(g0, g1) / (13465.0f / 52.5f) * 100.0f);
                    /* PES 2021's order (0x1407df840, docs/87 12.1): destination = where the ball is now + the vector
                     * between the clip's two hits, as far forward as across. */
                    x -= g_move->ball[0].x * g_move->unit;
                    z -= g_move->ball[0].z * g_move->unit;
                    tx = psp_read_f32(ball + 0x10u);
                    tz = psp_read_f32(ball + 0x18u);
                }
                float gx = tx + x * g_flick.sx + z * g_flick.fx, gz = tz + x * g_flick.sz + z * g_flick.fz, on = g_move->touch;
                if (trot) {
                    const pes6_sheet *sheet = pes6_chara_sheet(pes6_chara_at(g_flick.who));
                    const float c = (sheet ? (float)flick_height(sheet) : DT_SECOND_CM) / DT_SECOND_CM * (13465.0f / 52.5f) / 100.0f;
                    float adv, lat;
                    flick_root(DT_SECOND_FRAME, &adv, &lat);
                    gx = g_flick.x0 + g_flick.wx + g_flick.fx * adv + g_flick.sx * lat + c * (DT_SECOND_SIDE * g_flick.sx + DT_SECOND_FWD * g_flick.fx);
                    gz = g_flick.z0 + g_flick.wz + g_flick.fz * adv + g_flick.sz * lat + c * (DT_SECOND_SIDE * g_flick.sz + DT_SECOND_FWD * g_flick.fz);
                    on = DT_SECOND_FRAME;
                }
                flick_roll(ball, gx, gz, (int)lroundf((on - frame) / flick_rate()));
                g_flick.hopped = 1;
            }
            return;
        }
    }
    float x = g_move->ball[0].x, y = g_move->ball[0].y, z = g_move->ball[0].z;
    for (int i = 1; i < g_move->keys; i++) {
        if (frame <= g_move->ball[i - 1].t) break;
        const float k = fminf(1.0f, (frame - g_move->ball[i - 1].t) / (g_move->ball[i].t - g_move->ball[i - 1].t));
        x = g_move->ball[i - 1].x + (g_move->ball[i].x - g_move->ball[i - 1].x) * k;
        y = g_move->ball[i - 1].y + (g_move->ball[i].y - g_move->ball[i - 1].y) * k;
        z = g_move->ball[i - 1].z + (g_move->ball[i].z - g_move->ball[i - 1].z) * k;
    }
    const float unit = g_move->pitch ? g_move->unit : FLICK_MODEL_SCALE;
    x *= unit; z *= unit;
    y = g_move->pitch ? -28.0f : y * FLICK_MODEL_SCALE;      /* the double touch's keys are all on the grass */
    const float ox = g_move->pitch ? g_flick.x0 + g_flick.wx : g_flick.tx, oz = g_move->pitch ? g_flick.z0 + g_flick.wz : g_flick.tz;
    float wx = ox + x * g_flick.sx + z * g_flick.fx;
    float wz = oz + x * g_flick.sz + z * g_flick.fz;
    if (frame < g_move->ball[0].t) {
        float adv, lat;
        flick_root(g_move->ball[0].t, &adv, &lat);
        const float gx = g_move->pitch ? wx : g_flick.x0 + g_flick.fx * (adv + z) + g_flick.sx * (lat + x);
        const float gz = g_move->pitch ? wz : g_flick.z0 + g_flick.fz * (adv + z) + g_flick.sz * (lat + x);
        const float k = frame / g_move->ball[0].t;
        wx = g_flick.bx0 + (gx - g_flick.bx0) * k;
        wz = g_flick.bz0 + (gz - g_flick.bz0) * k;
        y = g_flick.by0 + (y - g_flick.by0) * k;
        /* it passes on the inner side of the support foot, not through it */
        int i = 1;
        while (i < g_move->feet - 1 && frame > g_move->foot[i].t) i++;
        if (g_move->feet > 1) {
            const float u = (frame - g_move->foot[i - 1].t) / (g_move->foot[i].t - g_move->foot[i - 1].t);
            const float fs = g_move->foot[i - 1].side + (g_move->foot[i].side - g_move->foot[i - 1].side) * u;
            const float ff = g_move->foot[i - 1].fwd + (g_move->foot[i].fwd - g_move->foot[i - 1].fwd) * u;
            const float dx = wx - g_flick.tx, dz = wz - g_flick.tz;
            const float side = (dx * g_flick.sx + dz * g_flick.sz) / FLICK_MODEL_SCALE - fs;
            const float fwd = (dx * g_flick.fx + dz * g_flick.fz) / FLICK_MODEL_SCALE - ff;
            const float along = fwd > 70.0f ? fwd - 70.0f : fwd < -10.0f ? fwd + 10.0f : 0.0f;   /* the boot, heel to toe */
            if (fabsf(along) < FLICK_FOOT_CLEAR) {
                const float need = -sqrtf(FLICK_FOOT_CLEAR * FLICK_FOOT_CLEAR - along * along);
                if (side > need) {
                    const float push = (need - side) * FLICK_MODEL_SCALE * fminf(1.0f, (1.0f - k) * 4.0f);
                    wx += push * g_flick.sx; wz += push * g_flick.sz;
                }
            }
        }
    }
    y = fminf(y, -28.0f);                                    /* the ball's radius: never under the grass */
    /* It turns as it is moved: +0x74 is the spin the game draws the ball with, equal to its speed when it rolls without
     * slipping (ball_integrate, 0x088F04D8). On the grass, its own path; on his leg, its path against him, forwards as
     * it rolls up (the leg is on its front side). */
    const float dt = psp_read_f32(psp_read32(PES6_MOTION_TABLE));
    const int gripped = frame >= g_move->ball[0].t;
    const float rx = wx - (gripped ? g_flick.tx : 0.0f), rz = wz - (gripped ? g_flick.tz : 0.0f);
    /* The croqueta's ball rolls under and off his feet (pitch): its axis is set across the way it goes. */
    if ((g_move->lift || g_move->pitch) && dt > 0.0f && frame != g_flick.rf) {
        if (g_flick.rf >= 0.0f && (g_flick.rf >= g_move->ball[0].t) == gripped) {
            const float dx = rx - g_flick.rx, dy = y - g_flick.ry, dz = rz - g_flick.rz;
            const float way = g_move->pitch ? 1.0f : gripped ? -dy : dx * g_flick.fx + dz * g_flick.fz;
            const float spin = sqrtf(dx * dx + dy * dy + dz * dz) * 256.0f / dt;
            psp_write32(ball + 0x74u, (uint32_t)(int32_t)(way < 0.0f ? -spin : spin));
            if (g_move->pitch && spin > 0.0f)
                psp_write16(ball + 0x58u, (uint16_t)(int)lroundf(atan2f(-dz, dx) * (65536.0f / 6.2831853f)));
        }
        g_flick.rx = rx; g_flick.ry = y; g_flick.rz = rz; g_flick.rf = frame;
    }
    psp_write_f32(ball + 0x10u, wx);
    psp_write_f32(ball + 0x14u, y);
    psp_write_f32(ball + 0x18u, wz);
    psp_write32(ball + 0x50u, 0);
    psp_write_f32(ball + 0x30u, 0.0f);
    psp_write8(ball + 0x62u, y < -28.0f ? 1u : 2u);
    flick_predict();
}

static int flick_dt_met(void);
/* 1 when either boot, ankle to tip, is on the ball. */
static int flick_boot_on_ball(void) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    float a[2][3];
    if (!ball || !flick_ankles(a)) return 1;                 /* no boots to go by: PES 2021's frame */
    for (int k = 0; k < 2; k++) {
        const float len = hypotf(g_toe[k][0], g_toe[k][1]);
        if (!(len > 0.0f)) return 1;
        const float ux = g_toe[k][0] / len, uz = g_toe[k][1] / len;
        const float x = psp_read_f32(ball + 0x10u) - a[k][0], z = psp_read_f32(ball + 0x18u) - a[k][2];
        const float along = fminf(DT_TOE, fmaxf(0.0f, x * ux + z * uz));
        if (hypotf(x - along * ux, z - along * uz) <= DT_HIT_REACH) return 1;
    }
    return 0;
}
static int flick_dt_met(void) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    float a[2][3];
    if (!ball || !g_flick.hopped || !flick_ankles(a)) return 0;
    const float x = psp_read_f32(ball + 0x10u), z = psp_read_f32(ball + 0x18u);
    if (g_flick.grip < 0) {                  /* the boot that has just sent it: the other one is to meet it */
        g_flick.grip = hypotf(a[1][0] - x, a[1][2] - z) < hypotf(a[0][0] - x, a[0][2] - z);
        return 0;
    }
    const float *f = a[!g_flick.grip];
    const float *d = g_toe[!g_flick.grip];                  /* the foot bone's long axis */
    const float len = hypotf(d[0], d[1]);
    if (!(len > 0.0f)) return 0;
    if (g_move == &g_moves[FLICK_DOUBLETOUCH]) return flick_boot_gap(f, !g_flick.grip) <= DT_HIT_REACH + 2.0f;
    return hypotf(f[0] + d[0] / len * DT_TOE - x, f[2] + d[1] / len * DT_TOE - z) <= DT_HIT_REACH;
}

/* Horizontal distance and number of steps until a ball launched from `up` above the ground comes down. */
static float flick_range(float vy, float speed, float up, float dt, float drag, int *steps) {
    float h = up, d = 0.0f;
    int i = 0;
    while (i < 600 && (vy < 0.0f || h > 0.0f)) {
        h -= vy / 256.0f * dt;
        d += speed / 256.0f * dt;
        vy += dt * 188.0f;
        const float n = sqrtf(vy * vy + speed * speed);
        speed -= dt * (n * speed / drag);
        vy -= n * vy / drag * dt;
        i++;
    }
    *steps = i;
    return d;
}

/* The last touch of the standing flicks (both rainbows and the backward sombrero), as PES 2021 orders it (0x1407d29a0 -> 0x1407bd430; docs/87). Its Ball Control is
 * PES 6 Technique. The port does not draw the outcome (user's decision): under 75 in Technique or in Dribble accuracy the move is not there, 75..79 always
 * fails, 80..89 always comes off as PES 2021's normal type, from 90 as its special one. The angle and strength noise stay
 * PES 2021's, by the same Technique. The flight is the port's ball physics. */
#define ARCOIRIS_DASH_MORE 2.0f    /* m; the user's rule (docs/87), not PES 2021 */
#define SOMBRERO_MIN      75
#define SOMBRERO_COMES_OFF 80
#define SOMBRERO_SPECIAL  90
#define GAME_RAND_BELOW   0x08820554u

static int flick_rand(int n) {
    const psp_cpu_state saved = psp_cpu;
    psp_cpu.r[4] = (uint32_t)n;
    psp_dispatch(GAME_RAND_BELOW);
    const int v = (int)(psp_cpu.r[2] & 0xFFFFu);
    psp_cpu = saved;
    return v;
}
static float flick_sign(float v) { return flick_rand(100) < 50 ? v : -v; }

/* Sends the ball PES 2021's way (0x1407bd430 -> 0x140868500): after `frames` (1/60 s) it is to have covered the
 * ground up to (tx, tz), going up tan(theta) * along; the speed by 10 halvings between D/N and 3 D/N, each flown by
 * the port's own ball prediction. Returns the distance the last one covers. */
/* Where the game's prediction has the ball back on the grass: how far from (x0, z0), and the step. */
static float flick_landing(uint32_t ball, float x0, float z0, int *step) {
    psp_cpu.r[4] = 224;
    psp_dispatch(0x088EEF54u);
    int down = 2;
    while (down < 224 && psp_read_f32(ball + 0x7FCu + 4u * (uint32_t)down) < -30.0f) down++;
    *step = down;
    const uint32_t at = 4u * (uint32_t)(down < 224 ? down : 223);
    return hypotf(psp_read_f32(ball + 0x47Cu + at) - x0, psp_read_f32(ball + 0xB7Cu + at) - z0);
}

static float flick_send(uint32_t ball, float tx, float tz, float theta, int frames, float more) {
    const float dt = psp_read_f32(psp_read32(PES6_MOTION_TABLE)), unit = 13465.0f / 52.5f;
    const float dx = tx - psp_read_f32(ball + 0x10u), dz = tz - psp_read_f32(ball + 0x18u);
    const float range = sqrtf(dx * dx + dz * dz), up = fmaxf(0.0f, -28.0f - psp_read_f32(ball + 0x14u));
    const int steps = (int)lroundf((float)frames / (2.0f * pes6_step_30()));
    const float tn = tanf(theta * (6.2831853f / 360.0f));
    const float x0 = psp_read_f32(ball + 0x10u), z0 = psp_read_f32(ball + 0x18u);
    g_flick.bsx = x0; g_flick.bsz = z0;
    float lo = range / (float)steps * 256.0f / dt, hi = 3.0f * lo, speed = lo, vy = 0.0f, got = 0.0f;
    psp_write8(ball + 0x62u, 1);
    psp_write16(ball + 0x58u, (uint16_t)(int)lroundf(atan2f(-dz, dx) * (65536.0f / 6.2831853f)));
    for (int it = 0; it < 10; it++) {
        speed = 0.5f * (lo + hi);
        vy = -speed * tn;
        psp_write_f32(ball + 0x30u, vy);
        psp_write32(ball + 0x50u, (uint32_t)speed);
        psp_write32(ball + 0x74u, flick_spin());
        psp_cpu.r[4] = (uint32_t)(steps > 224 ? 224 : steps);    /* the game's own flight, bounces and all: */
        psp_dispatch(0x088EEF54u);                               /* a0 = how many steps it predicts */
        const uint32_t last = 4u * (uint32_t)((steps > 224 ? 224 : steps) - 1);
        const float px = psp_read_f32(ball + 0x47Cu + last) - x0;
        const float pz = psp_read_f32(ball + 0xB7Cu + last) - z0;
        if (it == 9) fprintf(stderr, "[flick] at frame N height %.2f m\n", (-28.0f - psp_read_f32(ball + 0x7FCu + last)) / unit);
        got = sqrtf(px * px + pz * pz);
        if (got < range) lo = speed; else hi = speed;
    }
    int down;                                                /* the whole flight: the usual prediction is shorter */
    const float landed = flick_landing(ball, x0, z0, &down);
    if (more > 0.0f) {          /* the user's exception: it comes down `more` metres further, same angle */
        float a = speed, b = 2.0f * speed;
        for (int it = 0; it < 12; it++) {
            speed = 0.5f * (a + b);
            vy = -speed * tn;
            psp_write_f32(ball + 0x30u, vy);
            psp_write32(ball + 0x50u, (uint32_t)speed);
            psp_write32(ball + 0x74u, flick_spin());
            if (flick_landing(ball, x0, z0, &down) < landed + more * unit) a = speed; else b = speed;
        }
    }
    fprintf(stderr, "[flick] lands %.2f m (PES order %.2f m)\n", flick_landing(ball, x0, z0, &down) / unit, landed / unit);
    /* Nothing of his touches it before it comes down: up to the first step of the game's own prediction with the ball
     * back on the grass (y -28), or N if that is later. Protected only for N it still was high up, and his running
     * body caught it on the way down and knocked it away faster than it came. */
    if (down < steps) down = steps;
    psp_write8(ball + 0x67u, (uint8_t)(down > 255 ? 255 : down));
    fprintf(stderr, "[flick] protect %d steps (N %d)\n", down, steps);
    flick_predict();
    fprintf(stderr, "[flick] sent: range %.2f m steps %d speed %.0f vy %.0f predicted %.2f m\n",
            range / unit, steps, speed, vy, got / unit);
    return got;
}

/* The regate's hit (20 at 60 frames) over the man's pace (0x1407b4a60: running regate, a on the mean of Acceleration
 * and Tight Possession, here Dribble accuracy, 0.95 + 0.2 a^2; sprinting one, the height's rate too). */
static int flick_regate_frames(const pes6_sheet *sheet, int sprint) {
    const int mean = (pes6_attr(sheet->base_attr, PES6_ATTR_ACCELERATION) + pes6_attr(sheet->base_attr, PES6_ATTR_DRIBBLE_ACCURACY)) / 2;
    const float a = fminf(1.0f, fmaxf(0.0f, ((float)mean - 40.0f) / 59.0f));
    const float pace = sprint ? flick_height_rate(sheet) * 0.175f * 0.75f + 0.04375f * a * a + 0.95f + 0.1f * a * a
                              : 0.95f + 0.2f * a * a;
    return (int)(20.0f / pace + 0.5f);
}

static void flick_trap_touch(uint32_t ch);
static void flick_last_touch(void) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    const float dt = psp_read_f32(psp_read32(PES6_MOTION_TABLE));
    const float drag = psp_read_f32(0x08A2F404u);
    const pes6_sheet *sheet = pes6_chara_sheet(pes6_chara_at(g_flick.who));
    if (!ball || !sheet || !(dt > 0.0f) || !(drag > 0.0f)) return;
    const int tec = pes6_attr(sheet->base_attr, PES6_ATTR_TECHNIQUE);
    const int comes_off = tec >= SOMBRERO_COMES_OFF;
    const float turn = flick_sign(2.0f * (float)flick_rand((99 - tec) / 2 + (comes_off ? 5 : 10)));    /* degrees */
    /* PES 2021 scales the animation by height / 180 (0x1406eb210). */
    const int cm = flick_height(sheet);
    const float scale = (float)cm / 180.0f, held = fminf(1.0833f, fmaxf(0.9166f, scale));
    /* PES 2021's variant for the best (7F/80): its own angle and strength. Among its normal ones (5B/5C) the backward
     * sombrero (animation 4004) has 1.4 and 55 degrees, the others 1.2 and 45. */
    const int back = g_move == &g_moves[FLICK_ARCOIRIS_BACK];
    const int special = back ? tec >= SOMBRERO_SPECIAL : g_move == &g_moves[FLICK_ARCOIRIS_FLICK];
    const float base = special || !back ? 1.2f : 1.4f;
    float factor, theta;
    if (comes_off) {
        const float r1 = (float)flick_rand((99 - tec) / 2 + 40) / 100.0f, r2 = (float)flick_rand(8);
        factor = base + (float)(99 - tec) * 0.004f + flick_sign(0.5f * r1);
        theta = (special ? 56.0f : back ? 55.0f : 45.0f) + flick_sign(0.5f * r2);
    } else {                                                   /* PES 2021's first failure */
        const float r1 = (float)flick_rand(5) / 100.0f, r2 = (float)flick_rand(5);
        factor = 1.0f + flick_sign(0.5f * r1);
        theta = 65.0f + flick_sign(0.5f * r2);
    }
    /* The order's destination, as 0x1407bd430 adds it up: the man at the contact, what is left of THIS clip's travel
     * (0x1406e8790: its root from the last hit to its end), the dribble animation 590's ball against him at its hit
     * and its extra length by the factor. */
    const float rest_side = g_move->rest_x * 0.01f * held, rest_fwd = g_move->rest_z * 0.01f * held;
    /* The regate is 590, running too: PES 2021's case 5B/5C sends 0x1407bd430 the fixed speed 0.55, R1 or not. */
    const int sprint = 0;
    const flick_regate r = flick_regate_of(sprint);
    const float hit_side = (r.bx - r.rx) * 0.01f * scale, hit_fwd = (r.bz - r.rz) * 0.01f * scale;
    const float whole = sqrtf(r.bx * r.bx + r.bz * r.bz) * 0.01f * held, at_hit = sqrtf(hit_side * hit_side + hit_fwd * hit_fwd);
    const float extra = (whole - (whole - at_hit) * 0.0625f * 5.0f) * factor;
    const float h = (float)g_flick.heading * (6.2831853f / 65536.0f);
    const float d = h + (turn + (comes_off ? 0.0f : 180.0f)) * (6.2831853f / 360.0f);
    const float m = g_flick.mirror ? -1.0f : 1.0f, unit = 13465.0f / 52.5f;
    const float tx = g_flick.tx + unit * (rest_fwd * g_flick.fx + rest_side * g_flick.sx + (hit_fwd + extra) * cosf(d) + m * hit_side * sinf(d));
    const float tz = g_flick.tz + unit * (rest_fwd * g_flick.fz + rest_side * g_flick.sz - (hit_fwd + extra) * sinf(d) + m * hit_side * cosf(d));
    /* PES 2021's order (0x1407bd430 -> 0x140868500): the ball is to have covered that distance after N frames, up
     * tan(angle) * along. N = the dribble animation's hit (frame 10 of 590, 20 at 60 frames) over the man's pace
     * (0x1407b4a60: 0.95 + 0.2 a^2, a on the mean of Acceleration and Tight Possession, here Dribble accuracy) plus what
     * is left, up to its blend_start, of this move after its last hit over its rhythm (0x1407b6080; the length is
     * the field 0x1406af620 reads, blend_start in Animation.bin). Speed: 10 halvings between D/N and 3 D/N,
     * each flown by the port's own ball prediction. */
    const int n1 = flick_regate_frames(sheet, sprint);
    g_flick.sprint = sprint; g_flick.n1 = n1;
    const int frames = n1 + (int)((g_move->blend - g_move->touch) / g_flick.ritmo + 0.5f);
    const float got = flick_send(ball, tx, tz, theta, frames,
                                 g_move == &g_moves[FLICK_ARCOIRIS] && g_flick.dash ? ARCOIRIS_DASH_MORE : 0.0f);
    const float range = sqrtf((tx - g_flick.bsx) * (tx - g_flick.bsx) + (tz - g_flick.bsz) * (tz - g_flick.bsz));
    fprintf(stderr, "[flick] last touch cm %d special %d tec %d comes off %d turn %.0f factor %.3f angle %.1f range %.2f m frames %d (%d) predicted %.2f m\n",
            cm, special, tec, comes_off, turn, factor, theta, range / unit, frames, n1, got / unit);
}

/* The nutmeg's hit (PES 2021 0x1407dfac0, case 0F/10): the order is subtype 4, the ball takes this vector as its
 * velocity, straight along the man, on the ground: 0.1 * (2 * rand((99 - Technique) / 2 + 30) / 100 + (99 -
 * Technique) * 0.004) metres per step of 1/54 s (0x14042d470; the step from 0x14351AE54). */
#define NUTMEG_BASE   0.1f
#define NUTMEG_PES_HZ 54.0f
/* The user's rules (docs/87): the ball is struck towards the legs of the rival ahead and goes through: the nearest one
 * within 45 degrees of his facing and NUTMEG_REACH metres; it is to roll NUTMEG_PAST metres beyond him (NUTMEG_FREE
 * with nobody there), never slower than PES 2021's own stroke. */
#define NUTMEG_REACH 6.0f
#define NUTMEG_PAST  1.5f
#define NUTMEG_FREE  3.0f
static int flick_nutmeg_rival(uint32_t ch, float fx, float fz) {
    const float unit = 13465.0f / 52.5f;
    const float x = psp_read_f32(ch + 0xE0u), z = psp_read_f32(ch + 0xE8u);
    int best = 0;
    float near = NUTMEG_REACH * unit;
    for (int i = 1; i < PES6_CHARAS; i++) {
        const uint32_t c = PES6_PLAYERS + (uint32_t)i * PES6_PLAYER_SIZE;
        if (psp_read8(c + PES6_PLAYER_TEAM) == psp_read8(ch + PES6_PLAYER_TEAM)) continue;
        const float dx = psp_read_f32(c + 0xE0u) - x, dz = psp_read_f32(c + 0xE8u) - z, d = hypotf(dx, dz);
        if (d > 0.0f && d < near && (dx * fx + dz * fz) / d > 0.70710678f) { near = d; best = i; }
    }
    return best;
}
static void flick_nutmeg_touch(uint32_t ch) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    const pes6_sheet *sheet = pes6_chara_sheet(pes6_chara_at(g_flick.who));
    const float dt = psp_read_f32(psp_read32(PES6_MOTION_TABLE));
    if (!ball || !sheet || !(dt > 0.0f)) return;
    const int tec = pes6_attr(sheet->base_attr, PES6_ATTR_TECHNIQUE);
    const float r = (float)flick_rand((99 - tec) / 2 + 30) / 100.0f;
    const float ms = NUTMEG_BASE * (2.0f * r + (float)(99 - tec) * 0.004f) * NUTMEG_PES_HZ;
    /* the port's ball moves speed * dt / 256 field units a step */
    const float step = 2.0f * pes6_step_30() / 60.0f;
    const float speed = ms * (13465.0f / 52.5f) * step * 256.0f / dt;
    float fx, fz, sx, sz;
    flick_axes(ch, &fx, &fz, &sx, &sz);
    const float unit = 13465.0f / 52.5f;
    const float x0 = psp_read_f32(ball + 0x10u), z0 = psp_read_f32(ball + 0x18u);
    const int rival = flick_nutmeg_rival(ch, fx, fz);
    float dx = fx, dz = fz, range = NUTMEG_FREE * unit;
    if (rival) {
        const uint32_t c = PES6_PLAYERS + (uint32_t)rival * PES6_PLAYER_SIZE;
        dx = psp_read_f32(c + 0xE0u) - x0; dz = psp_read_f32(c + 0xE8u) - z0;
        const float d = hypotf(dx, dz);
        dx /= d; dz /= d; range = d + NUTMEG_PAST * unit;
    }
    psp_write8(ball + 0x62u, 2);
    psp_write16(ball + 0x58u, (uint16_t)(int)lroundf(atan2f(-dz, dx) * (65536.0f / 6.2831853f)));
    psp_write_f32(ball + 0x30u, 0.0f);
    /* the speed that rolls it `range`, found with the game's own prediction */
    float lo = speed, hi = 30.0f * unit * step * 256.0f / dt;
    for (int it = 0; it < 14; it++) {
        const float v = 0.5f * (lo + hi);
        psp_write32(ball + 0x50u, (uint32_t)v);
        psp_write32(ball + 0x74u, (uint32_t)v);                   /* rolling without slipping */
        int down = 224;
        psp_cpu.r[4] = (uint32_t)down;
        psp_dispatch(0x088EEF54u);
        const float got = hypotf(psp_read_f32(ball + 0x47Cu + 4u * 223u) - x0, psp_read_f32(ball + 0xB7Cu + 4u * 223u) - z0);
        if (got < range) lo = v; else hi = v;
    }
    psp_write32(ball + 0x50u, (uint32_t)hi);
    psp_write32(ball + 0x74u, (uint32_t)hi);
    psp_write8(ball + 0x67u, FLICK_KICK_PROTECT);
    flick_predict();
    fprintf(stderr, "[flick] nutmeg %s tec %d PES %.2f m/s, sent %.2f m/s, %.2f m, rival %d\n", g_move->file, tec, ms,
            ms * hi / (speed > 0.0f ? speed : 1.0f), range / unit, rival);
}

/* The jump croqueta's last hit (PES 2021 commands 81..84, read from 0x1407d29a0): no failure and no sign draw. The port
 * only fires it on the forward diagonals (sectors 5..12): 1.3, 1.1 sprinting; + (99 - Technique) * 0.004 +
 * rand((99 - Technique) / 2 + 20) / 100, angle 8 + rand(8). The regate it adds is 590, or 4286 sprinting (the pad's
 * speed reaches 0.7 only at its top level, docs/87). Normal and inverse use the physical kick instead. */
static void flick_dt_touch(uint32_t ch) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    const pes6_sheet *sheet = pes6_chara_sheet(pes6_chara_at(g_flick.who));
    if (!ball || !sheet || !(psp_read_f32(psp_read32(PES6_MOTION_TABLE)) > 0.0f) || !(psp_read_f32(0x08A2F404u) > 0.0f)) return;
    const int sprint = (psp_read32(ch + 0xB0u) & 0x800u) != 0;
    const int tec = pes6_attr(sheet->base_attr, PES6_ATTR_TECHNIQUE);
    const float factor = (sprint ? 1.1f : 1.3f) + (float)(99 - tec) * 0.004f + (float)flick_rand((99 - tec) / 2 + 20) / 100.0f;
    const float theta = 8.0f + (float)flick_rand(8);
    const int cm = flick_height(sheet);
    const float scale = (float)cm / 180.0f, held = fminf(1.0833f, fmaxf(0.9166f, scale));
    const flick_regate r = flick_regate_of(sprint);
    const float hit_side = (r.bx - r.rx) * 0.01f * scale, hit_fwd = (r.bz - r.rz) * 0.01f * scale;
    const float whole = sqrtf(r.bx * r.bx + r.bz * r.bz) * 0.01f * held, at_hit = sqrtf(hit_side * hit_side + hit_fwd * hit_fwd);
    const float extra = (whole - (whole - at_hit) * 0.0625f * 5.0f) * factor;
    const float rest_side = g_move->rest_x * 0.01f * held, rest_fwd = g_move->rest_z * 0.01f * held;
    const float d = (float)g_flick.heading * (6.2831853f / 65536.0f);
    const float m = g_flick.mirror ? -1.0f : 1.0f, unit = 13465.0f / 52.5f;
    float tx = g_flick.tx + unit * (rest_fwd * g_flick.fx + rest_side * g_flick.sx + (hit_fwd + extra) * cosf(d) + m * hit_side * sinf(d));
    float tz = g_flick.tz + unit * (rest_fwd * g_flick.fz + rest_side * g_flick.sz - (hit_fwd + extra) * sinf(d) + m * hit_side * cosf(d));
    const int n1 = flick_regate_frames(sheet, sprint);
    g_flick.sprint = sprint; g_flick.n1 = n1;
    const int frames = n1 + (int)((g_move->blend - g_move->touch) / g_flick.ritmo + 0.5f);
    fprintf(stderr, "[flick] croqueta cm %d tec %d sprint %d factor %.3f angle %.1f frames %d (%d)\n",
            cm, tec, sprint, factor, theta, frames, n1);
    if (g_skill_debug) {
        const float bx = psp_read_f32(ball + 0x10u), bz = psp_read_f32(ball + 0x18u);
        fprintf(stderr, "[skill] launch_dt ball=%.3f,%.3f root=%.3f,%.3f target=%.3f,%.3f dist=%.3f m\n",
                bx / unit, bz / unit, g_flick.tx / unit, g_flick.tz / unit, tx / unit, tz / unit,
                hypotf(tx - bx, tz - bz) / unit);
    }
    flick_send(ball, tx, tz, theta, frames, 0.0f);
    /* loose after the hit: the rival can take it (docs/87 rule 4); as after the other croquetas' hit, the few
     * steps in which it leaves his own boots are guarded, or his leg sends it back */
    psp_write8(ball + 0x67u, FLICK_KICK_PROTECT);
}

static int flick_owns(uint32_t ch) {
    return g_flick.on && ch == PES6_PLAYERS + (uint32_t)g_flick.who * PES6_PLAYER_SIZE &&
           psp_read32(psp_read32(ch + 4u) + 4u) == g_move->addr;
}

/* The ball is a solid thing: a boot moves it and is never inside it. The boot is the segment from the heel to the tip
 * along the foot bone; the ball stays on the grass, so it gives way sideways. The feet are those of the last drawn pose,
 * carried on by what they moved since the one before: the pose this position is drawn with. */
#define BOOT_CLEAR (14.0f * 13465.0f / 52.5f / 100.0f)     /* the ball's radius and the boot's half width */
#define BOOT_HEEL  (-5.0f * 13465.0f / 52.5f / 100.0f)
static void flick_boot_clear(float frame) {
    static float was[2][3], seen = -1.0f;
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    float a[2][3], now[2][3];
    if (!ball || !flick_is_doubletouch((int)(g_move - g_moves)) || !flick_ankles(a)) return;
    const int carried = seen >= 0.0f && frame > seen && frame - seen < 3.0f;
    for (int k = 0; k < 2; k++)
        for (int j = 0; j < 3; j++) { now[k][j] = carried ? 2.0f * a[k][j] - was[k][j] : a[k][j]; was[k][j] = a[k][j]; }
    seen = frame;
    /* this position is drawn after the ball's own step: a rolling ball is judged where that step will take it */
    const int rolls = carried && psp_read32(ball + 0x50u) != 0 && hypotf(g_rolled[0], g_rolled[1]) < 80.0f;
    const float sx = rolls ? g_rolled[0] : 0.0f, sz = rolls ? g_rolled[1] : 0.0f;
    float x = psp_read_f32(ball + 0x10u) + sx, z = psp_read_f32(ball + 0x18u) + sz;
    const float y = psp_read_f32(ball + 0x14u), x0 = x, z0 = z;
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < 2; k++) {
            float d[3] = { g_toe[k][0], g_toe_y[k], g_toe[k][1] };
            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (!(len > 0.0f)) continue;
            for (int j = 0; j < 3; j++) d[j] /= len;
            float t = (x - now[k][0]) * d[0] + (y - now[k][1]) * d[1] + (z - now[k][2]) * d[2];
            t = fminf(DT_TOE, fmaxf(BOOT_HEEL, t));
            const float px = now[k][0] + d[0] * t, py = now[k][1] + d[1] * t, pz = now[k][2] + d[2] * t;
            const float dy = y - py, flat = hypotf(x - px, z - pz);
            if (fabsf(dy) >= BOOT_CLEAR) continue;
            const float need = sqrtf(BOOT_CLEAR * BOOT_CLEAR - dy * dy);
            if (flat >= need || !(flat > 0.5f)) continue;
            x = px + (x - px) * need / flat;
            z = pz + (z - pz) * need / flat;
        }
    g_left[0] = x - sx; g_left[1] = z - sz;
    if (x == x0 && z == z0) return;
    psp_write_f32(ball + 0x10u, g_left[0]);
    psp_write_f32(ball + 0x18u, g_left[1]);
    flick_predict();
}

/* The handler's own touches wait: before the contact frame the ball rolls on, after it the ball is in the air. */
static void feint_touch_hook(void) {
    if (!flick_owns(psp_cpu.r[4])) psp_orig_feint_touch();
}

/* The handler keeps doing its work (interruptions, movement) but never sees the frame 20 where the game's
 * moves loop or end; on the clip's contact frame the game's touch is made and given its lift. */
static void feint_trap_hook(void) {
    if (flick_owns(psp_cpu.r[4])) psp_cpu.r[2] = 0; else psp_orig_feint_trap();
}

/* The game reads the stick as always. When its movement routine is asked to take a man who is doing one of our
 * moves (the croqueta is asked for with the very diagonal it would turn him to), the answer is that he is
 * already busy: the move goes on, and the stick drives him again as soon as it ends. */
static void chara_locomotion_hook(void) {
    if (flick_owns(psp_cpu.r[4])) psp_cpu.r[2] = 0; else psp_orig_chara_locomotion();
}

static void feint_state_hook(void) {
    const uint32_t ch = psp_cpu.r[4];
    if (!flick_owns(ch)) { psp_orig_feint_state(); return; }
    const uint32_t an = psp_read32(ch + 4u);
    const float frame = psp_read_f32(an + 0x38u);
    g_skill_frame = frame;
    const float x_in = psp_read_f32(ch + 0xE0u), z_in = psp_read_f32(ch + 0xE8u);
    if (frame > 18.0f) psp_write_f32(an + 0x38u, 18.0f);
    /* With R1 held the handler pushes the ball ahead and leaves the move (state 0x0E, motion 0x327), which cut the
     * sprinting flick at its frame 7. PES 2021's command takes no R1 (docs/87 §11): the flick does not see it. */
    const uint32_t cmd = psp_read32(ch + 0xB0u);
    psp_write32(ch + 0xB0u, cmd & ~0x800u);
    /* A reception starts before he has touched the ball, and the handler leaves a feint of a man who is not the last to
     * touch it: it sees him as that while it runs. */
    const int receiving = flick_is_trap((int)(g_move - g_moves)) && !g_flick.launched;
    const uint8_t toucher = psp_read8(PES6_LAST_TOUCH);
    if (receiving) psp_write8(PES6_LAST_TOUCH, (uint8_t)g_flick.who);
    psp_orig_feint_state();
    if (receiving && psp_read8(PES6_LAST_TOUCH) == (uint8_t)g_flick.who) psp_write8(PES6_LAST_TOUCH, toucher);
    psp_write32(ch + 0xB0u, cmd);
    psp_write_f32(an + 0x28u, g_skill_ok ? skillclip_clamp_play_rate(&g_skill, g_flick.ritmo) : g_flick.ritmo); /* SkillClipSpec: playRate acotado */
    if (!flick_owns(ch) || psp_read8(ch + PES6_PLAYER_STATE) != FLICK_STATE) return;
    psp_write_f32(an + 0x38u, frame);
    if (g_move->roots > 1) {                                 /* the clip's own steps, not the run he had */
        float adv, lat;
        flick_root(frame, &adv, &lat);
        /* the game still adds his run's step after this handler: leave room for it */
        if (frame > g_move->from + 2.0f) { g_flick.gx = x_in - g_flick.px; g_flick.gz = z_in - g_flick.pz; }
        g_flick.tx = g_flick.x0 + g_flick.fx * adv + g_flick.sx * lat;
        g_flick.tz = g_flick.z0 + g_flick.fz * adv + g_flick.sz * lat;
        if ((g_move->pitch || g_move == &g_moves[FLICK_ARCOIRIS_BACK]) &&
            (g_move->keys > 1 || flick_is_nutmeg((int)(g_move - g_moves)) || flick_is_trap((int)(g_move - g_moves)))) {   /* the step to the ball, eased in up to the first hit */
            const float u = fminf(1.0f, fmaxf(0.0f, (frame - g_move->from) / (g_move->ball[0].t - g_move->from))), k = u * u * (3.0f - 2.0f * u);
            g_flick.tx += g_flick.wx * k; g_flick.tz += g_flick.wz * k;
        }
        g_trace_fl_foot = '-';
        g_trace_fl_w = g_trace_fl_slip = g_trace_fl_max = 0.0f;
        if (g_skill_ok) {
            /* footLock sobre el tobillo dibujado: el ancla es la posicion mundial del pie y se
             * corrige la raiz con realimentacion (un cuadro de retraso de la pose dibujada), sin
             * congelar ni teletransportar al jugador; el desplazamiento acumulado persiste al
             * cerrar la ventana para que la raiz continue continua. */
            float a[2][3];
            const int have_feet = flick_ankles(a);
            const float unit = 13465.0f / 52.5f;
            const float max_step = 0.25f * unit;
            float best_w = 0.0f, best_ex = 0.0f, best_ez = 0.0f;
            char best_foot = '-';
            float best_slip = 0.0f, best_max = 0.0f;
            g_skill_slip = 0.0f;
            for (int k = 0; k < 2; k++) {
                const int foot = (k == 0) ? SKILL_FOOT_R : SKILL_FOOT_L;   /* a[0]=t1_12 R, a[1]=t1_13 L */
                float ms = 0.0f;
                const float lw = skillclip_footlock_weight(&g_skill, frame / 60.0f, foot, &ms);
                const char *fname = (k == 0) ? "R" : "L";
                if (lw > 0.0f && have_feet) {
                    if (!g_skill_lock_ok[k]) {
                        g_skill_lock_x[k] = a[k][0]; g_skill_lock_z[k] = a[k][2]; g_skill_lock_ok[k] = 1;
                        if (g_skill_debug) fprintf(stderr, "[skill] footLock %s inicio f %.0f (ancla %.2f, %.2f m%s)\n",
                                                   fname, frame, a[k][0] / unit, a[k][2] / unit,
                                                   g_skill_apply ? "" : ", solo debug");
                    }
                    float ex = g_skill_lock_x[k] - a[k][0], ez = g_skill_lock_z[k] - a[k][2];
                    const float e = hypotf(ex, ez);
                    g_skill_slip = e;
                    if (e > max_step && e > 1e-6f) { ex *= max_step / e; ez *= max_step / e; }
                    if (lw > best_w) {
                        best_w = lw; best_ex = ex; best_ez = ez;
                        best_foot = fname[0]; best_slip = e / unit; best_max = ms;
                    }
                } else {
                    if (g_skill_lock_ok[k] && g_skill_debug) fprintf(stderr, "[skill] footLock %s fin f %.0f\n", fname, frame);
                    g_skill_lock_ok[k] = 0;
                    if (lw > best_w) {
                        best_w = lw; best_foot = fname[0];
                        best_slip = 0.0f; best_max = ms;
                    }
                }
            }
            g_trace_fl_foot = best_foot;
            g_trace_fl_w = best_w;
            g_trace_fl_slip = best_slip;
            g_trace_fl_max = best_max;
            /* El anclaje de raiz por footLock se aplica solo con PES6_SKILL_APPLY=1:
             * con las ventanas/manifiestos actuales desplaza al jugador respecto al balon
             * (retrasa el toque y arrastra/transporta el balon en arcoiris/sombrero). */
            /* Solo despues del launch: antes del toque, mover la raiz por footLock pelea con
             * el paso al balon (wx/wz) y con flick_sole, dejando el balon despegado del pie. */
            /* Solo se corrige la raiz si el residual del pie esta dentro de maxAllowedSlip;
             * si lo supera (p. ej. clip en carrera desalineado) se degrada sin arrastrar al jugador. */
            const int lock_ok = best_slip <= best_max + 1e-6f;
            if (g_skill_apply && g_flick.launched && best_w > 0.0f && lock_ok) {
                g_skill_off_x += best_ex * best_w;
                g_skill_off_z += best_ez * best_w;
            }
            if (g_skill_apply && g_flick.launched) {
                g_flick.tx += g_skill_off_x;
                g_flick.tz += g_skill_off_z;
            }
        }
        g_flick.px = g_flick.tx - g_flick.gx; g_flick.pz = g_flick.tz - g_flick.gz;
        psp_write_f32(ch + 0xE0u, g_flick.px);
        psp_write_f32(ch + 0xE8u, g_flick.pz);
    }
    if (g_skill_ok && g_skill_debug) {
        const uint32_t b = psp_read32(PES6_BALL_PTR);
        if (b) {
            float ms = 0.0f;
            const float lw = fmaxf(skillclip_footlock_weight(&g_skill, frame / 60.0f, SKILL_FOOT_L, &ms),
                                   skillclip_footlock_weight(&g_skill, frame / 60.0f, SKILL_FOOT_R, &ms));
            float ix = 0.0f, iz = 0.0f, spin = 0.0f;
            float imp[3] = {0, 0, 0};
            skillclip_release(&g_skill, frame / 60.0f, 1.0f, imp, &spin);
            ix = g_flick.fx * imp[2] + g_flick.sx * imp[0];
            iz = g_flick.fz * imp[2] + g_flick.sz * imp[0];
            const float unit = 13465.0f / 52.5f;
            const int fstate = lw <= 0.0f ? 0 : (g_skill_slip > ms * unit ? -1 : 1);
            float exp_x = g_skill_tx, exp_z = g_skill_tz;
            if (!g_move->pitch) { exp_x = psp_read_f32(b + 0x10u); exp_z = psp_read_f32(b + 0x18u); }
            skillclip_debug_set(psp_read_f32(b + 0x10u), psp_read_f32(b + 0x18u),
                                exp_x, exp_z, ix, iz, g_flick.tx, g_flick.tz, fstate);
        }
    }
    if (psp_read32(PES6_BALL_PTR)) {
        const uint32_t b = psp_read32(PES6_BALL_PTR);
        g_rolled[0] = psp_read_f32(b + 0x10u) - g_left[0]; g_rolled[1] = psp_read_f32(b + 0x18u) - g_left[1];
    }
    if (psp_read8(PES6_LAST_TOUCH) != g_flick.who &&
        !(flick_is_trap((int)(g_move - g_moves)) && (!psp_read8(PES6_LAST_TOUCH) || psp_read8(PES6_LAST_TOUCH) == g_flick.by))) return;
    if (g_flick.launched) { flick_boot_clear(frame); return; }
    const psp_cpu_state saved = psp_cpu;
    const int trace_on = flick_trace_clip();
    const uint32_t trace_b = trace_on ? psp_read32(PES6_BALL_PTR) : 0u;
    const float trace_bx0 = trace_b ? psp_read_f32(trace_b + 0x10u) : 0.0f;
    const float trace_by0 = trace_b ? psp_read_f32(trace_b + 0x14u) : 0.0f;
    const float trace_bz0 = trace_b ? psp_read_f32(trace_b + 0x18u) : 0.0f;
    flick_hold(frame);
    int trace_written = 0;
    if (trace_on && trace_b)
        trace_written = (fabsf(psp_read_f32(trace_b + 0x10u) - trace_bx0) > 1e-6f ||
                         fabsf(psp_read_f32(trace_b + 0x14u) - trace_by0) > 1e-6f ||
                         fabsf(psp_read_f32(trace_b + 0x18u) - trace_bz0) > 1e-6f);
    /* The normal croqueta's second hit is where the other boot meets the rolling ball, never later: it went through
     * the foot waiting for the clip's frame. */
    const int step = flick_is_sole((int)(g_move - g_moves));
    const int met = flick_is_doubletouch((int)(g_move - g_moves)) && flick_dt_met();
    const int nutmeg = flick_is_nutmeg((int)(g_move - g_moves));
    if ((frame < g_move->touch && !met) || (nutmeg && frame < g_move->touch + DT_HIT_WAIT && !flick_boot_on_ball())) {
        if (trace_on) flick_trace_record(ch, frame, trace_written);
        psp_cpu = saved;
        flick_boot_clear(frame);
        return;
    }
    psp_cpu = saved;
    psp_cpu.r[4] = ch;
    const uint16_t now = psp_read16(ch + 0x26u);
    if (g_move != &g_moves[FLICK_ARCOIRIS]) psp_write16(ch + 0x26u, g_flick.heading);   /* the ball leaves the way he does */
    const int push = !step && flick_is_doubletouch((int)(g_move - g_moves));
    const uint32_t keep = psp_read32(ch + 0x1Cu);
    if (push) psp_write32(ch + 0x1Cu, flick_clip_speed(frame));  /* the game's touch at the pace he carries here */
    psp_orig_feint_touch();                                  /* last touch, direction, the game's bookkeeping */
    psp_write32(ch + 0x1Cu, keep);
    psp_write16(ch + 0x26u, now);
    if (step) flick_dt_touch(ch);
    else if (nutmeg) flick_nutmeg_touch(ch);
    else if (flick_is_trap((int)(g_move - g_moves))) flick_trap_touch(ch);
    else if (push) {                                     /* it leaves clear of the boot that has just hit it */
        psp_write8(psp_read32(PES6_BALL_PTR) + 0x67u, FLICK_KICK_PROTECT);
        flick_predict();
    }
    else flick_last_touch();
    psp_cpu = saved;
    g_flick.launched = 1;
    flick_boot_clear(frame);
    if (trace_on) flick_trace_dump();
    fprintf(stderr, "[flick] launch f %u frame %.0f\n", pes6_scene_frame(), frame);
}

/* PES 2021 picks the arcoiris by command, speed class and sector (Animetable, docs/87): class 0 (8.8 km/h or less, or the
 * ball more than 78.75 degrees off) front = the plain lift, or the rainbowflick from Technique 90;
 * moving, only front. The backward sombrero, another move, has its own command here: L2 + the right stick to his back. No direction clamp for these commands (0x1407ddd10): sides give nothing. */
enum { DIR_FRONT, DIR_BACK, DIR_SIDE };
static int flick_direction(uint32_t stick, uint16_t facing) {
    int delta;
    if (stick_vector(stick, &delta, facing) < STICK_REST) return DIR_FRONT;
    const int d = delta < 0 ? -delta : delta;
    return d <= 2821 ? DIR_FRONT : DIR_SIDE;                             /* 15.5 degrees */
}
/* The variant for the man as he is now, -1 none. vx, vz: what he moved in the last step. */
static int flick_variant(uint32_t ch, float vx, float vz, int dir, uint16_t id, int tec) {
    const float kmh = sqrtf(vx * vx + vz * vz) / (2.0f * pes6_step_30()) * 60.0f / (13465.0f / 52.5f) * 3.6f;
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    const float bx = psp_read_f32(ball + 0x10u) - psp_read_f32(ch + 0xE0u);
    const float bz = psp_read_f32(ball + 0x18u) - psp_read_f32(ch + 0xE8u);
    float fx, fz, sx, sz;
    flick_axes(ch, &fx, &fz, &sx, &sz);
    const float away = sqrtf(bx * bx + bz * bz);
    const int stopped = kmh <= 8.8f || (away > 0.0f && (bx * fx + bz * fz) / away < 0.19509f);
    fprintf(stderr, "[flick] speed %.1f km/h dir %d id %u\n", kmh, dir, id);
    if (dir == DIR_SIDE) return -1;
    if (!stopped) return dir == DIR_FRONT ? FLICK_ARCOIRIS : -1;    /* el sombrero es solo parado */
    if (dir == DIR_BACK) return FLICK_ARCOIRIS_BACK;
    /* Restaurado (01/01/2027): PES 2021 5B/5C (feint_heellift_0_3_000) y 7F/80
     * (feint_rainbowflick_0_3_000_y0_ver20) son clips distintos (64 vs 92 cuadros,
     * recorrido recto vs diagonal, toques y pies distintos); se conservan ambos. */
    return tec >= SOMBRERO_SPECIAL ? FLICK_ARCOIRIS_FLICK : FLICK_ARCOIRIS_STAND;
}
/* 1 when a flick ends; *mirror: the side it asks for (the clip takes the ball towards the +side axis, which is a turn
 * clockwise from his facing). */
static int doubletouch_flick(int *mirror, int *move, uint16_t *run) {
    static int phase, steps, side;       /* 0 wait for the centre, 1 at the centre, 2 pushed */
    static uint16_t facing;
    static uint32_t held;                /* L1 / L2 seen while the stick was out */
    g_dt_eligible = 0;
    const int last = pes6_last_touch();
    if (!last) { phase = 0; return 0; }
    const uint32_t ch = PES6_PLAYERS + (uint32_t)last * PES6_PLAYER_SIZE;
    const pes6_sheet *sheet = pes6_chara_sheet(pes6_chara_at(last));
    if (psp_read8(ch + PES6_PLAYER_PAD) != 0 || !sheet || g_flick.on ||
        !flick_motion_load(&g_moves[FLICK_DOUBLETOUCH])) { phase = 0; return 0; }
    g_dt_eligible = 1;
    g_dt_facing = psp_read16(ch + 0x26u);
    int delta;
    const float m = right_stick(&delta, phase == 2 ? facing : g_dt_facing);
    if (pes6_ps2pad_buttons & PES6_PAD_R3) { phase = 0; return 0; }     /* stick + R3 is the manual pass */
    if (m < STICK_REST) {
        const int fire = phase == 2 && (uint32_t)steps <= flick_steps(DT_FLICK_STEPS);
        phase = 1;
        if (held == (PES6_PAD_L1 | PES6_PAD_L2)) held = 0;     /* both: no croqueta */
        if (held == PES6_PAD_L2 && !pes6_can_rainbow(sheet->base_attr)) held = 0;   /* the sole one: dribblers */
        if (fire && held) {
            *mirror = side;
            const int step = held == PES6_PAD_L2 && pes6_can_rainbow(sheet->base_attr) && flick_motion_load(&g_moves[FLICK_DOUBLETOUCH_STEP]);
            *move = step ? FLICK_DOUBLETOUCH_STEP : FLICK_DOUBLETOUCH;
            *run = facing;
        }
        return fire && held;
    }
    /* The croqueta is L1 (in or out) or L2 (sole) with the right stick; the stick alone stays PES 6's. */
    const uint32_t mods = pes6_ps2pad_buttons & (PES6_PAD_L1 | PES6_PAD_L2);
    /* The sector is judged only with the stick out: a thumb may roll into the diagonal, and its angle near the centre,
     * on the way back, says nothing. */
    if (phase == 1 && m >= STICK_OUT && forward_diagonal(delta)) {
        phase = 2; steps = 0; side = delta > 0; facing = g_dt_facing; held = mods;
    } else if (phase == 2) {
        held |= mods;
        if ((uint32_t)++steps > flick_steps(DT_FLICK_STEPS) ||
            (m >= STICK_OUT && (!forward_diagonal(delta) || (delta > 0) != side))) phase = 0;
    }
    return 0;
}

/* The backward sombrero: L2 held and the right stick to his back, the 45-degree sector opposite to where he faces.
 * It is asked on every step it is held so, until a move starts: a thumb that rolls into the sector, or a man the
 * game has not yet left free to act, would lose an order given only on the push. Then the stick must come back to
 * rest. 1 while asked, for pad 0's man with the last touch; *facing: him now. */
static int sombrero_gesture(uint16_t *facing) {
    static int done;
    const int last = pes6_last_touch();
    const uint32_t ch = PES6_PLAYERS + (uint32_t)last * PES6_PLAYER_SIZE;
    int delta;
    *facing = last ? psp_read16(ch + 0x26u) : 0;
    const float m = right_stick(&delta, *facing);
    if (m < STICK_REST) { done = 0; return 0; }
    if (g_flick.on) done = 1;
    return !done && m >= STICK_OUT && last && psp_read8(ch + PES6_PLAYER_PAD) == 0 &&
           (pes6_ps2pad_buttons & PES6_PAD_L2) && !(pes6_ps2pad_buttons & PES6_PAD_R3) && (delta >= 0x7000 || delta <= -0x7000);
}

/* The nutmeg (the user's mapping, docs/87): L1 held, the right stick straight ahead of him (the 45-degree sector the
 * croqueta's diagonals leave free) and back to rest; a stick that goes on to a diagonal is the croqueta's. 1 when
 * asked, for pad 0's man with the last touch. */
static int nutmeg_gesture(void) {
    static int phase, steps;             /* 0 wait for the centre, 1 at the centre, 2 pushed */
    static uint16_t facing;
    static uint32_t held;
    const int last = pes6_last_touch();
    const uint32_t ch = PES6_PLAYERS + (uint32_t)last * PES6_PLAYER_SIZE;
    if (!last || psp_read8(ch + PES6_PLAYER_PAD) != 0 || g_flick.on || (pes6_ps2pad_buttons & PES6_PAD_R3) ||
        !flick_motion_load(&g_moves[FLICK_NUTMEG_STAND])) { phase = 0; return 0; }
    int delta;
    const float m = right_stick(&delta, phase == 2 ? facing : psp_read16(ch + 0x26u));
    const int ahead = delta > -0x1000 && delta < 0x1000;
    if (m < STICK_REST) {
        const int fire = phase == 2 && (uint32_t)steps <= flick_steps(DT_FLICK_STEPS) && held == PES6_PAD_L1;
        phase = 1;
        return fire;
    }
    const uint32_t mods = pes6_ps2pad_buttons & (PES6_PAD_L1 | PES6_PAD_L2);
    if (phase == 1 && m >= STICK_OUT && ahead) {
        phase = 2; steps = 0; facing = psp_read16(ch + 0x26u); held = mods;
    } else if (phase == 2) {
        held |= mods;
        if ((uint32_t)++steps > flick_steps(DT_FLICK_STEPS) || (m >= STICK_OUT && !ahead)) phase = 0;
    }
    return 0;
}

/* Standing with the ball the game marks no owner. Its own datum is the idle handler's (chara_act_00_idle 0x08EE5028):
 * sub-state 2 is "standing on the ball", entered and kept while he is the last to touch it, and it plays motion 0x19
 * while the ball is low. Returns him, 0 if he is not so. */
static int flick_standing_holder(void) {
    const int last = pes6_last_touch();
    if (!last) return 0;
    const uint32_t ch = PES6_PLAYERS + (uint32_t)last * PES6_PLAYER_SIZE, an = psp_read32(ch + 4u);
    if (psp_read8(ch + PES6_PLAYER_STATE) != 0x00u || psp_read16(ch + 0x18u) != 2u) return 0;
    return psp_read16(an + 0x30u) == 0x19u ? last : 0;
}

/* The reception feints (the user's rules, docs/87). A pass of a team-mate to the man pad 0 controls: R3 with the left
 * stick held to a side (the direction is compulsory) orders the control, up to 5 s before the ball arrives; its height
 * then picks the move: chest, knee or boot, the chest one going on to the knee by itself as the ball drops. A second
 * R3 with a direction sends it over. Any other player's touch drops the order. */
#define TRAP_KEEP_FRAMES 150u                        /* 5 s at 30 */
#define TRAP_CM (13465.0f / 52.5f / 100.0f)          /* field units in a centimetre */
#define TRAP_FLIGHT_S  1.1f                          /* and from it to the grass, the same footage */
#define TRAP_REACH 1.0f                              /* metres he steps to meet the ball at most */
static struct { int stage, who, by, kicker, passer, order, chain; uint16_t dir; uint32_t since; uint32_t clock, began; float from; } g_trap;

/* Lofts the ball from where it is to be `rise` units up and `dist` units on after `steps` steps, in the port's
 * gravity and drag (as flick_hop). */
static void flick_loft(uint32_t ball, float tx, float ty, float tz, int steps) {
    const float dt = psp_read_f32(psp_read32(PES6_MOTION_TABLE)), drag = psp_read_f32(0x08A2F404u);
    if (!(dt > 0.0f) || !(drag > 0.0f) || steps < 2) return;
    const float dx = tx - psp_read_f32(ball + 0x10u), dz = tz - psp_read_f32(ball + 0x18u);
    const float rise = psp_read_f32(ball + 0x14u) - ty, dist = sqrtf(dx * dx + dz * dz);
    float lo_v = -10000.0f, hi_v = 20000.0f, lo_s = 0.0f, hi_s = 20000.0f, vy = 0.0f, speed = 0.0f;
    for (int it = 0; it < 32; it++) {
        vy = -0.5f * (lo_v + hi_v);
        speed = 0.5f * (lo_s + hi_s);
        float h = 0.0f, d = 0.0f, v = vy, u = speed;
        for (int i = 0; i < steps; i++) {
            h -= v / 256.0f * dt;
            d += u / 256.0f * dt;
            v += dt * 188.0f;
            const float n = sqrtf(v * v + u * u);
            u -= dt * (n * u / drag);
            v -= n * v / drag * dt;
        }
        if (h < rise) lo_v = -vy; else hi_v = -vy;
        if (d < dist) lo_s = speed; else hi_s = speed;
    }
    psp_write8(ball + 0x62u, 1);
    psp_write_f32(ball + 0x30u, vy);
    psp_write32(ball + 0x50u, (uint32_t)speed);
    psp_write16(ball + 0x58u, (uint16_t)(int)lroundf(atan2f(-dz, dx) * (65536.0f / 6.2831853f)));
    psp_write32(ball + 0x74u, 0);
    psp_write8(ball + 0x67u, FLICK_KICK_PROTECT);
    flick_predict();
    fprintf(stderr, "[trap] loft %.2f m to %.2f m up in %d steps speed %.0f vy %.0f\n", dist / (100.0f * TRAP_CM), -ty / (100.0f * TRAP_CM), steps, speed, vy);
}

/* Steps from a reception move's start to its hit (all of them at .ball time 20), at his rhythm. */
static int trap_lead(uint32_t ch) {
    const float ritmo = flick_ritmo(pes6_chara_sheet(pes6_chara_at((int)((ch - PES6_PLAYERS) / PES6_PLAYER_SIZE))));
    const int n = (int)lroundf(20.0f / (2.0f * pes6_step_30() * ritmo));
    return n < 1 ? 1 : n > 224 ? 224 : n;
}

/* Lofts the ball to where `next` meets it, him turned as he will be, in `seconds`. */
static int trap_loft_next(uint32_t ch, int next, int steps) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    if (!ball || !flick_motion_load(&g_moves[next]) || g_moves[next].keys < 1) return 0;
    const flick_move *n = &g_moves[next];
    const uint16_t keep = psp_read16(ch + 0x26u);
    float fx, fz, sx, sz;
    psp_write16(ch + 0x26u, (uint16_t)(g_trap.dir + (int)lroundf(g_moves[FLICK_TRAP_OVER].turn * (65536.0f / 360.0f))));
    flick_axes(ch, &fx, &fz, &sx, &sz);
    psp_write16(ch + 0x26u, keep);
    const float kx = n->ball[0].x * n->unit, kz = n->ball[0].z * n->unit;
    flick_loft(ball, psp_read_f32(ch + 0xE0u) + kx * sx + kz * fx, n->ball[0].y * n->unit,
               psp_read_f32(ch + 0xE8u) + kx * sz + kz * fz, steps);
    return 1;
}

/* The height, cm, at which a move meets the ball. */
static float trap_height(int move) {
    return flick_motion_load(&g_moves[move]) && g_moves[move].keys >= 1 ? -g_moves[move].ball[0].y * g_moves[move].unit / TRAP_CM : 0.0f;
}

/* The hit of a reception move. A control leaves the ball where the next move meets it; the last one lands it past
 * the nearest rival that way (6 m, 45 degrees), 1.5 m beyond him, or 3 m on. */
static void flick_trap_touch(uint32_t ch) {
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    const int m = (int)(g_move - g_moves);
    const float a = (float)g_trap.dir * (6.2831853f / 65536.0f), dx = cosf(a), dz = -sinf(a), metre = 100.0f * TRAP_CM;
    const float x = psp_read_f32(ch + 0xE0u), z = psp_read_f32(ch + 0xE8u);
    if (!ball) return;
    psp_write8(PES6_LAST_TOUCH, (uint8_t)g_flick.who);
    if (m != FLICK_TRAP_OVER) {
        if (g_trap.order) {
            /* segundo R3: el sombrero por encima empieza al acabar este control */
            const int left = (int)lroundf((g_move->exit - 20.0f) / flick_rate());
            if (trap_loft_next(ch, FLICK_TRAP_OVER, left + trap_lead(ch))) g_trap.stage = 2;
            else g_trap.stage = 0;
        } else {
            /* control normal: el balon queda muerto en el pie, sin lanzarlo por los aires */
            psp_write32(ball + 0x50u, 0);
            psp_write32(ball + 0x74u, 0);
            psp_write_f32(ball + 0x30u, 0.0f);
            psp_write8(ball + 0x62u, 2);
            psp_write8(ball + 0x67u, 0);
            flick_predict();
            g_trap.stage = 0;
        }
        return;
    }
    float far = 0.0f;
    for (int i = 1; i < PES6_CHARAS; i++) {
        const uint32_t c = PES6_PLAYERS + (uint32_t)i * PES6_PLAYER_SIZE;
        if (psp_read8(c + 0x12u) == psp_read8(ch + 0x12u)) continue;
        const float px = psp_read_f32(c + 0xE0u) - x, pz = psp_read_f32(c + 0xE8u) - z, d = hypotf(px, pz);
        if (d > 0.0f && d < 6.0f * metre && (px * dx + pz * dz) / d > 0.707f && (!(far > 0.0f) || d < far)) far = d;
    }
    const float go = far > 0.0f ? far + 1.5f * metre : 3.0f * metre;
    flick_loft(ball, x + dx * go, -28.0f, z + dz * go, (int)lroundf(TRAP_FLIGHT_S * 30.0f * (pes6_match_at_60 ? 2.0f : 1.0f)));
    g_trap.stage = 0;
}

/* The move for a ball met `cm` above the grass, -1 when none meets it there. Higher up the game's own control takes it. */
static int trap_move_for(float cm) {
    return cm < 45.0f ? FLICK_TRAP_LOW : fabsf(cm - trap_height(FLICK_TRAP_KNEE)) <= 12.0f ? FLICK_TRAP_KNEE : -1;
}

/* How the man is turned as a reception move starts, for a ball at (bx, bz): a control faces him so that the side the
 * clip meets the ball on is the side it comes from (the stick then says where it goes); the last move is turned by
 * the clip's end_move_angle, so that he ends facing the way asked. */
static uint16_t trap_facing(uint32_t ch, int move, float bx, float bz) {
    const flick_move *m = &g_moves[move];
    if (move == FLICK_TRAP_OVER || g_trap.chain) return (uint16_t)(g_trap.dir + (int)lroundf(g_moves[FLICK_TRAP_OVER].turn * (65536.0f / 360.0f)));
    const uint16_t keep = psp_read16(ch + 0x26u);
    float fx, fz, sx, sz;
    psp_write16(ch + 0x26u, 0);
    flick_axes(ch, &fx, &fz, &sx, &sz);
    psp_write16(ch + 0x26u, keep);
    const float kx = m->ball[0].x * m->unit, kz = m->ball[0].z * m->unit;
    const float at = atan2f(-(kx * sz + kz * fz), kx * sx + kz * fx);
    const float to = atan2f(-(bz - psp_read_f32(ch + 0xE8u)), bx - psp_read_f32(ch + 0xE0u));
    return (uint16_t)(int)lroundf((to - at) * (65536.0f / 6.2831853f));
}

static void trap_start(uint32_t ch, int move, uint16_t facing) {
    psp_write16(ch + 0x26u, facing);
    g_flick.px = psp_read_f32(ch + 0xE0u); g_flick.pz = psp_read_f32(ch + 0xE8u);
    flick_start(g_trap.who, 0, move);
    if (g_flick.on) { g_flick.by = g_trap.by; g_flick.heading = g_trap.dir; }
}

/* Every frame; returns 1 when it has taken this R3 press. */
static int trap_step(void) {
    g_trap.clock++;
    const uint32_t rec = PES6_PAD_RECORDS;
    const int pressed = (psp_read32(rec + PES6_PAD_RECORD_PRESSED) & 0x0004u) != 0;
    const int last = pes6_last_touch(), holder = psp_read8(PES6_BALL_OWNER);
    const uint32_t ball = psp_read32(PES6_BALL_PTR);
    int me = 0;
    for (int i = 1; i < PES6_CHARAS && !me; i++)
        if (psp_read8(PES6_PLAYERS + (uint32_t)i * PES6_PLAYER_SIZE + PES6_PLAYER_PAD) == 0) me = i;
    /* the game marks no toucher while a pass flies: the passer is the last one it did mark */
    if (last) g_trap.kicker = last;
    if (last && last != me) g_trap.passer = last;
    if (!ball || !me || !g_trap.kicker) { g_trap.stage = 0; g_trap.order = g_trap.chain = 0; return 0; }
    const uint32_t ch = PES6_PLAYERS + (uint32_t)me * PES6_PLAYER_SIZE;
    int delta = 0;
    int aimed = 0;
    /* La direccion del control puede venir del analogico izquierdo o del Dpad (ambos dan direccion). */
    const uint32_t dpad = psp_read32(rec + PES6_PAD_RECORD_HELD) & 0x00F0u;
    if (dpad) {
        const float dx = ((dpad & 0x0020u) ? 1.0f : 0.0f) - ((dpad & 0x0080u) ? 1.0f : 0.0f);
        const float dy = ((dpad & 0x0010u) ? 1.0f : 0.0f) - ((dpad & 0x0040u) ? 1.0f : 0.0f);
        if (dx != 0.0f || dy != 0.0f) {
            delta = (int)(int16_t)(uint16_t)(int)lroundf(atan2f(dy, dx) * (65536.0f / 6.2831853f));
            aimed = 1;
        }
    }
    if (!aimed) aimed = stick_vector(pes6_ps2pad_left, &delta, 0) >= STICK_OUT;
    const int from = last ? last : g_trap.kicker;
    const int passed = from > 0 && from != me && from < PES6_CHARAS && !holder &&
                       psp_read8(ch + 0x12u) == psp_read8(PES6_PLAYERS + (uint32_t)from * PES6_PLAYER_SIZE + 0x12u);
    /* En PES 2021 esta finta no recibe direccion: el control se hace hacia el lado
     * contrario de donde llega el pase (de la posicion del jugador hacia el balon/pasador). */
    int auto_dir = 0, have_auto = 0;
    {
        const float mx = psp_read_f32(ch + 0xE0u), mz = psp_read_f32(ch + 0xE8u);
        float dx = psp_read_f32(ball + 0x10u) - mx, dz = psp_read_f32(ball + 0x18u) - mz;
        if (hypotf(dx, dz) < 0.5f * (13465.0f / 52.5f) && from > 0 && from < PES6_CHARAS) {
            const uint32_t fp = PES6_PLAYERS + (uint32_t)from * PES6_PLAYER_SIZE;
            dx = psp_read_f32(fp + 0xE0u) - mx; dz = psp_read_f32(fp + 0xE8u) - mz;
        }
        if (hypotf(dx, dz) > 0.2f) {
            auto_dir = (int)(int16_t)(uint16_t)(int)lroundf(atan2f(-dz, dx) * (65536.0f / 6.2831853f));
            have_auto = 1;
        }
    }
    /* the game's own control (the chest one among them): never cut, the feint follows it */
    const int native = !g_flick.on && psp_read8(ch + PES6_PLAYER_STATE) == 0x0eu;
    const int played = native && last == me;
    const uint32_t an = psp_read32(ch + 4u);
    const float at_frame = psp_read_f32(an + 0x38u);
    if (!native) g_trap.began = 0;
    else if (!g_trap.began) { g_trap.began = g_trap.clock; g_trap.from = at_frame; }
    int took = 0;
    if ((g_trap.order || g_trap.chain || g_trap.stage == 2) &&
        (me != g_trap.who || (last && last != g_trap.by && last != g_trap.who) || (holder && holder != g_trap.who) ||
         g_trap.clock - g_trap.since > flick_steps(TRAP_KEEP_FRAMES))) { g_trap.stage = 0; g_trap.order = g_trap.chain = 0; }
    if (pressed && (passed || (played && g_trap.passer) || (g_trap.stage == 2 && g_trap.who == me) || (g_flick.on && flick_is_trap((int)(g_move - g_moves))))) {
        /* El primer control no pide direccion: siempre va contraria a la recepcion. El
         * segundo R3 (por encima) usa el stick si lo hay; si no, la misma automatica. */
        if ((!g_trap.order || !aimed) && have_auto) { delta = auto_dir; aimed = 1; }
        if (!aimed) { /* sin direccion ni referencia de pase: no se ordena */ }
        else {
            if (passed && !g_trap.order) { g_trap.stage = 1; g_trap.who = me; g_trap.by = from; }
            if (played && !g_trap.order) { g_trap.stage = 1; g_trap.who = me; g_trap.by = g_trap.passer; }
            g_trap.order = 1; g_trap.dir = (uint16_t)delta; g_trap.since = g_trap.clock;
            took = 1;
            fprintf(stderr, "[trap] order stage %d dir %u by %d auto=%d\n", g_trap.stage, g_trap.dir, g_trap.by, !aimed || have_auto);
        }
    } else if (pressed) {
        fprintf(stderr, "[trap] R3 aimed=%d dir=%d passed=%d from=%d me=%d holder=%d last=%d stage=%d\n",
                aimed, delta, passed, from, me, holder, last, g_trap.stage);
    }
    /* he has brought a high ball down with his chest: it drops to the knee, met as that control's clip ends */
    if (played && g_trap.order && g_trap.stage == 1 && at_frame > g_trap.from && -psp_read_f32(ball + 0x14u) / TRAP_CM >= 112.0f) {
        const float rate = (at_frame - g_trap.from) / (float)(g_trap.clock - g_trap.began);      /* frames a step */
        const float left = fmaxf(0.0f, psp_read_f32(psp_read32(an + 4u) + 0x24u) * 60.0f - at_frame) / rate;
        if (trap_loft_next(ch, FLICK_TRAP_KNEE, (int)lroundf(left) + trap_lead(ch))) {
            g_trap.order = 0; g_trap.chain = 1; g_trap.since = g_trap.clock;
            fprintf(stderr, "[trap] chest of the game, %.0f steps left\n", left);
        }
    }
    if (g_flick.on || native || !(g_trap.chain || g_trap.order)) return took;
    if (!g_trap.chain && g_trap.stage == 0) return took;
    /* where the ball is at the move's hit */
    if (!flick_motion_load(&g_moves[FLICK_TRAP_KNEE])) return took;
    const int n = trap_lead(ch);
    const float bx = psp_read_f32(ball + 0x47Cu + 4u * (uint32_t)(n - 1));
    const float by = psp_read_f32(ball + 0x7FCu + 4u * (uint32_t)(n - 1));
    const float bz = psp_read_f32(ball + 0xB7Cu + 4u * (uint32_t)(n - 1));
    const float cm = -by / TRAP_CM;                     /* the ball's centre, as hit_data */
    const int falls = n < 2 || by >= psp_read_f32(ball + 0x7FCu + 4u * (uint32_t)(n - 2));
    /* still coming at chest height: the game takes it first */
    if (!g_trap.chain && g_trap.stage == 1)
        for (int i = 0; i < n; i++) {
            const float h = -psp_read_f32(ball + 0x7FCu + 4u * (uint32_t)i) / TRAP_CM;
            if (h >= 112.0f && h < 175.0f && hypotf(psp_read_f32(ball + 0x47Cu + 4u * (uint32_t)i) - psp_read_f32(ch + 0xE0u),
                    psp_read_f32(ball + 0xB7Cu + 4u * (uint32_t)i) - psp_read_f32(ch + 0xE8u)) < 100.0f * TRAP_CM) return took;
        }
    int move = -1;
    if (g_trap.chain) move = falls && cm < trap_height(FLICK_TRAP_KNEE) + 5.0f ? FLICK_TRAP_KNEE : -1;
    else if (g_trap.stage == 1) move = trap_move_for(cm);
    else if (g_trap.stage == 2) move = falls && cm < trap_height(FLICK_TRAP_OVER) + 5.0f ? FLICK_TRAP_OVER : -1;
    if (move < 0 || !flick_motion_load(&g_moves[move])) return took;
    const flick_move *m = &g_moves[move];
    /* where the move will hit, him turned as it starts (flick_start): the step he has to take to the ball */
    const uint16_t keep = psp_read16(ch + 0x26u);
    float fx, fz, sx, sz;
    const uint16_t facing = trap_facing(ch, move, bx, bz);
    psp_write16(ch + 0x26u, facing);
    flick_axes(ch, &fx, &fz, &sx, &sz);
    psp_write16(ch + 0x26u, keep);
    const float kx = m->ball[0].x * m->unit, kz = m->ball[0].z * m->unit;
    const float gap = hypotf(bx - (psp_read_f32(ch + 0xE0u) + kx * sx + kz * fx), bz - (psp_read_f32(ch + 0xE8u) + kx * sz + kz * fz));
    if (gap > TRAP_REACH * 100.0f * TRAP_CM) return took;
    if (g_trap.chain) g_trap.chain = 0; else g_trap.order = 0;
    fprintf(stderr, "[trap] move %d ball %.0f cm gap %.2f m\n", move, cm, gap / (100.0f * TRAP_CM));
    g_trap.since = g_trap.clock;
    trap_start(ch, move, facing);
    return took;
}

#define FLICK_KEEP_FRAMES 30u      /* one second, at 30 */
static void rainbow_step(void) {
    static uint32_t first_press[8];
    static uint8_t ask[8], move[8], wanted_side[8];
    static float prev_x[PES6_CHARAS], prev_z[PES6_CHARAS];     /* each player a step ago: his speed */
    static uint8_t want_dir[8], by[8];          /* by: who had touched it when the order was given */
    static uint32_t since[8];                   /* and when */
    static uint16_t first_facing[8];    /* him at the first R3: the stick is read against it */
    static uint16_t run_facing;          /* pad 0: the way he ran when the double touch was asked */
    static uint32_t clock;
    clock++;
    flick_watch();
    if (!ps2pad_effective() || pes6_phase(0) != 4 || pes6_phase(1) != 1 || pes6_paused()) { g_dt_eligible = 0; return; }
    {
        int side, which;
        uint16_t run;
        if (doubletouch_flick(&side, &which, &run)) {
            ask[0] = 1; by[0] = (uint8_t)pes6_last_touch(); since[0] = clock; move[0] = (uint8_t)which; wanted_side[0] = (uint8_t)side; run_facing = run;
        }
    }
    if (nutmeg_gesture()) {
        ask[0] = 1; by[0] = (uint8_t)pes6_last_touch(); since[0] = clock; move[0] = FLICK_NUTMEG_STAND;
    }
    {
        uint16_t facing;
        if (sombrero_gesture(&facing)) {
            if (!ask[0]) since[0] = clock;                    /* asked on every step it is held */
            by[0] = (uint8_t)pes6_last_touch(); ask[0] = 1; move[0] = FLICK_ARCOIRIS; want_dir[0] = DIR_BACK; first_facing[0] = facing; }
    }
    const int trapped = trap_step();
    if (trapped) { first_press[0] = 0; ask[0] = 0; }
    for (unsigned pad = 0; pad < 8; pad++) {
        const uint32_t rec = PES6_PAD_RECORDS + pad * PES6_PAD_RECORD_STRIDE;
        if (!(trapped && !pad) && (psp_read32(rec + PES6_PAD_RECORD_PRESSED) & 0x0004u)) {                       /* R3 */
            const uint32_t before = first_press[pad];
            first_press[pad] = clock;
            const int last = pes6_last_touch();
            const uint16_t facing = last ? psp_read16(PES6_PLAYERS + (uint32_t)last * PES6_PLAYER_SIZE + 0x26u) : 0;
            const int second = before && clock - before <= flick_steps(RAINBOW_TAP_FRAMES);
            if (!second) first_facing[pad] = facing;
            if (before && clock - before <= flick_steps(RAINBOW_TAP_FRAMES) && last &&
                psp_read8(PES6_PLAYERS + (uint32_t)last * PES6_PLAYER_SIZE + PES6_PLAYER_PAD) == pad) {
                ask[pad] = 1; by[pad] = (uint8_t)last; since[pad] = clock;
                move[pad] = FLICK_ARCOIRIS;
                want_dir[pad] = (uint8_t)(pad ? DIR_FRONT : flick_direction(pes6_ps2pad_left, first_facing[pad]));
                first_press[pad] = 0;
            }
        }
        /* PES 2021 takes the order on the frame it is given, no touch waited for (0x1407dd700, 0x1407ddd10): the man
         * free to act and the ball, as predicted 20 frames of 1/60 s on (+1), within 4 m of him. The clip then
         * brings the ball from where it is to its contact (flick_hold). */
        /* The order is kept (the user's rule, docs/87): pressed with the ball away from him, it waits for him to reach
         * it again, FLICK_KEEP_FRAMES at most; anyone else's touch drops it. */
        if (!ask[pad]) continue;
        const int owner = psp_read8(PES6_LAST_TOUCH), holder = psp_read8(PES6_BALL_OWNER);
        const uint32_t ball = psp_read32(PES6_BALL_PTR);
        if (!owner || !ball || g_flick.on || owner != by[pad] || (holder && holder != owner) ||
            clock - since[pad] > flick_steps(FLICK_KEEP_FRAMES)) { ask[pad] = 0; continue; }
        const uint32_t ch = PES6_PLAYERS + (uint32_t)owner * PES6_PLAYER_SIZE;
        const int state = psp_read8(ch + PES6_PLAYER_STATE);
        if (psp_read8(ch + PES6_PLAYER_PAD) != pad ||
            !(state == 0x02 || state == 0x13 || state == 0x19 || flick_standing_holder() == owner)) continue;
        const uint32_t n = flick_steps(10) + 1u;
        const float dx = psp_read_f32(ball + 0x47Cu + 4u * n) - psp_read_f32(ch + 0xE0u);
        const float dz = psp_read_f32(ball + 0xB7Cu + 4u * n) - psp_read_f32(ch + 0xE8u);
        if (sqrtf(dx * dx + dz * dz) > 4.0f * (13465.0f / 52.5f)) continue;
        /* A feint starts only with the ball at his feet: within 0.4 m of him, the touch radius of PES 2021
         * (0x1407dc7c0; its vtable +0xB0, 0x1407d8a60), measured here from the man. */
        if (hypotf(psp_read_f32(ball + 0x10u) - psp_read_f32(ch + 0xE0u), psp_read_f32(ball + 0x18u) - psp_read_f32(ch + 0xE8u))
                > 0.4f * (13465.0f / 52.5f)) continue;
        /* The croqueta is made at a jog or standing, never sprinting: with R1 held (the game's own dash bit in his
         * command word) there is none (the user's rule, docs/87). */
        if (flick_is_doubletouch(move[pad]) && (psp_read32(ch + 0xB0u) & 0x800u)) continue;
        /* The nutmeg is a low-ball feint (the user's rule, docs/87): with the ball off the grass it waits. */
        if (move[pad] == FLICK_NUTMEG_STAND && psp_read_f32(ball + 0x14u) < -30.0f) continue;
        const pes6_sheet *sheet = pes6_chara_sheet(pes6_chara_at(owner));
        if (!sheet) continue;
        const int tec = pes6_attr(sheet->base_attr, PES6_ATTR_TECHNIQUE);
        if (move[pad] == FLICK_ARCOIRIS && want_dir[pad] == DIR_BACK) {      /* the sombrero */
            if (tec < SOMBRERO_MIN || pes6_attr(sheet->base_attr, PES6_ATTR_DRIBBLE_ACCURACY) < SOMBRERO_MIN) continue;
        } else if (move[pad] != FLICK_DOUBLETOUCH && move[pad] != FLICK_NUTMEG_STAND && !pes6_can_rainbow(sheet->base_attr))
            continue;
        g_flick.px = prev_x[owner]; g_flick.pz = prev_z[owner];
        int variant = move[pad];
        /* Every skill has two versions: the special one from Technique 90, the normal one under it (the user's
         * rule, docs/87). */
        if (variant == FLICK_DOUBLETOUCH && tec < 90) {
            if (!flick_motion_load(&g_moves[FLICK_DOUBLETOUCH_BASIC])) continue;
            variant = FLICK_DOUBLETOUCH_BASIC;
        }
        /* The special one has its own clip standing (speed class 0, 8.8 km/h or less). */
        if (variant == FLICK_DOUBLETOUCH &&
            hypotf(psp_read_f32(ch + 0xE0u) - g_flick.px, psp_read_f32(ch + 0xE8u) - g_flick.pz)
                / (13465.0f / 52.5f) * (pes6_match_at_60 ? 60.0f : 30.0f) * 3.6f <= 8.8f &&
            flick_motion_load(&g_moves[FLICK_DOUBLETOUCH_STAND]))
            variant = FLICK_DOUBLETOUCH_STAND;
        /* Simplificacion pedida por el usuario: la croqueta con salto en movimiento usaba el clip
         * _trote y salia mal; queda una sola variante (doble_toque_salto.mot) para parado y trote. */
        /* and the nutmeg its trot clip over speed class 0 */
        if (variant == FLICK_NUTMEG_STAND &&
            hypotf(psp_read_f32(ch + 0xE0u) - g_flick.px, psp_read_f32(ch + 0xE8u) - g_flick.pz)
                / (13465.0f / 52.5f) * (pes6_match_at_60 ? 60.0f : 30.0f) * 3.6f > 8.8f &&
            flick_motion_load(&g_moves[FLICK_NUTMEG_RUN]))
            variant = FLICK_NUTMEG_RUN;
        if (move[pad] == FLICK_ARCOIRIS) {
            variant = flick_variant(ch, psp_read_f32(ch + 0xE0u) - g_flick.px, psp_read_f32(ch + 0xE8u) - g_flick.pz,
                                    want_dir[pad], sheet->db_id, tec);
            if (variant < 0) continue;
        }
        if (variant == FLICK_ARCOIRIS_BACK) {
            const float kmh = hypotf(psp_read_f32(ch + 0xE0u) - g_flick.px, psp_read_f32(ch + 0xE8u) - g_flick.pz)
                              / (13465.0f / 52.5f) * (pes6_match_at_60 ? 60.0f : 30.0f) * 3.6f;
            if (kmh > SOMBRERO_WALK_KMH) continue;
            fprintf(stderr, "[flick] sombrero from %.1f km/h\n", kmh);
        }
        const pes6_db_player *foot = pes6_db_player_at(sheet->db_id);
        /* PES 2021 takes the arcoiris' side from the stronger foot (0x1407d9f90: command 0x1A is type 5B, or 5C, its
         * mirror, for attribute 0x34 = 1). PES 6: bit 0 of sheet +0x68 (the database's +0x34), 1 = left. */
        const int mirror = flick_is_doubletouch(move[pad]) ? wanted_side[pad]
                         : foot && (foot->sheet_68 & 1);
        /* the double touches start from the facing the gesture was made against: the left stick, read all along, may
         * have begun to turn him (the diagonal clip then turns him itself) */
        if (flick_is_doubletouch(move[pad]) && clock - since[pad] <= flick_steps(3))   /* later he faces where he runs */
            psp_write16(ch + 0x26u, run_facing);
        if (variant == FLICK_ARCOIRIS_BACK) psp_write16(ch + 0x26u, first_facing[pad]);     /* pulling back turned him */
        fprintf(stderr, "[flick] order kept %u steps\n", (unsigned)(clock - since[pad]));
        ask[pad] = 0;
        flick_start(owner, mirror, variant);
    }
    for (int i = 1; i < PES6_CHARAS; i++) {
        const uint32_t c = PES6_PLAYERS + (uint32_t)i * PES6_PLAYER_SIZE;
        prev_x[i] = psp_read_f32(c + 0xE0u); prev_z[i] = psp_read_f32(c + 0xE8u);
    }
}

/* PS2 triggers and face buttons have no direct PSP equivalent in three combinations (docs/36 §8):
 *   L2+R1 / L2+R2  -> SELECT+R / SELECT+L  (team attack / defence level; copies of R / L in slots 24 / 25)
 *   L2 + face      -> SELECT + d-pad ↑ / → / ↓ / ←  (the four manual team strategies, slots 20..23)
 * R1 already maps to the copy of R (PES6_BTN_MAP[24] = 11); the others are translated here from the physical pad
 * record, after match_pads_update has built the command words. With L2 held the face actions are cleared, as PSP
 * SELECT does; L2+R2 also drops the R2 action so it is only SELECT+L. */
static void ps2_translate_pad_block(void) {
    if (!ps2pad_effective()) return;
    for (unsigned pad = 0; pad < 8; pad++) {
        /* PS2 has no PSP "analog stick Type": ignore Type 2's manual-pass-without-R3 flag (right stick gestures
         * and R3 manual pass only). The displayed type (+5) is left alone. */
        psp_write8(PES6_PLAYER_TYPE2_FLAG + pad * 0x24u, 0);
        const uint32_t blk = 0x090B4050u + pad * 0x18u;
        const uint32_t rec = PES6_PAD_RECORDS + pad * PES6_PAD_RECORD_STRIDE;
        const uint32_t rp = psp_read32(rec + PES6_PAD_RECORD_PRESSED) & 0xFFFFu;
        const uint32_t rh = psp_read32(rec + PES6_PAD_RECORD_HELD) & 0xFFFFu;
        uint32_t pressed = psp_read32(blk + 0u), held = psp_read32(blk + 8u);
        if (rh & (1u << 8)) {                     /* L2 = PSP SELECT (command bit 8, 0x100) */
            held |= 0x100u;
            if (rp & (1u << 8)) pressed |= 0x100u;
            /* Strict PS2: no face actions and no SELECT+d-pad strategies while L2 is held; the d-pad movement
             * bits 4..7 stay, only the direction copies 20..23 are dropped. L2+face is translated below.
             * The copy of L (slot 25) is exposed only by L2+R2, never by L1/L2+L1. */
            pressed &= ~(0x000FF000u | (0xFu << 20) | (1u << 25));
            held &= ~(0x000FF000u | (0xFu << 20) | (1u << 25));
            if (rp & (1u << 12)) pressed |= 1u << 23;   /* △ -> ↑ */
            if (rp & (1u << 13)) pressed |= 1u << 20;   /* ○ -> → */
            if (rp & (1u << 14)) pressed |= 1u << 21;   /* × -> ↓ */
            if (rp & (1u << 15)) pressed |= 1u << 22;   /* □ -> ← */
            if (rh & (1u << 9)) {                 /* L2+R2 -> SELECT+L (defence-strong) */
                held &= ~(1u << 9);
                pressed &= ~(1u << 9);
                held |= 1u << 25;
                if (rp & (1u << 9)) pressed |= 1u << 25;
            }
            if (rh & (1u << 11)) {                /* L2+R1 -> SELECT+R (attack-strong) */
                held |= 1u << 24;
                if (rp & (1u << 11)) pressed |= 1u << 24;
            }
        }
        psp_write32(blk + 0u, pressed);
        psp_write32(blk + 8u, held);
    }
}

static void stick_dirs_ps2(void) {
    static const uint32_t row[8] = { 1, 0, 3, 2, 5, 4, 7, 6 };     /* first vector: the left stick (slots 0..3), second: the right (4..7) */
    const int ps2 = ps2pad_effective();
    if (ps2)
        for (unsigned i = 0; i < 24; i++) psp_write32(PES6_STICK_ROWS + i * 4u, row[i & 7u]);
    /* the button table (PES6_BTN_MAP): slot 8 (0x100, "no actions, only the direction") is fed by SELECT on the PSP and by
     * L2 (word bit 8) on the PS2 (game.ovl 0xC9A3E0 + 8 * 4) */
    if (ps2) psp_write32(PES6_BTN_MAP + 8u * 4u, 8u);
    psp_orig_match_input_stick_dirs();
    ps2_translate_pad_block();
    rainbow_step();
    if (g_ps2pad_log > 0) {                      /* PES6_PS2PAD_LOG=1: the second vector of pad 0 when it changes */
        static uint32_t last = ~0u;
        const uint32_t v = psp_read32(0x090B4110u), m = psp_read32(0x090B4130u);
        static int last_who = -1, last_state = -1;       /* the state of the player pad 0 controls, when it changes */
        for (int i = 1; i < PES6_CHARAS; i++) {
            const uint32_t rec = PES6_PLAYERS + (uint32_t)i * PES6_PLAYER_SIZE;
            if (psp_read8(rec + PES6_PLAYER_PAD) != 0) continue;
            const int st = psp_read8(rec + PES6_PLAYER_STATE);
            if (i != last_who || st != last_state) {
                fprintf(stderr, "[ps2pad] player %d state %02x  2nd=%04x/%u 1st=%04x/%u\n", i, (unsigned)st,
                        v & 0xFFFFu, v >> 16 & 0xFFu, m & 0xFFFFu, m >> 16 & 0xFFu);
                last_who = i; last_state = st;
            }
            break;
        }
        static uint32_t last_held = ~0u;               /* pad 0's held buttons, when L2's slot (0x100) or R1/R2 change */
        const uint32_t held = psp_read32(0x090B4058u) & 0xB00u, prsd = psp_read32(0x090B4050u) & 0xB00u;
        if ((held << 12 | prsd) != last_held) {
            last_held = held << 12 | prsd;
            fprintf(stderr, "[ps2pad] pad0 held %03x pressed %03x (0x100 L2 slot, 0x200 R2, 0x800 R1)\n", (unsigned)held, (unsigned)prsd);
        }
        if (v != last) {
            last = v;
            fprintf(stderr, "[ps2pad] on=%d right=%02x,%02x 2nd=%04x mag %u  1st=%04x mag %u\n", pes6_ps2pad_on,
                    (unsigned)(pes6_ps2pad_right & 0xFF), (unsigned)(pes6_ps2pad_right >> 8 & 0xFF), v & 0xFFFFu, v >> 16 & 0xFFu,
                    m & 0xFFFFu, m >> 16 & 0xFFu);
        }
    }
}

/* The PS2 cancels the action with R1+R2; the PSP game does it with ○+△ (0x3000) in 24 places of game.ovl
 * (pes6_sites.h: cancel_NN). Just before each "andi 0x3000" the hook lets the bits through when the command
 * word holds R1 (0x800) and R2 (0x200). Only with the PS2 pad: the touch scheme keeps its own way. */
static int g_cancel_seen[24];
static void cancel_site(unsigned n, unsigned reg) {
    if (!ps2pad_effective()) return;
    const uint32_t v = psp_cpu.r[reg];
    if ((v & 0xA00u) == 0xA00u) {
        psp_cpu.r[reg] = v | 0x3000u;
        if (g_ps2pad_log > 0 && !g_cancel_seen[n]) { g_cancel_seen[n] = 1; fprintf(stderr, "[ps2pad] cancel R1+R2 at site %u (word %08x)\n", n, (unsigned)v); }
        return;
    }
    /* Strict PS2: ○+△ is not super cancel. If both face bits are present without R1+R2 drop ○ (keep △ for
     * its own action) so the andi 0x3000 test fails as in the PS2 game. */
    if ((v & 0x3000u) == 0x3000u) psp_cpu.r[reg] = v & ~0x2000u;
}
#define CANCEL_SITES X(0,00,3) X(1,01,3) X(2,02,3) X(3,03,3) X(4,04,3) X(5,05,17) X(6,06,17) X(7,07,3) X(8,08,3) X(9,09,3) X(10,10,3) X(11,11,6) X(12,12,3) X(13,13,3) X(14,14,3) X(15,15,3) X(16,16,3) X(17,17,3) X(18,18,3) X(19,19,4) X(20,20,3) X(21,21,3) X(22,22,3) X(23,23,4)
#define X(n, nn, r) static void cancel_##nn(void) { cancel_site(n, r); }
CANCEL_SITES
#undef X

void pes6_gameplay_apply(int controls) {
    g_controls_psp = controls == GAME_CTRL_PSP;
    fprintf(stderr, "[gameplay] controls %s\n", g_controls_psp ? "PSP" : "PS2");
}

void pes6_rules_init(const char *io_root) {
    psp_hook_eye_gaze = rule_eye_gaze;
    psp_hook_chara_pose_build = flick_pose_build;
    psp_hook_of_default_build = keep_mod_data;
    psp_hook_contact_ticket = pes6_referee_contact_ticket;
    psp_hook_contact_resolver = pes6_referee_contact_resolver;
    psp_hook_frustum_cull_box = frustum_cull_box;
    psp_hook_frustum_cull_v56 = frustum_cull_v56;
    psp_hook_frustum_cull_pt = frustum_cull_pt;
    psp_hook_feint_touch = feint_touch_hook;
    psp_hook_feint_trap = feint_trap_hook;
    psp_hook_feint_state = feint_state_hook;
    psp_hook_chara_locomotion = chara_locomotion_hook;
    psp_hook_chara_command_from_pad_r2 = command_r2_window;
    psp_hook_ctrl_read = ctrl_read_ps2;
    psp_hook_match_input_stick_dirs = stick_dirs_ps2;
    g_ps2pad_log = getenv("PES6_PS2PAD_LOG") != NULL;
    #define X(n, nn, r) psp_site_cancel_##nn = cancel_##nn;
    CANCEL_SITES
#undef X
    psp_hook_screen_fade = screen_fade_scaled;
    const char *sl = getenv("PES6_SHOT_LOG");
    g_shot_log = sl && *sl == '1';
    if (g_shot_log) psp_hook_shot_kick = shot_kick_logged;
    const char *ease = getenv("PES6_NET_EASE");
    if (ease && *ease) g_ease_env = atoi(ease);
    /* The PS2-like camera: the eye is moved back along the line of sight (the view matrix itself), so the 2D layers
     * (indicator, names) stay on the players. PES6_CAMERA=<factor> (default 1.3), PES6_CAM_ORIG=1 the game's own;
     * PES6_CAM_FOCAL=1 the focal-length widening instead (the EBOOT patch's way; the indicator drifts with it) */
    if (!getenv("PES6_CAM_ORIG")) {
        const char *cf = getenv("PES6_CAM_FOCAL"), *ck = getenv("PES6_CAMERA");
        camera_modes_init();
        /* The PS2 camera, native (docs/53): the PS2 projection for the whole match and training, no scene
         * recognition, no distance or focal hooks. PES6_CAM_MODE = game (the game's own camera option, the default) |
         * corta|intermedia|larga|amplia (or 1..9: that camera type). The old distance/focal camera comes back with
         * PES6_CAMERA=<factor> or PES6_CAM_FOCAL=1. */
        const char *cm = getenv("PES6_CAM_MODE");
        int m = (ck && *ck) || (cf && *cf == '1') ? -1 : 0;
        if (cm && *cm) {
            static const char *const nm[4] = { "corta", "intermedia", "larga", "amplia" };
            m = 0;
            for (int i = 0; i < 4; i++) if (!strcmp(cm, nm[i])) m = i + 1;
            if (cm[0] >= '1' && cm[0] <= '9' && !cm[1]) m = cm[0] - '0';
        }
        if (m >= 0) pes6_camera_set_mode(m);
        if (m >= 0) psp_hook_camera_update_matrices = camera_ps2_matrices;   /* the game's own screen projection follows the PS2 view */
        else if (cf && *cf == '1') { psp_hook_camera_update_matrices = camera_focal_wide; psp_site_layer_scale = layer_scale_wide; }
        else {
            pes6_camera_set_distance(ck && atof(ck) > 0.5 ? (float)atof(ck) : 1.3f);
            psp_hook_camera_update_matrices = camera_focal_ramp;      /* corners and goal kicks: focal, not distance */
        }
        const char *cl = getenv("PES6_CAM_LOG");
        if (cl && *cl == '1') { g_cam_log = 1; psp_add_vblank_task(camera_log_task); }
        psp_add_vblank_task(vfpu_log_task);
        psp_add_vblank_task(camera_dump_task);
    }
    snprintf(g_ml_root, sizeof g_ml_root, "%s", io_root ? io_root : ".");
    { const char *d = getenv("PES6_ML_DUMP"); if (d && *d == '1') psp_add_vblank_task(ml_dump_task); }
    const char *ml = getenv("PES6_ML_LOG");
    if (ml && *ml == '1') {
        psp_hook_ml_cand_6C438 = ml_cand_6C438_logged; psp_hook_ml_cand_6F318 = ml_cand_6F318_logged;
        psp_hook_ml_cand_6D9B0 = ml_cand_6D9B0_logged; psp_hook_ml_cand_6B9B8 = ml_cand_6B9B8_logged;
    }
    psp_add_vblank_task(net_ease_task);
    psp_add_vblank_task(rate_task);
    pes6_comm_init(io_root);                                   /* comentarista: solo si el usuario puso sus archivos */
    const char *sim60 = getenv("PES6_SIM60");
    pes6_match_rate_60(!sim60 || !*sim60 || *sim60 != '0');    /* 60 siempre; PES6_SIM60=0 solo para comparar */
    char path[1024], line[128];
    snprintf(path, sizeof path, "%s/rules.txt", io_root ? io_root : ".");
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "#\r\n \t")] = 0;
        if (*line) enable(line, path);
    }
    if (f) fclose(f);
    const char *env = getenv("PES6_RULES");
    if (env && *env) {
        char *copy = strdup(env), *save = NULL;
        for (char *tok = strtok_r(copy, ", ", &save); tok; tok = strtok_r(NULL, ", ", &save))
            enable(tok, "PES6_RULES");
        free(copy);
    }
    pes6_rules_report(stderr);
}

void pes6_rules_report(FILE *out) {
    for (int i = 0; i < N_RULES; i++)
        if (*g_rules[i].hook == g_rules[i].fn) fprintf(out, "[rules] %s: %s\n", g_rules[i].name, g_rules[i].what);
}

/* The table of five LOD pointers (0x089B0C90): the game picks a model's detail by distance through
 * it. All five at the first (most detailed) one = High LOD. Only if the original bytes are there. */
#define LOD_TABLE 0x089B0C90u
void pes6_high_lod(int on) {
    static const uint32_t orig[5] = { 0x08840618u, 0x08840508u, 0x0884040Cu, 0x0884040Cu, 0x08840324u };
    uint32_t before[5], after[5];
    for (int i = 0; i < 5; i++) {
        before[i] = psp_read32(LOD_TABLE + 4u * i);
        if (on) psp_write32(LOD_TABLE + 4u * i, orig[0]);      /* five times the most detailed one */
        else psp_write32(LOD_TABLE + 4u * i, orig[i]);         /* the game's own */
        after[i] = psp_read32(LOD_TABLE + 4u * i);
    }
    fprintf(stderr, "[lod] %s: %08x %08x %08x %08x %08x -> %08x %08x %08x %08x %08x\n",
            on ? "high detail at every distance" : "the game's own detail",
            before[0], before[1], before[2], before[3], before[4], after[0], after[1], after[2], after[3], after[4]);
}
