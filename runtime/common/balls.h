#ifndef PES6_BALLS_H
#define PES6_BALLS_H

#include <stdint.h>
/* Balones: solo assets nativos <raiz>/assets/balls/<nombre>.p6m (P6M con textura embebida, sin
 * map.txt ni PNG). El elegido se sirve para todos los balones del juego. `root` es la carpeta
 * mods (o la raiz si no termina en /mods); de ahi se deriva <raiz>/assets/balls. */
void pes6_balls_init(const char *root);

/* Nombre del balon elegido (para la pantalla de seleccion), NULL si son los del juego. */
const char *pes6_balls_name(void);      /* NULL: the game's own */
int pes6_balls_count(void);
void pes6_balls_step(int dir);
/* From the menus: serves the chosen ball if it changed. */
void pes6_balls_apply(void);

/* Ruta del P6M del balon elegido (assets/balls), o NULL si no hay. */
const char *pes6_balls_p6m_path(void);
/* Linea de diagnostico del modulo (va a stderr/pes6.log). */
void pes6_balls_debug(const char *line);
#endif
