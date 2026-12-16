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

- **Decisión 1 (tipo > 2)**: PES 5 llama a `FUN_00bdcfc0` (contadores de tarjetas + `FUN_00c1da40`);
  en un partido normal devuelve 1/2 y la decisión devuelve **1 (falta inmediata)** para tipo 3 y 4.
  PES 6 solo devuelve 1 para tipo 4, y para tipo 3 únicamente si el flag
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
    Se omiten solo efectos de presentación/red PES 5 sin equivalente directo (`00B4F7D0/7A0`,
    `00C1A2E0`, avisos de comentarista); el silbato/reanudación usa las funciones PES 6.
  - Tarjetas `00BDCFC0` → `pes5_card_book()`: incrementa amarilla/roja en los campos PES 6
    `slot*0x348 + team*0x6900 + 0x08A3022D/2E` (los que lee `08FAB160`); `00C1DA40` se aproxima
    contando expulsados por equipo (si llegan a 7 devuelve 0, abandono; si no 1, falta). Se aplica
    igual que en PES 5 tanto en la decisión (tipo >2) como en el despacho (`00BDD160`).

### Cheat PPSSPP y prueba

`tools/referee_pes5/ULES00476_pes5.ini` (generado por `build_cheat.py` desde `pes5ref.c`) monta una
cueva MIPS compilada con psp-gcc en `0x09E01000` (datos/contadores en `0x09E00000`) y parchea
`0x08FAEC18` con `j 0x09E01018`. En `0x09E00000` se elige el modo: `0` = decisión original PES 6
(`0x08FAD8C0`), `1` = decisión PES 5 portada. Contadores en `0x09E00004` (llamadas), `+0x08`
(último código) y `+0x0C..+0x24` (cuentas de códigos 0..6).

Para que PPSSPPHeadless cargue el cheat y el partido:

- Memstick con `PSP/SAVEDATA` (si falta, la escena 2 se queda esperando el flujo de memory card),
  `Cheats/ULES00476.ini` o `PSP/Cheats/ULES00476.ini`, y `--appendconfig` con
  `[General] EnableCheats = True`.
- Se llegó al partido por el guion de `tools/ppsspp_drive.py` (escena 4) y se guardó un estado en
  la escena 8 (partido en juego) con `game.state.save`; con `--state` se carga directo.
- Prueba reproducible con `tools/referee_pes5/test_foul.py --port PUERTO --mode 0|1`:
  inyecta un ticket tipo 3 con balón en estado 2 (flag de tarjeta a 0, `088FBFD4()=0` para que
  PES 6 sea determinista). Resultado medido en `ULES00476.iso`/PPSSPPHeadless b912959:
  - `--mode 0 --expect 3`: **código 3** (rechazada, sin silbato), cuentas `[21,0,0,1,0,0,0]`.
  - `--mode 1 --expect 1`: **código 1** (falta inmediata), cuentas `[12,1,0,0,0,0,0]`.
  El hook se ejecuta en cada cuadro del partido (contador de llamadas subiendo) y el modo PES 5
  corre sin caídas.
