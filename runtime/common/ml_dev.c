/* PES6PORT — Master League player development (see ml_dev.h, docs/50). */
#include "ml_dev.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The first six of the 256 curves (masterleague.ovl; the rest come from the user's disc,
 * ml_curves.bin). Hundredths of a point per age from 17; negative is the decline. */
static int16_t CURVE[PES6_ML_CURVES][PES6_ML_AGES] = {
    { 125, 125, 125, 125, 125, 125, 125, 125, 125, 125, 125, 125, -250, -250, 0, 0,
      -142, -142, -142, -142, -142, -142, -142, -142, -142, -142, -142, -142, -142, -142 },
    { 142, 142, 142, 142, 142, 142, 142, 62, 62, 62, 62, 62, 62, 62, 62, -166,
      -166, -166, -166, -166, -166, -166, -166, -166, -166, -166, -166, -166, -166, -166 },
    { 166, 166, 166, 166, 166, 166, 100, 100, 100, 100, 100, -131, -131, -131, -131, -131,
      -131, -131, -131, -131, -131, -131, -131, -131, -131, -131, -131, -131, -131, -131 },
    { 166, 166, 166, 166, 166, 166, 71, 71, 71, 71, 71, 71, 71, -147, -147, -147,
      -147, -147, -147, -147, -147, -147, -147, -147, -147, -147, -147, -147, -147, -147 },
    { 500, 142, 142, 142, 142, 142, 142, 142, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, -227, -227, -227, -227, -227, -227, -227, -227, -227, -227, -227 },
    { 55, 55, 55, 55, 55, 55, 55, 55, 55, 333, 333, 333, -138, -138, -138, -138,
      -138, -138, -138, -138, -138, -138, -138, -138, -138, -138, -138, -138, -138, -138 },
};
static int g_full;              /* ml_curves.bin loaded */

int pes6_ml_dev_full_curves(void) { return g_full; }

typedef struct { pes6_ml_dev *v; int n, cap; } dev_list;
static dev_list D;

int pes6_ml_dev_count(void) { return D.n; }

const pes6_ml_dev *pes6_ml_dev_get(int index) {
    return index >= 0 && index < D.n ? &D.v[index] : NULL;
}

#define INDEXED 8192
static int g_index[INDEXED];    /* id -> position + 1 */
static int g_week;

int  pes6_ml_dev_last_week(void) { return g_week; }
void pes6_ml_dev_set_week(int week) { g_week = week; }

pes6_ml_dev *pes6_ml_dev_find(uint32_t id) {
    if (id < INDEXED) {
        const int k = g_index[id] - 1;
        return k >= 0 && k < D.n && D.v[k].id == id ? &D.v[k] : NULL;
    }
    for (int i = 0; i < D.n; i++)
        if (D.v[i].id == id) return &D.v[i];
    return NULL;
}

static int clamp_age(int age) {
    if (age < PES6_ML_AGE_MIN) return PES6_ML_AGE_MIN;
    if (age > PES6_ML_AGE_MAX) return PES6_ML_AGE_MAX;
    return age;
}

static int clamp_curve(int curve) {
    if (curve < 0) return 0;
    if (curve >= PES6_ML_CURVES) return PES6_ML_CURVES - 1;
    return curve;
}

pes6_ml_dev *pes6_ml_dev_add(uint32_t id, int age, int curve, const uint8_t *base) {
    pes6_ml_dev *r = pes6_ml_dev_find(id);
    if (r) return r;
    if (D.n == D.cap) {
        int cap = D.cap ? D.cap * 2 : 32;
        pes6_ml_dev *n = realloc(D.v, (size_t)cap * sizeof *n);
        if (!n) return NULL;
        D.v = n;
        D.cap = cap;
    }
    r = &D.v[D.n++];
    memset(r, 0, sizeof *r);
    r->id = id;
    r->age = (uint8_t)clamp_age(age);
    r->curve = (uint8_t)clamp_curve(curve);
    if (base) memcpy(r->base, base, PES6_ML_STATS);
    if (id < INDEXED) g_index[id] = D.n;
    return r;
}

int pes6_ml_dev_develops(int stat) {
    return stat >= 0 && stat < PES6_ML_STATS && stat != 7 && stat != 23 && stat != 24;
}

/* Which abilities lose only a quarter of a year of decline (PS2's jump table at 0xB868D0):
 * the technical ones. Stamina, balance, speed, acceleration, reaction, shot power, drive
 * speed and jump lose it all. */
static const uint8_t SLOW_DECLINE[PES6_ML_STATS] = {
    1, 1, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1, 0, 0, 1,
};

int pes6_ml_dev_curve_at(int curve, int age, int stat) {
    int i = age - PES6_ML_CURVE_AGE;
    if (i < 0 || !pes6_ml_dev_develops(stat)) return 0;
    if (i > PES6_ML_AGES - 1) i = PES6_ML_AGES - 1;
    const int v = CURVE[clamp_curve(curve)][i];
    return v < 0 && SLOW_DECLINE[stat] ? v / 4 : v;
}

/* The full curve, whatever the ability (PS2 asks for ability 0). */
static int curve_full(int curve, int age) { return pes6_ml_dev_curve_at(curve, age, 0); }

static int clamp_stat(int v) { return v < 1 ? 1 : v > 99 ? 99 : v; }

static int clamp_acc(int v) { return v < -PES6_ML_LIMIT ? -PES6_ML_LIMIT : v > PES6_ML_LIMIT ? PES6_ML_LIMIT : v; }

void pes6_ml_dev_target(const pes6_ml_dev *r, uint8_t out[PES6_ML_STATS]) {
    if (!r || !out) return;
    for (int i = 0; i < PES6_ML_STATS; i++) {
        int v = r->base[i] + r->acc[i] / 100;
        if (r->acc[i] < 0 && r->acc[i] % 100) v--;
        out[i] = (uint8_t)(pes6_ml_dev_develops(i) ? clamp_stat(v) : r->base[i]);
    }
}

void pes6_ml_dev_squad(pes6_ml_dev *r, int in_squad) {
    if (!r) return;
    if (in_squad && !r->joined) pes6_ml_dev_target(r, r->join);
    r->joined = in_squad != 0;
}

void pes6_ml_dev_transfer(pes6_ml_dev *r, int keeper, int in_squad, int other) {
    if (!r) return;
    if (in_squad && !r->own) {
        for (int i = 0; i < PES6_ML_STATS; i++)
            if (pes6_ml_dev_develops(i) && (i != PES6_ML_KEEPING || keeper)) r->acc[i] = (int16_t)clamp_acc(other);
        r->own = 1;
    }
    pes6_ml_dev_squad(r, in_squad);
}

static int double_week(int week) { return week == 43 || week == 1; }

void pes6_ml_dev_away_week(pes6_ml_dev *r, int keeper, int week, int free_agent) {
    if (!r || (free_agent && week != 15 && week != 36)) return;
    for (int i = 0; i < PES6_ML_STATS; i++) {
        if (i == PES6_ML_KEEPING && !keeper) continue;
        const int c = pes6_ml_dev_curve_at(r->curve, r->age, i);
        if (!c) continue;
        int step = c > 0 ? (int)(c / 44.0 + 0.5) : c / 44;
        if (!step) step = c > 0 ? 1 : -1;
        step *= free_agent ? 22 : double_week(week) ? 2 : 1;
        r->acc[i] = (int16_t)clamp_acc(r->acc[i] + step);
    }
}

#define HIST_IDS 8192
static int16_t g_hist[HIST_IDS][PES6_ML_HIST];
static uint8_t g_hist_n[HIST_IDS];

void pes6_ml_hist_push(uint32_t id, int points) {
    if (id >= HIST_IDS) return;
    if (g_hist_n[id] == PES6_ML_HIST)
        memmove(g_hist[id], g_hist[id] + 1, (PES6_ML_HIST - 1) * sizeof g_hist[id][0]);
    else g_hist_n[id]++;
    g_hist[id][g_hist_n[id] - 1] = (int16_t)(points < -32000 ? -32000 : points > 32000 ? 32000 : points);
}

int pes6_ml_hist(uint32_t id, const int16_t **out) {
    if (id >= HIST_IDS) return 0;
    if (out) *out = g_hist[id];
    return g_hist_n[id];
}

void pes6_ml_hist_clear(void) { memset(g_hist_n, 0, sizeof g_hist_n); }

/* "MLH1", then per player with samples: u16 id, u8 count, count x s16. */
static void hist_io(const char *io_root, int write) {
    char path[1024];
    snprintf(path, sizeof path, "%s/ml_hist.bin", io_root && *io_root ? io_root : ".");
    FILE *f = fopen(path, write ? "wb" : "rb");
    if (!f) return;
    char magic[4] = { 'M', 'L', 'H', '1' };
    if (write) {
        fwrite(magic, 1, 4, f);
        for (unsigned id = 0; id < HIST_IDS; id++) {
            const uint16_t k = (uint16_t)id;
            if (!g_hist_n[id]) continue;
            fwrite(&k, 2, 1, f);
            fwrite(&g_hist_n[id], 1, 1, f);
            fwrite(g_hist[id], 2, g_hist_n[id], f);
        }
    } else if (fread(magic, 1, 4, f) == 4 && !memcmp(magic, "MLH1", 4)) {
        uint16_t id;
        uint8_t n;
        while (fread(&id, 2, 1, f) == 1 && fread(&n, 1, 1, f) == 1 && id < HIST_IDS && n <= PES6_ML_HIST &&
               fread(g_hist[id], 2, n, f) == n)
            g_hist_n[id] = n;
    }
    fclose(f);
}

int pes6_ml_dev_exp(const pes6_ml_dev *r, int stat) {
    if (!r || !pes6_ml_dev_develops(stat)) return 0;
    return (r->acc[stat] % 100 + 100) % 100;
}

void pes6_ml_other_target(const pes6_ml_dev *r, int acc, int years, int week, int keeper,
                          uint8_t out[PES6_ML_STATS]) {
    if (!r || !out) return;
    const int now = curve_full(r->curve, r->age);
    for (int i = 0; i < PES6_ML_STATS; i++) {
        out[i] = r->base[i];
        if (!pes6_ml_dev_develops(i) || (i == PES6_ML_KEEPING && !keeper)) continue;
        int sv = acc;
        if (now < 0 && SLOW_DECLINE[i]) {   /* give back three quarters of the decline */
            for (int k = 1; k <= years; k++) {
                const int past = curve_full(r->curve, r->age - k);
                if (past < 0) sv += -past * 3 / 4;
            }
            sv += (-now * 3 / (4 * 44)) * week;
        }
        int v = r->base[i] + sv / 100;
        if (v >= 95) {
            v = r->base[i] < 95 ? (sv + r->base[i] * 100 - 9500 + 38200) / 400
                                : r->base[i] + (sv + 200) / 400;
        }
        out[i] = (uint8_t)clamp_stat(v);
    }
}

void pes6_ml_dev_match(pes6_ml_dev *r, int keeper, int rating, int won) {
    if (!r) return;
    uint8_t now[PES6_ML_STATS];
    pes6_ml_dev_target(r, now);

    /* His three best abilities that still can grow. */
    uint8_t best[PES6_ML_STATS] = { 0 };
    for (int n = 0; n < 3; n++) {
        int top = -1;
        for (int i = 0; i < PES6_ML_STATS; i++) {
            if (!pes6_ml_dev_develops(i) || (i == PES6_ML_KEEPING && !keeper)) continue;
            if (best[i] || now[i] >= 99) continue;
            if (top < 0 || now[i] > now[top]) top = i;
        }
        if (top >= 0) best[top] = 1;
    }
    const int score = rating >= 70 ? 3 : rating >= 65 ? 2 : rating >= 60 ? 1 : 0;

    for (int i = 0; i < PES6_ML_STATS; i++) {
        if (!pes6_ml_dev_develops(i) || (i == PES6_ML_KEEPING && !keeper)) continue;
        if (now[i] >= 99) continue;
        int bonus = rating ? best[i] + (won != 0) + score : 0;
        if (now[i] >= 95) bonus /= 4;
        r->acc[i] = (int16_t)clamp_acc(r->acc[i] + 10 + bonus);
    }
}


void pes6_ml_dev_week(pes6_ml_dev *r, int keeper, int week) {
    if (!r) return;
    /* The weeks with a league match on PS2's calendar (league_common 0x9C64B0): on those
     * the squad grows by playing, on the rest by its curve. */
    static const char MATCH_WEEKS[] = "111111111111111....11111111111.1.111.........";
    const int league = week >= 1 && week <= 45 && MATCH_WEEKS[week - 1] == '1';
    uint8_t now[PES6_ML_STATS];
    pes6_ml_dev_target(r, now);
    for (int i = 0; i < PES6_ML_STATS; i++) {
        if (i == PES6_ML_KEEPING && !keeper) continue;
        const int c = pes6_ml_dev_curve_at(r->curve, r->age, i);
        const double f = now[i] >= 95 ? 0.25 : 1.0;
        int acc = r->acc[i];
        if (c > 0 && now[i] < 99 && !league) {
            acc = (int)(acc + c / 44.0 * f + 0.5);
            if (double_week(week)) acc = (int)(acc + c / 44.0 * f + 0.5);
        } else if (c < 0 && now[i] > 1) {
            int step = -c / 44;             /* at least one hundredth */
            if (step < 1) step = 1;
            acc -= double_week(week) ? 2 * step : step;
        }
        r->acc[i] = (int16_t)clamp_acc(acc);
    }
}

int pes6_ml_other_week(int acc, int curve, int age, int week, int reborn) {
    const int c = curve_full(curve, age);
    if (!c) return acc;
    if (reborn) acc += 1;
    if (c > 0) {
        acc = (int)(acc + c / 44.0 + 0.5);
        if (double_week(week)) acc = (int)(acc + c / 44.0 + 0.5);
    } else {
        int step = -c / 44;
        if (step < 1) step = 1;
        acc -= double_week(week) ? 2 * step : step;
    }
    return clamp_acc(acc);
}

int pes6_ml_free_half(int acc, int curve, int age, int reborn) {
    const int c = curve_full(curve, age);
    if (!c) return acc;
    if (c > 0) {
        acc = (int)(acc + 22.0 * (c / 44.0 + 0.5));
    } else {
        int step = -c / 44;
        if (step < 1) step = 1;
        acc -= 22 * step;
    }
    return clamp_acc(reborn ? acc + 22 : acc);
}

int pes6_ml_dev_growth(const pes6_ml_dev *r) {
    if (!r) return 0;
    int n = 0;
    for (int i = 0; i < PES6_ML_STATS; i++) n += r->acc[i];
    return n / 100;
}

const int16_t *pes6_ml_dev_curve(int curve) {
    return CURVE[clamp_curve(curve)];
}

static void path_of(char *path, size_t cap, const char *io_root) {
    snprintf(path, cap, "%s/ml_dev.bin", io_root && *io_root ? io_root : ".");
}

#define MLD_REC_SIZE (4 + 4 + PES6_ML_STATS * 4)   /* 112 bytes */

int pes6_ml_dev_load(const char *io_root) {
    free(D.v);
    memset(&D, 0, sizeof D);
    memset(g_index, 0, sizeof g_index);
    g_week = 0;
    pes6_ml_hist_clear();
    hist_io(io_root, 0);
    char path[1024];
    g_full = 0;
    snprintf(path, sizeof path, "%s/ml_curves.bin", io_root && *io_root ? io_root : ".");
    FILE *c = fopen(path, "rb");
    if (c) {
        static int16_t all[PES6_ML_CURVES][PES6_ML_AGES];     /* little-endian, as the hosts */
        if (fread(all, 1, sizeof all, c) == sizeof all) {
            memcpy(CURVE, all, sizeof all);
            g_full = 1;
        }
        fclose(c);
    }
    path_of(path, sizeof path, io_root);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;                         /* no sidecar: empty, not an error */
    char magic[4];
    uint32_t n = 0;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "MLD6", 4) ||
        fread(&n, 4, 1, f) != 1 || n > 200000 || fread(&g_week, 4, 1, f) != 1) {
        fclose(f);
        return -1;
    }
    uint8_t buf[MLD_REC_SIZE];
    for (uint32_t i = 0; i < n; i++) {
        if (fread(buf, 1, sizeof buf, f) != sizeof buf) break;
        const uint32_t id = (uint32_t)buf[0] | (uint32_t)buf[1] << 8 |
                            (uint32_t)buf[2] << 16 | (uint32_t)buf[3] << 24;
        pes6_ml_dev *r = pes6_ml_dev_add(id, buf[4], buf[5], buf + 8);
        if (!r) continue;
        r->joined = buf[6] != 0;
        r->own = buf[7] != 0;
        memcpy(r->join, buf + 8 + PES6_ML_STATS * 3, PES6_ML_STATS);
        for (int k = 0; k < PES6_ML_STATS; k++) {
            const uint8_t *p = buf + 8 + PES6_ML_STATS + 2 * k;
            r->acc[k] = (int16_t)clamp_acc((int16_t)(p[0] | p[1] << 8));
        }
    }
    fclose(f);
    return 0;
}

int pes6_ml_dev_save(const char *io_root) {
    hist_io(io_root, 1);
    char path[1024], tmp[1024];
    path_of(path, sizeof path, io_root);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    uint32_t n = (uint32_t)D.n;
    if (fwrite("MLD6", 1, 4, f) != 4 || fwrite(&n, 4, 1, f) != 1 || fwrite(&g_week, 4, 1, f) != 1) {
        fclose(f);
        remove(tmp);
        return -1;
    }
    for (int i = 0; i < D.n; i++) {
        const pes6_ml_dev *r = &D.v[i];
        uint8_t buf[MLD_REC_SIZE];
        buf[0] = (uint8_t)r->id; buf[1] = (uint8_t)(r->id >> 8);
        buf[2] = (uint8_t)(r->id >> 16); buf[3] = (uint8_t)(r->id >> 24);
        buf[4] = r->age;
        buf[5] = r->curve;
        buf[6] = r->joined;
        buf[7] = r->own;
        memcpy(buf + 8 + PES6_ML_STATS * 3, r->join, PES6_ML_STATS);
        memcpy(buf + 8, r->base, PES6_ML_STATS);
        for (int k = 0; k < PES6_ML_STATS; k++) {
            buf[8 + PES6_ML_STATS + 2 * k] = (uint8_t)r->acc[k];
            buf[8 + PES6_ML_STATS + 2 * k + 1] = (uint8_t)((uint16_t)r->acc[k] >> 8);
        }
        if (fwrite(buf, 1, sizeof buf, f) != sizeof buf) {
            fclose(f);
            remove(tmp);
            return -1;
        }
    }
    if (fclose(f) != 0) {
        remove(tmp);
        return -1;
    }
    remove(path);
    return rename(tmp, path) == 0 ? 0 : -1;
}
