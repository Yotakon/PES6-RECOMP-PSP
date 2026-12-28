/* PES6PORT — capa 2D de P6VK: las primitivas "through" del juego (marcador, reloj, radar,
 * nombres, menus de pausa) dibujadas por runtime/render sobre el 3D (docs/92).
 * Todo corre en el hilo del GE, en serie con las listas. */
#ifndef PES6_P6VK2D_H
#define PES6_P6VK2D_H

#include <stdint.h>
#include "render.h"
#include "p6vk2d_types.h"

/* 1 si la textura `key` aun no esta: hay que decodificarla y entregarla con _texture. */
int pes6_p6vk2d_need_texture(uint64_t key);
void pes6_p6vk2d_texture(uint64_t key, const uint32_t *abgr, int w, int h);
/* Borrado de color del bufer `fb` (direccion VRAM): empieza su lista 2D. */
void pes6_p6vk2d_clear(uint32_t fb);
void pes6_p6vk2d_bad(uint32_t fb);       /* este cuadro tiene algo sin soporte */
int pes6_p6vk2d_complete(uint32_t fb);   /* 1: la lista tiene la pantalla entera */
/* `v` son triangulos sueltos (nv multiplo de 3). */
void pes6_p6vk2d_prim(uint32_t fb, const pes6_p6vk2d_state *st, const pes6_p6vk2d_vert *v, uint32_t nv);
/* Entrega al motor la lista 2D del bufer mostrado; `wide` es el ancho del cuadro en pixeles PSP. */
int pes6_p6vk2d_submit(render_engine *e, uint32_t fb, int wide);
/* Suelta las texturas del motor antes de destruirlo. */
void pes6_p6vk2d_release(render_engine *e);

#endif
