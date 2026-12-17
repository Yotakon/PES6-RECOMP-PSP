/* PES6PORT -- formato nativo de assets P6PAK (docs/56-formato-p6pak.md).
 *
 * Paquete unico con indice propio; el runtime lee solo este formato, nunca AFS/VIF
 * de PS2. La importacion desde ISO/AFS PS2 la hace una herramienta externa. */
#ifndef PES6_P6PAK_H
#define PES6_P6PAK_H

#include <stddef.h>
#include <stdint.h>

#define P6PAK_MAGIC   0x4B503650u     /* "P6PK" en little-endian: 50 36 50 4B */
#define P6PAK_VERSION 1u

enum { P6PAK_TEX = 1, P6PAK_MESH = 2, P6PAK_ANIM = 3, P6PAK_SKEL = 4, P6PAK_CREST = 5, P6PAK_STAD = 6 };

/* Entrada del indice (32 B en el fichero). offset/size apuntan a los datos
 * dentro del mismo pack; flags bit 0 = datos zlib (reservado para el futuro). */
typedef struct {
    uint32_t id;
    uint32_t type;
    uint32_t flags;
    uint32_t offset;
    uint32_t size;
    uint32_t crc32;
    uint32_t version;
    uint32_t reserved;
} p6pak_entry;

typedef struct p6pak p6pak;

p6pak *p6pak_open(const char *path);
void p6pak_close(p6pak *p);
int p6pak_count(const p6pak *p);
const p6pak_entry *p6pak_at(const p6pak *p, int index);
const p6pak_entry *p6pak_find(const p6pak *p, uint32_t id, uint32_t type);
/* Lee y devuelve los bytes de una entrada (malloc); verifica tamano y crc si crc != 0. */
uint8_t *p6pak_read(const p6pak *p, const p6pak_entry *e, size_t *outlen);

/* Formato P6M2 (malla nativa, docs/56): cabecera de 32 B + vertices de 48 B +
 * indices u32 + secciones de 32 B. */
typedef struct {
    uint32_t node, cat, tex_id, first_index, index_count, material, flags, src34, src40;
} p6m2_section;

int p6pak_mesh_check(const uint8_t *d, size_t n, uint32_t *nv, uint32_t *nt, uint32_t *ns,
                     char *err, size_t errlen);
/* Formato P6TX (textura nativa indexada): cabecera de 32 B + paleta RGBA + indices. */
int p6pak_tex_check(const uint8_t *d, size_t n, uint32_t *w, uint32_t *h, uint32_t *fmt,
                    char *err, size_t errlen);

#endif
