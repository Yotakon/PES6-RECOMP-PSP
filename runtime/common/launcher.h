/* PES6PORT — the pre-game menu: play, the game version (docs/17) and the
 * settings (docs/19).
 *
 * Host-neutral: it draws into a 480x272 RGBA buffer (0xAABBGGRR) that the host
 * presents as it presents a game frame, and takes the host's PSP button mask
 * plus, on a touch screen, where a finger was lifted. */
#ifndef PES6_LAUNCHER_H
#define PES6_LAUNCHER_H

#include <stdint.h>

#include "settings.h"
#include "version.h"

/* One control in the Controls screen's picture: where the host really puts it, so the picture
 * shows the player's own layout and hand. x and y are 0..1 of the screen, r a fraction of its
 * height. The kinds up to DPAD, SELECT and START are the host's control numbers. */
enum { PES6_PV_SQUARE, PES6_PV_CROSS, PES6_PV_CIRCLE, PES6_PV_TRIANGLE, PES6_PV_L, PES6_PV_R, PES6_PV_L_SQUARE,
       PES6_PV_R_SQUARE, PES6_PV_L_TRIANGLE, PES6_PV_R_TRIANGLE, PES6_PV_DPAD, PES6_PV_SELECT, PES6_PV_START,
       PES6_PV_DASH, PES6_PV_STICK,
       PES6_PV_UP, PES6_PV_RIGHT, PES6_PV_DOWN, PES6_PV_LEFT,       /* the d-pad's arrows */
       PES6_PREVIEW_MAX };
typedef struct { float x, y, r; int kind; } pes6_preview_control;

typedef struct {
    const pes6_version *v;
    int n, ver;         /* the versions, and the chosen one */
    pes6_settings *s;   /* changed in place */
    int android;        /* touch rows; no renderer row (always GPU) */
    char pad_name[64];  /* the connected gamepad, "" for none */
    /* The ISO row (Android without the game inside the APK, docs/35): the host fills these
     * each frame; iso == NULL hides the row. */
    const char *iso;      /* its value: the file, or what is being done with it */
    const char *iso_help; /* the line under the rows while it is focused */
    int iso_ready;        /* a valid ISO is installed: Play may start */
    int cat;            /* page 0: 0 the hub of categories, else 1 + the open category */
    int hub_sel;        /* the hub's focus: a category, or CAT_N for JUGAR */
    int sel;            /* highlighted row of the open category */
    uint32_t held;      /* buttons down at the last update: act on presses only */
    /* The Controls screen (Android, docs/19 §9), a page of this same menu. */
    int page;           /* 0 the hub and its categories, 1 Controls, 2 Patches, 3 Online, 4 Gamepad */
    int menu_sel;       /* the main menu's focus: Jugar, Ajustes, Salir */
    int set_sec, set_row, set_in;   /* Settings: the section, the row in it, and whether the focus is on the rows */
    int ctl_sel;        /* its pad focus: a scheme, or CTRL_COUNT for Editar */
    float scroll;       /* its text, in 480x272 units from the top */
    pes6_preview_control preview[PES6_PREVIEW_MAX];   /* the scheme's picture, from the host */
    int npreview;       /* 0: a generic one */
    /* The Patches page (docs/38 §6), page 2: pes6_launcher_set_patches turns it on. */
    const char *mods;           /* where the patches live */
    pes6_version *vbuf; /* the host's versions array (l->v), rebuilt when patches change */
    int vcap;
    int can_import;     /* the host has a file picker */
    /* The gamepad page, page 4. */
    int msel;           /* its focus: a PADMAP_*, or PADMAP_COUNT for Reset */
    int capture;        /* 1 + the PADMAP_* waiting for a key on the gamepad; 0 none */
    int pfirst;         /* the first version in view */
    float pdrag;        /* a finger's travel not yet a whole row */
    int drag_row;       /* the volume row a finger is dragging (ROW_VOL*), 0 none */
    int psel;           /* its focus: a version, or n for the Commentator row */
    int pconfirm;       /* a delete waiting for its second press: 1 + version, -1 the bank; 0 none */
    const char *busy;   /* "Importing 40%" while the host imports, else NULL */
    char pmsg[200];     /* the last import's outcome, or what the page has to say */
    /* Conversion page (Data > Conversion): tipo, carpetas, trabajo y progreso. */
    char io_root[700];
    int conv_type, conv_sel;
    int conv_eye_color;                   /* PES 2019/2020/2021: 0..10 iris */
    char conv_in[700], conv_out[700], conv_dt00[700];
    int conv_running, conv_done, conv_total, conv_failed;
    char conv_msg[200];
    struct pes6_conv_job *conv_job;
    int fb_for;         /* 0 entrada, 1 salida, 2 archivo dt00_x64.cpk, 3 carpeta GDB/boots */
    char fb_path[700];
    int fb_sel, fb_first;
    float fb_drag;      /* recorrido táctil/rueda acumulado para deslizar la lista de carpetas */
    /* Datos > Importar botines (page 9): carpeta GDB/boots y resultado. */
    int boots_sel;
    char boots_in[700], boots_msg[200];
    /* The Online page (docs/41), page 3: the lobby server's rooms (online.h). */
    int online;         /* the host offers it (pes6_launcher_set_online) */
    int osel;           /* its focus */
    int ofirst;         /* the first room in view */
    /* A notice over any page (the update check's answer). */
    int upd;            /* a newer release is known (pes6_launcher_set_update) */
    char upd_title[96], upd_notes[600];
    int notice;         /* 0 none, else NOTICE_* */
    int nsel;           /* its focus: the button */
    char ntitle[96], nbody[600];
    char text_live[32]; /* what the keyboard holds so far, for the name box */
    int text_want;      /* the text the page waits for (PES6_LAUNCHER_TEXT): 1 the name, 2 a room's name, 3 a password */
    char text_title[96], text_initial[32], text_room[96];
} pes6_launcher;

void pes6_launcher_init(pes6_launcher *l, const pes6_version *v, int n, int ver, pes6_settings *s, int android);
void pes6_launcher_set_pad(pes6_launcher *l, const char *name);
/* A newer release is known: the hub's button turns gold and offers it; title NULL: none. */
void pes6_launcher_set_update(pes6_launcher *l, const char *title, const char *notes);
/* Show the ISO row with this value and help line (the focus stays where it was). */
void pes6_launcher_set_iso(pes6_launcher *l, const char *value, const char *help, int ready);
/* Draw into a (480 * scale) x (272 * scale) RGBA buffer: scale it to the
 * screen's pixels (pes6_launcher_scale_for) so the menu is sharp. */
#define PES6_LAUNCHER_MAX_SCALE 4
/* The canvas, in layout units: 480x272, widened or heightened to the window's shape by
 * pes6_launcher_scale_for, which also gives the scale to draw it at. */
#define PES6_LAUNCHER_MAX_W 654
#define PES6_LAUNCHER_MAX_H 360
#define PES6_LAUNCHER_MAX_PIXELS (PES6_LAUNCHER_MAX_W * PES6_LAUNCHER_MAX_H * PES6_LAUNCHER_MAX_SCALE * PES6_LAUNCHER_MAX_SCALE)
int  pes6_launcher_scale_for(int win_w, int win_h);
void pes6_launcher_image_size(int scale, int *w, int *h);
void pes6_launcher_draw(const pes6_launcher *l, uint32_t *rgba, int scale);

/* One input step. `tap` set: a touch ended at (tx, ty), in 0..1 of the picture.
 * Returns the chosen version's index once the player picks Play, -1 while
 * still in the menu, PES6_LAUNCHER_PICK_ISO when the host should open its file
 * picker (the ISO row, or Play without a valid ISO). */
#define PES6_LAUNCHER_PICK_ISO (-2)
/* ...or PES6_LAUNCHER_EDIT_CONTROLS when the player asks to move the touch controls (the
 * Editar button of the Controls screen). */
#define PES6_LAUNCHER_EDIT_CONTROLS (-3)
/* ...or, from the Patches page, PES6_LAUNCHER_IMPORT to pick a patch to import.
 * The host runs the import (patch.h) and then calls
 * pes6_launcher_patches_done. */
#define PES6_LAUNCHER_IMPORT (-4)
/* ...or, from the Online page, PES6_LAUNCHER_TEXT when it needs a line of text from the player (the
 * name, a room's): the host asks with l->text_title, starting from l->text_initial, and answers
 * with pes6_launcher_text_done. */
#define PES6_LAUNCHER_TEXT (-6)
/* ...or PES6_LAUNCHER_QUIT when the player picks Salir in the main menu. */
#define PES6_LAUNCHER_QUIT (-7)
/* ...or PES6_LAUNCHER_CHECK_UPDATE from the hub's Actualizar (Android): look for a newer release (Updater.java). */
#define PES6_LAUNCHER_CHECK_UPDATE (-9)
/* The same from the Estable / Beta choice: which releases to look at. */
#define PES6_LAUNCHER_CHECK_STABLE (-11)
#define PES6_LAUNCHER_CHECK_BETA (-12)
/* "Download", in the notice of a newer version. */
#define PES6_LAUNCHER_DOWNLOAD (-10)
/* The key the host saw go down while the gamepad page waits for one (l->capture). */
void pes6_launcher_pad_key(pes6_launcher *l, int key);
/* The name as it is being typed (text_want 1: the host shows only the keyboard). */
void pes6_launcher_text_live(pes6_launcher *l, const char *text);
enum { NOTICE_NONE, NOTICE_OK, NOTICE_DOWNLOAD, NOTICE_WAIT, NOTICE_CHANNEL };
/* Show a notice over the menu (NOTICE_NONE closes it). `body` may hold several lines, or NULL. */
void pes6_launcher_notice(pes6_launcher *l, int kind, const char *title, const char *body);
int pes6_launcher_update(pes6_launcher *l, uint32_t buttons, int tap, float tx, float ty);
/* A finger just put down, at (tx, ty) in 0..1 of the picture. */
void pes6_launcher_press(pes6_launcher *l, float tx, float ty);
/* A finger still down and moving: only the volume sliders use it (a drag follows the bar). */
void pes6_launcher_drag(pes6_launcher *l, float tx, float ty);

/* Offer the Online page (an Online button on the first page): the lobby starts when it opens. */
void pes6_launcher_set_online(pes6_launcher *l);
/* The player's answer to PES6_LAUNCHER_TEXT; ok 0 cancelled. */
void pes6_launcher_text_done(pes6_launcher *l, int ok, const char *text);

/* Turn on the Patches page: the patches in `mods` (versions rebuilt into vbuf[cap], which must be
 * the array given to init). can_import: the host can pick files. */
void pes6_launcher_set_patches(pes6_launcher *l, const char *mods, pes6_version *vbuf, int cap,
                               int can_import);
/* Carpeta raiz de la app para el navegador de carpetas de Conversion. */
void pes6_launcher_set_root(pes6_launcher *l, const char *root);
/* An import or a pick ended: msg says how (NULL keeps the page's), the list is read again and the
 * version installed (`id`, may be NULL) becomes the chosen one. */
void pes6_launcher_patches_done(pes6_launcher *l, const char *msg, const char *id);

/* The Controls screen: scroll its text by d units of the 480x272 picture (a finger or a wheel),
 * and give it the scheme's controls (n 0: a generic picture). */
void pes6_launcher_scroll(pes6_launcher *l, float d);
void pes6_launcher_set_preview(pes6_launcher *l, const pes6_preview_control *c, int n);

/* The touch controls' editor (Android, docs/19 §7): the host draws the controls over this
 * backdrop, which has a title, a line of help and four buttons along the top. `focus` is the
 * button lit by a pad (-1 none); editor_hit gives the button at a tap (0..1 of the picture). */
enum { PES6_EDITOR_SMALLER, PES6_EDITOR_BIGGER, PES6_EDITOR_RESET, PES6_EDITOR_DONE, PES6_EDITOR_BUTTONS };
void pes6_launcher_draw_editor(uint32_t *rgba, int scale, const char *help, int focus);
int  pes6_launcher_editor_hit(float tx, float ty);

/* A point of a win_w x win_h window -> (tx, ty) on the picture, which the hosts
 * letterbox to 480:272 (ge_gl.c). Outside the picture gives values beyond 0..1. */
void pes6_launcher_window_point(float x, float y, int win_w, int win_h, float *tx, float *ty);

#endif
