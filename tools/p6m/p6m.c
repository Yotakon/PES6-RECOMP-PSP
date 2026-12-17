/* p6m — herramienta CLI del modelo unico P6M (docs/P6M_FORMAT.md).
 *
 * Uso:
 *   p6m info ARCHIVO
 *   p6m convert ENTRADA SALIDA.p6m [--profile simple|full] [--format FMT]
 *   p6m validate ARCHIVO [--profile simple|full] [--obj SALIDA.obj]
 *   p6m hexdump ARCHIVO [--out tmp/p6m_hexdump.txt] [--max BYTES]
 *   p6m obj ARCHIVO SALIDA.obj
 *   p6m render ENTRADA SALIDA.png [--mode solid|tex|wire|normals|skeleton|uv]
 *              [--view front|side|top|back] [--size WxH] [--yaw G --pitch G]
 *
 * ENTRADA: .p6m, .mesh (P6M1+P6MF), .p6m2 (P6M2), .obj, .gltf, .glb.
 * Compilar: cc -std=c11 -O2 -Iruntime/common -o p6m tools/p6m/p6m.c \
 *   tools/p6m/p6m_validate.c runtime/common/p6m.c runtime/common/p6m_import.c \
 *   runtime/common/p6m_view.c runtime/common/png.c -lm -lz
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "p6m.h"
#include "p6m_import.h"
#include "p6m_validate.h"
#include "p6m_view.h"
#include "png.h"

static const char *profile_name(uint32_t p) {
    return p == P6M_PROFILE_SIMPLE ? "simple" : p == P6M_PROFILE_FULL ? "full" : "auto";
}
static uint32_t parse_profile(const char *s) {
    if (!s || !strcmp(s, "auto")) return 0;
    if (!strcasecmp(s, "simple") || !strcasecmp(s, "rigid")) return P6M_PROFILE_SIMPLE;
    if (!strcasecmp(s, "full")) return P6M_PROFILE_FULL;
    return 0;
}
static void bounds(const p6m_model *m, float mn[3], float mx[3]) {
    for (int k = 0; k < 3; k++) { mn[k] = 1e30f; mx[k] = -1e30f; }
    for (uint32_t i = 0; i < m->nv; i++)
        for (int k = 0; k < 3; k++) {
            float v = m->pos[3*i+k]; if (v < mn[k]) mn[k] = v; if (v > mx[k]) mx[k] = v;
        }
}
static int load_any(const char *path, p6m_model *m, char *err, size_t errlen) {
    FILE *f = fopen(path, "rb");
    if (f) {
        char h[4];
        if (fread(h, 1, 4, f) == 4 && !memcmp(h, P6M_MAGIC, 4)) {
            fclose(f);
            return p6m_file_load(path, m, err, errlen);
        }
        fclose(f);
    }
    return p6m_import_file(path, m, err, errlen);
}

static uint32_t g_entry_id;
static int g_has_entry;
static int load_any_entry(const char *path, p6m_model *m, char *err, size_t errlen) {
    if (g_has_entry)
        return p6m_import_file_entry("auto", path, g_entry_id, 1, m, err, errlen);
    return load_any(path, m, err, errlen);
}
static void usage(void) {
    fprintf(stderr,
        "p6m — modelo unico P6M (PES 6 Recomp)\\n"
        "  p6m info ARCHIVO [--entry ID]\\n"
        "  p6m convert ENTRADA SALIDA.p6m [--profile simple|full] [--format FMT] [--entry ID]\\n"
        "  p6m validate ARCHIVO [--profile simple|full] [--obj SALIDA.obj] [--entry ID]\\n"
        "  p6m hexdump ARCHIVO [--out tmp/p6m_hexdump.txt] [--max BYTES]\\n"
        "  p6m obj ARCHIVO SALIDA.obj\\n"
        "  p6m render ENTRADA SALIDA.png [--mode solid|tex|wire|normals|skeleton|uv]\\n"
        "      [--view front|side|top|back] [--size WxH] [--yaw G] [--pitch G] [--dist K]\\n"
        "      [--panx A] [--pany B] [--anim N] [--time S]\\n"
        "Formatos (--format): auto, p6m, p6m1, p6m2, p6pak, obj, gltf, glb, fbx\\n"
        "  --entry ID: entrada de malla de un P6PAK (hex o decimal; solo migracion)\\n");
}
int main(int argc, char **argv) {
    if (argc < 3) { usage(); return 1; }
    const char *cmd = argv[1];
    if (!strcmp(cmd, "--help") || !strcmp(cmd, "-h")) { usage(); return 0; }
    char err[256] = "";
    for (int i = 2; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--entry")) {
            g_entry_id = (uint32_t)strtoull(argv[i + 1], NULL, 0);
            g_has_entry = 1;
        }
    if (!strcmp(cmd, "convert")) {
        if (argc < 4) { usage(); return 1; }
        const char *fmt = "auto";
        uint32_t prof = 0;
        for (int i = 4; i < argc; i++) {
            if (!strcmp(argv[i], "--profile") && i + 1 < argc) prof = parse_profile(argv[++i]);
            else if (!strcmp(argv[i], "--format") && i + 1 < argc) fmt = argv[++i];
        }
        p6m_model m;
        if (p6m_import_file_entry(fmt, argv[2], g_entry_id, g_has_entry, &m, err, sizeof err) != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        if (prof) m.profile = prof;
        if (!m.profile) m.profile = p6m_model_infer_profile(&m);
        p6m_report rep;
        p6m_validate_model(&m, m.profile, &rep);
        if (rep.nfail) {
            fprintf(stderr, "p6m: validacion FAIL (%d fallos, %d avisos); no se escribe\n", rep.nfail, rep.nwarn);
            for (int i = 0; i < rep.nissues; i++)
                if (rep.issues[i].level == P6M_ISSUE_FAIL) fprintf(stderr, "  FAIL: %s\n", rep.issues[i].msg);
            p6m_model_free(&m);
            return 1;
        }
        int r = p6m_file_save(argv[3], &m, err, sizeof err);
        printf("%s -> %s: %u vertices, %u triangulos, %u secciones, %u materiales, %u texturas, %u morphs, %u huesos, %u animaciones [perfil %s, %d avisos]\n",
               argv[2], argv[3], m.nv, m.nt, m.nsec, m.nmats, m.ntex, m.nmorph, m.nbones, m.nanims,
               profile_name(m.profile), rep.nwarn);
        p6m_model_free(&m);
        if (r != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        return 0;
    }
    if (!strcmp(cmd, "info")) {
        p6m_model m;
        const char *path = argv[2];
        if (load_any_entry(path, &m, err, sizeof err) != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        float mn[3], mx[3]; bounds(&m, mn, mx);
        printf("archivo: %s\n", path);
        printf("vertices: %u\ntriangulos: %u\nsecciones: %u\nmateriales: %u\ntexturas: %u\nmorphs: %u\nhuesos: %u\nanimaciones: %u\n",
               m.nv, m.nt, m.nsec, m.nmats, m.ntex, m.nmorph, m.nbones, m.nanims);
        printf("perfil: %s (declarado %s)\nflags: 0x%x (inferidos 0x%x)\nsource: %s\n",
               profile_name(p6m_model_infer_profile(&m)), profile_name(m.profile),
               m.hdr_flags, p6m_model_infer_flags(&m), m.source[0] ? m.source : "-");
        if (m.opt_flags) printf("opt_flags: 0x%x\n", m.opt_flags);
        printf("bounds: x %.3f..%.3f y %.3f..%.3f z %.3f..%.3f\n", mn[0], mx[0], mn[1], mx[1], mn[2], mx[2]);
        p6m_model_free(&m);
        return 0;
    }
    if (!strcmp(cmd, "validate")) {
        const char *path = argv[2];
        uint32_t prof = 0;
        const char *objout = NULL;
        for (int i = 3; i < argc; i++) {
            if (!strcmp(argv[i], "--profile") && i + 1 < argc) prof = parse_profile(argv[++i]);
            else if (!strcmp(argv[i], "--obj") && i + 1 < argc) objout = argv[++i];
        }
        p6m_model m;
        if (load_any_entry(path, &m, err, sizeof err) != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        p6m_report r;
        p6m_validate_model(&m, prof, &r);
        printf("archivo: %s\n", path);
        printf("vertices: %u triangulos: %u secciones: %u materiales: %u texturas: %u morphs: %u huesos: %u animaciones: %u\n",
               m.nv, m.nt, m.nsec, m.nmats, m.ntex, m.nmorph, m.nbones, m.nanims);
        printf("perfil: %s (flags 0x%x, inferidos 0x%x)\n",
               profile_name(r.profile), r.hdr_flags, r.inferred_flags);
        if (r.has_bounds)
            printf("bbox: min %.4f %.4f %.4f  max %.4f %.4f %.4f  tam %.4f %.4f %.4f\n",
                   r.bmin[0], r.bmin[1], r.bmin[2], r.bmax[0], r.bmax[1], r.bmax[2],
                   r.bmax[0]-r.bmin[0], r.bmax[1]-r.bmin[1], r.bmax[2]-r.bmin[2]);
        printf("indices: rango %u..%u  degenerados: %u  vertices skinned: %u\n",
               m.nt ? r.idx_min : 0, m.nt ? r.idx_max : 0, r.degenerate_tris, r.skinned_verts);
        for (int i = 0; i < r.nissues; i++) {
            const char *lv = r.issues[i].level == P6M_ISSUE_FAIL ? "FAIL" :
                             r.issues[i].level == P6M_ISSUE_WARN ? "WARN" : "INFO";
            printf("  %s: %s\n", lv, r.issues[i].msg);
        }
        int ok = r.nfail == 0;
        printf("resultado: %s (%d fallos, %d avisos)\n", ok ? "PASS" : "FAIL", r.nfail, r.nwarn);
        if (objout && ok) {
            if (p6m_export_obj(&m, objout, err, sizeof err) != 0) {
                fprintf(stderr, "p6m: %s\n", err); p6m_model_free(&m); return 1;
            }
            printf("obj: %s\n", objout);
        }
        p6m_model_free(&m);
        return ok ? 0 : 2;
    }
    if (!strcmp(cmd, "hexdump")) {
        const char *path = argv[2];
        const char *out = "tmp/p6m_hexdump.txt";
        size_t maxb = 0;
        for (int i = 3; i < argc; i++) {
            if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
            else if (!strcmp(argv[i], "--max") && i + 1 < argc) maxb = (size_t)strtoull(argv[++i], NULL, 0);
        }
        mkdir("tmp", 0755);
        if (p6m_hexdump_file(path, out, maxb, err, sizeof err) != 0) {
            fprintf(stderr, "p6m: %s\n", err); return 1;
        }
        printf("hexdump: %s -> %s\n", path, out);
        return 0;
    }
    if (!strcmp(cmd, "obj")) {
        if (argc < 4) { usage(); return 1; }
        p6m_model m;
        if (load_any_entry(argv[2], &m, err, sizeof err) != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
        if (p6m_export_obj(&m, argv[3], err, sizeof err) != 0) {
            fprintf(stderr, "p6m: %s\n", err); p6m_model_free(&m); return 1;
        }
        printf("obj: %s -> %s (%u v, %u tri)\n", argv[2], argv[3], m.nv, m.nt);
        p6m_model_free(&m);
        return 0;
    }
    if (!strcmp(cmd, "render")) {
        if (argc < 4) { usage(); return 1; }
        p6m_model m;
        if (load_any_entry(argv[2], &m, err, sizeof err) != 0) { fprintf(stderr, "p6m: %s\n", err); return 1; }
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
