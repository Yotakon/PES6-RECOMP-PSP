/* PES6PORT — controlador del 3D con el motor propio P6VK (Vulkan) para los hosts.
 * Sustituye solo la salida 3D del partido (la capa 2D queda para la fase siguiente);
 * el puente usa las capturas debiles de ge.c/faces.c/p6mbody.c y el estadio P6M. */
#ifndef PES6_P6VK3D_H
#define PES6_P6VK3D_H

#include <stdint.h>

/* root: carpeta con assets/stadiums*.p6pak|stadiums y assets/bodies. */
void pes6_p6vk3d_init(const char *root);
/* Prepara/libera el motor Vulkan y el puente. */
void pes6_p6vk3d_shutdown(void);
/* Si el cuadro tiene escena 3D activa, la dibuja y devuelve su RGBA8 (alto primero). */
const uint8_t *pes6_p6vk3d_render(uint32_t fb, int *w, int *h);
/* 1 mientras el GE debe callar su rasterizado 3D (el cuadro lo presenta P6VK). */
int pes6_p6vk3d_owns3d(void);

#endif
