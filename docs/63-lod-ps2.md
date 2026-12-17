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
- Salidas: `PREFIX_orig.obj`, `PREFIX_lod.obj` (pose de reposo, mundo),
  `PREFIX_reporte.txt` y, con `--vif-out FILE`, un **bloque VIF PS2 reducido**
  cargable por `runtime/common/vif.c`.
- **VIF de salida:** conserva cabecera del bloque original (nodos, tabla 1, tabla 2),
  escribe trozos por pieza (`nodo,categoría`) con `bone_list` compacta (≤16 huesos),
  un grupo por conjunto de huesos (≤4), vértices con pos/normal/pesos 12 bits (suma
  4095)/UV, índices por triángulos con paridad ADC y `i0` de índices; invierte el
  skinning de reposo para recalcular la posición raw (error de redondeo máx. 0,5
  unidades int16). Límite de VU1 (1024 quadwords) respetado partiendo trozos.
- Limitación actual: UV/normales se interpolan por vértice; las islas UV aún no se
  separan por esquina.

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

## Variantes excluyentes y forma visible (16/12/2026)

- El VIF de cuerpo PS2 trae **todas las variantes** del modelo (mangas, pantaloneta,
  calcetines/piernas y 4 tipos de botín/tacos). Una previa que dibuje todas las piezas
  a la vez deforma visualmente pantaloneta, tacos y piernas por solapamiento.
- La forma correcta de un jugador se obtiene filtrando las categorías visibles que
  elige `pes6_ps2vis`/`ps2body.c`. `lod_decimate.py --preview-cats 0,1,2,3,5,12,17,
  19,21,31,34,35,40,49,53` limita la previa y el error a ese aspecto (sin cambiar el
  VIF reducido, que conserva todas las variantes para cualquier jugador).
- Con ese filtro, el original PS2 exportado a OBJ sale limpio en pantaloneta, piernas
  y botas; el LOD sigue necesitando simplificación por pieza con cota de error (el
  QEM global actual sobre-reduce cabeza/hombros y variantes pequeñas).

## Correcciones previas que afectaban a la precisión

- Las rachas VIF son **tiras**; la primera versión las triangulaba como abanico
  (`(run[0],run[i+1],run[i+2])`), lo que cruzaba triángulos, creaba no-manifold y
  estropeaba la silueta. Corregido a ventana deslizante como `ps2body.c`.
- El primer QEM trabajaba en espacio raw y soldaba sin separar islas; ahora trabaja
  en mundo, separa islas y usa cuádricas por área/contorno.
- `p6m_view.c`: centrado por eje (antes sumaba X/Y/Z en `cx`) y sombreado sólido para
  materiales sin textura (`base_color` + luz).

## Prueba de ida y vuelta VIF (16/12/2026)

- `lod_decimate.py --vif-out body0996.vif` (objetivo 1,20× PSP): 2 017 triángulos,
  74 trozos, 364 grupos, 2 229 vértices, 148 080 B; `test_vif` (vif.c) lo carga y
  `decode_piece_vertices` recupera 72 piezas / 2 017 triángulos con el bbox del LOD.
- `body1187.vif`: 2 125 triángulos, 59 trozos, 306 grupos, 1 826 vértices, 124 784 B;
  carga y decodificación idénticas al LOD.
- El nombre debe ser `bodyNNNN.vif` en `<mods>/<id>/models/` para que `vifmods.c` lo
  asocie al modelo del kit; `ps2body.c` ya resuelve huesos/pesos desde `vif.h`.

## Siguiente

1. Conservar islas UV por esquina (aristas de costura) y validar con textura.
2. Probar `body0996.vif` / `body1187.vif` en el juego real (mods/models) y validar
   silueta/skinning en partido; para caras/pelos P6M1+P6MF conservar morphs y `PART`.
3. Probar más cuerpos y medir el presupuesto real en Android.
