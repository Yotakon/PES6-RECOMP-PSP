/* Prueba host: la paleta de la fuente de un mod queda en el mismo orden que las del juego.
 * Uso: kits_font_test orig.bin [fuente.rgba]  (orig.bin: por hoja, 256x64 RGBA y 256x64 indices) */
#include "../runtime/common/kits.c"

int main(int argc, char **argv) {
    static uint32_t px[256 * 64], pal[16];
    static uint8_t want[256 * 64], idx[256 * 64];
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (!f) return 2;
    int n = 0, same = 0, pixels = 0;
    while (fread(px, 4, 256 * 64, f) == 256 * 64 && fread(want, 1, sizeof want, f) == sizeof want) {
        sheet_quantize(px, 256 * 64, pal, idx);
        font_order(pal, idx, 256 * 64);
        n++;
        int ok = 1, colour = 1;
        for (int i = 0; i < 256 * 64; i++) {
            if (idx[i] != want[i]) ok = 0;
            if (pal[idx[i]] != (px[i] >> 24 ? px[i] : 0)) colour = 0;
        }
        same += ok; pixels += colour;
    }
    fclose(f);
    printf("hojas originales: %d; indices identicos %d; colores intactos %d\n", n, same, pixels);
    if (argc > 2 && (f = fopen(argv[2], "rb")) && fread(px, 4, 256 * 64, f) == 256 * 64) {
        sheet_quantize(px, 256 * 64, pal, idx);
        printf("antes: "); for (int k = 0; k < 16; k++) printf("%08x ", pal[k]); printf("\n");
        font_order(pal, idx, 256 * 64);
        printf("ahora: "); for (int k = 0; k < 16; k++) printf("%08x ", pal[k]); printf("\n");
        int colour = 1;
        for (int i = 0; i < 256 * 64; i++) if (pal[idx[i]] != (px[i] >> 24 ? px[i] : 0)) colour = 0;
        printf("fuente del usuario: colores intactos=%d\n", colour);
        fclose(f);
    }
    return 0;
}
