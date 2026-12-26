/* PES6PORT -- importador nativo de GDB/boots a assets/boots.p6pak (Datos > Importar botines).
 *
 * Lee una carpeta GDB/boots (o su padre GDB) con map.txt ("<id o nombre>","archivo.png") y
 * los PNG (170x256 o multiplo; 256x256), compone cada textura al tamano del juego 256x128
 * con los tres paneles iguales (misma geometria que tools/boots_pack.py) y escribe el P6PAK
 * v1 con entradas type=13 BOOT_TEX (PNG 256x128) y type=14 BOOT_MAP (jugador -> boot_id).
 * No necesita Python ni Pillow: usa png.c y playerlist.c del propio port. */
#ifndef PES6_BOOTS_IMPORT_H
#define PES6_BOOTS_IMPORT_H

#include <stddef.h>

/* gdb_dir: carpeta con map.txt (o padre que contenga boots/map.txt).
 * out_pak: ruta de salida (se escribe en un .tmp y se renombra).
 * Devuelve 0 si escribio el PAK; rellena texturas, jugadores y omitidos si no son NULL.
 * En error devuelve -1 y escribe el motivo en msg. */
int pes6_boots_import_folder(const char *gdb_dir, const char *out_pak,
                             int *textures, int *players, int *skipped,
                             char *msg, size_t msglen);

#endif
