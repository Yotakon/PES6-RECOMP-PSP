/* chara_feet.c -- captura de tobillos para fintas (ver chara_feet.h).
 * Matrices en mundo PSP: node_matrix * BONE12/13 de la instancia (instance+0x1c es el numero
 * de huesos, no un puntero); el rig vivo de RIG_STRUCT no se usa aqui. */
#include "chara_feet.h"
#include "pes6_game.h"

#include <psprecomp/mem.h>

#include <string.h>

static void cf_mat4_mul_col(float out[16], const float A[16], const float B[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) sum += A[k * 4 + r] * B[c * 4 + k];
            out[c * 4 + r] = sum;
        }
}

static float g_feet[PES6_CHARAS][2][16];

int pes6_chara_feet(int i, float out[2][16]) {
    if (i < 0 || i >= PES6_CHARAS || g_feet[i][0][15] == 0.0f) return 0;
    memcpy(out, g_feet[i], sizeof g_feet[i]);
    return 1;
}

void pes6_chara_feet_capture(uint32_t node, uint32_t instance, uint32_t matrix) {
    if (!matrix) return;
    const uint32_t scene = pes6_scene();
    if (scene != PES6_SCENE_MATCH && scene != PES6_SCENE_TRAINING && scene != PES6_SCENE_WIRELESS) return;
    int idx = -1;
    for (int i = 0; i < PES6_CHARAS; i++)
        if (pes6_chara_render_node(i) == node) { idx = i; break; }
    if (idx < 0) return;
    const float *nm = (const float *)psp_mem_ptr(matrix, 64);
    if (!nm) return;
    /* Los huesos de la instancia propia (+0x1c) dan las botas donde estan en el campo. */
    const uint32_t own = instance ? psp_read32(instance + 0x1cu) : 0u;
    const float *f12 = own ? (const float *)psp_mem_ptr(own + 12u * 64u, 64) : NULL;
    const float *f13 = own ? (const float *)psp_mem_ptr(own + 13u * 64u, 64) : NULL;
    if (f12 && f13) { cf_mat4_mul_col(g_feet[idx][0], nm, f12); cf_mat4_mul_col(g_feet[idx][1], nm, f13); }
}
