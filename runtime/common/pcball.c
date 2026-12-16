/* PES6PORT — balones de PES 6 PC (Ballserver) a P6M1 (pcball.h). Cada modelo .bin que nombra un map.txt de
 * balls/ se lee como lo hace la previa (ball3d.c), se escala al radio de los balones del juego y se guarda
 * como P6M1 de 32 B por vertice (x y z u v nx ny nz); el map.txt pasa a nombrar el .mesh. */
#include "pcball.h"

#include "ball3d.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define RADIUS 90.0f

static uint8_t *slurp(const char *path, long *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *d = NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (*n = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0 && (d = (uint8_t *)malloc((size_t)*n)) &&
        fread(d, 1, (size_t)*n, f) != (size_t)*n) { free(d); d = NULL; }
    fclose(f);
    return d;
}

/* 1 converted, 0 not a PC model (left alone), -1 could not be written. */
static int convert_one(const char *bin, const char *mesh) {
    long n = 0;
    uint8_t *d = slurp(bin, &n);
    if (!d) return -1;
    float *v = NULL;
    uint32_t *idx = NULL, nv = 0, nt = 0;
    const int pc = pes6_ball3d_is_pc(d, (uint32_t)n);
    const int ok = pc && pes6_ball3d_pc_mesh(d, (uint32_t)n, RADIUS, &v, &nv, &idx, &nt);
    free(d);
    if (!pc) return 0;
    if (!ok) return -1;
    FILE *f = fopen(mesh, "wb");
    int wrote = 0;
    if (f) {
        const uint32_t head[3] = { 1, nv, nt };
        fwrite("P6M1", 1, 4, f);
        fwrite(head, 4, 3, f);
        fwrite(v, 32, nv, f);
        fwrite(idx, 12, nt, f);
        wrote = !(ferror(f) | fclose(f));
    }
    free(v);
    free(idx);
    return wrote ? 1 : -1;
}

/* The path of a map.txt model field: separators as on the disc, under balls/mdl/ unless it says mdl/. */
static void model_path(const char *dir, const char *field, char *out, size_t cap) {
    char rel[400];
    snprintf(rel, sizeof rel, "%s", field);
    for (char *q = rel; *q; q++) if (*q == '\\') *q = '/';
    snprintf(out, cap, "%s/%s%s", dir, !strncasecmp(rel, "mdl/", 4) ? "" : "mdl/", rel);
}

static int convert_dir(const char *dir, int *failed) {
    char map[900], tmp[920];
    snprintf(map, sizeof map, "%s/map.txt", dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", map);
    FILE *in = fopen(map, "rb");
    if (!in) return 0;
    FILE *out = fopen(tmp, "wb");
    if (!out) { fclose(in); return 0; }
    char line[1200];
    int done = 0, changed = 0;
    while (fgets(line, sizeof line, in)) {
        /* "name","model","texture": the second quoted field */
        char *q[6];
        int nq = 0;
        if (line[0] != '#' && line[0] != ';')
            for (char *c = line; *c && nq < 6; c++) if (*c == '"') q[nq++] = c;
        if (nq >= 4) {
            char field[400];
            const size_t len = (size_t)(q[3] - q[2] - 1);
            if (len > 4 && len < sizeof field && !strncasecmp(q[3] - 4, ".bin", 4)) {
                snprintf(field, sizeof field, "%.*s", (int)len, q[2] + 1);
                char bin[1300], mesh[1300];
                model_path(dir, field, bin, sizeof bin);
                snprintf(mesh, sizeof mesh, "%s", bin);
                snprintf(mesh + strlen(mesh) - 4, 8, ".mesh");
                FILE *t = fopen(mesh, "rb");
                int r = 1;
                if (t) fclose(t);                           /* already converted */
                else {
                    r = convert_one(bin, mesh);
                    if (r > 0) { done++; fprintf(stderr, "[pcball] %s -> .mesh\n", bin); }
                    else if (r < 0) { (*failed)++; fprintf(stderr, "[pcball] %s: no se pudo convertir\n", bin); }
                }
                if (r != 0 && r != -1) {
                    fprintf(out, "%.*s%.*s.mesh%s", (int)(q[2] + 1 - line), line, (int)len - 4, field, q[3]);
                    changed = 1;
                    continue;
                }
            }
        }
        fputs(line, out);
    }
    fclose(in);
    if (fclose(out) == 0 && changed) rename(tmp, map);
    else remove(tmp);
    return done;
}

int pes6_pcball_convert(const char *mods, int *failed) {
    int bad = 0, done = 0;
    char dir[700];
    snprintf(dir, sizeof dir, "%s/balls", mods);
    done += convert_dir(dir, &bad);
    DIR *top = opendir(mods);
    if (top) {
        struct dirent *e;
        while ((e = readdir(top)) != NULL) {
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "balls")) continue;
            snprintf(dir, sizeof dir, "%s/%s/balls", mods, e->d_name);
            done += convert_dir(dir, &bad);
        }
        closedir(top);
    }
    if (failed) *failed = bad;
    return done;
}

int pes6_pcball_convert_bin(const char *in_bin, const char *out_mesh) {
    const int r = convert_one(in_bin, out_mesh);
    if (r > 0) fprintf(stderr, "[pcball] %s -> %s\n", in_bin, out_mesh);
    return r;
}
