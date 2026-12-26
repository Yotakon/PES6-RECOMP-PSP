# 56 — Formato nativo de assets P6PAK (Fase 0, 15/12/2026)

> **Actualización 19/12/2026:** P6PAK v1 (`"P6PK"`) sigue siendo el contenedor activo para
> logos (`assets/logos.p6pak`, docs/80), estadios P6M (`assets/stadiums.p6pak`) y kits
> licenciados de PS2 (`assets/kits.p6pak`, docs/82). Las entradas de estadio son `type=2
> MESH` con payload P6M completo (`"P6M "`), id `(2<<24)|(variant<<16)|(stadium<<8)|slot`,
> CRC32 y alineación 16 B; `p6_import.py stadiums ... SALIDA.p6pak` lo genera y
> `assets.c`/`p6mesh.c` lo cargan por offset/CRC sin copiar el contenedor entero. Las
> entradas de kit son `type=7 KIT` con payload P6TX fmt=8 (paleta RGBA de 256 + índices
> lineales), `flags bit0=1` si el payload va comprimido con zlib, `reserved` = tamaño
> descomprimido y `crc32` sobre los bytes guardados; id
> `(7<<24)|(equipo_psp<<12)|(ranura<<4)|parte` (docs/82). P6M2/P6TX de los packs antiguos
> siguen siendo solo lectura/migración.
>
> **Estado histórico (Paso 1, docs/68):** P6PAK, P6M2 y P6TX quedan como formatos **legados
> de solo lectura** para migrar assets. El formato canonico de malla sigue siendo P6M
> (`docs/P6M_FORMAT.md`); los conversores escriben `.p6m` o el contenedor `.p6pak` con
> payload P6M.

Objetivo: que el runtime del port lea **solo** un formato propio desde `assets/` (índice
propio, paquetes binarios), sin AFS/VIF/zlib de PS2 en el bucle de juego. La lectura de
ISO/`0_text.afs` de PS2 queda solo en la herramienta de importación.

## P6PAK v1 (little-endian)

- Cabecera 16 B: `"P6PK"` (50 36 50 4B), `u32 version=1`, `u32 n`, `u32 reservado`.
- Índice `n × 32 B`: `u32 id, type, flags, offset, size, crc32, version, reservado`.
  `type`: `1` textura P6TX, `2` malla P6M2, `3` animación, `4` esqueleto, `5` escudo,
  `6` estadio PSP directo, `7` kit (P6TX, docs/82); `8/9/10` kit PC/CFG/ASSET (docs/84); `11` publico, `12` redes; `13/14` botin textura/mapa jugador (docs/90). `flags bit0=1` = payload zlib y
  `reserved` = tamaño descomprimido (kits). `offset/size` apuntan al pack; datos alineados
  a 16 B; `crc32` (zlib) sobre los bytes guardados, verificado al leer.
- IDs por convención del importador de estadios:
  - malla: `(2 << 24) | (estadio << 8) | ranura` (ranura 8 = modelo principal, 0..7 público,
    9..10 vallas).
  - textura: `(1 << 24) | id_textura_ps2` (p. ej. `0x01002710`).

## P6M2 (malla nativa)

Cabecera 32 B: `"P6M2"`, `u32 version=1`, `u32 nverts`, `u32 ntris`, `u32 nsec`, `u32 flags`,
`u32 nbones`, `u32 reservado`.

- Vértices `nverts × 48 B`: `pos` 3×f32 (unidades PSP/PS2 compatibles: posición PS2 int32 / 16),
  `normal` 3×f32 (PS2 int16 / 4096), `uv` 2×f32 (PS2 u16 / 4096), `rgba` 4×u8 (luz horneada V4-8),
  `joints` 4×u8, `weights` 4×u8 (255 = rígido en 0), `pad` 4 B.
- Índices: `ntris × 3 × u32`.
- Secciones `nsec × 32 B` (8×u32): `node, cat, tex_id, first_index, index_count, flags, src34, src40`.
  Cada sección es un trozo de PS2 (geometría/material) con su textura de `assets` y su
  categoría; en estadios `node` = ranura de origen.

## P6TX (textura nativa indexada)

Cabecera 32 B: `"P6TX"`, `u32 version=1`, `u32 w`, `u32 h`, `u32 fmt (4|8)`, `u32 flags`,
`u32 npal (16|256)`, `u32 reservado`; paleta `npal × 4 B` RGBA; índices lineales
(fmt 4: nibble bajo primero). El importador ya deshace la permutación de paleta de PS2 y
pasa el alfa 0x80 de PS2 a 255.

## Herramienta

`tools/ps2/p6_import.py` (solo lee la fuente, nunca la modifica):

```
python3 tools/ps2/p6_import.py stadiums 0_text.afs|pes6.iso salida.p6pak --stadium 2
python3 tools/ps2/p6_import.py stadiums 0_text.afs|pes6.iso salida.p6pak --all
python3 tools/ps2/p6_import.py inspect salida.p6pak
```

El importador de estadios lee el grupo de 11 entradas (tabla de `SLES_543.62`
`0x398F00 & 0xFFFF`), el modelo principal (bloque 2), sus texturas (bloques 0/1), el público
(entradas +0..7) y las vallas (+10), y los escribe como mallas P6M2 + texturas P6TX.

## Probado (15/12/2026)

- `--stadium 2` (Catalonia Stadium / Nou Camp): 47 entradas (36 P6TX + 11 P6M2),
  3 026 900 B; el modelo principal da 7 925 vértices y 4 258 triángulos (coincide con el
  recuento de los trozos PS2); todos los CRC y cabeceras validados con `p6pak.c` (`ok 47`).
- Lector C `runtime/common/p6pak.c|h`: `p6pak_open`, búsqueda por id/tipo, lectura con CRC,
  `p6pak_mesh_check` y `p6pak_tex_check`.

## Siguiente

- Importar modelos de cuerpo con pesos/huesos y animaciones (P6M2 con `nbones`/joints y
  P6SK/P6AN), texturas de escudo y el resto de assets.
- Fase 1: integrar `p6pak.c` en `assets/` y el cargador del runtime; Fase 2: GE nativo
  dibujando P6M2.
