# 44 — Drivers Turnip (Vulkan) y pantalla de configuración inicial

Estado: **implementado** (9/12/2026, endurecido 10/12/2026). Falta la prueba en un Adreno
real y la descarga de drivers desde Internet (hoy se importa un ZIP). Depende de
`docs/43-vulkan.md` (backend `ge_vk.c`).

## 1. Qué es y qué no es
- Turnip = driver Vulkan de código abierto (Mesa) para GPU **Qualcomm Adreno** (A6xx/A7xx).
  Solo sirve en Adreno; en Mali/PowerVR/Xclipse no hay nada que cargar.
- Sin root: la biblioteca **libadrenotools** (bylaws, BSD-2) deja que *la propia app* cargue
  un driver Vulkan alternativo desde su almacenamiento. El driver de fábrica sigue instalado;
  solo esta app usa el otro. Lo usan Yuzu/Skyline, PPSSPP, AetherSX2/NetherSX2, Winlator.
- Solo afecta al camino **Vulkan**: con OpenGL ES el driver sigue siendo el del sistema.
- Los drivers se distribuyen como ZIP (`meta.json` + `libvulkan_freedreno.so` o similar);
  PPSSPP y Winlator usan el mismo formato, así que el usuario puede reutilizarlos.

## 2. Cómo se carga (libadrenotools)
Llamada (como en Yuzu/Citra-Android) antes de crear la `VkInstance`:

    void *h = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM,
                 tmp_lib_dir, hook_lib_dir, custom_driver_dir, custom_driver_name,
                 file_redirect_dir, &user_mapping_handle);

- `tmp_lib_dir`: carpeta de la app donde la lib copia temporalmente el `libvulkan` parcheado
  en Android 9; en API 29+ usa `memfd_create` y la ignora.
- `hook_lib_dir`: `nativeLibraryDir` de la app; contiene `libhook_impl.so`,
  `libmain_hook.so`, `libgsl_alloc_hook.so`, `libfile_redirect_hook.so` (los construye la
  propia libadrenotools con CMake/NDK y deben ir en el APK como `lib/<abi>/`).
- `custom_driver_dir`/`name`: dónde se descomprimió el ZIP y el nombre del `.so`.
- Devuelve un handle `dlopen` de un `libvulkan` que usa el driver elegido; si es NULL se cae
  a `dlopen("libvulkan.so")` (driver del sistema). Requiere Android ≥ 9 aprox.; los
  drivers actuales piden Android 12-14.

## 3. Implementación en este fork (hecho)

| Pieza | Dónde |
|---|---|
| Carga dinámica de Vulkan (`vkGetInstanceProcAddr` + tabla `PFN_*`, sin `-lvulkan`) | `runtime/common/ge_vk.c` |
| `pes6_vk_set_driver(dir, name, tmp, hook, guard)` y `pes6_vk_set_cache` | `ge_vk.c`; los llama `vk_driver_setup` en `runtime/android/main.c` |
| libadrenotools + linkernsbypass (BSD-2), solo arm64-v8a | `third_party/libadrenotools/`; `PES6_ADRENOTOOLS` en `runtime/android/CMakeLists.txt` |
| Hooks `libhook_impl.so`, `libmain_hook.so`, `libfile_redirect_hook.so`, `libgsl_alloc_hook.so` en el APK | `tools/android_build.sh` los copia a `lib/arm64-v8a/`; `extractNativeLibs="true"` |
| Importar un ZIP (`meta.json` + `.so`) | `pes6_driver_import` en `runtime/common/patch.c` |
| Menú **Drivers y Renderizado** | `runtime/common/launcher.c` (`ROW_DRIVER`, `ROW_DRVADD`, `ROW_TUUBWC`, `ROW_TUS8`) |
| Ajustes | `vk_driver`, `tu_ubwc`, `tu_s8` en `runtime/common/settings.[ch]` |

- **Compilar:** `VULKAN=1 tools/android_build.sh …` (CMake `-DPES6_VULKAN=ON`). En x86_64 no
  se compila libadrenotools y el motor Vulkan usa el driver del sistema.
  El toolchain de Termux (`tools/android-termux.cmake`) no define `CMAKE_ANDROID_ARCH_ABI`; el
  `CMakeLists.txt` deriva `PES6_ABI` de `ANDROID_ABI`/`CMAKE_SYSTEM_PROCESSOR` y se lo pasa a
  libadrenotools. Sin eso, la compilación del teléfono se quedaba **sin** los hooks y sin
  `PES6_ADRENOTOOLS` (el menú no ofrecía Turnip). `android_build.sh` ahora falla si `VULKAN=1`
  no activa libadrenotools.
- **Carga:** `vk_open(1)` llama a `adrenotools_open_libvulkan(RTLD_NOW, CUSTOM |
  FILE_REDIRECT, <privado>/drivers_tmp/, <nativeLibraryDir>, <privado>/drivers/<slug>/,
  <libraryName>, <privado>/drivers_tmp/vk_file_redirect/, NULL)`. El último argumento
  (`userMappingHandle`) **debe ser NULL** si no se activa `GPU_MAPPING_IMPORT`: `driver.cpp`
  devuelve NULL si es no-NULL y el flag está apagado, y el juego cae al driver del sistema
  (así iba a ~35 fps con `turnipz-v0-5-0` sin cargarlo). Si devuelve NULL, `vk_open(0)` hace
  `dlopen("libvulkan.so")`.
- **Copia a almacenamiento privado:** el ZIP se importa a `<raíz>/drivers/<slug>/` (visible
  para el usuario), pero `dlopen` no puede ejecutar un `.so` desde `/sdcard` (montaje
  `noexec`). `vk_driver_setup` copia la carpeta a `<files>/drivers/<slug>/` y pasa esa copia
  a libadrenotools; si tamaño y `mtime` no cambian, no vuelve a copiar. Un fallo de copia deja
  el driver del sistema.
- **Fallo seguro:** si `vkCreateInstance`, la superficie o `vkEnumeratePhysicalDevices`
  fallan con el driver custom, se reintenta con el del sistema. Además se escribe
  `<raíz>/drivers/.trying` al cargar el custom y se borra tras 120 cuadros presentados; si la
  app muere antes, el siguiente arranque ve la marca, borra `vk_driver` de `env.txt` y vuelve
  al sistema. Si tampoco hay Vulkan, `main.c` pone `gfx=gl` y reinicia con OpenGL ES.
- **Variables para Turnip:** con un driver elegido se pone
  `FD_DEV_FEATURES=enable_tp_ubwc_flag_hint=<0|1>,storage_8bit=<0|1>` antes de abrirlo (filas
  **Turnip: UBWC** y **Turnip: almacén 8 bits**). La caché de pipelines es
  `<raíz>/cache/pipeline_cache_<driver|system>.bin`, una por driver.
- **Licencia:** BSD-2 (libadrenotools) y MIT (Mesa/Turnip) son compatibles con GPL-3; los ZIP
  de drivers no se incluyen en el APK, los aporta el usuario (como la ISO).

## 4. Interfaz (estado)

- En **Drivers y Renderizado**: fila **Driver Vulkan** (`Sistema` + hasta 6 drivers
  instalados) y **Instalar driver** (selector de ZIP de Android), solo con Vulkan y GPU
  Adreno (`pes6_vk_gpu_name()` contiene "Adreno").
- El ZIP se descomprime en `<raíz>/drivers/<slug>/`; se leen `name` y `libraryName` de
  `meta.json`. La elección se guarda en `env.txt` (`vk_driver`) y cambiar de driver o de
  motor reinicia la app, porque la superficie nativa solo admite una API por proceso.
- Al importar se comprueba `minApi` de `meta.json` contra la API del teléfono y se rechaza el
  ZIP si pide una más nueva.
- **Pendiente:** descargar drivers desde Internet (Eden usa `DriverFetcher`; aquí basta el
  ZIP). La fila se oculta si el equipo no es Adreno, no es arm64 o no tiene API ≥ 28 + KGSL.
- **Elegir motor en tiempo de ejecución** no hace falta: `libpes6.so` (`loader.c`) elige
  `libpes6_gl.so` o `libpes6_vk.so` al arrancar y el menú reinicia la actividad al cambiarlo.

## 4b. Prueba en la rama `test` (10/12/2026)

- Baseline: la última compilación de test era `e1e4506` (`PES6-test-e1e4506.apk`,
  SHA-256 `82178009…e7fce6e`); ya traía `libpes6_vk.so` y los cuatro hooks porque el CI usa el
  NDK (allí `CMAKE_ANDROID_ARCH_ABI` sí existe).
- La rama `test` sale de `bc6ef4c`: `e1e4506` + Turnip (`9fc9325`) + el audio nuevo. La punta
  que se manda al workflow es `c2472ab`, que además hace que `test.yml` falle si el APK no
  lleva `libhook_impl.so`, `libmain_hook.so`, `libfile_redirect_hook.so` y
  `libgsl_alloc_hook.so`.
- Workflow: `Test APK` sobre `test`, con `vulkan=1 iso=1 ffmpeg=1 replay=1`.
- Resultado: run `48633113152`, **success** (7m 20s). Artefacto `PES6-test-c2472ab`
  (59.564.379 B), SHA-256
  `9f9f278a39ebce8e9623609897da8f9bd99e9824b4c362c654666922a66455c2`. `Verificar APK`
  pasó con `libpes6_vk.so` y los cuatro hooks. Vulkan replay: 158 MB y un único aviso de
  validación (`VUID-vkCmdWriteTimestamp-None-00830`, no bloqueante).
- Prueba en un Adreno real (Retroid Pocket 5, Android 13): el APK `c2472ab` arrancó pero
  **sin Turnip**. El log decía `ge_vk: driver libvulkan_freedreno.so: could not be loaded` y
  el juego iba a ~35 fps con el driver del sistema. Causa: `ge_vk.c` pasaba `&map` como
  `userMappingHandle` sin activar `GPU_MAPPING_IMPORT`, y `driver.cpp` devuelve NULL en ese
  caso. Corregido en `0749aca` (se pasa `NULL`).
- Corregido: run `48637252083` sobre `test` (`0749aca`) **success**; artefacto
  `PES6-test-0749aca` (59.563.856 B), SHA-256
  `896371519087647576e6aeb0a88b243f83b87c1fced6861f778ad7c2e08fd69f`. `Verificar APK` pasó
  con `libpes6_vk.so` y los cuatro hooks; Vulkan replay 158 MB y el mismo aviso
  `VUID-vkCmdWriteTimestamp-None-00830`.
- Siguiente prueba en el Retroid Pocket 5: instalar `PES6-test-0749aca`, elegir TurnipZ
  v0.5.0 y comprobar en `pes6.log` que dice `ge_vk: driver libvulkan_freedreno.so: loaded`;
  medir fps. Copia para instalar: `/sdcard/Download/PES6-test-0749aca.apk`.

## 5. Riesgos
- Turnip en dispositivos con kernel/gralloc antiguos puede colgarse: de ahí el fallo seguro.
- Drivers nuevos exigen extensiones que nuestro backend no usa; al revés, no debería haber
  problema (usamos Vulkan 1.0 + `depthClamp` opcional).
- No se puede probar Turnip en el emulador de CI (x86_64 + SwiftShader): hace falta un
  Adreno real. En CI solo se compila.
- La copia privada ocupa el tamaño del driver en `<files>`; borrar el driver desde el menú
  todavía no limpia esa copia (se reemplaza al elegir otro o al reinstalar).

## 6. Fuentes
- PPSSPP, "Custom Adreno graphics drivers": https://ppsspp.org/docs/reference/custom-drivers
- libadrenotools (bylaws): https://github.com/bylaws/libadrenotools
- Integración de referencia (Yuzu Android `InitializeGpuDriver`), mirror:
  https://git.morozoff.pro/aiden/yuzu/commit/4c38220a644f8292f4915eaabb2f80d3d0badab0

## 7. Referencia visual de la pantalla (propuesta del usuario, 9/12/2026)
`docs/img/config-inicial-referencia.png`: menú lateral (Configuración General, Controles,
Gráficos, Audio, Gestión de Datos, Acerca de) y filas con flechas ‹ valor ›.
Configuración General: **Driver Gráfico** (OpenGL ES / Vulkan; con Vulkan, sublista de
drivers Turnip, §4), Resolución Interna (x1…x2…auto → `pes6_ge_gl_configure`), Límite de FPS,
Aspect Ratio (16:9 = widescreen existente), Filtro de Texturas, Shaders, Modo de Pantalla,
Idioma. Pie: Seleccionar / Confirmar (X) / Atrás (O), igual que el lanzador actual
(`launcher.c`, 480x272 escalado). Cada fila debe mapear a una clave de `settings`/`env.txt`;
las que el motor aún no soporta (Shaders, Modo de Pantalla) se muestran desactivadas.

## 8. Estructura de menús (referencia de otra app, 9/12/2026) con la estética PES 6
Capturas en `docs/img/ref-estructura-*.png`: de ellas solo se toma la **estructura**; el aspecto
es el del §7 (negro/dorado, PES 6 PSP RECOMP). No se copia marca ni arte de la otra app.

**Menú principal** (columna izquierda, ítem resaltado con barra dorada):
Jugar · Parches · Ajustes · Driver gráfico · Registro · Buscar actualizaciones · Salir.
Versión y build arriba a la derecha; franja inferior con el aviso "Port no oficial. Trae tu propia copia".

**Panel desplegable:** al abrir una opción se muestra a la derecha (o a pantalla completa en
Ajustes) un panel con **título + explicación breve de 1-2 líneas** y sus controles. Solo se
despliega al elegir la opción; al pulsar Atrás vuelve al menú sin tocar nada.
- *Driver gráfico*: motor (OpenGL ES / Vulkan) y, con Vulkan en Adreno, Turnip (§4).
- *Ajustes*, pestañas: **Gráficos y rendimiento** (preajuste Bajo/Medio/Alto según GPU y RAM,
  resolución de pantalla, MSAA, FSR, límite de FPS), **Controles y sonido**, **Avanzado**,
  **Archivos del juego** (ISO/EBOOT). Los cambios se guardan al instante y rigen desde el
  siguiente partido; el pie de pantalla lo dice.
- *Preajuste*: texto "Este teléfono parece Alto (GPU, núcleos, RAM)", usando
  `pes6_gpu_scale_cap`/`pes6_vk_gpu_name`; cambiar cualquier ajuste lo pasa a "Personalizado".
- *Buscar actualizaciones*: diálogo con versión actual y estado de los datos del juego.

Implementación: páginas nuevas en `launcher.c` (ya tiene menú, páginas y pie de ayuda); cada
fila escribe en `settings`/`env.txt`. Texto de ayuda por opción en `L("English","Español")`.

## 9. Reparto de los ajustes (definido por el usuario, 9/12/2026)
Orden por uso. Entre paréntesis la clave existente (`settings.h`); ★ = nueva; (desact.) = la
fila se muestra desactivada hasta que el motor lo soporte. Sin ajuste de cámara (§9.1).

| Sección | Filas |
|---|---|
| **General** | Driver gráfico (`gfx` ya hecho; con Vulkan en Adreno, Turnip `vk_driver` ★) · Límite de FPS ★ (`rate` 30/60 hoy) · Aspect Ratio (`screen`: completa/16:9; el ensanchado de `widescreen.c`) · Modo de pantalla ★ (completa/ventana, escritorio) |
| **Gráficos** | Resolución interna (`res`) · Filtro de texturas (`quality`) · Shaders ★ (desact.) · VSync ★ (Vulkan: present mode; GL: swap interval) |
| **Audio** | Volumen general ★ · Música ★ (`PES6_MUSIC_*`) · Efectos ★ · Salida ★ · Comentarios (`commentary`) |
| **Controles** | Mando / táctil (`controls`, `hand`, `rim_run`) · Vibración ★ · Mapeo (editor existente de controles) |
| **Gestión de datos** | ISO / datos extraídos (selector ISO existente) · Option file / SAVEDATA (importar/exportar) · Caché: ver tamaño y limpiar ★ |
| **Acerca de** | Versión y build · Créditos y licencias (GPL-3, psprecomp, Havenii, FFmpeg, libadrenotools) · Enlaces (repositorio, incidencias) |

Cada panel abre con 1-2 líneas que explican la función (§8). Cambiar Driver, Resolución o
Aspect Ratio de ventana pide reiniciar (se avisa); lo demás rige desde el siguiente partido.
Una fila no soportada sale desactivada con el motivo. Las variables `PES6_*` se quedan y la
pantalla solo las escribe en `env.txt`.

### 9.0 Menú principal (orden fijado por el usuario)
**Jugar** (primera) · Ajustes (General, Gráficos, Audio, Controles, Gestión de datos, Acerca de)
· **Salir** (última). Sin selector de versión (PES 6 es la única) y la mano pasa a Controles
(hecho en `bcce12a`). Hoy el lanzador tiene Jugar al final de la página; se reordena con el
esqueleto nuevo.

### 9.1 Cámara
Sin ajuste: `camera`/`PES6_CAMERA` ya se quitaron (commit `4be5a11`). Más adelante se añadirá
una cámara estilo PS2 como única del juego, enganchada en `rules.c` (`camera_farther`).

### 9.2 Orden de implementación
1. Esqueleto de la pantalla (menú lateral + panel con ayuda) en `launcher.c`, con General y
   Gráficos con lo que ya existe. 2. Audio y Gestión de datos. 3. Turnip (libadrenotools) y
   Shaders/VSync. 4. Acerca de y créditos.
