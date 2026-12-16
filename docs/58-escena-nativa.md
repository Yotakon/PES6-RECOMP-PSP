# 58 — Fase 2: escena nativa P6PAK en la GE (15/12/2026)

Estado: **implementado** el puente `P6PAK -> pes6_ge_mesh` y el dibujado en el GE nativo
con la camara del juego; falta probarlo en el dispositivo.

## Qué hace

- `runtime/common/p6mesh.c|h`: carga del banco `assets/*.p6pak` los slots del estadio
  (8 principal, 11 auxiliares base+9, 0..7 publico, 9..10 vallas), agrupa las secciones `P6M2` por textura
  `P6TX` (menos llamadas al GE) y crea `pes6_ge_mesh` con vertices de 8 floats, indices
  u32, color por vertice `rgba` de P6M2 (`col`, horneado de PS2) y textura decodificada.
  Si una textura no esta en el pack se omite el grupo (no se tapan zonas con blanco).
- `ge.h`/`ge.c`:
  - `pes6_ge_mesh.col`: color por vertice opcional (`0xAABBGGRR`); `mesh_draw` lo mete
    como `VCOLOR` (formato 7) y con `C_LIGHTING=0` se usa tal cual.
  - `pes6_ge_set_scene(fn)`: callback de escena. Al pasar de 3D a 2D (primer primitivo
    `through`), `scene_mesh_draw()` toma la camara dominante (`view * world`), fija
    mundo identidad, UV directas de P6M2, textura `P6TX` con alfa test, prueba y escritura
    de profundidad y dibuja cada malla con `mesh_draw` (sirve para software, GL y Vulkan).
  - Se latchea la matriz `world` del estadio; en los cuadros siguientes se omite la
    geometria estatica no skinned del juego que usa esa misma matriz para no duplicar el
    estadio (`PES6_P6_NATIVE=0` desactiva la ruta nativa en `stadiums.c`).
- `stadiums.c`: el selector lista los estadios nativos presentes en `assets` (los que tienen
  `P6PAK_ID_MESH(ps2idx, 8)`) y los mods PSP de `mods/stadiums`. Al elegir un estadio nativo
  restaura el `9583` original de la tabla del juego, llama a `pes6_p6mesh_select(ps2idx)` y el
  GE carga/dibuja el estadio en el primer cuadro de escena 8 (match), 14 (entrenamiento) o
  12 (demo). Ya no se convierte ningun estadio PS2 a PSP en el runtime.
- `p6pak_read()` usa `pread()` (hilo del GE y del juego pueden leer a la vez sin compartir
  el puntero del `FILE*`).

## Probado en host (15/12/2026)

- Pack de Nou Camp actual (52 entradas, 40 P6TX + 12 P6M2, incluye slot 11 base+9 y la
  textura compartida `0x2b03`): el importador marca con `flags=1` las secciones de
  sombra/decal transparente y el runtime las omite; `atest_ref=1` conserva lineas de campo
  y recortes de publico (antes se descartaban por el umbral 0x80). El pack anterior de 47
  entradas omitia base+9, `0x2b03` y dibujaba sombras opacas como manchas blancas/negras.
- `ge.c`, `p6mesh.c`, `stadiums.c` compilan sin errores con las cabeceras del proyecto.

## Pendiente / siguiente

- Probar en el dispositivo: seleccionar `PS2 02 Catalonia Stadium` con el pack en
  `assets/` y entrar a un partido; comprobar orientacion/UV/luz y que no queden restos
  del estadio PSP.
- Importar las texturas de publico/vallas que faltan (no estan en los paquetes basicos
  escaneados) y afinar alpha/fog/UV si hace falta.

## Prueba en emulador CI (16/12/2026)

- `emulador.yml` genera `data/stadiums.p6pak` (Nou Camp) desde `Ps2/0_text.afs` y
  `tools/ci/emu_run.sh` lo sube a `/storage/emulated/0/PES6Recomp/assets/stadiums.p6pak`
  con `last.txt = PS2 02 Catalonia Stadium`. El partido arranca en escena 8 con el
  estadio nativo (`[p6mesh] estadio nativo 2 activo`) y renderiza campo, jugadores y
  estructura del estadio sin conversión PSP.
- Correcciones tras las capturas:
  - **Cielo**: el modelo 0 del paquete PS2 es el cielo (textura `0x2718`); no se puede
    dibujar como geometría normal pegada al mundo (tapaba la pantalla desde la cámara).
    `p6_import.py` lo omite en la malla principal y `p6mesh.c` ignora también esa textura
    en packs antiguos. Queda pendiente dibujar el cielo nativo correctamente.
  - **Profundidad**: `scene_mesh_draw` usa `GEQUAL` (z mayor = más cerca en PSP) y
    escritura de profundidad; no se debe copiar el estado del primer primitivo estático
    (el cielo traía `ZTEST=ALWAYS`).
  - **Ocultar estadio del juego**: no comparar la matriz `world` exacta (la cámara se mueve
    cada cuadro); se ocultan los trozos estáticos con `VTYPE 0x19E` cuando el estadio nativo
    está activo.
  - **Alpha de P6TX**: `tex_alpha=1` + alpha test para descartar recortes; las texturas
    de solo máscara/sombra (RGB todo 0, p. ej. `0x2724`/`0x273e`) se omiten porque sin
    mezcla se veían como manchas negras opacas sobre el césped. Los vértices con luz 0
    se tratan como blanco (decales).
- Capturan CI `49741480933`: escena 8 a ~30 fps, campo verde completo, jugadores y HUD
  correctos; `t150` (pantalla de formación) deja ver el estadio nativo de fondo.
- Pendiente: texturas de público/vallas que no están en el paquete PS2 (se omiten sus
  grupos), cielo nativo y mezcla alfa real para sombras.
