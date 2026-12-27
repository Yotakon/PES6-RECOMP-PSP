# 60 — P6M Etapa 2: formato único, importadores y visor 3D (16/12/2026)

Estado: **implementado** el núcleo del formato único `P6M`, los importadores básicos y el
visor 3D software integrado en el menú Android. Sin tocar la recompilación del juego.

## Formato único P6M v1 (implementación real)

- `runtime/common/p6m.h|c`: contenedor `"P6M "`, `version=1`, índice de bloques versionados
  con CRC32. Bloques:
  - `GEOM`: vértices canónicos de 48 B (`pos3 f32`, `normal3 f32`, `uv2 f32`, `rgba4 u8`,
    `joints4 u8`, `weights4 u8`, pad 4 B), índices u32 y secciones de 32 B
    (`node, cat, mat, first_index, index_count, flags, src34, src40`).
  - `MATL`: materiales del GE (textura, alpha test/blend, cull, escala/offset UV, color base).
  - `TEX`: texturas embebidas (RGBA8 lineal; el lector acepta también índices 4/8 bits con
    paleta y los decodifica).
  - `MORPH`: morphs dentro del mismo P6M (canales con nombre, desplazamientos dispersos por
    vértice y `part[3]` de ojos/cuencas/boca).
  - `SKEL`: huesos con padre, nombre, TRS de reposo e `inv_bind` 4×4 column-major; los pesos
    e índices de hueso van en los vértices de GEOM (skin dentro de P6M, no hay formato aparte).
  - `ANIM`: clips con nombre, duración, fps y canales por hueso (T/R/S, claves con tiempo y
    valores 4 floats).
- `p6m_model_load`/`p6m_model_save`/`p6m_file_load`/`p6m_file_save`; CRC y límites de tamaño
  comprobados; `p6m_import_file` importa `.p6m`, `.mesh` P6M1 + `.morf` (migración), `.obj`,
  `.gltf` y `.glb`.
- `runtime/common/png.c|h`: añadido `pes6_png_load_mem()` (PNG en memoria con `fmemopen`) para
  texturas embebidas en GLB/glTF.
- Importadores actuales (`runtime/common/p6m_import.c`):
  - OBJ: vértices/UV/normales, caras trianguladas, `mtllib`/`usemtl`/`map_Kd` con PNG;
  - glTF 2.0 y GLB: buffers externos/BIN, accessors (float/uint/ushort/byte normalized),
    nodos con matriz o TRS y jerarquía, materiales `baseColorFactor` + textura PNG externa o
    embebida, primitivas triangulares;
  - P6M1 + P6MF: migración lectora (malla rígida, textura externa se resolverá al integrar
    el perfil de cara y los morphs de 15 gestos se cargan como canales `gesture_N`);
  - FBX: pendiente (devuelve error claro; se decidirá Assimp o conversión previa).
- Límite honesto: glTF/GLB de esqueletos y animaciones todavía no se importan a `SKEL`/`ANIM`
  (el contenedor P6M ya tiene los bloques); se implementará y probará en la etapa 6.

## Visor 3D y CLI

- `runtime/common/p6m_view.h|c`: render software a RGBA `0xAABBGGRR` con z-buffer, cámara
  orbital (yaw/pitch/distancia/pan), luz direccional, texturas con wrap, wireframe, normales,
  esqueleto y modo UV damero; aplica morphs/animaciones cuando el P6M tiene FORM/SKEL/ANIM
  (skin por pesos + `inv_bind` y canales T/R/S con interpolación lineal).
- `tools/p6m/p6m.c`: CLI de desarrollo/pruebas:
  - `p6m info ARCHIVO`
  - `p6m convert ENTRADA SALIDA.p6m`
  - `p6m render ENTRADA SALIDA.png [--mode solid|tex|wire|normals|skeleton|uv]
    [--view front|side|top|back] [--size WxH] [--yaw G --pitch G] [--anim N --time S]`
  - Compilación host: `cc -std=c11 -O2 -Iruntime/common -o p6m tools/p6m/p6m.c
    runtime/common/p6m.c runtime/common/p6m_import.c runtime/common/p6m_view.c
    runtime/common/png.c -lm -lz`.
- Interfaz Android (`runtime/common/launcher.c`, página `Datos > Modelos 3D`):
  explorador de `mods/models` (`.p6m/.mesh/.obj/.gltf/.glb`), visor embebido con arrastre
  para rotar, botones `Vista`, `Modo`, `Panel` (info/materiales/texturas/esqueleto/morphs/
  animaciones), `Anim`, `Zoom+`, `Zoom-` y `Convertir`; botones/teclado del mando para
  rotar, cargar, cambiar modo y vista. Añadido a CMake Android/desktop.

## Pruebas realizadas (host)

- `p6m convert test.obj test.p6m` + `info` + `render` (sólido y wireframe): 36 v, 12 tri,
  bounds −1..1 en los tres ejes, imagen 480×272 correcta.
- `p6m convert t.gltf test.p6m` y `t.glb`: 6 v, 2 tri, 1 material, 1 textura PNG embebida;
  render texturizado muestra el quad y el texel blanco en su esquina; `--mode normals` OK.
- `p6m convert test_face.mesh test_face.p6m` (P6M1 4 v + `.morf` de 15 gestos): 4 v, 2 tri,
  15 morphs; conserva `P6MF` migrado a bloque MORPH.
- `launcher.c`, `p6m*.c` y `png.c` compilan sin errores con `-Wall -Wextra` (solo aviso
  preexistente `flow` en launcher); el APK/emulador se probará en CI en la integración final.

## Correcciones del visor (16/12/2026)

- `p6m_view.c`: el centrado calculaba `cx` sumando también Y/Z y dejaba `cy`/`cz` en 0;
  ahora cada eje se promedia por separado (el modelo queda centrado en la previa).
- `p6m_view.c`: en modo sólido los materiales sin textura salían con color plano; ahora
  aplican `base_color` e iluminación, útil para inspeccionar la forma de modelos sin TEX.
- **27/12/2026:** `p6m_view.c` pintaba la vista frontal espejada horizontalmente (texto de
  los kits al revés). La cámara efectiva es `-Z` mirando a `+Z` (el frente del modelo es
  `z<0`), así que la derecha es `-x`: se niegan `vx`, `nx1` y las líneas de esqueleto.
  Ahora el texto se lee y la equipación queda en su lado real.

## Siguiente

- Etapa 3: perfiles de conversión a P6M (escala/ejes/UV por destino cara/pelo/balón/estadio/
  cuerpo), atlas/multimaterial, migración P6M2/P6PAK y escritura validada contra lectores del
  motor; FBX.
- Etapa 4: validador estructural PASS/WARNING/FAIL e informes exportables.
- Etapa 5: comparador; Etapa 6: esqueleto/animaciones glTF y pruebas de rig; Etapa 7:
  adaptador P6M → `pes6_ge_mesh` en Android y sustitución de formatos heredados.


## Visor: carpeta elegible y cabezas de pie (27/12/2026)

- La pagina Datos > Modelos 3D tiene un boton **Carpeta** (`fb_for=4` en `launcher.c`)
  que abre el navegador de carpetas nativo, empieza en la carpeta actual o en
  `<raiz>/mods/models`, y al confirmar reescanea esa carpeta y vuelve al visor; la
  eleccion se conserva durante la sesion (`g_models_dir`).
- `p6m_view.c` detecta las cabezas P6M por sus materiales (`cara`, `pelo`, `boca`,
  `ojos`, `eyeline`, `pestanas`, `head`, `hair`) o secciones `0x9000..0x900f`, que estan
  en el espacio de cara de PES (`x` adelante, `y` abajo, `z` lateral), y las pasa al
  espacio del visor con `(x,y,z) -> (-z,-y,-x)` (posiciones y normales). Verificado con
  `1044.p6m`: vista frontal, perfil y tres cuartos con ojos encima de boca; los cuerpos
  no se tocan.
