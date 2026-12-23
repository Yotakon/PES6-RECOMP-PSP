/* PES6PORT — the Master League drawer's state and drawing (ml_drawer.h). Sizes are in 480x272
 * units scaled by H/272, centred on the screen. */
#include "ml_drawer.h"
#include "lang.h"
#include "ml_train_icons.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BTN_UP       0x0010u
#define BTN_RIGHT    0x0020u
#define BTN_DOWN     0x0040u
#define BTN_LEFT     0x0080u
#define BTN_L        0x0100u
#define BTN_R        0x0200u
#define BTN_CIRCLE   0x2000u
#define BTN_CROSS    0x4000u
#define BTN_TRIANGLE 0x1000u
#define BTN_SQUARE   0x8000u

#define VIS 11                   /* rows of the list on screen */
#define PW 472.0f
#define PH 266.0f
#define ROW_H 17.0f
#define LIST_Y 52.0f
#define LIST_W 268.0f
#define FOOT_Y 244.0f

/* ---- countries (the game's numbers) ---------------------------------------- */

static const char *const NATION[] = {
    "Austria", "Bélgica", "Bulgaria", "Croacia", "Chequia", "Dinamarca", "Inglaterra", "Finlandia",
    "Francia", "Alemania", "Grecia", "Hungría", "Irlanda", "Italia", "Letonia", "Holanda",
    "Irlanda del Norte", "Noruega", "Polonia", "Portugal", "Rumanía", "Rusia", "Escocia",
    "Serbia y Montenegro", "Eslovaquia", "Eslovenia", "España", "Suecia", "Suiza", "Turquía",
    "Ucrania", "Gales", "Angola", "Camerún", "Costa de Marfil", "Ghana", "Nigeria", "Sudáfrica",
    "Togo", "Túnez", "Costa Rica", "México", "Trinidad y Tobago", "Estados Unidos", "Argentina",
    "Brasil", "Chile", "Colombia", "Ecuador", "Paraguay", "Perú", "Uruguay", "Irán", "Japón",
    "Arabia Saudi", "Corea del Sur", "Australia", "Bosnia", "Estonia", "Israel", "Honduras",
    "Jamaica", "Panamá", "Bolivia", "Venezuela", "China", "Uzbekistán", "Albania", "Chipre",
    "Islandia", "Macedonia", "Armenia", "Bielorrusia", "Georgia", "Liechtenstein", "Lituania",
    "Argelia", "Benín", "Burkina Faso", "Cabo Verde", "Congo", "RD Congo", "Egipto",
    "Guinea Ecuatorial", "Gabón", "Gambia", "Guinea", "Guinea Bissau", "Kenia", "Liberia", "Libia",
    "Mali", "Marruecos", "Mozambique", "Senegal", "Sierra Leona", "Zambia", "Zimbabue", "Canadá",
    "Granada", "Guadalupe", "Martinica", "Antillas", "Omán", "Nueva Zelanda" };
#define NATIONS ((int)(sizeof NATION / sizeof NATION[0]))

enum { RG_EUA, RG_EUB, RG_AFRICA, RG_AMERICA, RG_ASIA, RG_OCEANIA, RG_COUNT };
static const char *const REGION[RG_COUNT] = { "Europa A", "Europa B", "África", "América", "Asia", "Oceanía" };

static int region_of(int n) {
    if (n < 16) return RG_EUA;                       /* Austria .. Netherlands */
    if (n < 32) return RG_EUB;                       /* Northern Ireland .. Wales */
    if (n < 40) return RG_AFRICA;
    if (n < 52) return RG_AMERICA;
    if (n < 56) return RG_ASIA;
    if (n == 56 || n == 104) return RG_OCEANIA;
    if ((n >= 60 && n <= 64) || (n >= 98 && n <= 102)) return RG_AMERICA;
    if (n == 65 || n == 66 || n == 103) return RG_ASIA;
    if (n >= 76 && n <= 97) return RG_AFRICA;
    return RG_EUA;                                   /* the other European ones */
}

/* ---- state ----------------------------------------------------------------- */

static struct {
    int open, tab, sel;
    int filter[MD_FILTERS];
    int focus;                   /* the filter left/right chose */
    int picking, pick_sel, pick_n;
    int pick[320];               /* the picker's values */
    int detail;                  /* results: the abilities page */
    int train_opt, train_adjust; /* training tab: option 0..2, category selector */
    md_data d;
    int row[MD_MAX], rows;
} M;

static const md_player *player_at(int i) { return &M.d.players[M.row[i]]; }

/* ---- off-season training (ml_dev.h, docs/50) ------------------------------ */
static const char *const TRAIN_CAT_ES[PES6_ML_TRAIN_CATS] = {
    "Descanso", "Disparo", "Regate", "Pase", "Defensa", "Tiro libre",
    "Cabezazo", "Estabilidad", "Velocidad", "Resistencia", "Portero", "Trabajo en equipo" };
static const char *const TRAIN_CAT_EN[PES6_ML_TRAIN_CATS] = {
    "Rest", "Shooting", "Dribbling", "Passing", "Defence", "Free Kick",
    "Heading", "Balance", "Speed", "Stamina", "Goalkeeper", "Teamwork" };

static const char *train_cat_name(int c) {
    if (c < 0 || c >= PES6_ML_TRAIN_CATS) c = 0;
    return pes6_lang == PES6_LANG_ES ? TRAIN_CAT_ES[c] : TRAIN_CAT_EN[c];
}
static int train_ok(void) { return M.d.train_available && M.d.train_available(); }
static int tab_count(void) { return train_ok() ? MD_TABS : MD_TAB_TRAIN; }
static int train_used(void) { return M.d.train_used && M.d.train_used(); }
static void train_refresh(void) { if (M.d.train_refresh) M.d.train_refresh(); }
static int train_do(int action) {
    if (!train_ok() || train_used() || !M.d.train_apply) return 0;
    const int ok = M.d.train_apply(action);
    if (ok) train_refresh();
    return ok;
}
static void train_cycle_cat(int delta) {
    if (!M.rows || !train_ok() || train_used() || !M.d.train_set_cat) return;
    const md_player *p = player_at(M.sel);
    const int cat = ((int)p->cat + delta + PES6_ML_TRAIN_CATS) % PES6_ML_TRAIN_CATS;
    if (M.d.train_set_cat(p->id, cat)) train_refresh();
}

static int value_of(const md_player *p, int f) {
    if (f == MD_F_REGION) return region_of(p->nat);
    if (f == MD_F_NATION) return p->nat;
    if (f == MD_F_LEAGUE) return p->league;
    return p->team;
}

/* Passes every filter but `skip`. */
static int passes(const md_player *p, int skip) {
    if (p->mine) return 0;
    for (int f = 0; f < MD_FILTERS; f++)
        if (f != skip && M.filter[f] != MD_ALL && value_of(p, f) != M.filter[f]) return 0;
    return 1;
}

static const char *value_name(int f, int v) {
    if (v == MD_ALL) return L("All", "Todos");
    if (f == MD_F_REGION) return v >= 0 && v < RG_COUNT ? REGION[v] : "?";
    if (f == MD_F_NATION) return v >= 0 && v < NATIONS ? NATION[v] : "Otros";
    if (f == MD_F_LEAGUE) return v == MD_NO_LEAGUE ? "Sin club" : v >= 0 && v < NATIONS ? NATION[v] : "Otros";
    if (v == (int)MD_NO_TEAM) return "Sin club";
    const char *s = M.d.team_name ? M.d.team_name(v) : NULL;
    return s ? s : "?";
}

static const md_player *g_sort;
static int by_name(const void *a, const void *b) {
    return strcmp(g_sort[*(const int *)a].name, g_sort[*(const int *)b].name);
}
static int by_match(const void *a, const void *b) {
    const md_player *x = &g_sort[*(const int *)a], *y = &g_sort[*(const int *)b];
    return x->rating != y->rating ? (int)y->rating - (int)x->rating : strcmp(x->name, y->name);
}

static void rebuild(void) {
    M.rows = 0;
    for (int i = 0; i < M.d.n && i < MD_MAX; i++) {
        const md_player *p = &M.d.players[i];
        if (M.tab == MD_TAB_RESULTS ? p->mine && p->played :
            (M.tab == MD_TAB_CURVE || M.tab == MD_TAB_TRAIN) ? p->mine : passes(p, -1))
            M.row[M.rows++] = i;
    }
    g_sort = M.d.players;
    qsort(M.row, (size_t)M.rows, sizeof M.row[0], M.tab == MD_TAB_RESULTS ? by_match : by_name);
    if (M.sel >= M.rows) M.sel = M.rows - 1;
    if (M.sel < 0) M.sel = 0;
}

static void set_tab(int tab) {
    const int n = tab_count();
    M.tab = (tab % n + n) % n;
    M.sel = 0;
    M.picking = M.detail = M.train_adjust = 0;
    rebuild();
}

void pes6_md_open(const md_data *d) {
    memset(&M, 0, sizeof M);
    M.d = *d;
    for (int f = 0; f < MD_FILTERS; f++) M.filter[f] = MD_ALL;
    M.train_opt = 0;
    M.open = 1;
    set_tab(MD_TAB_RESULTS);
}

void pes6_md_show(int tab) {
    if (!M.open) return;
    if (tab == MD_TAB_TRAIN && !train_ok()) tab = MD_TAB_RESULTS;
    set_tab(tab);
}
void pes6_md_close(void) { M.open = 0; }
int  pes6_md_is_open(void) { return M.open; }
int  pes6_md_rows(void) { return M.rows; }
int  pes6_md_row(int i) { return M.row[i]; }

void pes6_md_set_filter(int f, int v) {
    M.filter[f] = v;
    /* a narrower filter that no longer matches anyone is dropped */
    for (int other = 0; other < MD_FILTERS; other++) {
        if (other == f || M.filter[other] == MD_ALL) continue;
        int any = 0;
        for (int i = 0; i < M.d.n && !any; i++) any = passes(&M.d.players[i], -1);
        if (!any) M.filter[other] = MD_ALL;
    }
    M.sel = 0;
    rebuild();
}

static int pick_filter;
static int by_value_name(const void *a, const void *b) {
    return strcmp(value_name(pick_filter, *(const int *)a), value_name(pick_filter, *(const int *)b));
}

/* The values of a filter that someone has under the other filters. */
static void open_picker(int f) {
    M.focus = f;
    M.pick_n = 1;
    M.pick[0] = MD_ALL;
    for (int i = 0; i < M.d.n; i++) {
        const md_player *p = &M.d.players[i];
        if (!passes(p, f)) continue;
        const int v = value_of(p, f);
        int k = 1;
        while (k < M.pick_n && M.pick[k] != v) k++;
        if (k == M.pick_n && M.pick_n < (int)(sizeof M.pick / sizeof M.pick[0])) M.pick[M.pick_n++] = v;
    }
    pick_filter = f;
    qsort(M.pick + 1, (size_t)(M.pick_n - 1), sizeof M.pick[0], by_value_name);
    M.pick_sel = 0;
    for (int k = 0; k < M.pick_n; k++) if (M.pick[k] == M.filter[f]) M.pick_sel = k;
    M.picking = 1;
}

static int step(int sel, int n, int by) {
    if (n <= 0) return 0;
    if (by == 1 || by == -1) return (sel + by + n) % n;
    sel += by;
    return sel < 0 ? 0 : sel >= n ? n - 1 : sel;
}

/* The chart shows the whole curve (potential), or what really happened to him week by week. Kept while the
 * game runs, not reset on closing the drawer. */
static int g_to_now;

void pes6_md_input(uint32_t b) {
    if (!M.open) return;
    if (M.tab == MD_TAB_TRAIN && !train_ok()) set_tab(MD_TAB_RESULTS);
    if (M.detail) {
        if (b & BTN_UP) M.sel = step(M.sel, M.rows, -1);
        if (b & BTN_DOWN) M.sel = step(M.sel, M.rows, 1);
        if (b & (BTN_CIRCLE | BTN_CROSS)) M.detail = 0;
        return;
    }
    if (M.picking) {
        if (b & BTN_UP) M.pick_sel = step(M.pick_sel, M.pick_n, -1);
        if (b & BTN_DOWN) M.pick_sel = step(M.pick_sel, M.pick_n, 1);
        if (b & BTN_LEFT) M.pick_sel = step(M.pick_sel, M.pick_n, -VIS);
        if (b & BTN_RIGHT) M.pick_sel = step(M.pick_sel, M.pick_n, VIS);
        if (b & BTN_CIRCLE) M.picking = 0;
        else if (b & BTN_CROSS) { M.picking = 0; pes6_md_set_filter(M.focus, M.pick[M.pick_sel]); }
        return;
    }
    if (M.tab == MD_TAB_TRAIN) {
        if (M.train_adjust) {
            if (b & BTN_CIRCLE) { M.train_adjust = 0; return; }
            if (b & BTN_UP) M.sel = step(M.sel, M.rows, -1);
            if (b & BTN_DOWN) M.sel = step(M.sel, M.rows, 1);
            if (b & BTN_LEFT) train_cycle_cat(-1);
            if (b & BTN_RIGHT) train_cycle_cat(1);
            if ((b & BTN_CROSS) && train_do(PES6_ML_TRAIN_ACT_ADJUST)) M.train_adjust = 0;
            return;
        }
        if (b & BTN_CIRCLE) { M.open = 0; return; }
        if (b & BTN_L) { set_tab(M.tab - 1); return; }
        if (b & BTN_R) { set_tab(M.tab + 1); return; }
        if (b & BTN_LEFT) M.train_opt = (M.train_opt + 2) % 3;
        if (b & BTN_RIGHT) M.train_opt = (M.train_opt + 1) % 3;
        if (b & BTN_UP) M.sel = step(M.sel, M.rows, -1);
        if (b & BTN_DOWN) M.sel = step(M.sel, M.rows, 1);
        if (b & BTN_CROSS) {
            if (!train_used()) {
                if (M.train_opt == 1) { if (M.rows) M.train_adjust = 1; }
                else train_do(M.train_opt == 0 ? PES6_ML_TRAIN_ACT_AUTO : PES6_ML_TRAIN_ACT_FULL_REST);
            }
        }
        return;
    }
    if (b & BTN_CIRCLE) { M.open = 0; return; }
    if (b & BTN_TRIANGLE) g_to_now = !g_to_now;
    if (b & BTN_L) set_tab(M.tab - 1);
    if (b & BTN_R) set_tab(M.tab + 1);
    if (b & BTN_UP) M.sel = step(M.sel, M.rows, -1);
    if (b & BTN_DOWN) M.sel = step(M.sel, M.rows, 1);
    if (M.tab == MD_TAB_MARKET) {
        if (b & BTN_LEFT) M.focus = (M.focus + MD_FILTERS - 1) % MD_FILTERS;
        if (b & BTN_RIGHT) M.focus = (M.focus + 1) % MD_FILTERS;
        if (b & BTN_SQUARE) open_picker(M.focus);
        if (b & BTN_CROSS) M.sel = step(M.sel, M.rows, VIS);
    } else {
        if (b & BTN_LEFT) M.sel = step(M.sel, M.rows, -VIS);
        if (b & BTN_RIGHT) M.sel = step(M.sel, M.rows, VIS);
        if ((b & BTN_CROSS) && M.tab == MD_TAB_RESULTS && M.rows) M.detail = 1;
    }
}

static int first_row(int sel, int n) {
    int start = sel - VIS / 2;
    if (start > n - VIS) start = n - VIS;
    return start < 0 ? 0 : start;
}

/* footer: page up, page down, back */
static const float FT_X[3] = { 6.0f, 90.0f, 386.0f };
#define FT_W 80.0f

void pes6_md_tap(float x, float y, int w, int h) {
    if (!M.open) return;
    const float u = (float)h / 272.0f;
    const float px = (x - ((float)w - PW * u) * 0.5f) / u, py = (y - ((float)h - PH * u) * 0.5f) / u;
    if (M.detail) { M.detail = 0; return; }
    if (py >= FOOT_Y) {
        if (px >= FT_X[2]) pes6_md_input(BTN_CIRCLE);
        else {
            int *sel = M.picking ? &M.pick_sel : &M.sel;
            const int n = M.picking ? M.pick_n : M.rows;
            if (px >= FT_X[0] && px < FT_X[0] + FT_W) *sel = step(*sel, n, -VIS);
            else if (px >= FT_X[1] && px < FT_X[1] + FT_W) *sel = step(*sel, n, VIS);
        }
        return;
    }
    if (M.picking) {
        if (py >= LIST_Y) {
            const int i = first_row(M.pick_sel, M.pick_n) + (int)((py - LIST_Y) / ROW_H);
            if (i < M.pick_n) { M.picking = 0; pes6_md_set_filter(M.focus, M.pick[i]); }
        }
        return;
    }
    if (py < 22.0f) {
        const int nt = tab_count();
        if (px >= 0 && px < PW) set_tab((int)(px / (PW / nt)));
        return;
    }
    if (M.tab == MD_TAB_TRAIN) {
        const int used = train_used();
        const float optw = (PW - 12.0f - 6.0f) / 3.0f;
        if (M.train_adjust) {
            if (py >= 70.0f && py < 70.0f + 6.0f * 23.0f && px >= 276.0f && px < 466.0f && !used) {
                const int col = px >= 370.0f ? 1 : 0;
                const int row = (int)((py - 70.0f) / 23.0f);
                const int c = row * 2 + col;
                if (c >= 0 && c < PES6_ML_TRAIN_CATS && M.rows && M.d.train_set_cat) {
                    if (M.d.train_set_cat(player_at(M.sel)->id, c)) train_refresh();
                }
                return;
            }
            if (px >= 278.0f && px < 464.0f && py >= 212.0f && py < 230.0f) {
                if (!used && train_do(PES6_ML_TRAIN_ACT_ADJUST)) M.train_adjust = 0;
                return;
            }
            if (py >= LIST_Y && px < LIST_W && M.rows) {
                const int i = first_row(M.sel, M.rows) + (int)((py - LIST_Y) / ROW_H);
                if (i < M.rows) M.sel = i;
            }
            return;
        }
        if (py >= 24.0f && py < 46.0f && px >= 6.0f && px < PW - 6.0f) {
            int opt = (int)((px - 6.0f) / (optw + 3.0f));
            if (opt < 0) opt = 0;
            if (opt > 2) opt = 2;
            M.train_opt = opt;
            if (!used) {
                if (opt == 1) { if (M.rows) M.train_adjust = 1; }
                else train_do(opt == 0 ? PES6_ML_TRAIN_ACT_AUTO : PES6_ML_TRAIN_ACT_FULL_REST);
            }
            return;
        }
        if (py >= LIST_Y && px < LIST_W && M.rows) {
            const int i = first_row(M.sel, M.rows) + (int)((py - LIST_Y) / ROW_H);
            if (i < M.rows) M.sel = i;
        }
        return;
    } else if (py < LIST_Y && M.tab == MD_TAB_MARKET) {
        const int f = (int)(px / (PW / MD_FILTERS));
        if (f >= 0 && f < MD_FILTERS) open_picker(f);
    } else if (px >= 276 && py >= 92 && py < 232 && M.rows) {            /* the chart and its label */
        g_to_now = !g_to_now;
    } else if (py >= LIST_Y && px < LIST_W) {
        const int i = first_row(M.sel, M.rows) + (int)((py - LIST_Y) / ROW_H);
        if (i >= M.rows) return;
        if (i == M.sel && M.tab == MD_TAB_RESULTS) M.detail = 1;
        M.sel = i;
    }
}

/* ---- drawing: black with the pre-game menu's gold --------------------------- */

typedef struct { float r, g, b; } rgb;
static const rgb BLACK = { 0.00f, 0.00f, 0.00f }, ROW = { 0.075f, 0.068f, 0.047f }, OFF = { 0.157f, 0.149f, 0.110f },
                 GOLD = { 0.980f, 0.902f, 0.157f }, GOLD_TXT = { 0.941f, 0.843f, 0.196f },
                 GOLD_LO = { 0.745f, 0.588f, 0.078f }, GOLD_DIM = { 0.330f, 0.270f, 0.070f },
                 CREAM = { 0.930f, 0.910f, 0.840f }, GREY = { 0.620f, 0.600f, 0.530f };

typedef struct { const ml_dev_ui *ui; float x, y, u; } canvas;

static void box(const canvas *c, float x, float y, float w, float h, rgb k) {
    c->ui->rect(c->x + x * c->u, c->y + y * c->u, w * c->u, h * c->u, k.r, k.g, k.b, 1.0f);
}

/* Text cut to `max` units (0: whole), never in the middle of a UTF-8 character. */
static void say(const canvas *c, float x, float y, float cap, const char *s, float max, rgb k) {
    char out[64];
    snprintf(out, sizeof out, "%s", s);
    size_t o = strlen(out);
    while (max > 0 && o && c->ui->text_width(out, cap * c->u) > max * c->u) {
        do out[--o] = 0; while (o && ((unsigned char)out[o] & 0xC0) == 0x80);
    }
    c->ui->text(c->x + x * c->u, c->y + y * c->u, cap * c->u, out, k.r, k.g, k.b, 1.0f);
}

static void frame(const canvas *c, float x, float y, float w, float h, rgb k) {
    box(c, x, y, w, 1, k); box(c, x, y + h - 1, w, 1, k);
    box(c, x, y, 1, h, k); box(c, x + w - 1, y, 1, h, k);
}

/* One of our 16x16 gold icons, drawn with horizontal runs of rectangles. */
static void train_icon(const canvas *c, int cat, float x, float y, float size, rgb k) {
    if (cat < 0 || cat >= ML_TRAIN_ICON_COUNT) return;
    const float px = size / (float)ML_TRAIN_ICON_SIZE;
    for (int r = 0; r < ML_TRAIN_ICON_SIZE; r++) {
        const char *row = ML_TRAIN_ICON[cat][r];
        int x0 = -1;
        for (int i = 0; i <= ML_TRAIN_ICON_SIZE; i++) {
            const int on = i < ML_TRAIN_ICON_SIZE && row[i] == '#';
            if (on && x0 < 0) x0 = i;
            else if (!on && x0 >= 0) {
                c->ui->rect(c->x + (x + x0 * px) * c->u, c->y + (y + r * px) * c->u,
                            (i - x0) * px * c->u + 0.35f, px * c->u + 0.35f, k.r, k.g, k.b, 1.0f);
                x0 = -1;
            }
        }
    }
}

/* As the menu's buttons: gold with black ink when chosen, else gold on black with a gold edge. */
static void button(const canvas *c, float x, float y, float w, float h, const char *s, int lit) {
    box(c, x, y, w, h, lit ? GOLD : OFF);
    if (!lit) frame(c, x, y, w, h, GOLD_LO);
    const float cap = (unsigned char)s[0] < 9 && !s[1] ? 9.0f : 6.4f;       /* a lone button is bigger */
    const float tw = c->ui->text_width(s, cap * c->u) / c->u;
    say(c, x + (w - tw > 8 ? (w - tw) * 0.5f : 4), y + (h - cap) * 0.5f, cap, s, w - 8, lit ? BLACK : GOLD_TXT);
}

/* L, R and SELECT, which the menu has no picture of: a gold key with black letters. */
static float key(const canvas *c, float x, float y, const char *s) {
    const float w = c->ui->text_width(s, 5.0f * c->u) / c->u + 7;
    box(c, x, y - 2.5f, w, 10, GOLD_TXT);
    say(c, x + 3.5f, y, 5.0f, s, 0, BLACK);
    return w;
}

/* What did happen: points over (or under) the disc's abilities after each league week. */
static void real(const canvas *c, const md_player *p) {
    const float x = 276, y = 92, w = 190, h = 122;
    box(c, x, y, w, h, ROW);
    frame(c, x, y, w, h, GOLD_DIM);
    const int16_t *v = NULL;
    const int n = M.d.history ? M.d.history(p->id, &v) : 0;
    if (!n) {
        say(c, x + 8, y + h * 0.5f - 4, 6.4f, L("No weeks played yet", "Aún sin semanas jugadas"), w - 12, GOLD_TXT);
        return;
    }
    int lo = 0, hi = 0;
    for (int i = 0; i < n; i++) {
        if (v[i] < lo) lo = v[i];
        if (v[i] > hi) hi = v[i];
    }
    const float span = (float)(hi - lo > 0 ? hi - lo : 1), bw = fminf((w - 16) / (float)n, 24.0f);
    const float zero = y + 8 + (h - 28) * (float)hi / span;
    box(c, x + 8, zero, w - 16, 0.7f, GREY);
    for (int i = 0; i < n; i++) {
        const float tall = (h - 28) * (float)abs(v[i]) / span;
        box(c, x + 8 + i * bw, v[i] > 0 ? zero - tall : zero + 0.7f, bw > 2 ? bw - 1 : bw, tall,
            i == n - 1 ? CREAM : v[i] > 0 ? GOLD : GOLD_LO);
    }
    char t[48];
    snprintf(t, sizeof t, "%s: %d", L("Weeks", "Semanas"), n);
    say(c, x + 8, y + h - 10, 5.2f, t, 0, GREY);
}

/* The curve's running total by age (points), his age marked: what he could grow. */
static void chart(const canvas *c, const md_player *p) {
    const float x = 276, y = 92, w = 190, h = 122;
    box(c, x, y, w, h, ROW);
    frame(c, x, y, w, h, GOLD_DIM);
    const int16_t *cv = M.d.curve ? M.d.curve(p->curve) : NULL;
    if (!cv) {
        say(c, x + 8, y + h * 0.5f - 4, 6.4f, L("ml_curves.bin is missing", "Falta ml_curves.bin"), w - 12, GOLD_TXT);
        return;
    }
    int v[30], lo = 0, hi = 0, sum = 0;
    for (int i = 0; i < 30; i++) {
        sum += cv[i];
        v[i] = sum;
        if (sum < lo) lo = sum;
        if (sum > hi) hi = sum;
    }
    const float span = (float)(hi - lo > 0 ? hi - lo : 1), bw = (w - 16) / 30.0f;
    const int now = (int)p->age - 17;
    for (int i = 0; i < 30; i++) {
        const float top = 8 + (h - 24) * (1.0f - (float)(v[i] - lo) / span);
        const int past = i < now, here = i == now || (now < 0 && i == 0);
        box(c, x + 8 + i * bw, y + top, bw - 1, h - 14 - top, here ? CREAM : past ? GOLD : GOLD_DIM);
    }
    for (int age = 20; age <= 45; age += 5) {
        char t[12];
        snprintf(t, sizeof t, "%d", age);
        say(c, x + 8 + (age - 17) * bw - 3, y + h - 10, 5.2f, t, 0, GREY);
    }
}

static void side(const canvas *c, const md_player *p) {
    char t[80];
    say(c, 276, 56, 8.0f, p->name, 190, GOLD);
    snprintf(t, sizeof t, "%d %s  ·  %s", p->age, L("years", "años"), value_name(MD_F_CLUB, p->team));
    say(c, 276, 68.5f, 5.8f, t, 190, CREAM);
    say(c, 276, 79.5f, 5.8f, value_name(MD_F_NATION, p->nat), 190, GREY);
    if (g_to_now) real(c, p);
    else chart(c, p);
    const int16_t *h = NULL;
    const int weeks = g_to_now && M.d.history ? M.d.history(p->id, &h) : 0;
    if (weeks || (!g_to_now && p->mine)) {
        snprintf(t, sizeof t, "%s %+d", L("Growth:", "Crecimiento:"), weeks ? h[weeks - 1] : p->growth);
        say(c, 276, 221, 6.6f, t, 190, GOLD_TXT);
    }
    const char *mode = g_to_now ? L("\x02 Actual", "\x02 Real") : L("\x02 Potential", "\x02 Potencial");
    say(c, 466 - c->ui->text_width(mode, 5.8f * c->u) / c->u, 221.5f, 5.8f, mode, 0, GREY);
}

static const char *const ABILITY[PES6_ML_STATS] = {
    "Ataque", "Defensa", "Equilibrio", "Resistencia", "Velocidad máxima", "Aceleración", "Reacción",
    "Agilidad", "Precisión de regate", "Velocidad de regate", "Precisión pase corto",
    "Velocidad pase corto", "Precisión pase largo", "Velocidad pase largo", "Precisión de tiro",
    "Potencia de tiro", "Técnica de tiro", "Precisión de falta", "Efecto", "Cabezazo", "Salto",
    "Trabajo en equipo", "Técnica", "Agresividad", "Mentalidad", "Portero" };

/* The last match, one player: his twenty-six abilities with their experience. */
static void abilities(const canvas *c, const md_player *p, const pes6_ml_dev_row *r) {
    say(c, 10, 9, 9.0f, p->name, 320, GOLD);
    say(c, 340, 10, 6.4f, L("Value · experience", "Valor · experiencia"), 125, GREY);
    box(c, 6, 24, PW - 12, 1, GOLD_LO);
    for (int i = 0; i < PES6_ML_STATS; i++) {
        const float x = i < 13 ? 8 : 242, y = 30 + (i % 13) * 16.2f;
        if (i % 2 == 0) box(c, x, y, 222, 15, ROW);
        say(c, x + 4, y + 4.5f, 5.8f, ABILITY[i], 122, CREAM);
        char t[8];
        snprintf(t, sizeof t, "%d", r->stats[i]);
        say(c, x + 132, y + 4.0f, 6.6f, t, 0, GOLD_TXT);
        box(c, x + 154, y + 5.5f, 64, 4, OFF);
        box(c, x + 154, y + 5.5f, 64 * (float)r->exp[i] / 100.0f, 4, GOLD);
    }
}

static void list_box(const canvas *c, int line, int lit, float w) {
    box(c, 6, LIST_Y + line * ROW_H, w, ROW_H - 1.5f, lit ? GOLD : ROW);
}

/* The training tab: three session choices, the squad list and the category grid. */
static void train_draw(const canvas *c) {
    const int used = train_used();
    char t[128];
    const float optw = (PW - 12.0f - 6.0f) / 3.0f;
    const char *opt[3] = { L("Auto", "Auto"), L("Adjust", "Ajustar"), L("Full rest", "Descanso") };
    for (int i = 0; i < 3; i++)
        button(c, 6 + i * (optw + 3), 24, optw, 22, opt[i], M.train_opt == i);
    if (used)
        say(c, 8, 49, 5.6f, L("Session done this week", "Sesión hecha esta semana"), 0, GOLD_TXT);
    else
        say(c, 8, 49, 5.6f, L("End-of-season training: choose one per week",
                               "Entrenamiento de fin de temporada: una opción por semana"), 0, GREY);

    if (!M.rows)
        say(c, 20, 100, 7.2f, L("No players", "Sin jugadores"), 0, GREY);
    const int start = first_row(M.sel, M.rows);
    for (int l = 0; l < VIS && start + l < M.rows; l++) {
        const md_player *p = player_at(start + l);
        const int lit = start + l == M.sel;
        const float y = LIST_Y + l * ROW_H + 4.8f;
        list_box(c, l, lit, LIST_W - 6);
        say(c, 12, y, 6.6f, p->name, 124, lit ? BLACK : CREAM);
        say(c, 142, y, 5.8f, train_cat_name(p->cat), 88, lit ? BLACK : GOLD_TXT);
        snprintf(t, sizeof t, "%u", (unsigned)p->fatigue);
        say(c, 244, y, 6.4f, t, 20, lit ? BLACK : GOLD);
    }

    box(c, 276, 24, 190, 216, ROW);
    frame(c, 276, 24, 190, 216, GOLD_DIM);
    if (!M.rows) return;
    const md_player *p = player_at(M.sel);
    say(c, 282, 28, 7.0f, p->name, 178, GOLD);
    train_icon(c, p->cat, 282, 37, 16, GOLD_TXT);
    snprintf(t, sizeof t, "%s: %s", L("Category", "Categoría"), train_cat_name(p->cat));
    say(c, 301, 41, 5.8f, t, 155, CREAM);
    snprintf(t, sizeof t, "%s: %u/99", L("Fatigue", "Fatiga"), (unsigned)p->fatigue);
    say(c, 282, 54, 5.6f, t, 178, CREAM);
    box(c, 282, 63, 178, 4, OFF);
    box(c, 282, 63, 178 * (float)p->fatigue / 99.0f, 4, GOLD);

    if (M.train_adjust) {
        for (int i = 0; i < PES6_ML_TRAIN_CATS; i++) {
            const int col = i & 1, row = i >> 1;
            const float x = 278 + col * 94, y = 70 + row * 23;
            const int lit = i == (int)p->cat;
            box(c, x, y, 90, 21, lit ? GOLD : OFF);
            if (!lit) frame(c, x, y, 90, 21, GOLD_LO);
            train_icon(c, i, x + 2, y + 2.5f, 16, lit ? BLACK : GOLD_TXT);
            say(c, x + 21, y + 7.9f, 5.2f, train_cat_name(i), 67, lit ? BLACK : GOLD_TXT);
        }
        button(c, 278, 212, 186, 18, L("Apply", "Aplicar"), !used);
    } else {
        train_icon(c, p->cat, 282, 72, 28, GOLD_TXT);
        static const char *const DESC_ES[3] = {
            "Auto: +2 a las 23; fatiga +25",
            "Ajustar: +8 al grupo; fatiga +25",
            "Descanso: recupera la fatiga" };
        static const char *const DESC_EN[3] = {
            "Auto: +2 to all 23; +25 fatigue",
            "Adjust: +8 to the group; +25 fatigue",
            "Full rest: recover fatigue" };
        const char *desc = (pes6_lang == PES6_LANG_ES ? DESC_ES : DESC_EN)[M.train_opt];
        say(c, 282, 108, 5.8f, desc, 178, CREAM);
        if (used) say(c, 282, 124, 5.8f, L("Already applied this week", "Ya aplicado esta semana"), 178, GOLD_TXT);
        else say(c, 282, 124, 5.8f, L("X: choose   O: close", "X: elegir   O: cerrar"), 178, GREY);
    }
}

void pes6_md_draw(const ml_dev_ui *ui) {
    if (!M.open) return;
    if (M.tab == MD_TAB_TRAIN && !train_ok()) set_tab(MD_TAB_RESULTS);
    const float W = (float)ui->w, H = (float)ui->h, u = H / 272.0f;
    const canvas c = { ui, (W - PW * u) * 0.5f, (H - PH * u) * 0.5f, u };
    ui->rect(0, 0, W, H, 0, 0, 0, 0.6f);
    box(&c, 0, 0, PW, PH, BLACK);
    frame(&c, 0, 0, PW, PH, GOLD_LO);

    if (M.detail && M.rows) {
        static pes6_ml_dev_row rows[64];
        const int n = pes6_ml_dev_rows(rows, 64);
        const md_player *p = player_at(M.sel);
        for (int i = 0; i < n; i++)
            if (rows[i].id == p->id) {
                abilities(&c, p, &rows[i]);
                button(&c, FT_X[2], FOOT_Y + 2, FT_W, 18, L("\x03 Back", "\x03 Volver"), 0);
                return;
            }
    }

    const char *tabs[MD_TABS] = { L("Results", "Resultados"), L("My curves", "Mi curva"), L("Market", "Mercado"),
                                   L("Training", "Entrenamiento") };
    const int nt = tab_count();
    for (int i = 0; i < nt; i++)
        button(&c, i * (PW / nt) + 3, 3, PW / nt - 6, 18, tabs[i], i == M.tab);

    if (M.tab == MD_TAB_TRAIN) {
        train_draw(&c);
    } else if (M.tab == MD_TAB_MARKET) {
        const char *label[MD_FILTERS] = { L("Region", "Región"), L("Nation", "Nación"), L("League", "Liga"), "Club" };
        for (int f = 0; f < MD_FILTERS; f++) {
            const float x = f * (PW / MD_FILTERS) + 3, w = PW / MD_FILTERS - 6;
            box(&c, x, 24, w, 25, ROW);
            frame(&c, x, 24, w, 25, f == M.focus ? GOLD : GOLD_DIM);
            say(&c, x + 6, 28, 5.2f, label[f], w - 10, GOLD_LO);
            say(&c, x + 6, 38, 6.6f, value_name(f, M.filter[f]), w - 10, CREAM);
        }
    } else {
        char t[48];
        snprintf(t, sizeof t, "%d %s", M.rows, L("players", "jugadores"));
        say(&c, 8, 33, 6.6f, M.tab == MD_TAB_RESULTS ? L("Last match", "Último partido") : t, 0, GREY);
    }

    if (M.tab == MD_TAB_TRAIN) {
        /* drawn by train_draw() */
    } else if (M.picking) {
        const int start = first_row(M.pick_sel, M.pick_n);
        for (int l = 0; l < VIS && start + l < M.pick_n; l++) {
            const int lit = start + l == M.pick_sel;
            list_box(&c, l, lit, PW - 12);
            say(&c, 14, LIST_Y + l * ROW_H + 4.8f, 6.6f, value_name(M.focus, M.pick[start + l]), PW - 30, lit ? BLACK : CREAM);
        }
    } else {
        if (!M.rows)
            say(&c, 20, 120, 7.2f, M.tab == MD_TAB_RESULTS ? L("No match played yet", "Aún no hay partido jugado") :
                                   L("Nobody here", "No hay jugadores"), 0, GREY);
        const int start = first_row(M.sel, M.rows);
        for (int l = 0; l < VIS && start + l < M.rows; l++) {
            const md_player *p = player_at(start + l);
            const float y = LIST_Y + l * ROW_H + 4.8f;
            const int lit = start + l == M.sel;
            list_box(&c, l, lit, LIST_W - 6);
            say(&c, 12, y, 6.6f, p->name, 150, lit ? BLACK : CREAM);
            char t[32];
            if (M.tab == MD_TAB_RESULTS) {
                snprintf(t, sizeof t, "%d.%d", p->rating / 10, p->rating % 10);
                say(&c, 180, y, 6.6f, t, 0, lit ? BLACK : GOLD_TXT);
                snprintf(t, sizeof t, "+%d", p->gain < 0 ? 0 : p->gain);
                say(&c, 226, y, 6.6f, t, 0, lit ? BLACK : GOLD);
            } else {
                snprintf(t, sizeof t, "%d", p->age);
                say(&c, 170, y, 6.6f, t, 0, lit ? BLACK : GOLD_TXT);
                if (M.tab == MD_TAB_MARKET)
                    say(&c, 188, y + 0.4f, 5.6f, value_name(MD_F_CLUB, p->team), 76, lit ? BLACK : GREY);
            }
        }
        if (M.rows) side(&c, player_at(M.sel));
    }

    button(&c, FT_X[0], FOOT_Y + 2, FT_W, 18, "\x05", 0);
    button(&c, FT_X[1], FOOT_Y + 2, FT_W, 18, "\x06", 0);
    button(&c, FT_X[2], FOOT_Y + 2, FT_W, 18, L("\x03 Close", "\x03 Cerrar"), 0);
    if (M.picking) say(&c, 180, FOOT_Y + 8, 5.8f, L("\x04 Choose", "\x04 Elegir"), 0, GREY);
    else {
        float x = 176;
        x += key(&c, x, FOOT_Y + 8, "L") + 3;
        x += key(&c, x, FOOT_Y + 8, "R") + 4;
        const char *tab = L("Tab", "Pestaña");
        say(&c, x, FOOT_Y + 8, 5.8f, tab, 0, GREY);
        x += c.ui->text_width(tab, 5.8f * c.u) / c.u + 12;
        if (M.tab == MD_TAB_MARKET) say(&c, x, FOOT_Y + 8, 5.8f, L("\x01 Filter", "\x01 Filtro"), 0, GREY);
        else if (M.tab == MD_TAB_RESULTS) say(&c, x, FOOT_Y + 8, 5.8f, L("\x04 Abilities", "\x04 Detalle"), 0, GREY);
        else if (M.tab == MD_TAB_TRAIN)
            say(&c, x, FOOT_Y + 8, 5.8f, M.train_adjust ? L("\x04/o: category  X: apply", "\x04/o: categoría  X: aplicar")
                                                          : L("\x04: choose", "\x04: elegir"), 0, GREY);
    }
}

#define HANDLE_W 150.0f
#define HANDLE_H 14.0f

/* The one closed handle at the bottom: "Desarrollo" in the menu's lettering and gold. */
void pes6_md_draw_handle(const ml_dev_ui *ui) {
    const float u = (float)ui->h / 272.0f, y = (float)ui->h - HANDLE_H * u;
    const float x = ((float)ui->w - HANDLE_W * u) * 0.5f;
    ui->rect(x, y, HANDLE_W * u, HANDLE_H * u, 0, 0, 0, 0.92f);
    ui->rect(x, y, HANDLE_W * u, u, GOLD_LO.r, GOLD_LO.g, GOLD_LO.b, 1.0f);
    const canvas c = { ui, x, y, u };
    const char *s = L("Development", "Desarrollo");
    const float tw = ui->text_width(s, 7.2f * u) / u;                              /* the name, centred */
    say(&c, (HANDLE_W - tw) * 0.5f, 3.4f, 7.2f, s, 0, GOLD_TXT);
}

/* 1 if (x, y) is on the handle. */
int pes6_md_handle_hit(float x, float y, int w, int h) {
    const float u = (float)h / 272.0f, px = (x - (float)w * 0.5f) / u;
    return y >= (float)h - (HANDLE_H + 4) * u && px >= -HANDLE_W * 0.5f && px <= HANDLE_W * 0.5f;
}
