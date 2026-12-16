/* PES6PORT -- lector nativo de estadios de PES 6 PS2 (docs/54-estadios-ps2.md).
 *
 * Un estadio de PS2 (entrada 6949 + 11k de su 0_text.afs; tambien copiado en las
 * entradas 9061 + 11k del 0_text.afs de PSP) es un paquete de 5 bloques con
 * texturas PS2 (paleta RGBA, 4/8 bits) y modelos VIF de PS2 (posiciones de 32
 * bits, UV, indices con ADC). Aqui se convierte en memoria a la entrada de
 * estadio de PSP (stad1_main.bin) usando como plantilla el estadio nativo de PSP
 * (9583) para los bloques que no cambian (datos de bloque 3/4, red, etc.).
 *
 * No depende de psprecomp: se puede probar en el host con tools/ps2/ps2stad.c. */
#ifndef PES6_PS2STAD_H
#define PES6_PS2STAD_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const uint8_t *ps2;          /* entrada de modelo PS2 (6949+11k) o su copia PSP (9061+11k) */
    size_t         ps2_len;
    const uint8_t *tmpl;         /* entrada nativa de estadio PSP (9583) */
    size_t         tmpl_len;
    /* Publico opcional de PS2: 4 entradas de 0_text.afs (este nivel 0-3, y las
     * tres locales oeste/sur/norte). NULL = no convertir publico. */
    const uint8_t *publico[4];
    size_t         publico_len[4];
    /* Vallas publicitarias opcionales (entrada ko+2 del grupo PS2). */
    const uint8_t *vallas;
    size_t         vallas_len;
} pes6_ps2stad_in;

/* 1 si `raw` parece una entrada de estadio de PS2 (texturas PS2 de 8/4 bits en
 * el bloque 0/1, o modelos VIF en el bloque 2). 0 si no. */
int pes6_ps2stad_is_ps2(const uint8_t *raw, size_t len);

/* Convierte el paquete PS2 a una entrada de estadio de PSP (stad1_main.bin).
 * Devuelve un buffer malloc'd y su longitud en *out_len, o NULL si falla
 * (motivo en err). `decomp` (opcional) recibe la suma de bytes descomprimidos
 * de los 5 bloques (el juego cabe hasta ~1 235 000). */
uint8_t *pes6_ps2stad_convert(const pes6_ps2stad_in *in, size_t *out_len,
                              size_t *decomp, char *err, size_t errlen);

#endif
