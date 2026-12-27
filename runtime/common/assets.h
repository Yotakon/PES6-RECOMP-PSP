/* PES6PORT -- indice de assets P6M del runtime (docs/P6M_FORMAT.md).
 *
 * Escanea <raiz>/assets/stadiums (o PES6_ASSETS: carpeta o .p6m) buscando
 * `stadium_XX_slotNN.p6m` generados por tools/ps2/p6_import.py, o su contenedor P6PAK
 * v1 `stadiums.p6pak` (entradas type=2 MESH con payload P6M). El runtime lee P6M nativo;
 * P6PAK/P6M2/P6TX antiguos con P6M2/P6TX solo quedan como importadores de migracion. */
#ifndef PES6_ASSETS_H
#define PES6_ASSETS_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int stadium, variant, slot;   /* variante PS2 0 dia despejado, 1 dia lluvia, 2 dia nieve, 3..5 noche */
    char file[256];               /* nombre logico (stadium_XX[_vV]_slotNN.p6m) */
    char path[1024];              /* archivo .p6m suelto o contenedor P6PAK */
    uint32_t entry_off;           /* >0: entrada dentro de un P6PAK v1 en `path` */
    uint32_t entry_size;
    uint32_t entry_crc;
} pes6_p6m_asset;

/* Escanea los .p6pak de <raiz>/assets/stadiums, <raiz>/assets/stadiums.p6pak y los .p6m
 * sueltos (o PES6_ASSETS: carpeta, .p6m suelto o .p6pak). Ante una entrada repetida gana la
 * primera en ese orden.
 * Devuelve cuantas mallas de estadio encontro. */
int pes6_assets_init(const char *root);
void pes6_assets_shutdown(void);
int pes6_assets_count(void);
const pes6_p6m_asset *pes6_assets_at(int index);
const pes6_p6m_asset *pes6_assets_find(int stadium, int slot);
/* Busca un slot concreto de una variante PS2 (0 = dia despejado, 1 = lluvia, 2 = nieve...). */
const pes6_p6m_asset *pes6_assets_find_variant(int stadium, int variant, int slot);
int pes6_assets_has_stadium(int stadium);
const char *pes6_assets_dir(void);
/* Banco de cuadros del publico animado (P6PAK type=11; bank 0 = PS2 6913, 1 = 6914). */
/* Redes y banderin PSP del estadio/variante (entrada P6PAK tipo 12). */
int pes6_assets_net(int stadium, int variant, const char **path, uint32_t *off, uint32_t *size, uint32_t *crc);
int pes6_assets_crowd(int bank, const char **path, uint32_t *off, uint32_t *size, uint32_t *crc);
/* Datos de sombras PS2 del estadio/variante en P6PAK: grid=0 rejilla de cobertura
 * (bloque 3 subbloque 2) y grid=1 blob de clima/luces (subbloque 4, 416 B). */
int pes6_assets_shadow(int stadium, int variant, int blob,
                       const char **path, uint32_t *off, uint32_t *size, uint32_t *crc);

#endif
