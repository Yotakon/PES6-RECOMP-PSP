/* El banco de voces: un AFS de PES 6 de PS2 ("AFS\0", u32 nº de clips, nº x (offset, tamaño))
 * con un clip ADX por entrada. Solo se guarda el directorio; el audio se lee del archivo al
 * reproducir. */
#ifndef PES6_BANK_H
#define PES6_BANK_H

#include <stdint.h>
#include <stdio.h>

typedef struct {
    FILE *f;
    uint32_t count;
    uint32_t *tab;        /* offset, tamaño por clip */
} bank_t;

int bank_open(bank_t *b, const char *path);   /* 0 si es un AFS válido */
void bank_close(bank_t *b);
static inline uint32_t bank_size(const bank_t *b, uint32_t clip) { return clip < b->count ? b->tab[clip * 2 + 1] : 0; }
static inline uint32_t bank_offset(const bank_t *b, uint32_t clip) { return clip < b->count ? b->tab[clip * 2] : 0; }
/* Duración aproximada de un clip en vblanks (60 por segundo), por su tamaño: ADX mono de 24 kHz
 * son 13,5 KB por segundo. */
static inline uint32_t bank_vblanks(const bank_t *b, uint32_t clip) { return (uint32_t)((uint64_t)bank_size(b, clip) * 60u / 13500u); }

#endif
