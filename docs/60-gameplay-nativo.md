# 60 — Gameplay nativo: controles PS2/PSP y árbitro PES6/PES5 (16/12/2026)

Categoría nueva **Gameplay** en el menú previo (`launcher.c`, `CAT_GAME`), con dos filas nativas:

- **Controles**: `PS2` / `PSP`. `PS2` mantiene el mapeo PS2 cuando hay mando con stick derecho/L2/R2
  (cancelar R1+R2, gestos con stick derecho); `PSP` desactiva esa inyección y usa las combinaciones
  originales de PSP (R×2, ○+△, stick izquierdo Type 2/3). Se guarda en `settings.txt` como
  `game_controls=0|1`.
- **Árbitro**: `PES6` / `PES5`. Se guarda como `referee=0|1`. `PES6` ejecuta el `foul_check` original;
  `PES5` instala un hook C (`runtime/common/referee.c`) que porta la decisión de faltas de PES 5
  (`game.ovl` Ghidra `0x00BDED10`, despacho `0x00BDFF20`, `referee_frame` `0x009C9ED0`) sobre el
  estado de PES 6 y reutiliza los helpers de PES 6 por `psp_dispatch`.

**WIRELESS**: el protocolo pasa a `P6N8` (`net.h`), exclusivo de este fork. CAPS añade el bit
`CAP_REF_PES5` y avisa si los dos extremos eligen árbitros distintos. Los controles son locales.

**Ghidra**: proyecto PES 5 PS2 en `build/ghidra_pes5`; utilidades nuevas
`tools/ps2/ps2_overlays.py`, `tools/ghidra/DisableSlowAnalyzers.py`, `tools/ghidra/FindConstRefs.py`;
`ExportCallGraph.py`/`ExportDecomp.py` aceptan UTF-8 (y `ExportDecomp.py` tamaño máximo opcional).

## Verificación en la ISO real con cheat CWCheat (16/12/2026)

El port inicial no se había probado y el usuario no veía cambio en el juego. La comparación
de los decompilados PES 5 (`00BDED10`) y PES 6 PSP (`08FAD8C0`) mostró que el port inicial copiaba
casi entero el flujo de PES 6 y solo cambiaba el umbral del código 5 a `0x14` estricto; en realidad
PES 5 y PES 6 devuelven 5 con `abs(random) <= 0x14`, o sea `< 0x15` (lo mismo que PES 6). El único
cambio introducido era una diferencia falsa y el resto no cambiaba nada.

Diferencias reales PES 5 → PES 6 encontradas en la decisión:

- **Decisión 1 (tipo > 2)**: PES 5 llama a `FUN_00bdcfc0`, que aplica temporalmente la tarjeta
  (y el flag de campo a 0 en roja/segunda amarilla), llama a `FUN_00c1da40`, y restaura los
  campos. `FUN_00c1da40` devuelve 1/2 solo si el equipo queda por debajo de 7 jugadores
  disponibles (abandono); **en un partido normal devuelve 0** y la decisión sigue a las ramas
  2–6. La nota anterior que daba 1/2 en partido normal era incorrecta (venía de una
  aproximación del cheat). PES 6 devuelve 1 para tipo 4, y para tipo 3 únicamente si el flag
  `slot*0x348 + team*0x6900 + 0x08A3022D` no es cero.
- **Decisión 4 (ruta)**: con balón en estado 1/8 PES 5 exige `último toque == objetivo` exacto;
  PES 6 entra si son **del mismo equipo** (`side(last)==side(target)`). Después están los dos
  bloques con `seen` y el caso `estado ∈ {0xB,10,0xE,0xF} && tipo < 3` → `FUN_00a3e080`.
- **Decisión 5 (ruta)**: si el penúltimo toque (`0x08A2F64C`) es válido y del mismo equipo que el
  objetivo entra directo; si no, estados `0/0xB/5` con `target_state == 0x14` o
  `last/second_last`/`mapped`, y `target_state == 0x0E` para el resto. El umbral es `< 0x15`.
- **Decisión 6**: un solo `FUN_00bdebe0(side,1,0)` (PES 6 `08FACE40(side,1,0)`) + `FUN_00bdd7c0`
  (PES 6 `08FABA78`); si falla, devuelve 1.
- Los helpers PES 5 `00BDDE50`, `00BDE760`, `00BDD7C0`, `00BDEBE0` tienen equivalentes directos en
  PES 6 (`08FAC0C0`, `08FACA48`, `08FABA78`, `08FACE40`); no hace falta reescribirlos.
- **Portado también el resto (16/12/2026, tarde):**
  - Temporizadores de `00BDED10`: `0055D4E8` → `08A2FA94` (el temporizador que lee `08DCF318`) y
    `00CA8F08` → `090BAC18` (hueco no usado por el código PES 6); se decrementan al entrar en
    `pes6_referee_foul_check` y el despacho fija `090BAC18 = clock_unit` al cumplirse
    `frame == clock_unit/6` con la condición PES 5 (`modo != 5 || 08F43E60 || 08F43CD0`).
  - Despacho `00BDFF20` → `pes5_dispatch()` en `referee.c`, sobre el bloque de estado PES 6
    `0x090BABE0` (mismos campos que `00BDD530`/`00BDD420` = `08FAB8E0`/`08FAB7D8`): gestión de
    códigos 1/4/5/6, flags de cambio `+0x14..+0x18`, cancelación/ventaja, comprobaciones de
    posesión/último toque/estado del balón y fase (`08DCF318`), y silbato final con la secuencia
    PES 6 (`08FAB7D8`, `09009118/090091B8` = `stoppage_start(4, …)`, callback `08C45FF0`).
    Las peticiones HUD PES 5 `00B4F7D0(n)` / `00B4F7A0()` / `00B4F8B0(n)` se traducen a la API
    de peticiones HUD PES 6: `08F3FE80(n)` (valor + petición con valor), `08F3FEE8(n)` y
    `08F3FEE8(0)` (flags internas equivalentes, `090B9CE4/CE8` ↔ `00C9D680/684`).
  - Tarjetas:
    - `00BDCFC0` → `pes5_card_probe()`: guarda `+0xD4/+0xD5/+0xD6`, aplica la tarjeta temporal
      (roja o segunda amarilla pone `+0xD4=0`), ejecuta `00C1DA40` y restaura todo.
    - `00C1D730`/`00C1DA40` → `pes5_c1d730()`/`pes5_c1da40()` con los campos reales PES 6:
      roster `0892DE48(team)+0x8C` (23 jugadores), condición `088E12B0(sheet+0xF0,0)`, flags
      `+0x14/+0xD4/+0xD5/+0xD6/+0xD7/+0xF8/+0xF9`, cambios en `0x08A2F6F6/6F8` y registros
      `0x08A2F2B0 + team*0x8B + n*8` (campo `+0x53` = jugador que salió, igual que en PES 6
      `09036148`, que en PES 5 está en `+0x52`), máximo `0x08A2F3DB`, total `088FC130`,
      `is_net_match` `0893E9B0`.
    - `00BDD160` → `pes5_bdd160_book()`: `08F3FEE8(0)`, copia `u16 sheet+0xE6 → +0xE4`
      (`+0xDE → +0xDC` PES 5), llama siempre `00273A60(0,0)` → `088DDD10(0,0)` (la selección/
      ajuste de condición de plantilla; PES 6 también la llama en sus manejadores de tarjeta), y
      para tipo 3/4 ejecuta la secuencia de los manejadores PES 6 de tarjeta
      (`09003040/06340/06780`): `08FAB6E8`, `08FAB4F8`, el bloque
      `08DB50B8 → 08FE5C18 → 08DB52A0 → 088E20FC`, y fija `08A2F5DC=1`,
      `08A2FF05=1`, `08A2FF06=team`, `08A2FF07=slot`.
    - La cola de tarjetas PES 5 `00C1A2E0/00C19B20/00C19B80` y los callbacks de red
      `007EC9C0/007EEEC0/007F6EC0/007F5820` no se replican por separado: sus efectos PES 6
      equivalentes ya quedan cubiertos por los manejadores de tarjeta directos y por el aviso de
      red `08FAB160` / `08C45FF0` que dispara `pes6_whistle_present()`. La fase PES 5
      `00A0EBB0(1,6)` también queda cubierta por `stoppage_start` PES 6 (`090091B8` →
      `08DFDEA0(1,10)`), que es el estado de parada real de PES 6.

### Verificación con el ELF principal PES 5 (SLES_535.44, 17/12/2026)

Con `SLES_535.44` importado en Ghidra (`build/ghidra_pes5_elf`, R5900) se decompilaron los
helpers que faltaban, eliminando las dudas anteriores:

- `00278380(int *p)` lee enteros `p[0], p[1], p[2]` (ficha `+0xE8`, `+0xEC`, `+0xF0`), multiplica
  las mismas tablas (`0x37E4F0`/`0x37E540`), y devuelve 0/1/2 con umbral `0x15`; **no resta el
  campo siguiente**. `00278240(int *p, int modo)` es el que resta `*(byte *)(p+3)` si `modo != 0`.
  Por eso la llamada PES 5 `00278380(sheet+0xE8)` corresponde a `088E12B0(sheet+0xF0, 0)`
  (argumento **0**), no a `1`.
- `00298170()` es un getter directo de `uRam0056D863` (conteo de plantilla), equivalente a
  `088FC130()` → `DAT_08A3FB03`.
- `002CD500()` es un getter directo de `uGpFFFFA858` (`is_net_match`), equivalente a
  `0893E9B0()` → `_DAT_08A81678`.
- `00273A60(0,0)` es la selección/ajuste de condición de plantilla (recorre 2 equipos × 11
  titulares, usa las mismas tablas de condición, `is_net_match`, aleatorio `00C0DE70`, y toca
  `sheet+0x110`/`func_00273780`); su equivalente PES 6 es `088DDD10(0,0)` (misma estructura con
  `sheet+0xFA`/`FUN_088DDA80` y `08FCE288`). Se llama en `00BDD160` para cualquier tipo de falta,
  no solo cuando hay tarjeta.
- El registro de cambios PES 5 busca el titular sustituido en `+0x52`; en PES 6 el campo
  equivalente (el que busca `09036148`) es `+0x53`. El `OVER.AFS` adjunto tiene `game.ovl`
  `load=0x008E9800`, `size=3860992`, idéntico en tamaño al proyecto `pes5_game.ovl`.

### Cheat PPSSPP y prueba

`tools/referee_pes5/ULES00476_pes5.ini` (generado por `build_cheat.py` desde `pes5ref.c`) monta una
cueva MIPS compilada con psp-gcc en `0x09E01000` (datos/contadores en `0x09E00000`) y parchea
`0x08FAEC18` con un salto a la cueva. En `0x09E00000` se elige el modo: `0` = decisión original
PES 6 (`0x08FAD8C0`), `1` = decisión PES 5 portada. Contadores en `0x09E00004` (llamadas), `+0x08`
(último código) y `+0x0C..+0x24` (cuentas de códigos 0..6). La cueva incluye ahora el port exacto
de `00C1D730`/`00C1DA40` y la sonda de tarjeta `00BDCFC0`.

Para que PPSSPPHeadless cargue el cheat y el partido:

- Memstick con `PSP/SAVEDATA` (si falta, la escena 2 se queda esperando el flujo de memory card),
  `Cheats/ULES00476.ini` o `PSP/Cheats/ULES00476.ini`, y `--appendconfig` con
  `[General] EnableCheats = True`.
- Se llegó al partido por el guion de `tools/ppsspp_drive.py` (escena 4) y se guardó un estado en
  la escena 8 (partido en juego) con `game.state.save`; con `--state` se carga directo.
- Prueba reproducible con `tools/referee_pes5/test_foul.py --port PUERTO --mode 0|1`:
  inyecta un ticket tipo 3 con balón en estado 2 (flag de tarjeta a 0, `088FBFD4()=0` para que
  PES 6 sea determinista). Resultado medido en `ULES00476.iso`/PPSSPPHeadless b912959 con la
  cueva que incluye el port exacto de `00C1D730`/`00C1DA40`:
  - `--mode 0 --expect 3`: **código 3** (decisión PES 6 original).
  - `--mode 1 --expect 3`: **código 3** (en partido normal `00C1DA40` devuelve 0 y la decisión
    PES 5 sigue hasta la rama 3; confirma que la nota antigua de “1/2 normal” era falsa).
  - `--mode 1 --expect 1 --short-team`: **código 1** (con 5 titulares sin plaza activa
    `00C1D730/00C1DA40` devuelve 1/2 y la decisión PES 5 devuelve 1 inmediato).
  El hook se ejecuta en cada cuadro del partido (contador de llamadas subiendo) y el modo PES 5
  corre sin caídas.

### Verificación nativa en emulador CI (16/12/2026, noche)

Se añadió una autoprueba nativa activada solo con `PES6_REF_TEST=1` (en `runtime/common/referee.c`)
y una modalidad `refp5=1` en `.github/workflows/emulador.yml` / `tools/ci/emu_run.sh` que sube
`settings.txt` con `referee=1`, arranca un partido en el emulador Android x86_64 y exige
`[refp5test] done PASS` en `pes6.log`. La autoprueba inyecta tickets tipo 3 y tipo 4; usa
overrides locales de `guest_call` **solo durante la prueba** para controlar los helpers de las
ramas 4–6; comprueba la decisión PES 6 y PES 5 normal, roja/segunda amarilla, decisiones 4/5/6,
restauración de la sonda `00BDCFC0`, el caso de menos de 7 jugadores (`00C1DA40`), reserva de
amarilla y roja con `pes5_bdd160_book()`, y ejecuta `pes5_dispatch`: código 1 real, cancelación
temprana 4/5/6, HUD de cuadro `08F3FE80(0)`/`08F3FEE8(0)`, silbato de 4/5 y ruta de dos cuadros
de código 6. Restaura estado, fichas y overrides antes de continuar.

Ejecuciones CI (`Emulador`, `refp5=1`): `50128627742` (commit `1619d33`) con los casos
deterministas con overrides de test, y `50143588768` (commit `ecf594a`, 11m29s) con la
integración real sin overrides salvo la presentación final del silbato. Salida del run final:

```
[gameplay] controls PS2, referee PES5
[refp5test] pes6_code=3 pes5_code=3 pes6_red=1 pes5_red=3 pes6_2y=1 pes5_2y=3 pes5_short_code=1 probe_restore=1 card_ok=1 red_ok=1 card_yellow=0->1 card_red=0->1 card_active=0 card_globals=1/0/0
[refp5test] pes5_d4=4 pes5_d5=5 pes5_d6=6 dispatch_code1=1 disp_cancel=1 disp_wh4=1 disp_wh5=1 disp6=1
[refp5test] real d4=4 d5=5 d6=1 cancel=1 wh4=1 code6=1
[refp5test] done PASS
```

`real d4=4 d5=5 d6=1` se obtiene sin overrides: fuerza los helpers PES 6 reales con estado
controlado (`08FACE40` vía `08A2F658/660` y `ball+0x10`, `08FACA48`/`08FAC0C0` vía último toque
`08A2F64C`, y `08FABA78` falso con `ball+0x84=4`, que devuelve el fallback 1), y el despacho real
4/5/6 ejecuta `08FAB8E0`, HUD `08F3FE80/08F3FEE8`, `08FAB7D8`, reserva y seguimiento de dos
cuadros de código 6; solo `09009118/090091B8/0893E9B0` se sustituyen en esa fase para no llamar
a `stoppage_start` repetidamente en el mismo cuadro (el código 1 ya ejecuta el stoppage real).

## Revisión de combinaciones PS2 → PSP (17/12/2026)

Estado del modo **Controles = PS2** (`rules.c`):

| Combinación PS2 (mando real) | Traducción PSP que espera `game.ovl` | Estado |
|---|---|---|
| R1 + R2 | ○ + △ (super cancel) | **Hecho**: `cancel_site` en los 24 sitios `andi 0x3000` |
| Stick derecho | pase manual / gestos | **Hecho**: `stick_dirs_ps2` (filas 1/0/3/2/5/4/7/6); gestos = stick derecho solo (Type 1 por defecto); pase manual = stick derecho + clic **R3** (como PES6 PS2) |
| L3 / R3 | clic de sticks | **Hecho en Android**: `AKEYCODE_BUTTON_THUMBL/R` (106/107) → `PES6_PAD_L3/R3`; antes R3 no se entregaba y el pase manual PS2 no salía |
| R2 mantenido / R2 | control lento / parar balón | **Hecho**: R2 real inyectado en `ctrl_read_ps2`; en PS2 se anula R×2→R2 (`command_r2_window`) |
| L2 | SELECT (semi-auto y bloqueo de acciones) | **Hecho**: `PES6_BTN_MAP[8] = 8` (L2 alimenta el bit 0x100) |
| L2 + R1 | SELECT + R = Attack-strong | **Hecho**: `ps2_translate_pad_block` fuerza la copia de R (bit 24) con L2+encima |
| **L2 + R2** | SELECT + L = Defence-strong | **Hecho**: `ps2_translate_pad_block` anula el bit de R2 y pone la copia de L (bit 25) al pulsar R2 con L2 |
| **L2 + △/○/×/□** (4 estrategias manuales) | SELECT + cruceta (↑/→/↓/←) | **Hecho**: `ps2_translate_pad_block` traduce △→↑, ○→→, ×→↓, □→← (bits 20..23), limpia las acciones de cara y **también los bits de estrategia de la cruceta** mientras L2 está mantenido (comportamiento PS2 estricto: `L2+cruceta` no activa estrategias, la cruceta sigue moviendo) |

Modo PS2 **estricto** (no se cuela ninguna combinación de PSP): `L2+cruceta` no activa
estrategias (solo `L2+△/○/×/□`); `○+△` no hace super cancel (solo `R1+R2`, vía los 24 sitios
`cancel_NN`, que descartan `○` si llega `○+△` sin `R1+R2`); `L2+L1` no es defensa fuerte (la
copia de L solo la expone `L2+R2`); la conversión `R×2→R2` está anulada; y el flag de Type 2
(`config+4`) se fuerza a 0 en partido, así que el stick derecho hace gestos y el pase manual
siempre requiere R3, mientras el izquierdo mueve y el derecho es el segundo vector.

Sin traducción adicional: `L1×2` (step over), `R2` mantenido/`R2×2`/`R2×3` (control lento,
step over/elastico), `R2+dirección` (sidestep/dragback), `R1` (dash/super sprint) y los gestos
de stick derecho (ruleta/levantar balón) llegan con los mismos bits de mando que en PSP. Falta
probarlo todo con mando PS2/PS3 real.

## Contactos y caídas PES5 vs PES6 (18/12/2026)

Investigación con Ghidra sobre `build/ghidra_pes5` (`pes5_game.ovl`, base `0x008E9800`) y
`build/ghidra_pes6psp` (`game.ovl`, base `0x08D4E880`), salidas en
`build/pes5_analysis/contact/`. El port nativo del árbitro **no toca** esta parte: solo sustituye
la decisión `00BDED10`/`00BDFF20` después de que PES 6 genere el ticket de contacto. Por tanto,
las caídas y la facilidad de contacto en partido real siguen siendo las de PES 6.

Correspondencia de funciones (misma responsabilidad por estructura y llamadas):

| PES 5 PS2 | PES 6 PSP | Papel |
|---|---|---|
| `00BE08A0` (2316 B) | `08FAEC80` (2228 B) | Calcula el ticket: fuerza → acumulador de caída → tipo 1..4 (`00CA8F11` / `090BAC31`) |
| `00BE11B0` (380 B) | `08FAF538` (368 B) | Wrapper de contacto/empuje; pasa temporizador a `00BE08A0`/`08FAEC80` |
| `00BE1360` (1612 B) | `08FAF6A8` (1628 B) | Contacto con estados de acción `0x0E/0x0F/0x11/0x12` |
| `00BE2460` (7768 B) | `08FB0B70` | Resolver de contacto/entrada: calcula fuerza desde animación/acción y estadísticas |
| `00BE4400` (584 B) | `08FB2EC8` (556 B) | Wrapper del resolver de tackle; llama a `00BE08A0`/`08FAEC80` |
| `009A1630` | `08DACDA0` | Comprueba dirección de velocidad (±x) |
| `00C0DE70` | `08FCE288` | RNG determinista (`rand % n`) |
| `00BF1B00` | `08FBC2F0` | Tabla de estadísticas de jugador (`+0x68*n`, base `00CA919E` / `090BAC96`) |
| `00C2B990` | `08FE6168` | Signo de dirección por coordenadas |
| `00C2BA00` | `08FE61D0` | Búsqueda de dirección en la lista de entradas |
| `00B22A00` | `08F15FD8` | Normaliza ID de animación (`<12 ? 1 : 12`) |
| `00B53590` | `08F438D0` | Estado especial de partido (`modo==5`) |
| `00BE19B0` | `08FAFD08` | Predicado de bloqueo de contacto |
| `00BE1D10` | `08FB0040` | Predicado geométrico de contacto |

Campos equivalentes: coordenadas de jugador PES 5 `+0x120/+0x124/+0x128` → PES 6
`+0xE0/+0xE4/+0xE8`; acumulador de caída PES 5 `+0x55DE6C/+0x55DE6E` → PES 6
`+0x8A3023C/+0x8A3023E`; el contador de tarjetas/estado se copia igual con los índices
equipo/jugador (`0x344`/`0x6880` en PES 5, `0x348`/`0x6900` en PES 6).

Diferencias encontradas que explican que PES 5 caiga antes con el mismo contacto:

- **Umbrales del ticket (`00BE08A0` vs `08FAEC80`)**: PES 5 escala las estadísticas con
  `0.3`; PES 6 con `0.5`. Con `f(stat) = (49.5 - stat) / 49.5`, PES 5 usa
  `0x23 + int(f(0xE)*17.5*0.3)`, `0x32 + int(f(0xF)*25*0.3)`,
  `100 + int(f(0x10)*50*0.3)` y para el nivel 4
  `int(f(0x11)*45*0.3)+0x5A`; PES 6 usa `0.5` en los cuatro (y `f(0x11)*50*0.5+100`).
  Los mínimos de fuerza para los niveles 2/3 también usan `0.3` en PES 5 frente a `0.5` en
  PES 6. Resultado: con la misma fuerza y estadísticas, PES 5 cruza antes los niveles 2/3/4
  del acumulador `+0x55DE6C/+0x8A3023C`.
- **Fuerza del resolver (`00BE2460` vs `08FB0B70`)**: en la rama de impacto direccional PES 5
  multiplica la fuerza por `1.75`; PES 6 por `1.55` (y añade una rama `1.8`/`1.5` distinta).
  PES 5 no tiene el modificador extra de PES 6 sobre `param_5` (byte de equipo `+0xC`):
  `f += f * ((param_5 - 0x28)/20.0) * 0.1`; ni la penalización `*0.5` para acción `0x1B`.
  Las listas de acciones/animaciones también cambian: PES 5 reconoce `0x43/0x0F/0x0C/0x44/
  0x37/0x0D/0x8A` y acciones `0x305/0x306`; PES 6 reconoce `0x1B/0x43/0x0F/0x0C/0x44/0x0D/
  0x91/0x8F/0x8A` y `0x306/0x307/0x308/0x309`, con puertas extra (`FUN_08FB0040`, estado `0xE`)
  y, si la fuerza es 0 con acciones `0x308/0x309`, la fuerza pasa a 1.
- **Temporizador de la ventana**: los wrappers PES 5 (`00BE11B0/00BE1360/00BE4400`) pasan
  `T/4 + rng(T/4)` (o `T/6 + rng(T/10)` en la rama especial); PES 6
  (`08FAF538/08FAF6A8/08FB2EC8`) pasa `T/2 + rng(T/4)` (misma rama especial). PES 6 mantiene
  la ventana de decisión aproximadamente el doble de tiempo.
- **Guardas de estado**: PES 5 exige `00CA8F14==0x7FFF` y `00CA9548==0x7FFF` (más
  `FUN_00A0EAF0(1)==1` en el resolver); PES 6 usa `08A2FEFD==0`, `090BAC38==0` y
  `090BAEB8==0`. El port actual de árbitro no modifica ninguna de estas funciones ni campos.

Conclusión: la diferencia de caídas es real y está en el código de contacto de ambos juegos
(umbrales y fuerza), no solo en la decisión de falta. Para acercar la sensación PES 5 habría que
portar/ajustar `08FAEC80` y `08FB2EC8` o sus umbrales y acciones PES 5, pero eso cambia también
la generación de tickets que ve el árbitro y requiere prueba en partido real.

### Fase 1 implementada (18/12/2026): umbrales de caída PES 5 en `08FAEC80`

- Hook nativo `contact_ticket` (`08FAEC80` en `game.ovl`) declarado en `runtime/common/pes6_hooks.h`
  y activado en `rules.c`. En modo PES 6 llama a `psp_orig_contact_ticket`; con `referee=1`
  ejecuta el port C de `00BE08A0` sobre el estado PES 6 (`090BAC20..44`, `08A2F658..660`,
  acumulador `+0x8A3023C/+0x8A3023E`, tarjeta `+0x8A3022D`), con las guardas y helpers PES 6.
- El cálculo del ticket usa los umbrales PES 5: `f(stat)=(49.5-stat)/49.5` y escala `0.3`
  en los cuatro niveles (`0x23+int(f(E)*17.5*0.3)`, `0x32+int(f(F)*25*0.3)`,
  `100+int(f(10)*50*0.3)`, `100+int(f(11)*50*0.3)`) y el nivel 4
  `int(f(11)*45*0.3)+0x5A`; los mínimos de fuerza usan `0.3`. El retorno es `1` cuando se
  acepta el ticket, como en PES 6.
- Autoprueba nativa dentro de `PES6_REF_TEST=1`: con jugador 1, stats 0 y semilla 0 compara
  PES 6 original y PES 5 portado sobre el mismo estado: fuerza 41 → severidad `1` vs `2`;
  fuerza 118 → `3` vs `4`; comprueba acumulador, temporizador `090BAC38=100`, retorno y la
  guarda `08A2FEFD`. Se registra como `[refp5test] contact ...` y forma parte de
  `[refp5test] done PASS` (`tools/ci/emu_run.sh`, workflow `refp5=1`).
- Verificación CI (`Emulador`, `refp5=1`, run `50235649055`, commit `9fb67ab`): **PASS**:
  `[refp5test] contact p41_p6=1 p41_p5=2 p118_p6=3 p118_p5=4 meter=1 timer=1 guard=1 ok=1`
  y `[refp5test] done PASS` (el resto de la autoprueba de árbitro sigue en PASS).

### Fase 2 implementada (18/12/2026): fuerza del contacto PES 5 en `08FB0B70` y temporizador

- Hook nativo `contact_resolver` (`08FB0B70` en `game.ovl`, `00BE2460` PES 5) en
  `runtime/common/pes6_hooks.h` / `rules.c`. Con `referee=1` ejecuta el port C de la lógica
  PES 5 sobre los campos y helpers PES 6: `1.75` en la rama direccional, ramas `2.1/1.5`,
  factor `1.5` de `bVar3`, `3.0` de acción `0x8A`, sin el modificador `param_5` de PES 6 ni
  la penalización `*0.5` de acción `0x1B`; conserva las acciones/estados PES 5
  (`0x43/0x0F/0x0C/0x44/0x37/0x0D/0x8A`, acciones `0x305/0x306`, etc.). La escritura de
  reacción `+5` que se había añadido por analogía con PES 6 se retiró en la Fase 0 (no está
  en `00BE2460`; la Fase 3 confirma que PES 5 no tiene equivalente, ver abajo).
- Helpers PES 6 mapeados: `00C2B8E0→08FE6078`, `009C5F00→08DCF7C8`, `009C5F40→08DCF800`,
  `009C6240→08DCFB20/08DCFBA8`, `00BE19B0→08FAFD08`, `00BE1D10→08FB0040`,
  `00BF1B00→08FBC2F0`, `00C0DE70→08FCE288`, `00C2B990→08FE6168`; los campos PES 5 se
  traducen a los PES 6 (`+0x120/+0x124/+0x128→+0xE0/+0xE4/+0xE8`, `+0x41→+0x13`,
  `+0x42→+0x16`, `+0x52/+0x54/+0x56/+0x160→+0x26/+0x28/+0x2A/+0x120`, etc.). La salida de
  10 palabras de `00BE2460` se coloca en el struct PES 6 de 11 palabras (`out[2]` nuevo = 0,
  `out[3..10]` = `00BE2460` `out[2..9]`).
- Temporizador: el hook `08FAEC80` traduce el `T/2+rng(T/4)` PES 6 al `T/4+rng(T/4)` PES 5
  en la rama normal (resta `(T/2)-(T/4)`); la rama especial (`|x|>9241`, `|z|<5160`) ya es
  idéntica en ambos (`T/10+rng(T/6)` o `1`) y no se toca.
- Autoprueba nativa nueva (`[refp5test] force`): con helpers PES 6 simulados por mocks y
  jugador 1 en estado controlado entra en la rama `bVar7`: base `8.4→8`, `bVar2` reduce a 4,
  stats 0 → fuerza `2.8→2`; comprueba `param_5=0x50` ignorado (PES 6 lo usaría), dirección
  `0x50`, `out[8]=8`, `out[10]=0xD0` y que la reacción `+5` queda intacta (`react_kept=1`,
  sin escritura inventada). También prueba el ajuste del temporizador normal
  `100→100-((T/2)-(T/4))`.
- Verificación CI (`Emulador`, `refp5=1`, run `50243525078`, commit `823e14b`, antes de la
  Fase 0): **PASS** con `[refp5test] force type=0 val=2 base=8 flag=1 dir=80 react=1 ok=1`
  y `[refp5test] done PASS`. Falta la prueba en partido real con mando; las acciones PES 5
  (`0x43/…/0x8A`, `0x305/0x306`) se aplican literalmente sobre el estado PES 6 y pueden
  requerir ajuste si alguna animación PES 6 usa IDs nuevos (`0x1B/0x91/0x8F`).

### Fase 0 — Congelar supuestos e inventario (18/12/2026)

- **Retirado por no tener evidencia PES 5**: la escritura de reacción `+5` (`08E1CD8` PES 6)
  que se había añadido en el resolver. `00BE2460` no la escribe; la prueba ahora deja
  centinelas `0xAA` y verifica que no se tocan (`react_kept=1`). El bloque PES 5 por jugador
  `0x55DE5D + slot*0x344 + team*0x6880` tiene estado en `0x55DE80` (`00B76AD0`); la Fase 3
  confirma que el campo de reacción PES 6 no tiene equivalente PES 5.
- **Distancia**: la simplificación 32-bit `dx²+dz²` se sustituyó por `int64_t` literal según
  el desensamblado de `00BE2460` (`0xBE3E78..0xBE3EA4`: `mult`, `maddu`, `sq 0xB0`, `lq`,
  `slt`); queda pendiente la prueba de frontera y el mapeo fino de comparaciones (Fase 1).
- **Evidencia Ghidra confirmada**: constantes de umbral y fuerza (`0.3`, `1.75`, `2.1/1.5`,
  `3.0`, `45*0.3+0x5A`), condiciones de `00BE2460` y pares de helpers
  (`009C5F00↔08DCF7C8`, `009C5F40↔08DCF800`, `009C5F00↔08DCF7C8`,
  `009C6240↔08DCFB20/08DCFBA8`, `00C2B8E0↔08FE6078`, `00BE19B0↔08FAFD08`,
  `00BE1D10↔08FB0040`, `00BF1B00↔08FBC2F0`, `00C0DE70↔08FCE288`,
  `00C2B990↔08FE6168`).
- **Mapeos estructurales (evidencia PES 6 `08FB0B70`, no tabla oficial aún)**: campos
  `+0x120/+0x124/+0x128→+0xE0/+0xE4/+0xE8`, `+0x41→+0x13`, `+0x42→+0x16`,
  `+0x52/+0x54/+0x56/+0x160→+0x26/+0x28/+0x2A/+0x120`, `+0x48→+0x1C`, `+0x100→+0xA4`,
  `+0x104→+0xA8`, `+0x150→+0x110`; globals `55D063→08A2F619`, `55D064→08A2F61A`,
  `55D098→08A2F64C`, `55D074→08A2F628`, `55DB08→08A2FED8`, `55CE4C→08A2F415`,
  `55CE24→08A2F3F0`; arrays de stats `00C88378..A0→0909D040..068`. Struct de salida
  10→11 palabras: pendiente de revisar `out[2]` y el sub-struct `out[3..10]` (Fase 1).
- **Pendiente explícito**:
  - `param_4` (flag 0/1 de `00BE4400`/`00BE4310`): los wrappers PES 6 `08FB2EC8` y
    `08FB2DD8` (este último llama a `08FB0B70` y no se había inventariado) pasan `0`; hay que
    reconstruir la transición a acción `0x14` desde los llamadores PES 6 (Fase 2).
  - Tabla de IDs de animación/acción PES 5→PES 6 (Fase 4).
  - `contact_dist2` y `param_5`/timer: pruebas adicionales y partido real.
- Verificación Fase 0 (`Emulador`, `refp5=1`, run `50250929140`, commit `420dfc2`): **PASS**:
  `[refp5test] contact ... ok=1`, `[refp5test] force type=0 val=2 base=8 flag=1 dir=80 react_kept=1 ok=1` y `[refp5test] done PASS`.

### Fase 1 — Distancia exacta y struct de salida (18/12/2026)

- **Distancia**: el desensamblado de `00BE2460` (`0xBE3E58..0xBE3EA4`) confirma
  comparaciones de 64 bits: `mult` + `maddu`, `sq 0xB0(sp)`/`sq 0xA0(sp)` y `lq` + `slt`
  (`0xBE3F20..0xBE3F2C`), además de `mult1/maddu1` para la segunda distancia.
  `contact_dist2()` usa ahora `int64_t` (`dx²+dz²`) y las comparaciones del resolvedor son
  de 64 bits; la prueba nativa `[refp5test] force` añade un caso con `dx=50000`
  (`2.5e9 > INT32_MAX`) que da rama `bVar12` (`base=8`, `force=5`), mientras que un cálculo
  32-bit desbordaría y daría `force=0`.
- **Struct de salida** verificado contra `00BE4400` (desensamblado en
  `build/pes5_analysis/contact/pes5_00be4400_disasm.txt`) y `00274D90`:
  `00BE4400` pasa `a2=sp+0x88` = `&out[2]` a `00274D90`, que lee `lhu +0x4` y `lhu +0x14`
  (`out[3]` y `out[7]`); el wrapper PES 6 `08FB2EC8` pasa `&out[3]` a `088DE8D8`, que lee
  `+0x4` y `+0x14` (`out[4]` y `out[8]`). Por eso `PES5 [0,1]→PES6 [0,1]`,
  `PES5 [2]→PES6 [3]`, `PES5 [3]→PES6 [4]`, `PES5 [4..6]→PES6 [5..7]`,
  `PES5 [7]→PES6 [8]`, `PES5 [8..9]→PES6 [9..10]`.
- **`out[2]` PES 6 no es relleno**: `08FB2EC8` lo carga y lo pasa como 6.º argumento
  (`param_6`) a `08FAEC80`; `00BE2460`/`00BE08A0` PES 5 no tienen ese argumento, así que en
  modo PES 5 se fija a `0` como decisión de integración documentada (no se deduce de PES 5).
- Verificación Fase 1 (`Emulador`, `refp5=1`, run `50254610863`, commit `6a1f705`): **PASS**:
  `[refp5test] force type=0 val=2 base=8 flag=1 dir=80 react_kept=1 dist_val=5 dist_base=8 ok=1`
  y `[refp5test] done PASS`.

### Fase 2 — Reconstrucción de `param_4` (18/12/2026)

- `param_4` no es una suposición: se reconstruye desde los sitios de llamada PES 6.
  - `08FB2EC8` (`00BE4400`) solo recibe el flag `1` de PES 5 en la transición de acción a
    `0x14` (`00B46D60`, `00B45DE0`: `cVar1 != cVar2 && cVar2 == 0x14`). En PES 6 esa
    comparación existe únicamente en `0900A750` y `0900A9D8` antes de llamar a `08FB2EC8`;
    sus direcciones de retorno son `0x0900A9B4` y `0x0900AA9C`. Los demás sitios
    (`08DD67F0`, `08DDFA10`, `08DDFA40`, `08EEB628`, `08F17CA8`, `08F18270`, `08F3C870`)
    no tienen esa transición y pasan `0`.
  - `08FB2DD8` (`00BE4310`) tiene un único llamador PES 6: `08E28BF0`, que es el equivalente
    de `00A41C20` (misma estructura y tamaño ~2 KB). `00A41C20` pone `a3=1` en `0x00A42240`
    antes de llamar a `00BE4310` en `0x00A422A8` (retorno PES 6 `0x08E293CC`); por tanto el
    hook de `08FB2DD8` pasa `1` en ese sitio.
- Implementado con hooks `contact_wrapper` (`08FB2EC8`) y `contact_wrapper_2dd8`
  (`08FB2DD8`) en `pes6_hooks.h`/`rules.c`/`referee.c`: fijan `g_contact_flag4` según `$ra`,
  ejecutan el wrapper original intacto y restauran el flag. El resolvedor `08FB0B70` consume
  `g_contact_flag4` en lugar del `a3=0` fijo de PES 6.
- Prueba nativa: además de los casos `param_4=0`, el caso con `param_4=1` y estado PES 5
  `p2[0x16]=0x14` da `f35=1.0` → `base=16`, `force=5`; comprueba también la tabla de
  direcciones de retorno (`ra_ok=1`). Pendiente CI de esta fase.
- Verificación Fase 2 (`Emulador`, `refp5=1`, run `50261860758`, commit `a194807`): **PASS**:
  `[refp5test] force type=0 val=2 base=8 flag=1 dir=80 react_kept=1 dist_val=5 dist_base=8 flag_val=5 flag_base=16 ra_ok=1 ok=1`
  y `[refp5test] done PASS`.

### Fase 3 — Campo de reacción PES 5: no existe (18/12/2026)

- **Campo PES 6**: el getter `08E1CD8(player)` devuelve
  `0x8A30158 + team*0x6900 + slot*0x348 + 0xF8 = 0x8A30250 + ...`; el campo de reacción es
  `+5 = 0x8A30255 + slot*0x348 + team*0x6900` (`0x8A3022D + 0x28`). `08FB0B70` lo escribe en
  ambos jugadores con `sb` a `5($v0)` tras llamar a `08E1CD8`: valor `0` en
  `0x8FB1F1C/0x8FB1F30`, `0x8FB2838/0x8FB2848` y `0x8FB2CF4/0x8FB2D04`; valor `2` en
  `0x8FB22B0/0x8FB22C4`; valor `1` en `0x8FB251C/0x8FB2530`.
- **Correspondencia de struct PES 5↔PES 6**: los campos equivalentes confirman el delta
  base `+0x084D23D0` entre ambos bloques por jugador (para slot/equipo 0; con los pasos
  `0x348` vs `0x344` y `0x6900` vs `0x6880`, la dirección PES 6 es
  `PES5 + 0x084D23D0 + slot*4 + team*0x80`): tarjeta `0x55DE5D ↔ 0x8A3022D` (PES 5
  `00BDCFC0`/`00BDD160`, PES 6 `08FADAD4`), medidor de caída `0x55DE6C ↔ 0x8A3023C`
  (`00BE08A0` lee en `00BE0DE0`; `08FAEC80` lee en `08FAF1F8`), acumulador
  `0x55DE6E ↔ 0x8A3023E` (`00BE08A0` escribe en `00BE10E4`; `08FAEC80` escribe en
  `08FAF4BC`) y base `0x55DE80 ↔ 0x8A30250`. Por tanto el candidato PES 5 homólogo de
  `+0x8A30255` sería `0x55DE85 + slot*0x344 + team*0x6880` (`base 0x55DE5D + 0x28`), con el
  mismo `+0x28` dentro del bloque.
- **Evidencia de ausencia en PES 5**: barrido de todos los accesos directos al bloque por
  jugador `0x55DD65..0x55DF00` en `build/pes5_analysis/pes5_game.ovl` (base `0x008E9800`) y
  `SLES_535.44` (`.text` en offset `0x800` / base `0x00100000`) con
  `tools/analysis/scan_mips_addr.py --start 0x55dd65 --end 0x55df00`: hay referencias a
  `0x55DE80` (7 lecturas en OVL), `0x55DE6C/0x55DE6E`, `0x55DE84`, etc., pero **0
  referencias a `0x55DE85`** en ambos binarios. El homólogo del resolvedor,
  `00BE2460`/`00BE4400`/`00BE4310`, no escribe ningún campo por jugador: todas sus
  escrituras van a pila o al struct de salida de 10 palabras (`pes5_00be2460_disasm.txt`);
  `00BE19B0`/`00BE1D10` solo leen. Las únicas escrituras al bloque en el flujo de contacto
  son las de `00BE08A0` al acumulador `0x55DE6E` (y la tarjeta/medidor desde las funciones
  de tarjetas).
- **La gravedad PES 5 no es este campo**: `00BE08A0` guarda el nivel de contacto `1..4` en
  el global `0x00CA8F11` (`sb` en `0x00BE10B4`, `lui 0xCB; sb -0x70EF`), leído por
  `00BDD160`/`00BDED10`/`00BDFF20`. PES 6 conserva ese mismo global en `0x090BAC31`
  (`08FAEC80` lo escribe en `08FAF478`; el hook `contact_ticket` ya lo escribe con los
  umbrales PES 5), separado del campo por jugador `+0x8A30255`.
- **Conclusión**: PES 5 no tiene campo de reacción por jugador equivalente a
  `08E1CD8+5`; el estado de contacto PES 5 es el global `0x00CA8F11` + acumulador
  `0x55DE6E`. En modo PES 5 no se reintroduce ninguna escritura a `+5`; se mantiene intacto
  el comportamiento PES 6 cuando `g_pes5==0`.
- **Herramienta y autoprueba**: nueva `tools/analysis/scan_mips_addr.py` (cabecera y
  `--help`) para inventariar accesos MIPS directos a un rango; probada sobre
  `pes5_game.ovl` (233 accesos en el bloque, 0 en `0x55DE85`, 1 escritura en `0x55DE6E`)
  y `SLES_535.44`. La autoprueba nativa `[refp5test] force` añade `p3map=1` (verifica el
  delta `0x084D23D0 + slot*4 + team*0x80` de los 5 pares de campos en slots 0..3 y
  equipos 0/1) y amplía
  `react_kept=1` a 4 centinelas `0xAA` en los campos `+5` (equipos 0 y 1); `force_ok` exige
  `p3map=1` y `react_kept=1`.
- Verificación CI (`Emulador`, `refp5=1`, run `50277624401`, main `f0a7c32` con
  `0448d3e`): **PASS**; log:
  `[refp5test] force type=0 val=2 base=8 flag=1 dir=80 react_kept=1 p3map=1 dist_val=5 dist_base=8 flag_val=5 flag_base=16 ra_ok=1 ok=1`
  y `[refp5test] done PASS`. El primer intento (`50269195750`) falló solo por la fórmula
  `p3map` (no incluía `slot*4 + team*0x80` al cambiar los pasos `0x344→0x348` y
  `0x6880→0x6900`); corregido en `0448d3e`. El intento intermedio `50271809633` no llegó a
  ejecutar la autoprueba (se quedó en el diálogo de guardado del emulador).

### Verificación Fase 0–2 con Ghidra (18/12/2026)

Ejecutado con `vendor/ghidra/support/analyzeHeadless -noanalysis` sobre los proyectos ya
importados (`build/ghidra_pes5`/`pes5_game.ovl`, `build/ghidra_pes6psp`/`game.ovl`,
`build/ghidra_proj`/`EBOOT.elf`, `build/ghidra_pes5_elf`/`SLES_535.44`) con
`DecompileMany.py`, `DumpFunc.py`, `DumpRange.py` y `CallSites.py`; salidas frescas en
`build/pes5_analysis/contact/ghidra_verify/`. `CallSites.py` calcula la dirección de retorno
tras el delay slot MIPS (call+8, p. ej. `0x0900A9AC→0x0900A9B4`), no call+4.

- **Fase 0**: el decompilado Ghidra de `00BE2460` solo escribe `param_1[0..9]` (10 palabras)
  y la pila; no hay escritura al bloque por jugador ni al campo de reacción. El desensamblado
  Ghidra de `00BE3E40..00BE3EC0` y `00BE3F10..00BE3F40` confirma la distancia de 64 bits:
  `mult`/`maddu` + `mult1`/`maddu1`, `sq 0xb0(sp)`/`sq 0xa0(sp)` y `lq`/`slt` en
  `0xBE3F20..0xBE3F2C`.
- **Fase 1**: Ghidra confirma que `00BE4400` copia las 10 palabras a `sp+0x80` y pasa
  `&out[2]` (`sp+0x88`) a `00274D90`, que lee `lhu 0x4(a2)` y `lhu 0x14(a2)` (`out[3]` y
  `out[7]`). En PES 6, `08FB2EC8` pasa `&out[3]` (`sp+0x38`) a `088DE8D8`, que lee
  `lhu 0x4(a2)`/`lhu 0x14(a2)` (`out[4]` y `out[8]`); el mapa `[0,1]→[0,1]`, `[2]→[3]`,
  `[3]→[4]`, `[4..6]→[5..7]`, `[7]→[8]`, `[8..9]→[9..10]` queda confirmado. El call site
  `08FB30D0` de `08FAEC80` carga `a2=out[0]` (`0x64(sp)`), `a3=out[1]` sign-extendido,
  `t0=temporizador` y `t1=out[2]` (`0x6c(sp)`), por lo que `out[2]` es `param_6` y el `0`
  de modo PES 5 sigue siendo la decisión de integración documentada. Temporizador:
  `00BE4400` hace `T/4+rng(T/4)` y `08FB2EC8` `T/2+rng(T/4)`, con la misma rama especial
  `T/10+rng(T/6)`.
- **Fase 2**: Ghidra lista 9 call sites de `08FB2EC8` con retornos `08DD67F0`, `08DDFA10`,
  `08DDFA40`, `08EEB628`, `08F17CA8`, `08F18270`, `08F3C870`, `0900A9B4` y `0900AA9C`.
  Solo `0900A750` y `0900A9D8` tienen la guarda `acción != anterior && acción == 0x14`
  (`0900A9A0`/`0900AA88`); los demás no la tienen (`08F3C678` retorna si la acción es
  `0x14`, `08F17138` pone `0x10`, `08DDF958` `0x11/0x12`, `08EEB358` `0x10`,
  `08DD6768` no comprueba acción). `08FB2DD8` tiene un único call site: `08E28BF0` en
  `08E293C4`, retorno `08E293CC`. En PES 5, `00A41C20` pone `li a3,1` en `00A42240` y llama
  a `00BE4310` en `00A422A8`; el desensamblado de `00BE4310` confirma que reenvía
  `a1/a2/a3` intactos a `00BE2460` en `00BE4330` (el decompilador de Ghidra omite los args
  extra en esa llamada, pero el desensamblado los muestra). `00B46D60`/`00B45DE0` llaman a
  `00BE4400` con `1` solo al pasar a acción `0x14`; `00B238E0` con `0`; `00B4A2F0` pone
  `a3=1` en el delay slot (`00B4A368`) y `00B49790` `a3=0` (`00B49954`). Los wrappers PES 6
  `08FB2EC8`/`08FB2DD8` fijan `a3=0` (`08FB2F04`/`08FB2E14`) antes de `08FB0B70`, lo que
  justifica la reconstrucción por hooks.
- **Herramientas nuevas**: `tools/ghidra/DumpRange.py` (desensambla/saca un rango) y
  `tools/ghidra/CallSites.py` (call sites con retorno tras delay slot y contexto).
  Para Fase 4 se añadieron también `FindImmRefs.py` (operandos escalares por función),
  `FindFieldConst.py` y `FindActionCompare.py` (cargas de `+0x42`/`+0x16` y comparaciones
  con constantes), ejecutados con Ghidra sobre ambos `game.ovl`.

### Fase 4 — Tabla de IDs de acción/animación PES 5 → PES 6 (18/12/2026)

- **Acción (`player+0x42` PES 5 / `player+0x16` PES 6)**: los Ghidra decompilados de
  `00BE2460` y `08FB0B70` comparten ya literalmente `0x43`, `0x0F`, `0x0C`, `0x44`, `0x0D`,
  `0x8A`, además de `0x10`/`0x14`/`0x01`/`0x04`. El dispatcher PES 6 `08EEA348` usa los
  mismos valores numéricos (`C`/`0x0F`, `D`/`\r`, `\f`, `0x10`, `0x14`, `0x1B`…). El
  barrido Ghidra de comparaciones de `+0x42` (PES 5) y `+0x16` (PES 6) muestra que PES 5
  usa `0x37` en varios handlers. En `game.ovl` PES 6, el barrido de funciones con acceso
  a `+0x16` y escalar `0x37` (`action37_funcs.tsv`, 36 funciones) y el volcado de
  contexto de las 36 apariciones (`action37_context.txt`, Ghidra `DumpList.py`) muestra
  que `0x37` se usa como argumento de helpers/motion (`li a1,0x37` antes de `0x08DA1550`),
  comparación de motion en `08D4EA40` o valor de `+0x18`, nunca como estado/acción `+0x16`;
  el dispatcher `08EEA348` no tiene caso `0x37`. No hay evidencia de renumeración PES 5→PES 6.
- **Animación/motion (`anim+0x30`)**: el par de funciones Ghidra PES 5 `008E9A30` y PES 6
  `08D4EA40` tiene el mismo `switch` en el mismo orden y con la misma agrupación de casos:
  `0x306/0x233/0x18F/0x203/0x308/0x30A/0x1C1`, `0x30B/0x309/0x305`, `0x307`,
  `0x2D5/0x2D6/0x2D7/0x2DD/0x2DE`, `0x2DA/0x2D9`, `0x2DC/0x2DB`, `0x2D8`; solo PES 5
  tiene el caso extra `0x2DF` (PES 6: 0 coincidencias de `0x2DF` en `FindImmRefs` sobre
  `game.ovl`, `imm_motion2.tsv`). Los dos resolvedores comparten también
  `0x2D5/0x2D6/0x2D9/0x2DA/0x2DD/0x2DE` y `0x397/0x398/0x185/0x39D`. Por tanto los
  motion IDs son un espacio numérico común (no hay renumeración): la diferencia entre
  las listas de ambos resolvedores es lógica de juego, no traducción de IDs.
- **Emparejamiento semántico de acciones (Ghidra)**: todos los handlers de los IDs
  usados por el resolvedor PES 5 quedan emparejados con su homólogo PES 6 del dispatcher
  (`00AF8B40` ↔ `08EEA348`) y por cuerpo común:
  | ID PES 5 | Handler PES 5 | Handler PES 6 | Evidencia de par |
  |---|---|---|---|
  | `0x01` | `00AEE4B0` | `08EE3868` | `user_move`: subestado inicial `0x30`, salidas `0x18`/`G`, umbrales `13465/963/256/951`, mismo flujo de movimiento/balón. |
  | `0x04` | `00AFEB20` | `08EF1850` | disparo: mismos subestados `0x27/0x25/0x24/0x23`, comparación `x2-2`, máscaras `0x8000/0x800`, parámetros `0x800/0x400/0xA00/0xD0/0xB0`, motion `0x307/0x305`, acciones `1/0x18`. |
  | `0x0C` | `00B17330` | `08F0D9A8` | recepción/control: mismos casos `0xD0/0xCF/0xCE/0xCD/0xCC`, `8.0`, `32768/27306.668`, motion `0x3A0`, salidas `1/7/0x1B/0`. |
  | `0x0D`, `0x44` | `00B0D370` | `08F01618` | tackle: subestados `5/0x13/0x12`, motions `0x2DE/0x2DD`, acciones `0/1/0x11`; `08F01618` no lee el byte de acción. |
  | `0x0F`, `0x43` | `00A66AC0` | `08E511A8` | ir al balón: misma puerta inicial (`0x240000`, `<0x21`, `+0x9000`), selección de balón/oponente, salidas `1/0x1B`; PES 6 añade umbrales `0x1100/0x2000`. |
  | `0x10` | `00B4C8C0` | `08F3DCA8` | mismos cuerpos para subestados `0x50/0x40/0x71/0x70/0x62/0x61/0x60`, umbrales `0x29/13465/0x1E`, acciones `1/0x18/0xFD`. |
  | `0x14` | `00B49330`→`00B486D0` | `0900BFF8`→`0900B8C8` | wrapper de dos llamadas; mismo núcleo con subestados `0x40/0x31/0x38/0x21/0x30..0x3B`, acciones `1/0x18/7` (PES 6 añade `0x39/0x3A`). |
  | `0x8A` | `009E19F0`→`009E9D30` | `08DE95F0`→`08DEF058` | el dispatcher por defecto de ambos trata explícitamente `0x8A`; handlers con mismos subestados `0xFE/0xFF`, velocidad `x0x5F`/`x0x5D`/100, desplazamiento `-0x1C7`, motion `0x2A6` y salida `0x9E`. |
  - **`0x37` → `0x44`**: PES 5 `00AF8B40` encamina `'7'` (`0x37`), `'D'` (`0x44`) y
    `'\r'` (`0x0D`) al mismo handler `00B0D370`; dentro de `00B0D370` solo se distingue
    `0x0D` (`pcVar18[0x42] == '\r'`), de modo que `0x37` y `0x44` recorren exactamente la
    misma rama en PES 5. En PES 6 `08EEA348` encamina `'D'`/`'\r'` a `08F01618` (tackle,
    que no lee el byte de acción) y no tiene caso `0x37`; las 36 funciones PES 6 con
    escalar `0x37` lo usan como argumento/valor de `+0x1DD`/motion, nunca como acción
    `+0x16` (`action37_funcs.tsv`, `action37_context.txt`). Se adapta `0x37` a `0x44`
    (tackle vivo en PES 6), sin inventar otro ID.
- **Emparejamiento semántico de motions (Ghidra)**: el campo crudo `anim+0x30` de PES 5
  `008E9A30`/`008F0EB0`/`00BE2460`/`00B0D370` y PES 6
  `08D4EA40`/`08FB0B70`/`08F01618` da:
  | Motion | Resultado | Evidencia |
  |---|---|---|
  | `0x02C`, `0x230` | identidad | mismo grupo crudo `{0x22F,0x2D1,0x2C,0x230,0x39B}` en el switch `008E9A30`/`08D4EA40` (PES 6 añade `0x50`) y misma rama. |
  | `0x179` | identidad | caso crudo en ambos switches (`008EA3A0`/`08D4F554`); cambia la clasificación de juego (PES 5 acción 10, PES 6 acción 8), no el ID. |
  | `0x185` | identidad | caso crudo en ambos switches (`008EA380` acción 4 / `08D4…` acción 10) y ambos resolvedores lo incluyen en `{0x397,0x398,0x185,0x39D}`. |
  | `0x186` | identidad | caso crudo en ambos switches (`008EA364` acción 4 / `08D4EB34` otra rama `+0x20`), mismo ID. |
  | `0x188` | **sin equivalente → `-1`** | solo referencias crudas PES 5 (`008E9A30` `008EA394`, `008F0EB0` `008F1650`, `00BE2460` `00BE2F80`). En PES 6 las 9 apariciones de `0x188` en `game.ovl` no tocan `anim+0x30` (`08FBF3E8`/`08FC3FC0` lo usan como código canónico de `0x59B`; `08F44CE0` como argumento de helper; el resto son offsets de pila); `EBOOT.elf` tiene 14 apariciones y ninguna es motion crudo. El grupo análogo de `08FB0B70` omite `0x188`. Condición PES 5 inerte, sin inventar reenvío. |
  | `0x2D5`, `0x2D6`, `0x2D8`, `0x2D9`, `0x2DA`, `0x2DD`, `0x2DE` | identidad | mismas agrupaciones/orden y cuerpos en `008E9A30`/`08D4EA40` (`0x2D8`: `byte < frame` → llamada `6`; `0x2DA/0x2D9` → `0x10`; `0x2DC/0x2DB`; `0x2DE/0x2DD/0x2D5/0x2D7/0x2D6` → `6`); resolvedores comparten `{0x2D6,0x2D5,0x2D9,0x2DA,0x2DD,0x2DE}`. |
  | `0x2DF` | **sin equivalente → `-1`** | 0 referencias escalares en `game.ovl` y en `EBOOT.elf` (`FindImmRefs`); falta en `08D4EA40`, `08F01618` y en el grupo de `08FB0B70` (PES 5 `00BE2460` lo incluye en `{0x2D6,0x2D5,0x2DF,0x2DE,0x2DD,0x2DA,0x2D9}`, PES 6 omite solo `0x2DF`). Condición PES 5 inerte. |
  | `0x305`, `0x306` | identidad | mismos grupos/orden y cuerpos en el switch (`0x306` con `0x233/0x18F/0x203/0x308/0x30A/0x1C1`; `0x305` con `0x309/0x30B`); el resolvedor PES 5 usa `0x305/0x306`, el PES 6 comparte `0x306` y ambos switches contienen `0x305/0x306`. |
  | `0x397`, `0x398`, `0x39D` | identidad | mismos casos crudos y cuerpos (`0x39D` → llamada `0x60`; `0x398/0x397` → `0x10`) en el switch; resolvedores comparten `{0x397,0x398,0x185,0x39D}`. |
  - **Conclusión de motions**: los IDs crudos usados por el resolvedor PES 5 son un
    espacio numérico común (identidad) salvo `0x2DF` y `0x188`, que no tienen caso crudo
    PES 6 ni reemplazo en el grupo análogo; se marcan `-1` para no inventar reenvíos.
- **Implementación**: en `runtime/common/referee.c`, `contact_action_p6()` y
  `contact_motion_p6()` documentan la tabla PES 5→PES 6: `0x37→0x44`, identidad para los
  IDs verificados, `-1` para `0x2DF` y `0x188` (sin crudo equivalente PES 6) y `-1` por
  defecto para cualquier ID no verificado. Los predicados `contact_act_is()`/
  `contact_mot_is()` se usan en todas las comparaciones del resolvedor. La autoprueba
  `[refp5test] force` añade `p4map=1` (identidades, `0x37→0x44`, `0x2DF→-1`,
  `0x188→-1`, default `-1`, predicados) y un caso de resolvedor con acción PES 6 `0x44`
  + motion `0x2D8` (frame 0) que debe dar `force=2`, `base=8`. Herramientas Ghidra
  nuevas: `FindImmRefs.py`, `FindFieldConst.py`, `FindActionCompare.py`,
  `FindFieldScalarFuncs.py`, `FindFieldMulti.py`, `DumpList.py`.
- Verificación CI (`Emulador`, `refp5=1`, run `50323291054`, commit `ffc5691`): **PASS**:
  `[refp5test] force type=0 val=2 base=8 flag=1 dir=80 react_kept=1 p3map=1 p4map=1 dist_val=5 dist_base=8 flag_val=5 flag_base=16 ra_ok=1 ok=1`
  y `[refp5test] done PASS`. Versiones previas de Fase 4: `50313057518` (`728ccf0`),
  `50308523856` (`f9c3d67`) y `50298530459` (`1ef718b`), también PASS.

### Fase 5 — Validación en partido real y fidelidad sin animaciones (18/12/2026)

#### Telemetría nativa y validación CI

- **Telemetría**: `runtime/common/referee.c` define `struct ref_match_stats` con
  `frames`, `ticket`, `resolver`, `wrap`, `wrap2`, `res_force`, `res_type`, `codes[7]` y
  `bad_code`, activada solo con `PES6_REF_MATCH_LOG=1` en modo PES 5. Los hooks de
  contacto y wrappers solo incrementan cuando la telemetría está activa; `C_OUT()` cuenta
  salidas con `o_force`/`o_type` no nulos y `ref_match_tick()` clasifica el código de
  `pes5_foul_decision` (`<7` en `codes`, si no en `bad_code`), emite
  `[refp5match]` a los frames 30/120 y cada 300 con `fflush(stderr)`. No modifica
  decisiones ni el camino PES 6 y se reinicia tras la autoprueba.
- **`tools/ci/emu_run.sh` (`refp5=1`)**: hace dos lanzamientos separados en el emulador
  Android y sondea el log por evento con timeout `2*WAIT` (no `sleep` ciego):
  1. `PES6_REF_TEST=1`: espera `[refp5test] done (PASS|FAIL)` con PID vivo; guarda
     `out/cam_1.0/pes6_selftest.log` y exige `done PASS`.
  2. Partido real limpio con `PES6_REF_MATCH_LOG=1` (sin self-test): espera una línea
     `[refp5match]` con `frames>=300`, `resolver>=1` y `bad=0`, comprobando PID vivo;
     guarda `pes6.log`, `match_summary.txt`, capturas y `logcat.txt`, y exige
     `[gameplay] ... referee PES5`. El self-test se lanza aparte porque deja la
     simulación del partido detenida (sigue renderizando el mismo cuadro) tras ejecutarse.
- **Verificación CI previa (`refp5=1`, run `50392218266`, commit `4ffee63`)**: **PASS**
  con `[refp5test] done PASS` y
  `[refp5match] frames=900 ticket=1 resolver=1 wrap=1 wrap2=0 bad=0 codes=900/0/0/0/0/0/0`
  tras `frames=30/120/300/600` con contadores a 0. El partido real ejecutó ticket,
  resolvedor y wrapper PES 5; los 900 frames de decisión fueron código 0 (sin falta en la
  ventana capturada), sin códigos inválidos.
- **Verificación CI actual (`refp5=1`, run `50431484678`, commit `ea19b35`)**: incluye
  `force`/`type` en `[refp5match]` y `match_summary.txt`; resultado: **PASS** con
  `[refp5test] done PASS`, `[gameplay] controls PS2, referee PES5` en ambos lanzamientos y
  `[refp5match] frames=900 ticket=1 resolver=1 wrap=1 wrap2=0 bad=0 force=0 type=0 codes=900/0/0/0/0/0/0`
  (`force=0/type=0` indica salida nula del resolvedor en la ventana capturada, sin códigos
  inválidos). La autoprueba registró además
  `[refp5test] force type=0 val=2 base=8 flag=1 dir=80 react_kept=1 p3map=1 p4map=1 dist_val=5 dist_base=8 flag_val=5 flag_base=16 ra_ok=1 ok=1`.
- **Aislamiento por escena (19/12/2026)**: si el juego llama a una función enganchada
  PES 5 fuera de un partido (logo/menú/carga), `pes6_referee_*` ejecuta la función
  original PES 6 (`psp_orig_*`) en vez de aplicar lógica de partido a estado inválido.
  La guarda `pes5_match_context()` solo admite escena `8` (partido) o `15` (WIRELESS);
  dentro del partido el comportamiento PES 5 no cambia. Verificación `refp5=1`, run
  `50443897154` (commit `9c44402`): **PASS** con `[refp5test] done PASS`,
  `[refp5test] force ... p4map=1 ... ok=1` y
  `[refp5match] frames=900 ticket=1 resolver=1 wrap=1 wrap2=0 bad=0 force=0 type=0 codes=900/0/0/0/0/0/0`.

#### Fidelidad sin animaciones (`0x188`, `0x2DF`) — análisis Ghidra

- **`0x2DF` en resolvedor**: PES 5 `00BE2460` marca `bVar15=true` si el motion propio está
  en `{0x2D6,0x2D5,0x2DF,0x2DE,0x2DD,0x2DA,0x2D9}` y usa `bVar15` para el factor
  `1.5/2.0` (`fVar36`) de la fuerza. PES 6 `08FB0B70` tiene el grupo análogo
  `{0x2DE,0x2DD,0x2D6,0x2D5,0x2DA,0x2D9}` (`bVar12`, mismo factor `1.5/2.0`) sin `0x2DF`.
  `0x2DF` no tiene ninguna referencia cruda en `anim+0x30` en `game.ovl` ni `EBOOT.elf`
  PES 6 (0 coincidencias escalares en `FindImmRefs`), así que no hay motion PES 6 que
  pueda activar la rama PES 5; remapear otro ID sería inventar una equivalencia.
- **`0x2DF` en handler de tackle**: PES 5 `00B0D370` tiene el caso `sVar6 == 0x2DF`
  (timer `0x3E`, umbral `2*u16 < frame` → `FUN_008E9A30` si se supera; si no,
  `FUN_009C6110` con `sVar6*0xC+0x800`). PES 6 `08F01618` solo tiene `0x2DE` y `0x2DD`
  (timer `0x3C`) y carece de `0x2DF`; no existe estado PES 6 equivalente.
- **`0x188` en resolvedor**: PES 5 `00BE2460`, con acción `0x10` del oponente, marca
  `bVar11=true` si su motion está en `{0x188,0x397,0x398,0x185,0x39D}` (gate que evita
  la rama especial y entra en la rama de fuerza correspondiente). PES 6 `08FB0B70` tiene
  el grupo análogo `{0x397,0x398,0x185,0x39D}` (`bVar14=true`, línea `08FB0B70` sin
  `0x188`).
- **`0x188` en helper**: PES 5 `008F0EB0` trata el motion crudo `0x188` llamando a
  `FUN_008E9A30`; en PES 6 las 9 apariciones de `0x188` en `game.ovl` no tocan
  `anim+0x30` (`08FBF3E8`/`08FC3FC0` lo usan como código canónico de `0x59B` y
  `08F44CE0` como argumento de helper; `EBOOT.elf`: 14 apariciones, ninguna motion crudo).
  No hay estado crudo PES 6 equivalente que justifique un reenvío.
- **Cobertura aplicada**: al no existir estado crudo PES 6 equivalente, las condiciones
  PES 5 de `0x188`/`0x2DF` quedan inertes de forma deliberada; no se inventa una
  animación ni un ID sustituto. La autoprueba `[refp5test] force` con `p4map=1` verifica
  que `contact_motion_p6(0x188)==-1`, `contact_motion_p6(0x2DF)==-1`,
  `contact_mot_is(0x188,0x188)==0` y `contact_mot_is(0x2DF,0x2DF)==0`, mientras el caso
  de resolvedor con acción PES 6 `0x44` + motion `0x2D8` sigue dando `force=2`, `base=8`.
  PES 6 reproduce sus animaciones nativas y el modo PES 5 aplica sus reglas de
  contacto/derribo sobre los estados que PES 6 sí emite.
- **Límite de validación**: la telemetría CI acredita ejecución real del hook y de la
  toma de decisión en partido, no que en la ventana capturada ocurra una falta
  (`codes` fue todo 0 en los 900 frames); las ramas ligadas a `0x188`/`0x2DF` quedan
  cubiertas como inertes por evidencia binaria y prueba nativa, sin sustituir
  animaciones.

## Ajustes del modo PES5 (20/12/2026)

- **Ventaja (`00BDFF20`, `00BE0528..00BE086C`)**: el port no pitaba cuando PES 5 sí lo hace (sin
  cambios de posesión pasado `10*ml`, o con ticket en cola / fase distinta de 0). Corregido.
- **Acción `0x8A` (`00BE2BF8..00BE2D7C`)**: el port no pasaba por la comprobación de entrada de
  `00BE2CF8`, así que la fuerza salía 0 y ese contacto nunca se pitaba. Corregido; recupera el `x3`.
- Pendiente: corrida CI `refp5=1` y prueba en partido.
- **Cola de contactos (`00BDFB4C..00BDFB88`)**: PES 5 cuenta el historial que cubre el temporizador
  solo en la primera llamada tras el contacto (marca `00CA8F18`); el port lo contaba al vencer,
  sobre los frames transcurridos, como PES 6. Corregido (la marca vive en el port).

## Árbitro PES 6: balón no tocado (21/12/2026, regla propia del port)

Si el infractor no fue el último en tocar el balón (`08A2F619`), `08FAEC80` no aplica la resta de
10 a los contactos débiles (`08FAEE10..08FAEE7C`). No es comportamiento de PES 6 ni de PES 5.
Pendiente de prueba en partido (puede pitar choques leves).

## Árbitro PES 6: mínimo 50 (21/12/2026, regla propia del port)

Todos los árbitros menos Kazuki Ito (entrada 78 de la tabla `089C51A4`) juzgan los contactos con
valores de 50 como mínimo (bytes 0, 1, 3, 4, 5 y `0x0E..0x12` de `090BAC96`), solo durante
`08FB0B70` y `08FAEC80`. Los nombres están en el ISO en el mismo orden que la tabla.
Pendiente de prueba en partido.

## Árbitro PES 6: sin sesgo por bando (21/12/2026, regla propia del port)

Durante `08FAEC80`, `090B9C10` vale 0: el ajuste aleatorio de fuerza según el bando del infractor
queda en 0, para todos los árbitros. No afecta a `08FAD8C0` (ventaja). Pendiente de prueba en partido.
