/* PES6PORT — match rules written in C on top of the game's own (docs/25 §3).
 *
 * A rule is a replacement for a game function listed in pes6_hooks.h: set its psp_hook_<name>
 * pointer and the game calls the replacement instead. To add a rule: write the function below,
 * add it to g_rules, and (if its game function is new) a PES6_HOOK line + refresh.sh --code.
 * A rule that needs the match state reads it through pes6_game.h. */
#include "rules.h"

#include "pes6_game.h"
#include "referee.h"
#include "settings.h"

#include <psprecomp/cpu.h>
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

/* The kick's power (rec+0x4D, 0x80 full; docs/42): shots, lofted passes, corners, free kicks and long
 * throw-ins. The game adds a fixed amount each step the button is held (0x20 a shot queued, 0x10
 * winding up, 8-0x10 at a set piece), so at 60 Hz the same press gave twice the power: a 133 ms tap
 * on square 0x80 instead of the PSP's 0x40, high over the bar. Each step's rise is scaled back to the
 * PSP's per second; PES6_SHOT_FILL=k scales a shot's (square) further (1 = the PSP), carried per
 * player so k < 1 adds up. `charging` is the v0 that means "still charging" for the set-piece and
 * throw-in parts (they also answer "kick now" once full, which the scaled power no longer is); -1 none. */
static float g_shot_fill = 1.0f;
static float g_power_carry[23];
static int g_ps2pad_log = -1;
static uint32_t g_r_hist[8];          /* command_r2_window: each pad's R presses, a bit a step */
static void power_scaled(void (*orig)(void), int charging) {
    const uint32_t ch = psp_cpu.r[4];
    const unsigned i = (ch - PES6_PLAYERS) / 0x240u;
    const int before = psp_read8(ch + 0x4D);
    orig();
    const uint32_t cmd = psp_read32(ch + 0xB0);
    const float k = (cmd & 0x8000 ? g_shot_fill : 1.0f) * (pes6_match_at_60 ? 0.5f : 1.0f);
    const int after = psp_read8(ch + 0x4D), rise = after - before;
    /* only a held button's rise: the kick also writes its own power (AI, auto shots) */
    if (k == 1.0f || i >= 23 || rise <= 0 || rise > 0x20 || !(cmd & 0xF000)) return;
    const float want = rise * k + g_power_carry[i];
    const int add = (int)want;
    g_power_carry[i] = want - (float)add;
    psp_write8(ch + 0x4D, (uint8_t)(before + add));
    if (charging >= 0 && before + add < 0x80) psp_cpu.r[2] = (uint32_t)charging;
}
static void shot_charge_queued(void) { power_scaled(psp_orig_shot_charge_queued, -1); }
static void shot_act(void) { power_scaled(psp_orig_chara_act_04_FB_shoot, -1); }
static void setpiece_charge(void) { power_scaled(psp_orig_setpiece_charge, 0); }
static void throw_in_charge(void) { power_scaled(psp_orig_throw_in_charge, 1); }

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
    /* PS2 pad: R2 is a button of its own, so R twice stays R twice (the PS2 has no such conversion). The game counts the
     * R presses (0x800) of the last 16 steps in 16 words at 0x08A2FCCC + pad * 0x40: with the old ones cleared, the
     * count of this step never reaches two. */
    if (ps2pad_effective() && pad < 8)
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
    if (pad > 7 || ps2pad_effective()) return;
    const int r = !psp_read8(PAD_INPUT_OFF) && (psp_read32(USER_PAD_PRESSED + pad * 0x18u) & 0x800);
    hist[pad] = hist[pad] << 1 | (uint32_t)r;
    if (!pes6_match_at_60 || __builtin_popcount(hist[pad]) < 2 || __builtin_popcount(hist[pad] & 0xFFFFu) >= 2) return;
    for (uint32_t a = ch + 0xB0; a <= ch + 0xB4; a += 4) {
        const uint32_t w = psp_read32(a);
        if (w & 0x800) psp_write32(a, w - 0x600);
    }
}

size_t pes6_rules_state(void *buf, int set) {
    const size_t n = sizeof g_power_carry + sizeof g_r_hist;
    if (!buf) return n;
    uint8_t *b = buf;
    if (set) { memcpy(g_power_carry, b, sizeof g_power_carry); memcpy(g_r_hist, b + sizeof g_power_carry, sizeof g_r_hist); }
    else { memcpy(b, g_power_carry, sizeof g_power_carry); memcpy(b + sizeof g_power_carry, g_r_hist, sizeof g_r_hist); }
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

static void rate_task(void) {
    const int want = g_want_60 && atomic_load(&g_allow_60);
    if (want != pes6_match_at_60 && !pes6_game_ovl_loaded()) {
        pes6_match_at_60 = want;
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
uint32_t pes6_ps2pad_buttons;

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

void pes6_gameplay_apply(int controls, int referee) {
    g_controls_psp = controls == GAME_CTRL_PSP;
    pes6_referee_set_mode(referee == REFEREE_PES5);
    fprintf(stderr, "[gameplay] controls %s, referee %s\n",
            g_controls_psp ? "PSP" : "PS2", referee == REFEREE_PES5 ? "PES5" : "PES6");
}

void pes6_rules_init(const char *io_root) {
    psp_hook_of_default_build = keep_mod_data;
    psp_hook_foul_check = pes6_referee_foul_check;
    psp_hook_contact_ticket = pes6_referee_contact_ticket;
    psp_hook_contact_resolver = pes6_referee_contact_resolver;
    psp_hook_contact_wrapper = pes6_referee_contact_wrapper;
    psp_hook_contact_wrapper_2dd8 = pes6_referee_contact_wrapper_2dd8;
    psp_hook_frustum_cull_box = frustum_cull_box;
    psp_hook_frustum_cull_v56 = frustum_cull_v56;
    psp_hook_frustum_cull_pt = frustum_cull_pt;
    psp_hook_shot_charge_queued = shot_charge_queued;
    psp_hook_chara_act_04_FB_shoot = shot_act;
    psp_hook_setpiece_charge = setpiece_charge;
    psp_hook_throw_in_charge = throw_in_charge;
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
    const char *fill = getenv("PES6_SHOT_FILL");
    if (fill && *fill && atof(fill) > 0) g_shot_fill = (float)atof(fill);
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
    const char *sim60 = getenv("PES6_SIM60");
    pes6_match_rate_60(sim60 && *sim60 && *sim60 != '0');      /* docs/18 §5b */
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
