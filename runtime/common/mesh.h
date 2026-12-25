/* PES6PORT — mallas del mod en P6M nativo (caras/pelo); P6M1 .mesh se migra con p6m_import.
 *
 * Formato (ver docs/49-cara-2021-pes6.md):
 *   "P6M1" u32 version=1 u32 nverts u32 ntris
 *   vertice 32 B: f32 x,y,z,u,v,nx,ny,nz
 *   triangulo 12 B: u32 a,b,c
 * Rígido: sin pesos; cada malla va a un hueso (cara/pelo -> cabeza).
 * La textura va aparte: <nombre>.png (RGBA; el .pam de antes sigue valiendo).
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
    uint32_t part[3];    /* triangulos de ojos, cuencas y boca, al final y en ese orden; cada
                          * pieza se pinta con la textura que el juego pone a la suya */
    int id;              /* id de jugador si el nombre es <id>.mesh, si no -1 */
    int is_hair;         /* viene de hair/: no es la cabeza de nadie */
    int is_mouth;        /* viene de mouth/: dientes/boca interior de una cara */
    int is_eyes;         /* viene de eyes/: globos oculares de una cara */
    int is_eyeline;      /* viene de eyeline/: linea humeda de parpados de una cara */
    int is_eyelash;      /* viene de eyelash/: pestañas de una cara */
    int is_eyeoccl;      /* viene de eyeocclusion/: oclusion del ojo de una cara */
    int alpha;           /* pelo: tarjetas con alfa (alpha test al dibujar) */
    int atest_ref;       /* umbral GEQUAL del material P6M (0 = usar 0x80 por defecto) */
    int blend;           /* material P6M con mezcla alfa (0 = opaco/atest) */
    uint32_t *tex_px;    /* textura embebida P6M (0xAABBGGRR) o NULL (P6M1 usa PNG/PAM) */
    uint32_t tex_hash;       /* identidad del contenido de tex_px (0: sin ella) */
    int tex_w, tex_h;
    int pendiente;       /* cabeza registrada por id que se lee al pedirla por primera vez */
    uint8_t neck_rgb[4]; /* piel de la cara en el aro del cuello; [3]=1 si la trae el P6M */
    uint8_t neck_seam[9][4]; /* color de la cara por punto de la costura; [3]=1 si hay */
    float eye_dens[2][2];/* ojos: du/dz y dv/dy propios [lado z<=0 / z>0] */
    float *morph;        /* PES6_MORPHS * nv * 3 desplazamientos (P6M o P6MF), o NULL */
    uint64_t morph_uid;  /* distinto en cada carga: identifica los desplazamientos subidos a la GPU */
    const struct pes6_mesh *hair;   /* hair/ o <nombre>_pelo.mesh, dibujada en el mismo sitio */
    const struct pes6_mesh *mouth;  /* mouth/<id>.p6m: dientes/boca interior de esta cara */
    const struct pes6_mesh *eyes;   /* eyes/<id>.p6m: globos oculares de esta cara */
    const struct pes6_mesh *eyeline;/* eyeline/<id>.p6m: linea de parpados */
    const struct pes6_mesh *eyelash;/* eyelash/<id>.p6m: pestañas */
    const struct pes6_mesh *eyeoccl;/* eyeocclusion/<id>.p6m: oclusion del ojo */
    char path[512];
} pes6_mesh;

/* Carga un .p6m (nativo, con TEX/MORPH embebidos) o, por migracion, un .mesh P6M1; 0 = bien. */
int pes6_mesh_load(const char *path, pes6_mesh *m);
void pes6_mesh_free(pes6_mesh *m);

/* Recorre las carpetas faces y hair de los mods Kitserver (ficheros .p6m y .mesh) y devuelve
 * cuantos cargo y las deja en memoria (el dibujo se engancha después). */
int pes6_mesh_scan(const char *mods);
/* Carga los assets nativos <root>/assets/heads/<id>.p6m (P6M FULL con todas las piezas de la
 * cabeza: cara, pelo, boca, ojos, eyeline, pestanas y oclusion). */
int pes6_mesh_scan_native(const char *root);
int pes6_mesh_count(void);
const pes6_mesh *pes6_mesh_get(int i);
/* La malla de un jugador (id de la ficha, de <id>.mesh o de map.txt), o NULL. */
const pes6_mesh *pes6_mesh_for_player(int id);

/* Textura del mesh: TEX embebida del P6M o, en P6M1 legado, <nombre>.png/.pam (0xAABBGGRR).
 * Deja su tamano en *w, *h y devuelve NULL si no hay. Se lee una vez y se guarda. */
const uint32_t *pes6_mesh_texture(const pes6_mesh *m, int *w, int *h);

#endif
