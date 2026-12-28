/* PES6PORT — Graphics Engine (GE): display-list interpreter + software
 * rasterizer.
 *
 * The PSP's GPU is driven by display lists: streams of 32-bit commands (8-bit
 * opcode, 24-bit argument) that set state and kick primitives. This module
 * executes those lists against guest memory and draws into the guest's own
 * framebuffer in VRAM, in the framebuffer's native pixel format -- so what the
 * game later reads back, block-transfers or hands to sceDisplaySetFrameBuf is
 * exactly what it would find on hardware.
 *
 * It replaces the toolkit's placeholder sceGe list handling (which counts
 * commands and fills flat rectangles). Platform-independent C: the desktop and
 * Android hosts both present the framebuffer this writes.
 */
#ifndef PES6_GE_H
#define PES6_GE_H

#include <stdint.h>
#include <stdio.h>

/* Take over the sceGe list calls. Call once, after psp_hle_init(). */
void pes6_ge_init(void);

typedef struct {
    uint64_t lists, commands, prims, vertices, pixels;
    uint64_t textured_prims, transfers, unknown_cmds;
    uint64_t prims_by_type[8];
    uint64_t skipped_prims;      /* kicked but not drawable yet (lines, patches, ...) */
} pes6_ge_stats;

const pes6_ge_stats *pes6_ge_get_stats(void);
void pes6_ge_report(FILE *out);
/* P6M: resumen periodico (ms CPU de la escena, mallas/tris, buffers fijos GPU y fallbacks CPU). */
void pes6_ge_p6m_report(FILE *out);

/* Convert a guest framebuffer (address, stride in pixels, GE pixel format
 * 0=565 1=5551 2=4444 3=8888) to 480x272 RGB and write it as a binary PPM.
 * Returns 0 on success. */
int pes6_ge_capture(const char *path, uint32_t addr, uint32_t stride, int format);

/* Same conversion into a 480x272 buffer of 0xAABBGGRR pixels (R in the low
 * byte), for a host window. Returns 0 on success. */
int pes6_ge_read_rgba(uint32_t *out, uint32_t addr, uint32_t stride, int format);

int pes6_ge_capture_depth(const char *path);

/* GPU rasterization on Vulkan 1.1 (built with PES6_HAVE_GL; see ge_vk.c; the "gl" in the
 * names is historical). pes6_ge_gl_enable sends every primitive to the GPU from then on,
 * at `scale` x 480x272. Each vblank the host calls pes6_ge_gl_present with the
 * displayed buffer's address; if it returns 0 the GPU does not hold that
 * buffer and the host passes its pixels (480x272 RGBA) to
 * pes6_ge_gl_present_pixels instead. */
int  pes6_ge_gl_enable(int scale);
void pes6_ge_gl_raster(int on);                     /* 0: software raster, GL presents only */
void pes6_ge_gl_configure(int scale, int smooth_textures, int smooth_present);
/* Vulkan: times the slot's vertex ring had to wait for the GPU (mid-frame wrap) and had to grow. */
void pes6_ge_vb_stats(unsigned *wrap, unsigned *grow);
/* Cierra el cuadro del GE (flush/submit y contabilidad) sin blit a la ventana. */
void pes6_ge_gl_flush_frame(void);
int  pes6_ge_gl_present(uint32_t display_addr, int win_w, int win_h);
void pes6_ge_gl_present_pixels(const uint32_t *rgba, int win_w, int win_h);
int pes6_ge_vk_device(void **inst, void **phys, void **dev, void **queue, unsigned *family);
void pes6_ge_vk_present_foreign(unsigned long long image, int w, int h);       /* imagen de P6VK, sin copia a memoria */
void pes6_ge_gl_present_image(const uint32_t *rgba, int w, int h, int win_w, int win_h);   /* any size */
void pes6_ge_gl_set_wide_max(int max);   /* widescreen (widescreen.h): targets this many PSP pixels across */
void pes6_ge_gl_set_wide(int w);         /* ... and this frame's width, 480 .. max */

/* The GE on a thread of its own (docs/32 §11). From pes6_ge_thread_start on, that thread owns the
 * GL context -- the caller must have released it, and on_thread, run there first, takes it -- and
 * everything the host used to do with GL it asks through these:
 *   pes6_ge_post   queues fn(a, b) behind what the game has drawn, and returns;
 *   pes6_ge_call   the same, and waits until it has run.
 * Both run fn on the spot when there is no thread. They are for one caller: the game's thread. */
typedef void (*pes6_ge_job)(uint64_t a, uint64_t b);
int  pes6_ge_thread_start(void (*on_thread)(void));
int  pes6_ge_thread_on(void);
void pes6_ge_post(pes6_ge_job fn, uint64_t a, uint64_t b);
void pes6_ge_call(void (*fn)(void));
/* Entrega en el hilo guest los callbacks que dejó el hilo GE (vblank, flip o llamada GE). */
void pes6_ge_pump(void);
/* The GE thread's CPU so far, and how long the game has waited for it. */
void pes6_ge_thread_stats(uint64_t *cpu_ns, uint64_t *wait_ns);

/* A texture swap that depends on what the game is drawing at the moment (faces.c: the face of
 * the player being drawn). Asked at every texture bind with the texture's name (its mods/
 * replacement name), size and guest address; returns w x h texels (0xAABBGGRR) to draw instead, or NULL.
 * base() gives the texels it would draw otherwise (the game's, or a mods/ replacement), valid
 * until the next call. The returned texels must stay valid while they may still be drawn. */
typedef const uint32_t *(*pes6_ge_tex_swap_fn)(uint64_t name, int w, int h, uint32_t addr,
                                               const uint32_t *(*base)(void));
void pes6_ge_set_tex_swap(pes6_ge_tex_swap_fn fn);
/* One more swap (faces.c, kits.c): asked in the order they were added, the first one that returns
   texels wins. pes6_ge_set_tex_swap is the same as having a single one. */
void pes6_ge_add_tex_swap(pes6_ge_tex_swap_fn fn);
/* The texture being bound (only while a swap hook runs): its format (0-7, 4 = 4 bits, 5 = 8) and
   one of its palette's entries, already decoded to 0xAABBGGRR. Numbers and kits are both 256x128
   and are told apart by the format; the shorts numbers use another palette. */
int      pes6_ge_tex_format(void);
uint32_t pes6_ge_tex_clut(int index);

/* A swap may leave a larger version of its texels (a 512x256 kit for the 256x128 texture): the
   GPU path draws it as it is, sampled over 0..1, instead of the game's size. Only the current bind. */
void pes6_ge_swap_hd(const uint32_t *px, int w, int h);

/* The mip chain of such an image (level 0 as it is, then each half by averaging 2x2), packed one level
 * after another, as the GPU backends upload them. The GPU paths use it instead of the game's own mip
 * levels, which are sized for the 256x128 texture and would not match a 512x256 kit. */
typedef struct { int n; int w[16], h[16]; size_t off[16]; uint32_t *buf; } pes6_mips;
uint32_t *pes6_ge_mip_chain(const uint32_t *px, int w, int h, int max, pes6_mips *m);

/* How large the model being drawn is on screen: pixels per model unit at its origin (the world
   matrix's translation) on the 272-line screen. For a swap that depends on the camera (faces.c). */
float pes6_ge_model_scale(void);

/* A mesh from the mods (P6M bodies/heads) drawn instead of the game's model: ge.c asks the hook
 * for every textured primitive with the texture's guest address and size; returning a mesh replaces that
 * primitive and hides the rest of the same model instance (until model_start). Vertices are 8 floats
 * (x,y,z,u,v,nx,ny,nz) in the model's space; ge.c applies the GE's matrices. */
/* Un tramo de triángulos que comparte hasta ocho huesos, en el formato de las matrices de la GE
 * (4x3: tres columnas y la traslación). */
typedef struct { uint32_t first, count; float bone[8 * 12]; } pes6_ge_batch;

/* Tela en la GPU (Vulkan, shaders/cloth.comp). La forma no cambia nunca bajo un mismo uid. */
typedef struct {
    uint64_t uid;
    uint32_t nn, ne, nt;
    const uint32_t *vert, *edge, *tri;   /* vertice del modelo de cada nodo; aristas y triangulos */
    const float *wt, *pos;               /* peso de tela por nodo; posiciones del modelo */
    const uint8_t *joints, *weights;     /* 4 por vertice del modelo */
} pes6_ge_cloth_shape;
typedef struct { int reset, steps; float h, unit, winding, speed, air[3]; double time0; } pes6_ge_cloth_plan;
/* 0 = no hay tela en la GPU; si la hay, slot: 0 no cabe, 1 listo, 2 listo con estado nuevo. */
int pes6_ge_cloth_ready(void);
int pes6_ge_cloth_slot(uint32_t slot, const pes6_ge_cloth_shape *shape);
void pes6_ge_cloth_step(uint32_t slot, const pes6_ge_cloth_plan *plan, const float *from, const float *to,
                        const float *acc, const float *pose, uint32_t nbones);
typedef struct pes6_ge_mesh {
    const float *v;
    uint32_t nv, nt;
    const uint32_t *idx;     /* 3 indices per triangle */
    const uint32_t *col;     /* color por vertice (0xAABBGGRR) del atlas, o NULL */
    const uint32_t *px;      /* RGBA texels (0xAABBGGRR) or NULL to keep the game's */
    int tw, th;
    float scale;             /* 0 = la de siempre (1/32768, vertices en unidades crudas del juego);
                              * 1 = los vertices ya estan en el espacio del mundo (cuerpo PS2) */
    int game_uv;             /* las UV son las del juego: pasan por su escala y desplazamiento */
    int alpha;               /* tarjetas con alfa (pelo): alpha test al dibujar */
    int atest_ref;           /* 0 = 0x80 (atlas de mods); otro = umbral de alpha test de la malla */
    int blend;               /* capa semitransparente de estadio: mezcla alfa (0 = opaca/atest) */
    int blend_zwrite;        /* con blend, seguir escribiendo Z (GS ZBUF.ZMSK=0; 0 = no escribir) */
    int unlit;               /* textura tal cual (pelo): sin luces ni multiplicar por el color ambiente */
    int line_layer;          /* lineas de campo: atlas de alfa baja */
    int ground_decal;        /* capa de suelo (lineas/desgaste/nieve): PS2 usa ZTST=ALWAYS, sin z-test */
    int bilinear;            /* textura P6M2: filtrado bilineal como el GS de PS2 */
    int fixed_lod;           /* la textura ya es el nivel que fija el PS2 (TEX1 LCM=1): sin mips */
    int sky;                 /* malla de cielo P6M (0x2718): se dibuja primera, sin z-test ni z-write */
    const struct pes6_ge_mesh *hair;   /* el pelo, dibujado en el mismo sitio con su textura */
    const float *morph;      /* 15 * nv * 3 desplazamientos de los gestos, o NULL */
    /* Malla con huesos (cuerpo PS2): v está en el espacio del modelo, wt da 8 pesos (128 = 1) por
     * vértice y cada tramo trae sus matrices. La mueve la GPU como a los cuerpos del juego (o la CPU
     * si no hay transformación por hardware). Triángulos, `first` y `count` van en triángulos. */
    const uint8_t *wt;
    const pes6_ge_batch *batch;
    uint32_t nbatch;
    uint64_t uid;            /* si no es 0, v/idx/wt no cambian nunca bajo ese número */
    uint64_t morph_uid;      /* si no es 0, v/idx/col/morph no cambian nunca bajo ese número */
    const int32_t *cloth_node;   /* tela en la GPU: nodo de cada vertice (-1 = no se mueve) */
    uint64_t cloth_uid;          /* 0 = sin tela en la GPU */
    uint32_t cloth_slot;
    uint32_t tex_hash;       /* identidad de contenido de px si es estable (P6M): evita rehash por cuadro */
    int ad_anim;             /* valla PS2 animada: ventana V de 0.25 sobre textura 256x128 */
    float ad_phase;          /* fila inicial (0, 0.25, 0.5, 0.75) */
    float ad_ov;             /* desplazamiento V actual (fase + tiempo), actualizado por p6mesh */
    float ad_su, ad_ou, ad_sv; /* resto de la ventana UV (valla: 1, 0, 0.25; pantalla: la del juego) */
    int ad_screen;           /* pantalla gigante (atlas 0x2751): ventana y fundido del juego */
    int layer;               /* orden de las capas de suelo P6M (0 = bandas de siega; >0 trozo PS2) */
    int vis_slot;            /* estadio P6M: ranura PSP (0..26) cuya visibilidad sigue la malla */
    int vis_cat;             /* estadio P6M: categoria/subnodo del trozo (+0x43) */
    int hidden;              /* la visibilidad viva del juego oculta esta malla este cuadro */
    int eye_uv;              /* pieza de ojos: UV con la matriz UV del juego (la mirada) */
    float eye_scale[2];      /* u' = eye_scale[0]*u + eye_off[0]; v' = eye_scale[1]*v + eye_off[1] */
    float eye_off[2];
    float eye_dens[2][2];    /* du/dz y dv/dy de esta pieza [z<=0 / z>0]; la mirada se escala con ellas */
    int own_uv;              /* malla con huesos cuyas UV son las de su textura px, no las del juego */
    const float *probe_uv;   /* pares UV (las del juego) a leer en la textura de este dibujo, o NULL */
    uint32_t probe_n;
    uint32_t *probe_out;     /* recibe el color mas repetido de esos puntos (inner, docs/87) */
} pes6_ge_mesh;
typedef const pes6_ge_mesh *(*pes6_ge_mesh_fn)(uint32_t texaddr, int w, int h);
void pes6_ge_set_mesh(pes6_ge_mesh_fn fn);
/* Escena 3D nativa (Fase 2, p6mesh.c): tras dibujar la escena del juego y antes del
 * HUD, el GE pide las mallas P6PAK del estadio nativo y las dibuja con la camara
 * del juego (view*world), textura P6TX y profundidad. Las primitivas estaticas del
 * juego con esa misma matriz world se omiten para no duplicar el estadio. */
typedef const pes6_ge_mesh *(*pes6_ge_scene_fn)(const float camera[12], int *count);
void pes6_ge_set_scene(pes6_ge_scene_fn fn);
/* Cuerpos de jugador (p6mbody.c). Se pregunta en cada primitiva texturada con huesos; si devuelve 1
 * la primitiva del juego no se dibuja y en su lugar va *mesh (o nada, si es NULL). No usa el ocultado
 * "hasta el modelo siguiente" de las mallas de mods: ese escondia al resto de jugadores. */
/* El buffer en el que se está dibujando: alterna entre cuadros (para quien se ejecuta en la GE). */
uint32_t pes6_ge_target(void);

/* The game's own 2D primitives (through mode, up to 8 vertices) that lie wholly inside one of these
 * rectangles (x0, y0, x1, y1 on the 480x272 screen) are not drawn: the mod's mini-kits go over them. */
void pes6_ge_hide_2d(const float (*r)[4], int n);
/* A ball of the mods with a PC model (balls.c): asked for each untransformed strip of 0x122 vertices
 * (the game's ball model) with its address and vertex count; 1 = the primitive is the ball's and is not
 * drawn, *mesh the mesh to draw in its place (or none). */
typedef int (*pes6_ge_ball_fn)(uint32_t vaddr, uint32_t count, const pes6_ge_mesh **mesh);
void pes6_ge_set_ball(pes6_ge_ball_fn fn);
typedef int (*pes6_ge_body_fn)(const uint32_t *cmd, int ncmd, uint32_t vaddr, uint32_t texaddr, int nweights, const pes6_ge_mesh **mesh);
void pes6_ge_set_body(pes6_ge_body_fn fn);
#define PES6_ANY_TEX 0xFFFFFFFFu     /* pide la malla del jugador actual, sea cual sea la textura */
#define PES6_GE_FACE_SLOT_HAIR 5u    /* trozo de un modelo adjunto (pelo): se captura/dibuja como original */
/* Un trozo de la cabeza deformable del juego: direcciones [a32 bajos, a32 altos) y su ranura
 * (0 cabeza, 1 ojos, 2 cuencas y orejas, 3 boca). Sirve para pintar cada pieza de la malla del mod
 * con la textura y el desplazamiento de UV que el juego pone a la suya. */
void pes6_ge_face_part(uint64_t range, uint64_t slot);
/* The node of the model being rendered (model_render's), so the GE can say which bones each part uses:
 * it is the column that maps the PS2 body's VU1 slots to the game's rig (docs/48). */
void pes6_ge_set_node(uint32_t node);
uint32_t pes6_ge_node(void);
/* El bloque de huesos (4x3, 12 floats) que el juego subio para la primitiva actual, y cuantos. */
int pes6_ge_bones(const float **m);
/* La primitiva que se esta dibujando lleva huesos (cuerpo animado) y cuantos. */
int pes6_ge_skinned(void);
pes6_ge_mesh_fn pes6_ge_mesh_current(void);
void pes6_ge_mesh_model_start(void);
/* El peso float (sus 32 bits) del gesto i del modelo que viene (faces.c, model_morph). */
void pes6_ge_morph_weight(uint64_t i, uint64_t bits);
/* Matriz UV del trozo de ojos de la cabeza del juego (obj+0x28, 0x088E4B3C/0x08817034):
 * la pieza P6M de ojos la aplica a sus UV normales. */
void pes6_ge_face_eye_uv(float su, float sv, float ou, float ov);
void pes6_ge_face_eye_uv_get(float out[4]);
/* No pintar lo que salga de estas direcciones hasta el siguiente modelo: el pelo del juego. */
void pes6_ge_hide(uint64_t lo, uint64_t hi);

/* World-space triangles of our own (weather.c) drawn over the 3D scene, under the HUD: after the last
 * skinned primitive of a frame, before its first 2D one, with that primitive's camera, tested against
 * the depth buffer and blended. view is the GE's 4x3; returns how many of out[max] it filled. */
typedef struct { float x, y, z; uint32_t rgba; } pes6_ge_pt;
typedef int (*pes6_ge_overlay_fn)(const float view[12], pes6_ge_pt *out, int max);
void pes6_ge_set_overlay(pes6_ge_overlay_fn fn);
/* Textured triangles from the overlay callback (weather.c: splashes and breath), one RGBA
 * texture per call, in the same world/camera space as pes6_ge_pt. Only valid while the overlay
 * callback runs: the batch is drawn at once, so the caller may reuse its vertex array. */
typedef struct { float x, y, z, u, v; uint32_t rgba; } pes6_ge_tpt;
void pes6_ge_set_ground_decal(int on);      /* hilo del juego: empieza/acaba la capa de suelo */
void pes6_ge_overlay_tex(const uint32_t *px, int w, int h, const pes6_ge_tpt *pts, int count);

/* The framebuffer format/stride the game last selected for drawing. */
int      pes6_ge_fb_format(void);
uint32_t pes6_ge_fb_stride(void);

/* Captura de un fotograma (ge_rec.c): pedir(carpeta) desde cualquier hilo; rec_frame en el hilo del GE
 * tras cada fotograma nuevo; deja ge.p6gd y pantalla.png. */
int pes6_ge_rec_request(const char *dir);
void pes6_ge_rec_frame(uint32_t addr, uint32_t stride, int format);
int pes6_ge_rec_done(void);
int pes6_ge_rec_failed(void);
int pes6_ge_rec_replay(const char *path, uint32_t out[3]);

#endif
