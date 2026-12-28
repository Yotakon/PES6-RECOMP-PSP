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
} render_p2d_state;
#endif
