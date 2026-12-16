# 60 — Gameplay nativo: controles PS2/PSP y árbitro PES6/PES5 (16/12/2026)

Categoría nueva **Gameplay** en el menú previo (`launcher.c`, `CAT_GAME`), con dos filas nativas:

- **Controles**: `PS2` / `PSP`. `PS2` mantiene el mapeo PS2 cuando hay mando con stick derecho/L2/R2
  (cancelar R1+R2, gestos con stick derecho); `PSP` desactiva esa inyección y usa las combinaciones
  originales de PSP (R×2, ○+△, stick izquierdo Type 2/3). Se guarda en `settings.txt` como
  `game_controls=0|1`.
- **Árbitro**: `PES6` / `PES5`. Se guarda como `referee=0|1`. `PES6` ejecuta el `foul_check` original;
  `PES5` instala un hook C (`runtime/common/referee.c`) que porta la decisión de faltas de PES 5
  (`game.ovl` Ghidra `0x00BDED10`, despacho `0x00BDFF20`, `referee_frame` `0x009C9ED0`) sobre el
  estado de PES 6 y reutiliza los helpers de PES 6 por `psp_dispatch`. El umbral del código 5 usa
  `0x14` como PES 5 (frente a `0x15` de PES 6).

**WIRELESS**: el protocolo pasa a `P6N8` (`net.h`), exclusivo de este fork. CAPS añade el bit
`CAP_REF_PES5` y avisa si los dos extremos eligen árbitros distintos. Los controles son locales.

**Ghidra**: proyecto PES 5 PS2 en `build/ghidra_pes5`; utilidades nuevas
`tools/ps2/ps2_overlays.py`, `tools/ghidra/DisableSlowAnalyzers.py`, `tools/ghidra/FindConstRefs.py`;
`ExportCallGraph.py`/`ExportDecomp.py` aceptan UTF-8 (y `ExportDecomp.py` tamaño máximo opcional).
