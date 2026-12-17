# 72 — P6M Paso 2: glTF/GLB con esqueleto, skin, morph targets y animación (17/12/2026)

Cierra el pendiente Etapa 6 del importador glTF/GLB de `runtime/common/p6m_import.c`: antes
ignoraba `JOINTS_0`/`WEIGHTS_0`, `skins`, `targets` y `animations`; ahora los traduce al
modelo canónico P6M (`GEOM` con pesos, `SKEL`, `MORPH` y `ANIM`).

## Implementado

- **`build` con skin:** `build_grow/build_tri/build_free` mantienen arrays `joints`/`weights`
  por vértice (4 bytes cada uno) y `build_finish` los transfiere a `p6m_model`; también
  conserva `bones`/`anims`/`morph`/`part` al agrupar secciones por material.
- **Esqueleto (`gltf_build_skins`):** lee `skins[].joints` e `inverseBindMatrices` (MAT4,
  column-major; identidad si falta), calcula matrices de reposo de nodos, ordena los huesos
  topológicamente (padre antes que hijo, buscando el ancestro articulación más cercano),
  descompone el TRS local (`mat4_decomp_col`) y crea `p6m_bone` con nombre del nodo, padre e
  `inv_bind`. `node2bone[]` queda para animaciones.
- **Skinning por primitiva:** para nodos con `skin`, la traslación/mundo del nodo se ignora
  según glTF; `JOINTS_0`/`WEIGHTS_0` y `JOINTS_1`/`WEIGHTS_1` (VEC4) se remapean al índice
  global de hueso, se fusionan huesos repetidos, se eligen las 4 mayores influencias y se
  normalizan a u8 sumando 128 (`gltf_skin_vert`).
- **Accessors sparse:** `g_accessor` admite `accessor.sparse` (base opcional + índices
  u8/u16/u32 + valores con el componente del accessor), además de densos con byteStride.
- **Morph targets:** `primitives[].targets[]` (`POSITION` y `NORMAL` opcionales) se convierten
  de densos a entradas dispersas `MORPH` P6M (solo vértices con delta no nulo), con peso
  inicial de `node.weights` o `mesh.weights` acotado 0..1; nombre `target_N`. Soporta el
  primer juego de targets (sin `TANGENT`, sin morphs de texturas).
- **Animaciones (`gltf_build_anims`):** `animations[]` con canales `translation`/`rotation`/
  `scale` sobre huesos del skin; sampler `LINEAR`, `STEP` o `CUBICSPLINE` (claves con
  tangentes in/out -> se muestrean densamente a 30 Hz con Hermite conservando la duración y
  normalizando cuaterniones), convertidas a `p6m_anim` (fps 30, duración máxima). Canales
  sobre nodos que no son hueso se omiten.
- **Prueba (`tools/p6m/p6m_test.sh`):** GLB binario sintético con 2 huesos (hijo con padre
  root), `JOINTS_0`/`WEIGHTS_0`, un morph `weight=0.25`, animación de traslación del root y
  nodo de malla trasladado a x=10 (debe ignorarse por ser skinned). El test convierte con
  `--profile full`, valida PASS (`huesos: 2`, `animaciones: 1`, `morphs: 1`), comprueba con
  `p6m_lib` padres/pesos suma 128/peso del morph y que el bbox x queda en 0..1 (sin la
  traslación del nodo), y renderiza con `--anim 0 --time 0.5`.
- Regresión estática: `assets/p6m_debug/p6m2_stadium02_main_notex.glb` -> 12 681 v /
  4 227 tri, perfil simple, `validate` PASS.

## Limitaciones / TODO

- `TANGENT` de morphs (y morphs de UV, no estandar en glTF) no se importan todavía;
  `JOINTS_1+` se combinan pero solo se conservan top-4 tras normalizar.
- La correspondencia de `SKEL` glTF genérico con el rig PS2 (`0x089AFF10`) sigue siendo
  independiente (mapeo por nombre/orden a definir en el runtime de cuerpos).
- Falta probar el APK en dispositivo con un modelo glTF skinned real (los assets de prueba
  del repo son estáticos; el test sintético cubre el formato).
