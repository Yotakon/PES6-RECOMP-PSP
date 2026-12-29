# 94 — ge2: procesador de órdenes gráficas desde cero

Objetivo: que el hilo gráfico baje de 16 ms por cuadro. En la consola, en partido, tarda 17–35 ms
(log del 2026-12-29); el código recompilado del juego, 3–15 ms.

Plan:
1. **Lector de listas** (`runtime/common/ge2_list.c`). Hecho: `PES6_GE2_CHECK=1` lo contrasta con
   `ge.c`; 6 000 000 dibujos de un partido (arranque incluido), 0 distintos en comando, formato y
   direcciones. No contrastado todavía con PPSSPP.
2. Estado y texturas por cambios, sin recalcular en cada dibujo.
3. Vértices crudos a la GPU y decodificados en el shader.
4. Mods (estadio, cuerpos, clima) y retirada de la ruta antigua.
