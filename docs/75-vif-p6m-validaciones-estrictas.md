# 75 — Validaciones estrictas VIF PS2 → P6M (`vif_to_p6m.py`) (17/12/2026)

Endurecimiento de `tools/ps2/vif_to_p6m.py` sin cambiar la geometría emitida (mismos
conteos y `p6m validate --profile full` PASS).

## 1. ADC en VIF

- `decode_index_entries()` lee la lista de índices de cada trozo como UNPACK little-endian
  sin signo (`<`) a partir de `i0` (formatos `V3-16`/`V4-16`/`V3-32`, `cl=wl=1`). El bit 15
  de cada índice es **ADC**: 1 corta la tira y no dibuja el triángulo que acaba en ese
  índice; los bits 0..14 son la dirección VU1. Cualquier otro UNPACK en la zona de índices
  es error (evita ignorar datos o desalinear `i0`).
- `triangle_runs_from_entries()` separa las rachas ADC=0 con la misma regla que
  `tools/ps2/pes6_ps2model.py:triangle_runs` y `runtime/common/vif.c`: cada racha empieza
  dos índices antes (vértices de arranque) y, si el arranque cae en índice impar, se repite
  el primero para conservar paridad/winding. Se valida que dentro de la racha que dibuja
  triángulos no hay ningún ADC=1 (solo pueden estar en los dos arranques): no se cruzan
  cortes ni aparecen caras estiradas entre partes desconectadas.
- Se rechazan UNPACK `V*-5` o de atributos con bits no soportados (`V2/V3/V4-16`, `V1/V3-32`).
- El log añade `cortes ADC` y `paridad ADC` por malla. Pruebas reales:
  `body0996_orig.vif` → 1 059 tiras, 2 961 cortes, 666 paridades, 3 820 v / 3 833 tri;
  `body1187.vif` → 2 125 tiras, 4 327 cortes, 1 051 paridades, 1 826 v / 2 125 tri.
  Corte sintético con ADC=1 intermedio: 2 rachas separadas.

## 2. BBox original, escala y round() int16

- `int16_scale_info()` calcula el centro y la escala simétrica exacta del bbox mundo
  (`32767 / semiextensión máxima`), convierte cada componente con `round()` (no `int()`)
  y verifica que todo queda en `[-32768, 32767]`; el bbox raw también se valida en rango
  int16. P6M guarda posiciones **f32** (no se truncan); esta pasada valida precisión y
  desbordamiento.
- Prueba `body0996_orig.vif`: bbox raw `x −1079..3247, y −1072..1190, z −1811..1976`,
  escala exacta `72.8872633`, rango `round()` `[-32767..32767]`, desbordes `0`,
  error máximo de cuantización `0.00686` unidades. Se imprime en `print_mesh_stats()`.

## 3. Layout P6M: endianness y stride

- `validate_p6m_layout()` valida el `.p6m` generado con `struct` little-endian (`<`):
  cabecera 16 B (`"P6M "`, versión 1), índice de bloques de 32 B, payloads alineados a
  16 B sin solapes, CRC32 de cada bloque, y `GEO1`: cabecera 20 B, `nv` vértices con stride
  `48 B` (`struct.calcsize("<8f4B4B4B4x") == 48`, múltiplo de 16 B), índices `u32`
  alineados a 4 B, secciones de 32 B y tamaño exacto; cuenta NaN/inf y valida índices.
- Se ejecuta al escribir el P6M y antes de exportar con `--debug-obj`.

## 4. `--debug-obj [PREFIJO]`

- Opción de `analyze` (requiere `--p6m`): reconstruye la malla cruda del VIF y exporta
  `PREFIJO_vif.obj` y `PREFIJO_p6m.obj` (releída del `.p6m` final). Sin `PREFIJO` usa el
  nombre de `--p6m`. Imprime NaN, infinitos, índices fuera de rango, bbox raw, escala
  int16/desbordes, layout y diferencias VIF↔P6M; lanza error si algo falla.
- Pruebas reales (`body0996_orig.vif`, `body1187.vif` y `body0996_orig.vif --cats ...`):
  `NaN=0 inf=0 indices_fuera=0`, `caras_coinciden=si`, `max|dpos|=3.05e-05`,
  `max|dnrm|=2.98e-08`, `max|duv|=0`, layout OK y `p6m validate --profile full` PASS.
- `--debug-obj` sin `--p6m` sale con error claro (`rc=1`).
