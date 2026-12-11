/* PES6PORT — PNG (8 bits) a texels del GE (ver png.c). */
#ifndef PES6_PNG_H
#define PES6_PNG_H

#include <stdint.h>

/* Carga un PNG y devuelve W*H texels 0xAABBGGRR (RGBA), o NULL. */
uint32_t *pes6_png_load(const char *path, int *w, int *h);

#endif
