#include "inner.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define PLAYERS 8192
static uint8_t g_has[PLAYERS / 8];
static int g_count;
static char g_path[800];

static int valid(int p) { return p > 0 && p < PLAYERS; }
int pes6_inner_get(int p) { return valid(p) && (g_has[p >> 3] >> (p & 7) & 1); }
int pes6_inner_any(void) { return g_count > 0; }

static void mark(int p, int on) {
    if (!valid(p) || pes6_inner_get(p) == !!on) return;
    g_has[p >> 3] ^= (uint8_t)(1 << (p & 7));
    g_count += on ? 1 : -1;
}

void pes6_inner_init(const char *dir) {
    memset(g_has, 0, sizeof g_has);
    g_count = 0;
    snprintf(g_path, sizeof g_path, "%s/inner.txt", dir);
    FILE *f = fopen(g_path, "r");
    if (!f) return;
    int p;
    while (fscanf(f, "%d", &p) == 1) mark(p, 1);
    fclose(f);
}

int pes6_inner_set(int player, int on) {
    if (!valid(player)) return -1;
    mark(player, on);
    char tmp[816];
    snprintf(tmp, sizeof tmp, "%s.tmp", g_path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    for (int p = 1; p < PLAYERS; p++)
        if (pes6_inner_get(p)) fprintf(f, "%d\n", p);
    if (fclose(f)) return -1;
    return rename(tmp, g_path);
}
