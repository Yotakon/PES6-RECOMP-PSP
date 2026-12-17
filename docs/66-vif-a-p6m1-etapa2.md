# 66 — VIF PS2 → P6M1, Etapa 2 (16/12/2026)

Herramienta: `tools/ps2/vif_to_p6m1.py` (Etapas 1 y 2; **no escribe P6M1 aún**, Etapa 3).
Documento base del modelo: `docs/49-mallas-p6m1.md` + `runtime/common/mesh.h|c`; la
especificación externa que se iba a pegar no llegó adjunta.

## Etapa 2 implementada

- `analyze --obj SALIDA.obj [--obj-cats ...]` reconstruye la geometría del bloque PES 6:
  - grupos de vértices (`V4-16` cabecera + `V2-16` ficha) y memoria VU1 con `STCYCL`;
  - vértices únicos en orden de índice: posición int16 (`/16`), normal int16 (`/32767`),
    pesos (12 bits) y UV (`/4096`, V invertida `1 - v` para OBJ);
  - skinning de reposo con tabla 1 (`+0x80`, 19 matrices) y tabla 2 (`+0x14/+0x18/+0x1C`,
    `local/2048 × T1[padre]`), fórmula fila `mundo = Σ w · (pos,1) · M` de `docs/48`;
    normal transformada con `inv(A)^T` de la matriz mezclada y normalizada;
  - tiras ADC=0 con paridad global (`i0 % 2`), degenerados omitidos;
  - OBJ con `v`, `vt`, `vn` y caras `f a/a/a b/b/b c/c/c` (sin textura).
- Validaciones de Etapa 2: índices OBJ en rango, atributos alineados (`v == vt == vn`),
  fallo explícito si hay trozos/grupos/índices estructuralmente inconsistentes, y
  recuento `triangulos crudos == exportados + degenerados` (assert).
- Se informa de `normales crudas cero`, `normales tras skin cero`, `pesos fallback`,
  bbox raw int16, bbox mundo, rango UV (puede salir de 0..1 por wrap de textura).
- `NOP`: cualquier código con `cmd == 0` se reporta como `NOP` (en los cuerpos aparece
  `0x00000061`; `vif.c` lo salta como NOP). Ya no salen 25 `UNKNOWN_00` falsos en `0996`.

## Pruebas reales

- `build/lod_test/body0996_orig.vif` (129 856 B, bloque PS2 original):
  - 87 trozos, 10 nodos, 4 373 comandos VIF, 0 desconocidos; 2 347 UNPACK
    (`V1-32:87, V2-16:898, V3-16:804, V4-16:558`), payload 92 852 B, VU1 `0x0..0x1C0`.
  - OBJ completo: **3 820 vértices / 3 833 triángulos** de 4 529 crudos (696 degenerados
    omitidos), 1 059 tiras ADC, 0 normales crudas/tras skin cero, 0 fallback de pesos;
    bbox raw int16 `(-1079,-1072,-1811)..(3247,1190,1976)`, bbox mundo
    `(-379.156,-127.769,-82.264)..(379.153,771.346,57.562)`; UV
    `u 0.0000..2.5754, v -1.1162..1.0000`.
  - Filtrado visible (`--obj-cats 0,1,2,3,5,12,17,19,21,31,34,35,40,49,53`):
    **1 585 v / 1 689 tri** de 1 956 crudos (267 degenerados), bbox mundo
    `(-379.156,-127.769,-82.264)..(379.153,762.408,57.562)`.
  - OBJ validado con lector independiente: `v == vt == vn == 3820`, 3 833 caras,
    `max |len(normal)-1| = 7.5e-7`.
  - Coincide con `tools/ps2/pes6_ps2model.py check` en vértices (3 820) y en
    `triángulos crudos - degenerados = 4 529 - 696 = 3 833`.
- `build/lod_test/body0996.vif` (VIF reducido, 148 080 B): 3 trozos; OBJ
  **2 229 v / 2 017 tri** de 3 015 crudos (998 degenerados), bbox coherente con el
  original; 0 normales cero y 0 fallback.
- `hexdump build/lod_test/body0996_orig.vif --start 0xE60 --length 0x40` y
  `--hexdump-out` comprobados (offset 8 hex, 16 B/fila, ASCII).

## Pendiente / TODO: VERIFICAR (Etapa 3)

- Escribir P6M1 (cabecera 16 B `"P6M1", v1, nv, nt`; vértices 32 B `f32 x,y,z,u,v,nx,ny,nz`;
  triángulos 12 B `u32 a,b,c`) sin inventar campos.
- Confirmar contra el GE: escala/ejes (el OBJ usa mundo de reposo `(pos/16)·M`; el juego
  usa rig vivo y `/32768`), signo de normales (`ps2body.c` niega la normal PS2), winding y
  orientación V de UV (`1-v` en OBJ vs `v/4096` en `ps2body.c`; wrap >1).
- P6M1 es una malla rígida única: no conserva jerarquía, huesos, pesos, animación,
  materiales ni textura embebida; un cuerpo VIF con skinning solo podría hornearse en una
  pose estática (textura externa PNG/PAM). La ambigüedad de bytes de cola/endianness del
  lector C sigue marcada `TODO: VERIFICAR` desde `docs/65`.
