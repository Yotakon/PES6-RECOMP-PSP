/* PES6PORT -- conversion de assets nativos (menu Datos > Conversion).
 *
 * Un trabajo que avanza por pasos (uno por cuadro del menu) para dibujar una barra
 * de progreso: caras/pelos .bin de PC, balones .bin de PC y caras PES 2019/2020/2021
 * (FMDL+FTEX+face_diff) a P6M (formato unico). */
#ifndef PES6_ASSETCONV_H
#define PES6_ASSETCONV_H

#include <stddef.h>
#include <stdint.h>

enum { PES6_CONV_PCFACE = 0, PES6_CONV_PCBALL, PES6_CONV_PES2021, PES6_CONV_COUNT };

typedef struct pes6_conv_job pes6_conv_job;

/* Empieza un trabajo; devuelve NULL y escribe el motivo en err. `in_dir` y `out_dir` son
 * carpetas (la de entrada se lee, la de salida se crea si hace falta). */
pes6_conv_job *pes6_conv_start(int type, const char *in_dir, const char *out_dir,
                              int skin_tone, int eye_color, char *err, size_t errlen);

/* Avanza un paso: 0 sigue, 1 terminado, -1 error fatal. */
int pes6_conv_step(pes6_conv_job *j);

/* Estado para la barra de progreso y el mensaje de la ultima operacion. */
void pes6_conv_status(const pes6_conv_job *j, int *done, int *total, int *failed, const char **msg);

void pes6_conv_free(pes6_conv_job *j);

#endif
