/* El comentarista dentro de la app: abre PES6Recomp/assets/comm/s_sound.afs y commentary.ps2 (archivos del usuario) y corre el director
 * una vez por vblank. Sin esos dos archivos no hace nada. */
#ifndef PES6_COMM_GAME_H
#define PES6_COMM_GAME_H

/* Audio > Idioma de comentarios. Antes de pes6_comm_init. */
void pes6_comm_set_enabled(int on);
void pes6_comm_init(const char *io_root);

#endif
