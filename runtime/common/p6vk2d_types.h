/* Tipos de la capa 2D de P6VK, sin depender de runtime/render (los usa ge.c). */
#ifndef PES6_P6VK2D_TYPES_H
#define PES6_P6VK2D_TYPES_H
#include "../render/p2d_state.h"

typedef struct {
    float x, y, u, v;            /* pixeles PSP (480x272) y texeles del nivel 0 */
    float z;                     /* profundidad GE 0..65535 */
    uint32_t col;                /* 0xAABBGGRR */
    float iw;                    /* 1/w (1 en through) */
    float fog;                   /* 1 = sin niebla */
} pes6_p6vk2d_vert;

typedef struct {
    uint64_t tex_key;            /* 0 = sin textura */
    int through;                 /* 2D ya en pantalla (reglas de pantalla ancha) */
    int zfunc, zwrite;           /* prueba de profundidad del GE (1 = siempre) */
    int sx0, sy0, sx1, sy1;      /* recorte inclusivo en pixeles PSP */
    render_p2d_state gs;         /* etapa de pixel */
} pes6_p6vk2d_state;

#endif
