/* PES6PORT — the Master League drawer's state and drawing (ml_drawer.h). Sizes are in 480x272
 * units scaled by H/272, centred on the screen. */
#include "ml_drawer.h"
#include "lang.h"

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
    "Austria", "Belgica", "Bulgaria", "Croacia", "Chequia", "Dinamarca", "Inglaterra", "Finlandia",
    "Francia", "Alemania", "Grecia", "Hungria", "Irlanda", "Italia", "Letonia", "Holanda",
    "Irlanda del Norte", "Noruega", "Polonia", "Portugal", "Rumania", "Rusia", "Escocia",
    "Serbia y Montenegro", "Eslovaquia", "Eslovenia", "Espana", "Suecia", "Suiza", "Turquia",
    "Ucrania", "Gales", "Angola", "Camerun", "Costa de Marfil", "Ghana", "Nigeria", "Sudafrica",
    "Togo", "Tunez", "Costa Rica", "Mexico", "Trinidad y Tobago", "Estados Unidos", "Argentina",
    "Brasil", "Chile", "Colombia", "Ecuador", "Paraguay", "Peru", "Uruguay", "Iran", "Japon",
    "Arabia Saudi", "Corea del Sur", "Australia", "Bosnia", "Estonia", "Israel", "Honduras",
    "Jamaica", "Panama", "Bolivia", "Venezuela", "China", "Uzbekistan", "Albania", "Chipre",
    "Islandia", "Macedonia", "Armenia", "Bielorrusia", "Georgia", "Liechtenstein", "Lituania",
    "Argelia", "Benin", "Burkina Faso", "Cabo Verde", "Congo", "RD Congo", "Egipto",
    "Guinea Ecuatorial", "Gabon", "Gambia", "Guinea", "Guinea Bissau", "Kenia", "Liberia", "Libia",
    "Mali", "Marruecos", "Mozambique", "Senegal", "Sierra Leona", "Zambia", "Zimbabue", "Canada",
    "Granada", "Guadalupe", "Martinica", "Antillas", "Oman", "Nueva Zelanda" };
#define NATIONS ((int)(sizeof NATION / sizeof NATION[0]))

enum { RG_EUA, RG_EUB, RG_AFRICA, RG_AMERICA, RG_ASIA, RG_OCEANIA, RG_COUNT };
static const char *const REGION[RG_COUNT] = { "Europa A", "Europa B", "Africa", "America", "Asia", "Oceania" };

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
    md_data d;
    int row[MD_MAX], rows;
} M;

static const md_player *player_at(int i) { return &M.d.players[M.row[i]]; }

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
            M.tab == MD_TAB_CURVE ? p->mine : passes(p, -1))
            M.row[M.rows++] = i;
    }
    g_sort = M.d.players;
    qsort(M.row, (size_t)M.rows, sizeof M.row[0], M.tab == MD_TAB_RESULTS ? by_match : by_name);
    if (M.sel >= M.rows) M.sel = M.rows - 1;
    if (M.sel < 0) M.sel = 0;
}

static void set_tab(int tab) {
    M.tab = (tab + MD_TABS) % MD_TABS;
    M.sel = 0;
    M.picking = M.detail = 0;
    rebuild();
}

void pes6_md_open(const md_data *d) {
    memset(&M, 0, sizeof M);
    M.d = *d;
    for (int f = 0; f < MD_FILTERS; f++) M.filter[f] = MD_ALL;
    M.open = 1;
    set_tab(MD_TAB_RESULTS);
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

void pes6_md_input(uint32_t b) {
    if (!M.open) return;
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
    if (b & BTN_CIRCLE) { M.open = 0; return; }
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
        if (px >= 0 && px < PW) set_tab((int)(px / (PW / MD_TABS)));
    } else if (py < LIST_Y && M.tab == MD_TAB_MARKET) {
        const int f = (int)(px / (PW / MD_FILTERS));
        if (f >= 0 && f < MD_FILTERS) open_picker(f);
    } else if (py >= LIST_Y && px < LIST_W) {
        const int i = first_row(M.sel, M.rows) + (int)((py - LIST_Y) / ROW_H);
        if (i >= M.rows) return;
        if (i == M.sel && M.tab == MD_TAB_RESULTS) M.detail = 1;
        M.sel = i;
    }
}

/* ---- drawing --------------------------------------------------------------- */

/* The lettering has A-Z, 0-9 and + only. */
static void text(const ml_dev_ui *ui, float x, float y, float cap, const char *s, float max,
                 float r, float g, float b) {
    char out[48];
    size_t o = 0;
    for (; *s && o + 1 < sizeof out; s++) {
        const char c = *s;
        const int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+';
        out[o++] = ok ? c : ' ';
    }
    out[o] = 0;
    while (max > 0 && o && ui->text_width(out, cap) > max) out[--o] = 0;
    ui->text(x, y, cap, out, r, g, b, 1.0f);
}

typedef struct { const ml_dev_ui *ui; float x, y, u; } canvas;

static void box(const canvas *c, float x, float y, float w, float h, float r, float g, float b) {
    c->ui->rect(c->x + x * c->u, c->y + y * c->u, w * c->u, h * c->u, r, g, b, 1.0f);
}
static void say(const canvas *c, float x, float y, float cap, const char *s, float max, float r, float g, float b) {
    text(c->ui, c->x + x * c->u, c->y + y * c->u, cap * c->u, s, max * c->u, r, g, b);
}
static void button(const canvas *c, float x, float y, float w, float h, const char *s, int lit) {
    box(c, x, y, w, h, lit ? 0.18f : 0.20f, lit ? 0.38f : 0.22f, lit ? 0.70f : 0.27f);
    say(c, x + 5, y + (h - 6.2f) * 0.5f, 6.2f, s, w - 8, 1, 1, 1);
}

/* The curve's running total by age (points), his age marked. */
static void chart(const canvas *c, const md_player *p) {
    const float x = 276, y = 92, w = 190, h = 122;
    box(c, x, y, w, h, 0.05f, 0.06f, 0.09f);
    const int16_t *cv = M.d.curve ? M.d.curve(p->curve) : NULL;
    if (!cv) {
        say(c, x + 8, y + h * 0.5f - 4, 6.4f, L("ML CURVES FILE MISSING", "FALTA ML CURVES"), w - 12, 1, 0.7f, 0.3f);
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
        box(c, x + 8 + i * bw, y + top, bw - 1, h - 14 - top,
            here ? 1.0f : past ? 0.30f : 0.20f, here ? 0.66f : past ? 0.58f : 0.34f, here ? 0.15f : past ? 0.93f : 0.55f);
    }
    for (int age = 20; age <= 45; age += 5) {
        char t[8];
        snprintf(t, sizeof t, "%d", age);
        say(c, x + 8 + (age - 17) * bw - 3, y + h - 10, 5.0f, t, 0, 0.6f, 0.65f, 0.75f);
    }
}

static void side(const canvas *c, const md_player *p) {
    char t[64];
    say(c, 276, 56, 7.6f, p->name, 190, 1, 1, 1);
    snprintf(t, sizeof t, "%s %d   %s", L("AGE", "EDAD"), p->age,
             value_name(MD_F_CLUB, p->team));
    say(c, 276, 68, 5.8f, t, 190, 0.72f, 0.76f, 0.85f);
    say(c, 276, 79, 5.8f, value_name(MD_F_NATION, p->nat), 190, 0.72f, 0.76f, 0.85f);
    chart(c, p);
    if (p->mine) {
        snprintf(t, sizeof t, "%s %s%d", L("GROWTH SO FAR", "CRECIMIENTO"), p->growth < 0 ? "MENOS " : "+",
                 abs(p->growth));
        say(c, 276, 220, 6.4f, t, 190, 0.55f, 0.95f, 0.55f);
    }
}

static void list_box(const canvas *c, int line, int lit, float w) {
    const float y = LIST_Y + line * ROW_H;
    box(c, 6, y, w, ROW_H - 1.5f, lit ? 0.18f : 0.14f, lit ? 0.38f : 0.15f, lit ? 0.70f : 0.19f);
}

void pes6_md_draw(const ml_dev_ui *ui) {
    if (!M.open) return;
    if (M.detail && M.rows) {                          /* the abilities page of the last match */
        static pes6_ml_dev_row rows[64];
        const int n = pes6_ml_dev_rows(rows, 64);
        const md_player *p = player_at(M.sel);
        for (int i = 0; i < n; i++)
            if (rows[i].id == p->id) { ml_dev_screen_draw(ui, rows, n, i); return; }
    }
    const float W = (float)ui->w, H = (float)ui->h, u = H / 272.0f;
    const canvas c = { ui, (W - PW * u) * 0.5f, (H - PH * u) * 0.5f, u };
    ui->rect(0, 0, W, H, 0, 0, 0, 0.6f);
    box(&c, 0, 0, PW, PH, 0.09f, 0.10f, 0.13f);
    const char *tabs[MD_TABS] = { L("RESULTS", "RESULTADOS"), L("MY CURVES", "MI CURVA"), L("MARKET", "MERCADO") };
    for (int i = 0; i < MD_TABS; i++)
        button(&c, i * (PW / MD_TABS) + 3, 3, PW / MD_TABS - 6, 18, tabs[i], i == M.tab);

    if (M.tab == MD_TAB_MARKET) {
        const char *label[MD_FILTERS] = { L("REGION", "REGION"), L("NATION", "NACION"), L("LEAGUE", "LIGA"), "CLUB" };
        for (int f = 0; f < MD_FILTERS; f++) {
            const float x = f * (PW / MD_FILTERS) + 3, w = PW / MD_FILTERS - 6;
            box(&c, x, 24, w, 25, f == M.focus ? 0.18f : 0.17f, f == M.focus ? 0.38f : 0.18f, f == M.focus ? 0.70f : 0.23f);
            say(&c, x + 5, 27, 5.0f, label[f], w - 8, 1, 0.8f, 0.3f);
            say(&c, x + 5, 37, 6.4f, value_name(f, M.filter[f]), w - 8, 1, 1, 1);
        }
    } else {
        char t[48];
        snprintf(t, sizeof t, "%d %s", M.rows, L("PLAYERS", "JUGADORES"));
        say(&c, 8, 33, 6.4f, M.tab == MD_TAB_RESULTS ? L("LAST MATCH", "ULTIMO PARTIDO") : t, 0, 0.72f, 0.76f, 0.85f);
    }

    if (M.picking) {
        const int start = first_row(M.pick_sel, M.pick_n);
        for (int l = 0; l < VIS && start + l < M.pick_n; l++) {
            list_box(&c, l, start + l == M.pick_sel, PW - 12);
            say(&c, 14, LIST_Y + l * ROW_H + 5, 6.4f, value_name(M.focus, M.pick[start + l]), PW - 30, 1, 1, 1);
        }
    } else {
        if (!M.rows)
            say(&c, 20, 120, 7.0f, M.tab == MD_TAB_RESULTS ? L("NO MATCH PLAYED YET", "AUN NO HAY PARTIDO JUGADO") :
                                   L("NOBODY HERE", "NO HAY JUGADORES"), 0, 0.75f, 0.75f, 0.75f);
        const int start = first_row(M.sel, M.rows);
        for (int l = 0; l < VIS && start + l < M.rows; l++) {
            const md_player *p = player_at(start + l);
            const float y = LIST_Y + l * ROW_H + 5;
            list_box(&c, l, start + l == M.sel, LIST_W - 6);
            say(&c, 12, y, 6.4f, p->name, 150, 1, 1, 1);
            char t[32];
            if (M.tab == MD_TAB_RESULTS) {
                snprintf(t, sizeof t, "%d %d", p->rating / 10, p->rating % 10);   /* no point in the lettering */
                say(&c, 180, y, 6.4f, t, 0, 1, 0.8f, 0.3f);
                box(&c, 180 + 6.0f, y + 5.2f, 1.2f, 1.2f, 1, 0.8f, 0.3f);
                snprintf(t, sizeof t, "+%d", p->gain < 0 ? 0 : p->gain);
                say(&c, 226, y, 6.4f, t, 0, 0.55f, 0.95f, 0.55f);
            } else {
                snprintf(t, sizeof t, "%d", p->age);
                say(&c, 172, y, 6.4f, t, 0, 0.72f, 0.76f, 0.85f);
                if (M.tab == MD_TAB_MARKET) say(&c, 190, y, 5.4f, value_name(MD_F_CLUB, p->team), 78, 0.72f, 0.76f, 0.85f);
            }
        }
        if (M.rows) side(&c, player_at(M.sel));
    }

    button(&c, FT_X[0], FOOT_Y + 2, FT_W, 18, L("PAGE UP", "SUBIR"), 0);
    button(&c, FT_X[1], FOOT_Y + 2, FT_W, 18, L("PAGE DOWN", "BAJAR"), 0);
    button(&c, FT_X[2], FOOT_Y + 2, FT_W, 18, L("O BACK", "O CERRAR"), 0);
    say(&c, 180, FOOT_Y + 8, 5.0f,
        M.picking ? L("X CHOOSE", "X ELEGIR") : M.tab == MD_TAB_MARKET ? L("L R TAB   SQUARE FILTER", "L R PESTANA   CUADRADO FILTRO") :
        M.tab == MD_TAB_RESULTS ? L("L R TAB   X ABILITIES", "L R PESTANA   X DETALLE") : L("L R TAB", "L R PESTANA"),
        200, 0.6f, 0.65f, 0.75f);
}

#define HANDLE_W 130.0f
#define HANDLE_H 14.0f

void pes6_md_draw_handle(const ml_dev_ui *ui) {
    const float u = (float)ui->h / 272.0f, x = ((float)ui->w - HANDLE_W * u) * 0.5f, y = (float)ui->h - HANDLE_H * u;
    ui->rect(x, y, HANDLE_W * u, HANDLE_H * u, 0, 0, 0, 0.85f);
    const char *s = L("SELECT DEVELOPMENT", "SELECT DESARROLLO");
    ui->text(x + (HANDLE_W * u - ui->text_width(s, 5.6f * u)) * 0.5f, y + 4 * u, 5.6f * u, s, 0.9f, 0.9f, 0.92f, 1.0f);
}

int pes6_md_handle_hit(float x, float y, int w, int h) {
    const float u = (float)h / 272.0f;
    return y >= (float)h - (HANDLE_H + 4) * u && x >= ((float)w - HANDLE_W * u) * 0.5f &&
           x <= ((float)w + HANDLE_W * u) * 0.5f;
}
