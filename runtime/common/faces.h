/* PES6PORT — players' own faces (docs/28 §5). */
#ifndef PES6_FACES_H
#define PES6_FACES_H

void pes6_faces_init(void);
/* db_id del jugador cuya cabeza/cara se esta dibujando en el GE, o -1. */
int pes6_faces_current(void);
/* db_id del jugador cuyo modelo se esta dibujando (aunque no tenga cabeza P6M), o -1. */
int pes6_faces_player(void);

#endif
