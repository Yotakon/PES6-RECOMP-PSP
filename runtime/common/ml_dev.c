/* PES6PORT — Master League player development (see ml_dev.h, docs/50). */
#include "ml_dev.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* fantasista.ovl, 0xBC5D40: six growth curves, one int16 per age (15..44).
 * The values are hundredths of a stat point per age; negative is the decline
 * after the peak. Verified against the overlay by tools/ps2_ml_curves.py --check. */
static const int16_t CURVE[PES6_ML_CURVES][PES6_ML_AGES] = {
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


typedef struct { pes6_ml_dev *v; int n, cap; } dev_list;
static int curve_entry(const pes6_ml_dev *r, int age);
static dev_list D;

int pes6_ml_dev_count(void) { return D.n; }

const pes6_ml_dev *pes6_ml_dev_get(int index) {
    return index >= 0 && index < D.n ? &D.v[index] : NULL;
}

pes6_ml_dev *pes6_ml_dev_find(uint32_t id) {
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
    r->age0 = r->age;
    r->curve = (uint8_t)clamp_curve(curve);
    if (base) memcpy(r->base, base, PES6_ML_STATS);
    return r;
}

/* How much of a match's experience each ability takes, per position (0 GK, 2..6 defence,
 * 7..9 midfield, 10..12 attack; docs/21 §2b-bis). The game keeps the real table with its
 * training types (still to be found in masterleague.ovl): what is certain is that an
 * outfielder gets nothing for the keeper's abilities and the keeper gets little of the
 * outfield ones. */
static const uint8_t EXP_WEIGHT[4][PES6_ML_STATS] = {
    /*              ATT DEF BAL STA SPD ACC RES AGI DRA DRV PAS PAV PAL PAL SHO POW SHT FKA CRL HDR JMP TMW TEC AGR MEN KPR */
    { /* GK  */      0, 10, 40, 60, 50, 50, 60, 60, 20, 20, 30, 30, 30, 30, 20, 20, 20, 20, 20, 20, 60, 60, 30, 20, 60, 100 },
    { /* DEF */    20,100, 80, 80, 70, 70, 80, 70, 50, 50, 60, 60, 60, 60, 40, 50, 50, 40, 40, 80, 80, 80, 60, 80, 70, 0 },
    { /* MID */    50, 60, 70, 80, 70, 70, 80, 80, 80, 80,100,100,100,100, 70, 70, 80, 60, 60, 60, 70, 80, 90, 60, 70, 0 },
    { /* ATT */   100, 20, 60, 70, 90, 90, 80, 90,100,100, 70, 70, 70, 70,100,100,100, 80, 80, 80, 70, 70, 90, 80, 60, 0 },
};

static int weight_row(int pos) {
    if (pos <= 0) return 0;                  /* keeper */
    if (pos <= 6) return 1;                  /* defence */
    if (pos <= 9) return 2;                  /* midfield */
    return 3;                                /* attack */
}

int pes6_ml_dev_add_exp_pos(pes6_ml_dev *r, int amount, int pos) {
    if (!r) return -1;
    const uint8_t *w = EXP_WEIGHT[weight_row(pos)];
    const int decline = curve_entry(r, clamp_age(r->age)) < 0;
    for (int i = 0; i < PES6_ML_STATS; i++) {
        int e = (int)r->exp[i] + (amount * (int)w[i]) / 100;
        while (e >= 100) {
            e -= 100;
            if (decline) { if (r->pts[i]) r->pts[i]--; }
            else if (r->pts[i] < 99) r->pts[i]++;
        }
        if (e < 0) e = 0;
        r->exp[i] = (uint8_t)e;
    }
    return 0;
}

int pes6_ml_dev_add_exp(pes6_ml_dev *r, int amount) {
    if (!r) return -1;
    /* The fantasista's curve decides what a full bar does: in the years of decline the
     * ability loses a point instead of winning one (the PS2 subtracts those entries). */
    const int decline = curve_entry(r, clamp_age(r->age)) < 0;
    for (int i = 0; i < PES6_ML_STATS; i++) {
        int e = (int)r->exp[i] + amount;
        while (e >= 100) {                    /* a full bar: the ability changes by a point */
            e -= 100;
            if (decline) { if (r->pts[i]) r->pts[i]--; }
            else if (r->pts[i] < 99) r->pts[i]++;
        }
        if (e < 0) e = 0;
        r->exp[i] = (uint8_t)e;
    }
    return 0;
}

int pes6_ml_dev_curve_sum(int curve, int age) {
    curve = clamp_curve(curve);
    age = clamp_age(age);
    int sum = 0;
    for (int a = PES6_ML_AGE_MIN; a <= age; a++)
        sum += CURVE[curve][a - PES6_ML_AGE_MIN];
    return sum;
}

/* The Master League's own cast (Castolo, Espimas…: ids 0x1372..0x1422) starts its curve at 17,
 * not 15: PES 2008 PSP's FUN_08F0A0F8 returns 0x11 for them and `age - 15` for everybody else. */
static int age_base(uint32_t id) {
    return id >= PES6_ML_YOUTH_ID0 && id <= PES6_ML_YOUTH_ID1 ? 17 : PES6_ML_AGE_MIN;
}

/* One year of the curve, in hundredths. A year of decline (a negative entry) counts a quarter:
 * the same FUN_08F0A0F8 multiplies it by 0.25 for every mode but a few. */
static int curve_entry(const pes6_ml_dev *r, int age) {
    int i = age - age_base(r->id);
    if (i < 0) return 0;
    if (i > PES6_ML_AGES - 1) i = PES6_ML_AGES - 1;
    int v = CURVE[clamp_curve(r->curve)][i];
    if (v < 0) v = -((-v) / 4);
    return v;
}

int pes6_ml_dev_curve_points(const pes6_ml_dev *r) {
    if (!r) return 0;
    int sum = 0;
    for (int a = r->age0; a <= r->age; a++) sum += curve_entry(r, a);
    return sum / 100;
}

void pes6_ml_dev_target(const pes6_ml_dev *r, uint8_t out[PES6_ML_STATS]) {
    if (!out) return;
    const int curve = pes6_ml_dev_curve_points(r);
    for (int i = 0; i < PES6_ML_STATS; i++) {
        int v = (r ? r->base[i] : 0) + (r ? r->pts[i] : 0);
        int g = curve;
        /* Above 94 the curve counts a quarter: the Allegrex builds compare against 95*100
         * (0x251C) and scale by 0.25, so the last points of an ability are four times harder. */
        if (v >= 95) g /= 4;
        v += g;
        if (v < 1) v = 1;
        if (v > 99) v = 99;
        out[i] = (uint8_t)v;
    }
}

int pes6_ml_dev_growth(const pes6_ml_dev *r) {
    if (!r) return 0;
    int n = 0;
    for (int i = 0; i < PES6_ML_STATS; i++) n += r->pts[i];
    return n;
}

const int16_t *pes6_ml_dev_curve(int curve) {
    return CURVE[clamp_curve(curve)];
}

static void path_of(char *path, size_t cap, const char *io_root) {
    snprintf(path, cap, "%s/ml_dev.bin", io_root && *io_root ? io_root : ".");
}

#define MLD_REC_SIZE (4 + 1 + 1 + 1 + 1 + PES6_ML_STATS * 3)   /* 88 bytes */

int pes6_ml_dev_load(const char *io_root) {
    free(D.v);
    memset(&D, 0, sizeof D);
    char path[1024];
    path_of(path, sizeof path, io_root);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;                         /* no sidecar: empty, not an error */
    char magic[4];
    uint32_t n = 0;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "MLD3", 4) ||
        fread(&n, 4, 1, f) != 1 || n > 200000) {
        fclose(f);
        return -1;
    }
    uint8_t buf[MLD_REC_SIZE];
    for (uint32_t i = 0; i < n; i++) {
        if (fread(buf, 1, sizeof buf, f) != sizeof buf) break;
        const uint32_t id = (uint32_t)buf[0] | (uint32_t)buf[1] << 8 |
                            (uint32_t)buf[2] << 16 | (uint32_t)buf[3] << 24;
        pes6_ml_dev *r = pes6_ml_dev_add(id, buf[4], buf[6], buf + 8);
        if (!r) continue;
        r->age0 = (uint8_t)clamp_age(buf[5]);
        memcpy(r->pts, buf + 8 + PES6_ML_STATS, PES6_ML_STATS);
        memcpy(r->exp, buf + 8 + PES6_ML_STATS * 2, PES6_ML_STATS);
        for (int k = 0; k < PES6_ML_STATS; k++)
            if (r->exp[k] > PES6_ML_EXP_MAX) r->exp[k] = PES6_ML_EXP_MAX;
    }
    fclose(f);
    return 0;
}

int pes6_ml_dev_save(const char *io_root) {
    char path[1024], tmp[1024];
    path_of(path, sizeof path, io_root);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    uint32_t n = (uint32_t)D.n;
    if (fwrite("MLD3", 1, 4, f) != 4 || fwrite(&n, 4, 1, f) != 1) {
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
        buf[5] = r->age0;
        buf[6] = r->curve;
        buf[7] = 0;
        memcpy(buf + 8, r->base, PES6_ML_STATS);
        memcpy(buf + 8 + PES6_ML_STATS, r->pts, PES6_ML_STATS);
        memcpy(buf + 8 + PES6_ML_STATS * 2, r->exp, PES6_ML_STATS);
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
