# 63 — Reducción de LOD de cuerpos PS2 (QEM en mundo, 16/12/2026)

Objetivo: bajar el coste gráfico del LOD alto PS2 (bloque 0) hasta ~1,0–1,2× los
triángulos del cuerpo PSP LOD1 (bloque 1) conservando forma, silueta, piezas y skin.

## Diferencia de detalle PS2 ↔ PSP

- El **PS2 bloque 0** es el LOD alto de PS2; el **PSP bloque 1** es el cuerpo LOD alto
  de PSP (PSP bloque 0 = botín, 2–4 = LOD bajos). Coinciden en papel, no en malla.
- Cuerpo **PS2 996** (`pes6data/ps2_0_text.afs`, bloque 0): 4 529 triángulos brutos
  (699 degenerados; 3 833 válidos), 72 piezas, 87 trozos; frente a **PSP 1129**
  bloque 1 = **1 681 triángulos**. El PS2 tiene ~2,7× triángulos.
- Cuerpo **PS2 1187** (`ps2work/0_text.afs`, bloque 0; en `pes6data` esa entrada
  está vacía): 3 205 triángulos válidos, 57 piezas, 67 trozos; frente a **PSP 1220**
  bloque 1 = **1 771 triángulos** (~1,8×).
- El **PS2 bloque 1** (LOD bajo) queda cerca del PSP bloque 1 en presupuesto
  (996: 1 477 frente a 1 681), pero ya pierde piezas/detalle; por eso se decima el
  bloque 0 con objetivo controlado.

## Herramienta `tools/ps2/lod_decimate.py`

- Lee VIF como `vif.c`/`ps2body.c`: `chunk_groups` obtiene `bone_base`, direcciones
  de grupo y lista de huesos sin filtrar ceros; resuelve tabla 1 y tabla 2 a huesos
  globales; toma las **tiras** con la ventana deslizante `(k-2,k-1,k)` (no abanicos),
  descarta triángulos degenerados como `ps2body.c` y aplica `mundo = Σ w·(pos/16)·M`.
- Construye la malla en **coordenadas de mundo** (pose de reposo), suelda dentro de
  cada pieza por posición+huesos/pesos, elimina caras duplicadas y **separa islas
  manifold** duplicando los vértices necesarios en aristas/vértices no-manifold.
- **QEM en mundo normalizado** por pieza (`nodo,categoría`): cuádricas de plano con
  peso por área, cuádricas de borde y colapso de borde restringido al segmento
  (posponiendo bordes con penalización), control de inversión de caras (`dot > 0.3`),
  condición de enlace estricta y mínimo de triángulos por pieza (`--min-piece-ratio`,
  0,35 por defecto). Interpola UV y pesos (máx. 4 huesos, normalizados); el vértice
  nuevo se coloca en mundo y se reevalúa el error de superficie.
- Objetivo: `--target-tris`, `--ratio` o `--ref-afs/--ref-entry/--ref-block/
  --ref-factor` (triángulos PSP × factor).
- Salidas: `PREFIX_orig.obj`, `PREFIX_lod.obj` (pose de reposo, mundo) y
  `PREFIX_reporte.txt` (conteos, islas, bbox y error por muestreo de superficie,
  20 000 puntos, con media/p95/p99/máx).
- Limitación actual: UV/normales se interpolan por vértice; las islas UV aún no se
  separan por esquina, y no escribe todavía VIF/P6M con skin/SKEL para el juego.

## Resultados (host, 16/12/2026, objetivo 1,20× PSP LOD1)

- **PS2 996 → 2 017 triángulos** (45,8 % menos; 2 219 vértices; 72/72 piezas):
  malla mundo original 3 071 v / 3 721 tri (213 vértices separados por no-manifold);
  bbox original x −379,2..379,2 / y −127,8..771,3 / z −82,3..57,6;
  bbox LOD x −377,8..377,8 / y −127,8..771,5 / z −81,4..57,6.
  Error (diagonal 1 184,5): media 3,34 (0,28 %), p95 6,77 (0,57 %), p99 9,28
  (0,78 %), máx 22,1 (1,87 %); 3,2 s.
- **PS2 1187 → 2 125 triángulos** (33,7 % menos; 1 811 vértices; 57/57 piezas):
  malla mundo original 2 351 v / 3 205 tri (44 vértices separados);
  bbox original x −379,2..379,1 / y −127,8..762,4 / z −82,3..60,1;
  bbox LOD x −377,8..377,8 / y −127,8..762,4 / z −81,4..60,1.
  Error: media 2,98 (0,25 %), p95 6,05 (0,51 %), p99 7,86 (0,67 %), máx 16,0
  (1,36 %); 2,5 s.
- Previsualizaciones: `build/lod_test/preview_body996.png` y
  `build/lod_test/preview_body1187.png` (original vs LOD, sólido + wireframe).

## Correcciones previas que afectaban a la precisión

- Las rachas VIF son **tiras**; la primera versión las triangulaba como abanico
  (`(run[0],run[i+1],run[i+2])`), lo que cruzaba triángulos, creaba no-manifold y
  estropeaba la silueta. Corregido a ventana deslizante como `ps2body.c`.
- El primer QEM trabajaba en espacio raw y soldaba sin separar islas; ahora trabaja
  en mundo, separa islas y usa cuádricas por área/contorno.
- `p6m_view.c`: centrado por eje (antes sumaba X/Y/Z en `cx`) y sombreado sólido para
  materiales sin textura (`base_color` + luz).

## Siguiente

1. Conservar islas UV por esquina (aristas de costura) y validar con textura.
2. Emitir el resultado a P6M con `SKEL/SKIN`/pesos (o reencodificar VIF) y probar en el
   juego; para caras/pelos P6M1+P6MF conservar morphs y `PART`.
3. Probar más cuerpos y medir el presupuesto real en Android.
