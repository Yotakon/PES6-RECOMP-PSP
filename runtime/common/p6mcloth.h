/* Fisica de la camiseta y la pantaloneta (docs/86). */
#ifndef PES6_P6MCLOTH_H
#define PES6_P6MCLOTH_H
#include <stdint.h>
#include "p6m.h"

typedef struct p6mcloth p6mcloth;
typedef struct p6mcloth_state p6mcloth_state;

/* Subdivide por punto medio camiseta y pantaloneta (misma superficie). Una vez, al cargar. */
int p6mcloth_subdivide(p6m_model *m);
/* loose: camisa por fuera (1) o por dentro (0). NULL si el modelo no tiene camiseta. */
p6mcloth *p6mcloth_build(const p6m_model *m, int loose);
void p6mcloth_free(p6mcloth *c);
p6mcloth_state *p6mcloth_state_new(const p6mcloth *c);
void p6mcloth_state_free(p6mcloth_state *s);
/* pose: matrices de piel (column-major, por hueso) que dan posiciones de mundo.
 * vblank: reloj a 60 Hz. Repetir el mismo vblank no avanza la simulacion.
 * Incluye colision contra la piel del cuerpo (triangulos del nodo 0x65) en cada subpaso. */
void p6mcloth_step(const p6mcloth *c, p6mcloth_state *s, const float *pose, uint64_t vblank);
/* Desplazamiento en el espacio de reposo del vertice `vi` del modelo, o NULL si no se mueve. */
const float *p6mcloth_offset(const p6mcloth *c, const p6mcloth_state *s, uint32_t vi);
/* Para leer el resultado desde otro hilo: nodo del vertice `vi` (-1 = no se mueve) y los
 * desplazamientos (nodos * 3) que deja p6mcloth_step. */
int p6mcloth_node_of(const p6mcloth *c, uint32_t vi);
const float *p6mcloth_offsets(const p6mcloth_state *s);

/* El nucleo, para poder compararlo con la vista previa. Posiciones y vectores en el mismo espacio. */
typedef struct { float h, t, unit, speed, winding, up[3], air[3]; } p6mcloth_env;
void p6mcloth_substep(const p6mcloth *c, p6mcloth_state *s, const float (*x0)[3], const float (*acc)[3],
                      const p6mcloth_env *e);
/* p6mcloth_step partido en dos, para calcular los subpasos en la GPU (cloth.comp): prepare decide
 * en la CPU y deja en el estado de donde a donde van los nodos y su aceleracion. */
typedef struct { int reset, steps; float h, unit, winding, speed, air[3]; double time0; } p6mcloth_plan;
int p6mcloth_prepare(const p6mcloth *c, p6mcloth_state *s, const float *pose, uint64_t vblank, p6mcloth_plan *pl);
p6mcloth_env p6mcloth_plan_env(const p6mcloth_plan *pl, double *time);
void p6mcloth_state_reset(p6mcloth_state *s);      /* el siguiente paso vuelve a empezar */
const float *p6mcloth_from(const p6mcloth_state *s);        /* nodos * 3 */
const float *p6mcloth_to(const p6mcloth_state *s);
const float *p6mcloth_acc(const p6mcloth_state *s);
typedef struct {
    const p6m_model *m;
    uint32_t nn, ne, nt;
    const uint32_t *vert;           /* vertice del modelo de cada nodo */
    const float *wt;
    const uint32_t *edge, *tri;     /* ne * 2, nt * 3 nodos */
    uint64_t uid;
} p6mcloth_data;
p6mcloth_data p6mcloth_get_data(const p6mcloth *c);
uint32_t p6mcloth_nodes(const p6mcloth *c);
uint32_t p6mcloth_node_vertex(const p6mcloth *c, uint32_t i);
float p6mcloth_node_weight(const p6mcloth *c, uint32_t i);
const float *p6mcloth_q(const p6mcloth_state *s);
#endif
