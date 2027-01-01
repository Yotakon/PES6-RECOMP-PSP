/* PES6PORT — contenedor del modelo unico P6M v1 (ver p6m.h y docs/59). */
#include "p6m.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

typedef struct { uint8_t *d; size_t n, cap; } buf;
static int bput(buf *b, const void *p, size_t n) {
    if (b->n + n > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 4096;
        while (c < b->n + n) c *= 2;
        uint8_t *q = realloc(b->d, c);
        if (!q) return 0;
        b->d = q; b->cap = c;
    }
    if (n) memcpy(b->d + b->n, p, n);
    b->n += n;
    return 1;
}
static int bu32(buf *b, uint32_t v) { uint8_t t[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) }; return bput(b, t, 4); }
static int bf32(buf *b, float v) { uint32_t u; memcpy(&u, &v, 4); return bu32(b, u); }
static uint32_t r32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static float rf32(const uint8_t *p) { float f; uint32_t u = r32(p); memcpy(&f, &u, 4); return f; }

void p6m_mat_default(p6m_mat *m) {
    memset(m, 0, sizeof *m);
    m->tex = -1;
    m->atest = 1; m->atest_func = 7; m->atest_ref = 0x80; m->atest_mask = 0xFF;
    m->uv_scale[0] = m->uv_scale[1] = 1.0f;
    m->base_color[0] = m->base_color[1] = m->base_color[2] = m->base_color[3] = 1.0f;
}

int p6m_mat_flag(const p6m_mat *mat, uint32_t flag) {
    return mat && (mat->flags & flag) != 0;
}

void p6m_model_init(p6m_model *m) { if (m) memset(m, 0, sizeof *m); }

static int model_has_skin(const p6m_model *m) {
    if (!m->weights) return 0;
    for (uint32_t i = 0; i < m->nv * 4; i++) if (m->weights[i]) return 1;
    return 0;
}

uint32_t p6m_model_infer_flags(const p6m_model *m) {
    if (!m) return 0;
    uint32_t f = 0;
    int skin = model_has_skin(m) || m->nbones > 0;
    if (skin) f |= P6M_HDR_SKINNED; else f |= P6M_HDR_RIGID;
    if (m->nsec > 1) f |= P6M_HDR_MULTI_PART;
    if (m->nmats || m->ntex) f |= P6M_HDR_TEXTURED;
    if (m->nmorph) f |= P6M_HDR_MORPH;
    if (m->nanims) f |= P6M_HDR_ANIM;
    if (m->opt_flags) f |= P6M_HDR_OPTIMIZED;
    return f;
}

uint32_t p6m_model_infer_profile(const p6m_model *m) {
    if (!m) return P6M_PROFILE_SIMPLE;
    int full = m->nbones > 0 || model_has_skin(m) || m->nanims > 0 || m->nsec > 1;
    return full ? P6M_PROFILE_FULL : P6M_PROFILE_SIMPLE;
}

void p6m_model_free(p6m_model *m) {
    if (!m) return;
    free(m->pos); free(m->nrm); free(m->uv); free(m->rgba); free(m->joints); free(m->weights);
    free(m->idx); free(m->sec); free(m->mats);
    for (uint32_t i = 0; i < m->ntex; i++) free(m->tex[i].data);
    free(m->tex);
    for (uint32_t i = 0; i < m->nmorph; i++) {
        free(m->morph[i].vidx); free(m->morph[i].dv);
        free(m->morph[i].dnv); free(m->morph[i].duv);
    }
    free(m->morph);
    free(m->bones);
    for (uint32_t i = 0; i < m->nanims; i++) {
        for (uint32_t k = 0; k < m->anims[i].nch; k++) { free(m->anims[i].ch[k].times); free(m->anims[i].ch[k].vals); }
        free(m->anims[i].ch);
    }
    free(m->anims);
    memset(m, 0, sizeof *m);
}

int p6m_add_tex_rgba(p6m_model *m, const uint8_t *rgba, int w, int h) {
    if (!m || w <= 0 || h <= 0 || w > 4096 || h > 4096) return -1;
    p6m_tex *q = realloc(m->tex, (size_t)(m->ntex + 1) * sizeof *q);
    if (!q) return -1;
    m->tex = q;
    p6m_tex *t = &m->tex[m->ntex];
    memset(t, 0, sizeof *t);
    t->w = w; t->h = h; t->fmt = 0; t->npal = 0; t->len = (size_t)w * (size_t)h * 4;
    t->data = malloc(t->len);
    if (!t->data) return -1;
    memcpy(t->data, rgba, t->len);
    return (int)m->ntex++;
}

int p6m_add_mat(p6m_model *m, const p6m_mat *mat) {
    p6m_mat *q = realloc(m->mats, (size_t)(m->nmats + 1) * sizeof *q);
    if (!q) return -1;
    m->mats = q; m->mats[m->nmats] = *mat;
    return (int)m->nmats++;
}

/* ---- escritura ------------------------------------------------------------- */

static int put_geom(buf *out, const p6m_model *m) {
    buf b = {0};
    int ok = bput(&b, "GEO1", 4) && bu32(&b, m->nv) && bu32(&b, m->nt) && bu32(&b, m->nsec) && bu32(&b, m->flags);
    for (uint32_t i = 0; ok && i < m->nv; i++) {
        float v[8] = { m->pos[3*i], m->pos[3*i+1], m->pos[3*i+2],
                       m->nrm[3*i], m->nrm[3*i+1], m->nrm[3*i+2], m->uv[2*i], m->uv[2*i+1] };
        for (int k = 0; k < 8 && ok; k++) ok = bf32(&b, v[k]);
        if (ok) ok = bput(&b, m->rgba + 4ull * i, 4) && bput(&b, m->joints + 4ull * i, 4) &&
                      bput(&b, m->weights + 4ull * i, 4);
        if (ok) { uint32_t z = 0; ok = bput(&b, &z, 4); }
    }
    for (uint32_t i = 0; ok && i < m->nt * 3; i++) ok = bu32(&b, m->idx[i]);
    for (uint32_t i = 0; ok && i < m->nsec; i++) {
        const p6m_section *s = &m->sec[i];
        ok = bu32(&b, s->node) && bu32(&b, s->cat) && bu32(&b, s->mat) && bu32(&b, s->first_index) &&
             bu32(&b, s->index_count) && bu32(&b, s->flags) && bu32(&b, s->src34) && bu32(&b, s->src40);
    }
    if (ok) ok = bput(out, b.d, b.n);
    free(b.d); return ok;
}

static int put_matl(buf *out, const p6m_model *m) {
    buf b = {0}; int ok = bput(&b, "MAT1", 4) && bu32(&b, m->nmats);
    for (uint32_t i = 0; ok && i < m->nmats; i++) {
        const p6m_mat *x = &m->mats[i];
        ok = bput(&b, x->name, 32) && bu32(&b, (uint32_t)(int32_t)x->tex) && bu32(&b, x->flags) &&
             bput(&b, &x->atest, 9);
        uint8_t pad[3] = {0,0,0};
        if (ok) ok = bput(&b, pad, 3);
        for (int k = 0; ok && k < 2; k++) ok = bf32(&b, x->uv_scale[k]);
        for (int k = 0; ok && k < 2; k++) ok = bf32(&b, x->uv_offset[k]);
        for (int k = 0; ok && k < 4; k++) ok = bf32(&b, x->base_color[k]);
    }
    if (ok) ok = bput(out, b.d, b.n);
    free(b.d); return ok;
}

static int put_tex(buf *out, const p6m_tex *t) {
    buf b = {0};
    int ok = bput(&b, "TEX1", 4) && bu32(&b, (uint32_t)t->w) && bu32(&b, (uint32_t)t->h) &&
             bu32(&b, (uint32_t)t->fmt) && bu32(&b, 0) && bu32(&b, (uint32_t)t->npal) && bu32(&b, 0);
    if (ok) ok = bput(&b, t->data, t->fmt == 0 ? (size_t)t->w * (size_t)t->h * 4 : t->len);
    if (ok) ok = bput(out, b.d, b.n);
    free(b.d); return ok;
}

static int put_morph(buf *out, const p6m_model *m) {
    buf b = {0};
    int ok = bput(&b, "MOR2", 4) && bu32(&b, m->nv) && bu32(&b, m->nmorph) &&
             bu32(&b, m->part[0]) && bu32(&b, m->part[1]) && bu32(&b, m->part[2]) && bu32(&b, 0);
    for (uint32_t i = 0; ok && i < m->nmorph; i++) {
        const p6m_morph_chan *c = &m->morph[i];
        uint32_t fl = c->flags & (P6M_MORPH_POS | P6M_MORPH_NRM | P6M_MORPH_UV);
        fl |= P6M_MORPH_POS; /* posicion siempre se escribe */
        ok = bput(&b, c->name, 32) && bu32(&b, c->count) && bu32(&b, fl);
        if (ok) ok = bf32(&b, c->weight);
        for (uint32_t k = 0; ok && k < c->count; k++) {
            ok = bu32(&b, c->vidx[k]);
            for (int v = 0; ok && v < 3; v++) ok = bf32(&b, c->dv ? c->dv[3*k+v] : 0.0f);
            if (ok && (fl & P6M_MORPH_NRM))
                for (int v = 0; ok && v < 3; v++) ok = bf32(&b, c->dnv ? c->dnv[3*k+v] : 0.0f);
            if (ok && (fl & P6M_MORPH_UV))
                for (int v = 0; ok && v < 2; v++) ok = bf32(&b, c->duv ? c->duv[2*k+v] : 0.0f);
        }
    }
    if (ok) ok = bput(out, b.d, b.n);
    free(b.d); return ok;
}

static int put_skel(buf *out, const p6m_model *m) {
    buf b = {0}; int ok = bput(&b, "SKL1", 4) && bu32(&b, m->nbones);
    for (uint32_t i = 0; ok && i < m->nbones; i++) {
        const p6m_bone *x = &m->bones[i];
        ok = bu32(&b, x->parent) && bu32(&b, 0) && bput(&b, x->name, 32);
        for (int k = 0; ok && k < 3; k++) ok = bf32(&b, x->t[k]);
        for (int k = 0; ok && k < 4; k++) ok = bf32(&b, x->r[k]);
        for (int k = 0; ok && k < 3; k++) ok = bf32(&b, x->s[k]);
        for (int k = 0; ok && k < 16; k++) ok = bf32(&b, x->inv_bind[k]);
    }
    if (ok) ok = bput(out, b.d, b.n);
    free(b.d); return ok;
}

static int put_anim(buf *out, const p6m_model *m) {
    buf b = {0}; int ok = bput(&b, "ANM1", 4) && bu32(&b, m->nanims);
    for (uint32_t i = 0; ok && i < m->nanims; i++) {
        const p6m_anim *a = &m->anims[i];
        ok = bput(&b, a->name, 32) && bf32(&b, a->duration) && bf32(&b, a->fps) && bu32(&b, a->nch);
        for (uint32_t k = 0; ok && k < a->nch; k++) {
            const p6m_chan *c = &a->ch[k];
            ok = bu32(&b, c->bone) && bu32(&b, c->path) && bu32(&b, c->nkeys) && bu32(&b, 0);
            for (uint32_t j = 0; ok && j < c->nkeys; j++) {
                ok = bf32(&b, c->times[j]);
                for (int v = 0; ok && v < 4; v++) ok = bf32(&b, c->vals[4*j+v]);
            }
        }
    }
    if (ok) ok = bput(out, b.d, b.n);
    free(b.d); return ok;
}

static int put_meta(buf *out, const p6m_model *m) {
    buf b = {0};
    uint32_t prof = m->profile ? m->profile : p6m_model_infer_profile(m);
    uint8_t src[128] = {0};
    memcpy(src, m->source, sizeof src < sizeof m->source ? sizeof src : sizeof m->source);
    int ok = bput(&b, "MET1", 4) && bu32(&b, prof) && bu32(&b, m->opt_flags) &&
             bput(&b, src, 128) && bput(&b, m->neck_rgb, 4) && bput(&b, m->neck_seam, 36);
    if (ok) ok = bput(out, b.d, b.n);
    free(b.d); return ok;
}

typedef struct { uint32_t type, id, flags, offset, size, crc, ver, res; } ent;

int p6m_model_save(const p6m_model *m, uint8_t **out, size_t *outlen, char *err, size_t errlen) {
    *out = NULL; if (outlen) *outlen = 0;
    if (!m || (!m->nv && !m->nmats && !m->ntex && !m->nbones && !m->nanims)) {
        if (err) snprintf(err, errlen, "modelo vacio"); return -1;
    }
    ent *e = calloc(10 + m->ntex, sizeof *e);
    if (!e) { if (err) snprintf(err, errlen, "sin memoria"); return -1; }
    uint32_t ne = 0;
    buf body = {0};
    size_t hdr_space = 16 + 32 * (size_t)(7 + m->ntex);
    uint8_t *zero = calloc(1, hdr_space);
    if (!zero || !bput(&body, zero, hdr_space)) { free(zero); free(e); free(body.d); if (err) snprintf(err, errlen, "sin memoria"); return -1; }
    free(zero);
#define ADD_BLK(T, ID, FN) do { \
        buf blk = {0}; int ok = (FN)(&blk, m); \
        if (!ok) { free(blk.d); free(e); free(body.d); if (err) snprintf(err, errlen, "sin memoria"); return -1; } \
        size_t pad = (-(body.n)) & 15; \
        uint8_t pz[16] = {0}; if (pad) bput(&body, pz, pad); \
        ent *q = &e[ne++]; q->type = (T); q->id = (ID); q->flags = 0; q->offset = (uint32_t)body.n; \
        q->size = (uint32_t)blk.n; q->crc = (uint32_t)crc32(0, blk.d, (uInt)blk.n); q->ver = P6M_VERSION; \
        if (!bput(&body, blk.d, blk.n)) { free(blk.d); free(e); free(body.d); if (err) snprintf(err, errlen, "sin memoria"); return -1; } \
        free(blk.d); } while (0)
    if (m->nv) ADD_BLK(P6M_BLK_GEOM, 0, put_geom);
    if (m->nmats) ADD_BLK(P6M_BLK_MATL, 0, put_matl);
    for (uint32_t i = 0; i < m->ntex; i++) {
        buf blk = {0};
        if (!put_tex(&blk, &m->tex[i])) { free(blk.d); free(e); free(body.d); if (err) snprintf(err, errlen, "sin memoria"); return -1; }
        size_t pad = (-(body.n)) & 15; uint8_t pz[16] = {0}; if (pad) bput(&body, pz, pad);
        ent *q = &e[ne++]; q->type = P6M_BLK_TEX; q->id = i; q->offset = (uint32_t)body.n; q->size = (uint32_t)blk.n;
        q->crc = (uint32_t)crc32(0, blk.d, (uInt)blk.n); q->ver = P6M_VERSION;
        bput(&body, blk.d, blk.n); free(blk.d);
    }
    if (m->nmorph) ADD_BLK(P6M_BLK_MORPH, 0, put_morph);
    if (m->nbones) ADD_BLK(P6M_BLK_SKEL, 0, put_skel);
    if (m->nanims) ADD_BLK(P6M_BLK_ANIM, 0, put_anim);
    if (m->profile || m->opt_flags || m->source[0]) ADD_BLK(P6M_BLK_META, 0, put_meta);
#undef ADD_BLK
    uint8_t *d = body.d;
    memcpy(d, P6M_MAGIC, 4);
    d[4] = (uint8_t)P6M_VERSION; d[5] = d[6] = d[7] = 0;
    uint32_t n = ne, fl = p6m_model_infer_flags(m);
    memcpy(d + 8, &n, 4); memcpy(d + 12, &fl, 4);
    for (uint32_t i = 0; i < ne; i++) {
        ent *q = &e[i]; uint8_t *p = d + 16 + 32 * (size_t)i;
        memcpy(p, &q->type, 4); memcpy(p + 4, &q->id, 4); memcpy(p + 8, &q->flags, 4);
        memcpy(p + 12, &q->offset, 4); memcpy(p + 16, &q->size, 4); memcpy(p + 20, &q->crc, 4);
        memcpy(p + 24, &q->ver, 4); memcpy(p + 28, &q->res, 4);
    }
    free(e);
    *out = d; if (outlen) *outlen = body.n;
    return 0;
}

/* ---- lectura --------------------------------------------------------------- */

static int get_geom(const uint8_t *d, size_t n, p6m_model *m, char *err, size_t errlen) {
    if (n < 20 || memcmp(d, "GEO1", 4)) { snprintf(err, errlen, "GEOM: firma"); return -1; }
    uint32_t nv = r32(d + 4), nt = r32(d + 8), ns = r32(d + 12), fl = r32(d + 16);
    uint64_t need = 20ull + (uint64_t)nv * 48 + (uint64_t)nt * 12 + (uint64_t)ns * 32;
    if (nv > 2000000 || nt > 4000000 || ns > 1000000 || need > n) { snprintf(err, errlen, "GEOM: tamano"); return -1; }
    m->nv = nv; m->nt = nt; m->nsec = ns; m->flags = fl;
    m->pos = malloc((size_t)nv * 3 * sizeof(float));
    m->nrm = malloc((size_t)nv * 3 * sizeof(float));
    m->uv = malloc((size_t)nv * 2 * sizeof(float));
    m->rgba = malloc((size_t)nv * 4);
    m->joints = calloc((size_t)nv, 4);
    m->weights = calloc((size_t)nv, 4);
    m->idx = malloc((size_t)nt * 3 * sizeof(uint32_t));
    m->sec = malloc((size_t)ns * sizeof(p6m_section));
    if ((nv && (!m->pos || !m->nrm || !m->uv || !m->rgba || !m->joints || !m->weights)) ||
        (nt && !m->idx) || (ns && !m->sec)) { snprintf(err, errlen, "GEOM: sin memoria"); return -1; }
    size_t at = 20;
    for (uint32_t i = 0; i < nv; i++, at += 48) {
        const uint8_t *q = d + at;
        for (int k = 0; k < 8; k++) {
            float f = rf32(q + 4 * k);
            if (k < 3) m->pos[3*i + k] = f;
            else if (k < 6) m->nrm[3*i + (k - 3)] = f;
            else m->uv[2*i + (k - 6)] = f;
        }
        memcpy(m->rgba + 4ull * i, q + 32, 4);
        memcpy(m->joints + 4ull * i, q + 36, 4);
        memcpy(m->weights + 4ull * i, q + 40, 4);
    }
    for (uint32_t i = 0; i < nt * 3; i++, at += 4) {
        uint32_t v = r32(d + at);
        if (v >= nv) { snprintf(err, errlen, "GEOM: indice %u fuera", v); return -1; }
        m->idx[i] = v;
    }
    for (uint32_t i = 0; i < ns; i++, at += 32) {
        const uint8_t *q = d + at; p6m_section *s = &m->sec[i];
        s->node = r32(q); s->cat = r32(q+4); s->mat = r32(q+8); s->first_index = r32(q+12);
        s->index_count = r32(q+16); s->flags = r32(q+20); s->src34 = r32(q+24); s->src40 = r32(q+28);
    }
    return 0;
}

static int get_matl(const uint8_t *d, size_t n, p6m_model *m, char *err, size_t errlen) {
    if (n < 8 || memcmp(d, "MAT1", 4)) { snprintf(err, errlen, "MATL: firma"); return -1; }
    uint32_t cnt = r32(d + 4);
    if ((uint64_t)cnt * 84 + 8 > n) { snprintf(err, errlen, "MATL: tamano"); return -1; }
    m->mats = calloc(cnt, sizeof(p6m_mat));
    if (cnt && !m->mats) { snprintf(err, errlen, "MATL: sin memoria"); return -1; }
    m->nmats = cnt;
    size_t at = 8;
    for (uint32_t i = 0; i < cnt; i++, at += 84) {
        const uint8_t *q = d + at; p6m_mat *x = &m->mats[i];
        p6m_mat_default(x);
        memcpy(x->name, q, 32); x->name[31] = 0;
        x->tex = (int)r32(q + 32); x->flags = r32(q + 36);
        memcpy(&x->atest, q + 40, 9);
        x->uv_scale[0] = rf32(q + 52); x->uv_scale[1] = rf32(q + 56);
        x->uv_offset[0] = rf32(q + 60); x->uv_offset[1] = rf32(q + 64);
        for (int k = 0; k < 4; k++) x->base_color[k] = rf32(q + 68 + 4*k);
    }
    return 0;
}

static int get_tex(const uint8_t *d, size_t n, p6m_model *m, char *err, size_t errlen) {
    if (n < 28 || memcmp(d, "TEX1", 4)) { snprintf(err, errlen, "TEX: firma"); return -1; }
    int w = (int)r32(d + 4), h = (int)r32(d + 8), fmt = (int)r32(d + 12), npal = (int)r32(d + 20);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) { snprintf(err, errlen, "TEX: tamano"); return -1; }
    p6m_tex *q = realloc(m->tex, (size_t)(m->ntex + 1) * sizeof *q);
    if (!q) { snprintf(err, errlen, "TEX: sin memoria"); return -1; }
    m->tex = q;
    p6m_tex *t = &m->tex[m->ntex];
    memset(t, 0, sizeof *t);
    t->w = w; t->h = h; t->npal = npal;
    if (fmt == 0) {
        size_t need = (size_t)w * (size_t)h * 4;
        if (28 + need > n) { snprintf(err, errlen, "TEX: datos RGBA cortos"); return -1; }
        t->fmt = 0; t->len = need; t->data = malloc(need);
        if (!t->data) { snprintf(err, errlen, "TEX: sin memoria"); return -1; }
        memcpy(t->data, d + 28, need);
    } else if ((fmt == 4 || fmt == 8) && npal > 0 && npal <= 256) {
        size_t palbytes = (size_t)npal * 4;
        size_t pbytes = fmt == 4 ? (size_t)w * (size_t)h / 2 : (size_t)w * (size_t)h;
        if (28 + palbytes + pbytes > n) { snprintf(err, errlen, "TEX: datos indexados cortos"); return -1; }
        const uint8_t *pal = d + 28, *px = pal + palbytes;
        size_t need = (size_t)w * (size_t)h * 4;
        t->fmt = 0; t->len = need; t->data = malloc(need);
        if (!t->data) { snprintf(err, errlen, "TEX: sin memoria"); return -1; }
        for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
            int ci = fmt == 4 ? (((px[i >> 1] >> ((i & 1) ? 4 : 0)) & 15)) : px[i];
            if (ci >= npal) ci = 0;
            memcpy(t->data + i * 4, pal + (size_t)ci * 4, 4);
        }
    } else { snprintf(err, errlen, "TEX: formato %d no soportado", fmt); return -1; }
    m->ntex++;
    return 0;
}

static int get_morph(const uint8_t *d, size_t n, p6m_model *m, char *err, size_t errlen) {
    int mor2 = (n >= 4 && !memcmp(d, "MOR2", 4));
    if (n < 28 || !(mor2 || !memcmp(d, "MOR1", 4))) { snprintf(err, errlen, "MORPH: firma"); return -1; }
    uint32_t nv = r32(d + 4), nc = r32(d + 8);
    if (nv != m->nv || nc > 256) { snprintf(err, errlen, "MORPH: cuenta"); return -1; }
    m->part[0] = r32(d + 12); m->part[1] = r32(d + 16); m->part[2] = r32(d + 20);
    m->morph = calloc(nc, sizeof(p6m_morph_chan));
    if (nc && !m->morph) { snprintf(err, errlen, "MORPH: sin memoria"); return -1; }
    size_t at = 28;
    for (uint32_t i = 0; i < nc; i++) {
        size_t hdr = mor2 ? 44 : 40;
        if (at + hdr > n) { snprintf(err, errlen, "MORPH: corto"); return -1; }
        p6m_morph_chan *c = &m->morph[i];
        m->nmorph = i + 1;
        memcpy(c->name, d + at, 32); c->name[31] = 0;
        c->count = r32(d + at + 32);
        if (mor2) {
            c->flags = r32(d + at + 36);
            c->weight = rf32(d + at + 40);
        } else {
            c->flags = P6M_MORPH_POS;
            c->weight = 0.0f;
        }
        at += hdr;
        if (c->flags & ~(uint32_t)(P6M_MORPH_POS | P6M_MORPH_NRM | P6M_MORPH_UV)) {
            snprintf(err, errlen, "MORPH: flags 0x%x", c->flags); return -1;
        }
        size_t rec = 16 + ((c->flags & P6M_MORPH_NRM) ? 12 : 0) + ((c->flags & P6M_MORPH_UV) ? 8 : 0);
        if (c->count > nv || at + (uint64_t)c->count * rec > n) { snprintf(err, errlen, "MORPH: datos"); return -1; }
        c->vidx = malloc((size_t)c->count * sizeof(uint32_t));
        c->dv = malloc((size_t)c->count * 3 * sizeof(float));
        if (c->flags & P6M_MORPH_NRM) c->dnv = malloc((size_t)c->count * 3 * sizeof(float));
        if (c->flags & P6M_MORPH_UV) c->duv = malloc((size_t)c->count * 2 * sizeof(float));
        if (c->count && (!c->vidx || !c->dv ||
            ((c->flags & P6M_MORPH_NRM) && !c->dnv) || ((c->flags & P6M_MORPH_UV) && !c->duv))) {
            snprintf(err, errlen, "MORPH: sin memoria"); return -1;
        }
        for (uint32_t k = 0; k < c->count; k++, at += rec) {
            const uint8_t *q = d + at;
            c->vidx[k] = r32(q);
            if (c->vidx[k] >= nv) { snprintf(err, errlen, "MORPH: indice"); return -1; }
            for (int v = 0; v < 3; v++) c->dv[3*k+v] = rf32(q + 4 + 4*v);
            q += 16;
            if (c->flags & P6M_MORPH_NRM) {
                for (int v = 0; v < 3; v++) c->dnv[3*k+v] = rf32(q + 4*v);
                q += 12;
            }
            if (c->flags & P6M_MORPH_UV) {
                for (int v = 0; v < 2; v++) c->duv[2*k+v] = rf32(q + 4*v);
            }
        }
        if (!(c->flags & P6M_MORPH_POS)) c->flags |= P6M_MORPH_POS;
    }
    return 0;
}

static int get_skel(const uint8_t *d, size_t n, p6m_model *m, char *err, size_t errlen) {
    if (n < 8 || memcmp(d, "SKL1", 4)) { snprintf(err, errlen, "SKEL: firma"); return -1; }
    uint32_t nb = r32(d + 4);
    if (nb > 4096 || 8 + (uint64_t)nb * 144 > n) { snprintf(err, errlen, "SKEL: tamano"); return -1; }
    m->bones = calloc(nb, sizeof(p6m_bone));
    if (nb && !m->bones) { snprintf(err, errlen, "SKEL: sin memoria"); return -1; }
    m->nbones = nb; size_t at = 8;
    for (uint32_t i = 0; i < nb; i++, at += 144) {
        const uint8_t *q = d + at; p6m_bone *b = &m->bones[i];
        b->parent = r32(q); memcpy(b->name, q + 8, 32); b->name[31] = 0;
        for (int k = 0; k < 3; k++) b->t[k] = rf32(q + 40 + 4*k);
        for (int k = 0; k < 4; k++) b->r[k] = rf32(q + 52 + 4*k);
        for (int k = 0; k < 3; k++) b->s[k] = rf32(q + 68 + 4*k);
        for (int k = 0; k < 16; k++) b->inv_bind[k] = rf32(q + 80 + 4*k);
        if (b->parent != 0xFFFFFFFFu && b->parent >= nb) { snprintf(err, errlen, "SKEL: padre fuera"); return -1; }
    }
    return 0;
}

static int get_meta(const uint8_t *d, size_t n, p6m_model *m, char *err, size_t errlen) {
    if (n < 144 || memcmp(d, "MET1", 4)) { snprintf(err, errlen, "META: firma/tamano"); return -1; }
    m->profile = r32(d + 4);
    m->opt_flags = r32(d + 8);
    memcpy(m->source, d + 12, 128);
    m->source[127] = 0;
    memcpy(m->neck_rgb, d + 140, 4);
    if (n >= 180) memcpy(m->neck_seam, d + 144, 36);   /* los P6M anteriores no la traen */
    return 0;
}

static int get_anim(const uint8_t *d, size_t n, p6m_model *m, char *err, size_t errlen) {
    if (n < 8 || memcmp(d, "ANM1", 4)) { snprintf(err, errlen, "ANIM: firma"); return -1; }
    uint32_t na = r32(d + 4);
    if (na > 1024) { snprintf(err, errlen, "ANIM: cuenta"); return -1; }
    m->anims = calloc(na, sizeof(p6m_anim));
    if (na && !m->anims) { snprintf(err, errlen, "ANIM: sin memoria"); return -1; }
    size_t at = 8;
    for (uint32_t i = 0; i < na; i++) {
        if (at + 44 > n) { snprintf(err, errlen, "ANIM: corto"); return -1; }
        p6m_anim *a = &m->anims[i];
        memcpy(a->name, d + at, 32); a->name[31] = 0;
        a->duration = rf32(d + at + 32); a->fps = rf32(d + at + 36); a->nch = r32(d + at + 40);
        at += 44;
        if (a->nch > 4096) { snprintf(err, errlen, "ANIM: canales"); return -1; }
        a->ch = calloc(a->nch, sizeof(p6m_chan));
        if (a->nch && !a->ch) { snprintf(err, errlen, "ANIM: sin memoria"); return -1; }
        m->nanims++;
        for (uint32_t k = 0; k < a->nch; k++) {
            if (at + 16 > n) { snprintf(err, errlen, "ANIM: canal corto"); return -1; }
            p6m_chan *c = &a->ch[k];
            c->bone = r32(d + at); c->path = r32(d + at + 4); c->nkeys = r32(d + at + 8); at += 16;
            if (c->bone >= m->nbones || c->nkeys > 1000000 || at + (uint64_t)c->nkeys * 20 > n) {
                snprintf(err, errlen, "ANIM: hueso/claves"); return -1;
            }
            c->times = malloc((size_t)c->nkeys * sizeof(float));
            c->vals = malloc((size_t)c->nkeys * 4 * sizeof(float));
            if (c->nkeys && (!c->times || !c->vals)) { snprintf(err, errlen, "ANIM: sin memoria"); return -1; }
            for (uint32_t j = 0; j < c->nkeys; j++, at += 20) {
                c->times[j] = rf32(d + at);
                for (int v = 0; v < 4; v++) c->vals[4*j + v] = rf32(d + at + 4 + 4*v);
            }
        }
    }
    return 0;
}

int p6m_model_load(const uint8_t *data, size_t len, p6m_model *m, char *err, size_t errlen) {
    p6m_model_init(m);
    if (!data || len < 16 || memcmp(data, P6M_MAGIC, 4) || r32(data + 4) != P6M_VERSION) {
        if (err) snprintf(err, errlen, "P6M: cabecera invalida"); return -1;
    }
    m->hdr_flags = r32(data + 12);
    uint32_t nb = r32(data + 8);
    if (nb > 1024 || 16 + (uint64_t)nb * 32 > len) { if (err) snprintf(err, errlen, "P6M: indice invalido"); return -1; }
    for (uint32_t i = 0; i < nb; i++) {
        const uint8_t *q = data + 16 + 32 * (size_t)i;
        uint32_t type = r32(q), off = r32(q + 12), sz = r32(q + 16), crc = r32(q + 20);
        if (off > len || sz > len - off) { if (err) snprintf(err, errlen, "P6M: bloque fuera"); p6m_model_free(m); return -1; }
        if (crc && (uint32_t)crc32(0, data + off, (uInt)sz) != crc) { if (err) snprintf(err, errlen, "P6M: CRC bloque %u", type); p6m_model_free(m); return -1; }
        int r = 0;
        if (type == P6M_BLK_GEOM) r = get_geom(data + off, sz, m, err, errlen);
        else if (type == P6M_BLK_MATL) r = get_matl(data + off, sz, m, err, errlen);
        else if (type == P6M_BLK_TEX) r = get_tex(data + off, sz, m, err, errlen);
        else if (type == P6M_BLK_MORPH) r = get_morph(data + off, sz, m, err, errlen);
        else if (type == P6M_BLK_SKEL) r = get_skel(data + off, sz, m, err, errlen);
        else if (type == P6M_BLK_ANIM) r = get_anim(data + off, sz, m, err, errlen);
        else if (type == P6M_BLK_META) r = get_meta(data + off, sz, m, err, errlen);
        if (r != 0) { p6m_model_free(m); return -1; }
    }
    if (m->nsec && !m->nmats) { p6m_mat def; p6m_mat_default(&def); strcpy(def.name, "default"); m->mats = malloc(sizeof def); if (m->mats) { m->mats[0] = def; m->nmats = 1; } }
    if (m->nsec) for (uint32_t i = 0; i < m->nsec; i++) if (m->sec[i].mat >= m->nmats) m->sec[i].mat = 0;
    return 0;
}

static uint8_t *slurp(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *d = malloc((size_t)n ? (size_t)n : 1);
    if (!d || (n && fread(d, 1, (size_t)n, f) != (size_t)n)) { free(d); fclose(f); return NULL; }
    fclose(f); *len = (size_t)n; return d;
}

int p6m_file_load(const char *path, p6m_model *m, char *err, size_t errlen) {
    size_t n = 0; uint8_t *d = slurp(path, &n);
    if (!d) { if (err) snprintf(err, errlen, "no puedo abrir %s", path); return -1; }
    int r = p6m_model_load(d, n, m, err, errlen);
    free(d);
    if (r == 0 && !m->source[0]) snprintf(m->source, sizeof m->source, "%s", path);
    return r;
}

int p6m_file_save(const char *path, const p6m_model *m, char *err, size_t errlen) {
    uint8_t *d = NULL; size_t n = 0;
    if (p6m_model_save(m, &d, &n, err, errlen) != 0) return -1;
    FILE *f = fopen(path, "wb");
    int ok = f && fwrite(d, 1, n, f) == n;
    if (f && fclose(f) != 0) ok = 0;
    free(d);
    if (!ok) { if (err) snprintf(err, errlen, "no puedo escribir %s", path); return -1; }
    return 0;
}
