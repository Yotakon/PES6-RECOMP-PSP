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

## Medición en dispositivo (01/01/2027, Retroid Pocket 5 / Adreno 650)

Log `pes6.log` con `PES6_VK_PERF=1 PES6_GL_TIMING=1 PES6_SLOW_LOG=1`, resolución interna
1440x816 (x3), P6VK apagado, 60 Hz, `present mode mailbox`, partido escena 8 (55 ventanas de
5 s, ~4,6 min):

- **Estable:** fps mediana 59,7 (mín. 54,7 en la ventana del tirón); 53 de 55 ventanas sin
  cuadros >50 ms. Hilo del GE **65 % de un núcleo de mediana (máx. 75 %)**, el juego espera al
  GE **6,8 ms/cuadro de mediana (máx. 9,8)**.
- **GPU y grabación Vulkan no son el cuello:** `[vkperf]` GPU p50 11,22 ms, p95 12,64 ms,
  máx. 14,20 ms (presupuesto 16,7 ms); espera de GPU 0,01 ms/cuadro. `[vk]`: copia de
  vértices 0,57 ms + record+submit 1,06 ms por cuadro de mediana (cpu-grabar p50 1,55 ms,
  p95 1,84 ms, máx. 6,05 ms). El resto del hilo del GE (~9 ms/cuadro) es CPU de `ge.c`
  fuera de `gl_flush` (preparación de dibujos/transformación/texturas), conforme al
  diagnóstico de arriba.
- **Tirones:** 4 líneas `[slow]` en el partido: 47,4 ms (cuadro 14019; espera GE 28,9, GE
  ocupado 33,5) y tres seguidos tras el fuera de juego (`v9105`, cuadros 16283/16285/16286):
  41,8 / 53,8 / 360,8 ms, con espera GE 35,2 / 45,5 / 356,1 y GE ocupado 33,3 / 39,4 /
  358,9 ms. La ventana acaba en 54,9 fps, peor cuadro 361 ms, 2 >50 ms y 1 corte de audio.
  `[load] 242 textures 75 ms, 1 shaders 1 ms` es el acumulado de la ventana de 5 s, no de un
  cuadro, y no explica los 359 ms. El log no identifica la función exacta de ese pico dentro
  del hilo del GE; hace falta muestreo del proceso (`simpleperf`) o build con
  `PES6_GE_PROFILE` para separarlo.
- **Menús (escena 6):** 59,9 fps estables con GE 14 %; sus `[slow]` de 50–87 ms son del hilo
  del juego (game 43–60 ms), no del GE (ocupado 1–4 ms).
