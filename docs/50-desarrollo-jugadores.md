# 50 — Desarrollo de jugadores (Master League): reglas de PES 6 PS2 en el port

La PSP no tiene desarrollo de jugadores. El de PES 6 PS2 está en su `masterleague.ovl`
(`OVER.AFS`, base `0xAE1800`; releases de PES-PSP) y tiene **dos modos**: el flag de desarrollo
(bit 5 de `*[gp-0x7BC4] + 0x4774`, leído por `0x226E70`, escrito por `0x226EF0`, ajuste `+0x1BA`
del bloque de ML cargado por `FUN_00AF07E0` y opción de `select1.ovl` `0x8CE960/0x8CE970`) a 0
deja el juego sin desarrollo —equivalente a PES 6 PSP, que no tiene ese flag— y a 1 activa
`0xAF5910`, `0xAF3C70` y `0xAF3840`. `fantasista.ovl`, `fantasista2.ovl` y
`fantasista_common.ovl` son de **PES 2011** («Ser una leyenda»): PES 6 no los tiene. La versión
anterior de este documento se basaba en ellos.

## Lo que hace PS2

| Dirección | Qué |
|---|---|
| `0xAF5910` | tras cada partido, por jugador de la plantilla propia: suma en centésimas a cada cualidad |
| `0xAF4C90` | valor final: base + acumulado/100, tope 99; por encima de 95 cuenta un cuarto |
| `0xAF4A60` | valor de la curva de un jugador a una edad |
| `0xB798E0` | **256 curvas × 30 `int16`**, una entrada por edad desde los 17 |

- Plantilla propia: hasta 37 registros de 50 B (`id`, marca, 23 × `s16` en centésimas).
- Se desarrollan 23 cualidades: todas menos agilidad, agresividad y mentalidad. Portero solo en porteros.
- Por partido: +10 fijo; +1 si está entre sus 3 mejores, +1 si gana, +1/+2/+3 con nota 60/65/70.
  Además, en los estados de partido `0x1C`/`0x20` (`0x226710`, leído por `AF5910`) suma la curva
  positiva/44 (×0,25 si la cualidad ya está en 95+), y la duplica si la semana es la 1
  (`0x229DF0()+3`); el trabajo semanal no vuelve a sumarla en semanas con partido de liga.
- Curva del jugador: byte `+0x22` de su registro de 72 B, que es `+0x56` de la base de la PSP (sus
  valores van de 1 a 255).
- Declive: las cualidades técnicas pierden un cuarto de la curva; las físicas, todo.

## En el port

- `ml_dev.c` (reglas), `ml_dev_game.c` (disparo).
- Curvas: `<carpeta raíz>/ml_curves.bin`, del disco del usuario
  (`tools/ps2_ml_curves.py masterleague.ovl --export ml_curves.bin`). Sin él, las 6 primeras por posición.
- Solo partidos empezados desde la Liga Master, y solo la plantilla propia: equipo en
  `*0x08C16080 + 0x49CA5`, plantillas en `+0x4B760` (id en +0; accesor `0x08896B90`).
- Al salir al menú principal se devuelven los valores originales.

## Verificación de lo que falta (16/12/2026)

Auditoría contra el código actual (`runtime/common/ml_dev.c`, `ml_dev_game.c`, `ml_drawer*.c`,
`docs/50`):

- **Implementado y comprobado en código:** partido y semana de la plantilla propia (`pes6_ml_dev_match`
  y `pes6_ml_dev_week`), subida semanal de equipos de la CPU en `apply_week` con el acumulador `+8`
  de `ML_PLAYERS`, semanas 15/36 de agentes libres (`pes6_ml_free_half`), fichar/vender
  (`pes6_ml_dev_transfer`; el vendido conserva lo ganado y pasa a la CPU), curva de edad con declive
  a cuarto, tope 99 y cuarto por encima de 95, reparto por posición, historial semanal, curva
  potencial/real, y guardado en el pie `MLD7` del `DATA.BIN` de la Liga Máster (con las filas del
  último partido).
- **Implementado tras la auditoría (16/12/2026):** nota real con respaldo por goles/resultado
  cuando la lectura del juego da 0 (`6.0 + 0.5/gol ± 0.5 por resultado`, acotado 0–10); renacido
  con base nueva de PS2 `0xAF1F50` y limpieza de `acc`/`join` (`pes6_ml_dev_reborn`); `+2` por
  descanso/entrenamiento `0xAF46E0` portado en `pes6_ml_dev_rest` (sin conectar aún al partido:
  falta el hook exacto de negociaciones de fin de temporada); reinicio del estado del port y de `+8` nativo al
  detectar un salto de jornada que no es cambio de temporada (carrera nueva/otro guardado).
  Sigue **sin probar en el dispositivo**.
- **Verificado y no duplicado en el port (16/12/2026):** la condición/forma/tendencia y el
  nivel/sueldo/valor ya son sistemas nativos de la PSP: `league_common.ovl` lee la tabla de 26 B
  por jugador en `root+0x252A2` (`0x08D524C8` → ficha `+0x40/+0x41/+0x42`) y la actualiza en sus
  funciones de jornada, mientras `masterleague.ovl` `0x08EAC820` calcula nivel/sueldo/valor desde
  las habilidades de la base (`0x08D8C078`) y la tabla `0x08F095A0`; como el port escribe las
  habilidades crecidas en esa misma base, la PSP las ve sin sidecar extra. Tampoco hay escalado
  por dificultad en las funciones PS2 verificadas (`0xAF5910`, `0xAF3C70`, `0xAF3840`,
  `0xAF46E0`): no se implementa una regla que no existe. La media temporada PS2 son las semanas
  **15 y 36** (`B20A30` lee `0x229DF0()+3`; `0xAF3840`), ya aplicadas en `apply_week`; se corrigió
  el `+22` del renacido para excluir los estados 1 y 5 como en PS2. Sigue pendiente confirmar en
  dispositivo que `+8` está libre y que el calendario de la PSP coincide.

## Sin verificar o pendiente

- **Sin probar en partido.** El índice de equipo del bloque de liga no está confirmado: si la plantilla
  no coincide, nadie mejora y el registro lo dice.
- El +10 se asume por jugar el partido (`0xAFDD10` busca al jugador en cuatro listas sin identificar).
- ~~El progreso no va en la partida guardada~~ (16/12): ahora va en el pie `MLD7` del `DATA.BIN` de cada Liga Máster.

## Inventario de lo que falta y cómo hacerlo nativo (14/12/2026)

Leído con `llvm-objdump` (sin Ghidra). Las funciones de `0x22xxxx`, `0x93xxxx` y `0x97xxxx` son del
ejecutable o de `league_common`; sin el `SLES`/`SLUS` de PES 6 PS2 lo que hacen es inferido.

| Pieza de PS2 | Dirección | Qué hace | Estado en el port |
|---|---|---|---|
| Experiencia por partido (plantilla) | `0xAF5910` | ver arriba | hecha, sin probar |
| Desarrollo de los demás | `0xAF3840` (lo lanza `0xB20A30`, estado `0x0F` o `0x24`) | dos veces por temporada: `acum += 22·(curva/44 + 0,5)` si la curva sube; `-22` si baja 44 o más; `+22` extra con una marca del jugador (`+6`, bit 6) | falta |
| Valor efectivo del resto | `0xAF4C90` | base + `+8`/100; si la curva baja, resta además tres cuartos por cada año acumulado (`+0xC`) | falta |
| Escribir las habilidades | `0xAF54A0` | copia el valor efectivo al registro del jugador | equivale a escribir la base del port |
| Cambio de temporada | `0xAF9860` | edad +1, años `+0xC` +1; el estado 3 vuelve con 17 años (retirado que renace, inferido) | falta |
| Carrera nueva / reset de registros | `0xAFA210` (`0xAFA20C` es `nop`) | inicializa todos los registros ML (ids 1…4783 y 28672…28703): `+0=0xFFFFFFFF`, bits de `+4/+5`, `+6` (bits 6–7; estados especiales de 4597…4773 y 4774…4783 con edad 17), `+7=0`, `+8` u16`=0`, `+0xC=0`, `+0xE=0xFF`, línea en `+0xA` y tabla auxiliar de `0x228A80` | hecho en el port: reset de estado al detectar salto no estacional; única llamada PS2 `FUN_00AFC590` (`0xAFC6A8`), entrada `league_common` `0x967438` |
| Condición, forma al empezar la liga, entrenamiento, sueldos y valor | sin localizar | | falta investigar |

### Plan nativo

1. Acumulador `int16` y años por id (unos 4 800) en el sidecar, uno por carrera.
2. Paso de media temporada y paso de fin de temporada en `ml_dev.c`, con prueba en el PC.
3. Disparo: localizar en el bloque de liga (`*0x08C16080`, docs/23) la jornada y la temporada, con
   volcados `PES6_ML_DUMP=1` en dos jornadas y dos temporadas. **Es lo que bloquea el paso 4.**
4. Comprobar en la PSP quién envejece y retira a los jugadores, para no hacerlo dos veces
   (`+0x14` de cada entrada de plantilla parece la edad).
5. Comprobar si el valor de mercado de la PSP sale de las habilidades de la base.

## Lo que la PSP ya trae (Ghidra 12.1.3, 14/12/2026)

Importando `EBOOT.elf` (`MIPS:LE:32`) con `league_common.ovl` (`0x8D4E800`) y `masterleague.ovl`
(`0x8E9B800`). Sustituye al punto 3 del plan de arriba.

| Qué | Dónde en la PSP |
|---|---|
| Cambio de temporada: edad +1, años +1, retirado vuelve con 17 (igual que PS2 `0xAF9860`) | `0x08EA38C8`, desde `0x08EA53C0` |
| Relleno de plantillas de la CPU con esos juveniles | `0x08EA3410` |
| Registro por jugador, 0x20 B (`+6` estado, `+0xC` años) | `0x08895FE0`: `*0x08C16080 + 0x7573C + id*0x20` |
| Registro de habilidades de 72 B | base de datos `+0x34` (`0x088945B4`): escribir la base es correcto |

- No se encontró el desarrollo por curva: es lo único que hay que añadir.
- **Disparo nativo:** enganchar `0x08EA38C8` para el fin de temporada.
- **Guardado por carrera:** `+8` del registro de 0x20 B parece libre (no se vio uso en quienes lo
  piden; sin probar), y se guardaría con la partida, como en PS2.
- La media temporada (estados `0x0F`/`0x24` de PS2) no está localizada en la PSP.
- El importador de PS2 necesita cambiar `lq`/`sq` (R5900) por `ld`/`sd` antes de decompilar; las
  funciones con `adda.s`/`madd.s` salen cortadas.

## Qué hace la PSP con la edad en la Liga Máster (verificado, 16/12/2026)

Leído en `masterleague.ovl` (`0x08EA38C8`, `0x08EA3410`, `0x08EA53C0`, `0x08EA5558`/`08EA5508`,
`0x08EAC3B0`, `0x08EAC300`, `0x08EAC040`, `0x08D8A360`, `0x08D8C078`; decompilado con Ghidra y
contrastado con el C generado):

- El puntero de stats del jugador (`0x088945B4` / `0x08D8C078(id)`) apunta a la base +0x34 del
  registro de 72 B; la **edad es el byte +61** de ese puntero, que en la base es `DB +0x71`.
  Está codificada en los bits 1–5: `edad = (byte >> 1) + 15`; el bit 0 y los bits 6–7 se conservan.
- Al cambiar la temporada, `0x08EA38C8` (dentro del flujo que arranca en `0x08EA53C0`) hace:
  1. Recorre 110 equipos × 32 puestos de alineación y, en los registros de la ML
     (`*0x08C16080 + 0x7573C + id*0x20` vía `0x08895FE0`), limpia `+5` (bits 2–7), pone `+7 = 0` y
     `+0xE = 0xFF` a los jugadores de la alineación.
  2. Recorre los ids 1…4783 (los `0x11F5…0x12A5` solo si su estado `+6 & 0x3F` no es 0):
     - Si el estado `+6 & 0x3F == 3` (**retirado**): la edad de la base se reescribe a **17**
       (`byte = (byte & 0xC1) | 4`), el estado pasa a **4** y se pone el **bit 6 de `+6`** (`| 0x40`,
       conservando el bit 7 del byte); `+0xC` no se incrementa en esta rama.
     - Si el estado es cualquier otro distinto de 0: la edad codificada de la base sube **+1**
       (5 bits, módulo 32) y el byte con signo `+0xC` (años) sube **+1**.
- Después, `0x08EA3410` rellena las plantillas de la CPU con esos juveniles (estado 4).
- Implicación para el port: la PSP ya envejece y hace renacer a los jugadores en la base (`DB
  +0x71`) y en `+0xC`; el port no debe sumar edad por su cuenta, solo leerla (`refresh()` ya lo
  hace). Sí falta corregir el renacido: el bit 6 de `+6` marca al juvenil vuelto a 17 y el port
  hoy lo salta / devuelve su `r->base` viejo, en vez de reiniciar su desarrollo y base al renacer.

## Portado el 14/12/2026 (sustituye al plan y a las notas de arriba sobre el disparo)

Semana de liga: `*0x08C16080 + 0x1FD83` (la que lee el trabajo semanal `0x08EC68E8`).

| Jugador | Cuándo | Regla (PS2) | Dónde se guarda |
|---|---|---|---|
| Plantilla propia | cada partido | `0xAF5910` | pie `MLD7` del DATA.BIN de la Liga Máster |
| Plantilla propia | cada semana: sube en las que no hay liga (×2 en la 43 y la 1), baja en todas | `0xAF3C70` | pie `MLD7` del DATA.BIN de la Liga Máster |
| Equipos de la máquina | cada semana, curva/44 | `0xAF3C70` | `+8` del registro de la partida |
| Sin equipo | semanas 15 y 36 | `0xAF3840` | `+8` |

Corrige lo dicho antes: los de equipos de la máquina **sí** cambian cada semana.

Falta: condición/forma/tendencia, tabla de nivel/sueldo/valor (`0x08F095A0`), EXP por dificultad,
y confirmar en dispositivo el renacido `0xAF1F50`, el `+2` de descanso/entrenamiento `0xAF46E0`
y la nota de respaldo por goles/resultado. Sin probar en partido; que `+8` esté libre y que la PSP
use el mismo calendario no está confirmado.

### Accesos

En el menú principal de la Liga Máster: **SELECT** abre los resultados del último partido,
**L + SELECT** la curva de la plantilla. Táctil: las dos pestañas del borde inferior.

### Potencial y real

- La curva es el **potencial**. El triángulo cambia a **Real**: puntos ganados sobre los del disco,
  una muestra por semana jugada (90 semanas, en el pie `MLD7` de la partida).
- Fichar (PS2 `0xAF6B00`): cada cualidad parte de `(actual − disco)·100 + acum % 100`.
- Vender (PS2 `0xAF6680`): `acum += Σ(actual − al incorporarse)·100 / 22` (23 si es portero); desde
  ahí es uno más de la máquina. La columna «al incorporarse» es la que enseña `0xB51460`.
- No portado: en `0xAF6B00`, un jugador en declive con la marca `+7` a cero empieza con 40
  centésimas; no se sabe qué es la marca.
- En `ml_dev.c` está la fatiga del entrenamiento (Fase 1); las fases 2–4 la conectaron al flujo/UI y a la ficha PSP, e implementaron las lesiones de `0xB68940` (ver Fase 4 al final; falta la prueba en dispositivo). Los de la máquina suben jueguen o no.

## Guardado dentro de la partida de Liga Máster y menú de guardado (16/12/2026)

- El desarrollo (acumuladores por cualidad, edad, curva, altas/bajas), la historia semanal y las
  filas del último partido (nota y puntos ganados) se guardan en un pie `MLD7` comprimido con zlib
  al final del `DATA.BIN` de la Liga Máster (`SAVEDATA/ULES00476*/DATA.BIN`, 801 792 B de base).
  Un gancho en `sceUtilitySavedata` (`psp_savedata_notify`) lo lee al cargar, lo reescribe al
  guardar y borra los antiguos `ml_dev.bin`/`ml_hist.bin` de la raíz tras migrarlos. La curva sigue
  en `<raíz>/ml_curves.bin`.
- Al cargar otra partida (o empezar una nueva sin pie) se limpia el estado de la anterior; al entrar
  en la escena 7 se reaplican las habilidades a la base y se restauran los resultados del último
  partido para que la pestaña «Resultados» y «Mi curva» lean lo ganado.
- Menú de carga/guardado (`savemenu.c`): mismo negro/dorado, letra Montserrat, iconos de botones y
  tamaños del menú previo (`ov_ui_text`), píldora dorada de selección (`gold_bar`) en la lista de
  partidas y ayudas contextuales al pie del mismo tamaño que las del menú principal
  (`Seleccionar`, `Confirmar`).

## La pantalla: "Puntos de experiencia"

La referencia es la pantalla nativa de la saga (PS2/PSP): a la izquierda la lista de los que
jugaron, con su posición y su edad, y a la derecha las **26 cualidades** del jugador elegido, cada
una con su valor, una barra azul de la experiencia acumulada y esa experiencia en naranja. El título
es "PUNTOS DE EXPERIENCIA" y arriba hay una píldora "OK". Se maneja con arriba/abajo (cambia de
jugador, con barra de desplazamiento si hay más de catorce) y se cierra con ✕ o START.

En el port es código, sin cargar nada del PS2 (`main.c`, `ml_dev_panel_draw`): el papel, los paneles,
las franjas de cabecera, las insignias de posición (PT amarillo, defensa azul, medio verde, ataque
rojo), las barras y los textos son rectángulos (`shape 17`) y glifos del campo de distancia de FLOW
(`flow_font.h`: A-Z, 0-9, `+`), así que no hace falta extraer texturas. Los nombres de las
cualidades están en el orden de la base de datos (`docs/21` §2b), en español e inglés.

La **nota del partido** sale de lo que el port ve del partido: 6.0 de partida, +0.5 por gol
(el goleador es el último que tocó el balón del equipo que marca, `pes6_last_touch`) y ±0.5 por el
resultado de su equipo, en décimas y acotada 0–10. PES6 PSP no guarda una nota por jugador que se
pueda leer (PES 2011 sí la enseña en esta pantalla); si aparece una, se cambia la fuente.

El **valor de cada cualidad va coloreado por su rango**, como el juego: 75–79 verde, 80–89
amarillo, 90–94 naranja y 95–99 rojo. La barra azul es la experiencia acumulada de esa cualidad
(0–99), con el brillo arriba como las barras de carga del juego.

---

## Investigación anterior (PES 2011, 2008 y 2010): no son las reglas del port
### PS2: dónde está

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

### La tabla de curvas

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

### El módulo del port: `runtime/common/ml_dev.c`

No carga el `.ovl`: reproduce la tabla y las fórmulas.

- `pes6_ml_dev_add(id, age, curve)` / `find` / `get` / `count`: la tabla por jugador, con `exp`.
- `pes6_ml_dev_level(exp)` = `exp/100` acotado a 0–5 (el `0xB23B90`).
- `pes6_ml_dev_curve_sum(curve, age)`: la integral de la curva hasta esa edad (el `0xB471E0`), en centésimas.
- `pes6_ml_dev_growth(r)` = curva(edad) + nivel·100.
- `pes6_ml_dev_apply(r, stats[26])`: `stat + growth/100`, acotado a 1–99 (el `0xB46FA0`).
- `load`/`save`: el estado (registros, historia y filas del último partido) va comprimido con zlib
  en un pie `MLD7` dentro del `DATA.BIN` de la Liga Máster (`0xC3C00` bytes). Los antiguos
  `<io root>/ml_dev.bin` y `ml_hist.bin` solo se leen una vez para migrarlos al cargar la partida y
  se borran; ya no se crean.

Verificado: la tabla del `.c` es idéntica a la del overlay (`--check`), y con edad 18 / curva 1 /
EXP 250 sale crecimiento 768 centésimas → +7 a cada stat (90 → 97), EXP 5000 se acota a 650
(nivel 5).

### El disparo: `runtime/common/ml_dev_game.c`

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

### La pantalla: "Puntos de experiencia"

La referencia es la pantalla nativa de la saga (PS2/PSP): a la izquierda la lista de los que
jugaron, con su posición y su edad, y a la derecha las **26 cualidades** del jugador elegido, cada
una con su valor, una barra azul de la experiencia acumulada y esa experiencia en naranja. El título
es "PUNTOS DE EXPERIENCIA" y arriba hay una píldora "OK". Se maneja con arriba/abajo (cambia de
jugador, con barra de desplazamiento si hay más de catorce) y se cierra con ✕ o START.

En el port es código, sin cargar nada del PS2 (`main.c`, `ml_dev_panel_draw`): el papel, los paneles,
las franjas de cabecera, las insignias de posición (PT amarillo, defensa azul, medio verde, ataque
rojo), las barras y los textos son rectángulos (`shape 17`) y glifos del campo de distancia de FLOW
(`flow_font.h`: A-Z, 0-9, `+`), así que no hace falta extraer texturas. Los nombres de las
cualidades están en el orden de la base de datos (`docs/21` §2b), en español e inglés.

La **nota del partido** sale de lo que el port ve del partido: 6.0 de partida, +0.5 por gol
(el goleador es el último que tocó el balón del equipo que marca, `pes6_last_touch`) y ±0.5 por el
resultado de su equipo, en décimas y acotada 0–10. PES6 PSP no guarda una nota por jugador que se
pueda leer (PES 2011 sí la enseña en esta pantalla); si aparece una, se cambia la fuente.

El **valor de cada cualidad va coloreado por su rango**, como el juego: 75–79 verde, 80–89
amarillo, 90–94 naranja y 95–99 rojo. La barra azul es la experiencia acumulada de esa cualidad
(0–99), con el brillo arriba como las barras de carga del juego.

**La experiencia es por cualidad**, como en la pantalla nativa: cada una tiene su barra de 0 a 99 y,
al llenarse (100), esa cualidad gana un punto —o lo pierde si la curva de edad está en declive
(la fantasista resta esos años), que es el «puede subir o bajar» del original. El sidecar guarda `pts[26]` (puntos ganados) y
`exp[26]` (la barra), así que el valor mostrado es `base + curva de edad + pts`, acotado 1..99, y
reaplicar nunca acumula. `pes6_ml_dev_add_exp(r, N)` reparte N de experiencia a las 26 (admite
negativo: un mal partido la quita).

### Cómo se dispara

`pes6_ml_dev_frame`, una tarea por vblank, mira la pila de escenas: durante el partido de ML
(escena 8) apunta los `db_id` de los 22 que están en el campo, leídos de las fichas; al volver a la
ML (escena 7) con un partido de al menos 900 vblanks (15 s: salir en el minuto 1 no da nada) da a
cada uno la EXP del partido (50 por defecto, `PES6_ML_DEV_EXP`), escribe las cualidades en la base
de jugadores y abre la pantalla. Al entrar en la ML reaplica todo el sidecar, porque el juego vuelve
a cargar su base de datos. La edad sale de la base (`+0x71`, `(byte >> 1) + 15`) y la curva se
asigna por posición (provisional; el sidecar la guarda por jugador).

```
PES6_ML_DEV=0         lo apaga (por defecto encendido)
PES6_ML_DEV_EXP=NNN   EXP por partido y cualidad (50 por defecto)
PES6_ML_DEV_LOG=1     una línea por jugador
```

### Lo que falta

1. **Ritmo de la EXP**: el PS2 la acumula por semana y la reparte entre las cualidades que entrena;
   aquí se reparte a las 26 por igual. Falta ligar el reparto a la posición, al entrenamiento y al
   **nivel de juego** (la dificultad de la ML debería escalar lo que se gana).
2. **Tabla de la ML**: el bloque de liga guarda 26 bytes por jugador en `+0x252A2` (PS2). Si la PSP
   tiene la misma tabla y es la que pintan las pantallas de la ML, hay que escribir ahí también
   (hace falta un `ml_dump` de la PSP: `PES6_ML_DUMP=1` en `env.txt`, entrar en la ML).
3. **Guardado**: el crecimiento vive en la base de datos en RAM y en el sidecar; el guardado de la
   ML (tarjeta) no lo lleva. Para que sobreviva a un guardado del juego habría que enganchar la
   escritura del bloque de la ML o la del archivo de opciones.


### PES 2010 PSP: el overlay nativo como referencia (13/12/2026)

PES 2010 PSP sí trae el modo Fantasista y con él el motor de desarrollo: en su `over.afs`
(`PSP_GAME/USRDIR/over.afs`, 11,3 MB) están `fantasista.ovl` (id `0x2F`, base `0x08FEB000`,
608 KB de código), `fantasista2.ovl`, `fantasista_common.ovl`, `league_prog.ovl` y
`masterleague.ovl` (`0x2E`, misma base que fantasista: se turnan).

**Su `over.afs` no es el de PES 6.** PES 6 pone los overlays seguidos desde el slot `0x8000` (el
slot 0 es el directorio); PES 2010 lleva al principio una tabla de pares `(offset, unidades)` de
`0x800` bytes y 61 overlays. `tools/afs_overlays.py` ya reconoce las dos cabeceras (elige la
unidad que hace que todas las entradas caigan en un `MWo3`) y saca los 61 de PES 2010.

**No se puede cargar ese overlay en el port.** Sus 676 importaciones (`jal` fuera de su imagen)
apuntan al EBOOT y a los overlays de PES 2010 (`0x0885B128`, `0x08EE29F8`, `0x089AE1DC`…), no a
los de PES 6: llamaría a funciones equivocadas. Sirve como **referencia** para la pantalla: en
`fantasista.ovl` están las funciones que la dibujan y los números del layout (posición de las dos
columnas, alto de fila, ancho y colores de la barra, la nota del partido). Los candidatos ya están
acotados: funciones de PES 2010 fantasista con los inmediatos 26 (cualidades) y 14 (filas) en el
mismo cuerpo, p. ej. `0x90078E8`, `0x9018948`, `0x90372B8`, `0x905E470`.

Siguiente paso: decompilar esas funciones (Ghidra, Allegrex) y volcar sus constantes al dibujo del
port, que ya tiene la misma estructura (lista de jugadores + 26 cualidades con barra y EXP).

### El EBOOT de PES 2010, descifrado y en C (13/12/2026)

El overlay no se puede cargar en el port, pero sus **funciones llamadas** sí se pueden estudiar e
implementar. El camino, ya hecho:

1. **Descifrar el EBOOT.** `bash tools/decrypt_eboot.sh "PES 2010 ….iso" build/EBOOT_2010.elf`
   (usa el mismo camino que el port: `runtime/common/iso_eboot.c` + `third_party/pspdecrypt`; el
   `EBOOT.BIN` de PES 2010 PSP es un `~PSP` de 2,27 MB). Sale un ELF con `.text` en `0x08804000`,
   1.956.624 bytes, **15.073 funciones** y **231 llamadas al firmware**.
2. **Pasarlo a C.** `allegrexrecomp emit build/EBOOT_2010.elf <salida> pes2010` → 54 MB de C
   (`pes2010_funcs.c`, `pes2010_funcs.h`, `pes2010_imports.c`). Ahí está el cuerpo de cada función
   que el overlay llama, ya en C.
3. **Saber cuáles ya existen en el port.** `tools/match_eboots.py` compara las funciones de los dos
   EBOOT por su código (la secuencia de instrucciones con los destinos de salto enmascarados):
   **3.968 de 10.720 funciones de PES 6 (37,0 %) son idénticas** en PES 2010. Es decir, buena parte
   del motor (matemáticas, DMA, GE, listas, memoria) es el mismo código en otra dirección; el resto
   es lo que hay que portar o sustituir a mano. El mapeo se escribe con `--tsv` (`0x… \t 0x…`).

Con ese mapeo, cada importación del overlay de PES 2010 se traduce a la función que el port ya
tiene recompilada; las que no tienen gemela se implementan desde el C generado (`pes2010_funcs.c`)
sobre las primitivas del port. Es el camino para traer la pantalla nativa sin cargar código ajeno.

### Revisión contra el código Allegrex: la lógica PS2 era correcta (13/12/2026)

El mismo motor en PES 2010 PSP se lee mucho mejor (misma ISA que el port), así que sirve para
comprobar lo que se portó del PS2:

- **La tabla es la misma.** En `fantasista.ovl` de PES 2010 PSP, offset `0x98938` (virtual
  `0x090839B8`), están las **6 curvas × 30 `int16` idénticas byte a byte** a las del PS2
  (`0xBC5D40`): 125, 125…, 500, 142…, 55, 55… Comprobado con un `cmp` de las dos tablas.
- **La fórmula es la misma.** `FUN_090137E0` (la que usa la tabla) hace lo que `0xB4C220`/`0xB46FA0`:
  índice de curva `[registro+0x22] − 1`, edad base de los bits de `[registro+0x3D]`, lee
  `curva[edad]`, y `stat + entrada/100` con **tope 99** (y mínimo 1). Ningún error en lo portado; la
  única diferencia es de forma: el PSP aplica la entrada de un año por llamada y el port suma las
  entradas entre la edad guardada y la actual, que es lo mismo cuando pasa un año.
- **La tabla de 26 bytes por jugador de la ML (`root + 0x252A2`) no es la EXP.** `league_common.ovl`
  (`0x08D524C8`) la lee como **forma/condición**: `índice*0x1A + equipo*4`, el nibble alto a la ficha
  `+0x40` y tres bits a `+0x41`, y `[1]` a `+0x42` según el modo; índice < 0x400 (1024 jugadores).
  Es decir, la PSP no guarda la EXP por cualidad y el sidecar del port sigue siendo necesario; queda
  corregida la hipótesis que la tomaba por la tabla de desarrollo.

### PES 2008 PSP: el más cercano, y dos correcciones (13/12/2026)

PES 2008 PSP es el build más parecido a PES 6 (45,9 % de las funciones del EBOOT de PES 6 son
idénticas, frente al 37,0 % de PES 2010) y su **`masterleague.ovl` lleva el desarrollo** (no hay
`fantasista.ovl`: 37 overlays, sin él). La tabla de curvas está en `masterleague.ovl +0x9AD98`
(virtual `0x08F8D618`) y es **la misma de 6 curvas × 30 `int16`**, idéntica byte a byte a la del PS2.

Leyendo su Allegrex (que sí es fácil) aparecen dos cosas que al port le faltaban:

- **El declive cuenta una cuarta parte.** `FUN_08F0A0F8` (la que da el valor de la curva para una
  edad) devuelve la entrada tal cual, pero **si es negativa la multiplica por 0,25** para casi todos
  los modos: los años malos restan un cuarto de lo que dice la tabla. El port restaba el valor
  entero.
- **La plantilla propia de la ML empieza la curva a los 17, no a los 15.** Para los ids
  `0x1372…0x1422` (Castolo, Espimas…) esa misma función devuelve edad base `0x11` (17) y para el
  resto `edad − 15`; el port usaba siempre 15, así que a esos jugadores les aplicaba dos años de
  curva de más.

Ambas están ya en `ml_dev.c` (`age_base`, `curve_entry`). También están identificadas las funciones
que dibujan la pantalla y las que clasifican al jugador en periodo de crecimiento, pico y declive
(`FUN_08F07348`, `FUN_08F06AF8`), que son las que hay que seguir para la copia exacta del layout.

**Sobre cargar el overlay tal cual:** las direcciones no coinciden. De las 838 importaciones de su
`masterleague.ovl`, sólo 7 caen en una entrada de función del EBOOT del port; emparejando por código
(`tools/match_eboots.py`) se resuelven el 21,4 % de las llamadas, y el resto son funciones de *otros*
overlays de PES 2008 (`0x08DB…`, `0x08DC…`), que habría que mapear también. Por eso la vía limpia
sigue siendo implementar las funciones: la tabla, la fórmula, la edad base y el declive ya están
verificados contra el Allegrex.

### Las cualidades que no suben y las que suben a cuentagotas (13/12/2026)

El juego no trata las 26 igual, y está en el código:

- **Cada cualidad tiene su propio manejador.** La función que aplica la curva es un `switch` sobre
  el índice de la cualidad que salta a una tabla de punteros: en el PS2 `0xBCFAB0` (a
  `0xB4C3B0`, `0xB4C3A8`, `0xB4C750`, `0xB4C748`) y en PES 2010 `0x0908D0F8` (a `0x0901395C`,
  `0x09013954`, `0x09013C7C`…). Ahí están los casos especiales: el PS2 trata aparte la cualidad
  `0x13` (cabezazo) según un campo de bits del registro, y hay manejadores que no crecen.
- **Por encima de 94 sube a un cuarto.** Los manejadores comparan con `0x251C` (95 × 100) y, si la
  cualidad ya está en 95 o más, aplican la ganancia **× 0,25**; por debajo, entera. Es el «cuesta
  más subir» que se nota en velocidad y en las que ya están altas. Ya está en `ml_dev_target`.
- **Lo que se bloquea del todo no es la curva, es la EXP.** El que un jugador de campo no suba
  cualidades de portero sale de **qué entrenamiento da EXP a qué cualidad** (la pantalla de la ML
  reparte experiencia por tipo de entrenamiento), no de la función que aplica la curva. Esa tabla de
  reparto es lo que falta por localizar: está en `masterleague.ovl`, en el código que suma a las
  barras (busca los `+100` junto a la lista de 26 cualidades).

### El reparto de EXP por posición (provisional, 13/12/2026)

Mientras no aparezca la tabla de entrenamientos del juego, el port reparte la EXP del partido con
`EXP_WEIGHT` (`ml_dev.c`): una tabla 4 × 26 (portero, defensa, medio, ataque) con el porcentaje que
cada posición da a cada cualidad. **El portero es 0 para un jugador de campo y 100 solo para el
portero**, que es el bloqueo que se ve en el juego (un delantero nunca sube cualidades de portero);
defensas y medios reparten a defensa/pase, los delanteros a tiro/regate/velocidad. Está marcado como
provisional: la tabla real vive en `masterleague.ovl` junto al reparto por tipo de entrenamiento
(tiro, pase, regate, defensa, físico…), que es lo que falta por localizar.

### `S_TEXT.AFS` del PS2: los widgets de los menús (13/12/2026)

El disco de PS2 (PES 6, Spain) trae la UI de los menús en **`S_TEXT.AFS`** (24.770.560 B, LBA
224414 en el ISO, cabecera `AFS\0` con el contador en **little-endian** y 421 entradas): son las
piezas con las que el juego monta las pantallas. `tools/afs_dump.py` ya encuentra estos AFS (antes
fallaba: los nombres ISO 9660 del disco de PS2 llevan sufijo `;1`).

Dentro hay dos tipos de contenedor: `00 06 01 00` (zlib, el mismo de las texturas de PSP) y
`00 02 00 00` (los recursos de menú). La entrada **0** es la tabla de nombres (512 posiciones,
`common_wind`, `position`, `d_logo`, `footer`…) y la **298** es la de los menús de la Master League:
`ml_mainmenu01..03`, `ml_analysis_field`, `ml_my11`, **`ml_parameter00`**, **`ml_training`**, y los
escudos `emb_ml_*` — además de balones, animales del menú de edición y demás widgets. Ésos son los
recursos con los que se puede montar la pantalla con las texturas del propio juego en vez de
rectángulos.

Siguiente: decodificar los contenedores `00 02` de la entrada 298 a PAM/PNG (el panel, los marcos y
la barra) y dibujarlos desde el overlay.

### `S_TEXT.AFS`: formato de los widgets y mapa (13/12/2026)

Las entradas del AFS (PS2 **y** PSP) son **packs `TXS`**, no imágenes sueltas. Formato (documentado
en `lazanet/PES6-AFS-Tools`, GPLv3; es lo que leen GGS y DKZ Studio):

```
0x00  u32 magic, u32 largo (contado desde 0x20)
0x20  u32 cuántos ficheros, u32 0x10 (separador), u32 posición de la tabla de ficheros
0x30  u32 nombresPos[n]        nombre en 0x20 + nombresPos[i] (16 caracteres)
      u32 ficheros[n]          cabecera en 0x20 + ficheros[i]: u32 total, u32 comprimido, u32 ?
      y en +0x20 el zlib de cada uno
```

Cada fichero descomprimido es una imagen con la firma `94 72 85 29` (la misma de las caras) y una
cabecera propia de PS2 de **0x80 bytes**, paleta de 256 colores y texels de 8 bits: en la entrada 298
(52 widgets) el primero mide **128×128** (0x4480 = 0x80 cabecera + 1024 paleta + 16384 texels). Falta
sólo el orden exacto de la paleta y del swizzle de PS2 para volcarlos a PNG.

Mapa de `S_TEXT.AFS` (comunidad, PES 6 PS2): 0001–0004 y 0006 textos de menús (imágenes), 0007
plantillas de emblema, 0008 logos de competición, 0009 botas, 0015–0016 iconos de menús, 0018–0124
minikits 2D, 0128 símbolos de alineación, **0151 símbolos (flechas de condición, lesión, marcador)**,
0152–0153 fondos, 0285 pantalla de análisis, **0298 iconos del menú principal y logos**, 0356 menú
principal, 0387 pantalla «PRESS START». La entrada **0298** trae los widgets de la ML que buscábamos:
`ml_mainmenu01..03`, `ml_analysis_field`, `ml_my11`, `ml_parameter00`, `ml_training`.

## Restos del desarrollo en la PSP (14/12/2026)

- `masterleague.ovl` (carga 0x8E9B800) guarda en 0x08F095A0 una tabla de 256 curvas x 30 edades
  (int8, 0..20): el **nivel** por edad. En 240 de 256 correlaciona > 0,95 con la curva
  acumulada de PS2. Indice: byte DB+0x56; edad-17.
- Solo la lee `FUN_08eac820` (sueldo o valor, sin confirmar cual; tope 5000).
- Registro +8 (acumulador): solo se pone a cero (`FUN_08ea4160`). Ninguna funcion que use los
  accesores del registro suma ahi.
- Registro +0xA (nibble): inicial 1..4 (`FUN_08ea4160`), se actualiza segun rendimiento
  (`FUN_08eab520`, = PS2 b03d70) y solo sube el sueldo/valor (+2..+20 %). No es la tendencia.

## Correcciones de direcciones (14/12/2026)

- Plantillas: equipo `i` en `*0x08C16080 + 0x4B760 + i*0x4D4`, 32 x 0x16, id en +0; 0x76 equipos
  (`0x0889807C`, `0x08896B90`, `0x08896DD8`). Antes el port leia en +0x4B772.
- Nota real: `*0x089C1804 + lado*0x280 + puesto*0x14 + 0x5F`; puesto -> entrada en +0x2CD desde las
  entradas. Sin probar en partido; si no aparece, se usa la nota por goles y resultado.

## Pestaña del menú principal de la Liga Máster (14/12/2026)

- `ml_drawer.c` (estado y dibujo) y `ml_drawer_game.c` (datos): SELECT o tocar la pestaña abre
  Resultados (último partido de la sesión), Mi curva y Mercado (región, nación, liga, club).
- Mercado: los que tienen club más los libres; los ids >= 0x1155 sin club solo salen si el estado
  del registro (`+6 & 0x3F`) no es 0 (leyendas aún no liberadas). Deducido del código, sin probar.
- Club de la plantilla `i`: u16 en `*0x08C16080 + 0x4B57C + i*0x4D4` = índice de la tabla `0x089AA89C`.
- El menú principal se reconoce por la textura `ml_mainmenu03` (`S_TEXT.AFS` de la PSP, entrada 298,
  128x128, paleta de 256): huella FNV-1a de su alfa > 64, fila a fila, 0x148BF539 (o 0xD7F5EEC5 si
  llega boca abajo), calculada del ISO de PSP. Sin verla, la barra «Desarrollo» no sale; el log anota
  cada 128x128 de la Liga Máster con su huella.


## Verificación PS2 (16/12/2026): reset inicial y dos modos

- **Reset de registros (`0xAFA210`, no `0xAFA20C` que es relleno):** recorre ids `1…4783` y
  `28672…28703`; inicializa cada registro ML (`+0=0xFFFFFFFF`, bits de `+4/+5`, bits 6–7 de `+6`,
  `+7=0`, `+8` u16`=0`, `+0xC=0`, `+0xE=0xFF`, línea/posición en `+0xA`), asigna el campo de la
  tabla auxiliar de `func_0x228A80` (`+0x1163E + id*0x1C`) para ids `<4597` y deja a los ids
  `4774…4783` con estado 4, bit 6 y edad 17 llamando a `0xAF54A0`. Su único llamador es
  `FUN_00AFC590` (`0xAFC6A8`), al que llama `league_common.ovl` (`0x967438`) al inicializar el modo
  Liga Máster. No es el cambio de temporada (`0xAF9860`) ni borra una carrera ya jugada: inicializa
  los registros al crear/preparar la ML.
- **Modo con/sin desarrollo:** el flag es el bit 5 de `*(*[gp-0x7BC4] + 0x4774)` (`0x226E70`
  getter, `0x226EF0` setter); se carga desde `+0x1BA` del bloque de ajustes de ML en
  `FUN_00AF07E0` y se elige en `select1.ovl` (`0x8CE880`, casos de opciones). Con bit 5 a 0,
  `0xAF3840`, `0xAF3C70` y `0xAF6250` salen antes de desarrollar (y `0xAF6250` no llama a
  `0xAF5910`), de modo que `+8`/`+0xC` quedan solo inicializados; con bit 5 a 1 se activa el
  desarrollo. PES 6 PSP no tiene este flag ni motor de desarrollo (solo conserva `0x08EA4160` de
  inicialización y `0x08EA38C8` de edad/retiro); PES 2008 PSP sí trae `masterleague.ovl` con
  desarrollo y sirve de referencia Allegrex, pero no se puede cargar tal cual en PES 6 PSP.
- **Renacido (`0xAF1F50`):** para cada una de las 23 cualidades devuelve la base nueva a los 17 a
  partir de la base original, la edad vieja (la del registro de base, no la ya puesta a 17) y la
  curva: busca el primer tramo negativo (`0xAF2250`), suma la curva desde la edad hasta el inicio
  del declive o el declive pasado, aplica `base + suma/100`, tope 99, y `-15` con mínimo 10; deja
  sin tocar las cualidades no desarrolladas, la de portero en jugadores de campo y los ids
  `4597…4773`. El port lo aplica al detectar `+6` bit 6 y edad anterior >17, limpia `acc`/`join` y
  pone a cero el `+8` nativo. El `+2` de descanso/entrenamiento (`0xAF46E0`) está portado en
  `pes6_ml_dev_rest` pero no conectado al flujo: PS2 lo ejecuta en negociaciones de fin de
  temporada y no se activa con la aproximación de la semana 1.

## Mapeo verificado de la condición PS2 (`0x94B400`, 16/12/2026)

- `func_0x2260A0()` devuelve `root + 0x42A50`; la tabla de condición está en
  `root + 0x42A50 + 0x19B20` (`1024` registros de `0x1A` B). Cada registro PS2:
  `+0` id u16, `+2` equipo u8, `+4/+5/+6` bytes de condición. El índice lo busca
  `0x94B600(id, equipo)` (primero en las 32 entradas de plantilla y si no en la tabla).
- `0x94B400` lee `+4/+5/+6`: si el byte `+6 == 2` devuelve directamente 0; si no, multiplica
  `float[+4]` (`0x3AB720`, 31 factores 0,9–1,8) por `ushort[+5*6 + +6]` (`0x3AB6D0`:
  `0/0/0/2/5/10`, `0/0/0/2/5/10`, `0/0/0/5/15/30`), y devuelve 0 si el producto es 0,
  1 si `< 0x15` y 2 si `>= 0x15`. `AF46E0` solo da `+2` a los jugadores de la plantilla propia
  con `0x94B400 == 0` y `entry+0xE < 0x23`.
- **Corrección verificada en PSP (23/12/2026, Ghidra + capstone):** la tabla PSP equivalente
  está en `0x08898030() + 0x25298` (`1024 × 0x1A`), donde `0x08898030()` devuelve
  `*0x08C16080 + 0x49CA4`. Su registro es el mismo de PS2: `+0` id u16, `+2` equipo u8,
  `+4/+5/+6` los tres bytes de condición; además `+8/+9` son contadores y `+0xA..+0x19` son
  **cuatro ranuras de 4 bytes** de forma/condición de PSP. `0x08D678B8(id, equipo)` es el
  `0x94B600` de PSP (índice en `entry+6 >> 5`; si el registro no coincide lo invalida con
  `0x8000`) y `0x08D676B8(id, equipo)` es el `0x94B400` de PSP: copia `+4/+5/+6` con
  `0x08D4F8B8`, comprueba `+6 == 2` con `0x088E12A0` (clase 0 directa), y si no multiplica
  `float[+4]` (`0x089C413C`, 31 factores, idénticos a PS2 `0x3AB720`) por
  `ushort[+5*6 + +6]` (`0x089C40F4`, 6 filas × 6: `0/0/0/2/5/10`, `0/0/0/2/5/10`,
  `0/0/0/5/15/30`, `0/0/0/7/20/60`, `0/0/0/10/30/90`, `0/0/0/30/90/180`) en
  `0x088E1404`, truncando el producto a entero: clase 0 si es 0, 1 si `< 0x15` y 2 si
  `>= 0x15`. Las ranuras `+0xA..` sí son cosa de PSP: `0x08D524C8` lee la de cada lado
  (`*0x1A + lado*4 + 0x252A2`: `byte0` nibble alto + bits 1–3, `byte1` forma, `byte2` 0 al
  iniciar, `byte3` flags) y `0x08D9F478`/`0x08D9F1F0` las reinician. El port ya no usa los
  bits 1–3 de la ranura como clase: `pes6_ml_dev_cond_class()` implementa las tablas reales
  de `+4/+5/+6` y `user_cond_class()` lee el registro PSP real. El filtro aproximado
  `played_last()` se retiró del flujo; la regla `pes6_ml_dev_rest()` está portada y probada en
  CI. Hasta la Fase 2 el entrenamiento se ejecutaba en el hook automático de `check_week`;
  desde la Fase 2 es manual en las semanas de negociaciones 37–44 (ver "Fase 2" al final).

## Categorías reales de entrenamiento de la ML (22/12/2026)

Investigadas en el disco PS2 (`S_TEXT.AFS`, español; extraído de `Pro Evolution Soccer 6 (Spain).iso`,
entrada 191; la 348 repite los textos). El pack son bloques TXS con tabla de cadenas: el bloque en
`0x107e0..0x132b0` (IDs de texto 21–32) trae las 12 descripciones de las opciones de entrenamiento;
el bloque en `0x1f10..0x3330` tiene 9 etiquetas propias en los IDs 170–178 y reutiliza las etiquetas
`Pase` (158), `Disparo` (159) y `Cabezazo` (160), que ya existen en el mismo bloque para las
estadísticas del partido. El orden de las 12 descripciones y las etiquetas encaja sin huecos:

| # | Categoría (etiqueta) | ID | Descripción en el juego |
|---:|---|---:|---|
| 1 | Descanso | 170 | Se repone de la fatiga descansando. |
| 2 | Disparo | 159 | Mejora los tiros y el juego ofensivo. |
| 3 | Regate | 171 | Mejora la habilidad en el regate. |
| 4 | Pase | 158 | Mejora la habilidad para hacer buenos pases largos y cortos. |
| 5 | Defensa | 172 | Mejora la habilidad defensiva. |
| 6 | Tiro libre | 173 | Mejora los tiros libres y la curva que se da al balón en el lanzamiento. |
| 7 | Cabezazo | 160 | Mejora el juego de cabeza y el salto. |
| 8 | Estabilidad | 174 | Mejora el estabilidad. |
| 9 | Velocidad | 175 | Mejora la velocidad máxima y la aceleración. |
| 10 | Resistencia | 176 | Mejora la resistencia y la respuesta al juego. |
| 11 | Portero | 177 | Mejora la destreza del portero. |
| 12 | Trabajo en equipo | 178 | Mejora el juego en equipo. |

- El widget `ml_training` de la entrada 298 (36.º; `128x128`, rejilla de 5×5 celdas de 25 px) trae
  exactamente los **12 iconos de categoría en las celdas 0–11**; la celda 0 (botella roja sobre
  fondo rojo) es la de **Descanso**, confirmado por el usuario. Las celdas 12/13 son cruces roja y
  amarilla y las 15–18 flechas de color (iconos ajenos a las categorías).
- En `masterleague.ovl` **de PES 6 PS2** (el de `PES-PSP-main/over_PS2.afs`, base `0xAE1800`;
  no el `masterleague.ovl` de 0xB20800, que es de PES 2011 PS2) el reparto por categoría está
  verificado con Ghidra: `0xAF4440` aplica **+8 centésimas** a cada cualidad del grupo, con la
  tabla de 12 filas × 5 bytes en `0xB7D4E0` indexada por el nibble alto de la categoría del
  jugador (`0x224520`), y llama a `0xAF54A0` para fijar la base. La tabla se lista abajo.
- `0xAF46E0` (llamado desde `0xB69F10`) es el otro reparto, de descanso/pretemporada: suma
  **+2 centésimas a las 23 cualidades desarrollables** de la plantilla con condición 0.
- El port ya tiene en `ml_dev.c` la tabla de grupos y las funciones de entrenamiento (Fase 1,
  23/12/2026); falta conectar el flujo/selector y la UI.
- Previa de trabajo con las 12 categorías reales e iconos propios de línea dorada (no versionada):
  `build/previews/entrenamiento_real.png`; generador `build/previews/make_preview.py`.


### Grupos de cualidades por categoría, verificados con Ghidra (22/12/2026)

`masterleague.ovl` de PES 6 PS2 (`PES-PSP-main/over_PS2.afs`, base `0xAE1800`):
`FUN_00af4440` lee 5 bytes por categoría en `0xB7D4E0` (0xFF termina la lista; índice 0..22 =
las 23 cualidades desarrollables), suma +8 al acumulador de cada una y actualiza la base por
`FUN_00af54a0`. La correspondencia 0..22 con las 26 cualidades está en `FUN_00af52b0`/`FUN_00af4c90`
(las 3 no desarrollables son agilidad, agresividad y mentalidad, sin índice interno). Filas:

| # | Categoría | Cualidades que sube (+8 centésimas) |
|---:|---|---|
| 1 | Descanso | ninguna |
| 2 | Disparo | Ataque, Precisión de tiro, Potencia de tiro, Técnica de tiro |
| 3 | Regate | Precisión de regate, Velocidad de regate |
| 4 | Pase | Precisión pase corto, Velocidad pase corto, Precisión pase largo, Velocidad pase largo |
| 5 | Defensa | Defensa |
| 6 | Tiro libre | Precisión de falta, Efecto |
| 7 | Cabezazo | Cabezazo, Salto |
| 8 | Estabilidad | Equilibrio |
| 9 | Velocidad | Velocidad máxima, Aceleración |
| 10 | Resistencia | Resistencia, Reacción |
| 11 | Portero | Portero, Reacción |
| 12 | Trabajo en equipo | Trabajo en equipo |

Bytes de la tabla `0xB7D4E0` (12 × 5): `ff ff ff ff ff`, `07 08 12 05 ff`, `02 03 ff ff ff`,
`09 0a 0b 0c ff`, `06 ff ff ff ff`, `0d 10 ff ff ff`, `0f 16 ff ff ff`, `00 ff ff ff ff`,
`15 04 ff ff ff`, `01 14 ff ff ff`, `13 14 ff ff ff`, `11 ff ff ff ff`.

- **Quién llama a cada reparto (22/12/2026, Ghidra):** el despachador `FUN_00af8eb0`
  (`masterleague.ovl` base `0xAE1800`, tabla de estados en `0xB86E30`, 57 casos) llama:
  índice **41 (`0x29`)** → `FUN_00b69f10` → `FUN_00af46e0` (+2 a las 23 cualidades);
  índice **44 (`0x2C`)** → `FUN_00b6a0e0` → `FUN_00af4440` (+8 al grupo de la categoría).
  Ambos abren el mismo visor `FUN_00b69850` y el menú `0x10323`, y escriben las marcas de
  resultado en `0xB8C040 + jugador*0x17 + cualidad` (el +2/paso del descanso y el +8/categoría).
  El flujo exacto que entra en `0x2C` está abajo: es la confirmación del *Adjust Training Menu*
  de pretemporada, alternativa al `+2` del `0x29`, no un segundo paso acumulativo.

### Cómo maneja PS2 el estado `0x2C` (22/12/2026, Ghidra)

- `FUN_0094c730` devuelve el byte de estado `iGpffff879c+1`; `FUN_00af8eb0` lo despacha con la
  tabla de 57 punteros en `0xB86E30`. La entrada 44 (`0x2C`) llama a `FUN_00b6a0e0`.
- `FUN_00b6a0e0`: si el buffer de pantalla `iGpffffbb78` es 0, pide `0x3960` B, lo limpia,
  ejecuta `FUN_00af4440`, luego `FUN_00b69850` y abre la página `0x1D5F80(0x10323)` (la misma
  que usa el estado `0x29`/`B69F10`). En llamadas posteriores sale sin repetir nada.
- `FUN_00af4440` recorre los **32 puestos** (`0x20`) de la plantilla: obtiene el id por
  `0x224bc0`, exige `0x94b400(id, equipo) == 0` (clase de condición 0), lo busca en los registros
  de la plantilla (`0x228a80 + 0xA68C`, 37 registros de `0x32` B), lee la categoría del **nibble
  alto** del byte de `0x224520(...)` y recorre la fila de 5 bytes en `0xB7D4E0(categoría)`
  (índices 0..22 hasta `0xFF`). Por cada cualidad suma **+8** al acumulador `int16`
  (`registro + 0xA690 + 2*stat`), marca ese resultado en `0xB8C040 + puesto*0x17 + stat`, y al
  terminar llama a `0xAF54A0` para fijar la base del jugador.
- El estado `0x29` (`B69F10`) es la otra rama: `AF46E0` suma **+2** a las 23 cualidades
  desarrollables, también con condición 0. El estado `0x2C` es la pantalla/resultados de
  entrenamiento **con categoría por jugador**; su disparo exacto está en la sección siguiente.

### Disparo del estado `0x2C` en el flujo de la ML (22/12/2026, Ghidra)

- El controlador de pantalla de la ML en `league_common.ovl` (base `0x930000`) es
  `FUN_00968670`: en el caso 0 llama a `FUN_00af8eb0`; en el caso 4 guarda en `cGpffffb5a8`
  (`-0x4A58($gp)`) el retorno de `FUN_00af82d0`, y al volver aplica `FUN_0094c750` (setter del
  estado `iGpffff879c+1`). `FUN_00af8eb0`/`FUN_00af82d0` son las de `masterleague.ovl` (base
  `0xAE1800`): sus destinos `B69F10`, `B6A0E0`, `B77290`, etc. solo existen en esa overlay
  (no en `leaguecup.ovl`/`connect.ovl`, que comparten la base `0xAE1800`).
- `FUN_00af82d0` despacha el estado con la tabla `0xB86C50`. En el estado **2** (menú principal,
  página `0x10328` abierta por `FUN_00b3d9b0`) llama a `FUN_00b3d440`, que traduce el evento de
  interfaz `0x9A8570()`: **0x4D → índice 4**, **0x4E → índice 5**, **0x4F → índice 6** (entre
  otros). `FUN_00af7ea0` pasa esos índices a estado: 4 → `0x29`, 5 → `0x2A`, 6 → `0x2B`.
- `0x29`, `0x2A` y `0x2B` son las tres opciones de entrenamiento de pretemporada (semanas de
  negociaciones de fin de temporada), y son **alternativas**:
  - `0x29` (`AF8EB0` → `AF9250` → `FUN_00b69f10`): **Auto Training**, `AF46E0` suma `+2` a las
    23 cualidades y abre la página `0x10323`.
  - `0x2A` (`AF8EB0` → `AF9260` → `FUN_00b77290`): **Adjust Training Menu**, asigna una de las
    12 categorías por jugador y abre la página `0x1032E`.
  - `0x2B` (`AF8EB0` → `AF9270` → `FUN_00b69d40` → `FUN_00b695e0`): **Full Rest**, abre la misma
    vista `0x10323` con los valores actuales y sin cambio de cualidades.
- Detalle del estado `0x2A` (objeto `iGpffffbb98` = `-0x4468($gp)`, `0x6B4` B):
  - `FUN_00b77290` lo crea, lo inicializa con `FUN_00b77030` y abre la página `0x1032E`.
  - `FUN_00b77030`/`FUN_00b76eb0` cargan los 32 puestos de la plantilla (`0x225820`,
    `0x2243b0`, `0x224520`) y copian la categoría del **nibble alto** de la carta a
    `objeto+0x3D3..0x3F2` (32 bytes); si `0x94B400` da 1/2 marcan `0xD`/`0xC` (no entrenables).
  - `FUN_00b76de0` escribe esos 32 valores de vuelta a la carta (`byte = byte&0xF |
    categoria<<4`; si la categoría es `>=0xC` limpia el nibble alto).
  - El estado de la pantalla va en `+0x3CC` (`FUN_00b738b0`, tabla de 9 casos) y el resultado
    final en `+0x3CD`. Al confirmar (`FUN_00b74230`, con `+0x3CD==3`, llama a `FUN_00b76de0`
    y pasa `+0x3CC=8`), `FUN_00b738b0` caso 8 devuelve 1 y `FUN_00b77210` devuelve `+0x3CD=3`.
  - El manejador del estado `0x2A` en `FUN_00af82d0` (`0xAF8938`) llama a `FUN_00b77210`: si
    devuelve 2 vuelve al estado 2; si no, lo llama otra vez y si devuelve 3 ejecuta
    `daddiu $s0,$zero,0x2C` (`0xAF896C`), devolviendo el estado **`0x2C`**. Por tanto `0x2C`
    no es una opción de menú aparte: es el estado posterior a **confirmar Adjust Training**.
  - Al entrar en `0x2C`, `FUN_00af8eb0` → `FUN_00b6a0e0` ejecuta `AF4440` (`+8` al grupo de cada
    jugador según la categoría ya escrita en la carta), `B69850` y abre `0x10323`.
- Corroboración con guías de PES6: en las semanas 37–44 de negociaciones aparecen las tres
  opciones *Auto Training* (`+0.02` a todas las cualidades), *Adjust Training Menu*
  (categoría por jugador, `+0.08` a las cualidades del grupo, con *Rest* como categoría) y
  *Full Rest* (sin cambio de cualidades). Encaja con `+2`/`+8` de `AF46E0`/`AF4440`.


### Fatiga y lesiones que aplica el entrenamiento (23/12/2026, Ghidra)

- El campo de fatiga del jugador es el **byte +2** de la ficha que devuelve `FUN_00224520(equipo,
  índice)` (`equipo*0x4D4 + 0x1E4 + índice*0x16 + 0xC` en el bloque de equipo de la ML; el byte +0
  es la categoría de entrenamiento en el nibble alto y el byte +3 son marcas). En los 32 puestos:
  - `0x29` (Auto Training): `FUN_00af8b10` (fase 1, tabla `0xB86D40`) → `FUN_00b69ec0` →
    `FUN_00b68e70`. Si el jugador recibió alguna marca de entrenamiento (alguna de las 23
    diferencias de `iGpffffbb78+0xC` distinta de 0), suma `0x19` (**25**) a `ficha[2]` con tope
    `99`; si no recibió ninguna, lo manda a reposo (`0x94CFE0`) y deja la fatiga resultante.
  - `0x2C` (Adjust Training confirmado): `FUN_00af8b10` → `FUN_00b6a090` → `FUN_00b69030`. Si la
    categoría (nibble alto de `ficha[0]`) es `0` (**Descanso**), limpia los bits 5–7 de `ficha[3]`
    y llama a `FUN_0094CFE0`; si es cualquier otra categoría, `ficha[2] = min(ficha[2]+0x19, 99)`.
  - `0x2B` (Full Rest): `FUN_00af8b10` → `FUN_00b69cf0` → `FUN_00b68d70`. Para los 32 puestos
    pone los bits 5–7 de `ficha[3]` a `7` (`|= 0xE0`) y llama a `FUN_0094CFE0` (reposo).
- `FUN_0094CFE0(equipo, índice)` (reposo/reducción de fatiga): obtiene la ficha, exige
  `FUN_00224D90(equipo,índice) != 0`; si el estado de partido (`0x210DF0`) es 2 y
  `FUN_00AFDD10(id, equipo) == 1`, no aplica nada. Calcula la reducción `s2`: si
  `FUN_00225B20(equipo) == 0`, `random(100) + 0x1E` (30..129); si no, según `FUN_0093DAA0()`
  resultados 0–3 → `99`, 4–5 → `80`, 6 → `70`. Según los bits 5–7 de `ficha[3]`: con `1` divide
  `s2` entre 2, con `2` entre 4, con `3` no reduce (`s2=0`). Finalmente resta `s2` de `ficha[2]`
  con suelo 0.
- Lesiones: `FUN_00b68c90` guarda por jugador la clase de `0x94B400` en `objeto+0x38E0`
  (`1` si da 1, `0` si da 2, `2` en otro caso = sano) y `FUN_00b68940` (solo en `0x29` y
  `0x2C`, no en `0x2B`) recorre los puestos de la plantilla. **Corregido con el binario
  (23/12/2026):** la rama de lesión solo se ejecuta cuando **no hay registro de condición**
  (`idx >= 0x400`), además de fatiga nueva `>= 0x3D` (**61**), `+0x38E0 == 2` (clase 0) y
  categoría de la ficha distinta de **Descanso**. En tal caso pide el primer registro libre
  (`0x94B510`; si no hay, sale de todo el bucle), lanza `random(100)` y le resta 10 o 5 si
  los bits 6–7 del byte `+0x50` de la base del jugador (`0x970870 + 0x1C`, PSP
  `0x8D8C078 + 0x1C`) valen 2 o 1; solo sigue si `random(100) < fatiga - 60` y
  `0x229B70() < 0x2C`. `0x229B70()` devuelve el byte `+4` de la estructura de calendario
  `0x229DF0()` (el contador de semana 1-based que `0x998F40` incrementa; `+3` es el índice
  de semana 0-based), así que las semanas 37–40 dan 10 días (80 %) o 15 (20 %), las semanas
  41–42 dan 10 días, la 43 da 0 y la 44 no puede lesionar. Si la duración es distinta de 0,
  escribe el registro: `+4/+5/+6 = 0x18/4/3`, `+8 = +9 = duración`, id/equipo y el índice en
  `entry+6`; la clase resultante es 1 (producto 10 < 21). El `0x930D90` previo calcula
  `record+8 = producto(10)+5 = 15`, que no supera 15, por lo que **no** pone el bit 4 de
  `card[3]`; luego B68940 sobrescribe `+8/+9` con 10 o 15. Si no se cumple la rama de lesión y
  el jugador tiene registro de condición con `+8 == 0` (`0x930CE0` = 0), `0x94BB70` lo libera
  (id 0, equipo 0xFF, limpia `+4..+6/+8/+9` y reinicia las 4 ranuras). Por eso los registros
  sin cuenta atrás se limpian en cada sesión y la tirada de lesión solo actúa sobre jugadores
  que en esa sesión no tenían registro.
- **Fase 1 (23/12/2026) implementada en `ml_dev.c`:** `pes6_ml_dev` guarda `cat` (0..11) y
  `fatigue` (0..99) y los persiste en el footer `MLD7` (payload `MLP2` en Fase 1, ampliado a
  `MLP3` en Fase 2; lee `MLP1`/`MLP2`/`MLP3`);
  `pes6_ml_dev_train_mask()` porta la tabla `0xB7D4E0` en orden de `attr[]`; `train_adjust` suma
  `+8` al grupo de `cat`; `train_auto` suma `+2` a las 23 cualidades (incluida Portero: `AF46E0`
  no filtra portero) y `+25` de fatiga; `train_adjust_menu` suma `+8` y `+25` salvo **Descanso**,
  que descansa; `train_full_rest` descansa. En Fase 1 `fatigue_rest` aplicaba solo 99 fijo; la
  Fase 4 portó las variantes reales de `0x94CFE0` (ver abajo). Pruebas en
  `tools/ml_dev_test.c` (incluido ida/vuelta MLD7).
- **Fase 2 (23/12/2026) implementada:** el hook automático `offseason_training` se retiró de
  `check_week`. En las semanas **37–44** (una sesión por semana; `train_week` en el header
  `MLP3`, se limpia al cambiar de temporada) los `md_player` de la plantilla exponen `cat` y
  `fatigue`; `pes6_ml_dev_train_action()` aplica:
  - **Auto** (`PES6_ML_TRAIN_ACT_AUTO`): jugadores con `0x94B400 == 0` y `fatigue < 0x23`
    reciben `+2` a las 23 y `+25` de fatiga; el resto descansa.
  - **Ajustar** (`PES6_ML_TRAIN_ACT_ADJUST`): `pes6_ml_dev_train_set_category()` guarda
    `cat` 0..11 por jugador (solo en 37–44 y sin sesión hecha esa semana); al aplicar, los de
    condición 0 suman `+8` a su grupo y `+25` salvo categoría **Descanso**, que descansa; los no
    elegibles descansan.
  - **Descanso** (`PES6_ML_TRAIN_ACT_FULL_REST`): descanso a todos.
  Tras aplicar se reescriben las habilidades en la base viva (`write_stats`) y se guarda el pie
  `MLD7`; la UI (`ml_drawer.c`) añade la pestaña **Entrenamiento** solo si
  `pes6_ml_dev_train_available()` (semanas 37–44), con botones Auto/Ajustar/Descanso, lista de
  la plantilla con categoría y fatiga, rejilla de 12 categorías + Aplicar en modo Ajustar y
  control por mando (X, cruceta, ○) y táctil. Todo rechaza cambios fuera de las semanas 37–44
  o si la sesión de la semana ya se aplicó. `ml_dev_test` cubre reglas, fatiga y MLD7; sintaxis
  host de `ml_dev_game.c`/`ml_drawer.c`/`ml_drawer_game.c` OK.
- **Pendiente en Fase 2:** iconos propios (resuelto en Fase 3), lesiones (`B68940`) y llevar
  fatiga/categoría a la ficha PSP (resuelto en Fase 4; falta comprobarlo en dispositivo).

### Eliminada la pantalla automática tras el partido (23/12/2026)

- La página «PUNTOS DE EXPERIENCIA» que el port abría sola al volver del partido
  (`ml_dev_screen.c`/`ml_dev_screen.h`, estado `pes6_ml_dev_panel*` y `ml_dev_panel_draw`/
  `ml_dev_panel_input` en `runtime/android/main.c`) se eliminó porque era una función
  redundante: los datos del último partido ya están en la pestaña **Resultados** y el detalle de
  cualidades del `ml_drawer` (que lee `pes6_ml_dev_rows`).
- `ml_dev_screen.c/h` borrados de `runtime/android/` y de `android/CMakeLists.txt`; el tipo
  `ml_dev_ui` pasó a `runtime/common/overlay_ui.h` (usado por `ml_drawer.h`/`savemenu.h`).
- En `ml_dev_game.c/h` se quitaron `g_panel`, `g_sel`, `pes6_ml_dev_panel*`,
  `pes6_ml_dev_last_count/id` y el auto-cierre a 900 vblanks; `pes6_ml_dev_rows` queda para el
  drawer. En `android/main.c` se quitaron el dibujo, la entrada y las condiciones de panel.
- Verificación: sin referencias restantes a `ml_dev_screen`/`ml_dev_panel`/`pes6_ml_dev_panel`;
  sintaxis C11 con `-Wall -Wextra` OK en `ml_dev.c`, `ml_drawer.c`, `savemenu.c`, `ml_dev_game.c`
  y `ml_drawer_game.c`; `tools/ml_dev_test` OK.


### Fase 3: iconos propios de entrenamiento mejorados e integrados (23/12/2026)

- Nuevo `runtime/common/ml_train_icons.h`: 12 bitmaps propios de 16×16 en oro para las 12
  categorías en el orden de `0xB7D4E0` (Descanso, Disparo, Regate, Pase, Defensa, Tiro libre,
  Cabezazo, Estabilidad, Velocidad, Resistencia, Portero, Trabajo en equipo). Ya no se usan
  los iconos lineales antiguos del generador no versionado `build/previews/make_preview.py`.
- Generador versionado `tools/ml_train_icons.py` (`--write`, `--check`, `--ascii`,
  `--preview PNG [--help]`): las formas vectoriales viven en el script y regeneran el header;
  `--check` valida que el header sea idéntico. Previa nueva:
  `build/previews/entrenamiento_icons.png`.
- `runtime/common/ml_drawer.c` dibuja los iconos con rectángulos de la interfaz (`train_icon`,
  sin PNG externo ni dependencia de la textura PSP): icono de 16 px en cada celda de la rejilla
  de categorías (2×6, modo Ajustar), icono de 16 px junto a la categoría del jugador elegido y
  vista grande de 28 px en el panel derecho; el resaltado usa oro con icono negro y el resto
  oro sobre negro, igual que los botones del menú. La fila de jugadores sigue mostrando nombre,
  categoría y fatiga, y la rejilla conserva el control por mando y táctil.
- Prueba host nueva `tools/ml_drawer_test.c` (`--help`): cubre pestaña disponible solo en
  semanas de negociaciones, lista de la plantilla, dibujo de iconos (rectángulos), Auto,
  Ajustar (entrada, cambio de categoría por mando y por toque en la rejilla, aplicación y
  bloqueo semanal), Descanso completo y caída a Resultados fuera de negociaciones.
  `.github/workflows/ml-dev-test.yml` compila con `-fsyntax-only` `ml_dev.c`,
  `ml_dev_game.c`, `ml_drawer.c`, `ml_drawer_game.c` y `savemenu.c`, y corre
  `ml_dev_test` y `ml_drawer_test`.
- Verificación local repetida: sin referencias a la antigua pantalla automática; sintaxis
  C11 `-Wall -Wextra -Werror` OK en `ml_dev.c`, `ml_drawer.c`, `savemenu.c`, `ml_dev_game.c`
  y `ml_drawer_game.c`; `ml_dev_test: OK`, `ml_drawer_test: OK`;
  `tools/ml_train_icons.py --check` OK; `git diff --check` limpio.
- Las lesiones (`0xB68940`) y la sincronización con la condición/ficha PSP se implementaron
  en la Fase 4 (ver abajo); falta la prueba en dispositivo y de la APK cuando el usuario lo pida.


### Fase 4: lesiones y sincronización con la condición/ficha PSP (23/12/2026)

- **Ficha PSP (en la entrada de plantilla, `root + 0x4B760 + equipo*0x4D4 + puesto*0x16`):**
  los 4 bytes `+0xC..+0xF` tienen el mismo reparto que la ficha PS2 de `FUN_00224520`:
  `+0` nibble alto = categoría de entrenamiento (`B76DE0` / PSP `0x08F06CF0`, que preserva el
  nibble bajo); `+1` = porcentaje de condición 60..100 (`0x94D930` / PSP `0x08D69A68`:
  si `root+0x4791 == 0` es 100; si no, con fatiga <5 es 100 y con fatiga 5..99 se calcula con
  `0x8820554` sobre el estado `0x089B00F4` y la fórmula `(v*40)/100+60`, donde v es 90..99
  para fatiga 5..9 y para el resto `rand(100-fatiga etc)*30/20` más 70/50/30/10/1); `+2` =
  fatiga 0..99;
  `+3` bits 5–7 = etapa de reposo 0..7 (PSP `0x08D691C0` reduce `fatiga/2` con etapa 1,
  `fatiga/4` con etapa 2 y nada con etapa 3; `0x08D695B0` fija 1/2/3 según si jugó y
  `0x08D69368` limpia la etapa y descansa). El bit 4 de `+3` es la marca de condición
  temporal que PSP `0x08D4F550` pone cuando `record+8 > 15`.
- La PSP trae el **mismo objeto de entrenamiento** que PS2: `0x08F06F38` (equivalente a
  `B77030`: copia `ficha[2]` a `objeto+0x508`, en una rama limpia el nibble alto de la
  ficha) llama a `0x08F06DB8` (equivalente a `B76EB0`: carga la categoría del nibble alto en
  `objeto+0x3D3` y marca `0xC`/`0xD` para las clases 1/2), y `0x08F06CF0` escribe las
  categorías de vuelta (`B76DE0`: categorías >= 12 limpian el nibble alto). La PSP no aplica
  con ello fatiga, lesiones ni desarrollo de cualidades; eso lo aporta el port con las reglas
  PS2.
- **Implementación del port:**
  - `ml_dev.c`: `pes6_ml_dev` añade `rest` (bits 5–7 de la ficha) y el footer `MLD7` pasa a
    payload **`MLP4`** (lee `MLP1`–`MLP4`; `rest` viaja tras `cat`/`fatigue`, 0 si el payload
    es anterior). `pes6_ml_dev_cond_class(c0,c1,c2)` replica las tablas reales de
    `0x94B400`/`0x08D676B8`; `pes6_ml_dev_rng()`/`rng_seed()` portan el xorshift `0x151EA0`;
    `pes6_ml_dev_injury_days(fatiga, bits6-7, semana)` ejecuta la tirada `B68940` con su
    consumo de `random(100)` y la duración 0/10/15. Las funciones de entrenamiento fijan las
    etapas de reposo: Auto/Adjust activos la conservan, los descansos la ponen a 0 y Full
    Rest la pone a 7 (`B68D70`). `pes6_ml_dev_fatigue_rest_variant(r, team_flag, phase)`
    porta las variantes verificadas de `0x94CFE0`/`0x08D691C0`:
    - `0x225B20(equipo)` = PSP `0x8897AA8`: byte `+2` del bloque de equipo
      (`root+0x4B57C+equipo*0x4D4+2`) en `1..0x20` → 1, si no 0.
    - `0x93DAA0()` = PSP `0x8D5A5E0`: 3 salvo modo global `0x08A2F415 == 4`, donde
      `0x226940()` = PSP `0x88987C4` = bits 5..3 de `root+0x4795` (`(byte>>3)&7`).
    - `team_flag == 0`: `rand(0x14)+0x1E` (30..49) con el PRNG PS2 `0x151EA0`; `team_flag ==
      1`: fase 0..3 → 99, 4..5 → 80, 6 → 70, otra (7) → 0. Etapa de reposo 1 divide entre 2,
      etapa 2 entre 4, etapa 3 **no resta ni consume random**; etapa 0/4..7 íntegra; se resta
      de la fatiga con suelo 0. El guard de `0x210DF0==2`/`0xAFDD10` (partido en curso) está
      portado en `rest_blocked()` con PSP `0x888D214()` = palabra `0x08A0C99C` y
      `0x8EA6EA0()` = base `root+0xFF20` (listas en `+0x3960E/+0x39A18`, marcas `+0x39A0E`):
      si coincide el jugador y equipo, se conserva el cambio de etapa pero no se resta fatiga
      ni se actualiza `card[1]` hasta que el partido acabe.
    - `pes6_ml_dev_cond_pct()` y `pes6_ml_dev_psp_rng()` portan `0x08D69A68`/`0x8820554` para
      actualizar `card[1]` tras cada reposo; la semilla del xorshift PSP vive en
      `0x089B00F4` y solo se usa cuando `root+0x4791 != 0` (si es 0, `card[1]=100`).
  - `ml_dev_game.c`: `collect_train_slots()` recorre la plantilla propia en orden de puestos
    de la alineación (como el objeto de entrenamiento PS2/PSP). Al aplicar una sesión lee la
    ficha PSP de cada jugador (categoría, fatiga, etapa), aplica la regla, reescribe la ficha
    (nibble alto de categoría, fatiga, etapa y `card[1]` con `0x08D69A68` cuando hubo reposo)
    y después
    llama a `injury_pass()` para Auto y Adjust: obtiene la clase real con
    `user_cond_class()` (registro `+4/+5/+6`, índice en `entry+6 >> 5` con búsqueda/invalidación
    como `0x94B600`/`0x08D678B8`), libera registros sin cuenta atrás replicando PSP
    `0x08D67E00` (`0x08D4F8F8` + reinicio de las 4 ranuras con `0x08D9F1F0`/`0x08D9F478`) y,
    si procede, crea el registro de lesión con id/equipo, `+4..+6 = 0x18/4/3`, `+8 = +9 =`
    días, índice en `entry+6` y ranuras reiniciadas. El registro y las ranuras se
    leen/escriben en `root+0x49CA4+0x25298` (`0x1A` B) y la ficha en la entrada de plantilla.
  - **Decadencia y recuperación nativas de la PSP (investigado 25/12/2026):** el juego ya
  ejecuta los contadores de condición escritos por el port, por lo que no se duplican en
  `apply_week`:
  - Resultado de partido `0x08D71838` (llamado desde `0x08D59B90`, `0x08D716D8` y
    `leaguecup` `0x08E9B970`): `0x08D672F0(equipo)` recorre los 32 jugadores y llama a
    `0x08D67428`, que resta 5 a `record+8`, recalcula `record+6` con `0x088E10D4`, al llegar
    a 0 limpia el bit 4 de `card[3]`/`0x08D8AED8`, y si `+8 == 0` y `+9 != 0` también resta 5
    a `+9` (clase 0 cuando `+6 == 2`); además `0x08D69750(equipo)` → `0x08D695B0` actualiza la
    etapa de reposo (`card[3]` bits 5–7: 1/2/3 según jugó) y en modos 1/2 `0x08D69368` limpia
    la etapa y descansa.
  - Avance de calendario `0x08D97BF8` (llamado desde `0x08D97C98`, `0x08D98548`,
    `0x08D98F18`), `0x08DB52D8` (`0x08D85B60`, `0x08D98B48`) y `0x08DB0318` llaman a
    `0x08D673E0`, que recorre los 1024 registros con `0x08D67428`; `0x08D97BF8` además llama
    a `0x08D69418` (reinicio de `card[2]`/`card[1]` o descanso de toda la liga).
  - Consecuencia: una lesión escrita por el port (`+4..+6 = 0x18/4/3`, `+8 = +9 =` 10 o 15)
    se cuenta hacia atrás y vuelve a clase 0 sola; el port no debe restar días otra vez.
- **Sincronización con el juego:** al cargar una partida con footer (`psp_savedata_notify`
    kind 0) se marca `g_ficha_push` y la entrada en la Liga Master vuelca los registros del
    footer en las fichas PSP (`ficha_push_all`) una sola vez, migrando también los `MLP1`–3.
    Al guardar el juego (kind 1) se leen las fichas vivas hacia los registros antes de
    reescribir el footer, para no perder la fatiga que la PSP haya recuperado/actualizado por
    su cuenta. La pestaña Entrenamiento lee la ficha viva (`pes6_ml_dev_train_card_get`) y
    `pes6_ml_dev_train_set_category()` escribe la categoría en la ficha al cambiarla. Si al
    volcar el footer la fatiga de la ficha no coincidía, se recalcula también `card[1]`.
- **Pruebas:** `tools/ml_dev_test.c` cubre `MLP4` con `rest`, las etapas de reposo, las
  variantes de recuperación (fases 0–7, `team_flag` 0/1, etapas 1/2/3 y consumo de RNG),
  `pes6_ml_dev_cond_pct`/`psp_rng` (deshabilitado, fatiga 0 y 99, reproducibilidad), las
  clases 0/1/2 con las tablas reales y la tirada de lesión (semilla fija, consumo de RNG en
  semana 44, resultados 0/10/15, semanas 42/43). `tools/ml_drawer_test.c` y
  `ml_train_icons.py --check` siguen en verde; sintaxis C11 `-Wall -Wextra -Werror` OK en
  `ml_dev.c`, `ml_dev_game.c`, `ml_drawer.c`, `ml_drawer_game.c` y `savemenu.c`.
- **Pendiente:** comprobar en dispositivo que las fichas/condición que escribe el port son
  las que muestra y usa la PSP (incluida la recuperación semanal nativa), y la prueba de la
  APK cuando el usuario lo pida.
