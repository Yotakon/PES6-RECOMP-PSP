# 50 — Desarrollo de jugadores (Master League): motor PS2 y módulo del port

La PSP no tiene desarrollo de jugadores: `fantasista.ovl` y `league_prog.ovl` no existen en su
disco y `masterleague.ovl` solo conserva el menú de entrenamiento (suma EXP, `[registro+0x10]`,
tope 650). El motor completo está en el PS2, repartido entre `fantasista.ovl` (curvas y
aplicación) y `masterleague.ovl` (EXP de entrenamiento y nivel). Este documento recoge lo
localizado y el módulo `runtime/common/ml_dev.c` que lo reproduce.

## PS2: dónde está

| Dirección | Overlay | Qué hace |
|---|---|---|
| `0xB46FA0` | `fantasista.ovl` (`0x2F`, base `0xB20800`) | aplica el crecimiento a los **26 stats**: `stat + crecimiento/100`, tope **99**, mínimo 1 |
| `0xB471E0` | `fantasista.ovl` | suma las diferencias de la curva entre dos edades (la integral de la tabla) |
| `0xB496A0` | `fantasista.ovl` | crecimiento según edad, posición y EXP |
| `0xB49A70` | `fantasista.ovl` | desarrollo de temporada (recorre la plantilla y llama a los anteriores) |
| `0xB4C220` | `fantasista.ovl` | crecimiento de un stat: curva `[registro+0x22]` + edad |
| `0xB4CDC0` / `0xB4CAB0` | `fantasista.ovl` | lee / escribe un stat (`[registro+0x11] & 0x7F`) |
| `0xB23B90` | `masterleague.ovl` | nivel 0–5 desde la EXP (100/200/300/400/500) |
| `0xB21FB0` | `masterleague.ovl` | entrenamiento: suma 50/30/20/25/15/10 a la EXP, tope 650 |

El registro de jugador que usan estas funciones (26 stats de un byte, `+0x11`, `+0x22` curva,
`+0x3D` bits de estado) sale de `0x9D8AB0` (`fantasista_common.ovl`).

Cadena de llamadas del crecimiento: **19 `jal` a `0xB4C220`** dentro de `fantasista.ovl`
(`0xB47BA4`, `0xB4933C`, `0xB493FC`, `0xB49494`, `0xB49548`, `0xB4974C`, `0xB49880`, `0xB49D48`,
`0xB49D68`, `0xB4A710`…). Ni `masterleague.ovl` ni `result.ovl` PS2 llaman al motor: el
desarrollo de temporada lo dispara el flujo de fantasista, no el resultado del partido.

## La tabla de curvas

En `fantasista.ovl`, virtual `0xBC5D40` (offset de fichero `0x0A5540`): **6 curvas × 30 `int16`**
(una por edad, 15–44), en centésimas de punto de stat por año. Negativo = declive tras el pico.
Es estática: no hay inicializador en runtime, se puede copiar tal cual.

```
curva 0: 125×12, -250, -250, 0, 0, -142×14          (crece hasta ~26, meseta, declive suave)
curva 1: 142×7, 62×8, -166×15                       (explosivo y temprano)
curva 2: 166×6, 100×5, -131×19
curva 3: 166×6, 71×7, -147×17
curva 4: 500, 142×7, 0×11, -227×11                  (pico a los 15 y caída larga)
curva 5: 55×9, 333×3, -138×18                       (tardío, pico a los 24)
```

`tools/ps2_ml_curves.py <overlay>` la vuelca y con `--check runtime/common/ml_dev.c` comprueba que
la copia del port sigue siendo idéntica al overlay (sale con error si no).

## El módulo del port: `runtime/common/ml_dev.c`

No carga el `.ovl`: reproduce la tabla y las fórmulas.

- `pes6_ml_dev_add(id, age, curve)` / `find` / `get` / `count`: la tabla por jugador, con `exp`.
- `pes6_ml_dev_level(exp)` = `exp/100` acotado a 0–5 (el `0xB23B90`).
- `pes6_ml_dev_curve_sum(curve, age)`: la integral de la curva hasta esa edad (el `0xB471E0`), en centésimas.
- `pes6_ml_dev_growth(r)` = curva(edad) + nivel·100.
- `pes6_ml_dev_apply(r, stats[26])`: `stat + growth/100`, acotado a 1–99 (el `0xB46FA0`).
- `load`/`save`: sidecar `<io root>/ml_dev.bin`, `"MLD1"`, `u32 n`, y por jugador
  `{u32 id, u8 age, u8 curve, u16 exp}` (8 bytes). Sin fichero = tabla vacía, no es error.

Verificado: la tabla del `.c` es idéntica a la del overlay (`--check`), y con edad 18 / curva 1 /
EXP 250 sale crecimiento 768 centésimas → +7 a cada stat (90 → 97), EXP 5000 se acota a 650
(nivel 5).

## El disparo: `runtime/common/ml_dev_game.c`

La PSP no trae el flujo de fantasista, así que el disparo es del port: una tarea por vblank
(`pes6_ml_dev_init`, registrada en los dos `main`) que mira la pila de escenas.

- **Durante el partido** (escena 8) apunta los `db_id` de los 22 que están en el campo, leídos de
  las fichas (`pes6_chara_sheet`). Se unen los que van entrando, hasta 64.
- **Al volver a la ML** (escena 7) con un partido detrás de al menos 900 vblanks (15 s: salir en el
  minuto 1 no da nada): cada uno recibe la EXP del partido (20 por defecto, tope 650) y se le
  escribe en la base de jugadores `base + curvas/100 + nivel`, acotado 1–99, conservando el bit
  alto de cada byte.
- **Al entrar en la ML** se reaplica el crecimiento de todos los jugadores del sidecar, porque el
  juego vuelve a cargar la base de datos al cargar la partida: así lo ganado no se pierde.
- **Edad**: se lee de la base (`+0x71`, `(byte >> 1) + 15`). Cuando el juego avanza la temporada y
  cambia esa edad, el crecimiento entre la edad inicial (`age0`) y la nueva sale de la curva.
- **Curva**: la PS2 la saca de `[registro+0x22]` del registro de fantasista, que la base de la PSP
  no tiene. El port la asigna por posición (GK 0; SW/CB/DMF/CMF 3; SB/WB 2; SMF/AMF 1; WF/SS/CF 5),
  provisional, y el sidecar guarda la de cada jugador para poder cambiarla.

```
PES6_ML_DEV=0         lo apaga (por defecto encendido)
PES6_ML_DEV_EXP=NNN   EXP por partido y jugador (20 por defecto)
PES6_ML_DEV_LOG=1     una línea por jugador con su crecimiento
```

El sidecar pasa a `"MLD2"`: por jugador `u32 id, u8 edad, u8 edad0, u8 curva, u8 relleno,
u16 exp, 26 bytes de stats base` (36 B). `pes6_ml_dev_target` es idempotente: siempre parte de la
base, así que reaplicar no acumula.

## La pantalla tras el partido

`pes6.log` enseñó el primer problema real: todos los jugadores salían con `+0 -> +0` (la EXP del
partido, 20, no llega al primer nivel de 100), así que no había nada que ver. Además no existía
ninguna pantalla: el motor del PS2 no se puede cargar y la PSP no trae la suya.

Ahora, al volver de un partido de ML, el port dibuja su propia página (`main.c`,
`ml_dev_panel_draw`) sobre el menú de la liga, con la fuente de distancia de los controles
(FLOW, `flow_font.h`: A-Z, 0-9 y `+`):

- dos columnas de once filas: nombre, edad, nivel, barra de la EXP del nivel (0-100) y los puntos
  de stat ganados en el partido (`+N`, o `-` si no hubo subida);
- una forma nueva del shader del overlay (`shape 17`, rectángulo plano con alfa) para el panel y
  las barras, en las dos copias del shader (`OV_FS` en `main.c` y `shaders/ov.frag`);
- se cierra con ✕/START (o cualquier botón de cara) y sola a los 15 s; el botón que venía pulsado
  del final del partido se ignora durante medio segundo;
- los quads del overlay pasan de 200 a 800 por frame (la página gasta ~500).

Los datos salen de `pes6_ml_dev_rows` (nombre, edad, curva, nivel, EXP y ganancia del partido),
que llena `ml_dev_game.c` al terminar; `pes6_ml_dev_panel()` dice si hay que pintarla.

## Lo que falta

1. **Crecimiento visible más a menudo**: con 20 de EXP por partido el primer punto de stat llega a
   los cinco partidos (`PES6_ML_DEV_EXP` lo cambia). La EXP del PS2 es semanal, no por partido: si
   se quiere el ritmo del original, hay que acumular por semana y resetear al cambiar de temporada.
2. **Tabla de la ML**: el bloque de liga guarda 26 bytes por jugador en `+0x252A2` (PS2). Si la PSP
   tiene la misma tabla y es la que pintan las pantallas de la ML, hay que escribir ahí también
   (hace falta un `ml_dump` de la PSP: `PES6_ML_DUMP=1` en `env.txt`, entrar en la ML).
3. **Guardado**: el crecimiento vive en la base de datos en RAM y en el sidecar; el guardado de la
   ML (tarjeta) no lo lleva. Para que sobreviva a un guardado del juego habría que enganchar la
   escritura del bloque de la ML o la del archivo de opciones.

