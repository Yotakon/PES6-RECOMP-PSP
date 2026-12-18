/* PES6PORT -- adaptador runtime P6M -> pes6_ge_mesh para cuerpos con esqueleto (Paso 2).
 *
 * Carga un cuerpo .p6m (P6M FULL con SKEL/pesos; tambien migra P6M1 via p6m_import)
 * y construye mallas listas para el GE: vertices/normales/UV de GEOM, pesos top-4 en
 * lotes de como maximo 8 huesos (formato pes6_ge_mesh: wt + batch[].bone) y pose
 * calculada con el SKEL/ANIM del propio P6M. No usa el rig vivo de PSP: el esqueleto
 * de reposo, pesos y bind son los del modelo (PS2 al importar de PS2).
 */
#ifndef PES6_P6MBODY_H
#define PES6_P6MBODY_H

#include <stdint.h>
#include "ge.h"

typedef struct pes6_p6mbody pes6_p6mbody;

/* Carga un P6M/P6M1 (via p6m_import_file). 0 = bien, -1 = error (motivo en err). */
int pes6_p6mbody_load(const char *path, pes6_p6mbody **out, char *err, size_t errlen);
void pes6_p6mbody_free(pes6_p6mbody *b);

int pes6_p6mbody_bones(const pes6_p6mbody *b);
int pes6_p6mbody_anims(const pes6_p6mbody *b);
const char *pes6_p6mbody_bone_name(const pes6_p6mbody *b, int i);
const char *pes6_p6mbody_anim_name(const pes6_p6mbody *b, int i);
float pes6_p6mbody_anim_duration(const pes6_p6mbody *b, int anim);

/* Malla GE de las secciones del nodo `node` (o todas si node < 0) y categorias `cat_bits`
 * (cat >= 64 solo con cat_bits = ~0ull). Se cachea por (node, cat_bits). `anim` < 0 = reposo;
 * si >= 0 se evalua ese clip del P6M a `time` segundos con interpolacion lineal. El puntero
 * devuelto y sus batch[].bone se actualizan en cada llamada (no liberar). NULL si no hay
 * geometria visible. */
const pes6_ge_mesh *pes6_p6mbody_mesh(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                      int anim, float time);

/* Igual que pes6_p6mbody_mesh, pero sustituye la visibilidad de las categorias de camisa
 * (19/20, 15/29, 11/26) por la del estado real de la PSP `state_vis` (array de >=30 bytes por
 * categoria, el mismo que modifica 088490C8/FUN_08827324). `state_vis` NULL deja `cat_bits`. */
const pes6_ge_mesh *pes6_p6mbody_mesh_live(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                           const uint8_t *state_vis, int anim, float time);

#endif
