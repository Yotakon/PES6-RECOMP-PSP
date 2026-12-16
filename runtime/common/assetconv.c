/* PES6PORT -- conversiones del menu Datos > Conversion (ver assetconv.h). */
#include "assetconv.h"

#include "pcball.h"
#include "pcface.h"
#include "ps2stad.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define SECTOR 2048
#define LIM_MEM_PS2  1235000u
#define LIM_FILE_PS2 360000u

static const char *const STAD_NAMES[36] = {
    "Club House", "San Siro", "Catalonia Stadium", "Highbury", "Orange Arena", "Stade Louis II",
    "Old Trafford", "Nakhon Ratchasima", "Estadio Gran Chaco", "Cuito Cuanavale", "Amerigo Atlantis",
    "Delle Alpi", "Stadio Olimpico", "Stadio Ennio Tardini", "Red Cauldron", "Lutecia Park",
    "Massilia Stadium", "Santiago Bernabeu", "Borussia Stadion", "Stockholm Arena", "Magpie Park",
    "Rotterdam Stadion", "Blautraum Stadion", "Diamond Stadium", "Hauptstadtstadion", "Riazor",
    "Estadio Palo", "Nangsoh Stadium", "Kanji Dome", "Dietro Monte Stadium", "Porto Folio",
    "Queens land Park", "Haze Hills", "Kusunoki-Mihama Stadium", "Occhio Del Mar", "Ayase-Nakano Stadium"
};

static const uint16_t PS2_GROUP[216] = {
    7469, 7480, 7491, 7502, 7513, 7524,
    7535, 7546, 7557, 7568, 7579, 7590,
    7601, 7616, 7627, 7638, 7649, 7660,
    7671, 7682, 7693, 7704, 7715, 7726,
    7737, 7748, 7759, 7770, 7781, 7792,
    7869, 7880, 7891, 7902, 7913, 7924,
    7935, 7946, 7957, 7968, 7979, 7990,
    8001, 8012, 8023, 8034, 8045, 8056,
    8067, 8078, 8089, 8100, 8111, 8122,
    8133, 8144, 8155, 8166, 8177, 8188,
    8199, 8210, 8221, 8232, 8243, 8254,
    8265, 8276, 8287, 8298, 8309, 8320,
    8331, 8342, 8353, 8364, 8375, 8386,
    8397, 8408, 8419, 8430, 8441, 8452,
    8529, 8540, 8551, 8562, 8573, 8584,
    8595, 8606, 8617, 8628, 8639, 8650,
    8661, 8672, 8683, 8694, 8705, 8716,
    8727, 8738, 8749, 8760, 8771, 8782,
    8793, 8804, 8815, 8826, 8837, 8848,
    8859, 8870, 8881, 8892, 8903, 8914,
    8925, 8936, 8947, 8958, 8969, 8980,
    8991, 9002, 9013, 9024, 9035, 9046,
    9057, 9068, 9079, 9090, 9101, 9112,
    9123, 9134, 9145, 9156, 9167, 9178,
    9189, 9200, 9211, 9222, 9233, 9244,
    9255, 9266, 9277, 9288, 9299, 9310,
    9321, 9332, 9343, 9354, 9365, 9376,
    9387, 9398, 9409, 9420, 9431, 9442,
    6941, 6952, 6963, 6974, 6985, 6996,
    7007, 7018, 7029, 7040, 7051, 7062,
    7073, 7084, 7095, 7106, 7117, 7128,
    7139, 7150, 7161, 7172, 7183, 7194,
    7205, 7216, 7227, 7238, 7249, 7260,
    7271, 7282, 7293, 7304, 7315, 7326,
    7337, 7348, 7359, 7370, 7381, 7392,
    7403, 7414, 7425, 7436, 7447, 7458
};

static uint32_t r32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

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

/* ---- lector ISO9660 minimo (solo lectura) ----------------------------------- */
typedef struct { FILE *f; int64_t base; } iso_t;

static int iso_open(iso_t *iso, const char *path) {
    memset(iso, 0, sizeof *iso);
    iso->f = fopen(path, "rb");
    if (!iso->f) return 0;
    const char *off = getenv("PES6_DISC_ISO_OFFSET");
    iso->base = off && *off ? atoll(off) : 0;
    return 1;
}
static void iso_close(iso_t *iso) { if (iso->f) fclose(iso->f); iso->f = NULL; }
static int iso_read(iso_t *iso, int64_t pos, void *buf, size_t n) {
    if (iso->base + pos < 0) return 0;
    if (fseeko(iso->f, (off_t)(iso->base + pos), SEEK_SET) != 0) return 0;
    return fread(buf, 1, n, iso->f) == n;
}
static int iso_dir_find(iso_t *iso, uint32_t lba, uint32_t size, const char *name,
                        uint32_t *out_lba, uint32_t *out_size) {
    uint8_t sec[SECTOR];
    const size_t want = strlen(name);
    for (uint32_t done = 0; done < size; done += SECTOR) {
        if (!iso_read(iso, ((int64_t)lba + done / SECTOR) * SECTOR, sec, SECTOR)) return 0;
        for (uint32_t o = 0; o < SECTOR && sec[o]; o += sec[o]) {
            const uint8_t *r = sec + o;
            if (o + 33 > SECTOR || o + r[0] > SECTOR) break;
            size_t len = r[32];
            const char *n = (const char *)r + 33;
            if (len >= 2 && n[len - 2] == ';') len -= 2;
            if (len != want) continue;
            size_t i = 0;
            while (i < len && toupper((unsigned char)n[i]) == toupper((unsigned char)name[i])) i++;
            if (i != len) continue;
            *out_lba = r32(r + 2); *out_size = r32(r + 10);
            return 1;
        }
    }
    return 0;
}
static int iso_find_path(iso_t *iso, const char *path, uint32_t *out_lba, uint32_t *out_size) {
    uint8_t pvd[SECTOR];
    if (!iso_read(iso, 16ll * SECTOR, pvd, SECTOR) || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5)) return 0;
    uint32_t lba = r32(pvd + 156 + 2), size = r32(pvd + 156 + 10);
    char part[128];
    const char *p = path;
    while (*p) {
        const char *slash = strchr(p, '/');
        size_t n = slash ? (size_t)(slash - p) : strlen(p);
        if (!n || n >= sizeof part) return 0;
        memcpy(part, p, n); part[n] = 0;
        if (!iso_dir_find(iso, lba, size, part, &lba, &size)) return 0;
        p += n;
        if (*p == '/') p++;
    }
    *out_lba = lba; *out_size = size;
    return 1;
}

/* ---- fuente AFS de PS2 (fichero 0_text.afs o dentro de una ISO PS2) ---------- */
typedef struct {
    int is_iso;
    iso_t iso;
    FILE *f;
    int64_t base;                /* base del AFS dentro del fichero/ISO */
    uint32_t *off, *len;
    uint32_t n;
} afs_src;

struct pes6_ps2src { afs_src s; };

static void afs_close(afs_src *s) {
    if (s->is_iso) iso_close(&s->iso);
    else if (s->f) fclose(s->f);
    free(s->off); free(s->len);
    memset(s, 0, sizeof *s);
}
static int afs_read_abs(const afs_src *s, int64_t pos, void *buf, size_t n) {
    if (s->is_iso) return iso_read((iso_t *)&s->iso, s->base + pos, buf, n);
    if (fseeko(s->f, (off_t)(s->base + pos), SEEK_SET) != 0) return 0;
    return fread(buf, 1, n, s->f) == n;
}
static int afs_toc(afs_src *s, char *err, size_t errlen) {
    uint8_t h[8];
    if (!afs_read_abs(s, 0, h, 8) || memcmp(h, "AFS\0", 4)) {
        if (err) snprintf(err, errlen, "el archivo de PS2 no es un AFS");
        return 0;
    }
    uint32_t n = r32(h + 4);
    if (!n || n > 65536) { if (err) snprintf(err, errlen, "AFS de PS2 con entradas invalidas"); return 0; }
    uint8_t *tab = (uint8_t *)malloc((size_t)n * 8);
    if (!tab || !afs_read_abs(s, 8, tab, (size_t)n * 8)) { free(tab); return 0; }
    s->off = (uint32_t *)malloc((size_t)n * sizeof *s->off);
    s->len = (uint32_t *)malloc((size_t)n * sizeof *s->len);
    if (!s->off || !s->len) { free(tab); return 0; }
    for (uint32_t i = 0; i < n; i++) { s->off[i] = r32(tab + 8 * i); s->len[i] = r32(tab + 8 * i + 4); }
    free(tab); s->n = n;
    return 1;
}
static int afs_open_file(afs_src *s, const char *path, char *err, size_t errlen) {
    memset(s, 0, sizeof *s);
    s->f = fopen(path, "rb");
    if (!s->f) { if (err) snprintf(err, errlen, "no puedo abrir %s", path); return 0; }
    s->base = 0;
    if (!afs_toc(s, err, errlen)) { afs_close(s); return 0; }
    return 1;
}
static int afs_open_iso(afs_src *s, const char *path, char *err, size_t errlen) {
    memset(s, 0, sizeof *s);
    if (!iso_open(&s->iso, path)) { if (err) snprintf(err, errlen, "no puedo abrir %s", path); return 0; }
    s->is_iso = 1;
    uint32_t lba = 0, size = 0;
    if (!iso_find_path(&s->iso, "0_TEXT.AFS", &lba, &size) &&
        !iso_find_path(&s->iso, "0_text.afs", &lba, &size)) {
        if (err) snprintf(err, errlen, "la ISO no trae 0_TEXT.AFS");
        afs_close(s); return 0;
    }
    s->base = (int64_t)lba * SECTOR;
    if (!afs_toc(s, err, errlen)) { afs_close(s); return 0; }
    return 1;
}
static int afs_entry(const afs_src *s, uint32_t idx, uint8_t **out, size_t *outlen) {
    *out = NULL; *outlen = 0;
    if (idx >= s->n || !s->len[idx] || s->len[idx] > (16u << 20)) return 0;
    uint8_t *d = (uint8_t *)malloc(s->len[idx]);
    if (!d || !afs_read_abs(s, s->off[idx], d, s->len[idx])) { free(d); return 0; }
    *out = d; *outlen = s->len[idx];
    return 1;
}

/* Plantilla 9583 de la PSP: del AFS PSP (`PES6_PSP_AFS`) o de la ISO PSP (`PES6_DISC_ISO`). */
static int read_template_9583(uint8_t **out, size_t *outlen, char *err, size_t errlen) {
    *out = NULL; *outlen = 0;
    const char *afs = getenv("PES6_PSP_AFS");
    if (afs && *afs) {
        FILE *f = fopen(afs, "rb");
        if (!f) { snprintf(err, errlen, "no puedo abrir %s", afs); return 0; }
        uint8_t h[8];
        int ok = fseeko(f, (off_t)9583 * 8, SEEK_SET) == 0 && fread(h, 1, 8, f) == 8;
        uint32_t sec = ok ? r32(h) : 0, cnt = ok ? r32(h + 4) : 0;
        uint64_t len = (uint64_t)cnt * SECTOR;
        uint8_t *d = (ok && len && len <= (2u << 20)) ? (uint8_t *)malloc((size_t)len) : NULL;
        if (d && fseeko(f, (off_t)((uint64_t)sec * SECTOR), SEEK_SET) == 0 && fread(d, 1, (size_t)len, f) == (size_t)len) {
            fclose(f); *out = d; *outlen = (size_t)len; return 1;
        }
        free(d); fclose(f);
        snprintf(err, errlen, "no puedo leer la plantilla 9583 de %s", afs);
        return 0;
    }
    char path[900] = "";
    const char *iso = getenv("PES6_DISC_ISO");
    if (iso && *iso) snprintf(path, sizeof path, "%s", iso);
    if (!path[0]) {
        const char *root = getenv("PES6_IO_ROOT");
        if (root && *root) snprintf(path, sizeof path, "%s/pes6.iso", root);
    }
    if (!path[0]) return 0;
    iso_t im;
    if (!iso_open(&im, path)) { snprintf(err, errlen, "no puedo abrir la ISO de PSP (%s)", path); return 0; }
    uint32_t lba = 0, size = 0;
    if (!iso_find_path(&im, "PSP_GAME/USRDIR/0_text.afs", &lba, &size)) {
        iso_close(&im); snprintf(err, errlen, "la ISO de PSP no trae 0_text.afs"); return 0;
    }
    uint8_t h[8];
    int ok = iso_read(&im, (int64_t)lba * SECTOR + 9583ll * 8, h, 8);
    uint32_t sec = ok ? r32(h) : 0, cnt = ok ? r32(h + 4) : 0;
    uint64_t len = (uint64_t)cnt * SECTOR;
    uint8_t *d = (ok && len && len <= (2u << 20)) ? (uint8_t *)malloc((size_t)len) : NULL;
    if (d && iso_read(&im, (int64_t)lba * SECTOR + (int64_t)sec * SECTOR, d, (size_t)len)) {
        iso_close(&im); *out = d; *outlen = (size_t)len; return 1;
    }
    free(d); iso_close(&im);
    snprintf(err, errlen, "no puedo leer la plantilla 9583 de la ISO de PSP");
    return 0;
}

/* ---- trabajo de conversion -------------------------------------------------- */
struct pes6_conv_job {
    int type;
    char in[700], out[700];
    char **items; int nitems, cur;
    int done, failed, skipped, total;
    char msg[200];
    /* PS2 */
    afs_src src;
    struct pes6_ps2src *ps2src;
    uint8_t *tmpl; size_t tmpl_len;
    int maps_copied;
    char **maps; int nmaps;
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

/* Copia un map.txt cambiando .bin por .mesh cuando el .mesh ya existe en la salida. */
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
                if (outdir[0]) snprintf(full, sizeof full, "%s/%s.mesh", outdir, name);
                else snprintf(full, sizeof full, "%s.mesh", name);
                FILE *t = fopen(full, "rb");
                if (t) {
                    fclose(t);
                    fprintf(out, "%.*s.mesh%s", (int)(dot - line), line, dot + 4);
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

/* Busca en la carpeta de entrada un 0_text.afs de PS2 o una ISO de PS2. */
static int find_ps2_source(const char *dir, char *out, size_t cap, char *err, size_t errlen) {
    DIR *d = opendir(dir);
    if (!d) { snprintf(err, errlen, "no puedo abrir la carpeta de entrada"); return 0; }
    char best_afs[900] = "", best_iso[900] = "";
    int best_iso_score = -1;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char p[1200];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (ends_with_ci(e->d_name, ".afs")) {
            FILE *f = fopen(p, "rb");
            uint8_t h[4] = {0};
            if (f) { if (fread(h, 1, 4, f) != 4) h[0] = 0; fclose(f); }
            if (!memcmp(h, "AFS\0", 4)) {
                const int exact = strcasecmp(e->d_name, "0_text.afs") == 0 || strcasecmp(e->d_name, "ps2_0_text.afs") == 0;
                if (exact || !best_afs[0]) snprintf(best_afs, sizeof best_afs, "%s", p);
            }
        } else if (ends_with_ci(e->d_name, ".iso")) {
            int score = 0;
            if (strcasestr(e->d_name, "pes 6") || strcasestr(e->d_name, "pes6") || strcasestr(e->d_name, "evolution soccer 6")) score += 10;
            if (strcasestr(e->d_name, "2010") || strcasestr(e->d_name, "2011")) score -= 5;
            iso_t im;
            if (score > best_iso_score && iso_open(&im, p)) {
                uint32_t lba, size;
                if (iso_find_path(&im, "0_TEXT.AFS", &lba, &size)) {
                    best_iso_score = score;
                    snprintf(best_iso, sizeof best_iso, "%s", p);
                }
                iso_close(&im);
            }
        }
    }
    closedir(d);
    if (best_afs[0]) { snprintf(out, cap, "%s", best_afs); return 1; }
    if (best_iso[0]) { snprintf(out, cap, "%s", best_iso); return 2; }
    snprintf(err, errlen, "no hay 0_text.afs ni ISO de PS2 en la carpeta de entrada");
    return 0;
}

int pes6_ps2src_find(const char *where, char *path, size_t cap, char *err, size_t errlen) {
    if (!where || !*where) { snprintf(err, errlen, "ruta de PS2 vacia"); return 0; }
    struct stat st;
    if (stat(where, &st) == 0 && S_ISREG(st.st_mode)) {
        snprintf(path, cap, "%s", where);
        return ends_with_ci(where, ".iso") ? 2 : 1;
    }
    return find_ps2_source(where, path, cap, err, errlen);
}

pes6_ps2src *pes6_ps2src_open(const char *path, char *err, size_t errlen) {
    pes6_ps2src *w = (pes6_ps2src *)calloc(1, sizeof *w);
    if (!w) { snprintf(err, errlen, "sin memoria"); return NULL; }
    int ok = ends_with_ci(path, ".iso") ? afs_open_iso(&w->s, path, err, errlen)
                                        : afs_open_file(&w->s, path, err, errlen);
    if (!ok) { free(w); return NULL; }
    return w;
}

int pes6_ps2src_entry(const pes6_ps2src *w, uint32_t idx, uint8_t **out, size_t *outlen) {
    return w ? afs_entry(&w->s, idx, out, outlen) : 0;
}

void pes6_ps2src_close(pes6_ps2src *w) {
    if (!w) return;
    afs_close(&w->s);
    free(w);
}

uint8_t *pes6_ps2stad_from_source(pes6_ps2src *w, uint32_t base, const uint8_t *tmpl, size_t tmpl_len,
                                  size_t *outlen, char *err, size_t errlen) {
    *outlen = 0;
    if (!w || !tmpl) { snprintf(err, errlen, "faltan datos"); return NULL; }
    afs_src *src = &w->s;
    uint8_t *model = NULL, *pub[8] = {0}, *val = NULL;
    size_t model_l = 0, pub_l[8] = {0}, val_l = 0;
    uint8_t *out = NULL;
    if (!afs_entry(src, base + 8, &model, &model_l)) { snprintf(err, errlen, "no puedo leer el modelo PS2"); goto done; }
    for (int i = 0; i < 8; i++) afs_entry(src, base + (uint32_t)i, &pub[i], &pub_l[i]);
    afs_entry(src, base + 10, &val, &val_l);
    if (!pes6_ps2stad_is_ps2(model, model_l)) { snprintf(err, errlen, "la entrada no es un estadio PS2"); goto done; }
    static const int lv[][4] = { {2,2,2,1}, {1,1,1,1}, {0,0,0,0} };
    for (int li = 0; li < 3 && !out; li++) {
        const uint8_t *pp[4]; size_t pl[4];
        if (!pub[lv[li][0]]) continue;
        pp[0] = pub[lv[li][0]]; pl[0] = pub_l[lv[li][0]];
        pp[1] = pub[4 + lv[li][1]]; pl[1] = pub_l[4 + lv[li][1]];
        pp[2] = pub[4 + lv[li][2]]; pl[2] = pub_l[4 + lv[li][2]];
        pp[3] = pub[4 + lv[li][3]]; pl[3] = pub_l[4 + lv[li][3]];
        if (!pp[1] || !pp[2] || !pp[3]) continue;
        for (int withval = 1; withval >= 0 && !out; withval--) {
            pes6_ps2stad_in in;
            memset(&in, 0, sizeof in);
            in.ps2 = model; in.ps2_len = model_l; in.tmpl = tmpl; in.tmpl_len = tmpl_len;
            for (int q = 0; q < 4; q++) { in.publico[q] = pp[q]; in.publico_len[q] = pl[q]; }
            if (withval && val) { in.vallas = val; in.vallas_len = val_l; }
            size_t decomp = 0, ol = 0;
            uint8_t *o = pes6_ps2stad_convert(&in, &ol, &decomp, err, errlen);
            if (o) { if (ol <= LIM_FILE_PS2 && decomp <= LIM_MEM_PS2) { out = o; *outlen = ol; } else free(o); }
        }
    }
    if (!out) {
        for (int withval = 1; withval >= 0 && !out; withval--) {
            pes6_ps2stad_in in;
            memset(&in, 0, sizeof in);
            in.ps2 = model; in.ps2_len = model_l; in.tmpl = tmpl; in.tmpl_len = tmpl_len;
            if (withval && val) { in.vallas = val; in.vallas_len = val_l; }
            size_t decomp = 0, ol = 0;
            uint8_t *o = pes6_ps2stad_convert(&in, &ol, &decomp, err, errlen);
            if (o) { if (ol <= LIM_FILE_PS2 && decomp <= LIM_MEM_PS2) { out = o; *outlen = ol; } else free(o); }
        }
    }
    if (!out) snprintf(err, errlen, "%s", "no cabe en el presupuesto de memoria del juego");
done:
    free(model); for (int i = 0; i < 8; i++) free(pub[i]); free(val);
    return out;
}

const char *pes6_ps2stad_name(int stadium) {
    return stadium >= 0 && stadium < 36 ? STAD_NAMES[stadium] : "";
}

uint32_t pes6_ps2stad_group(int stadium) {
    return stadium >= 0 && stadium < 36 ? PS2_GROUP[stadium * 6] : 0;
}

pes6_conv_job *pes6_conv_start(int type, const char *in_dir, const char *out_dir, char *err, size_t errlen) {
    if (err && errlen) err[0] = 0;
    if (!in_dir || !*in_dir || !out_dir || !*out_dir) {
        snprintf(err, errlen, "elige carpeta de entrada y de salida");
        return NULL;
    }
    pes6_conv_job *j = (pes6_conv_job *)calloc(1, sizeof *j);
    if (!j) { snprintf(err, errlen, "sin memoria"); return NULL; }
    j->type = type;
    snprintf(j->in, sizeof j->in, "%s", in_dir);
    snprintf(j->out, sizeof j->out, "%s", out_dir);
    if (type == PES6_CONV_PCFACE || type == PES6_CONV_PCBALL) {
        if (!mkdir_p(out_dir)) { snprintf(err, errlen, "no puedo crear la carpeta de salida"); free(j); return NULL; }
        scan_tree(in_dir, "", 0, &j->items, &j->nitems, &j->maps, &j->nmaps);
        j->total = j->nitems;
        snprintf(j->msg, sizeof j->msg, "%s", j->nitems ? "Listo" : "No hay archivos .bin");
        return j;
    }
    if (type == PES6_CONV_PS2STAD) {
        char path[1200];
        int kind = find_ps2_source(in_dir, path, sizeof path, err, errlen);
        if (!kind) { free(j); return NULL; }
        j->ps2src = pes6_ps2src_open(path, err, errlen);
        if (!j->ps2src) { free(j); return NULL; }
        if (!read_template_9583(&j->tmpl, &j->tmpl_len, err, errlen)) { pes6_ps2src_close(j->ps2src); free(j); return NULL; }
        j->total = 36;
        snprintf(j->msg, sizeof j->msg, "Preparando...");
        return j;
    }
    snprintf(err, errlen, "tipo de conversion desconocido");
    free(j);
    return NULL;
}

/* Un estadio PS2 (variante dia despejado) -> stad1_main.bin de PSP. */
static int convert_ps2_stadium(pes6_conv_job *j, int s, char *err, size_t errlen) {
    char dir[1200], path[1400];
    const char *base = strrchr(j->out, '/');
    base = base ? base + 1 : j->out;
    if (!strcasecmp(base, "stadiums")) snprintf(dir, sizeof dir, "%s/PS2 %02d %s/1_day_fine", j->out, s, STAD_NAMES[s]);
    else snprintf(dir, sizeof dir, "%s/stadiums/PS2 %02d %s/1_day_fine", j->out, s, STAD_NAMES[s]);
    uint32_t grp = PS2_GROUP[s * 6];
    size_t outlen = 0;
    uint8_t *out = pes6_ps2stad_from_source((pes6_ps2src *)j->ps2src, grp, j->tmpl, j->tmpl_len, &outlen, err, errlen);
    if (!out) return 0;
    mkdir_p(dir);
    snprintf(path, sizeof path, "%s/stad1_main.bin", dir);
    FILE *f = fopen(path, "wb");
    int wr = f && fwrite(out, 1, outlen, f) == outlen;
    if (f && fclose(f) != 0) wr = 0;
    if (!wr) snprintf(err, errlen, "no puedo escribir %s", path);
    free(out);
    return wr;
}

int pes6_conv_step(pes6_conv_job *j) {
    if (!j) return -1;
    if (j->type == PES6_CONV_PS2STAD) {
        if (j->cur >= j->total) return 1;
        int s = j->cur++;
        char err[160] = "";
        if (convert_ps2_stadium(j, s, err, sizeof err)) {
            j->done++;
            snprintf(j->msg, sizeof j->msg, "PS2 %02d %s", s, STAD_NAMES[s]);
        } else {
            j->failed++;
            snprintf(j->msg, sizeof j->msg, "Fallo PS2 %02d: %s", s, err[0] ? err : "no cabe");
        }
        return j->cur >= j->total ? 1 : 0;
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
            snprintf(outbase + bl - 4, 8, ".mesh");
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
    if (done) *done = j ? j->cur : 0;
    if (total) *total = j ? j->total : 0;
    if (failed) *failed = j ? j->failed : 0;
    if (msg) *msg = j ? j->msg : "";
}

void pes6_conv_free(pes6_conv_job *j) {
    if (!j) return;
    for (int i = 0; i < j->nitems; i++) free(j->items[i]);
    free(j->items);
    for (int i = 0; i < j->nmaps; i++) free(j->maps[i]);
    free(j->maps);
    free(j->tmpl);
    pes6_ps2src_close(j->ps2src);
    free(j);
}
