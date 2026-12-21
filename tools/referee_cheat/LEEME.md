# Árbitro PES 6 como cheat (CWCheat, ULES00476)

`ULES00476_arbitro.ini` aplica en el juego original las tres reglas de `runtime/common/referee.c`
(estricto, regla del balón, sin sesgo de bando). Se genera con `python3 -I build_cheat.py game.ovl`
desde `referee.s`. Máscara de desactivación en `0x09E00000` (bit 1 estricto, 2 balón, 4 bando).

## Prueba en PPSSPPHeadless (local)
1. PPSSPPHeadless con `--press`, `--save-state` y `--debugger-run` (el de la rama `PPSSPP-test` de Yotakon/PES-PSP).
   El cheat solo corre con `--appendconfig=FILE` con `[General] EnableCheats = True` y `CwCheatRefreshRate = 77`.
2. Primer arranque: crear el Archivo Opciones (idioma + guardar; ver `docs/pruebas-ppsspp-sin-pantalla.md` en la rama `pes6-kitserver`).
3. Guardar un estado dentro del partido: `--press` del guion (match_ks.sh) con `--timeout-emulated=190 --save-state=match.ppst`.
4. Copiar el `.ini` a `<memstick>/PSP/Cheats/ULES00476.ini` y lanzar con `--state=match.ppst --debugger-run=PUERTO --appendconfig=...`.
5. `python3 test_cheat.py --port PUERTO`. No pulsar □ ni ○ en repeticiones (abren «guardar repetición»); si se abre, START sale de allí.
