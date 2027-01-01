# 43 — Estudio: GE en Vulkan en lugar de OpenGL ES

> **Estado actual (31/12/2026):** es el backend **único de Android** (`PES6_USE_VK` se define siempre
> en `runtime/android/CMakeLists.txt`; no hay camino OpenGL en la APK). Requisitos de la app:
> Android 10 (API 29), ARM64 y Vulkan 1.1 hardware (`VK_KHR_swapchain`), declarado en
> `runtime/android/AndroidManifest.xml` (`android.hardware.vulkan.version = 0x401000`). El
> objetivo de rendimiento es Adreno 650 (Snapdragon 865/870); detalle de uso en `README.md` y
> `docs/14-android.md`. Las secciones de abajo son el estudio y el histórico de la migración.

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
| Compilar Android | `tools/android_build.sh [iso]` (Vulkan siempre activo; ya no hay variable `VULKAN`) |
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

Compilar en el propio teléfono (sin SDK ni NDK): `tools/android_build.sh` detecta Termux, usa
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

## Transformación de vértices en la GPU — retirada (11/12/2026)

Se implementaron dos etapas (matriz por dibujo y, después, huesos, luces y niebla en el shader) con
`PES6_GPU_XFORM`, validadas con el rasterizador de software (43,4 dB la escena del CI; idénticas con un
solo hueso). **Se han quitado**: en el partido a cámara abierta el hilo GE son ~15,7 ms y el reparto medido
con `PES6_GL_TIMING` es copia de vértices 3,5 ms, grabación y envío 4,8 ms por 5 100 comandos, espera a la
GPU 0 y ~7 ms de decodificar y preparar primitivas: lo que el transform quitaba (cuentas por vértice y
skinning, ~7,6 % del hilo según `docs/18`) no paga el vértice de 48 B ni el bloque por primitiva. El
vértice vuelve a 32 B y el shader solo mapea el viewport. **Se conserva** la memoria cacheada de los
búferes de host y el registro del tamaño del búfer de vértices.


### Optimización del transform: la luz y la niebla también pasan a la GPU (11/12/2026)

El transform por hardware apenas movía la aguja porque el **estadio** (geometría sin huesos, la mayoría de
los vértices) seguía pagando en la CPU lo más caro por vértice: `light_vertex` (un `sqrt` y hasta tres
luces) y el factor de niebla. Ahora, en cuanto la primitiva usa el transform (`g_xf_prim` 1 o 2), la CPU
solo deja la posición de modelo, el color, la normal (y los pesos si hay huesos) y el shader hace matriz,
luces y niebla. El bloque por dibujo lleva ya esas luces y el material en las dos etapas, y sigue
compartiéndose cuando la primitiva repite estado (misma matriz, mismo material), que es lo normal en el
estadio.

**Validación** (lavapipe, contra el rasterizador de software): la escena del CI (sin huesos, con luz y
niebla) da **99,0 dB con la imagen idéntica byte a byte** entre no-transform y transform, que es la prueba
fuerte de que la luz y la niebla del shader coinciden con las de la CPU; las escenas con huesos siguen en
39–42 dB (cuantización de los pesos) y la de un solo hueso en 99 dB.

### Qué crece en memoria (11/12/2026)

El backend lleva su cuenta (`ge_vk: memory: textures …, vertex buffers …, xf blocks …, pipeline cache …`,
cada 300 fotogramas) y en el partido daba **93 MB**: texturas 43, búferes de vértices 48, bloques 2 y la
caché de tuberías 0,06. Con el proceso en **1 GB de RSS**, lo que crece no son esos búferes. Para saber
quién es, cada 30 s se lee `/proc/self/smaps` y se agrupan los mapeos por nombre (`kgsl-3d0` es el driver
de la GPU, `[anon:libc_malloc]` nuestros mallocs, `[anon:dalvik…]` el runtime), con el tamaño de cada uno.

Con eso se decide el siguiente recorte: si manda `kgsl-3d0`, el gasto es del driver (menos imágenes de
swapchain, menos conjuntos de descriptores por textura, granulación de slabs más pequeña); si manda
`libc_malloc`, es de nuestras estructuras o del juego.

### Los tirones de ~1 s al entrar en cada escena: la caché de tuberías en frío (11/12/2026)

Los `[slow]` de 600–1030 ms de esos momentos eran **`waiting for the GE`**: el hilo del GE estaba
recompilando tuberías. La tabla tenía un tope de 256 y, al llenarse, **tiraba todas** y las volvía a
compilar sobre la marcha (cada una ~40 ms en el Adreno 650): al entrar en una escena nueva, 15–20 estados
nuevos eran 600–800 ms de parón.

Ahora la tabla **crece** (256 → 512 → … hasta 4096) en vez de vaciarse, y el índice hash acompaña
(`VK_PHASH 8192`). El registro de memoria dice también cuántas tuberías vivas hay (`pipelines N`).

**Medido después**: con la caché ya caliente el partido va a 59,7–59,9 fps con peor cuadro de 17–33 ms y
**solo 15 tuberías** vivas, así que los parones de 600–1030 ms eran la *compilación en frío* (la caché se
había reiniciado al cambiar el shader: nombre nuevo, fichero vacío) y no el tope de la tabla. La tabla que
crece se queda como red de seguridad.

## La fuga de memoria del backend (12/12/2026)

Medido con `PES6_MEM_MAP=1` y `PES6_VK_STATS=1`: en Vulkan el `scudo:primary` (memoria **host** del
proceso, incluida la que reserva el driver) crecía **~2,4 MB/s** hasta 1,4 GB en un partido; con **GL**
se quedaba plano (~155 MB de `rss`). La sonda dijo que texturas y descriptor sets iban a +0 durante el
partido pero se creaban **~120 `VkCommandBuffer` por segundo** (~2 por cuadro) desde el pool de cada
frame: el driver de Adreno guarda memoria host por cada uno y al no reutilizarlos no la devolvía.

Arreglo:
- cada frame slot preasigna **8 command buffers de dibujo y 1 de present** al iniciar y los **resetea y
  reutiliza** (`vkResetCommandBuffer`); si un cuadro gasta más de 8 cae al camino anterior (uno propio);
  el simulador de 8 se resetea por frame en `vk_frame_ready`;
- los **16 descriptor sets** de una textura se devuelven al pool en `vk_drop_tex_image` (antes se
  quedaban para siempre al evictar la textura de la caché).

Resultado medido en el Redmi (Adreno 650): `scudo:primary` **28 MB estable**, `rss` ~320 MB plano en el
partido, `[vkstats] cmd buffers +0`. La fuga ha desaparecido.

## El pool de descriptores se quedaba corto: texturas de otra imagen (13/12/2026)

Síntoma del usuario: en **Liga Master** —y sólo ahí— artefactos 2D, la textura del campo que desaparece,
texturas de otras imágenes en los nombres y errores 3D variados. El `pes6.log` lo decía:

```
ge_vk: vkAllocateDescriptorSets(G.dev, &ai, e->set) failed (-1000069000) at ge_vk.c:869
```

`-1000069000` es `VK_ERROR_OUT_OF_POOL_MEMORY`. El pool se creaba con `16 * (GL_TEX_CACHE + 2)` = 16 416
conjuntos, justo para las 1024 texturas de la caché **más dos**; pero además de las texturas piden sus 16
conjuntos **la imagen del cuadro volteado (`rtex`), la blanca de reserva (`dummy`) y la fuente de los
controles (`font`)**: 3 × 16 = 48. La cuenta real es 1024 × 16 + 48 = 16 432, así que a las últimas
texturas no les quedaba ninguno. Y no era un fallo limpio: `VKOK` registraba el error y seguía, con lo que
la textura quedaba con `set[0] = 0` y el dibujo **enlazaba el conjunto 0 del pool**, es decir, la imagen de
otra textura. La Liga Master es la que más texturas transmite (escudos, retratos y menús: 100–270 por
escena), así que es la que llegaba al límite; de ahí que sólo pasara ahí.

Arreglo:
- `VK_DS_PER_TEX` (16) y `VK_DS_TOTAL = 16 × (GL_TEX_CACHE + 8)`: 16 512 conjuntos, con sitio para las tres
  imágenes fijas y ocho texturas de holgura. Es un tope por construcción: la caché no puede pasar de 1024
  entradas y cada una devuelve sus conjuntos al salir (`vk_drop_tex_image`).
- Si aun así fallara la reserva, `vk_upload_mips` devuelve error: la textura no se usa y el dibujo cae en la
  blanca de reserva, en vez de enlazar un conjunto ajeno. Se avisa una sola vez por el log.

Con esto desaparecen los `vkAllocateDescriptorSets ... failed` y los artefactos de la Liga Master.

## El pool de descriptores se agotaba igualmente (16/12/2026)

Síntoma del usuario: al entrar y salir de varios modos (previa de balones, partido, menú
principal, Editar) el texto se volvía rectángulos negros y desaparecían fondos/menús. El
`pes6.log` lo delataba:

```
ge_vk: out of descriptor sets (16512), textures will be untextured
[vkstats] tex +12756/-12756 ...
[load] 3578 textures 1308 ms
```

**Causa:** `vk_drop_tex_image` llamaba a `vkFreeDescriptorSets`, pero `G.dpool` se creaba
**sin** `VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT`. Según Vulkan, sin ese flag
`vkFreeDescriptorSets` no devuelve los conjuntos al pool (el driver Adreno los ignoraba),
así que cada textura expulsada de la caché filtraba sus 16 conjuntos. Tras transmitir
~16 512 texturas (la previa de los 64 balones y el partido ya lo superan), toda textura
nueva fallaba y el GE dibujaba con la textura blanca de reserva: cada glifo salía como un
rectángulo negro y los fondos/menús se perdían. El aviso de Vulkan y los `tex +/-` enormes
se repiten desde ese momento.

**Arreglo:** `dpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT` al crear el
pool; ahora los 16 conjuntos vuelven de verdad al pool al liberar la textura.


## Vulkan sin ventana en escritorio (25/12/2026)

Para medir el render Vulkan en tiempo real en el Adreno 650 desde Termux, sin ventana ni APK, el host de
escritorio tiene el mismo camino headless que PES 2011:

- `runtime/desktop/CMakeLists.txt`: `-DPES6_VULKAN=ON` compila `ge_vk.c` con `PES6_HAVE_GL`,
  `PES6_USE_VK` y `PES6_VK_HEADLESS`, y genera `spv/ge_vk_spv.h` con `glslc` o `glslangValidator`
  (`tools/spv2c.py`). El host sin SDL2 usa los stubs de `window.h`.
- `ge_vk.c`: `PES6_VK_LIB=<ruta>` fuerza el cargador Vulkan (p. ej. `/system/lib64/libvulkan.so` en
  Termux para usar el de Android/Adreno); con `PES6_VK_HEADLESS`, `pes6_ge_gl_present` espera a la cola
  (`vkQueueWaitIdle`), avanza la ranura de cuadro (`G.fidx`) y devuelve 1 sin swapchain ni superficie.
- `ge.c`/`ge.h`: `pes6_ge_pump()` entrega en el hilo guest los callbacks que dejó el hilo GE.
- `psprecomp`: `psp_display_on_vblank` y `psp_display_on_flip` se llaman en el hilo del juego al
  esperar un vblanco y al cambiar el framebuffer mostrado (`sceDisplaySetFrameBuf`); el host headless
  los usa para drenar callbacks del GE, medir y presentar cada fotograma nuevo, como PES 2011.
- `runtime/desktop/main.c`: sin `--window`, `--gpu` o `PES6_GPU=1` enciende el rasterizador Vulkan
  headless. Variables: `PES6_GE_SCALE=N` (resolución interna, por defecto 1), `PES6_WIDE=<ancho/alto>`
  (pantalla ancha, como en la ventana), `PES6_GE_ASYNC=0` deja el GE en el hilo del juego (por defecto
  va en su hilo, como en Android), `PES6_REALTIME=1` sigue el reloj del host (sin él, reloj virtual
  determinista), `PES6_BENCH_VBLANK=V` y `PES6_BENCH_SPLIT=S` imprimen `[split]`/`[bench]` con
  `vblanks`, `flips`, tiempos, CPU del proceso/GE y el informe del GE, y terminan. Siguen valiendo
  `PES6_INPUT`, `PES6_CAPTURE_AT`, `PES6_CAPTURE`, `PES6_STOP_AT`, `PES6_GPU_FINISH`, `PES6_GL_TIMING`
  y `PES6_SLOW_LOG`.

Compilación y prueba (Termux, 4 núcleos pequeños, `-j2`):

```bash
cmake -S runtime/desktop -B runtime/desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPES6_VULKAN=ON
nice -n 19 taskset -c 0-3 cmake --build runtime/desktop/build -j2 --target pes6

# Adreno 650 real desde Termux: cargador de Vulkan de Android y tiempo real
PES6_VK_LIB=/system/lib64/libvulkan.so PES6_GPU=1 PES6_REALTIME=1 \
PES6_IO_ROOT=/storage/emulated/0/PES6Recomp PES6_MODS=/storage/emulated/0/PES6Recomp/mods \
  nice -n 19 taskset -c 0-3 runtime/desktop/build/pes6 build/EBOOT.elf --seconds 20
```

El log debe mostrar `ge_vk: Adreno (TM) 650, Vulkan 1.1` y `ge: on its own thread`. Sin
`PES6_VK_LIB`, el cargador de Termux (`libvulkan.so` de Mesa/lavapipe) sirve para validar en escritorio.
En la plataforma ARM64, `PES6_VK_HEADLESS` también se comprueba con `-fsyntax-only` en
`.github/workflows/vulkan-check.yml`. El workflow `.github/workflows/desktop-vulkan.yml` emite el C,
genera los overlays y compila el host completo con `-DPES6_VULKAN=ON` en CI (el binario queda como
artefacto `pes6-desktop-vulkan`).

## Recorte del plano cercano sin gl_ClipDistance (31/12/2026)

`ge.vert` usaba `gl_ClipDistance[0] = p.z + p.w` para el recorte del plano cercano con `depthClamp`
activado. En el driver Vulkan de Mali (`libGLES_mali.so`, `cmpbe_v2_compile_multiple_shaders`) compilar
un shader que escribe `gl_ClipDistance` cae con SIGSEGV (direccion 0x70) dentro de
`vkCreateGraphicsPipelines`, llamado desde `pes6_ge_gl_present`; se vio en `pes6.log` tras la
1.1.105-beta. Es el mismo patron documentado en Pixel 6/7 y en PanVK: Mali no tiene hardware de clip
distance y el driver la emula en el shader.

Arreglo: `ge.vert` ya no declara `gl_ClipDistance` y pasa `p.z + p.w` como varying `v_clip`
(`location=4`). `ge.frag` tiene la constante de especializacion `CLIP_NEAR` (`constant_id=2`) y hace
`discard` si `v_clip < 0`. La variante `PROG_CLIP` solo se crea para los dibujos que cruzan el plano
cercano, detectados en CPU al encolar (`gl_state.near_clip`): exacto en modo 0 (clip space) y en modo 1
(matriz `pvw`); en los modos 2/3 (huesos/gestos) se activa siempre; en mallas fijas del modo 1 se usa
la caja envolvente del modelo. El resto conserva la variante sin `discard` (early-Z). Se quita
`shaderClipDistance` de las caracteristicas pedidas al dispositivo. Validado con `glslangValidator`;
pendiente probar la APK en Mali y Adreno.
