/* PES6PORT — FTEX de PES 2019/2020/2021 (DXT1/DXT5/BC7) y retoques de color de cara.
 * Equivalente C de tools/cara/ftex_png.py, coloriza_ojos() y tono_piel.py. */
#ifndef PES6_PES2021_FTEX_H
#define PES6_PES2021_FTEX_H

#include <stddef.h>
#include <stdint.h>

typedef struct { int w, h; uint8_t *rgba; } p21_image;

void p21_image_free(p21_image *im);
/* Carga el mip 0 de un FTEX (memoria o archivo). *bc7_troceado = 1 si es BC7 de PES 2020. */
int p21_ftex_load_mem(const uint8_t *d, size_t len, p21_image *im, int *bc7_troceado,
                      char *err, size_t errlen);
int p21_ftex_load_file(const char *path, p21_image *im, int *bc7_troceado, char *err, size_t errlen);
/* Reduce a <= max_side con filtro Lanczos (solo si hace falta). */
int p21_image_limit(p21_image *im, int max_side);
/* Compone eye_color_sub_XX sobre la esclera neutra (disco de iris r 0..0.53). */
void p21_coloriza_ojos(p21_image *base, const p21_image *color);
/* Recolorea SOLO la piel al tono PES 6 0..3 (misma mascara HSV que tono_piel.py). */
int p21_aplica_tono_piel(p21_image *im, int tono);
/* Fuerza alfa 255 (material de piel opaco). */
void p21_image_putalpha255(p21_image *im);

#endif
