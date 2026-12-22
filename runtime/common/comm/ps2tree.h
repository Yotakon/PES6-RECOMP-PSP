/* El intérprete de los guiones de comentarios del PES 6 de PS2 (commentary.ps2, ver docs/ps2-comentarios.md).
 *
 * Reproduce FUN_003327b0 (recorrer el nodo), FUN_003325a0 (¿puede este nodo hablar ahora?) y las tiradas de
 * FUN_0032e8d0 / FUN_0032e980 del ejecutable SLES_543.62. Un nodo es una hoja (lista de clips) o una rama (lista de
 * nodos) y lleva un modo (azar, secuencia, el primero que cumpla...), una probabilidad, una condición (un bit del
 * contexto del evento) y el nivel de comentarista en que se oye. */
#ifndef PES6_PS2TREE_H
#define PES6_PS2TREE_H

#include <stdint.h>

#define P2_CTX_BITS 512         /* los bits de condición de un evento; el bit 0x1FFF (siempre) no hace falta guardarlo */
#define P2_ALWAYS   0x1FFF

typedef struct {
    uint32_t bits[P2_CTX_BITS / 32];
    int busy;                   /* 1: ya habla alguien; solo los nodos marcados como interrumpibles pasan */
    int level;                  /* nivel del comentarista (0 mudo, 1 a 3); 3 oye todas las líneas */
    int side;                   /* equipo al que se refiere el evento (0 o 1), -1 ninguno: ctx+0xC del PS2 */
    int view;                   /* equipo del humano que solo juega con uno (0 o 1), -1 si no hay uno solo: ctx+0xD */
} p2_ctx;

/* Una línea del guion: un clip y la espera antes de decirlo. `clip` < 0 es una orden de voz, no un clip:
 * P2_CUT_HARD (id especial 0x02000000, evento 0) corta la voz y vacía la cola; P2_CUT_SOFT (0x03000000, evento 1) la corta sin
 * tocar lo que ya está en estado final. Ver docs/auditoria/A1.md. */
#define P2_CUT_HARD (-2)
#define P2_CUT_SOFT (-3)
typedef struct { int clip; unsigned delay_ms; } p2_line;

void p2_ctx_clear(p2_ctx *c, int level, int busy);
void p2_ctx_set(p2_ctx *c, int bit, int on);
/* FUN_00313a20(ctx, equipo, modo): `team` es el equipo del evento y `human` el modo de control del partido (DAT_00591f2c del PS2,
 * 0x08A2F72C en la PSP): 1 = el humano lleva al equipo 0, 2 = al 1, 0 o 3 = nadie o los dos. Los nodos con el bit 5 del byte alto
 * solo hablan si el evento es del equipo del humano (o si no hay uno solo). */
void p2_ctx_team(p2_ctx *c, int team, int human);

/* Mientras vale 1, ninguna probabilidad de nodo se tira (todas valen 100 %); las condiciones y los niveles siguen mirándose. Para los saques de banda (director.c). */
void p2_force_prob(int on);

/* Carga commentary.ps2 (P2C1, P2C2 o P2C3). 0 si va bien. */
int p2_load(const char *path);
void p2_free(void);
int p2_loaded(void);
int p2_roots(void);
/* Semilla del generador (el mismo para las tiradas de probabilidad y de elección). */
void p2_seed(uint64_t s);
/* Un id especial de la clase 1 (0x01000000 + forma: el nombre de un jugador) no es un clip: este gancho lo resuelve; devuelve el clip, o -1.
 * Las clases 2 y 3 son órdenes (P2_CUT_*) y las resuelve el intérprete; las demás (0x06000003: un marcador) devuelven -1 si el gancho no las sabe. */
void p2_set_special(int (*fn)(uint32_t id));
/* Los huecos que un descriptor puede tener antes (A) y después (C) de su clip (FUN_00330ab0): `cls` 2 = el nombre de un jugador
 * (FUN_0032fbd0: `kind` 1 es la forma sola, `which` 1 el que lleva el balón, `side` los bits 0 y 1 del descriptor, 3 = nada si el
 * nombre es genérico). Devuelve el clip o -1 (el hueco no suena). Sin gancho los huecos no suenan. */
void p2_set_slot(int (*fn)(int cls, int side, int kind, int which));
/* Las raíces que el PS2 lanza por la lista 0x3E1820 (eventos 25, 21, 117 y 2 -> en español 56, 20 y 7): no repiten la hoja que acaba de hablar
 * mientras no hable otro evento (FUN_00333440 + FUN_00331bf0, iGpffffabbc y psGpffffabb4). */
void p2_set_priority_roots(const int *roots, int n);
/* Deja el estado de todos los nodos como al cargar el overlay (el PS2 lo recarga en cada partido): modos 8 y 9 ("una vez") otra vez disponibles. */
void p2_reset(void);
/* FUN_003324b0 no pone en cola un clip igual al último que entró (aunque lo pida otro evento). Esto olvida cuál fue (FUN_00332F70 vacía la cola;
 * p2_reset lo hace también). Para las pruebas que juegan la misma hoja de un clip varias veces seguidas. */
void p2_queue_forget(void);
/* Juega la raíz `root` con el contexto `ctx`. Devuelve cuántas líneas dejó en `out` (0 = nada que decir). */
int p2_play(int root, const p2_ctx *ctx, p2_line *out, int max);
/* Índice de la primera hoja cuyo primer clip es `clip`, o -1; sirve para pedir un nodo concreto. */
int p2_find_leaf(int clip);
/* Los bits de condición distintos de una raíz (sin el 0); devuelve cuántos puso en `bits`. */
int p2_root_bits(int root, int *bits, int max);
/* El nodo del hijo número k de la raíz (para jugar solo una de sus ramas), o -1. */
int p2_child(int root, int k);
/* 1 si el guion trae esa raíz (un overlay sin ella obliga a usar otro camino). */
int p2_has_root(int root);
/* P2C3: la tabla de formas del nombre del PS2 (0_text.afs, FUN_00334500). `form` 0 = "y X", 1 = "ahí está X", 2 = "¡X!"; devuelve el clip o -1.
 * p2_has_names() dice si el guion la trae (P2C1 y P2C2 no). */
int p2_has_names(void);
int p2_name_form(int name, int form);
int p2_play_node(int node, const p2_ctx *ctx, p2_line *out, int max);

/* Inspección (pruebas y herramientas): el número de nodos y de elementos, los campos en bruto de un nodo y de un elemento (su id y, si el
 * archivo es de la versión 2, el descriptor [banderas, 0x64C8x, parámetro]). 0 si el índice no existe. */
int p2_nodes(void);
int p2_items(void);
int p2_node_raw(int node, uint32_t out[5]);                  /* x0, x1, w0, w1, primer elemento */
int p2_item_raw(int item, uint32_t *id, uint32_t desc[3]);   /* desc es el descriptor completo (el corriente 0x1D, 0x64C80, 0 si no se guardó); devuelve 2 */
int p2_root_node(int root);                                  /* el nodo de una raíz, -1 si no tiene */

#endif
