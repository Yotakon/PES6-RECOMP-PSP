# 59 — Herramientas de modelos P6M: análisis y propuesta (Etapa 1, 16/12/2026)

Documento de análisis previo a programar las herramientas de modelos 3D. Se describen solo
estructuras y piezas que existen en el repositorio; lo que no existe se marca como pendiente
de diseñar o medir antes de implementarlo.

## 1. Arquitectura actual del proyecto

- La app Android es una **NativeActivity** (`runtime/android/main.c`) sin UI Java: el menú propio
  (`runtime/common/launcher.c`) se dibuja en un búfer RGBA y se presenta con el overlay del
  backend (`pes6_vk_overlay_*` en Vulkan o GLES). Ya existen páginas, navegador de carpetas,
  botones, barra de progreso y carga de imágenes PNG (p. ej. `Datos > Conversión`).
- El juego recompilado se ejecuta en el host con `runtime/common/ge.c`, intérprete de listas de
  comandos GE y rasterizador software propio. Backends GPU: `ge_gl.c` (OpenGL ES 3) y `ge_vk.c`
  (Vulkan); ambos comparten estructuras de `ge.c`. En Android es siempre `ge_vk.c` Vulkan 1.1
  (`PES6_USE_VK`, sin backend GLES en la APK; `docs/43`); en escritorio se elige con
  `-DPES6_VULKAN=ON`.
- Las modificaciones al juego se hacen por hooks (`pes6_hooks.h`) y estado en `runtime/common`;
  no hay que tocar la recompilación estática (`build/gen`) para herramientas de modelos.
- Formato de asset nativo empaquetado: **P6PAK** (`runtime/common/p6pak.c|h`, `assets.c|h`,
  `p6mesh.c|h`, `tools/ps2/p6_import.py`, `docs/56`, `docs/57`, `docs/58`). El runtime Android
  escanea `<raiz>/assets/*.p6pak` al arrancar.

## 2. Motor gráfico y representación 3D real

- La estructura que consume el dibujo es `pes6_ge_mesh` (`runtime/common/ge.h`):
  - vértice = 8 floats `x,y,z,u,v,nx,ny,nz`;
  - índices `uint32_t` (3 por triángulo);
  - textura RGBA `px` (texels `0xAABBGGRR`), tamaño `tw,th`; color por vértice opcional `col`;
  - `scale` (0 = 1/32768 para unidades crudas del juego; 1 = espacio de mundo), `game_uv`;
  - `alpha`, `hair`, `morph` (15 gestos × `nv` × 3), `part[3]` (ojos/cuencas/boca);
  - skinning real: `wt` (8 bytes/vértice, 128 = 1), `batch` con hasta 8 huesos y matrices 4×3,
    `nbatch`, `uid` para reutilizar buffers fijos en GPU.
- `ge.c` dibuja con transformación CPU o GPU (shader Vulkan de vértices), iluminación por
  luces del GE, niebla, alpha test/blend, pruebas de profundidad, etc. No hay soporte de
  normal map, PBR, múltiples UV ni más de una textura por primitiva.
- Los modelos de estadio nativos se dibujan desde `p6mesh.c` con `pes6_ge_set_scene()` y la
  cámara del juego (`view * world`). Los cuerpos PS2 se dibujan con `ps2body.c` usando el rig
  vivo del juego y lotes de hasta 8 huesos. Caras, pelo y balones usan `mesh.c`/`faces.c`/
  `balls.c` con mallas sustitutas y la matriz del juego.

## 3. Formatos geométricos y de assets existentes

### 3.1 P6M1 + P6MF (mallas rígidas de mods)

- Archivo `.mesh` (`runtime/common/mesh.h|c`, `docs/49`):
  - Cabecera 16 B: `"P6M1"`, `u32 version=1`, `u32 nverts`, `u32 ntris`.
  - Vértice 32 B: `f32 x,y,z,u,v,nx,ny,nz`.
  - Triángulos 12 B: `u32 a,b,c`.
  - Sin pesos, sin huesos, sin materiales múltiples, sin textura embebida.
- La textura va aparte: `<nombre>.png` o `.pam` (`pes6_mesh_texture`), hasta 512 de lado en el
  camino de caras (`faces.c`), RGBA. En P6M1 de caras/pelo el espacio está en unidades int16
  (`/32768` en el GE), con eje Y hacia abajo y rostro entre y −1320 y +222 (según `docs/49`).
- **P6MF** (mismo nombre, extensión `.morf`, `load_morph` en `mesh.c`): cabecera `"P6MF"`,
  `u32 version=1`, `u32 nverts`, `u32 ngestos=15`; por gesto `u32 n` y `n` entradas
  `(u32 vértice, f32 dx,dy,dz)`; después opcionalmente `u32 n`, lista antigua y `"PART"` con
  tres `u32` (triángulos de ojos, cuencas y boca al final).
- Usado por caras/pelo (`pcface.c`, `tools/cara/fmdl_*.py`, `psp_a_2021.py`), balones
  (`pcball.c`, `ball3d.c`) y exportadores. `mesh.c` escanea `mods/faces`, `mods/hair` y
  `<version>/faces`; `map.txt` asigna ids.

### 3.2 P6M2 + P6TX dentro de P6PAK (assets nativos empaquetados)

- **P6PAK v1** (`p6pak.h`, `docs/56`): cabecera 16 B `"P6PK"` (magic LE `0x4B503650`),
  `version=1`, `n`, reservado; índice `n × 32 B`:
  `id, type, flags, offset, size, crc32, version, reserved`; datos alineados a 16 B; CRC32
  comprobado en lectura. Tipos enumerados: `TEX=1`, `MESH=2`, `ANIM=3`, `SKEL=4`, `CREST=5`.
  **Solo TEX y MESH tienen lector/escritor real hoy**; ANIM y SKEL son tipos reservados sin
  estructura definida ni código que los lea.
- **P6M2** (`p6pak.c`, `p6_import.py`, `docs/56`):
  - Cabecera 32 B: `"P6M2"`, `u32 version=1`, `u32 nverts`, `u32 ntris`, `u32 nsec`,
    `u32 flags`, `u32 nbones`, `u32 reservado`.
  - Vértice 48 B: `pos` 3×f32, `normal` 3×f32, `uv` 2×f32, `rgba` 4×u8, `joints` 4×u8,
    `weights` 4×u8, `pad` 4 B. En el importador actual `joints/weights` son 0 y `nbones=0`.
  - Índices: `ntris × 3 × u32`.
  - Secciones `nsec × 32 B`: `node, cat, tex_id, first_index, index_count, flags, src34, src40`.
  - `p6pak_mesh_check` valida firma, versión, tamaño e índices `< nverts`; no valida secciones,
    normales ni degenerados.
- **P6TX** (`p6pak.c`, `p6_import.py`): cabecera 32 B `"P6TX"`, `version=1`, `w`, `h`,
  `fmt (4|8)`, `flags`, `npal (16|256)`, reservado; paleta RGBA y píxeles indexados lineales.
  `p6pak_tex_check` valida cabecera/tamaño (hasta 1024×1024, fmt 4/8).
- Ids convencionales del importador de estadios: textura `(1<<24)|id_ps2`, malla
  `(2<<24)|(estadio<<8)|ranura` (ranura 8 principal, 0..7 público, 9..10 vallas).
- **Conclusión:** no existe un formato genérico llamado "P6M": existen **P6M1** (rígido) y
  **P6M2** (empaquetado con secciones). Cualquier herramienta debe leer/escribir estos dos
  formatos reales, no inventar un "P6M" ficticio.

### 3.3 Cuerpos PS2 en VIF y esqueleto del juego

- `runtime/common/vif.h|c` y `tools/ps2/pes6_models.py`, `pes6_ps2model.py` leen los bloques
  `03 00 FF FF` de cuerpos PS2: 19 matrices de tabla 1 (`0x80`), tabla 2 con locales y pares
  `(marco, padre)`, trozos con grupos VIF; por vértice posición/normal `int16`, UV `int16`
  (4096 = 1.0), hasta 4 pesos de 12 bits (suma 4095) y direcciones de matriz; índices u16 con
  bit ADC; `node_id` (`+0x34`) y categoría (`+0x43`).
- `runtime/common/ps2body.c` mapea las ranuras de tabla 1 (`0..18`) y tabla 2 (`19+j`, compuesta
  como `local_j × tabla1[padre_j]`), convierte a 8 pesos u8 /128 y agrupa triángulos en tramos
  de hasta 8 huesos para `pes6_ge_mesh`.
- La **animación** no es un asset independiente en el runtime: el juego anima el rig vivo
  (`RIG_STRUCT 0x089AFF10`, 19 matrices 4×4) y `ps2body.c` captura la pose tras cada
  `model_render`. No existe un formato P6AN de clips ni un lector de animaciones externas.
- Los cuerpos PSP / caras / botines usan datos propios de `0_text.afs`; el port ya tiene
  convertidores a P6M1 para caras/pelo/balones de PC.

### 3.4 PNG/texturas

- `runtime/common/png.c`: PNG 8 bits sin entrelazar, gris/RGB/paleta/RGBA; usado para caras,
  pelo, kits, balones y previsualizaciones. En P6M1 la textura es externa; en P6M2 es P6TX
  dentro del pack. El GE usa texels `0xAABBGGRR` y las mallas P6M1/P6M2 permiten UV fuera de
  0..1 con repetición (wrap) según textura.

## 4. Restricciones reales de compatibilidad con PES 6 Recomp

1. **Formato de destino**: para modelos rígidos el destino existente es P6M1 (+PNG/PAM, y
   P6MF solo caras) o P6M2+P6TX dentro de P6PAK (secciones/múltiples texturas, sin huesos hoy).
   No hay soporte de mallas externas arbitrarias anidadas como sustituto directo de un modelo
   original; hay que respetar ranuras/hooks y el formato que consume cada uno.
2. **Coordenadas y escala**: no son las de glTF/OBJ. Hay que usar perfiles explícitos por
   destino: P6M1 de cara usa Y hacia abajo y unidades int16 (`/32768` en GE, y −1320..222); los
   estadios P6M2 usan coordenadas del juego (Y negativa hacia arriba, suelo y=0) y las UV
   según `p6_import.py` (PS2 4096 = 1.0); los cuerpos usan `int16 /32768` y esqueleto propio.
   Toda conversión externa necesita transformación de axes/Y, escala, orientación de caras
   (winding/normales) y UV (V invertida según origen) documentada y comprobada contra modelos
   reales del juego.
3. **Materiales/texturas**: el GE no tiene PBR ni normal maps: textura base RGBA, alpha test/
   blend, color de vértice horneado opcional, una textura por draw. P6M1 soporta un atlas PNG;
   P6M2 usa P6TX indexado (4/8 bits, paleta ≤256) por sección. Multimaterial → atlas o secciones;
   metálico/rugosidad/emisión/normal maps se descartan con advertencia.
4. **Esqueletos**: el motor real usa 19 huesos en tabla 1 + huesos locales de tabla 2 y
   `pes6_ge_mesh` limita a 8 huesos por lote (pesos u8 /128). Un GLB con esqueleto arbitrario
   **no es compatible** sin mapear a ese rig; el visor puede mostrar el esqueleto fuente, pero
   el validador debe marcarlo como no compatible para el juego hasta que exista adaptación real.
5. **Animaciones**: no existe formato de clip en el motor/runtime; el juego usa sus animaciones
   sobre el rig vivo. El visor podrá reproducir animaciones del GLB/glTF fuente, pero el
   informe no debe declarar compatibilidad de animación con PES 6 mientras no se defina e
   implemente un formato real y su integración.
6. **Android ARM64-v8a**: los parsers y el visor deben ser C/C++ nativo, sin dependencias
   pesadas no portables; el visor debe integrarse con el overlay RGBA existente y respetar
   presupuesto de memoria (2 MB contiguos que necesita el juego). Conviene rasterizar la
   vista previa en CPU a resolución de interfaz (como `ball3d.c`) reutilizando el patrón de
   z-buffer/texturas, o en un backend aislado, sin tocar el hilo del GE del juego.

## 5. Propuesta de implementación

### Arquitectura común

- **Modelo canónico en memoria** (C11, `runtime/common/p6model.h|c` o módulo `p6tools/`):
  `p6doc` con mallas (vértices, normales, UV, color, índices), materiales/texturas RGBA,
  esqueleto (huesos, padre, matrices reposo), animaciones (clips/canales/keyframes), nodos y
  metadatos. Los parsers y el validador/conversor escriben/leen este `p6doc`; los loaders
  reales P6M1/P6M2/P6PAK/P6MF reutilizan las funciones existentes (`mesh.c`, `p6pak.c`,
  `assets.c`, `p6mesh.c`) en vez de duplicar definiciones.
- **Visor 3D integrado** (`p6view.c`): render software a búfer RGBA con z-buffer, cámara orbital
  (rotar, zoom, pan), vistas frontal/lateral/superior/posterior, modos sólido, wireframe,
  texturizado, normales, esqueleto, materiales y UV, y reproducción de animaciones fuente.
  Se presenta dentro de una página nueva del menú (`launcher.c`), reutilizando el overlay
  existente; no toca el hilo de dibujo del juego.
- **Importadores** (`p6import_gltf.c`, `p6import_obj.c`, `p6import_fbx.c` tras interfaz común):
  glTF 2.0/GLB y OBJ con parser C propio; FBX requiere evaluar/incorporar Assimp o una
  conversión previa documentada (no se afirmará soporte FBX hasta probarlo en ARM64).
- **Conversión a P6M real**: perfiles explícitos:
  - `P6M1 + PNG/PAM` (rígido, una textura; caras/pelo/balones/props según loader);
  - `P6M2 + P6TX` dentro de P6PAK (varias secciones/texturas, estático);
  - `P6MF` opcional para morphs de 15 gestos solo cuando el destino lo admita;
  - modelos con esqueleto/animación externos: el conversor los rechaza o los marca
    `FAIL/WARNING` de compatibilidad con PES 6 hasta implementar el rig real; no se inventa
    un formato P6M3/P6SK/P6AN ficticio.
- **Validador** (`p6validate.c`): capas geometría, materiales/texturas, esqueleto y animaciones,
  con perfiles por destino (P6M1 cara/pelo/balón, P6M2 estadio, rig PS2) y estados
  **PASS / WARNING / FAIL**. Incluye límites reales del runtime (índices válidos, NaN/inf,
  degenerados, normales, UV, paletas P6TX ≤256, texturas P6M1 ≤512 en caras, huesos≤8 por
  lote, IDs/ranuras existentes, etc.) y comprueba que el archivo abre con los lectores reales
  (`pes6_mesh_load`, `p6pak_mesh_check`, `p6mesh`), no solo que se pinte.
- **Comparador** (`p6compare.c`): carga dos `p6doc` y compara recuentos, cajas, escala,
  orientación, distancias/error de geometría tras alineación, materiales, texturas, esqueleto
  y animaciones; salida con diferencias y estados.
- **Informe** (`p6report.c`): texto/JSON/Markdown con todos los campos pedidos y exportación a
  carpeta elegida desde el navegador de carpetas existente.
- **CLI de desarrollo/pruebas** (`tools/p6model/`) para ejecutar las mismas funciones en host
  y en CI, además del uso integrado en Android.

### Etapas (cada una con compilación, pruebas, corrección y documentación)

1. **Etapa 1 (este documento)**: arquitectura y formatos reales analizados, sin cambios de
   código del juego. Criterio de salida: este informe revisado.
2. **Etapa 2 — importación y visor**: módulo `p6doc`, parser P6M1/P6M2 y glTF/GLB/OBJ;
   visor orbital en página `Datos > Modelos` con modos y vistas; pruebas con P6M1 reales
   (cara/balón), P6M2 de Nou Camp y fixtures GLB/glTF/OBJ; sin modificar el recompilado.
3. **Etapa 3 — conversión a P6M**: perfiles P6M1/P6M2/P6MF, atlas/UV/normales/escala,
   escritura con los formatos existentes y verificación con los lectores reales; pruebas de
   ida y vuelta y rechazo explícito de esqueletos/animaciones no adaptables.
4. **Etapa 4 — validador estructural**: todas las comprobaciones y estados PASS/WARNING/FAIL,
   CLI y botón en la app, informes exportables, casos corruptos y compatibilidad real con
   los límites del runtime.
5. **Etapa 5 — comparador**: original vs convertido con métricas y diferencias en la app/CLI.
6. **Etapa 6 — esqueleto y animaciones**: primero visor/validador de esqueletos y clips fuente;
   después, solo si se define un formato real y el mapeo al rig de PES 6, integración de
   animaciones en el juego y pruebas en emulador. Hasta entonces se informa como no compatible
   para PES 6.
7. **Etapa 7 — integración con PES 6 Recomp**: carga desde `mods/`/`assets/` según destino,
   hooks existentes o nuevos if validados, pruebas ARM64-v8a, compilación Android/CI y
   validación en emulador sin regresiones.

## 6. Criterios de honestidad de compatibilidad

- `PASS` de compatibilidad con PES 6 solo cuando el archivo usa un formato/estructura que el
  runtime real consume en ese destino y pasa sus validadores y una prueba de integración;
  que el visor pueda abrirlo no cuenta como compatibilidad de motor.
- Un GLB/glTF/OBJ/FBX con esqueleto/an que no se haya mapeado al rig del juego debe salir
  `WARNING`/`FAIL` en el apartado de compatibilidad con PES 6 aunque se vea en el visor.
- Cualquier limitación (texturas descartadas, huesos no mapeados, materiales PBR reducidos,
  formatos no soportados aún) debe quedar listada en el informe.

## 7. Decisión de diseño (16/12/2026): un único formato de modelo, P6M

Corrección a la propuesta inicial: **no habrá dos formatos de modelo**. El formato de destino de
las herramientas, del visor, del validador, del comparador y de la integración futura será un
único **P6M** versionado. Los morphs van dentro de ese mismo formato P6M, no en un archivo
aparte. P6M1/P6M2/P6MF son los formatos heredados del runtime actual y solo se mantendrán como
lectores de migración/importación mientras se sustituyen por P6M.

### P6M v1 (propuesta concreta, basada en las estructuras reales del motor)

- Contenedor little-endian con cabecera `"P6M "` (`u32 version=1`, flags, recuentos) e índice de
  bloques versionados con offset, tamaño y CRC32 (mismo patrón que P6PAK). Los bloques son
  opcionales según el modelo:
  - **GEOM**: una o más secciones/primitivas; cada una conserva los campos reales que usa el
    motor (`node`, `cat`, `material`, `flags`, `src34`, `src40`), lista de vértices con el layout
    canónico ya usado por P6M2 (`pos3 f32`, `normal3 f32`, `uv2 f32`, `rgba4 u8`,
    `joints4 u8`, `weights4 u8`) e índices u32. Permite modelos estáticos y multi-sección sin
    perder la información de ranura/categoría del estadio o del cuerpo.
  - **MATL**: materiales reducidos a lo que el GE real consume: textura (índice interno), función
    de textura, alpha test/blend, color de vértice, doble cara/cull, escala/offset UV; sin PBR.
  - **TEX**: texturas embebidas en el propio P6M (payload P6TX real: paleta RGBA + índices 4/8
    bits, o PNG si el perfil lo exige); el modelo resuelve sus texturas sin depender de un
    segundo formato de modelo. Los PNG/PAM externos de caras/balances podrán importarse a TEX
    embebido al migrar.
  - **MORPH**: morphs dentro de P6M; N canales, pesos/nombres y desplazamientos dispersos o
    densos por vértice. Compatible con los 15 gestos faciales que ya usa `P6MF`/`faces.c` y
    extensible a morph targets de glTF.
  - **SKEL** y **SKIN**: esqueleto (huesos con nombre, padre, matriz de reposo y, si aplica,
    correspondencia con tabla 1/tabla 2 del rig PES 6) y pesos/influencias por vértice (hasta
    4 en el dato; el adaptador los reparte en lotes de 8 huesos para `pes6_ge_mesh`, como
    `ps2body.c`). Si un modelo no trae esqueleto, estos bloques simplemente no existen.
  - **ANIM**: clips con duración, fps, nombres y canales por hueso (traslación/rotación/escala o
    matrices) clave-valor; el visor puede reproducirlos y el validador medirá huesos
    correspondidos, duración, keyframes y deformaciones. La integración en el juego solo se
    declarará compatible cuando exista el mapeo real al rig y la prueba en motor; hasta entonces
    el bloque ANIM se valida como herramienta/visor, no como compatibilidad PES 6.
- El adaptador runtime P6M → `pes6_ge_mesh` es directo: GEOM/MATL/TEX alimentan `v`, `idx`,
  `col`, `px/tw/th`, `scale`, `game_uv`, `alpha`; MORPH alimenta `morph`/`part`; SKEL/SKIN
  generan `wt` + `batch` de hasta 8 huesos; ANIM se aplica solo cuando se integre el rig real.
- **Perfiles de conversión**: el mismo P6M se escribe con un perfil de destino que fija
  unidades, ejes, orientación, límites de textura y ranura/hook (cara, pelo, balón, estadio,
  cuerpo). El validador decide PASS/WARNING/FAIL contra ese perfil; visualizar en el visor no
  equivale a compatibilidad con el juego.
- **Herramientas**: todas trabajan sobre `p6doc` y leen/escriben **solo P6M** como formato de
  modelo propio. La importación externa (GLB/glTF/OBJ/FBX) crea `p6doc` y la conversión escribe
  P6M; la exportación/visulización/validación/comparación consume P6M. Los lectores heredados
  P6M1/P6M2/P6MF se usan únicamente para migrar los assets actuales a P6M y para la etapa de
  compatibilidad mientras el runtime siga cargándolos.

### Ajuste de etapas con formato único P6M

- Etapa 2: `p6doc` + lector P6M (y migración de P6M1/P6M2/P6MF existentes) + visor 3D +
  importadores externos; el visor muestra P6M y, para previsualizar, convierte en memoria a
  `p6doc` sin crear un segundo formato de archivo.
- Etapa 3: conversión GLB/glTF/OBJ/FBX → **P6M** (único archivo, con texturas, materiales,
  morphs y, si procede, esqueleto/animación dentro del mismo P6M).
- Etapa 4: validador de P6M (geometría, materiales/TEX, morphs, esqueleto, skin, animaciones)
  con perfiles de destino y estados PASS/WARNING/FAIL.
- Etapa 5: comparador de dos P6M (original convertido a P6M/canonical vs P6M final).
- Etapa 6: pruebas de esqueleto y animaciones dentro de P6M; visor/validador primero, juego
  solo tras mapear el rig real.
- Etapa 7: integrar el lector P6M en el runtime Android y sustituir progresivamente los
  lectores heredados P6M1/P6M2/P6MF del juego; hasta entonces no se eliminan para no romper
  los assets ya integrados.
