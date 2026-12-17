# 77 — Runtime `ps2body.c`: tabla 2 con `/2048` y manos deformables sin rígidas (17/12/2026)

Dos correcciones en `runtime/common/ps2body.c` tras la previa P6M y la prueba en partido:

## 1. Tabla 2 en runtime: el `/2048` SÍ es necesario

- En el **conversor/preview** (`tools/ps2/vif_to_p6m.py`, `lod_decimate.py`) los vértices usan
  `pos/16` y T1 es la matriz raw (escala lineal 1): `local_j × T1_raw[padre]` ya coincide con
  `T1_raw[frame]` (error máx 4,7e-4), sin dividir. Eso se comprobó en `body0996`/`body1187`.
- En el **runtime del juego**, `add_vert()` divide los vértices raw entre `/32768` y el rig vivo
  (`0x089AFF10`) tiene la parte lineal de T1 escalada ~2048× respecto a su traslación (lineal
  ~263; hueso 6→11 = 14,6 frente a 113,4 raw, ×0,129 = 263×16/32768). Por eso `local_j` debe
  llevar la traslación local `/2048` para que `local_j × T1_vivo[padre] = T1_vivo[frame]`.
  Sin esa división la traslación se multiplica por ~263 (~40 000 u) y la tabla 2 queda rota en
  partido. Restaurado el `/2048` en `bone_matrix()` (el commit `91d07fc` lo había quitado por
  error al extrapolar la conclusión del preview; `docs/76` queda corregido).
- `docs/48-vif-carga.md`: nota antigua precisada para distinguir preview (sin `/2048`) y
  runtime (con `/2048`).

## 2. Manos: todo del modelo PS2 (LOD 0), sin deformables de la PSP

- Decisión final: se usa **todo del modelo PS2** (incluidas sus manos y guante); no se usan las manos
  deformables de la PSP (entrada 5451). Antes se encendían las deformables (`state_near_hook`/
  `hand_select_hook`) mientras el modelo PS2 seguía dibujando/heredando piezas de mano rígidas,
  y se veían las deformables encima de las rígidas.
- Arreglo en `ps2body.c`:
  - Eliminados `hands_on()`, `state_near_hook()` y `hand_select_hook()`, y sus ganchos en
    `pes6_ps2body_init()`: las banderas de las manos deformables de la PSP se quedan a 0 (las
    pone a 0 la función original), así que la PSP no dibuja la entrada 5451.
  - `parts_hook()` añade a `bits` las categorías de **manos propias** del modelo PS2:
    `BARE_HAND_CATS = (1<<2)|(1<<42)` (mano derecha/izquierda, nodo 0x65) en los 149 cuerpos
    `body0996..1144`; al vuelo, si el modelo PS2 tiene el nodo `0x7b` (guante), se añaden
    `GLOVE_CATS = (1<<1)|(1<<53)` (guante + puño).
  - En `hook()` se ocultan las **mallas fijas de mano de la PSP**: las primitivas del juego con
    `node == 0x65 && cat in 41..50` devuelven `*mesh = NULL` (no se dibujan); las piezas de mano
    y guante del modelo PS2 salen de la geometría VIF LOD 0 como el resto del cuerpo.
  - Se elimina el antiguo bloque `KEEP_GAME`/`bits &= ~KEEP_GAME`: ya no se excluye ninguna
    pieza de mano del modelo. `PES6_GAME_BOOTS=1` sigue disponible para botas del juego.
- Compilación sintáctica OK (`cc -fsyntax-only` con `third_party/psprecomp/include`).
- Pendiente: confirmar en partido/emulador con `PES6_PS2BODY=1` que se ven solo las manos y
  guantes del modelo PS2 (sin deformables PSP ni mallas fijas superpuestas).

## Pruebas

- `python3 -m py_compile tools/ps2/vif_to_p6m.py tools/ps2/lod_decimate.py` OK.
- `cc -fsyntax-only -std=c11 -Ithird_party/psprecomp/include -Ithird_party/psprecomp -Iruntime/common
  runtime/common/ps2body.c` OK (solo warning previo de comentario en `vifmods.h`).
- Los 149 cuerpos `body0996..1144` del AFS PS2 tienen las mismas categorías de mano en el modelo:
  nodo `0x65` cats 2 y 42, y nodo `0x7b` cats 1 y 53 (146 con el set completo).
- Preview LOD 0 existente (`tmp/modelo_previa_0996.png`) no cambia: su conversor sigue usando
  T1 raw sin `/2048`.
