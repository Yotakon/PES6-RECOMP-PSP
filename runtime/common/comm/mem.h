/* Acceso a la memoria del juego, con comprobación de rango: una dirección mala devuelve 0. En la app lee la memoria emulada
 * (psprecomp); en las pruebas de escritorio (PES6_HOST), un búfer propio. */
#ifndef PES6_MEM_H
#define PES6_MEM_H

#include <stdint.h>
#include <string.h>

#define PES6_RAM_START 0x08800000u
#define PES6_RAM_END   0x0A000000u   /* los 24 MB de usuario de una PSP-1000, donde viven EBOOT y overlays */

#ifdef PES6_HOST
extern uint8_t *pes6_host_ram;       /* PES6_RAM_END - PES6_RAM_START bytes */
#define PES6_MEM_PTR(a) (pes6_host_ram + ((a) - PES6_RAM_START))
#define PES6_MEM_GET(T, fn, a) do { T v = 0; if (mem_ok(a, sizeof v)) memcpy(&v, PES6_MEM_PTR(a), sizeof v); return v; } while (0)
#define PES6_MEM_PUT(fn, a, v) do { if (mem_ok(a, sizeof v)) memcpy(PES6_MEM_PTR(a), &v, sizeof v); } while (0)
#else
#include <psprecomp/mem.h>
#define PES6_MEM_GET(T, fn, a) return mem_ok(a, sizeof(T)) ? fn(a) : (T)0
#define PES6_MEM_PUT(fn, a, v) do { if (mem_ok(a, sizeof v)) fn(a, v); } while (0)
#endif

static inline int mem_ok(uint32_t a, uint32_t n) {
    return a >= PES6_RAM_START && a + n >= a && a + n <= PES6_RAM_END;
}

static inline uint8_t mem_r8(uint32_t a) { PES6_MEM_GET(uint8_t, psp_read8, a); }
static inline uint16_t mem_r16(uint32_t a) { PES6_MEM_GET(uint16_t, psp_read16, a); }
static inline uint32_t mem_r32(uint32_t a) { PES6_MEM_GET(uint32_t, psp_read32, a); }
static inline float mem_rf(uint32_t a) { PES6_MEM_GET(float, psp_read_f32, a); }
static inline void mem_w8(uint32_t a, uint8_t v) { PES6_MEM_PUT(psp_write8, a, v); }
static inline void mem_w32(uint32_t a, uint32_t v) { PES6_MEM_PUT(psp_write32, a, v); }

#endif
