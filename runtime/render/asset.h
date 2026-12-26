/* PES6PORT — carga de P6M/P6PAK para el motor propio. */
#ifndef PES6_RENDER_ASSET_H
#define PES6_RENDER_ASSET_H

#include <stddef.h>
#include "p6m.h"

/* path: .p6m suelto o .p6pak v1. entry_id < 0 elige la primera entrada type=2 MESH;
 * >= 0 busca esa id de entrada. Devuelve 0 o -1 con el motivo en err. */
int render_asset_load_p6m(const char *path, long entry_id, p6m_model *m, char *err, size_t errlen);

#endif
