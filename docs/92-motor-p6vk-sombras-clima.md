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
  `alfa = trunc(clamp(C.y + C.x*y, 0, C.y))` (en P6VK las y de los cuerpos son
  negativas hacia arriba, pies ~0 y cabeza ~-88, igual que `Y_ps2`; medido con
  `PES6_SHADOW_LOG`: rango y de una sombra `[-88, +3]`).
- **Luces y LOD:** en este mundo P6VK los ejes x,z estan girados 180 respecto al mundo PS2
  (el estadio P6M se dibuja con `stad_model` -x,-z), asi que la luz diurna PS2
  `(-1.28,+1.2)` pasa a `(+1.28,-1.2)`; bloque 0 con LOD PSP 1 (cercano) o bloque 1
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
- **Máscara 0x81 / lluvia-nieve (autónoma, 27/12):** ya no se captura del GE. El puente
  (`mask_auto_build` en `render_bridge.c`) replica la pasada `render_pass_world`
  (`0x08826758`) sobre la lista de efectos `0x089ECFB0`: por cada nodo activo con
  descriptor `+0x34`, malla `desc+0xC` (vértices en `mesh+8`), medio tamaño `desc+0x10`,
  `f27 = f114*f118*[0x089B0524]` y texto `0x089ED010 == 0x0081`; si `node+0x2C == 0`
  usa la traslación `node+0x80/+0x88` y factor `max(1+node.y/200, 0.2)`, si no
  transforma el vector `(*(*(node+0x2C)+4)+0x1C)+0x30` por la matriz `node+0x50`.
  Escribe los 4 vértices del sprite (stride 24: posición `x,y,z` y UV en `+16/+20`,
  `x,z = centro +- half`) y calcula el alfa
  `f27 < 1 ? trunc(255*f27) : 255`; color = RGB de `mesh+4` y ese alfa. Usa el atlas
  exacto `shadow_mask_psp.h` (`pes6_shadow_masks.py --psp-entry 5584 --header`) y se
  dibuja en la capa de sombra intermedia (tras estadio, antes de jugadores/clima).
  `PES6_SHADOWS=0` lo desactiva. Se retiró la detección/captura de `ge.c` y la API
  `pes6_render_bridge_capture_shadow_mask` de `render_bridge.h`.
- **Datos verificados en el juego real (27/12, headless, lluvia):** en `8@431` la pasada
  dibuja el quad con malla `0x089C40B0` (vb `0x089C4050`), plantilla local
  `(-15,0,-15),(15,0,-15),(-15,0,15),(15,0,15)` con UV `(0.5,0),(1,0),(0.5,0.5),(1,0.5)`
  (forma `punto` del atlas), color `0x4CFFFFFF` (alfa 76), material `MATALPHA 0x4C`,
  nodo `0x09D21810` activo con traslación `(0,0,0)`, `f114=0.5`, `f118=0.3` y factor
  global `2.0`; `S.view` es identidad y `S.world` es la vista (la posición del quad es
  directamente el mundo de la malla, no `S.world`). Prueba local del puente:
  `game_bridge_test --mask-auto` añade 2 draws y cambia la imagen respecto a la base
  (208 bytes, máx. 7). Pendiente: verificación visual en dispositivo y la integración
  final del puente en los hosts.


## Integracion en Android: el 3D pasa a P6VK (27/12/2026)

- **Controlador:** `runtime/common/p6vk3d.c|h` crea bajo demanda el motor P6VK
  (`render_engine_create`, offscreen RGBA8, escala `PES6_P6VK_SCALE`, 2 por defecto) y el
  puente (`pes6_render_bridge_create`) con la raiz de datos de la app. En partido
  (`PES6_SCENE_MATCH`, `TRAINING`, `DEMO` o `WIRELESS` con `game.ovl`) elige el estadio
  P6M activo (`pes6_stadiums_current_ps2`), o el 2 si existe, o el primero disponible en
  `assets/stadiums`; se puede forzar con `PES6_P6VK_STADIUM=N`. La variante sigue clima
  (`pes6_weather_kind`) y noche (`pes6_weather_night`). El ancho del target sigue el cuadro
  ancho del juego (`pes6_widescreen_width`, 480..1024) para casar con su proyeccion.
- **Host:** `runtime/android/main.c` llama a `pes6_p6vk3d_init(dir)` y, en `show_job`,
  renderiza el cuadro P6VK y lo presenta con `pes6_ge_gl_flush_frame()` +
  `pes6_ge_gl_present_image()` (el backend GL o Vulkan del host, sin swapchain propia);
  las capas tactiles del host siguen encima. Los menus y pantallas fuera de partido siguen
  dibujandose con el GE. `PES6_P6VK=0` devuelve todo al GE.
- **Capturas y GE:** con P6VK activo el GE sigue procesando listas y capturas debiles
  (cuerpos, caras, rigs, balon, overlay/clima) pero `p6vk3d_owns3d` hace que no emita
  rasterizado ni `mesh_draw`/overlay; `pes6_p6vk3d_init` fija `PES6_GE_ASYNC=0` para que
  capturas y cuadro compartan hilo mientras no haya copia sincronizada de rigs/vista.
- **Pendiente de esta fase:** la 2D (HUD, marcador, radar, menus dentro del partido y fade)
  no se dibuja sobre el 3D de P6VK; queda para la fase siguiente. El host de escritorio y
  la verificacion visual en dispositivo quedan pendientes. CMake Android compila los
  shaders de `runtime/render` y enlaza `runtime/render` + `render_bridge.c` + `p6vk3d.c` en
  `libpes6_gl.so` y `libpes6_vk.so`.


## Cuerpos P6VK: mangas con inner y colision de tela (26/12/2026)

- **Mangas que desaparecian con inner:** en `body_from_captures` (`render_bridge.c`) se aplicaba
  `skin_cats` (resultado de `pes6_inner_split`, que quita 3/31/34/35 y anade 54/55/56) a **todos**
  los nodos. Eso borraba del nodo `0x68` las categorias 3/31 (mangas de la camiseta) cuando el
  jugador tenia inner y el cuerpo traia las piezas 54/55. El camino GE (`p6mbody.c`) ya lo
  limitaba al nodo `0x65`. Ahora en el puente el split de piel/inner se aplica solo al nodo
  `0x65`; el nodo `0x68` conserva las categorias completas. Cuerpos sin 54/55 (PS2/PC antiguos)
  siguen sin activar inner hasta ejecutar `add_inner.py`/`fix_huesos.py` (docs/87).
- **Verificado en fixture local:** `body0996` PC + `add_inner.py` + `inner.txt`: 22 inner,
  22 tela, 25 secciones, 365 draws; `body0996` PS2 + `add_inner.py`: 22 inner, 22 tela,
  24 secciones, 365 draws. Antes el nodo 0x68 perdia las secciones de manga al activar inner.
- **Colision de tela:** detalle en docs/86 ("Colision de la tela con brazos y piernas"). El
  puente P6VK simula la tela en CPU (`p6mcloth_step`) con la colision nueva contra los triangulos
  de piel del nodo 0x65 (tronco, brazos, piernas, munecas/manos). `game_bridge_test --body-tex
  --cloth` con y sin inner pasa (22 telas); `p6mcloth_test` con PS2 y PC da movimiento max
  13,96 cm y 0 fallos.

## Log de dispositivo del 26/12 (23:18): APK anterior al 3D P6VK

- `pes6.log` de `/storage/emulated/0/PES6Recomp`: `[p6mbody] 149 cuerpo(s) P6M ...`
  (los instalados en `assets/bodies`), sin errores ni cierre; `[inner] ... puestos 0` en
  todas las ventanas de 10 s.
- **No uso P6VK:** no hay linea `[p6vk3d] motor 3D propio activo` y si aparecen
  `[p6mbody] tela: en la GPU`, `[p6m] ruta GPU fija activa` y `VK: draws P6M`, o sea el
  GE dibujando el 3D. El APK instalado es anterior a `3ec04f5` (o se forzo `PES6_P6VK=0`)
  y no incluye las correcciones de mangas/colision del puente P6VK. Hay que instalar el
  artefacto de `333b50f` (o posterior) para probarlas.

## Verificacion headless del 3D P6VK y LOD lejano de 13 huesos (27/12/2026)

- **Host headless:** `runtime/desktop/CMakeLists.txt` enlaza `render_bridge.c`, `p6vk3d.c` y
  `runtime/render` en el target `pes6` cuando `PES6_USE_VK` esta activo, con los shaders
  SPIR-V generados por `tools/spv2c_pairs.py`. `main.c` llama a `pes6_p6vk3d_init(root)` con
  `PES6_P6VK=1` y a `pes6_p6vk3d_render` en cada flip; `PES6_P6VK_CAPTURE=file.ppm` guarda
  el cuadro P6VK, `PES6_P6VK_LOG=1` imprime `[p6vk3d] cuadro N: jugadores/cuerpos/...` cada
  120 cuadros y `PES6_P6VK_BODY_MODEL=N` fuerza el modelo de cuerpo. `PES6_IO_ROOT` apunta a
  una raiz con symlinks a assets (en `tmp/p6vk_io` con `inner.txt`).
- **Bug de captura de rigs (`faces.c`):** `psp_orig_model_render()` pisa los registros de
  argumento `r5`/`r6`; al leerlos despues quedaban matriz/instancia equivocadas y los rigs
  de 19 huesos no se capturaban (solo se veian 22 cuerpos tras guardar `mr_matrix` y
  `mr_instance` antes de llamar al original). El numero de huesos del modelo se lee tambien
  antes (`psp_read32(r4 + 0x0C)`).
- **Rayas gigantes desde algunos jugadores:** la PSP dibuja a los jugadores lejanos con un
  modelo de **13 huesos** (p. ej. `model=09afbd90`, `+0x0C = 13`, frente a `09add480` de
  19). En `model_render` (`0x0881607C`/`0x08816230`) se copian `*(model+0x0C)` matrices a la
  tabla 1 (`0x089E19C0`); con 13 huesos solo se escriben las ranuras 0..12. Medido en
  partido: ranuras 0..11 identicas a las del modelo de 19 y **ranura 12 = cabeza**
  (`t1_16`); las ranuras 13..18 quedan con la pose del ultimo jugador de 19 huesos (otra
  posicion en el campo). El puente usaba la tabla completa: los vertices con peso a `t1_12..18`
  se iban a otro jugador y formaban triangulos de cientos de unidades (bbox `maxedge` 715..1379
  u; con el jugador correcto ~15 u).
- **Correccion:** los huesos ausentes en el LOD de 13 siguen **rigidos a su ancestro
  presente** en el esqueleto de 19 (pies `t1_12,t1_13` → `4,5`; antebrazos/manos
  `t1_14,t1_15,t1_17,t1_18` → `9,10`; la cabeza usa la ranura 12). `faces.c` pasa el numero
  de huesos a `pes6_p6mbody_capture_node`/`pes6_render_bridge_capture_active`; el puente
  guarda `bridge_rig.low13`, construye `t1w` con la ranura 12 = cabeza y los ausentes
  duplicando a su ancestro, y `render_mesh_set_live_rig_lod` (`render.c`) y `cloth_pose`
  (`render_bridge.c`) copian la **matriz de skin ya calculada** del ancestro (`out[ancestro]`,
  con su `inv_bind`) a los huesos ausentes, no solo la matriz viva. El camino GE
  (`p6mbody.c`) guarda `g_rig_low`, incluye el LOD en hash/pose y en `pose_from_rig` mapea
  las ranuras y copia la pose del ancestro.
- **Verificacion:** `tools/ref_match.sh` headless con
  `PES6_GPU=1 PES6_VK_LIB=/system/lib64/libvulkan.so PES6_P6VK=1 PES6_P6VK_LOG=1
  PES6_P6VK_CAPTURE=... PES6_IO_ROOT=tmp/p6vk_io PES6_STOP_AT=8@530` (con tela CPU):
  `[p6vk3d] cuadro 481: jugadores 22 cuerpos 22 inner 0 tela 22 caras 0 balon 1 ... draws
  75295`; captura `cap_final2` limpia (22 cuerpos y 22 telas, sin rayas). `P2M`/`SKIN`:
  bbox de los cuerpos ~`-24..22 x -76..2 x -15..10`, `maxedge` max 15.4 u. `p6mbody_test`
  149/149 PASS con la prueba nueva `lod13` (error max 8e-6). Captura GE sin P6VK en
  `tmp/p6vk_io/ge_low13_s8_000530.ppm` (ver `run_ge_low13.log`).
- **Pendiente:** probar en dispositivo con APK nueva; la capa 2D sobre P6VK sigue pendiente.

## Sombras PS2 que no se veian en P6VK (27/12/2026)

- **Sin GRID/BLOB en los assets instalados:** `assets/stadiums.p6pak` y los
  `assets/stadiums/stadium_XX.p6pak` (36) se generaron antes de que `p6_import.py`
  anadiese las entradas type 13 GRID y 14 BLOB. `pes6_assets_shadow()` devolvia 0,
  `sh_assets_load()` fallaba y `shadows_build` salia con `sombras 0` aunque el estadio
  se viera. Nuevo modo `tools/ps2/p6_import.py stadiums ... --shadows-only`: extrae solo
  GRID/BLOB de la ISO/AFS PS2 (variantes 0 dia y 3 noche, 36 estadios = 144 entradas,
  603 824 B) a un P6PAK compacto que se usa como `assets/stadiums.p6pak` (los modelos
  siguen en `assets/stadiums/`). Generado `tmp/stadiums_sombras.p6pak`
  (SHA-256 `18b55afc0d9a34a22e7744768e630a0ef5ee4fce89cd559311fee417ef776775`) y copiado al dispositivo.
- **Desbordamiento del buffer de overlay:** `render_engine` tenia `ovcap = 16384`
  vertices; una sombra LOD0 (bloque 0) son 258 v / 262 tri = 786 vertices, y 22
  jugadores + balon superan 16 384 -> `render: demasiados vertices de sombra` y el cuadro
  P6VK fallaba (se veia el ultimo cuadro valido). Subido `ovcap` a 65 536 en
  `runtime/render/render.c`.
- **Diagnostico:** `PES6_SHADOW_LOG=1` imprime `[shadows] log N: wk=.. night=..
  estadio=.. assets=.. grid=.. blob=.. src=.. ball=..` cada 120 cuadros y el resumen de
  rango/alfa de los vertices de sombra.
- **Verificado en headless** (`PES6_P6VK=1 PES6_WEATHER=clear PES6_NO_CLOTH=1
  PES6_SHADOW_LOG=1`, `PES6_IO_ROOT=tmp/p6vk_io` con `assets/stadiums.p6pak` apuntando
  al P6PAK de sombras): `8@481` con `sombras 22`, `cuadro 481` sin fallos y capturas
  `8@490`/`8@530` con sombras PS2 largas de los jugadores (`cap_shadow7`/
  `cap_shadow_wide`). La direccion diurna se corrigio el 27/12 tras la indicacion del
  usuario: con `(-1.28,+1.2)` las sombras caian al lado contrario (derecha-abajo);
  usando `(+1.28,-1.2)` caen a la izquierda-arriba como en PS2; de noche el conjunto de
  cuatro luces `sx - X/5120` es invariante al giro 180. Captura final
  `cap_shadow_fix.ppm` (8@490). En lluvia/nieve `shadows_build` salia a proposito
  (`wk != 0`) y se usaba la mascara 0x81 de `mask_auto_build`.

- **Alfa de la sombra (27/12/2026):** el codigo restaba `C.x*y` dando alfa constante
  (`0.164` en todo el vertice, porque `y` es negativa): la sombra salia entera oscura
  hasta la punta y el tramo lejano parecia una mancha difusa. El VU PS2 usa
  `C.y + C.x*Y_ps2` y la `y` del mundo P6VK ya es `Y_ps2` (negativa arriba), asi que
  ahora el alfa baja de `Cy` en los pies (~0.164) a ~0.02 en la cabeza y la sombra se
  apaga hacia la punta como en la captura PS2 (`tmp/ps2states/despejado_dia/Screenshot.png`).
  Captura headless `cap_shadow_fade.ppm` (8@490).


## Correcciones P6VK del 27/12/2026 (continuacion)

- **Sombras en lluvia/nieve:** `shadows_build` ya no sale con `wk != 0`: elige la variante
  del pack de sombras por noche (`night ? 3 : 0`, disponibles v0 y v3 para los 36
  estadios) y emite las sombras PS2 normales; `mask_auto_build` sigue disponible para la
  mascara 0x81. La direccion diurna se mantiene en `(+1.28,-1.2)` con `dx = -y*Lx`
  (`shadow_emit_*`); el intento con `(-1.28,+1.2)` ponia las sombras a la derecha-abajo
  (captura `cap_diag2.ppm` anotada por el usuario) y se revirtio: en `cap_fix560.ppm`
  caen a la izquierda-arriba como en `tmp/ps2states/despejado_dia/Screenshot.png`.
  Verificado tambien con nieve (`PES6_WEATHER=snow`, `8@560`, `run_snow_fix.log`,
  `cap_snow_fix.ppm`): `sombras 22`, `orig 2`, `balon 1`, `overlays 2` y sombras
  izquierda-arriba.
- **Rendimiento: el anillo de transformacion se llenaba en P6VK.** `draw_prim` seguia
  llamando a `xf_block_new` y transformando todos los vertices en CPU aunque
  `p6vk3d_owns3d()` fuera cierto; como el GE no vaciaba, a los ~12000 bloques el anillo
  quedaba lleno y el log del dispositivo mostraba `ge_vk: the transform ring filled
  (12000 blocks): 893060 primitives on the CPU`, bajando de 60 a ~20 fps. Ahora con P6VK
  activo se saltan tanto `xf_block_new` como el bucle de `vertex_transform` (las
  capturas debiles siguen haciendose antes). Headless sin mensaje de anillo.
- **Caras y balon P6VK en espacio de vista:** las capturas del GE (`S.world`) estan en
  espacio de vista; el puente las usaba tal cual con `view_proj` y salian fuera de sitio
  (p. ej. cara en `t=(1.8,-29.3,2167.3)`). Ahora se pasan a mundo con `mat4_mul(inv_view,
  model)`: la cara 1873 queda en `t=(-1.8,-74.6,4.5)`. El balon P6M ademas necesita la
  escala `1/32768` de sus vertices (`ball_model` escalado en columnas 0..2 antes de
  `inv_view`), y el respaldo `ball_orig` tambien usa `inv_view`; antes la malla P6M
  quedaba desplazada/escalada y no se veia. En escritorio `on_flip` llama a
  `pes6_balls_apply()` como el selector de Android para probar la ruta P6M.
- **Balones P6M mayores de 1 MiB:** `balls.c` `MAX_FILE` sube a 16 MiB (hay balones P6M
  de hasta ~4,3 MB; antes `serve()` los rechazaba con "no es un P6M valido").
- **Cabezas originales del juego en P6VK:** para los jugadores sin P6M en
  `assets/heads`, el GE sustituia su cabeza y P6VK solo dibujaba la cabeza generica del
  cuerpo P6M. `faces.c` llama ahora a `face_parts()` para todos los modelos de cabeza, y
  `ge.c` captura las primitivas originales (`wt=0`, texturas 32x64 y 256x128, hasta ~37
  primitivas por jugador) con color ya iluminado (`light_vertex`). El puente agrupa por
  nodo/material, reutiliza una `render_mesh` por nodo y actualiza vertices cada cuadro
  (`render_mesh_update_vertices`); `PES6_P6VK_PRIM_LOG=1` registra las primitivas. En
  `cap_heads.ppm` (8@560) los dos jugadores del circulo central muestran pelo y piel
  distintos del juego, ademas del balon P6M y las sombras; antes eran cabezas genericas
  iguales.
- **Visor de modelos:** boton **Carpeta** en Datos > Modelos 3D con el navegador de
  carpetas nativo (`fb_for=4`, se conserva la carpeta elegida en la sesion); las cabezas
  P6M (materiales `cara/pelo/...` o nodos `0x9000..0x900f`) se pasan del espacio de cara
  `(x,y,z)` al del visor con `(-z,-y,-x)` para verse de pie y de frente (probado con
  `1044.p6m`: frente, perfil y tres cuartos derechos).

## Cabellos, todo el 3D en P6VK y rendimiento (27/12/2026)

- **Cabellos:** los modelos adjuntos al jugador que no son la cabeza (pelo, etc.) se
  anuncian tambien en `faces.c` (`face_parts` recorre cualquier modelo adjunto de
  1..16 trozos; los de cabeza usan ranuras 0..4 y los demas la ranura
  `PES6_GE_FACE_SLOT_HAIR = 5`). `ge.c` los captura igual que la cabeza original (grupo
  1 del puente, misma matriz de nodo) y el puente los dibuja con su textura,
  alpha-test/blend y luz capturada. La cabeza y el pelo de jugadores sin P6M en
  `assets/heads` salen ya con el aspecto del juego (`cap_hair.ppm`, `cap_lit.ppm`).
  Con `PES6_P6VK_MISS_LOG=1` no queda ninguna primitiva 3D (tipo 3..5) sin capturar en
  la escena 8: estadio, cuerpos, caras/pelos, balon, sombras y clima los dibuja el
  puente propio.
- **Iluminacion en GPU:** las primitivas capturadas de cabeza/pelo llevan color crudo y
  `render_lighting` capturado del GE; el shader de `runtime/render` las ilumina con la
  misma matriz de vista del GE (`h->model`), sin `light_vertex` en CPU por vertice.
- **Identidad y cache de texturas:** `htex_get` identifica las texturas por el hash
  exacto de sus pixeles RGBA (`px_hash`) y no por el puntero del guest; un memo por
  `tex_key` evita rehacer el hash dentro del cuadro. El puente reutiliza textura si el
  contenido no cambia.
- **Reconstruccion por cuadro (causa de ir lento):** con `BRIDGE_MAX_HEADS=32` habia 42
  entradas jugador/grupo (21 jugadores x cabeza y pelo) y el LRU las expulsaba y
  reconstruia cada cuadro: `run_hair.log` tenia 579 `render: head_orig`. La tabla sube a
  128 entradas (clave: nodo de render; los 23 nodos de jugador son estables). Con eso
  `run_time3.log` hace 45 construcciones hasta 8@620 (42 iniciales + 3 por cambio de
  material), sin expulsiones (`used=42`), y los buffers de vertice del cuadro se
  reutilizan (`render_mesh_update_vertices`, scratch `ht_*` en el puente). En partido
  hasta 8@780 (`run_game.log`): 52 construcciones totales y 0 primitivas en
  `PES6_P6VK_MISS_LOG`; captura `cap_game.ppm` con pelo, cabezas, balon y sombras.
- **Diagnostico:** `[p6vk3d]` incluye ahora `orig N` y el tiempo de
  `pes6_render_bridge_frame` en ms; `PES6_BRIDGE_LOG=1` imprime cabezas
  `active/used/builds` cada 120 cuadros.


## Rendimiento P6VK, lectura GPU y retirada de la carpeta mods (27/12/2026)

- **La lectura CPU era el cuello real:** `render_frame_scene_overlay_split` copiaba el
  target con `memcpy` desde un buffer `HOST_VISIBLE|HOST_COHERENT`. En Adreno 650 ese
  tipo (0x0F) se comporta como write-combined: 2 MB de `memcpy` costaban 23-25 ms por
  cuadro (`[render-time]`), mientras la GPU (`submit_wait`) tardaba solo ~2-3 ms. El
  microbanco con `vkCreateBuffer` + `vkMapMemory` da 25,56 ms por 10 copias (una copia
  por iteracion) para el tipo 0x0F frente a 1,81 ms para el tipo `0x0B`
  (`HOST_VISIBLE|HOST_CACHED` sin coherencia). `make_readback_buffer` elige ahora ese
  tipo cacheado no coherente y `rb_invalidate` llama a `vkInvalidateMappedMemoryRanges`
  tras `vkQueueWaitIdle`. Resultado en headless (`run_steady2.log`, `run_batch.log`):
  `readback` 1,5-2,6 ms, `submit_wait` 1,8-3,8 ms, `encode` 1,1-1,6 ms.
- **GE en hilo propio en Android:** `p6vk3d.c` ya no fuerza `PES6_GE_ASYNC=0` en
  Android. Las capturas de rigs/vista se encolan con `pes6_ge_post` (anillos de 256 y 64
  ranuras) y el cuadro P6VK (`show_job`) se dibuja en el hilo del GE, en serie con sus
  dibujos; el hilo del juego sigue simulando. En escritorio sin ventana se mantiene el GE
  sincrono porque `on_flip` llama al render desde el hilo del juego.
- **Ruta rapida del cuerpo en el GE:** cuando P6VK ya posee el 3D
  (`pes6_p6vk3d_owns3d()`), el hook de `p6mbody.c` no construye rig/bits/malla/tela del
  GE: solo identifica nodo y jugador y devuelve `*mesh=NULL`; `ge.c` sigue capturando la
  textura del cuerpo. Fuera de la escena 3D (p. ej. Editar) el camino GE completo sigue
  activo. Esto elimina el `[p6mbody] por cuadro: 7.8 ms` y el 3D duplicado en la GE del
  log de dispositivo.
- **Firma de texturas por jugador:** la clave global `btex_gen` reconstruia los 22
  cuerpos cada vez que entraba o cambiaba la textura de cualquier jugador.
  `btex_player_sig` firma las entradas `btex` de cada `db_id` (ordenadas) y
  `bridge_body` solo se reconstruye si cambia su firma. `run_batch.log`: 25
  `body_textured` (22 iniciales + 3) frente a 88 antes; sin reconstrucciones por cuadro.
- **Subida de texturas por lotes:** `upload_tex_batch` (`runtime/render/render.c`) crea
  todas las imagenes de una malla, copia sus texeles en un solo staging y hace un unico
  `vkQueueSubmit` + `vkQueueWaitIdle` (antes habia una espera por textura: cientos al
  entrar los 22 cuerpos y 42 cabezas). `cap_batch.ppm` es identica pixel a pixel a
  `cap_steady2.ppm`.
- **Medicion headless (archivos P6VK compilados -O2, 4 nucleos pequenos nice 19,
  `PES6_NO_CLOTH=1`, 8@620):** `run_batch.log` en 600: total 12,16 ms (`sync 0,11`,
  `bodies 1,69` promedio con 3 reconstrucciones, `mas_cpu 2,76` promedio con 3 cabezas,
  `gpu_render 7,59` = encode 1,58 + submit_wait 3,17 + readback 2,59); `[p6vk3d] cuadro
  601` 11,55 ms con 22 cuerpos, 22 sombras, 11 orig, 0 primitivas sin capturar. Antes de
  estos cambios el mismo cuadro daba ~31,8 ms (`run_fast.log`) solo por la lectura.
- **Tela en el puente (CPU) y `set_vertex_offsets`:** `PES6_BRIDGE_TIMING=1` desglosa
  ahora `cloth` (espera a los hilos de tela), `apply` (subir offsets de tela a los vertices)
  y `resto`. En `run_cloth2.log`/`run_break.log`/`run_final.log` (4 nucleos pequenos,
  con tela): la ventana 480 incluye el primer paso de tela (settle de 22 telas, ~44 ms de
  promedio en headless) y 3 reconstrucciones de cuerpo con tela; la ventana 600 queda en
  `cloth 13,46 apply 1,05 resto 3,24` ms de promedio. `render_mesh_set_vertex_offsets`
  detecta la misma lista de vertices de tela y evita restaurar/rehacer `olist` cada
  cuadro (`apply` medio 1,38 -> 1,05 ms). `run_final.log` termina con 0 lineas
  `p6vk-miss`, 25 `body_textured` (22+3) y 45 `head_orig` (42+3); `cap_final2.ppm` es
  identica a `cap_cloth2.ppm`. El coste de tela en dispositivo (nucleos grandes, O2) no
  se ha medido aun; la prueba con APK nueva dira si el presupuesto de 16,7 ms se cumple
  con tela activa (sin tela el headless O2 ya da 12,16 ms en la ventana 600).
- **Limpieza de `mods`:** `pick_root` ya no crea `mods/` ni sus subcarpetas y `pes6_playerlist_init`
  escribe en `<raiz>/config/playerlist.txt` (migra `mods/playerlist.txt`); `balls.c` y `stadiums.c` guardan `last.txt` en
  `assets/balls/last.txt` y `assets/stadiums/last.txt` (con lectura de respaldo de la
  ruta antigua). `extract_mods` migra `mods/balls/last.txt`, `mods/stadiums/last.txt` y
  `mods/models` (a `<raiz>/models`) y borra `mods/` si el APK no trae indice de mods y no
  hay parches instalados (`mod.json`/`version.txt`). El visor de modelos abre por defecto
  `<raiz>/models` si existe y el selector de carpeta parte de ahi.

## Sombras PS2 en el GE (27/12/2026)

- El calculo de sombras dinamicas PS2 del puente P6VK se separa en `runtime/common/ps2shadows.c|h`
  (mismos datos `ps2_shadow_data.h`, rejilla/blob de `assets/stadiums.p6pak`, alfa VU1 y
  luces dia/noche) y se dibuja en la **pasada de overlay del GE**, cuando ya terminaron todos
  los cuerpos del cuadro. `ge.c` guarda/restaura `S.cmd/world/view/proj` en `overlay_pts_draw`,
  asi que las sombras no tocan la iluminacion, el estado ni los shaders de los cuerpos: solo
  escriben triangulos negros con alfa sobre el cesped (con z-test, sin escribir Z).
- Captura de fuentes: `p6mbody.c` llama a `pes6_ps2shadows_capture_node` en el hilo del juego
  (copia T1 de los huesos 0..5 y la matriz `node+0x50`) y encola un trabajo al hilo del GE;
  el balon P6M se captura en `ge.c` al dibujarlo (`S.world` + radio de la malla).
  `pes6_ps2shadows_build` usa la vista 4x3 del overlay y elige la rejilla/blob del estadio:
  - **Estadio nativo P6M** (`pes6_stadiums_current_ps2() >= 0`): entradas `type=14` de
    `assets/stadiums.p6pak` (variante 0 dia / 3 noche).
  - **Estadio base de la PSP** (`S.sel == -1 && S.applied == -1`):
    `pes6_stadiums_base_shadow()` lee del `0_text.afs` la entrada que el juego eligio con
    `tabla[2*byte[0x089F5F78] + noche]` (`0x089B1754`, 9581..9584) y saca del bloque 3 su
    rejilla de cobertura y su blob de 416 B, con el mismo formato que usa el calculo de
    sombras PS2. Datos reales: 9581/9583 dia, rejilla de 8528 B (cabecera `0c` + 900 celdas,
    43 con triangulos) y blob `H=100, nearVal=0.3, nearD=0.2, farD=2.5, farVal=0.35`;
    9582/9584 noche, rejilla de 7216 B (todas las celdas a cero) y blob
    `H=80, nearVal=0.3, nearD=0, farD=2.5, farVal=0.25`. Se cachea la ultima entrada leida.
  Desactivadas por defecto por rendimiento: `PES6_SHADOWS=1` las activa (y `=0` las apaga,
  sin capturar ni construir vertices); `PES6_SHADOW_LOG=1` imprime `[shadows]` con
  `estadio/assets/grid/blob/ball` (`base PSP -1` en el estadio base) y rango de
  vertices/alfa. `PES6_TEST_NIGHT=1` fuerza el byte de noche `0x089F5F76` (como en
  `p6mesh_test`) para probar la variante nocturna tambien en el juego.
  `runtime/desktop/main.c` inicializa `pes6_stadiums_init(psp_io_root())` y aplica el
  estadio en `on_vblank` para poder probar el estadio P6M en escritorio como en Android.
- Verificado en headless (estadio `PS2 02 Catalonia Stadium`, `run_shadow_on.log`): 22
  sombras de jugador + balon (`verts=16428`, alfa 0.000..0.220; balon 468 vertices, alfa
  0.165), captura con sombras largas correctas. Contra la misma corrida con
  `PES6_SHADOWS=0`: 840 pixeles cambiados, todos de cesped (luminancia <= 128), ninguno de
  cuerpo/textura clara; la iluminacion de los cuerpos es identica pixel a pixel. Regresion
  tras anadir el estadio base (`run_nat_s600_on.log`, `8@600`): mismos 16428 vertices,
  `grid=8320 blob=416`.
- Verificado en headless con **estadio base** (`last.txt` vacio, `PES6_IO_ROOT=tmp/shadow_io`,
  `8@600`, `PES6_WEATHER=clear`):
  - Dia (`run_base_s600_on.log`): `entrada=9581 grid=8528 blob=416`, 16428 vertices en
    `[shadows] verts=...` (22 jugadores + balon), alfa 0..0.345. Contra `PES6_SHADOWS=0`
    (`cap_base_s600_on.ppm` vs `cap_base_s600_off.ppm`): 876 pixeles cambiados, todos mas
    oscuros y de la superficie del campo (cesped y 4 pixeles de linea gris); ningun pixel de
    jugador/balon cambia.
  - Noche (`PES6_TEST_NIGHT=1`, `run_base_night_final.log`): el juego elige la entrada 9582
    (`night=1`, `entrada=9582 grid=7216 blob=416`). Las sombras de noche usan la **misma
    silueta que de dia** (bloque 0 en LOD 0/1, bloque 1 en el resto) y las **4 direcciones en
    la alineacion de la sombra de dia/PSP**: `D=(+1.28,-1.2)`, `-D` y sus perpendiculares
    `(1.2,1.28)` y `(-1.2,-1.28)` (misma longitud que `D`), para jugadores y balon; ya no se
    usa la plantilla en estrella (bloque 2) ni las luces de esquina `sx - X/5120` que
    quedaban mas cortas y formaban un capullo en vez de una X. Resultado: 65712 vertices de
    jugador y 1872 de balon, alfa 0..0.298. Contra `PES6_SHADOWS=0`
    (`cap_base_night_final.ppm` vs `cap_base_night_off.ppm`): 2688 pixeles cambiados, todos
    mas oscuros y de campo; ningun cuerpo cambia.

## Config, log de Android y version_last (27/12/2026)

- Nuevo `runtime/common/confdir.c|h` (`pes6_config_path`, `pes6_config_move_old`): los archivos
  de configuracion del jugador viven en `<raiz>/config/`:
  `net_id`, `ml_curves.bin`, `inner.txt`, `playerlist.txt`, `settings.txt` y `env.txt`. Al primer
  uso se migran las rutas viejas (`<raiz>/net_id`, `<raiz>/ml_curves.bin`, `<raiz>/inner.txt`,
  `<raiz>/mods/playerlist.txt`, `<raiz>/settings.txt`, `<raiz>/env.txt`), y
  `pes6_playerlist_init(root)` vuelve a llamarse al arrancar (escritorio y Android) para crear
  `config/playerlist.txt` si falta. `runtime/android/loader.c` lee `config/settings.txt` y
  `config/env.txt` (con la ruta vieja como respaldo) antes de elegir motor.
- Android ya no rota `pes6.log` a `pes6_anterior.log`: el log de la sesion se abre de cero en
  `pes6.log` y no se genera el archivo anterior.
- `version_last.txt` eliminado: `pes6_version_last()` desaparece y el lanzador preselecciona la
  version guardada en `settings.txt` (`version=`). El archivo viejo sin uso se borra al aplicar
  la version.
- Herramientas de telefono/CI (`phone_dip_test.sh`, `phone_gpu_run.sh`, `phone_rollback.sh`,
  `ci/emu_run.sh`, `ci/kitinfo_run.sh`) escriben `config/settings.txt` y `config/env.txt`.
- Verificado en escritorio con una raiz temporal (`tmp/cfgtest`): `net_id`, `ml_curves.bin`,
  `inner.txt`, `mods/playerlist.txt` y `settings.txt` viejos quedan movidos a `config/` y
  `version_last.txt` desaparece; `env.txt` se migra en Android (`load_env`). `build` de
  escritorio OK. La build Android no se compila en local (solo CI).

## Cuerpos PS2 con inner y manga verificada (27/12/2026)

- Se vuelve a los **cuerpos convertidos desde PS2** (`tools/ps2/bodies_p6m.py` con
  `~/pes6data/ps2_0_text.afs`, 149 entradas 996..1144 en `tmp/bodies_p6m_ps2_raw/`). El inner
  se hace copiando la malla del brazo con `tools/p6m/add_inner.py` (cats 3/31 -> 54 y
  34/35 -> 55): manga encima del brazo con textura de arrugas y corte en la muneca
  (`|x| <= 298`), 146/149 con inner en `tmp/bodies_p6m_ps2/` (1116/1117/1118 sin brazos).
  `validate --profile full` 149/149 PASS; `p6mbody_test` 149/149 PASS (146
  `inner+mangas OK`). Se descarto el `inner.fmdl` de PES 2021 retargetado A->T: su brazo
  queda ~7 u desplazado respecto al de PS2 y choca con la camisa.
- `p6mbody.c` (`pose_from_rig`, LOD 13): los huesos `t2_*` colgados de un `t1` heredado
  (cuerpos PS2 con 46 huesos) van rigidos con el mismo ancestro y sus hijos `t2` heredan a su
  vez. Antes el LOD 13 PS2 daba error max 19,9; ahora `p6mbody_test` pasa 149/149 con error
  max 0.000015.
- `tools/p6mbody_test.c`: si el cuerpo trae inner comprueba `pes6_inner_prepare` (54/55/56),
  `pes6_inner_split` (quita 3/31/34/35 y anade 54/55/56 solo en el nodo 0x65), que las mallas
  inner y piel restante no esten vacias, y que las mangas del nodo 0x68 (cats 3/31) sigan
  presentes con el mismo hash/geometria que antes de preparar el inner. Resultado en los 149
  PS2: 149 PASS, 146 con `inner+mangas OK` (`tmp/bodies_p6m_ps2_p6mbody.log`).
- Los 149 `body0996..1144.p6m` PS2+inner se copiaron a
  `/storage/emulated/0/PES6Recomp/assets/bodies/` sustituyendo los de PC (md5 149/149
  identico al directorio generado). La previa visible con la textura de arrugas esta en
  `tmp/preview_ps2inner/previa_ps2_p6m_inner.png` (`tools/p6m/preview_inner.py`, `--mode tex`);
  la version con textura real del kit (Arsenal 2006-07 de `kits.p6pak`, vista corregida sin
  espejo) se hace con `preview_inner.py ... --kit team64.png` y `p6m render ... --mode tex`.
  Las sombras siguen desactivadas por defecto (`PES6_SHADOWS=1` para probar).

## Sombras desactivadas por defecto (27/12/2026)

- `ps2shadows.c`: `sh_on()` devuelve 0 si `PES6_SHADOWS` no es `1`/distinto de 0; la captura
  de rigs (`pes6_ps2shadows_capture_node`) tambien sale sin encolar trabajo cuando estan
  apagadas. Para probarlas: `PES6_SHADOWS=1`. El resto de verificaciones de sombras de este
  documento se hicieron con `PES6_SHADOWS=1` (las pruebas de comparacion con `=0` siguen
  valiendo como estado apagado).

## Etapa 3D del juego original

P6VK dibuja todo lo que envía el juego (3D y 2D, todas las escenas): `ge.c` transforma, recorta y
descarta con su propio código y entrega los triángulos; el píxel lo resuelve `p2d.frag` con las
reglas enteras del GE. `PES6_P6VK_3D=assets` conserva el modo anterior (partido reconstruido con
assets PS2/P6M). Referencia de comparación: `PES6_GPU=0` (GE por software).

- Fase 1 (hecha): partido, menús, pausa y 16:9 con modelos y texturas originales.
- Fase 2: transformación, skinning e iluminación en la GPU.
- Fase 3: rendimiento en Android y retirar lo que quede del rasterizado GE.
- Fase 4: assets nuevos uno por uno (estadio, cuerpos, caras, balón).

Sin cubrir: framebuffers y videos escritos por la CPU y copias de bloques a VRAM.

## Fase 2, paso 1: lo opaco sin leer el destino (28/12/2026)

- Medido en partido: casi todos los vertices 3D llegan con la mezcla activa, y el lector del destino
  obliga a separar solapes con posiciones de pantalla calculadas en CPU.
- Con mezcla "alfa de la fuente", textura y vertices con alfa 255, el resultado es exactamente la
  fuente: se dibuja sin leer el destino, escribiendo solo RGB (el alfa/stencil queda).
- 8@560: imagen P6VK identica pixel a pixel; 1410 -> 1306 dibujos en el cuadro medido.
- Falta: transformar en GPU (huesos, luz, niebla) lo que va por este camino; lo que mezcla de
  verdad sigue necesitando las posiciones en CPU.

## Fase 2 para Adreno 650 (Vulkan 1.1 sin extensiones, 28/12/2026)

- Se quita la via `rasterization_order_attachment_access`: el 650 del proyecto no la usa.
- Triangulo con mezcla "alfa de la fuente" y alfa 255 en vertices y en todos los texeles que puede
  leer (todos los niveles): se dibuja opaco, solo RGB.
- Barrera solo si un triangulo que lee el destino pisa algo escrito desde la anterior (tambien
  entre lotes distintos).
- 8@560: 1410 -> 869 dibujos, 415 barreras en el cuadro medido; imagen identica (partido y menu),
  0 VUIDs.
- Coste: el analisis en CPU sube alrededor de 1-2 ms por cuadro de partido en el PC de pruebas.
  Falta medir en el telefono si lo ahorrado en el controlador lo compensa.

## Mezcla nativa en partido (28/12/2026)

- "Alfa de la fuente" (sin mascara) la mezcla la GPU: 1034 -> 100 dibujos, 504 -> 0 barreras en el
  cuadro medido. Menus y resto de modos siguen con la cuenta del GE. `PES6_P6VK_HWBLEND=0` la apaga.
- No es identica: el GE mezcla y guarda en 5551 con tramado; aqui se mezcla en 8888. En la secuencia
  8@720..900, 94 % de pixeles a 8 niveles o menos (maximo 42). Aprobada por el usuario con video.

## P6VK apagado por defecto (28/12/2026)

La 1.1.89-beta, probada en un Adreno 650: paneles sin dibujar en el arranque, banderas cortadas y
partido a 25-30 fps (hilo del GE al 70-77 %). En PC (llvmpipe) los menus salen igual que con el GE, asi
que esos fallos no se reproducen aqui. Vuelve el dibujo de la 1.1.88; `PES6_P6VK=1` en
`config/env.txt` activa P6VK para seguir probando.

## Cuadro directo a la pantalla (28/12/2026)

P6VK usa el dispositivo Vulkan de ge_vk y su imagen se copia (volteada) a la pantalla en la GPU: ya no
baja a memoria, se copia en CPU y se vuelve a subir. `PES6_P6VK_DIRECT=0` vuelve al camino anterior.
Falta: la CPU aun espera a la GPU al terminar el cuadro, y las transformaciones siguen en CPU.

## Geometria en la GPU (partido)

En partido, los vertices llegan a P6VK en espacio del modelo y `runtime/render/shaders/p2d_xf.vert`
los transforma e ilumina (mismas cuentas que `ge.vert`); la etapa de pixel sigue siendo `p2d.frag`.
Cubre las primitivas del juego y las mallas (cuerpos, piezas y estadio P6M). Siguen en la CPU: menus,
2D, borrados, sombreado plano y estados que leen el destino. `PES6_P6VK_GPUGEO=0` lo desactiva.

Comprobado en PC (llvmpipe, 960x544) contra el camino de CPU: 8@200, 8@561 y 8@900, con y sin
estadio de PS2, 0 VUIDs; diferencias solo de pixeles sueltos. El rendimiento en el telefono no esta
medido. Pendiente: vertices de las mallas guardados en la GPU (hoy se copian cada cuadro).

## Primero el juego base

Con `PES6_P6VK=1` la app no carga lo anadido (estadios, cuerpos, caras, botas, balones y kits):
P6VK tiene que dibujar bien el juego original antes. `PES6_P6VK_MODS=1` vuelve a cargarlo.
