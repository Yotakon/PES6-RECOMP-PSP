/* PES6PORT — motor gráfico propio (docs/89-motor-3d.md).
 *
 * Núcleo Vulkan 1.1 independiente del GE y del juego: dispositivo, target de color/
 * profundidad, mallas P6M/P6PAK, materiales/texturas, pipeline y lectura de píxeles.
 * El primer hito es render_test: un P6M/P6PAK real a PPM sin ventana.
 */
#ifndef PES6_RENDER_H
#define PES6_RENDER_H

#include <stddef.h>
#include <stdint.h>

#include "p6m.h"
#include "render_light.h"

typedef struct render_engine render_engine;
typedef struct render_mesh render_mesh;
typedef struct render_texture render_texture;

/* Crea el motor con un target offscreen de width x height. PES6_VK_LIB fuerza el cargador
 * Vulkan (p. ej. /system/lib64/libvulkan.so en Termux). */
/* Dispositivo ajeno (el de ge_vk): los motores creados despues lo usan y no lo destruyen, asi su
 * imagen de color puede copiarse a la pantalla sin pasar por memoria. Handles como punteros. */
void render_use_device(void *instance, void *physical, void *device, void *queue, unsigned family);
int render_engine_shared(const render_engine *e);
unsigned long long render_engine_color_image(const render_engine *e);   /* VkImage, TRANSFER_SRC, de abajo arriba */

render_engine *render_engine_create(int width, int height, char *err, size_t errlen);
/* Android: crea el motor con swapchain sobre un ANativeWindow* y permite presentar. */
render_engine *render_engine_create_window(void *native_window, int width, int height, char *err, size_t errlen);
void render_engine_destroy(render_engine *e);
/* Copia el último frame al swapchain y lo presenta (solo con create_window). */
int render_engine_present(render_engine *e, char *err, size_t errlen);

/* Carga un P6M suelto o una entrada type=2 MESH de un P6PAK v1. entry_id < 0: primera malla. */
render_mesh *render_mesh_load(render_engine *e, const char *path, long entry_id, char *err, size_t errlen);
/* Igual, conservando solo las secciones cuyo `cat` P6M (0..63) esta en cat_bits. Los cuerpos
 * P6M traen todas las variantes de camisa/manos/botas; el juego elige por categoria. */
render_mesh *render_mesh_load_cats(render_engine *e, const char *path, long entry_id,
                                   uint64_t cat_bits, char *err, size_t errlen);
/* Crea una malla desde un p6m_model en memoria. Toma posesion de M (lo libera y lo deja a cero). */
render_mesh *render_mesh_from_model(render_engine *e, p6m_model *M, const char *label,
                                    char *err, size_t errlen);
/* Reemplaza los texels RGBA (0xAABBGGRR) de la textura `index` y actualiza los materiales que la
 * usan (publico animado, pantalla, franjas del estadio). */
int render_mesh_update_texture_abgr(render_engine *e, render_mesh *m, uint32_t index,
                                    const uint32_t *abgr, int w, int h, char *err, size_t errlen);
/* Ajusta escala/desplazamiento UV de un material (vallas animadas, pantalla). */
int render_mesh_set_material_uv(render_mesh *m, uint32_t mat, float su, float sv, float ou, float ov);
/* Ajusta prueba/escritura de profundidad de un material (cielo/fondo sin profundidad, decales). */
int render_mesh_set_material_depth(render_engine *e, render_mesh *m, uint32_t mat, int test, int write,
                                   char *err, size_t errlen);
void render_mesh_destroy(render_engine *e, render_mesh *m);
void render_mesh_bounds(const render_mesh *m, float lo[3], float hi[3]);

/* Dibuja la malla en el target con la matriz MVP column-major y una luz direccional. */
int render_frame(render_engine *e, const render_mesh *m, const float mvp[16],
                 const float light_dir[3], float light_strength, char *err, size_t errlen);

/* Escena mínima: varias mallas con su matriz de modelo (column-major) y una vista-proyección. */
typedef struct {
    const render_mesh *mesh;
    float model[16];                 /* column-major; identidad si no se cambia */
} render_instance;

int render_frame_scene(render_engine *e, const render_instance *inst, uint32_t count,
                       const float view_proj[16], const float light_dir[3], float light_strength,
                       char *err, size_t errlen);

/* Triangulos de overlay (clima: lluvia, nieve, salpicaduras, vaho) en espacio de mundo con su
 * textura opcional (NULL = blanca), color por vertice y prueba de profundidad sin escritura. */
typedef struct {
    float x, y, z, u, v;
    float r, g, b, a;
    float fog;                      /* factor de niebla del GE (1 = sin niebla); solo si el lote la lleva */
} render_overlay_vertex;

typedef struct {
    const render_overlay_vertex *verts;
    uint32_t count;                 /* multiplo de 3 */
    const render_texture *tex;      /* NULL = blanca */
    int depth_test;                 /* 1: contra el depth buffer de la escena */
    int fog;                        /* 1: mezclar con fog_rgb segun el factor de cada vertice */
    float fog_rgb[3];
    int scissor, sc_x, sc_y, sc_w, sc_h;  /* recorte en pixeles del objetivo (scissor=1) */
} render_overlay_batch;

#include "p2d.h"
void render_engine_size(const render_engine *e, int *w, int *h);

int render_frame_scene_overlay(render_engine *e, const render_instance *inst, uint32_t count,
                               const float view_proj[16], const render_overlay_batch *batches,
                               uint32_t nbatches, char *err, size_t errlen);
/* Igual que render_frame_scene_overlay pero con un pase intermedio: dibuja inst[0..split),
 * luego mid_batches (p. ej. sombras PS2 detras de los jugadores), luego inst[split..count)
 * y por ultimo batches (clima). */
int render_frame_scene_overlay_split(render_engine *e, const render_instance *inst, uint32_t count,
                                     uint32_t split, const float view_proj[16],
                                     const render_overlay_batch *mid_batches, uint32_t nmid,
                                     const render_overlay_batch *batches, uint32_t nbatches,
                                     char *err, size_t errlen);

/* Capa 2D propia: texturas RGBA8 y quads en píxeles con origen arriba-izquierda. Se dibujan
 * encima de la escena 3D dentro del mismo render pass. */
render_texture *render_texture_create(render_engine *e, const uint8_t *rgba, int w, int h,
                                      char *err, size_t errlen);
/* Igual que render_texture_create con su filtro y envoltura (GE: TEXFILTER/TEXWRAP). */
render_texture *render_texture_create_sampled(render_engine *e, const uint8_t *rgba, int w, int h,
                                              int linear, int clamp_u, int clamp_v,
                                              char *err, size_t errlen);
void render_texture_destroy(render_engine *e, render_texture *t);
typedef struct {
    const render_texture *tex;       /* NULL = blanca 1x1 */
    float x, y, w, h;                /* píxeles, origen arriba-izquierda */
    float u0, v0, u1, v1;
    float color[4];                  /* RGBA 0..1 */
} render_quad;

int render_frame_scene_quads(render_engine *e, const render_instance *inst, uint32_t count,
                             const float view_proj[16], const float light_dir[3], float light_strength,
                             const render_quad *quads, uint32_t nquads, char *err, size_t errlen);
int render_frame_2d(render_engine *e, const render_quad *quads, uint32_t nquads,
                    char *err, size_t errlen);

/* Huesos: el motor guarda hasta 64 matrices de skin (column-major, ya con inv_bind) por malla.
 * Al cargar se calcula la pose de reposo; el juego puede actualizarlas por fotograma. */
uint32_t render_mesh_bone_count(const render_mesh *m);
int render_mesh_set_bones(render_mesh *m, const float *mats, uint32_t count);

/* Morphs P6M: canales dispersos de posicion/normal/UV; se aplican en CPU sobre la malla base
 * y se actualiza el buffer de vertices (las caras usan 15 gestos). */
uint32_t render_mesh_morph_count(const render_mesh *m);
int render_mesh_set_morph(render_mesh *m, uint32_t index, float weight);
/* Fija hasta `count` pesos de morph de una vez (recalcula la malla una sola vez). */
int render_mesh_set_morphs(render_mesh *m, const float *weights, uint32_t count);

/* Animaciones P6M embebidas (bloque ANIM): muestrea un clip en `time` segundos y actualiza las
 * matrices de skin (despues se puede sobrescribir con render_mesh_set_bones). */
uint32_t render_mesh_anim_count(const render_mesh *m);
int render_mesh_set_animation(render_mesh *m, uint32_t index, float time);

/* Rig vivo del juego: t1 son las 19 matrices 4x4 (column-major, tal como las da 0x089AFF10)
 * del jugador en curso. Los huesos t1_NN toman su matriz; los t2_NN se componen con el padre
 * y su local P6M (traslacion /2048), y el skin exacto es (M_vivo * S_in) * inv_bind con
 * S_in = diag(1/2048,1/2048,1/2048,1), igual que p6mbody.c. */
int render_mesh_set_live_rig(render_mesh *m, const float *t1);
/* Rig de 13 huesos (LOD lejano de la PSP: 0..11 y 12 = cabeza/t1_16). Los huesos del
 * esqueleto de 19 que no existen alli heredan la matriz de su ancestro presente. */
int render_mesh_set_live_rig_lod(render_mesh *m, const float *t1, int low13);
/* Copia hasta max matrices de skin actuales (diagnostico/pruebas); devuelve cuantas copio. */
uint32_t render_mesh_get_bones(const render_mesh *m, float *mats, uint32_t max);

/* Desplazamientos de tela P6M en espacio de reposo para los vertices de `vidx` (count): guarda la
 * base la primera vez, restaura los vertices del envio anterior y escribe base + off3[k]. */
int render_mesh_set_vertex_offsets(render_mesh *m, const uint32_t *vidx, const float *off3, uint32_t count);
/* Reemplaza pos/normal/UV/color de todos los vertices de una malla dinamica (sin morphs) en su
 * buffer mapeado; mismo orden que la malla original. */
int render_mesh_update_vertices(render_mesh *m, const float *pos, const float *nrm, const float *uv,
                                const uint8_t *rgba, uint32_t nv);

/* Luces y niebla del GE para esta malla. `model` es la matriz de mundo 4x4 column-major que
 * se usa para normal/posicion mundial (identidad si la malla ya viene en mundo, p. ej. skin).
 * Con enabled=0 (por defecto) sigue el sombreado simple de render_frame_scene. */
int render_mesh_set_lighting(render_mesh *m, const render_lighting *l, const float model[16]);

/* Lectura de píxeles a CPU: por defecto sí (capturas/CI); en tiempo real se puede apagar
 * para no copiar el target cada cuadro (el present usa la imagen del target directamente). */
void render_engine_set_readback(render_engine *e, int on);
const uint8_t *render_engine_pixels(const render_engine *e, int *w, int *h);
int render_engine_save_ppm(const render_engine *e, const char *path, char *err, size_t errlen);
uint64_t render_engine_draw_calls(const render_engine *e);

#endif
