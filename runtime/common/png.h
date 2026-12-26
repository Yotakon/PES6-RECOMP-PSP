/* PES6PORT — PNG decoding for the mods' images (docs/45).
 *
 * The mods bring PNGs (kits, minikits), as Kitserver 6 does: the texture files of a kit are
 * all.png/shirt.png in the GDB, and the port must read them itself (docs/45). Only what kit
 * images use is supported: 8-bit grey/RGB/palette/RGBA, no interlace, and the usual filters.
 * 16-bit images are refused (any image editor saves 8-bit). */
#ifndef PES6_PNG_H
#define PES6_PNG_H

#include <stddef.h>
#include <stdint.h>

/* File -> w*h texels, 0xAABBGGRR (the GE's order: red in the low byte), row 0 first.
 * NULL if it cannot be read or decoded ("why" goes to stderr). */
uint32_t *pes6_png_load(const char *path, int *w, int *h);
uint32_t *pes6_png_load_mem(const uint8_t *data, size_t len, int *w, int *h);

/* The same; for a palette PNG, *index is also its w*h palette indices (free() it) and `palette`
 * its 256 colours, else *index is NULL. */
uint32_t *pes6_png_load_indexed(const char *path, int *w, int *h, uint8_t **index, uint32_t palette[256]);
uint32_t *pes6_png_load_indexed_mem(const uint8_t *data, size_t len, int *ow, int *oh,
                                    uint8_t **index, uint32_t palette[256]);

/* Guarda una imagen RGBA (0xAABBGGRR por texel) como PNG de 8 bits sin entrelazar. 0 = bien. */
int pes6_png_save(const char *path, const uint32_t *px, int w, int h);
/* La misma imagen PNG en memoria (malloc en *out, libre con free); 0 = bien. */
int pes6_png_encode(const uint32_t *px, int w, int h, uint8_t **out, size_t *outlen);

/* An image in memory, already RGBA. */
typedef struct { int w, h; uint32_t *px; } pes6_img;

/* Copy `src` into `dst` with `dw` x `dh` texels: box average when both axes shrink by a whole
 * factor (2 for the 512x256 kits of Kitserver, 4 for HD ones), nearest otherwise. 0 if it cannot. */
int pes6_img_resize(const pes6_img *src, pes6_img *dst, int dw, int dh);

#endif
