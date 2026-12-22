/* Prueba host: la camisa (categorias 19/20) sale del arreglo *(estado+4) de la pieza dibujada.
 * Se compila incluyendo p6mbody.c (usa sus funciones estaticas); el resto se descarta. */
#include "../runtime/common/p6mbody.c"

uint8_t *psp_mem_base;
void *psp_mem_ptr(uint32_t a, uint32_t n) { (void)n; return PSP_HOST(a); }

int main(void) {
    static uint8_t ram[0x10000];
    psp_mem_base = ram - (0x08800000u & PSP_ADDR_MASK);
    const uint32_t block = 0x08800100u, state = 0x08800200u, arr = 0x08800300u;
    const uint64_t t19 = 1ull << 0x13, t20 = 1ull << 0x14, base = 1ull | (1ull << 3) | t19;
    psp_write32(block + 0x40, 45);
    psp_write32(state + 4, arr);
    /* La estructura de estado tiene datos ajenos: no deben influir. */
    for (uint32_t i = 8; i < 0x40; i++) psp_write8(state + i, 0xAA);
    int fail = 0;
    for (int loose = 0; loose < 2; loose++) {
        psp_write8(arr + 0x13, (uint8_t)!loose);
        psp_write8(arr + 0x14, (uint8_t)loose);
        const uint64_t r = live_shirt(base, block, state);
        const int ok = !!(r & t19) == !loose && !!(r & t20) == loose && (r & (1ull << 3));
        printf("%s camisa %s: 19=%d 20=%d\n", ok ? "PASS" : "FAIL", loose ? "por fuera" : "por dentro",
               !!(r & t19), !!(r & t20));
        fail |= !ok;
    }
    /* Nombre arriba (categoria 14): la variante de nombre abajo (15/29) sigue oculta. */
    psp_write8(arr + 0x0F, 0); psp_write8(arr + 0x1D, 0);
    const uint64_t top = live_shirt(base | (1ull << 0x0E), block, state);
    const int ok_name = (top & (1ull << 0x0E)) && !(top & (1ull << 0x0F)) && !(top & (1ull << 0x1D));
    printf("%s nombre solo arriba\n", ok_name ? "PASS" : "FAIL");
    fail |= !ok_name;
    /* Pieza con menos categorias que la camisa: no se lee fuera del arreglo. */
    psp_write32(block + 0x40, 8);
    const uint64_t r = live_shirt(base, block, state);
    printf("%s pieza sin camisa: bits intactos\n", r == base ? "PASS" : "FAIL");
    return fail || r != base;
}
