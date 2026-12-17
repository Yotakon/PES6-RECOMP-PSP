/* PES6PORT — balones de PES 6 PC (Ballserver) a P6M (pcball.h). Cada modelo .bin que nombra un
 * map.txt de balls/ se lee como lo hace la previa (ball3d.c), se escala al radio de los balones
 * del juego y se guarda como P6M v1 (GEOM de 48 B + MATL/opcional TEX del PNG del mapa). El
 * map.txt pasa a nombrar el .p6m. No se escribe P6M1/P6MF. */
#include "pcball.h"

#include "ball3d.h"
#include "p6m.h"
#include "png.h"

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
static int convert_one(const char *bin, const char *out_p6m, const char *tex_png) {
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
    p6m_model m;
    p6m_model_init(&m);
    m.nv = nv; m.nt = nt; m.nsec = 1;
    m.pos = calloc((size_t)nv * 3, sizeof(float));
    m.nrm = calloc((size_t)nv * 3, sizeof(float));
    m.uv = calloc((size_t)nv * 2, sizeof(float));
    m.rgba = calloc((size_t)nv, 4);
    m.joints = calloc((size_t)nv, 4);
    m.weights = calloc((size_t)nv, 4);
    m.idx = malloc((size_t)nt * 3 * sizeof(uint32_t));
    m.sec = calloc(1, sizeof(p6m_section));
    m.mats = calloc(1, sizeof(p6m_mat));
    if (!m.pos || !m.nrm || !m.uv || !m.rgba || !m.joints || !m.weights || !m.idx || !m.sec || !m.mats) {
        free(v); free(idx); p6m_model_free(&m); return -1;
    }
    for (uint32_t i = 0; i < nv; i++) {
        const float *s = v + 8 * (size_t)i;      /* x y z u v nx ny nz */
        m.pos[3*i] = s[0]; m.pos[3*i+1] = s[1]; m.pos[3*i+2] = s[2];
        m.uv[2*i] = s[3]; m.uv[2*i+1] = s[4];
        m.nrm[3*i] = s[5]; m.nrm[3*i+1] = s[6]; m.nrm[3*i+2] = s[7];
        m.rgba[4*i] = m.rgba[4*i+1] = m.rgba[4*i+2] = m.rgba[4*i+3] = 255;
    }
    memcpy(m.idx, idx, (size_t)nt * 3 * sizeof(uint32_t));
    m.sec[0].node = 8; m.sec[0].cat = 0; m.sec[0].mat = 0;
    m.sec[0].first_index = 0; m.sec[0].index_count = nt * 3;
    p6m_mat_default(&m.mats[0]);
    strcpy(m.mats[0].name, "default");
    m.nmats = 1;
    free(v); free(idx);
    if (tex_png && *tex_png) {
        int tw = 0, th = 0;
        uint32_t *px = pes6_png_load(tex_png, &tw, &th);
        if (px) {
            if (p6m_add_tex_rgba(&m, (const uint8_t *)px, tw, th) >= 0) m.mats[0].tex = 0;
            free(px);
        }
    }
    m.profile = P6M_PROFILE_SIMPLE;
    snprintf(m.source, sizeof m.source, "pcball:%s", bin);
    char err[160] = "";
    int rc = p6m_file_save(out_p6m, &m, err, sizeof err);
    if (rc != 0) fprintf(stderr, "[pcball] %s: %s\n", out_p6m, err);
    p6m_model_free(&m);
    return rc == 0 ? 1 : -1;
}

/* The path of a map.txt model field: separators as on the disc, under balls/mdl/ unless it says mdl/. */
static void model_path(const char *dir, const char *field, char *out, size_t cap) {
    char rel[400];
    snprintf(rel, sizeof rel, "%s", field);
    for (char *q = rel; *q; q++) if (*q == '\\') *q = '/';
    snprintf(out, cap, "%s/%s%s", dir, !strncasecmp(rel, "mdl/", 4) ? "" : "mdl/", rel);
}

static void map_file_path(const char *dir, const char *field, char *out, size_t cap) {
    char rel[400];
    snprintf(rel, sizeof rel, "%s", field);
    for (char *q = rel; *q; q++) if (*q == '\\') *q = '/';
    snprintf(out, cap, "%s/%s", dir, rel);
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
        /* "name","model","texture": the second quoted field is model, third texture */
        char *q[6];
        int nq = 0;
        if (line[0] != '#' && line[0] != ';')
            for (char *c = line; *c && nq < 6; c++) if (*c == '"') q[nq++] = c;
        if (nq >= 4) {
            char field[400];
            const size_t len = (size_t)(q[3] - q[2] - 1);
            if (len > 4 && len < sizeof field && !strncasecmp(q[3] - 4, ".bin", 4)) {
                snprintf(field, sizeof field, "%.*s", (int)len, q[2] + 1);
                char bin[1300], mesh[1300], tex[1300] = "";
                model_path(dir, field, bin, sizeof bin);
                snprintf(mesh, sizeof mesh, "%s", bin);
                snprintf(mesh + strlen(mesh) - 4, 8, ".p6m");
                if (nq >= 6) {
                    char tfield[400];
                    size_t tlen = (size_t)(q[5] - q[4] - 1);
                    if (tlen > 4 && tlen < sizeof tfield && !strncasecmp(q[5] - 4, ".png", 4)) {
                        snprintf(tfield, sizeof tfield, "%.*s", (int)tlen, q[4] + 1);
                        map_file_path(dir, tfield, tex, sizeof tex);
                    }
                }
                FILE *t = fopen(mesh, "rb");
                int r = 1;
                if (t) fclose(t);                           /* already converted */
                else {
                    r = convert_one(bin, mesh, tex[0] ? tex : NULL);
                    if (r > 0) { done++; fprintf(stderr, "[pcball] %s -> .p6m\n", bin); }
                    else if (r < 0) { (*failed)++; fprintf(stderr, "[pcball] %s: no se pudo convertir\n", bin); }
                }
                if (r != 0 && r != -1) {
                    fprintf(out, "%.*s%.*s.p6m%s", (int)(q[2] + 1 - line), line, (int)len - 4, field, q[3]);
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

int pes6_pcball_convert_bin(const char *in_bin, const char *out_p6m) {
    const int r = convert_one(in_bin, out_p6m, NULL);
    if (r > 0) fprintf(stderr, "[pcball] %s -> %s\n", in_bin, out_p6m);
    return r;
}
