/* ps2stad -- convierte un estadio de PES 6 PS2 a entrada de estadio PSP (stad1_main.bin)
 * usando el lector nativo del port (runtime/common/ps2stad.c).
 *
 * Uso:
 *   ps2stad AFS_ORIGEN ENTRADA AFS_PLANTILLA ENTRADA_PLANTILLA SALIDA.bin [opciones]
 *
 * AFS_ORIGEN puede ser el 0_text.afs de PS2 (cabecera AFS\0) o el de PSP (tabla de
 * sectores); ENTRADA es la entrada del modelo PS2 (6949+11k en PS2, 9061+11k en PSP).
 * AFS_PLANTILLA/ENTRADA_PLANTILLA es el estadio nativo de PSP (9583).
 *
 * Opciones:
 *   --publico AFS BASE_ENTRADA NIVELES   publico PS2: BASE_ENTRADA = primera entrada del
 *                                        grupo (6941+11k en PS2, 9053+11k en PSP) y
 *                                        NIVELES = e,o,s,n (p. ej. 2,2,2,1)
 *   --vallas AFS ENTRADA                 vallas publicitarias (entrada ko+2 del grupo)
 *   --max-archivo N                      falla si la salida supera N bytes (0 = sin limite)
 *   --max-memoria N                      falla si los bloques descomprimidos superan N
 *   -h, --help                           esta ayuda
 *
 * Salida: escriba el .bin y datos por stdout. Devuelve 0 si todo va bien. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../../runtime/common/ps2stad.h"

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Lee una entrada de un AFS de PS2 (AFS\0 estandar) o de PSP (tabla de sectores). */
static int afs_entry(const char *path, int idx, uint8_t **out, size_t *outlen, char *err, size_t errlen) {
    *out = NULL; *outlen = 0;
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, errlen, "no puedo abrir %s", path); return 0; }
    uint8_t head[8];
    if (fread(head, 1, 8, f) != 8) { fclose(f); snprintf(err, errlen, "%s: corto", path); return 0; }
    uint64_t off = 0, len = 0;
    if (!memcmp(head, "AFS\0", 4)) {                 /* PS2: AFS\0 + cuenta LE + (offset, tamano) en bytes */
        uint32_t n = le32(head + 4);
        if (idx < 0 || (uint32_t)idx >= n) { fclose(f); snprintf(err, errlen, "entrada %d fuera de %u", idx, n); return 0; }
        if (fseek(f, 8 + 8L * idx, SEEK_SET) != 0 || fread(head, 1, 8, f) != 8) { fclose(f); return 0; }
        off = le32(head); len = le32(head + 4);
    } else {                                          /* PSP: pares (sector, sectores) de 2048 B desde el inicio */
        if (idx < 0) { fclose(f); return 0; }
        if (fseek(f, 8L * idx, SEEK_SET) != 0 || fread(head, 1, 8, f) != 8) { fclose(f); return 0; }
        off = (uint64_t)le32(head) * 2048u; len = (uint64_t)le32(head + 4) * 2048u;
    }
    if (!len || len > 16u << 20) { fclose(f); snprintf(err, errlen, "entrada %d: tamano invalido (%llu)", idx, (unsigned long long)len); return 0; }
    uint8_t *d = (uint8_t *)malloc((size_t)len);
    if (!d || fseek(f, (long)off, SEEK_SET) != 0 || fread(d, 1, (size_t)len, f) != (size_t)len) {
        free(d); fclose(f); snprintf(err, errlen, "no puedo leer la entrada %d", idx); return 0;
    }
    fclose(f);
    *out = d; *outlen = (size_t)len;
    return 1;
}

static void usage(void) {
    fprintf(stderr,
        "ps2stad -- estadio de PES 6 PS2 -> entrada de estadio PSP (lector nativo)\n"
        "Uso: ps2stad AFS_ORIGEN ENTRADA AFS_PLANTILLA ENTRADA_PLANTILLA SALIDA.bin [opciones]\n"
        "  --publico AFS BASE_ENTRADA NIVELES   publico PS2 (p. ej. 2,2,2,1; BASE_ENTRADA = grupo 6941/9053)\n"
        "  --vallas AFS ENTRADA                 vallas publicitarias (ko+2)\n"
        "  --max-archivo N                      tamano maximo de salida (0 = sin limite)\n"
        "  --max-memoria N                      suma maxima de bloques descomprimidos (0 = sin limite)\n"
        "  -h, --help                           esta ayuda\n");
}

int main(int argc, char **argv) {
    if (argc < 2 || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help") ||
        !strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")) { usage(); return argc < 2 ? 1 : 0; }
    if (argc < 6) { usage(); return 1; }
    const char *afs_o = argv[1], *afs_t = argv[3], *outp = argv[5];
    int e_o = atoi(argv[2]), e_t = atoi(argv[4]);
    const char *pub_afs = NULL, *val_afs = NULL, *val_entry = NULL;
    int pub_base = 0, pub_niv[4] = {0,0,0,0}, pub_on = 0, val_on = 0;
    size_t max_file = 0, max_mem = 0;
    for (int i = 6; i < argc; i++) {
        if (!strcmp(argv[i], "--publico") && i + 3 < argc) {
            pub_afs = argv[++i]; pub_base = atoi(argv[++i]);
            const char *s = argv[++i];
            if (sscanf(s, "%d,%d,%d,%d", &pub_niv[0], &pub_niv[1], &pub_niv[2], &pub_niv[3]) != 4) {
                fprintf(stderr, "ps2stad: --publico necesita NIVELES=e,o,s,n\n"); return 1;
            }
            pub_on = 1;
        } else if (!strcmp(argv[i], "--vallas") && i + 2 < argc) {
            val_afs = argv[++i]; val_entry = argv[++i]; val_on = 1;
        } else if (!strcmp(argv[i], "--max-archivo") && i + 1 < argc) {
            max_file = (size_t)strtoull(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "--max-memoria") && i + 1 < argc) {
            max_mem = (size_t)strtoull(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { usage(); return 0; }
        else { fprintf(stderr, "ps2stad: opcion desconocida %s\n", argv[i]); usage(); return 1; }
    }
    char err[256] = "";
    uint8_t *ps2 = NULL, *tmpl = NULL, *val = NULL; size_t ps2l = 0, tmpll = 0;
    if (!afs_entry(afs_o, e_o, &ps2, &ps2l, err, sizeof err) ||
        !afs_entry(afs_t, e_t, &tmpl, &tmpll, err, sizeof err)) { fprintf(stderr, "ps2stad: %s\n", err); free(ps2); free(tmpl); return 1; }
    printf("PS2 entrada %d: %zu B (%s)  plantilla %d: %zu B\n", e_o, ps2l, pes6_ps2stad_is_ps2(ps2, ps2l) ? "PS2" : "no PS2?", e_t, tmpll);
    pes6_ps2stad_in in;
    memset(&in, 0, sizeof in);
    in.ps2 = ps2; in.ps2_len = ps2l; in.tmpl = tmpl; in.tmpl_len = tmpll;
    uint8_t *pub[4] = {0,0,0,0}; size_t publ[4] = {0,0,0,0};
    if (pub_on) {
        int e = pub_base + pub_niv[0]; /* este: base + nivel */
        if (!afs_entry(pub_afs, e, &pub[0], &publ[0], err, sizeof err)) goto fail;
        for (int k = 1; k < 4; k++) {
            int ei = pub_base + 4 + pub_niv[k]; /* local: base+4+nivel */
            if (!afs_entry(pub_afs, ei, &pub[k], &publ[k], err, sizeof err)) goto fail;
        }
        for (int k = 0; k < 4; k++) { in.publico[k] = pub[k]; in.publico_len[k] = publ[k]; }
    }
    size_t vall = 0;
    if (val_on) {
        int ve = atoi(val_entry);
        if (!afs_entry(val_afs, ve, &val, &vall, err, sizeof err)) goto fail;
        in.vallas = val; in.vallas_len = vall;
    }
    size_t outl = 0, decomp = 0;
    uint8_t *out = pes6_ps2stad_convert(&in, &outl, &decomp, err, sizeof err);
    if (!out) { fprintf(stderr, "ps2stad: %s\n", err); goto fail; }
    printf("salida: %zu B (%zu sectores), bloques descomprimidos: %zu B\n", outl, (outl + 2047) / 2048, decomp);
    if (max_file && outl > max_file) { fprintf(stderr, "ps2stad: salida %zu > maximo %zu\n", outl, max_file); free(out); goto fail; }
    if (max_mem && decomp > max_mem) { fprintf(stderr, "ps2stad: memoria %zu > maximo %zu\n", decomp, max_mem); free(out); goto fail; }
    FILE *f = fopen(outp, "wb");
    if (!f || fwrite(out, 1, outl, f) != outl) { fprintf(stderr, "ps2stad: no puedo escribir %s\n", outp); if (f) fclose(f); free(out); goto fail; }
    fclose(f); free(out);
    free(ps2); free(tmpl); free(val); for (int k = 0; k < 4; k++) free(pub[k]);
    return 0;
fail:
    fprintf(stderr, "ps2stad: %s\n", err);
    free(ps2); free(tmpl); free(val); for (int k = 0; k < 4; k++) free(pub[k]);
    return 1;
}
