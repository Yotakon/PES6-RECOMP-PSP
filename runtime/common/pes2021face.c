/* PES6PORT — conversor nativo de caras PES 2019/2020/2021 a P6M (menu Datos > Conversion).
 *
 * Portado del flujo por defecto de tools/cara/pes2021_a_cara.py:
 *   ftex_png.py (DXT1/DXT5/BC7, coloriza_ojos) + fmdl_face.py (FMDL/rig) +
 *   fmdl_cabeza.py (corte de Nico, auto-ajuste al aro, morphs del rig, texturas) +
 *   p6m_a_runtime.py (soldadura de piel, espacio de cara del juego, pack P6M FULL).
 * Sin ojos/oclusion opcionales ni recorte de pelo: mismos valores por defecto del menu. */
#include "pes2021face.h"

#include "p6m.h"
#include "pes2021_fmdl.h"
#include "pes2021_ftex.h"
#include "pes2021_morphs.h"

#include <dirent.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---- constantes de fmdl_face.py / fmdl_cabeza.py / p6m_a_runtime.py ------------------ */
#define F_ESCALA 7032.7f
#define F_CENTRO_X (-349.9f)
#define F_CENTRO_Y (-12315.3f)
#define F_CENTRO_Z (-31.6f)
#define CORTE_Z0 (-10.038f)
#define CORTE_Z1 (3.386f)
#define CORTE_Z2 (19.350f)
#define CORTE_Z3 (27.815f)
#define CORTE_Y0 (664.695f)
#define CORTE_Y1 (671.898f)
#define CORTE_Y2 (673.946f)
#define CORTE_Y3 (673.946f)
#define OX_DEF 1.0f
#define OZ_DEF 5.0f
#define SXZ_DEF 0.94f
#define DOWN_DEF 16.0f
#define PITCH_DEF 0.0f   /* medido contra la cara del juego: con 8 miraba ~8 grados arriba */
#define NUCA_REDONDEO 6.9f
#define NUCA_REDONDEO_H 16.6f
#define CUELLO_SOLAPE 0.3f   /* unidades ARO que el borde de la cabeza baja dentro del cuello */
#define TONO_FRANJA 12.0f    /* altura en la que la textura de la cara llega al color de la costura */
#define CUELLO_MEZCLA 12.0f
/* Nuca: angulo desde atras (rad) entero hasta ANG0 y nulo en ANG1; altura entera hasta Y0, nula en Y1. */
#define NUCA_ANG0 0.79f
#define NUCA_ANG1 1.40f
#define NUCA_Y0 715.0f
#define NUCA_Y1 735.0f
#define BX_DEF (-0.002f)
#define BY_DEF 670.576f
#define BZ_DEF 0.721f
#define BIND_Y_DEF 670.576f

/* Aro del cuello. Puntos 0, 1, 2 y 9 (garganta): los vertices que comparten la cara y el cuerpo del
 * PSP, leidos del dibujo del juego; con los de Nico la cara quedaba 0.7 u mas arriba y se veia un
 * hueco bajo la barbilla. Puntos 4 a 7 (atras): tambien medidos en el dibujo del cuerpo (dos
 * jugadores, z 28.25 y 19.62); con los de Nico (27.815, 19.35) quedaba un escalon en la nuca. */
static const float ARO_NICO[10][3] = {
    { -7.02f, 656.212f, -25.55f }, { 7.02f, 656.212f, -25.55f },
    { 19.552f, 664.695f, -10.038f }, { 25.173f, 671.898f, 3.386f },
    { 19.124f, 673.946f, 19.62f }, { 9.287f, 673.946f, 28.25f },
    { -9.287f, 673.946f, 28.25f }, { -19.124f, 673.946f, 19.62f },
    { -25.173f, 671.898f, 3.386f }, { -19.552f, 664.695f, -10.038f },
};

static void seterr(char *err, size_t n, const char *s) { if (err && n) snprintf(err, n, "%s", s); }

static float y_corte_nico(float z) {
    const float p0 = (CORTE_Y0 - 656.212f) / (CORTE_Z0 + 25.55f);   /* hasta la garganta del aro */
    if (z < CORTE_Z0) return CORTE_Y0 + p0 * (z - CORTE_Z0);
    if (z > CORTE_Z3) return CORTE_Y3;
    if (z < CORTE_Z1) return CORTE_Y0 + (CORTE_Y1 - CORTE_Y0) * (z - CORTE_Z0) / (CORTE_Z1 - CORTE_Z0);
    if (z < CORTE_Z2) return CORTE_Y1 + (CORTE_Y2 - CORTE_Y1) * (z - CORTE_Z1) / (CORTE_Z2 - CORTE_Z1);
    return CORTE_Y2 + (CORTE_Y3 - CORTE_Y2) * (z - CORTE_Z2) / (CORTE_Z3 - CORTE_Z2);
}

/* ---- SHA-256 para los presets de dientes oficiales ----------------------------------- */
typedef struct { uint32_t s[8]; uint64_t bits; uint8_t buf[64]; size_t n; } sha256_ctx;
static const uint32_t SHA_K[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};
static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha256_block(sha256_ctx *c, const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4*i] << 24 | (uint32_t)p[4*i+1] << 16 | (uint32_t)p[4*i+2] << 8 | p[4*i+3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i-15], 7) ^ rotr32(w[i-15], 18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr32(w[i-2], 17) ^ rotr32(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=c->s[0], b=c->s[1], cc=c->s[2], d=c->s[3], e=c->s[4], f=c->s[5], g=c->s[6], h=c->s[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e,6) ^ rotr32(e,11) ^ rotr32(e,25);
        uint32_t ch = (e & f) ^ (~e & g), t1 = h + S1 + ch + SHA_K[i] + w[i];
        uint32_t S0 = rotr32(a,2) ^ rotr32(a,13) ^ rotr32(a,22);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc), t2 = S0 + maj;
        h=g; g=f; f=e; e=d+t1; d=cc; cc=b; b=a; a=t1+t2;
    }
    c->s[0]+=a; c->s[1]+=b; c->s[2]+=cc; c->s[3]+=d; c->s[4]+=e; c->s[5]+=f; c->s[6]+=g; c->s[7]+=h;
}
static int sha256_file(const char *path, char hex[65]) {
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    sha256_ctx c; c.s[0]=0x6a09e667u; c.s[1]=0xbb67ae85u; c.s[2]=0x3c6ef372u; c.s[3]=0xa54ff53au;
    c.s[4]=0x510e527fu; c.s[5]=0x9b05688cu; c.s[6]=0x1f83d9abu; c.s[7]=0x5be0cd19u; c.n=0; c.bits=0;
    uint8_t buf[65536]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        c.bits += (uint64_t)n * 8;
        size_t i = 0;
        if (c.n) {
            while (i < n && c.n < 64) c.buf[c.n++] = buf[i++];
            if (c.n == 64) { sha256_block(&c, c.buf); c.n = 0; }
        }
        while (i + 64 <= n) { sha256_block(&c, buf + i); i += 64; }
        while (i < n) c.buf[c.n++] = buf[i++];
    }
    fclose(f);
    uint64_t bits = c.bits;
    c.buf[c.n++] = 0x80;
    if (c.n > 56) { while (c.n < 64) c.buf[c.n++] = 0; sha256_block(&c, c.buf); c.n = 0; }
    while (c.n < 56) c.buf[c.n++] = 0;
    for (int i = 7; i >= 0; i--) c.buf[c.n++] = (uint8_t)(bits >> (i * 8));
    sha256_block(&c, c.buf);
    for (int i = 0; i < 8; i++) snprintf(hex + 8*i, 9, "%08x", c.s[i]);
    hex[64] = 0;
    return 1;
}

/* ---- operaciones vectoriales --------------------------------------------------------- */
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline float dot3(const float a[3], const float b[3]) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }
static inline void sub3(const float a[3], const float b[3], float o[3]) { o[0]=a[0]-b[0]; o[1]=a[1]-b[1]; o[2]=a[2]-b[2]; }
static inline void cross3(const float a[3], const float b[3], float o[3]) {
    o[0]=a[1]*b[2]-a[2]*b[1]; o[1]=a[2]*b[0]-a[0]*b[2]; o[2]=a[0]*b[1]-a[1]*b[0];
}
static inline float norm3(const float a[3]) { return sqrtf(dot3(a, a)); }

static void transforma(const p21_v3 *in, int n, p21_v3 *out) {
    for (int i = 0; i < n; i++) {
        out[i].x = in[i].z * F_ESCALA + F_CENTRO_X;
        out[i].y = in[i].y * F_ESCALA + F_CENTRO_Y;
        out[i].z = in[i].x * F_ESCALA + F_CENTRO_Z;
    }
}

/* ---- piezas -------------------------------------------------------------------------- */
typedef struct {
    char name[32], tipo[12];
    int nv, nt, nb;       /* nb = columnas de W (huesos de la cara) */
    p21_v3 *P, *N;        /* P en espacio de cara (tras F.transforma); N en espacio cuerpo */
    p21_v2 *U;
    uint32_t *I;
    float *W;             /* nv*nb o NULL */
    int has_n;            /* N valido */
    float *md;            /* nv*15*3 deltas en espacio cuerpo (solo se calcula al empaquetar) */
} Piece;

typedef struct { Piece *v; int n, cap; } Pieces;

static void piece_free(Piece *p) {
    free(p->P); free(p->N); free(p->U); free(p->I); free(p->W); free(p->md);
    memset(p, 0, sizeof *p);
}
static void pieces_free(Pieces *L) {
    for (int i = 0; i < L->n; i++) piece_free(&L->v[i]);
    free(L->v); L->v = NULL; L->n = L->cap = 0;
}
static Piece *pieces_add(Pieces *L, const char *name, const char *tipo, int nv, int nt, int nb) {
    if (L->n == L->cap) {
        int nc = L->cap ? L->cap * 2 : 16;
        Piece *q = (Piece *)realloc(L->v, (size_t)nc * sizeof *q);
        if (!q) return NULL;
        L->v = q; L->cap = nc;
    }
    Piece *p = &L->v[L->n++];
    memset(p, 0, sizeof *p);
    snprintf(p->name, sizeof p->name, "%s", name);
    snprintf(p->tipo, sizeof p->tipo, "%s", tipo);
    p->nv = nv; p->nt = nt; p->nb = nb;
    p->P = (p21_v3 *)calloc((size_t)(nv ? nv : 1), sizeof *p->P);
    p->U = (p21_v2 *)calloc((size_t)(nv ? nv : 1), sizeof *p->U);
    p->I = (uint32_t *)calloc((size_t)(nt ? nt : 1) * 3, sizeof *p->I);
    if (!p->P || !p->U || !p->I) return NULL;
    return p;
}

/* compacta: quita vertices sin usar conservando el orden ascendente de indices usados. */
static int piece_compacta(Piece *p) {
    uint8_t *used = (uint8_t *)calloc((size_t)(p->nv ? p->nv : 1), 1);
    if (!used) return -1;
    for (int i = 0; i < p->nt * 3; i++) if (p->I[i] < (uint32_t)p->nv) used[p->I[i]] = 1;
    int *remap = (int *)malloc((size_t)(p->nv ? p->nv : 1) * sizeof(int));
    if (!remap) { free(used); return -1; }
    int nn = 0;
    for (int i = 0; i < p->nv; i++) remap[i] = used[i] ? nn++ : -1;
    p21_v3 *P = (p21_v3 *)malloc((size_t)(nn ? nn : 1) * sizeof *P);
    p21_v2 *U = (p21_v2 *)malloc((size_t)(nn ? nn : 1) * sizeof *U);
    p21_v3 *N = p->N ? (p21_v3 *)malloc((size_t)(nn ? nn : 1) * sizeof *N) : NULL;
    float *W = p->W ? (float *)malloc((size_t)(nn ? nn : 1) * (size_t)(p->nb ? p->nb : 1) * sizeof(float)) : NULL;
    if (!P || !U || (p->N && !N) || (p->W && !W)) { free(used); free(remap); free(P); free(U); free(N); free(W); return -1; }
    int k = 0;
    for (int i = 0; i < p->nv; i++) if (remap[i] >= 0) {
        P[k] = p->P[i]; U[k] = p->U[i];
        if (N) N[k] = p->N[i];
        if (W && p->nb) memcpy(W + (size_t)k * p->nb, p->W + (size_t)i * p->nb, (size_t)p->nb * sizeof(float));
        k++;
    }
    for (int i = 0; i < p->nt * 3; i++) {
        if (p->I[i] >= (uint32_t)p->nv) p->I[i] = 0;
        p->I[i] = (uint32_t)remap[p->I[i]];
    }
    free(p->P); free(p->U); free(p->N); free(p->W);
    p->P = P; p->U = U;
    if (p->has_n) p->N = N; else { free(N); p->N = NULL; }
    p->W = W; p->nv = nn;
    free(used); free(remap);
    return 0;
}

static void normales_geometricas(const p21_v3 *P, int nv, const uint32_t *I, int nt, p21_v3 *N) {
    memset(N, 0, (size_t)nv * sizeof *N);
    for (int t = 0; t < nt; t++) {
        const uint32_t a = I[3*t], b = I[3*t+1], c = I[3*t+2];
        const float e1[3] = { P[b].x-P[a].x, P[b].y-P[a].y, P[b].z-P[a].z };
        const float e2[3] = { P[c].x-P[a].x, P[c].y-P[a].y, P[c].z-P[a].z };
        const float fn[3] = { e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0] };
        N[a].x += fn[0]; N[a].y += fn[1]; N[a].z += fn[2];
        N[b].x += fn[0]; N[b].y += fn[1]; N[b].z += fn[2];
        N[c].x += fn[0]; N[c].y += fn[1]; N[c].z += fn[2];
    }
    for (int i = 0; i < nv; i++) {
        float l = sqrtf(N[i].x*N[i].x + N[i].y*N[i].y + N[i].z*N[i].z);
        if (l < 1e-12f) l = 1.0f;
        N[i].x /= l; N[i].y /= l; N[i].z /= l;
    }
}

static void normales_autoras_a_cuerpo(const p21_v3 *Nraw, int nv, float sxz, float sy, float cp, float sp, float pitch, p21_v3 *out) {
    for (int i = 0; i < nv; i++) {
        /* mismos ejes que los vertices: transforma() y a_cuerpo() intercambian X/Z dos veces */
        const float nx = Nraw[i].x, ny = Nraw[i].y, nz = Nraw[i].z;
        float bx = nx / (sxz / 16.0f), by = ny / sy, bz = nz / (-sxz / 16.0f);
        float l = sqrtf(bx*bx + by*by + bz*bz);
        if (!(l > 0.0f) || !isfinite(l)) { out[i] = (p21_v3){0,0,0}; continue; }
        bx /= l; by /= l; bz /= l;
        if (fabsf(pitch) > 1e-9f) {
            const float y2 = by * cp - bz * sp, z2 = by * sp + bz * cp;
            by = y2; bz = z2;
            l = sqrtf(bx*bx + by*by + bz*bz); if (l > 0) { bx/=l; by/=l; bz/=l; }
        }
        out[i] = (p21_v3){bx, by, bz};
    }
}

/* recorta por y>=yc o por la curva de corte; interpola P,U,W,N y compacta. */
static int piece_recorta(Piece *p, int curva, float yc) {
    const int maxv = p->nv + p->nt * 3 + 4;
    const int maxi = p->nt * 6 + 4;
    p21_v3 *V = (p21_v3 *)malloc((size_t)maxv * sizeof *V);
    p21_v2 *VU = (p21_v2 *)malloc((size_t)maxv * sizeof *VU);
    p21_v3 *VN = p->has_n ? (p21_v3 *)malloc((size_t)maxv * sizeof *VN) : NULL;
    float *VW = p->W ? (float *)malloc((size_t)maxv * (size_t)p->nb * sizeof(float)) : NULL;
    uint32_t *NI = (uint32_t *)malloc((size_t)maxi * 3 * sizeof(uint32_t));
    if (!V || !VU || (p->has_n && !VN) || (p->W && !VW) || !NI) {
        free(V); free(VU); free(VN); free(VW); free(NI); return -1;
    }
    memcpy(V, p->P, (size_t)p->nv * sizeof *V);
    memcpy(VU, p->U, (size_t)p->nv * sizeof *VU);
    if (VN) memcpy(VN, p->N, (size_t)p->nv * sizeof *VN);
    if (VW) memcpy(VW, p->W, (size_t)p->nv * (size_t)p->nb * sizeof(float));
    int nv = p->nv, nt = 0;
    float *s = (float *)malloc((size_t)maxv * sizeof(float));
    if (!s) { free(V); free(VU); free(VN); free(VW); free(NI); return -1; }
    for (int i = 0; i < p->nv; i++) s[i] = curva ? (V[i].y - y_corte_nico(V[i].z)) : (V[i].y - yc);
    for (int t = 0; t < p->nt; t++) {
        const uint32_t tri[3] = { p->I[3*t], p->I[3*t+1], p->I[3*t+2] };
        int dentro[3];
        for (int k = 0; k < 3; k++) dentro[k] = s[tri[k]] >= 0.0f;
        const int n = dentro[0] + dentro[1] + dentro[2];
        if (n == 0) continue;
        if (n == 3) {
            NI[3*nt] = tri[0]; NI[3*nt+1] = tri[1]; NI[3*nt+2] = tri[2]; nt++;
            continue;
        }
        uint32_t poly[6]; int np = 0;
        for (int k = 0; k < 3; k++) {
            const int i = (int)tri[k], j = (int)tri[(k + 1) % 3];
            if (dentro[k]) poly[np++] = (uint32_t)i;
            if (dentro[k] != dentro[(k + 1) % 3]) {
                const float al = s[i] / (s[i] - s[j]);
                if (nv >= maxv) break;
                V[nv].x = V[i].x + (V[j].x - V[i].x) * al;
                V[nv].y = V[i].y + (V[j].y - V[i].y) * al;
                V[nv].z = V[i].z + (V[j].z - V[i].z) * al;
                VU[nv].u = VU[i].u + (VU[j].u - VU[i].u) * al;
                VU[nv].v = VU[i].v + (VU[j].v - VU[i].v) * al;
                if (VN) {
                    VN[nv].x = VN[i].x + (VN[j].x - VN[i].x) * al;
                    VN[nv].y = VN[i].y + (VN[j].y - VN[i].y) * al;
                    VN[nv].z = VN[i].z + (VN[j].z - VN[i].z) * al;
                }
                if (VW) for (int b = 0; b < p->nb; b++)
                    VW[(size_t)nv * p->nb + b] = VW[(size_t)i * p->nb + b] * (1.0f - al) + VW[(size_t)j * p->nb + b] * al;
                s[nv] = 0.0f;
                poly[np++] = (uint32_t)nv;
                nv++;
            }
        }
        for (int k = 1; k + 1 < np; k++) {
            const uint32_t a = poly[0], bb = poly[k], cc = poly[k + 1];
            if (a == bb || bb == cc || a == cc) continue;
            if (nt >= maxi) break;
            NI[3*nt] = a; NI[3*nt+1] = bb; NI[3*nt+2] = cc; nt++;
        }
    }
    free(s);
    free(p->P); free(p->U); free(p->N); free(p->W); free(p->I);
    p->P = V; p->U = VU; p->N = VN; p->W = VW; p->I = NI; p->nv = nv; p->nt = nt;
    if (p->has_n && !VN) p->has_n = 0;
    int rc = piece_compacta(p);
    return rc;
}

/* ---- aro del cuello y auto-ajuste (fmdl_cabeza.py) ----------------------------------- */
typedef struct { float r, y; int ok; } haz_res;

static haz_res haz_aro(float theta) {
    float cx2 = 0.0f, zmin = 1e9f, zmax = -1e9f;
    for (int i = 0; i < 10; i++) { cx2 += ARO_NICO[i][0]; if (ARO_NICO[i][2] < zmin) zmin = ARO_NICO[i][2]; if (ARO_NICO[i][2] > zmax) zmax = ARO_NICO[i][2]; }
    cx2 /= 10.0f; const float cz2 = 0.5f * (zmin + zmax);
    const float dx = sinf(theta), dz = cosf(theta);
    float best_t = 0, best_y = 0; int found = 0;
    for (int k = 0; k < 10; k++) {
        const float *p1 = ARO_NICO[k], *p2 = ARO_NICO[(k + 1) % 10];
        const float a0 = p1[0] - cx2, a1 = p1[2] - cz2;
        const float ex0 = p2[0] - p1[0], ex1 = p2[2] - p1[2];
        const float den = dx * ex1 - dz * ex0;
        if (fabsf(den) < 1e-12f) continue;
        const float tt = (a0 * ex1 - a1 * ex0) / den;
        const float ss = (a0 * dz - a1 * dx) / den;
        if (tt > 0.0f && ss >= -1e-6f && ss <= 1.0f + 1e-6f) {
            const float yy = p1[1] + ss * (p2[1] - p1[1]);
            if (!found || tt < best_t) { best_t = tt; best_y = yy; found = 1; }
        }
    }
    return (haz_res){ found ? best_t : 0.0f, best_y, found };
}

typedef struct { int nb; float cx, cz; float *rt, *yt; } aro_lut;

static aro_lut *tabla_aro_build(int nb) {
    aro_lut *t = (aro_lut *)calloc(1, sizeof *t);
    if (!t) return NULL;
    t->nb = nb;
    t->rt = (float *)malloc((size_t)nb * sizeof(float));
    t->yt = (float *)malloc((size_t)nb * sizeof(float));
    if (!t->rt || !t->yt) { free(t->rt); free(t->yt); free(t); return NULL; }
    float cx = 0.0f, zmin = 1e9f, zmax = -1e9f;
    for (int i = 0; i < 10; i++) { cx += ARO_NICO[i][0]; if (ARO_NICO[i][2] < zmin) zmin = ARO_NICO[i][2]; if (ARO_NICO[i][2] > zmax) zmax = ARO_NICO[i][2]; }
    cx /= 10.0f; t->cx = cx; t->cz = 0.5f * (zmin + zmax);
    for (int i = 0; i < nb; i++) {
        const float th = -((float)M_PI) + (i + 0.5f) * 2.0f * (float)M_PI / nb;
        const float dx = sinf(th), dz = cosf(th);
        float bt = 0, by = 0; int found = 0;
        for (int k = 0; k < 10; k++) {
            const float *p1 = ARO_NICO[k], *p2 = ARO_NICO[(k + 1) % 10];
            const float a0 = p1[0] - t->cx, a1 = p1[2] - t->cz;
            const float ex0 = p2[0] - p1[0], ex1 = p2[2] - p1[2];
            const float den = dx * ex1 - dz * ex0;
            if (fabsf(den) < 1e-12f) continue;
            const float tt = (a0 * ex1 - a1 * ex0) / den;
            const float ss = (a0 * dz - a1 * dx) / den;
            if (tt > 0.0f && ss >= -1e-6f && ss <= 1.0f + 1e-6f) {
                const float yy = p1[1] + ss * (p2[1] - p1[1]);
                if (!found || tt < bt) { bt = tt; by = yy; found = 1; }
            }
        }
        t->rt[i] = found ? bt : NAN;
        t->yt[i] = found ? by : NAN;
    }
    return t;
}
static void tabla_aro_free(aro_lut *t) { if (t) { free(t->rt); free(t->yt); free(t); } }

typedef struct { float rms, max; int n; } cont_err;

static cont_err error_contorno(const float *Q0, const uint32_t *I, int nv, int nt,
                               float pitch, float down, float sxz, float ox, float oz,
                               float bx, float by, float bz, const aro_lut *lut) {
    const float cp = cosf(pitch * (float)M_PI / 180.0f), sp = sinf(pitch * (float)M_PI / 180.0f);
    float *Q = (float *)malloc((size_t)nv * 3 * sizeof(float));
    if (!Q) return (cont_err){999.0f, 999.0f, 0};
    for (int i = 0; i < nv; i++) {
        float x = Q0[3*i] * sxz + ox, y = Q0[3*i+1] - down, z = Q0[3*i+2] * sxz + oz;
        if (fabsf(pitch) > 1e-9f) {
            const float ry = y - by, rz = z - bz;
            y = ry * cp - rz * sp + by;
            z = ry * sp + rz * cp + bz;
        }
        Q[3*i] = x; Q[3*i+1] = y; Q[3*i+2] = z;
    }
    (void)bx;
    double sum = 0.0; float mx = 0.0f; int cnt = 0;
    for (int t = 0; t < nt; t++) {
        const uint32_t a = I[3*t], b = I[3*t+1], c = I[3*t+2];
        const float *T[3] = { Q + 3*a, Q + 3*b, Q + 3*c };
        float f[3];
        for (int k = 0; k < 3; k++) f[k] = T[k][1] - y_corte_nico(T[k][2]);
        for (int k = 0; k < 3; k++) {
            const int k2 = (k + 1) % 3;
            if (f[k] * f[k2] >= 0.0f) continue;
            const float tt = f[k] / (f[k] - f[k2]);
            const float px = T[k][0] * (1 - tt) + T[k2][0] * tt;
            const float py = T[k][1] * (1 - tt) + T[k2][1] * tt;
            const float pz = T[k][2] * (1 - tt) + T[k2][2] * tt;
            const float th = atan2f(px - lut->cx, pz - lut->cz);
            const float r = hypotf(px - lut->cx, pz - lut->cz);
            const float nb = (float)lut->nb;
            float u = ((th + (float)M_PI) / (2.0f * (float)M_PI) * nb - 0.5f);
            u = fmodf(u, nb); if (u < 0) u += nb;
            const int i0 = (int)floorf(u) % lut->nb, i1 = (i0 + 1) % lut->nb;
            const float fr = u - floorf(u);
            const float rt = lut->rt[i0] * (1 - fr) + lut->rt[i1] * fr;
            const float yt = lut->yt[i0] * (1 - fr) + lut->yt[i1] * fr;
            const float d = hypotf(rt - r, yt - py);
            if (!isfinite(d)) continue;
            sum += (double)d * d;
            if (d > mx) mx = d;
            cnt++;
        }
    }
    free(Q);
    if (!cnt) return (cont_err){999.0f, 999.0f, 0};
    return (cont_err){ (float)sqrt(sum / cnt), mx, cnt };
}

static uint32_t lcg_next(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return *s; }
static float lcg_u(uint32_t *s) { return (lcg_next(s) >> 8) * (1.0f / 16777216.0f); }
static float lcg_n(uint32_t *s) {
    float u1 = lcg_u(s); if (u1 < 1e-7f) u1 = 1e-7f;
    float u2 = lcg_u(s);
    return sqrtf(-2.0f * logf(u1)) * cosf(2.0f * (float)M_PI * u2);
}

static void auto_ajuste_cuello(Pieces *L, float chin, float sy, float bx, float by, float bz, float pitch,
                               float *down_io, float *sxz_io, float *ox_io, float *oz_io,
                               float *rms0, float *max0, float *rms1, float *max1) {
    int totalv = 0, totalt = 0;
    for (int i = 0; i < L->n; i++) if (!strcmp(L->v[i].tipo, "piel")) {
        totalv += L->v[i].nv; totalt += L->v[i].nt;
    }
    float *Q0 = (float *)malloc((size_t)(totalv ? totalv : 1) * 3 * sizeof(float));
    uint32_t *I = (uint32_t *)malloc((size_t)(totalt ? totalt : 1) * 3 * sizeof(uint32_t));
    if (!Q0 || !I) { free(Q0); free(I); return; }
    int vo = 0, io = 0;
    for (int i = 0; i < L->n; i++) {
        Piece *p = &L->v[i];
        if (strcmp(p->tipo, "piel")) continue;
        for (int k = 0; k < p->nv; k++) {
            Q0[3*(vo+k)] = p->P[k].z / 16.0f;
            Q0[3*(vo+k)+1] = p->P[k].y * sy - chin * sy + by - 222.0f / 16.0f;
            Q0[3*(vo+k)+2] = -p->P[k].x / 16.0f;
        }
        for (int k = 0; k < p->nt * 3; k++) I[io + k] = p->I[k] + (uint32_t)vo;
        vo += p->nv; io += p->nt * 3;
    }
    aro_lut *lut = tabla_aro_build(720);
    float down0 = *down_io, sxz0 = *sxz_io, ox0 = *ox_io, oz0 = *oz_io;
    const float lo[4] = { down0 - 12.0f, fmaxf(0.90f, sxz0 - 0.04f),
                          fmaxf(0.6f, ox0 - 0.4f), oz0 - 12.0f };
    const float hi[4] = { down0 + 12.0f, fminf(0.98f, sxz0 + 0.04f),
                          fminf(1.4f, ox0 + 0.4f), oz0 + 12.0f };
    cont_err e0 = error_contorno(Q0, I, totalv, totalt, pitch, down0, sxz0, ox0, oz0, bx, by, bz, lut);
    float best[4] = { down0, sxz0, ox0, oz0 };
    cont_err be = e0;
    uint32_t rng = 20261219u;
    for (int i = 0; i < 1200; i++) {
        float q[4];
        if (i < 350) {
            for (int k = 0; k < 4; k++) q[k] = lo[k] + lcg_u(&rng) * (hi[k] - lo[k]);
        } else {
            const float sc = i < 800 ? 0.45f : 0.18f;
            for (int k = 0; k < 4; k++) {
                const float sd = sc * (hi[k] - lo[k]) * 0.5f;
                q[k] = clampf(best[k] + lcg_n(&rng) * sd, lo[k], hi[k]);
            }
        }
        cont_err e = error_contorno(Q0, I, totalv, totalt, pitch, q[0], q[1], q[2], q[3], bx, by, bz, lut);
        if (e.max + 0.5f * e.rms < be.max + 0.5f * be.rms - 1e-9f) {
            for (int k = 0; k < 4; k++) best[k] = q[k];
            be = e;
        }
    }
    /* refinado determinista por coordenadas alrededor del mejor punto */
    {
        float step[4];
        for (int k = 0; k < 4; k++) step[k] = (hi[k] - lo[k]) * 0.10f;
        for (int round = 0; round < 8; round++) {
            for (int pass = 0; pass < 4; pass++) {
                int improved = 1;
                while (improved) {
                    improved = 0;
                    for (int k = 0; k < 4; k++) {
                        for (int dir = -1; dir <= 1; dir += 2) {
                            float q[4]; for (int j = 0; j < 4; j++) q[j] = best[j];
                            q[k] = clampf(best[k] + dir * step[k], lo[k], hi[k]);
                            if (q[k] == best[k]) continue;
                            cont_err e = error_contorno(Q0, I, totalv, totalt, pitch, q[0], q[1], q[2], q[3], bx, by, bz, lut);
                            if (e.max + 0.5f * e.rms < be.max + 0.5f * be.rms - 1e-9f) {
                                for (int j = 0; j < 4; j++) best[j] = q[j];
                                be = e; improved = 1;
                            }
                        }
                    }
                }
            }
            for (int k = 0; k < 4; k++) step[k] *= 0.5f;
        }
    }
    *down_io = best[0]; *sxz_io = best[1]; *ox_io = best[2]; *oz_io = best[3];
    if (rms0) *rms0 = e0.rms; if (max0) *max0 = e0.max;
    if (rms1) *rms1 = be.rms; if (max1) *max1 = be.max;
    fprintf(stderr, "[pes2021] auto-ajuste cuello: down %.2f sxz %.3f ox %.3f oz %.3f  error_aro rms %.2f->%.2f u (max %.2f->%.2f u)\n",
            best[0], best[1], best[2], best[3], e0.rms, be.rms, e0.max, be.max);
    tabla_aro_free(lut); free(Q0); free(I);
}

/* ---- contorno de aristas y alineacion al aro ----------------------------------------- */
typedef struct { uint32_t a, b; int count; } EdgeCnt;
static int cmp_edge(const void *x, const void *y) {
    const EdgeCnt *a = (const EdgeCnt *)x, *b = (const EdgeCnt *)y;
    if (a->a != b->a) return a->a < b->a ? -1 : 1;
    return a->b < b->b ? -1 : a->b > b->b;
}
/* aristas con count==1; devuelve malloc array y n. */
static EdgeCnt *boundary_edges(const Piece *p, int *nout) {
    const int ne = p->nt * 3;
    EdgeCnt *e = (EdgeCnt *)malloc((size_t)(ne ? ne : 1) * sizeof *e);
    if (!e) { *nout = 0; return NULL; }
    for (int t = 0; t < p->nt; t++) {
        for (int k = 0; k < 3; k++) {
            uint32_t a = p->I[3*t+k], b = p->I[3*t+(k+1)%3];
            if (a > b) { uint32_t z = a; a = b; b = z; }
            e[3*t+k].a = a; e[3*t+k].b = b; e[3*t+k].count = 1;
        }
    }
    qsort(e, (size_t)ne, sizeof *e, cmp_edge);
    int n = 0;
    for (int i = 0; i < ne;) {
        int j = i + 1;
        while (j < ne && e[j].a == e[i].a && e[j].b == e[i].b) j++;
        if (j - i == 1) e[n++] = e[i];
        i = j;
    }
    *nout = n;
    return e;
}

/* aro_seg: segment intersection con haz; devuelve 1 si hay. Usado por alinea. */
static int haz_seg(float theta, const float p1[3], const float p2[3], float cx, float cz, float *tt_out, float *yy_out) {
    const float dx = sinf(theta), dz = cosf(theta);
    const float a0 = p1[0] - cx, a1 = p1[2] - cz;
    const float ex0 = p2[0] - p1[0], ex1 = p2[2] - p1[2];
    const float den = dx * ex1 - dz * ex0;
    if (fabsf(den) < 1e-12f) return 0;
    const float tt = (a0 * ex1 - a1 * ex0) / den;
    const float ss = (a0 * dz - a1 * dx) / den;
    if (tt > 0.0f && ss >= -1e-6f && ss <= 1.0f + 1e-6f) {
        *tt_out = tt;
        *yy_out = p1[1] + ss * (p2[1] - p1[1]);
        return 1;
    }
    return 0;
}

static void line_interp(const float *x, const float *y, int n, float q, float *out) {
    if (q <= x[0]) { *out = y[0]; return; }
    if (q >= x[n-1]) { *out = y[n-1]; return; }
    int i = 0; while (i + 1 < n && x[i+1] < q) i++;
    float t = (q - x[i]) / (x[i+1] - x[i]);
    *out = y[i] + (y[i+1] - y[i]) * t;
}

/* Pieza de nuca del PSP (los 56 triangulos que el juego oculta al poner una cabeza propia), en
 * coordenadas de la cabeza: es la forma del cuello por encima de la costura. */
static const float NUCA_PSP[56][3][3] = {
    {{-19.124f,673.946f,19.62f},{-20.529f,688.286f,23.038f},{-9.287f,673.946f,28.25f}},
    {{-20.529f,688.286f,23.038f},{-9.287f,673.946f,28.25f},{-10.326f,686.634f,31.383f}},
    {{-9.287f,673.946f,28.25f},{-10.326f,686.634f,31.383f},{9.287f,673.946f,28.25f}},
    {{-10.326f,686.634f,31.383f},{9.287f,673.946f,28.25f},{10.326f,686.634f,31.383f}},
    {{9.287f,673.946f,28.25f},{10.326f,686.634f,31.383f},{9.287f,673.946f,28.25f}},
    {{10.326f,686.634f,31.383f},{9.287f,673.946f,28.25f},{20.529f,688.286f,23.039f}},
    {{9.287f,673.946f,28.25f},{20.529f,688.286f,23.039f},{19.124f,673.946f,19.62f}},
    {{20.529f,688.286f,23.039f},{19.124f,673.946f,19.62f},{25.112f,690.004f,9.131f}},
    {{19.124f,673.946f,19.62f},{25.112f,690.004f,9.131f},{25.173f,671.898f,3.386f}},
    {{25.112f,690.004f,9.131f},{25.173f,671.898f,3.386f},{26.700f,690.665f,-3.991f}},
    {{25.173f,671.898f,3.386f},{26.700f,690.665f,-3.991f},{19.552f,664.695f,-10.038f}},
    {{31.588f,709.432f,-7.075f},{31.588f,709.432f,-7.075f},{33.604f,719.608f,-4.777f}},
    {{31.588f,709.432f,-7.075f},{33.604f,719.608f,-4.777f},{31.588f,706.921f,1.391f}},
    {{33.604f,719.608f,-4.777f},{31.588f,706.921f,1.391f},{34.765f,712.670f,13.001f}},
    {{31.588f,706.921f,1.391f},{34.765f,712.670f,13.001f},{31.588f,706.921f,1.391f}},
    {{34.765f,712.670f,13.001f},{31.588f,706.921f,1.391f},{25.112f,690.004f,9.131f}},
    {{31.588f,706.921f,1.391f},{25.112f,690.004f,9.131f},{26.700f,690.665f,-3.991f}},
    {{32.016f,735.666f,-5.865f},{33.604f,719.608f,-4.777f},{32.810f,733.155f,12.215f}},
    {{33.604f,719.608f,-4.777f},{32.810f,733.155f,12.215f},{34.765f,712.670f,13.001f}},
    {{32.810f,733.155f,12.215f},{34.765f,712.670f,13.001f},{26.578f,706.260f,27.695f}},
    {{34.765f,712.670f,13.001f},{26.578f,706.260f,27.695f},{25.112f,690.004f,9.131f}},
    {{26.578f,706.260f,27.695f},{25.112f,690.004f,9.131f},{26.578f,706.260f,27.695f}},
    {{25.112f,690.004f,9.131f},{26.578f,706.260f,27.695f},{20.529f,688.286f,23.039f}},
    {{26.578f,706.260f,27.695f},{20.529f,688.286f,23.039f},{13.747f,701.304f,36.704f}},
    {{20.529f,688.286f,23.039f},{13.747f,701.304f,36.704f},{10.326f,686.634f,31.383f}},
    {{13.747f,701.304f,36.704f},{10.326f,686.634f,31.383f},{-13.747f,701.304f,36.704f}},
    {{10.326f,686.634f,31.383f},{-13.747f,701.304f,36.704f},{-10.326f,686.634f,31.383f}},
    {{-13.747f,701.304f,36.704f},{-10.326f,686.634f,31.383f},{-13.747f,701.304f,36.704f}},
    {{-10.326f,686.634f,31.383f},{-13.747f,701.304f,36.704f},{-20.529f,688.286f,23.038f}},
    {{-13.747f,701.304f,36.704f},{-20.529f,688.286f,23.038f},{-13.747f,701.304f,36.704f}},
    {{-20.529f,688.286f,23.038f},{-13.747f,701.304f,36.704f},{-26.578f,706.260f,27.694f}},
    {{-13.747f,701.304f,36.704f},{-26.578f,706.260f,27.694f},{-13.747f,721.458f,39.304f}},
    {{-26.578f,706.260f,27.694f},{-13.747f,721.458f,39.304f},{-25.784f,733.155f,27.695f}},
    {{-13.747f,701.304f,36.704f},{-13.747f,721.458f,39.304f},{13.747f,701.304f,36.704f}},
    {{-13.747f,721.458f,39.304f},{13.747f,701.304f,36.704f},{13.747f,721.458f,39.304f}},
    {{13.747f,701.304f,36.704f},{13.747f,721.458f,39.304f},{26.578f,706.260f,27.695f}},
    {{13.747f,721.458f,39.304f},{26.578f,706.260f,27.695f},{25.784f,733.155f,27.694f}},
    {{26.578f,706.260f,27.695f},{25.784f,733.155f,27.694f},{32.810f,733.155f,12.215f}},
    {{-31.588f,709.432f,-7.075f},{-33.604f,719.608f,-4.777f},{-31.588f,706.921f,1.391f}},
    {{-33.604f,719.608f,-4.777f},{-31.588f,706.921f,1.391f},{-34.765f,712.670f,13.001f}},
    {{-31.588f,706.921f,1.391f},{-34.765f,712.670f,13.001f},{-31.588f,706.921f,1.391f}},
    {{-34.765f,712.670f,13.001f},{-31.588f,706.921f,1.391f},{-25.112f,690.004f,9.131f}},
    {{-31.588f,706.921f,1.391f},{-25.112f,690.004f,9.131f},{-26.700f,690.665f,-3.991f}},
    {{-25.112f,690.004f,9.131f},{-26.700f,690.665f,-3.991f},{-25.173f,671.898f,3.386f}},
    {{-26.700f,690.665f,-3.991f},{-25.173f,671.898f,3.386f},{-19.552f,664.695f,-10.038f}},
    {{-32.016f,735.666f,-5.865f},{-32.016f,735.666f,-5.865f},{-33.604f,719.608f,-4.777f}},
    {{-32.016f,735.666f,-5.865f},{-33.604f,719.608f,-4.777f},{-32.810f,733.155f,12.215f}},
    {{-33.604f,719.608f,-4.777f},{-32.810f,733.155f,12.215f},{-34.765f,712.670f,13.001f}},
    {{-32.810f,733.155f,12.215f},{-34.765f,712.670f,13.001f},{-32.810f,733.155f,12.215f}},
    {{-34.765f,712.670f,13.001f},{-32.810f,733.155f,12.215f},{-26.578f,706.260f,27.694f}},
    {{-32.810f,733.155f,12.215f},{-26.578f,706.260f,27.694f},{-25.784f,733.155f,27.695f}},
    {{-34.765f,712.670f,13.001f},{-26.578f,706.260f,27.694f},{-25.112f,690.004f,9.131f}},
    {{-26.578f,706.260f,27.694f},{-25.112f,690.004f,9.131f},{-20.529f,688.286f,23.038f}},
    {{-25.112f,690.004f,9.131f},{-20.529f,688.286f,23.038f},{-25.112f,690.004f,9.131f}},
    {{-20.529f,688.286f,23.038f},{-25.112f,690.004f,9.131f},{-19.124f,673.946f,19.62f}},
    {{-25.112f,690.004f,9.131f},{-19.124f,673.946f,19.62f},{-25.173f,671.898f,3.386f}},
};

/* Radio de la nuca del juego a la altura y en el angulo th (el impacto mas interior: no la oreja). */
static int radio_nuca(float th, float y, float cx, float cz, float *r) {
    const float d[3] = { sinf(th), 0.0f, cosf(th) }, o[3] = { cx, y, cz };
    int hay = 0;
    for (int i = 0; i < (int)(sizeof NUCA_PSP / sizeof *NUCA_PSP); i++) {
        float e1[3], e2[3], h[3], s[3], q[3];
        sub3(NUCA_PSP[i][1], NUCA_PSP[i][0], e1); sub3(NUCA_PSP[i][2], NUCA_PSP[i][0], e2);
        cross3(d, e2, h);
        const float a = dot3(e1, h);
        if (fabsf(a) < 1e-6f) continue;
        sub3(o, NUCA_PSP[i][0], s);
        const float u = dot3(s, h) / a;
        if (u < -1e-4f || u > 1.0001f) continue;
        cross3(s, e1, q);
        const float v = dot3(d, q) / a;
        if (v < -1e-4f || u + v > 1.0001f) continue;
        const float t = dot3(e2, q) / a;
        if (t > 0.0f && (!hay || t < *r)) { *r = t; hay = 1; }
    }
    return hay;
}

static void alinea_cuello_al_aro(Pieces *L, unsigned char **movidos) {
    float cx = 0.0f, zmin = 1e9f, zmax = -1e9f;
    for (int i = 0; i < 10; i++) { cx += ARO_NICO[i][0]; if (ARO_NICO[i][2] < zmin) zmin = ARO_NICO[i][2]; if (ARO_NICO[i][2] > zmax) zmax = ARO_NICO[i][2]; }
    cx /= 10.0f; const float cz = 0.5f * (zmin + zmax);
    /* segmentos del borde de corte: aristas count==1 con ambos extremos |f|<0.45 */
    typedef struct { float p[3], q[3]; } Seg;
    Seg *corte = NULL; int nseg = 0, capseg = 0;
    for (int i = 0; i < L->n; i++) {
        Piece *p = &L->v[i];
        if (strcmp(p->tipo, "piel")) continue;
        int nb = 0; EdgeCnt *bd = boundary_edges(p, &nb);
        for (int e = 0; e < nb; e++) {
            const uint32_t a = bd[e].a, b = bd[e].b;
            float fa = p->P[a].y - y_corte_nico(p->P[a].z), fb = p->P[b].y - y_corte_nico(p->P[b].z);
            if (fabsf(fa) < 0.45f && fabsf(fb) < 0.45f) {
                if (nseg == capseg) { capseg = capseg ? capseg * 2 : 64; corte = (Seg *)realloc(corte, (size_t)capseg * sizeof *corte); }
                corte[nseg].p[0] = p->P[a].x; corte[nseg].p[1] = p->P[a].y; corte[nseg].p[2] = p->P[a].z;
                corte[nseg].q[0] = p->P[b].x; corte[nseg].q[1] = p->P[b].y; corte[nseg].q[2] = p->P[b].z;
                nseg++;
            }
        }
        free(bd);
    }
    if (!nseg) { free(corte); fprintf(stderr, "[pes2021] ajuste del cuello: sin borde de corte en la piel, no se ajusta\n"); return; }
    const int NB = 1440;
    float *tr = (float *)calloc(NB, sizeof(float)), *ty = (float *)calloc(NB, sizeof(float));
    float *tar = (float *)malloc(NB * sizeof(float)), *tay = (float *)malloc(NB * sizeof(float));
    float *dr = (float *)malloc(NB * sizeof(float)), *dy = (float *)malloc(NB * sizeof(float));
    int *valid = (int *)calloc(NB, sizeof(int));
    if (!tr || !ty || !tar || !tay || !dr || !dy || !valid) { free(corte); free(tr); free(ty); free(tar); free(tay); free(dr); free(dy); free(valid); return; }
    for (int i = 0; i < NB; i++) {
        const float th = -((float)M_PI) + (i + 0.5f) * 2.0f * (float)M_PI / NB;
        const float dx = sinf(th), dz = cosf(th);
        float bt = 0, by = 0; int found = 0;
        for (int k = 0; k < 10; k++) {
            const float *p1 = ARO_NICO[k], *p2 = ARO_NICO[(k + 1) % 10];
            const float a0 = p1[0] - cx, a1 = p1[2] - cz;
            const float ex0 = p2[0] - p1[0], ex1 = p2[2] - p1[2];
            const float den = dx * ex1 - dz * ex0;
            if (fabsf(den) < 1e-12f) continue;
            const float tt = (a0 * ex1 - a1 * ex0) / den;
            const float ss = (a0 * dz - a1 * dx) / den;
            if (tt > 0.0f && ss >= -1e-6f && ss <= 1.0f + 1e-6f) {
                const float yy = p1[1] + ss * (p2[1] - p1[1]);
                if (!found || tt < bt) { bt = tt; by = yy; found = 1; }
            }
        }
        tar[i] = found ? bt : NAN;
        tay[i] = found ? by : NAN;
        double sr = 0, sy = 0; int nh = 0;
        for (int s = 0; s < nseg; s++) {
            float tt, yy;
            if (haz_seg(th, corte[s].p, corte[s].q, cx, cz, &tt, &yy)) { sr += tt; sy += yy; nh++; }
        }
        if (nh) { tr[i] = (float)(sr / nh); ty[i] = (float)(sy / nh); valid[i] = 1; }
    }
    /* rellenar huecos interpolando circularmente como np.interp */
    int nvld = 0, first = -1;
    for (int i = 0; i < NB; i++) if (valid[i]) { nvld++; if (first < 0) first = i; }
    if (!nvld) { fprintf(stderr, "[pes2021] ajuste del cuello: sin borde legible, no se ajusta\n"); goto fin; }
    {
        float *xp = (float *)malloc((size_t)(nvld + 1) * sizeof(float));
        float *fr = (float *)malloc((size_t)(nvld + 1) * sizeof(float));
        float *fy = (float *)malloc((size_t)(nvld + 1) * sizeof(float));
        int k = 0;
        for (int i = 0; i < NB; i++) if (valid[i]) { xp[k] = (float)i; fr[k] = tr[i]; fy[k] = ty[i]; k++; }
        xp[nvld] = xp[0] + NB; fr[nvld] = fr[0]; fy[nvld] = fy[0];
        for (int i = 0; i < NB; i++) {
            float a, b;
            line_interp(xp, fr, nvld + 1, (float)i, &a);
            line_interp(xp, fy, nvld + 1, (float)i, &b);
            /* np.interp: por debajo de xp[0] devuelve el primer valor, no interpola al final */
            if ((float)i < xp[0]) { a = fr[0]; b = fy[0]; }
            tr[i] = a; ty[i] = b;
        }
        free(xp); free(fr); free(fy);
    }
    for (int i = 0; i < NB; i++) {
        if (!isfinite(tar[i]) || !isfinite(tay[i])) { fprintf(stderr, "[pes2021] ajuste del cuello: aro no cubre todo el angulo\n"); goto fin; }
        dr[i] = tar[i] - tr[i]; dy[i] = tay[i] - ty[i];
    }
    {
        int nb_mod = 0; float dmax = 0.0f;
        for (int i = 0; i < L->n; i++) {
            Piece *p = &L->v[i];
            if (strcmp(p->tipo, "piel") || p->nv == 0) continue;
            int nbd = 0; EdgeCnt *bd = boundary_edges(p, &nbd);
            unsigned char *mask = (unsigned char *)calloc((size_t)p->nv, 1);
            for (int e = 0; e < nbd; e++) {
                mask[bd[e].a] = 1; mask[bd[e].b] = 1;
            }
            for (int v = 0; v < p->nv; v++) if (mask[v]) {
                float s = p->P[v].y - y_corte_nico(p->P[v].z);
                if (s > 0.5f) mask[v] = 0;
            }
            free(bd);
            unsigned char *mv = (unsigned char *)calloc((size_t)p->nv, 1);
            for (int v = 0; v < p->nv; v++) {
                const float s = p->P[v].y - y_corte_nico(p->P[v].z);
                const float th = atan2f(p->P[v].x - cx, p->P[v].z - cz);
                float u = ((th + (float)M_PI) / (2.0f * (float)M_PI) * NB - 0.5f);
                u = fmodf(u, (float)NB); if (u < 0) u += NB;
                const int i0 = (int)floorf(u) % NB, i1 = (i0 + 1) % NB;
                const float fr = u - floorf(u);
                const float ddr = dr[i0] * (1 - fr) + dr[i1] * fr;
                const float ddy = dy[i0] * (1 - fr) + dy[i1] * fr;
                const float t = clampf(s / CUELLO_MEZCLA, 0.0f, 1.0f);
                const float w = t * t * (3.0f - 2.0f * t);
                const float k = 1.0f - w;
                const int afecta = (k > 1e-6f && s > -0.05f);   /* solo la franja de la union */
                /* atras, por encima de la franja: la nuca de la cabeza no puede quedar metida respecto a
                 * la del juego (se veia un escalon sobre el cuello); solo sale, nunca entra */
                float atras = clampf((NUCA_ANG1 - fabsf(th)) / (NUCA_ANG1 - NUCA_ANG0), 0.0f, 1.0f) *
                              clampf((NUCA_Y1 - p->P[v].y) / (NUCA_Y1 - NUCA_Y0), 0.0f, 1.0f) *
                              (s > -0.05f ? 1.0f : 0.0f);
                if (!afecta && !mask[v] && atras <= 0.0f) continue;
                const float r = hypotf(p->P[v].x - cx, p->P[v].z - cz);
                float nx = p->P[v].x, ny = p->P[v].y, nz = p->P[v].z;
                if (afecta) {
                    float rn = r + k * ddr, rs;
                    ny = p->P[v].y + k * ddy;
                    /* la superficie junto a la costura sigue la del cuello del juego */
                    if (radio_nuca(th, ny, cx, cz, &rs)) rn = r + k * (rs - r);
                    nx = cx + rn * sinf(th);
                    nz = cz + rn * cosf(th);
                }
                if (atras > 0.0f) {
                    float rs, rn = hypotf(nx - cx, nz - cz);
                    if (radio_nuca(th, ny, cx, cz, &rs) && rs > rn) {
                        rn += (rs - rn) * atras;
                        nx = cx + rn * sinf(th);
                        nz = cz + rn * cosf(th);
                    }
                }
                /* redondeo de la nuca: por encima del aro el perfil sigue la inclinacion del cuello y
                 * vuelve poco a poco a la del craneo, sin esquina en la union (maximo ~1 unidad) */
                if (atras > 0.0f && !mask[v]) {
                    const float h = (ny - ARO_NICO[5][1]) / NUCA_REDONDEO_H;
                    if (h > 0.0f && h < 1.0f) {
                        const float rn = hypotf(nx - cx, nz - cz) - NUCA_REDONDEO * h * (1.0f - h) * (1.0f - h) * atras;
                        nx = cx + rn * sinf(th);
                        nz = cz + rn * cosf(th);
                    }
                }
                if (mask[v]) {
                    float bt = 0, by = 0; int found = 0;
                    const float dx = sinf(th), dz = cosf(th);
                    for (int kk = 0; kk < 10; kk++) {
                        const float *p1 = ARO_NICO[kk], *p2 = ARO_NICO[(kk + 1) % 10];
                        const float a0 = p1[0] - cx, a1 = p1[2] - cz;
                        const float ex0 = p2[0] - p1[0], ex1 = p2[2] - p1[2];
                        const float den = dx * ex1 - dz * ex0;
                        if (fabsf(den) < 1e-12f) continue;
                        const float tt = (a0 * ex1 - a1 * ex0) / den;
                        const float ss = (a0 * dz - a1 * dx) / den;
                        if (tt > 0.0f && ss >= -1e-6f && ss <= 1.0f + 1e-6f) {
                            const float yy = p1[1] + ss * (p2[1] - p1[1]);
                            if (!found || tt < bt) { bt = tt; by = yy; found = 1; }
                        }
                    }
                    if (found) {
                        nx = cx + bt * sinf(th);
                        ny = by - CUELLO_SOLAPE;   /* entra un pelo en el cuello: sin rendijas */
                        nz = cz + bt * cosf(th);
                    }
                }
                const float d = sqrtf((nx - p->P[v].x)*(nx - p->P[v].x) + (ny - p->P[v].y)*(ny - p->P[v].y) + (nz - p->P[v].z)*(nz - p->P[v].z));
                if (d > 0.0f) mv[v] = 1;
                if (d > dmax) dmax = d;
                p->P[v] = (p21_v3){nx, ny, nz};
                if (afecta) nb_mod++;
            }
            if (movidos) movidos[i] = mv; else free(mv);
            free(mask);
        }
        /* verificar hueco como Python */
        float hueco = 0.0f; int nborde = 0;
        for (int i = 0; i < L->n; i++) {
            Piece *p = &L->v[i];
            if (strcmp(p->tipo, "piel") || p->nv == 0) continue;
            int nbd = 0; EdgeCnt *bd = boundary_edges(p, &nbd);
            unsigned char *mask = (unsigned char *)calloc((size_t)p->nv, 1);
            for (int e = 0; e < nbd; e++) { mask[bd[e].a] = 1; mask[bd[e].b] = 1; }
            for (int v = 0; v < p->nv; v++) if (mask[v] && (p->P[v].y - y_corte_nico(p->P[v].z)) > 0.5f) mask[v] = 0;
            for (int v = 0; v < p->nv; v++) if (mask[v]) {
                const float th = atan2f(p->P[v].x - cx, p->P[v].z - cz);
                const float dx = sinf(th), dz = cosf(th);
                float bt = 0, by = 0; int found = 0;
                for (int kk = 0; kk < 10; kk++) {
                    const float *p1 = ARO_NICO[kk], *p2 = ARO_NICO[(kk + 1) % 10];
                    const float a0 = p1[0] - cx, a1 = p1[2] - cz;
                    const float ex0 = p2[0] - p1[0], ex1 = p2[2] - p1[2];
                    const float den = dx * ex1 - dz * ex0;
                    if (fabsf(den) < 1e-12f) continue;
                    const float tt = (a0 * ex1 - a1 * ex0) / den;
                    const float ss = (a0 * dz - a1 * dx) / den;
                    if (tt > 0.0f && ss >= -1e-6f && ss <= 1.0f + 1e-6f) {
                        const float yy = p1[1] + ss * (p2[1] - p1[1]);
                        if (!found || tt < bt) { bt = tt; by = yy; found = 1; }
                    }
                }
                if (found) {
                    nborde++;
                    const float r = hypotf(p->P[v].x - cx, p->P[v].z - cz);
                    hueco = fmaxf(hueco, hypotf(r - bt, p->P[v].y - (by - CUELLO_SOLAPE)));
                }
            }
            free(mask); free(bd);
        }
        fprintf(stderr, "[pes2021] ajuste del cuello: %d vertices de piel llevados al aro (desplazamiento max %.2f u; %d/%d angulos)\n",
                nb_mod, dmax, nvld, NB);
        fprintf(stderr, "[pes2021] verificacion cuello: borde %d v, hueco_max %.4f u, desplazamiento_max %.2f u -> %s\n",
                nborde, hueco, dmax, hueco <= 0.05f ? "PASS" : "REVISAR");
    }
fin:
    free(corte); free(tr); free(ty); free(tar); free(tay); free(dr); free(dy); free(valid);
}

/* Color de la piel en el punto del borde de la cara mas cercano a q; devuelve la distancia o -1. */
static float color_borde(const Pieces *L, const p21_image *im, const float *q, uint8_t rgb[3]) {
    float mejor = 1e30f, u = 0.0f, v = 0.0f;
    for (int i = 0; i < L->n; i++) {
        const Piece *p = &L->v[i];
        if (strcmp(p->tipo, "piel")) continue;
        int nb = 0; EdgeCnt *bd = boundary_edges(p, &nb);
        for (int e = 0; e < nb; e++) {
            const p21_v3 A = p->P[bd[e].a], B = p->P[bd[e].b];
            const float dx = B.x - A.x, dy = B.y - A.y, dz = B.z - A.z;
            const float len = dx * dx + dy * dy + dz * dz;
            float t = len > 0 ? ((q[0] - A.x) * dx + (q[1] - A.y) * dy + (q[2] - A.z) * dz) / len : 0.0f;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            const float ex = A.x + t * dx - q[0], ey = A.y + t * dy - q[1], ez = A.z + t * dz - q[2];
            const float d = ex * ex + ey * ey + ez * ez;
            if (d < mejor) {
                const p21_v2 ua = p->U[bd[e].a], ub = p->U[bd[e].b];
                mejor = d;
                u = ua.u + t * (ub.u - ua.u);
                v = ua.v + t * (ub.v - ua.v);
            }
        }
        free(bd);
    }
    if (mejor >= 1e30f) return -1.0f;
    int x = (int)(u * (float)im->w), y = (int)(v * (float)im->h);
    x = x < 0 ? 0 : x >= im->w ? im->w - 1 : x;
    y = y < 0 ? 0 : y >= im->h ? im->h - 1 : y;
    memcpy(rgb, im->rgba + ((size_t)y * (size_t)im->w + (size_t)x) * 4, 3);
    return sqrtf(mejor);
}

/* Color medio de la piel en el tramo de la costura de cada vertice de ARO_NICO: se recorren las
 * aristas del borde y cada muestra cuenta para el vertice mas cercano, segun su longitud. */
static void color_tramos(const Pieces *L, const p21_image *im, double sum[10][3], double peso[10]) {
    memset(sum, 0, sizeof(double) * 30);
    memset(peso, 0, sizeof(double) * 10);
    for (int i = 0; i < L->n; i++) {
        const Piece *p = &L->v[i];
        if (strcmp(p->tipo, "piel")) continue;
        int nb = 0; EdgeCnt *bd = boundary_edges(p, &nb);
        for (int e = 0; e < nb; e++) {
            const p21_v3 A = p->P[bd[e].a], B = p->P[bd[e].b];
            if (fabsf(A.y - y_corte_nico(A.z)) > 0.5f || fabsf(B.y - y_corte_nico(B.z)) > 0.5f) continue;
            const p21_v2 ua = p->U[bd[e].a], ub = p->U[bd[e].b];
            const float len = sqrtf((B.x-A.x)*(B.x-A.x) + (B.y-A.y)*(B.y-A.y) + (B.z-A.z)*(B.z-A.z));
            for (int m = 0; m < 8; m++) {
                const float t = ((float)m + 0.5f) / 8.0f;
                const float q[3] = { A.x + t*(B.x-A.x), A.y + t*(B.y-A.y), A.z + t*(B.z-A.z) };
                int k = 0; float mejor = 1e30f;
                for (int a = 0; a < 10; a++) {
                    float d[3]; sub3(q, ARO_NICO[a], d);
                    if (dot3(d, d) < mejor) { mejor = dot3(d, d); k = a; }
                }
                int x = (int)((ua.u + t*(ub.u-ua.u)) * (float)im->w), y = (int)((ua.v + t*(ub.v-ua.v)) * (float)im->h);
                x = x < 0 ? 0 : x >= im->w ? im->w - 1 : x;
                y = y < 0 ? 0 : y >= im->h ? im->h - 1 : y;
                const uint8_t *px = im->rgba + ((size_t)y * (size_t)im->w + (size_t)x) * 4;
                for (int c = 0; c < 3; c++) sum[k][c] += (double)px[c] * len;
                peso[k] += len;
            }
        }
        free(bd);
    }
}

/* Color de la cara en el aro (vertices 2..9 de ARO_NICO, los que tienen piel en el cuerpo) y en
 * cada columna de la textura del cuello. 0 si no hay borde. */
static int color_cuello(const Pieces *L, const p21_image *im, uint8_t rgb[3], uint8_t costura[9][4]) {
    unsigned sum[3] = { 0 };
    float peor = 0.0f;
    for (int a = 2; a < 10; a++) {
        uint8_t c[3];
        const float d = color_borde(L, im, ARO_NICO[a], c);
        if (d < 0) return 0;
        peor = fmaxf(peor, d);
        for (int k = 0; k < 3; k++) sum[k] += c[k];
    }
    /* un color por columna de la textura del cuello (faces.c), de la 76 a la 127: vertices de
     * ARO_NICO que usan esa columna (los dos lados comparten varias; se promedian) */
    static const int col[9][2] = { {9,9}, {0,0}, {1,1}, {2,9}, {3,8}, {4,7}, {5,5}, {6,6}, {7,7} };
    double tramo[10][3], peso[10];
    color_tramos(L, im, tramo, peso);
    for (int i = 0; i < 9; i++) {
        const int a = col[i][0], b = col[i][1];
        if (peso[a] + peso[b] <= 0.0) return 0;
        for (int k = 0; k < 3; k++) costura[i][k] = (uint8_t)((tramo[a][k] + tramo[b][k]) / (peso[a] + peso[b]) + 0.5);
        costura[i][3] = 1;
    }
    for (int k = 0; k < 3; k++) rgb[k] = (uint8_t)((sum[k] + 4) / 8);
    fprintf(stderr, "[pes2021] piel del cuello: %u,%u,%u (punto mas lejano del aro %.2f u)\n",
            rgb[0], rgb[1], rgb[2], peor);
    return 1;
}

/* La textura de la cara, junto a la costura, pasa poco a poco al mismo color que faces.c pone en la
 * ultima fila del cuello del cuerpo (la costura medida, interpolada entre puntos del aro). Se corrige
 * el tono (ganancia por angulo, color medio del borde), no el detalle. */
static void iguala_textura_al_cuello(const Pieces *L, p21_image *im, uint8_t costura[9][4]) {
    static const int punto[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 4, 0 };   /* columna de costura de cada vertice */
    enum { NB = 360, V = 6 };
    float cx = 0.0f, zmin = 1e9f, zmax = -1e9f;
    for (int i = 0; i < 10; i++) { cx += ARO_NICO[i][0]; zmin = fminf(zmin, ARO_NICO[i][2]); zmax = fmaxf(zmax, ARO_NICO[i][2]); }
    cx /= 10.0f; const float cz = 0.5f * (zmin + zmax);
    double sum[NB][3] = { { 0 } }, n[NB] = { 0 };
    for (int i = 0; i < L->n; i++) {
        const Piece *p = &L->v[i];
        if (strcmp(p->tipo, "piel")) continue;
        int nb = 0; EdgeCnt *bd = boundary_edges(p, &nb);
        for (int e = 0; e < nb; e++) {
            const p21_v3 A = p->P[bd[e].a], B = p->P[bd[e].b];
            if (fabsf(A.y - y_corte_nico(A.z)) > 0.5f || fabsf(B.y - y_corte_nico(B.z)) > 0.5f) continue;
            const p21_v2 ua = p->U[bd[e].a], ub = p->U[bd[e].b];
            for (int m = 0; m < 64; m++) {
                const float t = ((float)m + 0.5f) / 64.0f;
                const float th = atan2f(A.x + t*(B.x-A.x) - cx, A.z + t*(B.z-A.z) - cz);
                int k = (int)((th + (float)M_PI) / (2.0f * (float)M_PI) * NB); k = (k % NB + NB) % NB;
                int x = (int)((ua.u + t*(ub.u-ua.u)) * (float)im->w), y = (int)((ua.v + t*(ub.v-ua.v)) * (float)im->h);
                x = x < 0 ? 0 : x >= im->w ? im->w - 1 : x; y = y < 0 ? 0 : y >= im->h ? im->h - 1 : y;
                const uint8_t *px = im->rgba + ((size_t)y * im->w + x) * 4;
                for (int c = 0; c < 3; c++) sum[k][c] += px[c];
                n[k] += 1;
            }
        }
        free(bd);
    }
    float g[NB][3];
    for (int k = 0; k < NB; k++) {
        const float th = -(float)M_PI + (k + 0.5f) * 2.0f * (float)M_PI / NB, dx = sinf(th), dz = cosf(th);
        float T[3] = { 0 }, bt = 1e30f;
        for (int a = 0; a < 10; a++) {
            const float *p1 = ARO_NICO[a], *p2 = ARO_NICO[(a + 1) % 10];
            const float a0 = p1[0] - cx, a1 = p1[2] - cz, e0 = p2[0] - p1[0], e1 = p2[2] - p1[2], den = dx * e1 - dz * e0;
            if (fabsf(den) < 1e-12f) continue;
            const float tt = (a0 * e1 - a1 * e0) / den, ss = (a0 * dz - a1 * dx) / den;
            if (tt > 0.0f && ss >= -1e-6f && ss <= 1.0f + 1e-6f && tt < bt) {
                bt = tt;
                for (int c = 0; c < 3; c++) T[c] = costura[punto[a]][c] + ss * ((float)costura[punto[(a + 1) % 10]][c] - (float)costura[punto[a]][c]);
            }
        }
        double s3[3] = { 0 }, m = 0;
        for (int d = -V; d <= V; d++) { const int q = (k + d + NB) % NB; for (int c = 0; c < 3; c++) s3[c] += sum[q][c]; m += n[q]; }
        for (int c = 0; c < 3; c++) g[k][c] = m > 0 && s3[c] > 0 && bt < 1e29f ? (float)(T[c] / (s3[c] / m)) : 1.0f;
    }
    /* ganancia por texel: se rasterizan los triangulos de piel en el espacio UV */
    const size_t nt = (size_t)im->w * im->h;
    float *gm = (float *)malloc(nt * 3 * sizeof(float));
    uint8_t *hay = (uint8_t *)calloc(nt, 1);
    if (!gm || !hay) { free(gm); free(hay); return; }
    for (int i = 0; i < L->n; i++) {
        const Piece *p = &L->v[i];
        if (strcmp(p->tipo, "piel")) continue;
        for (int t = 0; t < p->nt; t++) {
            const uint32_t *ix = &p->I[3 * t];
            float X[3], Y[3];
            for (int j = 0; j < 3; j++) { X[j] = p->U[ix[j]].u * im->w; Y[j] = p->U[ix[j]].v * im->h; }
            const float den = (Y[1]-Y[2])*(X[0]-X[2]) + (X[2]-X[1])*(Y[0]-Y[2]);
            if (fabsf(den) < 1e-9f) continue;
            const int x0 = (int)fmaxf(0, floorf(fminf(X[0], fminf(X[1], X[2])))), x1 = (int)fminf(im->w - 1, ceilf(fmaxf(X[0], fmaxf(X[1], X[2]))));
            const int y0 = (int)fmaxf(0, floorf(fminf(Y[0], fminf(Y[1], Y[2])))), y1 = (int)fminf(im->h - 1, ceilf(fmaxf(Y[0], fmaxf(Y[1], Y[2]))));
            for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
                const float px = x + 0.5f, py = y + 0.5f;
                const float l0 = ((Y[1]-Y[2])*(px-X[2]) + (X[2]-X[1])*(py-Y[2])) / den;
                const float l1 = ((Y[2]-Y[0])*(px-X[2]) + (X[0]-X[2])*(py-Y[2])) / den, l2 = 1.0f - l0 - l1;
                if (l0 < -0.001f || l1 < -0.001f || l2 < -0.001f) continue;
                const float qx = l0*p->P[ix[0]].x + l1*p->P[ix[1]].x + l2*p->P[ix[2]].x;
                const float qy = l0*p->P[ix[0]].y + l1*p->P[ix[1]].y + l2*p->P[ix[2]].y;
                const float qz = l0*p->P[ix[0]].z + l1*p->P[ix[1]].z + l2*p->P[ix[2]].z;
                const float h = clampf((qy - y_corte_nico(qz)) / TONO_FRANJA, 0.0f, 1.0f);
                const float w = 1.0f - h * h * (3.0f - 2.0f * h);
                const float u = (atan2f(qx - cx, qz - cz) + (float)M_PI) / (2.0f * (float)M_PI) * NB - 0.5f;
                const int k0 = ((int)floorf(u) % NB + NB) % NB, k1 = (k0 + 1) % NB;
                const float f = u - floorf(u);
                const size_t o = (size_t)y * im->w + x;
                for (int c = 0; c < 3; c++) gm[3*o+c] = 1.0f + w * (g[k0][c] * (1 - f) + g[k1][c] * f - 1.0f);
                hay[o] = 1;
            }
        }
        /* */
    }
    for (int it = 0; it < 4; it++) {                    /* margen para el filtrado en los bordes de la isla */
        for (int y = 0; y < im->h; y++) for (int x = 0; x < im->w; x++) {
            const size_t o = (size_t)y * im->w + x;
            if (hay[o]) continue;
            static const int d[4][2] = { {1,0},{-1,0},{0,1},{0,-1} };
            for (int j = 0; j < 4; j++) {
                const int ax = x + d[j][0], ay = y + d[j][1];
                if (ax < 0 || ay < 0 || ax >= im->w || ay >= im->h) continue;
                const size_t q = (size_t)ay * im->w + ax;
                if (hay[q] != 1) continue;
                memcpy(&gm[3*o], &gm[3*q], 3 * sizeof(float)); hay[o] = 2; break;
            }
        }
        for (size_t o = 0; o < nt; o++) if (hay[o] == 2) hay[o] = 1;
    }
    for (size_t o = 0; o < nt; o++) if (hay[o]) for (int c = 0; c < 3; c++) {
        const float v = im->rgba[4*o+c] * gm[3*o+c] + 0.5f;
        im->rgba[4*o+c] = (uint8_t)(v > 255.0f ? 255.0f : v);
    }
    free(gm); free(hay);
}

/* ---- tabla de morphs y empaquetado ---------------------------------------------------- */
/* Una entrada por hueso de la cara: hay caras con mas huesos que entradas en P21_MORPHS. */
/* jaw: hueso skf_jaw; diente_y: cuanto baja el labio inferior en cada gesto. */
typedef struct { int n; float (*t)[15][3]; int jaw; float diente_y[15]; } MorphTable;

static int morph_table_init(MorphTable *mt, const p21_fmdl *face) {
    mt->n = 0;
    mt->t = calloc(face->nbones > 0 ? (size_t)face->nbones : 1, sizeof *mt->t);
    if (!mt->t) return -1;
    mt->n = face->nbones;
    mt->jaw = -1;
    for (int b = 0; b < face->nbones; b++)
        if (!strcmp(face->bones[b].name, "skf_jaw")) mt->jaw = b;
    for (int k = 0; k < P21_MORPHS_COUNT; k++)
        if (!strcmp(P21_MORPHS[k].bone, "skf_lip_b_c"))
            for (int g = 0; g < 15; g++) mt->diente_y[g] = P21_MORPHS[k].t[g][1];
    for (int b = 0; b < face->nbones; b++)
        for (int k = 0; k < P21_MORPHS_COUNT; k++)
            if (!strcmp(face->bones[b].name, P21_MORPHS[k].bone)) {
                memcpy(mt->t[b], P21_MORPHS[k].t, sizeof mt->t[b]);
                break;
            }
    return 0;
}

/* deltas por vertice en espacio cuerpo+giro: md[v*45 + g*3 + c]. */
static void piece_morph_pre(const Piece *p, const MorphTable *mt, float pitch, float *md) {
    const float cp = cosf(pitch * (float)M_PI / 180.0f), sp = sinf(pitch * (float)M_PI / 180.0f);
    memset(md, 0, (size_t)p->nv * 45 * sizeof(float));
    if (!p->W || !p->nb) return;
    for (int v = 0; v < p->nv; v++) {
        const float *w = p->W + (size_t)v * p->nb;
        float drt[15][3]; memset(drt, 0, sizeof drt);
        for (int b = 0; b < p->nb && b < mt->n; b++) {
            const float wb = w[b];
            if (wb == 0.0f) continue;
            for (int g = 0; g < 15; g++) for (int c = 0; c < 3; c++) drt[g][c] += wb * mt->t[b][g][c];
            /* los dientes de abajo bajan con el labio inferior, como en la boca del juego: con
             * el recorrido de la piel del menton se quedaban arriba y tapaban la boca abierta */
            if (b == mt->jaw && !strcmp(p->tipo, "oral"))
                for (int g = 0; g < 15; g++)
                    if (mt->t[b][g][1] > 0.0f && mt->diente_y[g] > mt->t[b][g][1])
                        drt[g][1] += wb * (mt->diente_y[g] - mt->t[b][g][1]);
        }
        for (int g = 0; g < 15; g++) {
            const float bx = drt[g][2] / 16.0f;
            const float by = -drt[g][1] / 16.0f;
            const float bz = -drt[g][0] / 16.0f;
            md[(size_t)v*45 + g*3 + 0] = bx;
            md[(size_t)v*45 + g*3 + 1] = by * cp - bz * sp;
            md[(size_t)v*45 + g*3 + 2] = by * sp + bz * cp;
        }
    }
}

typedef struct {
    char mat[16]; uint32_t node;
    int nv, nt, nb;
    p21_v3 *P, *N; p21_v2 *U; uint32_t *I;
    float *md;            /* nv*45 en espacio JUEGO (ya transformado) o NULL */
} FinalPiece;

static void final_free(FinalPiece *f) { free(f->P); free(f->N); free(f->U); free(f->I); free(f->md); memset(f, 0, sizeof *f); }

/* Convierte una pieza combinada (espacio cuerpo) a espacio de cara del juego y winding
 * invertido; opcionalmente suelda duplicados exactos (piel) como p6m_a_runtime.py. */
static int finaliza_pieza(Piece *q, int weld, int con_md, FinalPiece *out, char *err, size_t errlen) {
    memset(out, 0, sizeof *out);
    if (weld) {
        /* soldar duplicados exactos (pos, uv, normal) */
        int *map = (int *)malloc((size_t)(q->nv ? q->nv : 1) * sizeof(int));
        if (!map) { seterr(err, errlen, "sin memoria"); return -1; }
        p21_v3 *wP = (p21_v3 *)malloc((size_t)(q->nv ? q->nv : 1) * sizeof *wP);
        p21_v2 *wU = (p21_v2 *)malloc((size_t)(q->nv ? q->nv : 1) * sizeof *wU);
        p21_v3 *wN = (p21_v3 *)malloc((size_t)(q->nv ? q->nv : 1) * sizeof *wN);
        float *wMD = con_md ? (float *)calloc((size_t)(q->nv ? q->nv : 1) * 45, sizeof(float)) : NULL;
        if (!wP || !wU || !wN || (con_md && !wMD)) { free(map); free(wP); free(wU); free(wN); free(wMD); seterr(err, errlen, "sin memoria"); return -1; }
        int nw = 0;
        for (int i = 0; i < q->nv; i++) {
            int j = -1;
            for (int k = 0; k < nw; k++) {
                if (wP[k].x == q->P[i].x && wP[k].y == q->P[i].y && wP[k].z == q->P[i].z &&
                    wU[k].u == q->U[i].u && wU[k].v == q->U[i].v &&
                    wN[k].x == q->N[i].x && wN[k].y == q->N[i].y && wN[k].z == q->N[i].z) { j = k; break; }
            }
            if (j < 0) {
                j = nw++;
                wP[j] = q->P[i]; wU[j] = q->U[i]; wN[j] = q->N[i];
                if (wMD) memcpy(wMD + (size_t)j * 45, q->md + (size_t)i * 45, 45 * sizeof(float));
            } else if (wMD) {
                for (int g = 0; g < 15; g++) {
                    const float *src = q->md + (size_t)i * 45 + g * 3;
                    float *dst = wMD + (size_t)j * 45 + g * 3;
                    const float ns = src[0]*src[0] + src[1]*src[1] + src[2]*src[2];
                    const float nd = dst[0]*dst[0] + dst[1]*dst[1] + dst[2]*dst[2];
                    if (ns > nd) { dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; }
                }
            }
            map[i] = j;
        }
        /* triangulos: sin degenerados de indice ni area <= 1e-12 en espacio cuerpo */
        uint32_t *tI = (uint32_t *)malloc((size_t)(q->nt ? q->nt : 1) * 3 * sizeof(uint32_t));
        int nt = 0;
        for (int t = 0; t < q->nt; t++) {
            uint32_t a = (uint32_t)map[q->I[3*t]], b = (uint32_t)map[q->I[3*t+1]], c = (uint32_t)map[q->I[3*t+2]];
            if (a == b || b == c || a == c) continue;
            const float e1[3] = { wP[b].x-wP[a].x, wP[b].y-wP[a].y, wP[b].z-wP[a].z };
            const float e2[3] = { wP[c].x-wP[a].x, wP[c].y-wP[a].y, wP[c].z-wP[a].z };
            const float cr[3] = { e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0] };
            if (norm3(cr) <= 1e-12f) continue;
            tI[3*nt] = a; tI[3*nt+1] = b; tI[3*nt+2] = c; nt++;
        }
        /* compactar conservando orden ascendente (sorted del original) */
        uint8_t *used = (uint8_t *)calloc((size_t)(nw ? nw : 1), 1);
        for (int i = 0; i < nt * 3; i++) used[tI[i]] = 1;
        int *rm = (int *)malloc((size_t)(nw ? nw : 1) * sizeof(int));
        int nn = 0;
        for (int i = 0; i < nw; i++) rm[i] = used[i] ? nn++ : -1;
        out->nv = nn; out->nt = nt;
        out->P = (p21_v3 *)malloc((size_t)(nn ? nn : 1) * sizeof *out->P);
        out->U = (p21_v2 *)malloc((size_t)(nn ? nn : 1) * sizeof *out->U);
        out->N = (p21_v3 *)malloc((size_t)(nn ? nn : 1) * sizeof *out->N);
        out->I = (uint32_t *)malloc((size_t)(nt ? nt : 1) * 3 * sizeof(uint32_t));
        if (con_md) out->md = (float *)malloc((size_t)(nn ? nn : 1) * 45 * sizeof(float));
        if (!out->P || !out->U || !out->N || !out->I || (con_md && !out->md)) {
            free(map); free(wP); free(wU); free(wN); free(wMD); free(tI); free(used); free(rm); final_free(out);
            seterr(err, errlen, "sin memoria"); return -1;
        }
        int k = 0;
        for (int i = 0; i < nw; i++) if (rm[i] >= 0) {
            out->P[k] = wP[i]; out->U[k] = wU[i]; out->N[k] = wN[i];
            if (con_md) memcpy(out->md + (size_t)k * 45, wMD + (size_t)i * 45, 45 * sizeof(float));
            k++;
        }
        for (int i = 0; i < nt * 3; i++) out->I[i] = (uint32_t)rm[tI[i]];
        free(map); free(wP); free(wU); free(wN); free(wMD); free(tI); free(used); free(rm);
    } else {
        out->nv = q->nv; out->nt = q->nt;
        out->P = (p21_v3 *)malloc((size_t)(q->nv ? q->nv : 1) * sizeof *out->P);
        out->U = (p21_v2 *)malloc((size_t)(q->nv ? q->nv : 1) * sizeof *out->U);
        out->N = (p21_v3 *)malloc((size_t)(q->nv ? q->nv : 1) * sizeof *out->N);
        out->I = (uint32_t *)malloc((size_t)(q->nt ? q->nt : 1) * 3 * sizeof(uint32_t));
        if (con_md) out->md = (float *)malloc((size_t)(q->nv ? q->nv : 1) * 45 * sizeof(float));
        if (!out->P || !out->U || !out->N || !out->I || (con_md && !out->md)) { final_free(out); seterr(err, errlen, "sin memoria"); return -1; }
        memcpy(out->P, q->P, (size_t)q->nv * sizeof *out->P);
        memcpy(out->U, q->U, (size_t)q->nv * sizeof *out->U);
        memcpy(out->N, q->N, (size_t)q->nv * sizeof *out->N);
        memcpy(out->I, q->I, (size_t)q->nt * 3 * sizeof *out->I);
        if (con_md) for (int i = 0; i < q->nv * 45; i++) out->md[i] = q->md[i];
    }
    /* cuerpo -> espacio cara del juego (x=-Bz*16, y=(bind_y-By)*16, z=Bx*16) */
    for (int i = 0; i < out->nv; i++) {
        const p21_v3 b = out->P[i];
        out->P[i] = (p21_v3){ -b.z * 16.0f, (BIND_Y_DEF - b.y) * 16.0f, b.x * 16.0f };
        const p21_v3 nb = out->N[i];
        out->N[i] = (p21_v3){ -nb.z, -nb.y, nb.x };
        const float l = sqrtf(out->N[i].x*out->N[i].x + out->N[i].y*out->N[i].y + out->N[i].z*out->N[i].z);
        if (l > 1e-12f) { out->N[i].x /= l; out->N[i].y /= l; out->N[i].z /= l; }
    }
    for (int t = 0; t < out->nt; t++) { const uint32_t z = out->I[3*t+1]; out->I[3*t+1] = out->I[3*t+2]; out->I[3*t+2] = z; }
    if (out->md) {
        for (int v = 0; v < out->nv; v++) for (int g = 0; g < 15; g++) {
            float *d = out->md + (size_t)v * 45 + g * 3;
            const float bx = d[0], by = d[1], bz = d[2];
            d[0] = -bz * 16.0f; d[1] = -by * 16.0f; d[2] = bx * 16.0f;
        }
    }
    return 0;
}

/* ---- centrado del iris en la abertura visible ---------------------------------------- */
/* Vista de frente en espacio de cara: plano (z, y), delante = x mayor. La abertura de cada ojo es
 * la parte de sus triangulos que no tapan la piel ni la eyeline: cada triangulo del globo se
 * recorta exactamente (poligonos convexos) con la parte de cada tapador que queda delante. */
#define OJO_MAXV 64
typedef struct { int n; double p[OJO_MAXV][2]; } OjoPol;
typedef struct { OjoPol *v; int n, cap; } OjoLista;

static int ojo_push(OjoLista *l, const OjoPol *q) {
    if (q->n < 3) return 0;
    double a = 0;
    for (int i = 0; i < q->n; i++) {
        const int j = (i + 1) % q->n;
        a += q->p[i][0] * q->p[j][1] - q->p[j][0] * q->p[i][1];
    }
    if (fabs(a) < 1e-9) return 0;                     /* sin area */
    if (l->n == l->cap) {
        const int cap = l->cap ? l->cap * 2 : 64;
        OjoPol *v = (OjoPol *)realloc(l->v, (size_t)cap * sizeof *v);
        if (!v) return -1;
        l->v = v; l->cap = cap;
    }
    l->v[l->n++] = *q;
    return 0;
}

/* parte de s con h[0]*z + h[1]*y + h[2] >= 0 (dentro) y la otra (fuera) */
static void ojo_parte(const OjoPol *s, const double h[3], OjoPol *dentro, OjoPol *fuera) {
    dentro->n = fuera->n = 0;
    for (int i = 0; i < s->n; i++) {
        const double *a = s->p[i], *b = s->p[(i + 1) % s->n];
        const double da = h[0] * a[0] + h[1] * a[1] + h[2], db = h[0] * b[0] + h[1] * b[1] + h[2];
        OjoPol *d = da >= 0 ? dentro : fuera;
        if (d->n < OJO_MAXV) { d->p[d->n][0] = a[0]; d->p[d->n][1] = a[1]; d->n++; }
        if ((da >= 0) != (db >= 0)) {
            const double t = da / (da - db), z = a[0] + t * (b[0] - a[0]), y = a[1] + t * (b[1] - a[1]);
            if (dentro->n < OJO_MAXV) { dentro->p[dentro->n][0] = z; dentro->p[dentro->n][1] = y; dentro->n++; }
            if (fuera->n < OJO_MAXV) { fuera->p[fuera->n][0] = z; fuera->p[fuera->n][1] = y; fuera->n++; }
        }
    }
}

/* plano x = q[0]*z + q[1]*y + q[2] del triangulo; 0 si se ve de canto */
static int ojo_plano(const p21_v3 *a, const p21_v3 *b, const p21_v3 *c, double q[3]) {
    const double z1 = (double)b->z - a->z, y1 = (double)b->y - a->y, x1 = (double)b->x - a->x;
    const double z2 = (double)c->z - a->z, y2 = (double)c->y - a->y, x2 = (double)c->x - a->x;
    const double det = z1 * y2 - z2 * y1;
    if (fabs(det) < 1e-9) return 0;
    q[0] = (x1 * y2 - x2 * y1) / det;
    q[1] = (z1 * x2 - z2 * x1) / det;
    q[2] = a->x - q[0] * a->z - q[1] * a->y;
    return 1;
}

/* caja de la mayor zona visible conectada: los poligonos (convexos) se pintan en una rejilla de
 * OJO_REJA celdas sobre la caja de todos; asi no cuentan las rendijas sueltas que deja el recorte
 * en las juntas de los tapadores. -1 sin memoria. */
#define OJO_REJA 1024
static int ojo_caja(const OjoLista *l, double lo[2], double hi[2]) {
    double a0[2] = { 1e30, 1e30 }, a1[2] = { -1e30, -1e30 };
    for (int f = 0; f < l->n; f++) for (int j = 0; j < l->v[f].n; j++) for (int ax = 0; ax < 2; ax++) {
        a0[ax] = fmin(a0[ax], l->v[f].p[j][ax]); a1[ax] = fmax(a1[ax], l->v[f].p[j][ax]);
    }
    if (a0[0] >= a1[0] || a0[1] >= a1[1]) return 0;
    const double paso = fmax(a1[0] - a0[0], a1[1] - a0[1]) / OJO_REJA;
    const int w = (int)ceil((a1[0] - a0[0]) / paso), h = (int)ceil((a1[1] - a0[1]) / paso);
    uint8_t *g = (uint8_t *)calloc((size_t)w * h, 1);
    int *pila = (int *)malloc((size_t)w * h * sizeof *pila);
    if (!g || !pila) { free(g); free(pila); return -1; }
    for (int f = 0; f < l->n; f++) {                       /* barrido por filas */
        const OjoPol *q = &l->v[f];
        double y0 = 1e30, y1 = -1e30;
        for (int j = 0; j < q->n; j++) { y0 = fmin(y0, q->p[j][1]); y1 = fmax(y1, q->p[j][1]); }
        for (int r = (int)ceil((y0 - a0[1]) / paso - 0.5); r < h && a0[1] + (r + 0.5) * paso <= y1; r++) {
            const double y = a0[1] + (r + 0.5) * paso;
            double x0 = 1e30, x1 = -1e30;
            for (int j = 0; j < q->n; j++) {
                const double *a = q->p[j], *b = q->p[(j + 1) % q->n];
                if ((a[1] - y) * (b[1] - y) > 0 || a[1] == b[1]) continue;
                const double x = a[0] + (y - a[1]) / (b[1] - a[1]) * (b[0] - a[0]);
                x0 = fmin(x0, x); x1 = fmax(x1, x);
            }
            for (int c = (int)ceil((x0 - a0[0]) / paso - 0.5); c < w && a0[0] + (c + 0.5) * paso <= x1; c++)
                if (r >= 0 && c >= 0) g[r * w + c] = 1;
        }
    }
    int mayor = 0;
    for (int s = 0; s < w * h; s++) {
        if (g[s] != 1) continue;
        int np = 0, n = 0, c0 = w, c1 = -1, r0 = h, r1 = -1;
        pila[np++] = s; g[s] = 2;
        while (np) {
            const int i = pila[--np], r = i / w, c = i % w;
            n++;
            if (c < c0) c0 = c;
            if (c > c1) c1 = c;
            if (r < r0) r0 = r;
            if (r > r1) r1 = r;
            const int v[4] = { c > 0 ? i - 1 : -1, c < w - 1 ? i + 1 : -1, r > 0 ? i - w : -1, r < h - 1 ? i + w : -1 };
            for (int k = 0; k < 4; k++) if (v[k] >= 0 && g[v[k]] == 1) { g[v[k]] = 2; pila[np++] = v[k]; }
        }
        if (n > mayor) {
            mayor = n;
            lo[0] = a0[0] + c0 * paso; hi[0] = a0[0] + (c1 + 1) * paso;
            lo[1] = a0[1] + r0 * paso; hi[1] = a0[1] + (r1 + 1) * paso;
        }
    }
    free(g); free(pila);
    return 0;
}

/* lleva el centro del iris (uv 0.5, 0.5: el de coloriza_ojos) al centro de la caja de la abertura */
static int centra_iris(FinalPiece *ojos, const FinalPiece *const *tapa, int ntapa) {
    for (int lado = 0; lado < 2; lado++) {
        double lo[2] = { 1e30, 1e30 }, hi[2] = { -1e30, -1e30 };
        OjoLista vis = { 0 };
        for (int e = 0; e < ojos->nt; e++) {
            const uint32_t *ie = ojos->I + 3 * e;
            const p21_v3 *a = &ojos->P[ie[0]], *b = &ojos->P[ie[1]], *c = &ojos->P[ie[2]];
            double qe[3];
            if ((a->z + b->z + c->z > 0) != lado || !ojo_plano(a, b, c, qe)) continue;
            OjoLista cur = { 0 }, sig = { 0 };
            OjoPol t = { 3, { { a->z, a->y }, { b->z, b->y }, { c->z, c->y } } };
            if (ojo_push(&cur, &t) != 0) return -1;
            for (int m = 0; m < ntapa && cur.n; m++) for (int k = 0; k < tapa[m]->nt && cur.n; k++) {
                const uint32_t *io = tapa[m]->I + 3 * k;
                const p21_v3 *o[3] = { &tapa[m]->P[io[0]], &tapa[m]->P[io[1]], &tapa[m]->P[io[2]] };
                double qo[3], h[4][3];
                int fuera_caja = 0;
                for (int ax = 0; ax < 2 && !fuera_caja; ax++) {
                    double emin = 1e30, emax = -1e30, omin = 1e30, omax = -1e30;
                    for (int j = 0; j < 3; j++) {
                        const double ev = ax ? t.p[j][1] : t.p[j][0], ov = ax ? o[j]->y : o[j]->z;
                        emin = fmin(emin, ev); emax = fmax(emax, ev); omin = fmin(omin, ov); omax = fmax(omax, ov);
                    }
                    fuera_caja = omax <= emin || omin >= emax;
                }
                if (fuera_caja || !ojo_plano(o[0], o[1], o[2], qo)) continue;
                for (int j = 0; j < 3; j++) {
                    const p21_v3 *p = o[j], *r = o[(j + 1) % 3], *s = o[(j + 2) % 3];
                    h[j][0] = -((double)r->y - p->y);
                    h[j][1] = (double)r->z - p->z;
                    h[j][2] = -(h[j][0] * p->z + h[j][1] * p->y);
                    if (h[j][0] * s->z + h[j][1] * s->y + h[j][2] < 0)
                        for (int n = 0; n < 3; n++) h[j][n] = -h[j][n];
                }
                for (int n = 0; n < 3; n++) h[3][n] = qo[n] - qe[n];       /* tapador delante */
                sig.n = 0;
                for (int f = 0; f < cur.n; f++) {
                    OjoPol resto = cur.v[f], dentro, fuera, trozo[4];
                    int nt = 0, j;
                    for (j = 0; j < 4; j++) {
                        ojo_parte(&resto, h[j], &dentro, &fuera);
                        if (fuera.n >= 3) trozo[nt++] = fuera;
                        resto = dentro;
                        if (resto.n < 3) break;
                    }
                    if (j < 4) { if (ojo_push(&sig, &cur.v[f]) != 0) return -1; continue; }  /* no lo toca */
                    for (j = 0; j < nt; j++) if (ojo_push(&sig, &trozo[j]) != 0) return -1;
                }
                const OjoLista aux = cur; cur = sig; sig = aux;
            }
            for (int f = 0; f < cur.n; f++) if (ojo_push(&vis, &cur.v[f]) != 0) return -1;
            free(cur.v); free(sig.v);
        }
        const int caja = ojo_caja(&vis, lo, hi);
        free(vis.v);
        if (caja != 0) return -1;
        if (lo[0] > hi[0]) continue;                               /* ojo sin abertura */
        const double cz = 0.5 * (lo[0] + hi[0]), cy = 0.5 * (lo[1] + hi[1]);
        double mejor = -1e30, u = 0, v = 0;
        for (int e = 0; e < ojos->nt; e++) {
            const uint32_t *ie = ojos->I + 3 * e;
            const p21_v3 *a = &ojos->P[ie[0]], *b = &ojos->P[ie[1]], *c = &ojos->P[ie[2]];
            if ((a->z + b->z + c->z > 0) != lado) continue;
            const double z1 = (double)b->z - a->z, y1 = (double)b->y - a->y;
            const double z2 = (double)c->z - a->z, y2 = (double)c->y - a->y;
            const double det = z1 * y2 - z2 * y1;
            if (fabs(det) < 1e-9) continue;
            const double s = ((cz - a->z) * y2 - z2 * (cy - a->y)) / det;
            const double w = (z1 * (cy - a->y) - (cz - a->z) * y1) / det;
            if (s < -1e-9 || w < -1e-9 || s + w > 1 + 1e-9) continue;
            const double x = a->x + s * (b->x - a->x) + w * (c->x - a->x);
            if (x <= mejor) continue;
            mejor = x;
            const p21_v2 *ua = &ojos->U[ie[0]], *ub = &ojos->U[ie[1]], *uc = &ojos->U[ie[2]];
            u = ua->u + s * (ub->u - ua->u) + w * (uc->u - ua->u);
            v = ua->v + s * (ub->v - ua->v) + w * (uc->v - ua->v);
        }
        if (mejor <= -1e30) continue;
        const float du = (float)(0.5 - u), dv = (float)(0.5 - v);
        uint8_t *movido = (uint8_t *)calloc((size_t)ojos->nv, 1);
        if (!movido) return -1;
        for (int i = 0; i < ojos->nt * 3; i += 3) {
            const uint32_t *ie = ojos->I + i;
            if ((ojos->P[ie[0]].z + ojos->P[ie[1]].z + ojos->P[ie[2]].z > 0) != lado) continue;
            for (int k = 0; k < 3; k++) movido[ie[k]] = 1;
        }
        for (int i = 0; i < ojos->nv; i++) if (movido[i]) { ojos->U[i].u += du; ojos->U[i].v += dv; }
        free(movido);
        fprintf(stderr, "[pes2021] ojo %d: abertura z %.2f..%.2f y %.2f..%.2f; iris centrado (du %.4f dv %.4f)\n",
                lado, lo[0], hi[0], lo[1], hi[1], du, dv);
    }
    return 0;
}

/* Combina todas las piezas de un tipo como bloque(tipo) de fmdl_cabeza y las finaliza. */
static int combina_tipo(Pieces *L, const char *tipo, int weld, int con_md, const MorphTable *mt,
                        float pitch, FinalPiece *out, char *err, size_t errlen) {
    int nvp = 0, ntp = 0, have = 0, nb = mt->n;
    for (int i = 0; i < L->n; i++) if (!strcmp(L->v[i].tipo, tipo) && L->v[i].nv > 0) { nvp += L->v[i].nv; ntp += L->v[i].nt; have = 1; }
    if (!have) { memset(out, 0, sizeof *out); return 0; }
    Piece q; memset(&q, 0, sizeof q);
    snprintf(q.tipo, sizeof q.tipo, "%s", tipo);
    q.nv = nvp; q.nt = ntp; q.nb = nb; q.has_n = 1;
    q.P = (p21_v3 *)malloc((size_t)nvp * sizeof *q.P);
    q.U = (p21_v2 *)malloc((size_t)nvp * sizeof *q.U);
    q.N = (p21_v3 *)malloc((size_t)nvp * sizeof *q.N);
    q.I = (uint32_t *)malloc((size_t)ntp * 3 * sizeof(uint32_t));
    q.W = con_md ? (float *)calloc((size_t)nvp * (size_t)(nb ? nb : 1), sizeof(float)) : NULL;
    if (!q.P || !q.U || !q.N || !q.I || (con_md && !q.W)) { piece_free(&q); seterr(err, errlen, "sin memoria"); return -1; }
    int vo = 0, io = 0;
    for (int i = 0; i < L->n; i++) {
        Piece *p = &L->v[i];
        if (strcmp(p->tipo, tipo) || p->nv == 0) continue;
        memcpy(q.P + vo, p->P, (size_t)p->nv * sizeof *q.P);
        memcpy(q.U + vo, p->U, (size_t)p->nv * sizeof *q.U);
        if (p->has_n) {
            for (int k = 0; k < p->nv; k++) {
                const p21_v3 n = p->N[k];
                const float l = sqrtf(n.x*n.x + n.y*n.y + n.z*n.z);
                if (!isfinite(l) || l <= 0.0f) {
                    if (l == 0.0f) q.N[vo+k] = (p21_v3){0,0,0};
                    else q.N[vo+k] = (p21_v3){0,0,0};
                } else q.N[vo+k] = (p21_v3){ n.x/l, n.y/l, n.z/l };
            }
        } else {
            normales_geometricas(p->P, p->nv, p->I, p->nt, q.N + vo);
        }
        if (con_md && p->W && p->nb) {
            for (int k = 0; k < p->nv; k++) memcpy(q.W + (size_t)(vo+k) * nb, p->W + (size_t)k * p->nb,
                                                   (size_t)(p->nb < nb ? p->nb : nb) * sizeof(float));
        }
        for (int k = 0; k < p->nt * 3; k++) q.I[io + k] = p->I[k] + (uint32_t)vo;
        vo += p->nv; io += p->nt * 3;
    }
    int rc = 0;
    if (con_md) {
        q.md = (float *)malloc((size_t)q.nv * 45 * sizeof(float));
        if (!q.md) { piece_free(&q); seterr(err, errlen, "sin memoria"); return -1; }
        piece_morph_pre(&q, mt, pitch, q.md);
    }
    rc = finaliza_pieza(&q, weld, con_md, out, err, errlen);
    piece_free(&q);
    return rc;
}

/* ---- piezas desde FMDL ---------------------------------------------------------------- */
static const char *mat_lower(const p21_fmdl *m, int idx, char *buf, size_t cap) {
    if (idx >= 0 && idx < m->nmat) {
        snprintf(buf, cap, "%s", m->mat_names[idx]);
        for (char *p = buf; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 'a' - 'A';
        return buf;
    }
    buf[0] = 0;
    return buf;
}

static Piece *piece_from_mesh(Pieces *L, const char *name, const char *tipo, const p21_fmdl *fm,
                              int mesh_idx, const p21_v3 *Praw, int con_normales, int con_pesos, int nb,
                              const int *bone_map) {
    const p21_fmesh *ms = &fm->meshes[mesh_idx];
    Piece *p = pieces_add(L, name, tipo, ms->nv, ms->nt, con_pesos ? nb : 0);
    if (!p) return NULL;
    transforma(Praw, ms->nv, p->P);
    memcpy(p->U, ms->U, (size_t)ms->nv * sizeof *p->U);
    memcpy(p->I, ms->I, (size_t)ms->nt * 3 * sizeof *p->I);
    if (con_normales && ms->N) {
        p->N = (p21_v3 *)malloc((size_t)ms->nv * sizeof *p->N);
        if (!p->N) { piece_free(p); return NULL; }
        p->has_n = 1;
        for (int i = 0; i < ms->nv; i++) {
            p->N[i].x = ms->N[i].x; p->N[i].y = ms->N[i].y; p->N[i].z = ms->N[i].z;
        }
    }
    if (con_pesos && ms->W) {
        p->W = (float *)calloc((size_t)ms->nv * (size_t)(nb ? nb : 1), sizeof(float));
        if (!p->W) { piece_free(p); return NULL; }
        if (!bone_map) {
            for (int v = 0; v < ms->nv; v++)
                for (int b = 0; b < nb && b < fm->nbones; b++)
                    p->W[(size_t)v * nb + b] = ms->W[(size_t)v * fm->nbones + b];
        } else {
            for (int v = 0; v < ms->nv; v++)
                for (int j = 0; j < fm->nbones; j++) {
                    const int dst = bone_map[j];
                    if (dst >= 0 && dst < nb) p->W[(size_t)v * nb + dst] = ms->W[(size_t)v * fm->nbones + j];
                }
        }
    }
    return p;
}

/* ---- face_diff.bin y ojos ------------------------------------------------------------- */
typedef struct { float eyes_size[3], mouth[3], eyeR[3], eyeL[3]; int ok; } FaceDiff;
static int lee_face_diff(const char *path, FaceDiff *fd, char *err, size_t errlen) {
    memset(fd, 0, sizeof *fd);
    FILE *f = fopen(path, "rb"); if (!f) { seterr(err, errlen, "falta face_diff.bin valido"); return -1; }
    uint8_t d[0x16c];
    if (fread(d, 1, sizeof d, f) != sizeof d) { fclose(f); seterr(err, errlen, "face_diff.bin demasiado corto"); return -1; }
    fclose(f);
    uint32_t ver; memcpy(&ver, d + 4, 4);
    if (memcmp(d, "FACE", 4) || ver != 5) { seterr(err, errlen, "face_diff.bin no es FACE v5"); return -1; }
    memcpy(fd->eyes_size, d + 0x08, 12); memcpy(fd->mouth, d + 0x3c, 12);
    memcpy(fd->eyeR, d + 0x150, 12); memcpy(fd->eyeL, d + 0x160, 12);
    fd->ok = 1;
    return 0;
}

static int aplica_ojos(const p21_v3 *Pin, int nv, const float *W, int nb, const p21_fmdl *eyes,
                       const FaceDiff *fd, p21_v3 *Pout) {
    int il = -1, ir = -1;
    for (int b = 0; b < eyes->nbones; b++) {
        if (!strcmp(eyes->bones[b].name, "skf_eye_l")) il = b;
        if (!strcmp(eyes->bones[b].name, "skf_eye_r")) ir = b;
    }
    if (il < 0 || ir < 0 || !W) return -1;
    int hasL = 0, hasR = 0;
    for (int v = 0; v < nv; v++) {
        const float wl = W[(size_t)v * eyes->nbones + il], wr = W[(size_t)v * eyes->nbones + ir];
        if (wl > wr) hasL = 1; else hasR = 1;
    }
    if (!hasL || !hasR) return -1;
    const float s = fd->eyes_size[0];
    if (fabsf(fd->eyes_size[1] - s) > 1e-4f || fabsf(fd->eyes_size[2] - s) > 1e-4f) return -1;
    const float orgL[3] = { 0.02807705f, 1.69668636147f, 0.1448301f - 0.00362f };
    const float orgR[3] = { -0.02754705f, 1.69682636147f, 0.1446231f - 0.00362f };
    const float *pos[2] = { fd->eyeL, fd->eyeR };
    const float *org[2] = { orgL, orgR };
    float delta[2][3], center[2][3];
    for (int k = 0; k < 2; k++) {
        delta[k][0] = -pos[k][2]; delta[k][1] = pos[k][0]; delta[k][2] = -pos[k][1];
        for (int c = 0; c < 3; c++) center[k][c] = org[k][c] + delta[k][c];
    }
    const int visible = !(center[0][1] < 0.0f && center[1][1] < 0.0f);
    for (int v = 0; v < nv; v++) {
        const float wl = W[(size_t)v * eyes->nbones + il], wr = W[(size_t)v * eyes->nbones + ir];
        const int k = wl > wr ? 0 : 1;
        for (int c = 0; c < 3; c++) {
            const float p = c == 0 ? Pin[v].x : c == 1 ? Pin[v].y : Pin[v].z;
            const float q = org[k][c] + (p - org[k][c]) * s + delta[k][c];
            if (c == 0) Pout[v].x = q; else if (c == 1) Pout[v].y = q; else Pout[v].z = q;
        }
    }
    return visible ? 1 : 0;
}

/* ---- componentes conexas y filtros ---------------------------------------------------- */
static int uf_find(int *par, int a) { while (par[a] != a) { par[a] = par[par[a]]; a = par[a]; } return a; }
static void componentes(int nv, const uint32_t *I, int nt, int *label, int *ncomp) {
    int *par = (int *)malloc((size_t)(nv ? nv : 36) * sizeof(int));
    for (int i = 0; i < nv; i++) par[i] = i;
    for (int t = 0; t < nt; t++) {
        int r0 = uf_find(par, (int)I[3*t]);
        for (int k = 1; k < 3; k++) { int rk = uf_find(par, (int)I[3*t+k]); par[rk] = r0; }
    }
    int nc = 0;
    int *roots = (int *)malloc((size_t)(nv ? nv : 1) * sizeof(int));
    memset(roots, -1, (size_t)(nv ? nv : 1) * sizeof(int));
    for (int i = 0; i < nv; i++) {
        int r = uf_find(par, i);
        if (roots[r] < 0) roots[r] = nc++;
        label[i] = roots[r];
    }
    *ncomp = nc;
    free(par); free(roots);
}

static int filtra_pelo(Piece *p) {
    uint32_t *NI = (uint32_t *)malloc((size_t)(p->nt ? p->nt : 1) * 3 * sizeof(uint32_t));
    if (!NI) return -1;
    int nt = 0;
    for (int t = 0; t < p->nt; t++) {
        const uint32_t a = p->I[3*t], b = p->I[3*t+1], c = p->I[3*t+2];
        const float e1[3] = { p->P[b].x-p->P[a].x, p->P[b].y-p->P[a].y, p->P[b].z-p->P[a].z };
        const float e2[3] = { p->P[c].x-p->P[a].x, p->P[c].y-p->P[a].y, p->P[c].z-p->P[a].z };
        const float cr[3] = { e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0] };
        if (norm3(cr) > 1e-8f) { NI[3*nt]=a; NI[3*nt+1]=b; NI[3*nt+2]=c; nt++; }
    }
    free(p->I); p->I = NI; p->nt = nt;
    return 0;
}

static int has_tipo(const Pieces *L, const char *tipo) {
    for (int i = 0; i < L->n; i++) if (!strcmp(L->v[i].tipo, tipo) && L->v[i].nv > 0) return 1;
    return 0;
}

static int find_base(const p21_fmdl *m, const char *name) {
    for (int b = 0; b < m->nbones; b++) if (!strcmp(m->bones[b].name, name)) return b;
    return -1;
}

/* ---- FTEX desde memoria --------------------------------------------------------------- */
static int ftex_mem(const uint8_t *d, size_t n, p21_image *im, int *bc7, char *err, size_t errlen) {
    return p21_ftex_load_mem(d, n, im, bc7, err, errlen);
}


/* ---- conversion completa -------------------------------------------------------------- */
static int exists_file(const char *p) { struct stat st; return p && *p && stat(p, &st) == 0 && S_ISREG(st.st_mode); }


static int es_outward(const p21_v3 *P, const uint32_t *I, int nt, const float centro[3]) {
    double sum = 0.0;
    for (int t = 0; t < nt; t++) {
        const uint32_t a = I[3*t], b = I[3*t+1], c = I[3*t+2];
        const float e1[3] = { P[b].x-P[a].x, P[b].y-P[a].y, P[b].z-P[a].z };
        const float e2[3] = { P[c].x-P[a].x, P[c].y-P[a].y, P[c].z-P[a].z };
        const float fn[3] = { e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0] };
        const float cx = (P[a].x + P[b].x + P[c].x) / 3.0f - centro[0];
        const float cy = (P[a].y + P[b].y + P[c].y) / 3.0f - centro[1];
        const float cz = (P[a].z + P[b].z + P[c].z) / 3.0f - centro[2];
        sum += (double)fn[0] * cx + (double)fn[1] * cy + (double)fn[2] * cz;
    }
    return sum >= 0.0;
}

/* Normales del cuello del PSP en los puntos de ARO_NICO (leidas del dibujo del juego: la normal con
 * la que ilumina esos vertices, en coordenadas de la cabeza). */
static const float ARO_NICO_N[10][3] = {
    { -0.415f, -0.881f, -0.227f }, { 0.381f, -0.848f, -0.369f }, { 0.922f, -0.128f, -0.366f },
    { 1.000f, -0.026f, 0.016f }, { 0.883f, -0.026f, 0.468f }, { 0.421f, -0.077f, 0.904f },
    { -0.419f, 0.009f, 0.908f }, { -0.883f, -0.026f, 0.468f }, { -1.000f, -0.026f, 0.016f },
    { -0.922f, -0.128f, -0.366f },
};

/* En la franja de la union la normal pasa de la del cuello del juego (en la costura) a la del modelo:
 * la luz no salta de la cabeza al cuerpo. No mueve vertices. */
static void iguala_normales_al_aro(Pieces *L) {
    float cx = 0.0f, zmin = 1e9f, zmax = -1e9f;
    for (int i = 0; i < 10; i++) { cx += ARO_NICO[i][0]; zmin = fminf(zmin, ARO_NICO[i][2]); zmax = fmaxf(zmax, ARO_NICO[i][2]); }
    cx /= 10.0f; const float cz = 0.5f * (zmin + zmax);
    for (int i = 0; i < L->n; i++) {
        Piece *p = &L->v[i];
        if (strcmp(p->tipo, "piel") || !p->has_n || !p->N) continue;
        for (int v = 0; v < p->nv; v++) {
            const float s = p->P[v].y - y_corte_nico(p->P[v].z);
            const float t = clampf(s / CUELLO_MEZCLA, 0.0f, 1.0f);
            const float k = 1.0f - t * t * (3.0f - 2.0f * t);
            if (k <= 1e-6f || s < -0.5f) continue;
            const float th = atan2f(p->P[v].x - cx, p->P[v].z - cz), dx = sinf(th), dz = cosf(th);
            float bt = 0.0f, n[3] = { 0 }; int hay = 0;
            for (int a = 0; a < 10; a++) {
                const float *p1 = ARO_NICO[a], *p2 = ARO_NICO[(a + 1) % 10];
                const float a0 = p1[0] - cx, a1 = p1[2] - cz, e0 = p2[0] - p1[0], e1 = p2[2] - p1[2];
                const float den = dx * e1 - dz * e0;
                if (fabsf(den) < 1e-12f) continue;
                const float tt = (a0 * e1 - a1 * e0) / den, ss = (a0 * dz - a1 * dx) / den;
                if (tt > 0.0f && ss >= -1e-6f && ss <= 1.0f + 1e-6f && (!hay || tt < bt)) {
                    bt = tt; hay = 1;
                    for (int c = 0; c < 3; c++) n[c] = ARO_NICO_N[a][c] + ss * (ARO_NICO_N[(a + 1) % 10][c] - ARO_NICO_N[a][c]);
                }
            }
            if (!hay) continue;
            const float ln = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
            const float x = p->N[v].x + k * (n[0] / ln - p->N[v].x), y = p->N[v].y + k * (n[1] / ln - p->N[v].y),
                        z = p->N[v].z + k * (n[2] / ln - p->N[v].z);
            const float l = sqrtf(x*x + y*y + z*z);
            if (l > 1e-6f) p->N[v] = (p21_v3){ x / l, y / l, z / l };
        }
    }
}

int pes6_pes2021face_convert_mod(const char *mod_root, const char *out_file,
                                 const char *dt00_path, const pes2021face_opts *opts,
                                 char *err, size_t errlen) {
    if (err && errlen) err[0] = 0;
    if (!mod_root || !*mod_root || !out_file || !*out_file) { seterr(err, errlen, "faltan rutas"); return -1; }
    const int eye_color = opts ? opts->eye_color : 1;
    int rc = -1;
    MorphTable mt = { 0, NULL };
    char face_path[1200] = "", hair_path[1200] = "", oral_path[1200] = "", fdiff_path[1200] = "";
    char skin_path[1200] = "", hair_tex_path[1200] = "", oral_tex_path[1200] = "";
    char sclera_path[1200] = "", lash_path[1200] = "";
    p21_fmdl face_fm, hair_fm, oral_fm, eye_fm;
    memset(&face_fm, 0, sizeof face_fm); memset(&hair_fm, 0, sizeof hair_fm);
    memset(&oral_fm, 0, sizeof oral_fm); memset(&eye_fm, 0, sizeof eye_fm);
    Pieces L; memset(&L, 0, sizeof L);
    p21_common common; memset(&common, 0, sizeof common);
    p21_image skin_im = {0,0,NULL}, hair_im = {0,0,NULL}, oral_im = {0,0,NULL};
    p21_image eye_im = {0,0,NULL}, color_im = {0,0,NULL}, lash_im = {0,0,NULL};
    FinalPiece fps[6]; memset(fps, 0, sizeof fps);
    int nfp = 0;
    int skin_bc7 = 0;
    int have_oral = 0, have_eyes = 0, have_hair_tex = 0;
    int bajar_sup = 0, bajar_inf = 0;
    int *dientes_sup = NULL, *dientes_inf = NULL;
    int *m_skin = NULL, *m_lash = NULL;
    int oral_piece_idx = -1;
    p6m_model M; p6m_model_init(&M);
    int M_ready = 0;

    if (!p21_find_file(mod_root, "face_high.fmdl", face_path, sizeof face_path)) {
        seterr(err, errlen, "no encuentro face_high.fmdl en la carpeta de entrada"); goto done;
    }
    p21_find_file(mod_root, "hair_high.fmdl", hair_path, sizeof hair_path);
    p21_find_file(mod_root, "oral.fmdl", oral_path, sizeof oral_path);
    p21_find_file(mod_root, "face_diff.bin", fdiff_path, sizeof fdiff_path);
    if (!p21_find_file(mod_root, "face_bsm_alp.ftex", skin_path, sizeof skin_path)) {
        seterr(err, errlen, "no encuentro face_bsm_alp.ftex (textura de piel) en la entrada"); goto done;
    }
    p21_find_file(mod_root, "hair_parts_bsm_alp.ftex", hair_tex_path, sizeof hair_tex_path);
    p21_find_file(mod_root, "oral_bsm.ftex", oral_tex_path, sizeof oral_tex_path);
    p21_find_file(mod_root, "eye_sclera_bsm.ftex", sclera_path, sizeof sclera_path);
    p21_find_file(mod_root, "face_eyelash_alp.ftex", lash_path, sizeof lash_path);

    /* dt00_x64.cpk */
    char dt00_buf[1200] = "";
    const char *dt00 = dt00_path && *dt00_path ? dt00_path : "";
    if (!*dt00) {
        const char *env = getenv("PES6_DT00");
        if (env && *env && exists_file(env)) dt00 = env;
    }
    if (!*dt00 && p21_find_file(mod_root, "dt00_x64.cpk", dt00_buf, sizeof dt00_buf)) dt00 = dt00_buf;
    if (!*dt00) {
        static const char *const FIX[4] = {
            "/storage/emulated/0/Download/dt00_x64.cpk",
            "/storage/emulated/0/PES6Recomp/dt00_x64.cpk",
            "/storage/emulated/0/dt00_x64.cpk",
            "dt00_x64.cpk",
        };
        for (int i = 0; i < 4; i++) if (exists_file(FIX[i])) { dt00 = FIX[i]; break; }
    }
    if (!*dt00) {
        seterr(err, errlen, "falta dt00_x64.cpk (ponlo en la carpeta de entrada o en Descargas)"); goto done;
    }
    if (p21_common_load(dt00, eye_color >= 0 ? eye_color : 1, &common, err, errlen) != 0) goto done;

    if (p21_fmdl_load(face_path, &face_fm, 1, 1, err, errlen) != 0) goto done;
    if (*hair_path && p21_fmdl_load(hair_path, &hair_fm, 0, 1, err, errlen) != 0) goto done;
    if (p21_ftex_load_file(skin_path, &skin_im, &skin_bc7, err, errlen) != 0) goto done;
    if (*hair_path && *hair_tex_path && p21_ftex_load_file(hair_tex_path, &hair_im, NULL, err, errlen) == 0)
        have_hair_tex = 1;

    /* --- clasificar mallas de face_high por nombre de material --- */
    int n_skin = 0, n_lash = 0;
    int m_eyeline_idx[16], n_eyeline = 0;
    char nmbuf[64];
    for (int k = 0; k < face_fm.nmesh; k++) {
        const char *nm = mat_lower(&face_fm, face_fm.meshes[k].mat, nmbuf, sizeof nmbuf);
        if (strstr(nm, "skin") || strstr(nm, "piel")) { m_skin = (int *)realloc(m_skin, (size_t)(n_skin+1)*sizeof(int)); m_skin[n_skin++] = k; }
        else if (strstr(nm, "eyeline")) { if (n_eyeline < 16) m_eyeline_idx[n_eyeline++] = k; }
        else if (strstr(nm, "eyelash") || strstr(nm, "pestana")) { m_lash = (int *)realloc(m_lash, (size_t)(n_lash+1)*sizeof(int)); m_lash[n_lash++] = k; }
    }
    if (!n_skin) { seterr(err, errlen, "face_high.fmdl sin malla de piel (fox_skin_mat)"); goto done; }
    /* pieles ordenadas por triangulos descendente: cab = primera, cuello = segunda */
    for (int i = 0; i < n_skin; i++) for (int j = i+1; j < n_skin; j++)
        if (face_fm.meshes[m_skin[j]].nt > face_fm.meshes[m_skin[i]].nt) { int z = m_skin[i]; m_skin[i] = m_skin[j]; m_skin[j] = z; }
    int cab_idx = m_skin[0], cuello_idx = n_skin > 1 ? m_skin[1] : -1;

    Piece *p;
    p = piece_from_mesh(&L, "cara", "piel", &face_fm, cab_idx, face_fm.meshes[cab_idx].P, 1, 1, face_fm.nbones, NULL);
    if (!p) { seterr(err, errlen, "sin memoria"); goto done; }
    if (cuello_idx >= 0) {
        p = piece_from_mesh(&L, "pieza0", "piel", &face_fm, cuello_idx, face_fm.meshes[cuello_idx].P, 1, 1, face_fm.nbones, NULL);
        if (!p) { seterr(err, errlen, "sin memoria"); goto done; }
        /* solo el componente pequeno (ovalo de cuenca) se anima con gestos */
        int *lab = (int *)malloc((size_t)p->nv * sizeof(int)), ncomp = 0;
        if (lab) {
            componentes(p->nv, p->I, p->nt, lab, &ncomp);
            int *sz = (int *)calloc((size_t)(ncomp ? ncomp : 1), sizeof(int));
            if (sz) {
                for (int v = 0; v < p->nv; v++) sz[lab[v]]++;
                int small = 0;
                for (int c = 1; c < ncomp; c++) if (sz[c] < sz[small]) small = c;
                if (p->W) for (int v = 0; v < p->nv; v++) if (lab[v] != small)
                    memset(p->W + (size_t)v * p->nb, 0, (size_t)p->nb * sizeof(float));
                free(sz);
            }
            free(lab);
        }
    }

    /* --- oral: del mod si existe, si no mouth.fmdl comun de dt00 --- */
    {
        int oral_ok = 0;
        if (*oral_path) {
            if (p21_fmdl_load(oral_path, &oral_fm, 1, 0, err, errlen) != 0) goto done;
            oral_ok = 1;
            char h1[65], h2[65];
            if (sha256_file(face_path, h1) && sha256_file(oral_path, h2) &&
                ((!strcmp(h1, "1bcd81e60c6710156ebedc0095b6d5135b9f4c9a76e903aa614b310402933818") &&
                  !strcmp(h2, "6998e89444fde7b7585b038972313088ee5d2386742c41ff2efc0a1fc2940eb5")) ||
                 (!strcmp(h1, "5dc3d1b1138202fa4f6eb282334a15601c58fafd6af639214c3a426afb684d30") &&
                  !strcmp(h2, "fcbec3fcb3ae96a74a6a4a3ec52ee162190a637396a80d478ccc863f29a3a4b7")))) {
                bajar_sup = 30; bajar_inf = 10;
                fprintf(stderr, "[pes2021] preset dientes Ronaldinho oficial: superiores 30 u, inferiores 10 u\n");
            }
        } else if (common.mouth_fmdl) {
            if (p21_fmdl_load_mem(common.mouth_fmdl, common.mouth_len, &oral_fm, 1, 0, err, errlen) == 0) oral_ok = 1;
        }
        if (oral_ok) {
            int have_oral_tex = exists_file(oral_tex_path) || common.oral_ftex;
            if (!have_oral_tex) oral_ok = 0;
        }
        if (oral_ok && oral_fm.nmesh > 0) {
            int *bmap = (int *)malloc((size_t)oral_fm.nbones * sizeof(int));
            for (int j = 0; j < oral_fm.nbones; j++) bmap[j] = find_base(&face_fm, oral_fm.bones[j].name);
            Piece *po = piece_from_mesh(&L, "oral", "oral", &oral_fm, 0, oral_fm.meshes[0].P, 0, 1, face_fm.nbones, bmap);
            free(bmap);
            if (!po) { seterr(err, errlen, "sin memoria"); goto done; }
            oral_piece_idx = L.n - 1;
            have_oral = 1;
            if (bajar_sup || bajar_inf) {
                const p21_fmesh *om = &oral_fm.meshes[0];
                int il = find_base(&oral_fm, "sk_head"), ir = find_base(&oral_fm, "skf_jaw");
                int *lab = (int *)malloc((size_t)po->nv * sizeof(int)), ncomp = 0;
                componentes(po->nv, po->I, po->nt, lab, &ncomp);
                int *cnt = (int *)calloc((size_t)(ncomp ? ncomp : 1), sizeof(int));
                double *sums = (double *)calloc((size_t)(ncomp ? ncomp : 1), sizeof(double));
                double *sumj = (double *)calloc((size_t)(ncomp ? ncomp : 1), sizeof(double));
                float *maxx = (float *)malloc((size_t)(ncomp ? ncomp : 1) * sizeof(float));
                for (int c = 0; c < ncomp; c++) maxx[c] = -1e30f;
                for (int v = 0; v < po->nv; v++) {
                    int c = lab[v]; cnt[c]++;
                    if (il >= 0 && om->W) sums[c] += om->W[(size_t)v * oral_fm.nbones + il];
                    if (ir >= 0 && om->W) sumj[c] += om->W[(size_t)v * oral_fm.nbones + ir];
                    if (po->P[v].x > maxx[c]) maxx[c] = po->P[v].x;
                }
                dientes_sup = (int *)calloc((size_t)po->nv, sizeof(int));
                dientes_inf = (int *)calloc((size_t)po->nv, sizeof(int));
                if (bajar_sup) {
                    int best = -1;
                    for (int c = 0; c < ncomp; c++) if (cnt[c] && sums[c] / cnt[c] > 0.5) {
                        if (best < 0 || maxx[c] > maxx[best] || (maxx[c] == maxx[best] && cnt[c] > cnt[best])) best = c;
                    }
                    if (best >= 0) for (int v = 0; v < po->nv; v++) if (lab[v] == best) dientes_sup[v] = 1;
                }
                if (bajar_inf) {
                    for (int c = 0; c < ncomp; c++) if (cnt[c] && sumj[c] / cnt[c] > 0.5)
                        for (int v = 0; v < po->nv; v++) if (lab[v] == c) dientes_inf[v] = 1;
                }
                free(lab); free(cnt); free(sums); free(sumj); free(maxx);
            }
        }
    }

    /* --- ojos: eye_new.fmdl comun + face_diff del mod --- */
    if (common.eye_fmdl && *fdiff_path) {
        FaceDiff fd;
        if (lee_face_diff(fdiff_path, &fd, err, errlen) == 0 &&
            p21_fmdl_load_mem(common.eye_fmdl, common.eye_len, &eye_fm, 1, 0, err, errlen) == 0) {
            const p21_fmesh *em = &eye_fm.meshes[0];
            p21_v3 *Pout = (p21_v3 *)malloc((size_t)em->nv * sizeof *Pout);
            if (!Pout) { seterr(err, errlen, "sin memoria"); goto done; }
            int vis = aplica_ojos(em->P, em->nv, em->W, eye_fm.nbones, &eye_fm, &fd, Pout);
            if (vis > 0) {
                Piece *pe = piece_from_mesh(&L, "ojos", "ojos", &eye_fm, 0, Pout, 0, 0, face_fm.nbones, NULL);
                free(Pout);
                if (!pe) { seterr(err, errlen, "sin memoria"); goto done; }
                have_eyes = 1;
            } else free(Pout);
        }
    }

    /* --- eyeline y pestañas --- */
    for (int i = 0; i < n_eyeline; i++) {
        int k = m_eyeline_idx[i];
        char nm[32]; snprintf(nm, sizeof nm, "eyeline%d", k);
        if (!piece_from_mesh(&L, nm, "eyeline", &face_fm, k, face_fm.meshes[k].P, 1, 1, face_fm.nbones, NULL)) {
            seterr(err, errlen, "sin memoria"); goto done;
        }
    }
    if (n_lash > 0) {
        if (!exists_file(lash_path) && !common.eyelash_ftex) {
            seterr(err, errlen, "faltan pestañas: face_eyelash_alp.ftex"); goto done;
        }
        for (int j = 0; j < n_lash; j++) {
            int k = m_lash[j];
            char nm[32];
            if (n_lash == 1) snprintf(nm, sizeof nm, "pestanas");
            else snprintf(nm, sizeof nm, "pestanas%d", j);
            if (!piece_from_mesh(&L, nm, "pestanas", &face_fm, k, face_fm.meshes[k].P, 1, 1, face_fm.nbones, NULL)) {
                seterr(err, errlen, "sin memoria"); goto done;
            }
        }
    }

    /* --- pelo (clasificado por material; PES2020 oficial omite head_shell/decal) --- */
    if (hair_fm.nmesh > 1 || (hair_fm.nmesh == 1 && hair_fm.nbones > 0)) {
        int hay_nombre_pelo = 0;
        char hnbuf[64];
        for (int k = 0; k < hair_fm.nmesh; k++) {
            const char *nm = mat_lower(&hair_fm, hair_fm.meshes[k].mat, hnbuf, sizeof hnbuf);
            if (strstr(nm, "hair")) hay_nombre_pelo = 1;
        }
        for (int k = 0; k < hair_fm.nmesh; k++) {
            const p21_fmesh *hm = &hair_fm.meshes[k];
            const char *nm = mat_lower(&hair_fm, hm->mat, hnbuf, sizeof hnbuf);
            const char *tipo = "collar";
            if (skin_bc7 && (strstr(nm, "head_shell") || (strstr(nm, "decal") && strstr(nm, "hair")))) tipo = "collar";
            else if (strstr(nm, "hair") || strstr(nm, "head_shell")) tipo = "pelo";
            else if (strstr(nm, "skin") || strstr(nm, "scalp")) tipo = "piel";
            else if (strstr(nm, "shell") || strstr(nm, "head") || strstr(nm, "goggle") || strstr(nm, "frame") ||
                     strstr(nm, "boots") || strstr(nm, "collar")) tipo = "collar";
            else if (!nm[0] || !hay_nombre_pelo) tipo = (k == 0) ? "piel" : (k == 1) ? "pelo" : "collar";
            else tipo = "collar";
            if (!strcmp(tipo, "collar")) continue;
            char nm2[32];
            if (!strcmp(tipo, "piel")) snprintf(nm2, sizeof nm2, "cuero");
            else snprintf(nm2, sizeof nm2, "hair%d", k);
            if (!piece_from_mesh(&L, nm2, tipo, &hair_fm, k, hm->P, 1, 0, face_fm.nbones, NULL)) {
                seterr(err, errlen, "sin memoria"); goto done;
            }
        }
    }
    if (has_tipo(&L, "pelo") && !have_hair_tex) {
        seterr(err, errlen, "falta hair_parts_bsm_alp.ftex (textura de pelo)"); goto done;
    }

    /* --- parametros de colocacion y auto-ajuste al aro del cuello --- */
    float chin = 1e30f, crown = -1e30f;
    float bbmin[3] = {1e30f,1e30f,1e30f}, bbmax[3] = {-1e30f,-1e30f,-1e30f};
    for (int i = 0; i < L.v[0].nv; i++) {
        const p21_v3 q = L.v[0].P[i];
        if (q.y < chin) chin = q.y; if (q.y > crown) crown = q.y;
        if (q.x < bbmin[0]) bbmin[0]=q.x; if (q.y < bbmin[1]) bbmin[1]=q.y; if (q.z < bbmin[2]) bbmin[2]=q.z;
        if (q.x > bbmax[0]) bbmax[0]=q.x; if (q.y > bbmax[1]) bbmax[1]=q.y; if (q.z > bbmax[2]) bbmax[2]=q.z;
    }
    const float s_alinea = (crown > chin) ? (1542.0f / (crown - chin)) : 1.0f;
    const float sy = s_alinea / 16.0f;
    const float bx = BX_DEF, by = BY_DEF, bz = BZ_DEF;
    float pitch = PITCH_DEF, down = DOWN_DEF, sxz = SXZ_DEF, ox = OX_DEF, oz = OZ_DEF;
    {
        float r0, m0, r1, m1;
        auto_ajuste_cuello(&L, chin, sy, bx, by, bz, pitch, &down, &sxz, &ox, &oz, &r0, &m0, &r1, &m1);
    }
    const float oy = -chin * sy + by - 222.0f / 16.0f - down;
    const float cp = cosf(pitch * (float)M_PI / 180.0f), sp = sinf(pitch * (float)M_PI / 180.0f);
    fprintf(stderr, "[pes2021] ajuste: sy %.6f (alinea %.4f) down %.1f sxz %.3f offset (%.3f,%.3f,%.3f) pitch %.1f\n",
            sy, s_alinea, down, sxz, ox, oy, oz, pitch);

    /* --- procesar piezas: cuerpo, giro, normales, corte, compactado --- */
    for (int i = 0; i < L.n; i++) {
        Piece *pp = &L.v[i];
        if (pp->has_n && pp->N) {
            p21_v3 *Nty = (p21_v3 *)malloc((size_t)pp->nv * sizeof *Nty);
            if (!Nty) { seterr(err, errlen, "sin memoria"); goto done; }
            for (int v = 0; v < pp->nv; v++) {
                const float l = sqrtf(pp->N[v].x*pp->N[v].x + pp->N[v].y*pp->N[v].y + pp->N[v].z*pp->N[v].z);
                if (!isfinite(l) || l <= 0.0f) { free(Nty); seterr(err, errlen, "normal autorada nula o no finita en el FMDL"); goto done; }
            }
            normales_autoras_a_cuerpo(pp->N, pp->nv, sxz, sy, cp, sp, pitch, Nty);
            free(pp->N); pp->N = Nty;
        }
        for (int v = 0; v < pp->nv; v++) {
            const p21_v3 t = pp->P[v];
            float x = t.z / 16.0f * sxz + ox;
            float y = t.y * sy + oy;
            float z = -t.x / 16.0f * sxz + oz;
            if (fabsf(pitch) > 1e-9f) {
                const float ry = y - by, rz = z - bz;
                y = ry * cp - rz * sp + by;
                z = ry * sp + rz * cp + bz;
            }
            pp->P[v] = (p21_v3){x, y, z};
        }
        if (i == oral_piece_idx) {
            if (bajar_sup && dientes_sup) for (int v = 0; v < pp->nv; v++) if (dientes_sup[v]) pp->P[v].y -= bajar_sup / 16.0f;
            if (bajar_inf && dientes_inf) for (int v = 0; v < pp->nv; v++) if (dientes_inf[v]) pp->P[v].y -= bajar_inf / 16.0f;
        }
        if (!strcmp(pp->tipo, "pelo")) filtra_pelo(pp);
        if (!strcmp(pp->tipo, "piel")) {
            if (piece_recorta(pp, 1, 0.0f) != 0) { seterr(err, errlen, "sin memoria"); goto done; }
        } else {
            if (piece_compacta(pp) != 0) { seterr(err, errlen, "sin memoria"); goto done; }
        }
    }

    /* --- alineacion al aro, orientacion y normales movidas --- */
    unsigned char **movidos = (unsigned char **)calloc((size_t)(L.n ? L.n : 1), sizeof *movidos);
    int base_n = L.n;
    alinea_cuello_al_aro(&L, movidos);
    {
        const float rawc[3] = { 0.5f * (bbmin[0] + bbmax[0]), 0.5f * (bbmin[1] + bbmax[1]), 0.5f * (bbmin[2] + bbmax[2]) };
        float c[3] = { rawc[2] / 16.0f * sxz + ox, rawc[1] * sy + oy, -rawc[0] / 16.0f * sxz + oz };
        if (fabsf(pitch) > 1e-9f) {
            const float ry = c[1] - by, rz = c[2] - bz;
            c[1] = ry * cp - rz * sp + by; c[2] = ry * sp + rz * cp + bz;
        }
        if (!es_outward(L.v[0].P, L.v[0].I, L.v[0].nt, c)) {
            fprintf(stderr, "[pes2021] orientacion: invierto el winding de la cabeza\n");
            for (int i = 0; i < L.n; i++) for (int t = 0; t < L.v[i].nt; t++) {
                const uint32_t z = L.v[i].I[3*t+1]; L.v[i].I[3*t+1] = L.v[i].I[3*t+2]; L.v[i].I[3*t+2] = z;
            }
        }
    }
    for (int i = 0; i < L.n; i++) {
        Piece *pp = &L.v[i];
        if (!pp->has_n || !pp->N || i >= base_n || !movidos || !movidos[i]) continue;
        unsigned char *mv = movidos[i];
        unsigned char *rec = (unsigned char *)calloc((size_t)(pp->nv ? pp->nv : 1), 1);
        int any = 0;
        for (int t = 0; t < pp->nt; t++) {
            if (mv[pp->I[3*t]] || mv[pp->I[3*t+1]] || mv[pp->I[3*t+2]]) {
                rec[pp->I[3*t]] = rec[pp->I[3*t+1]] = rec[pp->I[3*t+2]] = 1; any = 1;
            }
        }
        if (any) {
            p21_v3 *Ng = (p21_v3 *)malloc((size_t)pp->nv * sizeof *Ng);
            normales_geometricas(pp->P, pp->nv, pp->I, pp->nt, Ng);
            for (int v = 0; v < pp->nv; v++) if (rec[v]) pp->N[v] = Ng[v];
            free(Ng);
        }
        free(rec);
    }
    iguala_normales_al_aro(&L);
    for (int i = 0; i < base_n; i++) if (movidos) free(movidos[i]);
    free(movidos); movidos = NULL;

    /* --- texturas --- */
    if (p21_image_limit(&skin_im, 1024) != 0) { seterr(err, errlen, "sin memoria"); goto done; }
    p21_image_putalpha255(&skin_im);

    if (have_oral) {
        if (exists_file(oral_tex_path)) {
            if (p21_ftex_load_file(oral_tex_path, &oral_im, NULL, err, errlen) != 0) goto done;
        } else if (ftex_mem(common.oral_ftex, common.oral_len, &oral_im, NULL, err, errlen) != 0) goto done;
        if (p21_image_limit(&oral_im, 1024) != 0) { seterr(err, errlen, "sin memoria"); goto done; }
    }
    if (have_eyes) {
        if (exists_file(sclera_path)) {
            if (p21_ftex_load_file(sclera_path, &eye_im, NULL, err, errlen) != 0) goto done;
        } else if (ftex_mem(common.sclera_ftex, common.sclera_len, &eye_im, NULL, err, errlen) != 0) goto done;
        if (eye_color >= 0 && common.color_ftex &&
            ftex_mem(common.color_ftex, common.color_len, &color_im, NULL, err, errlen) == 0) {
            p21_coloriza_ojos(&eye_im, &color_im);
            p21_image_free(&color_im);
        }
        if (p21_image_limit(&eye_im, 1024) != 0) { seterr(err, errlen, "sin memoria"); goto done; }
    }
    if (has_tipo(&L, "pelo")) {
        if (p21_image_limit(&hair_im, 1024) != 0) { seterr(err, errlen, "sin memoria"); goto done; }
    }
    if (has_tipo(&L, "pestanas")) {
        if (exists_file(lash_path)) {
            if (p21_ftex_load_file(lash_path, &lash_im, NULL, err, errlen) != 0) goto done;
        } else if (ftex_mem(common.eyelash_ftex, common.eyelash_len, &lash_im, NULL, err, errlen) != 0) goto done;
        if (p21_image_limit(&lash_im, 1024) != 0) { seterr(err, errlen, "sin memoria"); goto done; }
    }

    /* --- empaquetar P6M FULL (orden de p6m_a_runtime.py) --- */
    if (morph_table_init(&mt, &face_fm) != 0) { seterr(err, errlen, "sin memoria"); goto done; }
    struct { const char *tipo, *mat; uint32_t node; int weld, con_md; } orden[6] = {
        { "piel", "cara", 0x9001u, 1, 1 },
        { "pelo", "pelo", 0x9002u, 0, 0 },
        { "oral", "boca", 0x9006u, 0, 1 },
        { "ojos", "ojos", 0x9007u, 0, 0 },
        { "eyeline", "eyeline", 0x9004u, 0, 1 },
        { "pestanas", "pestanas", 0x9003u, 0, 1 },
    };
    for (int i = 0; i < 6; i++) {
        if (!has_tipo(&L, orden[i].tipo)) continue;
        FinalPiece fp;
        if (combina_tipo(&L, orden[i].tipo, orden[i].weld, orden[i].con_md, &mt, pitch, &fp, err, errlen) != 0) goto done;
        if (fp.nv <= 0) { final_free(&fp); continue; }
        snprintf(fp.mat, sizeof fp.mat, "%s", orden[i].mat);
        fp.node = orden[i].node;
        fps[nfp++] = fp;
    }
    if (nfp == 0 || strcmp(fps[0].mat, "cara")) { seterr(err, errlen, "el pack no contiene la pieza cara"); goto done; }
    {
        FinalPiece *ojos = NULL;
        const FinalPiece *tapa[2];
        int ntapa = 0;
        for (int i = 0; i < nfp; i++) {
            if (!strcmp(fps[i].mat, "ojos")) ojos = &fps[i];
            else if (!strcmp(fps[i].mat, "cara") || !strcmp(fps[i].mat, "eyeline")) tapa[ntapa++] = &fps[i];
        }
        if (ojos && centra_iris(ojos, tapa, ntapa) != 0) { seterr(err, errlen, "sin memoria"); goto done; }
    }

    uint32_t nv_tot = 0, nt_tot = 0;
    for (int i = 0; i < nfp; i++) { nv_tot += (uint32_t)fps[i].nv; nt_tot += (uint32_t)fps[i].nt; }
    M.nv = nv_tot; M.nt = nt_tot; M.nsec = (uint32_t)nfp; M.nmats = (uint32_t)nfp;
    M.pos = (float *)malloc((size_t)nv_tot * 3 * sizeof(float));
    M.nrm = (float *)malloc((size_t)nv_tot * 3 * sizeof(float));
    M.uv = (float *)malloc((size_t)nv_tot * 2 * sizeof(float));
    M.rgba = (uint8_t *)malloc((size_t)nv_tot * 4);
    M.joints = (uint8_t *)calloc((size_t)nv_tot, 4);
    M.weights = (uint8_t *)calloc((size_t)nv_tot, 4);
    M.idx = (uint32_t *)malloc((size_t)(nt_tot ? nt_tot : 1) * 3 * sizeof(uint32_t));
    M.sec = (p6m_section *)calloc((size_t)nfp, sizeof *M.sec);
    M.mats = (p6m_mat *)calloc((size_t)nfp, sizeof *M.mats);
    if (!M.pos || !M.nrm || !M.uv || !M.rgba || !M.joints || !M.weights || !M.idx || !M.sec || !M.mats) {
        seterr(err, errlen, "sin memoria"); goto done;
    }
    M.profile = P6M_PROFILE_FULL;
    snprintf(M.source, sizeof M.source, "pes2021face:%s",
             strrchr(out_file, '/') ? strrchr(out_file, '/') + 1 : out_file);
    if (color_cuello(&L, &skin_im, M.neck_rgb, M.neck_seam)) {
        M.neck_rgb[3] = 1;
        iguala_textura_al_cuello(&L, &skin_im, M.neck_seam);
    }
    uint32_t vo = 0, io = 0;
    for (int i = 0; i < nfp; i++) {
        const FinalPiece *fp = &fps[i];
        for (int k = 0; k < fp->nv; k++) {
            const uint32_t v = vo + (uint32_t)k;
            M.pos[3*v] = fp->P[k].x; M.pos[3*v+1] = fp->P[k].y; M.pos[3*v+2] = fp->P[k].z;
            M.nrm[3*v] = fp->N[k].x; M.nrm[3*v+1] = fp->N[k].y; M.nrm[3*v+2] = fp->N[k].z;
            M.uv[2*v] = fp->U[k].u; M.uv[2*v+1] = fp->U[k].v;
            M.rgba[4*v] = M.rgba[4*v+1] = M.rgba[4*v+2] = M.rgba[4*v+3] = 255;
        }
        for (int k = 0; k < fp->nt * 3; k++) M.idx[io + k] = fp->I[k] + vo;
        p6m_section *s = &M.sec[i];
        s->node = fp->node; s->cat = 0; s->mat = (uint32_t)i;
        s->first_index = io; s->index_count = (uint32_t)fp->nt * 3;
        vo += (uint32_t)fp->nv; io += (uint32_t)fp->nt * 3;
    }
    /* materiales + texturas en orden de piezas */
    static const uint8_t eyel_color[4] = { 18, 11, 9, 255 };
    for (int i = 0; i < nfp; i++) {
        p6m_mat *mat = &M.mats[i];
        p6m_mat_default(mat);
        snprintf(mat->name, sizeof mat->name, "%s", fps[i].mat);
        const p21_image *img = NULL;
        uint8_t ec[4]; memcpy(ec, eyel_color, 4);
        if (!strcmp(fps[i].mat, "cara")) img = &skin_im;
        else if (!strcmp(fps[i].mat, "pelo")) img = &hair_im;
        else if (!strcmp(fps[i].mat, "boca")) img = &oral_im;
        else if (!strcmp(fps[i].mat, "ojos")) img = &eye_im;
        else if (!strcmp(fps[i].mat, "eyeline")) { /* 1x1 */ }
        else if (!strcmp(fps[i].mat, "pestanas")) img = &lash_im;
        int ti;
        if (img && img->rgba) ti = p6m_add_tex_rgba(&M, img->rgba, img->w, img->h);
        else ti = p6m_add_tex_rgba(&M, ec, 1, 1);
        if (ti < 0) { seterr(err, errlen, "no se pudo anadir la textura al P6M"); goto done; }
        mat->tex = ti;
        if (!strcmp(fps[i].mat, "cara")) {
            mat->atest = 1; mat->atest_func = 7; mat->atest_ref = 128; mat->atest_mask = 255; mat->blend = 0;
        } else if (!strcmp(fps[i].mat, "pelo")) {
            mat->atest = 1; mat->atest_func = 7; mat->atest_ref = 64; mat->atest_mask = 255; mat->blend = 0;
        } else if (!strcmp(fps[i].mat, "boca")) {
            mat->atest = 0; mat->atest_func = 7; mat->atest_ref = 128; mat->atest_mask = 255; mat->blend = 0;
        } else if (!strcmp(fps[i].mat, "ojos")) {
            mat->atest = 0; mat->atest_func = 7; mat->atest_ref = 128; mat->atest_mask = 255; mat->blend = 0;
        } else if (!strcmp(fps[i].mat, "eyeline")) {
            mat->atest = 1; mat->atest_func = 7; mat->atest_ref = 128; mat->atest_mask = 255; mat->blend = 0;
            mat->base_color[0] = 0.07f; mat->base_color[1] = 0.045f; mat->base_color[2] = 0.035f; mat->base_color[3] = 1.0f;
        } else if (!strcmp(fps[i].mat, "pestanas")) {
            mat->atest = 1; mat->atest_func = 7; mat->atest_ref = 32; mat->atest_mask = 255; mat->blend = 0;
        }
    }
    /* morphs: gesture_0..14 en orden de piezas del pack */
    {
        uint32_t bases[6], tot_entries[15]; memset(tot_entries, 0, sizeof tot_entries);
        uint32_t acc = 0;
        for (int i = 0; i < nfp; i++) { bases[i] = acc; acc += (uint32_t)fps[i].nv; }
        for (int g = 0; g < 15; g++) for (int i = 0; i < nfp; i++) {
            const FinalPiece *fp = &fps[i];
            if (!fp->md) continue;
            for (int v = 0; v < fp->nv; v++) {
                const float *d = fp->md + (size_t)v * 45 + g * 3;
                if (sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]) > 1e-9f) tot_entries[g]++;
            }
        }
        int nchan = 0;
        for (int g = 0; g < 15; g++) if (tot_entries[g]) nchan++;
        if (nchan) {
            M.morph = (p6m_morph_chan *)calloc((size_t)nchan, sizeof *M.morph);
            if (!M.morph) { seterr(err, errlen, "sin memoria"); goto done; }
            int cidx = 0;
            for (int g = 0; g < 15; g++) {
                if (!tot_entries[g]) continue;
                p6m_morph_chan *c = &M.morph[cidx];
                snprintf(c->name, sizeof c->name, "gesture_%d", g);
                c->count = tot_entries[g]; c->flags = P6M_MORPH_POS; c->weight = 0.0f;
                c->vidx = (uint32_t *)malloc((size_t)c->count * sizeof(uint32_t));
                c->dv = (float *)malloc((size_t)c->count * 3 * sizeof(float));
                if (!c->vidx || !c->dv) { seterr(err, errlen, "sin memoria"); goto done; }
                uint32_t k = 0;
                for (int i = 0; i < nfp; i++) {
                    const FinalPiece *fp = &fps[i];
                    if (!fp->md) continue;
                    for (int v = 0; v < fp->nv; v++) {
                        const float *d = fp->md + (size_t)v * 45 + g * 3;
                        if (sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]) <= 1e-9f) continue;
                        c->vidx[k] = bases[i] + (uint32_t)v;
                        c->dv[3*k] = d[0]; c->dv[3*k+1] = d[1]; c->dv[3*k+2] = d[2];
                        k++;
                    }
                }
                cidx++;
            }
            M.nmorph = (uint32_t)nchan;
        }
    }
    M_ready = 1;
    if (p6m_file_save(out_file, &M, err, errlen) != 0) goto done;
    fprintf(stderr, "[pes2021] %s: pack de cara, %u vertices, %u triangulos, %d piezas, %u material(es), %u textura(s), %u morph(s)\n",
            out_file, M.nv, M.nt, nfp, M.nmats, M.ntex, M.nmorph);
    rc = 0;

done:
    free(mt.t);
    if (M_ready) p6m_model_free(&M);
    for (int i = 0; i < nfp; i++) final_free(&fps[i]);
    p21_image_free(&skin_im); p21_image_free(&hair_im); p21_image_free(&oral_im);
    p21_image_free(&eye_im); p21_image_free(&color_im); p21_image_free(&lash_im);
    free(m_skin); free(m_lash); free(dientes_sup); free(dientes_inf);
    pieces_free(&L);
    p21_fmdl_free(&face_fm); p21_fmdl_free(&hair_fm); p21_fmdl_free(&oral_fm); p21_fmdl_free(&eye_fm);
    p21_common_free(&common);
    return rc;
}
