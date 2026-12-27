# 92 — Motor gráfico P6VK: sombras y clima integrados (26/12/2026)

El motor gráfico propio pasa a llamarse **P6VK** (Vulkan 1.1, P6M/P6PAK, común a
PES 6 y PES 2011). Vive en `runtime/render` y el puente de partido en
`runtime/common/render_bridge.c|h`.

## Morphs y clima (ya integrados antes)

- **Morphs:** sí, ya estaban integrados en el motor: `render_mesh_set_morph(s)` aplica los
  canales MORPH en CPU sobre la malla base y actualiza el buffer de vértices; el puente
  carga los 15 gestos de la cara P6M y los aplica por cuadro (`render_bridge.c`, caso
  `--morph` en `game_bridge_test`).
- **Clima:** `weather.c` dibuja lluvia/nieve/salpicaduras/vaho por el overlay del GE;
  `ge.c` los reenvía al puente con `pes6_render_bridge_capture_overlay_pts/_tex`, que
  crea lotes de overlay (color por vértice y textura opcional) y los dibuja con el
  `view_proj` del juego (`render_frame_scene_overlay`). Probado en CI con `--overlay`.
  Al retirar el GE falta conectar `weather.c` directamente a ese puente.

## Sombras dinámicas PS2 en P6VK (26/12/2026)

Pase exacto en `render_bridge.c`, `render.c/h` y datos `runtime/common/ps2_shadow_data.h`:

- **Datos:** bloques 1/2 (LOD día/noche) y bloque 0 (LOD 0, 3 trozos, 258 vértices / 262
  triángulos, hasta 4 influencias por vértice) exportados por `pes6_ps2_shadows.py header`.
  Rejilla de cobertura y blob de clima/luces del estadio salen al P6PAK desde
  `p6_import.py` (type 13 GRID y 14 BLOB; `assets.c/h` los indexa).
- **Alfa/C exactos:** `C.y = 128*v114*v118`, `C.x = C.y/(H*k)` (`k=1` jugador); `v114`
  por cobertura exacta de la rejilla (`FUN_00186a60/186fe0/186ce0`, lógica `[-30000,30000)`)
  y override de cámara de `FUN_001afdd0`; `v118` por el blob del estadio con
  `d = view_z/focal` y el punto de profundidad ancla + `0.512*altura_cm`.
  `alfa = trunc(clamp(C.y - C.x*y_mundo, 0, C.y))` (P6VK con `y` arriba +).
- **Luces y LOD:** día `L=(-1.28,+1.2)` y bloque 0 con LOD PSP 1 (cercano) o bloque 1
  con LOD 2..4; noche 4 copias bloque 2 con `Lx=sx-X/5120`, `Lz=sz-Z/5120` usando la
  posición de mundo del nodo (matriz del nodo `node+0x50`, no el hueso raíz).
- **Estado y orden:** `render_frame_scene_overlay_split` dibuja estadio → sombras
  (`depth_test=0`: ZTEST ALWAYS sin escritura Z, negro, blend source-over igual que
  ALPHA=0x44) → jugadores/balón → clima. Variables `PES6_SHADOWS=0`; stats
  `shadows`/`shadow_vertices`; CI `game_bridge_test --shadow [--night]` ya genera y usa
  variante 0 y 3 del estadio 2.
- **Balón:** malla real PS2 de la entrada **39** (`ps2_0_text.afs`: 156 triángulos / 80
  posiciones, radio 5.7886) exportada por `pes6_ps2_shadows.py header`; se coloca con
  el centro/rotación/radio del balón vivo y el mismo alfa VU1. `v114` por rejilla con
  la posición lógica del balón (`pes6_ball_obj` o centro de mundo), `v118` = valor
  cercano del blob; día 1 copia y noche 4 copias. `C.x`: día `Cy/(H*4)` y noche `Cy/H`
  (valores C de los savestates PS2 verificados contra los alfas GS 21 y 16..19).
- **Máscara 0x81 / lluvia-nieve:** las primitivas texturadas que el propio juego (PSP,
  código compartido con PS2) dibuja con el atlas 0x81 se capturan en `ge.c` (detección
  exacta del alfa 128x128 contra `runtime/common/shadow_mask_psp.h`, generado por
  `pes6_shadow_masks.py --psp-entry 5584 --header`) y se pasan al puente como lotes de
  sombra intermedios (`pes6_render_bridge_capture_shadow_mask`), conservando geometría,
  UV, color y textura. Así lluvia/nublado (punto), noche (estrella) y los blobs de
  contacto de día/noche usan el atlas real sin heurísticas.
- **Verificación local (27/12):** ejecución headless del juego recompilado en partido de
  lluvia (`PES6_WEATHER=rain`): la detección exacta de `ge.c` reconoce la textura 0x81 del
  juego y registra el quad real de tipo strip (4 vértices, UV `0.5..1 x 0..0.5` = forma
  `punto`, color `0x4CFFFFFF`, billboard de 30x30 unidades mirando a cámara). El atlas
  `shadow_mask_psp.h` coincide con el que sube el juego y la captura llega al puente.
  Pendiente: verificación visual en dispositivo y revisar el cierre del partido local
  tras esa primitiva (el run de depuración terminó con SIGSEGV en 8@431).
