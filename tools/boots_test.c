/* Prueba host de runtime/common/boots.c (docs/90): lee un boots.p6pak sintetico, resuelve
 * jugador -> textura y comprueba los texeles que sustituyen a las texturas de botin del juego.
 *
 *   boots_test <boots.p6pak> <color_abgr_hex>
 */
#include "boots.h"

#include <psprecomp/mem.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define TEX_HASH 0x089E84B8u
#define BOOT_ID  0x514u

/* Tabla hash de texturas simulada: buckets 0x14..0x19 -> entradas de 0x20 B; objeto con
 * texeles en objeto+0x40. */
uint32_t psp_read32(uint32_t a) {
    if (a >= TEX_HASH && a < TEX_HASH + 128u * 4u) {
        const uint32_t b = (a - TEX_HASH) / 4u;
        if ((a - TEX_HASH) % 4u == 0 && b >= (BOOT_ID & 0x7Fu) && b < (BOOT_ID & 0x7Fu) + 6u)
            return 0x08900000u + (b - (BOOT_ID & 0x7Fu)) * 0x20u;
        return 0;
    }
    if (a >= 0x08900000u && a < 0x089000C0u) {
        const uint32_t i = (a - 0x08900000u) / 0x20u, o = (a - 0x08900000u) % 0x20u;
        if (o == 4) return BOOT_ID + i;
        if (o == 8) return 0x08901000u + i * 0x100u;
        return 0;
    }
    return 0;
}

static uint32_t fake_addr(int i) { return (0x08901000u + (uint32_t)i * 0x100u + 0x40u) & 0x0FFFFFFFu; }

int main(int argc, char **argv) {
    /* Con <jugadores> <id>: PAK grande, comprueba la cuenta y que ese jugador tenga su color. */
    if (argc == 5) {
        setenv("PES6_BOOTS_PAK", argv[1], 1);
        const uint32_t color = (uint32_t)strtoul(argv[2], NULL, 16);
        const int total = pes6_boots_init("."), b = pes6_boots_prepare(atoi(argv[4]));
        const uint32_t *px = pes6_boots_swap(b, 256, 128, fake_addr(0));
        if (total != atoi(argv[3]) || !px || px[0] != color) {
            fprintf(stderr, "boots_test: %d jugadores, textura %d, texel %08x\n", total, b, px ? px[0] : 0);
            return 1;
        }
        printf("boots OK: %d jugadores con botin propio\n", total);
        return 0;
    }
    if (argc != 3) { fprintf(stderr, "uso: %s <boots.p6pak> <color_abgr_hex>\n", argv[0]); return 2; }
    setenv("PES6_BOOTS_PAK", argv[1], 1);
    const uint32_t want = (uint32_t)strtoul(argv[2], NULL, 16);
    const int n = pes6_boots_init(".");
    if (n != 2 || pes6_boots_count() != 2) {
        fprintf(stderr, "boots_test: init devolvio %d (esperado 2 jugadores)\n", n);
        return 1;
    }
    const int b7 = pes6_boots_prepare(7), b8 = pes6_boots_prepare(8), b9 = pes6_boots_prepare(9);
    if (b7 < 0 || b7 != b8 || b9 != -1) {
        fprintf(stderr, "boots_test: prepare 7=%d 8=%d 9=%d\n", b7, b8, b9);
        return 1;
    }
    for (int i = 0; i < 6; i++) {
        const int big = i < 3;
        const uint32_t *px = pes6_boots_swap(b7, big ? 256 : 64, big ? 128 : 32, fake_addr(i));
        if (!px) { fprintf(stderr, "boots_test: sin swap para textura de botin %d\n", i); return 1; }
        const int count = (big ? 256 * 128 : 64 * 32);
        for (int k = 0; k < count; k++)
            if (px[k] != want) {
                fprintf(stderr, "boots_test: texel %d = %08x (esperado %08x)\n", k, px[k], want);
                return 1;
            }
    }
    if (pes6_boots_swap(b7, 256, 128, fake_addr(3)) != NULL ||
        pes6_boots_swap(b7, 64, 32, fake_addr(0)) != NULL) {
        fprintf(stderr, "boots_test: tamano/ancho de botin no comprobado\n");
        return 1;
    }
    printf("boots OK: jugador 7/8 -> textura, swap 256x128 y 64x32 color %08x\n", want);
    return 0;
}
