# 87 — Cómo arma PES 2021 una finta

> **Unidades de cuadro (resolución de la contradicción 30/60 Hz):** los datos crudos de PES 2021 en
> `data/pes2021_fintas*.json` (`cuadro` de `hit_data`, `cuadros`, `blend_start`) están a **30 Hz**.
> El runtime del port (`runtime/common/rules.c`: `g_moves`, `last`, `exit`, `contact`, `touch`,
> `blend`, `plant`, `settle`, `from`), las tablas privadas `.root/.ball/.foot` y los manifiestos
> `SkillClipSpec` trabajan a **60 Hz**: los cuadros de PES 2021 se multiplican por 2
> (p. ej. `feintrun_doubletouch_3_3_000_y0_in_in_ver21`: toques 10→17 a 30 Hz = 20→34 a 60 Hz).
> Las claves `.mot` van a **30 Hz** nativo en segundos (`motionFps=30`) y se interpolan a 60 Hz; la física
> del balón (`0x140876360`, §12.2) integra a 1/60 s. En este documento lo marcado `(60 Hz)` ya está
> convertido; las tablas de §12.1 son crudas de PES 2021 (30 Hz).

Lectura estática de `PES2021.exe` (PE64, base `0x140000000`) con Ghidra 11.2. Las direcciones valen solo para ese ejecutable. Tablas completas: `data/pes2021_fintas_tablas.md` y `data/pes2021_fintas.json`.

## 1. Cadena de decisión

1. **Pedido**: el mando entrega un grupo de gesto (0..7) o un comando directo (8..0x2B), un lado (pie) y una dirección.
2. **Clase de velocidad** (0..3): `0x1407d9210`.
3. **Sector** (0..17): ángulo relativo al cuerpo, `0x1406eb100`.
4. **Grupo → comando**: `0x1407d8e20`.
5. **Comando → tipo de finta**: tabla `0x1425ec130` (int `[44][2]`, por lado), `0x1407d9f90`, que además cambia el tipo según habilidades.
6. **Tipo + velocidad → grupo de animación**: tabla `0x1425ec290` (u16 `[0x98][4]`), `0x1407d8a70`. `0xBE5` (3045) = sin finta.
7. **Grupo + sector → animación + espejo**: `Animetable.bin`, `0x1406abb30` / `0x1406abd60`.
8. **Sustitución por estilo del jugador**: `0x1406b2080` / `0x1406b3560` (estilo = `0x1406ea7b0`, u32 en +0xE8 de sus datos).
9. **Ritmo de reproducción**: `0x1407d72c0`.

## 2. Clase de velocidad (`0x1407d9210`)

La velocidad sale de `(player+0xAC0)->vt[0x20](…,1)`; los umbrales son del orden de km/h.

| Estado del jugador (`+0xAC8`) | Clase 0 | Clase 1 | Clase 2 | Clase 3 |
|---|---|---|---|---|
| general | ≤ 8,8 o balón a más de 78,75° | > 8,8 | > 19 | — |
| 4 (ya en finta) | ≤ 11 | > 11 | > 19 | — |
| acción 5 | ≤ 12 | > 22 (subcaso 6: 1) | 2 (subcaso 6, > 22) | resto |
| 0x5D | ≤ 8,6 | > 8,6 | > 22 | según acción |

Los subcasos de las acciones 5 y 0x5D dependen de métodos virtuales no identificados; leer la función antes de portarlos.

`0x1407d8a70` puede **bajar** la clase en los tipos 0x35..0x4E: compara lo que avanza la animación con el espacio disponible y prueba con la anterior.

## 3. Sectores

18 sectores. Límites en `0x1425e36c0`: −180, −168, −150,5, −132, −110,5, −80, −60,5, −34, −15,5, 0, 15,5, 34, 60,5, 80, 110,5, 132, 150,5, 168, 180. Índice en `0x1425e3710` (0..17). 8/9 = al frente; 0/17 = atrás. Ángulo canónico de cada sector: `0x1425e3740`.

Según el tipo, `0x1407ddd10` recorta la dirección a un rango permitido (112,5°, 90°, 45°) antes de elegir.

## 4. Grupo de gesto → comando (`0x1407d8e20`)

`rnd` = 0..99 (`0x1406e6bf0`). `hN` = bit N de habilidades (`0x1406ead40`, u64 en +0x40).

| Grupo | Función | Comandos posibles |
|---|---|---|
| 0 | `0x1407d7dc0` | según sector, al azar: s0/17 → 11; s1-2 → {11,1B}; s3-4, sD-E → {11,14,1B,18}; s5-6 → {11,14,1B,1C,18}; sB-C → {11,14,1B,1D,18}; sF-10 → {11,1B}; s7-A → {11,14,18} |
| 1 | `0x1407d80c0` | al azar {9, 8, B, A}; lado al azar |
| 2 | `0x1407dbe90` | 14 (ruleta) o 1B, según h2, h0x26 y clase de velocidad; s0/17 → ninguna; s7-A → 14 |
| 3 / 4 | `0x1407dc3b0` | s5-6: 1C (h1 sin h0x25 y rnd ≤ 80) o {11,1C,1C,11}; sB-C: 1D o {11,1D,1D,11}; resto 11 |
| 5 | `0x1407dbde0` | s1-10 → 18; resto ninguna |
| 6 / 7 | `0x1407dc280` | sin h0 → B; con h0 → {8,A,A,A,9,8,B} al azar |

Filtro final `0x1407d81a0` (grupos 0, 3, 4): en sectores ≥ 5 puede convertir en 0x22 (h1, rnd < 4) o 0x1F (h0x10, rnd < 4).

## 5. Variantes por habilidad (`0x1407d9f90`, tras la tabla)

| Tipo base | Pasa a | Condición |
|---|---|---|
| 0x16 | 0x17 | rival a < 9 (90°) o < 6 (180°) |
| 0x2D / 0x2E | 0x30 / 0x2F, 0x3D / 0x3E, 0x7D / 0x7E | ability 0x34/0x35; h2 + sector |
| 0x35 / 0x36 | 0x4B / 0x4C | atributo 0x65F del jugador |
| 0x49 / 0x4A | 0x4D / 0x4E | atributo 0x65F del jugador |
| 0x37..0x3A | 0x91 / 0x92 | parado, con atributo 0x65F |
| 0x3F / 0x40 (doble toque) | 0x81 / 0x82 | h0x25 |
| 0x3F / 0x40 | **0x83 / 0x84 (suela)** | h0x20 con rival ≤ 4, o h0x25+h0x20+h1 |
| 0x3F / 0x40 | 0x73 / 0x74, 0x77 / 0x78 | h0, h4, h0x10, h0x20 + sector |
| 0x53 / 0x54 | 0x93 / 0x94, 0x51 / 0x52 | estilo 0x11AA o h1 |
| 0x55 / 0x56 | 0x4F / 0x50 | h1 |
| 0x5B / 0x5C (heel lift) | **0x7F / 0x80** | parado o clase 0, y estilo 0x9DA0 o h3+h2+h1 |
| 0x61 / 0x62 | 0x69/0x6A, 99/100, 0x5F/0x60 | estilo, rival ≤ 4, h4, h5, sector |

Los nombres de cada `hN` no se han verificado: deducirlos por las animaciones que desbloquean.

## 6. Comandos principales

| Comando | Tipo (lado 0/1) | Familia de animaciones |
|---|---|---|
| 08 | 37/38 | stepover / scissors in |
| 09, 29, 2A, 2B | 35/36 | scissors |
| 0A | 49/4A | scissors |
| 0B | 39/3A | body feint |
| 11 | 3F/40 | double touch |
| 14 | 2D/2E | roulette |
| 18 | 61/62 | draw open / close |
| 1A | 5B/5C | heel lift / sombrero (arcoíris) |
| 1B | 3B/3C | kick feint / onetime |
| 1C | 53/56 | in-out |
| 1D | 55/54 | out-in |
| 23 | 45/46 | shake foot |
| 24, 25 | 85/86, 89/8A | double touch |
| 26, 27, 28 | 8B/8C, 8D/8E, 8F/90 | dribble / slide |

## 7. Ritmo: cómo se adapta a cada jugador

El juego **no estira el desplazamiento según la velocidad punta**. Cambia de animación por clase de velocidad (§2) y ajusta el ritmo:

```
ritmo = 0,99375 + 0,75 · R(c) · 0,175 + 0,1 · a²
a     = limitar((h - 40) / 59, 0, 1)
```

- `h` = atributo 0x17 del jugador (`0x1406e6660`). Si el valor de `0x140a581c0` baja de 0x15 (parece el cansancio), se resta `0x14 - valor`.
- `R(c)` = tabla `0x1425e3790` (31 valores, 1,0 → 0,0), índice `30·limitar((c − 0,9166)/0,1667, 0, 1)`. `c` = float en `player+0xA08 → +0xF0 → +0xC0`; no identificado.
- Tipos 0x91/0x92: 0,6 en vez de 0,75. Tipos 0x6D/0x6E: ritmo = 1.
- 0x35/0x36 con h0, o 0x3B/0x3C con h0x26: +0,025. 0x3B/0x3C sin h0x26: −0,05.

El ritmo se guarda en `Feint+0x30` y divide la duración restante (`0x1407d2630`).

## 8. Formatos

**`Animetable.bin`** (dt13, `common/anime/AnimeTable/bin/`): u32 `[3045][18]`. Bits 0-12 = id de animación + 1 (0 = ninguna); bit 13 = espejo. Cargador: `0x1406aa440`.

**`Animation.bin`** (`common/anime/Mbinfo/bin/`): registros de 36 bytes. u32 0, bits 0-12 = id usado por `Animetable`; float +8 / +12 = `root_pos_blend_z` / `x`. Las claves de `anim_infos.json` **no** son ese id: se cruzan por esos dos floats.

## 9. Clases (RTTI conservado)

| Clase | vtable / funciones |
|---|---|
| `match::anime::action::Feint` | `0x1407df500`, `d79a0` (update), `d7860`, `d74a0`, `d6da0` (ajuste hacia balón), `e06d0`, `dd700` (inicio), `dcae0` (puede cancelar), `e11b0`, `dc7c0` (contacto) |
| `match::player::ActionFeint` | `0x140920ec0`, `0x140514dc0`, `0x14094ea20` |
| `match::pad::ThinkUnitFeint` (CPU) | `0x1408aedb0`, `0x1408b5020`, `0x1408af370` |
| Selector principal | `0x1407ddd10` |

## 10. Comparado con el port

- El "salto seco" usado (5731, `feint_doubletouch_0_3_000_sole`) es el tipo 0x84 **parado**. En carrera el juego usa el grupo 1049 (`feintrun_doubletouch_3_3_000_sole`).
- La croqueta en carrera (in_in) es el tipo 0x81/0x82, clases 1-2.
- El port aplica el ritmo de §7 a sus fintas (2026-12-23): `h` = Velocidad de regate (decisión del usuario), `c` = estatura / 180 (en PES 2021 es la escala del hueso `root_main`, `0x141eb5977` → `jugador+0xA00`, limitada a 0,9166…1,0833; PES 6 no la tiene). Sin la resta por cansancio. Se escribe en la velocidad de la animación (`+0x28`). La sustitución por estilo sigue sin aplicar.

## 11. Mando: qué hace cada finta

Los comandos 0..43 son los `FEINT_KIND_*` de `constant_match.bin` > `feintCommand.o` (dt18); los
grupos 0..7 de §4 son `AUTO`, `AUTO_PULL`, `SEMIAUTO_FRONT/LEFT/RIGHT/BACK/LEFT_PULL/RIGHT_PULL`.
Tabla completa: `data/pes2021_fintas_mando.md`. Lee la tabla `0x1408a9e80`.

- Doble toque: stick derecho **mantenido** hacia un lado del cuerpo (90 ± 25), sin R2.
- Heel lift (arcoíris): doble toque de R3, o R3 + stick izquierdo + R3.
- Ruleta: R2 + giro del stick derecho.
- El "salto seco" no tiene combinación propia: es la variante de suela del doble toque (§5).

## 12. Balón

Cada animación trae sus toques (`hit_data`): cuadro, hueso, posición del balón (cm; y = altura) y
desplazamiento respecto al hueso. Datos de las fintas en `data/pes2021_fintas_balon.json`.
En el juego (`0x1407dc7c0`) el toque es válido solo si el balón real está cerca de
hueso + desplazamiento (radio por método virtual `+0xB0`); por eso un rival puede quitarlo.

### 12.1 Cómo se mueve el balón entre toques

Lectura estática del descompilado. No hay una velocidad fija por toque: el código arma una orden con
**destino + cuadros** (más factor de fuerza en el último).

| Toque | Función (animación de 2+ toques: `0x1407d29a0`) | Orden |
|---|---|---|
| Primero | `0x1407df840` (`0x1407df5e0` en 5B/5C/7F/80) | destino = balón actual + vector de `0x1406ea5a0` girado al ángulo de la finta; cuadros = (cuadro del toque siguiente − actual) / ritmo (×1,5 en 85/86) |
| Intermedios | `0x1406ef970` | igual; en 5B/5C/7F/80 velocidad directa (abajo) |
| Último | bloque final de `0x1407d29a0` / `0x1407dfac0` | orden al regate (`0x1407bd430`): velocidad del jugador (mínimo 0,56), ángulo, destino, factor |

- Factor del último toque: base por finta + `(99 − habilidad 0x18) × 0,004` + azar
  `rand(n + (99 − hab)/2) / 100`; el ángulo puede desviarse al azar.
  En el doble toque (81–84) la base de `0x1407d29a0` es 0,6 / 1,0 / 1,1 / 1,3 según `jugador+0x245f`
  (campo sin identificar) y la velocidad (corte 0,7); n = 20.
- `0x1407bd430`: distancia = largo de vectores de la animación de regate × factor;
  cuadros = base por habilidad 0x2B + cuadros que le quedan a la animación / ritmo.
- Taco (5B/5C/7F/80), toque intermedio: vector (0; 19008; 5184) / (3600 × cuadros por segundo) × escala
  del jugador (`+0x3b18`), girado al ángulo: a 60 cuadros, 5,28 m/s hacia arriba y 1,44 m/s al frente
  con escala 1.

#### Vector entre toques (`0x1406ea5a0` → `0x143fb5e20`, leído con Ghidra)

El cuerpo está en la sección `.impdata` (importar además esa zona); descompila sin desproteger nada.

```
si toque < número_de_toques − 1:
    v = (balón[toque+1] − balón[toque]) × 0,01            (cm → m)
    v ×= escala del jugador (+0x3b18), limitada a 0,9166 … 1,0833
si espejo: v.x = −v.x
```

`balón[i]` es la posición del balón del toque i (`0x1406aff90`). Doble toque, escala 1, con los datos de
`data/pes2021_fintas_balon.json` (x lateral, z al frente):

| Variante | Cuadros de los toques (PES 2021, 30 Hz) | 60 Hz (port) | Desplazamiento (cm) | Distancia |
|---|---|---|---|---|
| En carrera | 10 → 17 | 20 → 34 | x 114,30; z 116,52 | 163,2 cm |
| Salto seco | 10 → 22 | 20 → 44 | x 165,50; z 38,18 | 169,9 cm |

### 12.2 Del último toque a la velocidad del balón (leído con Ghidra)

`0x1407bd430` escribe la orden (`jugador+0x25c8`). Campos: `+0x20` destino, `+0x58` subtipo (0),
`+0x5c` ángulo, `+0x64` cuadros. Comando de balón de tipo 6. Despacho `0x140865d70`: subtipo 0 y
tipo ≠ 2 → `0x140868500`.

- θ = `+0x5c` limitado a ±87°. N = `+0x64` (mínimo 1). D = distancia horizontal balón → destino.
- Velocidad horizontal s por cuadro: bisección (10 vueltas) entre D/N y 3·D/N; si D/N < 5 km/h el
  mínimo es 0.
- Velocidad vertical = `tanf`(θ)·s (`0x1415a17d4` es la importación `tanf`).
- En cada vuelta simula N cuadros con la física del balón (`0x140876360`) y compara lo recorrido
  con D (tolerancia 0,01).
- `+0x6c` distinto de 0 sustituye la vertical por `tanf`(`+0x6c`)·3,5/30; en las fintas vale 0
  (bandera `+0x29` de la orden de regate = 0).
- Base de θ: 5B/5C 45° (55° si el id de `plVar35->vt[0x18]` es 0xFA4), 7F/80 56°, más azar.
- Aire (`0x140874470`), m/s y s: a = (0; −9,80665; 0) y, solo si la velocidad horizontal
  h > √7,716 (10 km/h): a += k·v + m·(v × ω con los signos de abajo).
  - k = −0,5 · airRegistNormal · 1,293 · 0,0371105 · e; con A = dragSpeedMax y B = dragSpeedMin
    en m/s: e = h si h ≤ B; 2B − h si B < h ≤ A; h + 2(B − A) si h > A.
  - m = min(h; 23,6111) · magnusRate · π² · 0,0118126 · 0,108686.
  - ax += (vz·ωy − vy·ωz)·m; ay += (vx·ωz − vz·ωx)·m; az += (vy·ωx − vx·ωy)·m.
- Integración (`0x140876360`) a 1/60 s: v += a·dt; p += v·dt. Radio del balón 0,108686. En el aire
  el giro no cambia.
- Coeficientes (`constant_match.bin` > `ball.o`, copiados como en `0x141e73720`):
  airRegistNormal 1,0; dragSpeedMax 96,995 km/h; dragSpeedMin 56,9956 km/h; magnusRate 0,035.
- Giro inicial (`0x14086c100`): para comando tipo 6, ω = 2,0 vueltas/s (dato `0x238`) alrededor del
  eje horizontal perpendicular al lanzamiento, en el sentido que hace bajar el balón; se sustituye
  solo si la orden trae `+0xd8` (no verificado que la finta lo deje en 0). El giro lateral solo
  desvía y la bisección lo compensa.
- Falta para dar alturas en metros: D y N de cada jugada (salen de los vectores de la animación de
  regate × factor y de la habilidad 0x2B, `0x1407bd430`).

## 13. Mando: cómo se leen los pasos

`0x140a5f5b0` recorre los pasos del último al primero sobre el historial de entrada
(`0x140a64790(historial, i)`; i = 0 es lo más reciente). Cada paso trae un mínimo y un máximo de
cuadros (bytes `+5` y `+6`; máximo 255 = sin tope).

| Tipo | Función | Comprueba |
|---|---|---|
| 0 | `0x140a5de40` | mantenido entre mínimo y máximo cuadros |
| 1, 4 | `0x140a5d470`, `0x140a5d550` | cambio: activo en i y no en i+1 (pulsado) |
| 2, 5 | `0x140a5e700`, `0x140a5e7e0` | cambio: activo en i+1 y no en i (soltado) |
| 3 | `0x140a5df10` | primer cuadro que cumple, tras mínimo–máximo cuadros |
| 9 + 10/11 | `0x140a5f9c0` | giro de stick: 10/11 = sentido; umbral de inclinación 0,7; tolerancia 22,5° |

Los tipos con byte `+8` distinto de 0 usan una segunda tabla (`0x1434a2dc0`), no leída.

## 13.1 Sin verificar

- D y N numéricos por jugada (12.2) y el valor de `+0xd8` en la orden.
- Qué número de tipo corresponde a cada nombre `COMMAND_*` y cómo se pasa `tiempo` (s) a cuadros
  (cargador `0x1408a9e80`).
- La lógica de la CPU (`ThinkUnitFeint`).

## 14. Repetir

```sh
python3 -I tools/pes2021_fintas.py PES2021.exe Animetable.bin Animation.bin anim_infos.json docs/data
python3 -I tools/pes2021_fintas_mando.py constant_match.bin anim_infos.json docs/data/pes2021_fintas.json docs/data
```

Ghidra: importar `.trace`, `.rdata`, `.data` y `.pdata` como binario crudo en `0x140001000` (`x86:LE:64:default`, `-noanalysis`) y decompilar por dirección; el análisis completo no hace falta.

### 14.1 Código fuera de `.trace` (`.impdata`)

Si el descompilado muestra `thunk_EXT_FUN_…` / `halt_baddata`, el cuerpo no está protegido sin remedio:
suele estar en `.impdata`, que no se importa. Basta recortar de `PES2021.exe` una ventana de 16 MiB
alrededor de la dirección y añadirla antes de decompilar (`analyzeHeadless … -readOnly -preScript`):

```python
# Jython (Ghidra): BASE = dirección virtual del recorte, ventana.bin = el recorte
from java.io import FileInputStream
import os
m = currentProgram.getMemory()
b = m.createInitializedBlock('imp', toAddr(BASE), FileInputStream('ventana.bin'),
                             os.path.getsize('ventana.bin'), monitor, False)
b.setExecute(True)
```

Solo se lee; no se modifica ni se desprotege el ejecutable.

## Repetición: cada finta tiene su número de animación

- El visor de repetición guarda por jugador e instante el número de animación (`anim+0x30`) y el cuadro (`+0x38`). Con un número
  prestado (`0x367`, devuelto al terminar) la repetición dibujaba la animación original.
- Ahora cada clip ocupa un número vacío de la tabla del juego (`0x5A0` + fila de `g_moves`; `0x59A..0x5C9` están a cero). Se vuelven
  a poner en cada paso, con los cuatro clips cargados; su entrada `+4` es la del `0x367`.
- (28/12/2026) Solo están puestos en juego (fase 4/1) y en repeticiones (`PES6_REPLAY_ON`); en las escenas se devuelven a cero, y
  nunca se escribe sobre un número ocupado. Antes, en una tarjeta, jugadores y árbitro podían reproducir los clips de las fintas.
  Sin probar en una tarjeta.
- Probado en escritorio (arcoíris): adelante y atrás en el visor, cuadros 1..52. Sin probar: repeticiones guardadas vistas desde el menú.

## Variantes del comando arcoíris (0x1A)

Fuente: tabla tipo→grupo `0x1425ec290` y `Animetable.bin` de PES 2021. Las guías públicas solo citan "R3 dos veces".
Sectores: 8/9 = stick al frente (±15,5°); 0/17 = atrás (±12°). Los demás no dan animación. 5C y 80 son las versiones en espejo.

| Situación | Stick | Animación | Es arcoíris |
|---|---|---|---|
| Parado, 5B/5C | frente | `feint_heellift_0_3_000` | sí (taco) |
| Parado, 7F/80 | frente | `feint_rainbowflick_0_3_000_y0_ver20` | sí |
| En carrera (clases 1 y 2) | frente | `feintrun_heellift_3_3_000` | sí (taco) |
| Parado (clase 0) | atrás | `feint_sombreroflick_meialua_0_3_180_y0_instep_ver23` | no (sombrero atrás) |

7F/80: parado o clase 0, y estilo 0x9DA0 o habilidades h3+h2+h1. Clase 0: ≤ 8,8 km/h o balón a más de 78,75°.

## Parado con el balón: cómo lo sabe el juego (PSP)

Parado, el juego no marca poseedor (`0x08A2F618` = 0). El manejador `chara_act_00_idle` (`0x08EE5028`, leído con
Ghidra) usa el subestado `+0x18`: `2` = "quieto sobre el balón" (se entra si es el último que lo tocó y se sale cuando
deja de serlo), `1` = quieto sin balón. Con el balón a ras de suelo pone la animación `0x19`. El port usa esa misma
condición (`flick_standing_holder`): estado `0x00`, subestado `2`, animación `0x19` y último toque suyo.

`game.ovl` en Ghidra: binario MIPS little-endian cargado en `0x08D4E880`.

## Arranque de la finta (sin esperar toque)

PES 2021 la arranca en el cuadro de la orden (`0x1407dd700` → `0x1407ddd10`). Exige que la acción
actual lo permita (`0x1406edc10`, acción 0x12) y que la distancia horizontal entre el jugador y el
balón previsto a 20 cuadros de 1/60 s (+1) no pase de 4 m (`dx² + dz² ≤ 16`; el 20 es la rama de una
orden nueva, `param_4+0xf0 < 1`). El port aplica lo mismo sobre la trayectoria predicha del juego
(balón `+0x47C` / `+0xB7C`) y `flick_hold` lleva el balón desde donde está hasta el contacto.
El permiso por estado es el del port (0x02, 0x13, 0x19 y parado con el balón). Doble R3: 0,4 s.
El lado del clip (espejo) de los arcoíris sale del pie hábil, como en PES 2021 (`0x1407d9f90`: el comando 0x1A da el tipo 5B, o 5C en espejo si el atributo 0x34 vale 1; que 0x34 es el pie lo confirmó el usuario). En PES 6: bit 0 de ficha `+0x68` (base `+0x34`), 1 = zurdo.

Con R1 mantenido el manejador del estado 0x40 adelanta el balón y abandona la finta; mientras dura,
la finta no ve R1.

- Ángulo de salida (especial y sombrero atrás): el signo sigue al recorrido `.root` del clip (especial -14.42, atrás +175.12 en la tabla del port). El balón sale en ese rumbo (balón +0x58); el toque del juego lo desviaba. Con el balón parado.

- Sombrero atrás: a los 8 pasos de protección (balón +0x67) el balón seguía sobre el jugador y lo golpeaba (estado 0x18, cuadro 59). La protección dura ahora hasta la salida del clip; comprobado hasta el cuadro 112.
- Ritmo (§7): sin aplicar; falta identificar el atributo 0x17 y el dato `c`.

## Sombrero atrás (`feint_sombreroflick_meialua_0_3_180`, id 9910)

- Toques en los cuadros 15 (balón z 51,8 cm, y 11,6) y 25 (z 140,5, y 69,5), `blend_start` 56 y fin 66: todos crudos de PES 2021 a 30 Hz (60 Hz: 30, 50, 112 y 132). Giro de 180° entre 28 y 45; `end_move_angle` -175,1; recorrido final z -3,1 m, x 0,59 m.
- El port aún da al último toque la altura del arcoíris en carrera y su caída 1,2 m por delante: no son de esta jugada.
- Último toque en PES 2021 (`0x1407d29a0` -> `0x1407bd430`): ángulo, distancia (vectores de la animación de regate x factor por atributo 0x18 y azar) y cuadros (atributos y lo que queda de animación). Rama 5B/5C: base 45°. Falta confirmar que esta variante usa 5B/5C y extraer los vectores de regate.

- Comando en el port (decisión del usuario, 2026-12-23): L2 + stick derecho hacia la espalda del jugador (sector de 45° opuesto a donde mira). Vale mientras se mantenga, hasta que arranca la jugada; después el stick vuelve al centro. En PES 2021 es R3 dos veces con el stick atrás. R2 no sirve: mantenerlo parado gira al jugador (animación 283).
- Altura del sombrero atrás: se toma la de la fuente anclada en el primer cuadro (tobillo a 37 sobre el suelo) y solo se sube el cuadro donde quedaría bajo el suelo. Antes todo el clip subía por un solo cuadro y el jugador se elevaba unos 22 cm al arrancar.
- La misma regla de altura aplicada al especial (`arcoiris_flick`): arrancaba con el tobillo 54 por encima del suelo.
- 01/01/2027: **anclaje al suelo en las 14 fintas** (decision del usuario): el clip PES 2021 de
  `feintrun_heellift_3_3_000` no trae altura vertical de raiz (solo pliega las piernas, pies a
  ~0,7 m); en `tools/ps2/feints_build.py` se baja la raiz por cuadro para que el `min_y` de la
  malla de las botas P6M quede en `floor_y`, sin salto artificial. El `.hit` compensa en vertical
  la bajada para mantener la elevacion del balon en el toque/launch final.
- Sombrero atrás, primer toque (§12.1): el balón ya no se arrastra; recibe en el primer toque un impulso con la física del port (ver abajo; antes del toque, ver la excepción). El último toque sigue con el vuelo del arcoíris en carrera.
- Sin ajuste del jugador al balón: `0x1407d6da0` solo lo hace en los tipos 0xC, 31/32, 43/44, 47/48, 5D/5E, 67/68 y 6B..72, no en 5B/5C/7F/80. El balón queda quieto hasta el primer toque (`0x1407df5e0`) y recibe destino = balón actual + (balón del toque 2 − balón del toque 1), en (cuadro 2 − cuadro 1) / ritmo.
- **Segundo toque (corregido 2026-12-24):** las claves de `.ball` son relativas a la raíz, así que el vector entre toques debe sumar el avance de la raíz entre ellos (`.root`, 45,6 unidades de juego ≈ 18 cm hacia delante y 20,8 ≈ 8 cm de lado en la prueba). El port lo omitía y el balón quedaba corto. Medido en el cuadro 50: a 9 mm del punto del toque, altura 0,642 m (clave 0,640). Probado solo parado y con jugador diestro.

### Sombrero atrás: ¿en carrera? (verificado)

- La animación solo está en los grupos 1083-1086, y solo en la clase 0 de los tipos 5B/5C/7F/80. Las clases 1 y 2 no tienen sector atrás.
- Clase 0 (`0x1407d9210`): velocidad ≤ 8,8 km/h o balón a más de 78,75°. Excepciones: acción en curso 4 (finta) ≤ 11; acción 5 ≤ 12. La acción 5 es `SlideDribble` (RTTI), no el regate normal.
- Las ramas de la acción 5 usan atributos del jugador; el caso general no.
- Último toque (`0x1407d29a0` -> `0x1407bd430`), sin portar. El `0xFA4` que se compara en la rama 5B/5C es la animación 4004, el sombrero atrás (no un jugador): ángulo base 55° y fuerza 1,4; las demás 5B/5C, 45° y 1,2. 7F/80: 56° y 1,2.
  - Dos tiradas con probabilidad = atributo 0x18 (+10 con la habilidad de bit 3, entre 40 y 99). Si pasan: fuerza = base + (99 − atr) × 0,004 ± azar; ángulo ± azar. Si falla una: fuerza 1,0, ángulo base 65/70° (55/70° en 7F/80) y dirección girada 180°.
  - Distancia: vector de la animación de regate (0x353 con velocidad < 0,71; 0x381 si no) × fuerza. Cuadros: `0x1407b4a60`/`0x1407b6080` (atributos 0x2B, 0x17, 0x19, fatiga) y lo que queda de animación / ritmo.
  - Falta: qué atributo es 0x17, 0x18, 0x19 y 0x2B (índice en el registro del jugador, +0x70) para convertirlos a PES 6.

### Atributos y habilidad del último toque (identificados a 2026-12-23)

- Habilidad de bit 3 (registro +0x40): Sombrero. Fuente: wiki Rigged, "PES2021 Engine Research" (verificado allí editando habilidades).
- Atributo 0x17: Dribbling; 0x2B: Acceleration. Misma fuente (comprobado con Super-sub).
- Tablas de Super-sub en el exe (`0x142632db0`): índices 0x14-0x2D con su multiplicador; quedan fuera 0x19, 0x1F (Tight Possession y Aggression, sin saber cuál es cuál) y 0x26 (condición).
- 0x18: uno de los técnicos (×1,048: 0x17, 0x18, 0x1A-0x1E, 0x20, 0x21). Sin identificar.
- Distancia: animación de regate `dribblerun_3_3_000_mid_out_ver2` (grupo 0x353, sector 9, id 590).
- 0x19: Tight Possession; 0x1F: Aggression (wiki Rigged, sección Super-sub).
- 0x18 sigue sin confirmar. La wiki lista por nombre (no por índice) el grupo técnico. La tabla `BALL_CONTROL`/`DRIBBLE` del exe (`0x14344c7f8`) es de estadísticas, no el orden del registro.

### 0x18 = Ball Control (identificado por uso en el exe, 2026-12-23)

Lectores de cada índice (getter `0x1406e6660`, clase dueña por RTTI, siguiendo los fragmentos de `.pdata`):
- 0x18: solo `action::Trap` (`0x14079f660`, `0x140862530`) y `action::Feint` (`0x1407d29a0`, `0x1407d7ba0`, `0x1407dfac0`).
- 0x1B/0x1C/0x1D: `action::Kick`; 0x1E: `Block`/`Sliding`/`Tackle` (Ball Winning); 0x20: `FreeKick`/`CornerKick` (Place Kicking); 0x17: `Dribble` (Dribbling).
- Control y finta es el papel de Ball Control; no hay etiqueta con el nombre en el exe.

## Conversión de habilidades (decisión del usuario, 2026-12-23)

Toda finta que en PES 2021 use **Ball Control** (atributo 0x18) usará **Técnica** en PES 6. PES 6 no tiene Ball Control; es una equivalencia del port, no algo leído de los juegos.

## Sombrero atrás: datos para portar el último toque (2026-12-23, sin portar)

PES 2021:
- Sorteo: dos tiradas seguidas con probabilidad p = Ball Control; con la habilidad Sombrero, +10 (límite 40..99). Sin umbral.
- Ritmo: a = avg(Aceleración, Tight Possession) (división entera); f = (a − 40) / 59 en 0..1; ritmo = 0,95 + 0,2·f². El cansancio resta a ambos. Dribbling se calcula y se descarta en este toque.
- Variante 7F/80 (Técnica ≥ 90): factor base 1,2, ángulo 56°.
- Corroborado el 01/01/2027 contra `/storage/emulated/0/pes21` (PES2021.exe + dt13/dt18): tablas, mando, hit_data y anim_infos coinciden byte a byte con `data/pes2021_fintas*.json`; anims validadas: 1141 = 0x5B/5C clase 0 frente, 1183 = 0x7F/80 clase 0 frente, 989 = clases 1/2; 4004 = atrás. Detalle de decodificadores gani con Ghidra y discrepancias de `.mot`/escala raíz en `docs/95-fintas-skillclip.md` §21.

Portado (decisión del usuario, 2026-12-23): `flick_sombrero` en `runtime/common/rules.c`.

- Requisitos (decisión del usuario): sombrero atrás, Precisión de regate y Técnica ≥ 75; arcoíris, Precisión de regate, Velocidad de regate y Técnica ≥ 80, con la especial (rainbowflick, parado) desde Técnica 90. Sin lista de jugadores.
- Sombrero: Técnica 75..79: siempre falla (rama de la primera tirada). 80..89: siempre sale, variante normal. ≥ 90: siempre sale, variante 7F/80. El port no sortea el resultado (decisión del usuario).
- El mismo último toque (misma distancia: animación 590, a balón parado) lo usan los dos arcoíris parados: normal factor 1,2 y 45°, especial (rainbowflick) 1,2 y 56°. El arcoíris en carrera (`feintrun_heellift_3_3_000`: golpes 20 y 30, `blend_start` 38 y salida 52 a 60 Hz; crudos 10, 15, 19 y 26 a 30 Hz; recorrido tras el golpe −5,6 / 41,7 cm) usa el mismo último toque (1,2 y 45°) y el mismo regate 590, con R1 o sin él: la rama 5B/5C/7F/80 de `0x1407d29a0` pasa a `0x1407bd430` la velocidad fija 0,55. Con el de esprint 4286 (probado antes) el balón caía a unos 20 m en vez de 11. El giro del balón es el de PES 2021 (2 vueltas/s, `0x14086c100`). Protección del balón (`+0x67`) hasta que la predicción del juego (224 pasos) lo pone de nuevo en el césped: con solo N, el cuerpo o la carrera del jugador lo alcanzaban al bajar (7226 → 11774 de velocidad). El arcoíris parado reproduce ahora el clip entero (salida en el cuadro 62 a 60 Hz, antes 44): con el corte, el jugador volvía a jugar el balón antes de que lo sobrepasara.
- El ruido de ángulo y fuerza es el de PES 2021, con la Técnica; el azar es `rand_below` del juego.
- Distancia: animación 590 (raíz final − raíz en el toque, balón en el toque, largo × factor). Vuelo: física del port, con el ángulo de PES 2021.
- Altura: PES 2021 usa escala = cm / 180 (`0x1406eb210`); en PES 6, ficha de la base `+0x58 & 0x3F` + 148. La escala entera va al balón en el toque; la limitada a 0,9166..1,0833, al resto.
- Variante 7F/80 con Técnica ≥ 90 (decisión del usuario; ahí siempre sale): factor base 1,2, ángulo 56° (sus ángulos de falla, 55° / 70°, no se dan).
- Sin aplicar: ritmo y cansancio (el cansancio solo resta en el ritmo; el ritmo fija el tiempo al siguiente toque, que aquí sale de la física).

Falta comparar con PES 2021 en marcha la dirección del balón cuando falla (180° según el decompilado).

## Fórmula del último toque (heel lift parado y sombrero atrás), 2026-12-23

**La fórmula puede variar según la finta** (tipo de toque, animación, clase de velocidad). Antes de portar otra, leer su rama en `0x1407d29a0` y sus campos; no copiar estos números.

Aplica a los comandos 5B/5C y 7F/80 (`0x1407d29a0` -> `0x1407bd430` -> solucionador `0x140868500`).

1. **Destino** = raíz del jugador en el contacto
   + recorrido de la **propia finta** desde su último toque hasta su fin (`0x1406e8790`)
   + balón contra la raíz de la animación de regate en su acierto (`0x1406e8b70`)
   + L × factor, con L = |e| − (|e| − |a|) × 0,0625 × 5 (e: balón desde el origen, `0x1406e8cc0`; a: balón contra la raíz). Regate clase 1: 590; ×0,8 solo en la clase 0 (velocidad < 0,55).
2. **D** = distancia horizontal balón -> destino.
3. **Cuadros N** = acierto del regate / (0,95 + 0,2·a²) + (`blend_start` de la finta − su último toque) / ritmo. a = clamp((h−40)/59), h = media de Aceleración y Tight Possession (port: precisión de regate).
4. **Ángulo θ y factor**: base por comando y animación (5B/5C 45° y 1,2; sombrero atrás 4004: 55° y 1,4; 7F/80: 56° y 1,2), más atributo y azar.
5. **Velocidad**: s horizontal tal que en N cuadros recorra D (10 bisecciones entre D/N y 3·D/N); vertical = tanf(θ)·s.

| Finta | último toque / `blend_start` (60 Hz) | recorrido restante x, z (cm) |
|---|---|---|
| heel lift parado | 34 / 44 | −5,4 / 41,9 |
| rainbowflick parado | 28 / 56 | −64,2 / 69,5 |
| sombrero atrás | 50 / 112 | 47,3 / −189,7 |

Errores ya cometidos, no repetir:
- Ajustar s para que el balón **caiga** a D (ignora N).
- Usar `end_frame` como duración: `0x1406af620` lee `blend_start` (bits 10..19 de la cabecera en `Animation.bin`).
- Sumar el recorrido de la animación de regate (590) en lugar del de la finta.
- Predecir con `0x088EEF54` sin pasar en `a0` el número de pasos (máximo 224).

Pendiente: toque de taco intermedio (PES 2021: 5,28 m/s arriba, 1,44 m/s al frente; el port lleva el balón en el pie), prueba en partido de la especial. La vertical usa la gravedad y rozamiento del port.

## Último toque de la croqueta (81–84), leído y portado el 2026-12-23

- Factor base según el sector de la finta (`jugador+0x245f`, 0..17; `0x1407d29a0`): de lado (4 o 13, con el espejo de su lado) 1,0; diagonal adelante (5..12) 1,3, o 1,1 si el valor `+0x5e4` ≥ 0,7. Hay una rama 0,6 para espejo contrario al lado.
- Factor = base + (99 − habilidad 0x18) × 0,004 + rand((99 − hab)/2 + 20) / 100. Ángulo = 8° + rand(8). Ambos sin signo al azar.
- Recorrido y cuadros: la misma estructura que en el heel lift, con los datos de cada clip (`blend_start` 32, 35 y 37 para carrera, 45° y suela).

- `+0x5e4` (velocidad del mando, `0x1409f4580`): 1,0 si `+0x58==7 && +0x5c==4`; si no, tabla `0x1434a2e10[tipo][nivel]`.
  Niveles 0..4: tipo 0 = 0 / 0,30 / 0,30 / 0,60 / 1,0; tipo 1 (por defecto) = 0 / 0,15 / 0,30 / 0,60 / 1,0;
  tipo 2 = 0 / 0,15 / 0,30 / 0,51 / 0,51.
- Nivel (`0x140a76020`): según la velocidad pedida, umbrales 0,05 / 8 / 13,5 / 22. Solo el nivel 4 (esprint) pasa de 0,7.
- Portado (`flick_dt_touch`): factor 1,3 (1,1 con R1), regate 590, o la animación 4286 con R1
  (golpe en el cuadro 10 a 30 Hz = 20 a 60 Hz: raíz −7,992 / 236,401, balón −17,161 / 296,08; registro 4269 de `HitData.bin`).
- Clips (blend_start a 60 Hz; recorrido tras el último golpe en cm, x/z): recta 64, 43,1/243,8;
  en ángulo 70, 145,5/117,1; salto seco 74, 53,5/153,5.
- Salida (`flick_regate_start`): la finta mueve al jugador escribiendo su posición y la velocidad del juego
  (`jugador+0x1C`, unidades x 256 por paso) no cambiaba. Al salir va al ritmo del regate con el que cuenta el
  cálculo (raíz de 590 o 4286 en su golpe / n1 pasos) durante lo que queda hasta `blend_start` más n1 pasos, o
  hasta que deje de estar libre o el balón sea de otro. Medido en la croqueta: 3,89 m a los 44 cuadros (cálculo
  3,92) y el balón ≈1 m por delante. El arcoíris en carrera conserva la velocidad de su carrera.
- Pendiente: la variante en ángulo se cortó al empezar en la prueba automática, igual que antes de este cambio.

## Lista para portar cualquier finta (errores que no repetir)

1. **Movimiento del jugador y velocidad del juego son cosas distintas.** Si la finta mueve al jugador escribiendo
   su posición (`jugador+0xE0/0xE8`), `jugador+0x1C` no cambia. Desde parado queda en 0 y al soltar se frena: el
   balón (croqueta) acababa ≈1 m lejos del sitio calculado.
2. **La salida usa el mismo ritmo con el que se calculó el balón.** No tomar la velocidad del final del clip y
   dejar que el juego acelere: el jugador llegaba a 7,3 m/s y alcanzaba el balón antes de tiempo. Se mantiene
   raíz del regate en su golpe / n1 (590, o 4286 con R1) hasta el siguiente toque (`flick_regate_start`).
3. **Finta en carrera:** conserva la velocidad de su carrera (no aplicar el punto 2).
4. **Que el jugador conserve el balón no es el criterio.** El rival tiene que poder robarlo o interrumpir.
5. **Medir, no mirar solo el vídeo:** registrar temporalmente distancia del jugador, `+0x1C`, hueco al balón,
   último toque y estado; comparar el alcance medido con el de `[flick] sent` y quitar la traza.
6. **Comprobar que el binario es nuevo:** si la compilación falla, la prueba corre con el anterior y engaña.
7. **El juego lee siempre el mando; lo que se le responde es que el jugador está haciendo una finta.** La rutina de
   fintas (`0x08E5EFA0`, estado 0x40), al ver una dirección, pide a la rutina de movimiento (`0x08E14660`) que se
   haga cargo del jugador: la croqueta en diagonal se cortaba así en un giro (estado 0x02 sub 4). No se le oculta
   ningún dato: el gancho `chara_locomotion` devuelve 0 mientras `flick_owns`, y al acabar la finta el stick vuelve
   a mandar. No tocar `ctrl_read` ni la palabra de órdenes (`0x08A2F67C`) para esto. El doble toque arranca desde la
   orientación que tenía el jugador al hacer el gesto (`run_facing`).

8. **Al salir se fijan la orientación (`+0x26`) y el rumbo pedido (`+0x28`).** Un `+0x28` anterior (R2 parado gira
   al jugador) desviaba la carrera: el salto seco corría hacia un lado y el balón iba hacia otro.

Probadas en partido hasta el control del balón, con los rivales apartados solo en la prueba (en el juego pueden y
deben cortarlas): croqueta, croqueta en diagonal y salto seco (hacia ambos lados), arcoíris parado, en carrera y
especial (forzado), sombrero atrás.

## Animaciones

Los `.mot` y sus tablas salen de datos de PES 2021: no van en este repositorio, que es público. Se guardan aparte,
en privado, y se copian a `assets/animations/feints/` en la carpeta del juego.

### Excepciones pedidas por el usuario (2026-12-24)

- Croqueta con salto: se pide con **L2** + stick derecho en diagonal (antes R2).
- **Regla (decisión del usuario, 2026-12-25):** la croqueta (normal, inversa, diagonal y con salto) no admite carrera con **R1**; sin R1 (trote) o parado sí se hace. Se mira el bit de carrera del propio jugador (`+0xB0 & 0x800`) al pedirla.
- **Excepción a PES 2021 (decisión del usuario, 2026-12-25):** el arcoíris en carrera con **R1** cae **2 m más lejos** que la orden de PES 2021 (mismo ángulo, más velocidad; `ARCOIRIS_DASH_MORE`). Sin R1 no cambia.
- Todas las fintas salen del **stick derecho**, solo o con un botón. Los arcoíris exigen el balón a ≤ 0,4 m del jugador (radio de toque de PES 2021): el balón nunca se trae.
- Croqueta diagonal: se pide con **L1** + stick derecho en diagonal (antes con el stick izquierdo en la misma diagonal).
- Croqueta: el balón ya no sigue las claves de `.ball`. Queda suelto hasta el primer golpe (el jugador ajusta su paso para que la bota caiga donde estará el balón), cada golpe lo manda rodando con la física del juego (`flick_roll`) y solo la suela de la de salto lo lleva hasta el cuadro 32.


### Entrada brusca de las fintas (2026-12-24)

- El juego solo mezcla un cambio de animación si el jugador está a ±128 px del centro de la pantalla (`0x088E4F00`) o con `[0x08A3D3BC]` puesto. Fuera de ahí la pose saltaba en un cuadro. El enganche `chara_pose_build` (`0x088E4E0C`) pone la marca solo para quien entra o sale de una finta y la restaura.

### Arranque del sombrero (2026-12-24, regla del usuario)

- El sombrero solo sale casi quieto: **2 km/h o menos** (`SOMBRERO_WALK_KMH`). Es una excepción pedida por el usuario
  sobre PES 2021, que admite hasta 8,8 km/h. Trotando no sale.
- Se descartó frenarlo al pedirlo: con el mando en reposo el jugador persigue el balón, acelera antes de detenerse y
  tarda cerca de un segundo.

### Vuelta completa al terminar el sombrero (2026-12-24)

- Causa: al salir, el juego mezcla el rumbo dibujado desde el anterior (`anim+0x44`, `0x088E5110`) **y** la raíz de la
  pose anterior hacia la nueva. El clip ya gira 180° en su raíz, así que los dos giros se sumaban: 360° en 8 cuadros.
- Arreglo (`flick_pose_build`): en el primer paso de la mezcla se vuelve a decodificar la última pose del clip con la
  raíz girada en sentido contrario y `+0x44` toma el rumbo nuevo. Solo para clips que giran más de 90°.
- Verificado cuadro a cuadro (878-917): el jugador sigue de espaldas sin girar.

### Croqueta: controles sin chocar con PES 6 (2026-12-25, decisión del usuario)

- Normal e inversa: **L1** + stick derecho en diagonal. Con salto: **L2** + diagonal. Diagonal: **L1 + L2** + diagonal.
- El stick derecho solo queda para las jugadas propias de PES 6. Antes el port borraba el "abajo" del stick cuando caía en la diagonal de la mirada y el levantar balón (abajo, arriba, soltar) no salía.

### Sombrero: dos toques y vuelo libre, como PES 2021 (2026-12-25)

- Los dos toques registrados son del pie derecho (cuadros 15 y 25); el izquierdo da el paso y queda de apoyo.
- El balón está quieto hasta el primer toque (el jugador da el paso hasta él).
- **Excepción a PES 2021 (decisión del usuario, 2026-12-25, «sombrero A»):** la bota lo arrastra pegado (hueso del tobillo del juego) hasta el cuadro 40, donde el tobillo llega a lo más alto de esa primera subida; ahí lo suelta y vuela en arco hasta el segundo golpe.
- Giro: ninguno mientras lo arrastra ni en ese vuelo; el segundo golpe le da el de PES 2021 (2 vueltas/s).
- **Excepción a PES 2021 (decisión del usuario, 2026-12-25):** el segundo toque se da en el empeine: el primero manda el balón más hacia delante (29 cm más que la clave de PES 2021) y algo menos alto, porque la clave lo deja sobre la espinilla.

### Croqueta normal: dos golpes, sin postura previa (2026-12-25, pedido del usuario)

- Arranca en el fotograma 10 del clip (`pivot_start` de PES 2021): pie de apoyo puesto y el otro en el balanceo.
- Segundo toque: ocurre cuando el balón llega a la punta de la otra bota (ver abajo), no en el fotograma fijo, que dejaba el balón atravesar el pie.
- Ese toque es leve: el balón sigue con él y termina el clip a la misma distancia delante que en el golpe (excepción a la distancia leída de PES 2021).
- Primer toque en el fotograma 18 (PES: 20), con la primera clave de `doble_toque.mot.ball` (archivo privado) ajustada en juego: sin retroceso para acomodarse.
- El segundo toque salta cuando el balón llega a la punta de la otra bota (16 cm desde el tobillo, sobre el eje del pie); el destino del primer toque se abre 12 cm en `doble_toque.mot.ball` para caer ahí.
- `doble_toque.mot` (archivo privado): cadera 4 cm más abajo y 17 cm más adelante, medido en juego, para que las botas lleguen al balón.

### Croqueta normal: salida con el ritmo del regate y toque en el frente (2026-12-25)

- Causa de que el balón se quedara atrás: `flick_dt_nudge` no fijaba `g_flick.n1` ni `g_flick.sprint`;
  `flick_regate_start` salía sin escribir la velocidad de salida (`+0x1C`) y el jugador dejaba el clip con la
  velocidad que traía (0 si estaba parado). Ahora fija `n1 = flick_regate_frames(sheet, sprint)` con el bit de
  esprint del mando en el golpe, como `flick_dt_touch`.
- El destino conservaba el desplazamiento lateral de la clave `.ball` del golpe (0,55 m al lado) y dejaba el balón
  fuera del alcance del regate; ahora es la raíz en la salida más la misma distancia delante de la raíz que tiene el
  balón en el cuadro real del segundo toque (0,30 m con la clave actual), centrado en él.
- `flick_ankles` lee el personaje propio (`g_flick.who`) en vez de buscar el dibujado más cercano, que podía tomar
  la bota de un rival pegado.

### Interrupción por el rival (2026-12-25)

- `ball+0x67` es el contador de no toque: `ball_collide_frame` (`0x0906B970`) salta a todos los jugadores mientras
  no es 0. `flick_roll` lo ponía a `steps` (toda la croqueta) y el sombrero a 8; el toque nativo de finta
  (`0x08E358F8`) no lo toca. El rival no podía quitar el balón.
- Ahora la croqueta deja `+0x67 = 0` en cada golpe (también tras el último de la diagonal y del salto, que
  `flick_send` protegía hasta caer); el sombrero mantiene el balón quieto con su posición (`+0x10`, antes del primer
  toque) o pegado al tobillo (arrastre) y también deja `+0x67 = 0`. `flick_watch` comprueba
  `PES6_LAST_TOUCH` y `PES6_BALL_OWNER`: si son de otro jugador, suelta al jugador (estado 0x13, mezcla a la
  carrera, sin forzar rumbo ni regate) y `flick_regate_start` no aplica velocidad de salida si el balón es de otro.
- Así el rival puede robar el balón en cualquier cuadro en que esté libre (antes del primer toque, entre toques,
  tras el segundo y durante el arrastre del sombrero); la predicción del lanzamiento arcoíris mantiene su
  protección hasta caer.
- Verificado en headless de escritorio (25/12/2026, `PES6_IO_ROOT=tmp/flick_io_np6m` sin `assets/bodies` -> cuerpos PSP
  del juego, `PES6_DISC_ISO=/storage/emulated/0/PES6Recomp/pes6.iso`, `PES6_GPU=1`, `PES6_VK_LIB=/system/lib64/libvulkan.so`,
  `HOME_SLOT=79 AWAY_SLOT=78 tools/club_match.sh`): Eto'o con el balón parado en el saque (último toque 10, pad 0,
  `facing 0xD000`), stick derecho a 45° por delante de su mirada (`rx=79, ry=245`) + L1 a partir de 8@815:
  `[flick] croqueta second touch fwd 0.32 m ... regate 18 steps`, salida `[flick] regate 4.94 m/s for 20 steps`.
  Grabadas y unidas las previas de croqueta normal, inversa, diagonal (L1+L2), salto (L2), sombrero atrás (L2+stick
  a la espalda) y arcoíris parado (R3×2): `/storage/emulated/0/Download/previa_fintas.mp4` (11.4 s, 960×544, 60 fps;
  copia en `tmp/preview/previa_fintas.mp4`). El gesto debe ir referido al rumbo del jugador (`+0x26`), no a la pantalla.
- Pendiente: prueba en dispositivo Android.

### Croquetas normal, inversa y diagonal: salida con el pie en el último toque (2026-12-25)

- Síntoma del usuario en la previa: la normal y la inversa enredaban el balón al final, y las variantes de croqueta
  salvo la de salto no salían adelante en el último toque. La causa era `flick_dt_nudge` en normal/inversa (dejaba
  el balón pegado al pie hasta el final del clip) y que la diagonal usaba el rumbo del clip (`turn` de 48°) en vez
  del pie que toca. `flick_dt_nudge` se retiró: normal, inversa y diagonal usan ya el toque final de PES 2021
  (`flick_dt_touch`), y la dirección del envío sale del pie que toca el balón (`flick_last_foot_dir`: eje
  tobillo->punta del hueso del pie más próximo al balón, en el cuadro del toque). Salto conserva su toque anterior.
- Verificado en headless sin cuerpos P6M (`tmp/flick_io_np6m`): normal/inversa con L1, diagonal con L1+L2; el
  balón sale separado del jugador y el regate de salida sigue siendo 4.94 m/s. Previa actualizada:
  `/storage/emulated/0/Download/previa_fintas.mp4` (13.9 s, 960×544, 60 fps; copia en `tmp/preview/previa_fintas.mp4`).

### Croquetas normal, inversa y diagonal: golpe ligero en el segundo toque (2026-12-25)

- Ajuste pedido por el usuario: en el segundo toque el jugador da un golpe ligero hacia donde golpea el pie; el
  balón no sale disparado como con `flick_send` (que lo mandaba a ~4 m por el aire y se perdía). Normal, inversa y
  diagonal usan ahora `flick_roll` en ese toque: rueda por el césped hacia el punto de salida (raíz al final del
  clip + la distancia del toque en la dirección del rumbo `d`), en `(exit - frame) / flick_rate()` pasos, con
  `+0x67 = 0` para que el rival pueda quitarlo. Salto conserva su toque anterior.
- Verificado en headless sin cuerpos P6M con el saque recién hecho (`8@755` L1/L1+L2 y stick derecho, Eto'o):
  normal/inversa/diagonal disparan el clip y el balón sigue al jugador pegado al pie sin perderse; los defensas
  aún no están encima. En las pruebas tardías (`8@820`) el rival lo robaba al terminar el clip, por estar el
  defensa al lado. Previa solo con las tres jugadas: `/storage/emulated/0/Download/previa_croquetas.mp4`
  (6,05 s, 960×544, 60 fps; copia en `tmp/preview/previa_croquetas.mp4`).

### Croquetas normal, inversa y diagonal: el toque ligero conserva el lado del balón (2026-12-25)

- Referencia del usuario (vídeo de PES 2021): el segundo toque empuja el balón hacia delante por el lado donde
  está la bota, sin cruzarlo entre las piernas. Causa del fallo anterior: el destino se centraba delante de la raíz
  y el balón cruzaba del pie de un lado al centro. Ahora el destino de `flick_roll` conserva el desplazamiento
  lateral: balón actual + desplazamiento de la raíz hasta el final del clip (`rest_fwd`/`rest_side`), rodando en
  `(exit - frame) / flick_rate()` pasos. Salto sigue con su toque anterior.
- Comprobado en headless sin cuerpos P6M (Barcelona-Athletic, Eto'o): normal y diagonal desde el saque recién
  hecho (`8@755`); la inversa se grabó tras correr a la izquierda (`PES6_ANALOG=8@745,35,0,128`, gesto en
  `8@800`) porque en el lado derecho del saque el rival intercepta el toque (la interrupción por la CPU sigue
  activa). Previa nueva solo con las tres: `/storage/emulated/0/Download/previa_croquetas_v2.mp4` (6,22 s,
  960×544, 60 fps; copia en `tmp/preview/previa_croquetas_v2.mp4`).

### Croquetas normal, inversa y diagonal: segundo toque físico del pie (25/26-12-2026)

- Síntomas del usuario en la previa v2: la normal pasaba el balón entre los pies, la inversa parecía reproducir una trayectoria que le quitaba movimiento al balón, y la diagonal no hacía bien la finta ni el uso del balón. La causa era que el segundo toque seguía siendo `flick_roll` a un destino calculado con la raíz/restos del clip: reescribía la velocidad del balón para hacerlo llegar a un punto, en vez de golpearlo.
- **Primer toque:** `flick_roll` sigue llevando el balón rodando desde su posición al último key `.ball` (donde lo espera la otra bota) y `flick_dt_met` (`0x08E358F8` no lo protege) espera a que la punta de esa bota esté a ≤14 cm. Para que el balón cruce por delante de las botas y no entre las piernas, la raíz retrocede 0,35 m con una meseta suave entre el primer y el segundo key (vuelve a 0 en el segundo). En la diagonal ese primer vuelo va protegido (`+0x67 = pasos`) porque su trazado cruza la carrera del propio cuerpo y el control del juego lo cortaba; al segundo toque se limpia. Normal e inversa no lo protegen: el rival puede robarlo entre ambos toques.
- **Segundo toque (histórico, sustituido en `cec0923`; `flick_track_feet`/`flick_kick` ya no existen en `rules.c`):** al cumplirse `flick_dt_met` se guarda la velocidad horizontal real de los tobillos del propio personaje (`flick_track_feet` con `pes6_chara_feet`, un paso) y se aplica un golpe rodante con `flick_kick`: dirección = velocidad horizontal del pie que llega (`g_flick.grip` = pie que salió primero; el otro es el que golpea), velocidad = la del toque ligero nativo de finta calculado con la velocidad media del clip hasta su salida (`flick_clip_speed`, unidades ×256/paso), con el balón rodando sin deslizar (`+0x50` velocidad, `+0x74` giro, ángulo `+0x58`), `+0x67 = 10` pasos para que la bota que golpea no lo alcance mientras sale. La salida (`g_flick.heading`) toma la dirección del golpe y se fijan `n1`/`sprint` para que `flick_regate_start` corra a 4,94 m/s hacia él. No se reescribe la posición ni se busca un destino: desde el golpe manda la física del balón del juego, y pasados los 10 pasos cualquier jugador puede quitarlo (interrupción por la CPU, docs/87 regla 4).
- **Diagonal:** además se le dio el `from = 10` (pivot_start de PES 2021) que le faltaba, como a la normal; el desplazamiento inicial al balón baja de 1,03 m a 0,63 m.
- Verificado en headless sin cuerpos P6M (`PES6_IO_ROOT=tmp/flick_io_np6m`, `PES6_DISC_ISO=/storage/emulated/0/PES6Recomp/pes6.iso`, `PES6_GPU=1`, `PES6_VK_LIB=/system/lib64/libvulkan.so`, `HOME_SLOT=79 AWAY_SLOT=78`, Eto'o en el saque `8@755`, `PES6_ANALOG_R="8@760,4,<diag>;8@765,4,128,128"`):
  - normal/inversa (L1; diagonales `79,245` y `245,177`): primer toque 1,70/1,68 m en 14 pasos (velocidad 8524/8403), segundo toque en el cuadro 33 (`dir 0,15 0,99` / `0,59 0,81`, 6,53 m/s) y regate de salida 4,94 m/s durante 20 pasos. El rival (jugador 22) toca el balón en `v872` (tipo 10) en la prueba normal, tras los 10 pasos de protección.
  - diagonal (L1+L2; `79,245`): primer toque 1,28 m en 19 pasos (4886), segundo toque en el cuadro 42 (`dir -0,22 0,98`, 5,91 m/s), regate 4,94 m/s durante 22 pasos.
  - Capturados y unidos solo los tres lances en `/storage/emulated/0/Download/previa_croquetas_v3.mp4` (5,75 s, 960×540, 60 fps, zoom sobre el jugador, copia en `tmp/preview/previa_croquetas_v3.mp4`). Falta prueba en dispositivo.

## Croqueta con suela en el port (27/12/2026)

- Parado: `feint_doubletouch_0_3_000_sole` (`doble_toque_salto.mot`). Al trote (más de 8,8 km/h, sin R1): `feintrun_doubletouch_3_3_000_sole` (`doble_toque_salto_trote.mot`).
- El `.ball` lleva solo los dos toques de `hit_data`. Desde el primero, el pie de encima arrastra el balón mientras avanza sobre el campo; al retroceder, el balón rueda hacia la posición del segundo toque.
- Pendiente: en la de parado el segundo pie queda a unos 5 cm del balón.

- 28/12/2026 (decisión del usuario): se quita la croqueta en diagonal (L1+L2). Quedan la normal/inversa (L1) y la de suela (L2); las dos son versiones de habilidad de PES 2021 (tipos 0x81/0x82 y 0x83/0x84).

Versiones por Técnica (28/12/2026): cada habilidad tiene versión normal (menos de 90) y especial (90 o más). Croqueta L1: la normal es `feint_doubletouch_0_3_000` (anim 995, `doble_toque_basico.mot`), parado y al trote porque no hay clip básico en carrera en los archivos; la puede hacer cualquier jugador. La especial es `doble_toque_parado.mot` (anim 9329) parado y `doble_toque.mot` al trote (más de 8,8 km/h). La de suela (L2) sigue solo para regateadores.

Orden guardada (28/12/2026): toda finta pide el balón a 0,4 m del jugador; si al pedirla está más lejos, la orden espera a que el mismo jugador lo alcance (1 s en todas). La anula que lo toque otro, rival o compañero.

Primer toque de la especial parado (28/12/2026): el balón no sale hasta que una bota (tobillo a punta) lo toca, con 8 cuadros de clip como máximo. Al trote sin cambios (balón en movimiento; la bota sigue unos cm corta).

## Túnel (PES 2021 comando 0x10, tipos 0x0F/0x10)

- Control del port (acordado con el usuario): **L1 + stick derecho recto al frente** y soltar. La diagonal sigue siendo la croqueta. Acordados y sin implementar: sombrerito = L1 + stick derecho atrás; control levantar = R3 sostenido al recibir.
- Animaciones: `tunel_parado.mot` (`feint_nutmeg_0_4_000`, anim 972) hasta 8,8 km/h; `tunel_trote.mot` (`feintrun_nutmeg_3_4_000`, anim 982) por encima. Un toque en el fotograma 10 y blend_start 29 a 30 Hz (60 Hz: 20 y 58).
- Balón (`0x1407dfac0`, orden subtipo 4): el vector es la velocidad, recta y a ras: `0,1 × (2 × rand((99 − técnica)/2 + 30)/100 + (99 − técnica) × 0,004)` m por paso de 1/54 s (`0x14042d470`, `0x14351AE54`).
- El jugador se ajusta para que el primer toque caiga en el balón (como la croqueta) y el balón sale cuando la bota lo alcanza.
- Sin leer: la base 0,12 de `0x1407dfac0` cuando `jugador+0x245f` está en 4..13 (no se sabe qué es ese dato; el port usa 0,1).

## Fintas de control (regla del usuario)

- Solo al recibir un pase de un compañero para el jugador que controlas (hasta 5 s antes de que llegue).
- R3 + stick izquierdo (la dirección es obligatoria). Cualquier toque de otro jugador anula la orden.
- Primer R3: control. Por bajo, con el pie (anim 8000). Por alto, el pecho lo hace la animación del juego, entera y sin cortarla; al terminar, el balón cae a la rodilla (7765). Si el balón ya viene a la altura de la rodilla, va directo con ella.
- Segundo R3 + dirección, antes de que acabe la animación del primer toque: el pie (feint_chapeau_meialua_0_3_180_sidenear_y4) lo pasa por encima del rival más cercano en esa dirección (6 m, 45°; cae 1,5 m detrás) o 3 m adelante.
- Contacto adaptado al cuerpo del port: el balón se coloca con su superficie sobre la rodilla (a 83 cm) y sobre el pie (a 101 cm), hacia donde lo tiene PES 2021.
- Vuelo con la física del port; cada toque empieza donde acaba el anterior. Valores del port: 1,1 s del último toque al césped, alcance de 1 m al balón, 6 cm de radio de la pierna.
- El túnel es solo de balón por bajo.

## Croqueta especial al trote sin pasos añadidos (2026-12-29, reglas del usuario)

- Solo `doble_toque.mot` (Técnica 90 o más, al trote). El clip se reproduce con su propio avance: no se mueve al jugador hacia el balón.
- El balón de conducción de PES 6 se adelanta al clip: al pedir la jugada se frena, rodando con la física del juego, hasta donde estará la primera bota en el cuadro 25,3.
- El primer golpe es el de la primera bota que toca el balón (distancia 3D, con altura). El segundo va a donde estará la otra bota en el cuadro 31, en diagonal.
- Los puntos de las botas (cm) están medidos en juego sobre un jugador de 188 cm; no salen de PES 2021.
- La Velocidad de regate ya no cambia el ritmo de la croqueta; la estatura sí.
- Probado en entrenamiento libre solo con Henry (4 momentos). Sin probar: otros jugadores, interrupción de un rival y teléfono.
