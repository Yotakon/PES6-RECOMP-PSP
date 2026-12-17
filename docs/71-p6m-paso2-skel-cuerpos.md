# 71 — P6M Paso 2: VIF de cuerpo -> P6M con SKEL/pesos y limpieza de lector P6PAK (17/12/2026)

Continuación del Paso 2 de P6M: el conversor de cuerpos PS2 (`vif_to_p6m.py`) ya no
hornea únicamente la pose de reposo; emite esqueleto y skin canónicos, y el runtime deja
de compilar el lector P6PAK muerto (el importador de migración sigue en `p6m_import.c`).

## `tools/ps2/vif_to_p6m.py`

- **SKEL desde el bloque PS2 (`build_ps2_skeleton`):** lee la tabla 1 (`+0x08` offset,
  `+0x0C` 19 huesos, `+0x10` padres `int16`) y la tabla 2 (`+0x14` cuenta, `+0x18` pares
  `(frame,padre)`, `+0x1C` locales 4x4 con traslación `/2048`); compone 19 + N huesos con
  padres, nombres `t1_NN`/`t2_NN`, TRS local (posición, cuaternión, escala) e `inv_bind`.
  - Matrices en convenio column-major P6M (`_cm_mul`, `_mat4_inv`, `_decomp_trs`,
    `_trs_mat`); se verifica que la cinemática directa de los TRS reproduce las matrices
    de reposo del VIF (`error TRS FK` en el log, ~3,6e-7 en `body0996`).
  - `inv_bind = inversa(matriz de reposo)` porque `GEOM` queda en el mundo de reposo:
    en reposo `skin = glob * inv_bind = identidad`, sin cambiar la pose/bbox actuales.
- **Pesos por vértice (`norm_skin_weights`):** conserva hasta 4 influencias del VIF
  (índices de hueso tabla 1/2), las normaliza a u8 sumando 128 y las emite en
  `joints`/`weights` de `GEOM`; `part`/morphs/`ANIM` no se inventan (el VIF no trae clips).
- **Perfil y salida:** si hay huesos el P6M sale `FULL` con `SKEL`; `--no-rig` mantiene el
  comportamiento anterior (`SIMPLE`, pose de reposo horneada sin huesos/pesos).
  - El log incluye `SKEL: N huesos (t1 19 + t2 M), hasta K influencias/vertice,
    inv_bind=inversa del reposo, error TRS FK=...`.
- **Pruebas reales:**
  - `analyze build/lod_test/body0996.vif --p6m ...`: **2 229 v / 2 017 tri**, 46 huesos
    (19 + 27), 4 influencias/vertice, `p6m validate --profile full` **PASS** (solo INFO de
    1 sección y 46 huesos/lotes de 8); `--no-rig`: `simple`, 0 huesos, PASS.
  - `body0996_orig.vif --cats 0,1,2,3,5,12,17,19,21,31,34,35,40,49,53`: **1 585 v /
    1 689 tri**, 46 huesos, `validate --profile full` **PASS**.
  - `p6m render` del P6M con SKEL en reposo contra el `--no-rig`: **diferencia de píxeles 0**
    (idéntico); `--mode skeleton` renderiza el esqueleto.

## Limpieza runtime

- Se elimina `runtime/common/p6pak.c|h` (sin llamadas en el runtime desde el Paso 2) y se
  quita de `runtime/android/CMakeLists.txt` y `runtime/desktop/CMakeLists.txt`. El
  importador `P6PAK/P6M2/P6TX` de migración sigue en `runtime/common/p6m_import.c` y CLI.
- `mesh.c`/`ball3d.c` mantienen la lectura P6M1 heredada de mods antiguos (migración).

## Pendiente del Paso 2

- Mapeo del `SKEL` `t1_NN`/`t2_NN` al rig vivo `RIG_STRUCT 0x089AFF10` y al skinning GPU de
  cuerpos P6M en el runtime (escala/ejes `TODO: VERIFICAR` con el juego) + lector `ANIM` si
  se quieren clips P6M en partido.
- ~~glTF/GLB: importar `skins`/`invBind`, morph targets y animaciones a `SKEL`/`MORPH`/`ANIM`~~ — hecho en `docs/72` (limitaciones alli).
- Prueba A/B real en emulador/teléfono del estadio P6M con `[p6m]` y regenerar pack/estadio
  PSP con el fix de alfa `V4-8`.

## Importación completa: secciones PS2 y lector único en `mesh.c` (17/12)

- `vif_to_p6m.py` conserva ahora la estructura de trozos PS2: cada triángulo recuerda
  `(node_id, cat)` de su trozo y el P6M se escribe con una sección por nodo/categoría
  (índices agrupados, `node`/`cat` de PS2), en vez de aplanar todo en una sección `node=8`.
  `body0996.vif` -> **72 secciones**; `body0996_orig.vif --cats ...` -> **22 secciones**;
  ambos `validate --profile full` PASS y render idéntico píxel a píxel al P6M aplanado.
  `--no-rig` con >1 sección usa perfil `FULL` (regla del validador).
- `runtime/common/mesh.c` ya no tiene lector P6M1 propio (`read_all`/`load_morph`
  eliminados): `pes6_mesh_load` llama a `p6m_import_file` (P6M nativo o P6M1 `.mesh` +
  `.morf` P6MF como migración) y rellena `pes6_mesh` desde `p6m_model`. Prueba host:
  `.mesh`+`.morf` migrado a `.p6m` y viceversa cargan igual (nv/nt, vértices, índices,
  15 gestos, `part`); `mesh.c` compila con `-Wall -Wextra`.

- **Ultimo lector P6M1 directo de `ball3d.c` retirado (17/12):** `parse_p6m1`/`is_p6m1`
  eliminados; la vista previa y `pes6_ball3d_pc_mesh`/`is_pc` de bolas usan
  `p6m_import_mem(data,len,NULL,...)` (nuevo API de memoria en `p6m_import.h|c`, detecta P6M
  nativo o P6M1 por firma) y construyen la malla desde `p6m_model`. `ball3d.c` compila con
  `-Wall -Wextra`. Todos los lectores de modelos del runtime pasan por `p6m_import`.
