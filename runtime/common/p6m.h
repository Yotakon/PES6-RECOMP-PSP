/* PES6PORT — formato unico de modelo P6M v1 (docs/59).
 *
 * Un solo formato de archivo para modelos: geometria por secciones, materiales,
 * texturas embebidas, morphs, esqueleto, skin (pesos en vertices + invBind en huesos)
 * y animaciones. El runtime adapta P6M a pes6_ge_mesh; las herramientas leen/escriben
 * P6M. Los P6M1/P6M2/P6MF antiguos solo se importan para migrar.
 */
#ifndef PES6_P6M_H
#define PES6_P6M_H

#include <stddef.h>
#include <stdint.h>

#define P6M_MAGIC "P6M "
#define P6M_VERSION 1u

enum { P6M_BLK_GEOM = 1, P6M_BLK_MATL = 2, P6M_BLK_TEX = 3, P6M_BLK_MORPH = 4,
       P6M_BLK_SKEL = 5, P6M_BLK_ANIM = 6 };

typedef struct {
    uint32_t node, cat, mat, first_index, index_count, flags, src34, src40;
} p6m_section;

typedef struct {
    char name[32];
    int tex;                        /* indice en p6m_model.tex, -1 sin textura */
    uint32_t flags;
    uint8_t atest, atest_func, atest_ref, atest_mask;
    uint8_t blend, blend_a, blend_b, blend_eq;
    uint8_t cull;
    float uv_scale[2], uv_offset[2];
    float base_color[4];
} p6m_mat;

typedef struct {
    int w, h, fmt, npal;            /* fmt 0 = RGBA8 lineal en data (R,G,B,A) */
    uint8_t *data;                  /* w*h*4 bytes RGBA */
    size_t len;
} p6m_tex;

typedef struct {
    char name[32];
    uint32_t count;
    uint32_t *vidx;
    float *dv;                      /* count * 3 */
} p6m_morph_chan;

typedef struct {
    uint32_t parent;                /* 0xFFFFFFFF = raiz */
    char name[32];
    float t[3], r[4], s[3];         /* TRS local; r = quaternario x,y,z,w */
    float inv_bind[16];             /* 4x4 column-major (como glTF) */
} p6m_bone;

typedef struct {
    uint32_t bone, path, nkeys;     /* path 0 T, 1 R, 2 S */
    float *times;                   /* nkeys */
    float *vals;                    /* nkeys * 4: xyz/w o xyzw */
} p6m_chan;

typedef struct {
    char name[32];
    float duration, fps;
    uint32_t nch;
    p6m_chan *ch;
} p6m_anim;

typedef struct {
    uint32_t flags;
    uint32_t nv, nt, nsec;
    float *pos;                     /* nv*3 */
    float *nrm;                     /* nv*3 */
    float *uv;                      /* nv*2 */
    uint8_t *rgba;                  /* nv*4 */
    uint8_t *joints;                /* nv*4 */
    uint8_t *weights;               /* nv*4, 0..128 suman 128 (o 0 rigido) */
    uint32_t *idx;                  /* nt*3 */
    p6m_section *sec;

    uint32_t nmats;
    p6m_mat *mats;
    uint32_t ntex;
    p6m_tex *tex;

    uint32_t part[3];
    uint32_t nmorph;
    p6m_morph_chan *morph;

    uint32_t nbones;
    p6m_bone *bones;
    uint32_t nanims;
    p6m_anim *anims;

    char source[128];               /* ruta o nombre original, informativo */
} p6m_model;

void p6m_model_init(p6m_model *m);
void p6m_model_free(p6m_model *m);

/* Lee/escribe el contenedor P6M v1. 0 = bien, -1 = error con motivo en err. */
int p6m_model_load(const uint8_t *data, size_t len, p6m_model *m, char *err, size_t errlen);
int p6m_model_save(const p6m_model *m, uint8_t **out, size_t *outlen, char *err, size_t errlen);
int p6m_file_load(const char *path, p6m_model *m, char *err, size_t errlen);
int p6m_file_save(const char *path, const p6m_model *m, char *err, size_t errlen);

/* Importa a p6m_model (memoria) desde P6M, P6M1 (.mesh/.morf), OBJ, glTF/GLB.
 * Devuelve 0 = bien. El formato se elige por extension/contenido. */
int p6m_import_file(const char *path, p6m_model *m, char *err, size_t errlen);

/* Utilidades para importadores/conversores. */
int p6m_add_tex_rgba(p6m_model *m, const uint8_t *rgba, int w, int h);
int p6m_add_mat(p6m_model *m, const p6m_mat *mat);
void p6m_mat_default(p6m_mat *mat);

#endif
