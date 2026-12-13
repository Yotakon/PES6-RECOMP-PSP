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

## Lo que falta para que se vea en el juego

1. **Disparo**: detectar el final del partido de Master League (escena 8 → resultado → vuelta a 7)
   y llamar al desarrollo una vez, solo con los jugadores que jugaron. La PSP no trae el flujo de
   fantasista, así que el disparo es del port.
2. **Datos por jugador**: rellenar `age` y `curve` desde el registro de la ML (`+0x4B760`,
   plantilla 32 × 0x16) — la edad existe en el DB; la curva hay que derivarla (posición/estado) o
   fijarla por jugador en el sidecar.
3. **Aplicar al DB**: escribir los 26 stats en el registro del jugador y guardar; el sidecar
   conserva EXP/edad/curva entre partidas.
4. **Pantalla**: filas por jugador con barra de EXP/nivel y el delta de stats, con el estilo del
   menú del port (`launcher.c`), confirmada con ✕/START; activable en Ajustes. Los assets y el
   layout del PS2 (fondos, barras, colores) se pueden importar de `result.ovl`/`fantasista.ovl`,
   pero el código GS no se ejecuta aquí.
