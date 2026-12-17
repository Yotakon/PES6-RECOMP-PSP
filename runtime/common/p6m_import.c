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
    uint8_t *joints, *weights;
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
        uint8_t *j = realloc(b->joints, (size_t)c * 4);
        uint8_t *w = realloc(b->weights, (size_t)c * 4);
        if (!p || !n || !t || !j || !w) {
            if (p) b->pos = p; if (n) b->nrm = n; if (t) b->uv = t;
            if (j) b->joints = j; if (w) b->weights = w;
            snprintf(b->err, sizeof b->err, "sin memoria"); return 0;
        }
        b->pos = p; b->nrm = n; b->uv = t; b->joints = j; b->weights = w; b->capv = c;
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
        memset(b->joints + 4 * v, 0, 4);
        memset(b->weights + 4 * v, 0, 4);
    }
    b->tri_mat[b->nt++] = mat;
    return 1;
}
static void build_free(build *b) {
    free(b->pos); free(b->nrm); free(b->uv); free(b->joints); free(b->weights); free(b->tri_mat);
    memset(b, 0, sizeof *b);
}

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
    p6m_bone *bones_keep = m->bones; uint32_t nbones_keep = m->nbones;
    p6m_anim *anims_keep = m->anims; uint32_t nanims_keep = m->nanims;
    p6m_morph_chan *morph_keep = m->morph; uint32_t nmorph_keep = m->nmorph;
    uint32_t part_keep[3]; memcpy(part_keep, m->part, sizeof part_keep);
    char src[128]; memcpy(src, m->source, sizeof src);
    p6m_model_init(m);
    m->mats = mats_keep; m->nmats = nmats_keep; m->tex = tex_keep; m->ntex = ntex_keep;
    m->bones = bones_keep; m->nbones = nbones_keep;
    m->anims = anims_keep; m->nanims = nanims_keep;
    m->morph = morph_keep; m->nmorph = nmorph_keep;
    memcpy(m->part, part_keep, sizeof part_keep);
    memcpy(m->source, src, sizeof src);
    uint32_t nmats = nmats_keep, ntex = ntex_keep;
    uint32_t nv = b->nv, nt = b->nt;
    m->nv = nv; m->nt = nt;
    m->pos = b->pos; m->nrm = b->nrm; m->uv = b->uv;
    m->joints = b->joints; m->weights = b->weights;
    b->pos = b->nrm = b->uv = NULL;
    b->joints = b->weights = NULL;
    m->rgba = malloc((size_t)nv * 4);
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

static double gltf_comp_val(const uint8_t *e, int comp, int norm) {
    if (comp == 5126) { float x; memcpy(&x, e, 4); return x; }
    if (comp == 5125) { uint32_t x; memcpy(&x, e, 4); return x; }
    if (comp == 5123) { uint16_t x = le16(e); return norm ? x / 65535.0 : x; }
    if (comp == 5122) { int16_t x; memcpy(&x, e, 2); return norm ? (x < 0 ? x / 32768.0 : x / 32767.0) : x; }
    if (comp == 5121) { return norm ? e[0] / 255.0 : e[0]; }
    if (comp == 5120) { return norm ? (signed char)e[0] / 127.0 : (signed char)e[0]; }
    return 0.0;
}

/* Accessor glTF denso o sparse (base bufferView opcional + indices/values sparse). */
static int g_accessor(const gctx *g, int acc, float **out, uint32_t *count, int *ncomp) {
    jval *ac = jidx(jget(g->root, "accessors"), acc);
    if (!ac) return -1;
    const int bv_i = jint(jget(ac, "bufferView"), -1), comp = jint(jget(ac, "componentType"), 0);
    const int cnt = jint(jget(ac, "count"), 0);
    const char *tp = jstr(jget(ac, "type"));
    const int nc = tp && !strcmp(tp, "SCALAR") ? 1 : tp && !strcmp(tp, "VEC2") ? 2 : tp && !strcmp(tp, "VEC3") ? 3 :
                   tp && !strcmp(tp, "VEC4") ? 4 : tp && !strcmp(tp, "MAT4") ? 16 : 0;
    if (cnt <= 0 || cnt > 4000000 || !nc) return -1;
    const int csz = comp == 5120 || comp == 5121 ? 1 : comp == 5122 || comp == 5123 ? 2 : 4;
    if (comp != 5120 && comp != 5121 && comp != 5122 && comp != 5123 && comp != 5125 && comp != 5126) return -1;
    const int norm = jint(jget(ac, "normalized"), 0);
    float *f = calloc((size_t)cnt * (size_t)nc, sizeof(float));
    if (!f) return -1;
    jval *bvs = jget(g->root, "bufferViews");
    if (bv_i >= 0) {
        jval *bv = jidx(bvs, bv_i);
        const int bi = jint(jget(bv, "buffer"), -1), boff = jint(jget(bv, "byteOffset"), 0);
        const int blen = jint(jget(bv, "byteLength"), 0), stride = jint(jget(bv, "byteStride"), 0);
        const int aoff = jint(jget(ac, "byteOffset"), 0);
        int st = stride ? stride : csz * nc;
        if (bi < 0 || bi >= g->nbuf || boff < 0 || blen < 0 || boff + (size_t)blen > g->buf[bi].n) { free(f); return -1; }
        if (st < csz * nc) { free(f); return -1; }
        const uint64_t need = (uint64_t)aoff + (uint64_t)(cnt - 1) * (uint64_t)st + (uint64_t)csz * nc;
        if (aoff < 0 || need > (uint64_t)blen) { free(f); return -1; }
        const uint8_t *base = g->buf[bi].d + boff;
        for (int i = 0; i < cnt; i++) {
            const uint8_t *q = base + (size_t)aoff + (size_t)i * (size_t)st;
            for (int k = 0; k < nc; k++) f[(size_t)i * (size_t)nc + (size_t)k] = (float)gltf_comp_val(q + k * csz, comp, norm);
        }
    }
    jval *sp = jget(ac, "sparse");
    if (sp) {
        const int scnt = jint(jget(sp, "count"), 0);
        jval *sidx = jget(sp, "indices"), *sv = jget(sp, "values");
        const int sbi = jint(jget(sidx, "bufferView"), -1), sbo = jint(jget(sidx, "byteOffset"), 0);
        const int scomp = jint(jget(sidx, "componentType"), 0);
        const int vbi = jint(jget(sv, "bufferView"), -1), vbo = jint(jget(sv, "byteOffset"), 0);
        const int ssz = scomp == 5121 ? 1 : scomp == 5123 ? 2 : scomp == 5125 ? 4 : 0;
        if (scnt < 0 || scnt > cnt || sbi < 0 || vbi < 0 || !ssz) { free(f); return -1; }
        jval *sbv = jidx(bvs, sbi), *vbv = jidx(bvs, vbi);
        const int sbu = jint(jget(sbv, "buffer"), -1), sbo2 = jint(jget(sbv, "byteOffset"), 0), sbl = jint(jget(sbv, "byteLength"), 0);
        const int vbu = jint(jget(vbv, "buffer"), -1), vbo2 = jint(jget(vbv, "byteOffset"), 0), vbl = jint(jget(vbv, "byteLength"), 0);
        const uint64_t sneed = (uint64_t)sbo + (uint64_t)scnt * (uint64_t)ssz;
        const uint64_t vneed = (uint64_t)vbo + (uint64_t)scnt * (uint64_t)csz * (uint64_t)nc;
        if (sbu < 0 || sbu >= g->nbuf || vbu < 0 || vbu >= g->nbuf || sbo < 0 || vbo < 0 ||
            sbo2 < 0 || vbo2 < 0 || sbl < 0 || vbl < 0 || (size_t)sbo2 + (size_t)sbl > g->buf[sbu].n ||
            (size_t)vbo2 + (size_t)vbl > g->buf[vbu].n || sneed > (uint64_t)sbl || vneed > (uint64_t)vbl) {
            free(f); return -1;
        }
        const uint8_t *si = g->buf[sbu].d + sbo2 + sbo;
        const uint8_t *vv = g->buf[vbu].d + vbo2 + vbo;
        for (int i = 0; i < scnt; i++) {
            uint32_t ix = 0;
            if (scomp == 5121) ix = si[(size_t)i];
            else if (scomp == 5123) { uint16_t x = le16(si + 2 * (size_t)i); ix = x; }
            else { memcpy(&ix, si + 4 * (size_t)i, 4); }
            if (ix >= (uint32_t)cnt) continue;
            const uint8_t *q = vv + (size_t)i * (size_t)csz * (size_t)nc;
            for (int k = 0; k < nc; k++)
                f[(size_t)ix * (size_t)nc + (size_t)k] = (float)gltf_comp_val(q + k * csz, comp, norm);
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
/* ---- glTF: matrices column-major, esqueleto, skinned verts, morphs y anims ---- */
static int mat4_inv_col(const float M[16], float out[16]) {
    const float a = M[0], b = M[4], c = M[8], e = M[1], f = M[5], g = M[9],
                h = M[2], i = M[6], j = M[10];
    const float det = a * (f * j - g * i) - b * (e * j - g * h) + c * (e * i - f * h);
    if (fabsf(det) < 1e-18f) { mat_ident(out); return 0; }
    const float inv[9] = {
        (f * j - g * i) / det, (c * i - b * j) / det, (b * g - c * f) / det,
        (g * h - e * j) / det, (a * j - c * h) / det, (c * e - a * g) / det,
        (e * i - f * h) / det, (b * h - a * i) / det, (a * f - b * e) / det };
    const float tx = M[12], ty = M[13], tz = M[14];
    const float it[3] = { -(inv[0] * tx + inv[1] * ty + inv[2] * tz),
                          -(inv[3] * tx + inv[4] * ty + inv[5] * tz),
                          -(inv[6] * tx + inv[7] * ty + inv[8] * tz) };
    out[0] = inv[0]; out[1] = inv[3]; out[2] = inv[6]; out[3] = 0;
    out[4] = inv[1]; out[5] = inv[4]; out[6] = inv[7]; out[7] = 0;
    out[8] = inv[2]; out[9] = inv[5]; out[10] = inv[8]; out[11] = 0;
    out[12] = it[0]; out[13] = it[1]; out[14] = it[2]; out[15] = 1;
    return 1;
}

static void mat4_decomp_col(const float M[16], float t[3], float q[4], float s[3]) {
    float c0[3] = { M[0], M[1], M[2] }, c1[3] = { M[4], M[5], M[6] }, c2[3] = { M[8], M[9], M[10] };
    float sx = sqrtf(c0[0]*c0[0] + c0[1]*c0[1] + c0[2]*c0[2]);
    float sy = sqrtf(c1[0]*c1[0] + c1[1]*c1[1] + c1[2]*c1[2]);
    float sz = sqrtf(c2[0]*c2[0] + c2[1]*c2[1] + c2[2]*c2[2]);
    if (sx < 1e-12f) sx = 1; if (sy < 1e-12f) sy = 1; if (sz < 1e-12f) sz = 1;
    const float r00 = c0[0]/sx, r10 = c0[1]/sx, r20 = c0[2]/sx;
    const float r01 = c1[0]/sy, r11 = c1[1]/sy, r21 = c1[2]/sy;
    const float r02 = c2[0]/sz, r12 = c2[1]/sz, r22 = c2[2]/sz;
    const float tr = r00 + r11 + r22;
    float x, y, z, w;
    if (tr > 0) {
        const float S = sqrtf(tr + 1.0f) * 2;
        w = 0.25f * S; x = (r21 - r12) / S; y = (r02 - r20) / S; z = (r10 - r01) / S;
    } else if (r00 > r11 && r00 > r22) {
        const float S = sqrtf(1.0f + r00 - r11 - r22) * 2;
        w = (r21 - r12) / S; x = 0.25f * S; y = (r01 + r10) / S; z = (r02 + r20) / S;
    } else if (r11 > r22) {
        const float S = sqrtf(1.0f + r11 - r00 - r22) * 2;
        w = (r02 - r20) / S; x = (r01 + r10) / S; y = 0.25f * S; z = (r12 + r21) / S;
    } else {
        const float S = sqrtf(1.0f + r22 - r00 - r11) * 2;
        w = (r10 - r01) / S; x = (r02 + r20) / S; y = (r12 + r21) / S; z = 0.25f * S;
    }
    const float l = sqrtf(x*x + y*y + z*z + w*w);
    if (l < 1e-12f) { x = y = z = 0; w = 1; } else { x /= l; y /= l; z /= l; w /= l; }
    t[0] = M[12]; t[1] = M[13]; t[2] = M[14];
    q[0] = x; q[1] = y; q[2] = z; q[3] = w;
    s[0] = sx; s[1] = sy; s[2] = sz;
}

typedef struct { int njoints, offset; int *map; } gskin;   /* map[j] = indice global de hueso */

static int gltf_build_skins(const gctx *g, p6m_model *m, gskin **out_skins, int *out_n,
                            int **out_node2bone, char *err, size_t errlen) {
    jval *skins = jget(g->root, "skins");
    jval *nodes = jget(g->root, "nodes");
    const int ns = skins && skins->type == 4 ? skins->n : 0;
    const int nnodes = nodes && nodes->type == 4 ? nodes->n : 0;
    *out_skins = NULL; *out_n = 0; *out_node2bone = NULL;
    if (ns <= 0 || nnodes <= 0) return 0;
    if (ns > 32 || nnodes > 8192) { snprintf(err, errlen, "glTF: demasiados skins/nodos"); return -1; }
    gskin *gs = calloc((size_t)ns, sizeof *gs);
    int *node2bone = malloc((size_t)nnodes * sizeof *node2bone);
    int *parent = malloc((size_t)nnodes * sizeof *parent);
    float *rg = malloc((size_t)nnodes * 16 * sizeof(float));
    if (!gs || !node2bone || !parent || !rg) { free(gs); free(node2bone); free(parent); free(rg); snprintf(err, errlen, "sin memoria"); return -1; }
    for (int i = 0; i < nnodes; i++) { node2bone[i] = -1; parent[i] = -1; node_world(g, i, rg + 16 * i, 0); }
    for (int i = 0; i < nnodes; i++) {
        jval *ch = jget(jidx(nodes, i), "children");
        if (ch && ch->type == 4) for (int k = 0; k < ch->n; k++) {
            const int ci = jint(jidx(ch, k), -1);
            if (ci >= 0 && ci < nnodes) parent[ci] = i;
        }
    }
    for (int si = 0; si < ns; si++) {
        jval *sk = jidx(skins, si);
        jval *ja = jget(sk, "joints");
        const int nj = ja && ja->type == 4 ? ja->n : 0;
        gs[si].njoints = 0; gs[si].offset = 0; gs[si].map = NULL;
        if (nj <= 0 || nj > 4096 || m->nbones + (uint32_t)nj > 4096) continue;
        int *jm = malloc((size_t)nj * sizeof *jm);
        int *isj = malloc((size_t)nnodes * sizeof *isj);
        int *par = malloc((size_t)nj * sizeof *par);
        int *order = malloc((size_t)nj * sizeof *order);
        char *placed = calloc((size_t)nj, 1);
        if (!jm || !isj || !par || !order || !placed) {
            free(jm); free(isj); free(par); free(order); free(placed);
            snprintf(err, errlen, "sin memoria"); continue;
        }
        for (int i = 0; i < nnodes; i++) isj[i] = -1;
        for (int j = 0; j < nj; j++) {
            jm[j] = jint(jidx(ja, j), -1);
            if (jm[j] < 0 || jm[j] >= nnodes) jm[j] = -1;
            else isj[jm[j]] = j;
        }
        for (int j = 0; j < nj; j++) {
            int p = jm[j] >= 0 ? parent[jm[j]] : -1;
            while (p >= 0 && isj[p] < 0) p = parent[p];
            par[j] = p >= 0 ? isj[p] : -1;
        }
        int npos = 0;
        while (npos < nj) {
            int progress = 0;
            for (int j = 0; j < nj && npos < nj; j++) {
                if (placed[j]) continue;
                if (par[j] < 0 || placed[par[j]]) { order[npos++] = j; placed[j] = 1; progress = 1; }
            }
            if (!progress) break;                    /* ciclo: se corta */
        }
        for (int j = 0; j < nj && npos < nj; j++) if (!placed[j]) { order[npos++] = j; placed[j] = 1; }
        float *ib = NULL; uint32_t ibc = 0; int ibn = 0;
        const int iba = jint(jget(sk, "inverseBindMatrices"), -1);
        if (iba >= 0) g_accessor(g, iba, &ib, &ibc, &ibn);
        if (ibn != 16) { free(ib); ib = NULL; ibc = 0; }
        int *map = calloc((size_t)nj, sizeof *map);
        if (!map) { free(jm); free(isj); free(par); free(order); free(placed); free(ib); snprintf(err, errlen, "sin memoria"); continue; }
        const int off = (int)m->nbones;
        for (int pos = 0; pos < npos; pos++) map[order[pos]] = off + pos;
        p6m_bone *nb = realloc(m->bones, (size_t)(m->nbones + (uint32_t)npos) * sizeof *nb);
        if (!nb) {
            free(jm); free(isj); free(par); free(order); free(placed); free(ib); free(map);
            snprintf(err, errlen, "sin memoria"); continue;
        }
        m->bones = nb;
        for (int pos = 0; pos < npos; pos++) {
            const int oi = order[pos];
            const int node = jm[oi];
            p6m_bone *bn = &m->bones[m->nbones + (uint32_t)pos];
            memset(bn, 0, sizeof *bn);
            bn->parent = par[oi] >= 0 ? (uint32_t)map[par[oi]] : 0xFFFFFFFFu;
            const char *nm = node >= 0 ? jstr(jget(jidx(nodes, node), "name")) : NULL;
            snprintf(bn->name, sizeof bn->name, "%s", nm && *nm ? nm : "joint");
            float local[16];
            if (node >= 0 && par[oi] >= 0 && jm[par[oi]] >= 0) {
                float ip[16]; mat4_inv_col(rg + 16 * jm[par[oi]], ip);
                mat_mul(local, ip, rg + 16 * node);
            } else if (node >= 0) memcpy(local, rg + 16 * node, 64);
            else mat_ident(local);
            mat4_decomp_col(local, bn->t, bn->r, bn->s);
            if (ib && (uint32_t)oi < ibc) memcpy(bn->inv_bind, ib + 16 * oi, 64);
            else {
                float id[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
                memcpy(bn->inv_bind, id, 64);
            }
            if (node >= 0) node2bone[node] = off + pos;
        }
        m->nbones += (uint32_t)npos;
        gs[si].njoints = npos;
        gs[si].offset = off;
        gs[si].map = map;
        free(jm); free(isj); free(par); free(order); free(placed); free(ib);
    }
    free(parent); free(rg);
    *out_skins = gs; *out_n = ns; *out_node2bone = node2bone;
    return 0;
}

static void gltf_skin_vert(build *b, uint32_t v, const float *w0, const float *j0,
                           const float *w1, const float *j1, uint32_t vi,
                           const int *jmap, int nj, int nbones) {
    const float *ws[2] = { w0, w1 };
    const float *js[2] = { j0, j1 };
    int ids[8];
    float acc[8];
    int n = 0;
    for (int set = 0; set < 2; set++) {
        if (!ws[set] || !js[set]) continue;
        for (int k = 0; k < 4; k++) {
            const float w = ws[set][4 * (size_t)vi + (uint32_t)k];
            if (!(w > 0.0f)) continue;
            const int j = (int)(js[set][4 * (size_t)vi + (uint32_t)k] + 0.5f);
            if (j < 0 || j >= nj || !jmap) continue;
            const int bone = jmap[j];
            if (bone < 0 || bone >= nbones) continue;
            int slot = -1;
            for (int q = 0; q < n; q++) if (ids[q] == bone) { slot = q; break; }
            if (slot < 0) { if (n >= 8) continue; slot = n++; ids[slot] = bone; acc[slot] = 0.0f; }
            acc[slot] += w;
        }
    }
    if (!n) return;
    /* top-4 por peso y normalizado a 128 */
    for (int i = 1; i < n; i++) {
        const int ti = ids[i]; const float ta = acc[i];
        int j = i - 1;
        while (j >= 0 && acc[j] < ta) { ids[j + 1] = ids[j]; acc[j + 1] = acc[j]; j--; }
        ids[j + 1] = ti; acc[j + 1] = ta;
    }
    if (n > 4) n = 4;
    float sum = 0.0f;
    for (int k = 0; k < n; k++) sum += acc[k];
    if (!(sum > 0.0f)) return;
    int q[4] = {0,0,0,0}, tot = 0, big = 0;
    for (int k = 0; k < 4; k++) {
        q[k] = k < n ? (int)(acc[k] / sum * 128.0f + 0.5f) : 0;
        if (q[k] < 0) q[k] = 0;
        tot += q[k];
        if (q[k] > q[big]) big = k;
    }
    q[big] += 128 - tot;
    if (q[big] < 0) q[big] = 0;
    for (int k = 0; k < 4; k++) {
        b->joints[4 * (size_t)v + (uint32_t)k] = (uint8_t)(k < n ? ids[k] : 0);
        b->weights[4 * (size_t)v + (uint32_t)k] = (uint8_t)(q[k] & 255);
    }
}

typedef struct { uint32_t n, cap; uint32_t *vidx; float *dv, *dnv; int has_nrm; } morph_acc;

static int morph_acc_add(morph_acc *a, uint32_t v, const float dp[3], const float dn[3], int has_n) {
    if (a->n == a->cap) {
        uint32_t c = a->cap ? a->cap * 2 : 64;
        uint32_t *vi = realloc(a->vidx, (size_t)c * sizeof *vi);
        float *dv = realloc(a->dv, (size_t)c * 3 * sizeof *dv);
        float *dnv = has_n ? realloc(a->dnv, (size_t)c * 3 * sizeof *dnv) : a->dnv;
        if (!vi || !dv || (has_n && !dnv)) { if (vi) a->vidx = vi; if (dv) a->dv = dv; if (has_n && dnv) a->dnv = dnv; return 0; }
        a->vidx = vi; a->dv = dv; a->dnv = dnv; a->cap = c;
    }
    const uint32_t k = a->n++;
    a->vidx[k] = v;
    memcpy(a->dv + 3 * (size_t)k, dp, 12);
    if (has_n && dn) memcpy(a->dnv + 3 * (size_t)k, dn, 12);
    return 1;
}

static void gltf_cubic_eval(const float *vals, int vc, uint32_t nk, uint32_t seg, float f, float out[4]) {
    (void)f;
    if (seg + 1 >= nk) {
        for (int c = 0; c < 4; c++) out[c] = c < vc ? vals[(size_t)vc * (3 * seg + 1) + (uint32_t)c] : 0.0f;
        return;
    }
    for (int c = 0; c < 4; c++)
        out[c] = c < vc ? vals[(size_t)vc * (3 * seg + 1) + (uint32_t)c] : 0.0f;
}

static int gltf_build_anims(const gctx *g, p6m_model *m, const int *node2bone, char *err, size_t errlen) {
    jval *anims = jget(g->root, "animations");
    if (!anims || anims->type != 4) return 0;
    if (anims->n > 1024) { snprintf(err, errlen, "glTF: demasiadas animaciones"); return -1; }
    for (int ai = 0; ai < anims->n; ai++) {
        jval *aj = jidx(anims, ai);
        jval *chs = jget(aj, "channels"), *sams = jget(aj, "samplers");
        const int nch = chs && chs->type == 4 ? chs->n : 0;
        if (nch <= 0 || !sams || sams->type != 4) continue;
        p6m_chan *out = calloc((size_t)nch, sizeof *out);
        if (!out) { snprintf(err, errlen, "sin memoria"); return -1; }
        int no = 0;
        float duration = 0.0f;
        for (int ci = 0; ci < nch; ci++) {
            jval *cj = jidx(chs, ci), *tj = jget(cj, "target");
            const int node = jint(jget(tj, "node"), -1);
            const int bone = (node >= 0 && node2bone) ? node2bone[node] : -1;
            const char *path = jstr(jget(tj, "path"));
            int pth = path && !strcmp(path, "translation") ? 0 : path && !strcmp(path, "rotation") ? 1 :
                      path && !strcmp(path, "scale") ? 2 : -1;
            if (bone < 0 || pth < 0) continue;
            const int si = jint(jget(cj, "sampler"), -1);
            jval *sj = jidx(sams, si);
            if (!sj) continue;
            const char *itp = jstr(jget(sj, "interpolation"));
            const int cubic = itp && !strcmp(itp, "CUBICSPLINE");
            if (itp && strcmp(itp, "LINEAR") && strcmp(itp, "STEP") && !cubic) continue;
            float *times = NULL, *vals = NULL; uint32_t nk = 0, nv = 0; int tc = 0, vc = 0;
            int vstride = 0;
            if (g_accessor(g, jint(jget(sj, "input"), -1), &times, &nk, &tc) != 0 || tc != 1 || !nk) {
                free(times); free(vals); continue;
            }
            if (g_accessor(g, jint(jget(sj, "output"), -1), &vals, &nv, &vc) != 0 ||
                vc < 3 || vc > 4 || (cubic ? nv != nk * 3 : nv != nk)) {
                free(times); free(vals); continue;
            }
            if (cubic) {
                /* glTF CUBICSPLINE (in-tan, valor, out-tan por clave) -> claves lineales
                 * densas a 30 Hz; conserva la duracion completa, sin recortar el clip. */
                uint64_t total = 1;
                for (uint32_t k = 0; k + 1 < nk; k++) {
                    float dt = times[k + 1] - times[k];
                    uint32_t steps = dt > 0.0f ? (uint32_t)ceilf(dt * 30.0f) : 1;
                    if (steps < 1) steps = 1;
                    total += steps;
                }
                if (total > 1000000) { free(times); free(vals); continue; }
                float *nt = malloc((size_t)total * sizeof(float));
                float *nvls = malloc((size_t)total * 4 * sizeof(float));
                if (!nt || !nvls) { free(nt); free(nvls); free(times); free(vals); continue; }
                uint32_t at = 0;
                float o[4];
                gltf_cubic_eval(vals, vc, nk, 0, 0.0f, o);
                nt[at] = times[0];
                for (int c = 0; c < 4; c++) nvls[4 * at + c] = c < vc ? o[c] : (pth == 1 ? 0.0f : 1.0f);
                at++;
                for (uint32_t k = 0; k + 1 < nk; k++) {
                    const float dt = times[k + 1] - times[k];
                    uint32_t steps = dt > 0.0f ? (uint32_t)ceilf(dt * 30.0f) : 1;
                    if (steps < 1) steps = 1;
                    for (uint32_t j = 1; j <= steps && at < total; j++, at++) {
                        const float f = (float)j / (float)steps;
                        nt[at] = times[k] + dt * f;
                        /* tangentes glTF ya vienen escaladas por dt de la clave (spec) */
                        const float s = f, s2 = s * s, s3 = s2 * s;
                        const float h00 = 2*s3 - 3*s2 + 1, h10 = s3 - 2*s2 + s, h01 = -2*s3 + 3*s2, h11 = s3 - s2;
                        for (int c = 0; c < 4; c++) {
                            const float val = c < vc ? (h00 * vals[(size_t)vc * (3 * k + 1) + (uint32_t)c] +
                                                         h10 * vals[(size_t)vc * (3 * k + 2) + (uint32_t)c] +
                                                         h01 * vals[(size_t)vc * (3 * (k + 1) + 1) + (uint32_t)c] +
                                                         h11 * vals[(size_t)vc * (3 * (k + 1) + 0) + (uint32_t)c]) : 0.0f;
                            nvls[4 * at + c] = c < vc ? val : (pth == 1 ? 0.0f : 1.0f);
                        }
                        if (pth == 1) {
                            float *q4 = &nvls[4 * at];
                            const float l = sqrtf(q4[0]*q4[0] + q4[1]*q4[1] + q4[2]*q4[2] + q4[3]*q4[3]);
                            if (l > 1e-12f) for (int c = 0; c < 4; c++) q4[c] /= l;
                        }
                    }
                }
                free(times); free(vals);
                times = nt; vals = nvls; nk = at; vstride = 4;
            }
            if (!vstride) vstride = vc;
            p6m_chan *q = &out[no++];
            q->bone = (uint32_t)bone; q->path = (uint32_t)pth; q->nkeys = nk;
            q->times = times;
            q->vals = calloc((size_t)nk * 4, sizeof(float));
            if (!q->vals) { free(times); free(vals); no--; continue; }
            for (uint32_t k = 0; k < nk; k++) {
                for (int c = 0; c < 4; c++)
                    q->vals[4 * k + (uint32_t)c] = c < vc ? vals[(size_t)vstride * k + (uint32_t)c] : (pth == 1 ? 0.0f : 1.0f);
            }
            duration = fmaxf(duration, times[nk - 1]);
            free(vals);
        }
        if (!no) { free(out); continue; }
        p6m_anim *na = realloc(m->anims, (size_t)(m->nanims + 1) * sizeof *na);
        if (!na) {
            for (int k = 0; k < no; k++) { free(out[k].times); free(out[k].vals); }
            free(out); snprintf(err, errlen, "sin memoria"); return -1;
        }
        m->anims = na;
        p6m_anim *an = &m->anims[m->nanims++];
        memset(an, 0, sizeof *an);
        const char *nm = jstr(jget(aj, "name"));
        snprintf(an->name, sizeof an->name, "%s", nm && *nm ? nm : "anim");
        an->duration = duration; an->fps = 30.0f; an->nch = (uint32_t)no; an->ch = out;
    }
    return 0;
}

static void geom_add_prim(build *b, p6m_model *m, gctx *g, jval *prim, float world[16], int skinned,
                          const int *joint_map, int njoints, int nbones, int mat_i,
                          jval *target_weights) {
    jval *attrs = jget(prim, "attributes");
    int pos_acc = jint(jget(attrs, "POSITION"), -1);
    if (pos_acc < 0) return;
    float *pos = NULL, *nrm = NULL, *uv = NULL, *joints = NULL, *weights = NULL;
    float *joints1 = NULL, *weights1 = NULL;
    uint32_t np = 0, nn = 0, nu = 0, nj = 0, nw = 0, nj1 = 0, nw1 = 0;
    int cp = 0, cn = 0, cu = 0, cj = 0, cw = 0, cj1 = 0, cw1 = 0;
    if (g_accessor(g, pos_acc, &pos, &np, &cp) || cp != 3) { free(pos); return; }
    g_accessor(g, jint(jget(attrs, "NORMAL"), -1), &nrm, &nn, &cn);
    g_accessor(g, jint(jget(attrs, "TEXCOORD_0"), -1), &uv, &nu, &cu);
    g_accessor(g, jint(jget(attrs, "JOINTS_0"), -1), &joints, &nj, &cj);
    g_accessor(g, jint(jget(attrs, "WEIGHTS_0"), -1), &weights, &nw, &cw);
    g_accessor(g, jint(jget(attrs, "JOINTS_1"), -1), &joints1, &nj1, &cj1);
    g_accessor(g, jint(jget(attrs, "WEIGHTS_1"), -1), &weights1, &nw1, &cw1);
    float *idx = NULL; uint32_t ni = 0; int ci = 0;
    int ia = jint(jget(prim, "indices"), -1);
    if (ia >= 0) g_accessor(g, ia, &idx, &ni, &ci); else { idx = malloc((size_t)np * 4 * sizeof(float)); for (uint32_t i = 0; i < np; i++) idx[i] = (float)i; ni = np; }
    /* morph targets densos de glTF -> entradas dispersas P6M MORPH */
    jval *targets = jget(prim, "targets");
    int ntarg = targets && targets->type == 4 ? targets->n : 0;
    if (ntarg > 256) ntarg = 256;
    float **tpos = ntarg ? calloc((size_t)ntarg, sizeof *tpos) : NULL;
    float **tnrm = ntarg ? calloc((size_t)ntarg, sizeof *tnrm) : NULL;
    uint32_t *tpos_n = ntarg ? calloc((size_t)ntarg, sizeof *tpos_n) : NULL;
    uint32_t *tnrm_n = ntarg ? calloc((size_t)ntarg, sizeof *tnrm_n) : NULL;
    int *tpos_c = ntarg ? calloc((size_t)ntarg, sizeof *tpos_c) : NULL;
    int *tnrm_c = ntarg ? calloc((size_t)ntarg, sizeof *tnrm_c) : NULL;
    morph_acc *tacc = ntarg ? calloc((size_t)ntarg, sizeof *tacc) : NULL;
    for (int t = 0; t < ntarg; t++) {
        jval *tg = jidx(targets, t);
        int pa = jint(jget(tg, "POSITION"), -1);
        if (pa >= 0 && g_accessor(g, pa, &tpos[t], &tpos_n[t], &tpos_c[t]) == 0 &&
            tpos_c[t] == 3 && tpos_n[t] == np) {
            int na = jint(jget(tg, "NORMAL"), -1);
            if (na >= 0 && g_accessor(g, na, &tnrm[t], &tnrm_n[t], &tnrm_c[t]) == 0 &&
                tnrm_c[t] == 3 && tnrm_n[t] == np) tacc[t].has_nrm = 1;
        } else { free(tpos[t]); tpos[t] = NULL; free(tnrm[t]); tnrm[t] = NULL; }
    }
    const int mode = jint(jget(prim, "mode"), 4);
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
                if (!skinned && world) {
                    float x = p[0], y = p[1], z = p[2];
                    p[0] = world[0]*x + world[4]*y + world[8]*z + world[12];
                    p[1] = world[1]*x + world[5]*y + world[9]*z + world[13];
                    p[2] = world[2]*x + world[6]*y + world[10]*z + world[14];
                    float nx = world[0]*n[0] + world[4]*n[1] + world[8]*n[2];
                    float ny = world[1]*n[0] + world[5]*n[1] + world[9]*n[2];
                    float nz = world[2]*n[0] + world[6]*n[1] + world[10]*n[2];
                    float l = sqrtf(nx*nx+ny*ny+nz*nz); if (l > 1e-12f) { n[0]=nx/l; n[1]=ny/l; n[2]=nz/l; }
                }
                for (int a = 0; a < 3; a++) { pp[c][a] = p[a]; nv[c][a] = n[a]; }
                if (uv && (uint32_t)i < nu && cu >= 2) { tt[c][0] = uv[2*(size_t)i]; tt[c][1] = uv[2*(size_t)i+1]; }
                else { tt[c][0] = tt[c][1] = 0; }
            }
            if (!nrm) compute_normal(pp, nv[0]);
            if (!nrm) for (int c = 1; c < 3; c++) { nv[c][0]=nv[0][0]; nv[c][1]=nv[0][1]; nv[c][2]=nv[0][2]; }
            const uint32_t base_vert = b->nv;
            if (!build_tri(b, pp, nv, tt, mat_i ? (uint32_t)mat_i : 0)) break;
            const int ok0 = joints && weights && nj == np && nw == np && cj >= 4 && cw >= 4;
            const int ok1 = joints1 && weights1 && nj1 == np && nw1 == np && cj1 >= 4 && cw1 >= 4;
            if (skinned && (ok0 || ok1)) {
                for (int c = 0; c < 3; c++)
                    gltf_skin_vert(b, base_vert + (uint32_t)c,
                                   ok0 ? weights : NULL, ok0 ? joints : NULL,
                                   ok1 ? weights1 : NULL, ok1 ? joints1 : NULL,
                                   (uint32_t)ii[c], joint_map, njoints, nbones);
            }
            for (int ti = 0; ti < ntarg; ti++) {
                if (!tpos[ti]) continue;
                for (int c = 0; c < 3; c++) {
                    const uint32_t i = (uint32_t)ii[c];
                    const float *dp = tpos[ti] + 3 * (size_t)i;
                    const float *dn = tnrm[ti] ? tnrm[ti] + 3 * (size_t)i : NULL;
                    const int nz = fabsf(dp[0]) > 1e-12f || fabsf(dp[1]) > 1e-12f || fabsf(dp[2]) > 1e-12f ||
                                   (dn && (fabsf(dn[0]) > 1e-12f || fabsf(dn[1]) > 1e-12f || fabsf(dn[2]) > 1e-12f));
                    if (nz) morph_acc_add(&tacc[ti], base_vert + (uint32_t)c, dp, dn, tacc[ti].has_nrm);
                }
            }
        }
    }
    for (int ti = 0; ti < ntarg; ti++) {
        if (tacc && tacc[ti].n) {
            p6m_morph_chan *q = realloc(m->morph, (size_t)(m->nmorph + 1) * sizeof *q);
            if (q) {
                m->morph = q;
                p6m_morph_chan *c = &m->morph[m->nmorph];
                memset(c, 0, sizeof *c);
                snprintf(c->name, sizeof c->name, "target_%u", m->nmorph);
                c->count = tacc[ti].n;
                c->flags = P6M_MORPH_POS | (tacc[ti].has_nrm ? P6M_MORPH_NRM : 0);
                float w = 0.0f;
                if (target_weights && target_weights->type == 4 && ti < target_weights->n)
                    w = (float)jnum(jidx(target_weights, ti), 0);
                if (w < 0.0f) w = 0.0f; else if (w > 1.0f) w = 1.0f;
                c->weight = w;
                c->vidx = tacc[ti].vidx; c->dv = tacc[ti].dv; c->dnv = tacc[ti].dnv;
                tacc[ti].vidx = NULL; tacc[ti].dv = NULL; tacc[ti].dnv = NULL;
                m->nmorph++;
            }
        }
        if (tacc) { free(tacc[ti].vidx); free(tacc[ti].dv); free(tacc[ti].dnv); }
        if (tpos) free(tpos[ti]);
        if (tnrm) free(tnrm[ti]);
    }
    free(tpos); free(tnrm); free(tpos_n); free(tnrm_n); free(tpos_c); free(tnrm_c); free(tacc);
    free(pos); free(nrm); free(uv); free(joints); free(weights);
    free(joints1); free(weights1); free(idx);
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
    gskin *skins = NULL; int nskins = 0; int *node2bone = NULL;
    if (gltf_build_skins(&g, m, &skins, &nskins, &node2bone, err, errlen) != 0) {
        for (int i = 0; i < g.nbuf; i++) if (g.buf[i].d && !(i == 0 && g.buf[i].d == bin)) free((void *)g.buf[i].d);
        free(g.buf); jfree(root); p6m_model_free(m); return -1;
    }
    /* nodos de escena -> geometria (estatica; transformada por world; skinned sin world) */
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
            const int si = jint(jget(node, "skin"), -1);
            const int skinned = si >= 0 && si < nskins && skins[si].njoints > 0;
            const int *jm = skinned ? skins[si].map : NULL;
            const int nj = skinned ? skins[si].njoints : 0;
            jval *tw = jget(node, "weights");
            if (!tw || tw->type != 4) tw = jget(mesh, "weights");
            for (int p = 0; prims && p < prims->n; p++) {
                jval *pr = jidx(prims, p);
                int mat_i = jint(jget(pr, "material"), 0);
                if (mat_i < 0 || mat_i >= (int)m->nmats) mat_i = 0;
                geom_add_prim(&b, m, &g, pr, cur.world, skinned, jm, nj, (int)m->nbones, mat_i, tw);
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
    const int ar = gltf_build_anims(&g, m, node2bone, err, errlen);
    for (int i = 0; i < nskins; i++) free(skins ? skins[i].map : NULL);
    free(skins); free(node2bone);
    for (int i = 0; i < g.nbuf; i++) if (g.buf[i].d && !(i == 0 && g.buf[i].d == bin)) free((void *)g.buf[i].d);
    free(g.buf); jfree(root); (void)filebuf;
    if (ar != 0) { build_free(&b); p6m_model_free(m); return -1; }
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
        if (r == 0 && path && *path) import_morph_file(path, m);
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

int p6m_import_mem(const uint8_t *data, size_t len, const char *hint_path, p6m_model *m,
                   char *err, size_t errlen) {
    if (!data || !len) { if (err) snprintf(err, errlen, "datos vacios"); return -1; }
    p6m_format fmt = p6m_format_detect(hint_path, data, len);
    if (fmt == P6M_FMT_AUTO) { if (err) snprintf(err, errlen, "formato no reconocido"); return -1; }
    int r = import_dispatch(fmt, hint_path, data, len, 0, 0, m, err, errlen);
    if (r == 0) {
        if (!m->source[0] && hint_path) snprintf(m->source, sizeof m->source, "%s", hint_path);
        if (!m->profile) m->profile = p6m_model_infer_profile(m);
    }
    return r;
}
