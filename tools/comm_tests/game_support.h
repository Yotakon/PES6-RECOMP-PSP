/* Apoyo común de las pruebas: RAM falsa del juego, registro y una "voz" que solo anota lo pedido. */
#ifndef HOST_SUPPORT_H
#define HOST_SUPPORT_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../runtime/common/comm/mem.h"

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FALLO %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); if (_a != _b) { \
    fprintf(stderr, "FALLO %s:%d: %s = %lld, se esperaba %s = %lld\n", __FILE__, __LINE__, #a, _a, #b, _b); g_failures++; } } while (0)

extern int g_failures;

void ram_reset(void);
static inline void poke8(uint32_t a, uint8_t v) { *PES6_MEM_PTR(a) = v; }
static inline void poke16(uint32_t a, uint16_t v) { memcpy(PES6_MEM_PTR(a), &v, 2); }
static inline void poke32(uint32_t a, uint32_t v) { memcpy(PES6_MEM_PTR(a), &v, 4); }
static inline void pokef(uint32_t a, float v) { memcpy(PES6_MEM_PTR(a), &v, 4); }

/* La voz falsa: anota cada petición y simula que habla durante lo que dura el clip. */
typedef struct { uint32_t clip; int prio; unsigned at; } said_t;
extern said_t g_said_log[256];
extern int g_said_n;
extern int g_fades, g_pauses, g_voice_paused;
void voice_fake_tick(void);      /* un vblank más: la voz avanza */
void voice_fake_reset(int active);

#endif
