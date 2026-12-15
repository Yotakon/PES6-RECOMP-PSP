#pragma once
#include <stdint.h>
void pes6_crash_init(void);
/* progress: un contador que sube con cada cuadro; si se queda quieto 3 s se vuelca la pila de cada hilo */
void pes6_watchdog_init(const volatile uint64_t *progress);
