/* Capa 2D de P6VK en el motor (incluido por render.h): el estado de pixel del GE por lote. */
#include "p2d_state.h"

typedef struct {
    float x, y, z, w;                    /* recorte antes de multiplicar por w; z = 1 - zGE/65535 */
    float u, v;                          /* texeles del nivel 0 */
    float fog;                           /* 1 = sin niebla */
    uint32_t col;                        /* 0xAABBGGRR */
} render_p2d_vertex;

typedef struct {
    const render_p2d_vertex *verts;
    uint32_t count;
    const render_texture *tex;
    int zfunc, zwrite;                   /* prueba del GE (0..7; 1 = siempre) y escritura */
    int sc_x, sc_y, sc_w, sc_h;
    render_p2d_state st;
    int barrier;                         /* 1: lee algo escrito desde la ultima barrera */
    /* Geometria para la GPU (xv != NULL): count indices en idx sobre nxv vertices; verts no se usa. */
    const render_p2d_xvert *xv;
    uint32_t nxv;
    const uint32_t *idx;
    const float *block;                  /* P2D_XF_FLOATS */
} render_p2d_batch;

/* Lotes 2D de los siguientes cuadros, en orden; dentro de un lote no hay triangulos que se pisen.
 * slot < 0: encima de lo que dibuje el cuadro. slot 0..3: sobre el contenido que ese framebuffer
 * PSP tenia (se conserva entre cuadros, como la VRAM), tambien con n = 0. wide_pad: margen lateral en pixeles PSP. */
void render_engine_set_p2d(render_engine *e, const render_p2d_batch *b, uint32_t n, int slot,
                           float wide_pad);
int render_engine_p2d_ready(const render_engine *e, int slot);   /* 1: el slot ya tiene contenido */
