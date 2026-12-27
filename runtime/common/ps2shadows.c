/* PES6PORT -- sombras dinamicas PS2 (mallas de jugador/balon) sobre el overlay del GE.
 *
 * Portadas del puente P6VK (rama p6vk-pendiente): el calculo de posicion/alfa es el mismo
 * (microcodigo VU1, rejilla de cobertura y blob del estadio, datos de ps2_shadow_data.h) y
 * se dibuja como triangulos negros con alfa por vertice en la pasada de overlay del GE,
 * DESPUES del 3D del cuadro. Asi no toca ni el estado ni la iluminacion de los cuerpos: los
 * jugadores ya se dibujaron con la luz del GE y la sombra solo escribe pixeles de suelo que
 * pasan el z-test. Ver docs/92 (rama p6vk-pendiente) y docs/91.
 */
#include "ps2shadows.h"

#include "assets.h"
#include "ps2_shadow_data.h"
#include "pes6_game.h"
#include "stadiums.h"
#include "weather.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psprecomp/mem.h>

#define SH_CAP_RING 128
#define SH_LIVE_MAX 48
#define PS2_DAY_LIGHT_LX  1.28f             /* L diurna PS2 en ejes del mundo GE/P6M (giro 180) */
#define PS2_DAY_LIGHT_LZ (-1.2f)

typedef struct {
    pes6_ge_pt *v;
    uint32_t n, cap;
} ps2s_ctx;

typedef struct {
    uint8_t ok;
    float t1[6][16];              /* huesos 0..5 del rig vivo, en espacio del GE (vista) */
    float node_m[16];             /* matriz node+0x50 capturada */
} shadow_src;

typedef struct {
    uint8_t ok;
    float model[16];              /* modelo de mundo del balon dibujado */
    float radius;                 /* radio de mundo de la malla del balon */
    float lx, lz;                 /* posicion logica del balon */
} ball_shadow;

static int sh_on(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("PES6_SHADOWS"); on = !(e && *e == '0'); }
    return on;
}

static int sh_fin4(const float *m, int n, float lim) {
    for (int i = 0; i < n; i++) if (!isfinite(m[i]) || fabsf(m[i]) > lim) return 0;
    return 1;
}
static int sh_mat_ok(const float m[16]) {
    if (!sh_fin4(m, 16, 1e6f)) return 0;
    float s = 0.0f;
    for (int i = 0; i < 16; i++) s += fabsf(m[i]);
    return s > 0.5f;
}

static uint16_t sh_rd16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t sh_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static float sh_rdf(const uint8_t *p) { uint32_t u = sh_rd32(p); float f; memcpy(&f, &u, 4); return f; }
static float sh_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* FUN_00186fe0: interior de triangulo por signo de los tres productos cruzados (>=0). */
static int sh_in_tri(float px, float pz, const uint8_t *a, const uint8_t *b, const uint8_t *c) {
    const float ax = (float)(int16_t)sh_rd16(a), az = (float)(int16_t)sh_rd16(a + 2);
    const float bx = (float)(int16_t)sh_rd16(b), bz = (float)(int16_t)sh_rd16(b + 2);
    const float cx = (float)(int16_t)sh_rd16(c), cz = (float)(int16_t)sh_rd16(c + 2);
    float dx, dz, qx, qz;
    dx = bx - ax; dz = bz - az; qx = px - ax; qz = pz - az;
    if (dx * qz < dz * qx) return 0;
    dx = cx - bx; dz = cz - bz; qx = px - bx; qz = pz - bz;
    if (dx * qz < dz * qx) return 0;
    dx = ax - cx; dz = az - cz; qx = px - cx; qz = pz - cz;
    if (dx * qz < dz * qx) return 0;
    return 1;
}

/* FUN_00186ce0: peso interpolado en el triangulo (vertices int16 x,z + u16 peso). */
static float sh_tri_cov(float px, float pz, const uint8_t *a, const uint8_t *b, const uint8_t *c) {
    const float xa = (float)(int16_t)sh_rd16(a), za = (float)(int16_t)sh_rd16(a + 2);
    const float xb = (float)(int16_t)sh_rd16(b), zb = (float)(int16_t)sh_rd16(b + 2);
    const float xc = (float)(int16_t)sh_rd16(c), zc = (float)(int16_t)sh_rd16(c + 2);
    const float wa = (float)sh_rd16(a + 4) / 65535.0f;
    const float wb = (float)sh_rd16(b + 4) / 65535.0f;
    const float wc = (float)sh_rd16(c + 4) / 65535.0f;
    const float f22 = px - xa, f24 = xb - xa, f25 = zb - za;
    const float f3 = (xc - xa) - f24, f23 = pz - za, f2 = (zc - za) - f25;
    float f0, f20 = 0.0f, f21 = 0.0f;
    if (f2 == 0.0f) {
        f21 = f25;
        f0 = f22 / f23;
        f20 = f0 * f25;
    } else if (f3 == 0.0f) {
        f20 = f24;
        f0 = f23 / f22;
        f21 = f0 * f24;
    } else {
        f0 = f2 / f3;
        if (f22 == 0.0f) {
            /* Rama 186dac: en el codigo PS2 salta el msub; el punto Q queda en x=0. */
            f21 = f25 - f0 * f24;
            f20 = 0.0f;
        } else {
            const float acc = f25;
            f21 = acc - f0 * f24;             /* msub.s: ACC - f0*f24 */
            if (f23 == 0.0f) {
                const float f1 = f21 / f0;
                f21 = 0.0f;
                f20 = -1.0f * f1;              /* rama 186f7c */
            } else {
                const float f1 = f23 / f22;
                f0 = f1 - f0;
                f20 = f21 / f0;
                f21 = f1 * f20;
            }
        }
    }
    /* Longitudes |BC|, |Q-B| y |Q-A|, |P-A| (sqrtf = 0x1cd9e0). */
    const float f1 = f20 - f24;
    const float lenBC = sqrtf(f2 * f2 + f3 * f3);
    const float fdz = f21 - f25;
    const float lenQB = sqrtf(f1 * f1 + fdz * fdz);
    const float wQ = wb + (wc - wb) * lenQB / lenBC;
    const float lenQA = sqrtf(f20 * f20 + f21 * f21);
    const float lenPA = sqrtf((px - xa) * (px - xa) + (pz - za) * (pz - za));
    if (!(lenPA < lenQA)) return wQ;
    return wa + (wQ - wa) * lenPA / lenQA;
}

/* FUN_00186a60: cobertura de la rejilla PS2 en coordenadas logicas [-30000,30000). */
static float sh_grid_coverage(const uint8_t *g, uint32_t gsz, float x, float z) {
    if (!g || gsz < 0x0c) return 0.0f;
    if (x <= -30000.0f || x >= 30000.0f || z <= -30000.0f || z >= 30000.0f) return 0.0f;
    const uint32_t off0 = sh_rd32(g), off1 = sh_rd32(g + 4), off2 = sh_rd32(g + 8);
    const int ix = (int)((x + 30000.0f) / 2000.0f);
    const int iz = (int)((z + 30000.0f) / 2000.0f);
    if (ix < 0 || ix >= 30 || iz < 0 || iz >= 30) return 0.0f;
    const uint32_t cp = off0 + 8u * (uint32_t)(ix + iz * 30);
    if (cp + 8u > gsz) return 0.0f;
    const int16_t cnt = (int16_t)sh_rd16(g + cp);
    const uint16_t val = sh_rd16(g + cp + 2);
    const uint32_t ptr = sh_rd32(g + cp + 4);
    if (cnt == 0) {
        float c = (float)val / 65535.0f;
        if (c > 1.0f) c = 1.0f;
        return c;
    }
    for (int i = 0; i < cnt; i++) {
        const uint32_t lp = ptr + 2u * (uint32_t)i;
        if (lp + 2u > gsz) break;
        const uint32_t ti = sh_rd16(g + lp);
        const uint32_t tb = off1 + 6u * ti;
        if (tb + 6u > gsz) continue;
        uint32_t vi[3];
        for (int k = 0; k < 3; k++) vi[k] = off2 + 6u * sh_rd16(g + tb + 2u * (uint32_t)k);
        if (vi[0] + 6u > gsz || vi[1] + 6u > gsz || vi[2] + 6u > gsz) continue;
        const uint8_t *pa = g + vi[0], *pb = g + vi[1], *pc = g + vi[2];
        if (!sh_in_tri(x, z, pa, pb, pc)) continue;
        const float cov = sh_tri_cov(x, z, pa, pb, pc);
        return cov > 1.0f ? 1.0f : cov;
    }
    return 0.0f;
}


static int shadow_push(ps2s_ctx *b, float x, float y, float z, float a01) {
    if (b->n >= b->cap) {
        uint32_t nc = b->cap ? b->cap * 2u : 2048u;
        while (nc < b->n + 1u) nc *= 2u;
        pes6_ge_pt *q = (pes6_ge_pt *)realloc(b->v, (size_t)nc * sizeof *q);
        if (!q) return 0;
        b->v = q;
        b->cap = nc;
    }
    int ab = (int)(a01 * 255.0f + 0.5f);
    if (ab < 0) ab = 0;
    if (ab > 255) ab = 255;
    pes6_ge_pt *v = &b->v[b->n++];
    v->x = x; v->y = y; v->z = z;
    v->rgba = (uint32_t)ab << 24;      /* negro; alfa 8 bits del GE */
    return 1;
}

static void shadow_alpha(float y, float Cx, float Cy, float Lx, float Lz,
                         float *ox, float *oz, float *oa) {
    /* El mundo P6VK tiene y negativa hacia arriba (pies ~0, cabeza ~-88), igual que
     * Y_ps2 del VU: alfa = C.y + C.x * Y_ps2; se apaga hacia la cabeza. */
    float a = Cy + Cx * y;
    if (a < 0.0f) a = 0.0f;
    if (a > Cy) a = Cy;
    int ai = (int)a;                        /* FTOI0: trunca hacia cero */
    *ox = -y * Lx;                          /* desplazamiento a y=0 (se suma a x,z) */
    *oz = -y * Lz;
    *oa = (ai > 0 ? (float)ai : 0.0f) / 128.0f;
}

static void shadow_emit_block12(ps2s_ctx *b, const float (*t1w)[16], int block,
                                float Lx, float Lz, float Cx, float Cy) {
    const float (*local)[3] = block == 1 ? ps2_shadow1_local : ps2_shadow2_local;
    const uint8_t *bone = block == 1 ? ps2_shadow1_bone : ps2_shadow2_bone;
    const uint16_t *idx = block == 1 ? ps2_shadow1_idx : ps2_shadow2_idx;
    const uint32_t nv = block == 1 ? PS2_SHADOW1_NV : PS2_SHADOW2_NV;
    const uint32_t ntri = block == 1 ? PS2_SHADOW1_NTRI : PS2_SHADOW2_NTRI;
    float wx[128], wy[128], wz[128], wa[128];
    if (nv > 128) return;
    for (uint32_t i = 0; i < nv; i++) {
        const float *m = t1w[bone[i]];
        const float lx = local[i][0], ly = local[i][1], lz = local[i][2];
        const float x = (m[0] * lx + m[4] * ly + m[8] * lz) * (1.0f / 2048.0f) + m[12];
        const float y = (m[1] * lx + m[5] * ly + m[9] * lz) * (1.0f / 2048.0f) + m[13];
        const float z = (m[2] * lx + m[6] * ly + m[10] * lz) * (1.0f / 2048.0f) + m[14];
        float dx, dz, a;
        shadow_alpha(y, Cx, Cy, Lx, Lz, &dx, &dz, &a);
        wx[i] = x + dx; wy[i] = 0.0f; wz[i] = z + dz; wa[i] = a;
    }
    for (uint32_t t = 0; t < ntri; t++) {
        const uint16_t a = idx[3u * t], c = idx[3u * t + 1u], d = idx[3u * t + 2u];
        if (!shadow_push(b, wx[a], wy[a], wz[a], wa[a])) return;
        if (!shadow_push(b, wx[c], wy[c], wz[c], wa[c])) return;
        if (!shadow_push(b, wx[d], wy[d], wz[d], wa[d])) return;
    }
}

static void shadow_emit_block0(ps2s_ctx *b, const float (*t1w)[16],
                               float Lx, float Lz, float Cx, float Cy) {
    float wx[PS2_SHADOW0_NV], wy[PS2_SHADOW0_NV], wz[PS2_SHADOW0_NV], wa[PS2_SHADOW0_NV];
    for (uint32_t i = 0; i < PS2_SHADOW0_NV; i++) {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        int any = 0;
        for (int k = 0; k < 4; k++) {
            const float w = (float)ps2_shadow0_weight[i][k] / 128.0f;
            if (w <= 0.0f) continue;
            const float *m = t1w[ps2_shadow0_bone[i][k]];
            const float lx = ps2_shadow0_local[i][k][0];
            const float ly = ps2_shadow0_local[i][k][1];
            const float lz = ps2_shadow0_local[i][k][2];
            x += ((m[0] * lx + m[4] * ly + m[8] * lz) * (1.0f / 2048.0f) + m[12]) * w;
            y += ((m[1] * lx + m[5] * ly + m[9] * lz) * (1.0f / 2048.0f) + m[13]) * w;
            z += ((m[2] * lx + m[6] * ly + m[10] * lz) * (1.0f / 2048.0f) + m[14]) * w;
            any = 1;
        }
        if (!any) { x = y = z = 0.0f; }
        float dx, dz, a;
        shadow_alpha(y, Cx, Cy, Lx, Lz, &dx, &dz, &a);
        wx[i] = x + dx; wy[i] = 0.0f; wz[i] = z + dz; wa[i] = a;
    }
    for (uint32_t t = 0; t < PS2_SHADOW0_NTRI; t++) {
        const uint16_t a = ps2_shadow0_idx[3u * t], c = ps2_shadow0_idx[3u * t + 1u],
                       d = ps2_shadow0_idx[3u * t + 2u];
        if (!shadow_push(b, wx[a], wy[a], wz[a], wa[a])) return;
        if (!shadow_push(b, wx[c], wy[c], wz[c], wa[c])) return;
        if (!shadow_push(b, wx[d], wy[d], wz[d], wa[d])) return;
    }
}

/* Malla real del balon PS2 (entrada 39, 156 tri / 80 pos) en su transform de mundo. */
static void shadow_emit_ball(ps2s_ctx *b, const ball_shadow *bs,
                             float Lx, float Lz, float Cx, float Cy) {
    if (!bs->ok || !(bs->radius > 0.0f)) return;
    float c0[3] = { bs->model[0], bs->model[1], bs->model[2] };
    float c1[3] = { bs->model[4], bs->model[5], bs->model[6] };
    float c2[3] = { bs->model[8], bs->model[9], bs->model[10] };
    const float l0 = sqrtf(c0[0] * c0[0] + c0[1] * c0[1] + c0[2] * c0[2]);
    const float l1 = sqrtf(c1[0] * c1[0] + c1[1] * c1[1] + c1[2] * c1[2]);
    const float l2 = sqrtf(c2[0] * c2[0] + c2[1] * c2[1] + c2[2] * c2[2]);
    float r[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    if (l0 > 1e-6f && l1 > 1e-6f && l2 > 1e-6f) {
        for (int k = 0; k < 3; k++) {
            r[0][k] = c0[k] / l0;
            r[1][k] = c1[k] / l1;
            r[2][k] = c2[k] / l2;
        }
    }
    const float sc = bs->radius / PS2_SHADOW_BALL_R;
    const float cx = bs->model[12], cy = bs->model[13], cz = bs->model[14];
    float wx[PS2_SHADOW_BALL_NV], wy[PS2_SHADOW_BALL_NV], wz[PS2_SHADOW_BALL_NV], wa[PS2_SHADOW_BALL_NV];
    for (uint32_t i = 0; i < PS2_SHADOW_BALL_NV; i++) {
        const float lx = ps2_shadow_ball_local[i][0] * sc;
        const float ly = ps2_shadow_ball_local[i][1] * sc;
        const float lz = ps2_shadow_ball_local[i][2] * sc;
        const float x = cx + r[0][0] * lx + r[1][0] * ly + r[2][0] * lz;
        const float y = cy + r[0][1] * lx + r[1][1] * ly + r[2][1] * lz;
        const float z = cz + r[0][2] * lx + r[1][2] * ly + r[2][2] * lz;
        float dx, dz, a;
        shadow_alpha(y, Cx, Cy, Lx, Lz, &dx, &dz, &a);
        wx[i] = x + dx; wy[i] = 0.0f; wz[i] = z + dz; wa[i] = a;
    }
    for (uint32_t t = 0; t < PS2_SHADOW_BALL_NTRI; t++) {
        const uint16_t a = ps2_shadow_ball_idx[3u * t], c = ps2_shadow_ball_idx[3u * t + 1u],
                       d = ps2_shadow_ball_idx[3u * t + 2u];
        if (!shadow_push(b, wx[a], wy[a], wz[a], wa[a])) return;
        if (!shadow_push(b, wx[c], wy[c], wz[c], wa[c])) return;
        if (!shadow_push(b, wx[d], wy[d], wz[d], wa[d])) return;
    }
}

static float shadow_height_cm(const pes6_chara *c) {
    const pes6_sheet *sh = c ? pes6_chara_sheet(c) : NULL;
    const pes6_db_player *db = sh ? pes6_db_player_at(sh->db_id) : NULL;
    if (!db) return 0.0f;                  /* sin ficha: sin offset de altura */
    return (float)((((const uint8_t *)db)[0x58] & 0x3Fu) + 148u);
}


/* ---- fuentes por nodo capturadas en el hilo del juego y entregadas al del GE ---- */
typedef struct {
    uint32_t node;
    uint8_t low13, node_ok;
    float t1[6][16];
    float node_m[16];
} shadow_cap;
static shadow_cap g_cap[SH_CAP_RING];
static uint32_t g_cap_next;

typedef struct {
    int used;
    uint32_t node;
    float t1[6][16];
    float node_m[16];
    uint8_t node_ok;
    uint64_t stamp;
} shadow_live;
static shadow_live g_live[SH_LIVE_MAX];
static uint64_t g_live_clock;

static void shadow_cap_job(uint64_t slot, uint64_t unused) {
    (void)unused;
    const shadow_cap *c = &g_cap[slot % SH_CAP_RING];
    shadow_live *e = NULL;
    for (int i = 0; i < SH_LIVE_MAX; i++)
        if (g_live[i].used && g_live[i].node == c->node) { e = &g_live[i]; break; }
    if (!e) {
        for (int i = 0; i < SH_LIVE_MAX; i++) if (!g_live[i].used) { e = &g_live[i]; break; }
    }
    if (!e) {
        e = &g_live[0];
        for (int i = 1; i < SH_LIVE_MAX; i++) if (g_live[i].stamp < e->stamp) e = &g_live[i];
    }
    memset(e, 0, sizeof *e);
    e->used = 1; e->node = c->node;
    memcpy(e->t1, c->t1, sizeof e->t1);
    memcpy(e->node_m, c->node_m, sizeof e->node_m);
    e->node_ok = c->node_ok;
    e->stamp = ++g_live_clock;
}

void pes6_ps2shadows_capture_node(uint32_t node, const float *t1, int low13) {
    if (!node || !t1 || node < 0x08800000u || node >= 0x0A000000u) return;
    const float *nm = (const float *)psp_mem_ptr(node + PES6_NODE_MATRIX, 16 * sizeof(float));
    const uint32_t slot = g_cap_next++ % SH_CAP_RING;
    shadow_cap *c = &g_cap[slot];
    c->node = node; c->low13 = (uint8_t)(low13 != 0);
    memcpy(c->t1, t1, sizeof c->t1);
    c->node_ok = 0;
    memset(c->node_m, 0, sizeof c->node_m);
    if (nm) {
        float m[16];
        memcpy(m, nm, sizeof m);
        if (sh_fin4(m, 16, 1e7f) && sh_mat_ok(m)) {
            memcpy(c->node_m, m, sizeof m);
            c->node_ok = 1;
        }
    }
    pes6_ge_post(shadow_cap_job, slot, 0);
}

static const shadow_live *shadow_live_find(uint32_t node) {
    for (int i = 0; i < SH_LIVE_MAX; i++)
        if (g_live[i].used && g_live[i].node == node) return &g_live[i];
    return NULL;
}

/* ---- balon: lo captura ge.c al dibujar la malla P6M del balon ---- */
static struct {
    int ok;
    float model[12];              /* S.world del balon en el GE */
    float scale;                  /* escala de la malla P6M (1/32768) */
    float rloc;                   /* radio local maximo de la malla cruda */
} g_ball;

void pes6_ps2shadows_capture_ball(const float model[12], const pes6_ge_mesh *bm) {
    if (!sh_on() || !model || !bm || !bm->v || !bm->nv) return;
    if (!sh_fin4(model, 12, 1e7f)) return;
    float r = 0.0f;
    for (uint32_t i = 0; i < bm->nv; i++) {
        const float *p = bm->v + (size_t)i * 8;
        for (int k = 0; k < 3; k++) {
            const float a = fabsf(p[k]);
            if (a > r) r = a;
        }
    }
    memcpy(g_ball.model, model, sizeof g_ball.model);
    g_ball.scale = bm->scale > 0.0f ? bm->scale : (1.0f / 32768.0f);
    g_ball.rloc = r;
    g_ball.ok = r > 0.0f;
}

/* ---- recursos del estadio: rejilla de cobertura y blob de clima/luces ---- */
static struct {
    int loaded, stadium, var, ok;
    uint8_t *grid, *blob;
    uint32_t grid_sz, blob_sz;
} g_assets;

static uint8_t *sh_read_span(const char *path, uint32_t off, uint32_t size, uint32_t *out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, (long)off, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc(size ? size : 1u);
    if (!buf) { fclose(f); return NULL; }
    const size_t got = fread(buf, 1, size, f);
    fclose(f);
    if (got != size) { free(buf); return NULL; }
    if (out) *out = size;
    return buf;
}

static int shadow_assets(int stadium, int var) {
    if (g_assets.loaded && g_assets.stadium == stadium && g_assets.var == var) return g_assets.ok;
    free(g_assets.grid); free(g_assets.blob);
    memset(&g_assets, 0, sizeof g_assets);
    g_assets.loaded = 1; g_assets.stadium = stadium; g_assets.var = var;
    if (stadium < 0) {
        const uint8_t *bg = NULL, *bb = NULL;
        uint32_t gs = 0, bs = 0;
        if (!pes6_stadiums_base_shadow(&bg, &gs, &bb, &bs) || !bg || !bb) return 0;
        g_assets.grid = (uint8_t *)malloc(gs);
        g_assets.blob = (uint8_t *)malloc(bs);
        if (!g_assets.grid || !g_assets.blob) return 0;
        memcpy(g_assets.grid, bg, gs); g_assets.grid_sz = gs;
        memcpy(g_assets.blob, bb, bs); g_assets.blob_sz = bs;
        g_assets.ok = g_assets.blob_sz >= 0x48 + 0xa4;
        return g_assets.ok;
    }
    const char *path = NULL;
    uint32_t off = 0, size = 0, crc = 0;
    if (!pes6_assets_shadow(stadium, var, 0, &path, &off, &size, &crc) || !size) return 0;
    g_assets.grid = sh_read_span(path, off, size, &g_assets.grid_sz);
    path = NULL;
    if (g_assets.grid && pes6_assets_shadow(stadium, var, 1, &path, &off, &size, &crc))
        g_assets.blob = sh_read_span(path, off, size, &g_assets.blob_sz);
    g_assets.ok = g_assets.grid != NULL && g_assets.blob != NULL && g_assets.blob_sz >= 0x48 + 0xa4;
    return g_assets.ok;
}

static void mat4_mul(float out[16], const float a[16], const float b[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}
static int mat4_affine_inv(float out[16], const float m[16]) {
    const float a = m[0], b = m[4], c = m[8];
    const float d = m[1], e = m[5], f = m[9];
    const float g = m[2], h = m[6], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(fabsf(det) > 1e-12f)) return -1;
    const float id = 1.0f / det;
    const float r00 = (e * i - f * h) * id, r01 = (c * h - b * i) * id, r02 = (b * f - c * e) * id;
    const float r10 = (f * g - d * i) * id, r11 = (a * i - c * g) * id, r12 = (c * d - a * f) * id;
    const float r20 = (d * h - e * g) * id, r21 = (b * g - a * h) * id, r22 = (a * e - b * d) * id;
    const float tx = m[12], ty = m[13], tz = m[14];
    memset(out, 0, 64);
    out[0] = r00; out[1] = r10; out[2] = r20;
    out[4] = r01; out[5] = r11; out[6] = r21;
    out[8] = r02; out[9] = r12; out[10] = r22;
    out[12] = -(r00 * tx + r01 * ty + r02 * tz);
    out[13] = -(r10 * tx + r11 * ty + r12 * tz);
    out[14] = -(r20 * tx + r21 * ty + r22 * tz);
    out[15] = 1.0f;
    return 0;
}

static ps2s_ctx g_out;   /* buffer reutilizado entre cuadros */
static void shadow_build_vertices(const float view12[12]) {
    static ps2s_ctx ctx;
    ctx.n = 0;
    if (!sh_on() || !view12) { g_ball.ok = 0; return; }
    const int stadium = pes6_stadiums_current_ps2();
    const int night = pes6_weather_night() ? 1 : 0;
    const int var = night ? 3 : 0;
    /* Estadio nativo P6M: rejilla/blob PS2 del P6PAK. Estadio base de la PSP: los de la
     * entrada 9581..9584 que el juego carga (misma rejilla/ blob del paquete PSP). */
    const int assets_ok = stadium >= 0 ? shadow_assets(stadium, var) : shadow_assets(-1, night);
    if (getenv("PES6_SHADOW_LOG")) {
        static int nlog;
        if ((nlog++ % 120) == 0) {
            fprintf(stderr, "[shadows] log %d: wk=%d night=%d estadio=%s%d assets=%d grid=%u blob=%u ball=%d\n",
                    nlog, pes6_weather_kind(), night, stadium < 0 ? "base PSP " : "", stadium,
                    assets_ok, g_assets.grid_sz, g_assets.blob_sz, g_ball.ok);
        }
    }
    if (!assets_ok) { g_ball.ok = 0; return; }

    /* 4x3 del overlay -> 4x4 columna-mayor y su inversa (vista -> mundo). */
    float view[16], inv_view[16];
    memset(view, 0, sizeof view);
    view[0] = view12[0]; view[1] = view12[1]; view[2] = view12[2];
    view[4] = view12[3]; view[5] = view12[4]; view[6] = view12[5];
    view[8] = view12[6]; view[9] = view12[7]; view[10] = view12[8];
    view[12] = view12[9]; view[13] = view12[10]; view[14] = view12[11];
    view[15] = 1.0f;
    if (mat4_affine_inv(inv_view, view) != 0) { g_ball.ok = 0; return; }

    const uint8_t *blob = g_assets.blob + 0x48;
    const float H = sh_rdf(blob + 0x8c);
    const float nearVal = sh_rdf(blob + 0x94), nearD = sh_rdf(blob + 0x98);
    const float farD = sh_rdf(blob + 0x9c), farVal = sh_rdf(blob + 0xa0);
    float focal = 0.0f;
    {
        uint32_t w = psp_read32(0x089D6590u);
        memcpy(&focal, &w, 4);
    }
    if (!(focal > 1.0f)) focal = 1430.0f;
    const float camy = inv_view[13];
    const float fwd_y = inv_view[9];
    const int xi = (int)(32768.0f * asinf(sh_clampf(fwd_y, -1.0f, 1.0f)) / 3.14159265358979323846f);
    const int yi = (int)(-5.0f * camy);
    float f26 = 1.0f;
    if (xi >= -1849 && yi >= -1849) {
        const int mn = xi < yi ? xi : yi;
        f26 = (float)(-1350 - mn) / 500.0f;
    }
    for (int i = 1; i < PES6_CHARAS; i++) {
        const pes6_chara *c = pes6_chara_at(i);
        if (!c || !c->anim) continue;
        const uint32_t obj = psp_read32(c->anim);
        if (!obj) continue;
        const uint32_t node = psp_read32(obj + PES6_CHARA_OBJ_NODE);
        if (!node) continue;
        const shadow_live *lr = shadow_live_find(node);
        if (!lr) continue;
        float t1w[6][16];
        for (int k = 0; k < 6; k++) mat4_mul(t1w[k], inv_view, lr->t1[k]);
        float wx, wy, wz;
        if (lr->node_ok) {
            float nw[16];
            mat4_mul(nw, inv_view, lr->node_m);
            wx = nw[12]; wy = nw[13]; wz = nw[14];
        } else {
            wx = -0.2f * c->pos.x; wy = -0.2f * c->pos.y; wz = 0.2f * c->pos.z;
        }
        const float lx = c->pos.x, lz = c->pos.z;
        const float height = shadow_height_cm(c);
        const int lod = psp_read8(obj + 0x1ba);
        const float px = wx, py = wy + 0.512f * height, pz = wz;
        const float view_z = view[2] * px + view[6] * py + view[10] * pz + view[14];
        const float d = view_z / focal;
        float v118;
        if (d <= nearD) v118 = nearVal;
        else if (d >= farD) v118 = farVal;
        else {
            const float t = (d - farD) / (nearD - farD);
            v118 = nearVal * (1.0f - t) + farVal * t;
        }
        const float cov = sh_grid_coverage(g_assets.grid, g_assets.grid_sz, lx, lz);
        float v114 = sh_clampf(1.0f - cov, 0.3f, 1.0f);
        const float ov = (2.0f - d) * 2.0f;
        if (ov < 1.0f && f26 < 1.0f) {
            v114 = ov > f26 ? ov : f26;
            if (v114 < 0.0f) v114 = 0.0f;
        }
        const float Cy = 128.0f * v114 * v118;
        const float Cx = Cy / H;
        if (!night) {
            if (lod == 0 || lod == 1)
                shadow_emit_block0(&ctx, (const float (*)[16])t1w, PS2_DAY_LIGHT_LX, PS2_DAY_LIGHT_LZ, Cx, Cy);
            else
                shadow_emit_block12(&ctx, (const float (*)[16])t1w, 1, PS2_DAY_LIGHT_LX, PS2_DAY_LIGHT_LZ, Cx, Cy);
        } else {
            /* Noche: misma silueta que de dia (bloque 0 en LOD 0/1, bloque 1 en el resto) en
             * las 4 direcciones de las torres de luz, no la plantilla en estrella (bloque 2). */
            static const float sx[4] = { 1.0f, -1.0f, 1.0f, -1.0f };
            static const float sz[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
            const float X = wx, Z = wz;
            for (int k = 0; k < 4; k++) {
                const float Lx = sx[k] - X / 5120.0f;
                const float Lz = sz[k] - Z / 5120.0f;
                if (lod == 0 || lod == 1)
                    shadow_emit_block0(&ctx, (const float (*)[16])t1w, Lx, Lz, Cx, Cy);
                else
                    shadow_emit_block12(&ctx, (const float (*)[16])t1w, 1, Lx, Lz, Cx, Cy);
            }
        }
    }
    if (g_ball.ok) {
        ball_shadow bs;
        memset(&bs, 0, sizeof bs);
        float ms[16], bm[16];
        memset(ms, 0, sizeof ms);
        ms[0] = g_ball.model[0]; ms[1] = g_ball.model[1]; ms[2] = g_ball.model[2];
        ms[4] = g_ball.model[3]; ms[5] = g_ball.model[4]; ms[6] = g_ball.model[5];
        ms[8] = g_ball.model[6]; ms[9] = g_ball.model[7]; ms[10] = g_ball.model[8];
        ms[12] = g_ball.model[9]; ms[13] = g_ball.model[10]; ms[14] = g_ball.model[11];
        ms[15] = 1.0f;
        for (int c = 0; c < 3; c++)
            for (int r = 0; r < 4; r++) ms[c * 4 + r] *= g_ball.scale;
        mat4_mul(bm, inv_view, ms);
        const float sx = sqrtf(bm[0] * bm[0] + bm[1] * bm[1] + bm[2] * bm[2]);
        bs.radius = g_ball.rloc * sx;
        const pes6_ball *bo = pes6_ball_obj();
        if (bo) { bs.lx = bo->pos.x; bs.lz = bo->pos.z; }
        else { bs.lx = -5.0f * bm[12]; bs.lz = 5.0f * bm[14]; }
        if (bs.radius > 0.0f) {
            bs.ok = 1;
            memcpy(bs.model, bm, sizeof bs.model);
            const float cov = sh_grid_coverage(g_assets.grid, g_assets.grid_sz, bs.lx, bs.lz);
            const float v114 = sh_clampf(1.0f - cov, 0.3f, 1.0f);
            const float Cy = 128.0f * v114 * nearVal;
            const float Cx = Cy / (H * (night ? 1.0f : 4.0f));
            if (!night) {
                shadow_emit_ball(&ctx, &bs, PS2_DAY_LIGHT_LX, PS2_DAY_LIGHT_LZ, Cx, Cy);
            } else {
                static const float sx4[4] = { 1.0f, -1.0f, 1.0f, -1.0f };
                static const float sz4[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
                const float X = bm[12], Z = bm[14];
                for (int k = 0; k < 4; k++) {
                    const float Lx = sx4[k] - X / 5120.0f;
                    const float Lz = sz4[k] - Z / 5120.0f;
                    shadow_emit_ball(&ctx, &bs, Lx, Lz, Cx, Cy);
                }
            }
        }
        g_ball.ok = 0;
    }
    g_out = ctx;
    if (getenv("PES6_SHADOW_LOG") && g_out.n) {
        static int slog;
        if ((slog++ % 120) == 0) {
            float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
            unsigned amin = 255, amax = 0;
            for (uint32_t i = 0; i < g_out.n; i++) {
                const pes6_ge_pt *v = &g_out.v[i];
                if (v->x < mn[0]) mn[0] = v->x; if (v->x > mx[0]) mx[0] = v->x;
                if (v->y < mn[1]) mn[1] = v->y; if (v->y > mx[1]) mx[1] = v->y;
                if (v->z < mn[2]) mn[2] = v->z; if (v->z > mx[2]) mx[2] = v->z;
                const unsigned a = v->rgba >> 24;
                if (a < amin) amin = a; if (a > amax) amax = a;
            }
            const pes6_ge_pt *v0 = &g_out.v[0];
            fprintf(stderr, "[shadows] verts=%u x[%.1f %.1f] y[%.1f %.1f] z[%.1f %.1f] a[%.3f %.3f] v0=(%.1f %.1f %.1f a=%.3f)\n",
                    g_out.n, mn[0], mx[0], mn[1], mx[1], mn[2], mx[2], amin / 255.0f, amax / 255.0f,
                    v0->x, v0->y, v0->z, (v0->rgba >> 24) / 255.0f);
        }
    }
}

const pes6_ge_pt *pes6_ps2shadows_build(const float view[12], int *count) {
    if (count) *count = 0;
    g_out.n = 0;
    shadow_build_vertices(view);
    if (count) *count = (int)g_out.n;
    return g_out.n >= 3 ? g_out.v : NULL;
}
