/* PES6PORT — Master League player development (see ml_dev.h, docs/50). */
#include "ml_dev.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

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
static int g_week, g_train_week;
static void dev_reset_state(void);

int  pes6_ml_dev_last_week(void) { return g_week; }
void pes6_ml_dev_set_week(int week) { g_week = week; }
int  pes6_ml_dev_train_week(void) { return g_train_week; }
void pes6_ml_dev_set_train_week(int week) { g_train_week = week < 0 ? 0 : week; }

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

/* PS2 0xB7D4E0 groups translated to the PES6 database order used by attr[]/base[].
 * The bytes there are the 23 internal indices; AF52B0 maps them to DB offsets +2..+0x1B. */
static const uint32_t TRAIN_MASK[PES6_ML_TRAIN_CATS] = {
    0u,                                             /* 0 Descanso */
    (1u << 0) | (1u << 14) | (1u << 15) | (1u << 16), /* 1 Disparo */
    (1u << 8) | (1u << 9),                          /* 2 Regate */
    (1u << 10) | (1u << 11) | (1u << 12) | (1u << 13), /* 3 Pase */
    (1u << 1),                                      /* 4 Defensa */
    (1u << 17) | (1u << 18),                        /* 5 Tiro libre */
    (1u << 19) | (1u << 20),                        /* 6 Cabezazo */
    (1u << 2),                                      /* 7 Estabilidad */
    (1u << 4) | (1u << 5),                          /* 8 Velocidad */
    (1u << 3) | (1u << 6),                          /* 9 Resistencia */
    (1u << 25) | (1u << 6),                         /* 10 Portero */
    (1u << 21),                                     /* 11 Trabajo en equipo */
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

void pes6_ml_dev_transfer(pes6_ml_dev *r, int keeper, int in_squad, int *other,
                          const uint8_t live[PES6_ML_STATS]) {
    if (!r || !other || !in_squad == !r->joined) return;
    if (in_squad) {
        for (int i = 0; i < PES6_ML_STATS; i++) {
            if (!pes6_ml_dev_develops(i)) continue;
            int acc = (live[i] - r->base[i]) * 100;
            if ((i != PES6_ML_KEEPING || keeper) && live[i] < 95) acc += *other % 100;
            r->acc[i] = (int16_t)clamp_acc(acc);
        }
    } else {
        uint8_t now[PES6_ML_STATS];
        pes6_ml_dev_target(r, now);
        int sum = 0;
        for (int i = 0; i < PES6_ML_STATS; i++)
            if (pes6_ml_dev_develops(i)) sum += now[i] - r->join[i];
        *other = clamp_acc(*other + sum * 100 / (keeper ? 23 : 22));
    }
    pes6_ml_dev_squad(r, in_squad);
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

static pes6_ml_dev_row g_last[PES6_ML_LAST_MAX];
static int g_last_n;
static char g_io_root[1024], g_save_path[1024];
static int g_legacy;            /* old <root>/ml_dev.bin + ml_hist.bin loaded, pending migration */

void pes6_ml_last_set(const pes6_ml_dev_row *rows, int n) {
    if (n < 0) n = 0;
    if (n > PES6_ML_LAST_MAX) n = PES6_ML_LAST_MAX;
    if (n && rows) memcpy(g_last, rows, (size_t)n * sizeof g_last[0]);
    g_last_n = rows ? n : 0;
}

int pes6_ml_last_get(pes6_ml_dev_row *out, int max) {
    int n = g_last_n < max ? g_last_n : max;
    if (n > 0 && out) memcpy(out, g_last, (size_t)n * sizeof g_last[0]);
    return n;
}

void pes6_ml_last_clear(void) { g_last_n = 0; }

/* Legacy "MLH1" sidecar (<root>/ml_hist.bin): read once for migration; never written now. */
static int hist_legacy_read(const char *io_root) {
    char path[1024];
    snprintf(path, sizeof path, "%s/ml_hist.bin", io_root && *io_root ? io_root : ".");
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char magic[4];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "MLH1", 4)) { fclose(f); return 0; }
    uint16_t id;
    uint8_t n;
    int got = 0;
    while (fread(&id, 2, 1, f) == 1 && fread(&n, 1, 1, f) == 1 && id < HIST_IDS && n <= PES6_ML_HIST &&
           fread(g_hist[id], 2, n, f) == n) { g_hist_n[id] = n; got = 1; }
    fclose(f);
    return got;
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

void pes6_ml_dev_match(pes6_ml_dev *r, int keeper, int rating, int won, int week) {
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
        int acc = r->acc[i];
        /* AF5910: on states 0x1C/0x20 (official ML matches) adds the curve growth of a
         * week too, then the match bonus. Week 1 counts the curve twice on PS2 as well. */
        const int c = pes6_ml_dev_curve_at(r->curve, r->age, i);
        if (c > 0) {
            const double f = now[i] >= 95 ? 0.25 : 1.0;
            double raw = (c / 44.0) * f;
            const int s18 = r->base[i] * 100 + ((acc % 100 + 100) % 100) + (int)raw;
            if (s18 >= 9901) raw -= (s18 - 9900);
            const int gain = (int)(raw + 0.5);
            acc += gain;
            if (week == 1) acc += gain;
        }
        int bonus = rating ? best[i] + (won != 0) + score : 0;
        if (now[i] >= 95) bonus /= 4;
        r->acc[i] = (int16_t)clamp_acc(acc + 10 + bonus);
    }
}


static int double_week(int week) { return week == 43 || week == 1; }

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

/* PS2 0xAF2250: index (age - 17) where the curve first enters a negative segment. */
static int curve_decline_index(int curve) {
    const int16_t *c = CURVE[clamp_curve(curve)];
    int in_decline = 0, idx = 0;
    for (int i = 0; i < PES6_ML_AGES; i++) {
        if (c[i] < 0 && !in_decline) { in_decline = 1; idx = i; }
        if (c[i] > 0 && in_decline) in_decline = 0;
    }
    return idx;
}

/* PS2 0xAF1F50: base value of one ability for a player reborn at 17. */
int pes6_ml_dev_reborn_stat(const pes6_ml_dev *r, int stat, int keeper) {
    if (!r || stat < 0 || stat >= PES6_ML_STATS) return 0;
    const int orig = r->base[stat];
    if (!pes6_ml_dev_develops(stat)) return orig;
    if (stat == PES6_ML_KEEPING && !keeper) return orig;
    if (r->id >= 4597u && r->id <= 4773u) return orig;   /* PS2 forces 17: unchanged */
    const int age = r->age;
    if (age < 18 || orig < 16) return orig;
    const int delta = (age - PES6_ML_CURVE_AGE) - curve_decline_index(r->curve);
    if (delta == 0) {
        int v = orig - 15;
        return v < 10 ? 10 : v;
    }
    int sum = 0;
    if (delta > 0) {
        for (int j = delta; j > 0; j--) {
            int v = pes6_ml_dev_curve_at(r->curve, age - j, stat);
            if (v < 1) v = -v;
            sum += v;
        }
    } else {
        int a = age;
        for (int k = 0; k < -delta; k++) {
            sum += pes6_ml_dev_curve_at(r->curve, a, stat);
            a++;
        }
    }
    int v = orig;
    if (sum != 0) v += sum / 100;        /* signed C division, as the MIPS code */
    if (v > 99) v = 99;
    if (v < 16) return orig;
    v = (v - 15) & 0xff;
    return v < 10 ? 10 : v;
}

void pes6_ml_dev_reborn(pes6_ml_dev *r, int keeper) {
    if (!r) return;
    uint8_t nb[PES6_ML_STATS];
    for (int i = 0; i < PES6_ML_STATS; i++)
        nb[i] = (uint8_t)pes6_ml_dev_reborn_stat(r, i, keeper);
    memcpy(r->base, nb, sizeof nb);
    memset(r->acc, 0, sizeof r->acc);
    if (r->joined) memcpy(r->join, nb, sizeof r->join);
    r->age = PES6_ML_CURVE_AGE;
}

void pes6_ml_dev_rest(pes6_ml_dev *r, int keeper) {
    (void)keeper;   /* PS2 AF46E0 adds to all 23 record entries, Goalkeeping included */
    if (!r) return;
    for (int i = 0; i < PES6_ML_STATS; i++) {
        if (!pes6_ml_dev_develops(i)) continue;
        r->acc[i] = (int16_t)clamp_acc((int)r->acc[i] + 2);
    }
}

uint32_t pes6_ml_dev_train_mask(int category) {
    return category >= 0 && category < PES6_ML_TRAIN_CATS ? TRAIN_MASK[category] : 0u;
}

void pes6_ml_dev_fatigue_add(pes6_ml_dev *r, int amount) {
    if (!r || amount <= 0) return;
    int v = (int)r->fatigue + amount;
    r->fatigue = (uint8_t)(v > PES6_ML_FATIGUE_MAX ? PES6_ML_FATIGUE_MAX : v);
}

/* PS2 0x94CFE0 / PSP 0x08D691C0 rest recovery:
 *  - rest stage 3 (card +3 bits 5..7) skips even the random draw and subtracts 0.
 *  - team_flag 0 (0x225B20==0): rand(0x14)+0x1E = 30..49.
 *  - team_flag 1: phase 0..3 -> 99, 4..5 -> 80, 6 -> 70, other -> 0.
 *  - stage 1 halves it, stage 2 quarters it; subtract with floor 0. */
void pes6_ml_dev_fatigue_rest_variant(pes6_ml_dev *r, int team_flag, int phase) {
    if (!r || r->rest == 3) return;
    unsigned amount;
    if (!team_flag) {
        amount = pes6_ml_dev_rng(0x14) + 0x1Eu;
    } else {
        switch (phase) {
        case 0: case 1: case 2: case 3: amount = 99; break;
        case 4: case 5: amount = 80; break;
        case 6: amount = 70; break;
        default: amount = 0; break;
        }
    }
    if (r->rest == 1) amount >>= 1;
    else if (r->rest == 2) amount >>= 2;
    r->fatigue = (uint8_t)(r->fatigue > amount ? r->fatigue - amount : 0);
}

void pes6_ml_dev_fatigue_rest(pes6_ml_dev *r) {
    pes6_ml_dev_fatigue_rest_variant(r, 1, 3);
}

/* PSP 0x8820554 rand_below: same xorshift as 0x151EA0, float [0,n). */
uint32_t pes6_ml_dev_psp_rng(uint32_t *state, uint32_t n) {
    if (!state || !n) return 0;
    uint32_t s = *state;
    s ^= s << 17;
    s ^= s >> 15;
    *state = s;
    const float f = (float)n * ((float)s * 2.3283064365386963e-10f);
    float v = f;
    if (v >= 2147483648.0f) v -= 2147483648.0f;
    uint32_t r = (uint32_t)(int)v & 0xFFFFu;
    if (r >= n) r = (n - 1u) & 0xFFFFu;
    return r;
}

/* PS2 0x94D930 / PSP 0x08D69A68. */
int pes6_ml_dev_cond_pct(int fatigue, int enabled, uint32_t *psp_state) {
    if (!enabled) return 100;
    if (fatigue < 0) fatigue = 0;
    if (fatigue > PES6_ML_FATIGUE_MAX) fatigue = PES6_ML_FATIGUE_MAX;
    unsigned v;
    if (fatigue < 5) v = 100;
    else if (fatigue < 10) v = pes6_ml_dev_psp_rng(psp_state, (uint32_t)(10 - fatigue)) + 0x5Au;
    else if (fatigue < 20)
        v = (pes6_ml_dev_psp_rng(psp_state, (uint32_t)(20 - fatigue)) * 0x1Eu) / 0x14u + 0x46u;
    else if (fatigue < 40)
        v = (pes6_ml_dev_psp_rng(psp_state, (uint32_t)(40 - fatigue)) * 0x1Eu) / 0x14u + 0x32u;
    else if (fatigue < 60)
        v = (pes6_ml_dev_psp_rng(psp_state, (uint32_t)(60 - fatigue)) * 0x1Eu) / 0x14u + 0x1Eu;
    else if (fatigue < 80)
        v = (pes6_ml_dev_psp_rng(psp_state, (uint32_t)(80 - fatigue)) * 0x1Eu) / 0x14u + 10u;
    else
        v = (pes6_ml_dev_psp_rng(psp_state, (uint32_t)(100 - fatigue)) * 0x1Eu) / 0x14u + 1u;
    if (v >= 101) v = 100;
    return (int)((v * 40u) / 100u) + 60;
}

void pes6_ml_dev_train_adjust(pes6_ml_dev *r, int keeper, int active) {
    (void)keeper;   /* PS2 AF4440 has no keeper filter either */
    if (!r || !active) return;
    const uint32_t mask = pes6_ml_dev_train_mask(r->cat);
    for (int i = 0; i < PES6_ML_STATS; i++) {
        if (!pes6_ml_dev_develops(i) || !(mask & (1u << i))) continue;
        r->acc[i] = (int16_t)clamp_acc((int)r->acc[i] + 8);
    }
}

void pes6_ml_dev_train_auto(pes6_ml_dev *r, int keeper, int active, int team_flag, int phase) {
    if (!r) return;
    if (!active) {
        r->rest = 0;
        pes6_ml_dev_fatigue_rest_variant(r, team_flag, phase);
        return;
    }
    pes6_ml_dev_rest(r, keeper);
    pes6_ml_dev_fatigue_add(r, PES6_ML_FATIGUE_STEP);
}

void pes6_ml_dev_train_adjust_menu(pes6_ml_dev *r, int keeper, int active,
                                   int team_flag, int phase) {
    if (!r) return;
    if (!active || r->cat == PES6_ML_TRAIN_REST || r->cat >= PES6_ML_TRAIN_CATS) {
        r->rest = 0;
        pes6_ml_dev_fatigue_rest_variant(r, team_flag, phase);
        return;
    }
    pes6_ml_dev_train_adjust(r, keeper, 1);
    pes6_ml_dev_fatigue_add(r, PES6_ML_FATIGUE_STEP);
}

void pes6_ml_dev_train_full_rest(pes6_ml_dev *r, int team_flag, int phase) {
    if (!r) return;
    r->rest = 7;                       /* PS2 B68D70: ficha[3] bits 5-7 = 7 */
    pes6_ml_dev_fatigue_rest_variant(r, team_flag, phase);
}

void pes6_ml_dev_reset(void) { dev_reset_state(); }

/* PS2 0x94B400 / 0x277360, PSP 0x08D676B8: tables at PS2 0x3AB720/0x3AB6D0 and PSP
 * 0x089C413C/0x089C40F4 (identical). The product is truncated to int before the compare. */
static const float ML_COND_FACTOR[31] = {
    0.9f, 0.9f, 0.9f, 0.9f, 1.2f, 1.2f, 0.9f, 0.9f, 1.0f, 1.0f, 1.8f, 1.8f,
    1.1f, 1.1f, 1.1f, 1.1f, 1.1f, 1.1f, 1.1f, 1.1f, 1.0f, 1.0f, 0.9f, 0.9f,
    1.0f, 1.0f, 0.9f, 0.9f, 1.0f, 0.9f, 0.9f,
};
static const uint16_t ML_COND_TABLE[36] = {
    0, 0, 0, 2, 5, 10,
    0, 0, 0, 2, 5, 10,
    0, 0, 0, 5, 15, 30,
    0, 0, 0, 7, 20, 60,
    0, 0, 0, 10, 30, 90,
    0, 0, 0, 30, 90, 180,
};

int pes6_ml_dev_cond_class(unsigned c0, unsigned c1, unsigned c2) {
    if (c2 == 2) return 0;             /* 0x277210 / 0x088E12A0 */
    if (c0 >= 31 || c1 >= 6 || c2 >= 6) return 0;
    const float product = ML_COND_FACTOR[c0] * (float)ML_COND_TABLE[c1 * 6 + c2];
    const int v = (int)product;
    if (v == 0) return 0;
    return v < 0x15 ? 1 : 2;
}

/* PS2 0x151EA0: xorshift and float scaling to [0, n) (same sequence as weather's). */
static uint32_t g_rng = 0x2545F491u;

void pes6_ml_dev_rng_seed(uint32_t seed) { g_rng = seed ? seed : 0x2545F491u; }

uint32_t pes6_ml_dev_rng(uint32_t n) {
    if (!n) return 0;
    g_rng ^= g_rng << 17;
    g_rng ^= g_rng >> 15;
    float v = (float)n * (float)g_rng * 2.3283064e-10f;
    if (v >= 2147483648.0f) v -= 2147483648.0f;
    uint32_t r = (uint32_t)(int)v & 0xFFFFu;
    if (r >= n) r = (n - 1u) & 0xFFFFu;
    return r;
}

int pes6_ml_dev_injury_days(int fatigue, int db_bits, int week) {
    int roll = (int)pes6_ml_dev_rng(100);
    if (db_bits == 2) roll -= 10;      /* PS2 0x970870 + 0x1C bits 6-7 */
    else if (db_bits == 1) roll -= 5;
    if (roll >= fatigue - 0x3C) return 0;
    if (week >= PES6_ML_INJURY_LAST_WEEK) return 0;
    const int u = (int)pes6_ml_dev_rng(100);
    const int remain = PES6_ML_INJURY_LAST_WEEK - week;
    if (remain < 4) return remain < 2 ? 0 : PES6_ML_INJURY_SHORT_DAYS;
    return u < 0x50 ? PES6_ML_INJURY_SHORT_DAYS : PES6_ML_INJURY_LONG_DAYS;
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

static void dev_reset_state(void) {
    free(D.v);
    memset(&D, 0, sizeof D);
    memset(g_index, 0, sizeof g_index);
    g_week = 0;
    g_train_week = 0;
    pes6_ml_hist_clear();
    g_last_n = 0;
}

#define MLD_REC_SIZE (4 + 4 + PES6_ML_STATS * 4)   /* 112 bytes */
#define ML_SAVE_BASE 0xC3C00L                      /* Master League DATA.BIN (801792 bytes) */

static int dev_add_record(const uint8_t *buf) {
    const uint32_t id = (uint32_t)buf[0] | (uint32_t)buf[1] << 8 |
                        (uint32_t)buf[2] << 16 | (uint32_t)buf[3] << 24;
    pes6_ml_dev *r = pes6_ml_dev_add(id, buf[4], buf[5], buf + 8);
    if (!r) return -1;
    r->joined = buf[6] != 0;
    memcpy(r->join, buf + 8 + PES6_ML_STATS * 3, PES6_ML_STATS);
    for (int k = 0; k < PES6_ML_STATS; k++) {
        const uint8_t *p = buf + 8 + PES6_ML_STATS + 2 * k;
        r->acc[k] = (int16_t)clamp_acc((int16_t)(p[0] | p[1] << 8));
    }
    return 0;
}

/* ---- footer inside the Master League DATA.BIN ("MLD7") -------------------- */

typedef struct { uint8_t *p; size_t n, cap; int ok; } wbuf;

static int wb_need(wbuf *b, size_t k) {
    if (!b->ok) return 0;
    if (b->n + k <= b->cap) return 1;
    size_t c = b->cap ? b->cap : 4096;
    while (c < b->n + k) c *= 2;
    uint8_t *q = realloc(b->p, c);
    if (!q) { b->ok = 0; return 0; }
    b->p = q;
    b->cap = c;
    return 1;
}
static void wb_bytes(wbuf *b, const void *p, size_t k) {
    if (!wb_need(b, k)) return;
    memcpy(b->p + b->n, p, k);
    b->n += k;
}
static void wb_u8(wbuf *b, uint32_t v) { uint8_t x = (uint8_t)v; wb_bytes(b, &x, 1); }
static void wb_u16(wbuf *b, uint32_t v) { uint8_t x[2] = { (uint8_t)v, (uint8_t)(v >> 8) }; wb_bytes(b, x, 2); }
static void wb_u32(wbuf *b, uint32_t v) {
    uint8_t x[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    wb_bytes(b, x, 4);
}

typedef struct { const uint8_t *p; size_t n, off; int ok; } rbuf;
static uint32_t rb_u8(rbuf *b) {
    if (b->off + 1 > b->n) { b->ok = 0; return 0; }
    return b->p[b->off++];
}
static uint32_t rb_u16(rbuf *b) {
    if (b->off + 2 > b->n) { b->ok = 0; return 0; }
    const uint32_t v = (uint32_t)b->p[b->off] | (uint32_t)b->p[b->off + 1] << 8;
    b->off += 2;
    return v;
}
static uint32_t rb_u32(rbuf *b) {
    if (b->off + 4 > b->n) { b->ok = 0; return 0; }
    const uint32_t v = (uint32_t)b->p[b->off] | (uint32_t)b->p[b->off + 1] << 8 |
                       (uint32_t)b->p[b->off + 2] << 16 | (uint32_t)b->p[b->off + 3] << 24;
    b->off += 4;
    return v;
}
static void rb_bytes(rbuf *b, void *out, size_t k) {
    if (b->off + k > b->n) { b->ok = 0; if (out) memset(out, 0, k); return; }
    if (out) memcpy(out, b->p + b->off, k);
    b->off += k;
}

static uint32_t fnv32(const uint8_t *p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static uint8_t *payload_build(size_t *out_len) {
    wbuf b = { 0 };
    b.ok = 1;
    wb_bytes(&b, "MLP4", 4);
    wb_u32(&b, (uint32_t)g_week);
    wb_u8(&b, (uint32_t)g_train_week);
    wb_u32(&b, (uint32_t)D.n);
    for (int i = 0; i < D.n; i++) {
        const pes6_ml_dev *r = &D.v[i];
        wb_u32(&b, r->id);
        wb_u8(&b, r->age); wb_u8(&b, r->curve); wb_u8(&b, r->joined); wb_u8(&b, 0);
        wb_bytes(&b, r->base, PES6_ML_STATS);
        for (int k = 0; k < PES6_ML_STATS; k++) wb_u16(&b, (uint16_t)r->acc[k]);
        wb_bytes(&b, r->join, PES6_ML_STATS);
        wb_u8(&b, r->cat);
        wb_u8(&b, r->fatigue);
        wb_u8(&b, r->rest);
    }
    uint32_t nh = 0;
    for (unsigned id = 0; id < HIST_IDS; id++) if (g_hist_n[id]) nh++;
    wb_u32(&b, nh);
    for (unsigned id = 0; id < HIST_IDS; id++) {
        const uint8_t n = g_hist_n[id];
        if (!n) continue;
        wb_u16(&b, id);
        wb_u8(&b, n);
        for (int k = 0; k < n; k++) wb_u16(&b, (uint16_t)g_hist[id][k]);
    }
    wb_u32(&b, (uint32_t)g_last_n);
    for (int i = 0; i < g_last_n; i++) {
        const pes6_ml_dev_row *r = &g_last[i];
        char nm[20];
        memset(nm, 0, sizeof nm);
        if (r->name[0]) memcpy(nm, r->name, sizeof nm);
        wb_u32(&b, r->id);
        wb_u8(&b, r->age); wb_u8(&b, r->curve); wb_u8(&b, r->pos); wb_u8(&b, r->rating);
        wb_u16(&b, (uint16_t)r->gain);
        wb_bytes(&b, r->stats, PES6_ML_STATS);
        wb_bytes(&b, r->exp, PES6_ML_STATS);
        wb_bytes(&b, nm, sizeof nm);
    }
    if (!b.ok) { free(b.p); return NULL; }
    *out_len = b.n;
    return b.p;
}

static int payload_apply(const uint8_t *data, size_t len) {
    rbuf b = { data, len, 0, 1 };
    char magic[4];
    rb_bytes(&b, magic, 4);
    if (!b.ok || (memcmp(magic, "MLP1", 4) && memcmp(magic, "MLP2", 4) &&
                  memcmp(magic, "MLP3", 4) && memcmp(magic, "MLP4", 4)))
        return -1;
    const int v2 = magic[3] != '1';                 /* records carry cat + fatigue */
    const int v3 = magic[3] == '3' || magic[3] == '4'; /* header carries train_week */
    const int v4 = magic[3] == '4';                 /* records carry rest flags */
    dev_reset_state();
    g_week = (int)rb_u32(&b);
    if (v3) g_train_week = (int)rb_u8(&b);
    const uint32_t nd = rb_u32(&b);
    if (!b.ok || nd > 200000) goto fail;
    for (uint32_t i = 0; i < nd; i++) {
        const uint32_t id = rb_u32(&b);
        const uint8_t age = (uint8_t)rb_u8(&b), curve = (uint8_t)rb_u8(&b);
        const uint8_t joined = (uint8_t)rb_u8(&b);
        (void)rb_u8(&b);
        uint8_t base[PES6_ML_STATS], join[PES6_ML_STATS];
        int16_t acc[PES6_ML_STATS];
        rb_bytes(&b, base, sizeof base);
        for (int k = 0; k < PES6_ML_STATS; k++)
            acc[k] = (int16_t)clamp_acc((int16_t)rb_u16(&b));
        rb_bytes(&b, join, sizeof join);
        uint8_t cat = 0, fatigue = 0, rest = 0;
        if (v2) {
            cat = (uint8_t)rb_u8(&b);
            fatigue = (uint8_t)rb_u8(&b);
            if (v4) rest = (uint8_t)rb_u8(&b);
        }
        if (!b.ok) goto fail;
        pes6_ml_dev *r = pes6_ml_dev_add(id, age, curve, base);
        if (!r) goto fail;
        r->joined = joined != 0;
        memcpy(r->join, join, sizeof r->join);
        for (int k = 0; k < PES6_ML_STATS; k++) r->acc[k] = acc[k];
        r->cat = cat < PES6_ML_TRAIN_CATS ? cat : 0;
        r->fatigue = fatigue > PES6_ML_FATIGUE_MAX ? PES6_ML_FATIGUE_MAX : fatigue;
        r->rest = rest > 7 ? 7 : rest;
    }
    const uint32_t nh = rb_u32(&b);
    if (!b.ok || nh > HIST_IDS) goto fail;
    for (uint32_t i = 0; i < nh; i++) {
        const uint32_t id = rb_u16(&b);
        const uint32_t n = rb_u8(&b);
        if (!b.ok || id >= HIST_IDS || n > PES6_ML_HIST) goto fail;
        for (uint32_t k = 0; k < n; k++) g_hist[id][k] = (int16_t)rb_u16(&b);
        if (!b.ok) goto fail;
        g_hist_n[id] = (uint8_t)n;
    }
    const uint32_t nl = rb_u32(&b);
    if (!b.ok || nl > PES6_ML_LAST_MAX) goto fail;
    for (uint32_t i = 0; i < nl; i++) {
        pes6_ml_dev_row *r = &g_last[i];
        memset(r, 0, sizeof *r);
        r->id = rb_u32(&b);
        r->age = (uint8_t)rb_u8(&b); r->curve = (uint8_t)rb_u8(&b);
        r->pos = (uint8_t)rb_u8(&b); r->rating = (uint8_t)rb_u8(&b);
        r->gain = (int16_t)rb_u16(&b);
        rb_bytes(&b, r->stats, PES6_ML_STATS);
        rb_bytes(&b, r->exp, PES6_ML_STATS);
        rb_bytes(&b, r->name, 20);
        if (!b.ok) goto fail;
        r->name[19] = 0;
    }
    g_last_n = (int)nl;
    if (!b.ok) goto fail;
    return 0;
fail:
    dev_reset_state();
    return -1;
}

static int footer_write(const char *save_path) {
    size_t raw_len = 0;
    uint8_t *raw = payload_build(&raw_len);
    if (!raw) { fprintf(stderr, "[ml_dev] footer: payload_build failed\n"); return -1; }
    uLongf comp_len = compressBound((uLong)raw_len);
    uint8_t *pl = malloc(comp_len ? comp_len : 1);
    if (!pl || compress2(pl, &comp_len, raw, (uLong)raw_len, 6) != Z_OK) {
        free(raw); free(pl);
        fprintf(stderr, "[ml_dev] footer: compression failed\n");
        return -1;
    }
    free(raw);
    const size_t len = (size_t)comp_len;
    FILE *f = fopen(save_path, "r+b");
    if (!f) { fprintf(stderr, "[ml_dev] footer: cannot open %s\n", save_path); free(pl); return -1; }
    fseek(f, 0, SEEK_END);
    const long sz = ftell(f);
    long base = sz;
    if (sz >= 20) {
        uint8_t tr[20];
        if (fseek(f, sz - 20, SEEK_SET) == 0 && fread(tr, 1, 20, f) == 20 && !memcmp(tr + 16, "MLD7", 4)) {
            const uint32_t b = (uint32_t)tr[4] | (uint32_t)tr[5] << 8 | (uint32_t)tr[6] << 16 | (uint32_t)tr[7] << 24;
            if (b <= (uint32_t)sz) base = (long)b;
        }
    }
    uint8_t tr[20];
    const uint32_t l32 = (uint32_t)len, b32 = (uint32_t)base, r32 = (uint32_t)raw_len, h32 = fnv32(pl, len);
    tr[0] = (uint8_t)l32; tr[1] = (uint8_t)(l32 >> 8); tr[2] = (uint8_t)(l32 >> 16); tr[3] = (uint8_t)(l32 >> 24);
    tr[4] = (uint8_t)b32; tr[5] = (uint8_t)(b32 >> 8); tr[6] = (uint8_t)(b32 >> 16); tr[7] = (uint8_t)(b32 >> 24);
    tr[8] = (uint8_t)r32; tr[9] = (uint8_t)(r32 >> 8); tr[10] = (uint8_t)(r32 >> 16); tr[11] = (uint8_t)(r32 >> 24);
    tr[12] = (uint8_t)h32; tr[13] = (uint8_t)(h32 >> 8); tr[14] = (uint8_t)(h32 >> 16); tr[15] = (uint8_t)(h32 >> 24);
    memcpy(tr + 16, "MLD7", 4);
    int ok = fseek(f, base, SEEK_SET) == 0 && fwrite(pl, 1, len, f) == len && fwrite(tr, 1, 20, f) == 20;
    if (ok) {
        fflush(f);
        const int fd = fileno(f);
        if (fd >= 0 && ftruncate(fd, (off_t)(base + (long)len + 20)) != 0) ok = 0;
    }
    fclose(f);
    if (!ok) fprintf(stderr, "[ml_dev] footer: write failed on %s (base %ld, %zu bytes)\n", save_path, base, len);
    else if (getenv("PES6_ML_DEV_LOG"))
        fprintf(stderr, "[ml_dev] save %s: footer %zu bytes (raw %zu, base %ld)\n", save_path, len, raw_len, base);
    free(pl);
    return ok ? 0 : -1;
}

static int footer_read(const char *save_path, int *found) {
    *found = 0;
    FILE *f = fopen(save_path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    const long sz = ftell(f);
    if (sz < 20) { fclose(f); return 0; }
    uint8_t tr[20];
    if (fseek(f, sz - 20, SEEK_SET) != 0 || fread(tr, 1, 20, f) != 20 || memcmp(tr + 16, "MLD7", 4)) {
        fclose(f);
        return 0;
    }
    const uint32_t len = (uint32_t)tr[0] | (uint32_t)tr[1] << 8 | (uint32_t)tr[2] << 16 | (uint32_t)tr[3] << 24;
    const uint32_t base = (uint32_t)tr[4] | (uint32_t)tr[5] << 8 | (uint32_t)tr[6] << 16 | (uint32_t)tr[7] << 24;
    const uint32_t raw_len = (uint32_t)tr[8] | (uint32_t)tr[9] << 8 | (uint32_t)tr[10] << 16 | (uint32_t)tr[11] << 24;
    const uint32_t sum = (uint32_t)tr[12] | (uint32_t)tr[13] << 8 | (uint32_t)tr[14] << 16 | (uint32_t)tr[15] << 24;
    if (base > (uint32_t)sz || len > 4u * 1024u * 1024u || raw_len > 16u * 1024u * 1024u ||
        (uint64_t)base + 20u + (uint64_t)len != (uint64_t)sz) { fclose(f); return 0; }
    uint8_t *pl = malloc(len ? len : 1), *raw = malloc(raw_len ? raw_len : 1);
    if (!pl || !raw) { free(pl); free(raw); fclose(f); return -1; }
    if (fseek(f, (long)base, SEEK_SET) != 0 || fread(pl, 1, len, f) != len) { free(pl); free(raw); fclose(f); return -1; }
    fclose(f);
    if (fnv32(pl, len) != sum) { free(pl); free(raw); return -1; }
    uLongf out_len = (uLongf)raw_len;
    const int zr = uncompress(raw, &out_len, pl, (uLong)len);
    free(pl);
    if (zr != Z_OK || out_len != raw_len) { free(raw); return -1; }
    const int rc = payload_apply(raw, raw_len);
    free(raw);
    if (rc == 0) *found = 1;
    return rc;
}

static void legacy_remove(void) {
    if (!g_io_root[0]) return;
    char p[1100];
    snprintf(p, sizeof p, "%s/ml_dev.bin", g_io_root);
    remove(p);
    snprintf(p, sizeof p, "%s/ml_hist.bin", g_io_root);
    remove(p);
}

void pes6_ml_dev_on_savedata(int kind, const char *path, uint32_t result) {
    if (!path || !*path) return;
    if (kind == 0) {                                  /* load */
        if (result != 0) return;
        int found = 0;
        if (footer_read(path, &found) == 0 && found) {
            snprintf(g_save_path, sizeof g_save_path, "%s", path);
            g_legacy = 0;
            legacy_remove();
            return;
        }
        struct stat st;
        if (stat(path, &st) == 0 && st.st_size == ML_SAVE_BASE) {
            if (g_legacy) {                           /* migrate old root sidecars into this save */
                snprintf(g_save_path, sizeof g_save_path, "%s", path);
                if (footer_write(path) == 0) { legacy_remove(); g_legacy = 0; }
            } else {                                  /* a different / new career: no bleed */
                dev_reset_state();
                snprintf(g_save_path, sizeof g_save_path, "%s", path);
            }
        }
    } else if (kind == 1) {                           /* save just written by the game */
        if (result != 0) return;
        struct stat st;
        if (stat(path, &st) == 0 && st.st_size == ML_SAVE_BASE) {
            snprintf(g_save_path, sizeof g_save_path, "%s", path);
            if (footer_write(path) == 0) { legacy_remove(); g_legacy = 0; }
        }
    } else if (kind == 2) {                           /* delete */
        if (!strcmp(path, g_save_path)) g_save_path[0] = 0;
    }
}

static int dev_legacy_read(const char *io_root) {
    char path[1024];
    snprintf(path, sizeof path, "%s/ml_dev.bin", io_root && *io_root ? io_root : ".");
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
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
        dev_add_record(buf);
    }
    fclose(f);
    return 1;
}

int pes6_ml_dev_load(const char *io_root) {
    snprintf(g_io_root, sizeof g_io_root, "%s", io_root && *io_root ? io_root : ".");
    g_save_path[0] = 0;
    g_legacy = 0;
    dev_reset_state();
    char path[1024];
    g_full = 0;
    snprintf(path, sizeof path, "%s/ml_curves.bin", g_io_root);
    FILE *c = fopen(path, "rb");
    if (c) {
        static int16_t all[PES6_ML_CURVES][PES6_ML_AGES];     /* little-endian, as the hosts */
        if (fread(all, 1, sizeof all, c) == sizeof all) {
            memcpy(CURVE, all, sizeof all);
            g_full = 1;
        }
        fclose(c);
    }
    int legacy = 0;
    if (hist_legacy_read(g_io_root)) legacy = 1;
    const int dr = dev_legacy_read(g_io_root);
    if (dr > 0) legacy = 1;
    g_legacy = legacy;
    return dr < 0 ? -1 : 0;
}

int pes6_ml_dev_save(const char *io_root) {
    (void)io_root;
    if (!g_save_path[0]) return 0;            /* the game has not loaded/saved the ML file yet */
    const int rc = footer_write(g_save_path);
    if (rc == 0) { legacy_remove(); g_legacy = 0; }
    return rc;
}
