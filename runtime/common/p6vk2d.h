/* PES6PORT — capa 2D de P6VK: las primitivas "through" del GE, dibujadas por P6VK con la misma
 * etapa de pixel (runtime/render/shaders/p2d.frag). */
#ifndef PES6_P6VK2D_H
#define PES6_P6VK2D_H
#include "p6vk2d_types.h"
#include "render.h"

int pes6_p6vk2d_need_texture(uint64_t key);
void pes6_p6vk2d_texture(uint64_t key, const uint32_t *abgr, int w, int h);
void pes6_p6vk2d_prim(uint32_t fb, const pes6_p6vk2d_state *st, const pes6_p6vk2d_vert *v, uint32_t nv);
/* La misma primitiva con vertices en espacio del modelo: block son P2D_XF_FLOATS (ver p2d_state.h).
 * Solo para estados que no leen el destino (sin mezcla o con la de la GPU). */
void pes6_p6vk2d_prim_xf(uint32_t fb, const pes6_p6vk2d_state *st, const render_p2d_xvert *v, uint32_t nv,
                         const uint32_t *idx, uint32_t ni, const float *block);
int pes6_p6vk2d_hw_blend(void);                 /* 1: en partido la mezcla la hace la GPU */
int pes6_p6vk2d_texture_opaque(uint64_t key);   /* 1: todos los texeles (y niveles) con alfa 255 */
void pes6_p6vk2d_clear(uint32_t fb);     /* lo anterior de este framebuffer queda tapado */
void pes6_p6vk2d_reset(void);            /* cambia el modo (menu / partido): listas vacias */
/* Prepara los lotes del framebuffer fb. keep = 1 (menus): van sobre el contenido guardado del
 * framebuffer y la lista se consume; keep = 0 (partido): encima de la escena, la lista sigue.
 * Devuelve 0 si no hay nada de ese framebuffer (ni nuevo ni guardado). */
int pes6_p6vk2d_submit(render_engine *e, uint32_t fb, int wide, int keep, int match);
void pes6_p6vk2d_release(render_engine *e);
#endif
