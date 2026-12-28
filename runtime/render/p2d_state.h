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

/* Geometria para la GPU: el vertice en espacio del modelo (shaders/p2d_xf.vert lo transforma e
 * ilumina) y el bloque del dibujo (DrawData de ge.c, 256 floats) seguido de dos vec4: viewport
 * (escala x, centro x - 240, escala y, centro y) y (escala z / 65535, centro z / 65535, medio ancho). */
typedef struct {
    float pos[3];
    float uv[2];                         /* texeles del nivel 0 */
    uint32_t col;                        /* 0xAABBGGRR */
    uint8_t wt[8];                       /* pesos, w * 128 */
    int16_t nrm[4];
} render_p2d_xvert;
#define P2D_XF_FLOATS 264
#define P2D_MAXXV     (1u << 19)         /* vertices, indices y bloques por cuadro */
#define P2D_MAXXI     (1u << 20)
#define P2D_MAXBLK    8192u
#define P2D_XF_STRIDE 1280u              /* bloque en la GPU: multiplo de 256 */
#define P2D_XF_HALF   262                /* lo pone p6vk2d.c al enviar */

enum { P2D_LINEAR = 1, P2D_MIN_LINEAR = 2, P2D_CLAMP_U = 4, P2D_CLAMP_V = 8, P2D_MIP_LINEAR = 16,
       P2D_LOD_FIXED = 32, P2D_FOG = 64,
       P2D_KEEP_ALPHA = 128,             /* opaco: se escribe solo RGB y el alfa (stencil) queda */
       P2D_HW_BLEND = 256 };             /* alfa de la fuente mezclada por la GPU (partido) */
#endif
