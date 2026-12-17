# 78 — Sombras dinámicas de PES 6 PS2 en el runtime (17/12/2026)

Implementación de las sombras de jugadores y balón descritas en `docs/66` (`g033` del GS dump de
Nou Camp) en el port nativo PSP. El juego PSP no hacía este pase: dibujaba una textura simple
debajo del jugador.

## Qué se añadió

- **`runtime/common/shadows.c|h`** (nuevo módulo, en CMake desktop y Android):
  - Lee cada cuadro las posiciones vivas de los 23 personajes (`pes6_chara_at`) y del balón
    (`pes6_ball_obj`), con `y` negativa hacia arriba y cesped en `y=0`.
  - Plantilla humanoide de 18 vértices / 24 triángulos (3 anillos de 6: pies, hombros, cabeza),
    altura 650 u (coherente con cabeza a 600–680 en docs/21 y bbox PS2 y −18..674 en docs/76),
    orientada con `chara->facing` (ángulo 16 bits).
  - **4 copias por jugador** (4 focos de estadio, direcciones en los 4 cuadrantes) proyectadas
    al suelo: desplazamiento horizontal = altura sobre el cesped × dirección; en los pies las 4
    coinciden y forman la estrella/X de PS2.
  - Alfa PS2 por altura: 10 en pies, 5 a media altura, 0 en cabeza; factor por profundidad de
    cámara `clamp(4400/depth, 0.75, 2.3)` (lejano ~1, cercano ~2.2 como en el dump) y
    conversión a alfa PSP `×255/128`.
  - **Balón**: disco de 10 lados de radio 30 u, 4 copias desplazadas por la altura del centro
    sobre el radio (en reposo coinciden); alfa base ~9.5×factor.
  - Variables: `PES6_SHADOWS=0` desactiva el pase; `PES6_SHADOW_LOG=1` registra cada 10 s
    `[shadows] N jugadores con sombra, M vertices`.
- **`ge.c` / `ge.h`**: nuevo callback `pes6_ge_set_shadow(fn)` (misma firma que el overlay de
  clima). `ge.c` extrae `overlay_pts_draw()` y lo usa para sombras y clima; las sombras se
  dibujan después de la escena P6M y antes del overlay de lluvia/nieve, con el mismo estado
  world-space (`ztest GEQUAL`, `zwrite=0`, blend source-over, `gouraud=1`, sin textura/fog).
  Con color negro (`Cs=0`) el blend source-over equivale a `Cd*(1-As/255)` (multiplicativo PS2).
  `OVERLAY_MAX` sube a 8192 (22 jugadores × 4 × 72 + balón = 6 456 vértices máximo).
- **`runtime/desktop/main.c` y `runtime/android/main.c`**: llaman a `pes6_shadows_init()` tras
  el GE; CMake incluye `shadows.c`.

## Pruebas

- `shadows.c`: `cc -std=c11 -Wall -Wextra -fsyntax-only` limpio; `ge.c`: sintaxis OK (solo
  avisos preexistentes de la ruta GPU).
- Harness host con memoria de invitado simulada (23 personajes + balón en partido):
  `6456` vértices (`2152` triángulos), `4872` con alfa > 0, `y=-1.5` en todos, sombra del
  jugador de prueba en bbox `x -2237.8..-1749.4`, `z 1862.6..2123.9` alrededor de su posición
  `(-2000, 2000)`.
- Pendiente: verificación visual en partido (CI/emulador o teléfono) de la estrella bajo los
  jugadores, sombra del balón y que el z-test contra el cesped oculte lo tapado por jugadores;
  si la textura simple de la PSP molesta, se puede ocultar más adelante.
