/* PES6PORT -- conversion de assets nativos (menu Datos > Conversion).
 *
 * Un trabajo que avanza por pasos (uno por cuadro del menu) para dibujar una barra
 * de progreso: caras/pelos .bin de PC a P6M1, balones .bin de PC a P6M1 y
 * estadios de PS2 (0_text.afs o ISO de PS2) a stad1_main.bin de PSP. */
#ifndef PES6_ASSETCONV_H
#define PES6_ASSETCONV_H

#include <stddef.h>
#include <stdint.h>

enum { PES6_CONV_PCFACE = 0, PES6_CONV_PCBALL, PES6_CONV_PS2STAD, PES6_CONV_COUNT };

typedef struct pes6_conv_job pes6_conv_job;

/* Empieza un trabajo; devuelve NULL y escribe el motivo en err. `in_dir` y `out_dir` son
 * carpetas (la de entrada se lee, la de salida se crea si hace falta). */
pes6_conv_job *pes6_conv_start(int type, const char *in_dir, const char *out_dir, char *err, size_t errlen);

/* Avanza un paso: 0 sigue, 1 terminado, -1 error fatal. */
int pes6_conv_step(pes6_conv_job *j);

/* Estado para la barra de progreso y el mensaje de la ultima operacion. */
void pes6_conv_status(const pes6_conv_job *j, int *done, int *total, int *failed, const char **msg);

void pes6_conv_free(pes6_conv_job *j);

/* Fuente de 0_text.afs de PS2 (fichero AFS o ISO PS2), compartida con stadiums.c. */
typedef struct pes6_ps2src pes6_ps2src;
/* `where` puede ser una carpeta (busca 0_text.afs/ISO PS2) o un archivo. Devuelve 1 AFS, 2 ISO, 0 error. */
int pes6_ps2src_find(const char *where, char *path, size_t cap, char *err, size_t errlen);
pes6_ps2src *pes6_ps2src_open(const char *path, char *err, size_t errlen);
int pes6_ps2src_entry(const pes6_ps2src *s, uint32_t idx, uint8_t **out, size_t *outlen);
void pes6_ps2src_close(pes6_ps2src *s);
/* Convierte un estadio PS2 (grupo `base` de 11 entradas) a stad1_main.bin de PSP. */
uint8_t *pes6_ps2stad_from_source(pes6_ps2src *s, uint32_t base, const uint8_t *tmpl, size_t tmpl_len,
                                  size_t *outlen, char *err, size_t errlen);
const char *pes6_ps2stad_name(int stadium);
uint32_t pes6_ps2stad_group(int stadium);

#endif
