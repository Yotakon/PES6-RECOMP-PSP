#ifndef PES6_PROF_H
#define PES6_PROF_H
void pes6_prof_init(void);
void pes6_prof_thread(void);             /* cada hilo que se quiera medir, despues de init */
void pes6_prof_tick(int in_match);      /* cada ~5 s desde el hilo del juego */
#endif
