/* PES6PORT — puente entre el estado del partido y el motor gráfico propio (runtime/render).
 *
 * La cámara es la del juego (vista 0x089D66D0 y proyección GE 0x089D67D0). El estadio se carga
 * de assets/stadiums (P6PAK/P6M) con la entrada que corresponde a estadio/variante/ranura. Los
 * cuerpos son P6M nativos de assets/bodies y usan el rig vivo capturado tras cada model_render.
 * Los huesos del juego llegan en espacio de vista: el puente los pasa a mundo con vista^-1 para
 * compartir view*projection con el estadio.
 */
#ifndef PES6_RENDER_BRIDGE_H
#define PES6_RENDER_BRIDGE_H

#include <stdint.h>
#include <stddef.h>

#include "render.h"
#include "ge.h"

typedef struct pes6_render_bridge pes6_render_bridge;

typedef struct {
    int stadium, variant;          /* estadio PS2 y variante (0 dia despejado ... 5 noche nieve) */
    int players;                   /* jugadores dibujados en el ultimo cuadro */
    int bodies;                    /* cuerpos con rig vivo capturado */
    int stadium_meshes;            /* mallas de estadio cargadas */
    int ball;                      /* 1 si se dibujo el balon P6M capturado */
    int faces;                     /* cabezas P6M (cara/pelo/ojos...) dibujadas */
    int orig_heads;                /* cabezas originales del juego (sin P6M) capturadas */
    int inner;                     /* cuerpos con manga inner dibujada */
    int cloth;                     /* cuerpos con tela P6M aplicada */
    int overlays;                  /* lotes de overlay (clima) dibujados */
    int shadows;                   /* jugadores con sombra dinamica dibujada */
    int shadow_vertices;           /* vertices de sombra emitidos al motor */
    uint64_t draws;                /* draw calls del ultimo render_frame_scene */
} pes6_render_bridge_stats;

/* root: carpeta con assets/stadiums*.p6pak|assets/stadiums y assets/bodies. */
pes6_render_bridge *pes6_render_bridge_create(render_engine *e, const char *root, char *err, size_t errlen);
void pes6_render_bridge_destroy(pes6_render_bridge *b);

/* Elige el estadio PS2 y su variante (0..5). -1 = sin estadio nativo. */
int pes6_render_bridge_set_stadium(pes6_render_bridge *b, int stadium, int variant);
/* Fuerza el modelo de cuerpo (0..148); -1 = deducir del jugador/del kit. */
void pes6_render_bridge_set_body_model(pes6_render_bridge *b, int model);

/* Captura la vista principal desde el hilo del juego (camera_set_view con RA 0x08839240).
 * Si no se llama, el puente lee 0x089D66D0; la proyeccion se lee siempre de 0x089D67D0. */
void pes6_render_bridge_capture_view(pes6_render_bridge *b, const float view[16]);
/* Captura el rig vivo (19 matrices 4x4, espacio de vista) del nodo que se acaba de dibujar.
 * `nbones` es el numero de huesos del modelo PSP dibujado: 19 (LOD cercano) o 13 (LOD lejano,
 * huesos 0..11 y la cabeza en la ranura 12; los demas huesos de tabla 1 quedan sin tocar). */
void pes6_render_bridge_capture_model(pes6_render_bridge *b, uint32_t node, const float t1[19 * 16]);
void pes6_render_bridge_capture_model_bones(pes6_render_bridge *b, uint32_t node,
                                            const float t1[19 * 16], int nbones);
/* Usado por p6mbody.c/ge.c (simbolos debiles) con el puente activo: rig de cada modelo y
 * vista principal de la camara. */
void pes6_render_bridge_capture_active(uint32_t node, const float t1[19 * 16], int nbones);
void pes6_render_bridge_capture_active_view(const float view[16]);

/* Captura la textura/estado de un nodo de cuerpo que el GE acaba de resolver para `db_id`.
 * `tex_key` identifica la textura (mismo key = mismos texels); abgr son texels 0xAABBGGRR.
 * La usan ge.c/p6mbody.c (simbolo debil) para que el puente dibuje los kits con las texturas y
 * UV reales del juego mientras el GE siga resolviendo los binds. */
void pes6_render_bridge_capture_body(int db_id, int node, uint64_t tex_key,
                                     const uint32_t *abgr, int w, int h,
                                     float su, float sv, float ou, float ov,
                                     int blend, int blend_a, int blend_b, int blend_eq,
                                     int atest, int atest_ref, int clamp_u, int clamp_v,
                                     const render_lighting *light);
/* Captura la matriz de mundo 4x3 (S.world), los 15 pesos de morph y la matriz UV de ojos
 * (su,sv,ou,ov) de la cabeza P6M del jugador `db_id` que el GE acaba de dibujar; eye_ref son
 * las densidades UV de los ojos del juego (du/dz,dv/dy por lado; 0 = sin medida). El puente
 * carga la cabeza de mesh.c (assets/heads o mods) y aplica morphs y mirada con su motor. */
void pes6_render_bridge_capture_face(pes6_render_bridge *b, int db_id, const float world[12],
                                     const float morph[15], const float eye_uv[4],
                                     const float eye_ref[4], const render_lighting *light);
void pes6_render_bridge_capture_face_active(int db_id, const float world[12],
                                            const float morph[15], const float eye_uv[4],
                                            const float eye_ref[4], const render_lighting *light);
/* Captura un triangulo/primitiva del balon original PSP que el GE dibuja (sin P6M): pos/nrm/uv
 * ya en espacio de modelo y UV finales, tri indices locales, model 4x4, textura ABGR y estado. */
void pes6_render_bridge_capture_ball_prim(const float *pos, const float *nrm, const float *uv,
                                          const uint32_t *rgba, uint32_t nv,
                                          const uint32_t *tri, uint32_t nt, const float model[16],
                                          const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                          int blend, int blend_a, int blend_b, int blend_eq,
                                          int atest, int atest_ref, int ztest, int zwrite,
                                          const render_lighting *light);
void pes6_render_bridge_capture_ball_prim_active(const float *pos, const float *nrm, const float *uv,
                                                 const uint32_t *rgba, uint32_t nv,
                                                 const uint32_t *tri, uint32_t nt, const float model[16],
                                                 const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                                 int blend, int blend_a, int blend_b, int blend_eq,
                                                 int atest, int atest_ref, int ztest, int zwrite,
                                                 const render_lighting *light);
/* Captura una primitiva de la cabeza o pelo originales del juego (jugador sin P6M en
 * assets/heads): geometria en espacio de modelo, color crudo en rgba, matriz del nodo, luz
 * capturada del GE, textura ABGR y estado de material. El puente la dibuja en P6VK en lugar
 * de la cabeza/pelo P6M que no existe. */
void pes6_render_bridge_capture_head(uint32_t node, int group, const float *pos, const float *nrm, const float *uv,
                                     const uint32_t *rgba, uint32_t nv,
                                     const uint32_t *tri, uint32_t nt, const float model[16],
                                     const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                     int blend, int blend_a, int blend_b, int blend_eq,
                                     int atest, int atest_ref, const render_lighting *light);
void pes6_render_bridge_capture_head_active(uint32_t node, int group, const float *pos, const float *nrm, const float *uv,
                                            const uint32_t *rgba, uint32_t nv,
                                            const uint32_t *tri, uint32_t nt, const float model[16],
                                            const uint32_t *abgr, int w, int h, uint64_t tex_key,
                                            int blend, int blend_a, int blend_b, int blend_eq,
                                            int atest, int atest_ref, const render_lighting *light);
/* Captura los triangulos del overlay del GE (clima: lluvia/nieve/salpicaduras/vaho).
 * pts sin textura: pes6_ge_pt (x,y,z,rgba); pts texturados: pes6_ge_tpt (x,y,z,u,v,rgba)
 * con px/w/h en texels 0xAABBGGRR. El puente los dibuja en el mismo cuadro con su view_proj. */
void pes6_render_bridge_capture_overlay_pts(const pes6_ge_pt *pts, int count);
void pes6_render_bridge_capture_overlay_tex(const uint32_t *px, int w, int h,
                                             const pes6_ge_tpt *pts, int count);
void pes6_render_bridge_capture_overlay_pts_active(const pes6_ge_pt *pts, int count);
void pes6_render_bridge_capture_overlay_tex_active(const uint32_t *px, int w, int h,
                                                    const pes6_ge_tpt *pts, int count);
/* Fija el P6M del balon (pruebas/host); sin fijarlo se usa pes6_balls_p6m_path() si existe. */
void pes6_render_bridge_set_ball_p6m(pes6_render_bridge *b, const char *path);
/* Matriz de mundo 4x4 del balon P6M capturada por ge.c al dibujarlo. */
void pes6_render_bridge_capture_ball(pes6_render_bridge *b, const float model[16],
                                     const render_lighting *light);
void pes6_render_bridge_capture_ball_active(const float model[16], const render_lighting *light);
/* Dibuja el cuadro actual al target del motor con camara, estadio y jugadores del partido. */
int pes6_render_bridge_frame(pes6_render_bridge *b, char *err, size_t errlen);
void pes6_render_bridge_stats_get(const pes6_render_bridge *b, pes6_render_bridge_stats *out);

#endif
