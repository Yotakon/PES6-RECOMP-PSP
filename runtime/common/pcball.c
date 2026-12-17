/* PES6PORT — balones de PES 6 PC (Ballserver) a P6M (pcball.h).
 *
 * El menú Datos > Conversión lee balls/map.txt ("nombre","modelo","textura") y genera un
 * .p6m por balón usando el nombre del selector como nombre de archivo (mdl/<nombre>.p6m),
 * con la textura de ese balón embebida. Si varios balones comparten modelo, el modelo
 * original no se toca: se crea un P6M por balón (misma geometría, su textura). También
 * acepta un mapa cuyo modelo ya sea .p6m (cambiar textura sin cambiar modelo) y deja el
 * mapa de salida apuntando a mdl/<nombre>.p6m; el runtime de balones permite además una
 * textura PNG externa que sustituya a la embebida (solo en balones). */
#include "pcball.h"

#include "ball3d.h"
#include "p6m.h"
#include "png.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>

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

static int exists_reg(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

static int mkdir_p(const char *path) {
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s", path);
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = 0;
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) { *p = '/'; return 0; }
        *p = '/';
    }
    return mkdir(tmp, 0755) == 0 || errno == EEXIST;
}

static void dirname_of(const char *path, char *out, size_t cap) {
    snprintf(out, cap, "%s", path);
    char *s = strrchr(out, '/');
    if (s) *s = 0; else out[0] = 0;
}

/* Nombre del selector -> nombre de archivo seguro (conserva espacios y UTF-8). */
static void sanitize_name(const char *name, int idx, char *out, size_t cap) {
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p && k + 1 < cap && k < 120; p++) {
        unsigned char c = *p;
        if (c < 32 || c == 127 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') c = '_';
        out[k++] = (char)c;
    }
    while (k && (out[k - 1] == ' ' || out[k - 1] == '.')) k--;
    out[k] = 0;
    if (!k) snprintf(out, cap, "ball_%02d", idx);
}

/* 1 converted, 0 not a PC model (left alone), -1 could not be written. */
static int convert_pcbin(const char *bin, const char *out_p6m, const char *tex_png, const char *display) {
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
    p6m_model M;
    p6m_model_init(&M);
    M.nv = nv; M.nt = nt; M.nsec = 1;
    M.pos = calloc((size_t)nv * 3, sizeof(float));
    M.nrm = calloc((size_t)nv * 3, sizeof(float));
    M.uv = calloc((size_t)nv * 2, sizeof(float));
    M.rgba = calloc((size_t)nv, 4);
    M.joints = calloc((size_t)nv, 4);
    M.weights = calloc((size_t)nv, 4);
    M.idx = malloc((size_t)nt * 3 * sizeof(uint32_t));
    M.sec = calloc(1, sizeof(p6m_section));
    M.mats = calloc(1, sizeof(p6m_mat));
    if (!M.pos || !M.nrm || !M.uv || !M.rgba || !M.joints || !M.weights || !M.idx || !M.sec || !M.mats) {
        free(v); free(idx); p6m_model_free(&M); return -1;
    }
    for (uint32_t i = 0; i < nv; i++) {
        const float *s = v + 8 * (size_t)i;      /* x y z u v nx ny nz */
        M.pos[3*i] = s[0]; M.pos[3*i+1] = s[1]; M.pos[3*i+2] = s[2];
        M.uv[2*i] = s[3]; M.uv[2*i+1] = s[4];
        M.nrm[3*i] = s[5]; M.nrm[3*i+1] = s[6]; M.nrm[3*i+2] = s[7];
        M.rgba[4*i] = M.rgba[4*i+1] = M.rgba[4*i+2] = M.rgba[4*i+3] = 255;
    }
    memcpy(M.idx, idx, (size_t)nt * 3 * sizeof(uint32_t));
    M.sec[0].node = 8; M.sec[0].cat = 0; M.sec[0].mat = 0;
    M.sec[0].first_index = 0; M.sec[0].index_count = nt * 3;
    p6m_mat_default(&M.mats[0]);
    strcpy(M.mats[0].name, "default");
    M.nmats = 1;
    free(v); free(idx);
    if (tex_png && *tex_png) {
        int tw = 0, th = 0;
        uint32_t *px = pes6_png_load(tex_png, &tw, &th);
        if (px) {
            if (p6m_add_tex_rgba(&M, (const uint8_t *)px, tw, th) >= 0) M.mats[0].tex = 0;
            free(px);
        }
    }
    M.profile = P6M_PROFILE_SIMPLE;
    snprintf(M.source, sizeof M.source, "%s", display && *display ? display : bin);
    char err[160] = "";
    int rc = p6m_file_save(out_p6m, &M, err, sizeof err);
    if (rc != 0) fprintf(stderr, "[pcball] %s: %s\n", out_p6m, err);
    p6m_model_free(&M);
    return rc == 0 ? 1 : -1;
}

/* Copia un modelo P6M (de otro balón o convertido antes) a otro archivo con la textura de
 * este balón embebida, sin tocar ni borrar el modelo original. */
static int copy_p6m_with_tex(const char *src_p6m, const char *out_p6m, const char *tex_png,
                             const char *display, char *err, size_t errlen) {
    p6m_model M;
    if (p6m_file_load(src_p6m, &M, err, errlen) != 0) return -1;
    if (tex_png && *tex_png) {
        int w = 0, h = 0;
        uint32_t *px = pes6_png_load(tex_png, &w, &h);
        if (px) {
            p6m_tex *nt = realloc(M.tex, sizeof *nt); /* una sola textura: la del balón */
            if (!nt) { free(px); p6m_model_free(&M); snprintf(err, errlen, "sin memoria"); return -1; }
            M.tex = nt;
            for (uint32_t i = 0; i < M.ntex; i++) free(M.tex[i].data);
            memset(&M.tex[0], 0, sizeof M.tex[0]);
            free(M.tex); M.tex = NULL;
            M.ntex = 0;
            if (p6m_add_tex_rgba(&M, (const uint8_t *)px, w, h) < 0) {
                free(px); p6m_model_free(&M); snprintf(err, errlen, "sin memoria (textura)"); return -1;
            }
            free(px);
            for (uint32_t i = 0; i < M.nmats; i++) M.mats[i].tex = 0;
        }
    }
    if (display && *display) snprintf(M.source, sizeof M.source, "%s", display);
    if (!M.profile) M.profile = p6m_model_infer_profile(&M);
    int rc = p6m_file_save(out_p6m, &M, err, errlen);
    p6m_model_free(&M);
    return rc;
}

/* true si el map.txt tiene lineas "nombre","modelo","textura" (balones) */
int pes6_pcball_is_map(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[1024];
    int ok = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\r' || *p == '\n' || !*p) continue;
        int nq = 0;
        for (char *c = p; *c; c++) if (*c == '"') nq++;
        if (nq >= 6) { ok = 1; break; }
    }
    fclose(f);
    return ok;
}

static int map_fields(char *line, char *f[3]) {
    int n = 0;
    char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '#' || *p == '\r' || *p == '\n' || !*p) return 0;
    while (n < 3) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p != '"') break;
        char *a = ++p;
        char *b = strchr(p, '"');
        if (!b) break;
        *b = 0;
        f[n++] = a;
        p = b + 1;
    }
    return n;
}

int pes6_pcball_count_map(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[1024];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        char *fld[3];
        if (map_fields(line, fld) == 3 && fld[0][0] && fld[1][0] && fld[1][0] != '@') n++;
    }
    fclose(f);
    return n;
}

int pes6_pcball_convert_map_file(const char *in_root, const char *map_rel, const char *out_root,
                                 int *done, int *failed, char *last, size_t lastlen) {
    char map_path[1300], map_dir_rel[900], in_dir[1200], out_dir[1200];
    snprintf(map_path, sizeof map_path, "%s/%s", in_root, map_rel);
    snprintf(map_dir_rel, sizeof map_dir_rel, "%s", map_rel);
    char *slash = strrchr(map_dir_rel, '/');
    if (slash) *slash = 0; else map_dir_rel[0] = 0;
    snprintf(in_dir, sizeof in_dir, "%s", map_dir_rel[0] ? in_root : "");
    if (map_dir_rel[0]) snprintf(in_dir + strlen(in_dir), sizeof in_dir - strlen(in_dir), "/%s", map_dir_rel);
    else snprintf(in_dir, sizeof in_dir, "%s", in_root);
    snprintf(out_dir, sizeof out_dir, "%s", out_root);
    if (map_dir_rel[0]) snprintf(out_dir + strlen(out_dir), sizeof out_dir - strlen(out_dir), "/%s", map_dir_rel);
    char out_mdl[1300];
    snprintf(out_mdl, sizeof out_mdl, "%s/mdl", out_dir);
    mkdir_p(out_mdl);
    FILE *f = fopen(map_path, "r");
    if (!f) return -1;
    /* lineas del mapa de salida en memoria */
    char **lines = NULL; int nlines = 0, clines = 0;
    int changed = 0, idx = 0;
    char line[1200];
    while (fgets(line, sizeof line, f)) {
        char orig[1200];
        snprintf(orig, sizeof orig, "%s", line);
        char *fld[3];
        if (map_fields(line, fld) != 3 || !fld[0][0] || !fld[1][0]) {
            if (nlines == clines) { clines = clines ? clines * 2 : 16; lines = realloc(lines, (size_t)clines * sizeof *lines); }
            lines[nlines++] = strdup(orig);
            continue;
        }
        char name[400], model[600], tex[600];
        snprintf(name, sizeof name, "%s", fld[0]);
        snprintf(model, sizeof model, "%s", fld[1]);
        snprintf(tex, sizeof tex, "%s", fld[2]);
        if (model[0] == '@') {        /* modelo propio del juego: no hay archivo que convertir */
            if (nlines == clines) { clines = clines ? clines * 2 : 16; lines = realloc(lines, (size_t)clines * sizeof *lines); }
            lines[nlines++] = strdup(orig);
            continue;
        }
        for (char *q = model; *q; q++) if (*q == '\\') *q = '/';
        for (char *q = tex; *q; q++) if (*q == '\\') *q = '/';
        char src[1600], tpath[1600] = "";
        if (model[0] == '/') snprintf(src, sizeof src, "%s", model);
        else if (!strncasecmp(model, "mdl/", 4)) snprintf(src, sizeof src, "%s/%s", in_dir, model);
        else {
            snprintf(src, sizeof src, "%s/%s", in_dir, model);
            if (!exists_reg(src)) snprintf(src, sizeof src, "%s/mdl/%s", in_dir, model);
        }
        int tex_ok = 0;
        if (tex[0]) {
            if (tex[0] == '/') snprintf(tpath, sizeof tpath, "%s", tex);
            else snprintf(tpath, sizeof tpath, "%s/%s", in_dir, tex);
            tex_ok = exists_reg(tpath);
        }
        char safe[160], out_p6m[1600], rel_out[800];
        sanitize_name(name, idx, safe, sizeof safe);
        snprintf(out_p6m, sizeof out_p6m, "%s/%s.p6m", out_mdl, safe);
        snprintf(rel_out, sizeof rel_out, "mdl/%s.p6m", safe);
        char err[160] = "";
        int r;
        int is_p6m = 0;
        long flen = 0; uint8_t *hd = slurp(src, &flen);
        if (hd && flen >= 4 && !memcmp(hd, "P6M ", 4)) is_p6m = 1;
        free(hd);
        if (!exists_reg(src)) r = -1;
        else if (is_p6m) r = copy_p6m_with_tex(src, out_p6m, tex_ok ? tpath : NULL, name, err, sizeof err) == 0 ? 1 : -1;
        else r = convert_pcbin(src, out_p6m, tex_ok ? tpath : NULL, name);
        if (r > 0) {
            if (done) (*done)++;
            if (last && lastlen) snprintf(last, lastlen, "%s -> %s.p6m", name, safe);
            changed = 1;
            char nl[1600];
            snprintf(nl, sizeof nl, "\"%s\",\"%s\",\"%s\"%s", name, rel_out, tex, strchr(orig, '\n') ? "\n" : "");
            if (nlines == clines) { clines = clines ? clines * 2 : 16; lines = realloc(lines, (size_t)clines * sizeof *lines); }
            lines[nlines++] = strdup(nl);
        } else {
            if (r < 0 && failed) (*failed)++;
            fprintf(stderr, "[pcball] %s (%s): %s\n", name, src, r < 0 ? "no convertido" : "no es modelo PC");
            if (nlines == clines) { clines = clines ? clines * 2 : 16; lines = realloc(lines, (size_t)clines * sizeof *lines); }
            lines[nlines++] = strdup(orig);
        }
        idx++;
    }
    fclose(f);
    if (changed) {
        char outmap[1400], tmp[1500];
        snprintf(outmap, sizeof outmap, "%s/%s", out_root, map_rel);
        char od[1200]; dirname_of(outmap, od, sizeof od);
        if (od[0]) mkdir_p(od);
        snprintf(tmp, sizeof tmp, "%s.tmp", outmap);
        FILE *o = fopen(tmp, "wb");
        if (o) {
            for (int i = 0; i < nlines; i++) fputs(lines[i], o);
            if (fclose(o) == 0) rename(tmp, outmap); else remove(tmp);
        }
    }
    for (int i = 0; i < nlines; i++) free(lines[i]);
    free(lines);
    return 0;
}

int pes6_pcball_convert(const char *mods, int *failed) {
    int bad = 0, done = 0;
    char map[900];
    snprintf(map, sizeof map, "%s/balls/map.txt", mods);
    if (pes6_pcball_is_map(map) && exists_reg(map))
        pes6_pcball_convert_map_file(mods, "balls/map.txt", mods, &done, &bad, NULL, 0);
    DIR *top = opendir(mods);
    if (top) {
        struct dirent *e;
        while ((e = readdir(top)) != NULL) {
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "balls")) continue;
            char rel[600], mp[1300];
            snprintf(rel, sizeof rel, "%s/balls/map.txt", e->d_name);
            snprintf(mp, sizeof mp, "%s/%s", mods, rel);
            if (exists_reg(mp) && pes6_pcball_is_map(mp))
                pes6_pcball_convert_map_file(mods, rel, mods, &done, &bad, NULL, 0);
        }
        closedir(top);
    }
    if (failed) *failed = bad;
    return done;
}

int pes6_pcball_convert_bin(const char *in_bin, const char *out_p6m) {
    const int r = convert_pcbin(in_bin, out_p6m, NULL, NULL);
    if (r > 0) fprintf(stderr, "[pcball] %s -> %s\n", in_bin, out_p6m);
    return r;
}
