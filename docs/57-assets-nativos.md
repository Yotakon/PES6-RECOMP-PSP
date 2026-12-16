# 57 — Fase 1: banco nativo `assets/` (15/12/2026)

Estado: **hecho** el banco y la carga en memoria de packs `P6PAK` en el runtime; falta
la integración en el GE (Fase 2).

## Qué hace

- `runtime/common/assets.c|h`: escanea `<raiz>/assets/*.p6pak` (o `PES6_ASSETS`, archivo o
  carpeta) al arrancar, abre cada pack con `p6pak.c` y expone:
  - `pes6_assets_find(id, type)` / `pes6_assets_read(id, type, &len)`.
  - `pes6_assets_mesh_load(id, &m)` -> vista validada de `P6M2` (vértices de 48 B,
    índices u32 y secciones de 32 B).
  - `pes6_assets_tex_load(id, &t)` -> vista `P6TX` (paleta + índices) y
    `pes6_assets_tex_rgba()` para decodificar a `0xAABBGGRR` (orden del GE).
- IDs: `P6PAK_ID_MESH(estadio, ranura)` = `(2<<24)|(estadio<<8)|ranura`,
  `P6PAK_ID_TEX(id_ps2)` = `(1<<24)|id_ps2` (p. ej. `0x01002710`).
- La app crea `<raiz>/assets` al arrancar (`pick_root`) y llama a `pes6_assets_init()`
  (Android en `main.c`; escritorio en `desktop/main.c`). El runtime **no** lee AFS/VIF/zlib
  de PS2 para estos assets; solo `P6PAK`/`P6M2`/`P6TX` con CRC.

## Prueba

Pack de prueba de Nou Camp (de `tools/ps2/p6_import.py ... --stadium 2`):
- 1 pack, 47 entradas (36 texturas + 11 mallas).
- `P6PAK_ID_MESH(2,8)`: 7 925 vértices, 4 258 triángulos, 183 secciones.
- `P6PAK_ID_TEX(0x2710)`: 256×256 fmt 4, 16 colores; decodifica a RGBA sin error.
- Lector C de assets probado en host (`PES6_ASSETS=<pack>`); CRC y cabeceras `ok 47/47`.
- El pack de prueba se dejó en `/storage/emulated/0/PES6Recomp/assets/stadiums.p6pak`
  (solo Catalonia Stadium / Nou Camp; se regenerará con `--all` cuando se importen todos).

## Siguiente (Fase 2)

Dibujar `P6M2` en el GE nativo (`ge.c`/`ge_gl`/`ge_vk`) usando las texturas `P6TX` del banco
y las matrices/estados del juego, sustituyendo la conversión de estadios a PSP.
