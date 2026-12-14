/* PES6PORT — carga de modelos VIF de PS2 desde los mods (ver vifmods.h). */
#include "vifmods.h"

#include <dirent.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "vif.h"

static unsigned char *read_all(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n <= 0) { fclose(f); return NULL; }
    rewind(f);
    unsigned char *p = malloc((size_t)n);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); fclose(f); return NULL; }
    fclose(f);
    *size = (size_t)n;
    return p;
}

/* The models stay loaded (the drawing needs them): <id>.vif names the player for a body. */
#define VIF_MODELS_MAX 160          /* los 149 cuerpos de PS2 */
static struct { pes6_vif_model m, lod1; int has_lod1; char name[64]; } g_vif[VIF_MODELS_MAX];
static int g_nvif;

int pes6_vif_model_count(void) { return g_nvif; }
const pes6_vif_model *pes6_vif_model_get(int i, const char **name) {
    if (i < 0 || i >= g_nvif) return NULL;
    if (name) *name = g_vif[i].name;
    return &g_vif[i].m;
}

const pes6_vif_model *pes6_vif_model_lod1(int i) {
    return i >= 0 && i < g_nvif && g_vif[i].has_lod1 ? &g_vif[i].lod1 : NULL;
}

static void log_model(const char *tag, const char *path, const pes6_vif_model *m) {
    int verts = 0, tris = 0, groups = 0;
    for (int i = 0; i < m->nchunks; i++) {
        verts += m->chunks[i].nverts;
        tris += m->chunks[i].ntris;
        groups += m->chunks[i].ngroups;
    }
    fprintf(stderr, "[vif] %s: %s: %d trozos, %d grupos, %d vertices, %d triangulos, %d nodos\n",
            tag, path, m->nchunks, groups, verts, tris, m->nnodes);
    if (getenv("PES6_VIF_BONES")) {
        /* La lista de huesos (+0x90): n1 de la tabla 1 (las 19 animadas, iguales PS2/PSP) y n2 de la
         * tabla 2 (locales); las ranuras de cada grupo son (direccion - base) / 4. docs/48. */
        for (int i = 0; i < m->nchunks; i++) {
            const pes6_vif_chunk *ch = &m->chunks[i];
            fprintf(stderr, "[vifbones] trozo %2d nodo %d cat %2d base %d t1 %d t2 %d:",
                    i, ch->node_id, ch->cat, ch->bone_base, ch->n1, ch->n2);
            for (int k = 0; k < ch->n1 + ch->n2 && k < 32; k++)
                fprintf(stderr, " %s%d", k < ch->n1 ? "t1:" : "t2:", ch->bone_list ? ch->bone_list[k] : -1);
            fprintf(stderr, "\n");
            if (ch->ngroups)
                fprintf(stderr, "[vifbones]   grupo 0: %d ranuras: %d %d %d %d\n", ch->ngroups,
                        ch->groups[0].slots[0], ch->groups[0].slots[1], ch->groups[0].slots[2],
                        ch->groups[0].slots[3]);
        }
    }
}

int pes6_vif_load_file(const char *path) {
    size_t size = 0;
    unsigned char *data = read_all(path, &size);
    if (!data) {
        fprintf(stderr, "[vif] no puedo leer %s\n", path);
        return -1;
    }
    pes6_vif_model m;
    if (pes6_vif_load_entry(data, size, 0, &m) != 0) {
        fprintf(stderr, "[vif] %s: %s\n", path, m.err);
        free(data);
        return -1;
    }
    log_model("mod", path, &m);
    if (g_nvif < VIF_MODELS_MAX) {
        g_vif[g_nvif].m = m;                       /* kept: the mesh is built from it */
        g_vif[g_nvif].has_lod1 = pes6_vif_load_entry(data, size, 1, &g_vif[g_nvif].lod1) == 0;
        const char *base = strrchr(path, '/');
        snprintf(g_vif[g_nvif].name, sizeof g_vif[g_nvif].name, "%s", base ? base + 1 : path);
        g_nvif++;
    } else {
        pes6_vif_free(&m);
    }
    free(data);
    return 0;
}

static int has_model_ext(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    return !strcasecmp(dot, ".vif") || !strcasecmp(dot, ".bin");
}

int pes6_vif_scan(const char *mods) {
    int loaded = 0;
    const char *env = getenv("PES6_VIF");
    if (env && *env) loaded += pes6_vif_load_file(env) == 0;
    if (!mods || !*mods) return loaded;

    {   /* the layout of the mods folder itself: <mods>/models/*.vif (what the app uses on the phone) */
        char dir[1200];
        snprintf(dir, sizeof dir, "%s/models", mods);
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *f;
            while ((f = readdir(d)) != NULL) {
                if (f->d_name[0] == '.' || !has_model_ext(f->d_name)) continue;
                char path[1600];
                snprintf(path, sizeof path, "%s/%s", dir, f->d_name);
                struct stat st;
                if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
                if (pes6_vif_load_file(path) == 0) loaded++;
            }
            closedir(d);
        }
    }
    DIR *top = opendir(mods);
    if (!top) return loaded;
    struct dirent *e;
    while ((e = readdir(top)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char dir[1200];
        snprintf(dir, sizeof dir, "%s/%s/models", mods, e->d_name);
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *f;
        while ((f = readdir(d)) != NULL) {
            if (f->d_name[0] == '.' || !has_model_ext(f->d_name)) continue;
            char path[1600];
            snprintf(path, sizeof path, "%s/%s", dir, f->d_name);
            struct stat st;
            if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            if (pes6_vif_load_file(path) == 0) loaded++;
        }
        closedir(d);
    }
    closedir(top);
    if (loaded) fprintf(stderr, "[vif] %d modelo(s) VIF de PS2 en %s\n", loaded, mods);
    return loaded;
}
