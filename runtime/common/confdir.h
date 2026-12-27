/* PES6PORT -- archivos de configuracion del jugador en <raiz>/config.
 * net_id, ml_curves.bin, inner.txt y playerlist.txt viven juntos en esa carpeta. */
#ifndef PES6_CONFDIR_H
#define PES6_CONFDIR_H

#include <stddef.h>

/* Escribe en `out` la ruta <root>/config/<name> (root "." si viene vacio) y crea la carpeta. */
void pes6_config_path(char *out, size_t n, const char *root, const char *name);
/* Si <root>/config/<name> no existe y <root>/<old_rel> si, mueve el archivo a config.
 * Devuelve 1 si lo movio. */
int pes6_config_move_old(const char *root, const char *name, const char *old_rel);

#endif
