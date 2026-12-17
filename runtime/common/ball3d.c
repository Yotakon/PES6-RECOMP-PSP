/* PES6PORT -- the ball preview drawn in 3D in real time (docs/45).
 *
 * The mod's ball (the model of the map: the game's own "@N" or a .bin in balls/mdl/) drawn with
 * the texture of its PNG, each frame, turning on its own axis like the Ballserver of Kitserver PC.
 * There are no pre-rendered frames: the model is parsed once and rasterized (z-buffer, one fixed
 * light) into an RGBA picture that the host draws over the game.
 *
 * The model is the game's ball: a 0x20-byte entry container with zlib and, inside, a block "03 00 FF
 * FF" whose GPU command list walks VERTEXTYPE, ORIGIN, VADDR and the PRIMs; the vertices follow the
 * RET. The PRIMs are triangle strips (type 4); the vertices' UV run 0x8000..0x9000 over the whole
 * texture, that is U = (t - 1) * 8, and the positions are int16 (about +-90 units).
 */
#include "ball3d.h"

#include "p6m.h"
#include "png.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define MAX_TRIS 8192
#define MAX_TRIS_PC 12000
#define MAX_SIDE 320
#define MAX_STRIP 4096
#define MAX_PRIMS 512

typedef struct { float p[3], t[2], n[3]; } bv;

static struct {
    uint32_t *tex;                 /* the PNG, 256x256 (0xAABBGGRR) */
    bv *tri;                       /* 3 vertices a triangle */
    int ntri;
    float zbuf[MAX_SIDE * MAX_SIDE];
    int ready;
} B;

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int is_p6m1(const uint8_t *m, uint32_t len);

/* Entry container ("00 00 01 00" | compressed | original | zeros + zlib) -> model bytes. */
static uint8_t *unwrap_model(const uint8_t *raw, uint32_t len, uint32_t *out_len) {
    if (len < 0x24 || raw[0] != 0 || raw[1] != 0 || (raw[2] != 1 && raw[2] != 6) || raw[3] != 0) {
        uint8_t *copy = (uint8_t *)malloc(len ? len : 1);
        if (copy) memcpy(copy, raw, len);
        *out_len = len;
        return copy;
    }
    const uint32_t comp = le32(raw + 4), orig = le32(raw + 8);
    if (comp == 0 || orig < 16 || 0x20u + comp > len || orig > (16u << 20)) return NULL;
    uint8_t *out = (uint8_t *)malloc(orig);
    if (!out) return NULL;
    uLongf got = orig;
    if (uncompress(out, &got, raw + 0x20, comp) != Z_OK || got != orig) {
        free(out);
        fprintf(stderr, "[ball3d] the model does not decompress\n");
        return NULL;
    }
    *out_len = orig;
    return out;
}

/* VERTEXTYPE -> the size of a vertex and where its UV, normal and position are. */
typedef struct { int vsz, t_off, t_sz, n_off, n_sz, p_off, p_sz; } vlayout;

static vlayout layout_of(unsigned vt) {
    vlayout L;
    memset(&L, 0, sizeof L);
    const int tt = vt & 3, ct = (vt >> 2) & 7, nt = (vt >> 5) & 3, pt = (vt >> 7) & 3, wt = (vt >> 9) & 3;
    const int nw = wt ? (int)((vt >> 14) & 7) + 1 : 0;
    const int sz[4] = { 1, 1, 2, 4 };
    int off = 0, mx = 1;
#define ALIGN(a) do { const int _a = (a); off = (off + _a - 1) & ~(_a - 1); } while (0)
    if (wt) { ALIGN(sz[wt]); off += sz[wt] * nw; }
    if (tt) { ALIGN(sz[tt]); L.t_off = off; L.t_sz = sz[tt]; off += 2 * sz[tt]; }
    if (ct) { const int csz = ct == 7 ? 4 : 2; ALIGN(csz); off += csz; }
    if (nt) { ALIGN(sz[nt]); L.n_off = off; L.n_sz = sz[nt]; off += 3 * sz[nt]; }
    if (pt) { ALIGN(sz[pt]); L.p_off = off; L.p_sz = sz[pt]; off += 3 * sz[pt]; }
    const int used[4] = { wt, tt, nt, pt };
    for (int k = 0; k < 4; k++) if (used[k] && sz[used[k]] > mx) mx = sz[used[k]];
    if (ct) { const int csz = ct == 7 ? 4 : 2; if (csz > mx) mx = csz; }
    ALIGN(mx);
#undef ALIGN
    L.vsz = off;
    return L;
}

static float rd_s(const uint8_t *p, int sz) {
    if (sz == 1) return (float)(int8_t)p[0];
    if (sz == 2) return (float)(int16_t)(uint16_t)(p[0] | p[1] << 8);
    float f;
    const uint32_t u = le32(p);
    memcpy(&f, &u, sizeof f);
    return f;
}

static bv read_vertex(const uint8_t *m, uint32_t at, const vlayout *L) {
    bv v;
    v.p[0] = v.p[1] = v.p[2] = 0.0f;
    v.t[0] = v.t[1] = 0.0f;
    v.n[0] = v.n[1] = 0.0f;
    v.n[2] = 1.0f;
    if (L->t_sz) {
        const uint8_t *q = m + at + L->t_off;
        if (L->t_sz == 2) {
            v.t[0] = (float)(uint16_t)(q[0] | q[1] << 8) / 32768.0f;
            v.t[1] = (float)(uint16_t)(q[2] | q[3] << 8) / 32768.0f;
        } else {
            v.t[0] = (float)q[0] / 128.0f;
            v.t[1] = (float)q[1] / 128.0f;
        }
        v.t[0] = (v.t[0] - 1.0f) * 8.0f;            /* the whole texture is 0x8000..0x9000 */
        v.t[1] = (v.t[1] - 1.0f) * 8.0f;
    }
    if (L->n_sz) {
        const uint8_t *q = m + at + L->n_off;
        const float d = L->n_sz == 1 ? 127.0f : L->n_sz == 2 ? 32767.0f : 1.0f;
        v.n[0] = rd_s(q, L->n_sz) / d;
        v.n[1] = rd_s(q + L->n_sz, L->n_sz) / d;
        v.n[2] = rd_s(q + 2 * L->n_sz, L->n_sz) / d;
    }
    if (L->p_sz) {
        const uint8_t *q = m + at + L->p_off;
        v.p[0] = rd_s(q, L->p_sz);
        v.p[1] = rd_s(q + L->p_sz, L->p_sz);
        v.p[2] = rd_s(q + 2 * L->p_sz, L->p_sz);
    }
    return v;
}

/* A PES 6 PC ball (Ballserver's .bin, docs/45): "20 05 04 20" header; from +0xA0 the vertices (8 floats:
 * position, normal, UV), then, at the offset in +0x14, a u16 count and the indices of one triangle
 * strip (a repeated index restarts it). Scaled to the radius of the game's balls (90). */
static int parse_pc(const uint8_t *m, uint32_t len) {
    const uint32_t vat = 0xA0, iat = le32(m + 0x14);
    if (len < vat + 64 || iat <= vat || iat + 8 > len) return 0;
    const uint32_t nv = (iat - vat) / 32, ni = (len - iat) / 2;
    float rmax = 0.0f;
    for (uint32_t i = 0; i < nv; i++)
        for (int k = 0; k < 3; k++) {
            uint32_t u = le32(m + vat + i * 32 + 4 * (uint32_t)k);
            float f;
            memcpy(&f, &u, 4);
            if (fabsf(f) > rmax) rmax = fabsf(f);
        }
    if (rmax < 1e-6f) return 0;
    const float scale = 90.0f / rmax;
    B.tri = (bv *)malloc((size_t)MAX_TRIS_PC * 3 * sizeof *B.tri);
    if (!B.tri) return 0;
    B.ntri = 0;
    int w[3] = { -1, -1, -1 };
    uint32_t n = 0;
    for (uint32_t i = 1; i < ni && i < 0x10000u; i++) {          /* [0] is the count */
        const uint8_t *q = m + iat + 2 * i;
        const int ix = q[0] | q[1] << 8;
        if (ix >= (int)nv) break;
        w[0] = w[1]; w[1] = w[2]; w[2] = ix;
        n++;
        if (n < 3 || w[0] == w[1] || w[1] == w[2] || w[0] == w[2] || B.ntri >= MAX_TRIS_PC) continue;
        const int tri[3] = { w[n & 1 ? 0 : 1], w[n & 1 ? 1 : 0], w[2] };
        bv *t = &B.tri[B.ntri * 3];
        for (int j = 0; j < 3; j++) {
            float f[8];
            for (int k = 0; k < 8; k++) {
                const uint32_t u = le32(m + vat + (uint32_t)tri[j] * 32 + 4 * (uint32_t)k);
                memcpy(&f[k], &u, 4);
            }
            for (int k = 0; k < 3; k++) { t[j].p[k] = f[k] * scale; t[j].n[k] = f[3 + k]; }
            t[j].t[0] = f[6];
            t[j].t[1] = f[7];
        }
        B.ntri++;
    }
    return B.ntri > 0;
}

/* The PC ball as an indexed mesh for the GE (8 floats a vertex: x y z u v nx ny nz) scaled to `radius`
 * game units; the caller frees *v and *idx. */
int pes6_ball3d_pc_mesh(const uint8_t *raw, uint32_t len, float radius, float **v, uint32_t *nv_out,
                        uint32_t **idx, uint32_t *nt_out) {
    uint32_t n = 0;
    uint8_t *m = unwrap_model(raw, len, &n);
    int ok = 0;
    if (m && is_p6m1(m, n)) {
        const uint32_t nv = le32(m + 8), nt = le32(m + 12);
        float *vv = (float *)malloc((size_t)nv * 8 * sizeof(float));
        uint32_t *ii = (uint32_t *)malloc((size_t)nt * 3 * sizeof(uint32_t));
        float rmax = 0.0f;
        if (vv && ii) {
            memcpy(vv, m + 16, (size_t)nv * 32);
            memcpy(ii, m + 16 + 32 * (size_t)nv, (size_t)nt * 12);
            for (uint32_t i = 0; i < nv; i++)
                for (int k = 0; k < 3; k++) if (fabsf(vv[i * 8 + (uint32_t)k]) > rmax) rmax = fabsf(vv[i * 8 + (uint32_t)k]);
            const float sc = rmax > 1e-6f ? radius / rmax : 1.0f;
            for (uint32_t i = 0; i < nv; i++) for (int k = 0; k < 3; k++) vv[i * 8 + (uint32_t)k] *= sc;
            for (uint32_t i = 0; i < nt * 3; i++) if (ii[i] >= nv) ii[i] = 0;
            *v = vv; *nv_out = nv; *idx = ii; *nt_out = nt;
            ok = 1;
        }
        if (!ok) { free(vv); free(ii); }
        free(m);
        return ok;
    }
    if (m && n > 0xA0 + 64 && m[0] == 0x20 && m[1] == 0x05 && m[2] == 0x04 && m[3] == 0x20) {
        const uint32_t vat = 0xA0, iat = le32(m + 0x14);
        if (iat > vat && iat + 8 <= n) {
            const uint32_t nv = (iat - vat) / 32, ni = (n - iat) / 2;
            float rmax = 0.0f;
            float *vv = (float *)malloc((size_t)nv * 8 * sizeof(float));
            uint32_t *ii = (uint32_t *)malloc((size_t)(ni + 1) * 3 * sizeof(uint32_t));
            if (vv && ii) {
                for (uint32_t i = 0; i < nv; i++)
                    for (int k = 0; k < 8; k++) {
                        const uint32_t u = le32(m + vat + i * 32 + 4 * (uint32_t)k);
                        memcpy(&vv[i * 8 + (uint32_t)k], &u, 4);
                        if (k < 3 && fabsf(vv[i * 8 + (uint32_t)k]) > rmax) rmax = fabsf(vv[i * 8 + (uint32_t)k]);
                    }
                const float sc = rmax > 1e-6f ? radius / rmax : 1.0f;
                for (uint32_t i = 0; i < nv; i++) {
                    float *q = vv + i * 8, o[8] = { q[0] * sc, q[1] * sc, q[2] * sc, q[6], q[7], q[3], q[4], q[5] };
                    memcpy(q, o, sizeof o);
                }
                int w[3] = { -1, -1, -1 };
                uint32_t cnt = 0, nt = 0;
                for (uint32_t i = 1; i < ni && i < 0x10000u; i++) {
                    const int ix = m[iat + 2 * i] | m[iat + 2 * i + 1] << 8;
                    if (ix >= (int)nv) break;
                    w[0] = w[1]; w[1] = w[2]; w[2] = ix;
                    cnt++;
                    if (cnt < 3 || w[0] == w[1] || w[1] == w[2] || w[0] == w[2]) continue;
                    ii[nt * 3] = (uint32_t)w[cnt & 1 ? 0 : 1];
                    ii[nt * 3 + 1] = (uint32_t)w[cnt & 1 ? 1 : 0];
                    ii[nt * 3 + 2] = (uint32_t)w[2];
                    nt++;
                }
                if (nt) { *v = vv; *nv_out = nv; *idx = ii; *nt_out = nt; ok = 1; }
            }
            if (!ok) { free(vv); free(ii); }
        }
    }
    free(m);
    return ok;
}

int pes6_ball3d_is_pc(const uint8_t *raw, uint32_t len) {
    uint32_t n = 0;
    uint8_t *m = unwrap_model(raw, len, &n);
    const int pc = m && ((n > 0xA0 && m[0] == 0x20 && m[1] == 0x05 && m[2] == 0x04 && m[3] == 0x20) || is_p6m1(m, n));
    free(m);
    return pc;
}

static int is_p6m1(const uint8_t *m, uint32_t len) {
    if (len < 16 || memcmp(m, "P6M1", 4) != 0) return 0;
    const uint32_t nv = le32(m + 8), nt = le32(m + 12);
    return nv > 0 && nt > 0 && nv < 200000 && nt < 400000 && 16ull + 32ull * nv + 12ull * nt <= len;
}

/* A P6M1 mesh (mods, docs/49): "P6M1" version nv nt, then nv x (x y z u v nx ny nz) and nt x (a b c). */
static int parse_p6m1(const uint8_t *m, uint32_t len) {
    (void)len;
    const uint32_t nv = le32(m + 8), nt = le32(m + 12);
    const uint8_t *vp = m + 16, *ip = vp + 32 * (size_t)nv;
    float rmax = 0.0f;
    for (uint32_t i = 0; i < nv; i++)
        for (int k = 0; k < 3; k++) {
            uint32_t u = le32(vp + i * 32 + 4 * (uint32_t)k);
            float f;
            memcpy(&f, &u, 4);
            if (fabsf(f) > rmax) rmax = fabsf(f);
        }
    if (rmax < 1e-6f) return 0;
    const float scale = 90.0f / rmax;
    const uint32_t keep = nt < MAX_TRIS_PC ? nt : MAX_TRIS_PC;
    B.tri = (bv *)malloc((size_t)keep * 3 * sizeof *B.tri);
    if (!B.tri) return 0;
    B.ntri = 0;
    for (uint32_t t = 0; t < keep; t++) {
        bv *o = &B.tri[B.ntri * 3];
        int bad = 0;
        for (int j = 0; j < 3; j++) {
            const uint32_t ix = le32(ip + 12 * (size_t)t + 4 * (size_t)j);
            if (ix >= nv) { bad = 1; break; }
            float f[8];
            for (int k = 0; k < 8; k++) {
                const uint32_t u = le32(vp + ix * 32 + 4 * (uint32_t)k);
                memcpy(&f[k], &u, 4);
            }
            for (int k = 0; k < 3; k++) { o[j].p[k] = f[k] * scale; o[j].n[k] = f[5 + k]; }
            o[j].t[0] = f[3];
            o[j].t[1] = f[4];
        }
        if (!bad) B.ntri++;
    }
    return B.ntri > 0;
}

/* P6M de balon (pcball/convertidor y futuros modelos nativos). */
static int parse_p6m(const uint8_t *m, uint32_t len) {
    p6m_model pm;
    char err[128] = "";
    if (p6m_model_load(m, len, &pm, err, sizeof err) != 0) return 0;
    if (!pm.nv || !pm.nt || !pm.idx || !pm.pos || !pm.nrm || !pm.uv) { p6m_model_free(&pm); return 0; }
    const uint32_t keep = pm.nt < MAX_TRIS ? pm.nt : MAX_TRIS;
    B.tri = (bv *)malloc((size_t)keep * 3 * sizeof *B.tri);
    if (!B.tri) { p6m_model_free(&pm); return 0; }
    B.ntri = 0;
    for (uint32_t t = 0; t < keep; t++) {
        bv *o = &B.tri[B.ntri * 3];
        int bad = 0;
        for (int k = 0; k < 3; k++) {
            const uint32_t i = pm.idx[3 * t + (uint32_t)k];
            if (i >= pm.nv) { bad = 1; break; }
            for (int a = 0; a < 3; a++) {
                o[k].p[a] = pm.pos[3 * i + a];
                o[k].n[a] = pm.nrm[3 * i + a];
            }
            o[k].t[0] = pm.uv[2 * i]; o[k].t[1] = pm.uv[2 * i + 1];
        }
        if (!bad) B.ntri++;
    }
    p6m_model_free(&pm);
    return B.ntri > 0;
}

/* Textura embebida P6M -> texels 0xAABBGGRR (para la previa si no hay PNG externo). */
static uint32_t *p6m_embedded_tex(const uint8_t *m, uint32_t len, int *w, int *h) {
    p6m_model pm;
    char err[128] = "";
    if (p6m_model_load(m, len, &pm, err, sizeof err) != 0) return NULL;
    int ti = -1;
    for (uint32_t i = 0; i < pm.nmats && ti < 0; i++) if (pm.mats[i].tex >= 0) ti = pm.mats[i].tex;
    if (ti < 0) for (uint32_t i = 0; i < pm.ntex && ti < 0; i++) ti = (int)i;
    uint32_t *px = NULL;
    if (ti >= 0 && (uint32_t)ti < pm.ntex && pm.tex[ti].data && pm.tex[ti].w > 0 && pm.tex[ti].h > 0) {
        const p6m_tex *t = &pm.tex[ti];
        px = malloc((size_t)t->w * t->h * sizeof *px);
        if (px) {
            for (int i = 0; i < t->w * t->h; i++) {
                const uint8_t *c = t->data + (size_t)i * 4;
                px[i] = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24;
            }
            *w = t->w; *h = t->h;
        }
    }
    p6m_model_free(&pm);
    return px;
}

/* The model's PRIMs -> B.tri. */
static int parse_model(const uint8_t *m, uint32_t len) {
    if (len >= 4 && !memcmp(m, "P6M ", 4)) return parse_p6m(m, len);
    if (is_p6m1(m, len)) return parse_p6m1(m, len);
    if (len > 0xA0 && m[0] == 0x20 && m[1] == 0x05 && m[2] == 0x04 && m[3] == 0x20) return parse_pc(m, len);
    if (len < 0xB0 || memcmp(m, "\x03\x00\xff\xff", 4) != 0) {
        fprintf(stderr, "[ball3d] not a ball model (03 00 FF FF)\n");
        return 0;
    }
    const uint32_t first = le32(m + 0x24), total = le32(m + 0x2C);
    uint32_t c = first ? first : 0x80;
    B.tri = (bv *)malloc((size_t)MAX_TRIS * 3 * sizeof *B.tri);
    if (!B.tri) return 0;
    B.ntri = 0;
    while (c + 0xB0 < len && (total == 0 || c < total)) {
        const uint32_t size = le32(m + c);
        if (size == 0 || c + size > len + 16) break;
        const uint32_t start = le32(m + c + 0x30);
        uint32_t p = c + ((start >= 0x80 && start <= 0xB0 && (start & 3) == 0) ? start : 0xB0);
        uint32_t org = 0, vaddr = 0, vtype = 0;
        struct { int type, n; } prims[MAX_PRIMS];
        int np = 0;
        while (p + 4 <= len) {
            const uint32_t w = le32(m + p), cmd = w >> 24, a = w & 0xFFFFFFu;
            if (cmd == 0x14) org = p;
            else if (cmd == 0x12) vtype = a;
            else if (cmd == 0x01) vaddr = a;
            else if (cmd == 0x04 && np < MAX_PRIMS) {
                prims[np].type = (int)((a >> 16) & 7);
                prims[np].n = (int)(a & 0xFFFF);
                np++;
            } else if (cmd == 0x0B) break;
            p += 4;
        }
        const vlayout L = layout_of(vtype);
        if (L.vsz <= 0) { c += size; continue; }
        uint32_t base = org + vaddr;
        for (int i = 0; i < np && B.ntri < MAX_TRIS; i++) {
            const int n = prims[i].n, type = prims[i].type;
            if (n < 1 || n > MAX_STRIP) { base += (uint32_t)(n > 0 ? n : 0) * (uint32_t)L.vsz; continue; }
            if ((type == 4 || type == 5) && n >= 3) {
                bv first_v = read_vertex(m, base, &L), prev2 = first_v, prev1 = read_vertex(m, base + (uint32_t)L.vsz, &L);
                for (int k = 2; k < n && B.ntri < MAX_TRIS; k++) {
                    const bv v = read_vertex(m, base + (uint32_t)k * (uint32_t)L.vsz, &L);
                    bv *t = &B.tri[B.ntri * 3];
                    if (type == 5) { t[0] = first_v; t[1] = prev1; t[2] = v; }
                    else { t[0] = prev2; t[1] = prev1; t[2] = v; }
                    B.ntri++;
                    prev2 = prev1;
                    prev1 = v;
                }
            } else if (type == 7 && n >= 3) {
                for (int k = 0; k + 2 < n && B.ntri < MAX_TRIS; k += 3) {
                    bv *t = &B.tri[B.ntri * 3];
                    t[0] = read_vertex(m, base + (uint32_t)k * (uint32_t)L.vsz, &L);
                    t[1] = read_vertex(m, base + (uint32_t)(k + 1) * (uint32_t)L.vsz, &L);
                    t[2] = read_vertex(m, base + (uint32_t)(k + 2) * (uint32_t)L.vsz, &L);
                    B.ntri++;
                }
            }
            base += (uint32_t)n * (uint32_t)L.vsz;
        }
        c += size;
    }
    return B.ntri > 0;
}

/* The game draws a ball model as strips; one hash per strip of its first three vertices' bytes (what
 * ge.c sees at VADDR), in drawing order, to recognise it later. Returns how many and the mean radius. */
int pes6_ball3d_prim_hashes(const uint8_t *raw, uint32_t len, uint32_t *out, int max, float *radius) {
    uint32_t mlen = 0;
    uint8_t *m = unwrap_model(raw, len, &mlen);
    int n = 0;
    double rsum = 0;
    int rn = 0;
    if (m && mlen >= 0xB0 && !memcmp(m, "\x03\x00\xff\xff", 4)) {
        const uint32_t first = le32(m + 0x24), total = le32(m + 0x2C);
        uint32_t c = first ? first : 0x80;
        while (c + 0xB0 < mlen && (total == 0 || c < total)) {
            const uint32_t size = le32(m + c);
            if (size == 0 || c + size > mlen + 16) break;
            const uint32_t start = le32(m + c + 0x30);
            uint32_t p = c + ((start >= 0x80 && start <= 0xB0 && (start & 3) == 0) ? start : 0xB0);
            uint32_t org = 0, vaddr = 0, vtype = 0;
            struct { int type, n; } prims[MAX_PRIMS];
            int np = 0;
            while (p + 4 <= mlen) {
                const uint32_t w = le32(m + p), cmd = w >> 24, a = w & 0xFFFFFFu;
                if (cmd == 0x14) org = p;
                else if (cmd == 0x12) vtype = a;
                else if (cmd == 0x01) vaddr = a;
                else if (cmd == 0x04 && np < MAX_PRIMS) { prims[np].type = (int)((a >> 16) & 7); prims[np].n = (int)(a & 0xFFFF); np++; }
                else if (cmd == 0x0B) break;
                p += 4;
            }
            const vlayout L = layout_of(vtype);
            if (L.vsz <= 0) { c += size; continue; }
            uint32_t base = org + vaddr;
            for (int i = 0; i < np; i++) {
                if (prims[i].n >= 3 && base + 3u * (uint32_t)L.vsz <= mlen && n < max) {
                    uint32_t h = 2166136261u;
                    for (int k = 0; k < 3 * L.vsz; k++) h = (h ^ m[base + (uint32_t)k]) * 16777619u;
                    out[n++] = h;
                    for (int k = 0; k < 3; k++) {
                        const bv v = read_vertex(m, base + (uint32_t)(k * L.vsz), &L);
                        rsum += sqrt((double)v.p[0] * v.p[0] + (double)v.p[1] * v.p[1] + (double)v.p[2] * v.p[2]);
                        rn++;
                    }
                }
                base += (uint32_t)(prims[i].n > 0 ? prims[i].n : 0) * (uint32_t)L.vsz;
            }
            c += size;
        }
    }
    free(m);
    if (radius) *radius = rn ? (float)(rsum / rn) : 90.0f;
    return n;
}

int pes6_ball3d_init(const uint8_t *model, uint32_t len, const char *png) {
    B.ready = 0;
    free(B.tri);
    B.tri = NULL;
    B.ntri = 0;
    free(B.tex);
    B.tex = NULL;
    if (!model || !len) return 0;
    uint32_t mlen = 0;
    uint8_t *m = unwrap_model(model, len, &mlen);
    if (!m) return 0;
    const int is_p6m = mlen >= 4 && !memcmp(m, "P6M ", 4);
    const int ok = parse_model(m, mlen);
    if (!ok) { free(m); return 0; }
    int w = 0, h = 0;
    uint32_t *px = (png && *png) ? pes6_png_load(png, &w, &h) : NULL;
    if (!px && is_p6m) px = p6m_embedded_tex(m, mlen, &w, &h);
    free(m);
    if (!px) {
        free(B.tri);
        B.tri = NULL;
        return 0;
    }
    if (w == 256 && h == 256) {
        B.tex = px;
    } else {
        pes6_img from = { w, h, px }, to = { 0, 0, NULL };
        if (pes6_img_resize(&from, &to, 256, 256)) B.tex = to.px;
        free(px);
    }
    if (!B.tex) {
        free(B.tri);
        B.tri = NULL;
        return 0;
    }
    B.ready = 1;
    return 1;
}

int pes6_ball3d_ready(void) { return B.ready; }

/* One frame: `angle` radians about the ball's own axis, `size` x `size` texels (0xAABBGGRR, alpha 0
 * outside the ball). */
void pes6_ball3d_render(float angle, int size, uint32_t *out) {
    if (!B.ready || !out || size < 8) return;
    if (size > MAX_SIDE) size = MAX_SIDE;
    memset(out, 0, (size_t)size * size * 4);
    for (int i = 0; i < size * size; i++) B.zbuf[i] = -1e9f;

    const float ca = cosf(angle), sa = sinf(angle);
    const float ct = cosf(0.3141593f), st = sinf(0.3141593f);     /* 18 degrees towards the viewer */
    const float k = (float)size / 210.0f, cx = size * 0.5f, cy = size * 0.5f;
    const float lx = 0.35f, ly = 0.55f, lz = 0.75f;

    for (int i = 0; i < B.ntri; i++) {
        const bv *v = &B.tri[i * 3];
        float X[3], Y[3], Z[3], U[3], V[3], S[3];
        for (int j = 0; j < 3; j++) {
            float x = v[j].p[0], y = v[j].p[1], z = v[j].p[2];
            float x1 = ca * x + sa * z, z1 = -sa * x + ca * z;        /* about the ball's own Y */
            float y1 = ct * y - st * z1, z2 = st * y + ct * z1;       /* tilted towards the viewer */
            X[j] = cx + x1 * k;
            Y[j] = cy - y1 * k;
            Z[j] = z2;
            U[j] = v[j].t[0];
            V[j] = v[j].t[1];
            const float nx = ca * v[j].n[0] + sa * v[j].n[2];
            const float nz1 = -sa * v[j].n[0] + ca * v[j].n[2];
            const float ny = ct * v[j].n[1] - st * nz1;
            const float nz = st * v[j].n[1] + ct * nz1;
            float lam = nx * lx + ny * ly + nz * lz;
            if (lam < 0.0f) lam = 0.0f;
            S[j] = 0.30f + 0.78f * lam;
        }
        const float den = (Y[1] - Y[2]) * (X[0] - X[2]) + (X[2] - X[1]) * (Y[0] - Y[2]);
        if (fabsf(den) < 1e-9f) continue;
        int x0 = (int)floorf(fminf(X[0], fminf(X[1], X[2])));
        int x1 = (int)ceilf(fmaxf(X[0], fmaxf(X[1], X[2])));
        int y0 = (int)floorf(fminf(Y[0], fminf(Y[1], Y[2])));
        int y1 = (int)ceilf(fmaxf(Y[0], fmaxf(Y[1], Y[2])));
        if (x1 < 0 || y1 < 0 || x0 >= size || y0 >= size) continue;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > size - 1) x1 = size - 1;
        if (y1 > size - 1) y1 = size - 1;
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                const float px = (float)x + 0.5f, py = (float)y + 0.5f;
                const float w0 = ((Y[1] - Y[2]) * (px - X[2]) + (X[2] - X[1]) * (py - Y[2])) / den;
                const float w1 = ((Y[2] - Y[0]) * (px - X[2]) + (X[0] - X[2]) * (py - Y[2])) / den;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
                const float z = w0 * Z[0] + w1 * Z[1] + w2 * Z[2];
                const int at = y * size + x;
                if (z <= B.zbuf[at]) continue;
                B.zbuf[at] = z;
                float u = w0 * U[0] + w1 * U[1] + w2 * U[2];
                float vv = w0 * V[0] + w1 * V[1] + w2 * V[2];
                u -= floorf(u);
                vv -= floorf(vv);
                int tx = (int)(u * 256.0f), ty = (int)(vv * 256.0f);
                if (tx > 255) tx = 255;
                if (ty > 255) ty = 255;
                const uint32_t c = B.tex[ty * 256 + tx];
                const float s = w0 * S[0] + w1 * S[1] + w2 * S[2];
                unsigned r = (unsigned)((float)(c & 0xFF) * s);
                unsigned g = (unsigned)((float)((c >> 8) & 0xFF) * s);
                unsigned b = (unsigned)((float)((c >> 16) & 0xFF) * s);
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
                out[at] = 0xFF000000u | b << 16 | g << 8 | r;
            }
        }
    }
}
