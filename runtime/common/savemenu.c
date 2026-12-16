/* PES6PORT — the port's own save list (savemenu.h). Sizes are in 480x272 units, scaled by H/272. */
#include "savemenu.h"
#include "lang.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define BTN_UP     0x0010u
#define BTN_RIGHT  0x0020u
#define BTN_DOWN   0x0040u
#define BTN_LEFT   0x0080u
#define BTN_CIRCLE 0x2000u
#define BTN_CROSS  0x4000u
#define BTN_SQUARE 0x8000u

/* the panel, in units from its top left; same gold/black look as the pre-game menu */
#define PW 360.0f
#define PH 226.0f
#define ROW_Y 28.0f
#define ROW_H 18.5f
#define VIS 8
#define BT_Y 196.0f
#define BT_H 22.0f
#define BT_W 104.0f
static const float BT_X[3] = { 10.0f, 128.0f, 246.0f };   /* accept, delete, back */

static void path_of(const pes6_savemenu *m, const sm_slot *s, const char *file, char *out, size_t cap) {
    snprintf(out, cap, "%s%s/%s", m->prefix, s->name, file);
}

static void scan(pes6_savemenu *m) {
    char path[800];
    struct stat st;
    for (int i = 0; i < m->n; i++) {
        sm_slot *s = &m->slot[i];
        path_of(m, s, m->file, path, sizeof path);
        s->used = stat(path, &st) == 0;
        s->when = s->used ? (long long)st.st_mtime : 0;
        s->title[0] = 0;
        if (!s->used) continue;
        path_of(m, s, "PARAM.BIN", path, sizeof path);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        if (fseek(f, 0x80, SEEK_SET) == 0) {             /* savedataTitle[0x80] */
            const size_t got = fread(s->title, 1, sizeof s->title - 1, f);
            s->title[got] = 0;
        }
        fclose(f);
    }
    /* Load and delete list what there is; save lists that and the first free slot. */
    int free_listed = 0;
    m->rows = 0;
    for (int i = 0; i < m->n; i++) {
        if (m->slot[i].used) m->row[m->rows++] = i;
        else if (m->kind == SM_SAVE && !free_listed) { m->row[m->rows++] = i; free_listed = 1; }
    }
    if (m->sel >= m->rows) m->sel = m->rows - 1;
    if (m->sel < 0) m->sel = 0;
}

void pes6_savemenu_open(pes6_savemenu *m, int kind, const char *prefix, const char *file,
                        const char (*names)[21], int n) {
    memset(m, 0, sizeof *m);
    m->kind = kind;
    snprintf(m->prefix, sizeof m->prefix, "%s", prefix);
    snprintf(m->file, sizeof m->file, "%s", file);
    if (n == 1) {                                        /* one name: our slots are NAME, NAME_2... */
        m->n = SM_HOST_SLOTS;
        snprintf(m->slot[0].name, sizeof m->slot[0].name, "%s", names[0]);
        for (int i = 1; i < m->n; i++)
            snprintf(m->slot[i].name, sizeof m->slot[i].name, "%.17s_%d", names[0], (i + 1) % 10);
    } else {
        m->n = n > SM_MAX ? SM_MAX : n;
        for (int i = 0; i < m->n; i++) snprintf(m->slot[i].name, sizeof m->slot[i].name, "%s", names[i]);
    }
    scan(m);
    /* the newest save first under the finger */
    for (int i = 1; i < m->rows; i++)
        if (m->slot[m->row[i]].when > m->slot[m->row[m->sel]].when) m->sel = i;
}

static void erase(pes6_savemenu *m, const sm_slot *s) {
    char path[800];
    path_of(m, s, m->file, path, sizeof path);
    if (remove(path) == 0) m->deleted++;
    path_of(m, s, "PARAM.BIN", path, sizeof path);
    remove(path);
    snprintf(path, sizeof path, "%s%s", m->prefix, s->name);
    rmdir(path);                                         /* only if nothing else is in it */
}

static int choose(pes6_savemenu *m) {
    snprintf(m->chosen, sizeof m->chosen, "%s", m->slot[m->row[m->sel]].name);
    return SM_CHOSEN;
}

int pes6_savemenu_input(pes6_savemenu *m, uint32_t pressed) {
    if (m->confirm) {                                    /* 1 overwrite, 2 delete */
        if (pressed & (BTN_LEFT | BTN_RIGHT)) m->yes = !m->yes;
        if (pressed & BTN_CIRCLE) m->confirm = 0;
        else if (pressed & BTN_CROSS) {
            const int what = m->confirm;
            m->confirm = 0;
            if (!m->yes) return SM_OPEN;
            if (what == 1) return choose(m);
            erase(m, &m->slot[m->row[m->sel]]);
            scan(m);
        }
        return SM_OPEN;
    }
    if (pressed & BTN_CIRCLE) return SM_CANCEL;
    if (!m->rows) return SM_OPEN;
    if (pressed & BTN_UP) m->sel = (m->sel + m->rows - 1) % m->rows;
    if (pressed & BTN_DOWN) m->sel = (m->sel + 1) % m->rows;
    const sm_slot *s = &m->slot[m->row[m->sel]];
    if ((pressed & BTN_SQUARE || (pressed & BTN_CROSS && m->kind == SM_DELETE)) && s->used) {
        m->confirm = 2;
        m->yes = 0;
    } else if (pressed & BTN_CROSS && m->kind != SM_DELETE) {
        if (m->kind == SM_SAVE && s->used) { m->confirm = 1; m->yes = 0; }
        else return choose(m);
    }
    return SM_OPEN;
}

static int first_row(const pes6_savemenu *m) {
    int start = m->sel - VIS / 2;
    if (start > m->rows - VIS) start = m->rows - VIS;
    return start < 0 ? 0 : start;
}

int pes6_savemenu_tap(pes6_savemenu *m, float x, float y, int w, int h) {
    const float u = (float)h / 272.0f;
    const float px = (x - ((float)w - PW * u) * 0.5f) / u, py = (y - ((float)h - PH * u) * 0.5f) / u;
    if (m->confirm) {                                    /* NO on the left button, YES on the right */
        if (py >= BT_Y && py < BT_Y + BT_H) {
            if (px >= BT_X[0] && px < BT_X[0] + BT_W) return pes6_savemenu_input(m, BTN_CIRCLE);
            if (px >= BT_X[2] && px < BT_X[2] + BT_W) { m->yes = 1; return pes6_savemenu_input(m, BTN_CROSS); }
        }
        return SM_OPEN;
    }
    if (px < 0 || px > PW) return SM_OPEN;
    if (py >= ROW_Y && py < ROW_Y + VIS * ROW_H) {
        const int i = first_row(m) + (int)((py - ROW_Y) / ROW_H);
        if (i < m->rows) m->sel = i;
    } else if (py >= BT_Y && py < BT_Y + BT_H) {
        for (int b = 0; b < 3; b++) {
            if (px < BT_X[b] || px >= BT_X[b] + BT_W) continue;
            if (b == 2) return SM_CANCEL;
            return pes6_savemenu_input(m, b == 1 ? BTN_SQUARE : BTN_CROSS);
        }
    }
    return SM_OPEN;
}

/* The pre-game menu's palette and lettering: Montserrat (ui_font.h) through ov_ui_text, which
 * also knows the button icons (codes 1..8: square, triangle, circle, cross, arrows). */
static const float GOLD_HI[3]  = { 0.980f, 0.902f, 0.157f };
static const float GOLD_LO[3]  = { 0.745f, 0.588f, 0.078f };
static const float GOLD_TXT[3] = { 0.941f, 0.843f, 0.196f };
static const float GOLD_INK[3] = { 0.000f, 0.000f, 0.000f };
static const float CREAM[3]    = { 0.980f, 0.941f, 0.745f };
static const float DIM[3]      = { 0.470f, 0.420f, 0.180f };

static void box(const ml_dev_ui *ui, float x, float y, float w, float h, const float *c, float a) {
    ui->rect(x, y, w, h, c[0], c[1], c[2], a);
}
static void frame(const ml_dev_ui *ui, float x, float y, float w, float h, float t, const float *c, float a) {
    box(ui, x, y, w, t, c, a);
    box(ui, x, y + h - t, w, t, c, a);
    box(ui, x, y, t, h, c, a);
    box(ui, x + w - t, y, t, h, c, a);
}

/* The main menu's selection pill (gold_bar in launcher.c): gold when focused, black with a
 * gold edge otherwise. */
static void pill(const ml_dev_ui *ui, float x, float y, float w, float h, float u, int focus) {
    if (focus) {
        box(ui, x - 2 * u, y - 2 * u, w + 4 * u, h + 4 * u, GOLD_HI, 0.28f);      /* soft glow */
        box(ui, x, y, w, h, GOLD_LO, 1.0f);
        box(ui, x, y, w, h * 0.58f, GOLD_HI, 1.0f);                               /* lit top half */
        frame(ui, x, y, w, h, 1.0f * u, (const float[]){ 1.0f, 0.961f, 0.588f }, 0.90f);
    } else {
        box(ui, x, y, w, h, (const float[]){ 0.031f, 0.031f, 0.020f }, 0.78f);
        frame(ui, x, y, w, h, 1.0f * u, GOLD_LO, 0.55f);
    }
}

static const float *a_icon(const ml_dev_ui *ui, const char *s, float x, float y, float cap, const float *c, float a) {
    ui->text(x, y, cap, s, c[0], c[1], c[2], a);
    return c;
}

static float text_w(const ml_dev_ui *ui, const char *s, float cap) { return ui->text_width(s, cap); }

static void text_cut(const ml_dev_ui *ui, float x, float y, float cap, const char *s, float maxw, const float *c, float a) {
    char out[96];
    snprintf(out, sizeof out, "%s", s ? s : "");
    for (char *q = out; *q; q++) if ((unsigned char)*q < 32) *q = ' ';
    size_t o = strlen(out);
    while (maxw > 0 && o && text_w(ui, out, cap) > maxw) {
        do out[--o] = 0; while (o && ((unsigned char)out[o] & 0xC0) == 0x80);
    }
    if (o) a_icon(ui, out, x, y, cap, c, a);
}

static void centred(const ml_dev_ui *ui, float cx, float y, float cap, const char *s, const float *c, float a) {
    if (!s || !*s) return;
    ui->text(cx - text_w(ui, s, cap) * 0.5f, y, cap, s, c[0], c[1], c[2], a);
}

static void button(const ml_dev_ui *ui, const float *X, float x0, float y0, float u, int i,
                   const char *label, int focus, int on) {
    const float x = x0 + X[i] * u, y = y0 + BT_Y * u, w = BT_W * u, h = BT_H * u;
    pill(ui, x, y, w, h, u, focus);
    const float *ink = focus ? GOLD_INK : on ? GOLD_TXT : DIM;
    const float cap = 10.0f * u;
    centred(ui, x + w * 0.5f, y + (h - cap) * 0.5f, cap, label, ink, on || focus ? 1.0f : 0.45f);
}

/* Contextual help along the bottom, at the same size and place as the pre-game menu's hints. */
static void hints(const ml_dev_ui *ui, float W, float H, float u, const char *a, const char *b) {
    const float cap = 7.0f * u, gap = 22.0f * u, right = W - 24.0f * u, top = H - 21.0f * u;
    const float wa = a ? text_w(ui, a, cap) : 0, wb = b ? text_w(ui, b, cap) : 0;
    float x = right - wa - wb - (a && b ? gap : 0);
    if (a) { a_icon(ui, a, x, top, cap, GOLD_TXT, 1.0f); x += wa + gap; }
    if (b) a_icon(ui, b, x, top, cap, GOLD_TXT, 1.0f);
}

void pes6_savemenu_draw(const pes6_savemenu *m, const ml_dev_ui *ui) {
    static const char *const MONTH_ES[12] = { "ENE", "FEB", "MAR", "ABR", "MAY", "JUN", "JUL", "AGO", "SEP", "OCT", "NOV", "DIC" };
    static const char *const MONTH_EN[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    const float W = (float)ui->w, H = (float)ui->h, u = H / 272.0f;
    const float x = (W - PW * u) * 0.5f, y = (H - PH * u) * 0.5f;
    const float title_cap = 12.0f * u, label_cap = 10.0f * u, date_cap = 7.0f * u, help_cap = 7.0f * u;

    ui->rect(0, 0, W, H, 0, 0, 0, 0.60f);                /* the game behind, held and dimmed */
    box(ui, x - u, y - u, (PW + 2) * u, (PH + 2) * u, (const float[]){ 0.42f, 0.35f, 0.07f }, 0.90f);
    box(ui, x, y, PW * u, PH * u, (const float[]){ 0.035f, 0.032f, 0.020f }, 0.98f);
    box(ui, x, y, PW * u, 1.2f * u, GOLD_LO, 0.9f);

    const char *title = m->kind == SM_LOAD ? L("LOAD GAME", "CARGAR PARTIDA") :
                        m->kind == SM_SAVE ? L("SAVE GAME", "GUARDAR PARTIDA") : L("DELETE SAVE", "BORRAR PARTIDA");
    text_cut(ui, x + 12 * u, y + 6 * u, title_cap, title, (PW - 24) * u, CREAM, 1.0f);

    if (!m->rows) {
        centred(ui, x + PW * 0.5f * u, y + 108 * u, help_cap,
                L("NO SAVED GAMES", "NO HAY PARTIDAS"), GOLD_TXT, 0.9f);
    }
    const int start = first_row(m);
    for (int line = 0; line < VIS && start + line < m->rows; line++) {
        const int i = start + line;
        const sm_slot *s = &m->slot[m->row[i]];
        const float ry = y + (ROW_Y + line * ROW_H) * u;
        const int lit = i == m->sel;
        pill(ui, x + 6 * u, ry, (PW - 12) * u, (ROW_H - 1.0f) * u, u, lit);
        const float *ink = lit ? GOLD_INK : CREAM;
        const float ty = ry + (ROW_H - 1.0f - label_cap) * 0.5f - 0.2f * u;
        char text[64];
        snprintf(text, sizeof text, "%d", m->row[i] + 1);
        a_icon(ui, text, x + 12 * u, ty, label_cap, lit ? GOLD_INK : GOLD_TXT, 1.0f);
        if (!s->used) {
            text_cut(ui, x + 36 * u, ty, label_cap, L("NEW SAVE", "NUEVA PARTIDA"), (PW - 48) * u,
                     lit ? GOLD_INK : GOLD_TXT, 1.0f);
            continue;
        }
        char title_s[48];
        snprintf(title_s, sizeof title_s, "%s", s->title[0] ? s->title : L("SAVED GAME", "PARTIDA"));
        const time_t when = (time_t)s->when;
        struct tm tm;
        char date[48] = "";
        if (localtime_r(&when, &tm))
            snprintf(date, sizeof date, "%d %s %02d:%02d", tm.tm_mday,
                     (pes6_lang == PES6_LANG_ES ? MONTH_ES : MONTH_EN)[tm.tm_mon], tm.tm_hour, tm.tm_min);
        const float dw = date[0] ? text_w(ui, date, date_cap) : 0;
        text_cut(ui, x + 36 * u, ty, label_cap, title_s, (PW - 48) * u - dw - 10 * u, ink, 1.0f);
        if (date[0])
            a_icon(ui, date, x + (PW - 12) * u - dw, ry + (ROW_H - 1.0f - date_cap) * 0.5f + 0.4f * u,
                   date_cap, lit ? GOLD_INK : GOLD_TXT, lit ? 0.9f : 0.78f);
    }

    if (m->confirm) {
        const char *msg = m->confirm == 1 ? L("OVERWRITE THIS SAVE", "REEMPLAZAR ESTA PARTIDA") :
                                              L("DELETE THIS SAVE", "BORRAR ESTA PARTIDA");
        centred(ui, x + PW * 0.5f * u, y + 180 * u, help_cap, msg, CREAM, 1.0f);
        const char *no = "NO", *yes = L("YES", "SI");
        button(ui, BT_X, x, y, u, 0, no, m->yes == 0, 1);
        button(ui, BT_X, x, y, u, 2, yes, m->yes != 0, 1);
        hints(ui, W, H, u, L("\x07\x08 Change", "\x07\x08 Cambiar"), L("\x04 Confirm", "\x04 Confirmar"));
        return;
    }

    const int used = m->rows && m->slot[m->row[m->sel]].used;
    char accept[48] = "";
    if (m->rows && m->kind != SM_DELETE)
        snprintf(accept, sizeof accept, "\x04 %s",
                 m->kind == SM_LOAD ? L("LOAD", "CARGAR") : L("SAVE", "GUARDAR"));
    char del[48] = "";
    if (used) snprintf(del, sizeof del, "\x01 %s", L("DELETE", "BORRAR"));
    char back[48];
    snprintf(back, sizeof back, "\x03 %s", L("BACK", "VOLVER"));
    button(ui, BT_X, x, y, u, 0, accept, accept[0] != 0, accept[0] != 0);
    button(ui, BT_X, x, y, u, 1, del, 0, del[0] != 0);
    button(ui, BT_X, x, y, u, 2, back, 0, 1);

    centred(ui, x + PW * 0.5f * u, y + 180 * u, help_cap,
            m->kind == SM_LOAD ? L("Choose a saved game", "Elige una partida guardada") :
            m->kind == SM_SAVE ? L("Choose a slot or a new save", "Elige una ranura o una nueva partida") :
                                 L("Choose a save to delete", "Elige una partida para borrar"), GOLD_TXT, 0.85f);
    hints(ui, W, H, u, L("\x05\x06 Select", "\x05\x06 Seleccionar"), L("\x04 Confirm", "\x04 Confirmar"));
}
