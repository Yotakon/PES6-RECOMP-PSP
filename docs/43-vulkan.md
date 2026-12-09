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
