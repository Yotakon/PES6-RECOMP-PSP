/* PES6PORT -- indice de assets P6M del runtime (ver assets.h).
 *
 * Lee los .p6pak de <raiz>/assets/stadiums, <raiz>/assets/stadiums.p6pak (contenedor P6PAK v1,
 * docs/56 y docs/80) y los `.p6m` sueltos. El contenedor tiene prioridad: una entrada
 * P6PAK type=2 MESH con payload P6M se carga por offset/CRC sin copiar el contenedor a
 * RAM; los .p6m sueltos siguen sirviendo para desarrollo y compatibilidad. */
#include "assets.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define MAX_ASSETS 4096       /* 36 estadios x 6 variantes: 2586 mallas */
#define P6PAK_MESH 2u
#define P6PAK_CROWD 11u       /* banco de cuadros del publico animado */
#define P6PAK_NET 12u
#define P6PAK_GRID 13u
#define P6PAK_BLOB 14u
#define P6PAK_MAX_INDEX 4096u

static struct {
    pes6_p6m_asset e[MAX_ASSETS];
    int n;
    char dir[1024];
    int from_p6pak;
    struct crowd_ref { char path[1024]; uint32_t off, size, crc; } crowd[2];
    struct crowd_ref net[64][6];              /* redes por estadio y variante */
    struct shadow_ref { char path[512]; uint32_t off, size, crc; } grid[64][8], blob[64][8];
} A;

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int cmp_asset(const void *a, const void *b) {
    const pes6_p6m_asset *x = (const pes6_p6m_asset *)a, *y = (const pes6_p6m_asset *)b;
    if (x->stadium != y->stadium) return x->stadium - y->stadium;
    if (x->variant != y->variant) return x->variant - y->variant;
    return x->slot - y->slot;
}

static int have_slot(int st, int var, int slot) {
    for (int i = 0; i < A.n; i++)
        if (A.e[i].stadium == st && A.e[i].variant == var && A.e[i].slot == slot) return 1;
    return 0;
}

static int parse_name(const char *name, int *st, int *var, int *slot) {
    *var = 0;
    if (sscanf(name, "stadium_%d_slot%d.p6m", st, slot) == 2) return 1;
    if (sscanf(name, "stadium_%d_v%d_slot%d.p6m", st, var, slot) == 3) return 1;
    return 0;
}

static void set_logical_name(char *out, size_t n, int st, int var, int slot) {
    if (var) snprintf(out, n, "stadium_%02d_v%d_slot%02d.p6m", st, var, slot);
    else snprintf(out, n, "stadium_%02d_slot%02d.p6m", st, slot);
}

static void scan_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && A.n < MAX_ASSETS) {
        int st, var, slot;
        if (!parse_name(e->d_name, &st, &var, &slot)) continue;
        if (st < 0 || st > 255 || var < 0 || var > 7 || slot < 0 || slot > 255) continue;
        if (have_slot(st, var, slot)) continue;        /* ya viene del P6PAK */
        char path[1200];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        struct stat sb;
        if (stat(path, &sb) != 0 || !S_ISREG(sb.st_mode)) continue;
        pes6_p6m_asset *q = &A.e[A.n++];
        memset(q, 0, sizeof *q);
        snprintf(q->file, sizeof q->file, "%s", e->d_name);
        snprintf(q->path, sizeof q->path, "%s", path);
        q->stadium = st; q->variant = var; q->slot = slot;
    }
    closedir(d);
}

/* Indexa las entradas type=2 MESH con payload P6M de un contenedor P6PAK v1. Solo lee
 * cabecera+indice (32 B/entrada) y valida rangos/version; el CRC del payload se comprueba
 * al cargar cada malla en p6mesh.c. Devuelve entradas anadidas o -1 si no es P6PAK v1. */
static int scan_p6pak(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    const long flen = ftell(f);
    if (flen < 16 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return -1; }
    uint8_t h[16];
    if (fread(h, 1, 16, f) != 16 || memcmp(h, "P6PK", 4) || rd32(h + 4) != 1) { fclose(f); return -1; }
    const uint32_t n = rd32(h + 8);
    const uint64_t idx_end = 16ull + (uint64_t)n * 32ull;
    if (n > P6PAK_MAX_INDEX || idx_end > (uint64_t)flen) { fclose(f); return -1; }
    uint8_t *idx = (uint8_t *)malloc((size_t)n * 32u);
    if (!idx) { fclose(f); return -1; }
    if (n && fread(idx, 1, (size_t)n * 32u, f) != (size_t)n * 32u) { free(idx); fclose(f); return -1; }
    int added = 0;
    for (uint32_t i = 0; i < n && A.n < MAX_ASSETS; i++) {
        const uint8_t *e = idx + 32u * i;
        const uint32_t id = rd32(e), type = rd32(e + 4);
        const uint32_t off = rd32(e + 12), size = rd32(e + 16), crc = rd32(e + 20);
        const uint32_t ver = rd32(e + 24);
        if (type == P6PAK_CROWD && id >> 24 == P6PAK_CROWD && (id & 0xFFFFFFu) < 2u) {
            struct crowd_ref *c = &A.crowd[id & 1u];
            if (ver == 1 && off >= idx_end && (uint64_t)off + size <= (uint64_t)flen && !c->size) {
                snprintf(c->path, sizeof c->path, "%s", path);
                c->off = off; c->size = size; c->crc = crc;
            }
            continue;
        }
        if (type == P6PAK_NET && id >> 24 == P6PAK_NET) {
            const unsigned v = (id >> 16) & 0xFFu, s = (id >> 8) & 0xFFu;
            if (ver == 1 && s < 64 && v < 6 && off >= idx_end &&
                (uint64_t)off + size <= (uint64_t)flen && !A.net[s][v].size) {
                struct crowd_ref *c = &A.net[s][v];
                snprintf(c->path, sizeof c->path, "%s", path);
                c->off = off; c->size = size; c->crc = crc;
            }
            continue;
        }
        if (type == P6PAK_GRID || type == P6PAK_BLOB) {
            const int var = (int)((id >> 16) & 0xFFu), st = (int)((id >> 8) & 0xFFu);
            if (st < 64 && var < 8 && ver == 1 && off >= idx_end && (uint64_t)off + size <= (uint64_t)flen) {
                struct shadow_ref *r = type == P6PAK_GRID ? &A.grid[st][var] : &A.blob[st][var];
                if (!r->path[0]) {
                    snprintf(r->path, sizeof r->path, "%s", path);
                    r->off = off; r->size = size; r->crc = crc;
                }
            }
            continue;
        }
        if (type != P6PAK_MESH || id >> 24 != P6PAK_MESH) continue;
        const int variant = (int)((id >> 16) & 0xFFu);
        const int stadium = (int)((id >> 8) & 0xFFu);
        const int slot = (int)(id & 0xFFu);
        if (variant > 7 || stadium > 255 || slot > 255) continue;
        if (ver != 1 || off < idx_end || (uint64_t)off + size > (uint64_t)flen || size < 4) continue;
        if (have_slot(stadium, variant, slot)) continue;
        uint8_t magic[4];
        if (fseek(f, (long)off, SEEK_SET) != 0 || fread(magic, 1, 4, f) != 4 || memcmp(magic, "P6M ", 4))
            continue;
        pes6_p6m_asset *q = &A.e[A.n++];
        memset(q, 0, sizeof *q);
        q->stadium = stadium; q->variant = variant; q->slot = slot;
        set_logical_name(q->file, sizeof q->file, stadium, variant, slot);
        snprintf(q->path, sizeof q->path, "%s", path);
        q->entry_off = off; q->entry_size = size; q->entry_crc = crc;
        added++;
    }
    free(idx);
    fclose(f);
    if (added > 0) {
        A.from_p6pak = 1;
        fprintf(stderr, "[assets] P6PAK %s: %d malla(s) P6M de estadio\n", path, added);
    }
    return added;
}

static int ends_with_p6pak(const char *s) {
    const size_t n = strlen(s);
    return n >= 6 && strcasecmp(s + n - 6, ".p6pak") == 0;
}

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* Todos los .p6pak de la carpeta (p. ej. uno por estadio), en orden de nombre para que la
 * prioridad entre entradas repetidas no dependa del sistema de archivos. */
static void scan_p6pak_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    char *names[256];
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && n < 256)
        if (e->d_name[0] != '.' && ends_with_p6pak(e->d_name) && (names[n] = strdup(e->d_name)) != NULL)
            n++;
    closedir(d);
    qsort(names, (size_t)n, sizeof names[0], cmp_str);
    for (int i = 0; i < n; i++) {
        char path[1300];
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        struct stat sb;
        if (stat(path, &sb) == 0 && S_ISREG(sb.st_mode)) scan_p6pak(path);
        free(names[i]);
    }
}

int pes6_assets_init(const char *root) {
    pes6_assets_shutdown();
    const char *env = getenv("PES6_ASSETS");
    char base[1024];
    if (env && *env) snprintf(base, sizeof base, "%s", env);
    else snprintf(base, sizeof base, "%s/assets/stadiums", root && *root ? root : ".");
    struct stat sb;
    if (stat(base, &sb) == 0 && S_ISREG(sb.st_mode)) {
        if (ends_with_p6pak(base)) {
            scan_p6pak(base);
            snprintf(A.dir, sizeof A.dir, "%s", base);
            const char *sl = strrchr(A.dir, '/');
            if (sl) A.dir[sl - A.dir] = 0; else A.dir[0] = 0;
        } else {
            /* PES6_ASSETS puede ser un .p6m suelto: se indexa como el que diga su nombre. */
            const char *nm = strrchr(base, '/');
            nm = nm ? nm + 1 : base;
            int st, var, slot;
            if (parse_name(nm, &st, &var, &slot) && A.n < MAX_ASSETS) {
                pes6_p6m_asset *q = &A.e[A.n++];
                memset(q, 0, sizeof *q);
                q->stadium = st; q->variant = var; q->slot = slot;
                snprintf(q->file, sizeof q->file, "%s", nm);
                snprintf(q->path, sizeof q->path, "%s", base);
                snprintf(A.dir, sizeof A.dir, "%s", base);
                const char *sl = strrchr(A.dir, '/');
                if (sl) A.dir[sl - A.dir] = 0; else A.dir[0] = 0;
            }
        }
    } else {
        snprintf(A.dir, sizeof A.dir, "%s", base);
        if (env && *env) {
            scan_p6pak_dir(base);
            scan_dir(base);
        } else {
            scan_p6pak_dir(base);       /* antes: ganan a un stadiums.p6pak anterior */
            char pp[1300];
            snprintf(pp, sizeof pp, "%s/assets/stadiums.p6pak", root && *root ? root : ".");
            struct stat psb;
            if (stat(pp, &psb) == 0 && S_ISREG(psb.st_mode)) scan_p6pak(pp);
            scan_dir(base);
            /* Tambien acepta los .p6m sueltos directamente en <raiz>/assets. */
            char alt[1100];
            snprintf(alt, sizeof alt, "%s/assets", root && *root ? root : ".");
            if (strcmp(alt, base) != 0) scan_dir(alt);
        }
    }
    qsort(A.e, (size_t)A.n, sizeof A.e[0], cmp_asset);
    if (A.n) fprintf(stderr, "[assets] %d malla(s) P6M de estadio en %s%s\n", A.n, base,
                     A.from_p6pak ? " (con P6PAK)" : "");
    return A.n;
}

int pes6_assets_shadow(int stadium, int variant, int blob,
                       const char **path, uint32_t *off, uint32_t *size, uint32_t *crc) {
    if (stadium < 0 || stadium >= 64 || variant < 0 || variant >= 8) return 0;
    const struct shadow_ref *r = blob ? &A.blob[stadium][variant] : &A.grid[stadium][variant];
    if (!r->path[0]) return 0;
    if (path) *path = r->path;
    if (off) *off = r->off;
    if (size) *size = r->size;
    if (crc) *crc = r->crc;
    return 1;
}

int pes6_assets_crowd(int bank, const char **path, uint32_t *off, uint32_t *size, uint32_t *crc) {
    if (bank < 0 || bank > 1 || !A.crowd[bank].size) return 0;
    *path = A.crowd[bank].path; *off = A.crowd[bank].off;
    *size = A.crowd[bank].size; *crc = A.crowd[bank].crc;
    return 1;
}

int pes6_assets_net(int stadium, int variant, const char **path, uint32_t *off, uint32_t *size, uint32_t *crc) {
    if (stadium < 0 || stadium >= 64 || variant < 0 || variant >= 6 || !A.net[stadium][variant].size) return 0;
    const struct crowd_ref *c = &A.net[stadium][variant];
    *path = c->path; *off = c->off; *size = c->size; *crc = c->crc;
    return 1;
}

void pes6_assets_shutdown(void) { memset(&A, 0, sizeof A); }
int pes6_assets_count(void) { return A.n; }
const pes6_p6m_asset *pes6_assets_at(int i) { return (i >= 0 && i < A.n) ? &A.e[i] : NULL; }
const char *pes6_assets_dir(void) { return A.dir; }

const pes6_p6m_asset *pes6_assets_find_variant(int stadium, int variant, int slot) {
    for (int i = 0; i < A.n; i++)
        if (A.e[i].stadium == stadium && A.e[i].variant == variant && A.e[i].slot == slot)
            return &A.e[i];
    return NULL;
}

const pes6_p6m_asset *pes6_assets_find(int stadium, int slot) {
    return pes6_assets_find_variant(stadium, 0, slot);
}

int pes6_assets_has_stadium(int stadium) {
    return pes6_assets_find(stadium, 8) != NULL;
}
