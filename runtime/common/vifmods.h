/* PES6PORT — modelos VIF de PS2 que viajan en los mods (solo lectura al cargar).
 *
 * Convencion: <mods>/<id>/models/<nombre>.vif (o .bin) es un bloque de modelo de
 * PS2 tal cual (03 00 FF FF, LOD alto). Al arrancar se leen y se dejan contados
 * en el log; el dibujo (mapear huesos y sustituir en el GE) es el paso siguiente.
 * PES6_VIF=<fichero> lee ese fichero ademas de lo que haya en los mods.
 */
#ifndef PES6_VIFMODS_H
#define PES6_VIFMODS_H

#include "vif.h"

/* Recorre los modelos de cada mod (<mods>/<id>/models/*.vif y .bin) y PES6_VIF.
 * Devuelve cuantos cargo. */
int pes6_vif_scan(const char *mods);

/* Carga un unico fichero (tambien sirve para pruebas). 0 = bien. */
int pes6_vif_load_file(const char *path);

/* El bloque 1 del mismo fichero (el nivel que comparte piezas con la PSP), o NULL. */
const pes6_vif_model *pes6_vif_model_lod1(int i);

/* Los modelos que quedaron cargados (hasta 8) y su nombre de fichero, para dibujarlos. */
int pes6_vif_model_count(void);
const pes6_vif_model *pes6_vif_model_get(int i, const char **name);

#endif
