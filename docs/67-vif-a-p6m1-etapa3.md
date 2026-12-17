# 67 — VIF PS2 → P6M1, Etapa 3 (16/12/2026)

Herramienta: `tools/ps2/vif_to_p6m1.py`. Implementa el escritor binario P6M1 y la
verificación estricta de lo escrito; el perfil de ejes/escala/winding/normal/UV contra el
GE sigue marcado `TODO: VERIFICAR` en el código y en la salida.

## Etapa 3 implementada

- `analyze ARCHIVO.vif --p6m1 SALIDA.mesh [--cats 0,1,3] [--obj SALIDA.obj]`:
  - `--cats` filtra por categorías VIF (tanto `--obj` como `--p6m1`); `--obj-cats` se
    mantiene como alias.
  - Escribe P6M1 **solo con los campos documentados** (`docs/49-mallas-p6m1.md` +
    `runtime/common/mesh.h|c`), en little-endian:
    - cabecera 16 B: `"P6M1"`, `u32 version=1`, `u32 nverts`, `u32 ntris`;
    - `nverts × 32 B`: `f32 x,y,z, u,v, nx,ny,nz`;
    - `ntris × 12 B`: `u32 a,b,c` (índices 0-based);
    - sin cola, extensión, metadatos ni campos inventados.
  - Geometría: pose de reposo con skinning tabla 1/tabla 2 (fórmula de `docs/48`),
    posiciones mundo `(pos/16)·M`; normales transformadas y normalizadas; UV PS2 crudas
    (`u/4096, v/4096`, con wrap, sin invertir V); tiras ADC convertidas a lista de
    triángulos conservando el winding (se intercambian los triángulos impares de cada
    tira, como `ps2face_a_p6m1.py`), degenerados omitidos.
  - Validaciones antes de escribir: malla no vacía, conteos u32, tamaño de archivo,
    índices en rango, triángulos sin índices repetidos, coordenadas/UV/normales finitas,
    normal unitaria (`< 1e-3`), recuento `crudos == exportados + degenerados`.
  - Verificación tras escribir: `read_p6m1()` independiente y estricto relee el archivo,
    comprueba magic/version/conteos/tamaño exacto `16 + 32*nv + 12*nt`, índices y valores
    finitos, igualdad byte a byte con lo escrito, y bbox f32 contra la reconstrucción;
    también valida la longitud unitaria de las normales f32 (`read_p6m1` usa `math.isfinite`).
  - Si se pide `--p6m1` sobre un VIF crudo sin bloque de modelo PES 6 (`03 00 FF FF`) sale
    con error claro.
- `--obj` sigue exportando la previa desde la misma reconstrucción (ahora `vt` con V
  invertida para OBJ, caras `1-based`, winding de tira corregido).
- `preview_malla.py` acepta el `.mesh` generado (previa 1400×1400, 1 689 triángulos).

## Pruebas reales

- `build/lod_test/body0996_orig.vif` con `--cats 0,1,2,3,5,12,17,19,21,31,34,35,40,49,53`:
  - `build/lod_test/body0996_orig.mesh`: **1 585 v / 1 689 tri**, **71 004 B** =
    `16 + 1585*32 + 1689*12`; cabecera `50 36 4d 31 01 00 00 00 31 06 00 00 99 06 00 00`
    (`P6M1`, v1, 1585, 1689); índices `0..1584`; `max|len(nrm)-1|` f32 `3.87e-8`; bbox mundo
    `(-379.156,-127.769,-82.264)..(379.153,762.408,57.562)`; UV PS2 crudas
    `u 0.0017..1.0793, v 0.0037..2.0193`; 267 degenerados omitidos.
- `body0996_full.mesh` (sin filtro): **3 820 v / 3 833 tri**, **168 252 B**, índices
  `0..3819`, bbox mundo `(-379.156,-127.769,-82.264)..(379.153,771.346,57.562)`;
  `body0996_reduced.mesh` (`body0996.vif`): **2 229 v / 2 017 tri**, **95 548 B**.
- Los tres `.mesh` cargan con el lector C real `runtime/common/mesh.c`
  (`pes6_mesh_load`): `nv`/`nt` correctos, `id=-1`, `bad_idx=0`.
- Lector independiente Python: `read_p6m1` estricto OK en los tres (magic, versión,
  tamaño exacto, índices, finitez, igualdad byte a byte).

## Pendiente / TODO: VERIFICAR

- **Ejes/escala**: P6M1 no tiene campos de transformación; el escritor guarda la pose de
  reposo en unidades mundo del rig de `docs/48`. Falta comprobar en el GE qué factor de
  escala/ejes necesita un cuerpo VIF (las caras P6M1 usan `/32768` y Y hacia abajo).
- **Normales**: el escritor usa la normal PS2 transformada por `inv(A)^T` (sin negar);
  `ps2body.c` niega la normal PS2 (`-nrm/32767`). Verificar signo contra el GE.
- **Winding**: se conserva el winding de tira PS2 (intercambio de triángulos impares);
  verificar cara exterior/culling en el GE.
- **UV V**: P6M1 guarda `v/4096` cruda (como `ps2face_a_p6m1.py`/`ps2body.c`), el OBJ la
  invierte; verificar orientación en el GE y el wrap >1.
- **Rigidez**: P6M1 no lleva huesos, pesos, jerarquía, animación, materiales ni textura
  embebida; un cuerpo con skinning queda horneado en una única pose estática. Textura
  externa PNG/PAM. `mesh.c` acepta bytes de cola aunque el escritor produce tamaño exacto
  (`TODO: VERIFICAR` especificación externa).
