# 63 — Reducción de LOD de cuerpos PS2 (prueba con QEM, 16/12/2026)

Objetivo: bajar el coste gráfico de los modelos PS2 (bloque 0 = LOD alto) hasta un
presupuesto parecido al LOD alto de PSP o un poco mayor (referencia: 1,0–1,2× los
triángulos del cuerpo PSP bloque 1), conservando forma, silueta, piezas y huesos.

## Diferencia de detalle PS2 ↔ PSP

- El **PS2 bloque 0** es el LOD alto de PS2; el **PSP bloque 1** es el cuerpo LOD alto
  de PSP (PSP bloque 0 = botín, 2–4 = LOD bajos). Coinciden en papel, no en malla.
- Cuerpo **PS2 996** (`pes6data/ps2_0_text.afs`, bloque 0): 4 529 triángulos brutos
  (699 degenerados; **3 830 válidos**), 72 piezas, 87 trozos; frente a **PSP 1129**
  bloque 1 = **1 681 triángulos** (52 piezas, 64 trozos). El PS2 tiene ~2,7× triángulos.
- Cuerpo **PS2 1187** (`ps2work/0_text.afs`, bloque 0; la copia `pes6data` de esa
  entrada trae bloques vacíos): 3 205 triángulos válidos, 57 piezas, 67 trozos; frente
  a **PSP 1220** bloque 1 = **1 771 triángulos**. El PS2 tiene ~1,8× triángulos.
- El **PS2 bloque 1** (LOD bajo) queda cerca del PSP bloque 1 en presupuesto
  (ej. 996: 1 477 triángulos frente a 1 681), pero ya pierde piezas/detalle; para no
  perder forma se decima el bloque 0 a un objetivo controlado.

## Herramienta `tools/ps2/lod_decimate.py`

- Lee una entrada de `0_text.afs` PS2 con `pes6_ps2model.py`, resuelve huesos/pesos
  (tabla 1 + tabla 2) y aplica **QEM** (quadric error metrics) por pieza
  (`nodo, categoría`), sin unir piezas distintas.
- Suelda vértices dentro de cada pieza por posición + huesos/pesos; elimina caras
  duplicadas/degeneradas; conserva contorno con cuádricas de borde y, en aristas de
  borde, mueve el punto de colapso solo dentro del segmento (evita picos). Comprueba
  que no se inviertan caras y conserva un mínimo de triángulos por pieza
  (`--min-piece-ratio`, por defecto 0,25).
- Interpola UV y pesos de hueso al colapsar (máx. 4 huesos, normalizados) y escribe
  dos OBJ en **pose de reposo** (para el visor P6M) + informe de conteos y error de
  superficie (Hausdorff/Chamfer aproximado por muestreo con `scipy`).
- Opciones: `--target-tris N`, `--ratio R` o `--ref-afs/--ref-entry/--ref-block/
  --ref-factor` (objetivo = triángulos PSP de referencia × factor).
- Limitación actual: las UV se interpolan sin separar islas (para la prueba de forma);
  no escribe aún VIF/P6M con skin/SKEL ni reemplaza el archivo del juego.

## Resultados (host, 16/12/2026)

Objetivo 1,15× el PSP LOD1 en ambos casos:

- **PS2 996 → 1 933 triángulos** (48,6 % menos; 1 230 vértices; 72/72 piezas):
  bbox original x −379,2..379,2 / y −127,8..771,3 / z −82,3..57,6;
  bbox LOD x −376,2..375,5 / y −115,5..759,3 / z −77,1..57,6.
  Error de superficie (mundo, diagonal 1 184,5): media 7,04 (0,59 %), p95 14,9
  (1,26 %), máx 44,7 (3,78 %); 4,0 s.
- **PS2 1187 → 2 037 triángulos** (36,0 % menos; 1 260 vértices; 57/57 piezas):
  bbox original x −379,2..379,1 / y −127,8..762,4 / z −82,3..60,1;
  bbox LOD x −375,1..377,7 / y −127,8..762,4 / z −82,3..60,1.
  Error: media 6,37 (0,54 %), p95 12,6 (1,07 %), máx 27,7 (2,35 %); 3,1 s.
- Previsualizaciones generadas en `build/lod_test/preview_body996c.png` y
  `build/lod_test/preview_body1187.png` (sólido + wireframe, original vs reducido).

## Visor P6M: correcciones usadas para la previa

- `p6m_view.c`: el centrado sumaba las tres coordenadas en `cx` y dejaba `cy`/`cz` a 0
  (el modelo salía desplazado); ahora promedia cada eje.
- `p6m_view.c`: en modo sólido, un material sin textura usaba color plano sin luz; ahora
  usa `base_color` y la iluminación normal (necesario para ver la forma en la previa).

## Siguiente

1. Conservar islas UV por esquina (aristas de costura) y validar con textura.
2. Exportar el resultado a P6M con `SKEL/SKIN`/pesos (o reencodificar VIF) y probar en
   el juego; para caras/pelos P6M1+P6MF, conservar los 15 morphs y `PART`.
3. Probar más cuerpos, medir presupuesto real en Android y ajustar el objetivo
   (1,0–1,2× PSP) y `--min-piece-ratio`.
