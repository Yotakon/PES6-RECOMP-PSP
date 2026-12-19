# 73 — P6M Paso 2: adaptador runtime de cuerpos P6M con su SKEL PS2 (`p6mbody.c|h`)

> **Actualizado (19/12/2026):** `p6mbody.c|h` es ya el único runtime de cuerpos y usa el rig
> vivo del juego, no `ANIM` embebido; ver `docs/81-p6mbody-nativo.md`. Este documento queda
> como historial del adaptador inicial.

Base en runtime para consumir cuerpos `.p6m` con su propio esqueleto, sin usar el rig
vivo de PSP. Queda listo para el enganche al partido cuando se carguen las animaciones
PS2; de momento se prueba en host y expone pose de reposo/`ANIM` del propio P6M.

## Implementado

- **`runtime/common/p6mbody.h|c`**
  - `pes6_p6mbody_load(path,&b,err,len)`: carga con `p6m_import_file` (P6M; migra P6M1
    por el importador único) y conserva `p6m_model` (GEOM+SKEL+pesos+ANIM).
  - `pes6_p6mbody_mesh(b, node, cat_bits, anim, time)`: construye y cachea por
    `(node,cat_bits)` una `pes6_ge_mesh` con secciones `node/cat` del P6M, vértices
    8-float, `wt` de 8 pesos u8/128 y lotes (`pes6_ge_batch`) de **≤8 huesos** usando
    empaquetado greedy (máx. 256 lotes); rellena `batch[].bone` (matrices 4x3 en el
    orden del GE) con la pose evaluada.
  - **Pose con SKEL P6M:** `pose_eval()` aplica TRS por hueso + canales `ANIM`
    (interpolación lineal, cuaterniones normalizados), resuelve la jerarquía de padres
    aunque no estén ordenados y calcula `glob * inv_bind`; en reposo con `inv_bind =
    inversa(rest)` la matriz de skin es identidad. No toca `RIG_STRUCT` ni huesos de PSP.
  - Si un vértice no tiene pesos válidos cae a hueso 0 peso 128; si un triángulo trae
    más de 8 huesos se conserva el lote de 8 y se reparte el peso restante.
  - API auxiliar: `pes6_p6mbody_bones/anims`, nombres y duración del clip.
- **Build:** añadido a `runtime/android/CMakeLists.txt` y `runtime/desktop/CMakeLists.txt`.

## Pruebas host

- `body0996_orig_full.p6m` (VIF PS2 completo convertido): 46 huesos, 0 anims, malla
  `node=-1, cats=~0`: **4 243 v / 3 833 tri / 15 lotes**, todos los pesos suman 128,
  `rest_err` de las matrices de hueso en reposo `4,66e-10`, cobertura 3 833/3 833.
- `skin.p6m` (GLB sintético del test P6M, 2 huesos + `CUBICSPLINE` a 30 Hz): en `anim=0`
  la traslación del root pasa de `(0,0,0)` a `(0,0,2)` a `t=1`; malla 1 tri.
- Corregido en `p6m_import.c` el paso de `CUBICSPLINE` a claves lineales: el buffer
  resampleado tiene stride 4 (padding w) y se copiaba con stride 3; el test de
  `tools/p6m/p6m_test.sh` ahora comprueba que la clave final vale `(0,0,2)`.

## Pendiente

- Enganchar `p6mbody` a `ps2body.c`/`vifmods.c` cuando existan las animaciones PS2
  (o la pose de partido); hoy `ps2body` sigue usando VIF PS2 + rig vivo de PSP para
  animar, y el visor 3D ya consume P6M con `p6m_view` + SKEL/ANIM.
- Probar en dispositivo un cuerpo P6M skinned y las convenciones de UV/textura del kit.
