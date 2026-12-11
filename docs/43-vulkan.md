# 43 — Estudio: GE en Vulkan en lugar de OpenGL ES

Base: `runtime/common/ge_gl.c` (865 líneas) más `ge.c`. Referencia propia ya probada en móvil: `src/ge/ge_gpu_vk.cpp` de PES6-Recomp (backend Vulkan sobre triángulos 2D).

## Cómo está hecho hoy (OpenGL ES 3)
- `ge.c` interpreta las listas, decodifica y transforma vértices y resuelve el estado. Solo la **última etapa** va a GPU.
- Cada primitiva produce un `gl_cmd` (estado `gl_state` + rango de vértices). `gl_flush()` sube todos los vértices de golpe (`glBufferData`) y `gl_run()` ejecuta cada comando en orden.
- Solo ~50 llamadas GL distintas; el resto del renderer no depende de GL. Eso hace viable el cambio: se sustituyen `gl_run`, `gl_flush`, destinos, texturas y presentación.
- Vértice: 28 bytes (`x y z w u v col`). Vértices 3D en clip space, through-mode y sprites en pantalla. El viewport del GE se aplica en el vertex shader (uniformes).
- Destinos: un FBO (color + depth) por dirección de framebuffer del guest, a `escala x 480x272`, hasta 8. La VRAM del guest no se actualiza.
- Texturas: RGBA decodificadas en CPU, caché de 1024 por dirección, parámetros, hash de CLUT y muestras del contenido.
- Estado por comando: programa (variantes ATEST / FAST_MOD), viewport, scissor, test de profundidad, blending, máscara de color, textura y sampler (4 combinaciones de clamp).

## Equivalencias GL → Vulkan
| GL | Vulkan |
|---|---|
| FBO color + depth | `VkImage` color + depth por destino, un render pass (LOAD/STORE) |
| `glUseProgram` + variantes | 3 pipelines base x estado de mezcla/profundidad/máscara: clave -> `VkPipeline` en caché + `VkPipelineCache` en disco |
| uniforms (`u_xf`, `u_zf`, `u_wide`, `u_tex_mode`, `u_atest`, `u_env`) | push constants (caben en 128 bytes) |
| viewport, scissor, blend color | estado dinámico |
| blend func/eq, depth func, color mask | parte de la clave del pipeline (o `VK_EXT_extended_dynamic_state3` si el driver lo da) |
| `glBufferData` por frame | un buffer persistente mapeado (anillo por frame en vuelo) |
| samplers (clamp u/v) | 4 `VkSampler` + descriptor set por textura (caché) |
| `glClear` de pantalla completa | `loadOp = CLEAR` si abre pasada, o `vkCmdClearAttachments` |
| `glBlitFramebuffer` a la ventana | `vkCmdBlitImage` al swapchain (o draw con sampler si hace falta ensanchar) |
| `glReadPixels` (capturas, debug) | copia a buffer host + fence |
| EGL | swapchain sobre `ANativeWindow` (`runtime/android/main.c` hoy crea el contexto EGL) |

## Diferencias que hay que tratar con cuidado
1. **Profundidad:** GL usa NDC z en [-1,1]; Vulkan [0,1]. El shader hace `z/32767.5 - w`; pasa a `z/65535`. Hay que revisar los tests EQUAL (hoy con 24 bits frente a 16 del GE).
2. **Eje Y:** el shader hace `w - sy/136`; en Vulkan el NDC es descendente, se quita la inversión (o viewport con altura negativa).
3. **Dibujos sin buffer de índices:** igual que hoy (`glDrawArrays` -> `vkCmdDraw`).
4. **Capas de render:** cambiar de destino cierra y abre un render pass. Hoy hay `target_switches` medidos en `PES6_GL_TIMING`; agrupar comandos por destino cuando el orden lo permita.
5. **Pendientes que ya tiene GL** (no se resuelven solos): leer un framebuffer GPU como textura, factores de blend "x2", alfa de destino como stencil.
6. **Shaders:** GLSL ES -> SPIR-V con `glslc` (viene en el NDK, `shader-tools`). Se embeben como arrays en C.

## Qué se aprovecha del backend Vulkan de PES6-Recomp
Cargador/instancia/swapchain en Android, subida de texturas con staging y fence, caché de descriptores, caché de pipelines por clave de blend, presentación con blit y el flujo de pruebas en CI con SwiftShader (workflow `emulador.yml`). Le falta lo que este renderer sí tiene: profundidad, vértices en clip space (3D), máscaras de color y scissor ancho.

## Por qué merece la pena
El cuello de botella medido (docs/32) es CPU por llamada de dibujo y estado (~2600 por frame de partido) y el driver Adreno que envía toda su cola ante ciertos cambios de estado. Vulkan permite: estado precompilado en pipelines, un solo buffer de vértices sin subidas repetidas, command buffers grabados fuera del hilo del juego, y sin validación de driver por llamada.

## Plan por fases
1. Capa `ge_vk.c` con la misma interfaz que `ge_gl.c` (`enable`, `configure`, `present`, `present_pixels`, capturas) elegida por `PES6_VULKAN`.
2. Destinos + render pass + pipeline único (modulate, sin depth) y presentación; verificar logos y menú contra OpenGL.
3. Texturas y samplers; clear.
4. Profundidad, blending, máscara, variantes ATEST/FAST_MOD; verificar partido.
5. Medir contra GL (`PES6_GL_TIMING`) y optimizar (agrupar por destino, pipeline cache en disco).
6. Si supera a GL en el móvil, hacerlo el predeterminado y dejar GL de respaldo.

## Estado (9/12/2026)
Las fases 1–4 están **escritas**; la 5 y la 6 necesitan un teléfono con el juego, que esta sesión no tiene.

| Pieza | Dónde |
|---|---|
| Capa GPU con la interfaz `pes6_ge_gl_*` | `runtime/common/ge_vk.c` (ge.c la incluye con `PES6_USE_VK`, en lugar de `ge_gl.c`) |
| Shaders del GE (ATEST y FAST_MOD como constantes de especialización) | `runtime/common/shaders/ge.vert`, `ge.frag` |
| Controles táctiles sobre la imagen | `shaders/ov.vert`, `ov.frag` (el mismo SDF que `OV_FS` de `main.c`); `pes6_vk_overlay`, `pes6_vk_overlay_font`, `pes6_vk_swap` |
| Android sin EGL | `runtime/android/main.c`: con `PES6_USE_VK` los nombres `EGL*` pasan a ser inertes y `eglSwapBuffers` es `pes6_vk_swap` |
| SPIR-V | `glslc` del NDK en CMake (`-DPES6_VULKAN=ON`), `tools/spv2c.py` lo vuelca a `ge_vk_spv.h` |
| Compilar con Vulkan | `VULKAN=1 tools/android_build.sh iso` |
| Comprobación en CI | `.github/workflows/vulkan-check.yml`: shaders con glslang + `spirv-val`, `ge.c` y `main.c` con el compilador del NDK, con y sin Vulkan |

Cómo funciona (resumen): `gl_draw` (vértices, estado, fusión de comandos, pantalla ancha) es el de OpenGL sin cambios; `gl_flush` copia los vértices al buffer del cuadro (2 cuadros en vuelo, un `VkFence` cada uno), graba un command buffer con un render pass por tramo de comandos sobre el mismo destino y lo envía; los pipelines se crean al vuelo por (blend, profundidad, máscara, variante). La presentación blitea el destino al swapchain y deja el cuadro abierto hasta `pes6_vk_swap`, donde se dibujan los controles y se presenta.

Lo que **no** está comprobado: nada de esto se ha ejecutado todavía (solo compila y los shaders validan). Al primer arranque en un teléfono, mirar en `pes6.log` las líneas `ge_vk:` (GPU, swapchain, errores `VkResult`) y comparar capturas con OpenGL (`PES6_CAPTURE_FULL`). Conocido y a propósito: subir una textura, crear un destino o leer píxeles esperan a la cola (`vkQueueWaitIdle`); es lo primero a quitar si el perfil lo pide. Sin hacer: leer un framebuffer GPU como textura, factores de blend x2, alfa de destino como stencil (igual que en GL).

## Presentación sin espera al vsync (10/12/2026, prueba de calor)

OpenGL presenta con `eglSwapInterval(0)`: no espera al display, el ritmo lo pone el vblank emulado del
planificador. Vulkan, en cambio, usaba **FIFO** por defecto, así que el *present* se quedaba dentro del
driver esperando al vsync. En un Adreno 650 a 1920x1088 (x3) eso coincidía con 47 °C y ~30 % de uso, y con
un `PES6_SPIN` (busy-wait del planificador) que arrancaba al primer cuadro a 56,8 fps y no paraba en todo el
partido.

**10/12/2026, noche (PPSSPP):** los pipelines se compilan en un **hilo aparte** (`vk_pipe_worker`), como
el "ShaderCompile" de PPSSPP: el hilo GE pide el estado y espera solo el suyo, mientras el worker
despacha los que estén en cola (un estado nuevo trae varios). Con la caché de disco caliente es el caso
raro (un partido compiló 0). El arranque registra si el driver expone `VK_KHR_push_descriptor` y
`VK_EXT_pipeline_creation_cache_control`, que es lo que PPSSPP usa para no ligar descriptor sets.

**10/12/2026, tarde:** los recortes de RAM (2 frames en vuelo, 8 MB de staging, sin imagen extra)
traían esperas del hilo GE en las jugadas con más descargas; el usuario prefiere suavidad y temperatura
a memoria. Vuelven 3 frames en vuelo, 24 MB de staging y la imagen extra del swapchain. El buffer de
vértices ya no es fijo: crece cuando un cuadro lo desborda (`[vb]` cuenta wraps y crecimientos).

Cambio: el modo por defecto pasa a **MAILBOX** (o IMMEDIATE si no está), la misma lógica que OpenGL;
`PES6_VK_PRESENT=fifo` vuelve al comportamiento anterior y el log anota `ge_vk: present mode …`.
Lo que hay que mirar en la prueba: temperatura con el mismo partido, `[fps]` (sigue 59,x) y, con
`PES6_GL_TIMING=1`, la línea `[vk] per frame: … copy / record+submit / GPU wait`, que separa nuestro
trabajo de CPU de la espera al driver.

Compilar en el propio teléfono (sin SDK ni NDK): `VULKAN=1 tools/android_build.sh` detecta Termux, usa
`tools/android-termux.cmake` + `tools/apk_add.py` (no hay `zip`) y firma con `build/keystore/pes6recomp.jks`.

## Fidelidad frente a PPSSPP (rama `vulkan-fidelidad`)

- Se reproduce el mismo fotograma: volcado GE de PPSSPPHeadless (`--record-dump-at`), `tools/ge_dump/ppdmp2bin.py`
  y `tools/ge_dump/ge_replay.c`. Los volcados llevan datos del juego: no se versionan.
- Dos fotogramas de partido, software frente a PPSSPP: 25 dB antes; 34,8 y 35,2 dB con niebla, bilineal,
  luces por vértice y dithering.
- `.github/workflows/vulkan-replay.yml` ejecuta Vulkan sin ventana (`PES6_VK_HEADLESS`) en lavapipe. Con la
  escena de `synth.py`: 40,8 dB frente al software y 0 errores de validación. Los fotogramas de partido
  salen de la release `ge-dumps` de Yotakon/PES-PSP (`m140.bin`, `m160.bin`, `pp140.png`, `pp160.png`), si existe.
- Con mipmaps: 37,6 y 37,4 dB (software frente a PPSSPP).
- En Vulkan el dithering se aplica a los píxeles opacos (sin mezcla, o con alfa 1 en la mezcla normal);
  los translúcidos van sin él. Sin luces especulares ni de foco: el partido no las usa.
- GL ES lleva lo mismo (niebla, filtro por dibujo, mipmaps, dithering); la misma prueba lo ejecuta sin ventana (EGL surfaceless).

## Transformación de vértices en la GPU — etapa 1 (rama `gpu-transform`)

**Qué.** El GE llevaba los vértices de la CPU en *clip space* y el shader solo mapeaba el viewport. Con
`PES6_GPU_XFORM=1` (por defecto **0**, comportamiento actual intacto) el vértice sale de `ge.c` en
**espacio de modelo** (`w = 1`) y el *vertex shader* hace la matriz y el recorte.

- `ge.c` (`draw_prim`): por primitiva, y **solo para geometría no skinned** (`!f.wt`), no *through* y que no
  sea sprite, se guarda la matriz **P·V·W** en column-major. Con el camino plegado (`!sh->screen`) es la que
  ya calculaba `vshared_matrix`; con la cadena (`PES6_GE_FOLD=0`) se pliega en `pvw_matrix()` una vez por
  primitiva, nunca por vértice.
- `vertex_transform`: en ese caso escribe `cx,cy,cz = x,y,z` y `cw = 1` y **no** calcula `cx..cw` ni marca el
  recorte near de CPU (lo hace el pipeline). El color, la niebla y las coordenadas de textura siguen en la CPU.
- `gl_state` (las dos copias, `ge_gl.c` y `ge_vk.c`) gana `float mx[16]` y `int gx`; el comando los lleva.
- `ge_vk.c`: `vk_pc` gana `mat4 xm` + `ivec4 gx` (192 bytes de push constants). Si el dispositivo no da para
  tanto (`maxPushConstantsSize < 192`; el mínimo de Vulkan es 128) se queda con los 128 de antes y la
  transformación sigue en la CPU: el backend no se rompe.
- `shaders/ge.vert`: `vec4 p = (pc.gx.x != 0) ? pc.xm * vec4(a_pos.xyz, 1.0) : a_pos;` y de ahí el mismo
  mapeo de viewport de siempre (`pc.xf`, `pc.zw`).
- **GL ignora el flag** (no se implementó ahí): `g_xf_backend` solo lo pone el backend Vulkan.

Fuera de esta etapa, a propósito: skinning (`S.bone`), luces y niebla en la CPU, sprites (`type == 6`) y
*through* siguen exactamente como estaban. Tampoco se tocan cámara (focal 0,707), High LOD ni el present
mailbox.

**Validación (`tools/ge_dump/ge_replay.c` con lavapipe en local, y el CI).**

| Fotograma | vulkan flag 0 | vulkan flag 1 |
|---|---|---|
| `synth.py` (escena del CI) frente al software | 43,4 dB | 43,4 dB |
| escena con matrices reales (giro 25°, vista +z, proyección con `w = z + 1`) frente al software | 43,0 dB | 43,0 dB |

Flag 1 frente a flag 0: **99,0 dB** en las dos (la misma imagen). **0 errores de validación**. El log dice
`ge_vk: hardware vertex transform on (push constants 192)`. No está probado en un teléfono: falta ver el
partido y medir CPU con el flag encendido.

En el CI (`.github/workflows/vulkan-replay.yml`, corridas 48725339944 con el flag apagado y 48726167171 con
`PES6_GPU_XFORM=1` en el paso Comparar): **43,4 dB y 0 errores de validación en las dos**, con
`ge_vk: hardware vertex transform on (push constants 192)` en la segunda. `Test APK` (48727709242, Vulkan)
compila la APK con el shader nuevo (`libpes6_vk.so`).

Nota para el futuro: el vector de prueba del CI lleva matrices identidad, así que comprueba el cableado
(matriz, push constants, shader) pero no un caso raro de proyección; por eso se probó además en local con
una escena girada. Si algún día vuelve la release `ge-dumps`, los fotogramas de partido son la prueba que
falta.



## Transformación de vértices en la GPU — etapa 2: huesos, luces y niebla

**Qué.** Con `PES6_GPU_XFORM=2` (por defecto **0**, y 1 = solo la etapa 1) también los modelos con huesos
hacen todo el recorrido en el shader: el shader mezcla las ocho matrices de hueso con los pesos del vértice,
ilumina el vértice igual que `light_vertex` y calcula su factor de niebla. La CPU solo **desempaqueta** la
posición de modelo, los pesos y la normal, y no aplica ninguna matriz ni el recorte.

- **Vértice** (`gl_vert`, 48 B): `x,y,z,w` siguen siendo *clip space* o, con el flag, la posición de modelo
  (`w = 1`); se añaden `wt[8]` (pesos 0..255) y `nrm[4]` (la normal de modelo, 16 bits con signo). Son tres
  atributos nuevos: `R8G8B8A8_UNORM` ×2 y `R16G16B16A16_SNORM`.
- **Bloque por dibujo** (`xf_block_new` en `ge.c`, 944 B de los 1 KB que ocupa): las ocho matrices de hueso
  (4 columnas cada una, la última la traslación), la matriz de mundo, las cuatro luces (dirección/posición,
  atenuación, ambiente y difusa), el material (emisivo, ambiente global, ambiente y difusa del material,
  `MATUPDATE`, signo de la normal, alfa), la fila de niebla de `view × world` y su fin/escala.
- **Búfer**: uno solo, visible desde la CPU, con una región fija por fotograma (1 MB = 1024 bloques de 1 KB).
  El *descriptor* de la textura (binding 1) es un `UNIFORM_BUFFER_DYNAMIC` y cada dibujo lo ata con su
  **dynamic offset**; no se reescribe ningún descriptor por dibujo. Si un fotograma necesita más bloque que
  su región se espera a la cola y se envuelve (contado).
- **Shader** (`ge.vert`): con `pc.gx.x == 2` calcula `sp` y `sn` con los ocho pesos, `p = pc.xm * vec4(sp,1)`,
  la luz en espacio de mundo (normal normalizada, ambiente + difusa por luz, atenuación de las de punto) y la
  niebla con la fila de `view × world`. Redondea a 8 bits por canal como la CPU, para que el color salga igual.
- **GL** sigue ignorando el flag y el camino con el flag apagado es el de siempre, byte a byte.
- **Sprites** (`type == 6`), *through* y morphing quedan como estaban; el skinning solo se mueve al shader
  cuando el formato de vértice trae huesos (`f.wt`).

**Validación** (`tools/ge_dump/synth_skin.py`, escena nueva con huesos, luces y niebla, con lavapipe y
comparada contra el rasterizador de software del propio proyecto, que hace el skinning en la CPU):

| Escena | peso float (×4 huesos) | peso u8 (×4) | peso u16 (×4) | 3 primitivas |
|---|---|---|---|---|
| flag 0 / 1 (CPU) | 55,8 dB | 52,8 dB | 55,8 dB | 99,0 dB |
| flag 2 (GPU) | 41,9 dB | 41,8 dB | 39,6 dB | 37,2 dB |

La diferencia entre 41 y 55 dB son **23 píxeles del borde** (los que cambian de lado con 1e-7 de diferencia
en la posición por el orden de las sumas y por cuantizar los pesos a 8 bits); con **un solo hueso y pesos
1/0 la imagen es idéntica: 99,0 dB**, que es lo que valida la luz, la niebla, la matriz y el cableado.
Los tres formatos de peso del GE (u8, u16 y float) dan lo mismo. En el CI, `.github/workflows/vulkan-replay.yml`
genera `mskin.bin` con `synth_skin.py`, lo dibuja con `PES6_GPU_XFORM=2` y **falla si el PSNR baja de 38 dB**.

### Push constants: 112 bytes, no más (Adreno 650 da 128)

El Adreno 650 de prueba declara `maxPushConstantsSize = 128`, así que la matriz y el modo **no** pueden ir
en los push constants (la versión de la etapa 2 usaba 192 y **fallaba al crear la tubería**: la app no
dibujaba nada, `ge_vk: pipeline creation failed`). Ahora viajan en el **bloque por dibujo** (`dd.xm[4]` y
`dd.mode`), que ya se ata con dynamic offset; los push constants se quedan en los 112 bytes del estado
(`xf`, `zw`, `ts`, `tm`, `at`, `env2`, `dither`) y un `_Static_assert` impide volver a pasarse. El primer
bloque de la región de cada fotograma se deja a cero: un dibujo sin transformación lee `mode = 0`.

### El anillo del transform (12 MB) y el tope por fotograma

La primera versión daba **1024 bloques por fotograma** (1 MB); un partido manda miles de primitivas por
fotograma, así que el `memcpy` del bloque salía de la región y, en el tercer fotograma, del búfer mapeado:
la app se cerraba al cargar el partido. Ahora hay **un solo anillo** de `XF_MAX_BLOCKS + 1` bloques
(12 MB), compartido por todos los fotogramas:

- el bloque 0 se queda **a cero** y es el que leen los dibujos sin transformación (modo 0);
- cada `gl_flush` toma los bloques siguientes; si no caben, espera a la cola y vuelve a empezar;
- `xf_block_new` **no da más de `XF_MAX_BLOCKS` por flush**: la primitiva que no cabe vuelve al camino de
  CPU (se cuenta y se avisa una vez en el log). Así el `memcpy` nunca puede salirse del búfer.

También se corregía un fallo de estado: `st.bone` arrancaba en 0 y un dibujo sin bloque ataba el **primer
bloque del flush** (modo 1/2 con las matrices de otro dibujo) en vez del bloque cero. El CI prueba el tope a
propósito (`-DXF_MAX_BLOCKS=2`) y exige que la imagen siga cuadrando.

### Coste por primitiva: bloques ligeros y memoria cacheada (11/12/2026)

Medido con `PES6_GL_TIMING=1` en el partido a cámara abierta (Adreno 650, 1440x816): **~5 100 comandos y
~40 000 triángulos por fotograma**, y el hilo del GE en ~8 ms dentro de `gl_flush` (copia de vértices 3,5 ms,
grabación y envío 4,8 ms, espera a la GPU 0) más ~7 ms de decodificación de vértices y preparación por
primitiva. `GPU wait` es 0: la GPU no es el muro.

- Los bloques ya **no hacen `memset` de 1 KB**: se escriben solo los campos que el shader lee, y un dibujo
  sin huesos cuya matriz coincide con la del anterior **comparte su bloque** (el estadio manda miles de
  primitivas con la misma matriz). Antes eran 1 KB de cero + escritura por primitiva.
- Los búferes de vértices y de bloques piden **memoria cacheada** de host (`HOST_CACHED`) si el
  dispositivo la tiene: escribir en memoria *write-combined* daba ~1,6 GB/s (5,8 MB por fotograma = 3,5 ms).
