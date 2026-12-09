# 44 — Drivers Turnip (Vulkan) y pantalla de configuración inicial

Estado: **investigación, sin implementar** (9/12/2026). La pantalla de configuración
inicial se desarrolla en otra sesión; este documento fija cómo encajan en ella el selector
de motor y los drivers Turnip. Depende de `docs/43-vulkan.md` (backend `ge_vk.c`).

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

- `tmp_lib_dir`: carpeta de la app donde la lib copia temporalmente (necesaria en
  Android ≥10 por el W^X de `/data`; `ADRENOTOOLS_DRIVER_CUSTOM` ya la gestiona).
- `hook_lib_dir`: `nativeLibraryDir` de la app; contiene `libhook_impl.so`,
  `libmain_hook.so`, `libgsl_alloc_hook.so`, `libfile_redirect_hook.so` (los construye la
  propia libadrenotools con CMake/NDK y deben ir en el APK como `lib/<abi>/`).
- `custom_driver_dir`/`name`: dónde se descomprimió el ZIP y el nombre del `.so`.
- Devuelve un handle `dlopen` de un `libvulkan` que usa el driver elegido; si es NULL se cae
  a `dlopen("libvulkan.so")` (driver del sistema). Requiere Android ≥ 9 aprox.; los
  drivers actuales piden Android 12-14.

## 3. Cambios necesarios en nuestro código
1. **Resolución de símbolos Vulkan.** `ge_vk.c` y `main.c` hoy enlazan `-lvulkan` y llaman a
   `vkXxx` directamente. Con driver propio hay que usar el handle devuelto: cargar
   `vkGetInstanceProcAddr` con `dlsym(h, ...)` y resolver el resto en una tabla (estilo
   volk, o la cabecera `vk_no_prototypes` + `PFN_*`). Es mecánico: ~120 funciones.
2. `pes6_vk_set_driver(dir, name)` (nuevo): la configuración inicial la fija antes de
   `pes6_ge_gl_enable`; vacío = driver del sistema.
3. **Fallo seguro:** si `vkCreateInstance`/`vkEnumeratePhysicalDevices` falla con el driver
   custom, reintentar con el del sistema y, si también falla, caer a OpenGL ES. Marcar la
   opción como "falló" en `env.txt` para no entrar en bucle de cierres.
4. **Dependencia:** añadir libadrenotools como submódulo en `third_party/libadrenotools`
   (+ `linkernsbypass`, que trae como submódulo) y compilarlo en `runtime/android/CMakeLists.txt`
   bajo `PES6_VULKAN`. Solo arm64-v8a (en x86_64 del emulador se omite).
5. **Licencia:** BSD-2 (libadrenotools) y MIT (Mesa/Turnip) son compatibles con GPL-3; los
   ZIP de drivers no se incluyen en el APK, los aporta el usuario (como la ISO).

## 4. Interfaz (para la sesión de la pantalla inicial)
- Selector **Motor gráfico**: `OpenGL ES` | `Vulkan`. Por defecto OpenGL ES hasta validar
  Vulkan en dispositivo; Vulkan deshabilitado si `vkEnumerateInstanceVersion` no existe o no
  hay `VkPhysicalDevice` con cola gráfica.
- Si Vulkan: lista **Driver**: `Sistema` + drivers instalados + `Instalar driver (ZIP)…`
  (selector de archivos). Mostrar solo si el nombre de GPU (`pes6_vk_gpu_name`) contiene
  "Adreno"; si no, ocultar y explicar "Turnip solo para Adreno".
- Instalar = descomprimir el ZIP en `<files>/drivers/<nombre>/` y leer `meta.json`
  (`name`, `libraryName`, `minApi`). Validar que `minApi` ≤ API del teléfono.
- Persistencia: claves en `env.txt` (el mecanismo actual): `PES6_GFX=gl|vk`,
  `PES6_VK_DRIVER=<carpeta>`. `main.c` las lee antes de crear superficie.
- **Elegir motor en tiempo de ejecución** exige tener ambos backends en la misma librería:
  prefijar los símbolos públicos de `ge_gl.c` (`gl_`→`glb_`) y `ge_vk.c` (`vkb_`) detrás de
  una tabla de funciones `pes6_ge_ops` que `ge.c` usa. La superficie nativa solo admite una
  API a la vez, así que cambiar de motor requiere reiniciar la actividad (el menú lo avisa).

## 5. Riesgos
- Turnip en dispositivos con kernel/gralloc antiguos puede colgarse: de ahí el fallo seguro.
- Drivers nuevos exigen extensiones que nuestro backend no usa; al revés, no debería haber
  problema (usamos Vulkan 1.0 + `depthClamp` opcional).
- No se puede probar Turnip en el emulador de CI (x86_64 + SwiftShader): hace falta un
  Adreno real. En CI solo se compila.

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

## 9. Reparto previo de los ajustes (borrador, 9/12/2026)
La imagen es solo orientativa; este es el reparto propuesto con lo que **ya existe** en
`settings.h` (clave entre paréntesis) y lo nuevo (marcado ★). Una opción por fila, con su
ayuda de 1-2 líneas en el panel.

**Menú principal:** Jugar · Parches · Ajustes · Driver gráfico ★ · Registro · Buscar
actualizaciones · Salir. (Versión del juego = selector dentro de Jugar, como hoy.)

**Driver gráfico ★** (panel propio): Motor (OpenGL ES / Vulkan, `gfx`★) · Driver Vulkan
(Sistema / Turnip instalados / Instalar ZIP, `vk_driver`★; solo Adreno).

**Ajustes → Gráficos y rendimiento:** Preajuste (Bajo/Normal/Alto/Personalizado ★, agrupa
res+quality+rate) · Resolución interna (`res`: Auto/x1/x2/x3) · Calidad de texturas
(`quality`) · Pantalla del partido (`screen`: completa / 16:9 PSP) ·
Lógica del partido (`rate`: 30/60) · Límite de FPS ★.

**Ajustes → Controles y sonido:** Esquema táctil (`controls`) · Mano (`hand`) · Correr en el
borde (`rim_run`) · Editar controles (editor existente) · Comentarios (`commentary`) · Música
y volumen ★ (hoy `PES6_MUSIC_*`).

**Ajustes → Avanzado:** Nombre y lobby en línea (`net_name`, `lobby`) · Búfer de red
(`PES6_NET_BUFFER`) · Registro de FPS/GPU (`PES6_FPS_LOG`, `PES6_GL_TIMING`) · Modo bajo de
memoria ★ · Restablecer ajustes ★.

**Ajustes → Archivos del juego:** ISO/EBOOT (selector existente) · Datos y saves
(`SAVEDATA`) · Importar/exportar · Espacio usado.

**Cámara:** sin ajuste. `camera` (CAMERA_*) y `PES6_CAMERA` se retiran; más adelante
se añadirá una cámara estilo PS2 como **única** cámara del juego (no seleccionable).

**Reglas:** (1) cambiar motor/driver/resolución pide reiniciar la actividad (se avisa en el
panel); el resto rige desde el siguiente partido. (2) Si el hardware no lo soporta, la fila
sale desactivada con el motivo. (3) Toda fila avanzada que hoy es una variable de entorno
`PES6_*` se queda como tal y la pantalla solo la escribe en `env.txt`. (4) Idioma sigue la
configuración del sistema salvo que se fije aquí (`PES6_LANG`).
