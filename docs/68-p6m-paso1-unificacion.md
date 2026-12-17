# 68 — P6M Paso 1: núcleo, importador P6PAK/P6TX y conversores a P6M (16/12/2026)

Objetivo del Paso 1: dejar **P6M como único formato activo** en el núcleo y en los
conversores. P6M1, P6M2, P6MF, P6PAK y P6TX quedan solo como **lectores de migración**.
El runtime Android (adaptador `P6M → pes6_ge_mesh`, sustitutos de `mesh.c`/`ball3d.c`/
`p6mesh.c`/`assets.c`) es el Paso 2.

## Lo implementado

- **Núcleo C (`runtime/common/p6m_import.c|h`, `tools/p6m/p6m.c`):**
  - Nuevo formato de importación `p6pak`: lee cabecera/índice P6PAK v1 (límites y CRC32),
    elige la entrada P6M2 (`--entry ID`, o la única del pack y, si hay varias, error claro)
    y decodifica sus texturas **P6TX fmt 4/8** referenciadas a bloques `TEX` RGBA8,
    enlazando `MATL.tex` con el material `tex_<id>`.
  - Normalización de pesos P6M2 al convenio P6M: `(255,0,0,0)` con hueso 0 (rígido) pasa a
    pesos 0; pesos activos u8 se escalan a suma 128. Se conserva `GEOM.flags`.
  - `p6m_import_file_entry()` pública; el CLI admite `--entry ID` en `info`, `convert`,
    `validate`, `obj` y `render`. `p6pak` añadido a la lista de importadores y extensiones
    `.p6pak/.p6pk`; `p6m convert PACK.p6pak OUT.p6m --entry ID` genera un P6M autosuficiente.
- **Lector/escritor Python (`tools/p6m/p6m_lib.py`):**
  - Implementa `docs/P6M_FORMAT.md`: cabecera `"P6M "`, índice 32 B, bloques alineados a
    16 B con CRC32 (`GEOM/MATL/TEX/MORPH MOR2/SKEL/ANIM/META`), perfiles/flags derivados y
    relectura de verificación antes de escribir. API `pack_p6m/read_p6m/write_p6m`,
    `mat_default`, `section_default`, `decode_p6tx` (solo migración).
  - Acepta skin/morphs/animaciones en el modelo canónico; cubierto con fixture
    `geom + SKEL + pesos + ANIM + MORPH + TEX` validado PASS por el CLI C.
- **Conversores que emiten `.p6m` directamente:**
  - `tools/ps2/p6_import.py stadiums FUENTE SALIDA [--slots ...]`: genera
    `stadium_XX_slotNN.p6m` (o un único `.p6m` si solo se pide un modelo) con texturas PS2
    4/8 bits embebidas (RGBA8), secciones `node/cat/mat`, luz horneada `V4-8` y flags de
    overlay. `--psp-template` deja aparte `stadium_XX_stad1_main.bin`; ya no escribe
    P6PAK/P6M2/P6TX. `inspect` lee `.p6m` y, por migración, P6PAK legado en solo lectura.
  - `tools/ps2/p6tool.py p6m VIF SALIDA.p6m [--slot N]`: etapa 4 escribe GEOM+MATL+META
    (materiales por id de textura PS2; sin TEX porque el VIF no trae píxeles). Las etapas
    `info/extract/hexdump` de P6PAK quedan como inspección de packs legados.
  - `tools/ps2/vif_to_p6m.py` (renombrado desde `vif_to_p6m1.py`): `analyze --p6m OUT.p6m`
    escribe GEOM+MATL+META; mantiene OBJ de previa y el horneado de la pose de reposo.
    Pendiente documentado: `SKEL`/pesos/`ANIM` reales del rig PS2 y signo/escala/UV en GE.
  - `tools/ps2/p6_export.py`: `p6m MODELO.p6m OUT.{obj|glb}` y
    `ps2 FUENTE OUT.{obj|glb} --stadium N` construyen desde P6M/p6m_lib; ya no lee P6M2 ni
    escribe formatos nativos (solo OBJ/GLB de inspección).
  - `tools/ps2/p6_verify.py`: `verify SALIDA_DIR|MODELO.p6m FUENTE --stadium N` compara P6M
    contra VIF PS2 (geometría/UV/normal por triángulo, bbox, texturas embebidas).
  - **Runtime, menú Datos > Conversión:** `runtime/common/pcface.c` emite un único
    `<stem>.p6m` con GEOM+MATL+TEX (atlas 512 embebido)+MORPH (15 gestos `gesture_N` y
    `part[3]`) y actualiza `map.txt` a `.p6m`; `runtime/common/pcball.c` emite `<stem>.p6m`
    con TEX opcional del PNG del mapa y actualiza `map.txt`; `assetconv.c` copia `map.txt`
    con `.bin → .p6m`. Cabeceras `pcface.h`/`pcball.h`/`assetconv.h` actualizadas.
  - **Para `tools/cara/`**: `pc_face.py`, `fmdl_face.py`, `fmdl_pelo.py`, `ps2face_a_p6m1.py`
    y `psp_a_2021.py` emiten P6M con textura embebida (atlas y morphs en `pc_face.py`);
    `psp_a_2021.py` lee P6M y, por migración, P6M1. `preview_malla.py` sigue leyendo P6M1
    legado como visor de depuración.
  - `.github/workflows/emulador.yml`: la preparación de estadio PS2 usa el nuevo directorio
    de modelos P6M (el push al emulador se completará en el Paso 2 cuando el runtime lea P6M).
- **Pruebas (`tools/p6m/p6m_test.sh`):** añadidos P6PAK sintético con P6M2 + P6TX fmt4/fmt8
  → P6M con 2 texturas embebidas (`--entry`), y P6M nativo con `SKEL` + pesos + `ANIM` +
  `MORPH` + `TEX`; junto a los casos existentes P6M1 real, P6M2 simple y P6M1+P6MF → MOR2.

## Perfiles de coordenadas conservados (sin cambios de ejes; TODO: VERIFICAR en GE)

| Origen → P6M | Posición / normal / UV | Escala / ejes |
|---|---|---|
| Estadio PS2 (VIF) | pos int32 `/16`, normal int16 `/4096` con `ny` negado, UV u16 `/4096` (wrap) | coordenadas de juego; `node` = ranura PS2; `mat` por textura; luz `V4-8` en `rgba` |
| Cuerpo PS2 (VIF) | pose de reposo `(pos/16)·M`, normal por `inv(A)^T`, UV `/4096` | horneado en GEOM (sin SKEL/pesos aún); `TODO: VERIFICAR` contra `ps2body.c`/GE |
| Cara/pelo PES 6 PC | pos `×16` (unidades int16), normales normalizadas, UV del .bin | Y hacia abajo como P6M1; atlas 512 embebido; `TODO: VERIFICAR` V/UV y winding en adaptador Paso 2 |
| Balón PC | pos escaladas a radio 90, normal/UV originales | layout P6M x,y,z / u,v / nx,ny,nz; TEX opcional del PNG del mapa |
| GLTF/GLB/OBJ | transformaciones de nodos aplicadas si son estáticas | sin esqueleto/morph glTF aún (Etapa 6) |

## Pruebas reales ejecutadas

- `python3 tools/ps2/p6_import.py stadiums ~/pes6data/ps2_0_text.afs DIR --stadium 2 --slots 8,11`:
  - `stadium_02_slot08.p6m`: **2 241 120 B**, 7 844 v, 4 227 tri, 181 secciones,
    31 materiales, 30 texturas embebidas; `p6m validate`: **PASS** (1 INFO multi-parte);
    ausentes en PS2: 1 ID (`2752`). `p6_verify`: **PASS con WARNING**, tris 4 227 = PS2,
    texturas usadas 30/31 embebidas.
  - `stadium_02_slot11.p6m`: 250 944 B, 3 350 v, 1 595 tri, 115 secciones, 2 texturas.
- `p6m convert /storage/.../stadiums.p6pak camp.p6m --entry 0x02000208` (pack legado real de
  53 entradas): 7 844 v, 4 227 tri, 181 secciones, 31 materiales, 30 texturas; `validate`
  **PASS**.
- `python3 tools/ps2/p6tool.py p6m 7609.bin 7609.p6m --slot 8` (entrada 7609 real del
  `0_text.afs` PS2): 7 925 v, 4 258 tri, 183 secciones, 32 materiales; **PASS**.
- `python3 tools/ps2/vif_to_p6m.py analyze build/lod_test/body0996.vif --p6m body.p6m
  --cats 0,1,2,3,5,12,17,19,21,31,34,35,40,49,53`: 736 v, 807 tri, 45 424 B; **PASS**.
- `pcface.c` con `wepes3d/tests/seed/pc_face.bin`: `face_pc.p6m` **616 KB**, 1 094 v,
  2 033 tri, 1 textura, 15 morphs; `validate` **PASS** (20 degenerados WARN).
- `pcball.c` con fixture PC ball sintético (cabecera `20 05 04 20`, 3 v, 1 tri): `ball.p6m`
  **PASS**; falta probar con un `.bin` real de Ballserver en el teléfono.
- `p6_export.py p6m stadium_02_slot08.p6m out.glb`: 7 844 v, 4 227 tri, 31 grupos,
  30 texturas; `p6_export.py ps2 ... --stadium 2 --slot 11 --no-textures` → OBJ OK.
- `sh tools/p6m/p6m_test.sh DIR`: **PASS** (incluye P6PAK real sintético y modelo con
  SKEL/ANIM/MORPH/TEX).

## Pendiente / Paso 2

- **Runtime Android:** sigue leyendo P6M1/P6MF en `mesh.c`/`ball3d.c`, P6M2/P6TX/P6PAK en
  `assets.c`/`p6mesh.c` y PNG externos en `faces.c`/`balls.c`; toca adaptar `p6mesh.c`/GE
  para consumir P6M nativo (GEOM+MATL+TEX+MORPH/SKEL/ANIM, alfa/atest/blend/cull, luz
  horneada, skinning y morphs), retirar los lectores heredados cuando todo migre y conectar
  el directorio P6M en `assets`/`stadiums.c`/emulador.
- **glTF/GLB:** importar esqueleto (`skins`/`invBind`) y morph targets a `SKEL`/`MORPH`;
  `vif_to_p6m` aún hornea la pose de reposo sin huesos/pesos/animación (mapeo del rig PS2
  `TODO: VERIFICAR`).
- **Pruebas en dispositivo:** conversión desde el menú Datos con un mod real (cara, pelo,
  balón) y apertura del `.p6m` en el visor; pendiente hasta integrar el adaptador runtime.
- Mantener `TODO: VERIFICAR` para ejes/escala/UV/winding por destino y correspondencia
  exacta de `SKEL` con `RIG_STRUCT 0x089AFF10`.
