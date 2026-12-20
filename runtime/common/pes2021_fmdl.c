/* PES6PORT — lector FMDL (PES 2019/2020/2021), FPK foxfpk y comun de dt00_x64.cpk.
 * Portado de tools/cara/fmdl_face.py (_fmdl/materiales/rig), pes2021_fpk.py y
 * pes2021_cpk.py (solo lo necesario para el conversor del menu). */
#include "pes2021_fmdl.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>

static uint16_t r16(const uint8_t *p) { return p[0] | (uint16_t)p[1] << 8; }
static int16_t rs16(const uint8_t *p) { return (int16_t)r16(p); }
static uint32_t r32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t r64(const uint8_t *p) { return (uint64_t)r32(p) | (uint64_t)r32(p + 4) << 32; }

static void seterr(char *err, size_t n, const char *s) { if (err && n) snprintf(err, n, "%s", s); }

static uint8_t *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 6 || sz > 600 * 1024 * 1024L) { fclose(f); return NULL; }
    uint8_t *d = (uint8_t *)malloc((size_t)sz);
    if (!d || fread(d, 1, (size_t)sz, f) != (size_t)sz) { free(d); fclose(f); return NULL; }
    fclose(f);
    *len = (size_t)sz;
    return d;
}

static float half_to_float(uint16_t h) {
    const uint32_t sign = (uint32_t)(h & 0x8000) << 16;
    uint32_t exp = (h >> 10) & 0x1F, mant = h & 0x3FF;
    uint32_t f;
    if (exp == 0) {
        if (mant == 0) f = sign;
        else {
            exp = 1;
            while (!(mant & 0x400)) { mant <<= 1; exp--; }
            mant &= 0x3FF;
            f = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
        }
    } else if (exp == 31) f = sign | 0x7F800000u | (mant << 13);
    else f = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    float out; memcpy(&out, &f, 4);
    return out;
}

void p21_fmdl_free(p21_fmdl *m) {
    if (!m) return;
    for (int i = 0; i < m->nmesh; i++) {
        free(m->meshes[i].I);
        free(m->meshes[i].P);
        free(m->meshes[i].N);
        free(m->meshes[i].U);
        free(m->meshes[i].W);
    }
    free(m->meshes); free(m->mat_names); free(m->bones);
    memset(m, 0, sizeof *m);
}

int p21_fmdl_load_mem(const uint8_t *d, size_t memlen, p21_fmdl *m, int want_weights, int require_nrm,
                      char *err, size_t errlen) {
    memset(m, 0, sizeof *m);
    const uint32_t len = (uint32_t)memlen;
    if (len < 0x40 || memcmp(d, "FMDL", 4)) { seterr(err, errlen, "no es FMDL"); return -1; }
    const uint32_t desc = r32(d + 8);
    if ((uint64_t)desc + 8 > len) { seterr(err, errlen, "FMDL: descriptor invalido"); return -1; }
    const uint32_t n0 = r32(d + 32), n1 = r32(d + 36), o0 = r32(d + 40);
    const uint32_t l0 = r32(d + 44), o1 = r32(d + 48);
    (void)l0;
    if ((uint64_t)desc + (uint64_t)n0 * 8 + (uint64_t)n1 * 12 > len) { seterr(err, errlen, "FMDL: tablas invalidas"); return -1; }
    struct { uint32_t cnt, off; int ok; } S[64]; memset(S, 0, sizeof S);
    for (uint32_t i = 0; i < n0; i++) {
        const uint8_t *q = d + desc + 8 * i;
        uint32_t t = r16(q), c = r16(q + 2), o = r32(q + 4);
        if (t < 64 && (uint64_t)o0 + o <= len) { S[t].cnt = c; S[t].off = o0 + o; S[t].ok = 1; }
    }
    struct { uint32_t off, len; int ok; } B1[64]; memset(B1, 0, sizeof B1);
    for (uint32_t i = 0; i < n1; i++) {
        const uint8_t *q = d + desc + 8 * n0 + 12 * i;
        uint32_t t = r32(q), o = r32(q + 4), l = r32(q + 8);
        if (t < 64 && (uint64_t)o1 + o <= len) { B1[t].off = o1 + o; B1[t].len = l; B1[t].ok = 1; }
    }
    /* strings */
    char **strings = NULL; uint32_t nstr = 0;
    if (S[12].ok && S[12].cnt) {
        nstr = S[12].cnt;
        if ((uint64_t)S[12].off + (uint64_t)nstr * 8 > len) { seterr(err, errlen, "FMDL: strings fuera"); return -1; }
        strings = (char **)calloc(nstr, sizeof *strings);
        for (uint32_t i = 0; i < nstr; i++) {
            const uint8_t *q = d + S[12].off + 8 * i;
            uint32_t bid = r16(q), slen = r16(q + 2), off = r32(q + 4);
            uint32_t bo = (bid < 64 && B1[bid].ok) ? B1[bid].off : 0;
            if (bid < 64 && B1[bid].ok && (uint64_t)bo + off + slen <= len) {
                strings[i] = (char *)malloc(slen + 1);
                if (strings[i]) { memcpy(strings[i], d + bo + off, slen); strings[i][slen] = 0; }
            }
        }
    }
    /* materiales */
    if (S[4].ok && S[4].cnt) {
        m->nmat = (int)S[4].cnt;
        m->mat_names = (char (*)[64])calloc((size_t)m->nmat, 64);
        for (int i = 0; i < m->nmat; i++) {
            uint32_t q = S[4].off + 16 * (uint32_t)i;
            uint32_t nid = (q + 16 <= len) ? r16(d + q) : 0xFFFFFFFFu;
            if (nid < nstr && strings && strings[nid])
                snprintf(m->mat_names[i], 64, "%s", strings[nid]);
        }
    }
    /* esqueleto */
    if (S[0].ok && S[0].cnt) {
        m->nbones = (int)S[0].cnt;
        m->bones = (p21_bone *)calloc((size_t)m->nbones, sizeof *m->bones);
        for (int i = 0; i < m->nbones; i++) {
            uint32_t q = S[0].off + 48 * (uint32_t)i;
            if ((uint64_t)q + 48 > len) continue;
            uint32_t nid = r16(d + q); int16_t par = rs16(d + q + 2);
            snprintf(m->bones[i].name, 64, "%s", (nid < nstr && strings && strings[nid]) ? strings[nid] : "bone");
            m->bones[i].parent = par;
            m->bones[i].pivot[0] = *(const float *)(d + q + 32);
            m->bones[i].pivot[1] = *(const float *)(d + q + 36);
            m->bones[i].pivot[2] = *(const float *)(d + q + 40);
        }
    }
    /* bone groups (para pesos) */
    int ngroups = 0; uint16_t (*groups)[32] = NULL; uint16_t *gcnt = NULL;
    if (want_weights && S[5].ok && S[5].cnt) {
        ngroups = (int)S[5].cnt;
        groups = (uint16_t (*)[32])calloc((size_t)ngroups, sizeof *groups);
        gcnt = (uint16_t *)calloc((size_t)ngroups, sizeof *gcnt);
        for (int i = 0; i < ngroups; i++) {
            uint32_t q = S[5].off + 68 * (uint32_t)i;
            if ((uint64_t)q + 68 > len) continue;
            uint32_t c = r16(d + q + 2); if (c > 32) c = 32;
            gcnt[i] = (uint16_t)c;
            for (uint32_t k = 0; k < c; k++) groups[i][k] = r16(d + q + 4 + 2 * k);
        }
    }
    const uint32_t buf_off = (B1[2].ok) ? B1[2].off : 0;
    /* bloques de datos de atributos (tipo 14) */
    uint32_t n14 = S[14].ok ? S[14].cnt : 0;
    uint32_t (*bo)[3] = NULL;
    if (n14 && (uint64_t)S[14].off + (uint64_t)n14 * 16 <= len) {
        bo = (uint32_t (*)[3])malloc((size_t)n14 * sizeof *bo);
        for (uint32_t i = 0; i < n14; i++) {
            const uint8_t *q = d + S[14].off + 16 * i;
            bo[i][0] = r32(q); bo[i][1] = r32(q + 4); bo[i][2] = r32(q + 8);
        }
    }
    int rc = -1;
    if (!S[3].ok || !S[3].cnt) { seterr(err, errlen, "FMDL sin mallas"); goto done; }
    m->nmesh = (int)S[3].cnt;
    m->meshes = (p21_fmesh *)calloc((size_t)m->nmesh, sizeof *m->meshes);
    for (int k = 0; k < m->nmesh; k++) {
        p21_fmesh *fm = &m->meshes[k];
        const uint8_t *p = d + S[3].off + 48 * (uint32_t)k;
        if ((uint64_t)S[3].off + 48 * (uint64_t)(k + 1) > len) { seterr(err, errlen, "FMDL: malla fuera"); goto done; }
        fm->mat = r16(p + 4);
        fm->bone_group = r16(p + 6);
        const uint32_t nv = r16(p + 10);
        const uint32_t first = r32(p + 16), nf = r32(p + 20);
        if (nv < 3 || nv > 200000) { seterr(err, errlen, "FMDL: nv invalido"); goto done; }
        if (!S[9].ok || !S[9].off || !S[10].ok || !S[11].ok) { seterr(err, errlen, "FMDL: sin layout de atributos"); goto done; }
        const uint8_t *q9 = d + S[9].off + 8 * (uint32_t)k;
        if ((uint64_t)S[9].off + 8 * (uint64_t)(k + 1) > len) { seterr(err, errlen, "FMDL: malla9 fuera"); goto done; }
        const uint32_t nm = q9[0], fm_idx = r16(q9 + 4), fv0 = r16(q9 + 6);
        uint32_t fv = fv0;
        fm->nv = (int)nv;
        fm->P = (p21_v3 *)calloc(nv, sizeof *fm->P);
        fm->U = (p21_v2 *)calloc(nv, sizeof *fm->U);
        fm->N = (p21_v3 *)calloc(nv, sizeof *fm->N);
        if (!fm->P || !fm->U || !fm->N) { seterr(err, errlen, "sin memoria"); goto done; }
        int hasP = 0, hasU = 0, hasN = 0;
        for (uint32_t j = 0; j < nm; j++) {
            const uint32_t lp = S[10].off + 8 * (fm_idx + j);
            if ((uint64_t)lp + 8 > len) { seterr(err, errlen, "FMDL: capa fuera"); goto done; }
            const uint8_t *ql = d + lp;
            const uint32_t bi = ql[0], cnt = ql[1], stride = ql[2], typ = ql[3], off = r32(ql + 4);
            (void)typ;
            if (bi >= n14) continue;
            for (uint32_t q = 0; q < cnt; q++) {
                const uint32_t vp = S[11].off + 4 * fv++;
                if ((uint64_t)vp + 4 > len) { seterr(err, errlen, "FMDL: atributo fuera"); goto done; }
                const uint8_t use = d[vp], dt = d[vp + 1];
                const uint32_t vo = r16(d + vp + 2);
                const uint64_t base = (uint64_t)buf_off + bo[bi][2] + off + vo;
                if (base >= len) continue;
                for (uint32_t v = 0; v < nv; v++) {
                    const uint64_t at = base + (uint64_t)stride * v;
                    if (at + 16 > len) break;
                    if (use == 0 || use == 8 || use == 2) {
                        float a[4] = {0,0,0,0};
                        if (dt == 1) {
                            for (int c = 0; c < 3; c++) { float x; memcpy(&x, d + at + 4 * c, 4); a[c] = x; }
                        } else if (dt == 6) {
                            for (int c = 0; c < 4; c++) a[c] = half_to_float(r16(d + at + 2 * c));
                        } else if (dt == 7) {
                            a[0] = half_to_float(r16(d + at));
                            a[1] = half_to_float(r16(d + at + 2));
                        } else break;
                        if (use == 0) { fm->P[v].x = a[0]; fm->P[v].y = a[1]; fm->P[v].z = a[2]; hasP = 1; }
                        else if (use == 8) { fm->U[v].u = a[0]; fm->U[v].v = a[1]; hasU = 1; }
                        else { fm->N[v].x = a[0]; fm->N[v].y = a[1]; fm->N[v].z = a[2]; hasN = 1; }
                    }
                }
            }
        }
        /* indices */
        int fb = -1;
        for (uint32_t i = 0; i < n14; i++) if (bo[i][0] == 1) { fb = (int)i; break; }
        if (fb < 0) { seterr(err, errlen, "FMDL: sin bloque de indices"); goto done; }
        const uint64_t ioff = (uint64_t)buf_off + bo[fb][2] + 2ULL * first;
        if (nf % 3 || ioff + 2ULL * nf > len) { seterr(err, errlen, "FMDL: indices fuera"); goto done; }
        fm->nt = (int)(nf / 3);
        fm->I = (uint32_t *)malloc((size_t)nf * sizeof(uint32_t));
        if (!fm->I) { seterr(err, errlen, "sin memoria"); goto done; }
        for (uint32_t i = 0; i < nf; i++) fm->I[i] = r16(d + ioff + 2 * i);
        if (!hasP || !hasU) { seterr(err, errlen, "FMDL: malla sin posicion/UV"); goto done; }
        if (require_nrm && !hasN) { seterr(err, errlen, "FMDL sin normales autoradas (use=2)"); goto done; }
        /* pesos */
        if (want_weights && m->nbones > 0) {
            fm->W = (float *)calloc((size_t)nv * (size_t)m->nbones, sizeof(float));
            if (!fm->W) { seterr(err, errlen, "sin memoria"); goto done; }
            /* releer atributos use=1 (pesos) y use=7 (indices de hueso) */
            uint8_t *ws4 = (uint8_t *)calloc((size_t)nv * 4, 1), *in4 = (uint8_t *)calloc((size_t)nv * 4, 1);
            int gotw = 0, goti = 0;
            uint32_t fv2 = fv0;
            for (uint32_t j = 0; j < nm; j++) {
                const uint32_t lp = S[10].off + 8 * (fm_idx + j);
                if ((uint64_t)lp + 8 > len) break;
                const uint8_t *ql = d + lp;
                const uint32_t bi = ql[0], cnt = ql[1], stride = ql[2], off = r32(ql + 4);
                if (bi >= n14) continue;
                for (uint32_t q = 0; q < cnt; q++) {
                    const uint32_t vp = S[11].off + 4 * fv2++;
                    if ((uint64_t)vp + 4 > len) break;
                    const uint8_t use = d[vp];
                    const uint32_t vo = r16(d + vp + 2);
                    const uint64_t base = (uint64_t)buf_off + bo[bi][2] + off + vo;
                    if (use == 1 || use == 7) {
                        for (uint32_t v = 0; v < nv; v++) {
                            const uint64_t at = base + (uint64_t)stride * v;
                            if (at + 4 > len) break;
                            uint8_t *dst = (use == 1 ? ws4 : in4) + 4 * (size_t)v;
                            memcpy(dst, d + at, 4);
                        }
                        if (use == 1) gotw = 1; if (use == 7) goti = 1;
                    }
                }
            }
            if (gotw && goti && fm->bone_group >= 0 && fm->bone_group < ngroups) {
                const uint16_t *bg = groups[fm->bone_group]; int bgc = gcnt[fm->bone_group];
                for (uint32_t v = 0; v < nv; v++) {
                    for (int s = 0; s < 4; s++) {
                        const uint8_t w = ws4[4 * (size_t)v + s];
                        if (!w) continue;
                        const int bi = in4[4 * (size_t)v + s];
                        if (bi < bgc && bg[bi] < m->nbones)
                            fm->W[(size_t)v * m->nbones + bg[bi]] += w / 255.0f;
                    }
                }
            }
            free(ws4); free(in4);
        }
        /* si no habia normales, se calculan luego en el pipeline */
    }
    rc = 0;
done:
    for (uint32_t i = 0; i < nstr; i++) free(strings ? strings[i] : NULL);
    free(strings); free(groups); free(gcnt); free(bo);
    if (rc != 0) p21_fmdl_free(m);
    return rc;
}

int p21_fmdl_load(const char *path, p21_fmdl *m, int want_weights, int require_nrm,
                  char *err, size_t errlen) {
    size_t n = 0; uint8_t *d = read_file(path, &n);
    if (!d) { seterr(err, errlen, "no puedo abrir FMDL"); return -1; }
    int rc = p21_fmdl_load_mem(d, n, m, want_weights, require_nrm, err, errlen);
    free(d);
    return rc;
}

/* ---- FPK / CPK ---------------------------------------------------------------------- */
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }

static void chiper(uint8_t *d, size_t n) {
    uint8_t c = 0x5F, m = 0x15;
    for (size_t i = 0; i < n; i++) {
        d[i] ^= (uint8_t)(c & 0xFF);
        c = (uint8_t)(c * m);
    }
}

/* Descifra un bloque @UTF a partir de off; devuelve contenido (raw+8) en malloc y tamano. */
static uint8_t *utf_load(FILE *f, uint64_t off, size_t *out_len) {
    if (fseek(f, (long)off, SEEK_SET) != 0) return NULL;
    uint8_t h[8];
    if (fread(h, 1, 8, f) != 8) return NULL;
    size_t size8;
    if (!memcmp(h, "\x1f\x9e\xf3\xf5", 4)) {
        uint8_t hd[8]; memcpy(hd, h, 8); chiper(hd, 8);
        size8 = be32(hd + 4);
        uint8_t *raw = (uint8_t *)malloc(8 + size8);
        if (!raw) return NULL;
        if (fseek(f, (long)off, SEEK_SET) != 0 || fread(raw, 1, 8 + size8, f) != 8 + size8) { free(raw); return NULL; }
        chiper(raw, 8 + size8);
        if (memcmp(raw, "@UTF", 4)) { free(raw); return NULL; }
        *out_len = 8 + size8;
        return raw;
    }
    size8 = be32(h + 4);
    uint8_t *raw = (uint8_t *)malloc(8 + size8);
    if (!raw) return NULL;
    memcpy(raw, h, 8);
    if (fread(raw + 8, 1, size8, f) != size8) { free(raw); return NULL; }
    if (memcmp(raw, "@UTF", 4)) { free(raw); return NULL; }
    *out_len = 8 + size8;
    return raw;
}

typedef struct { char name[40]; uint8_t storage, typ; uint64_t cnum; char cstr[64]; } utf_col;

static void utf_cols(const uint8_t *content, utf_col *cols, int *ncols_out, int *rows_off,
                     int *str_off, int *row_width, int *nrows) {
    const uint32_t rows_off0 = be32(content + 0x00), str_off0 = be32(content + 0x04);
    const uint16_t ncols = be16(content + 0x10);
    const uint16_t rw = be16(content + 0x12);
    const uint32_t nr = be32(content + 0x14);
    *rows_off = (int)rows_off0; *str_off = (int)str_off0; *row_width = rw; *nrows = (int)nr;
    int pos = 0x18;
    const int n = ncols > 64 ? 64 : ncols;
    for (int i = 0; i < ncols; i++) {
        const uint8_t typeid = content[pos]; const uint32_t noff = be32(content + pos + 1);
        pos += 5;
        utf_col *c = i < 64 ? &cols[i] : NULL;
        if (c) {
            c->storage = typeid & 0xF0; c->typ = typeid & 0x0F; c->cnum = 0; c->cstr[0] = 0;
            const char *s = (const char *)(content + str_off0 + noff);
            snprintf(c->name, sizeof c->name, "%s", s);
        }
        if ((typeid & 0xF0) == 0x30) {
            if ((typeid & 0x0F) == 0x0A) {
                const uint32_t o = be32(content + pos); pos += 4;
                if (c) snprintf(c->cstr, sizeof c->cstr, "%s", (const char *)(content + str_off0 + o));
            } else if ((typeid & 0x0F) == 0x0B) { pos += 8; }
            else {
                int t = typeid & 0x0F; int sz = (t == 0 || t == 1) ? 1 : (t == 2 || t == 3) ? 2 :
                         (t == 4 || t == 5 || t == 8 || t == 10 || t == 12) ? 4 : 8;
                if (c && t < 6) {
                    uint64_t v = 0; for (int k = 0; k < sz; k++) v = (v << 8) | content[pos + k];
                    c->cnum = v;
                }
                pos += sz;
            }
        }
    }
    *ncols_out = n;
}

static uint64_t utf_num(const uint8_t *content, int typ, int pos) {
    switch (typ) {
    case 0x00: case 0x01: return content[pos];
    case 0x02: case 0x03: return be16(content + pos);
    case 0x04: case 0x05: case 0x08: case 0x0A: case 0x0C: return be32(content + pos);
    case 0x06: case 0x07: case 0x09: case 0x0B: case 0x0D: return be64(content + pos);
    default: return 0;
    }
}

static int utf_val_size(int typ) {
    switch (typ) {
    case 0x00: case 0x01: return 1;
    case 0x02: case 0x03: return 2;
    case 0x04: case 0x05: case 0x08: case 0x0A: case 0x0C: return 4;
    default: return 8;
    }
}

static int utf_str(const uint8_t *content, int str_off, uint32_t o, char *out, size_t cap) {
    const char *s = (const char *)(content + str_off + o);
    snprintf(out, cap, "%s", s);
    return 1;
}

typedef struct { char dir[250]; char file[128]; uint64_t off, size, ext; } cpk_row;

static int cpk_read_rows(FILE *f, uint64_t toc_abs, cpk_row **rows, int *nrows, char *err, size_t errlen) {
    size_t clen = 0;
    uint8_t *content = utf_load(f, toc_abs, &clen);
    if (!content) { seterr(err, errlen, "CPK: no puedo leer TOC @UTF"); return -1; }
    utf_col *cols = (utf_col *)calloc(64, sizeof *cols);
    int ncols, rows_off, str_off, rw, nr;
    const uint8_t *cnt = content + 8;
    utf_cols(cnt, cols, &ncols, &rows_off, &str_off, &rw, &nr);
    if (!cols || nr < 0 || nr > 100000) { free(cols); free(content); seterr(err, errlen, "CPK: TOC invalida"); return -1; }
    cpk_row *out = (cpk_row *)calloc((size_t)nr, sizeof *out);
    int pos = rows_off;
    for (int r = 0; r < nr; r++) {
        const int start = pos;
        for (int c = 0; c < ncols && c < 64; c++) {
            utf_col *cc = &cols[c];
            if (cc->storage == 0x30) {
                if (!strcmp(cc->name, "FileOffset")) out[r].off = cc->cnum;
                else if (!strcmp(cc->name, "FileSize")) out[r].size = cc->cnum;
                else if (!strcmp(cc->name, "ExtractSize")) out[r].ext = cc->cnum;
                else if (!strcmp(cc->name, "DirName")) snprintf(out[r].dir, sizeof out[r].dir, "%s", cc->cstr);
                else if (!strcmp(cc->name, "FileName")) snprintf(out[r].file, sizeof out[r].file, "%s", cc->cstr);
            } else if (cc->storage == 0x10) {
                /* cero */
            } else if (cc->storage == 0x50) {
                if (cc->typ == 0x0A || cc->typ == 0x0B) {
                    const uint32_t o = be32(cnt + pos);
                    if (cc->typ == 0x0A) {
                        pos += 4;
                        char s[512]; utf_str(cnt, str_off, o, s, sizeof s);
                        if (!strcmp(cc->name, "DirName")) snprintf(out[r].dir, sizeof out[r].dir, "%s", s);
                        else if (!strcmp(cc->name, "FileName")) snprintf(out[r].file, sizeof out[r].file, "%s", s);
                    } else pos += 8;
                } else {
                    const int sz = utf_val_size(cc->typ);
                    const uint64_t v = utf_num(cnt, cc->typ, pos);
                    if (!strcmp(cc->name, "FileOffset")) out[r].off = v;
                    else if (!strcmp(cc->name, "FileSize")) out[r].size = v;
                    else if (!strcmp(cc->name, "ExtractSize")) out[r].ext = v;
                    pos += sz;
                }
            }
        }
        if (pos - start != rw) { /* no abortar: algunos CPK usan otra alineacion */ }
    }
    free(cols); free(content);
    *rows = out; *nrows = nr;
    return 0;
}

static uint8_t *crilayla(const uint8_t *src, size_t slen, size_t *out_len) {
    if (slen < 0x118 || memcmp(src, "CRILAYLA", 8)) return NULL;
    const uint32_t usize = r32(src + 8), hoff = r32(src + 12);
    if (usize > 128u * 1024u * 1024u || (uint64_t)hoff + 0x110 > slen) return NULL;
    uint8_t *out = (uint8_t *)calloc((size_t)usize + 0x100, 1);
    if (!out) return NULL;
    memcpy(out + usize, src + hoff + 0x10, 0x100); /* Python: out[:0x100]=src[hoff+0x10:...] con end al final */
    /* Python escribe en out[end-done] con end=0x100+usize-1 y out[:0x100] al principio.
     * Replicamos exacto usando un buffer desplazado: out[0..0x100) = cabecera y luego
     * out[0x100 + usize - 1 - done]. */
    memset(out, 0, 0x100);
    memcpy(out, src + hoff + 0x10, 0x100);
    size_t pos = slen - 0x100 - 1;
    uint8_t pool = 0; int left = 0;
#define BITS(nn, var) do { \
        int _n = (nn); uint64_t _v = 0; \
        while (_n) { \
            if (left == 0) { if (pos == 0) break; pool = src[pos--]; left = 8; } \
            int _k = left < _n ? left : _n; \
            _v = (_v << _k) | ((pool >> (left - _k)) & ((1u << _k) - 1)); \
            left -= _k; _n -= _k; \
        } \
        var = _v; \
    } while (0)
    const size_t end = 0x100 + usize - 1;
    size_t done = 0;
    while (done < usize) {
        uint64_t bit; BITS(1, bit);
        if (bit) {
            uint64_t x; BITS(13, x);
            size_t ref = end - done + (size_t)x + 3;
            size_t length = 3;
            int broke = 0;
            const int lvls[4] = { 2, 3, 5, 8 };
            for (int li = 0; li < 4; li++) {
                BITS(lvls[li], x);
                length += (size_t)x;
                if (x != ((1u << lvls[li]) - 1)) { broke = 1; break; }
            }
            if (!broke) {
                for (;;) { BITS(8, x); length += (size_t)x; if (x != 255) break; }
            }
            for (size_t k = 0; k < length && done < usize; k++) {
                if (ref >= (size_t)usize + 0x100) break;
                out[end - done] = out[ref];
                ref--; done++;
            }
        } else {
            uint64_t x; BITS(8, x);
            if (done >= usize) break;
            out[end - done] = (uint8_t)x;
            done++;
        }
    }
#undef BITS
    /* mover los 0x100 de cabecera al final? Python: out[:0x100] se sobrescribe; el resultado
     * util es out[:usize+0x100] con cabecera al principio. Nuestra copia en out[0..0x100)
     * ya esta y los datos se escribieron desde end hacia atras=out[0x100..]; correcto. */
    *out_len = (size_t)usize + 0x100;
    return out;
}

static int fpk_find(const uint8_t *d, size_t len, const char *want, const uint8_t **out, size_t *outlen) {
    if (len < 0x30 || memcmp(d, "foxfpk", 6)) return 0;
    const uint32_t n = r32(d + 0x24);
    if (n > 100000 || 0x30 + (uint64_t)n * 0x30 > len) return 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *q = d + 0x30 + (size_t)i * 0x30;
        const uint64_t off = r64(q), size = r64(q + 8), no = r64(q + 16);
        if (no >= len) continue;
        const char *nm = (const char *)(d + no);
        const char *base = strrchr(nm, '/');
        base = base ? base + 1 : nm;
        if (!strcmp(base, want) && off + size <= len) { *out = d + off; *outlen = (size_t)size; return 1; }
    }
    return 0;
}

void p21_common_free(p21_common *c) {
    if (!c) return;
    free(c->eye_fmdl); free(c->mouth_fmdl); free(c->oral_ftex); free(c->eyelash_ftex);
    free(c->sclera_ftex); free(c->color_ftex);
    memset(c, 0, sizeof *c);
}

int p21_common_load(const char *dt00_cpk, int eye_color, p21_common *c, char *err, size_t errlen) {
    memset(c, 0, sizeof *c);
    FILE *f = fopen(dt00_cpk, "rb");
    if (!f) { if (err && errlen) snprintf(err, errlen, "no puedo abrir dt00_x64.cpk: %s", dt00_cpk); return -1; }
    int rc = -1;
    /* cabecera CPK: row 0 en @UTF de 0x10 */
    uint8_t *hcontent = NULL; cpk_row *hrows = NULL; int hn = 0;
    size_t clen = 0;
    hcontent = utf_load(f, 0x10, &clen);
    cpk_row *toc = NULL; int ntoc = 0;
    uint64_t toc_off = 0, content_off = 0;
    if (hcontent) {
        utf_col *cols = (utf_col *)calloc(64, sizeof *cols);
        int ncols, rows_off, str_off, rw, nr;
        utf_cols(hcontent + 8, cols, &ncols, &rows_off, &str_off, &rw, &nr);
        if (nr > 0) {
            int pos = rows_off;
            for (int c = 0; c < ncols && c < 64; c++) {
                utf_col *cc = &cols[c];
                if (cc->storage == 0x30) { }
                else if (cc->storage == 0x10) { }
                else if (cc->storage == 0x50) {
                    if (cc->typ == 0x0A) pos += 4;
                    else if (cc->typ == 0x0B) pos += 8;
                    else {
                        uint64_t v = utf_num(hcontent + 8, cc->typ, pos);
                        pos += utf_val_size(cc->typ);
                        if (!strcmp(cc->name, "TocOffset")) toc_off = v;
                        else if (!strcmp(cc->name, "ContentOffset")) content_off = v;
                    }
                }
            }
        }
        free(cols); free(hcontent);
    }
    if (!toc_off) { seterr(err, errlen, "dt00_x64.cpk: cabecera sin TocOffset"); goto done; }
    if (cpk_read_rows(f, toc_off + 0x10, &toc, &ntoc, err, errlen) != 0) goto done;
    hrows = toc; hn = ntoc; toc = NULL; ntoc = 0;
    const uint64_t add = content_off < toc_off ? content_off : toc_off;
    const uint8_t *common_fpk = NULL; size_t common_len = 0;
    char color_name[80]; snprintf(color_name, sizeof color_name, "eye_color_sub_%02d_", eye_color);
    for (int i = 0; i < hn; i++) {
        cpk_row *r = &hrows[i];
        char low[400]; snprintf(low, sizeof low, "%s/%s", r->dir, r->file);
        for (char *p = low; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;
        const uint8_t *data = NULL; size_t dlen = 0; uint8_t *tmp = NULL;
        int want_common = !strcmp(r->file, "common_package.fpk");
        int want_sclera = !strcmp(r->file, "cm_eyes0_def_bsm.ftex") && strstr(low, "sourceimages");
        int want_oral = !strcmp(r->file, "oral_bsm.ftex") && strstr(low, "sourceimages");
        int want_lash = !strcmp(r->file, "face_eyelash_alp.ftex") && strstr(low, "sourceimages");
        int want_color = !strncmp(r->file, color_name, strlen(color_name)) && strstr(r->file, ".ftex") && strstr(low, "sourceimages");
        if (!(want_common || want_sclera || want_oral || want_lash || want_color)) continue;
        if (r->off + r->size > (uint64_t)0x7FFFFFFFFFFFFF) continue;
        if (fseek(f, (long)(add + r->off), SEEK_SET) != 0) continue;
        tmp = (uint8_t *)malloc((size_t)r->size);
        if (!tmp || fread(tmp, 1, (size_t)r->size, f) != (size_t)r->size) { free(tmp); continue; }
        data = tmp; dlen = (size_t)r->size;
        if (dlen >= 8 && !memcmp(tmp, "CRILAYLA", 8)) {
            size_t outlen = 0;
            uint8_t *dec = crilayla(tmp, dlen, &outlen);
            if (dec) { free(tmp); tmp = dec; data = dec; dlen = outlen; }
        }
        if (want_common) { common_fpk = data; common_len = dlen; tmp = NULL; continue; }
        uint8_t *dup = (uint8_t *)malloc(dlen);
        if (dup) memcpy(dup, data, dlen);
        if (want_sclera) { free(c->sclera_ftex); c->sclera_ftex = dup; c->sclera_len = dup ? dlen : 0; }
        else if (want_oral) { free(c->oral_ftex); c->oral_ftex = dup; c->oral_len = dup ? dlen : 0; }
        else if (want_lash) { free(c->eyelash_ftex); c->eyelash_ftex = dup; c->eyelash_len = dup ? dlen : 0; }
        else if (want_color) { free(c->color_ftex); c->color_ftex = dup; c->color_len = dup ? dlen : 0; }
        free(tmp);
    }
    if (common_fpk) {
        const uint8_t *q = NULL; size_t qn = 0;
        if (fpk_find(common_fpk, common_len, "eye_new.fmdl", &q, &qn)) {
            c->eye_fmdl = (uint8_t *)malloc(qn);
            if (c->eye_fmdl) { memcpy(c->eye_fmdl, q, qn); c->eye_len = qn; }
        }
        if (fpk_find(common_fpk, common_len, "mouth.fmdl", &q, &qn)) {
            c->mouth_fmdl = (uint8_t *)malloc(qn);
            if (c->mouth_fmdl) { memcpy(c->mouth_fmdl, q, qn); c->mouth_len = qn; }
        }
        free((void *)common_fpk);
        common_fpk = NULL;
    }
    if (!c->eye_fmdl || !c->oral_ftex || !c->eyelash_ftex || !c->sclera_ftex || !c->color_ftex) {
        seterr(err, errlen, "dt00_x64.cpk no contiene los ficheros comunes esperados de PES 2021");
        goto done;
    }
    rc = 0;
done:
    free(hrows); free(toc);
    fclose(f);
    if (rc != 0) p21_common_free(c);
    return rc;
}

/* ---- busqueda recursiva de ficheros -------------------------------------------------- */
static int find_rec(const char *dir, const char *basename, char *out, size_t cap, int depth) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char path[1200];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 8) found = find_rec(path, basename, out, cap, depth + 1);
        } else if (S_ISREG(st.st_mode) && !strcasecmp(e->d_name, basename)) {
            snprintf(out, cap, "%s", path);
            found = 1;
        }
    }
    closedir(d);
    return found;
}

int p21_find_file(const char *root, const char *basename, char *out, size_t outcap) {
    return find_rec(root, basename, out, outcap, 0);
}
