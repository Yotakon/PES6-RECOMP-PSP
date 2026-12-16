/* p6m — herramienta CLI del modelo unico P6M (docs/59).
 *
 * Uso:
 *   p6m info ARCHIVO
 *   p6m convert ENTRADA SALIDA.p6m
 *   p6m render ENTRADA SALIDA.png [--mode solid|tex|wire|normals|skeleton|uv]
 *              [--view front|side|top|back] [--size WxH] [--yaw G --pitch G]
 *
 * ENTRADA: .p6m, .mesh (P6M1+P6MF), .obj, .gltf, .glb.
 * Compilar: cc -std=c11 -O2 -Iruntime/common -o p6m tools/p6m/p6m.c \
 *   runtime/common/p6m.c runtime/common/p6m_import.c runtime/common/p6m_view.c \
 *   runtime/common/png.c -lm -lz
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "p6m.h"
#include "p6m_view.h"
#include "png.h"

static void bounds(const p6m_model *m, float mn[3], float mx[3]) {
    for (int k = 0; k < 3; k++) { mn[k] = 1e30f; mx[k] = -1e30f; }
    for (uint32_t i = 0; i < m->nv; i++)
        for (int k = 0; k < 3; k++) {
            float v = m->pos[3*i+k]; if (v < mn[k]) mn[k] = v; if (v > mx[k]) mx[k] = v;
        }
}
static void usage(void) {
    fprintf(stderr,
        "p6m — modelo unico P6M (PES 6 Recomp)\n"
        "  p6m info ARCHIVO\n"
        "  p6m convert ENTRADA SALIDA.p6m\n"
        "  p6m render ENTRADA SALIDA.png [--mode solid|tex|wire|normals|skeleton|uv]\n"
        "      [--view front|side|top|back] [--size WxH] [--yaw G] [--pitch G] [--dist K]\n"
        "      [--panx A] [--pany B] [--anim N] [--time S]\n"
        "Formatos de entrada: .p6m, .mesh (P6M1+.morf), .obj, .gltf, .glb\n");
}
int main(int argc, char **argv) {
    if (argc < 3) { usage(); return 1; }
    const char *cmd = argv[1];
    if (!strcmp(cmd, "--help") || !strcmp(cmd, "-h")) { usage(); return 0; }
    char err[256] = "";
    if (!strcmp(cmd, "convert")) {
        if (argc < 4) { usage(); return 1; }
        p6m_model m;
        if (p6m_import_file(argv[2], &m, err, sizeof err) != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        int r = p6m_file_save(argv[3], &m, err, sizeof err);
        printf("%s -> %s: %u vertices, %u triangulos, %u secciones, %u materiales, %u texturas, %u morphs, %u huesos, %u animaciones\n",
               argv[2], argv[3], m.nv, m.nt, m.nsec, m.nmats, m.ntex, m.nmorph, m.nbones, m.nanims);
        p6m_model_free(&m);
        if (r != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        return 0;
    }
    if (!strcmp(cmd, "info")) {
        p6m_model m;
        const char *path = argv[2];
        size_t n = 0;
        int is_p6m = 0;
        FILE *f = fopen(path, "rb");
        if (f) { char h[4]; if (fread(h, 1, 4, f) == 4 && !memcmp(h, "P6M ", 4)) is_p6m = 1; fclose(f); }
        (void)n;
        if (is_p6m) {
            if (p6m_file_load(path, &m, err, sizeof err) != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        } else if (p6m_import_file(path, &m, err, sizeof err) != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        float mn[3], mx[3]; bounds(&m, mn, mx);
        printf("archivo: %s\n", path);
        printf("vertices: %u\ntriangulos: %u\nsecciones: %u\nmateriales: %u\ntexturas: %u\nmorphs: %u\nhuesos: %u\nanimaciones: %u\n",
               m.nv, m.nt, m.nsec, m.nmats, m.ntex, m.nmorph, m.nbones, m.nanims);
        printf("bounds: x %.3f..%.3f y %.3f..%.3f z %.3f..%.3f\n", mn[0], mx[0], mn[1], mx[1], mn[2], mx[2]);
        p6m_model_free(&m);
        return 0;
    }
    if (!strcmp(cmd, "render")) {
        if (argc < 4) { usage(); return 1; }
        p6m_model m;
        if (p6m_import_file(argv[2], &m, err, sizeof err) != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        p6m_view v; p6m_view_default(&v);
        int w = 480, h = 272;
        for (int i = 4; i < argc; i++) {
            if (!strcmp(argv[i], "--mode") && i + 1 < argc) {
                const char *a = argv[++i];
                if (!strcmp(a, "solid")) v.mode = P6M_VIEW_SOLID;
                else if (!strcmp(a, "tex")) v.mode = P6M_VIEW_TEXTURE;
                else if (!strcmp(a, "wire")) v.mode = P6M_VIEW_WIRE;
                else if (!strcmp(a, "normals")) v.mode = P6M_VIEW_NORMALS;
                else if (!strcmp(a, "skeleton")) v.mode = P6M_VIEW_SKELETON;
                else if (!strcmp(a, "uv")) v.mode = P6M_VIEW_UV;
            } else if (!strcmp(argv[i], "--view") && i + 1 < argc) {
                const char *a = argv[++i];
                p6m_view_preset(&v, !strcmp(a, "side") ? 1 : !strcmp(a, "top") ? 2 : !strcmp(a, "back") ? 3 : 0);
            } else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
                sscanf(argv[++i], "%dx%d", &w, &h);
            } else if (!strcmp(argv[i], "--yaw") && i + 1 < argc) v.yaw = (float)atof(argv[++i]);
            else if (!strcmp(argv[i], "--pitch") && i + 1 < argc) v.pitch = (float)atof(argv[++i]);
            else if (!strcmp(argv[i], "--dist") && i + 1 < argc) v.dist = (float)atof(argv[++i]);
            else if (!strcmp(argv[i], "--panx") && i + 1 < argc) v.panx = (float)atof(argv[++i]);
            else if (!strcmp(argv[i], "--pany") && i + 1 < argc) v.pany = (float)atof(argv[++i]);
            else if (!strcmp(argv[i], "--anim") && i + 1 < argc) v.anim = atoi(argv[++i]);
            else if (!strcmp(argv[i], "--time") && i + 1 < argc) v.time = (float)atof(argv[++i]);
        }
        if (w < 32 || w > 2048 || h < 32 || h > 2048) { fprintf(stderr, "p6m: tamano invalido\n"); return 1; }
        uint32_t *px = malloc((size_t)w * h * sizeof *px);
        if (!px) { p6m_model_free(&m); fprintf(stderr, "p6m: sin memoria\n"); return 1; }
        p6m_view_render(&m, &v, px, w, h);
        int ok = pes6_png_save(argv[3], px, w, h) == 0;
        free(px); p6m_model_free(&m);
        if (!ok) { fprintf(stderr, "p6m: no puedo guardar %s\n", argv[3]); return 1; }
        printf("render %s: %dx%d modo %d\n", argv[3], w, h, v.mode);
        return 0;
    }
    usage();
    return 1;
}
