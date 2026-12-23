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

uint64_t pes6_inner_split(uint64_t *bits) {
    const uint64_t arm = (1ull << 3) | (1ull << 31), wrist = (1ull << 34) | (1ull << 35);
    uint64_t in = 0;
    if (*bits & arm) in |= 1ull << 54;
    if (*bits & wrist) in |= 1ull << 55;
    *bits &= ~(arm | wrist);
    return in;
}

static uint32_t bin(uint32_t c) { return (c >> 4 & 0xF) | (c >> 8 & 0xF0) | (c >> 12 & 0xF00); }

uint32_t pes6_inner_dominant(const uint32_t *texel, uint32_t n) {
    static uint16_t hist[4096];
    uint32_t best = 0, top = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t b = bin(texel[i]);
        if (++hist[b] > top) { top = hist[b]; best = b; }
    }
    uint32_t r = 0, g = 0, bl = 0, k = 0;
    for (uint32_t i = 0; i < n; i++)
        if (bin(texel[i]) == best) { r += texel[i] & 255; g += texel[i] >> 8 & 255; bl += texel[i] >> 16 & 255; k++; }
    for (uint32_t i = 0; i < n; i++) hist[bin(texel[i])] = 0;
    return k ? 0xFF000000u | bl / k << 16 | g / k << 8 | r / k : 0;
}
