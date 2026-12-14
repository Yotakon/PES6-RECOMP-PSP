/* PES6PORT — the post-match "experience points" screen, the native page of the saga (docs/50).
 *
 * The PSP build has no development engine, so this page is drawn here and not by the game: the
 * layout is the one of the PS2/PSP screen (the players who took the pitch on the left, with their
 * position and the match's score, and the twenty-six abilities of the selected one on the right,
 * each with its value, its experience bar and that experience in orange). It talks to the host
 * through ml_dev_ui: rectangles and the lettering (main.c's overlay on Android).
 *
 * The numbers are in the 480x272 screen's units and scaled by H/272, so the page is the same on
 * every panel.
 */
#include "ml_dev_screen.h"
#include "lang.h"

#include <stdio.h>
#include <string.h>

static const char *const ABILITY_ES[PES6_ML_STATS] = {
    "ATAQUE", "DEFENSA", "EQUILIBRIO", "RESISTENCIA", "VEL. MAXIMA", "ACELERACION", "REACCION",
    "AGILIDAD", "PREC. REGATE", "VEL. REGATE", "PREC. P. CORTO", "VEL. P. CORTO",
    "PREC. P. LARGO", "VEL. P. LARGO", "PREC. TIRO", "POTENCIA TIRO", "TEC. TIRO",
    "PREC. FALTA", "EFECTO", "CABEZAZO", "SALTO", "TRAB. EQUIPO", "TECNICA", "AGRESIVIDAD",
    "MENTALIDAD", "PORTERO" };
static const char *const ABILITY_EN[PES6_ML_STATS] = {
    "ATTACK", "DEFENCE", "BALANCE", "STAMINA", "TOP SPEED", "ACCELERATION", "RESPONSE",
    "AGILITY", "DRIBBLE ACC.", "DRIBBLE SPD.", "S. PASS ACC.", "S. PASS SPD.",
    "L. PASS ACC.", "L. PASS SPD.", "SHOT ACC.", "SHOT POWER", "SHOT TECH.",
    "FREE KICK", "CURLING", "HEADER", "JUMP", "TEAMWORK", "TECHNIQUE", "AGGRESSION",
    "MENTALITY", "KEEPER" };

/* The badge the game puts before the name (registered position, docs/21 §2b-bis). */
static const char *pos_badge(int pos) {
    switch (pos) {
    case 0:  return "PT";
    case 2:  return "LIB";
    case 3:  return "DC";
    case 4:  return "LAT";
    case 5:  return "VOL";
    case 6:  return "CAR";
    case 7:  return "MC";
    case 8:  return "MI";
    case 9:  return "MP";
    case 10: return "EX";
    case 11: return "SD";
    case 12: return "DL";
    default: return "--";
    }
}

static void pos_colour(int pos, float *r, float *g, float *b) {
    if (pos == 0)          { *r = 0.85f; *g = 0.68f; *b = 0.10f; }   /* keeper: yellow */
    else if (pos <= 6)     { *r = 0.16f; *g = 0.38f; *b = 0.72f; }   /* defence: blue */
    else if (pos <= 9)     { *r = 0.10f; *g = 0.55f; *b = 0.32f; }   /* midfield: green */
    else                   { *r = 0.75f; *g = 0.16f; *b = 0.14f; }   /* attack: red */
}

/* The value's colour by its own range, as the game: 75 green, 80 yellow, 90 orange, 95 red. */
static void value_colour(int v, float *c) {
    if (v >= 95)      { c[0] = 0.85f; c[1] = 0.15f; c[2] = 0.12f; }
    else if (v >= 90) { c[0] = 0.95f; c[1] = 0.52f; c[2] = 0.10f; }
    else if (v >= 80) { c[0] = 0.88f; c[1] = 0.74f; c[2] = 0.10f; }
    else if (v >= 75) { c[0] = 0.10f; c[1] = 0.52f; c[2] = 0.22f; }
    else              { c[0] = 0.16f; c[1] = 0.16f; c[2] = 0.16f; }
}

void ml_dev_screen_draw(const ml_dev_ui *ui, const pes6_ml_dev_row *rows, int n, int sel) {
    if (!ui || !ui->rect || !ui->text || !rows || n <= 0) return;
    if (sel < 0) sel = 0;
    if (sel > n - 1) sel = n - 1;

    const float W = (float)ui->w, H = (float)ui->h, u = H / 272.0f;
    const float capT = 8.6f * u, capR = 6.6f * u, capA = 5.1f * u, capH = 5.5f * u;
    const float ink[3] = { 0.13f, 0.11f, 0.09f }, orange[3] = { 0.93f, 0.52f, 0.10f };
    const char *const *names = pes6_lang == PES6_LANG_ES ? ABILITY_ES : ABILITY_EN;

    /* The paper, its title and the OK pill. */
    ui->rect(0, 0, W, H, 0.86f, 0.85f, 0.78f, 1.0f);
    ui->rect(0, 0, W, H * 0.40f, 0.92f, 0.91f, 0.85f, 1.0f);
    const char *title = L("EXPERIENCE POINTS", "PUNTOS DE EXPERIENCIA");
    ui->text(9 * u + 0.9f * u, 6 * u + 0.9f * u, capT, title, 1, 1, 1, 0.9f);
    ui->text(9 * u, 6 * u, capT, title, ink[0], ink[1], ink[2], 1.0f);
    {
        const float pw = 66 * u, ph = 11.5f * u, px = W * 0.5f - pw * 0.5f, py = 4 * u;
        ui->rect(px, py, pw, ph, 0.98f, 0.98f, 0.96f, 1.0f);
        ui->rect(px, py, pw, 1.4f * u, 0.50f, 0.52f, 0.55f, 1.0f);
        ui->text(px + (pw - ui->text_width("OK", capR)) * 0.5f, py + (ph - capR) * 0.5f, capR, "OK",
                 ink[0], ink[1], ink[2], 1.0f);
    }

    /* The two panels and their header strips. */
    const float lp_x = 7 * u, lp_y = 19 * u, lp_w = W * 0.452f, lp_h = H - 32 * u;
    const float rp_x = lp_x + lp_w + 6 * u, rp_y = lp_y, rp_w = W - rp_x - 7 * u, rp_h = lp_h;
    ui->rect(lp_x, lp_y, lp_w, lp_h, 0.97f, 0.97f, 0.95f, 1.0f);
    ui->rect(rp_x, rp_y, rp_w, rp_h, 0.97f, 0.97f, 0.95f, 1.0f);
    ui->rect(lp_x, lp_y, lp_w, 9 * u, 0.42f, 0.44f, 0.47f, 1.0f);
    ui->rect(rp_x, rp_y, rp_w, 9 * u, 0.42f, 0.44f, 0.47f, 1.0f);
    ui->text(lp_x + 15 * u, lp_y + 1.7f * u, capH, L("PLAYER", "JUGADOR"), 1, 1, 1, 1);
    ui->text(lp_x + lp_w * 0.82f, lp_y + 1.7f * u, capH, L("RATING", "NOTA"), 1, 1, 1, 1);
    ui->text(rp_x + 1.6f * u, rp_y + 1.7f * u, capH, L("ABILITY", "CUALIDAD"), 1, 1, 1, 1);
    ui->text(rp_x + rp_w * 0.87f, rp_y + 1.7f * u, capH, "EXP", 1, 1, 1, 1);

    /* The players who took the pitch, fourteen at a time with a scroll bar. */
    const int vis = 14;
    const float row0 = lp_y + 10 * u, rowh = (lp_h - 10 * u) / (float)vis;
    int start = sel - vis / 2;
    if (start > n - vis) start = n - vis;
    if (start < 0) start = 0;
    for (int line = 0; line < vis && start + line < n; line++) {
        const int i = start + line;
        const pes6_ml_dev_row *r = &rows[i];
        const float y = row0 + (float)line * rowh;
        if (i == sel)     ui->rect(lp_x + 1 * u, y, lp_w - 2 * u, rowh - 0.5f * u, 0.62f, 0.76f, 0.93f, 1.0f);
        else if (line & 1) ui->rect(lp_x + 1 * u, y, lp_w - 2 * u, rowh - 0.5f * u, 0.93f, 0.94f, 0.92f, 1.0f);

        float br, bg, bb;
        pos_colour(r->pos, &br, &bg, &bb);
        ui->rect(lp_x + 2 * u, y + (rowh - 8 * u) * 0.5f, 12 * u, 8 * u, br, bg, bb, 1.0f);
        const char *badge = pos_badge(r->pos);
        const float bcap = 5.3f * u;
        ui->text(lp_x + 2 * u + (12 * u - ui->text_width(badge, bcap)) * 0.5f, y + (rowh - bcap) * 0.5f,
                 bcap, badge, 1, 1, 1, 1);

        char name[32], num[16];
        snprintf(name, sizeof name, "%.16s", r->name);
        ui->text(lp_x + 16 * u, y + (rowh - capR) * 0.5f, capR, name, ink[0], ink[1], ink[2], 1.0f);
        snprintf(num, sizeof num, "%u.%u", (unsigned)(r->rating / 10), (unsigned)(r->rating % 10));
        const float *rc = r->rating >= 75 ? (const float[3]){ 0.10f, 0.50f, 0.20f } : ink;
        ui->text(lp_x + lp_w * 0.86f, y + (rowh - capR) * 0.5f, capR, num, rc[0], rc[1], rc[2], 1.0f);
    }
    if (n > vis) {
        const float track = lp_h - 10 * u;
        const float sh = track * (float)vis / (float)n;
        const float sy = row0 + (track - sh) * (float)start / (float)(n - vis);
        ui->rect(lp_x + lp_w - 2.4f * u, sy, 1.4f * u, sh, 0.25f, 0.27f, 0.30f, 1.0f);
    }

    /* The selected player's abilities: value, its bar and the experience in orange. */
    const pes6_ml_dev_row *s = &rows[sel];
    const float a0 = rp_y + 10 * u, arh = (rp_h - 10 * u) / (float)PES6_ML_STATS;
    for (int i = 0; i < PES6_ML_STATS; i++) {
        const float y = a0 + (float)i * arh;
        if (i & 1) ui->rect(rp_x + 0.6f * u, y, rp_w - 1.2f * u, arh - 0.3f * u, 0.93f, 0.94f, 0.92f, 1.0f);
        ui->text(rp_x + 1.6f * u, y + (arh - capA) * 0.5f, capA, names[i], ink[0], ink[1], ink[2], 1.0f);

        const float bx = rp_x + rp_w * 0.50f, bw = rp_w * 0.26f, bh = 3.6f * u, by = y + (arh - bh) * 0.5f;
        ui->rect(bx, by, bw, bh, 0.24f, 0.26f, 0.29f, 1.0f);
        const float frac = (float)s->exp[i] / 100.0f;
        if (frac > 0.0f) {
            ui->rect(bx, by, bw * frac, bh, 0.30f, 0.58f, 0.93f, 1.0f);
            ui->rect(bx, by, bw * frac, bh * 0.42f, 0.62f, 0.82f, 1.0f, 1.0f);   /* the gloss */
        }
        char num[16];
        float vc[3];
        value_colour(s->stats[i], vc);
        snprintf(num, sizeof num, "%u", (unsigned)s->stats[i]);
        ui->text(bx + bw + 1.2f * u, y + (arh - capA) * 0.5f, capA, num, vc[0], vc[1], vc[2], 1.0f);
        snprintf(num, sizeof num, "%u", (unsigned)s->exp[i]);
        ui->text(rp_x + rp_w * 0.885f, y + (arh - capA) * 0.5f, capA, num, orange[0], orange[1], orange[2], 1.0f);
    }

    const char *foot = L("UP / DOWN: PLAYER      X / START: OK", "ARRIBA / ABAJO: JUGADOR      X / START: OK");
    ui->text(7 * u, H - 9.5f * u, 5.6f * u, foot, 0.22f, 0.20f, 0.17f, 1.0f);
}

int ml_dev_screen_tap(float x, float y, int w, int h, int n, int sel) {
    const float u = (float)h / 272.0f, lp_w = (float)w * 0.452f;
    if (y < 19 * u) return x > (float)w * 0.5f - 50 * u && x < (float)w * 0.5f + 50 * u ? -1 : -2;
    const float row0 = 29 * u, rowh = ((float)h - 32 * u - 10 * u) / 14.0f;       /* as drawn */
    if (x > 7 * u + lp_w || y < row0) return -2;
    int start = sel - 7;
    if (start > n - 14) start = n - 14;
    if (start < 0) start = 0;
    const int i = start + (int)((y - row0) / rowh);
    return i >= 0 && i < n ? i : -2;
}
