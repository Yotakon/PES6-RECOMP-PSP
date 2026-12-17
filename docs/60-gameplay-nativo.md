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
      roster `0892DE48(team)+0x8C` (23 jugadores), condición `088E12B0(sheet+0xF0,1)`, flags
      `+0x14/+0xD4/+0xD5/+0xD6/+0xD7/+0xF8/+0xF9`, cambios en `0x08A2F6F6/6F8` y registros
      `0x08A2F2B0 + team*0x8B + n*8 (+0x52/+0x53)`, máximo `0x08A2F3DB`, total `088FC130`,
      `is_net_match` `0893E9B0`. Se consultan los dos campos de jugador `+0x52/+0x53` de cada
      cambio (PES 5 solo lee `+0x52` en su registro de 0x14 bytes).
    - `00BDD160` → `pes5_bdd160_book()`: `08F3FEE8(0)`, copia `u16 sheet+0xE6 → +0xE4`
      (`+0xDE → +0xDC` PES 5), y para tipo 3/4 ejecuta la secuencia de los manejadores PES 6 de
      tarjeta (`09003040/06340/06780`): `08FAB6E8`, `08FAB4F8`, `088DDD10(0,0)`, el bloque
      `08DB50B8 → 08FE5C18 → 08DB52A0 → 088E20FC`, y fija `08A2F5DC=1`,
      `08A2FF05=1`, `08A2FF06=team`, `08A2FF07=slot`.
    - La cola de tarjetas PES 5 `00C1A2E0/00C19B20/00C19B80` y los callbacks de red
      `007EC9C0/007EEEC0/007F6EC0/007F5820` no se replican por separado: sus efectos PES 6
      equivalentes ya quedan cubiertos por los manejadores de tarjeta directos y por el aviso de
      red `08FAB160` / `08C45FF0` que dispara `pes6_whistle_present()`. La fase PES 5
      `00A0EBB0(1,6)` también queda cubierta por `stoppage_start` PES 6 (`090091B8` →
      `08DFDEA0(1,10)`), que es el estado de parada real de PES 6.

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
`[refp5test] done PASS` en `pes6.log`. La autoprueba inyecta el mismo ticket tipo 3 que el cheat,
comprueba la decisión PES 6 original, la decisión PES 5 normal, el caso de menos de 7 jugadores
(`00C1DA40=1`) y reserva una tarjeta con `pes5_bdd160_book()`; restaura todo antes de continuar.

Ejecución CI `49883359514` (`Emulador`, `refp5=1`, 11m39s): **success**. Líneas medidas en el
emulador:

```
[gameplay] controls PS2, referee PES5
[refp5test] pes6_code=3 pes5_code=3 pes5_short_code=1 card_ok=1 card_yellow=0->1 card_globals=1/0/0
[refp5test] done PASS
```

Esto valida en el APK nativo (x86_64) la decisión PES 5, el caso de abandono por `00C1DA40` y la
reserva de tarjeta con `08FAB6E8`/`08FAB4F8` sin caídas; no solo el cheat de PPSSPP.

## Revisión de combinaciones PS2 → PSP (17/12/2026)

Estado del modo **Controles = PS2** (`rules.c`):

| Combinación PS2 (mando real) | Traducción PSP que espera `game.ovl` | Estado |
|---|---|---|
| R1 + R2 | ○ + △ (super cancel) | **Hecho**: `cancel_site` en los 24 sitios `andi 0x3000` |
| Stick derecho | pase manual / gestos (Type 2/3) | **Hecho**: `stick_dirs_ps2` (filas 1/0/3/2/5/4/7/6); falta probar en partido con mando real |
| R2 mantenido / R2 | control lento / parar balón | **Hecho**: R2 real inyectado en `ctrl_read_ps2`; en PS2 se anula R×2→R2 (`command_r2_window`) |
| L2 | SELECT (semi-auto) | **Hecho**: `PES6_BTN_MAP[8] = 8` (L2 alimenta el bit 0x100) |
| L2 + R1 | SELECT + R = Attack-strong | **Hecho** por el mapeo L2→SELECT y R1→R |
| **L2 + R2** | SELECT + L = Defence-strong | **Falta**: hoy llega SELECT + R2 (`0x100|0x200`), no SELECT + L (`0x100|0x400`) |
| **L2 + △/○/×/□** (4 estrategias manuales) | SELECT + cruceta (↑/→/↓/←) | **Falta**: los botones de cara llegan como acciones (0x1000..0x8000) y no como dirección; hay que fijar el orden PS2→PSP (probarlo contra `game.ovl` PS2/PSP antes) |

Pendiente también: confirmar que las estrategias manuales y la defensa fuerte no se solapan con
otras órdenes cuando L2 está mantenido, y probar las combinaciones con mando PS2/PS3 real.
