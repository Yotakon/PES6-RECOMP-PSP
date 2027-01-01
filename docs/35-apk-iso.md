# 35 — APK que pide la ISO en el menú (2026-10-29)

Pedido del usuario: una APK aparte en la que el menú principal pida elegir la ISO de PES6. Es la
APK para compartir: lleva el parche (como `mods`) y ningún dato del juego; cada uno pone su copia.

## Uso

```bash
tools/android_build.sh iso [install]     # build/android/pes6port-iso.apk, paquete com.pes6port.iso
```

Es una app aparte (`com.pes6port.iso`): convive en el teléfono con la del usuario
(`com.pes6port`, APK `bundle`), con sus propios datos. Construir una APK ya no borra las otras de
`build/android/`.

Requisitos de la app: ARM64, Android 10 (API 29) o superior y Vulkan 1.1 hardware (el render es
Vulkan 1.1; sin OpenGL en Android), ~1,3 GB libres para la ISO copiada, EBOOT y mods, y ~320 MB
de RAM en partido. `docs/14-android.md` detalla los requisitos de compilación y uso.

En el menú previo aparece una fila **ISO** encima de Controles:

| Estado | Valor | Línea de ayuda |
|---|---|---|
| sin ISO | Elegir ISO | Elige tu copia de PES6 (Europa, ULES00476) para jugar. |
| eligiendo | Eligiendo... | (el selector de archivos de Android) |
| copiando | Copiando N% | Copiando la ISO a la app. No cierres la app. |
| lista | PES6 lista | Tu copia de PES6 esta lista. Toca para cambiarla. |
| error | Elegir ISO (o PES6 lista si ya había una) | el motivo |

Tocar la fila (o × sobre ella) abre el selector; **Jugar** sin ISO válida también. Mientras
copia, Jugar no arranca.

## Cómo funciona

1. **El EBOOT.** El código recompilado necesita el `EBOOT` descifrado (sus datos). En el disco va
   cifrado (`~PSP`). `runtime/common/iso_eboot.c` busca `PSP_GAME/SYSDIR/EBOOT.BIN` en el ISO9660
   leyendo por descriptor (`pread`), lo descifra con el `PrxDecrypter` de pspdecrypt
   (`third_party/pspdecrypt`, subconjunto sin cambios, **GPL-3**; `pspdecrypt_shim.cpp` le da una
   entrada en C) y comprueba **tamaño y FNV-1a 64** contra `build/EBOOT.elf`, que
   `android_build.sh` pasa a CMake (`PES6_EBOOT_SIZE`, `PES6_EBOOT_FNV`). Otra ISO de PSP da
   «Otro juego: hace falta PES6 Europa (ULES00476)». El EBOOT descifrado queda en el almacenamiento
   privado de la app (`internalDataPath/EBOOT.elf`). Medido en el Mac: 0,3 s, idéntico byte a byte
   a `build/EBOOT.elf`.
2. **La ISO.** El selector (`runtime/android/java/com/pes6port/IsoPicker.java`, una actividad
   transparente: `NativeActivity` no recibe resultados) da un descriptor. Solo si el EBOOT es el
   bueno, la ISO se **copia** a `<files>/pes6.iso` en un hilo, con el progreso en el menú, y se
   comprueba antes que hay espacio. Copiarla y no leerla en su sitio: la E/S del juego abre la ISO
   por ruta varias veces a la vez (`fopen`), y reabrir el descriptor del selector por
   `/proc/self/fd` puede fallar con el almacenamiento con permisos de Android.
3. **El orden del arranque** (`runtime/android/main.c`, `android_main`): el presentador Vulkan, los
   mods y el menú van ahora **antes** de cargar el EBOOT y abrir la ISO (el presentador es solo
   Vulkan; no toca la memoria del juego). En las APK `bundle` y `mods` no cambia nada visible:
   `bundle` no tiene fila ISO (el juego va dentro); `mods` con los datos puestos por adb la
   muestra como «PES6 lista».
4. Una mala elección no rompe una copia buena: el EBOOT solo se reescribe si la ISO nueva es la
   correcta, y la ISO vieja se borra solo al empezar a copiar la nueva.

## Licencia

La APK `iso` lleva código de pspdecrypt (GPL-3): quien la reciba tiene derecho al código fuente
(este repositorio). Las APK `bundle` y `mods` también lo compilan (el CMake de Android es común); el
escritorio no.

## Publicar (GitHub Releases, decisión del usuario 2026-10-30)

Esta APK es la que se publica: el repo es público (GPL-3.0, `LICENSE`) y la APK va en Releases;
cada uno pone su ISO. Lleva el port (con el código del juego traducido, `libpes6.so`) y los datos
del parche (`mods/pech2026`, la música y el fondo del usuario), nada del disco: el guion falla si
la APK lleva ISO, ELF o EBOOT.

```bash
VERSION=1.0 tools/android_build.sh iso release      # build/android/PES6-1.0.apk
gh release create v1.0 build/android/PES6-1.0.apk --title "PES6 1.0" --notes-file <notas>
```

- **Firma:** clave propia `~/.android/pes6-release.jks` (alias `pes6`, contraseña en
  `pes6-release.jks.pass`), fuera del repo. **Sin ella no se puede publicar una actualización que se
  instale encima** (Android exige la misma firma): hay que guardar copia de los dos ficheros.
- **Versión:** `VERSION=a.b[.c]` → `versionName`, y `versionCode = a·10000 + b·100 + c`; cada
  Release necesita uno mayor que la anterior. Sufijos de canal: `-beta` (pre-release) y `-alfa`
  (prueba manual, sin release; `versionCode` sigue siendo el de la base). El alfa se descarga
  del artifact de App Release y al pasar a beta conserva el mismo número base (`1.1.111-alfa` →
  `v1.1.111-beta`); Actualizar ignora los tags alfa.
- La APK de release no se instala encima de una `iso` de depuración (otra firma): hay que
  desinstalar esa primero, y con ella se van su ISO copiada y sus guardados.

## Pendiente

- Probarla en el teléfono: elegir la ISO desde Descargas, ver la copia y jugar.

## Pantalla en banda en el menú tras elegir la ISO (31/12/2026)

Síntoma (Redmi Note con Adreno 610, pantalla 20:9 de 2396x1080; en el Retroid, 16:9, no ocurre):
tras elegir la ISO en el selector, el menú previo se ve como una banda horizontal achatada que
ocupa todo el ancho y solo ~1/5 del alto; el juego (tras Jugar) y el resto de pantallas van bien.
Al pasar la app a segundo plano y volver, el menú queda normal.

Causa (`pes6.log`): al abrir el selector (`IsoPicker`, translúcido y **sin orientación** en el
manifiesto) la ventana pasa por **portrait** y se crea un swapchain `1080x2396` (línea
`ge_vk: surface current=1080x2396 ... swapchain 1080x2396`). Al volver al menú en horizontal, el
`ANativeWindow` ya mide `2396x1080` (el canvas del menú toma esa forma, p. ej. 602x272) pero el
swapchain sigue siendo el vertical: Adreno (Vulkan 1.1) no devolvió `OUT_OF_DATE`, y el compositor
estira el buffer 1080x2396 sobre la ventana 2396x1080. Resultado: la imagen 20:9 del menú, encajada
en un buffer 1080 de ancho (1080x488), se ve como una banda de 2396x220 centrada. Solo afecta al
menú porque es lo que se presenta cuando el selector se cierra; el juego arranca después (con el
swapchain ya rehecho) o tras el fondo/volver (que sí destruye y recrea la ventana).

Arreglo:
- `IsoPicker` con `android:screenOrientation="sensorLandscape"` (no fuerza portrait al abrirse).
- El bucle del menú no dibuja si `g_paused` (antes solo miraba `g_surf`): no presenta cuadros en
  el swapchain vertical mientras el selector está encima.
- `on_cmd` atiende `APP_CMD_WINDOW_RESIZED`, `APP_CMD_CONFIG_CHANGED` y
  `APP_CMD_CONTENT_RECT_CHANGED` → `surface_size()` actualiza `g_w/g_h` (y registra
  `[window] AxB -> CxD`).
- `ge_vk.c` (`vk_present_picture`): antes de presentar compara `ANativeWindow_getWidth/Height` con
  la extensión del swapchain (`G.sc_ext`) y, si no coinciden, lo rehace
  (`ge_vk: window WxH != swapchain AxB: remaking`). Corre en el hilo que presenta.

