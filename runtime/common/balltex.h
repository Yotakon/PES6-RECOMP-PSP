/* PES6PORT -- a ball texture (0_text.afs entries 2b+1 / even, docs/45) from a PNG.
 *
 * The game's ball texture is 256x256, 8-bit indices, 256-colour RGBA palette, the indices in the
 * GPU's swizzle order, inside the 0x20-byte entry container ("00 00 01 00" | compressed size |
 * original size | 20 zero bytes) followed by a zlib stream and padded to a 2 KB sector.
 *
 * The PNG is resized to 256x256 and quantized to 256 colours (5 bits a channel histogram and a
 * median cut; exact when the image has 256 colours or fewer). Alpha is not used: a ball is opaque
 * and the entry's palette is RGBA.
 */
#ifndef PES6_BALLTEX_H
#define PES6_BALLTEX_H

#include <stdint.h>

#define PES6_BALLTEX_BYTES 0x10440u      /* one decoded texture, as the game has it */

/* PNG -> the entry's bytes (malloc'd in *out). Returns 1 on success, 0 with a message on stderr. */
int pes6_balltex_from_png(const char *path, uint8_t **out, uint32_t *len);
/* RGBA texels (0xAABBGGRR), cualquier tamano -> bytes de entrada del juego (redimensiona a 256x256). */
int pes6_balltex_from_px(const uint32_t *px, int w, int h, uint8_t **out, uint32_t *len);

/* The decoded texture (PES6_BALLTEX_BYTES) -> the entry's bytes, wrapped with zlib and padded.
 * The same as the game's entries: what the PNG path ends with. */
int pes6_balltex_wrap(const uint8_t *tex, uint8_t **out, uint32_t *len);

/* RGBA texels (0xAABBGGRR) 256x256 -> a decoded texture (palette + swizzled indices). */
void pes6_balltex_encode(const uint32_t *px, uint8_t *tex);

#endif
