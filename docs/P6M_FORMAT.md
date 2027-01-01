# P6M — formato único de modelo (especificación consolidada)

Estado: **implementado** en `runtime/common/p6m.h|c`, `runtime/common/p6m_import.h|c`,
`tools/p6m/p6m.c`, `tools/p6m/p6m_lib.py`, `tools/p6m/p6m_validate.h|c` y probado con
P6M1 real, P6M2/P6PAK+P6TX reales y P6M sintéticos (`tools/p6m/p6m_test.sh`). Esta spec
sustituye la separación histórica P6M1/P6M2/P6MF: son formatos heredados que solo se
importan (migración) al modelo canónico P6M. Desde el Paso 1 (docs/68) los conversores
(`p6_import.py`, `p6tool.py`, `vif_to_p6m.py`, `p6_export.py`, `pcface.c`, `pcball.c`)
escriben directamente `.p6m`; P6PAK/P6TX/P6M2/P6M1/P6MF ya no se generan.

Todo lo que no se haya comprobado contra binarios/consumidores reales del juego figura como
`TODO: VERIFICAR`. No se inventan offsets ni campos de estructuras del juego: los layouts de
abajo son el formato propio P6M v1 definido en el repo (`docs/59`, `docs/60`, `docs/56`) y
extendido aquí de forma explícita.

## 1. Resumen y perfiles

Un único archivo `.p6m`, little-endian, con cabecera `"P6M "` v1 e índice de bloques
versionados con CRC32 (mismo patrón que P6PAK). Los bloques son opcionales; un modelo rígido
no paga por funciones que no usa.

| Perfil | Contenido admitido | Uso |
|---|---|---|
| `SIMPLE` (1, rígido) | `GEOM` con **1 sección**; `MATL`/`TEX` opcionales (1 material/textura); `MORPH` opcional; `META` opcional. **No** admite `SKEL`, pesos activos ni `ANIM`. | Caras, pelo, balones, props, piezas rígidas: layout directo a `pes6_ge_mesh`/GE, archivo mínimo. |
| `FULL` (2, extendido) | Todo lo anterior + múltiples secciones/trozos con `node/cat`, `MATL`/`TEX` múltiples, `MORPH` (15 gestos faciales o N canales), `SKEL` + skin en vértices, `ANIM`. | Estadios PS2, cuerpos con rig, modelos propios importados de glTF/GLB/OBJ, migración P6M2/P6PAK. |

- **Luz**: color RGBA por vértice (`rgba` en `GEOM`, luz horneada V4-8 como en P6M2/PS2) y
  `base_color`/textura en `MATL`. No hay luces dinámicas ni PBR (el GE real no los consume).
- **Optimizable**: `META.opt_flags` registra transformaciones aplicadas (deduplicar vértices,
  ordenar por material, LOD decimado) sin cambiar el layout; los bloques opcionales permiten
  recortar el archivo por perfil. Reglas en §6.
- **Importación de varias versiones de PES y modelos propios**: todos los importadores
  (`p6m`, `p6m1`+P6MF, `p6m2`, `obj`, `gltf`/`glb`; `fbx` reservado) traducen a la misma
  estructura canónica `p6m_model` y el escritor único emite P6M (§7).

## 2. Contenedor P6M v1

### Cabecera (16 B, offset 0)

| Offset | Tipo | Campo | Valor |
|---:|---|---|---|
| 0x00 | char[4] | magic | `"P6M "` (50 36 4D 20) |
| 0x04 | u32 | version | `1` |
| 0x08 | u32 | nblocks | nº de entradas del índice |
| 0x0C | u32 | flags | resumen derivado (§3); `0` en archivos antiguos = inferir |

### Índice de bloques (`nblocks × 32 B`, desde offset 0x10)

| Offset | Tipo | Campo | Descripción |
|---:|---|---|---|
| +0x00 | u32 | type | `1 GEOM`, `2 MATL`, `3 TEX`, `4 MORPH`, `5 SKEL`, `6 ANIM`, `7 META` |
| +0x04 | u32 | id | índice dentro del tipo (p. ej. nº de textura en TEX); 0 en bloques únicos |
| +0x08 | u32 | flags | flags por bloque (reservado = 0) |
| +0x0C | u32 | offset | offset absoluto del payload desde el inicio del archivo |
| +0x10 | u32 | size | tamaño del payload en bytes |
| +0x14 | u32 | crc32 | CRC32 (zlib) del payload; 0 = no comprobar |
| +0x18 | u32 | version | `1` |
| +0x1C | u32 | reserved | 0 |

Reglas: payloads alineados a **16 B** (relleno de ceros antes del siguiente bloque); offsets y
tamaños dentro del archivo; CRC32 verificado al leer; límites del lector: `nblocks <= 1024`,
`nv <= 2 000 000`, `nt <= 4 000 000`, `nsec <= 1 000 000`, texturas `<= 4096×4096`,
`nmorph <= 256`, `nbones <= 4096`, `nanims <= 1024`, `nch <= 4096`, `nkeys <= 1 000 000`.
`META` debe ir tras los bloques cuyo contenido describe (el escritor lo emite último).
Bloques desconocidos: un lector futuro debería saltarlos por el índice; el lector actual
(`p6m.c`) devuelve error si un tipo no está implementado (`TODO: VERIFICAR` política al añadir
tipos nuevos).

## 3. Flags de cabecera (`u32 flags`, offset 0x0C)

Bits derivados del contenido (el escritor los calcula; el lector los guarda en `hdr_flags`):

| Bit | Nombre | Significado |
|---:|---|---|
| 0 | `RIGID` | sin huesos ni pesos activos (perfil simple compatible) |
| 1 | `SKINNED` | hay `SKEL` o pesos de skin activos |
| 2 | `MULTI_PART` | más de una sección/trozo (`nsec > 1`) |
| 3 | `TEXTURED` | hay `MATL` o `TEX` |
| 4 | `MORPH` | hay bloque `MORPH` |
| 5 | `ANIM` | hay bloque `ANIM` |
| 6 | `OPTIMIZED` | `META.opt_flags != 0` |
| 7..31 | — | reservados, deben ser 0 |

Bits de `META.opt_flags` (informativos): `0x01` vértices deduplicados, `0x02` secciones
ordenadas por material, `0x04` geometría decimada (LOD).

## 4. Bloques y estructuras

Todos los campos son little-endian. Los bloques únicos llevan una firma de 4 B con su
versión (`GEO1`, `MAT1`, `TEX1`, `MOR1`, `SKL1`, `ANM1`, `MET1`).

### 4.1 `GEOM` (tipo 1) — payload `"GEO1"`

Cabecera 20 B:

| Offset | Tipo | Campo |
|---:|---|---|
| 0 | char[4] | `"GEO1"` |
| 4 | u32 | nv (vértices) |
| 8 | u32 | nt (triángulos) |
| 12 | u32 | nsec (secciones) |
| 16 | u32 | flags (flags de geometría del origen; 0 por defecto) |

Vértices `nv × 48 B` (layout canónico de P6M2, alineado a 16 B):

| Offset | Tipo | Campo | Notas |
|---:|---|---|---|
| 0x00 | f32×3 | `pos` | x, y, z (unidades del perfil; ver §6) |
| 0x0C | f32×3 | `nrm` | normal |
| 0x18 | f32×2 | `uv` | u, v (wrap permitido; PS2 4096 = 1.0 al importar) |
| 0x20 | u8×4 | `rgba` | color/luz horneada R,G,B,A |
| 0x24 | u8×4 | `joints` | índices de hueso 0..7; 0 si rígido |
| 0x28 | u8×4 | `weights` | pesos 0..128 (128 = 1.0); suma 128 por vértice o 0 si rígido |
| 0x2C | u8×4 | `pad` | relleno 0 |

Índices `nt × 3 × u32` (triángulos, cada índice `< nv`).

Secciones `nsec × 32 B` (`8 × u32`):

| Campo | Descripción |
|---|---|
| `node` | ranura/nodo de origen (estadios PS2->P6M: ranura PSP 0..26 destino: `p6_import.py` conserva la ranura del bloque 2 de base+8, publico base+0..7 -> 14..17, base+9 -> 14..17 por lado, vallas base+10 -> 21/7; caras/balones: 8 convencional) |
| `cat` | categoría/trozo PS2 (p. ej. variantes de cuerpo; en estadios es el subnodo de visibilidad +0x43 que el juego PSP consulta en 08816dc8 -> 08815f7c); 0 si no aplica |
| `mat` | índice en el bloque `MATL` |
| `first_index` | primer índice (u32) en la lista de índices |
| `index_count` | nº de índices (múltiplo de 3) |
| `flags` | flags de origen |
| `src34`, `src40` | campos de origen PS2 conservados para trazabilidad (`src34`/`src40` de P6M2) |

Reglas: `first_index + index_count <= nt*3`; `mat < nmats`; el validador avisa si las
secciones no cubren todos los índices.

### 4.2 `MATL` (tipo 2) — payload `"MAT1"`

Cabecera 8 B: `"MAT1"`, `u32 nmats`. Cada material ocupa **84 B**:

| Offset | Tipo | Campo |
|---:|---|---|
| 0x00 | char[32] | nombre (NUL-terminado) |
| 0x20 | i32 | `tex` (índice en bloque TEX; -1 sin textura) |
| 0x24 | u32 | `flags`: bit opcional `0x200` `P6M_MATF_HAIR_P6M1` (pelo PES 6 PC: dos pasadas P6M1). `MOR2.part[3]` se interpreta de forma nativa (troceo por ranuras) sin flags; 0 = P6M normal |
| 0x28 | u8 | `atest`, `atest_func`, `atest_ref`, `atest_mask`, `blend`, `blend_a`, `blend_b`, `blend_eq`, `cull` (9 B) |
| 0x31 | u8×3 | pad 0 |
| 0x34 | f32×2 | `uv_scale` (u, v) |
| 0x3C | f32×2 | `uv_offset` (u, v) |
| 0x44 | f32×4 | `base_color` RGBA |

Por defecto: `tex=-1`, alpha test activo (`func=7`, `ref=0x80`, `mask=0xFF`), `uv_scale=1`,
`base_color=1,1,1,1`. Solo lo que consume el GE real (textura base, alpha test/blend, cull,
color); PBR/normal maps se descartan en importación.

### 4.3 `TEX` (tipo 3) — payload `"TEX1"` (un bloque por textura, `id` = índice)

Cabecera 28 B: `"TEX1"`, `u32 w`, `u32 h`, `u32 fmt`, `u32 flags`, `u32 npal`, `u32 reservado`.
- `fmt=0`: RGBA8 lineal, `w*h*4` B (R,G,B,A). **El escritor actual emite siempre fmt 0.**
- Lector: acepta también `fmt=4|8`, `npal 1..256` con paleta RGBA `npal*4` B seguida de
  índices lineales (fmt 4: nibble bajo primero) y los decodifica a RGBA8 en memoria.
  `TODO: VERIFICAR` si el escritor debe emitir indexado 4/8 nativo (hoy puede aunque el
  escritor no lo usa).

### 4.4 `MORPH` (tipo 4) — payload `"MOR2"` (soporte opcional de morphs/blendshapes)

Pensado para morph targets de caras (`P6MF`, 15 gestos) y blendshapes de modelos propios
(glTF/GLB, FBX). El escritor actual emite `"MOR2"`; el lector acepta también `"MOR1"`
(formato anterior, solo deltas de posición y peso inicial 0).

Cabecera 28 B: `"MOR2"`, `u32 nv` (debe igualar GEOM.nv), `u32 nmorph`,
`u32 part[3]` (triángulos de ojos/cuencas/boca al final, como P6MF; 0 si no aplica; en runtime y visor un valor >0 activa el troceo P6M1 por sí solo, sin flags),
`u32 reservado`. Cada canal (blendshape/morph target):

| Tipo | Campo | Descripción |
|---|---|---|
| char[32] | `name` | nombre/ID del target (p. ej. `gesture_0`..`gesture_14` desde P6MF, o nombre del glTF) |
| u32 | `count` | nº de entradas dispersas (`<= nv`) |
| u32 | `flags` | bit0 `P6M_MORPH_POS` (posición), bit1 `P6M_MORPH_NRM` (normales), bit2 `P6M_MORPH_UV` (UVs); reservados 0 |
| f32 | `weight` | peso inicial del target, `0..1` |
| entradas `count ×` | `u32 vidx` | índice del vértice base (0..nv-1) |
| | `f32 dpos[3]` | delta de posición respecto a la malla base (siempre presente) |
| | `f32 dnrm[3]` | delta de normal (solo si flag `NRM`) |
| | `f32 duv[2]` | delta de UV (solo si flag `UV`) |

Tamaño de entrada: 16 B (solo pos), 28 B (pos+nrm), 24 B (pos+uv) o 36 B (pos+nrm+uv).
`vidx < nv`, `nmorph <= 256`, `weight` finito en `0..1`, deltas finitos; sin índices
duplicados dentro de un canal (aviso). Los canales se aplican sobre la malla base:
`pos_final[v] = pos[v] + Σ weight_i * dpos_i[v]` (misma regla para normales/UVs cuando el
canal las incluye). La malla base es siempre `GEOM`; nunca se guardan mallas morph completas
duplicadas (ahorro de espacio y de copias en el GE). Morphs densos de glTF se convierten a
entradas dispersas al importar (`TODO: VERIFICAR`/Etapa 6).

### 4.5 `SKEL` (tipo 5) — payload `"SKL1"`

Cabecera 8 B: `"SKL1"`, `u32 nbones`. Cada hueso **144 B**:

| Offset | Tipo | Campo |
|---:|---|---|
| 0x00 | u32 | `parent` (`0xFFFFFFFF` = raíz) |
| 0x04 | u32 | reservado |
| 0x08 | char[32] | nombre |
| 0x28 | f32×3 | `t` traslación |
| 0x34 | f32×4 | `r` cuaternión x,y,z,w |
| 0x44 | f32×3 | `s` escala |
| 0x50 | f32×16 | `inv_bind` matriz 4×4 column-major (como glTF) |

`parent < nbones` o `0xFFFFFFFF`. El skin está en `joints`/`weights` de GEOM (4 influencias
máximo); el adaptador al GE debe repartir en lotes de hasta 8 huesos con pesos u8/128 (como
`ps2body.c`). Mapeo al rig PES 6 (19 + tabla 2): **`TODO: VERIFICAR` con binarios reales**
(cómo se corresponde cada hueso con `RIG_STRUCT 0x089AFF10`).

### 4.6 `ANIM` (tipo 6) — payload `"ANM1"`

Cabecera 8 B: `"ANM1"`, `u32 nanims`. Cada clip:

| Tipo | Campo |
|---|---|
| char[32] | nombre |
| f32 | `duration` (segundos) |
| f32 | `fps` |
| u32 | `nch` canales |

Cada canal (16 B): `u32 bone`, `u32 path` (0=traslación, 1=rotación cuaternión, 2=escala),
`u32 nkeys`, `u32 reservado`; después `nkeys × 20 B`: `f32 time` + `f32 val[4]` (xyz para T/S,
xyzw para R). `bone < nbones`, `path <= 2`, tiempos finitos y no decrecientes. La
compatibilidad de animación con el juego queda **`TODO: VERIFICAR`** (no hay lector de clips
en el runtime; el juego anima su rig vivo).

### 4.7 `META` (tipo 7) — payload `"MET1"` (144 B)

| Offset | Tipo | Campo |
|---:|---|---|
| 0 | char[4] | `"MET1"` |
| 4 | u32 | `profile` (1 SIMPLE, 2 FULL) |
| 8 | u32 | `opt_flags` (bits §3) |
| 12 | char[128] | `source` (ruta/nombre de origen, informativo, NUL-terminado) |
| 140 | u32 | reservado |

Bloque opcional; el escritor lo emite si hay `source`, perfil fijado u `opt_flags`.

## 5. Modelo canónico en memoria (`p6m_model`, `runtime/common/p6m.h`)

Todos los importadores llenan esta estructura y el único escritor emite el contenedor:

- Geometría: `flags, nv, nt, nsec`, `pos[nv*3]`, `nrm[nv*3]`, `uv[nv*2]`, `rgba[nv*4]`,
  `joints[nv*4]`, `weights[nv*4]`, `idx[nt*3]`, `sec[nsec]`.
- Materiales/texturas: `nmats/mats`, `ntex/tex` (`w,h,fmt,npal,data,len` en RGBA8 en memoria).
- Morphs/blendshapes: `part[3]`, `nmorph/morph`; cada `p6m_morph_chan` lleva `name[32]`
  (nombre/ID), `count`, `flags` (`P6M_MORPH_POS/NRM/UV`), `weight` (peso inicial 0..1),
  `vidx` y deltas `dv` (posición), `dnv` (normal, opcional) y `duv` (UV, opcional)
  respecto a la malla base.
- Esqueleto/animación: `nbones/bones`, `nanims/anims`.
- Metadatos: `hdr_flags`, `profile`, `opt_flags`, `source[128]`.
- Utilidades: `p6m_model_init/free`, `p6m_model_infer_profile`, `p6m_model_infer_flags`,
  `p6m_add_tex_rgba`, `p6m_add_mat`, `p6m_mat_default`, `p6m_model_save/load`,
  `p6m_file_save/load`, `p6m_import_file` / `p6m_import_file_as`.

Perfil inferido: `FULL` si hay huesos, pesos activos, animaciones o `nsec > 1`; si no,
`SIMPLE` (los morphs y texturas no fuerzan FULL).

## 6. Reglas de optimización y compatibilidad con el GE

1. **Tamaño mínimo**: un rígido usa `SIMPLE` y solo bloques necesarios (`GEOM` + `MATL`/`TEX`
   opcionales); sin `SKEL`/`ANIM`/`META` si no hay metadatos.
2. **Alineación**: vértices de 48 B y bloques a 16 B → lectura directa sin realinear;
   `GEOM` puede copiarse casi tal cual a `pes6_ge_mesh` (`v[8]` floats coincide con
   pos/nrm/uv del layout).
3. **Agrupación**: secciones por material/textura para minimizar cambios de estado en el GE;
   conservar `node/cat` del origen (trozos/variantes excluyentes de cuerpo o ranuras de
   estadio). En runtime (`p6mesh.c`/Vulkan, `docs/70`) los lotes estáticos se agrupan por
   textura+estado, se ordenan por estado y se guardan una vez en buffers fijos indexados.
4. **Indexado/duplicados**: deduplicar vértices idénticos (`P6M_OPT_DEDUP_VERTS`) manteniendo
   índices `< nv`; opcionalmente decimar con QEM y registrar `P6M_OPT_LOD_DECIMATED`.
5. **Límites reales del runtime**: `pes6_ge_mesh` admite 1 textura por primitiva, pesos u8
   /128 y hasta 8 huesos por lote; texturas de cara `<= 512` en el camino de caras. El
   validador marca FAIL/WARN cuando se violan rangos y avisa de degenerados o cobertura
   parcial.
6. **Unidades/ejes**: P6M no impone ejes; el perfil de destino los fija (P6M1 de cara:
   unidades int16, Y hacia abajo; estadios PS2: coordenadas de juego; cuerpos: int16/32768).
   `TODO: VERIFICAR` transformaciones exactas por destino en el adaptador Android (signo de
   normal, winding, V de UV, escala) con binarios reales.

## 7. Importadores modulares (`p6m_import.h|c`)

Registro público: `p6m_importers()`, `p6m_format_detect()`, `p6m_format_by_name()`,
`p6m_import_file_as(formato, ruta, &modelo, err, len)`, `p6m_import_file()` (auto).

| Formato | Firma/extensión | Traducción al canónico |
|---|---|---|
| `p6m` | `"P6M "` / `.p6m` | lector directo del contenedor |
| `p6m1` | `"P6M1"` / `.mesh` | malla rígida 32 B/vértice, 1 sección; `.morf` adyacente P6MF → `MORPH` (`gesture_N`) |
| `p6m2` | `"P6M2"` / `.p6m2` | vértices 48 B canónicos (pesos normalizados a 0/128), secciones node/cat/tex_id → materiales `tex_<id>`; sin P6TX queda `tex=-1` |
| `p6pak` | `"P6PK"` / `.p6pak` | elige una malla P6M2 (`--entry ID`, o la única del pack), decodifica sus P6TX referenciadas (fmt 4/8) y las embebe como bloques `TEX` RGBA8 enlazados a `MATL.tex` |
| `obj` | `.obj` | v/vt/vn, `usemtl`/`map_Kd` con PNG; agrupa secciones por material |
| `gltf`/`glb` | `"glTF"` / `.gltf/.glb` | nodos/matrices, primitivas, materiales base + PNG; `skins`/`joints`/`weights` (JOINTS_0/WEIGHTS_0) → `SKEL` + skin u8/128; morph `targets` POSITION/NORMAL + `weights` → `MORPH`; `animations` translation/rotation/scale LINEAR/STEP → `ANIM` (`docs/72`) |
| `fbx` | `.fbx` | reservado: error claro (convertir a glTF/GLB/OBJ) |

Todos terminan en `p6m_model`; `build_finish()` agrupa las primitivas en secciones por
material (`node=8, cat=0`). `p6m_import_file_as` fija `source` y perfil inferido.

## 8. Validador, hex dump y OBJ (`tools/p6m/`)

- `p6m validate ARCHIVO [--profile simple|full] [--obj SALIDA.obj]`: imprime conteos,
  perfil, flags, **bbox min/max y tamaño en X/Y/Z**, rango de índices, degenerados,
  vértices skinned e incidencias `INFO/WARN/FAIL`; devuelve 0=PASS, 2=FAIL. Comprueba:
  arrays nulos, finitud de pos/norm/UV/TRS/anim, índices en rango, degenerados, secciones
  (múltiplo de 3, dentro de índices, material válido, cobertura), pesos suma 128 y huesos
  en rango, materiales/texturas, morphs (`flags` válidos, `weight` 0..1 finito, `count <= nv`,
  `vidx < nv` y sin duplicados, arrays de delta presentes según flags y deltas finitos),
  esqueleto (padres, finitud), animaciones
  (huesos/path/tiempos/claves), flags de cabecera y reglas del perfil `SIMPLE`/`FULL`.
- `p6m hexdump ARCHIVO [--out FILE] [--max BYTES]`: offset hex de 8 dígitos, 16 bytes por
  fila separados en dos grupos de 8 + columna ASCII; por defecto guarda en
  `tmp/p6m_hexdump.txt` (no imprime el volcado en consola).
- `p6m obj ARCHIVO SALIDA.obj` / `validate --obj`: exportación de prueba `v/vt/vn` y
  `f a/a/a b/b/b c/c/c` para inspección visual.
- `p6m_lib.py` es el lector/escritor P6M en Python (bloques, alineación 16 B, CRC32,
  relectura antes de escribir); lo usan todos los conversores Python para emitir `.p6m`.
- `p6m convert ENTRADA SALIDA.p6m [--profile simple|full] [--format FMT] [--entry ID]`:
  importa → valida → si no hay FAIL escribe P6M con el escritor único. `--entry ID`
  selecciona la malla de un P6PAK legado (`p6m convert PACK.p6pak OUT.p6m --entry 0x02000208`).
- `p6m info ARCHIVO` y `p6m render ...` siguen disponibles (visor software).
- Compilación host (también en `tools/p6m/p6m_test.sh`):
  ```
  cc -std=c11 -O2 -Iruntime/common -o tmp/p6m tools/p6m/p6m.c \
     tools/p6m/p6m_validate.c runtime/common/p6m.c runtime/common/p6m_import.c \
     runtime/common/p6m_view.c runtime/common/png.c -lm -lz
  ```
- Pruebas: P6M1 real `build/ronaldinho/ronaldinho.mesh` (536 v, 386 tri, bbox
  −74..882 / −1292..228 / −604..604, 49 degenerados WARN) → P6M simple PASS + OBJ;
  P6M2 sintético → P6M simple PASS; OBJ de estadio (`assets/p6m_debug/...obj`, 12 681 v,
  4 227 tri, 31 secciones) → P6M full PASS (y FAIL si se fuerza `--profile simple`).

## 9. TODO: VERIFICAR con archivos reales

- Correspondencia exacta de `SKEL`/`SKIN` con el rig PES 6 (`RIG_STRUCT 0x089AFF10`:
  19 matrices tabla 1 + tabla 2) y reparto real en lotes de 8 huesos en `pes6_ge_mesh`.
- Ejes/escala/signo de normal/winding/V de UV al adaptar P6M a `pes6_ge_mesh` por perfil de
  destino (cara, pelo, balón, estadio, cuerpo), con binarios reales del juego.
- `ANIM`: no hay lector/integración en el juego; validar clips solo como herramienta hasta
  mapear al rig real.
- `TEX` indexado (fmt 4/8): el lector lo acepta y decodifica; el importador P6PAK ya
  decodifica P6TX fmt 4/8 a RGBA8 embebido (fmt 0). Confirmar si un productor nativo
  conviene que escriba fmt 4/8 indexado para ahorrar espacio.
- `P6M2` suelto (sin P6PAK) sigue dejando `tex=-1`; al importar un P6PAK real `MATL.tex`
  ya apunta al bloque `TEX` embebido (probado con el pack de Nou Camp, 30 texturas).
- `glTF/GLB` implementado en `docs/72` (skins/JOINTS_0/1/WEIGHTS_0/1, sparse, morph targets
  POSITION/NORMAL, animaciones LINEAR/STEP/CUBICSPLINE a 30 Hz). Queda `TODO`: `TANGENT`/
  morphs de UV, mapeo del esqueleto glTF al rig real PS2 y probar con un glTF skinned real en
  dispositivo.
- `p6m_import_file` con `.p6m` corrupto/truncado y CRCs: probar casos límite con archivos
  reales generados por el runtime Android.
- Integración Android/CMake: `p6m.c/h` y `p6m_import.h` compilan en host; falta probar APK
  con la nueva cabecera/flags y `META` en dispositivo (`TODO: VERIFICAR`).
