/* PES6PORT — lector FMDL (PES 2019/2020/2021), FPK foxfpk y comun de dt00_x64.cpk. */
#ifndef PES6_PES2021_FMDL_H
#define PES6_PES2021_FMDL_H

#include <stddef.h>
#include <stdint.h>

typedef struct { float x, y, z; } p21_v3;
typedef struct { float u, v; } p21_v2;

typedef struct {
    char name[64];
    int parent;
    float pivot[3];
} p21_bone;

typedef struct {
    int nv, nt, mat, bone_group;
    uint32_t *I;          /* nt*3 */
    p21_v3 *P, *N;
    p21_v2 *U;
    float *W;             /* nv * m->nbones (solo si se pidio); NULL si no */
} p21_fmesh;

typedef struct {
    int nmesh, nmat, nbones;
    p21_fmesh *meshes;
    char (*mat_names)[64];
    p21_bone *bones;
} p21_fmdl;

void p21_fmdl_free(p21_fmdl *m);
/* Carga un FMDL; want_weights pide el rig/pesos por malla. require_nrm exige use=2. */
int p21_fmdl_load(const char *path, p21_fmdl *m, int want_weights, int require_nrm,
                  char *err, size_t errlen);
int p21_fmdl_load_mem(const uint8_t *d, size_t len, p21_fmdl *m, int want_weights, int require_nrm,
                      char *err, size_t errlen);

/* Comun de dt00_x64.cpk: eye_new.fmdl, eye_color_sub_XX.ftex, etc. */
typedef struct {
    uint8_t *eye_fmdl; size_t eye_len;
    uint8_t *mouth_fmdl; size_t mouth_len;
    uint8_t *oral_ftex; size_t oral_len;
    uint8_t *eyelash_ftex; size_t eyelash_len;
    uint8_t *sclera_ftex; size_t sclera_len;
    uint8_t *color_ftex; size_t color_len;
} p21_common;

void p21_common_free(p21_common *c);
int p21_common_load(const char *dt00_cpk, int eye_color, p21_common *c, char *err, size_t errlen);

/* Busca un archivo (basename) recursivamente bajo root; devuelve 1 y escribe ruta. */
int p21_find_file(const char *root, const char *basename, char *out, size_t outcap);

#endif
