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

Nuevo pase en `render_bridge.c` + datos `runtime/common/ps2_shadow_data.h` (generado por
`tools/ps2/pes6_ps2_shadows.py header`):

- Mallas de `entry5316` con pesos rígidos a `t1`: bloque 1 (LOD día, 86 v/114 tri) y
  bloque 2 (noche, 67 v/28 tri) guardadas en espacio local de hueso (`inv_bind * pos`).
  El puente las deforma con el rig vivo (`t1w`/2048, misma convención que
  `render_mesh_set_live_rig`), las proyecta al suelo `y=0` y emite un lote de overlay
  negro con alfa `As/128` (blend source-over; `ZTEST` con profundidad del cuadro, sin
  escribir Z) antes de los lotes de clima.
- **Día despejado:** 1 copia con `L=(-1.28,+1.2)`, `H=100`, `C.y=28.16`.
- **Noche despejada:** 4 copias con `Lx=sx-X/5120`, `Lz=sz-Z/5120` (`sx,sz=±1`,
  `(X,Z)` traslación del hueso raíz) y `H=80`, `C.y=32.0`.
- **Alfa exacto del microcódigo VU1:** `alfa=trunc(clamp(C.y+C.x*Y_ps2,0,C.y))`,
  `Y_ps2=-y_mundo`, `C.x=C.y/H` (ver `docs/91`).
- Variables: `PES6_SHADOWS=0` desactiva el pase; stats `shadows`/`shadow_vertices` en
  `pes6_render_bridge_stats`; `game_bridge_test --shadow` y `--shadow --night` lo validan
  (CI `Render 3D`).
- **Pendiente:** curva exacta de `C.y` por distancia (hoy constante máxima), sombra del
  balón, lluvia/nieve (máscara circular `0x0081`), LOD 0 de repetición (bloque 0) y
  conectar clima/sombras sin los ganchos del GE.
