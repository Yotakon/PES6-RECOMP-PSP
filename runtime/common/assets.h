/* PES6PORT -- indice de assets P6M del runtime (docs/P6M_FORMAT.md).
 *
 * Escanea <raiz>/assets/stadiums (o PES6_ASSETS: carpeta o .p6m) buscando
 * `stadium_XX_slotNN.p6m` generados por tools/ps2/p6_import.py. El runtime lee
 * P6M nativo; P6PAK/P6M2/P6TX solo quedan como importadores de migracion. */
#ifndef PES6_ASSETS_H
#define PES6_ASSETS_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int stadium, variant, slot;   /* variante PS2 0 dia despejado, 1 dia lluvia, 2 dia nieve, 3..5 noche */
    char file[256];
    char path[1024];
} pes6_p6m_asset;

/* Escanea el directorio de assets P6M. Devuelve cuantas mallas de estadio encontro. */
int pes6_assets_init(const char *root);
void pes6_assets_shutdown(void);
int pes6_assets_count(void);
const pes6_p6m_asset *pes6_assets_at(int index);
const pes6_p6m_asset *pes6_assets_find(int stadium, int slot);
/* Busca un slot concreto de una variante PS2 (0 = dia despejado, 1 = lluvia, 2 = nieve...). */
const pes6_p6m_asset *pes6_assets_find_variant(int stadium, int variant, int slot);
int pes6_assets_has_stadium(int stadium);
const char *pes6_assets_dir(void);

#endif
