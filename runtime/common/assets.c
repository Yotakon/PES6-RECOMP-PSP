/* PES6PORT -- indice de assets P6M del runtime (ver assets.h). */
#include "assets.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define MAX_ASSETS 512

static struct {
    pes6_p6m_asset e[MAX_ASSETS];
    int n;
    char dir[1024];
} A;

static int cmp_asset(const void *a, const void *b) {
    const pes6_p6m_asset *x = (const pes6_p6m_asset *)a, *y = (const pes6_p6m_asset *)b;
    if (x->stadium != y->stadium) return x->stadium - y->stadium;
    if (x->variant != y->variant) return x->variant - y->variant;
    return x->slot - y->slot;
}

static int parse_name(const char *name, int *st, int *var, int *slot) {
    *var = 0;
    if (sscanf(name, "stadium_%d_slot%d.p6m", st, slot) == 2) return 1;
    if (sscanf(name, "stadium_%d_v%d_slot%d.p6m", st, var, slot) == 3) return 1;
    return 0;
}

static void scan_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && A.n < MAX_ASSETS) {
        int st, var, slot;
        if (!parse_name(e->d_name, &st, &var, &slot)) continue;
        if (st < 0 || st > 255 || var < 0 || var > 7 || slot < 0 || slot > 255) continue;
        pes6_p6m_asset *q = &A.e[A.n];
        snprintf(q->file, sizeof q->file, "%s", e->d_name);
        snprintf(q->path, sizeof q->path, "%s/%s", dir, e->d_name);
        struct stat sb;
        if (stat(q->path, &sb) != 0 || !S_ISREG(sb.st_mode)) continue;
        q->stadium = st; q->variant = var; q->slot = slot;
        A.n++;
    }
    closedir(d);
}

int pes6_assets_init(const char *root) {
    pes6_assets_shutdown();
    const char *env = getenv("PES6_ASSETS");
    char base[1024];
    if (env && *env) snprintf(base, sizeof base, "%s", env);
    else snprintf(base, sizeof base, "%s/assets/stadiums", root && *root ? root : ".");
    struct stat sb;
    if (stat(base, &sb) == 0 && S_ISREG(sb.st_mode)) {
        /* PES6_ASSETS puede ser un .p6m suelto: se indexa como el que diga su nombre. */
        const char *nm = strrchr(base, '/');
        nm = nm ? nm + 1 : base;
        int st, var, slot;
        if (parse_name(nm, &st, &var, &slot) && A.n < MAX_ASSETS) {
            pes6_p6m_asset *q = &A.e[A.n++];
            q->stadium = st; q->variant = var; q->slot = slot;
            snprintf(q->file, sizeof q->file, "%s", nm);
            snprintf(q->path, sizeof q->path, "%s", base);
            snprintf(A.dir, sizeof A.dir, "%s", base);
            const char *sl = strrchr(A.dir, '/');
            if (sl) A.dir[sl - A.dir] = 0; else A.dir[0] = 0;
        }
    } else {
        snprintf(A.dir, sizeof A.dir, "%s", base);
        scan_dir(base);
        /* Tambien acepta los .p6m sueltos directamente en <raiz>/assets. */
        if (!(env && *env)) {
            char alt[1100];
            snprintf(alt, sizeof alt, "%s/assets", root && *root ? root : ".");
            if (strcmp(alt, base) != 0) scan_dir(alt);
        }
    }
    qsort(A.e, (size_t)A.n, sizeof A.e[0], cmp_asset);
    if (A.n) fprintf(stderr, "[assets] %d malla(s) P6M de estadio en %s\n", A.n, base);
    return A.n;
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
