/* PES6PORT — mallas de cara/pelo en P6M nativo (formato unico P6M v1).
 *
 * Cada pieza guarda su geometria (xv[8]: x,y,z,u,v,nx,ny,nz), su TEX embebida en el P6M y sus
 * 15 morphs `gesture_*`. Una cabeza nativa es un P6M empaquetado con materiales cara/pelo/boca/
 * ojos/eyeline/pestanas/oclusion; mesh.c lo reparte en piezas encadenadas.
 */
#ifndef PES6_MESH_H
#define PES6_MESH_H

#include <stdint.h>

#define PES6_MORPHS 15   /* gestos de una cara: los mismos en PC, PS2 y PSP */

typedef struct pes6_mesh {
    float *v;            /* 8 floats por vértice */
    uint32_t nv;
    uint32_t *idx;       /* 3 índices por triángulo */
    uint32_t nt;
    uint32_t part[3];    /* triángulos de ojos, cuencas y boca, al final y en ese orden (solo
                          * caras PES 6 PC: cada pieza usa la textura del juego de su trozo) */
    int part3_on;        /* MOR2.part[3] > 0: cara PES 6 PC dibujada por ranuras (nativo, sin flags) */
    int hair_p6m1;       /* MATL.flags P6M_MATF_HAIR_P6M1: pelo PES 6 PC a dos pasadas */
    int id;              /* id de jugador si el nombre es <id>.p6m, si no -1 */
    int is_hair;         /* viene de hair/: no es la cabeza de nadie */
    int is_mouth;        /* viene de mouth/: dientes/boca interior de una cara */
    int is_eyes;         /* viene de eyes/: globos oculares de una cara */
    int is_eyeline;      /* viene de eyeline/: linea humeda de parpados de una cara */
    int is_eyelash;      /* viene de eyelash/: pestañas de una cara */
    int is_eyeoccl;      /* viene de eyeocclusion/: oclusion del ojo de una cara */
    int alpha;           /* pelo: tarjetas con alfa (alpha test al dibujar) */
    int atest_ref;       /* umbral GEQUAL del material P6M (0 = usar 0x80 por defecto) */
    int blend;           /* material P6M con mezcla alfa (0 = opaco/atest) */
    uint32_t *tex_px;    /* textura embebida P6M (0xAABBGGRR) */
    uint32_t tex_hash;       /* identidad del contenido de tex_px (0: sin ella) */
    int tex_w, tex_h;
    int pendiente;       /* cabeza registrada por id que se lee al pedirla por primera vez */
    uint8_t neck_rgb[4]; /* piel de la cara en el aro del cuello; [3]=1 si la trae el P6M */
    uint8_t neck_seam[9][4]; /* color de la cara por punto de la costura; [3]=1 si hay */
    float eye_dens[2][2];/* ojos: du/dz y dv/dy propios [lado z<=0 / z>0] */
    float *morph;        /* PES6_MORPHS * nv * 3 desplazamientos (P6M o P6MF), o NULL */
    uint64_t morph_uid;  /* distinto en cada carga: identifica los desplazamientos subidos a la GPU */
    const struct pes6_mesh *hair;   /* material pelo del pack, o hair/<id>.p6m */
    const struct pes6_mesh *mouth;  /* material boca del pack, o mouth/<id>.p6m */
    const struct pes6_mesh *eyes;   /* material ojos del pack, o eyes/<id>.p6m */
    const struct pes6_mesh *eyeline;/* material eyeline del pack, o eyeline/<id>.p6m */
    const struct pes6_mesh *eyelash;/* pestanas del pack, o eyelash/<id>.p6m */
    const struct pes6_mesh *eyeoccl;/* oclusion del pack, o eyeocclusion/<id>.p6m */
    char path[512];
} pes6_mesh;

/* Carga un P6M nativo (con TEX/MORPH embebidos); 0 = bien. */
int pes6_mesh_load(const char *path, pes6_mesh *m);
void pes6_mesh_free(pes6_mesh *m);

/* Carga los assets nativos <root>/assets/heads/<id>.p6m (P6M FULL con todas las piezas de la
 * cabeza: cara, pelo, boca, ojos, eyeline, pestanas y oclusion). */
int pes6_mesh_scan_native(const char *root);
int pes6_mesh_count(void);
const pes6_mesh *pes6_mesh_get(int i);
/* La malla de un jugador (id de la ficha, de <id>.p6m o de map.txt), o NULL. */
const pes6_mesh *pes6_mesh_for_player(int id);

/* Textura del mesh: TEX embebida del P6M (0xAABBGGRR). Deja su tamano en *w, *h, o NULL. */
const uint32_t *pes6_mesh_texture(const pes6_mesh *m, int *w, int *h);

#endif
