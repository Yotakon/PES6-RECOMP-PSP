/* PES6PORT -- lector nativo P6PAK (ver p6pak.h y docs/56-formato-p6pak.md). */
#include "p6pak.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

struct p6pak {
    FILE *f;
    int n;
    p6pak_entry *e;
};

p6pak *p6pak_open(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t h[16];
    if (fread(h, 1, 16, f) != 16 || le32(h) != P6PAK_MAGIC || le32(h + 4) != P6PAK_VERSION) {
        fclose(f);
        return NULL;
    }
    const uint32_t n = le32(h + 8);
    if (!n || n > (1u << 20)) { fclose(f); return NULL; }
    p6pak *p = (p6pak *)calloc(1, sizeof *p);
    if (!p) { fclose(f); return NULL; }
    p->f = f; p->n = (int)n;
    p->e = (p6pak_entry *)calloc(n, sizeof *p->e);
    if (!p->e) { p6pak_close(p); return NULL; }
    fseek(f, 0, SEEK_END);
    const long fsize = ftell(f);
    fseek(f, 16, SEEK_SET);
    uint8_t raw[32];
    for (uint32_t i = 0; i < n; i++) {
        if (fread(raw, 1, 32, f) != 32) { p6pak_close(p); return NULL; }
        p6pak_entry *e = &p->e[i];
        e->id = le32(raw); e->type = le32(raw + 4); e->flags = le32(raw + 8);
        e->offset = le32(raw + 12); e->size = le32(raw + 16); e->crc32 = le32(raw + 20);
        e->version = le32(raw + 24); e->reserved = le32(raw + 28);
        if ((uint64_t)e->offset + e->size > (uint64_t)fsize) { p6pak_close(p); return NULL; }
    }
    return p;
}

void p6pak_close(p6pak *p) {
    if (!p) return;
    if (p->f) fclose(p->f);
    free(p->e);
    free(p);
}

int p6pak_count(const p6pak *p) { return p ? p->n : 0; }

const p6pak_entry *p6pak_at(const p6pak *p, int index) {
    return p && index >= 0 && index < p->n ? &p->e[index] : NULL;
}

const p6pak_entry *p6pak_find(const p6pak *p, uint32_t id, uint32_t type) {
    if (!p) return NULL;
    for (int i = 0; i < p->n; i++)
        if (p->e[i].id == id && (!type || p->e[i].type == type)) return &p->e[i];
    return NULL;
}

uint8_t *p6pak_read(const p6pak *p, const p6pak_entry *e, size_t *outlen) {
    if (outlen) *outlen = 0;
    if (!p || !e || e->size > (64u << 20)) return NULL;
    if (e->flags & 1u) return NULL;                 /* zlib reservado: no usado en v1 */
    uint8_t *d = (uint8_t *)malloc(e->size ? e->size : 1);
    if (!d) return NULL;
    const ssize_t got = pread(fileno(p->f), d, e->size, (off_t)e->offset);
    if (got != (ssize_t)e->size) { free(d); return NULL; }
    if (e->crc32 && (uint32_t)crc32(0, d, e->size) != e->crc32) { free(d); return NULL; }
    if (outlen) *outlen = e->size;
    return d;
}

int p6pak_mesh_check(const uint8_t *d, size_t n, uint32_t *nv, uint32_t *nt, uint32_t *ns,
                     char *err, size_t errlen) {
    if (n < 32 || memcmp(d, "P6M2", 4)) { if (err) snprintf(err, errlen, "P6M2: sin firma"); return 0; }
    const uint32_t ver = le32(d + 4), nverts = le32(d + 8), ntris = le32(d + 12), nsec = le32(d + 16);
    if (ver != 1) { if (err) snprintf(err, errlen, "P6M2: version %u", ver); return 0; }
    const uint64_t need = 32ull + (uint64_t)nverts * 48 + (uint64_t)ntris * 12 + (uint64_t)nsec * 32;
    if (need > n) { if (err) snprintf(err, errlen, "P6M2: faltan datos (%llu > %zu)", (unsigned long long)need, n); return 0; }
    const uint8_t *ix = d + 32 + (size_t)nverts * 48;
    for (uint32_t i = 0; i < ntris * 3; i++) {
        if (le32(ix + 4ull * i) >= nverts) { if (err) snprintf(err, errlen, "P6M2: indice fuera"); return 0; }
    }
    if (nv) *nv = nverts; if (nt) *nt = ntris; if (ns) *ns = nsec;
    return 1;
}

int p6pak_tex_check(const uint8_t *d, size_t n, uint32_t *w, uint32_t *h, uint32_t *fmt,
                    char *err, size_t errlen) {
    if (n < 32 || memcmp(d, "P6TX", 4)) { if (err) snprintf(err, errlen, "P6TX: sin firma"); return 0; }
    const uint32_t ver = le32(d + 4), width = le32(d + 8), height = le32(d + 12), f = le32(d + 16);
    const uint32_t pal = le32(d + 24);
    if (ver != 1 || !width || !height || width > 1024 || height > 1024 || (f != 4 && f != 8)) {
        if (err) snprintf(err, errlen, "P6TX: cabecera invalida"); return 0; }
    const uint64_t px = f == 4 ? (uint64_t)width * height / 2 : (uint64_t)width * height;
    const uint64_t need = 32ull + (uint64_t)pal * 4 + px;
    if (need > n) { if (err) snprintf(err, errlen, "P6TX: faltan datos"); return 0; }
    if (w) *w = width; if (h) *h = height; if (fmt) *fmt = f;
    return 1;
}
