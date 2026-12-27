/* PES6PORT -- playerlist.txt: ver playerlist.h. */
#include "playerlist.h"
#include "confdir.h"
#include "playerlist_data.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { int id; const char *name; size_t len; } entry;
static entry *g_list;
static int g_n;

/* minusculas y sin acentos de Latin-1/UTF-8 usuales: "Ronaldinho" = "ronaldinho", "Özil" = "ozil". */
static size_t fold(const char *s, size_t n, char *out, size_t cap) {
    size_t k = 0;
    for (size_t i = 0; i < n && k + 1 < cap; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0xC3 && i + 1 < n) {
            static const char *const base = "aaaaaaaceeeeiiiidnooooo/ouuuuyts" "aaaaaaaceeeeiiiidnooooo/ouuuuyty";
            unsigned char d = (unsigned char)s[++i];
            if (d >= 0x80 && d < 0xC0) { out[k++] = base[d - 0x80] == '/' ? 'o' : base[d - 0x80]; continue; }
            continue;
        }
        if (c == ' ' || c == '\t' || c == '_' || c == '-' || c == '.' || c == '\'') continue;
        if (c >= 0x80) continue;
        out[k++] = (char)tolower(c);
    }
    out[k] = 0;
    return k;
}

static void load(void) {
    static int done;
    if (done) return;
    done = 1;
    int cap = 0;
    for (const char *p = PLAYERLIST_TEXT; *p;) {
        const char *nl = strchr(p, '\n');
        if (!nl) break;
        char *end;
        const long id = strtol(p, &end, 10);
        while (*end == ' ' || *end == ':') end++;
        if (end > p && end < nl) {
            if (g_n == cap) { cap = cap ? cap * 2 : 8192; g_list = realloc(g_list, sizeof *g_list * (size_t)cap); if (!g_list) { g_n = 0; return; } }
            g_list[g_n++] = (entry){ (int)id, end, (size_t)(nl - end) };
        }
        p = nl + 1;
    }
}

void pes6_playerlist_init(const char *root) {
    char path[1024];
    pes6_config_move_old(root, "playerlist.txt", "mods/playerlist.txt");
    pes6_config_move_old(root, "playerlist.txt", "playerlist.txt");
    static const char *const old[] = { "mods/balls_log.txt", "mods/kits_log.txt" };   /* los registros viejos: ahora van a pes6.log */
    for (unsigned i = 0; i < 2; i++) { snprintf(path, sizeof path, "%s/%s", root, old[i]); unlink(path); }
    snprintf(path, sizeof path, "%s/drivers", root);                              /* carpeta ya sin uso (solo si esta vacia) */
    rmdir(path);
    pes6_config_path(path, sizeof path, root, "playerlist.txt");
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return; }
    f = fopen(path, "wb");
    if (!f) return;
    fwrite(PLAYERLIST_TEXT, 1, sizeof PLAYERLIST_TEXT - 1, f);
    fclose(f);
}

int pes6_playerlist_field(const char *p, const char **end) {
    while (*p == ' ' || *p == '\t') p++;
    const char *e = p;
    if (isdigit((unsigned char)*p)) {
        char *q;
        const long id = strtol(p, &q, 10);
        if (end) *end = q;
        return id >= 0 && id <= 65535 ? (int)id : -1;
    }
    while (*e && *e != ',' && *e != '\n' && *e != '\r') e++;
    if (end) *end = e;
    if (e == p || *p == '#' || *p == ';') return -1;
    load();
    char want[160], have[160];
    const size_t wn = fold(p, (size_t)(e - p), want, sizeof want);
    if (!wn) return -1;
    int best = -1;
    for (int i = 0; i < g_n; i++) {            /* igual al nombre; el primero (menor ID) gana */
        const size_t hn = fold(g_list[i].name, g_list[i].len, have, sizeof have);
        if (hn == wn && !memcmp(have, want, wn)) { best = g_list[i].id; break; }
    }
    return best;
}

int pes6_playerlist_line(const char *line, int *id, char *name, unsigned cap) {
    if (!strncmp(line, "\xEF\xBB\xBF", 3)) line += 3;
    const char *p;
    const int v = pes6_playerlist_field(line, &p);
    if (v < 0) return 0;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != ',') return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    unsigned k = 0;
    if (*p == '"') { p++; while (*p && *p != '"' && k + 1 < cap) name[k++] = *p++; }
    else while (*p && *p != ',' && *p != '\r' && *p != '\n' && k + 1 < cap) name[k++] = *p++;
    name[k] = 0;
    *id = v;
    return k > 0;
}
