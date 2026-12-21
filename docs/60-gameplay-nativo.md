# 60 — Gameplay nativo: controles PS2/PSP y reglas del árbitro (16/12/2026)

Categoría nueva **Gameplay** en el menú previo (`launcher.c`, `CAT_GAME`), con dos filas nativas:

- **Controles**: `PS2` / `PSP`. `PS2` mantiene el mapeo PS2 cuando hay mando con stick derecho/L2/R2
  (cancelar R1+R2, gestos con stick derecho); `PSP` desactiva esa inyección y usa las combinaciones
  originales de PSP (R×2, ○+△, stick izquierdo Type 2/3). Se guarda en `settings.txt` como
  `game_controls=0|1`.

El árbitro PES 5 portado se eliminó el 21/12/2026 (está en el historial de git). Las reglas
propias del árbitro PES 6 están abajo.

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
