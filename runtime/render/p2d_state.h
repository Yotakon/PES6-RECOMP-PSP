/* Estado de pixel del GE que consume shaders/p2d.frag (sin dependencias: lo usa tambien ge.c). */
#ifndef PES6_P2D_STATE_H
#define PES6_P2D_STATE_H
#include <stdint.h>
typedef struct {
    uint32_t textured, tex_func, tex_alpha, env;
    uint32_t atest, atest_func, atest_ref, atest_mask;
    uint32_t blend, blend_a, blend_b, blend_eq;
    uint32_t fix_a, fix_b, write_mask, fmt;
    uint32_t dmx[4];                     /* filas de tramado; bit 16 = activo */
    /* [0] ancho | alto << 16 del nivel 0; [1] P2D_*; [2] niveles | sesgo de LOD (1/16) << 8;
     * [3] color de niebla. La textura lleva los niveles apilados de arriba abajo. */
    uint32_t tp[4];
} render_p2d_state;

enum { P2D_LINEAR = 1, P2D_MIN_LINEAR = 2, P2D_CLAMP_U = 4, P2D_CLAMP_V = 8, P2D_MIP_LINEAR = 16,
       P2D_LOD_FIXED = 32, P2D_FOG = 64,
       P2D_KEEP_ALPHA = 128,             /* opaco: se escribe solo RGB y el alfa (stencil) queda */
       P2D_HW_BLEND = 256 };             /* alfa de la fuente mezclada por la GPU (partido) */
#endif
