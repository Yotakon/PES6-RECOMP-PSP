/* PES6PORT -- playerlist.txt (docs/45): "ID : nombre" de los 4783 jugadores, en <raiz>/config/playerlist.txt. Sirve de guia
 * para saber el ID de un jugador y para que los map.txt de caras, pelo y botines acepten el nombre en vez del ID. */
#ifndef PES6_PLAYERLIST_H
#define PES6_PLAYERLIST_H
/* Escribe <raiz>/config/playerlist.txt si no existe (migra el de <raiz>/mods). */
void pes6_playerlist_init(const char *root);
/* El primer campo de una linea de map.txt (ID o nombre, hasta la coma): su ID, o -1. *end queda tras el campo. */
int pes6_playerlist_field(const char *p, const char **end);
/* Una linea de map.txt `<ID o nombre>,"archivo"` (o sin comillas): 1 si la entiende. */
int pes6_playerlist_line(const char *line, int *id, char *name, unsigned cap);
#endif
