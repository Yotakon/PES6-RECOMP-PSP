/* PES6PORT -- the ball preview, drawn in 3D each frame (docs/45). */
#ifndef PES6_BALL3D_H
#define PES6_BALL3D_H

#include <stdint.h>

/* The mod's ball: the model's bytes (an AFS entry with its container, or the plain block) and the
 * PNG of its texture. Returns 1 when it can be drawn. */
int  pes6_ball3d_init(const uint8_t *model, uint32_t len, const char *png);
int  pes6_ball3d_ready(void);

/* One picture of `size` x `size` texels (0xAABBGGRR; alpha 0 outside the ball) with the ball turned
 * `angle` radians about its own axis. */
void pes6_ball3d_render(float angle, int size, uint32_t *out);

#endif
