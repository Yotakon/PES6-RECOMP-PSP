/* Tipos de la capa 2D de P6VK, sin depender de runtime/render (los usa ge.c). */
#ifndef PES6_P6VK2D_TYPES_H
#define PES6_P6VK2D_TYPES_H
#include <stdint.h>

typedef struct {
    float x, y, u, v;            /* pixeles PSP (480x272) y UV normalizada */
    float z;                     /* profundidad GE 0..65535 (solo con depth) */
    uint32_t col;                /* 0xAABBGGRR */
} pes6_p6vk2d_vert;

typedef struct {
    uint64_t tex_key;            /* 0 = sin textura */
    int linear, clamp_u, clamp_v;
    int depth;                   /* 1: prueba GEQUAL y escritura en el Z-buffer (menus) */
    int sx0, sy0, sx1, sy1;      /* recorte inclusivo en pixeles PSP */
} pes6_p6vk2d_state;

#endif
