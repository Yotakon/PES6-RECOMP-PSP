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

## Separación guante de portero / guante de frío (27/12/2026)

- **Reglas por defecto del juego** (comprobadas en `088D992C` y `08935D18`): el rol está en
  `o[0x0C..0x0F]`: **0 = portero, distinto de 0 = jugador de campo**. El juego deja
  `o[0x1FE]` (510) a **1 siempre en el portero**; en el jugador de campo lo pone a 1 solo si
  hace frío (`088FE4E4`, temperatura) **y** el jugador tiene activado su ajuste de guantes
  (bit 7 del aspecto); si no, queda 0. La visibilidad de la PSP (`08935D18`) usa ese flag:
  con guantes enseña el guante estático del cuerpo (`0x7b` cat 1 guante y cat 53 puño) y no la
  mano (`0x65` cats 2/42).
- **Jugador de campo:** si `o[0x1FE]!=0` (frío + ajuste activado) lleva el **guante de frío
  estático** `0x7b` cats 1/53, sin deformables; si `o[0x1FE]==0` (aunque haga frío, si no
  tiene el ajuste) no lleva guantes y usa la **mano deformable** de la entrada 5451 (bloques
  0/1, docs/78).
- **Portero (rol 0):** usa **siempre** el **guante de portero deformable** de la entrada 5451
  (bloques 2/3, docs/78), con textura de guantes del kit; no carga mano rígida, ni guante de
  frío estático, ni mano deformable (bloques 0/1).
- `runtime/common/p6mbody.c` no añade ninguna mano rígida (`0x65` cats 2/42) al P6M; guarda
  por estado `gk` (rol 0) y `gloves` (`o[0x1FE]`), pone `GLOVE_CATS` (1/53) en el nodo `0x7b`
  solo al jugador de campo con `gloves` y oculta el nodo `0x7b` al portero y al jugador sin
  guantes. El gancho `player_state_near` enciende las banderas `regs+28`/`regs+56` de la mano
  cercana para el portero y para el jugador sin guantes de frío; las deja apagadas en el
  jugador de campo con guantes de frío.
- `tools/p6m/preview_inner.py --gloves` dibuja ese guante de frío estático (cats 1/53) y ya
  recorta el inner a `|x|<=298` / piel de muñeca a `|x|>=298` igual que `pes6_inner_prepare`
  (antes la unión de dos recortes dejaba el inner hasta 316).
- Compilado: `p6mbody_test` 149/149 PASS y build de escritorio OK. Falta probar en partido con
  cuerpo PS2 un portero (deformable) y un jugador con frío (estático).
