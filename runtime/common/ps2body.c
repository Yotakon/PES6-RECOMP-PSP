/* PES6PORT — cuerpos PS2 con la animación del juego (ver ps2body.h y docs/48). */
#include "ps2body.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ge.h"
#include "pes6_game.h"
#include "vif.h"
#include "vifmods.h"

#define ANIM_GLOBAL 0x089E3B2Cu      /* el puntero del objeto de animación: [0] tabla 1, [1] tabla 2 */

/* 0x089AFF10 es la estructura que FUN_0881631c rellena con las tablas del rig: [0]=tabla 1
 * (19 matrices 4x4 animadas), [1]=tabla 2 compuesta, [2]=una tercera. El puntero global
 * *_DAT_089e3b2c se pone a 0 al terminar (FUN_08816310) pero la estructura sigue siendo la
 * del jugador que se está dibujando (ps2pose: t1 089E19C0, t2 089DF9C0). */
#define RIG_STRUCT 0x089AFF10u
#define PS2_NODES 64

typedef struct {
    float *v;                        /* 8 floats por vértice (x,y,z,u,v,nx,ny,nz) */
    uint32_t *idx;
    uint32_t capv, capt, nv, nt;
    int built;
} body;

static body g_b[PS2_NODES];
static pes6_ge_mesh_fn g_prev;
static int g_model = -2;             /* el modelo VIF de la prueba (-2 sin elegir) */

static int on(void) {
    static int o = -1;
    if (o < 0) o = getenv("PES6_PS2BODY") != NULL;
    return o;
}

static void mul44(float out[16], const float *a, const float *b) {
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[r * 4 + k] * b[k * 4 + c];
            out[r * 4 + c] = s;
        }
}

static const pes6_vif_model *test_model(void) {
    if (g_model == -2) {
        g_model = -1;
        for (int i = 0; i < pes6_vif_model_count(); i++) {
            const char *name = NULL;
            const pes6_vif_model *m = pes6_vif_model_get(i, &name);
            if (m && m->nchunks) { g_model = i; break; }
        }
    }
    return g_model >= 0 ? pes6_vif_model_get(g_model, NULL) : NULL;
}

/* La matriz de la ranura s de un trozo: tabla 1 directa, tabla 2 local × padre. */
static void slot_matrix(float out[16], const pes6_vif_model *m, const pes6_vif_chunk *ch, uint32_t t1, int s) {
    memset(out, 0, 16 * sizeof *out);
    if (s < 0 || s >= ch->n1 + ch->n2 || !ch->bone_list) return;
    if (s < ch->n1) {
        const int b = ch->bone_list[s];
        if (b < 0 || b >= 19) return;                     /* la tabla 1 tiene 19 matrices */
        const float *src = (const float *)psp_mem_ptr(t1 + (uint32_t)b * 64u, 64);
        if (src) memcpy(out, src, 64);
        return;
    }
    const int j = ch->bone_list[s];
    if (j < 0 || j >= m->t2_count || !m->t2_local || !m->t2_pair) return;
    const int parent = m->t2_pair[j * 2 + 1];
    const float *p = parent >= 0 ? (const float *)psp_mem_ptr(t1 + (uint32_t)parent * 64u, 64) : NULL;
    if (p) mul44(out, m->t2_local + j * 16, p);
}

static int build(uint32_t node) {
    const pes6_vif_model *m = test_model();
    if (!m) return 0;
    const uint32_t anim = psp_read32(ANIM_GLOBAL);
    uint32_t t1 = anim ? psp_read32(anim) : psp_read32(RIG_STRUCT);
    const float *gb = NULL;
    int gn = pes6_ge_bones(&gb) + 1;              /* el bloque que el juego subio para esta primitiva */
    if (gn > 8) gn = 8;
    if (!gb || gn <= 1) { gb = NULL; gn = 0; }
    if (!t1 && !gb) return 0;
    body *b = &g_b[node % PS2_NODES];
    if (!b->built) {                                 /* tamaños del modelo: una vez por nodo */
        uint32_t nv = 0, nt = 0;
        for (int i = 0; i < m->nchunks; i++) { nv += (uint32_t)m->chunks[i].nverts; nt += (uint32_t)m->chunks[i].nrun_idx; }
        if (!nv || !nt) return 0;
        b->v = malloc(sizeof(float) * 8 * nv);
        b->idx = malloc(sizeof(uint32_t) * nt);
        if (!b->v || !b->idx) { free(b->v); free(b->idx); b->v = NULL; b->idx = NULL; return 0; }
        b->capv = nv; b->capt = nt; b->built = 1;
    }
    uint32_t vo = 0, io = 0;
    for (int ci = 0; ci < m->nchunks; ci++) {
        const pes6_vif_chunk *ch = &m->chunks[ci];
        if (vo + (uint32_t)ch->nverts > b->capv || io + (uint32_t)ch->nrun_idx > b->capt) break;
        float mat[64][16];
        memset(mat, 0, sizeof mat);                       /* lo no asignado no da basura */
        for (int s = 0; s < ch->n1 + ch->n2 && s < 64; s++) {
            if (gb && s < gn) {                    /* el bloque del GE: 4x3 con la traslacion en 9..11 */
                const float *g = gb + s * 12;
                memset(mat[s], 0, sizeof mat[s]);
                mat[s][0] = g[0]; mat[s][1] = g[1]; mat[s][2] = g[2];
                mat[s][4] = g[3]; mat[s][5] = g[4]; mat[s][6] = g[5];
                mat[s][8] = g[6]; mat[s][9] = g[7]; mat[s][10] = g[8];
                mat[s][12] = g[9]; mat[s][13] = g[10]; mat[s][14] = g[11]; mat[s][15] = 1.0f;
            } else {
                slot_matrix(mat[s], m, ch, t1, s);
            }
        }
        for (int vi = 0; vi < ch->nverts; vi++) {
            const pes6_vif_vert *v = &ch->verts[vi];
            const int gi = ch->vgroup ? ch->vgroup[vi] : -1;
            const pes6_vif_group *g = gi >= 0 ? &ch->groups[gi] : NULL;
            /* Las posiciones del modelo van en s16 como las de PSP: el juego las pasa a 1.0 con
             * /32768 antes de aplicar los huesos (vertex_transform; las matrices llevan escala). */
            const float vx = v->pos[0] / 32768.0f, vy = v->pos[1] / 32768.0f, vz = v->pos[2] / 32768.0f;
            const float mx = v->nrm[0] / 32767.0f, my = v->nrm[1] / 32767.0f, mz = v->nrm[2] / 32767.0f;
            float wsum = 0.0f;
            for (int k = 0; k < v->nw && k < PES6_VIF_MAX_W; k++) wsum += v->w[k];
            if (wsum <= 0.0f) wsum = 1.0f;
            float px = 0, py = 0, pz = 0, nx = 0, ny = 0, nz = 0;
            for (int k = 0; k < v->nw && k < PES6_VIF_MAX_W; k++) {
                if (!g) break;
                const int s = g->slots[k];
                if (s < 0 || s >= ch->n1 + ch->n2 || s >= 64) continue;   /* ranura fuera de la lista */
                const float w = (float)v->w[k] / wsum;
                const float *M = mat[s];
                /* vector fila: x' = x*M[0] + y*M[4] + z*M[8] + M[12] (FUN_089862cc empaqueta
                 * las columnas 0..2 de las 4 filas del 4x4 y el GE aplica B[0],B[3],B[6],B[9]). */
                px += w * (M[0] * vx + M[4] * vy + M[8] * vz + M[12]);
                py += w * (M[1] * vx + M[5] * vy + M[9] * vz + M[13]);
                pz += w * (M[2] * vx + M[6] * vy + M[10] * vz + M[14]);
                nx -= w * (M[0] * mx + M[4] * my + M[8] * mz);
                ny -= w * (M[1] * mx + M[5] * my + M[9] * mz);
                nz -= w * (M[2] * mx + M[6] * my + M[10] * mz);
            }
            const float nl = sqrtf(nx * nx + ny * ny + nz * nz);
            if (nl > 1e-6f) { nx /= nl; ny /= nl; nz /= nl; }
            float *o = b->v + (vo + (uint32_t)vi) * 8;
            o[0] = px; o[1] = py; o[2] = pz;
            o[3] = (float)v->uv[0] / 4096.0f; o[4] = (float)v->uv[1] / 4096.0f;
            o[5] = nx; o[6] = ny; o[7] = nz;
        }
        for (int r = 0; r < ch->nruns; r++) {
            const int nk = ch->run_idx ? ch->runs[r].count : 0;
            for (int k = 0; k < nk; k++)
                b->idx[io++] = vo + (uint32_t)ch->run_idx[ch->runs[r].first + k];
        }
        vo += (uint32_t)ch->nverts;
    }
    b->nv = vo; b->nt = io / 3;
    if (getenv("PES6_PS2POSE")) {
        static uint32_t lastbox;
        const uint32_t now = pes6_scene_frame();
        if (now - lastbox >= 60) {
            float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
            for (uint32_t i = 0; i < vo; i++) {
                const float *o = b->v + (size_t)i * 8;
                for (int k = 0; k < 3; k++) {
                    if (o[k] < lo[k]) lo[k] = o[k];
                    if (o[k] > hi[k]) hi[k] = o[k];
                }
            }
            lastbox = now;
            fprintf(stderr, "[ps2box] nodo %08X nv %u nt %u  x %.1f..%.1f  y %.1f..%.1f  z %.1f..%.1f\n",
                    node, vo, io / 3, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
        }
    }
    /* PES6_PS2POSE=1: una línea por segundo con la cadena del rig y el primer vértice de la malla, para
     * comparar la pose con lo que imprime [bone] (docs/48). */
    if (getenv("PES6_PS2POSE")) {
        static uint32_t last;
        const uint32_t now = pes6_scene_frame();
        if (now - last >= 60) {
            last = now;
            const pes6_vif_chunk *c0 = m->nchunks ? &m->chunks[0] : NULL;
            const pes6_vif_vert *v0 = c0 && c0->nverts ? &c0->verts[0] : NULL;
            const int gi0 = (c0 && c0->vgroup && v0) ? c0->vgroup[0] : -1;
            const pes6_vif_group *g0 = gi0 >= 0 ? &c0->groups[gi0] : NULL;
            fprintf(stderr, "[ps2pose] nodo %08X anim %08X t1 %08X t2 %08X huesos %u t1 %d t2 %d\n",
                    node, anim, t1, anim ? psp_read32(anim + 4) : 0, m->nchunks, c0 ? c0->n1 : 0, c0 ? c0->n2 : 0);
            if (v0)
                fprintf(stderr, "[ps2pose]   v0 addr %d local (%d %d %d) uv (%d %d) nw %d pesos %d %d %d %d slot %d %d %d %d -> mundo (%.1f %.1f %.1f)\n",
                        v0->addr, v0->pos[0], v0->pos[1], v0->pos[2], v0->uv[0], v0->uv[1], v0->nw,
                        v0->w[0], v0->w[1], v0->w[2], v0->w[3],
                        g0 ? g0->slots[0] : -1, g0 ? g0->slots[1] : -1, g0 ? g0->slots[2] : -1, g0 ? g0->slots[3] : -1,
                        b->v[0], b->v[1], b->v[2]);
                for (int k = 1; k < 4 && k < c0->nverts; k++)          /* 3 vertices mas, con su direccion */
                    fprintf(stderr, "[ps2pose]   v%d addr %d pos (%d %d %d) nrm (%d %d %d) uv (%d %d) w %d %d\n",
                            k, c0->verts[k].addr, c0->verts[k].pos[0], c0->verts[k].pos[1], c0->verts[k].pos[2],
                            c0->verts[k].nrm[0], c0->verts[k].nrm[1], c0->verts[k].nrm[2],
                            c0->verts[k].uv[0], c0->verts[k].uv[1], c0->verts[k].w[0], c0->verts[k].w[1]);
            if (c0 && c0->bone_list) {
                fprintf(stderr, "[ps2pose]   trozo0 n1 %d n2 %d lista:", c0->n1, c0->n2);
                for (int k = 0; k < c0->n1 + c0->n2; k++) fprintf(stderr, " %d", c0->bone_list[k]);
                fprintf(stderr, "\n");
                for (int s = 0; s < c0->n1 + c0->n2 && s < 8; s++) {
                    float mm[16];
                    if (gb && s < gn) {
                        const float *g = gb + s * 12;
                        memset(mm, 0, sizeof mm);
                        mm[0] = g[0]; mm[1] = g[1]; mm[2] = g[2];
                        mm[4] = g[3]; mm[5] = g[4]; mm[6] = g[5];
                        mm[8] = g[6]; mm[9] = g[7]; mm[10] = g[8];
                        mm[12] = g[9]; mm[13] = g[10]; mm[14] = g[11]; mm[15] = 1.0f;
                    }
                    else { slot_matrix(mm, m, c0, t1, s); }
                    if (s == 0 || s == 3) {          /* las dos ranuras del vertice 0, enteras */
                        fprintf(stderr, "[ps2pose]     ranura %d:", s);
                        for (int k = 0; k < 16; k++) fprintf(stderr, " %.2f", mm[k]);
                        fprintf(stderr, "\n");
                    } else
                        fprintf(stderr, "[ps2pose]     ranura %d traslacion (%.1f %.1f %.1f)\n", s, mm[12], mm[13], mm[14]);
                }
            }
            const float *r0 = (const float *)psp_mem_ptr(t1, 16);
            if (r0) fprintf(stderr, "[ps2pose]   rig0 traslacion (%.1f %.1f %.1f)\n", r0[12], r0[13], r0[14]);
        }
    }
    return b->nv > 0;
}

static const pes6_ge_mesh *hook(uint32_t texaddr, int w, int h) {
    const pes6_ge_mesh *prev = g_prev ? g_prev(texaddr, w, h) : NULL;
    if (prev) return prev;
    if (!on()) return NULL;
    /* Sólo el cuerpo: sus primitivas van con la textura del kit (el atlas de 256x128 en la PSP). El
     * hook se llama para TODA primitiva texturada (estadio, público…): sin este filtro el estadio se
     * dibujaba con la malla del cuerpo (la cámara aparecía dentro de la grada, informe del usuario). */
    if (w != 256 || h != 128) return NULL;
    /* Y solo si va con huesos: el estadio, el publico y los menus tambien usan texturas de
     * 256x128; sustituirlos dejaba el partido sin imagen (informe del usuario, 13/12). */
    if (!pes6_ge_skinned()) return NULL;
    const uint32_t node = pes6_ge_node();
    if (!build(node)) return NULL;
    static pes6_ge_mesh out[PS2_NODES];
    body *b = &g_b[node % PS2_NODES];
    const float *v[1] = { b->v };
    out[node % PS2_NODES].v = v[0];
    out[node % PS2_NODES].nv = b->nv;
    out[node % PS2_NODES].idx = b->idx;
    out[node % PS2_NODES].nt = b->nt;
    out[node % PS2_NODES].px = NULL;                 /* la textura del juego (atlas del kit) */
    out[node % PS2_NODES].scale = 1.0f;              /* ya esta en el espacio del mundo (el rig) */
    out[node % PS2_NODES].tw = out[node % PS2_NODES].th = 0;
    return &out[node % PS2_NODES];
}

void pes6_ps2body_init(void) {
    if (!on()) return;
    g_prev = pes6_ge_mesh_current();
    pes6_ge_set_mesh(hook);
    fprintf(stderr, "[ps2body] cuerpos PS2 con la animacion del juego (modelo 0)\n");
}
