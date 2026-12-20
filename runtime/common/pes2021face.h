/* PES6PORT — conversor nativo de caras PES 2019/2020/2021 (FMDL/FTEX) a P6M de cabeza.
 * Equivale al flujo de tools/cara/pes2021_a_cara.py con las opciones de color de piel y ojo. */
#ifndef PES6_PES2021FACE_H
#define PES6_PES2021FACE_H

#include <stddef.h>

typedef struct {
    int skin_tone;      /* -1 = sin cambio; 0 blanca, 1 triguena, 2 morena, 3 negra */
    int eye_color;      /* 0..10 = eye_color_sub_XX de dt00; <0 = sin colorizar */
} pes2021face_opts;

/* Convierte la cara de mod_root (face_high.fmdl + hair_high.fmdl + FTEX + oral/face_diff)
 * en out_file (.p6m FULL). dt00_path es dt00_x64.cpk (si NULL se busca en mod_root y rutas
 * conocidas). Devuelve 0 bien, -1 error con motivo en err. */
int pes6_pes2021face_convert_mod(const char *mod_root, const char *out_file,
                                 const char *dt00_path, const pes2021face_opts *opts,
                                 char *err, size_t errlen);

#endif
