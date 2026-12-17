# 79 — Camisa por dentro/fuera y suciedad en PES 6 (17/12/2026)

Comprobación con Ghidra y datos reales antes de tocar el pipeline P6M.

## 1. Camisa por dentro / fuera en el modelo

- El modelo de cuerpo lleva **dos variantes de camisa** en el mismo VIF/P6M:
  - nodo `0x68` cat `19` (`0x13`, camisa recogida, baja hasta y≈438) vs cat `20` (`0x14`,
    camisa suelta, cubre hasta y≈378);
  - variantes de la espalda: nodo `0x79` cat `15`/`29` (con `p[8]==2`) y nodo `0x7c`
    cat `11`/`26` (con `p[0xC]==2`).
- La elección está en `pes6_ps2vis()` (`runtime/common/ps2vis.c`): usa `o[0x201]` para mostrar
  `19`/`20`, `15`/`29` y `11`/`26`. Coincide con la función real de la PSP `08935CF0`/`08935D18`
  (Ghidra: lee `s3+513` y llama a `08827324(set, cat, mask)`).
- `chara_obj+0x201` lo inicializa `088D992C` (Ghidra) desde `ficha+0x1D bit7`; en la ficha del
  partido (`0x08A30158 + equipo*0x6900 + slot*0x348`) el byte `+0x1D` viene del registro de
  opciones `+0x59`: los 7 bits bajos son el peso (comprobado en el save real: 70..87 kg) y el
  bit 7 es el flag de camisa suelta (3 jugadores de 5000 lo llevan a 1 en el save de prueba).
- **Por qué con los modelos VIF no se veía el cambio:** `ps2body.c` calcula una máscara fija con
  `pes6_ps2vis(o,p)` y la cachea por estado de visibilidad; ignora los bytes reales de visibilidad
  del modelo PSP (`set+0x04` estados; puntero en `set+0x14`, array de bytes por categoría escrito
  por `08827324` -> `08815F6C`). `p6mbody.c` todavía no está enganchado a `player_parts`.
- **Pendiente:** localizar el código exacto que cambia el estado «Auto» durante el partido (y si
  vuelve a recoger al descanso, como se reporta para PES 6/WE10) para replicarlo leyendo la
  visibilidad real del estado o replicando el cambio de categoría en el runtime P6M. No es un
  falta de geometría en el P6M LOD 0: las dos variantes están en el modelo completo; hay que no
  filtrarlas con `--cats` al convertir para runtime.

## 2. Suciedad (barro) de la equipación

- Comprobado en PES 6 PSP (`build/EBOOT.elf`, overlays, modelo de cuerpo `1129`) y en el ELF PS2
  (`SLES_543.62`): no hay código ni cadenas ni capa/piezas de suciedad; las texturas de kit son
  una sola imagen K por kit (`256x128` + mip `128x64` + guantes), sin segunda capa de barro.
- PES 5 PS2/PES 4 sí la tenían; foros de la época (WE10, mayo 2006) confirman que Konami la quitó
  ya en WE10/PES 6 de PS2. No es una pérdida del conversor VIF/P6M.
- Si se quiere en el port, habría que **recrearla** en P6M (overlay de textura/material de barro
  ligado a deslizamientos/clima), no recuperarla del juego.

## Pruebas

- Ghidra (EBOOT): `088D992C`, `08935CF0`, `08935AE8`, `08827324`/`08827364`, `08815F6C`,
  `088285B4`. Save real `tmp/mspes6/PSP/SAVEDATA/ULES004760013000/DATA.BIN`: byte `+0x59`,
  3 jugadores con bit 7 a 1.
- Comprobación de cadenas/recursos de suciedad en EBOOT/ELF PS2: 0 coincidencias (solo
  «Manchester United»).
