/* PES6PORT -- conversiones del menu Datos > Conversion (ver assetconv.h). */
#include "assetconv.h"

#include "pcball.h"
#include "pcface.h"
#include "pes2021face.h"
#include "pes2021_fmdl.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/* ---- utilidades de ficheros ------------------------------------------------- */
static int mkdir_p(const char *path) {
    char tmp[900];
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

static int mkdir_parent(const char *file) {
    char dir[900];
    snprintf(dir, sizeof dir, "%s", file);
    char *s = strrchr(dir, '/');
    if (!s) return 1;
    *s = 0;
    return mkdir_p(dir);
}

static int ends_with_ci(const char *s, const char *suf) {
    const size_t a = strlen(s), b = strlen(suf);
    return a >= b && !strcasecmp(s + a - b, suf);
}

/* ---- trabajo de conversion -------------------------------------------------- */
struct head { int id; char face[1600], hair[1600]; };

struct pes6_conv_job {
    int type;
    int map_mode;                    /* balones: items son map.txt de balls */
    int eye_color;                   /* color de iris de caras PES 2019-2021 */
    char in[700], out[700], dt00[1200];
    char **items; int nitems, cur;
    int done, failed, skipped, total;
    char msg[200];
    char **maps; int nmaps;
    struct head *heads;              /* caras PC con map.txt: items es NULL y se avanza por cabezas */
};

static int list_add(char ***list, int *n, const char *s) {
    char **q = (char **)realloc(*list, (size_t)(*n + 1) * sizeof *q);
    if (!q) return 0;
    *list = q;
    q[*n] = strdup(s);
    if (!q[*n]) return 0;
    (*n)++;
    return 1;
}

static int scan_tree(const char *root, const char *rel, int depth, char ***bins, int *nbins,
                     char ***maps, int *nmaps) {
    char dir[900];
    if (rel && *rel) snprintf(dir, sizeof dir, "%s/%s", root, rel);
    else snprintf(dir, sizeof dir, "%s", root);
    DIR *d = opendir(dir);
    if (!d) return 1;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char rr[1200];
        if (rel && *rel) snprintf(rr, sizeof rr, "%s/%s", rel, e->d_name);
        else snprintf(rr, sizeof rr, "%s", e->d_name);
        char full[1600];
        snprintf(full, sizeof full, "%s/%s", root, rr);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 8) scan_tree(root, rr, depth + 1, bins, nbins, maps, nmaps);
        } else if (S_ISREG(st.st_mode)) {
            if (ends_with_ci(e->d_name, ".bin")) list_add(bins, nbins, rr);
            else if (!strcasecmp(e->d_name, "map.txt")) list_add(maps, nmaps, rr);
        }
    }
    closedir(d);
    return 1;
}

/* Copia un map.txt cambiando .bin por .p6m cuando el .p6m ya existe en la salida. */
static void copy_map_file(const char *in_file, const char *out_file) {
    FILE *in = fopen(in_file, "rb");
    if (!in) return;
    char outdir[900];
    snprintf(outdir, sizeof outdir, "%s", out_file);
    char *slash = strrchr(outdir, '/');
    if (slash) *slash = 0; else outdir[0] = 0;
    mkdir_parent(out_file);
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.tmp", out_file);
    FILE *out = fopen(tmp, "wb");
    if (!out) { fclose(in); return; }
    char line[1200];
    while (fgets(line, sizeof line, in)) {
        char *dot = NULL;
        for (char *c = line; *c; c++) if (!strncasecmp(c, ".bin", 4)) { dot = c; break; }
        if (dot && line[0] != '#' && line[0] != ';') {
            char *q = strchr(line, '"');
            char *start = q && q < dot ? q + 1 : strchr(line, ',');
            if (start && !(q && q < dot)) start++;
            if (start && start < dot) {
                while (*start == ' ') start++;
                char name[512], full[1200];
                snprintf(name, sizeof name, "%.*s", (int)(dot - start), start);
                for (char *c = name; *c; c++) if (*c == '\\') *c = '/';
                if (outdir[0]) snprintf(full, sizeof full, "%s/%s.p6m", outdir, name);
                else snprintf(full, sizeof full, "%s.p6m", name);
                FILE *t = fopen(full, "rb");
                if (t) {
                    fclose(t);
                    fprintf(out, "%.*s.p6m%s", (int)(dot - line), line, dot + 4);
                    continue;
                }
            }
        }
        fputs(line, out);
    }
    fclose(in);
    int ok = fclose(out) == 0;
    if (ok && rename(tmp, out_file) == 0) return;
    remove(tmp);
}


/* ---- caras y pelos PC emparejados por los map.txt ---- */
/* Una linea de Kitserver: <id>,"archivo.bin"[,transparencia]. */
static int map_line(char *line, int *id, char **file) {
    char *p = line;
    if (!strncmp(p, "\xef\xbb\xbf", 3)) p += 3;
    while (*p == ' ' || *p == '\t') p++;
    if (*p < '0' || *p > '9') return 0;
    *id = (int)strtol(p, &p, 10);
    while (*p == ' ' || *p == '\t') p++;
    if (*p == ',') p++;
    else if (*p != '"') return 0;                        /* hay lineas sin la coma */
    while (*p == ' ' || *p == '\t') p++;
    char *end;
    if (*p == '"') p++, end = strchr(p, '"');
    else end = NULL;
    if (!end) {                                          /* sin comillas, o sin la de cierre */
        end = p + strcspn(p, ",\r\n");
        while (end > p && (end[-1] == ' ' || end[-1] == '\t')) end--;
    }
    *end = 0;
    for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
    *file = p;
    return *id > 0 && *id <= 65535 && ends_with_ci(p, ".bin");
}

/* Cada carpeta se lee una sola vez: abrirla por cada linea del map.txt (miles) tarda minutos en
 * la memoria compartida de Android. */
struct dircache { char *dir; char **names; int n; };
struct dirs { struct dircache *d; int n; int by_id[65536]; };   /* by_id: indice de cabeza + 1 */

static int cmp_ci(const void *a, const void *b) {
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}

static const struct dircache *dir_list(struct dirs *c, const char *dir) {
    for (int i = 0; i < c->n; i++)
        if (!strcmp(c->d[i].dir, dir)) return &c->d[i];
    struct dircache *q = realloc(c->d, (size_t)(c->n + 1) * sizeof *q);
    if (!q) return NULL;
    c->d = q;
    struct dircache *e = &q[c->n];
    memset(e, 0, sizeof *e);
    if (!(e->dir = strdup(dir))) return NULL;
    DIR *d = opendir(dir);
    struct dirent *de;
    int cap = 0;
    while (d && (de = readdir(d)) != NULL) {
        if (e->n == cap) {
            char **nn = realloc(e->names, (size_t)(cap = cap ? cap * 2 : 64) * sizeof *nn);
            if (!nn) break;
            e->names = nn;
        }
        if ((e->names[e->n] = strdup(de->d_name))) e->n++;
    }
    if (d) closedir(d);
    if (e->n) qsort(e->names, (size_t)e->n, sizeof *e->names, cmp_ci);
    c->n++;
    return e;
}

static void dirs_free(struct dirs *c) {
    for (int i = 0; i < c->n; i++) {
        for (int k = 0; k < c->d[i].n; k++) free(c->d[i].names[k]);
        free(c->d[i].names);
        free(c->d[i].dir);
    }
    free(c->d);
    free(c);
}

/* Los map.txt vienen de Windows: la ruta puede no coincidir en mayusculas con el archivo. */
static void path_ci(struct dirs *c, char *dst, size_t cap, const char *dir, const char *rel) {
    snprintf(dst, cap, "%s", dir);
    while (*rel) {
        const size_t n = strcspn(rel, "/");
        char name[256];
        snprintf(name, sizeof name, "%.*s", (int)(n < 255 ? n : 255), rel);
        const struct dircache *l = dir_list(c, dst);
        const char *key = name;
        char **hit = l && l->n ? bsearch(&key, l->names, (size_t)l->n, sizeof *l->names, cmp_ci) : NULL;
        const size_t at = strlen(dst);
        snprintf(dst + at, cap - at, "/%s", hit ? *hit : name);
        rel += n;
        while (*rel == '/') rel++;
    }
}

/* Recorre <dir>/map.txt: para cada jugador, la ruta de su cara o de su pelo. Gana la primera linea. */
static void heads_from_map(pes6_conv_job *j, struct dirs *c, const char *dir, int is_hair) {
    char path[1500], line[1024];
    snprintf(path, sizeof path, "%s/map.txt", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        int id;
        char *file;
        if (!map_line(line, &id, &file)) continue;
        int i = c->by_id[id] - 1;
        if (i < 0) {
            if (is_hair) continue;                      /* pelo sin cara: no forma cabeza */
            i = j->nitems;
            struct head *q = realloc(j->heads, (size_t)(i + 1) * sizeof *q);
            if (!q) break;
            j->heads = q;
            memset(&q[i], 0, sizeof q[i]);
            q[i].id = id;
            j->nitems++;
            c->by_id[id] = i + 1;
        }
        char *dst = is_hair ? j->heads[i].hair : j->heads[i].face;
        if (!dst[0]) path_ci(c, dst, sizeof j->heads[i].face, dir, file);
    }
    fclose(f);
}

static int subdir_hair(const char *parent, char *out, size_t cap) {
    DIR *d = opendir(parent);
    if (!d) return 0;
    int ok = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcasecmp(e->d_name, "hair")) {
            snprintf(out, cap, "%s/%.200s", parent, e->d_name);
            ok = 1;
            break;
        }
    }
    closedir(d);
    return ok;
}

/* Cada .../faces/map.txt de la entrada se une con el .../hair/map.txt hermano (o con el subdirectorio
 * hair de la propia carpeta de entrada). Las caras y los pelos se convierten en un unico P6M
 * <id>.p6m por jugador. */
static void heads_scan(pes6_conv_job *j) {
    struct dirs *c = calloc(1, sizeof *c);
    if (!c) return;
    for (int m = 0; m < j->nmaps; m++) {
        char dir[1500];
        snprintf(dir, sizeof dir, "%s/%s", j->in, j->maps[m]);
        *strrchr(dir, '/') = 0;                          /* la carpeta del map.txt */
        char *base = strrchr(dir, '/');
        const char *name = base ? base + 1 : dir;
        /* faces/map.txt dentro de GDB o map.txt en la carpeta elegida; no los de hair/boots */
        if (strcasecmp(name, "faces") && strcasecmp(name, "face") && strcmp(dir, j->in)) continue;
        heads_from_map(j, c, dir, 0);
        char hchild[1500], hparent[1500], parent[1500];
        const int has_child = subdir_hair(dir, hchild, sizeof hchild);
        int has_parent = 0;
        snprintf(parent, sizeof parent, "%s", dir);
        char *slash = strrchr(parent, '/');
        if (slash) {
            *slash = 0;
            const char *pb = strrchr(parent, '/');
            if (strcasecmp(pb ? pb + 1 : parent, "hair"))
                has_parent = subdir_hair(parent, hparent, sizeof hparent);
        }
        if (has_child) heads_from_map(j, c, hchild, 1);
        if (has_parent && (!has_child || strcmp(hchild, hparent))) heads_from_map(j, c, hparent, 1);
    }
    dirs_free(c);
}

/* ---- caras PES 2019/2020/2021: carpetas de mod y dt00 comun ---- */
static int tiene_face_y_tex(const char *root) {
    char a[1200], b[1200];
    return p21_find_file(root, "face_high.fmdl", a, sizeof a) &&
           p21_find_file(root, "face_bsm_alp.ftex", b, sizeof b);
}

static void id_desde_carpeta(const char *dir, char *out, size_t cap) {
    char tmp[900]; snprintf(tmp, sizeof tmp, "%s", dir);
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n-1] == '/') tmp[--n] = 0;
    const char *base = strrchr(tmp, '/'); base = base ? base + 1 : tmp;
    /* ultimo grupo de digitos del nombre (p. ej. 1044, mod_134845) */
    const char *best = NULL; size_t bestn = 0;
    for (const char *q = base; *q;) {
        if (*q >= '0' && *q <= '9') {
            const char *st = q;
            while (*q >= '0' && *q <= '9') q++;
            if ((size_t)(q - st) >= bestn) { best = st; bestn = (size_t)(q - st); }
        } else q++;
    }
    if (best && bestn) {
        size_t k = bestn < cap - 1 ? bestn : cap - 1;
        memcpy(out, best, k); out[k] = 0;
    } else {
        size_t k = 0;
        for (const char *q = base; *q && k + 1 < cap; q++)
            out[k++] = (*q == ' ' || *q == '\\' || *q == '/') ? '_' : *q;
        out[k] = 0;
        if (!out[0]) snprintf(out, cap, "cara");
    }
}

static void busca_dt00(const char *in_dir, char *out, size_t cap) {
    out[0] = 0;
    const char *env = getenv("PES6_DT00");
    if (env && *env) { snprintf(out, cap, "%s", env); return; }
    char tmp[1200];
    if (p21_find_file(in_dir, "dt00_x64.cpk", tmp, sizeof tmp)) { snprintf(out, cap, "%s", tmp); return; }
    static const char *const FIX[3] = {
        "/storage/emulated/0/Download/dt00_x64.cpk",
        "/storage/emulated/0/PES6Recomp/dt00_x64.cpk",
        "/storage/emulated/0/dt00_x64.cpk",
    };
    for (int i = 0; i < 3; i++) {
        struct stat st;
        if (stat(FIX[i], &st) == 0 && S_ISREG(st.st_mode)) { snprintf(out, cap, "%s", FIX[i]); return; }
    }
}

int pes6_conv_find_dt00(const char *in_dir, char *out, size_t outcap) {
    if (!out || !outcap) return 0;
    out[0] = 0;
    busca_dt00(in_dir ? in_dir : "", out, outcap);
    return out[0] != 0;
}

pes6_conv_job *pes6_conv_start(int type, const char *in_dir, const char *out_dir,
                              int eye_color, const char *dt00_file, char *err, size_t errlen) {
    if (err && errlen) err[0] = 0;
    if (!in_dir || !*in_dir || !out_dir || !*out_dir) {
        snprintf(err, errlen, "elige carpeta de entrada y de salida");
        return NULL;
    }
    pes6_conv_job *j = (pes6_conv_job *)calloc(1, sizeof *j);
    if (!j) { snprintf(err, errlen, "sin memoria"); return NULL; }
    j->type = type;
    j->eye_color = eye_color;
    snprintf(j->in, sizeof j->in, "%s", in_dir);
    snprintf(j->out, sizeof j->out, "%s", out_dir);
    if (type == PES6_CONV_PES2021) {
        if (!mkdir_p(out_dir)) { snprintf(err, errlen, "no puedo crear la carpeta de salida"); free(j); return NULL; }
        if (dt00_file && *dt00_file) snprintf(j->dt00, sizeof j->dt00, "%s", dt00_file);
        else busca_dt00(in_dir, j->dt00, sizeof j->dt00);
        /* Modo padre (varias subcarpetas-mod) si alguna hija directa trae face_high + FTEX;
         * si no, la propia carpeta de entrada es un unico mod (p. ej. .../mod_134845). */
        DIR *d = opendir(in_dir);
        int padre = 0;
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                if (e->d_name[0] == '.') continue;
                char sub[1300]; snprintf(sub, sizeof sub, "%s/%s", in_dir, e->d_name);
                struct stat st;
                if (stat(sub, &st) == 0 && S_ISDIR(st.st_mode) && tiene_face_y_tex(sub)) {
                    list_add(&j->items, &j->nitems, e->d_name); padre = 1;
                }
            }
            closedir(d);
        }
        if (!padre) {
            if (tiene_face_y_tex(in_dir)) list_add(&j->items, &j->nitems, "");
            else snprintf(j->msg, sizeof j->msg, "%s", "No hay caras PES 2019-2021");
        }
        j->total = j->nitems;
        snprintf(j->msg, sizeof j->msg, "%s", j->nitems ? "Listo" : "No hay caras PES 2019-2021");
        return j;
    }
    if (type == PES6_CONV_PCFACE || type == PES6_CONV_PCBALL) {
        if (!mkdir_p(out_dir)) { snprintf(err, errlen, "no puedo crear la carpeta de salida"); free(j); return NULL; }
        scan_tree(in_dir, "", 0, &j->items, &j->nitems, &j->maps, &j->nmaps);
        if (type == PES6_CONV_PCFACE) {
            const int nbins = j->nitems;
            j->nitems = 0;
            if (pes6_pcface_opciones() & PES6_PCFACE_MAP_MERGE) heads_scan(j);
            if (j->nitems) {
                for (int i = 0; i < nbins; i++) free(j->items[i]);
                free(j->items);
                j->items = NULL;
                j->total = j->nitems;
                snprintf(j->msg, sizeof j->msg, "%s", "Listo");
                return j;
            }
            j->nitems = nbins;                          /* sin map.txt: un .p6m por cada .bin */
        }
        if (type == PES6_CONV_PCBALL) {
            /* Si hay map.txt de balones, el conversion lee el mapa: un .p6m por balon con su
             * nombre del selector y su textura, aunque compartan modelo. */
            int nbm = 0;
            for (int i = 0; i < j->nmaps; i++) {
                char mp[1600];
                snprintf(mp, sizeof mp, "%s/%s", in_dir, j->maps[i]);
                if (pes6_pcball_is_map(mp)) {
                    int cnt = pes6_pcball_count_map(mp);
                    if (cnt > 0) { nbm++; j->total += cnt; }
                }
            }
            if (nbm > 0) {
                for (int i = 0; i < j->nitems; i++) free(j->items[i]);
                free(j->items);
                j->items = calloc((size_t)nbm, sizeof *j->items);
                int k = 0;
                for (int i = 0; i < j->nmaps; i++) {
                    char mp[1600];
                    snprintf(mp, sizeof mp, "%s/%s", in_dir, j->maps[i]);
                    if (pes6_pcball_is_map(mp) && pes6_pcball_count_map(mp) > 0)
                        j->items[k++] = strdup(j->maps[i]);
                }
                j->nitems = k; j->cur = 0; j->map_mode = 1;
                for (int i = 0; i < j->nmaps; i++) free(j->maps[i]);
                free(j->maps); j->maps = NULL; j->nmaps = 0;
                snprintf(j->msg, sizeof j->msg, "%s", "Listo");
                return j;
            }
        }
        j->total = j->nitems;
        snprintf(j->msg, sizeof j->msg, "%s", j->nitems ? "Listo" : "No hay archivos .bin");
        return j;
    }
    snprintf(err, errlen, "tipo de conversion desconocido");
    free(j);
    return NULL;
}

int pes6_conv_step(pes6_conv_job *j) {
    if (!j) return -1;
    if (j->type == PES6_CONV_PES2021) {
        if (j->cur >= j->nitems) return 1;
        const char *rel = j->items[j->cur++];
        char moddir[1300], outfile[1300], id[128];
        if (rel && *rel) snprintf(moddir, sizeof moddir, "%s/%s", j->in, rel);
        else snprintf(moddir, sizeof moddir, "%s", j->in);
        id_desde_carpeta(rel && *rel ? rel : j->in, id, sizeof id);
        snprintf(outfile, sizeof outfile, "%s/%s.p6m", j->out, id);
        mkdir_parent(outfile);
        pes2021face_opts o = { j->eye_color };
        char e[240] = "";
        int r = pes6_pes2021face_convert_mod(moddir, outfile, j->dt00[0] ? j->dt00 : NULL, &o, e, sizeof e);
        if (r == 0) { j->done++; snprintf(j->msg, sizeof j->msg, "%s.p6m: ok", id); }
        else { j->failed++; snprintf(j->msg, sizeof j->msg, "%s: %s", id, e[0] ? e : "no convertido"); }
        fprintf(stderr, "[pes2021face] %s -> %s (%s)\n", moddir, outfile, r == 0 ? "ok" : e);
        return j->cur >= j->nitems ? 1 : 0;
    }
    if (j->map_mode) {
        if (j->cur >= j->nitems) return 1;
        const char *rel = j->items[j->cur++];
        int d = 0, f = 0;
        char last[160] = "";
        int r = pes6_pcball_convert_map_file(j->in, rel, j->out, &d, &f, last, sizeof last);
        j->done += d; j->failed += f;
        if (r != 0) snprintf(j->msg, sizeof j->msg, "%s", "No puedo leer el mapa de balones");
        else if (last[0]) snprintf(j->msg, sizeof j->msg, "%s", last);
        if (j->cur >= j->nitems) return 1;
        return 0;
    }
    if (j->heads) {
        if (j->cur >= j->nitems) return 1;
        const struct head *h = &j->heads[j->cur++];
        char stem[900];
        snprintf(stem, sizeof stem, "%s/%d", j->out, h->id);
        const int r = pes6_pcface_convert_head(h->face, h->hair[0] ? h->hair : NULL, stem);
        if (r > 0) j->done++; else j->failed++;
        snprintf(j->msg, sizeof j->msg, "%d.p6m: %s", h->id,
                 r <= 0 ? "no convertido" : r == 2 ? "solo cara (pelo no leido)" : h->hair[0] ? "cara y pelo" : "solo cara");
        return j->cur >= j->nitems ? 1 : 0;
    }
    if (j->cur < j->nitems) {
        const char *rel = j->items[j->cur++];
        char inpath[1200], outbase[1200];
        snprintf(inpath, sizeof inpath, "%s/%s", j->in, rel);
        snprintf(outbase, sizeof outbase, "%s/%s", j->out, rel);
        size_t bl = strlen(outbase);
        if (bl < 4 || strcasecmp(outbase + bl - 4, ".bin")) return 0;
        if (j->type == PES6_CONV_PCFACE) {
            outbase[bl - 4] = 0;
            mkdir_parent(outbase);
            int r = pes6_pcface_convert_bin(inpath, outbase);
            if (r > 0) j->done++; else j->failed++;
            const char *nm = strrchr(inpath, '/');
            snprintf(j->msg, sizeof j->msg, "%s: %s", nm ? nm + 1 : inpath, r > 0 ? "ok" : "no convertido");
        } else {
            snprintf(outbase + bl - 4, 8, ".p6m");
            mkdir_parent(outbase);
            int r = pes6_pcball_convert_bin(inpath, outbase);
            if (r > 0) j->done++; else if (r < 0) j->failed++; else j->skipped++;
            const char *nm = strrchr(inpath, '/');
            snprintf(j->msg, sizeof j->msg, "%s: %s", nm ? nm + 1 : inpath,
                    r > 0 ? "ok" : r < 0 ? "fallo" : "no es de PC");
        }
        if (j->cur >= j->nitems) {
            /* copiar map.txt al terminar */
            for (int i = 0; i < j->nmaps; i++) {
                char a[1200], bb[1200];
                snprintf(a, sizeof a, "%s/%s", j->in, j->maps[i]);
                snprintf(bb, sizeof bb, "%s/%s", j->out, j->maps[i]);
                copy_map_file(a, bb);
            }
            return 1;
        }
        return 0;
    }
    return 1;
}

void pes6_conv_status(const pes6_conv_job *j, int *done, int *total, int *failed, const char **msg) {
    if (done) *done = j ? (j->map_mode ? j->done : j->cur) : 0;
    if (total) *total = j ? j->total : 0;
    if (failed) *failed = j ? j->failed : 0;
    if (msg) *msg = j ? j->msg : "";
}

void pes6_conv_free(pes6_conv_job *j) {
    if (!j) return;
    for (int i = 0; j->items && i < j->nitems; i++) free(j->items[i]);
    free(j->items);
    for (int i = 0; i < j->nmaps; i++) free(j->maps[i]);
    free(j->maps);
    free(j->heads);
    free(j);
}

/* ---- en segundo plano ------------------------------------------------------- */
/* La pantalla no puede esperar a la conversion: Android cierra la app que deja de responder. */
static struct {
    pthread_mutex_t lock;
    int state;                       /* 1 en marcha, 0 terminada, -1 no empezo */
    int type, eye_color, done, total, failed;
    char in[700], out[700], dt00[1200], msg[200];
} g_bg = { .lock = PTHREAD_MUTEX_INITIALIZER };

static void bg_publish(const pes6_conv_job *j, int state) {
    int d, t, f;
    const char *m;
    pes6_conv_status(j, &d, &t, &f, &m);
    pthread_mutex_lock(&g_bg.lock);
    g_bg.done = d; g_bg.total = t; g_bg.failed = f; g_bg.state = state;
    snprintf(g_bg.msg, sizeof g_bg.msg, "%s", m);
    pthread_mutex_unlock(&g_bg.lock);
}

static void *bg_run(void *arg) {
    (void)arg;
    char err[200] = "";
    pes6_conv_job *j = pes6_conv_start(g_bg.type, g_bg.in, g_bg.out, g_bg.eye_color,
                                       g_bg.dt00[0] ? g_bg.dt00 : NULL, err, sizeof err);
    if (!j) {
        pthread_mutex_lock(&g_bg.lock);
        snprintf(g_bg.msg, sizeof g_bg.msg, "%s", err);
        g_bg.state = -1;
        pthread_mutex_unlock(&g_bg.lock);
        return NULL;
    }
    bg_publish(j, 1);
    int rc;
    while ((rc = pes6_conv_step(j)) == 0) bg_publish(j, 1);
    bg_publish(j, rc < 0 ? -1 : 0);
    pes6_conv_free(j);
    return NULL;
}

int pes6_conv_bg_start(int type, const char *in_dir, const char *out_dir, int eye_color, const char *dt00_file) {
    pthread_mutex_lock(&g_bg.lock);
    const int busy = g_bg.state == 1;
    if (!busy) {
        g_bg.state = 1; g_bg.type = type; g_bg.eye_color = eye_color;
        g_bg.done = g_bg.total = g_bg.failed = 0;
        g_bg.msg[0] = 0;
        snprintf(g_bg.in, sizeof g_bg.in, "%s", in_dir ? in_dir : "");
        snprintf(g_bg.out, sizeof g_bg.out, "%s", out_dir ? out_dir : "");
        snprintf(g_bg.dt00, sizeof g_bg.dt00, "%s", dt00_file ? dt00_file : "");
    }
    pthread_mutex_unlock(&g_bg.lock);
    if (busy) return 0;
    pthread_t t;
    if (pthread_create(&t, NULL, bg_run, NULL) != 0) {
        pthread_mutex_lock(&g_bg.lock);
        g_bg.state = -1;
        pthread_mutex_unlock(&g_bg.lock);
        return 0;
    }
    pthread_detach(t);
    return 1;
}

int pes6_conv_bg_poll(int *done, int *total, int *failed, char *msg, size_t msglen) {
    pthread_mutex_lock(&g_bg.lock);
    *done = g_bg.done; *total = g_bg.total; *failed = g_bg.failed;
    if (msg && msglen) snprintf(msg, msglen, "%s", g_bg.msg);
    const int state = g_bg.state;
    pthread_mutex_unlock(&g_bg.lock);
    return state;
}
