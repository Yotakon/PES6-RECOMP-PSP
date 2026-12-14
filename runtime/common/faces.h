/* PES6PORT — players' own faces (docs/28 §5). */
#ifndef PES6_FACES_H
#define PES6_FACES_H

void pes6_faces_init(void);

/* 1 while scene 4 is drawing a player model: the strip selection screen draws the two teams'
 * players (docs/45). The ball preview is drawn there, as Kitserver does on the PC. */
int pes6_faces_menu_model(void);

/* 1 si el jugador lleva pelo propio (mods/hair): el del juego no se debe cargar (kserv.c). */
int pes6_faces_own_hair(int id);

#endif
