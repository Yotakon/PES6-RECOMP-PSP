# 78 — Sombras dinámicas de PES 6 PS2 en el runtime (17/12/2026)

Implementación de las sombras de jugadores y balón descritas en `docs/66` (`g033` del GS dump de
Nou Camp) en el port nativo PSP. El juego PSP no hacía este pase: dibujaba una textura simple
debajo del jugador.

## Qué se añadió

- **`runtime/common/shadows.c|h`** (nuevo módulo, en CMake desktop y Android):
  - Lee cada cuadro las posiciones vivas de los 23 personajes (`pes6_chara_at`) y del balón
    (`pes6_ball_obj`), con `y` negativa hacia arriba y cesped en `y=0`.
  - Plantilla humanoide de 18 vértices / 24 triángulos (3 anillos de 6: pies, hombros, cabeza),
    altura 650 u (coherente con cabeza a 600–680 en docs/21 y bbox PS2 y −18..674 en docs/76),
    orientada con `chara->facing` (ángulo 16 bits).
  - **4 copias por jugador** (4 focos de estadio, direcciones en los 4 cuadrantes) proyectadas
    al suelo: desplazamiento horizontal = altura sobre el cesped × dirección; en los pies las 4
    coinciden y forman la estrella/X de PS2.
  - Alfa PS2 por altura: 10 en pies, 5 a media altura, 0 en cabeza; factor por profundidad de
    cámara `clamp(4400/depth, 0.75, 2.3)` (lejano ~1, cercano ~2.2 como en el dump) y
    conversión a alfa PSP `×255/128`.
  - **Balón**: disco de 10 lados de radio 30 u, 4 copias desplazadas por la altura del centro
    sobre el radio (en reposo coinciden); alfa base ~9.5×factor.
  - Variables: `PES6_SHADOWS=0` desactiva el pase; `PES6_SHADOW_LOG=1` registra cada 10 s
    `[shadows] N jugadores con sombra, M vertices`.
- **`ge.c` / `ge.h`**: nuevo callback `pes6_ge_set_shadow(fn)` (misma firma que el overlay de
  clima). `ge.c` extrae `overlay_pts_draw()` y lo usa para sombras y clima; las sombras se
  dibujan después de la escena P6M y antes del overlay de lluvia/nieve, con el mismo estado
  world-space (`ztest GEQUAL`, `zwrite=0`, blend source-over, `gouraud=1`, sin textura/fog).
  Con color negro (`Cs=0`) el blend source-over equivale a `Cd*(1-As/255)` (multiplicativo PS2).
  `OVERLAY_MAX` sube a 8192 (22 jugadores × 4 × 72 + balón = 6 456 vértices máximo).
- **`runtime/desktop/main.c` y `runtime/android/main.c`**: llaman a `pes6_shadows_init()` tras
  el GE; CMake incluye `shadows.c`.

## Pruebas

- `shadows.c`: `cc -std=c11 -Wall -Wextra -fsyntax-only` limpio; `ge.c`: sintaxis OK (solo
  avisos preexistentes de la ruta GPU).
- Harness host con memoria de invitado simulada (23 personajes + balón en partido):
  `6456` vértices (`2152` triángulos), `4872` con alfa > 0, `y=-1.5` en todos, sombra del
  jugador de prueba en bbox `x -2237.8..-1749.4`, `z 1862.6..2123.9` alrededor de su posición
  `(-2000, 2000)`.
- Pendiente: verificación visual en partido (CI/emulador o teléfono) de la estrella bajo los
  jugadores, sombra del balón y que el z-test contra el cesped oculte lo tapado por jugadores;
  si la textura simple de la PSP molesta, se puede ocultar más adelante.

## Corrección de escala y coordenadas (17/12, tras probar v1.1.39-beta)

- **Síntoma en dispositivo:** las sombras se movían sin lógica por toda la pantalla como manchas
  grandes; no salían bajo los jugadores. La causa era de unidades, no de la proyección: el render
  nativo P6M/GE trabaja en unidades de mundo (1 u ≈ 2 cm) con el campo en x ±2 693 y z ±1 746
  (`tex_1002711` de `stadium_02_slot08.p6m`), mientras que `chara->pos` y `ball->pos` están en
  unidades de lógica (campo x ±13 465; `2693.0625 / 13465.3125 = 0.2` exacto). Además la altura
  real del jugador en el mundo es ~86 u (`docs/76`: bbox PS2 673 u × 0,128 = 86 u), no 650 u.
- **Arreglo (`runtime/common/shadows.c`):** `LOGIC_TO_WORLD=0.2` para posición de jugadores y
  balón; plantilla `SHADOW_H=86` u; ancho de anillos 4/5,5/3 u (silueta estrecha ~0.16 H);
  balón `BALL_R=6.4` u (32 u lógica), altura de reposo 32 u lógica; brazos de los 4 focos
  ~0,85..1,0 H (`LIGHT_DIR` en los 4 cuadrantes), factor de distancia `3300/depth` (0,8..2,3).
  Con la cámara real las sombras quedan bajo los pies y a la escala del cuerpo (~179 px de alto
  de jugador en el GS de 640×480 frente a brazos de ~150 px del `g033`).
- **Ghidra (proyectos `build/ghidra_sles_r5900` y `build/ghidra_ps2_game`):** en `SLES_543.62`
  las pasadas de capas `0x002d8bd0/0x2d8c60/0x2d8cf0/0x2d8d80` (registradas por `0x2d8f60/8fb0`)
  usan `FUN_001ceb90` (estado base), `FUN_001cebf0` (ZTEST=ALWAYS), `FUN_001cebd0(2)` y
  `FUN_001d3260` sobre listas de comandos ya construidas; los generadores de geometría de
  partículas/sombras de escena (`0x18a4a0`, `0x18aec0`, `0x18db60`, etc.) escriben esas listas.
  En `game.ovl` las llamadas a la API de dibujo (`0x1d3340`/`0x1d34d0`/`0x1d2a30`) son de
  previsualización/menús; el pase de sombras de partido se apoya en la lista de comandos/VU1 y
  las luces del estadio, no en una tabla de 4 direcciones accesible al runtime PSP.
- **Prueba host:** `shadows.c` sintaxis `-Wall -Wextra` limpia; harness: 6456 vértices, 2152
  triángulos, jugador de prueba en `(-2000,2000)` lógica → sombra world x `-478,4..-328,4`,
  z `328,3..421,1` (alrededor de `(-400,400)`, brazos ~50 u).

## Matriz de nodo, orden PS2 y verificación en partido (18/12)

- **Matriz real de render:** `shadows.c` toma la traslación y los ejes xz de la matriz del nodo
  (`node + PES6_NODE_MATRIX`, 4x4 columna-mayor: traslación en 12..14) de cada personaje, en vez
  de asumir el signo de `chara->pos`. Medido en emulador: `logica=(-13209,0,0)` →
  `mundo=(+2641.8,0,0)`; es decir **x mundo = −0.2·x lógica** y **z mundo = +0.2·z lógica**
  (el eje x está espejado respecto a la lógica). El balón usa esas escalas efectivas aprendidas
  de los nodos; `y` lógica sigue ×0.2 y el reposo `pos.y=-28/-32`.
- **Orden de dibujo:** el GE ahora llama al callback de sombras en `draw_prim`, justo después de
  `scene_mesh_draw` (primer 3D en perspectiva del cuadro) y **antes de jugadores/redes/vallas**,
  con `ztest=0` (`ZTST=ALWAYS`, como la pasada `g033` de PS2), `zwrite=0` y blend source-over.
  Así las sombras quedan sobre el césped y los jugadores las tapan por orden de dibujo; el
  overlay de clima sigue al final. `g_shadow_drawn` se reinicia en el clear de cuadro.
- **Ghidra (`SLES_543.62`, `game.ovl`):** revisadas las pasadas de listas `0x002d8bd0/0x2d8c60/
  0x2d8cf0/0x2d8d80` (registradas en `0x2d8f60/8fb0`): usan `FUN_001ceb90`, `FUN_001cebf0`
  (ZTEST=ALWAYS), `FUN_001cebd0(2)` y `FUN_001d3260` sobre listas ya construidas; los
  generadores de partículas/efectos (`0x18a4a0`, `0x18aec0`, `0x18c530`, `0x1917c0`, `0x2b7f40`,
  etc.) no generan la plantilla de 18 vértices/4 copias. En `game.ovl` las llamadas a
  `0x1d3340/0x1d34d0/0x1d2a30` son de menús/previsualización. El pase de sombras de partido se
  apoya en la lista de comandos/VU1 y las luces del estadio; el blob de 416 B no guarda las 4
  direcciones como registros.
- **Verificación CI/emulador (run 50210011245, verde):** `pes6.log`: `[shadows] 22 jugadores,
  6456 vertices; ... mundo=(2641.8,0.0,0.0) escala=(-0.200,0.200)`; capturas `t0200/t0220`:
  sombras visibles bajo los jugadores (mancha/brazos en el césped, balón en el centro), sin
  manchas moviéndose por la pantalla. Log `[shadows]` cada 10 s con jugadores/vértices, nodo,
  lógica→mundo y escalas para diagnóstico.

## Sombras reales del mesh del jugador (19/12/2026)

Se sustituye la plantilla/maniquí aproximada de `shadows.c` por la **malla real skineada** que el
GE dibuja en cada cuadro. La silueta ya no es un invento: es la proyección del cuerpo/pose real
del jugador (y, por dirección, conserva las tres formas de `docs/66`: una proyección diagonal en
día despejado, 4 proyecciones en estrella de noche y proyección vertical de contacto en
lluvia/nieve).

- **Captura (`ge.c`/`ge.h`):** nueva API `pes6_ge_set_caster()` (`reset`, `want`, `tri`) y
  `pes6_ge_emit_shadow()`. En `draw_prim` se capturan las primitivas skineadas del juego
  (`f.wt`) con exactamente la misma decodificación de posición/pesos/índices, los mismos
  `S.bone` y `S.world` que `vertex_transform`, y en `mesh_draw` se capturan las mallas con huesos
  (cuerpos PS2 u otras piezas reemplazadas) con sus `batch[].bone`/pesos. `reset` se llama en el
  clear de cuadro; `want` una vez por primitiva antes de transformar, de modo que solo se
  recalcula la geometría de los jugadores elegidos.
- **Selección por jugador:** `shadows.c` identifica el jugador actual por `pes6_ge_node()` contra
  `pes6_chara_render_node(i)`, elige los `PES6_SHADOWS_PLAYERS` más cercanos a cámara (4 por
  defecto, igual que en el GS de PS2 los jugadores del fondo no llevan sombra) y guarda los
  triángulos en mundo. La elección se actualiza cada cuadro; la geometría capturada en el cuadro
  es la que se proyecta en el mismo cuadro.
- **Proyección y alfa:** cada vértice real se proyecta sobre el plano del césped con
  `h = max(0, -y)` y `(x,z) -> (x + h*dx, z + h*dz)` en `y = -1.5`; alfa PS2 por altura
  (`10` en pies, lineal a `0` en `H=86 u`), multiplicado por el factor de distancia de cámara ya
  documentado (`clamp(3300/depth, 0.8, 2.3)`) y convertido a alfa PSP `×255/128`. Color negro y
  mezcla multiplicativa. El balón conserva su disco PS2 de 10 lados con las mismas direcciones
  (4 copias coincidentes en noche, una en día).
- **Formas/configuración:** `PES6_SHADOWS_STYLE=auto|day|night|point` (auto = día con clima
  despejado, punto con lluvia/nieve; `night` activa las 4 proyecciones), `PES6_SHADOWS_LIGHTS`
  formato `dx,dz[;dx,dz...]` para fijar direcciones y `PES6_SHADOWS_PLAYERS=N`. Las direcciones
  por defecto son las 4 de cuadrantes documentadas arriba; hasta extraer la fuente exacta del
  motor PS2, no se presentan como dato PS2 nuevo. `PES6_SHADOWS=0` desactiva todo.
- **Dibujo y oclusión:** el callback de sombra ya no se llama al empezar el 3D con `ZTST=ALWAYS`
  antes de los jugadores: se llama en `overlay_draw()` después de escena/jugadores, antes del
  clima, y emite por lotes (`pes6_ge_emit_shadow`) con `ztest GEQUAL` contra la escena y sin
  escribir profundidad. Así la sombra queda sobre el césped y los píxeles tapados por jugadores
  se descartan.
- **Prueba host:** nueva `tools/shadows_test.c` (guest simulado de 32 MB, stubs de GE/clima):
  selección del jugador más cercano, captura/ombreo del triángulo de mundo, proyección día
  (dirección y desplazamiento a 86 u), noche (2 direcciones opuestas), punto (vertical), alfa
  de pies/cabeza y disco de balón. Compilación y ejecución: **PASS** (`cc -std=c11 -O2
  -Iruntime/common -Ithird_party/psprecomp/include tools/shadows_test.c -lm -o tmp/shadows_test`).
  `ge.c`/`shadows.c` pasan `clang -fsyntax-only`; falta la comprobación visual en partido/CI.

### Corrección de espacio de vista (19/12/2026)

Las sombras no se veían en el partido porque la geometría capturada de las primitivas skineadas
está en **espacio de vista**, no en mundo: el juego envía `S.view` identidad y las matrices de hueso
ya llevan la cámara (`ge.c` lo documenta en `overlay_mark`), por lo que `S.world * skinned` es el
resultado de vista que se proyecta directamente. `shadows.c` proyectaba esas coordenadas como si
fueran mundo (se transformaban dos veces con la cámara) y quedaban fuera de pantalla. Ahora
`view_to_world(view, in, out)` invierte la vista principal (`main_camera_view`, rotación traspuesta
y traslación) antes de calcular la altura y proyectar sobre el césped; la prueba host incluye un
caso con vista trasladada (`mundo z=600`, vista `z=100`) y pasa **PASS**. Sigue pendiente la
comprobación visual en partido.


### Captura vacía: `pes6_ge_node()` devolvía `g_mesh_node` (19/12/2026)

El log de CI Emulador (`50486721496`, artefacto `capturas-emulador`) mostró
`[shadows] estilo=punto ... jugadores=4/4 tris_malla=0 tris_sombra=10`: solo se dibujaba el
balón, ningún triángulo de jugador. La causa estaba en `ge.c`: `pes6_ge_node()` devolvía
`g_mesh_node`, que solo se actualiza cuando una malla de mod sustituye una primitiva
(`if (sub) ... g_mesh_node = g_node`), y en una partida sin mods de cara/cuerpo permanecía en 0.
`shadows.c` comparaba ese 0 con `pes6_chara_render_node(i)` y descartaba todas las primitivas.
`pes6_ge_node()` devuelve ahora el nodo real del modelo en curso (`g_node`, actualizado por
`pes6_ge_set_node` en el hilo del GE); `g_mesh_node` queda solo como dato interno del
reemplazo de mallas. La prueba host `tools/shadows_test.c` sigue en PASS; falta confirmar en
CI Emulador que `tris_malla > 0` y la sombra visible en capturas antes de publicar otra APK.
