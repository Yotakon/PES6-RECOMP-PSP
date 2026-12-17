# 76 — Tabla 2 del cuerpo VIF PS2 sin `/2048`: causa de hombros/pantaloneta/tacos deformados (17/12/2026)

## Hallazgo

La traslación local de las matrices de tabla 2 en los bloques de cuerpo PS2 de PES 6
(`body0996_orig.vif` y `body1187.vif`) **ya está en unidades del modelo**, no multiplicada
por 2048. Comprobación directa sobre los datos reales:

- Para las 27/28 entradas de tabla 2, `local_j × T1[padre_j]` (vectores fila, sin escalar)
  coincide con una matriz de tabla 1 con error máximo **4,74e-4** (precisión float32).
- Dividiendo la traslación local entre 2048, el error contra tabla 1 sube a **2,00 unidades**
  y los huesos locales se pegan al padre: las piezas con pesos a tabla 2 se deforman.
- Síntoma visual exacto (preview y runtime): tacos/botas estirados hasta y≈−128 (bbox y
  −127,8..771,3), hombros con alas, pantaloneta abombada y piernas finas. Con la composición
  correcta el cuerpo queda en y −18,0..673,8, bbox x ±379,2 / z −82,3..57,6, y se ve un
  jugador normal en T (hombros, camiseta, pantaloneta, piernas y botas con tacos cortos).

## Cambios

- `tools/ps2/vif_to_p6m.py`: `parse_rest_matrices()` y `build_ps2_skeleton()` dejan de dividir
  `/2048` la traslación local de tabla 2 (geometría, `SKEL`/`inv_bind` y FK coherentes;
  error FK 3,94e-5). `--debug-obj` y validaciones ADC/int16/layout siguen pasando.
- `tools/ps2/lod_decimate.py`: `rest_matrices()` con la misma corrección (bbox real de piezas
  996: x −379,156..379,153, y −17,976..673,763, z −82,264..57,563; 3 833 tri).
- **Runtime `runtime/common/ps2body.c`: ojo, aquí SÍ se divide `/2048`.** El rig vivo del juego
  (`0x089AFF10`) tiene la parte lineal de T1 escalada ~2048× respecto a la traslación (lineal
  ~263, traslación ~0,129× la raw) y los vértices raw van `/32768`; `local_j(tr/2048) ×
  T1_vivo[padre]` reproduce `T1_vivo[frame]`. Quitar el `/2048` en runtime multiplicaba la
  traslación por ~263 (~40 000 u) y rompía la tabla 2 en partido; restaurado en el commit
  siguiente (ver `docs/77-runtime-ps2body-tabla2-manos.md`). El `/2048` solo sobraba en el
  conversor/preview, que usan T1 raw (escala 1) y `pos/16`.
- `docs/48-vif-carga.md`: precisada la diferencia preview (T1 raw, sin `/2048`) vs runtime
  (T1 vivo escalado ~2048×, con `/2048`).

## Pruebas y previa LOD 0

- Datos usados: **solo LOD 0** = bloque 0 de `body0996_orig.vif` (87 trozos, 72 piezas,
  3 820 vértices / 3 833 triángulos), filtrado a una sola apariencia visible coherente
  (`--cats 0,1,2,3,5,12,17,19,21,31,34,35,40,49,53`: 22 secciones, 1 585 v / 1 689 tri).
- `analyze --p6m`: 46 huesos (19 + 27), `p6m validate --profile full` **PASS** (0 fallos,
  0 avisos), sin NaN/inf, layout P6M LE/stride 48/CRC OK.
- `--debug-obj`: caras VIF↔P6M coinciden, `max|dpos|=3,05e-5`, desbordes int16=0.
- Render final: `tmp/modelo_previa_0996.png` (800×800, frontal, sólido; copia en
  `/storage/emulated/0/Download/modelo_previa_0996.png`). `p6m render` con SKEL en reposo
  vs `--no-rig` da PNG **idéntico** (`cmp`): el visor no deformaba la malla; el fallo era la
  matriz de tabla 2 del conversor. El modelo LOD 0 corregido se ve como un jugador humano
  en T-pose con hombros, camiseta, pantaloneta y botas normales.
