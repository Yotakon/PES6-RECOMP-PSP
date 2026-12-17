/* PES6PORT -- banco nativo de assets P6PAK (Fase 1, docs/57-assets-nativos.md).
 *
 * Escanea <raiz>/assets (ficheros .p6pak; o PES6_ASSETS) y sirve mallas/texturas nativas por id
 * logico. El runtime no interpreta AFS/VIF/zlib de PS2. */
#ifndef PES6_ASSETS_H
#define PES6_ASSETS_H

#include <stddef.h>
#include <stdint.h>
#include "p6pak.h"

#define P6PAK_ID_MESH(stadium, slot) ((P6PAK_MESH << 24) | (((uint32_t)(stadium) & 0xFFu) << 8) | ((uint32_t)(slot) & 0xFFu))
#define P6PAK_ID_TEX(ps2_tex_id)     ((P6PAK_TEX << 24) | ((uint32_t)(ps2_tex_id) & 0x00FFFFFFu))
/* Estadio PSP directo (stad1_main.bin) de un estadio PS2: variante 0 = dia despejado. */
#define P6PAK_ID_STAD(stadium, variant) ((P6PAK_STAD << 24) | (((uint32_t)(stadium) & 0xFFu) << 8) | ((uint32_t)(variant) & 0xFFu))

/* Abre los packs de <root>/assets (o del archivo/carpeta PES6_ASSETS). Devuelve cuantos packs. */
int pes6_assets_init(const char *root);
void pes6_assets_shutdown(void);
int pes6_assets_pack_count(void);
int pes6_assets_entry_count(void);

const p6pak_entry *pes6_assets_find(uint32_t id, uint32_t type);
uint8_t *pes6_assets_read(uint32_t id, uint32_t type, size_t *len);

typedef struct {
    uint8_t *raw;
    size_t raw_len;
    uint32_t flags, nverts, ntris, nsec, nbones;
    const uint8_t *verts;
    const uint32_t *indices;
    const uint8_t *sections;       /* nsec * 32 bytes: node,cat,tex_id,first,count,flags,src34,src40 */
} pes6_asset_mesh;

int pes6_assets_mesh_load(uint32_t id, pes6_asset_mesh *out);
void pes6_assets_mesh_free(pes6_asset_mesh *m);

typedef struct {
    uint8_t *raw;
    size_t raw_len;
    uint32_t w, h, fmt, pal_count, flags;
    const uint8_t *palette;        /* pal_count * RGBA */
    const uint8_t *pixels;         /* fmt 8: w*h bytes; fmt 4: w*h/2 nibbles (bajo primero) */
} pes6_asset_tex;

int pes6_assets_tex_load(uint32_t id, pes6_asset_tex *out);
void pes6_assets_tex_free(pes6_asset_tex *t);
/* Decodifica a w*h texeles 0xAABBGGRR (orden del GE), malloc'd. */
uint32_t *pes6_assets_tex_rgba(const pes6_asset_tex *t);

#endif
