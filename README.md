# PES6-RECOMP

Pro Evolution Soccer 6 (PSP) en Android, de forma nativa y sin emulador. El objetivo es mejorar la experiencia del PES 6 original: sin ligas ni parches añadidos, con el audio original y la cámara original.

Es un fork de [haveniiii/PES6ANDROIDPORT](https://github.com/haveniiii/PES6ANDROIDPORT) (GPL-3.0). Sigue otro enfoque y otro proyecto, y no es una versión de aquel.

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
