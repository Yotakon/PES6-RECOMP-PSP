/* PES6PORT -- banco nativo de assets P6PAK (ver assets.h). */
#include "assets.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define MAX_PACKS 64

static struct {
    p6pak *p[MAX_PACKS];
    char path[MAX_PACKS][900];
    int n;
    int entries;
} A;

static int cmp_str(const void *a, const void *b) {
    return strcasecmp((const char *)a, (const char *)b);
}

static int add_pack(const char *path) {
    if (A.n >= MAX_PACKS) return 0;
    p6pak *p = p6pak_open(path);
    if (!p) {
        fprintf(stderr, "[assets] %s: P6PAK invalido\n", path);
        return 0;
    }
    A.p[A.n] = p;
    snprintf(A.path[A.n], sizeof A.path[0], "%s", path);
    A.entries += p6pak_count(p);
    A.n++;
    fprintf(stderr, "[assets] pack %s: %d entradas\n", path, p6pak_count(p));
    return 1;
}

int pes6_assets_init(const char *root) {
    pes6_assets_shutdown();
    const char *env = getenv("PES6_ASSETS");
    char base[900];
    if (env && *env) snprintf(base, sizeof base, "%s", env);
    else snprintf(base, sizeof base, "%s/assets", root && *root ? root : ".");
    struct stat st;
    if (stat(base, &st) != 0) {
        fprintf(stderr, "[assets] sin carpeta %s\n", base);
        return 0;
    }
    if (S_ISREG(st.st_mode)) { add_pack(base); return A.n; }
    DIR *d = opendir(base);
    if (!d) return 0;
    char names[MAX_PACKS][256];
    int nn = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && nn < MAX_PACKS) {
        const size_t l = strlen(e->d_name);
        if (l > 6 && !strcasecmp(e->d_name + l - 6, ".p6pak"))
            snprintf(names[nn++], sizeof names[0], "%s", e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)nn, sizeof names[0], cmp_str);
    for (int i = 0; i < nn; i++) {
        char full[1200];
        snprintf(full, sizeof full, "%s/%s", base, names[i]);
        add_pack(full);
    }
    if (A.n) fprintf(stderr, "[assets] %d pack(s), %d entradas en %s\n", A.n, A.entries, base);
    return A.n;
}

void pes6_assets_shutdown(void) {
    for (int i = 0; i < A.n; i++) p6pak_close(A.p[i]);
    memset(&A, 0, sizeof A);
}

int pes6_assets_pack_count(void) { return A.n; }
int pes6_assets_entry_count(void) { return A.entries; }

const p6pak_entry *pes6_assets_find(uint32_t id, uint32_t type) {
    for (int i = 0; i < A.n; i++) {
        const p6pak_entry *e = p6pak_find(A.p[i], id, type);
        if (e) return e;
    }
    return NULL;
}

uint8_t *pes6_assets_read(uint32_t id, uint32_t type, size_t *len) {
    for (int i = 0; i < A.n; i++) {
        const p6pak_entry *e = p6pak_find(A.p[i], id, type);
        if (e) return p6pak_read(A.p[i], e, len);
    }
    return NULL;
}

int pes6_assets_mesh_load(uint32_t id, pes6_asset_mesh *out) {
    memset(out, 0, sizeof *out);
    size_t n = 0;
    uint8_t *d = pes6_assets_read(id, P6PAK_MESH, &n);
    if (!d) return 0;
    char err[128] = "";
    uint32_t nv = 0, nt = 0, ns = 0;
    if (!p6pak_mesh_check(d, n, &nv, &nt, &ns, err, sizeof err)) {
        fprintf(stderr, "[assets] malla %08X: %s\n", id, err);
        free(d);
        return 0;
    }
    out->raw = d; out->raw_len = n;
    /* cabecera: "P6M2" ver nverts ntris nsec flags nbones res */
    uint32_t w[7];
    memcpy(w, d + 4, sizeof w);
    out->flags = w[4]; out->nverts = w[1]; out->ntris = w[2]; out->nsec = w[3]; out->nbones = w[5];
    out->verts = d + 32;
    out->indices = (const uint32_t *)(d + 32 + (size_t)nv * 48);
    out->sections = d + 32 + (size_t)nv * 48 + (size_t)nt * 12;
    return 1;
}

void pes6_assets_mesh_free(pes6_asset_mesh *m) {
    if (!m) return;
    free(m->raw);
    memset(m, 0, sizeof *m);
}

int pes6_assets_tex_load(uint32_t id, pes6_asset_tex *out) {
    memset(out, 0, sizeof *out);
    size_t n = 0;
    uint8_t *d = pes6_assets_read(id, P6PAK_TEX, &n);
    if (!d) return 0;
    char err[128] = "";
    uint32_t w = 0, h = 0, fmt = 0;
    if (!p6pak_tex_check(d, n, &w, &h, &fmt, err, sizeof err)) {
        fprintf(stderr, "[assets] textura %08X: %s\n", id, err);
        free(d);
        return 0;
    }
    uint32_t hd[8];
    memcpy(hd, d, sizeof hd);
    out->raw = d; out->raw_len = n;
    out->w = w; out->h = h; out->fmt = fmt;
    out->flags = hd[5]; out->pal_count = hd[6];
    out->palette = d + 32;
    out->pixels = d + 32 + (size_t)out->pal_count * 4;
    return 1;
}

void pes6_assets_tex_free(pes6_asset_tex *t) {
    if (!t) return;
    free(t->raw);
    memset(t, 0, sizeof *t);
}

uint32_t *pes6_assets_tex_rgba(const pes6_asset_tex *t) {
    if (!t || !t->w || !t->h || !t->palette || !t->pixels) return NULL;
    uint32_t *px = (uint32_t *)malloc((size_t)t->w * t->h * sizeof *px);
    if (!px) return NULL;
    if (t->fmt == 8) {
        for (uint32_t i = 0; i < t->w * t->h; i++) {
            uint32_t c = t->pixels[i];
            if (c >= t->pal_count) c = 0;
            const uint8_t *q = t->palette + (size_t)c * 4;
            px[i] = (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
        }
    } else {
        for (uint32_t i = 0; i < t->w * t->h; i++) {
            uint8_t b = t->pixels[i >> 1];
            uint32_t c = (i & 1) ? (b >> 4) : (b & 15);
            if (c >= t->pal_count) c = 0;
            const uint8_t *q = t->palette + (size_t)c * 4;
            px[i] = (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
        }
    }
    return px;
}
