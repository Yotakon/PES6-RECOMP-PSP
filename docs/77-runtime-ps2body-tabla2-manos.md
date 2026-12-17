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

## 2. Manos deformables sobre las rígidas

- Síntoma: con `PES6_PS2BODY=1`, por defecto `hands_on()` enciende las manos deformables del
  juego (entrada 5451, ganchos `player_state_near`/`hand_select`) y además el hook dibujaba las
  piezas rígidas del cuerpo (categorías `KEEP_GAME`: 1 guante, 2 mano, 53 resto del guante) o
  dejaba pasar la primitiva rígida del juego de esas categorías: se veían las deformables encima
  de las rígidas.
- Arreglo en `ps2body.c`:
  - `hands_on()` movido arriba (true por defecto; `PES6_GAME_HANDS=1` lo apaga).
  - En `hook()`: si la pieza de cuerpo es de categoría 1/2/53, con manos deformables encendidas
    se oculta la primitiva rígida (`*mesh = NULL; return 1;`) y además se limpian SIEMPRE esos
    bits de `bits` (`bits &= ~KEEP_GAME`). Con `PES6_GAME_HANDS=1` se devuelve 0 para que las
    dibuje el juego y se mantiene `hand_select` original (manos fijas del juego).
  - `hand_select_hook` sigue ocultando las mallas fijas 41-50 cuando las deformables están
    activas; `state_near_hook` sigue encendiendo las banderas +28/+56 para jugador de campo o
    portero con guantes (`entidad[12] | entidad[510]`).
- Compilación Android/desktop: el hook y el estado de `hands_on()` quedan sin duplicados
  (`cc -fsyntax-only` con `third_party/psprecomp/include`).
- Pendiente: confirmar en partido/emulador con `PES6_PS2BODY=1` que solo se ve la mano
  deformable (dedos/morph) y el guante deformable del portero, sin piezas rígidas superpuestas.

## Pruebas

- `python3 -m py_compile tools/ps2/vif_to_p6m.py tools/ps2/lod_decimate.py` OK.
- `cc -fsyntax-only -std=c11 -Ithird_party/psprecomp/include -Ithird_party/psprecomp -Iruntime/common
  runtime/common/ps2body.c` OK (solo warning previo de comentario en `vifmods.h`).
- Preview LOD 0 existente (`tmp/modelo_previa_0996.png`) no cambia: su conversor sigue usando
  T1 raw sin `/2048`.
