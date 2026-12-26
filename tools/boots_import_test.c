/* Prueba host del importador nativo del launcher (runtime/common/boots_import.c):
 * importa una carpeta GDB/boots sintetica a un P6PAK y comprueba texturas y jugadores.
 *   boots_import_test <gdb_boots_dir> <salida.p6pak> <texturas> <jugadores> [omitidos]
 */
#include "boots_import.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "uso: %s <gdb_boots_dir> <salida.p6pak> <texturas> <jugadores> [omitidos]\n", argv[0]);
        return 2;
    }
    const int wt = atoi(argv[3]), wp = atoi(argv[4]);
    const int ws = argc > 5 ? atoi(argv[5]) : -1;
    int t = -1, p = -1, sk = -1;
    char msg[240] = "";
    const int rc = pes6_boots_import_folder(argv[1], argv[2], &t, &p, &sk, msg, sizeof msg);
    if (rc != 0) {
        fprintf(stderr, "boots_import_test: fallo: %s\n", msg);
        return 1;
    }
    if (t != wt || p != wp || (ws >= 0 && sk != ws)) {
        fprintf(stderr, "boots_import_test: %d texturas/%d jugadores/%d omitidos (esperado %d/%d/%d)\n",
                t, p, sk, wt, wp, ws);
        return 1;
    }
    printf("boots_import OK: %d texturas, %d jugadores, %d omitidos -> %s\n", t, p, sk, argv[2]);
    return 0;
}
