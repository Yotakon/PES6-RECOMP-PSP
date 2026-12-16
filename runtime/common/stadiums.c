/* PES6PORT -- stadiums of the mods (docs/45) y estadios de PS2 leidos de forma nativa (docs/54).
 *
 * The match's stadium comes out of entry 55 of 0_text.afs, a package of 835 584 bytes holding
 * 9581-9584 among others, and the EBOOT's table at 0x089B1754 says which of those each match takes.
 * As pes6-kitserver does (PES-PSP): the package is served as zeros, so the game reads the loose
 * entry, the chosen stadium is served as 9583 and the table points all four at it.
 *
 * Un estadio de mods puede ser PSP (stad1_main.bin) o PS2 (paquete 6949+11k): si es PS2 se convierte
 * en memoria con ps2stad.c usando el 9583 nativo de la PSP como plantilla. Ademas se anaden los 8
 * estadios de PS2 que trae el 0_text.afs de PSP en las entradas 9061+11k (día despejado). */
#include "stadiums.h"

#include "assetconv.h"
#include "kserv.h"
#include "p6mesh.h"
#include "ps2stad.h"

#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PACK_ENTRY 55
#define LOOSE_ENTRY 9583
#define VLBN(i)    (0x00C00000u + (uint32_t)(i) * 0x400u)
#define PACK_BYTES 835584u
#define TABLE_ADDR 0x089B1754u
#define ID_9583    0x0001256Fu
#define MAX_STADIUMS 80
#define AFS_PATH   "PSP_GAME/USRDIR/0_text.afs"

#define LIM_MEM_PS2  1235000u    /* probado en PPSSPP: 1,227 MB entra; 1,251 MB no */
#define LIM_FILE_PS2 360000u

typedef struct {
    char name[96];
    char file[800];
    int kind;                    /* 0 mod, 1 estadio PS2 del disco PSP, 2 estadio PS2 de la ISO/AFS de PS2 */
    int entry, pubbase, valentry;
    int ps2idx;                  /* indice PS2 (0..35) para el estadio nativo P6PAK, o -1 */
    uint32_t len;                /* 0: no cargado aun */
} stad;

static struct {
    char root[600];
    char ps2_path[900];
    pes6_ps2src *ps2src;
    stad st[MAX_STADIUMS];
    int n, sel, applied;         /* -1: the game's own */
} S = { .sel = -1, .applied = -1 };

static long size_of(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    const long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    fclose(f);
    return n;
}

static int by_name(const void *a, const void *b) {
    return strcmp(((const stad *)a)->name, ((const stad *)b)->name);
}

int pes6_stadiums_count(void) { return S.n; }
const char *pes6_stadiums_name(void) { return S.sel >= 0 ? S.st[S.sel].name : NULL; }

/* Lee una entrada del 0_text.afs de la PSP (tabla de sectores de 2048 B) del disco del juego. */
static int disc_entry(int idx, uint8_t **out, size_t *outlen) {
    *out = NULL; *outlen = 0;
    uint8_t h[8];
    if (psp_io_disc_read(AFS_PATH, (int64_t)idx * 8, h, 8) != 0) return 0;
    uint32_t s, n;
    memcpy(&s, h, 4); memcpy(&n, h + 4, 4);
    if (!n) return 0;
    int64_t off = (int64_t)s * 2048;
    uint64_t len = (uint64_t)n * 2048;
    if (!len || len > (2u << 20)) return 0;
    uint8_t *d = (uint8_t *)malloc((size_t)len);
    if (!d) return 0;
    if (psp_io_disc_read(AFS_PATH, off, d, (uint32_t)len) != 0) { free(d); return 0; }
    *out = d; *outlen = (size_t)len;
    return 1;
}

static int disc_has_entry(int idx) {
    uint8_t h[8];
    if (psp_io_disc_read(AFS_PATH, 0, h, 8) != 0) return 0;
    if (memcmp(h, "AFS\0", 4)) {
        if (psp_io_disc_read(AFS_PATH, (int64_t)idx * 8, h, 8) != 0) return 0;
    } else {
        if (psp_io_disc_read(AFS_PATH, 8 + (int64_t)idx * 8, h, 8) != 0) return 0;
    }
    return h[4] | h[5] | h[6] | h[7];
}

int pes6_stadiums_init(const char *root) {
    char dir[700], path[800];
    snprintf(S.root, sizeof S.root, "%s", root);
    snprintf(dir, sizeof dir, "%s/stadiums", root);
    DIR *d = opendir(dir);
    struct dirent *e;
    S.n = 0;
    while (d && (e = readdir(d)) && S.n < MAX_STADIUMS - 36) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof S.st[0].name) continue;
        snprintf(path, sizeof path, "%s/%s/stad1_main.bin", dir, e->d_name);
        if (size_of(path) <= 0) snprintf(path, sizeof path, "%s/%s/1_day_fine/stad1_main.bin", dir, e->d_name);
        if (size_of(path) <= 0) continue;
        stad *q = &S.st[S.n++];
        memset(q, 0, sizeof *q);
        snprintf(q->name, sizeof q->name, "%s", e->d_name);
        snprintf(q->file, sizeof q->file, "%s", path);
        q->kind = 0;
        q->ps2idx = -1;
    }
    if (d) closedir(d);
    /* Estadios de PS2: primero la ISO/0_text.afs de PS2 si esta accesible (36 estadios, lectura
     * directa en serve()); si no, los 8 que trae el 0_text.afs de PSP (entradas 9061+11k). */
    {
        char ppath[900], perr[160] = "";
        const char *penv = getenv("PES6_PS2_ISO");
        const char *where = penv && *penv ? penv : "/storage/emulated/0/ROMs/ps2";
        const int pkind = pes6_ps2src_find(where, ppath, sizeof ppath, perr, sizeof perr);
        if (pkind) {
            snprintf(S.ps2_path, sizeof S.ps2_path, "%s", ppath);
            for (int s = 0; s < 36 && S.n < MAX_STADIUMS; s++) {
                stad *q = &S.st[S.n++];
                memset(q, 0, sizeof *q);
                snprintf(q->name, sizeof q->name, "PS2 %02d %s", s, pes6_ps2stad_name(s));
                q->kind = 2;
                q->ps2idx = s;
                q->entry = (int)pes6_ps2stad_group(s);
            }
        } else if (disc_has_entry(9061) && disc_has_entry(9583)) {
            for (int s = 0; s < 8 && S.n < MAX_STADIUMS; s++) {
                if (!disc_has_entry(9061 + 66 * s)) continue;
                stad *q = &S.st[S.n++];
                memset(q, 0, sizeof *q);
                snprintf(q->name, sizeof q->name, "PS2 %02d %s", 28 + s, pes6_ps2stad_name(28 + s));
                q->kind = 1;
                q->ps2idx = 28 + s;
                q->entry = 9061 + 66 * s;
                q->pubbase = 9053 + 66 * s;
                q->valentry = 9063 + 66 * s;
            }
        }
    }
    qsort(S.st, (size_t)S.n, sizeof S.st[0], by_name);
    S.sel = -1;
    snprintf(path, sizeof path, "%s/last.txt", dir);
    FILE *f = fopen(path, "r");
    char last[96] = "";
    if (f && fgets(last, sizeof last, f)) last[strcspn(last, "\r\n")] = 0;
    if (f) fclose(f);
    for (int i = 0; i < S.n; i++)
        if (!strcmp(S.st[i].name, last)) S.sel = i;
    if (S.n) fprintf(stderr, "[stadiums] %d in %s\n", S.n, dir);
    return S.n;
}

void pes6_stadiums_step(int dir) {
    if (!S.n) return;
    S.sel = (S.sel + 1 + (dir > 0 ? 1 : S.n)) % (S.n + 1) - 1;
}

static int zeros(void) {
    static int done;
    if (done) return 1;
    uint8_t *z = calloc(1, PACK_BYTES);
    done = z && psp_io_disc_virtual(VLBN(MAX_STADIUMS), z, PACK_BYTES) == 0;
    free(z);
    return done;
}

/* Plantilla 9583 nativa de PSP (cacheada). */
static uint8_t *tmpl_9583(size_t *len) {
    static uint8_t *t;
    static size_t tl;
    if (!t) {
        if (!disc_entry(9583, &t, &tl)) return NULL;
    }
    *len = tl;
    return t;
}

/* Convierte un paquete PS2 a entrada PSP usando la plantilla del disco; para los estadios
 * del disco prueba niveles de publico y vallas con el presupuesto de memoria del juego. */
static uint8_t *convert_disc(const stad *q, size_t *outlen) {
    uint8_t *tmpl = NULL, *ps2 = NULL;
    size_t tmpl_len = 0, ps2_len = 0, outlen2 = 0;
    uint8_t *res = NULL;
    char err[200] = "";
    tmpl = tmpl_9583(&tmpl_len);
    if (!tmpl) { fprintf(stderr, "[stadiums] sin plantilla 9583 en el disco\n"); return NULL; }
    if (!disc_entry(q->entry, &ps2, &ps2_len)) { fprintf(stderr, "[stadiums] no puedo leer la entrada %d\n", q->entry); return NULL; }
    if (!pes6_ps2stad_is_ps2(ps2, ps2_len)) { free(ps2); return NULL; }
    static const int lv[][4] = { {2,2,2,1}, {1,1,1,1}, {0,0,0,0} };
    for (int li = 0; li < 3 && !res && q->pubbase; li++) {
        uint8_t *pub[4] = {0}; size_t publ[4] = {0};
        int ok = 1;
        int e0 = q->pubbase + lv[li][0];
        if (!disc_entry(e0, &pub[0], &publ[0])) ok = 0;
        for (int k = 1; k < 4 && ok; k++)
            if (!disc_entry(q->pubbase + 4 + lv[li][k], &pub[k], &publ[k])) ok = 0;
        for (int val = 1; val >= 0 && ok && !res; val--) {
            uint8_t *va = NULL; size_t val_len = 0;
            if (val && q->valentry && !disc_entry(q->valentry, &va, &val_len)) val = 0;
            pes6_ps2stad_in in;
            memset(&in, 0, sizeof in);
            in.ps2 = ps2; in.ps2_len = ps2_len; in.tmpl = tmpl; in.tmpl_len = tmpl_len;
            for (int k = 0; k < 4; k++) { in.publico[k] = pub[k]; in.publico_len[k] = publ[k]; }
            if (val && va) { in.vallas = va; in.vallas_len = val_len; }
            size_t decomp = 0;
            err[0] = 0;
            uint8_t *o = pes6_ps2stad_convert(&in, &outlen2, &decomp, err, sizeof err);
            free(va);
            if (o) {
                if (outlen2 <= LIM_FILE_PS2 && decomp <= LIM_MEM_PS2) res = o;
                else free(o);
            }
        }
        for (int k = 0; k < 4; k++) free(pub[k]);
    }
    if (!res) {
        /* sin publico (o si el disco no los trae) */
        for (int val = 1; val >= 0 && !res; val--) {
            uint8_t *va = NULL; size_t val_len = 0;
            if (val && q->valentry && !disc_entry(q->valentry, &va, &val_len)) val = 0;
            pes6_ps2stad_in in;
            memset(&in, 0, sizeof in);
            in.ps2 = ps2; in.ps2_len = ps2_len; in.tmpl = tmpl; in.tmpl_len = tmpl_len;
            if (val && va) { in.vallas = va; in.vallas_len = val_len; }
            size_t decomp = 0;
            uint8_t *o = pes6_ps2stad_convert(&in, &outlen2, &decomp, err, sizeof err);
            free(va);
            if (o) {
                if (outlen2 <= LIM_FILE_PS2 && decomp <= LIM_MEM_PS2) res = o;
                else free(o);
            }
        }
    }
    if (res) {
        *outlen = outlen2;
        fprintf(stderr, "[stadiums] PS2 %s: %zu B\n", q->name, outlen2);
    } else fprintf(stderr, "[stadiums] PS2 %s: %s\n", q->name, err[0] ? err : "no cabe en memoria");
    free(ps2);
    return res;
}

/* Convierte un estadio PS2 leido directamente de la ISO/0_text.afs de PS2 (kind 2). */
static uint8_t *convert_ps2iso(const stad *q, size_t *outlen) {
    size_t tmpl_len = 0;
    uint8_t *tmpl = tmpl_9583(&tmpl_len);
    if (!tmpl) return NULL;
    if (!S.ps2src) {
        char err[160] = "";
        S.ps2src = pes6_ps2src_open(S.ps2_path, err, sizeof err);
        if (!S.ps2src) {
            fprintf(stderr, "[stadiums] PS2 ISO: %s\n", err[0] ? err : "no se pudo abrir");
            return NULL;
        }
    }
    char err[200] = "";
    size_t olen = 0;
    uint8_t *o = pes6_ps2stad_from_source(S.ps2src, (uint32_t)q->entry, tmpl, tmpl_len, &olen, err, sizeof err);
    if (!o) { fprintf(stderr, "[stadiums] PS2 %s: %s\n", q->name, err[0] ? err : "no se pudo convertir"); return NULL; }
    *outlen = olen;
    return o;
}

/* Stadium i's file as virtual sectors of its own, loaded the first time; the package of zeros,
 * which the game discards to read the loose 9583, after the last one. */
static int serve(int i) {
    if (i < 0 || i >= S.n) return 0;
    stad *q = &S.st[i];
    if (q->len) return 1;
    uint8_t *data = NULL, *conv = NULL;
    size_t len = 0, convlen = 0;
    if (q->kind == 1 || q->kind == 2) {
        conv = q->kind == 1 ? convert_disc(q, &convlen) : convert_ps2iso(q, &convlen);
        if (!conv || convlen > PACK_BYTES) { free(conv); return 0; }
        data = conv; len = convlen;
        const int ok = psp_io_disc_virtual(VLBN(i), data, (uint32_t)len) == 0;
        free(data);
        if (!ok) return 0;
        q->len = (uint32_t)len;
        if (q->kind == 2) fprintf(stderr, "[stadiums] PS2 ISO %s: %zu B\n", q->name, len);
        return 1;
    }
    const long flen = size_of(q->file);
    if (flen <= 0 || flen > (long)PACK_BYTES) return 0;
    data = (uint8_t *)malloc((size_t)flen);
    FILE *f = fopen(q->file, "rb");
    const int rd = data && f && fread(data, 1, (size_t)flen, f) == (size_t)flen;
    if (f) fclose(f);
    if (!rd) { free(data); return 0; }
    len = (size_t)flen;
    if (pes6_ps2stad_is_ps2(data, len)) {       /* mod en formato PS2: conversion nativa */
        size_t tmpl_len = 0;
        uint8_t *tmpl = tmpl_9583(&tmpl_len);
        if (!tmpl) { free(data); return 0; }
        pes6_ps2stad_in in;
        memset(&in, 0, sizeof in);
        in.ps2 = data; in.ps2_len = len; in.tmpl = tmpl; in.tmpl_len = tmpl_len;
        size_t decomp = 0;
        char err[200] = "";
        conv = pes6_ps2stad_convert(&in, &convlen, &decomp, err, sizeof err);
        free(data); data = NULL;
        if (!conv || convlen > PACK_BYTES) {
            fprintf(stderr, "[stadiums] %s: %s\n", q->file, err[0] ? err : "no cabe");
            free(conv); return 0;
        }
        data = conv; len = convlen;
        fprintf(stderr, "[stadiums] %s: PS2 -> PSP %zu B\n", q->file, len);
    }
    const int ok = psp_io_disc_virtual(VLBN(i), data, (uint32_t)len) == 0;
    free(data);
    if (!ok) return 0;
    q->len = (uint32_t)len;
    return 1;
}

void pes6_stadiums_apply(void) {
    if (S.sel == S.applied) return;
    /* the table as the EBOOT has it, or as this left it: anything else is not the game yet */
    const uint32_t now = psp_read32(TABLE_ADDR);
    if (now != ID_9583 && now != ID_9583 - 2u) return;
    const int i = S.sel;
    /* Fase 2: si el estadio PS2 esta en el banco nativo P6PAK, no se convierte ni se sirve
     * a la PSP; se restaura el 9583 del juego y el GE dibuja las mallas P6M2/P6TX de assets. */
    const char *nat = getenv("PES6_P6_NATIVE");
    if (!(nat && *nat == '0') && i >= 0 && S.st[i].kind && S.st[i].ps2idx >= 0 &&
        pes6_p6mesh_has_stadium(S.st[i].ps2idx)) {
        pes6_kserv_toc_point(PACK_ENTRY, 0, 0);
        pes6_kserv_toc_point(LOOSE_ENTRY, 0, 0);
        for (uint32_t k = 0; k < 4; k++) psp_write32(TABLE_ADDR + 4 * k, ID_9583 - 2u + k);
        pes6_p6mesh_select(S.st[i].ps2idx);
        S.applied = i;
        char path[700];
        snprintf(path, sizeof path, "%s/stadiums/last.txt", S.root);
        FILE *f = fopen(path, "w");
        if (f) { fprintf(f, "%s\n", pes6_stadiums_name() ? pes6_stadiums_name() : ""); fclose(f); }
        fprintf(stderr, "[stadiums] %s (nativo P6PAK estadio %d)\n",
                pes6_stadiums_name() ? pes6_stadiums_name() : "", S.st[i].ps2idx);
        return;
    }
    pes6_p6mesh_select(-1);                  /* la escena vuelve al estadio del juego/PSP */
    if (i >= 0 && (!serve(i) || !zeros())) {
        fprintf(stderr, "[stadiums] cannot use %s\n", i >= 0 ? S.st[i].name : "");
        S.sel = S.applied;
        return;
    }
    /* A file of the package's size is a whole entry 55; a smaller one, a loose 9583. */
    const int whole = i >= 0 && S.st[i].len == PACK_BYTES;
    int ok = pes6_kserv_toc_point(PACK_ENTRY, whole ? VLBN(i) : VLBN(MAX_STADIUMS), i >= 0 ? PACK_BYTES : 0);
    ok &= pes6_kserv_toc_point(LOOSE_ENTRY, i >= 0 ? VLBN(i) : 0, i >= 0 && !whole ? S.st[i].len : 0);
    if (!ok) return;
    for (uint32_t k = 0; k < 4; k++) psp_write32(TABLE_ADDR + 4 * k, i >= 0 ? ID_9583 : ID_9583 - 2u + k);
    S.applied = i;
    char path[700];
    snprintf(path, sizeof path, "%s/stadiums/last.txt", S.root);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", pes6_stadiums_name() ? pes6_stadiums_name() : ""); fclose(f); }
    fprintf(stderr, "[stadiums] %s\n", pes6_stadiums_name() ? pes6_stadiums_name() : "the game's own");
}
