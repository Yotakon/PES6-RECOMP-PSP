/* Registro del plugin. En la PSP escribe en log.txt junto al plugin (si log=1 en la configuración);
 * en las pruebas de escritorio, en stderr. */
#ifndef PES6_LOG_H
#define PES6_LOG_H

void plog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
