/* PES6PORT -- the ball preview, drawn in 3D each frame (docs/45). Solo modelos P6M con su textura
 * embebida (no hay PNG suelto). */
#ifndef PES6_BALL3D_H
#define PES6_BALL3D_H

#include <stdint.h>

/* El balon P6M: los bytes del modelo (con su textura embebida). Devuelve 1 si se puede dibujar. */
int  pes6_ball3d_init(const uint8_t *model, uint32_t len);
int  pes6_ball3d_ready(void);

/* 1 when the model is a PES 6 PC ball (lo usan los conversores offline; el runtime solo carga P6M). */
int  pes6_ball3d_is_pc(const uint8_t *raw, uint32_t len);
int  pes6_ball3d_prim_hashes(const uint8_t *raw, uint32_t len, uint32_t *out, int max, float *radius);
int  pes6_ball3d_pc_mesh(const uint8_t *raw, uint32_t len, float radius, float **v, uint32_t *nv,
                         uint32_t **idx, uint32_t *nt);

/* One picture of `size` x `size` texels (0xAABBGGRR; alpha 0 outside the ball) with the ball turned
 * `angle` radians about its own axis. */
void pes6_ball3d_render(float angle, int size, uint32_t *out);

#endif
