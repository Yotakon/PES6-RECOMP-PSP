/* PES6PORT -- cuerpos nativos P6M del partido (ver docs/81).
 *
 * Un cuerpo es un P6M FULL en <raiz>/assets/bodies/bodyNNNN.p6m (NNNN = 0996..1144).
 * La geometria, secciones node/cat, SKEL e invBind salen del P6M; la pose se toma del
 * rig vivo del juego (0x089AFF10, tabla 1) y los huesos de tabla 2 se componen con los
 * locales del SKEL. No se leen .vif, .bin de PC, P6M1 ni P6M2 en runtime.
 */
#ifndef PES6_P6MBODY_H
#define PES6_P6MBODY_H

#include <stddef.h>
#include <stdint.h>
#include "ge.h"

typedef struct pes6_p6mbody pes6_p6mbody;

/* Inicializa el modulo con la raiz de datos (<raiz>/assets/bodies). Si hay cuerpos P6M
 * instala los ganchos de identificacion/partes/dibujo; sin assets el juego sigue con sus
 * cuerpos PSP. */
void pes6_p6mbody_init(const char *root);
/* Tras cada model_render: guarda la pose del jugador que se esta dibujando. `node` es el nodo
 * de render (model_render recibe node+0x50); se usa para asociar rig y texturas al jugador. */
void pes6_p6mbody_capture(void);
void pes6_p6mbody_capture_node(uint32_t node, int nbones);
/* Nodo de render en curso (lo fija ge.c antes de hook_body en el hilo GE). */
void pes6_p6mbody_set_render_node(uint32_t node);
/* Hilo del juego, antes de model_render: el jugador del modelo que se va a dibujar (docs/88). */
void pes6_p6mbody_model_player(int player);
/* Modelo de cuerpo P6M y categorias visibles (con camisa viva) del jugador `db_id` en el ultimo
 * dibujo del GE; -1 / 0 si aun no se dibujo. Los usa el puente del motor propio. */
int pes6_p6mbody_player_model(int db_id);
uint64_t pes6_p6mbody_player_bits(int db_id);
/* Nodo y jugador (db_id) del ultimo hook_body, para que ge.c capture su textura/UV. */
void pes6_p6mbody_last_node_player(int *node, int *player);

/* Carga directa de un cuerpo P6M nativo (pruebas/host). Solo acepta el contenedor "P6M ". */
int pes6_p6mbody_load(const char *path, pes6_p6mbody **out, char *err, size_t errlen);
void pes6_p6mbody_free(pes6_p6mbody *b);
int pes6_p6mbody_bones(const pes6_p6mbody *b);
int pes6_p6mbody_anims(const pes6_p6mbody *b);
const char *pes6_p6mbody_bone_name(const pes6_p6mbody *b, int i);
const char *pes6_p6mbody_anim_name(const pes6_p6mbody *b, int i);
float pes6_p6mbody_anim_duration(const pes6_p6mbody *b, int anim);

/* Malla GE de las secciones del nodo `node` (o todas si node < 0) y categorias `cat_bits`
 * (cat >= 64 solo con cat_bits = ~0ull). Se cachea por (node, cat_bits). `anim` < 0 = reposo;
 * si >= 0 se evalua ese clip del P6M a `time` segundos (API de visor/pruebas). */
const pes6_ge_mesh *pes6_p6mbody_mesh(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                      int anim, float time);

/* Igual que pes6_p6mbody_mesh con visibilidad de camisa viva de la PSP. */
const pes6_ge_mesh *pes6_p6mbody_mesh_live(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                           const uint8_t *state_vis, int anim, float time);

/* Malla para el partido: aplica (si no es NULL) la visibilidad de camisa viva y compone la
 * pose con las 19 matrices T1 del rig vivo. La transformacion exacta a coordenadas P6M es
 * S = (M_vivo * S_in) * invBind, con S_in = diag(1/2048,1/2048,1/2048,1). */
const pes6_ge_mesh *pes6_p6mbody_mesh_rig(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                          const uint8_t *state_vis, const float *t1, uint32_t rig_hash);
/* Igual con el LOD lejano de 13 huesos (0..11 y 12 = cabeza/t1_16); los pies y brazos
 * ausentes (t1_12..15, t1_17, t1_18) siguen rigidos a su ancestro presente. */
const pes6_ge_mesh *pes6_p6mbody_mesh_rig_lod(pes6_p6mbody *b, int node, uint64_t cat_bits,
                                              const uint8_t *state_vis, const float *t1,
                                              uint32_t rig_hash, int low13);

/* La vista de la camara del partido (16 floats), llamada desde el hilo del juego. */
void pes6_p6mbody_set_cloth(int on);
void pes6_p6mbody_set_player(uint64_t player, uint64_t unused);   /* para pes6_ge_post */
void pes6_p6mbody_set_view(const float view[16]);
/* Fisica de la tela sobre una malla recien posada (docs/86). `who` = 0: sin tela. */
void pes6_p6mbody_cloth(pes6_p6mbody *b, const pes6_ge_mesh *out, uint32_t who, int loose,
                        const float *view,
                        uint64_t vblank);

#endif
