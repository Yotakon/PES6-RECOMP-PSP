/* PES6PORT — controlador de P6VK, el motor grafico propio (Vulkan), para los hosts. */
#ifndef PES6_P6VK3D_H
#define PES6_P6VK3D_H

#include <stdint.h>

/* root: carpeta con assets/stadiums*.p6pak|stadiums y assets/bodies. */
void pes6_p6vk3d_init(const char *root);
/* Prepara/libera el motor Vulkan y el puente. */
void pes6_p6vk3d_shutdown(void);
/* Dibuja el cuadro del framebuffer fb y devuelve su RGBA8 (alto primero); NULL: lo presenta el GE. */
unsigned long long pes6_p6vk3d_image(void);     /* VkImage del ultimo cuadro, o 0 */
const uint8_t *pes6_p6vk3d_render(uint32_t fb, int *w, int *h);
/* 1: P6VK dibuja lo que manda el juego (ge.c le pasa los triangulos y no rasteriza). */
int pes6_p6vk3d_stream(void);
/* 1: con P6VK se carga solo el juego original (sin estadios, cuerpos, caras, balones ni kits
 * anadidos) mientras el motor no lo dibuje bien entero. PES6_P6VK_MODS=1 los carga. */
int pes6_p6vk3d_base_game(void);
int pes6_p6vk3d_view_wide(void);         /* ancho en pixeles PSP (16:9) */
/* 1: modo de assets nuevos con el 3D del partido reconstruido por el puente. */
int pes6_p6vk3d_owns3d(void);

#endif
