# PES6-RECOMP

<p align="center">
  <img src="assets/app_icon_res/mipmap-xxxhdpi/ic_launcher.png" alt="Icono de PES6-RECOMP" width="140">
</p>

Pro Evolution Soccer 6 (PSP) en Android, de forma nativa y sin emulador. El objetivo es mejorar la experiencia del PES 6 original: sin ligas ni parches añadidos, con el audio original y la cámara original.

Más información sobre el proyecto en el canal de YouTube: [@yotakkon](https://youtube.com/@yotakkon?si=ebzAu-CpMEC5w-Wf).

Es un fork de [haveniiii/PES6ANDROIDPORT](https://github.com/haveniiii/PES6ANDROIDPORT) (GPL-3.0). Sigue otro enfoque y otro proyecto, y no es una versión de aquel.

## Qué añade este port (no forma parte del PES 6 original)

El juego base, sus equipos, ligas, audio y cámara son los del PES 6 de PSP (`ULES00476`); este port no mete ligas ni parches de terceros por defecto. Lo que sí es propio del port y no estaba en el PES 6 de PSP:

- **Ejecución nativa en Android:** recompilación estática del juego con render Vulkan 1.1 (P6VK), entrada táctil/mando y multijugador local WIRELESS por WiFi/WiFi Direct, sin emulador.
- **Sistemas de juego traídos de otras versiones:** desarrollo de jugadores de Liga Máster según las reglas de PES 6 PS2 (`docs/50`), fintas basadas en PES 2021 con clips `SkillClip` (`docs/87`, `docs/95`) y manga interior («inner») por jugador con piezas y textura de PES 2021 (`docs/87-inner-por-jugador.md`).
- **Sistema de assets propios nativos, sin carpetas Kitserver:** el runtime gráfico consume únicamente assets empaquetados en `<raiz>/assets` (P6PAK/P6M): cuerpos P6M (PS2/PC/PES 2021), cabezas/caras, botines, kits, balones, logos y estadios nativos; no se leen PNG/PAM sueltos ni carpetas Kitserver. Herramientas e importadores offline generan los paquetes de assets. Los assets de juego no van en la APK: cada usuario aporta su ISO y sus assets propios.
- **Árbitro mejorado:** el árbitro de PES 6 juzga los contactos con al menos el valor medio (salvo Kazuki Ito), sin sesgo de bando y sin descontar el contacto débil al infractor que no fue el último en tocar el balón (`runtime/common/referee.c`, `docs/60`).

## Vistas previas

| Launcher | Partido |
|---|---|
| ![Launcher](docs/img/launcher.png) | ![Partido](docs/img/partido_1.png) |

| Partido | Selección de uniforme |
|---|---|
| ![Partido](docs/img/partido_2.png) | ![Selección de uniforme](docs/img/uniformes.png) |

## Requisitos para jugar

| | Mínimo | Recomendado |
|---|---|---|
| Sistema | Android 10 (API 29) | — |
| CPU/GPU | ARM64 con **Vulkan 1.1** hardware (`VK_KHR_swapchain`) | Snapdragon 865/870 (Adreno 650) o superior |
| Gráficos | Render Vulkan 1.1 (P6VK) | — |
| RAM | El proceso usa ~320 MB en partido | — |
| Almacenamiento | ~1,3 GB libres para la ISO copiada, EBOOT y mods/guardado | — |
| Juego | Tu propia ISO de PES 6 (PSP, Europa, `ULES00476`) | — |
| Entrada | Pantalla táctil | Mando opcional; WiFi/WiFi Direct para WIRELESS |

- **Android 10 y Vulkan 1.1:** el render de Android es siempre Vulkan (`runtime/common/ge_vk.c` pide `VK_API_VERSION_1_1`; el manifiesto declara `android.hardware.vulkan.version` `0x401000` y `minSdkVersion 29`). No hay backend OpenGL en Android. Probado en un Redmi Note 13 (Android 15, Adreno 610); el objetivo de 60 FPS se persigue sobre Adreno 650 (`CLAUDE.md`, `docs/43-vulkan.md`).
- **Almacenamiento:** la APK `iso` y el uso normal copian la ISO a datos privados de la app (`runtime/common/iso_eboot.c`, `docs/35-apk-iso.md`) y comprueban antes que hay espacio. La RAM (~320 MB de RSS) es la medida en partido con Vulkan (`docs/43-vulkan.md`).
- **WIRELESS:** multijugador local por WiFi/WiFi Direct; pide permisos de red y, en Android 13+, `NEARBY_WIFI_DEVICES` (`docs/15-multiplayer-plan.md`).

## Compilar
- **Android:** SDK con build-tools y plataforma ≥ 34, NDK 27 (`27.2.12479018`), JDK (`javac` + `d8`), CMake ≥ 3.16, `glslc` (o `glslangValidator`), `aapt2`/`zipalign`/`apksigner`; FFmpeg estático con `tools/android_ffmpeg.sh`. Sin Gradle (`tools/android_build.sh`, `docs/14-android.md`). En Termux se usa `tools/android-termux.cmake`.
- **Escritorio/análisis:** CMake, SDL2 y las dependencias de `runtime/desktop/CMakeLists.txt`; Ghidra y PPSSPP para análisis y pruebas (`AGENTS.md`, `docs/20-mantenimiento.md`). Las compilaciones y APK del proyecto se hacen en CI (`.github/workflows/`).

## Estado
En desarrollo. Compilación e instrucciones en `docs/` y `tools/`.

## Licencia
GPL-3.0, igual que el proyecto base. Ver `LICENSE`.
