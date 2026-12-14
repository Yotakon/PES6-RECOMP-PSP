/* PES6PORT — cuerpos de jugador de PS2 dibujados con la animación del juego (docs/48).
 *
 * Con PES6_PS2BODY=1 (prueba global) cada personaje dibuja, en lugar de su cuerpo PSP, el primer modelo
 * VIF cargado de mods/models (body0996 por ahora). La pose sale del rig del juego (`*_DAT_089E3B2C`):
 * las ranuras de tabla 1 apuntan a sus 19 matrices 4x4 y las de tabla 2 se componen como el juego
 * (`local_j × tabla1[padre_j]`, FUN_08815f8c). Los vértices se transforman en la CPU con sus pesos y se
 * entregan al GE como una malla normal (8 floats por vértice), con la textura que el juego tiene puesta
 * para esa primitiva (el atlas del kit; el mapa UV del PS2 coincide con el del PSP al doble).
 */
#ifndef PES6_PS2BODY_H
#define PES6_PS2BODY_H
void pes6_ps2body_init(void);
void pes6_ps2body_capture(void);     /* tras cada model_render: guarda la pose de ese modelo */
#endif
