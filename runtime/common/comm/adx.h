/* Decodificador ADX de CRI (tipo 3, 4 bits, bloques de 18 bytes) en flujo: lee del archivo a
 * trozos y entrega PCM de 16 bits en mono, sin cargar el clip entero en memoria. Los clips
 * estéreo se mezclan a mono. */
#ifndef PES6_ADX_H
#define PES6_ADX_H

#include <stdint.h>
#include <stdio.h>

#define ADX_READ_BUF 2304   /* múltiplo de 18 y de 36: un bloque nunca queda partido entre dos lecturas */

typedef struct {
    FILE *f;
    uint32_t next;            /* siguiente byte a leer del archivo */
    uint32_t end;             /* fin del clip en el archivo */
    uint32_t rate;            /* Hz */
    uint32_t total;           /* muestras en total según la cabecera */
    uint32_t produced;        /* muestras ya entregadas */
    int ch;
    int c1, c2;               /* coeficientes de predicción */
    int h1[2], h2[2];         /* historia del predictor por canal */
    uint8_t buf[ADX_READ_BUF];
    uint32_t buf_n, buf_i;    /* bytes válidos y posición dentro de buf */
    int16_t pcm[32];          /* el último bloque descodificado */
    int pcm_n, pcm_i;
    int done;
} adx_stream;

/* Abre el clip que está en [offset, offset + size) de f. 0 si es un ADX que sabemos leer. */
int adx_open(adx_stream *s, FILE *f, uint32_t offset, uint32_t size);
/* Entrega hasta n muestras; devuelve cuántas (0 al terminar el clip). */
int adx_read(adx_stream *s, int16_t *out, int n);

#endif
