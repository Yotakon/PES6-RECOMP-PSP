/* PES6PORT — importadores a p6m_model: P6M, P6M1/P6MF, P6M2, OBJ, glTF/GLB. */
#include "p6m.h"
#include "p6m_import.h"

#include "png.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

static uint8_t *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *d = malloc((size_t)n ? (size_t)n : 1);
    if (!d || (n && fread(d, 1, (size_t)n, f) != (size_t)n)) { free(d); fclose(f); return NULL; }
    fclose(f); *len = (size_t)n; return d;
}
static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static void dir_of(const char *path, char *dir, size_t cap) {
    snprintf(dir, cap, "%s", path);
    char *s = strrchr(dir, '/');
    if (s) *s = 0; else snprintf(dir, cap, ".");
}

/* ---- constructor de geometria sin indices (cada esquina es un vertice) ---- */
typedef struct {
    float *pos, *nrm, *uv;
    uint32_t *tri_mat;
    uint32_t nv, nt, capv, capt;
    char err[160];
} build;

static int build_grow(build *b) {
    if (b->nv + 3 > b->capv) {
        uint32_t c = b->capv ? b->capv * 2 : 1024;
        float *p = realloc(b->pos, (size_t)c * 3 * sizeof(float));
        float *n = realloc(b->nrm, (size_t)c * 3 * sizeof(float));
        float *t = realloc(b->uv, (size_t)c * 2 * sizeof(float));
        if (!p || !n || !t) { snprintf(b->err, sizeof b->err, "sin memoria"); return 0; }
        b->pos = p; b->nrm = n; b->uv = t; b->capv = c;
    }
    if (b->nt + 1 > b->capt) {
        uint32_t c = b->capt ? b->capt * 2 : 1024;
        uint32_t *q = realloc(b->tri_mat, (size_t)c * sizeof *q);
        if (!q) { snprintf(b->err, sizeof b->err, "sin memoria"); return 0; }
        b->tri_mat = q; b->capt = c;
    }
    return 1;
}
static int build_tri(build *b, const float p[3][3], const float n[3][3], const float t[3][2], uint32_t mat) {
    if (!build_grow(b)) return 0;
    for (int k = 0; k < 3; k++) {
        uint32_t v = b->nv++;
        memcpy(b->pos + 3 * v, p[k], 12);
        memcpy(b->nrm + 3 * v, n[k], 12);
        b->uv[2 * v] = t[k][0]; b->uv[2 * v + 1] = t[k][1];
    }
    b->tri_mat[b->nt++] = mat;
    return 1;
}
static void build_free(build *b) { free(b->pos); free(b->nrm); free(b->uv); free(b->tri_mat); memset(b, 0, sizeof *b); }

static void compute_normal(const float p[3][3], float *n) {
    float ux = p[1][0]-p[0][0], uy = p[1][1]-p[0][1], uz = p[1][2]-p[0][2];
    float vx = p[2][0]-p[0][0], vy = p[2][1]-p[0][1], vz = p[2][2]-p[0][2];
    n[0] = uy*vz - uz*vy; n[1] = uz*vx - ux*vz; n[2] = ux*vy - uy*vx;
    float l = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
    if (l > 1e-20f) { n[0] /= l; n[1] /= l; n[2] /= l; } else { n[0] = 0; n[1] = 0; n[2] = 1; }
}

/* Transfiere build + materiales/texturas a p6m_model, agrupando secciones por material. */
static void build_finish(build *b, p6m_model *m) {
    p6m_mat *mats_keep = m->mats; uint32_t nmats_keep = m->nmats;
    p6m_tex *tex_keep = m->tex; uint32_t ntex_keep = m->ntex;
    char src[128]; memcpy(src, m->source, sizeof src);
    p6m_model_init(m);
    m->mats = mats_keep; m->nmats = nmats_keep; m->tex = tex_keep; m->ntex = ntex_keep;
    memcpy(m->source, src, sizeof src);
    uint32_t nmats = nmats_keep, ntex = ntex_keep;
    uint32_t nv = b->nv, nt = b->nt;
    m->nv = nv; m->nt = nt;
    m->pos = b->pos; m->nrm = b->nrm; m->uv = b->uv;
    b->pos = b->nrm = b->uv = NULL;
    m->rgba = malloc((size_t)nv * 4);
    m->joints = calloc((size_t)nv, 4);
    m->weights = calloc((size_t)nv, 4);
    m->idx = malloc((size_t)nt * 3 * sizeof(uint32_t));
    if (!m->rgba || !m->joints || !m->weights || !m->idx) { build_free(b); p6m_model_free(m); return; }
    for (uint32_t i = 0; i < nv; i++) { m->rgba[4*i] = m->rgba[4*i+1] = m->rgba[4*i+2] = 255; m->rgba[4*i+3] = 255; }
    /* secciones ordenadas por material */
    uint32_t used = 0;
    m->sec = calloc(nmats ? nmats : 1, sizeof(p6m_section));
    if (!m->sec) { build_free(b); p6m_model_free(m); return; }
    for (uint32_t mat = 0; mat < (nmats ? nmats : 1); mat++) {
        uint32_t first = used * 3, count = 0;
        for (uint32_t t = 0; t < nt; t++) {
            if ((nmats ? b->tri_mat[t] : 0) != mat) continue;
            for (int k = 0; k < 3; k++) m->idx[used * 3 + k] = t * 3 + (uint32_t)k;
            used++; count += 3;
        }
        if (!count) continue;
        p6m_section *s = &m->sec[m->nsec++];
        memset(s, 0, sizeof *s);
        s->node = 8; s->cat = 0; s->mat = mat; s->first_index = first; s->index_count = count;
    }
    (void)ntex;
    build_free(b);
}

/* ---- P6M1 + P6MF (migracion) ------------------------------------------------ */
static int import_p6m1(const uint8_t *d, size_t len, p6m_model *m, char *err, size_t errlen) {
    if (len < 16 || memcmp(d, "P6M1", 4) || le32(d + 4) != 1) { snprintf(err, errlen, "P6M1 invalido"); return -1; }
    uint32_t nv = le32(d + 8), nt = le32(d + 12);
    if (!nv || !nt || 16 + (uint64_t)nv * 32 + (uint64_t)nt * 12 > len) { snprintf(err, errlen, "P6M1: tamano"); return -1; }
    p6m_model_init(m);
    m->nv = nv; m->nt = nt;
    m->pos = malloc((size_t)nv * 3 * 4); m->nrm = malloc((size_t)nv * 3 * 4);
    m->uv = malloc((size_t)nv * 2 * 4); m->rgba = malloc((size_t)nv * 4);
    m->joints = calloc(nv, 4); m->weights = calloc(nv, 4);
    m->idx = malloc((size_t)nt * 3 * 4); m->sec = calloc(1, sizeof(p6m_section));
    if (!m->pos || !m->nrm || !m->uv || !m->rgba || !m->joints || !m->weights || !m->idx || !m->sec) {
        p6m_model_free(m); snprintf(err, errlen, "sin memoria"); return -1;
    }
    for (uint32_t i = 0; i < nv; i++) {
        const uint8_t *q = d + 16 + (size_t)i * 32;
        for (int k = 0; k < 3; k++) { float f; memcpy(&f, q + 4*k, 4); m->pos[3*i+k] = f; }
        for (int k = 0; k < 2; k++) { float f; memcpy(&f, q + 12 + 4*k, 4); m->uv[2*i+k] = f; }
        for (int k = 0; k < 3; k++) { float f; memcpy(&f, q + 20 + 4*k, 4); m->nrm[3*i+k] = f; }
        m->rgba[4*i] = m->rgba[4*i+1] = m->rgba[4*i+2] = m->rgba[4*i+3] = 255;
    }
    memcpy(m->idx, d + 16 + (size_t)nv * 32, (size_t)nt * 12);
    m->sec[0].node = 8; m->sec[0].mat = 0; m->sec[0].index_count = nt * 3; m->nsec = 1;
    p6m_mat mat; p6m_mat_default(&mat); strcpy(mat.name, "default");
    p6m_add_mat(m, &mat);
    return 0;
}

static void import_morph_file(const char *path, p6m_model *m) {
    char p[900]; snprintf(p, sizeof p, "%s", path);
    char *dot = strrchr(p, '.');
    if (!dot) return;
    snprintf(dot, sizeof p - (size_t)(dot - p), ".morf");
    size_t n = 0; uint8_t *d = read_file(p, &n);
    if (!d) return;
    if (n >= 16 && !memcmp(d, "P6MF", 4) && le32(d + 4) == 1 && le32(d + 8) == m->nv) {
        uint32_t nc = le32(d + 12);
        if (nc > 256) nc = 256;
        m->morph = calloc(nc, sizeof(p6m_morph_chan));
        if (m->morph) {
            size_t at = 16;
            for (uint32_t t = 0; t < nc; t++) {
                if (at + 4 > n) { free(d); return; }
                uint32_t cnt = le32(d + at); at += 4;
                if (cnt > m->nv || at + (size_t)cnt * 16 > n) { free(d); return; }
                p6m_morph_chan *c = &m->morph[m->nmorph];
                snprintf(c->name, sizeof c->name, "gesture_%u", t);
                c->count = cnt;
                c->flags = P6M_MORPH_POS;
                c->weight = 0.0f;
                c->vidx = malloc((size_t)cnt * 4); c->dv = malloc((size_t)cnt * 12);
                if (cnt && (!c->vidx || !c->dv)) { free(d); return; }
                for (uint32_t k = 0; k < cnt; k++, at += 16) {
                    c->vidx[k] = le32(d + at);
                    for (int v = 0; v < 3; v++) { float f; memcpy(&f, d + at + 4 + 4*v, 4); c->dv[3*k+v] = f; }
                }
                m->nmorph++;
            }
            if (at + 4 <= n) {
                uint32_t q = le32(d + at); at += 4;
                if (at + 4ull * q + 16 <= n && !memcmp(d + at + 4ull * q, "PART", 4)) {
                    for (int k = 0; k < 3; k++) m->part[k] = le32(d + at + 4ull * q + 4 + 4*k);
                }
            }
        }
    }
    free(d);
}

/* ---- OBJ -------------------------------------------------------------------- */
typedef struct { char name[64], tex[600]; int tex_idx; } omat;
static int obj_mat(omat **ms, int *nm, int *cap, const char *name) {
    for (int i = 0; i < *nm; i++) if (!strcmp((*ms)[i].name, name)) return i;
    if (*nm == *cap) {
        int c = *cap ? *cap * 2 : 8;
        omat *q = realloc(*ms, (size_t)c * sizeof *q);
        if (!q) return 0;
        *ms = q; *cap = c;
    }
    memset(&(*ms)[*nm], 0, sizeof (*ms)[0]);
    snprintf((*ms)[*nm].name, 64, "%s", name);
    (*ms)[*nm].tex_idx = -1;
    return (*nm)++;
}
static int parse_obj(const char *path, p6m_model *m, char *err, size_t errlen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, errlen, "no puedo abrir %s", path); return -1; }
    float *vp = NULL, *vt = NULL, *vn = NULL; size_t nvp = 0, nvt = 0, nvn = 0, cvp = 0, cvt = 0, cvn = 0;
    char dir[800]; dir_of(path, dir, sizeof dir);
    omat *mats = NULL; int nmats = 0, cmats = 0;
    int cur = obj_mat(&mats, &nmats, &cmats, "default");
    build b = {0};
    char line[2048];
    int ok = 1;
    while (ok && fgets(line, sizeof line, f)) {
        char *s = line; while (*s == ' ' || *s == '\t') s++;
        if (s[0] == '#' || s[0] == '\n' || s[0] == '\r' || !s[0]) continue;
        if (!strncmp(s, "v ", 2)) {
            float x, y, z; if (sscanf(s + 2, "%f %f %f", &x, &y, &z) < 3) continue;
            if (nvp + 1 > cvp) { cvp = cvp ? cvp * 2 : 1024; vp = realloc(vp, cvp * 3 * sizeof(float)); if (!vp) { ok = 0; break; } }
            vp[3*nvp] = x; vp[3*nvp+1] = y; vp[3*nvp+2] = z; nvp++;
        } else if (!strncmp(s, "vt ", 3)) {
            float x, y; if (sscanf(s + 3, "%f %f", &x, &y) < 2) continue;
            if (nvt + 1 > cvt) { cvt = cvt ? cvt * 2 : 1024; vt = realloc(vt, cvt * 2 * sizeof(float)); if (!vt) { ok = 0; break; } }
            vt[2*nvt] = x; vt[2*nvt+1] = y; nvt++;
        } else if (!strncmp(s, "vn ", 3)) {
            float x, y, z; if (sscanf(s + 3, "%f %f %f", &x, &y, &z) < 3) continue;
            if (nvn + 1 > cvn) { cvn = cvn ? cvn * 2 : 1024; vn = realloc(vn, cvn * 3 * sizeof(float)); if (!vn) { ok = 0; break; } }
            vn[3*nvn] = x; vn[3*nvn+1] = y; vn[3*nvn+2] = z; nvn++;
        } else if (!strncmp(s, "usemtl ", 7)) {
            char name[64]; if (sscanf(s + 7, "%63s", name) == 1) cur = obj_mat(&mats, &nmats, &cmats, name);
        } else if (!strncmp(s, "mtllib ", 8)) {
            char lib[600]; if (sscanf(s + 8, "%599s", lib) == 1) {
                char lp[1400]; if (lib[0] == '/') snprintf(lp, sizeof lp, "%s", lib); else snprintf(lp, sizeof lp, "%s/%s", dir, lib);
                FILE *mf = fopen(lp, "rb");
                if (mf) {
                    char ml[1024]; omat *curm = NULL; int cm = -1;
                    while (fgets(ml, sizeof ml, mf)) {
                        char *p = ml; while (*p == ' ' || *p == '\t') p++;
                        if (!strncmp(p, "newmtl ", 7)) { char nm[64]; if (sscanf(p + 7, "%63s", nm) == 1) { cm = obj_mat(&mats, &nmats, &cmats, nm); curm = &mats[cm]; } }
                        else if (!strncmp(p, "map_Kd ", 7) && curm) { sscanf(p + 7, "%599s", curm->tex); }
                    }
                    fclose(mf);
                }
            }
        } else if (!strncmp(s, "f ", 2)) {
            char *save = NULL, *tok = strtok_r(s + 2, " \t\r\n", &save);
            int idx[64][3], n = 0;
            while (tok && n < 64) {
                int vi = 0, ti = 0, ni = 0;
                char *sl1 = strchr(tok, '/');
                vi = atoi(tok);
                if (sl1) {
                    if (sl1[1] != '/') ti = atoi(sl1 + 1);
                    char *sl2 = strchr(sl1 + 1, '/');
                    if (sl2) ni = atoi(sl2 + 1);
                }
                if (vi < 0) vi = (int)nvp + vi + 1;
                if (ti < 0) ti = (int)nvt + ti + 1;
                if (ni < 0) ni = (int)nvn + ni + 1;
                if (vi < 1 || (size_t)vi > nvp) { ok = 0; break; }
                idx[n][0] = vi - 1; idx[n][1] = ti > 0 ? ti - 1 : -1; idx[n][2] = ni > 0 ? ni - 1 : -1; n++;
                tok = strtok_r(NULL, " \t\r\n", &save);
            }
            for (int k = 1; ok && k + 1 < n; k++) {
                int corners[3] = { 0, k, k + 1 };
                float pp[3][3], nn[3][3], tt[3][2];
                for (int c = 0; c < 3; c++) {
                    int ci = corners[c];
                    int vi = idx[ci][0];
                    for (int a = 0; a < 3; a++) pp[c][a] = vp[3*(size_t)vi + a];
                    if (idx[ci][1] >= 0 && (size_t)idx[ci][1] < nvt) {
                        tt[c][0] = vt[2*(size_t)idx[ci][1]]; tt[c][1] = 1.0f - vt[2*(size_t)idx[ci][1]+1];
                    } else { tt[c][0] = tt[c][1] = 0; }
                    if (idx[ci][2] >= 0 && (size_t)idx[ci][2] < nvn) {
                        for (int a = 0; a < 3; a++) nn[c][a] = vn[3*(size_t)idx[ci][2] + a];
                    } else compute_normal(pp, nn[c]);
                }
                if (!build_tri(&b, pp, nn, tt, (uint32_t)cur)) { ok = 0; break; }
            }
        }
    }
    fclose(f);
    /* materiales y texturas OBJ */
    p6m_model_init(m);
    if (ok && nmats) {
        m->mats = calloc((size_t)nmats, sizeof(p6m_mat));
        if (!m->mats) ok = 0;
        for (int i = 0; ok && i < nmats; i++) {
            p6m_mat_default(&m->mats[i]);
            snprintf(m->mats[i].name, sizeof m->mats[i].name, "%s", mats[i].name);
            if (mats[i].tex[0]) {
                char tp[1400]; if (mats[i].tex[0] == '/') snprintf(tp, sizeof tp, "%s", mats[i].tex); else snprintf(tp, sizeof tp, "%s/%s", dir, mats[i].tex);
                int w = 0, h = 0; uint32_t *px = pes6_png_load(tp, &w, &h);
                if (px) {
                    int ti = p6m_add_tex_rgba(m, (const uint8_t *)px, w, h);
                    free(px);
                    if (ti >= 0) m->mats[i].tex = ti;
                }
            }
        }
        if (ok) m->nmats = (uint32_t)nmats;
    }
    if (ok && !m->nmats) {
        p6m_mat def; p6m_mat_default(&def); strcpy(def.name, "default"); p6m_add_mat(m, &def);
    }
    free(vp); free(vt); free(vn); free(mats);
    if (!ok) { build_free(&b); p6m_model_free(m); snprintf(err, errlen, "OBJ invalido"); return -1; }
    build_finish(&b, m);
    return 0;
}

/* ---- JSON minimo (glTF/GLB) -------------------------------------------------- */
typedef struct jval jval;
typedef struct { char *key; jval *val; } jpair;
struct jval {
    int type; /* 0 null, 1 bool, 2 num, 3 str, 4 arr, 5 obj */
    double num;
    char *str;
    int n;
    jval **arr;
    jpair *obj;
};
typedef struct { const char *s; size_t n, p; int depth; } jparse;

static void jskip(jparse *j) {
    while (j->p < j->n && (j->s[j->p] == ' ' || j->s[j->p] == '\t' || j->s[j->p] == '\n' || j->s[j->p] == '\r')) j->p++;
}
static jval *jnew(int type) { jval *v = calloc(1, sizeof *v); if (v) v->type = type; return v; }
static void jfree(jval *v) {
    if (!v) return;
    if (v->type == 3) free(v->str);
    if (v->type == 4) { for (int i = 0; i < v->n; i++) jfree(v->arr[i]); free(v->arr); }
    if (v->type == 5) { for (int i = 0; i < v->n; i++) { free(v->obj[i].key); jfree(v->obj[i].val); } free(v->obj); }
    free(v);
}
static jval *jparse_val(jparse *j);
static char *jparse_str(jparse *j) {
    if (j->p >= j->n || j->s[j->p] != '"') return NULL;
    j->p++;
    size_t cap = 256, n = 0; char *out = malloc(cap);
    if (!out) return NULL;
    while (j->p < j->n && j->s[j->p] != '"') {
        char c = j->s[j->p++];
        if (c == '\\' && j->p < j->n) {
            char e = j->s[j->p++];
            if (e == 'n') c = '\n'; else if (e == 't') c = '\t'; else if (e == 'r') c = '\r';
            else if (e == 'u' && j->p + 4 <= j->n) { unsigned cp = 0; for (int k = 0; k < 4; k++) { char h = j->s[j->p++]; cp = cp * 16 + (h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : 0); } c = cp < 128 ? (char)cp : '?'; }
            else c = e;
        }
        if (n + 2 > cap) { cap *= 2; char *q = realloc(out, cap); if (!q) { free(out); return NULL; } out = q; }
        out[n++] = c;
    }
    if (j->p < j->n) j->p++;
    out[n] = 0; return out;
}
static jval *jparse_val(jparse *j) {
    if (j->depth > 128) return NULL;
    jskip(j);
    if (j->p >= j->n) return NULL;
    char c = j->s[j->p];
    if (c == '{') {
        j->p++; j->depth++;
        jval *v = jnew(5); if (!v) return NULL;
        for (;;) {
            jskip(j);
            if (j->p < j->n && j->s[j->p] == '}') { j->p++; break; }
            char *key = jparse_str(j); if (!key) { jfree(v); return NULL; }
            jskip(j); if (j->p >= j->n || j->s[j->p] != ':') { free(key); jfree(v); return NULL; }
            j->p++;
            jval *val = jparse_val(j); if (!val) { free(key); jfree(v); return NULL; }
            jpair *q = realloc(v->obj, (size_t)(v->n + 1) * sizeof *q);
            if (!q) { free(key); jfree(val); jfree(v); return NULL; }
            v->obj = q; v->obj[v->n].key = key; v->obj[v->n].val = val; v->n++;
            jskip(j);
            if (j->p < j->n && j->s[j->p] == ',') { j->p++; continue; }
            if (j->p < j->n && j->s[j->p] == '}') { j->p++; break; }
            jfree(v); return NULL;
        }
        j->depth--; return v;
    }
    if (c == '[') {
        j->p++; j->depth++;
        jval *v = jnew(4); if (!v) return NULL;
        for (;;) {
            jskip(j);
            if (j->p < j->n && j->s[j->p] == ']') { j->p++; break; }
            jval *val = jparse_val(j); if (!val) { jfree(v); return NULL; }
            jval **q = realloc(v->arr, (size_t)(v->n + 1) * sizeof *q);
            if (!q) { jfree(val); jfree(v); return NULL; }
            v->arr = q; v->arr[v->n++] = val;
            jskip(j);
            if (j->p < j->n && j->s[j->p] == ',') { j->p++; continue; }
            if (j->p < j->n && j->s[j->p] == ']') { j->p++; break; }
            jfree(v); return NULL;
        }
        j->depth--; return v;
    }
    if (c == '"') { char *s = jparse_str(j); if (!s) return NULL; jval *v = jnew(3); if (v) v->str = s; else free(s); return v; }
    if (!strncmp(j->s + j->p, "true", 4)) { j->p += 4; jval *v = jnew(1); if (v) v->num = 1; return v; }
    if (!strncmp(j->s + j->p, "false", 5)) { j->p += 5; jval *v = jnew(1); if (v) v->num = 0; return v; }
    if (!strncmp(j->s + j->p, "null", 4)) { j->p += 4; return jnew(0); }
    char *end = NULL;
    double d = strtod(j->s + j->p, &end);
    if (end == j->s + j->p) return NULL;
    j->p = (size_t)(end - j->s);
    jval *v = jnew(2); if (v) v->num = d; return v;
}
static jval *jget(const jval *v, const char *key) {
    if (!v || v->type != 5) return NULL;
    for (int i = 0; i < v->n; i++) if (!strcmp(v->obj[i].key, key)) return v->obj[i].val;
    return NULL;
}
static jval *jidx(const jval *v, int i) { return v && v->type == 4 && i >= 0 && i < v->n ? v->arr[i] : NULL; }
static int jint(const jval *v, int def) { return v && (v->type == 2 || v->type == 1) ? (int)v->num : def; }
static double jnum(const jval *v, double def) { return v && (v->type == 2 || v->type == 1) ? v->num : def; }
static const char *jstr(const jval *v) { return v && v->type == 3 ? v->str : NULL; }

/* ---- glTF/GLB ---------------------------------------------------------------- */
typedef struct { const uint8_t *d; size_t n; } gbuf;
typedef struct { jval *root; gbuf *buf; int nbuf; char dir[800]; } gctx;

static int g_accessor(const gctx *g, int acc, float **out, uint32_t *count, int *ncomp) {
    jval *ac = jidx(jget(g->root, "accessors"), acc);
    if (!ac) return -1;
    int bv_i = jint(jget(ac, "bufferView"), -1), comp = jint(jget(ac, "componentType"), 0);
    int cnt = jint(jget(ac, "count"), 0);
    const char *tp = jstr(jget(ac, "type"));
    int nc = tp && !strcmp(tp, "SCALAR") ? 1 : tp && !strcmp(tp, "VEC2") ? 2 : tp && !strcmp(tp, "VEC3") ? 3 :
             tp && !strcmp(tp, "VEC4") ? 4 : tp && !strcmp(tp, "MAT4") ? 16 : 0;
    if (bv_i < 0 || cnt <= 0 || cnt > 4000000 || !nc) return -1;
    jval *bv = jidx(jget(g->root, "bufferViews"), bv_i);
    int bi = jint(jget(bv, "buffer"), -1), boff = jint(jget(bv, "byteOffset"), 0);
    int blen = jint(jget(bv, "byteLength"), 0), stride = jint(jget(bv, "byteStride"), 0);
    int aoff = jint(jget(ac, "byteOffset"), 0);
    int norm = jint(jget(ac, "normalized"), 0);
    int csz = comp == 5120 || comp == 5121 ? 1 : comp == 5122 || comp == 5123 ? 2 : 4;
    if (!stride) stride = csz * nc;
    if (bi < 0 || bi >= g->nbuf) return -1;
    const uint8_t *base = g->buf[bi].d;
    size_t bl = g->buf[bi].n;
    if (boff < 0 || blen < 0 || boff + (size_t)blen > bl) return -1;
    if (stride < csz * nc) return -1;
    uint64_t need = (uint64_t)aoff + (uint64_t)(cnt - 1) * stride + (uint64_t)csz * nc;
    if (need > (uint64_t)blen) return -1;
    float *f = malloc((size_t)cnt * nc * sizeof(float));
    if (!f) return -1;
    for (int i = 0; i < cnt; i++) {
        const uint8_t *q = base + boff + (size_t)aoff + (size_t)i * stride;
        for (int k = 0; k < nc; k++) {
            const uint8_t *e = q + k * csz;
            double v = 0;
            if (comp == 5126) { float x; memcpy(&x, e, 4); v = x; }
            else if (comp == 5125) { uint32_t x; memcpy(&x, e, 4); v = x; }
            else if (comp == 5123) { uint16_t x = le16(e); v = norm ? x / 65535.0 : x; }
            else if (comp == 5122) { int16_t x; memcpy(&x, e, 2); v = norm ? (x < 0 ? x / 32768.0 : x / 32767.0) : x; }
            else if (comp == 5121) { v = norm ? e[0] / 255.0 : e[0]; }
            else if (comp == 5120) { v = norm ? (signed char)e[0] / 127.0 : (signed char)e[0]; }
            f[(size_t)i * nc + k] = (float)v;
        }
    }
    *out = f; *count = (uint32_t)cnt; *ncomp = nc;
    return 0;
}

static void mat_ident(float m[16]) { memset(m, 0, 64); m[0] = m[5] = m[10] = m[15] = 1; }
static void mat_mul(float o[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) {
        float s = 0; for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
        o[c * 4 + r] = s;
    }
}
static void trs_mat(const float t[3], const float q[4], const float s[3], float m[16]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float l = sqrtf(x*x + y*y + z*z + w*w); if (l < 1e-12f) { x = y = z = 0; w = 1; l = 1; }
    x /= l; y /= l; z /= l; w /= l;
    m[0] = (1 - 2*y*y - 2*z*z) * s[0]; m[1] = (2*x*y + 2*z*w) * s[0]; m[2] = (2*x*z - 2*y*w) * s[0]; m[3] = 0;
    m[4] = (2*x*y - 2*z*w) * s[1]; m[5] = (1 - 2*x*x - 2*z*z) * s[1]; m[6] = (2*y*z + 2*x*w) * s[1]; m[7] = 0;
    m[8] = (2*x*z + 2*y*w) * s[2]; m[9] = (2*y*z - 2*x*w) * s[2]; m[10] = (1 - 2*x*x - 2*y*y) * s[2]; m[11] = 0;
    m[12] = t[0]; m[13] = t[1]; m[14] = t[2]; m[15] = 1;
}
static void node_local(jval *node, float m[16]) {
    jval *mm = jget(node, "matrix");
    if (mm && mm->type == 4 && mm->n == 16) { for (int i = 0; i < 16; i++) m[i] = (float)jnum(jidx(mm, i), 0); return; }
    float t[3] = {0,0,0}, q[4] = {0,0,0,1}, s[3] = {1,1,1};
    jval *jt = jget(node, "translation"), *jr = jget(node, "rotation"), *js = jget(node, "scale");
    if (jt && jt->type == 4) for (int i = 0; i < 3 && i < jt->n; i++) t[i] = (float)jnum(jidx(jt, i), 0);
    if (jr && jr->type == 4) for (int i = 0; i < 4 && i < jr->n; i++) q[i] = (float)jnum(jidx(jr, i), 0);
    if (js && js->type == 4) for (int i = 0; i < 3 && i < js->n; i++) s[i] = (float)jnum(jidx(js, i), 1);
    trs_mat(t, q, s, m);
}
static void node_world(const gctx *g, int node_i, float out[16], int depth) {
    jval *nodes = jget(g->root, "nodes");
    jval *node = jidx(nodes, node_i);
    if (!node || depth > 64) { mat_ident(out); return; }
    float loc[16]; node_local(node, loc);
    /* buscar padre */
    int parent = -1;
    for (int i = 0; i < (nodes ? nodes->n : 0) && parent < 0; i++) {
        jval *ch = jget(jidx(nodes, i), "children");
        if (ch && ch->type == 4) for (int k = 0; k < ch->n; k++) if (jint(jidx(ch, k), -1) == node_i) { parent = i; break; }
    }
    if (parent < 0) memcpy(out, loc, 64);
    else { float pw[16]; node_world(g, parent, pw, depth + 1); mat_mul(out, pw, loc); }
}
static void geom_add_prim(build *b, p6m_model *m, gctx *g, jval *prim, float world[16], int skinned,
                          const int *joint_map, int nbones, int mat_i) {
    (void)m;
    jval *attrs = jget(prim, "attributes");
    int pos_acc = jint(jget(attrs, "POSITION"), -1);
    if (pos_acc < 0) return;
    float *pos = NULL, *nrm = NULL, *uv = NULL, *joints = NULL, *weights = NULL;
    uint32_t np = 0, nn = 0, nu = 0, nj = 0, nw = 0; int cp = 0, cn = 0, cu = 0, cj = 0, cw = 0;
    if (g_accessor(g, pos_acc, &pos, &np, &cp) || cp != 3) { free(pos); return; }
    g_accessor(g, jint(jget(attrs, "NORMAL"), -1), &nrm, &nn, &cn);
    g_accessor(g, jint(jget(attrs, "TEXCOORD_0"), -1), &uv, &nu, &cu);
    g_accessor(g, jint(jget(attrs, "JOINTS_0"), -1), &joints, &nj, &cj);
    g_accessor(g, jint(jget(attrs, "WEIGHTS_0"), -1), &weights, &nw, &cw);
    float *idx = NULL; uint32_t ni = 0; int ci = 0;
    int ia = jint(jget(prim, "indices"), -1);
    if (ia >= 0) g_accessor(g, ia, &idx, &ni, &ci); else { idx = malloc((size_t)np * 4 * sizeof(float)); for (uint32_t i = 0; i < np; i++) idx[i] = (float)i; ni = np; }
    int mode = jint(jget(prim, "mode"), 4);
    if (mode == 4 && idx) {
        for (uint32_t t = 0; t + 2 < ni; t += 3) {
            int ii[3] = { (int)idx[t], (int)idx[t+1], (int)idx[t+2] };
            if (ii[0] < 0 || ii[1] < 0 || ii[2] < 0 || (uint32_t)ii[0] >= np || (uint32_t)ii[1] >= np || (uint32_t)ii[2] >= np) continue;
            float pp[3][3], nv[3][3], tt[3][2];
            for (int c = 0; c < 3; c++) {
                int i = ii[c];
                float p[3] = { pos[3*(size_t)i], pos[3*(size_t)i+1], pos[3*(size_t)i+2] };
                float n[3] = { 0, 0, 1 };
                if (nrm && (uint32_t)i < nn && cn >= 3) { n[0] = nrm[3*(size_t)i]; n[1] = nrm[3*(size_t)i+1]; n[2] = nrm[3*(size_t)i+2]; }
                if (skinned) {
                    /* ya en espacio modelo del skin; se aplicara en el visor/runtime */
                } else if (world) {
                    float x = p[0], y = p[1], z = p[2];
                    p[0] = world[0]*x + world[4]*y + world[8]*z + world[12];
                    p[1] = world[1]*x + world[5]*y + world[9]*z + world[13];
                    p[2] = world[2]*x + world[6]*y + world[10]*z + world[14];
                    float nx = world[0]*n[0] + world[4]*n[1] + world[8]*n[2];
                    float ny = world[1]*n[0] + world[5]*n[1] + world[9]*n[2];
                    float nz = world[2]*n[0] + world[6]*n[1] + world[10]*n[2];
                    float l = sqrtf(nx*nx+ny*ny+nz*nz); if (l > 1e-12f) { n[0]=nx/l; n[1]=ny/l; n[2]=nz/l; }
                }
                if (nrm && (uint32_t)i < nn && cn >= 3) { /* ya transformada o cruda */ }
                for (int a = 0; a < 3; a++) { pp[c][a] = p[a]; nv[c][a] = n[a]; }
                if (uv && (uint32_t)i < nu && cu >= 2) { tt[c][0] = uv[2*(size_t)i]; tt[c][1] = uv[2*(size_t)i+1]; }
                else { tt[c][0] = tt[c][1] = 0; }
            }
            if (!nrm) compute_normal(pp, nv[0]);
            if (!nrm) for (int c = 1; c < 3; c++) { nv[c][0]=nv[0][0]; nv[c][1]=nv[0][1]; nv[c][2]=nv[0][2]; }
            uint32_t base_vert = b->nv;
            if (!build_tri(b, pp, nv, tt, mat_i ? (uint32_t)mat_i : 0)) { free(pos); free(nrm); free(uv); free(joints); free(weights); free(idx); return; }
            if (skinned && joints && weights && joints && nj == np && nw == np) {
                for (int c = 0; c < 3; c++) {
                    uint32_t i = (uint32_t)ii[c];
                    (void)i;
                    uint32_t v = base_vert + (uint32_t)c;
                    (void)v;
                }
            }
        }
    }
    free(pos); free(nrm); free(uv); free(joints); free(weights); free(idx);
    (void)joint_map; (void)nbones;
}

/* Importador glTF/GLB: malla estatica con transformaciones de nodos, materiales y texturas;
 * esqueleto/animacion basicos. */
static int parse_gltf(const uint8_t *data, size_t len, const char *path, p6m_model *m, char *err, size_t errlen) {
    const uint8_t *json = NULL; size_t jlen = 0; const uint8_t *bin = NULL; size_t blen = 0;
    uint8_t *filebuf = NULL;
    if (len >= 12 && !memcmp(data, "glTF", 4)) {
        uint32_t total = le32(data + 8);
        if (total > len) total = (uint32_t)len;
        size_t at = 12;
        while (at + 8 <= total) {
            uint32_t clen = le32(data + at), ctype = le32(data + at + 4);
            at += 8;
            if (at + clen > total) break;
            if (ctype == 0x4E4F534A) { json = data + at; jlen = clen; }
            else if (ctype == 0x004E4942) { bin = data + at; blen = clen; }
            at += (clen + 3u) & ~3u;
        }
    } else { json = data; jlen = len; }
    if (!json) { snprintf(err, errlen, "glTF: sin bloque JSON"); return -1; }
    char *js = malloc(jlen + 1);
    if (!js) { snprintf(err, errlen, "sin memoria"); return -1; }
    memcpy(js, json, jlen); js[jlen] = 0;
    jparse jp = { js, jlen, 0, 0 };
    jval *root = jparse_val(&jp);
    free(js);
    if (!root) { snprintf(err, errlen, "glTF: JSON invalido"); return -1; }
    char dir[800]; dir_of(path, dir, sizeof dir);
    gctx g = { root, NULL, 0, {0} }; memcpy(g.dir, dir, sizeof dir);
    jval *bufs = jget(root, "buffers");
    g.nbuf = bufs && bufs->type == 4 ? bufs->n : 0;
    if (g.nbuf > 16) g.nbuf = 16;
    g.buf = calloc((size_t)(g.nbuf ? g.nbuf : 1), sizeof *g.buf);
    if (!g.buf) { jfree(root); snprintf(err, errlen, "sin memoria"); return -1; }
    for (int i = 0; i < g.nbuf; i++) {
        jval *b = jidx(bufs, i); const char *uri = jstr(jget(b, "uri"));
        if (uri && strncmp(uri, "data:", 5) != 0) {
            char bp[1500]; if (uri[0] == '/') snprintf(bp, sizeof bp, "%s", uri); else snprintf(bp, sizeof bp, "%s/%s", dir, uri);
            uint8_t *fd = read_file(bp, &g.buf[i].n); g.buf[i].d = fd;
        } else if (!uri && i == 0 && bin) { g.buf[i].d = bin; g.buf[i].n = blen; }
    }
    p6m_model_init(m);
    /* materiales y texturas */
    jval *mats = jget(root, "materials"), *texs = jget(root, "textures"), *imgs = jget(root, "images");
    int nm = mats && mats->type == 4 ? mats->n : 0;
    for (int i = 0; i < nm; i++) {
        jval *mj = jidx(mats, i);
        p6m_mat mat; p6m_mat_default(&mat);
        const char *nmn = jstr(jget(mj, "name")); if (nmn) snprintf(mat.name, sizeof mat.name, "%s", nmn);
        jval *pbr = jget(mj, "pbrMetallicRoughness");
        jval *bcf = jget(pbr, "baseColorFactor");
        if (bcf && bcf->type == 4) for (int k = 0; k < 4 && k < bcf->n; k++) mat.base_color[k] = (float)jnum(jidx(bcf, k), 1);
        jval *bct = jget(pbr, "baseColorTexture");
        int ti = jint(jget(bct, "index"), -1);
        if (bct && ti >= 0 && texs && ti < texs->n) {
            jval *tj = jidx(texs, ti);
            int si = jint(jget(tj, "source"), -1);
            if (si >= 0 && imgs && si < imgs->n) {
                jval *ij = jidx(imgs, si);
                const char *uri = jstr(jget(ij, "uri"));
                uint32_t *px = NULL; int w = 0, h = 0;
                if (uri && strncmp(uri, "data:", 5) != 0) {
                    char ip[1500]; if (uri[0] == '/') snprintf(ip, sizeof ip, "%s", uri); else snprintf(ip, sizeof ip, "%s/%s", dir, uri);
                    px = pes6_png_load(ip, &w, &h);
                } else if (!uri) {
                    int bvi = jint(jget(ij, "bufferView"), -1);
                    if (bvi >= 0) {
                        jval *bv = jidx(jget(root, "bufferViews"), bvi);
                        int bi = jint(jget(bv, "buffer"), -1), bo = jint(jget(bv, "byteOffset"), 0), bl = jint(jget(bv, "byteLength"), 0);
                        if (bi >= 0 && bi < g.nbuf && bo >= 0 && bl > 0 && (size_t)bo + (size_t)bl <= g.buf[bi].n)
                            px = pes6_png_load_mem(g.buf[bi].d + bo, (size_t)bl, &w, &h);
                    }
                }
                if (px) { int k = p6m_add_tex_rgba(m, (const uint8_t *)px, w, h); free(px); if (k >= 0) mat.tex = k; }
            }
        }
        p6m_add_mat(m, &mat);
    }
    if (!m->nmats) { p6m_mat def; p6m_mat_default(&def); strcpy(def.name, "default"); p6m_add_mat(m, &def); }
    /* nodos de escena -> geometria (estatica; transformada por world) */
    build b = {0};
    jval *nodes = jget(root, "nodes");
    jval *scenes = jget(root, "scenes");
    int scene_i = jint(jget(root, "scene"), 0);
    jval *sc = jidx(scenes, scene_i);
    jval *roots = jget(sc, "nodes");
    int nroots = roots && roots->type == 4 ? roots->n : 0;
    /* recorrer recursivamente */
    typedef struct { int idx; float world[16]; int depth; } stackn;
    stackn *st = NULL; int nst = 0, capst = 0;
    if (nroots > 0) {
        st = malloc((size_t)nroots * sizeof *st); capst = nroots;
        for (int i = 0; i < nroots; i++) {
            int ni = jint(jidx(roots, i), -1); if (ni < 0) continue;
            st[nst].idx = ni; st[nst].depth = 0; node_world(&g, ni, st[nst].world, 0); nst++;
        }
    } else if (nodes && nodes->type == 4) {
        st = malloc((size_t)nodes->n * sizeof *st); capst = nodes->n;
        for (int i = 0; i < nodes->n; i++) { st[nst].idx = i; st[nst].depth = 0; node_world(&g, i, st[nst].world, 0); nst++; }
    }
    while (nst > 0) {
        stackn cur = st[--nst];
        jval *node = jidx(nodes, cur.idx);
        int mi = jint(jget(node, "mesh"), -1);
        if (mi >= 0) {
            jval *mesh = jidx(jget(root, "meshes"), mi);
            jval *prims = jget(mesh, "primitives");
            for (int p = 0; prims && p < prims->n; p++) {
                jval *pr = jidx(prims, p);
                int mat_i = jint(jget(pr, "material"), 0);
                if (mat_i < 0 || mat_i >= (int)m->nmats) mat_i = 0;
                geom_add_prim(&b, m, &g, pr, cur.world, 0, NULL, 0, mat_i);
            }
        }
        jval *ch = jget(node, "children");
        if (ch && ch->type == 4) for (int k = 0; k < ch->n; k++) {
            int ni = jint(jidx(ch, k), -1); if (ni < 0) continue;
            if (nst == capst) { int c = capst ? capst * 2 : 16; stackn *q = realloc(st, (size_t)c * sizeof *q); if (!q) break; st = q; capst = c; }
            float w[16], l[16]; node_local(jidx(nodes, ni), l); mat_mul(w, cur.world, l);
            st[nst].idx = ni; st[nst].depth = cur.depth + 1; memcpy(st[nst].world, w, 64); nst++;
        }
    }
    free(st);
    for (int i = 0; i < g.nbuf; i++) if (g.buf[i].d && !(i == 0 && g.buf[i].d == bin)) free((void *)g.buf[i].d);
    free(g.buf); jfree(root); (void)filebuf;
    if (!b.nt) { build_free(&b); p6m_model_free(m); snprintf(err, errlen, "glTF: sin geometria soportada"); return -1; }
    build_finish(&b, m);
    return 0;
}

/* ---- P6M2 / P6PAK+P6TX (migracion) ------------------------------------------ */
/* P6M2 antiguo usa (255,0,0,0) para rigido en el hueso 0; P6M canonico usa pesos
 * 0 (rigido) o 0..128 sumando 128. Se normaliza al importar. */
static void norm_p6m2_weights(p6m_model *m) {
    int all_rigid = 1, any = 0;
    for (uint32_t i = 0; i < m->nv; i++) {
        const uint8_t *w = m->weights + 4ull * i;
        if (w[0] | w[1] | w[2] | w[3]) {
            any = 1;
            if (!(w[0] == 255 && w[1] == 0 && w[2] == 0 && w[3] == 0)) all_rigid = 0;
        }
    }
    if (!any) return;
    if (all_rigid) {
        memset(m->weights, 0, (size_t)m->nv * 4);
        memset(m->joints, 0, (size_t)m->nv * 4);
        return;
    }
    for (uint32_t i = 0; i < m->nv; i++) {
        uint8_t *w = m->weights + 4ull * i;
        uint32_t sum = (uint32_t)w[0] + w[1] + w[2] + w[3];
        if (!sum) continue;
        if (sum == 128) continue;
        int last = 3;
        while (last > 0 && !w[last]) last--;
        uint32_t acc = 0;
        for (int k = 0; k <= last; k++) {
            if (k == last) { w[k] = (uint8_t)(128 - acc); break; }
            uint32_t nw = ((uint32_t)w[k] * 128u + sum / 2u) / sum;
            if (nw > 128 - acc) nw = 128 - acc;
            w[k] = (uint8_t)nw;
            acc += nw;
        }
    }
}

typedef struct {
    uint32_t id, type, flags, offset, size, crc, ver, res;
} pak_ent;

static int pak_read_header(const uint8_t *pk, size_t n, uint32_t *count, char *err, size_t errlen) {
    if (n < 16 || memcmp(pk, "P6PK", 4)) { snprintf(err, errlen, "P6PAK: firma"); return -1; }
    if (le32(pk + 4) != 1) { snprintf(err, errlen, "P6PAK: version %u", le32(pk + 4)); return -1; }
    uint32_t c = le32(pk + 8);
    if (!c || c > (1u << 20) || 16ull + 32ull * c > n) {
        snprintf(err, errlen, "P6PAK: indice invalido"); return -1;
    }
    *count = c;
    return 0;
}

static int pak_entry(const uint8_t *pk, size_t n, uint32_t idx, pak_ent *e, char *err, size_t errlen) {
    uint32_t c = 0;
    if (pak_read_header(pk, n, &c, err, errlen) != 0) return -1;
    if (idx >= c) { snprintf(err, errlen, "P6PAK: entrada %u fuera", idx); return -1; }
    const uint8_t *q = pk + 16 + 32ull * idx;
    e->id = le32(q); e->type = le32(q + 4); e->flags = le32(q + 8); e->offset = le32(q + 12);
    e->size = le32(q + 16); e->crc = le32(q + 20); e->ver = le32(q + 24); e->res = le32(q + 28);
    if ((uint64_t)e->offset + e->size > n) { snprintf(err, errlen, "P6PAK: entrada %u fuera del archivo", idx); return -1; }
    return 0;
}

static int pak_entry_data(const uint8_t *pk, size_t n, const pak_ent *e,
                          const uint8_t **data, size_t *len, char *err, size_t errlen) {
    if (e->flags & 1u) { snprintf(err, errlen, "P6PAK: entrada %08x zlib no soportada", e->id); return -1; }
    if (e->crc && (uint32_t)crc32(0, pk + e->offset, (uInt)e->size) != e->crc) {
        snprintf(err, errlen, "P6PAK: CRC malo en entrada %08x", e->id); return -1;
    }
    (void)n;
    *data = pk + e->offset; *len = e->size;
    return 0;
}

/* P6TX -> RGBA8 (R,G,B,A). 1 = encontrada y decodificada, 0 = ausente, -1 = corrupta. */
static int pak_tex_lookup(const uint8_t *pk, size_t pkn, uint32_t tex_id,
                          int *w_out, int *h_out, uint8_t **rgba_out,
                          char *err, size_t errlen) {
    uint32_t count = 0;
    if (pak_read_header(pk, pkn, &count, err, errlen) != 0) return -1;
    uint32_t want = (1u << 24) | (tex_id & 0x00FFFFFFu);
    int found = -1;
    for (uint32_t pass = 0; pass < 2 && found < 0; pass++)
        for (uint32_t i = 0; i < count; i++) {
            pak_ent e;
            if (pak_entry(pk, pkn, i, &e, err, errlen) != 0) return -1;
            if (e.type != 1) continue;
            int hit = pass == 0 ? (e.id == tex_id || e.id == want)
                                : ((e.id & 0x00FFFFFFu) == (tex_id & 0x00FFFFFFu));
            if (hit) { found = (int)i; break; }
        }
    if (found < 0) return 0;
    pak_ent e;
    if (pak_entry(pk, pkn, (uint32_t)found, &e, err, errlen) != 0) return -1;
    const uint8_t *d = NULL; size_t n = 0;
    if (pak_entry_data(pk, pkn, &e, &d, &n, err, errlen) != 0) return -1;
    if (n < 32 || memcmp(d, "P6TX", 4)) { snprintf(err, errlen, "P6TX %08x: firma", e.id); return -1; }
    uint32_t ver = le32(d + 4), w = le32(d + 8), h = le32(d + 12), fmt = le32(d + 16);
    uint32_t npal = le32(d + 24);
    if (ver != 1 || !w || !h || w > 4096 || h > 4096 || (fmt != 4 && fmt != 8) || npal < 1 || npal > 256) {
        snprintf(err, errlen, "P6TX %08x: cabecera invalida", e.id); return -1;
    }
    size_t palbytes = (size_t)npal * 4;
    size_t pxbytes = fmt == 4 ? (size_t)w * h / 2 : (size_t)w * h;
    if (32 + palbytes + pxbytes > n) { snprintf(err, errlen, "P6TX %08x: datos cortos", e.id); return -1; }
    const uint8_t *pal = d + 32, *px = pal + palbytes;
    uint8_t *out = malloc((size_t)w * h * 4);
    if (!out) { snprintf(err, errlen, "sin memoria"); return -1; }
    for (size_t i = 0; i < (size_t)w * h; i++) {
        uint32_t ci;
        if (fmt == 4) { uint8_t b = px[i >> 1]; ci = (i & 1) ? (b >> 4) : (b & 15); }
        else ci = px[i];
        if (ci >= npal) ci = 0;
        memcpy(out + i * 4, pal + (size_t)ci * 4, 4);
    }
    *w_out = (int)w; *h_out = (int)h; *rgba_out = out;
    return 1;
}

static int import_p6m2_ex(const uint8_t *d, size_t len, const uint8_t *pak, size_t pakn,
                          p6m_model *m, char *err, size_t errlen) {
    if (len < 32 || memcmp(d, "P6M2", 4)) { snprintf(err, errlen, "P6M2: firma"); return -1; }
    uint32_t ver = le32(d + 4), nv = le32(d + 8), nt = le32(d + 12), ns = le32(d + 16);
    if (ver != 1) { snprintf(err, errlen, "P6M2: version %u", ver); return -1; }
    uint64_t need = 32ull + (uint64_t)nv * 48 + (uint64_t)nt * 12 + (uint64_t)ns * 32;
    if (nv > 2000000 || nt > 4000000 || ns > 1000000 || need > len) {
        snprintf(err, errlen, "P6M2: tamano"); return -1;
    }
    p6m_model_init(m);
    m->nv = nv; m->nt = nt; m->nsec = ns;
    m->flags = le32(d + 20);
    m->pos = malloc((size_t)nv * 12); m->nrm = malloc((size_t)nv * 12);
    m->uv = malloc((size_t)nv * 8); m->rgba = malloc((size_t)nv * 4);
    m->joints = calloc((size_t)nv, 4); m->weights = calloc((size_t)nv, 4);
    m->idx = malloc((size_t)nt * 12); m->sec = calloc(ns ? ns : 1, sizeof(p6m_section));
    if ((nv && (!m->pos || !m->nrm || !m->uv || !m->rgba || !m->joints || !m->weights)) ||
        (nt && !m->idx) || !m->sec) {
        p6m_model_free(m); snprintf(err, errlen, "sin memoria"); return -1;
    }
    size_t at = 32;
    for (uint32_t i = 0; i < nv; i++, at += 48) {
        const uint8_t *q = d + at;
        for (int k = 0; k < 3; k++) { float f; memcpy(&f, q + 4 * k, 4); m->pos[3*i + k] = f; }
        for (int k = 0; k < 3; k++) { float f; memcpy(&f, q + 12 + 4 * k, 4); m->nrm[3*i + k] = f; }
        for (int k = 0; k < 2; k++) { float f; memcpy(&f, q + 24 + 4 * k, 4); m->uv[2*i + k] = f; }
        memcpy(m->rgba + 4ull * i, q + 32, 4);
        memcpy(m->joints + 4ull * i, q + 36, 4);
        memcpy(m->weights + 4ull * i, q + 40, 4);
    }
    norm_p6m2_weights(m);
    for (uint32_t i = 0; i < nt * 3; i++, at += 4) {
        m->idx[i] = le32(d + at);
        if (m->idx[i] >= nv) { snprintf(err, errlen, "P6M2: indice fuera"); p6m_model_free(m); return -1; }
    }
    /* Materiales: uno por tex_id unico; con P6PAK se embebe su P6TX como RGBA8. */
    for (uint32_t i = 0; i < ns; i++, at += 32) {
        const uint8_t *q = d + at;
        p6m_section *s = &m->sec[i];
        s->node = le32(q); s->cat = le32(q + 4);
        uint32_t tex_id = le32(q + 8);
        s->first_index = le32(q + 12); s->index_count = le32(q + 16);
        s->flags = le32(q + 20); s->src34 = le32(q + 24); s->src40 = le32(q + 28);
        uint32_t mat = 0;
        int found = 0;
        for (uint32_t k = 0; k < m->nmats; k++) {
            uint32_t tid = 0;
            sscanf(m->mats[k].name, "tex_%x", &tid);
            if (tid == tex_id) { mat = k; found = 1; break; }
        }
        if (!found) {
            p6m_mat mm; p6m_mat_default(&mm);
            snprintf(mm.name, sizeof mm.name, "tex_%x", tex_id);
            mm.tex = -1;
            if (pak) {
                int tw = 0, th = 0; uint8_t *rgba = NULL;
                char terr[128] = "";
                int tr = pak_tex_lookup(pak, pakn, tex_id, &tw, &th, &rgba, terr, sizeof terr);
                if (tr < 0) { snprintf(err, errlen, "%s", terr); p6m_model_free(m); return -1; }
                if (tr > 0) {
                    int ti = p6m_add_tex_rgba(m, rgba, tw, th);
                    free(rgba);
                    if (ti < 0) { snprintf(err, errlen, "P6M2: sin memoria (textura)"); p6m_model_free(m); return -1; }
                    mm.tex = ti;
                }
            }
            int idx = p6m_add_mat(m, &mm);
            if (idx < 0) { snprintf(err, errlen, "P6M2: sin memoria"); p6m_model_free(m); return -1; }
            mat = (uint32_t)idx;
        }
        s->mat = mat;
        if (s->first_index + s->index_count > nt * 3) {
            snprintf(err, errlen, "P6M2: seccion fuera de indices"); p6m_model_free(m); return -1;
        }
    }
    if (!m->nmats) {
        p6m_mat def; p6m_mat_default(&def); strcpy(def.name, "default");
        p6m_add_mat(m, &def);
    }
    m->profile = (ns > 1 || le32(d + 24) > 0) ? P6M_PROFILE_FULL : P6M_PROFILE_SIMPLE;
    return 0;
}

static int import_p6m2(const uint8_t *d, size_t len, p6m_model *m, char *err, size_t errlen) {
    return import_p6m2_ex(d, len, NULL, 0, m, err, errlen);
}

static int import_p6pak(const uint8_t *d, size_t len, uint32_t entry_id, int has_entry,
                        p6m_model *m, char *err, size_t errlen) {
    uint32_t count = 0;
    if (pak_read_header(d, len, &count, err, errlen) != 0) return -1;
    int chosen = -1;
    uint32_t n_mesh = 0, first_mesh_id = 0;
    for (uint32_t i = 0; i < count; i++) {
        pak_ent e;
        if (pak_entry(d, len, i, &e, err, errlen) != 0) return -1;
        if (has_entry) {
            if (e.id == entry_id) { chosen = (int)i; break; }
        } else if (e.type == 2) {
            if (!n_mesh) first_mesh_id = e.id;
            n_mesh++;
            chosen = (int)i;
        }
    }
    if (has_entry && chosen < 0) {
        snprintf(err, errlen, "P6PAK: no existe la entrada %08x", entry_id); return -1;
    }
    if (!has_entry) {
        if (!n_mesh) { snprintf(err, errlen, "P6PAK: sin entradas P6M2 (tipo 2)"); return -1; }
        if (n_mesh > 1) {
            snprintf(err, errlen, "P6PAK: %u mallas; elige --entry ID (p. ej. 0x%08x)", n_mesh, first_mesh_id);
            return -1;
        }
    }
    pak_ent e;
    if (pak_entry(d, len, (uint32_t)chosen, &e, err, errlen) != 0) return -1;
    const uint8_t *data = NULL; size_t n = 0;
    if (pak_entry_data(d, len, &e, &data, &n, err, errlen) != 0) return -1;
    if (e.type != 2 && e.type != 0) {
        snprintf(err, errlen, "P6PAK: entrada %08x tipo %u no es malla P6M2", e.id, e.type); return -1;
    }
    if (n >= 4 && !memcmp(data, "P6M ", 4)) return p6m_model_load(data, n, m, err, errlen);
    if (e.type == 2 || (n >= 4 && !memcmp(data, "P6M2", 4)))
        return import_p6m2_ex(data, n, d, len, m, err, errlen);
    snprintf(err, errlen, "P6PAK: entrada %08x no es P6M2", e.id);
    return -1;
}

/* ---- registro / despacho modular -------------------------------------------- */
static const p6m_importer_desc importers[] = {
    { P6M_FMT_P6M,  "p6m"  },
    { P6M_FMT_P6M1, "p6m1" },
    { P6M_FMT_P6M2, "p6m2" },
    { P6M_FMT_P6PAK,"p6pak"},
    { P6M_FMT_OBJ,  "obj"  },
    { P6M_FMT_GLTF, "gltf" },
    { P6M_FMT_GLB,  "glb"  },
    { P6M_FMT_FBX,  "fbx"  },
    { P6M_FMT_AUTO, NULL   }
};
const p6m_importer_desc *p6m_importers(void) { return importers; }
const char *p6m_format_name(p6m_format fmt) {
    for (const p6m_importer_desc *i = importers; i->name; i++) if (i->fmt == fmt) return i->name;
    return "auto";
}
p6m_format p6m_format_by_name(const char *name) {
    if (!name || !strcmp(name, "auto")) return P6M_FMT_AUTO;
    for (const p6m_importer_desc *i = importers; i->name; i++)
        if (!strcasecmp(i->name, name)) return i->fmt;
    return P6M_FMT_AUTO;
}
p6m_format p6m_format_detect(const char *path, const uint8_t *d, size_t n) {
    if (n >= 4 && d) {
        if (!memcmp(d, "P6M ", 4)) return P6M_FMT_P6M;
        if (!memcmp(d, "P6M1", 4)) return P6M_FMT_P6M1;
        if (!memcmp(d, "P6M2", 4)) return P6M_FMT_P6M2;
        if (!memcmp(d, "glTF", 4)) return P6M_FMT_GLTF;
    }
    if (n >= 4 && d && !memcmp(d, "P6M1", 4)) return P6M_FMT_P6M1;
    const char *ext = path ? strrchr(path, '.') : NULL;
    if (ext) {
        if (!strcasecmp(ext, ".p6m")) return P6M_FMT_P6M;
        if (!strcasecmp(ext, ".mesh")) return P6M_FMT_P6M1;
        if (!strcasecmp(ext, ".p6m2")) return P6M_FMT_P6M2;
        if (!strcasecmp(ext, ".p6pak") || !strcasecmp(ext, ".p6pk")) return P6M_FMT_P6PAK;
        if (!strcasecmp(ext, ".obj")) return P6M_FMT_OBJ;
        if (!strcasecmp(ext, ".gltf")) return P6M_FMT_GLTF;
        if (!strcasecmp(ext, ".glb")) return P6M_FMT_GLB;
        if (!strcasecmp(ext, ".fbx")) return P6M_FMT_FBX;
    }
    if (n >= 12 && d && !memcmp(d, "P6PK", 4)) return P6M_FMT_P6PAK;
    return P6M_FMT_AUTO;
}

static int import_dispatch(p6m_format fmt, const char *path, const uint8_t *d, size_t n,
                           uint32_t entry_id, int has_entry,
                           p6m_model *m, char *err, size_t errlen) {
    switch (fmt) {
    case P6M_FMT_P6M: return p6m_model_load(d, n, m, err, errlen);
    case P6M_FMT_P6M1: {
        int r = import_p6m1(d, n, m, err, errlen);
        if (r == 0) import_morph_file(path, m);
        return r;
    }
    case P6M_FMT_P6M2: return import_p6m2(d, n, m, err, errlen);
    case P6M_FMT_P6PAK: return import_p6pak(d, n, entry_id, has_entry, m, err, errlen);
    case P6M_FMT_OBJ: return parse_obj(path, m, err, errlen);
    case P6M_FMT_GLTF:
    case P6M_FMT_GLB: return parse_gltf(d, n, path, m, err, errlen);
    case P6M_FMT_FBX:
        snprintf(err, errlen, "FBX: pendiente (convierte a glTF/GLB u OBJ)");
        return -1;
    default:
        snprintf(err, errlen, "formato no soportado");
        return -1;
    }
}

int p6m_import_file_entry(const char *format, const char *path, uint32_t entry_id, int has_entry,
                          p6m_model *m, char *err, size_t errlen) {
    size_t n = 0; uint8_t *d = read_file(path, &n);
    if (!d) { if (err) snprintf(err, errlen, "no puedo abrir %s", path); return -1; }
    p6m_format fmt = p6m_format_by_name(format);
    if (fmt == P6M_FMT_AUTO) fmt = p6m_format_detect(path, d, n);
    int r = import_dispatch(fmt, path, d, n, entry_id, has_entry, m, err, errlen);
    free(d);
    if (r == 0) {
        if (!m->source[0]) snprintf(m->source, sizeof m->source, "%s", path);
        if (!m->profile) m->profile = p6m_model_infer_profile(m);
    }
    return r;
}

int p6m_import_file_as(const char *format, const char *path, p6m_model *m,
                       char *err, size_t errlen) {
    return p6m_import_file_entry(format, path, 0, 0, m, err, errlen);
}

int p6m_import_file(const char *path, p6m_model *m, char *err, size_t errlen) {
    return p6m_import_file_as("auto", path, m, err, errlen);
}
