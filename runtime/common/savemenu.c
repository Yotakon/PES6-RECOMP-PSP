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

/* the panel, in units from its top left */
#define PW 320.0f
#define PH 222.0f
#define ROW_Y 30.0f
#define ROW_H 19.0f
#define VIS 8
#define BT_Y 192.0f
#define BT_H 22.0f
#define BT_W 96.0f
static const float BT_X[3] = { 8.0f, 112.0f, 216.0f };   /* accept, delete, back */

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

/* The lettering has A-Z, 0-9 and + only: the rest of a title becomes spaces. */
static void plain(const char *in, char *out, size_t cap) {
    size_t o = 0;
    for (; *in && o + 1 < cap; in++) {
        const unsigned char c = (unsigned char)*in;
        const int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+';
        if (ok || (o && out[o - 1] != ' ')) out[o++] = ok ? (char)c : ' ';
    }
    out[o] = 0;
}

static void centred(const ml_dev_ui *ui, float cx, float y, float cap, const char *s, float grey) {
    ui->text(cx - ui->text_width(s, cap) * 0.5f, y, cap, s, grey, grey, grey, 1.0f);
}

void pes6_savemenu_draw(const pes6_savemenu *m, const ml_dev_ui *ui) {
    static const char *const MONTH_ES[12] = { "ENE", "FEB", "MAR", "ABR", "MAY", "JUN", "JUL", "AGO", "SEP", "OCT", "NOV", "DIC" };
    static const char *const MONTH_EN[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    const float W = (float)ui->w, H = (float)ui->h, u = H / 272.0f;
    const float x = (W - PW * u) * 0.5f, y = (H - PH * u) * 0.5f;
    ui->rect(0, 0, W, H, 0, 0, 0, 0.55f);                /* the game behind, held and dimmed */
    ui->rect(x - u, y - u, (PW + 2) * u, (PH + 2) * u, 0.45f, 0.48f, 0.55f, 1.0f);
    ui->rect(x, y, PW * u, PH * u, 0.09f, 0.10f, 0.13f, 1.0f);
    centred(ui, W * 0.5f, y + 10 * u, 9.0f * u,
            m->kind == SM_LOAD ? L("LOAD GAME", "CARGAR PARTIDA") :
            m->kind == SM_SAVE ? L("SAVE GAME", "GUARDAR PARTIDA") : L("DELETE SAVE", "BORRAR PARTIDA"), 1.0f);

    if (!m->rows) centred(ui, W * 0.5f, y + 96 * u, 7.0f * u, L("NO SAVED GAMES", "NO HAY PARTIDAS"), 0.75f);
    const int start = first_row(m);
    for (int line = 0; line < VIS && start + line < m->rows; line++) {
        const int i = start + line;
        const sm_slot *s = &m->slot[m->row[i]];
        const float ry = y + (ROW_Y + line * ROW_H) * u, ty = ry + 5.5f * u;
        if (i == m->sel) ui->rect(x + 6 * u, ry, (PW - 12) * u, (ROW_H - 2) * u, 0.18f, 0.36f, 0.66f, 1.0f);
        else             ui->rect(x + 6 * u, ry, (PW - 12) * u, (ROW_H - 2) * u, 0.15f, 0.16f, 0.20f, 1.0f);
        char text[64];
        snprintf(text, sizeof text, "%d", m->row[i] + 1);
        ui->text(x + 12 * u, ty, 6.4f * u, text, 1, 0.8f, 0.3f, 1.0f);
        if (!s->used) {
            ui->text(x + 28 * u, ty, 6.4f * u, L("NEW SAVE", "NUEVA PARTIDA"), 0.8f, 0.9f, 0.8f, 1.0f);
            continue;
        }
        char title[24];
        plain(s->title, title, sizeof title);
        ui->text(x + 28 * u, ty, 6.4f * u, title[0] ? title : L("SAVED GAME", "PARTIDA"), 1, 1, 1, 1.0f);
        const time_t when = (time_t)s->when;
        struct tm tm;
        if (localtime_r(&when, &tm)) {
            snprintf(text, sizeof text, "%d %s  %02dH%02d", tm.tm_mday,
                     (pes6_lang == PES6_LANG_ES ? MONTH_ES : MONTH_EN)[tm.tm_mon], tm.tm_hour, tm.tm_min);
            ui->text(x + (PW - 12) * u - ui->text_width(text, 5.6f * u), ty + 0.4f * u, 5.6f * u, text,
                     0.72f, 0.75f, 0.82f, 1.0f);
        }
    }

    const char *label[3] = { NULL, NULL, NULL };
    if (m->confirm) {
        centred(ui, W * 0.5f, y + 182 * u, 6.0f * u,
                m->confirm == 1 ? L("OVERWRITE THIS SAVE", "REEMPLAZAR ESTA PARTIDA") :
                                  L("DELETE THIS SAVE", "BORRAR ESTA PARTIDA"), 1.0f);
        label[0] = "NO";
        label[2] = L("YES", "SI");
    } else {
        const int used = m->rows && m->slot[m->row[m->sel]].used;
        if (m->rows && m->kind != SM_DELETE)
            label[0] = m->kind == SM_LOAD ? L("X LOAD", "X CARGAR") : L("X SAVE", "X GUARDAR");
        if (used) label[1] = L("DELETE", "BORRAR");
        label[2] = L("O BACK", "O VOLVER");
    }
    for (int b = 0; b < 3; b++) {
        if (!label[b]) continue;
        const int lit = m->confirm && (b == 2) == (m->yes != 0);
        ui->rect(x + BT_X[b] * u, y + BT_Y * u, BT_W * u, BT_H * u,
                 lit ? 0.18f : 0.22f, lit ? 0.36f : 0.24f, lit ? 0.66f : 0.29f, 1.0f);
        centred(ui, x + (BT_X[b] + BT_W * 0.5f) * u, y + (BT_Y + 7.5f) * u, 6.6f * u, label[b], 1.0f);
    }
}
