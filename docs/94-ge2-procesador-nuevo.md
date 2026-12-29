# 94 — ge2: procesador de órdenes gráficas desde cero

Objetivo: que el hilo gráfico baje de 16 ms por cuadro. En la consola, en partido, tarda 17–35 ms
(log del 2026-12-29); el código recompilado del juego, 3–15 ms.

Plan:
1. **Lector de listas** (`runtime/common/ge2_list.c`). Hecho: `PES6_GE2_CHECK=1` lo contrasta con
   `ge.c`; 6 000 000 dibujos de un partido (arranque incluido), 0 distintos en comando, formato y
   direcciones. No contrastado todavía con PPSSPP.
2. **Estado propio con versiones** (registros, matrices, paleta). Hecho: 6 000 000 dibujos, 0 con
   estado distinto. 84,5 % de los dibujos no cambian nada respecto al anterior; 9,5 % cambian textura
   o paleta; 2,1 % solo matrices. Pendiente: que la preparación del dibujo y las texturas lo aprovechen.
3. Vértices crudos a la GPU y decodificados en el shader.
4. Mods (estadio, cuerpos, clima) y retirada de la ruta antigua.
