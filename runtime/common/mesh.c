/* PES6PORT — carga de mallas P6M1 (ver mesh.h). */
#include "mesh.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    pes6_mesh *m;
    int n, cap;
} mesh_list;

static mesh_list L;

static unsigned char *read_all(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 16) { fclose(f); return NULL; }
    rewind(f);
    unsigned char *p = malloc((size_t)n);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); fclose(f); return NULL; }
    fclose(f);
    *size = (size_t)n;
    return p;
}

int pes6_mesh_load(const char *path, pes6_mesh *m) {
    memset(m, 0, sizeof *m);
    m->id = -1;
    size_t size = 0;
    unsigned char *d = read_all(path, &size);
    if (!d) return -1;
    if (memcmp(d, "P6M1", 4) != 0) { free(d); return -1; }
    uint32_t ver, nv, nt;
    memcpy(&ver, d + 4, 4);
    memcpy(&nv, d + 8, 4);
    memcpy(&nt, d + 12, 4);
    if (ver != 1 || nv == 0 || nt == 0 || 16 + (size_t)nv * 32 + (size_t)nt * 12 > size) {
        free(d);
        return -1;
    }
    m->v = malloc((size_t)nv * 8 * sizeof(float));
    m->idx = malloc((size_t)nt * 3 * sizeof(uint32_t));
    if (!m->v || !m->idx) { free(d); pes6_mesh_free(m); return -1; }
    memcpy(m->v, d + 16, (size_t)nv * 32);
    memcpy(m->idx, d + 16 + (size_t)nv * 32, (size_t)nt * 12);
    m->nv = nv;
    m->nt = nt;
    snprintf(m->path, sizeof m->path, "%s", path);
    {   /* <id>.mesh -> id */
        const char *base = strrchr(path, '/');
        base = base ? base + 1 : path;
        char *end = NULL;
        long id = strtol(base, &end, 10);
        if (end && *end == '.' ) m->id = (int)id;
    }
    free(d);
    return 0;
}

void pes6_mesh_free(pes6_mesh *m) {
    if (!m) return;
    free(m->v);
    free(m->idx);
    memset(m, 0, sizeof *m);
}

static void add(const char *path) {
    if (L.n == L.cap) {
        int cap = L.cap ? L.cap * 2 : 8;
        pes6_mesh *p = realloc(L.m, (size_t)cap * sizeof *p);
        if (!p) return;
        L.m = p;
        L.cap = cap;
    }
    pes6_mesh m;
    if (pes6_mesh_load(path, &m) != 0) {
        fprintf(stderr, "[mesh] %s: no es P6M1 valido\n", path);
        return;
    }
    L.m[L.n++] = m;
    fprintf(stderr, "[mesh] %s: %u vertices, %u triangulos, id %d\n", path, m.nv, m.nt, m.id);
}

static void scan_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t n = strlen(e->d_name);
        if (n > 5 && !strcasecmp(e->d_name + n - 5, ".mesh")) {
            char path[700];
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            add(path);
        }
    }
    closedir(d);
}

int pes6_mesh_scan(const char *mods) {
    if (!mods || !*mods) return 0;
    char dir[600];
    snprintf(dir, sizeof dir, "%s/faces", mods);
    scan_dir(dir);
    DIR *top = opendir(mods);
    if (top) {
        struct dirent *e;
        while ((e = readdir(top)) != NULL) {
            if (e->d_name[0] == '.') continue;
            snprintf(dir, sizeof dir, "%s/%s/faces", mods, e->d_name);
            scan_dir(dir);
        }
        closedir(top);
    }
    if (L.n) fprintf(stderr, "[mesh] %d malla(s) P6M1\n", L.n);
    return L.n;
}

int pes6_mesh_count(void) { return L.n; }
const pes6_mesh *pes6_mesh_get(int i) { return i >= 0 && i < L.n ? &L.m[i] : NULL; }

const pes6_mesh *pes6_mesh_for_player(int id) {
    for (int i = 0; i < L.n; i++)
        if (L.m[i].id == id) return &L.m[i];
    return NULL;
}
