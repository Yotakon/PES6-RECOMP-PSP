/* PES6PORT — prueba host del conversor nativo de caras PES 2019/2020/2021 (menu).
 *
 * Uso:
 *   pes2021face_test MOD_DIR SALIDA.p6m [--dt00 RUTA] [--piel -1..3] [--ojos 0..10]
 *   pes2021face_test --help
 *
 * MOD_DIR es la carpeta de un mod de cara (face_high.fmdl, hair_high.fmdl, FTEX,
 * oral.fmdl/face_diff.bin, extraidos; p. ej. la del zip del mod). --piel -1 (por
 * defecto) deja la textura original; 0..3 aplica el tono PES 6 solo a la piel.
 * --ojos elige eye_color_sub_XX de dt00 (por defecto 1 = marron). Sin --dt00 busca
 * dt00_x64.cpk en MOD_DIR, en PES6_DT00, en Descargas y en PES6Recomp.
 *
 * Compilar (host):
 *   cc -std=c11 -O2 -Iruntime/common -o tmp/pes2021face_test tools/pes2021face_test.c \
 *      runtime/common/pes2021face.c runtime/common/pes2021_fmdl.c \
 *      runtime/common/pes2021_ftex.c runtime/common/p6m.c -lm -lz
 * Validar la salida:
 *   tmp/p6m validate SALIDA.p6m --profile full
 */
#include "pes2021face.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int argint(const char *s, int *out) {
    char *e = NULL; long v = strtol(s, &e, 10);
    if (!e || *e || v < -100 || v > 100) return 0;
    *out = (int)v; return 1;
}

int main(int argc, char **argv) {
    if (argc >= 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h") || !strcmp(argv[1], "help"))) {
        fputs("Uso: pes2021face_test MOD_DIR SALIDA.p6m [--dt00 RUTA] [--piel -1..3] [--ojos 0..10]\n"
              "Convierte una cara PES 2019/2020/2021 extraida a P6M FULL (docs/49, docs/55).\n",
              stdout);
        return 0;
    }
    if (argc < 3) {
        fputs("faltan MOD_DIR y SALIDA.p6m (usa --help)\n", stderr);
        return 2;
    }
    const char *mod = argv[1], *out = argv[2], *dt00 = NULL;
    int tone = -1, eye = 1;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--dt00") && i + 1 < argc) dt00 = argv[++i];
        else if (!strcmp(argv[i], "--piel") && i + 1 < argc) { if (!argint(argv[++i], &tone) || tone < -1 || tone > 3) { fputs("--piel fuera de -1..3\n", stderr); return 2; } }
        else if (!strcmp(argv[i], "--ojos") && i + 1 < argc) { if (!argint(argv[++i], &eye) || eye < 0 || eye > 10) { fputs("--ojos fuera de 0..10\n", stderr); return 2; } }
        else { fprintf(stderr, "argumento no valido: %s\n", argv[i]); return 2; }
    }
    pes2021face_opts o = { tone, eye };
    char err[300] = "";
    int r = pes6_pes2021face_convert_mod(mod, out, dt00, &o, err, sizeof err);
    if (r != 0) { fprintf(stderr, "ERROR: %s\n", err[0] ? err : "conversion fallida"); return 1; }
    return 0;
}
