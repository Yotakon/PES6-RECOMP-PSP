#ifndef PES6_BALLS_H
#define PES6_BALLS_H

#include <stdint.h>
/* Balones: assets nativos <raiz>/assets/balls/<nombre>.p6m (sin map.txt) y, como respaldo, el mapa
 * de Kitserver 6 de mods/balls/map.txt ("name","model","texture"). El elegido se sirve para todos
 * los balones del juego. `root` es la carpeta mods (la que contiene balls/). */
void pes6_balls_init(const char *root);

/* The ball of the map: its name (for the label of the strip screen), NULL without a map. */
const char *pes6_balls_name(void);      /* NULL: the game's own */
int pes6_balls_count(void);
void pes6_balls_step(int dir);
/* From the menus: serves the chosen ball if it changed. */
void pes6_balls_apply(void);

/* Ruta del P6M del balon elegido (assets/balls o map.txt), o NULL si no es un P6M. */
const char *pes6_balls_p6m_path(void);
/* A line in <mods>/balls_log.txt (why the ball did or did not draw). */
void pes6_balls_debug(const char *line);
#endif
