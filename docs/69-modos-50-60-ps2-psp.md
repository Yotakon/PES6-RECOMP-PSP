# 69 — Modos de frecuencia (15/30/50/60 Hz): PES 6 PS2 y PSP

Investigación pedida: comprobar si en PES 6 **PS2** los 60 FPS son un modo del motor (sin lógica
duplicada) y si **PSP** tiene el mismo mecanismo, de forma que activar ese modo baste para 60 FPS.

Fuentes verificadas:
- ISO PS2 `/sdcard/ROMs/PS2/Pro Evolution Soccer 6 (Spain).iso` (`SYSTEM.CNF`: `VMODE = PAL`).
  Su `SLES_543.62` (3 057 568 B, SHA-256 `764abd5c…1ca2f9`) es idéntico a `~/pes6data/SLES_543.62`.
- Overlays PS2 de `~/pes6data/over_PS2.afs` (67 extraídos; `game.ovl` en base `0x0099C000`).
- Ghidra 11.2 + `ee-reloaded` (R5900), proyecto `build/ghidra_sles_r5900`, `Xrefs.py`; PSP:
  `build/EBOOT.elf` (ULES00476, base `0x08804000`) y proyecto `build/ghidra_proj`.

## PS2 (`SLES_543.62`): función de frecuencia y selector

`match_set_frame_rate` está en **`0x0027CE20`** (`FUN_0027ce20`):

| `a0` | Hz | `fps` (u8 `0x00591DF0`) | paso `60/Hz` en `*0x00533050` | divisor `(Hz/60)·256` en `0x00591BEC` |
|---|---|---|---|---|
| 3 | 15 | 15 | 4,0 | 64,0 |
| 2 | 30 | 30 | 2,0 | 128,0 |
| 1 | 50 | 50 | 1,2 | 213,333… |
| otro (0) | 60 | 60 | 1,0 | 256,0 |

Además escribe las mismas constantes de física que la PSP: `0x00591BF8 = 0x4A8AE4C4`,
`0x00591C00 = 0x49AAE600`, `0x00591C04 = 0x43340000` (180,0).

**Selector de modo:** `FUN_0027CF30` guarda `a0` en `0x00591BE0` y salta a `0x0027CE20`:
- `a0 == 1` → llama con modo **1 (50 Hz)**;
- cualquier otro → llama con modo **0 (60 Hz)**.

**Arranque:** `FUN_001F9150` (llamado desde `0x001B479C`) lee el modo de vídeo con
`FUN_001CDAA0` (`0x00529AA8`):
- modo de vídeo 0 → selector(0) → **60 Hz**;
- modo de vídeo ≠ 0 → selector(1) → **50 Hz**.
Después copia la tabla **`0x003C54C0` = bytes `{60, 50}`** a `0x00591BE4` (Hz de pantalla).
`FUN_001204C0` fija al inicio `0x00529AA8 = 1` (PAL), por eso el arranque PAL queda en 50 Hz; el
modo 0 es el de 60 Hz.

**Xrefs de Ghidra en `SLES_543.62`:**
- `0x0027CE20`: único llamador `0x0027CF48` (dentro de `FUN_0027CF30`).
- `0x0027CF30`: únicos llamadores `0x001F9450` y `0x001F9460` (dentro de `FUN_001F9150`, arranque).
- Búsqueda en los 67 overlays de `over_PS2.afs`: **0** llamadas `jal`/`j` y **0** punteros a
  `0x0027CE20`/`0x0027CF30`. Las ramas de 15 y 30 fps existen en la función, pero **no tienen
  llamador** en este build PS2 PAL; el juego PS2 solo elige 50 o 60 Hz al arrancar.

**La lógica no se duplica:** el motor PS2 lee el divisor y el Hz para escalar el juego.
- `0x00591BEC` (divisor) se lee en `0x00299F28/4C`, `0x002A1064/88/B0/D8` (`lwc1`).
- `0x00591BF8` (constante de gravedad) se lee en `0x00285FF4/286038/286978/2869C0`.
- `0x00591BE4` (50/60 Hz) tiene 65 lecturas `lbu` en el ELF (p. ej. `0x002032E0`, `0x00262718`,
  `0x00270FE0`, `0x002742BC`), usadas como factor temporal.
- `0x00591DF0` (`fps`) solo se escribe en `0x0027CEBC` (no tiene lecturas directas en el ELF).

## PSP (`EBOOT.elf`, ULES00476): mismo motor, selector distinto

`match_set_frame_rate` en **`0x088E6CAC`** (`FUN_088e6cac`) es el mismo código con los mismos
cuatro casos: `3→15`, `2→30`, `1→50`, `0→60`; escribe `fps` en `0x08A2F5FC`, paso en
`*0x089C11AC` y divisor en `0x08A2F3F8`, con las mismas constantes `0x4A8AE4C4`, `0x49AAE600`,
`0x43340000`.

**Diferencia clave — selector `0x088E6D98` (`FUN_088e6d98`):**
- guarda la configuración en `0x08A2F3EC`;
- si la configuración es 1 → llama al modo **1 (50 Hz)**;
- **si no es 1 → llama al modo 2 (30 Hz)**, no al modo 0.
Por eso el EBOOT PSP normal nunca entra en la rama de 60 Hz, aunque la rama existe y es idéntica
a la de PS2. Además, la preparación del partido copia la tabla **`0x08999F70` = `{30, 25}`** a
`clock_unit` (`0x08A2F3F0`, indexada por el mismo modo de vídeo); en PS2 la tabla equivalente es
`{60, 50}`. La PSP trabaja a media frecuencia de pantalla (30/25) y por eso el reloj y los
temporizadores usan esos valores.

**Otros dos frenos exclusivos de PSP:**
1. **Límite de presentación a 30 FPS:** el paso del partido llama a `FUN_08814AE4`, que pone la
   bandera `0x089D7798`; `FUN_08814980` (flip) espera un segundo vblank si la bandera está activa.
   Hay que saltar esa llamada cuando el motor está a 60 Hz (o no llamar a la función).
2. **Editar reinicia a 30:** `edit.ovl` llama directamente a `match_set_frame_rate(2)`; al salir
   nadie devuelve el modo a 60. Las llamadas de PS2 a `match_set_frame_rate` no existen en los
   overlays, por eso PS2 no tiene este problema.

## ¿Basta con activar el modo en PSP?

Para el **núcleo de simulación**, sí: la rama de 60 Hz ya escala paso (`1,0`), divisor (`256`) y
constantes de física; no hay que duplicar la lógica. Pero en PSP **no basta un solo byte**:
- el selector debe pedir el modo 0 (60 Hz) en lugar de 2 (30 Hz);
- la tabla de reloj debe quedar en `{60, 60}` (o `clock_unit = 60`) para que el reloj no vaya al doble;
- hay que desactivar el límite de dos vblanks (`0x089D7798` / `FUN_08814AE4`);
- hay que reaplicar el modo si se pasa por `edit.ovl`;
- y el código de `game.ovl` de PSP tiene mecanismos con incremento fijo por paso (potencia de tiro,
  ventana de R×2, fundidos, lecturas de anticipación) que en PS2 están pensados para 50/60 pero en
  PSP se compilaron para 30 Hz; necesitan compensación (ya implementada en `runtime/common/rules.c`,
  docs/42 y el parche `PES6PSP` de la rama antigua).

El port actual ya activa exactamente ese modo 0 con `pes6_sim_force_60()` (`runtime/common/pes6_game.h`):
escribe `fps=60`, `clock_unit=60`, tabla `{60,60}`, divisor `256`, paso `1,0` y limpia `0x089D7798`,
más las compensaciones de `rules.c`. No falta una segunda lógica de 60 FPS: es el mismo modo del
juego, con los parches de presentación y de paso fijo que la PSP necesita y PS2 no.

## Reproducir

```bash
# Xrefs PS2 (proyecto ya analizado; evita relanzar el análisis completo)
vendor/ghidra/support/analyzeHeadless build/ghidra_sles_r5900 PES6 -process SLES_543.62 \
  -scriptPath tools/ghidra -postScript Xrefs.py 0x27ce20 0x27cf30 0x3c54c0

# Xrefs PSP
tools/ghidra/ghidra.sh Xrefs.py 0x088E6CAC 0x088E6D98 0x08999F70
```
