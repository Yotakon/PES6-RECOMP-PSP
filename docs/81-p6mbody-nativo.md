# 81 — Cuerpos P6M nativos en el partido (19/12/2026)

Sustitución del pipeline de cuerpos PS2/VIF por cuerpos **P6M nativos** en `assets/bodies`.
El runtime ya no lee `.vif`, `.bin` de PC, P6M1 ni P6M2 para cuerpos; la única fuente en
ejecución es el contenedor P6M v1.

## Runtime

- **`runtime/common/p6mbody.c|h`** es ahora el único módulo de cuerpos (sustituye a
  `ps2body.c|h`, `vifmods.c|h` y `vif.c|h`, eliminados del runtime y de CMake).
  - `pes6_p6mbody_init(root)` escanea `<root>/assets/bodies/bodyNNNN.p6m`
    (`NNNN = 0996..1144`), indexa por id de modelo y carga cada cuerpo **bajo demanda**
    con `p6m_file_load()` (solo P6M nativo, sin importadores de migración).
  - Si hay assets instala los ganchos `body_chunk_draw`, `player_parts` y
    `pes6_ge_set_body`; si no hay, el juego sigue dibujando sus cuerpos PSP. No existe
    variable de entorno para activar/desactivar el pipeline.
  - La elección del cuerpo viene del **modelo del kit** (`KITINFO +0x3C`, o `model` de
    `config.txt`), que `kits.c` expone con `pes6_kits_bound_model(texaddr)` para la textura
    del kit que el GE acaba de enlazar: `body{996+model}.p6m`. Asi todos los equipos,
    tambien los sin licencia (p. ej. London FC, model 0), usan el cuerpo PS2 y su **mapa UV
    de PS2** (nunca el UV/atlas PSP). Si no hay modelo de kit o falta el asset, queda el
    respaldo de la identificacion por hash de vértices del bloque PSP (`body_ids.h`,
    generado por `tools/body/ids.py`).
  - Reutiliza la visibilidad de piezas (`ps2vis.c`), la camisa viva (`state_vis`),
    manos/guante propios, ocultado de manos fijas PSP, botas (`PES6_GAME_BOOTS`),
    textura/UV del juego y sombras. La clave de reutilizacion por cuadro incluye el modelo.
  - Los modelos del option file real (204 equipos activos) estan en `0..148` (110 distintos);
    Arsenal `pa` = 71, London FC = 0. El detalle de kits PS2 y del PAK esta en `docs/82`.
  - Cada variante `(modelo, node, cat_bits)` construye una vez su geometría P6M y lotes
    de ≤8 huesos; `uid` estable permite reutilizar los buffers fijos GPU (Vulkan) sin
    volver a subir vértices por cuadro. Solo se actualizan las matrices de hueso.
    `mesh.batch` apunta a `gb[]` dentro de cada `body_var`: al crecer `b->vars` con
    `realloc` se recompone en todas las variantes (corregido tras el crash de CI con
    >4 variantes; `p6mbody_test` ahora crea >4 variantes y ASAN PASS).

## Pose desde el rig vivo (sin ANIM embebido)

- La tabla 1 (`t1_00..t1_18`) sale directamente de `*(0x089AFF10)` (19 matrices 4x4),
  capturada tras cada `model_render` como antes.
- Los huesos `t2_NN` del `SKEL` P6M guardan el local de tabla 2; se compone
  `M_vivo(t2) = M_vivo(padre) * local(t2)` y se divide la traslación local entre 2048
  (igual que la ruta VIF anterior).
- La geometría P6M está en el espacio de reposo `(raw/16)·T1_rest`; la matriz de skin
  exacta es:
  `S = (M_vivo * S_in) * invBind`, con `S_in = diag(1/2048, 1/2048, 1/2048, 1)`.
  En reposo da `[[cI,0],[0,1]]` (escala global del juego: `263/2048`), y para cualquier
  pose coincide con la transformación de la ruta VIF: `M_vivo * S_in * inv(W_rest)`.
- Las normales P6M se niegan al pasarlas al GE (el VIF PS2 va con el signo opuesto al GE
  del port, como hacía la ruta anterior). UV crudas `/4096` con `game_uv=1`.

## Herramientas

- **`tools/ps2/bodies_p6m.py AFS SALIDA_DIR`**: lee `0_text.afs` PS2 (entradas 996..1144),
  descomprime cada entrada, toma el bloque 0 (LOD 0) y escribe
  `bodyNNNN.p6m` con `vif_to_p6m.py` (P6M v1 FULL, `SKEL` de 19 + tabla 2, pesos,
  secciones `node/cat` incluidas ambas camisas/manos/guante/botas, sin TEX ni ANIM).
  Valida layout P6M, CRC32, relectura y que el SKEL tenga los 19 huesos t1.
  `--help` documenta `--first/--last/--entry/--verbose/--keep-going`.
- **`tools/p6mbody_test.c`**: prueba host del runtime P6M (carga nativa, SKEL,
  rig vivo sintético de reposo y pose rígida global, batches de ≤8 huesos). Uso:
  ```sh
  cc -std=c11 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections \
     -Iruntime/common -Ithird_party/psprecomp/include \
     -o tmp/p6mbody_test tools/p6mbody_test.c runtime/common/p6mbody.c \
     runtime/common/p6m.c runtime/common/ps2vis.c -lm -lz
  tmp/p6mbody_test tmp/bodies_p6m
  ```
- **CI Emulador**: genera los 149 cuerpos P6M desde el `0_text.afs` PS2 en la misma
  etapa que el estadio y `tools/ci/emu_run.sh` los sube a
  `<raiz>/assets/bodies/`; ya no se usa `PES6_PS2BODY` ni `mods/models/*.vif`.

## Pruebas

- `bodies_p6m.py` sobre el `0_text.afs` PS2 real: **149/149** `body0996..1144.p6m`
  generados y validados con `p6m validate --profile full` (149 PASS; 3 con WARN de
  triángulos degenerados del propio VIF: `1047`, `1101`, `1117`, 2/2/3 tri).
  `body0996.p6m`: 3 820 v / 3 833 tri / 72 secciones / 46 huesos / 238 704 B.
- Modelos especiales `1116/1117/1118` (24/29/38 huesos, sin brazos): sus huesos t1 17/18
  tienen matriz cero en el VIF y ningún vértice pesa en ellos; el conversor usa identidad
  para el hueso inactivo y rechaza cualquier peso a un hueso degenerado. PASS.
- `p6mbody_test` sobre los 149 P6M reales: **149/149 PASS**, error máximo de reposo y
  pose `0.000008` unidades (solo coma flotante); cubre huesos t1/t2, pesos, lotes,
  rig vivo de reposo y transformación rígida global.
- Pendiente: corrida real del workflow Emulador con los 149 cuerpos y prueba visual en
  dispositivo; la verificación del partido en el emulador la hace CI.

## Eliminado / legado

- Runtime: `ps2body.c|h`, `vifmods.c|h`, `vif.c|h`, `ps2body_ids.h` (renombrado a
  `body_ids.h`), bloque `PES6_PS2BODY` de `kits.c`, dependencias en CMake y
  `PES6_PS2BODY` en `ge_vk.c`/`emu_run.sh`.
- Los conversores offline `tools/ps2/vif_to_p6m.py`, `tools/ps2/pes6_ps2model.py` y
  `tools/body/ids.py` siguen existiendo solo para generar P6M/ids desde el AFS PS2.

## LOD lejano PSP de 13 huesos (27/12/2026)

- En partido la PSP dibuja a los jugadores lejanos con un modelo de **13 huesos**
  (`model+0x0C == 13`; p. ej. `09afbd90` frente a `09add480` de 19). La tabla 1 solo se
  escribe para las ranuras 0..12: 0..11 son los mismos huesos que el modelo de 19 y la
  ranura **12 es la cabeza** (`t1_16`). Las ranuras 13..18 de la tabla conservan lo que
  dejo el ultimo jugador de 19 huesos: si se usan tal cual, pies/brazos salen estirados
  entre dos jugadores (rayas gigantes en P6VK). Los huesos ausentes siguen rigidos a su
  ancestro presente en el esqueleto de 19: `t1_12,t1_13` (pies) → `4,5`;
  `t1_14,t1_15,t1_17,t1_18` (antebrazos/manos) → `9,10`.
- `faces.c` lee `model+0x0C` antes de `model_render` y lo pasa a `pes6_p6mbody_capture_node`;
  `p6mbody.c` guarda el flag por rig (`g_rig_low`) e incluye el LOD en hash/pose; en
  `pes6_p6mbody_mesh_rig_lod` / `pose_from_rig` las ranuras 13..18 de la tabla se mapean a
  la ranura de 13 huesos y la pose final de los huesos ausentes copia la de su ancestro
  (con el `inv_bind` del ancestro). El puente P6VK hace lo mismo en
  `render_mesh_set_live_rig_lod` y `cloth_pose`. `p6mbody_test` 149/149 PASS con
  `lod13` (error max 8e-6). Detalle y capturas en `docs/92`.

## Cuerpos PS2 de nuevo en uso + inner (27/12/2026)

- Se regeneraron los 149 cuerpos desde PS2 (`tools/ps2/bodies_p6m.py`), se les aplico
  `tools/p6m/add_inner.py` (146/149 con 54/55) y se copiaron a `assets/bodies` en el
  dispositivo, sustituyendo los de PC. `p6m validate --profile full`: 149/149 PASS.
- `p6mbody.c` LOD 13: los `t2_*` bajo un `t1` heredado se heredan igual que el (cuerpos PS2
  de 46 huesos); `p6mbody_test` 149/149 PASS (error max 0.000015) y comprueba que las mangas
  del nodo 0x68 (cats 3/31) siguen intactas con el inner (146 `inner+mangas OK`). Detalle en
  docs/92.
