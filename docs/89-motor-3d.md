# 89 — Motor gráfico propio: primer hito 3D (26/12/2026)

Objetivo acordado: sustituir el GE por un motor gráfico propio en Vulkan 1.1, sin `ge.c`/`ge_vk.c`
en el build final. Primero el 3D con el formato propio **P6M** empaquetado en **P6PAK**; después la
capa 2D (primitivas propias) para HUD/menús/vídeo. El audio, la CPU/gameplay y la lógica del juego
quedan fuera de esta primera fase.

## Qué se ha creado

- `runtime/render/`: motor Vulkan 1.1 independiente del GE y del juego.
  - `render.h`: API mínima (`render_engine_create/destroy`, `render_mesh_load/destroy/bounds`,
    `render_frame`, `render_engine_pixels/save_ppm/draw_calls`).
  - `render.c`: carga dinámica del cargador Vulkan (`PES6_VK_LIB`, por defecto `libvulkan.so`),
    instancia/dispositivo/cola, target offscreen color RGBA8 + profundidad D24S8, render pass,
    pipeline con un shader de malla (posición/normal/UV/color por vértice), textura combinada,
    una luz direccional, alpha test y mezcla; subida de texturas P6M; lectura a RGBA y PPM.
  - `asset.c`: lee un `.p6m` suelto o una entrada `type=2 MESH` de un P6PAK v1 (índice, CRC,
    zlib opcional) y delega en el lector canónico `runtime/common/p6m.c`.
  - `shaders/mesh.vert` y `shaders/mesh.frag`: SPIR-V con `glslangValidator`/`glslc` y
    `tools/spv2c_pairs.py`; push constants de 128 B (MVP, luz, color base, UV, alpha test).
- `tools/render_test/main.c`: `render_test <modelo.p6m|pack.p6pak> <salida.ppm>`; encuadra el
  modelo por su caja, elige cámara/luz y saca un PPM sin ventana.
- `tools/render_test/scene_test.c`: `render_scene_test <estadio.p6pak> <id> <cuerpo.p6m> <salida.ppm>`;
  escena mínima con estadio PS2 y N cuerpos instanciados (22 por defecto), para medir el coste
  de varias instancias/skinning y draw calls.
- `tools/render_test/make_fixture.py`: cubo texturizado P6M + P6PAK de prueba (sin datos de PC ni
  del juego) para CI.
- `runtime/render/CMakeLists.txt`: objetivo independiente `render_test`; enlaza `dl`, `m`, `z`.
- Capa 2D inicial: `render_quad` en píxeles (origen arriba-izquierda), `render_texture_create/destroy`,
  shaders `quad.vert`/`quad.frag` y dibujo dentro del mismo render pass; `render_test --quad` pinta un
  quad texturizado y otro blanco para probarla en CI.
- `.github/workflows/render-3d.yml`: compila el motor y ejecuta `render_test` con lavapipe sobre
  el P6M y el P6PAK del fixture, comprobando que ambas capturas son PPM válidos e idénticos.

## Alcance de este hito

Sí: P6M/P6PAK real → Vulkan propio → PPM, en CI y sin el GE. No: swapchain/ventana, integración
con el estado del partido, skinning/morphs/animación en GPU, sombras/clima/tela/postproceso, ni
la capa 2D. Los P6M derivados de PC están descartados; el motor carga P6M/P6PAK del formato propio.

## Compilación y prueba

```bash
cmake -S runtime/render -B build/render -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build/render -j3
python3 tools/render_test/make_fixture.py --p6m build/fixture.p6m --p6pak build/fixture.p6pak
./build/render/render_test build/fixture.p6m build/out.ppm
./build/render/render_test build/fixture.p6pak build/out2.ppm --entry 0x02000200
```

La compilación del proyecto se hace en CI (regla de la sesión); este texto deja los comandos para
reproducir el job `.github/workflows/render-3d.yml`. El mismo workflow compila `render_test` para
`arm64-v8a` Android (NDK r27c) y lo deja como artefacto `render_test-arm64` para ejecutarlo en el
teléfono con `PES6_VK_LIB=/system/lib64/libvulkan.so`.

## Verificado en CI (26/12/2026)

Run `51934237638` (workflow Render 3D, commit `2ecf640`): compila `runtime/render` y `render_test`,
genera el fixture P6M/P6PAK y ejecuta ambos en lavapipe (`llvmpipe`, Vulkan 1.4), salida 640x480 con
1 draw call cada uno y PPM idénticos; el artefacto `render-3d-test` queda en la corrida.

Run `51943461252` (commit `0170b1b`): añade skinning P6M en el shader (huesos por UBO, `inv_bind`),
un fixture con hueso/pesos y comprueba que la salida con skinning coincide con la malla rígida
(diferencia máxima 0). El estadio y un cuerpo PS2 reales (`stadiums.p6pak` y `body0996.p6m`
generados desde `0_text.afs` de PS2, sin modelos de PC) se prueban en el mismo workflow: el estadio
con 183 secciones/32 texturas (entrada `0x02000208`) y el cuerpo con esqueleto/pesos de 19 huesos.

Run `51943720143` (`10e2e1f`): API de escena con instancias (`render_frame_scene`) y actualización
de matrices de huesos (`render_mesh_set_bones`), con `render_test` pasando ya por la escena.
Run `51943905636` (`3ef8998`): morphs P6M en CPU (`render_mesh_set_morph`), recalculando la malla
base y subiendo el buffer; fixture con morph y comprobación de que el peso 1 cambia la imagen y el
peso 0 coincide con la malla rígida. Run `51944012235` (`db57573`): añade el render del cuerpo PS2
real `body0996.p6m` en CI; todo en verde.

## Primera medida real en Adreno 650 (26/12/2026)

Con el artefacto `render_test-arm64` compilado en CI (commit `d51fdbd`) y ejecutado en el
Retroid Pocket 5 (Adreno 650, `PES6_VK_LIB=/system/lib64/libvulkan.so`):

| Escena | Resolución | Cuadros | ms/cuadro | Draw calls/cuadro |
|---|---:|---:|---:|---:|
| Estadio PS2 real (`stadiums.p6pak`, 7922 v/4257 tri/183 secciones/32 texturas) | 640x480 | 300 | **3,093** | 183 |
| Estadio PS2 real | 1440x816 | 300 | **5,795** | 183 |
| Cuerpo PS2 real (`body0996.p6m`, 3614 v/3700 tri/75 secciones, skinning) | 640x480 | 300 | **2,360** | 75 |
| Cuerpo PS2 real | 1440x816 | 300 | **4,802** | 75 |
| Fixture P6M con morph + 2D (`--morph 0:1 --quad`) | 640x480 | 100 | 1,361 | 3 |
| Fixture P6M skinned | 640x480 | 100 | 1,452 | 1 |

La medida incluye grabar/envíar el command buffer; el `render_test` espera a la cola y lee el
target a CPU en cada cuadro (no es una prueba de presentación en ventana). El motor muestra
`render: Adreno (TM) 650, Vulkan 1.1`, carga P6PAK/P6M reales y saca PPM no vacíos (estadio
4,6 % de píxeles no-fondo, cuerpo 2,4 % con encuadre automático).

## Escena con estadio y 22 cuerpos (26/12/2026)

`render_scene_test` combina el estadio PS2 (`0x02000208`, 183 secciones) con 22 instancias
del cuerpo PS2 `body0996.p6m` (75 secciones cada una, skinning en shader), en el mismo render
pass. Verificado en CI (run `51945766520`, commit `092a16e`): `5301 draw calls` en 3 cuadros.

Medido en el Adreno 650 real con `PES6_VK_LIB=/system/lib64/libvulkan.so`:

| Escena | Resolución | Cuadros | ms/cuadro | Draw calls/cuadro |
|---|---:|---:|---:|---:|
| Estadio + 22 cuerpos P6M | 640x480 | 100 | **19,980** | 1833 |
| Estadio + 22 cuerpos P6M | 1440x816 | 100 | **25,460** | 1833 |

Coste inicial: ~11 µs por draw call; el cuello era el número de draw calls por sección.
`render_mesh_load` agrupa ahora los índices P6M por material (una sección GPU por material):
el estadio pasa de 183 a 32 draw calls y cada cuerpo de 75 a 1. En el mismo Adreno 650:

| Escena (tras agrupar) | Resolución | Cuadros | ms/cuadro | Draw calls/cuadro |
|---|---:|---:|---:|---:|
| Estadio + 22 cuerpos P6M | 640x480 | 100 | **3,164** | 54 |
| Estadio + 22 cuerpos P6M | 1440x816 | 100 | **7,091** | 54 |

Siguiente cuello: quitar la espera/lectura de CPU por cuadro para presentación directa,
instancing de cuerpos y el puente con el estado de la partida.

## Pipeline opaco para P6M sin mezcla (26/12/2026)

Los materiales P6M de los assets reales llevan `blend=0` (alpha test sí, mezcla no). El motor
crea pipelines de malla bajo demanda por estado de mezcla: opaco para `blend=0` y factores/op
PSP de `blend_a/blend_b/blend_eq` para `blend=1` (caché de 16 variantes). Fixture `--blend` con
textura alfa 128 y `SRC_ALPHA/ONE_MINUS_SRC_ALPHA` comprueba que la imagen cambia. En el
Adreno 650, escena estadio + 22 cuerpos: **3,6 ms/cuadro a 640x480** (300 cuadros) y
**6,4 ms/cuadro a 1440x816**, 54 draw calls. CI **Render 3D** en verde (`9db8890`).

## Swapchain Android (26/12/2026)

`render_engine_create_window(void *ANativeWindow, w, h)` crea instancia con
`VK_KHR_surface`/`VK_KHR_android_surface`, swapchain (`VK_KHR_swapchain`, MAILBOX o IMMEDIATE
si existen, si no FIFO), vistas y semáforos por imagen. `render_engine_present()` adquiere la
imagen, blitea el target offscreen (letterbox/scale lineal al extent real) y presenta con
sincronización de semáforos. `render_engine_create` (offscreen) queda igual para CI/headless;
en Linux `create_window` devuelve error. Compilación verificada en CI para Linux y `arm64-v8a`;
la presentación real en pantalla se probará al conectar el host Android.

## Lectura a CPU opcional (26/12/2026)

`render_engine_set_readback(e, 0)` evita `vkCmdCopyImageToBuffer` y el volcado a CPU por
cuadro; el target se queda en GPU listo para `render_engine_present`. `render_test`/`scene_test`
aceptan `--no-readback` para medir el coste real de render sin la copia a host; por defecto
sigue activo (CI y capturas).

Medido en el Adreno 650 sin lectura a CPU (`--no-readback`, 300 cuadros, estadio + 22 cuerpos):

| Escena | Resolución | ms/cuadro | Draw calls/cuadro |
|---|---:|---:|---:|
| Estadio + 22 cuerpos P6M | 640x480 | **1,941** | 54 |
| Estadio + 22 cuerpos P6M | 1440x816 | **2,037** | 54 |
| Estadio solo | 1440x816 | **0,962** | 32 |

La copia a CPU era ~4,3 ms/cuadro a 1440x816; en tiempo real el target se queda en GPU para
`render_engine_present`, con mucho margen sobre 16,7 ms.

## Animaciones P6M (26/12/2026)

`render_mesh_anim_count` y `render_mesh_set_animation(m, indice, tiempo)` muestrean un bloque
`ANIM` P6M (claves de traslación/rotación/escala por hueso, interpolación lineal) y actualizan
las matrices de skin del UBO de huesos. Fixture `--anim`: el cubo skinned se desplaza en X al
tiempo 1 y la captura cambia; con tiempo 0 coincide con la malla rígida. Se puede seguir
sobrescribiendo con `render_mesh_set_bones` (rig vivo del juego).

## Puente de escena del partido (26/12/2026)

`runtime/common/render_bridge.c|h` une el estado real del partido con el motor propio:

- **Cámara:** lee la proyección GE del juego en `0x089D67D0` (`PES6_CAMERA_PROJ`) y la vista
  principal capturada por `ge.c` en `camera_set_view` (RA `0x08839240`) mediante el símbolo débil
  `pes6_render_bridge_capture_active_view`; si no hubo captura, lee `0x089D66D0`. El
  `mat4_perspective` de la EBOOT (`0x0880C274`) ya escribe profundidad 0..1 y `w=+z`
  (`m[11]=1`, `m[5]=-2f/h`), así que se usa tal cual como proyección Vulkan, sin remapear.
- **Estadio:** carga las ranuras nativas del estadio y variante elegidos (8, 11, 9, 10, 3, 7)
  desde `assets/stadiums*.p6pak` o `.p6m` con el índice de `assets.c`; la entrada P6PAK es
  `(2<<24)|(variante<<16)|(estadio<<8)|ranura`. Aplica el giro 180° sobre Y del P6M PS2
  (`diag(-1,1,-1,1)`) igual que `ge.c`.
- **Jugadores:** recorre los 23 registros de `0x08A2BDD0`; por cada chara con `anim`/objeto/nodo
  toma el rig vivo de 19 matrices 4x4 que `p6mbody.c` captura tras cada `model_render`. El rig
  llega en espacio de vista (docs/86): el puente lo pasa a mundo con `vista^-1` y el motor aplica
  el mismo `proyección*vista` que al estadio. El modelo de cuerpo lo da
  `pes6_p6mbody_player_model(db_id)` (o `--body-model`/modelo 0 si no hay esa información), y las
  categorías visibles salen de `pes6_p6mbody_player_bits(db_id)` (camisa viva incluida) con
  respaldo en `pes6_ps2vis` + manos propias/guante/tacos como `p6mbody.c`.
- **Motor:** `render_mesh_load_cats` conserva solo las secciones `cat` visibles de un cuerpo;
  `render_mesh_set_live_rig` compone huesos `t1_NN` (rig vivo) y `t2_NN` (local P6M con
  traslación `/2048`), aplica `(M_vivo*S_in)*inv_bind` (`S_in=diag(1/2048,...,1)`) y actualiza el
  UBO; el mapa de huesos se precalcula al cargar. `render_mesh_get_bones` devuelve las matrices
  actuales para diagnóstico.
- **Prueba CI:** `tools/render_test/game_bridge_test.c` escribe en RAM PSP una vista/proyección,
  22 charas con nodo y rig derivado de `inv_bind` de `body0996.p6m`, carga el estadio real y los
  cuerpos, y dibuja con `pes6_render_bridge_frame`. Run `51951885085` (primer puente, verde):
  pack de CI con ranura 8, 640x480, 22 jugadores/22 cuerpos, 54 draw calls/cuadro, 3782/76800
  muestras no-fondo, 1614 colores. Runs `51952217681` y `51952474619` (rig precalculado y opciones
  `--no-readback/--no-stadium/--no-players`) verdes; `vanilla` también compila en
  `vulkan-check`/`Render 3D`.

Medido en el Adreno 650 con el `stadiums.p6pak` completo (6 ranuras, 22 cuerpos, 142 draw
calls/cuadro), `taskset -c 0-3`, `nice -n 19`, 300 cuadros:

| Modo | Resolución | ms/cuadro |
|---|---:|---:|
| Con lectura a CPU (captura/CI) | 640x480 | 17,4 |
| Con lectura a CPU (captura/CI) | 1440x816 | 51,0 |
| Sin lectura a CPU (`--no-readback`, presentación) | 640x480 | **5,87** |
| Sin lectura a CPU (`--no-readback`, presentación) | 1440x816 | **5,73** |

La lectura a CPU domina el coste en los núcleos pequeños; en tiempo real se usa
`render_engine_set_readback(0)` y `render_engine_present`.

El estadio del puente ya no carga las ranuras por su cuenta: `pes6_p6mesh_scene()` expone la
misma salida que el callback de escena del GE, así que el puente recibe la visibilidad viva de
ranuras/subnodos, el público animado, la pantalla, las vallas animadas, las franjas del césped y
el orden de capas (cielo/fondo, opacos, mezcla, decales de suelo). Cada `pes6_ge_mesh` se convierte
a una malla del motor (`render_mesh_from_model`) con su textura y estado de material; el motor
actualiza texturas dinámicas (`render_mesh_update_texture_abgr`), UV de vallas/pantalla
(`render_mesh_set_material_uv`) y prueba/escritura de profundidad por material
(`render_mesh_set_material_depth`, con caché de pipelines por profundidad).

Run `51954262875` (verde, `Render 3D` Linux + arm64): el pack de CI (una ranura) da 78 mallas de
estadio/180 secciones/4229 triángulos/29 texturas, 22 cuerpos, 100 draw calls/cuadro a 640x480;
muestras no-fondo 940/19200 y 561 colores. En el Adreno 650 con `stadiums.p6pak` completo:
167 mallas de estadio visibles + 22 cuerpos = 189 draw calls/cuadro; **5,31 ms/cuadro a 1440x816**
y **5,50 ms/cuadro a 640x480** sin readback (300 cuadros, `taskset -c 0-3`, `nice -n 19`).

### Texturas y UV de los cuerpos (26/12/2026)

Mientras el GE siga resolviendo los binds de texturas del partido, `ge.c` pasa al puente la
textura y el estado del nodo de cuerpo que acaba de dibujar:
`pes6_render_bridge_capture_body(db_id, nodo, clave_textura, texels ABGR, w, h, su, sv, ou, ov,
blend..., atest/ref)`. La textura sale de la sustitución de mods/caras/kits (`repl`/`hd`) o se
decodifica una vez desde la textura PSP (`bridge_tex_snapshot`, caché por identidad de contenido).
`p6mbody.c` expone el nodo y jugador del último `hook_body`; `faces.c` pasa el nodo de render a
`pes6_p6mbody_capture_node` para que el rig y las texturas queden asociados al jugador correcto
(`pes6_p6mbody_player_model/bits` usan el nodo de render, no sólo el `db_id` del inner).

El puente agrupa los nodos capturados del jugador por textura+UV+estado, recorta las secciones del
P6M por categorías visibles y por nodos capturados, construye un `p6m_model` multi-material con la
UV del GE (`u = 1 + p/8`, `u*su + ou` → `uv_scale = su/8`, `uv_offset = su+ou`) y lo sube con
`render_mesh_from_model`. Sin capturas (o en la prueba aislada) sigue el camino de un material sin
textura. La prueba `--body-tex` captura texturas sintéticas por nodo y comprueba que la imagen
cambia: run `51955686931` (verde) da `body_textured_1` con 8 grupos/10 materiales/10 texturas y
254 draw calls/cuadro a 640x480; `game_bridge_tex.ppm` distinto de `game_bridge.ppm`.

En el Adreno 650 con el estadio completo y `--no-readback`, el mismo cuadro pasa de 5,12 ms
(189 draw calls/cuadro) a **6,46 ms/cuadro** con `--body-tex` (343 draw calls/cuadro: 8 grupos
por cuerpo con las texturas sintéticas de la prueba), 1440x816, 300 cuadros, núcleos 0-3.

### Balón P6M (26/12/2026)

`balls.c` expone `pes6_balls_p6m_path()` (balón elegido, siempre un P6M nativo de
`assets/balls/`). Cuando el GE dibuja un balón P6M de mod, `ge.c` captura su matriz de mundo (la que
`mesh_draw` recibe en `S.world`) y llama a `pes6_render_bridge_capture_ball`. El puente carga el
P6M del balón, aplica esa matriz y lo dibuja con la misma `proyección*vista`; la captura se
consume una vez por cuadro, de modo que si el GE no dibuja el balón (menú, balón del juego PSP)
no queda una instancia vieja. `--ball P6M` en `game_bridge_test` fuerza un P6M y una matriz de
prueba: run `51956752678` (verde) da 202 draw calls/cuadro con el balón y una imagen distinta de
la base. El balón original de la PSP (geometría de tiras sin P6M) sigue pendiente de conversión.

### Caras, pelo, inner y morphs (26/12/2026)

- **Cara y pelo:** cuando el GE dibuja una cabeza P6M de `faces_mesh`, `ge.c` captura su
  `S.world` (4x3), los 15 pesos de `g_morph_w`, la matriz UV de ojos `g_eye_uv` y las
  densidades de referencia de los ojos del juego (`eye_ref_get`) y las entrega al puente. El
  puente carga la cabeza de `mesh.c` (`assets/heads/<id>.p6m`), reúne base + pelo +
  boca + ojos + oclusión + eyeline + pestañas en una sola malla multi-material, copia sus
  texturas embebidas y sus morphs `gesture_*` y dibuja con la misma transformación que el GE
  (escala 1/32768 y anulación del estiramiento de Editar por tamaño medio de ejes). Las piezas
  opcionales sólo se añaden si tienen textura; cada material usa su `atest_ref` (0x80 si no
  trae) y su `blend`. El camino P6M1 (`.mesh`, PNG/PAM laterales) se eliminó; las cabezas P6M
  de PES 2021/packs usan sus piezas y texturas embebidas, y las P6M de PES 6 PC conservan
  `part[3]` para dibujar ojos/cuencas/boca con las texturas del juego (ver docs/69,
  01/01/2027). Los ojos se parten
  por lado `z<=0`/`z>0` y su mirada se aplica por material con `render_mesh_set_material_uv`
  (`su*u + ou*dens/ref`), sin reconstruir la malla.
  `render_mesh_set_morphs` fija los 15 pesos y recalcula la malla una sola vez por cambio.
- **Inner:** en la construcción de cuerpos con capturas, el puente llama a
  `pes6_inner_prepare(&M)` (corte de puño y UV de arrugas), calcula el color dominante de la
  manga con la textura/UV capturados del nodo 0x68 (`pes6_inner_dominant`), lee `inner.txt`
  por `pes6_inner_get` y, si hay color, aplica `pes6_inner_split`: las piezas 54/55 del nodo
  0x65 se dibujan con textura `pes6_inner_texture` (128x256) y UV propias, y la piel restante
  conserva las suyas (incluida la categoría 56 del puño). El corte y la textura son los mismos
  de `inner.c`/`p6mbody.c`.
- **Prueba CI:** `make_fixture.py --head` genera una cabeza P6M empaquetada de prueba (6
  materiales, 6 texturas y morph `gesture_0`). `game_bridge_test` añade `--face-id`, `--morph`,
  `--eye` e `--inner`; el workflow ejecuta cara, morphs (los 15 pesos a 1), mirada y inner
  (cuerpo `body0996` con `add_inner.py` y `inner.txt` con el jugador 1) y comprueba con Python
  que cada captura cambia píxeles respecto a la anterior (no sólo que el fichero exista):
  run `51959610575` (verde, Linux + arm64) da `cara 606`, `morph 636`, `ojos 7`, `inner 54`
  píxeles distintos a 640x480; 200/214/552 draw calls y 1 cara/22 inner en las estadísticas.
- **Dispositivo:** con el artefacto arm64 del mismo run y la cabeza real
  `assets/heads/1475.p6m` (6924 v/9917 tri, 6 texturas) + `body0996` con inner, en Adreno 650
  (640x480, 2 cuadros, `taskset -c 0-3`, `nice -n 19`): carga y dibuja `face_1475` y 22 cuerpos
  con inner; la cara real cambia 2567 píxeles (caja 110x111) frente al mismo cuadro sin cara.
  Medida con `--no-readback`, 1440x816, 300 cuadros, estadio completo + 22 cuerpos con
  `--body-tex --inner` + cara real: **9,13 ms/cuadro** (372 draw calls/cuadro).
### Balón original PSP, luces/niebla del GE, clima y tela (26/12/2026)

- **Solo P6M en caras:** se retiró el camino P6M1 de `mesh.c`/`faces.c`/`ge.c` (escaneo de
  `.mesh`, troceo por `part[]`, texturas PNG/PAM laterales y doble pasada de pelo). `mesh.c`
  carga únicamente P6M nativos con TEX/MORPH embebidos, y el puente sólo maneja cabezas P6M.
- **Balón original PSP:** cuando el GE dibuja el balón del juego (VTYPE 0x122, tiras sin P6M),
  `ge.c` triangula listas/tiras/abanicos, aplica la transformación de UV del GE y entrega
  posiciones/normales/UV/color en espacio de modelo, la matriz `S.world`, la textura del
  fotograma y el estado de material a `pes6_render_bridge_capture_ball_prim`. El puente
  acumula las primitivas del cuadro, guarda una malla en caché por firma de geometría/textura y
  la dibuja con la `proyección*vista` común; el balón P6M de mods sigue por su camino propio.
- **Luces y niebla del GE:** `runtime/common/render_light.h` define `render_lighting` (hasta 4
  luces direccionales/puntuales con atenuación, emisiva, ambiente, material y niebla). El shader
  de malla la lee de un UBO por malla (binding 2, 432 B) y reproduce `light_vertex` del GE
  (normal y posición con `S.world`, `C_REVNORMAL`, suma de luces, `atest`/alpha) y la niebla
  `(z_vista + fog_end) * fog_scale` usando `gl_Position.w` de la proyección del juego;
  `capture_lighting` copia el estado vivo de `S.cmd`/`draw_ctx` para cuerpos, caras y balones;
  el estadio va sin iluminar como en `scene_mesh_draw` del GE. Sin `render_lighting` el motor
  conserva el sombreado simple anterior.
- **Clima:** los ganchos de overlay del GE (`overlay_pts` sin textura y `pes6_ge_overlay_tex`
  con textura) entregan a `pes6_render_bridge_capture_overlay_*` los triángulos de lluvia,
  nieve, salpicaduras y vaho ya calculados por `weather.c`. El puente los guarda en lotes por
  cuadro (textura RGBA cacheada en CPU y subida en el hilo de render) y el motor los dibuja con
  un pipeline propio (`overlay.vert/frag`, buffer dinámico, mezcla alfa, prueba de profundidad
  sin escritura) en el mismo render pass, después de la escena.
- **Tela:** para los cuerpos con capturas, `body_from_captures` subdivide el P6M con
  `p6mcloth_subdivide`, guarda una copia mínima del modelo y el mapa de huesos y crea los dos
  `p6mcloth` (camisa por fuera/dentro). Cada cuadro calcula la pose de piel desde el rig vivo
  en mundo (`t1w`), ejecuta `p6mcloth_step` y manda los desplazamientos por nodo con
  `render_mesh_set_vertex_offsets`, que actualiza sólo los vértices de tela desde una copia
  base (sin reescribir el VBO completo). `PES6_NO_CLOTH=1` lo desactiva. El paso de tela del
  puente se reparte entre hilos (`PES6_CLOTH_THREADS`, 2 por defecto; `0` = serie) por
  cuadro, esperando a que terminen todos los cuerpos antes de enviar los desplazamientos,
  así que el resultado es el mismo que en serie y sin retraso de cuadro.
- **Prueba CI:** run `51967459793` (verde, Linux + arm64; `vulkan-check` verde para `ge.c`):
  a 640x480 y 2 cuadros, diferencias de píxeles `cara 607`, `morph 637`, `ojos 8`, `luz 607`,
  `inner 53`, `balón original 698`, `overlay 4050`, `tela 16` (contra el mismo cuadro con
  `PES6_NO_CLOTH=1`); 22 cuerpos con tela y 2 lotes de overlay en las estadísticas.
- **Dispositivo:** con el artefacto arm64 del mismo run, `assets/heads/1475.p6m` real y
  `body0996` con inner/tela a 640x480: 1 cara, 22 inner, 22 tela, 2 overlay y balón original;
  30 cuadros sin lectura a CPU y 4 hilos pequeños promedian 380 ms/cuadro porque el primer
  asentamiento de la tela era en CPU (~11 s para 22 cuerpos); el coste estable ronda 10 ms/
  cuadro. El paso de tela del puente ya usa hilos (2 por defecto; pendiente medir el tirón
  inicial en dispositivo).

### Solo archivos assets, sin PNG directo (26/12/2026)

El runtime gráfico consume solo assets empaquetados; ningún cargador del juego lee PNG/PAM
sueltos de `mods/`:

- **Kits:** solo `<raiz>/assets/kits.p6pak` (`kits.c`); se retiró `mods/<id>/uni/map.txt` y la
  prioridad de PNG sueltos. Los payloads `KIT_PNG`/`KIT_ASSET` del PAK siguen siendo PNG
  internos del contenedor (CRC/zlib validados). Para cambiar un kit se edita/regenera el PAK
  con `tools/kits_pc_pack.py` o `tools/kits_ps2_pack.py`; `kits_test.c` y la prueba KITINFO
  (`tools/ci/kitinfo_mod.py`, que ahora genera `kits.p6pak`) usan esa ruta.
- **Balones:** solo `<raiz>/assets/balls/<nombre>.p6m` con su textura embebida; `balls.c` ya no
  lee `balls/map.txt`, PNG ni modelos PC. El balón P6M se sirve como balón 0 del juego (modelo
  del disco + textura convertida a la entrada del AFS) y el GE dibuja la malla P6M; la previa
  `ball3d` usa el mismo P6M. Se retiró `pes6_balltex_from_png` y el argumento PNG de
  `pes6_ball3d_init`.
- **Caras:** solo `<raiz>/assets/heads/<id>.p6m` (`mesh.c`/`faces.c`), con sus piezas,
  texturas y morphs embebidos; sin `mods/faces`, PNG ni PAM.
- **Botines:** `<raiz>/assets/boots.p6pak` (P6PAK v1, tipos 13/14, docs/90) con la textura
  compuesta 256x128 y el mapa jugador->botin; `boots.c` la sirve por el swap de textura del
  GE (ids 0x514..0x519) y `faces.c` sigue al jugador. Se genera desde GDB/boots con
  `tools/boots_pack.py`; no se leen PNG sueltos ni `mods/boots/map.txt`.
- **Logos:** solo `<raiz>/assets/logos.p6pak` (`logos.c`); se retiró el escaneo y la
  reconstrucción de `mods/<id>/logos/<id>.png`. Para editarlos se usa `tools/logos_pack.py`
  (`unpack`/`pack`/`set`) y se repone el PAK; `PES6_LOGOS=<archivo.p6pak>` permite otro.
- **Conversores:** `pcface.c`, `pcball.c`, `p6m_import.c` y las herramientas Python pueden
  leer PNG/BMP como entrada offline para generar P6M/P6PAK; no son rutas de carga del juego.
  `tools/ci/emu_run.sh` sube cabezas de prueba a `assets/heads/`.

- **Pendiente:** el Android ya presenta el 3D de P6VK en partido (offscreen + present del
  backend GE, sin HUD 2D; docs/92); faltan la capa 2D, el host de escritorio, la
  verificacion visual en dispositivo, y sacar las texturas/rigs y el resto de capturas del
  camino del GE para que el motor sea autónomo (la máscara 0x81 ya se genera desde la
  lista de efectos del juego, docs/92).
