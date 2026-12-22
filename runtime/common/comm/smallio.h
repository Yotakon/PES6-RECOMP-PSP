/* fopen con un búfer pequeño. En la PSP, newlib dimensiona el búfer de un FILE con el st_blksize del archivo y reserva
 * unos 128 KB por cada archivo abierto. El juego deja casi toda la RAM ocupada y con otros plugins (pes6_kitserver) esa
 * reserva basta para que el juego no arranque (ver docs/compatibilidad-kitserver.md). */
#ifndef PES6_SMALLIO_H
#define PES6_SMALLIO_H

#include <stdio.h>

static inline FILE *pes6_fopen(const char *path, const char *mode, size_t bufsize) {
    FILE *f = fopen(path, mode);
    if (f) setvbuf(f, NULL, _IOFBF, bufsize);
    return f;
}

#endif
