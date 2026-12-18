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

## Tres modos de sombra según clima/noche (18/12)

Se amplió `shadows.c` para cubrir las tres formas confirmadas en los GS dumps y en el
atlas `0x0081` de `0_TEXT.AFS` (docs/66):

- **Selección:** `pes6_weather_kind()` 1/2/3 (lluvia/nieve/cubierto) → `point`; si está
  despejado, `pes6_weather_night()` (lee `0x089F5F76`, puesto por `scene3d_set_flags`) →
  `star` (noche) o `sun` (día). `PES6_SHADOW_MODE=sun|star|point` fuerza un modo para
  pruebas; `PES6_SHADOWS=0` sigue apagando todo. El log `[shadows]` indica `modo=`.
- **`sun` (día, silueta diagonal):** una sola copia de la plantilla por jugador con `SUN_DIR`
  `{1.15,-0.95}` (silueta larga en diagonal, como `g035`, 262 tri/144 posiciones) y un solo
  disco de balón; además un blob de contacto suave (alfa 0.55 del máximo) como los quads
  `g036`.
- **`star` (noche):** se conservan las 4 copias de la plantilla y 4 discos de balón de
  `g033`, más el blob de contacto de los quads `g034` (alfa 0.40).
- **`point` (lluvia/nublado):** solo blobs radiales suaves (disco de 8 lados, 2 anillos, 24
  triángulos/72 vértices, centro alfa 62·factor², anillo interior 0.55, borde 0) bajo
  jugadores y balón, como los 3 quads de `g037` con la máscara de punto de `0x0081`; el
  balón solo lleva blob en este modo (en día/noche lleva su silueta/estrella). Es una
  **aproximación sin textura** (el callback `overlay_pts_draw` de `ge.c` no muestrea
  textura); la máscara real ya se extrae con `pes6_shadow_masks.py` para un pase texturado
  futuro.
- **Vértices:** 72 por blob; estrella 22 jugadores × (288+72) + balón 120 = 8040 vértices,
  dentro de `OVERLAY_MAX=8192`. `cc -std=c11 -Wall -Wextra` compila `shadows.c` y `weather.c`
  (solo queda el aviso preexistente `wrap` de weather.c). Pendiente: prueba visual en
  emulador/teléfono; en la próxima beta comprobar `modo=silueta` en despejado, `estrella` de
  noche y `punto` con lluvia.
