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

## 3. Código exacto del estado Auto en el partido (confirmado)

- `game.ovl` funciones `0905EB20` (acumulador por equipo/slot/evento), `0905EF68` (lee el
  contador `float` en `0x090D92B0 + equipo*0x90 + idx*8`) y `0905EEB8` (segundo contador
  `0x090D92B4`, usado para el nodo 0x41a). `0901FC80` mapea `(equipo, slot)` a `idx` con la
  tabla `0x090C86B0`; los contadores se ponen a cero con `memset(288 B)` en `0905F01C` /
  `0905F04C` (cambio de periodo/descanso).
- El que aplica el cambio es `FUN_088490C8(chara_obj, param_2)` llamado para cada jugador desde
  los bucles de `08D5E98C`, `08F939D4` y `08F963DC`. Si `chara_obj+0x201 != 0` (camisa siempre
  suelta) no hace nada. Si es 0 (tucked o Auto):
  - `param_2 < 3` (contador truncado): `08827324(set, 0x13, 0x20001111)` y
    `08827324(set, 0x14, 0x20000000)` → recogida; además si `p[8]==2` deja 0xF visible y
    0x1D oculta, y si `p[0xC]==2` deja 0xB visible y 0x1A oculta.
  - `param_2 >= 3`: invierte el par → **camisa suelta** (0x14/0x1D/0x1A visibles y
    0x13/0xF/0xB ocultas).
- **No toca `chara_obj+0x201`**: solo cambia los bytes `state[cat]` del estado de visibilidad
  del nodo (`set+0x14` → `pair[i]+4` es el array de bytes por categoría que escribe
  `08815F6C`). Por eso `o[0x201]` sigue siendo el valor inicial (0/1) y el runtime antiguo
  basado en `pes6_ps2vis(o,p)` no veía el cambio.

## 4. Implementación

- `runtime/common/ps2vis.c|h`: `pes6_ps2vis_live(bits, state_vis)` sustituye solo las
  categorías de camisa (`0x0B, 0x0F, 0x13, 0x14, 0x1A, 0x1D`) por los bytes reales
  `state_vis[cat]`.
- `runtime/common/ps2body.c`: `lookup_bits()` devuelve también el puntero `state` del estado
  de visibilidad; `hook()` lee `psp_mem_ptr(state, 30)` en vivo en cada primitiva y aplica
  `pes6_ps2vis_live()` (así el VIF sigue el estado Auto sin depender del valor inicial).
- `runtime/common/p6mbody.c|h`: nueva `pes6_p6mbody_mesh_live(b, node, cat_bits, state_vis,
  anim, time)` que aplica `pes6_ps2vis_live()` antes de construir/cachear la variante P6M.
- `tools/ps2/vif_to_p6m.py`: al escribir `--p6m` con `--cats`, siempre añade las categorías
  de las dos variantes de camisa (`0xB, 0xF, 0x13, 0x14, 0x1A, 0x1D`) e imprime aviso; sin
  `--cats` ya salen todas las secciones.

## 5. Pruebas

- `vif_to_p6m.py analyze build/lod_test/body0996_orig.vif --p6m tmp/lod0_both.p6m` (sin
  `--cats`): **3 820 v / 3 833 tri, 72 secciones**, secciones de camisa 0x68:19/20,
  0x79:15/29 y 0x7c:11/26; `p6m validate --profile full`: **PASS**.
- `--cats 0,1,2,3,5,12,17,19,21,31,34,35,40,49,53` -> añade 0xB,0xF,0x14,0x1A,0x1D:
  **1 678 v / 1 797 tri, 27 secciones**, ambas variantes presentes; `validate full` PASS.
- Previas 1200x1200 (solo cambia cat 19/20): `tmp/shirt_tucked.p6m` (1 585 v/1 689 tri) y
  `tmp/shirt_untucked.p6m` (1 584 v/1 687 tri), `p6m validate --profile full` PASS cada uno;
  comparación visual en `/storage/emulated/0/Download/preview_camisa_recogida_vs_suelta.png`
  (la camisa suelta tapa el borde superior de la pantaloneta).
- Harness host con `pes6_p6mbody_load`/`pes6_p6mbody_mesh_live` sobre `tmp/lod0_both.p6m`:
  con `state_vis[19]=1,state_vis[20]=0` da 52 tri/40 v (`uid=1`); con `state_vis[19]=0,
  state_vis[20]=1` da 50 tri/39 v (`uid=2`) → PASS.
- `cc -fsyntax-only` OK en `ps2body.c`, `p6mbody.c`, `ps2vis.c` (solo warning previo de
  `vifmods.h`). Prueba en partido real/emulador pendiente de confirmar con el dispositivo.

## 6. Corrección (21/12/2026): dónde está la visibilidad viva

El puntero `set+0x14[i]+4` (el mismo que `body_chunk_draw` recibe en `r6`) es un **objeto de estado**,
no el arreglo. `08815F6C`/`08815F7C` hacen `sb`/`lbu` en `*(estado+4) + cat`, con `modelo+0x40`
entradas. El port leía el objeto como si fuera el arreglo, y podía mostrar `19` y `20` a la vez.
Ahora `p6mbody.c` lee `*(estado+4)` de la pieza (bloque) que sustituye. Prueba:
`tools/p6mbody_camisa_test.c` (compilar con `-DPSP_MEM_FAST`, `p6m.c`, `ps2vis.c`, `-lz -lm
-lpthread -Wl,--gc-sections -ffunction-sections`). Sin probar en partido.
