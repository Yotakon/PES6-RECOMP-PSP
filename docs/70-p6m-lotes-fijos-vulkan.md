# 70 — P6M: lotes por estado y buffers fijos en Vulkan (17/12/2026)

Optimización del runtime P6M de estadios (`p6mesh.c` + GE Vulkan) para entornos con muchas
secciones/trozos: menos trabajo de CPU por frame y una ruta fija preparada una sola vez.
Es activable y deja logs por partido para medir y detectar fallbacks.

## Cambios

- **`runtime/common/p6mesh.c`**
  - Agrupa secciones por **textura + estado de dibujo** (`tex` de P6M, `mat.blend`) en vez de
    solo por material: dos materiales que comparten textura caen en un lote y se dibujan con
    un solo `pes6_ge_mesh`/draw.
  - Decodifica y comparte la textura **una vez por archivo/índice `TEX`** entre todos los lotes
    que la usan; calcula su hash FNV una sola vez (`pes6_ge_mesh.tex_hash`).
  - Ordena los lotes por estado (`qsort`): opacas → mezcla → decales de suelo, y dentro de cada
    grupo por blend/ground/line/atest/bilinear/tamaño/textura para agrupar cambios de pipeline.
  - Cada lote recibe un `uid` único por carga (`1ull<<63 | secuencia`) para que los buffers fijos
    de Vulkan no colisionen al cambiar de estadio.
  - El log de carga conserva el formato `[p6mesh] estadio N: M mallas, S secciones usadas,
    T triangulos, X texturas`; `S` ya no cuenta las secciones omitidas (cielo/mascaras/flags).
- **`runtime/common/ge.c` (Vulkan)**
  - Los lotes estáticos P6M con `uid` entran por la ruta de **mallas fijas** (`gl_fixed_*`) en
    modo 1: vértices (modelo+UV+color) se copian una vez a `g_fix` (índices 16-bit en
    `g_fix_idx`); cada cuadro solo se sube la matriz de cámara en el bloque de transformación
    y se emite un `vkCmdDrawIndexed` por lote. No hay `gl_fixed_add` ni copia de vértices por
    frame.
  - El bloque `xf` se deduplica por `memcmp` (estado `vshared` inicializado a cero), así todos
    los lotes P6M del cuadro comparten el mismo bloque de cámara.
  - El atlas P6M usa `tex_hash` precalculado: `gl_texture` no rehace las 48 muestras de
    `tex_hash()` en cada lote/cuadro.
  - Si la ruta fija no aplica, cae al camino anterior (transformar en CPU y subir vértices en el
    buffer del cuadro) y lo cuenta como fallback.
- **`runtime/common/ge_vk.c`**
  - Etiqueta los comandos P6M (`gl_cmd.p6m`) y cuenta draws P6M, binds de pipeline, descriptor
    set, push constants, vertex buffer y viewport/scissor/blend constants.
- **`runtime/android/main.c`**
  - Cada ventana de log (~5 s, 300 frames) llama a `pes6_ge_p6m_report(stderr)`.

## Flags (A/B)

| Variable | Defecto | Efecto |
|---|---|---|
| `PES6_P6M_BATCH=0` | `1` | Desactiva la ruta optimizada y deja el camino anterior (transformación CPU + vértices por cuadro) para medir. |
| `PES6_P6M_FIXED=0` | = `BATCH` | Desactiva solo los buffers fijos GPU (mantiene el agrupado de `p6mesh`). |
| `PES6_GPU_XFORM=0` | `2` | Si se apaga la transformación en GPU, la ruta fija no aplica y se registra como fallback `xf`. |

Al primer lote P6M se registra una línea:
`[p6m] ruta GPU fija activa (PES6_P6M_BATCH=1, PES6_P6M_FIXED=1)`.

## Log de partido

Cada ~5 s en `pes6.log`:

```
[p6m] X.XX ms/cuadro CPU escena (N.N mallas, T tris); fijas GPU H reutilizadas, W nuevas;
fallback CPU: flag F, xf X, buffer B, otros O; VK: D.D draws P6M, ... binds pipeline, ... set,
... push, ... vbuf, ... vp/sc/bc
```

Lectura:
- **Ruta fija OK:** `fallback CPU: flag 0, xf 0, buffer 0, otros 0`, `fijas GPU` sube solo la
  primera vez (`nuevas` ~ número de lotes) y luego todo son `reutilizadas`; `draws P6M` ~ lotes.
- **Fallback flag:** `PES6_P6M_BATCH=0`/`PES6_P6M_FIXED=0` (cuenta 1 por lote y cuadro).
- **Fallback xf:** `PES6_GPU_XFORM=0` o backend sin push constants.
- **Fallback buffer:** lote > `MAX_VERTS` o buffers fijos llenos (`g_fix_resets` en la línea de
  memoria de `ge_vk`).
- Comparar `ms/cuadro CPU escena` con `PES6_P6M_BATCH=1` y `=0` en el mismo partido/estadio.

## Pruebas realizadas

- `cc -fsyntax-only` de `runtime/common/ge.c` con `PES6_HAVE_GL` + `PES6_USE_VK` + `__ANDROID__`
  y sin Vulkan/GL: sin errores (solo warnings preexistentes de inicializadores Vulkan).
- `cc -Wall -Wextra -c runtime/common/p6mesh.c`: sin warnings.
- Harness host con ASAN/UBSAN (`tmp/assets_real`, estadio PS2 2): 12 mallas indexadas, carga
  estadio 2 = **31 mallas, 200 secciones usadas (antes 348 contando omitidas), 4 960 triángulos,
  31 texturas**; todos los lotes con `uid` y `tex_hash` distintos de 0; sin errores de memoria.
- Harness sintético (`tmp/assets`, 1 tri): 1 malla, 1 textura, PASS.
- **Pendiente:** prueba real en emulador/teléfono con partido y comparación A/B de la línea
  `[p6m]` (`PES6_P6M_BATCH=1` vs `=0`); verificar visualmente qué el estadio se dibuja igual por
  la ruta fija (modo 1, cámara en el bloque) y que no entra en fallbacks no esperados.
