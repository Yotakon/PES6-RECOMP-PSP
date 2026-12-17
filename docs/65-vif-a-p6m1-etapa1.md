# 65 — VIF PS2 → P6M1, Etapa 1 (16/12/2026)

Herramienta: `tools/ps2/vif_to_p6m1.py` (solo Etapa 1; no escribe P6M1 aún).

## P6M1 según la documentación del repo

Fuente usada: `docs/49-mallas-p6m1.md`, `runtime/common/mesh.h`, `runtime/common/mesh.c`
(la documentación externa que se iba a pegar en el mensaje no llegó adjunta).

- Little-endian. Cabecera de 16 B: `"P6M1"` + `u32 version=1` + `u32 nverts` + `u32 ntris`.
- `nverts` vértices de 32 B: `f32 x,y,z, u,v, nx,ny,nz`.
- `ntris` triángulos de 12 B: `u32 a,b,c`.
- Sin padding ni alineación declarada por la doc; el lector C exige
  `16 + 32*nverts + 12*ntris <= tamaño` y copia floats/u32 nativos (LE en ARM/PC).
- **No tiene jerarquía, huesos, pesos, materiales, textura embebida, flags, escala ni
  particiones**: es una malla rígida única. La textura es externa (`<nombre>.png` o
  `.pam`, un atlas por malla). Los morphs van aparte en `<nombre>.morf` (`P6MF`, 15
  gestos) y `PART` (ojos/cuencas/boca) también vive en ese `.morf`, no en P6M1.
- Escala/ejes: doc `docs/49`: posiciones en unidades int16 (`GE /32768`), cara con Y
  hacia abajo (`y` aprox. −1320..222); no hay campo de transformación en la cabecera.
- **TODO: VERIFICAR** en la especificación externa: (1) si permite bytes de cola
  (el lector C actual los ignora) o exige igualdad exacta; (2) endianness/alineación
  formales; (3) si preservar jerarquía/bones requiere otro formato (P6M único) o un
  contenedor lateral; (4) ejes/escala exactos al convertir un cuerpo VIF PS2 (rellenar
  solo tras Etapa 2).

## Etapa 1 implementada

- `hexdump ARCHIVO.vif [--out SALIDA.hex] [--start HEX] [--length N]`: offset hex,
  16 bytes/fila y columna ASCII.
- `analyze ARCHIVO.vif [--hexdump-out SALIDA.hex] [--max-commands N] [--obj SALIDA.obj]
  [--obj-cats ...]`:
  - Detecta bloque de modelo PES 6 (`03 00 FF FF`, trozos con cabecera 0xB0 y cadena
    VIF desde +0xB0) o stream VIF crudo (solo hexdump/resumen; TODO: VERIFICAR DMA
    externa si la hay).
  - Parsea códigos VIF: `NOP`, `STCYCL`, `OFFSET`, `BASE`, `ITOP`, `STMOD`,
    `MSKPATH3`, `MARK`, `FLUSHE/FLUSH/FLUSHEND`, `MSCAL/MSCALF/MSCNT`, `STMASK`,
    `STROW/STCOL`, `MPG`, `UNPACK` V1..V4 con bits 32/16/8/5 (V4-5 marcado TODO).
    Los códigos/longitudes desconocidos se reportan como `TODO: VERIFICAR`.
  - Resume por trozo (nodo, categoría, n1/n2, comandos) y por comando, histograma de
    UNPACK por `(VN,bits)`, payload y rango de direcciones VU1.
  - OBJ opcional: reconstruye grupos por UNPACK `V4-16`/`V2-16`, memoria VU1 con
    STCYCL, vértices con pesos/huesos (tabla 1/2), tiras con ADC y paridad global,
    descarta degenerados, aplica skinning de reposo (fórmula docs/48; TODO validar en
    Etapa 2) y exporta OBJ. Valida índices con `assert`, cuenta vértices/triángulos y
    calcula bbox. `--obj-cats` filtra categorías visibles para la previa.
- No escribe P6M1: Etapa 2 (geometría/escala/winding/skinning validados) y Etapa 3
  (escritor P6M1) quedan pendientes; el script deja `TODO: VERIFICAR` explícitos.

## Pruebas reales

- `build/lod_test/body0996_orig.vif` (129 856 B, bloque PS2 original):
  `analyze --obj --obj-cats 0,1,2,3,5,12,17,19,21,31,34,35,40,49,53` →
  86 trozos, 2 347 UNPACK (V1-32:87, V2-16:898, V3-16:804, V4-16:558),
  1 585 vértices / 1 689 triángulos, bbox
  `(-379.156,-127.769,-82.264)..(379.153,762.408,57.562)`; 25 códigos `UNKNOWN_00`
  de relleno `0x61` reportados como TODO.
- `build/lod_test/body0996.vif` (VIF reducido): hex dump de cabecera y OBJ de previa
  correctos (736 v / 807 tri con filtro de categorías; bbox coherente).
