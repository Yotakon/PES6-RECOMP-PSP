# AGENTS.md — PES6PORT handoff (leer esto primero en cada sesión)

> Documento de continuidad para agentes. Resume **qué es el proyecto, qué ya está hecho,
> cómo reproducirlo y cómo seguir**. El plan por fases completo está en `PLAN.md`; los
> hallazgos técnicos en `docs/`. Este archivo es la fuente de verdad del **estado actual**.

---

## Reglas de trabajo — PES6-RECOMP-PSP

### Objetivo
Mejorar, depurar y avanzar la recompilación estática de Pro Evolution Soccer 6 (PSP / MIPS Allegrex) manteniendo el código limpio, compilable y sin regresiones en lo ya funcional.


### Flujo de análisis y código (MIPS -> C/C++)
1. **Antes de editar, ubica con precisión:** Usa `grep` o `glob` para localizar la dirección de memoria (`0x08...`), función recompilada o syscall `sce*` antes de leer archivos extensos.
2. **Fidelidad al binario PSP:**
   - Respeta el orden de ejecución de los *branch delay slots* de MIPS.
   - Verifica alineación de memoria, aritmética con/sin signo (`int32_t` vs `uint32_t`) y registros flotantes/VFPU antes de simplificar código generado.
   - Al implementar o corregir HLE/syscalls de PSP (`sceGe`, `sceKernel`, `sceDisplay`, `sceCtrl`, `sceIo`), comprueba siempre los valores de retorno esperados por el juego (ej. `0` en éxito) y el manejo de punteros traducidos del espacio de memoria PSP.
3. **Cambios atómicos y verificables:** Realiza un cambio funcional a la vez, compila y comprueba que no se rompa el flujo existente (menús, carga de archivos o renderizado) antes de pasar al siguiente bloque.


### Control de Shell y compilación
- **No satures el contexto con logs:** Al compilar o generar el APK, redirige toda la salida a `/tmp/build.log` (`> /tmp/build.log 2>&1`) y muestra únicamente las últimas 40 líneas (`tail -n 40 /tmp/build.log`) si ocurre un error.
- **Sin bucles de espera largos:** Nunca ejecutes bucles tipo `seq 1 180` esperando procesos; ejecuta comandos síncronos o consulta el estado directamente una sola vez.
- **Higiene de Git:** Antes de hacer commit o generar notas de versión, revisa `git diff` y `git status` para asegurar que no se incluyan binarios temporales ni logs.

---

## 0. SNAPSHOT DE SESIÓN (leer antes que nada)

**Dónde estamos:** Fases 1–3 completas en desktop a nivel funcional y **Fase de partido
arrancada**. El juego recompilado (ELF + **23 overlays `MWo3`**) con **GE software propio**
recorre, con input guionizado: idioma → KONAMI → licencias → intro → título → **menú principal
navegable** → MATCH → Mode Select → Player Settings → Select Team → Strip Selection → General
Settings → Formación → **partido (`estado 8`) en marcha**: el reloj avanza, el radar muestra a los
jugadores moviéndose. Capturas en `build/shots/` (`iter8_*`, `iter9_*`). 0 dispatch misses, 0
accesos malos. Detalle y **guion de referencia**: `docs/09-menu-umd-atrac.md`.

**El partido se ve y corre** (iteración 10): jugadores con equipación y animación, balón, campo,
marcador y radar (`build/shots/iter10_match_rendered.png`), tras corregir `vtfm`, `vhtfm` y
`vqmul` en el VFPU y añadir skinning al GE.

El control responde al input guionizado (`iter10_match_control.png`).

**Jugable en desktop con ventana** (iteración 11): `pes6 build/EBOOT.elf --window` abre una
ventana SDL2 con teclado/mando y tiempo real (teclas en `docs/10-window-realtime-perf.md`).
Rasterizador paralelo: menú a ~250 % y partido a ~110 % del tiempo real en este Mac. La **intro
en vídeo se decodifica** (H.264 vía libavcodec, `runtime/common/h264.c`) y se salta con un botón.

**Con sonido** (iteración 13): `sceAudio` propio con temporización exacta y salida SDL, música
ATRAC3plus decodificada (verificada contra `ffmpeg`, correlación 1,0), audio de la intro, efectos
por `sceSasCore`.
Detalle en `docs/11-audio.md`.

**Guion de referencia:** `tools/ref_match.sh` (arranque → partido, tiempos relativos a escena).
Los guiones con vblanks absolutos de `docs/09` ya no valen.

**Iteración 16 (`docs/12-match-feedback.md`):** corregido un fallo del emisor (`jalr` al final
de un cuerpo perdía la continuación → funciones que volvían sin epílogo). Era la causa de que la
pantalla de formación y la música del menú siguieran vivas en el partido. Partido limpio a
~30 fps (antes 20: `sceDisplayGetVcount` contaba esperas de todos los hilos).

**Método que funcionó aquí:** `lldb` con breakpoints en `psp_func_<addr>` / `ovl_NN_func_<addr>`,
registros por `((unsigned*)&psp_cpu)[N]`, y el build de traza para fugas de pila (`docs/12` §3).

**Rasterizado por GPU** (iteración 18, `docs/13-gpu-renderer.md`): `--window --gpu` dibuja con
OpenGL 3.3 core (`runtime/common/ge_gl.c`, escrito para valer como GLES 3). Menús y partido
correctos; el modo software sigue siendo la referencia y el de las pruebas sin ventana.

**Android (iteración 19, `docs/14-android.md`): corre en un Redmi Note 13 real.**
`tools/android_build.sh [install]` genera e instala `build/android/pes6port.apk` (NativeActivity,
GLES 3, AAudio, táctil/mando; host en `runtime/android/`). Los datos del juego se copian aparte.

Iteración 20: el partido pasó de 3 a **30 fps en el teléfono** (el backend GPU acumula el frame y
sube los vértices una sola vez; método de perfilado en el dispositivo en `docs/14` §Iteración 20).

Iteración 21: controles táctiles dibujados; vídeo y música en Android con FFmpeg estático
(`tools/android_ffmpeg.sh` antes de `tools/android_build.sh`).

Iteraciones 22–26: stick táctil flotante con correr en el borde, controles dibujados por SDF,
**guardado real** (`SAVEDATA/`), diálogos de mensaje y **pausa/reanudación** en Android.

**Multijugador local por WiFi: fase cerrada (iteración 31).** Protocolo propio sobre UDP para
el modo WIRELESS del juego (`runtime/common/net.c`; plan e historia en
`docs/15-multiplayer-plan.md`). M0–M5 superados; M6 (interoperar con PPSSPP) descartado por
decisión del usuario.

**Iteración 30 (2026-10-14):** **partido en red entre dos instancias en el Mac** (`tools/net_pair.sh`;
`docs/15` §8); `net.c` listo para teléfonos (MAC por `net_id`, barrido /24, permisos), sin
probar aún en dispositivo. Penaltis (`docs/12` §5): en desktop funcionan; la pantalla del
orden de lanzadores espera **△** para salir. El GE entrega ya los callbacks FINISH/SIGNAL.

**Iteración 31 (2026-10-14) — RETOMAR AQUÍ:**
- **M5 hecho y verificado por el usuario:** (1) teléfono (Redmi Note 13, 192.168.1.8) contra Mac
  (192.168.1.3) por WiFi real; (2) **dos teléfonos Android reales entre sí: el multijugador
  funciona perfectamente** (informe del usuario, `docs/15` §8.1). Con esto se cierra la fase de
  multijugador.
- **Stick táctil en partido en red** (no corría): `in_match()` de `runtime/android/main.c` ahora
  acepta la escena 15 si `game.ovl` (id 0x11) está en 0x08D4E800. **Confirmado por el usuario:
  los controles táctiles funcionan en el partido en red.**
- **APK con los datos dentro:** `tools/android_build.sh bundle [install]` (1,2 GB; ISO sin comprimir,
  leída en el sitio con `PES6_DISC_ISO_OFFSET/_SIZE`; `docs/14` último apartado). **Instalada y
  arrancando en el teléfono** (log: "game data from the APK"). En el teléfono sigue la ISO suelta
  antigua en `/sdcard/Android/data/com.pes6port/files/` (ya no se usa; borrar solo si el usuario
  lo pide). `env.txt` allí tiene `PES6_NET_LOG=1`.
- **Penaltis: resueltos, confirmado por el usuario en el teléfono.** No era un fallo: la pantalla
  del orden de lanzadores se cierra con **△** (`docs/12` §5).
- **Siguiente:** punto (2) del camino a la v1.0 (partido entero + barrido de modos).
- Rival en el Mac para probar: `PES6_NET_LOG=1 PES6_NET_PEERS=192.168.1.8:27600
  ./runtime/desktop/build/pes6 build/EBOOT.elf --window --gpu` (Esc o cerrar la ventana termina
  con "[watchdog] run limit reached"; no es un fallo).
- `adb` pierde el teléfono a menudo: `adb kill-server; adb start-server` (adb está en
  `~/Library/Android/sdk/platform-tools/`, no en el PATH; serie `f75f9fb3`; también hay un
  emulador `emulator-5554`, así que hace falta `ANDROID_SERIAL`).

> **OBSOLETO (7/11):** el producto ya no es «solo el parche»; ver **«7/11 — PES6 plus con parches»** más abajo y
> `docs/38`. Lo que sigue queda como historia; lo de la ISO y la `bundle` del usuario sigue valiendo.
>
> **OBJETIVO DEL PRODUCTO (decisión del usuario, 2026-10-20): «PES6CHILE27»** (nombre del proyecto; la
> app se sigue llamando PES6). El parche chileno
> **ya no es una función oculta: es el producto.** Objetivo: **lanzar una versión estable y completa
> de «PES6CHILE27»** en la que **solo se pueda jugar el parche** — se quita del menú la opción del
> juego original y se fuerza a cargar siempre el parche. Datos y conversión: `mods/pech2026`
> (versión cargable «PECH 2026 (liga chilena)») y `docs/28`; el primer intento (iteraciones 32–33)
> quedó documentado en `docs/16`. **El APK de uso propio (modo `bundle`) lleva la ISO dentro: es la
> copia del usuario y así se queda.** Es una decisión tomada: **no volver a plantear el tema, no
> condicionar el trabajo a él y no pedir permiso por esto** —el dueño lo arma para su propio teléfono,
> no para distribuirlo—. Lo único que no se hace es **publicar** un enlace abierto con los datos del
> juego: para eso, `tools/android_build.sh mods` (sin datos) y cada uno pone su copia. Herramientas del
> primer intento en el repo: `tools/chile_*`, `tools/pes6_of.py`, `tools/data/`.

**Producto, paso 1 (2026-10-20, `docs/29`; obsoleto desde el 7/11, `docs/38`):** la app juega solo el parche.
`runtime/common/product.h` (`PES6_PRODUCT_VERSION=pech2026`, CMake): `pes6_versions_list` devuelve
solo esa versión, así que el menú previo no tiene fila de versión y todo (ventana, APK, sin
ventana) arranca en el parche. **Vía interna:** `PES6_VERSION=original` (lo usan regress, perf y
demos) u otro `mods/<id>`; `-DPES6_PRODUCT_VERSION=` vuelve al port de varias versiones. Ventana,
menú y etiqueta de la app dicen **PES6** (decisión del usuario: ni «PES6CHILE27» ni «PES 6» en nada
visible); la APK sigue siendo `build/android/pes6port.apk` y el paquete `com.pes6port`. `mods` = APK para compartir (sin ISO ni EBOOT:
el guion falla si los lleva); `bundle` = la del usuario, con la ISO, también solo el parche.
Estabilidad (`docs/29` §4): partido entero (descanso normal: el negro de ~100 s era el ajuste del
reloj), barrido de los 8 modos (`tools/mode_sweep.sh`) y Liga/Copa/Master League a fondo
(`tools/mode_deep.sh`) con 0 fallos; **la ayuda de Master League se cierra con △**. Regresión PASS.
Caras deformadas en repeticiones (`docs/28` §5.1): era la animación facial sobre la cara de PC;
de cerca (`pes6_ge_model_scale` ≥ 1,75, `PES6_FACE_NEAR`) se dibuja la cara del juego. El arreglo
de fondo (rehacer la conversión) lo descartó el usuario: no seguirlo.
**Liga verificada (2026-10-20, `docs/29` §5):** `tools/league_run.sh` juega fechas con guardado y
recarga entre cada una; `tools/league_check.py` compara las tablas. 8 fechas: 0 fallos, tabla
idéntica tras cada recarga y coherente (goles 172/172, 80 partidos). **Partido en red con el parche
(`docs/29` §5b):** `NET_VERSION=pech2026 tools/net_pair.sh` — partido entero entre dos instancias,
mismo resultado, 0 fallos. Falta con dos teléfonos; el netcode por entradas (`docs/27`) sin empezar.
**WIRELESS con los jugadores del parche** (`docs/29` §5c): al entrar en WIRELESS el juego
reconstruía los datos de fábrica (`of_default_build` de `defaultdataset.ovl`); el gancho
`keep_mod_data` (`rules.c`) se lo salta con una versión mod. Prueba teléfono contra Mac (2026-10-20,
`docs/15` §13): red sin cortes; el teléfono baja a 20–25 fps a ratos; Wi-Fi Direct `auto` sigue
creando y deshaciendo su grupo durante todo el partido por router (convendría pararlo).
APK actual: `build/android/pes6port.apk` **`bundle`** (1 713 966 012 B, 22:51, con el arreglo), **sin
instalar**: el teléfono se desconectó de adb. Instalar con `adb install -r` y comprobar.
Ojo en el Mac: los procesos en segundo plano solo avanzan mientras hay una herramienta en curso;
esperar en primer plano (bucle de hasta 10 min).

**Noche del 20 al 21/10 (`docs/29` §5d, `docs/19` §6) — RETOMAR AQUÍ:**
- **Voz de gol:** quitada en todos los idiomas: bancos SAS de `0_text.afs` 8941–8949 en silencio
  (`tools/goal_voice_off.py` → `mods/pech2026/afs/`). `afs_mods.c` lee ahora el directorio entero.
- **Música:** rotación de las canciones del usuario en toda música de menú (`atrac.c`).
- **Menú y controles:**
  - menú inicial nuevo al estilo PS2: Controles, Mano, Resolución y Calidad;
  - esquemas táctiles Clásico, Cruceta, Pro (por defecto: sprint por zona con vibración, botones
    grandes, deslizar ↑ +L y ↓ +R en □ y △) y Pro atajos;
  - los controles táctiles se ocultan con un mando (`Device.java`).
- **Medido:** el juego no usa la magnitud del stick (`PES6_ANALOG`).
- **Pendiente:** que el usuario lo pruebe en el teléfono. Los partidos guionizados se quedan en el
  primer saque (limitación del guion).

**28/10 (docs/32 §7–9, docs/31, docs/11 §10–11):** el partido en el Redmi a 30 fps estables
(optimizaciones de la VFPU, texturas y memoria). Dos teléfonos sin router por Wi-Fi Direct: red sin
cortes; las caídas del Redmi eran su GPU (Adreno 610) a ×3, así que «Auto» limita la resolución
según `GL_RENDERER` (×1 en el Redmi, ×3 en el Moto). APK no depurable (`profileable`). La ventana
usa la zona del notch. Público del partido: `SetSimpleADSR` decodificado como el SPU (antes,
envolvente fija), «suena a barra real» según el usuario. El menú del equipo (tras elegir uniforme)
también toca las canciones del usuario.

**Números rotos en el cartel de la repetición (28–29/10, `docs/13` último apartado):** cada dígito
suelto va en una textura swizzled de 16×16 a 4 bits; el decodificador daba 0 bloques por fila a una
textura de menos de 16 bytes de ancho y la mitad de abajo repetía la de arriba. Arreglado en
`texture_setup`. `PES6_TEX_MISSCHECK=1` avisa de texturas que cambian sin que la caché lo note.

**Plantillas a octubre de 2026 (28–29/10, `docs/33`):** **todas las ligas del juego (124 plazas)**
desde Wikipedia en español: Chile (0–31), Argentina (40–59, 122–131), resto de Sudamérica (60–77),
Brasil (78–97) y Europa (98–121). `tools/wiki_squads.py` baja cada «Plantilla/Plantel/Jugadores» y
normaliza posiciones y países; `tools/roster_update.py` aplica los seis mapas `tools/data/roster_*.json`
en **una sola pasada** desde `DATA.BIN.base` (orden de comandos: `docs/33` §3). Traspasos solo con
edad compatible (§1b); fichas: libres, bajas sobrantes y jugadores sin club (nunca 4500–4783:
leyendas y ML), por dorsal; quedan fuera 183 juveniles. Los 838 nuevos (sin cara de foto) toman piel,
pelo y barba de un compatriota de edad parecida (§1d). Partidos y Liga comprobados en escritorio;
plantilla en `history.txt` `6b4fefabc106658d`. **Falta el teléfono.**

**APK que pide la ISO (29/10, `docs/35`):** `tools/android_build.sh iso` → `pes6port-iso.apk`,
app aparte `com.pes6port.iso`. El menú previo tiene una fila ISO: selector de Android, el EBOOT de la
ISO descifrado en el teléfono (`iso_eboot.c` + `third_party/pspdecrypt`, GPL-3) y comprobado contra
`build/EBOOT.elf`, y la ISO copiada a la app con progreso. El menú va ahora antes de cargar el juego.
Falta probarla en el teléfono. **Escudos (30/10):** con el menú adelantado, `pes6_version_apply`
corría antes de abrir la ISO y los bancos del parche no se aplicaban (`[afs] … not on the disc`);
ahora el menú solo elige y la versión se aplica tras `psp_hle_init`.

**Repo público y APK en Releases (30/10, decisión del usuario, `docs/35` §Publicar):** licencia
GPL-3.0; la APK `iso` firmada con la clave propia (`~/.android/pes6-release.jks`, fuera del repo:
sin ella no hay actualizaciones) se publica en GitHub Releases y cada uno pone su ISO. Sigue sin
publicarse nada del disco (ISO, EBOOT, datos): la `bundle` es solo del usuario.

**GPU a alta resolución (31/10, `docs/32` §10):** en el Redmi a ×3 la GPU pasó de ~29 a ~19 ms por
cuadro y `gpubusy` de 71 % a 47 %, con imagen idéntica: `glClear` real, dibujos opacos sin blending ni
`discard` y shader corto (`g_glx` en `ge_gl.c`, `PES6_GLX=0` los apaga). «Auto» en Adreno 610–619 sube
a ×2. `tools/phone_gpu_run.sh` mide. **Falta:** ×3 jugando de verdad y en red; el guion no perdía
cuadros ni antes. Resolución dinámica y ×2,5 sin hacer.

**GE en su propio hilo (1/11, `docs/32` §11):** en Android, por defecto, listas, vértices, texturas y
todo OpenGL salen del hilo del juego (`ge.c` §6b; `PES6_GE_ASYNC=0` lo apaga, en el Mac se enciende con
`=1`). Una sola cola: mismo cuadro exacto (`10c7cdafb0`). Redmi ×2: hilo del juego ~23,5 → ~11 ms por
cuadro. Lo que toque GL en el host debe ir por `pes6_ge_post`/`pes6_ge_call`. **Falta:** partido real
en red y el Redmi 15C.

**Pedidos de los jugadores (31/10, `docs/19` §7, `docs/25` §2b):** editor para mover y
redimensionar los controles de cualquier esquema (botón Botones; `layout.txt`), esquema Pro + cruceta, Pantalla
Completa/16:9, Cámara Normal/Lejana/Muy lejana (gancho en `camera_build_view`) y pantalla completa
sin barras de Android (`Device.immersive`). Regresión PASS; falta probarlo en el teléfono.

**Interruptor «Liga chilena» (30/10, `docs/29` §5e):** el menú previo ofrece Sí (el parche) / No (el
PES6 original, guardado aparte, con su música y su fondo de menú: `mods/music` y `mods/common` solo
con el parche). Regresión PASS.

**Flow y pantalla Controles (1/11, `docs/36`, `docs/37`, `docs/19` §9) — RETOMAR AQUÍ:** catálogo de
89 acciones desde la Command List del juego. Esquema táctil **Flow** (`CTRL_FLOW`, `runtime/common/flow.c`):
los botones cambian según la jugada, con deslizamientos, toques del pulgar izquierdo y diseño propio.
Medido: R×2 es R2 para el juego, y Low-speed dribbling es R2 sostenido (`input.c` lo genera; docs/37 §8).
El menú previo tiene pantalla **Controles** con esquema visual, texto deslizable y **Editar**.
Instalada en el Redmi la 1.2.2 de prueba, sin publicar. Faltan en pantalla: córner, falta, barrera,
banda, penal y portero.

**60 Hz nativos (1–2/11, `docs/18` §5b, `docs/15` §14) — RETOMAR AQUÍ:**
- **60 Hz:** el paso no es fijo; `docs/18` §5 estaba equivocado. `PES6_SIM60=1` (`env.txt` en Android) corre
  el partido a 60 Hz reales. Jugado por el usuario en el Mac y en el Redmi a ×3 (mediana 59,5 fps) sin notar
  nada raro. Plan: `~/.claude/plans/sleepy-gliding-starfish.md`. Red a 60 Hz en el Mac: partido completo y con
  WiFi simulado, bien. **Falta:** opción en el menú (T8), mezcla 30/60 en red, dos teléfonos, repeticiones y
  HUD medidos, estados `0x18`/`0xFD`/`0x07`, picos de 50–120 ms.
- **Cámara:** el alejamiento depende de la altura del ojo, ya no de fase y saque (`docs/25` §2b).
- **2/11 (commits `92934bf`, `3bada2e`, `9a3a590`):** red con el parche verificada a 30 y a 60 Hz
  (`NET_ARGS` en `net_pair.sh`). Crash con Pantalla «Completa» + 60 Hz: `pro_buttons` corría también en el hilo
  GE y leía un dedo sin `flow`; ahora solo el hilo del juego, que publica `g_pro_lit` (`docs/32` §11b). Tareas
  de vblank: 16 en vez de 4, con aviso. Flow muestra el set de córner desde el pitido hasta el tiro
  (`docs/37` §10; `PES6_FLOW_LOG`, `PES6_FLOW_SIDE`).
- **2/11 noche (sin commit):** fila **Partido 30/60 fps** en el menú previo (`settings.rate`, `pes6_match_rate_60`
  en `rules.c`; `PES6_SIM60` sigue forzándolo). En red, a 60 Hz el protocolo es `P6N6`: una consola a 30 no ve a una
  a 60.
  Táctil: con el arquero con el balón en las manos el stick no pulsa R (lo dejaba a sus pies). Interruptor
  «Correr al borde» en la pantalla Controles (`edge_run`); apagado, R corre y Flow tiene botón Dash (`docs/19` §9b).
  Red a 60 Hz entre dos teléfonos: llega la mitad de los datagramas y el partido va lento si el otro no
  toca la pantalla; avisos ADPF (`docs/32` §12) y columnas `lost`/`recovered` en `PES6_NET_TIMING` (`docs/15` §14b).
  **Prueba con fix5 (2/11, 23:55):** el otro teléfono es un `RBN-NX3` con Android 14, sin ADPF (`hint-`), así que se
  activó el respaldo (`spin+`). Datagramas recibidos: de 22–24/s a 38–50/s, con 0 perdidos y el Redmi a 59,8 fps.
  El otro iba a 44–58 fps mientras Wi-Fi Direct `auto` hacía y deshacía su grupo, y a 59–60 cuando el grupo quedó
  unido. Siguiente: parar ese ciclo durante el partido.
  El usuario siente en el otro teléfono saltos cortos y constantes del balón y los jugadores. **fix6** (`net.c`
  tipo 3 TIMING): cada consola manda siempre sus filas de `PES6_NET_TIMING` al otro lado, ahora con 12 columnas
  (dos jugadores, `TRACK_A`/`TRACK_B`); quien tenga `PES6_NET_TIMING` o `PES6_NET_LOG` las guarda en
  `<io root>/peer_timing.txt`. `tools/net_timing.py` cuenta saltos por minuto en bandas. Referencia limpia
  (dos instancias en el Mac, 30 Hz): un jugador da ~1 salto por minuto de 40 unidades o más. Instalada en el
  Redmi y subida al enlace.
  **Partido con fix6 (3/11, 8,5 min, el usuario en el `RBN-NX3`):** los saltos de jugadores de 40 unidades o más
  son ~10–15 por minuto en los dos teléfonos aun con los dos a ≥58 fps. La referencia del Mac (30 Hz, localhost)
  es ~1. Cuando un teléfono baja de 55 fps, suben de 2,5 a 10 veces en los dos. El balón difiere entre los
  teléfonos en x: mediana 43, p99 725. Esta vez el lento fue el Redmi (mediana 59, 10 % 52; con `spin+`);
  el otro iba a 59,5. Llegadas: 0 perdidas, p90 84 ms. Wi-Fi Direct hizo y deshizo su grupo 15 veces.
  Alineado por la trayectoria del balón: `scratchpad/corr.py` de la sesión, a pasar a `tools/`.
  **Cambios tras esa prueba (sin APK):**
  - Wi-Fi Direct: un partido que empieza por el router deja quieto Wi-Fi Direct hasta que termina
    (`pes6_net_route`, `WifiDirect.hold`). Uno que empieza por Wi-Fi Direct conserva su grupo.
  - El respaldo de CPU (`spin`) solo se activa si Android rechazó los avisos de rendimiento.
  - `PES6_NET_BUFFER=45` por defecto en Android (`=0` lo apaga).
  **Banco en el Mac (`tools/net_bench.sh`, `docs/15` §15):** con `--gpu` dos instancias sostienen 60 fps,
  con movimiento aleatorio y WiFi simulada. En el lado corregido, el juego tal cual da ~106 saltos chicos
  y ~9,5 de 40+ por minuto; con suavizado ×2 a 60 Hz y colchón 45 ms, ~8–18 y ~1,5. Contra la CPU, ~1 por minuto.
  El suavizado es `0x089C4BC8` (el juego lo cambia, 1–4). `net_ease_task` lo duplica a 60 Hz; `PES6_NET_EASE`
  lo fija. `PES6_NET_TIMING` tiene 15 columnas (`follows err_n err_rms`) y se escribe también contra la CPU.
  Falta: APK y probarlo entre teléfonos; el usuario conectará un segundo teléfono con depuración inalámbrica.
  **No compilar APK hasta que el usuario lo pida.**
  **Partidos con fix7 (3/11 noche, Redmi 23129RA5FL + moto g35 5G, el moto siempre local):** red limpia (0 perdidos).
  En el moto los jugadores dan ~1 salto por minuto (como la referencia). El Redmi en red bajaba a 35 fps sin el
  respaldo de CPU: los núcleos se quedan a ~1 GHz mientras el juego espera la red (contra la CPU va bien);
  con `PES6_SPIN=1` en su `env.txt`, 59–60 fps y corrección del juego p90 9 (antes 67–110). Los avisos ADPF no
  bastan en el Redmi. Quedan en su `env.txt`: `PES6_SPIN=1`, `PES6_NET_BUFFER=0`, `PES6_NET_EASE=3` (pruebas).
  Input lag claro en el teléfono que no es local; sin colchón se siente igual. Falta probar con el Redmi de local.
  Un partido se cortó a los ~3 min: dejaron de llegar los datos de juego del moto (sus HELLO sí); causa sin aclarar.
  Flow en red usaba el jugador del otro teléfono y no tenía balón aéreo en defensa: arreglado (`docs/37` §12).
- **Teléfono (adb por WiFi, `adb connect`; puerto por `adb mdns services`):** `PES6-1.2.2-sim60-fix3.apk`
  instalada, `PES6_SIM60` quitado de `env.txt` (los 60 Hz se eligen en el menú). Falta: dos teléfonos a 60, y medir
  los bajones de ~1 s jugando.
  `android_build.sh` escribe `PES6-<versión>.apk`; renombrar al momento. Una APK con firma debug obligaría a desinstalar y borraría ISO y guardado. `tools/net_pair.sh` borra el perfil
  `ULES004764001000`: respaldarlo antes.

**4/11 — rendimiento a 60 Hz y dos fallos de la VFPU (`docs/32` §13, sin commit) — RETOMAR AQUÍ:**
- Origen: el usuario reportó bajones severos con fix8 en el Redmi (60 fps, ×2, Normal). fix8 = fix7 en código; la
  causa del teléfono sin confirmar (falta su `pes6.log`).
- Perfil en el Mac (60 Hz, GE en su hilo, ancho): el hilo del GE iba al ~96 %.
- **Arreglos del recompilador:** saltos VFPU `bv*` nunca tomados (`emit.c` `branch_cond`) y `vhtfm` sin escribir `w`
  (`vfpu.c`, `emit_vmatrix`). Con eso el juego recorta por frustum lo que está fuera de cámara, cosa que antes nunca hacía.
- **Recorte en pantalla ancha:** ganchos `frustum_cull_*` (`rules.c`, `pes6_hooks.h`); `PES6_GAME_CULL=0` lo apaga.
- **GE:** textura del PRIM anterior reutilizada (`PES6_TEX_MEMO=0` la apaga), sin `project()` en GL, matrices
  plegadas en GL (`PES6_GE_FOLD=0`).
- **Medido en el Mac** (recorrido hasta 8@2400): hilo del juego 3,15 → 2,37 s, hilo del GE 6,29 → 3,9 s. Regresión PASS
  con dos capturas del partido regrabadas (slerp). `net_bench` igual que HEAD.
- C regenerado (`build/gen`, `build/gen_ovl`).
- **APK `PES6-1.2.2-sim60-fix9.apk`** (iso, release; SHA-256 `73ef26f7…d897fb`). **Probada por el usuario en el Redmi
  (4/11): a ×2, 60 fps y calidad Normal va fluida todo el partido**, con un solo bajón corto y aislado. Sin `pes6.log` de esa
  partida (no había adb). Hipótesis: carga en el primer uso:
  - caras (`faces.c` `face_of`): una lectura de archivo por jugador **la primera vez que se dibuja, a cualquier distancia**,
    en el **hilo del juego** (gancho `model_render`); casi todas en la salida de los equipos, y luego con cada cambio;
  - texturas de reemplazo (`tr_lookup`, `ge.c`, hilo del GE): lee y decodifica el `.pam` y lo sube a la GPU.
  La temperatura no encaja: limitar por calor baja los fps de forma sostenida, no en un pico. Falta ×3.
- **Prueba del bajón lista (`tools/phone_dip_test.sh`, sin probar aún con el teléfono; probada con un `adb` falso y logs
  sintéticos y reales viejos).** Cuando el usuario llegue, con el Redmi por adb inalámbrico:
  ```bash
  tools/phone_dip_test.sh
  ```
  Hace, en orden:
  1. Busca el teléfono. Sin dispositivo, intenta `adb connect` con lo que anuncie `adb mdns services`; si no lo encuentra,
     explica qué hacer en el teléfono (Depuración inalámbrica, `adb pair`, `adb connect`) y sale con código 2.
     Con dos teléfonos pide `ANDROID_SERIAL`.
  2. Elige `com.pes6port.iso` (la fix9) o, si no está, `com.pes6port`.
  3. **Antes de abrir la app** se trae el `pes6.log` de la sesión anterior y lo analiza (`antes_pes6.log`,
     `antes_informe.txt`). Si la app estaba abierta, la cierra después de traer el log.
  4. Guarda el `env.txt` del teléfono (`env.txt.orig`) y le añade `PES6_SLOW_LOG=1` y `PES6_FACE_LOG=1` (cada cara leída).
  5. Le dice al usuario qué hacer: abrir la app y jugar un partido a 60 fps / ×2 / Normal.
  6. Vigila cada 15 s los fps del log y la temperatura (`dumpsys thermalservice` → `thermal.tsv`). Termina con Enter,
     Ctrl-C o al cerrarse la app.
  7. Se trae el log, imprime y guarda `informe.txt` (`tools/dip_report.py`) y devuelve el `env.txt` original
     (`KEEP_ENV=1` lo deja).
  El informe da, por cada cuadro de más de 40 ms, en qué se fue el tiempo (juego / espera al GE / presentar / sistema). Marca
  con ★ los que coinciden con un gol y su repetición (del gol a `restart after the goal`), con una parada (del pitido a la
  siguiente jugada) o con la salida de los equipos (antes del saque), o los que llegan justo después de leer caras. También
  da la temperatura de cada ventana y los fps del tercio más frío frente al más caliente.
  Resultados en `build/phone_dip/<fecha>/` (`latest`). Por partes: `prep`, `watch`, `report`, `restore`;
  `analyze <pes6.log> [thermal.tsv]` analiza un log que ya esté en el Mac.
- **Prueba hecha (4/11 noche, `build/phone_dip/20261104-212132/`):** partido de ~6,5 min reales contra la CPU, 60 Hz,
  **a ×3** (`settings.txt` `res=3`, 1440×816; también la sesión de las 14:52 era ×3, así que el «×2» de la fix9 no está
  confirmado). Mediana 59,9 fps, 13 cuadros de más de 40 ms, 12 con contexto:
  - salida de los equipos (6, hasta 211 ms): las 22 caras leídas de golpe en el hilo del juego, más texturas en el GE;
  - descanso y final (5, de 41 a 78 ms, hilo del juego): justo al pararse el partido (`paused: quiet`), no jugando;
  - un cambio (46 ms, una cara).
  El único bajón jugando: una ventana a 50,8 fps (≈6:12), sin cuadros de más de 42 ms y con el GE al 41–42 %, en un centro
  al área. Coincide con el pico del sensor más caliente (63–64 °C) y Android en estado térmico 0. Con un solo caso no se
  separa el calor de la carga de la jugada. Temperatura frente a fps en todo el partido: sin relación (59,2 frente a 59,4).
- **Prioridad del usuario (4/11):** ese bajón jugando, hacia el minuto 70 del reloj del partido: unos 5 s a pocos fps. A 60 Hz
  nativos el juego avanza un paso por cuadro, así que el juego entero va más lento. Lo que dice el log de ese momento:
  - dos ventanas seguidas: 57,5 fps (peor cuadro 32 ms) y 50,8 fps (peor 42 ms);
  - el GE al 42 % (normal ~31 %) y el juego esperándolo 2,7–3,8 ms por cuadro (normal ~1,5);
  - el único `[slow]`: 43 ms = juego 22,5 + sistema 20 (el hilo sin correr).
  Muchos cuadros apenas atrasados, no un tirón. **Pista:** el `env.txt` del Redmi tenía `PES6_SPIN=1`, que quedó de las
  pruebas en red: núcleos ocupados entre cuadros también contra la CPU («cores kept busy: on»), lo que el 3/11 solo lo
  calentaba. HyperOS (`mi_thermald`) recorta la CPU sin mover el estado térmico de Android.
- **Script ampliado para esa prueba:**
  - `watch` muestrea en el teléfono, cada ~1,3 s, la frecuencia de cada clúster y su techo (`scaling_max_freq`, legible sin
    root), además de las temperaturas de CPU, GPU y piel (`freq.txt`). La frecuencia de la GPU no se puede leer.
  - El informe marca las ventanas con bajón en las que el techo bajó.
  - `NO_SPIN=1` quita `PES6_SPIN` del `env.txt` de la prueba (`report` devuelve el original).
  - Probado con el muestreo en el Redmi real y con un `adb` falso.
  Siguiente prueba (partido entero, ×3 como juega el usuario):
  ```bash
  NO_SPIN=1 tools/phone_dip_test.sh
  ```
  Si con el techo bajado coincide el bajón, es calor. Si no hay bajón sin `PES6_SPIN`, el spin era la causa: quitarlo de
  su `env.txt` para jugar contra la CPU.
- **Segundo partido (4/11, 22:31, `build/phone_dip/20261104-2232-spin/`):** jugado sin el script, así que con
  `PES6_SPIN=1` y sin muestreo de frecuencia. ×3, 60 Hz, ~6:50 reales. **Sin bajón jugando:** la peor
  ventana en juego da 59,3 fps, y lo demás es el arranque, el descanso y el final. El GE llegó al 45 % con el peor cuadro
  en 17 ms, así que el 42 % del bajón anterior no basta para explicarlo. Lo distinto de aquel momento eran los 20 ms de
  «sistema» (el hilo sin correr). El spin no causa el bajón por sí solo: aparece a veces y es probable que venga del
  sistema (calor de HyperOS u otra tarea). Sigue faltando el muestreo de frecuencia en un partido con bajón.
  `dip_report.py`: un tiempo negativo impreso sin
  signo (`present blocked 18446744073709.5`, `main.c`) cuenta como 0.

**6/11 — ¿online por internet? (`docs/15` §16, sin commit) — RETOMAR AQUÍ:** el usuario preguntó cuánto cuesta un
modo online con servidor y salas. Estimación dada: servidor de 5–10 USD/mes; 3–4 semanas si el modo WIRELESS aguanta
la latencia; si no, más 2–3 meses de *rollback* (`docs/27`).
- **Bot para los bancos:** `runtime/desktop/bot.c` (`PES6_BOT`, solo escritorio): pasa, tira, presiona y cambia de
  jugador según la jugada, como pidió el usuario. `BOT=1 tools/net_bench.sh …`.
- **Medido con dos bots, colchón 45:** hasta 50 ms por tramo, el partido se ve igual que en la WiFi de casa (~37
  saltos chicos y ~3–4 grandes por minuto). A 80 ms, ~105 y ~19; con colchón 90, ~60 y ~7,5.
- **Siguiente (necesita al usuario y dos teléfonos en redes distintas):**
  1. Tailscale en los dos.
  2. `PES6_NET_PEERS=<IP Tailscale del otro>:27600` en el `env.txt` de cada uno.
  3. Jugar y medir con `PES6_NET_TIMING`.

  Falta juzgar jugando el retardo de los controles.
- **Primer intento hecho (`docs/15` §16b):** Redmi por 4G y moto por WiFi, por Tailscale. El moto quedó con la fix9.
  - Se conectaron y jugaron ~35 s con la red como en casa.
  - Después, ~15 s sin datos en los dos sentidos: fue el camino, no la app, que siguió a 59 fps. El juego se desconectó.
  - **Segundo y tercer partido (`docs/15` §16c):**
    - Con el Redmi (4G) de anfitrión, la subida del 4G se atoraba (cola de 5–25 s) y el juego se trababa.
    - Con el moto (WiFi) de anfitrión: 7 min limpios, 0 pérdidas, p99 67 ms y saltos como contra la CPU.
    - El anfitrión sube ~230 kbit/s y el otro ~90.
    - Online viable si el anfitrión es el de mejor subida; comprimir el estado ayudaría.
  - **fix10 (`docs/15` §17, pedido del usuario: que un 4G pueda ser anfitrión):** en `net.c`:
    - informes del receptor (tipo 4);
    - repetición `auto`: 0 en limpio y 0 al ver una cola;
    - colchón `auto`, entre 8 y 60 ms;
    - las filas de medición solo con registro activado;
    - subida de prueba `PES6_NET_RATE`.

    Con bots, el anfitrión en 4G simulado pasa de 283 a 117 kbit/s y de 1 829 paquetes perdidos a 0. Regresión PASS.
    fix10 probada (Redmi por 4G de anfitrión): sin atascos, 101 perdidos (antes ~1 900). Pero el colchón quedó en
    40–54 ms por el escalonado de un cuadro.
    **fix11** (`docs/15` §17b): hora de llegada del kernel (`SO_TIMESTAMP`); colchón de 8 ms en el banco limpio.
    **fix12** (`docs/15` §17c), instalada en los dos: registra los kbit/s que sube cada lado. El anfitrión de la red
    puede ser el local, no el que acepta, así que las pruebas del 4G de anfitrión no son seguras. Falta: un partido con
    el Redmi local y otro con el Redmi visitante.
  - Los `env.txt` siguen con `PES6_NET_PEERS`. Los originales están en `build/net_tailscale/`: devolverlos al terminar.

**6/11 — antes de la versión final (pedidos del usuario):** (1) menú previo en el idioma del teléfono: **hecho, sin
commit** (`docs/19` §10, `lang.h`; inglés salvo teléfono en español). Las pruebas de red pendientes siguen en `docs/15` §17c. Beta publicada: GitHub Release `v1.2.2-beta` (fix12).

**7/11 — PES6 plus con parches (`docs/38`, sin commit) — RETOMAR AQUÍ:** decisión del usuario: la base deja de ser
«solo el parche chileno»; es un PES6 «plus» con un sistema de parches para que cada uno arme los suyos. **Nada de
Konami en el APK ni en el repo:** el importador solo mueve lo que el usuario ya tiene.
- **Formato:** `mods/<id>/mod.json` (`format`, `id`, `name`, `author`, `version`, `description`, `base` = ULES00476,
  `replaces`) sobre el layout de siempre; reglas de validación en `docs/38` §2.2.
  `version.txt` sigue valiendo.
- **Código:** `runtime/common/patch.c|h` (lista, importador de zip con o sin `mod.json` y de `.afs`), pantalla **Parches** en el menú previo (`launcher.c`, botón a la izquierda de Jugar: lista
  con autor, versión, tamaño y activo; Importar; Borrar con doble pulsación),
  Android con el selector de `IsoPicker` y el import en un hilo; `PES6_PRODUCT_VERSION` vacío por defecto (sin
  interruptor «Liga chilena»). `runtime/desktop/build/pes6patch` = el mismo importador en el Mac.
- `PATCHES=` elige los parches preinstalados (por defecto `pech2026`).
- **Problemas de fondo (`docs/38` §0):** las `.afs` de PC/PS2 (cabecera `AFS\0`) no sirven en la PSP y se rechazan;
  de un parche de PC solo valen las piezas con conversor (option file, escudos, caras; hoy en Python). Kitserver no se
  puede importar sin un gancho de equipaciones por equipo (los hashes dependen del option file). No se agrandan
  miembros de `.afs`. Guardados cifrados de PSP: rechazados. PECH 2026 dentro del APK: lo decide el usuario.
- **Verificado:** `tools/patch_test.sh` 30/30; en el juego, una `.afs` importada se aplica; regresión PASS 9/9; Android compila (`-fsyntax-only`), **sin APK ni prueba en el teléfono**.
- **Option file de PC en la app (7/11, `docs/38` §8, `runtime/common/pcof.c`):** el importador convierte
  `KONAMI-WIN32PES6OPT` (suelto, en un zip a lo bruto o en `save/` de un zip con `mod.json`) sobre el guardado del
  Original del jugador. Sus sumas de control se validan. La salida es idéntica byte a byte a `tools/pcof_to_psp.py`
  (`tools/patch_test.sh` 45/45, con un option file armado por `pes6_pcof.py`: no hay uno real en el Mac). Al actualizar
  un parche se conserva el historial de plantillas.

**8/11 — online por internet con servidor de salas (`docs/41`, sin commit) — RETOMAR AQUÍ:** pedido del usuario: servidor
para las salas y partidos P2P, cambio de anfitrión en el segundo tiempo; el usuario pagará el servidor (barato, da igual dónde).
- `server/p6lobby.py` (Python sin dependencias, UDP 27700; salas fijas y propias con clave, presentación de pares, reenvío solo
  si no hay camino directo; `server/test_p6lobby.py` 9/9; `server/README.md` + `p6lobby.service`).
- Cliente `runtime/common/online.c` en el mismo socket del juego (`net.c`: `pes6_net_tap`, `idle_read`, `set_online`):
  PUNCH/PONG cada segundo, RELAY a los 6 s sin camino directo. Página **Online** del menú previo (`launcher.c` página 3;
  nombre en `settings.txt` `net_name`, servidor `lobby`). APK: `PES6_LOBBY_SERVER=host:puerto tools/android_build.sh iso`.
- **Cambio de anfitrión: lo hace el juego solo** (`docs/41` §3, hallado en el código el 8/11). Manda el estado la consola
  con `0x08A8167C` = 1: en el primer tiempo la del equipo local, en el segundo la del visitante (netlib elige un master
  nuevo al terminar el periodo 0, comando `0x12/1`). Visto con dos bots (`[net] master:` en el log) y en un partido real Mac (WiFi) contra Redmi (4G compartido), directo.
  `swap_task` (otro bit, estaba mal) se quitó. Servidor real: Vultr, nombre `pes6chileandroid.duckdns.org` (`server/deploy.sh`, `server/README.md`); APK `PES6-1.3.0-beta.apk` (release; beta del online).
- Probado en el Mac: dos instancias se encuentran por el servidor y juegan, directo y por reenvío (`NET_LOBBY=127.0.0.1:27700
  [NET_RELAY=1] NET_BOT=1 tools/net_pair.sh`, con las pulsaciones de `net_bench.sh`); regresión PASS. Falta: un partido por reenvío
  entre redes reales (dos 4G).

**10/11 — partidos entre 30 y 60 fps (`docs/15` §18, sin commit):** pedido del usuario. Las dos velocidades usan el protocolo
`P6N7` (`PES6_NET_MAGIC`, `net.h`; las APK anteriores con `P6N3`/`P6N6` no se ven con las nuevas). Cada consola manda su
velocidad en CAPS (tipo 7). El rival es el del último desafío aceptado (`opponent_is`), y la partida se juega a la más baja
de las dos. `rules.c` (`rate_task`) solo cambia de velocidad sin `game.ovl` cargado: nunca a mitad de partido.
`pes6_match_at_60` es ahora la velocidad efectiva, y el deseo del menú es `pes6_match_wants_60()`. Servidor: `rate=` en
HELLO y un 8.º campo en `member=` (13/13 pruebas), **sin desplegar**. La página Online muestra la velocidad de cada uno.
Probado en el Mac con bots y WiFi simulada (`NET_A_SIM60`/`NET_B_SIM60`): negociado se ve como un 30 contra 30, también por
el servidor local. Falta: APK y dos teléfonos.

**10/11 — factibilidad del rollback (`docs/27` §4–§10, sin commit):** pedido del usuario, solo estudio. Sonda
`PES6_RB=dirty|replay` (`runtime/desktop/rbprobe.c`; toolkit: `psp_threadman_snapshot/restore`, `psp_display_counters`,
`psp_sas_state`). Medido en el Mac:
- ~375 KB de RAM sucia por paso; 1,6 MB en todo el partido;
- re-simular un paso cuesta 0,73 ms sin dibujar, y el partido en sí es el ~30 % de eso;
- rebobinar y re-simular 256 cuadros deja el partido idéntico bit a bit; solo difiere el sonido;
- el tiempo real cambia la duración de las paradas, así que hace falta un reloj virtual de paso fijo.

Veredicto con teléfonos estimados (sin adb): viable en el Redmi a 30 Hz (~100 ms); a 60 Hz el Moto llega justo
(~33 ms) y el Redmi no (~17 ms) salvo que la re-simulación se salte el dibujo (~50 ms).

**11/11 — re-simular sin dibujar (`docs/27` §11, commit al terminar):** gancho `frame_callbacks_run` (`pes6_hooks.h`).
`PES6_RB_SKIPDRAW=1|2` y `PES6_RB_TAIL` en la sonda. **`=2`:** salta 9 callbacks de dibujo y cambia `render_pass_sky` por
`sky_lite`, que solo copia `+0x2C → +0x30` en los objetos de `render_draw_list(1|2)` (el partido lee `+0x30`).
- **Verificado:** partido idéntico en 40 de 40 comprobaciones (30 y 60 Hz, ventanas tempranas y tardías, encadenadas).
- **Tienen que correr:** `render_pass_shadows` (matriz de mundo y esqueleto de cada modelo; el partido lee los dos), los
  efectos, `layer2d_update`, `shadows_frame`, la cámara y `charas_render_prepare`.
- **Ahorro:** el paso queda en ×0,48–0,64 a 60 Hz (antes ×0,76–0,85). Moto a 60 Hz: 4 cuadros. Redmi a 60 Hz: 1,9
  estimados, o sea 1, y 2 solo en la mejor ventana.
- **Herramientas de búsqueda:** `PES6_RB_UNDO`/`_KEEP`/`_WHO`/`_PASSDIFF`.

**15/11 — medir el rollback en el Redmi (`docs/27` §12) — RETOMAR AQUÍ:** la sonda corre en Android y la APK de
prueba `build/android/PES6-1.3.0-rb1.apk` (iso, release, misma firma) está compilada, **sin instalar**. Falta solo
correrlo con el teléfono. **Pasos para el usuario:**
1. En el Redmi Note 13 (no el 15C): misma WiFi que el Mac, y en Ajustes > Ajustes adicionales > Opciones de
   desarrollador, activar **Depuración inalámbrica**.
2. En el Mac, desde la carpeta del proyecto, un solo comando:
   ```bash
   tools/phone_rollback.sh
   ```
3. Dejar el teléfono desbloqueado, con la pantalla encendida y sin tocarlo, unos 8 minutos. La app se abre sola y
   juega dos partidos guionizados, uno a 30 y otro a 60 Hz.

Si el Mac no ve el teléfono, el script dice qué hacer (vincular con código, `adb connect`) y termina. Al final
imprime los tres números: cuánto cuesta un paso, cuánto cuesta guardar y reponer el estado, y cuántos cuadros de
rollback caben a 30 y a 60 Hz. Instala la APK de la sonda si el teléfono tiene otra, y devuelve el `env.txt`.
Resultados en `build/phone_rb/latest/`.
**Medido (15/11, `docs/27` §12):** en el Redmi a 60 Hz el paso normal cuesta 3,8 ms y el re-simulado 2,3 ms;
guardar y reponer, ~0,26 ms. Caben **4 cuadros** a 60 Hz (~67 ms) y 6 pasos a 30 Hz (~200 ms): el doble de lo
estimado. **Pero a 60 Hz la re-simulación diverge en 3 de 4 ventanas**, cuando a 30 Hz no. Sospecha sin comprobar:
el reloj real del teléfono. Siguiente: la sonda con el reloj virtual en las dos pasadas.
**Arreglado (15/11, `docs/27` §12.1):** eran tres causas. (1) El reloj real: la sonda corre en reloj virtual desde la
foto. (2) Estado de las reglas de 60 Hz fuera de la RAM (`g_power_carry` y la historia de R en `rules.c`): ahora va en la
foto con `pes6_rules_state()`. (3) `ball_shadow_update` tiene que correr. Resultado: idéntico en 20 de 20 en el Mac y en
4 de 4 a 60 Hz en el Redmi, donde caben 3 cuadros a 60 Hz (~50 ms) y 6 pasos a 30 Hz. APK `PES6-1.3.0-rb3.apk` instalada
en el Redmi. Regla: todo estado del anfitrión que el partido lea tiene que ir en la foto.

**15/11 noche — siguiente sesión: dos teléfonos por el servidor, el Redmi por WiFi y el moto por 4G — RETOMAR AQUÍ:**
- El Redmi Note 13 (`f75f9fb3`) tiene la `PES6-1.3.0-rb3.apk` (código de `b872267`, servidor `pes6chileandroid.duckdns.org:27700`,
  protocolo `P6N7`). La sonda solo actúa con `PES6_RB` en `env.txt`, y no está, así que juega normal. Su `env.txt`:
  `PES6_NET_LOG PES6_FPS_LOG PES6_SLOW_LOG PES6_NET_TIMING PES6_SPIN=1 PES6_WIFI_DIRECT=off PES6_NET_PEER_TIMING=0`.
- **El moto necesita una APK con `P6N7`** (la rb3 o una 1.3.0 nueva); con la fix9 o la beta 1.3.0 publicada no ve al Redmi.
  Misma firma: `adb install -r` sin desinstalar. El servidor no tiene desplegado `rate=` (§10/11): la velocidad se negocia igual
  entre las consolas.
- Mac contra Redmi por el servidor (hoy, `build/phone_rb/manual/`): partido limpio con la ventana del Mac a la vista; con la
  ventana tapada el Mac bajó a 10–20 % de velocidad (App Nap de macOS, deducido; arreglo ofrecido, sin hacer).
- Tras cada partido: traer `pes6.log`, `net_timing.txt` y `peer_timing.txt` de cada teléfono y pasar `tools/net_timing.py`.
- Sin `git push` (pedido del usuario). `.mcp.json`, `tools/claude-bridge/` y `docs/43` son del puente DSH y no se commitean aquí.

**15/11 — el disparo (`docs/42`, sin commit):** la potencia (`registro+0x4D`, 0x80 llena) sube una cantidad fija por
paso con □ pulsado, así que a 60 Hz un toque de 133 ms daba potencia llena (0x80) en vez de la mitad (0x40, la PSP). Ganchos
`shot_charge_queued` y `chara_act_04_FB_shoot` + `shot_power_scaled` en `rules.c`: a 60 Hz la subida va a la mitad;
`PES6_SHOT_FILL=k` la escala a cualquier velocidad. A 30 Hz la barra es la de la PSP (~230 ms a llena). Regresión PASS. Falta
decidir con el usuario la velocidad de la barra a 30 Hz y probar en el teléfono.
Revisión de todo lo que cambia a 60 Hz (`docs/42` §4): además del tiro, la misma carga por paso en ○, córner, tiro
libre y saque de banda (`setpiece_charge`, `throw_in_charge`) y la ventana de R×2 = R2 (`chara_command_from_pad_r2`, 16
pasos), arreglados en `rules.c`; `settle` de Flow escalado; el bot juega al mismo ritmo real a 60. Sin aclarar: paradas más
cortas (fase 4.14, estado 0xFD), la IA sin balón corre más, golpeos con la misma potencia.
Aclarado después (`docs/42` §5): 33 fundidos con velocidad fija (gancho `screen_fade`, por dirección de retorno; la imagen
de game.ovl empieza en carga + 0x80), arreglados; la IA y los golpeos son iguales (`PES6_SHOT_LOG=1`); quedan ~27 lecturas de
la predicción del balón con índice fijo (el receptor llega 67 ms tarde) y esperas cortas sin escalar en 0xFD.

**Infraestructura genérica que queda (iteraciones 33–35):**
- **Reemplazo de texturas en el GE** (`runtime/common/ge.c` §3b): nombre = hash de los texels,
  `mods/<mod>/textures/<hash>.pam`, `PES6_TEX_DUMP=dir` para volcar.
- **Versiones del juego** (`docs/17-versiones.md`): cada mod con `mods/<id>/version.txt` es una
  versión con guardado propio (`PES6_SAVEDATA`: `<raíz>/versions/<id>/SAVEDATA`, sembrado desde
  `save/`) y solo sus texturas (`PES6_MOD`). Hay un menú al estilo del de PES6
  (`runtime/common/launcher.c` + `version.c`), que solo aparece si hay más de una versión; hoy
  solo existe Original, así que no sale. `PES6_VERSION=<id>` lo salta. La APK `mods`/`bundle`
  copia las versiones a `<files>/mods`, las actualiza por SHA-1 y borra lo que una APK nueva ya
  no lleva.
- **Red:** WifiLock de baja latencia mientras hay grupo ad hoc y medición de esperas en `net.c`
  (`[net] PdpRecv … waited N ms` en `pes6.log`; `docs/15` §9). Falta que el usuario lo pruebe con
  dos teléfonos.

**Red, iteración 36 (`docs/15` §10–11):** cada datagrama repite los 2 anteriores (descarte por
secuencia; 10 % de pérdida simulada sin esperas ≥16 ms) y DSCP de voz; protocolo `P6N2`
(incompatible con APKs anteriores). **Wi-Fi Direct** en Android (`runtime/android/java/`,
`PES6_WIFI_DIRECT=auto|host|join|off`): grupo creado en un teléfono; **falta probar con dos**.

**Música propia (iteración 36, `docs/11` §8):** título y menú = pista 14 de `0_sound.afs` (la demo
de inactividad usa otras). `tools/music_replace.py <pista> <canción> [--chance P | --add]` crea
`mods/music/track<NNN>_….pcm` y `atrac.c` la reproduce en lugar de esa pista (la APK
`mods`/`bundle` la lleva). Hoy: cinco canciones del usuario en la 14, una al azar
(misma probabilidad) cada vez que empieza; la original ya no suena. **Sin demo** al dejar quietos
el menú o el título: `menu_idle_step` y `attract_cycle_step` a 0 por defecto (`docs/25` §2).
Fondo del menú propio: `tools/menu_background.py` → `mods/common/` (se carga con toda versión).
**Cuelgue en Liga arreglado** (2026-10-20, `docs/11` §9): las voces SAS que terminaban su muestra
dejaban la envolvente arriba y el driver de sonido las daba por ocupadas; al quinto partido seguido
la carga esperaba una voz libre para siempre. El negro de ~100 s en el descanso lo causaba el ajuste del reloj de la prueba; con el reloj normal dura unos segundos (`docs/29` §4).

**Menú previo y ajustes (iteración 37, `docs/19-menu-ajustes.md`):** antes del juego, un panel en inglés,
nítido (dibujado a la resolución de la pantalla) con motor (escritorio), control táctil
(stick/d-pad), correr en el borde del stick (si no, R grande), mano (derecha/izquierda) y un botón
**Play** (única forma de arrancar). Resolución interna automática, sin suavizado. Ajustes en `settings.txt` (`runtime/common/settings.c`); menú en
`launcher.c`. Mandos XInput: por posición, gatillos = L/R; en Android se leen ya sticks, cruceta y
gatillos. `PES6_INPUT` o `PES6_MENU=0` lo saltan. Teclado en pantalla del juego = diálogo de
Android (`runtime/common/osk.c`, `TextPrompt.java`).

**Rendimiento (iteración 35, `docs/18-rendimiento.md`):** el código generado usa **`-O1` por
defecto** (`PES6_GEN_OPT`, con `-fwrapv -fno-strict-aliasing`). Las capturas son idénticas a las
de `-O0`, la CPU baja a la mitad y el build tarda ~3 min. **Redmi: 28–30 fps en el partido (antes
~20), hilo del juego al 65 % de un núcleo.** `PES6_UNLIMITED=1` quita el límite de tiempo real
de la ventana. **60 fps:** evaluado (`docs/18` §5); la lógica es de paso fijo de 1/30 s y la vía
viable es interpolar cuadros. **Aparcado por decisión del usuario.**

**Icono de la app:** `tools/app_icon.py` a partir de `mods/app_icon/icon.*` (del usuario,
no versionado). Desde el 30/10 es un icono completo («6 PES» dorado, `icon.png`); el script lo
detecta por las esquinas negras y lo encaja en los 72 dp visibles sobre sí mismo difuminado. El logo
anterior quedó como `old_logo.jpeg`. Pendiente de la próxima APK, que también limpiará del teléfono el mod retirado.

**Camino a la v1.0** (acordado con el usuario): (1) ~~guardado~~ y ~~pausa/reanudación~~;
(2) jugar un partido entero y barrer los modos (Master League, Liga, Copa, Entrenamiento,
Editar, Opciones; selecciones nacionales en Select Team) arreglando lo que falle; (3) meter
los datos del juego sin `adb` (selector de ISO o APK "todo en uno"); (4) iluminación y niebla,
texto mal compuesto visto en el teléfono; (5) margen de CPU (`-O0`); (6) audio fino; (7) pulido
(ajuste de controles, vibración, mando, icono).

**Comandos rápidos (Fase 2):**
```bash
# 1. recompilar ELF + overlays a C y compilar el host  (¡las semillas extra son obligatorias!)
cmake -S third_party/psprecomp -B third_party/psprecomp/build && cmake --build third_party/psprecomp/build -j
python3 tools/names/build_names.py     # nombres legibles para el C generado (docs/20 §3)
ALLEGREX_NAMES=tools/names/pes6_eboot.txt ALLEGREX_SEEDS=build/seeds_ghidra_ppsspp.txt \
  ./third_party/psprecomp/build/tools/allegrexrecomp/allegrexrecomp emit build/EBOOT.elf build/gen pes6
python3 tools/ovl_recomp.py            # build/overlays/*.ovl -> build/gen_ovl/  (--only x.ovl,y.ovl)
cmake -S runtime/desktop -B runtime/desktop/build && cmake --build runtime/desktop/build -j   # ~1 min

# 2. ejecutar (watchdog). Disc = data/pes6.iso (los ficheros de disc0: salen de la ISO)
./runtime/desktop/build/pes6 build/EBOOT.elf --seconds 10
./runtime/desktop/build/pes6 build/EBOOT.elf --window     # jugar: ventana SDL2, teclado/mando, tiempo real
./runtime/desktop/build/pes6 build/EBOOT.elf --window --gpu   # lo mismo, rasterizando en la GPU
#    al terminar imprime: pila de escenas, vblanks, I/O, GE, hilos y por qué esperan
#    tools/ref_match.sh [--window]       guion de referencia hasta el partido (ver docs/11 §4)
#    PES6_INPUT="400:cross,4@630:down:4" input guionizado; tiempos: vblank, rN (lecturas de mando) o E@F (frame F de la escena E)
#    PES6_CAPTURE_AT="350,4@700" PES6_CAPTURE_PREFIX=shot   capturas en esos instantes
#    PES6_STOP_AT=8@1300            termina en ese instante (determinista; el host varía de velocidad)
#    PES6_AUDIO_DUMP=prefijo        vuelca el audio de cada canal a prefijo_chN.wav
#    PES6_GE_THREADS=N              hilos del rasterizador (1 = serie; por defecto nº de núcleos)
#    PES6_OVERLAY_LOG=1             traza carga/descarga de overlays
#    PES6_PEEK=08a10a50,08a1095c    vuelca memoria del guest en el informe final
#    PES6_GE_DEBUG_AT=8000          (con PES6_GE_DEBUG) empieza a describir en ese vblank
#    PES6_GE_DEBUG=N[,skip]         describe N primitivas GE;  PES6_GE_TEXDUMP=dir  vuelca texturas
#    PES6_CAPTURE=fb.ppm            vuelca el framebuffer;  PES6_DUMP_RAM=ram.bin  vuelca la RAM de usuario
#    PSP_HLE_TRACE=sceIo,Sema       traza de llamadas de firmware (`*` = todas)
#    build con traza de funciones:  cmake -S runtime/desktop -B runtime/desktop/build-trace -DPES6_TRACE=ON
```

**Índice de docs:** `docs/00-spike0.md` (extract→decrypt), `01-recon-ghidra.md` (Ghidra+NIDs),
`02-binary-map.md` (ELF/arranque/imports/overlays), `03-scenes.md` (escenas+input),
`04-assets.md` (ISO/`over.afs`/`MWo3`), `05-overlays.md` (gestor de overlays/recursos),
`06-phase2-bringup.md` (**Fase 2: host, parches, iteraciones 1–4 y 6, bloqueador actual**),
`07-bringup-iter5.md` (iteración 5: fall-through del emitter, ISO en HLE, `ALLEGREX_SEEDS`),
`08-overlays-ge-vfpu.md` (iteración 7: overlays recompilados, GE propio, VFPU con prefijos),
`09-menu-umd-atrac.md` (**iteraciones 8–9: menú navegable, `umd0:` por bloques, `sceAtrac`,
skinning, `vhtfm`/`vqmul`, guion de referencia hasta el partido renderizado**),
`10-window-realtime-perf.md` (**iteraciones 11–12: ventana SDL2, input real, tiempo real,
rendimiento, vídeo de la intro**),
`11-audio.md` (iteraciones 13–14: sceAudio, ATRAC3plus, salida SDL, guiones relativos a escena),
`12-match-feedback.md` (**iteración 15: fps del partido, recorte near, fallo del emisor con
`jalr` que dejaba viva la pantalla de formación),
`13-gpu-renderer.md` (iteración 18: rasterizado por GPU),
`14-android.md` (**iteración 19: APK, primer arranque en un teléfono real**),
`15-multiplayer-plan.md` (multijugador WiFi), `16-liga-chilena.md` (liga chilena, primer intento: iteraciones 32–33), `17-versiones.md` (menú de versión, mods y guardados por versión), `18-rendimiento.md` (optimización del código generado), `19-menu-ajustes.md` (menú previo, ajustes, mandos), `20-mantenimiento.md` (regresión, direcciones, nombres, toolkit), `21-partido-estructuras.md` (jugadores, tablas y globales del partido, vistos en RAM), `22-arquitectura.md` (**mapa del juego**: arranque, escenas, overlays, partido), `23-liga-datos.md` (bloque de datos de Liga/ML, punto de partida), `25-manipulacion.md` (**dónde tocar para cambiar el juego**: parámetros, reglas, mapa Y→Z), `26-capas.md` (**las capas del port** y qué se puede tocar), `27-rollback.md` (netcode por entradas: investigación), `28-parches-pech.md` (parches PECH a versiones), `29-pes6chile27.md` (**el producto**: solo el parche, nombre, APK), `30-aspecto-jugadores.md` (pelo, piel y barba de los jugadores), `31-pantalla-ancha.md` (el partido a lo ancho del teléfono), `33-plantillas.md` (plantillas al día desde Wikipedia), `34-progreso-plantillas-28-10.md` (progreso de la sesión del 28/10: Primera B, Argentina y estado de las plantillas), `35-apk-iso.md` (APK que pide la ISO en el menú y descifra el EBOOT), `36-controles.md` (**catálogo de controles** desde la Command List del juego: 89 acciones clasificadas y borrador de esquema nuevo), `37-esquema-flow.md` (esquema táctil Flow, implementado; §8: mediciones y pendientes), `38-parches.md` (**parches**: `mod.json`, importador, pantalla Parches), `41-online.md` (**online por internet**: servidor de salas, P2P, cambio de anfitrión), `43-puente-claude-dsh.md` (**puente Claude Code ⇄ DSH**: plugin `tools/claude-bridge/`, herramientas `claude_*` y MCP `dsh_*`, jerarquía Claude lead). Pantalla Controles del menú previo: `docs/19` §9.

**Mantenimiento (iteración 38, `docs/20-mantenimiento.md`):** `tools/regress.sh` = batería de
regresión (capturas deterministas por MD5 contra `tools/regress/expected.txt`; pasarla tras tocar
emisor/GE/HLE). Direcciones del juego solo en `runtime/common/pes6_addrs.h`. Nombres de funciones
en `tools/names/curated.txt` (→ `ALLEGREX_NAMES`). **El toolkit vive en `third_party/psprecomp`**
(ya no `vendor/` + parche). GE frente a PPSSPP (`docs/20` §9, `tools/ppsspp_compare.py`): menú
principal 24,2 dB y Player Settings 22,2 dB, la misma imagen salvo bordes (filtrado/escala) y lo animado.

**Nombres en bloque (iteración 39, `docs/20` §5):** REA no abre Allegrex en macOS; se usa Ghidra
directamente. Los 23 overlays están importados en `build/ghidra_proj`
(`tools/ghidra/import_overlays.sh`); `tools/names/scan_all.sh` propone nombres con evidencia
(hilos, callbacks, envoltorios, y el **sistema de tareas** `task_create` de los menús) y los
pasa al C del EBOOT y de los overlays (`tools/names/ovl/`). game.ovl no usa tareas: lo siguiente
es nombrar su API hacia el EBOOT (animación ya empezada en `curated.txt`). Estructuras del partido
(jugadores en `0x08A2BDD0`, posición en el objeto `+0x1E0`; **balón en `*0x089C43F4`, posición `+0x10`**;
posesión en `0x08A2F618/F64C/F667`): `docs/21`.

**Decompilación completa (iteración 40, 2026-10-16, `docs/20` §6, `docs/21`) — RETOMAR AQUÍ:**
el usuario pidió «decompilar el juego por completo» y trabajar de forma continua (sin `/loop`).
- **Todo el código en C legible:** `tools/names/export_decomp.sh` → `build/decomp/<prog>/` (19 193
  funciones, 0 fallos; ~230 truncadas por Ghidra). Reexportar tras añadir nombres.
- **Nombres por capas** (`build_names.py`): curated > `events.txt` (perfil por evento,
  `fnprof_events.py`) > `scenes.txt` (`scene_only.py`) > `parts.txt` (`derive_parts.py`:
  pertenencia por llamadas, tablas de punteros y overlays que conviven). Orden para regenerar:
  todo junto con **`tools/names/refresh.sh --code`** (fusiona, escenas, eventos, partes, C, build y
  regresión: PASS 9/9). Cifras: **11 152 de 19 193 con nombre (58 %)**; ~1 500 con significado propio,
  el resto de pertenencia (`_part_`, `_only_`).
- **Herramientas nuevas:** `PES6_SAMPLE` (muestreo por frame, `sample_stats.py`), `PES6_FNPROF`
  (build de traza: frames y escenas por función), `tools/tour.sh MODO` (entra en un modo del menú),
  `tools/ghidra/ApplyNames.py|ExportDecomp.py|ExportPtrTables.py`, `decomp_xnames.py`.
- **Hallazgos (docs/21):** estados de acción (tabla con evidencia), códigos de toque, subfases,
  silbato/gol/fuera de juego/árbitro (`referee_frame`), situaciones (0 = porteros, `keeper_frame` y
  sus estados 0x8x), ficha del jugador (26 atributos en `+0x6A`, nombre en `+0x148`), **marcador**
  (`*0x090B1110` + equipo·0x2F4 + 8), colisiones con postes y banderines, zlib 1.1.4 y newlib.
- **Barrido de modos** (tours en los 8 modos, ~11 000 vblanks cada uno): sin errores.
- **Red:** `net.c` ya no cambia la dirección del compañero en cada paquete (`docs/15`, último apartado); falta probarlo con dos teléfonos.
- **Siguiente:** datos de Liga/ML (`*0x08C16080`, ~630 KB; accesores `0x08893000–0x088A6000`), más
  nombres con significado en game.ovl (motores grandes `0x08E14660`, `0x08F12D90`), textos de
  menú por banco de recursos (`res_get_data`), funciones truncadas por Ghidra.

**Rendimiento, nivel 2 (2026-10-17, `docs/18` §7):** `LOADCLUT` solo marca la paleta como
cambiada si cambian los bytes (CPU del hilo del juego −2,2 %, cuadro idéntico); `GE_STAGE` +
`-DPES6_GE_PROFILE` y `tools/perf_profile.sh` para perfilar por etapas. Siguientes palancas,
por peso: especializar la VFPU en el emisor (15–21 %), vértices y skinning al shader (7,6 %),
comprobación de texturas con protección de escritura (8,9 %). Pendiente: APK con `PSP_MEM_FAST`
probada en el teléfono. En WIRELESS el juego rechaza nombres cortos («MAC» no, «MACBOOK» sí).

**Código entendible y maniobrable (iteración 42, 2026-10-17) — RETOMAR AQUÍ:** objetivo del usuario:
«que el código se entienda, se pueda maniobrar, manipular y mejorar». Cinco fases (A–E):
- **A, nombres** (`docs/20` §7): `name_stats.py` mide; `dossier.py` da la ficha de una función.
  Con significado: 705 → **1 391**; camino crítico (≥ 50 % de frames por programa en el guion de
  referencia) sin significado: 460 → **0**. libgu por comandos GE, stubs de firmware por NID
  (`imports.txt`), cámara, render, UI 2D, sonido, HUD, reloj del partido, predicados de saque.
- **B, tipos** (`docs/20` §8): `runtime/common/pes6_types.h` (structs con offsets comprobados) →
  `pes6_game.h` (accesores), Ghidra
  (`ApplyTypes.py`: 52 824 accesos con nombre de campo en game.ovl) y el emisor
  (`ALLEGREX_DATA_NAMES`: `[charas[3].state]` en 14 720 loads/stores). Globales: `tools/names/data.txt`.
- **C, maniobrar** (`docs/25`): parámetros en `runtime/common/pes6_tuning.h`
  (`run_acceleration`, `run_deceleration`, `ball_gravity`, `clock_ticks_per_second`; el emisor los
  cablea con `ALLEGREX_TUNABLES`, valores en `tuning.txt`/`PES6_TUNE`) y funciones sustituibles en
  `pes6_hooks.h` + `rules.c` (`ALLEGREX_HOOKS`; reglas `no_offside`, `no_fouls` con
  `rules.txt`/`PES6_RULES`). Pruebas: `tools/tuning_demo.sh`.
- **D, capas** (`docs/26`, `runtime/README.md`): `tools/check_layers.sh` comprueba las fronteras.
- **E, rendimiento**: `docs/18` §6 (memoria directa) y §7 (coste del GE por etapas: la paleta
  recalculada en cada carga era el coste; la caché de listas tiene un techo de 3,6 % y no se hizo).
Regresión PASS tras cada fase. Orden para regenerar todo: `tools/names/refresh.sh --code`.

**Red inestable (iteración 43, 2026-10-19, `docs/15` §13) — RETOMAR AQUÍ:** el juego sincroniza por
tiempo (no espera al otro); la red irregular se ve como correcciones del movimiento. En el Mac:
`PES6_NET_LAG` simula WiFi, `PES6_NET_SLOW` un host lento, `PES6_NET_TIMING`/`PES6_NET_DUMP` +
`tools/net_timing.py` miden; `PES6_NET_BUFFER=45` devuelve la suavidad del anfitrión a la de sin
retraso (p90 18 % → 9 %). Protocolo `P6N3`. **Falta: probar con dos teléfonos** (el usuario
consigue el segundo); después, mods de código cargables (pedido del usuario). Idea a futuro: lockstep/rollback por entradas, investigado en `docs/27-rollback.md` (sin implementar).

**11/12 — Kitserver por `uni/` (docs/38 §2, docs/45):** el fork pasa a usar el nombre de Kitserver
(`uni/`) para las equipaciones, no `kits/`. `patch.c|h`: `PATCH_UNI` (`"uni"` en `replaces`), `check_uni`
(exige `uni/map.txt`, solo PNG y texto) y un zip «a lo bruto» con `uni/`, `GDB/uni/` o
`kitserver/GDB/uni/` se instala como `mods/<id>/uni/`; el resto del GDB se rechaza con su motivo.
`kits.c` ya lo dibujaba. Probado con zips sintéticos; `tools/patch_test.sh` sin correr aquí (no hay
`data/pes6.iso` ni `mods/` en esta copia).

**Parches PECH (2026-10-19, `docs/28`):** a petición del usuario (liga chilena del año que quiera, varias temporadas). El option file de PES6 PC se descifra (`tools/pes6_pcof.py`) y se pasa al guardado de la PSP (`tools/pcof_to_psp.py`: bloques 3–8 a −336, nombres de liga); `tools/league_version.sh` arma la versión. **PECH 2026 hecho y jugado en desktop** (`mods/pech2026/`).
Escudos: bancos `.flg` del disco sustituidos (`mods/<id>/afs/`, `afs_mods.c`, `tools/pes6_flg.py`,
`tools/pech_crests.py`). Colores de equipación: `tools/pech_look.py`. Equipaciones HD:
`tools/pech_kits.py` sobre `tools/kit_dumps.sh` (partidos por parejas con 0, 1 y 3 pulsaciones en
Strip Selection; `docs/28` §3.4): **722 texturas: 1.ª y 2.ª de campo de las 121 plazas con
imágenes en PECH y porteros de 113**. **Caras** (`docs/28` §5): 4 020 de PECH (`tools/pech_faces.py`) sobre la
textura de cara 32×64 que la PSP construye por jugador; `runtime/common/faces.c` sabe qué jugador se
dibuja por el gancho `model_render` (`pes6_hooks.h`) y el GE la cambia (`pes6_ge_set_tex_swap`).
La APK `mods`/`bundle` lleva la versión entera (1,7 GB con `bundle`); **falta probarla en el
teléfono**. Fuera por ahora: mallas de cabeza y pelo de PC.

**Herramientas propias:** `tools/ghidra/ghidra.sh|DecompileAt|DecompileMany|Xrefs|ImportPpssppSym`
(`PES6_PROGRAM=select.ovl|select1.ovl` apunta a un overlay importado; ver `docs/09` §4),
`tools/afs_overlays.py`, `tools/ppsspp_ws.py`, `tools/ref_match.sh`, `tools/regress.sh`. El toolkit con nuestros
cambios está en `third_party/psprecomp` (`UPSTREAM.md`; el antiguo parche es `PES6PORT-CHANGES.patch`).

---

## 1. Qué es PES6PORT

Port **nativo** de PES6 (PSP) a **Android**, tallado por **recompilación estática + runtime HLE**.
**NO es un emulador**: el MIPS Allegrex del juego se traduce AOT a C (`allegrexrecomp emit`)
y ese C se compila a ARM64 nativo. Solo se "emula" (reimplementa en C) la superficie de
firmware (`sceKernel*`, `sceGu*`, `sceCtrl*`…) y el rasterizador GE.

- **Backbone:** fork de [`sp00nznet/psprecomp`](https://github.com/sp00nznet/psprecomp) (MIT).
- **Método:** agentic, incremental; **PPSSPP es oráculo** (proceso externo, nunca enlazado).
- **Vertical slice objetivo:** menú principal navegable + partido 1v1 controlable.
- **Orden:** desktop (macOS) primero → Android después.

## 2. Reglas de trabajo

- Un paso verificable por iteración; nada se acepta sin evidencia/comparación con el oráculo.
- **No commitear** salvo que el usuario lo pida (rama `master`; los commits existentes los pidió el
  usuario).
- `data/`, `build/`, `vendor/`, `keys/` están **git-ignored** (binarios, deps, artefactos).
- Skills útiles: `incremental-implementation`, `debugging-and-error-recovery`,
  `test-driven-development`.
- Trabajar **solo con la copia propia** del juego; no versionar binarios/assets de PES6.

## 3. Entorno (macOS 26.6.2, arm64)

| Necesita | Estado |
|---|---|
| cmake 4.3.2, clang 17, git 2.53, node 24, python3 3.13.9 (Anaconda), brew | en PATH |
| JDK 21 (Ghidra) | `/opt/homebrew/opt/openjdk@21` |
| JDK del sistema | 17 (Zulu) / 25 (brew); **Ghidra debe usar 21 vía `JAVA_HOME`** |
| Ghidra 12.1.3 | `vendor/ghidra` |
| ghidra-allegrex v21.4 | `vendor/ghidra/Ghidra/Extensions/ghidra-allegrex` |
| psp-ghidra-scripts | `vendor/psp-ghidra-scripts` |
| psprecomp (backbone) | `third_party/psprecomp` (en el repo, con nuestros cambios; docs/20 §4) |
| pspdecrypt | `vendor/pspdecrypt` (compilado) |
| PPSSPP 1.20.4 | `/Applications/PPSSPPSDL.app` |
| PyGhidra 3.1.0 venv | `build/pyghidra_venv` |

## 4. Layout real del repo

```
PES6PORT/
├─ AGENTS.md              ← este archivo
├─ PLAN.md                ← plan por fases (Spike 0 marcado como hecho)
├─ README.md
├─ .gitignore             ← ignora data/ build/ vendor/ keys/ y binarios juego
├─ docs/
│  ├─ 00-spike0.md        ← Fase A+B: extract→decrypt→verificación (gate)
│  ├─ 01-recon-ghidra.md  ← Fase C: Ghidra+NIDs+decompilador (gotchas, workflow)
│  ├─ 02-binary-map.md    ← Fase 1: layout ELF, arranque, imports, overlays, API interna
│  ├─ 03-scenes.md        ← Fase 1: pila de escenas/menús, dispatcher, input
│  ├─ 04-assets.md        ← Fase 1: ISO, contenedor .afs, overlays "MWo3"
│  ├─ 05-overlays.md      ← Fase 1/2: gestor de overlays/recursos (14 regiones, 38 recursos)
│  ├─ 06-phase2-bringup.md← Fase 2: ELF→C→ejecutable desktop (host, parches, resultado)
│  └─ 07-bringup-iter5.md ← Fase 2, iteración 5 (emitter fall-through, ISO en HLE, seeds)
├─ tools/ghidra/          ← scripts propios (versionados)
│  ├─ ghidra.sh               (helper: postScript headless contra el proyecto PES6)
│  ├─ SonyPSPResolveNIDs.py   (port py3 del de pspdev; resuelve NIDs)
│  ├─ ExportFunctions.py      (dump address<TAB>name → txt)
│  ├─ DecompileAt.py          (decompila la función de una dirección; crea la fn si falta)
│  ├─ DecompileMany.py        (decompila N direcciones en una pasada)
│  ├─ Xrefs.py                (referencias a una dirección)
│  ├─ ImportPpssppSym.py      (port py3: importa un .sym de PPSSPP como labels)
│  └─ ppsspp_niddb.xml        (2183 NIDs, para el resolver)
├─ tools/afs_overlays.py  ← extrae los 36 overlays "MWo3" de over.afs
├─ tools/ppsspp_ws.py     ← cliente WebSocket del remote debugger de PPSSPP (leer memoria/vigilar)
├─ third_party/psprecomp/  ← el toolkit (recompilador + HLE runtime) con nuestros cambios
├─ data/       [git-ignored]  pes6.iso, extracted/PSP_GAME_SYSDIR_*
├─ build/      [git-ignored]  EBOOT.elf, ghidra_proj/, *.log, pyghidra_venv/, decomp_entry.c, ghidra_symbols.txt
├─ vendor/     [git-ignored]  psprecomp, pspdecrypt, ghidra, psp-ghidra-scripts
├─ runtime/desktop/     ← host desktop (C) que enlaza el C recompilado + psprecomp runtime
└─ keys/       [vacío]        (no se necesitó: pspdecrypt trae claves KIRK embebidas)
```

ISO: `data/pes6.iso` (1.248.329.728 B). La copia idéntica de la raíz del repo se borró el 1/11
para liberar espacio.

## 5. Estado: Spike 0 COMPLETO (gate superado)

Datos clave del binario (módulo **`we10psp`**, "Winning Eleven 10 PSP"):
- DISC_ID `ULES00476`; PSP_SYSTEM_VER 2.81.
- `build/EBOOT.elf`: ELF32 MIPS LE (exec), base **`0x08804000`**, entry **`0x089943DC`**,
  `elf size` 1.914.920 B. `.text` = `0x08804000` + 1.657.356 B.
- `allegrexrecomp cover`: **99.99%** decodificado, 0 huecos, 36 VFPU (0.01%).
- `allegrexrecomp funcs`: **14.590** funciones, 85.8% alcanzado, **164 imports** de firmware
  en 28 librerías (top: ThreadManForUser 31, sceMpeg 24, sceSasCore 21, sceUtility 17,
  IoFileMgrForUser 17, sceGe_user 11).
- **Ghidra**: 5618 funciones, **235 símbolos nombrados** (NIDs resueltos), decompilador
  operativo (`module_start` decompilado a C legible). Ver `docs/01-recon-ghidra.md`.

### Gotchas críticos (no repetir errores)

1. **`allegrexrecomp decrypt` está incompleto** (fase 2b `~PSP` tag→CMD1 sin implementar).
   Usar **`pspdecrypt`** (John-K, GPL, proceso externo). Las claves KIRK vienen embebidas
   en pspdecrypt → **no hace falta keyfile propio**.
2. `allegrexrecomp extract <iso> <match> <outdir>` **requiere que `outdir` exista** de antemano,
   si no reporta `failed to extract` + `nothing matched` (confuso).
3. Extraer `PSP_GAME` copiaría ~1.2 GB de `.afs`. Solo se extrajo `SYSDIR` (lo mínimo para el ELF).
4. **El ZIP oficial de Ghidra 12.1.3 NO trae decompilador nativo para macOS** (`Decompiler/os/`
   solo tiene linux/win). Hay que compilarlo: `cd vendor/ghidra/support/gradle && ./gradlew buildNatives`.
5. **Ghidra 12 usa PyGhidra (Python 3)**, no Jython. Los scripts de psp-ghidra-scripts son
   Python 2 → se portó a `tools/ghidra/SonyPSPResolveNIDs.py` (prints, `//`, `str(e)`,
   quitar import `objectiveC`, `applyData`→`Listing.createData`, `createDwords(int(...))`).
6. Headless con PyGhidra: no usar `support/analyzeHeadless` directo; usar el launcher pyghidra.
7. El tag de cifrado `~PSP` está en offset **`0xD0`** (no `0x130`).

## 5b. Estado: Fase 1 (reconocimiento) — EN CURSO (2026-10-12)

Ya documentado (ver `docs/02-binary-map.md`, `03-scenes.md`, `04-assets.md`):

- **Compilador real:** `MW MIPS C Compiler (2.4.1.01)` (Metrowerks/CodeWarrior, **no GCC**).
- **Arranque:** `module_start`(`0x089943DC`) → hilo `user_main`(`0x089944B0`) → `FUN_08804000`
  (`0x08804000`, MAIN) → bucle de frame.
- **Máquina de escenas:** dispatcher `FUN_08825790` sobre `DAT_089ECF88`; **pila de escenas** de
  pares `(estado, frame)` de 8 B en `DAT_089ECF88 + i*8`; transición vía `FUN_08825AD8(i,v)`.
  Tabla de estados → handlers en `docs/03-scenes.md` §2 (boot→title→menús→partido).
- **Input:** punto **único** `FUN_08994E68` → `sceCtrlReadBufferPositive` (llamado solo por
  `FUN_08824FE8`). Tabla de botones en `docs/03-scenes.md` §3.
- **`over.afs` = 36 overlays de CÓDIGO `MWo3`** (Metrowerks Overlay v3), extraídos a
  `build/overlays/` con `tools/afs_overlays.py`. Header `MWo3`: `+0x04 id, +0x08 load_addr,
  +0x0C code, +0x10 data, +0x14 bss, +0x20 name, +0x80 image`. **Implica**: el port debe
  cargar/recompilar también los overlays (no solo el ELF). `game.ovl`=3.4 MB, `edit`, `masterleague`,
  `leaguecup`, `formation`, `training_*`, `select`, `netlib`… (inventario completo en `docs/04-assets.md`).
- **`.afs` = arrays de slots de 0x8000**; slot 0 = directorio (B-tree por decodificar).
- **Nuevos helpers:** `tools/ghidra/ghidra.sh`, `DecompileMany.py`, `Xrefs.py`,
  `ImportPpssppSym.py` (import headless de `.sym`), `tools/afs_overlays.py`.

### Pendiente inmediato de Fase 1
1. **Oráculo PPSSPP** HECHO (2026-10-12): `build/pes6.sym` (6616 entradas; 314 nombres)
   exportado con *Debug → Save .sym File* e importado con
   `./tools/ghidra/ghidra.sh ImportPpssppSym.py build/pes6.sym 0`. PPSSPP nombra el SDK
   estático (libc, `sceVfpuMatrix4*`, vectores VFPU `v*`, `sceGu*` embebidos), no el juego.
   Nota: PPSSPP 1.20.4 en macOS guarda el .sym donde le digas; no se localizó su config.
1b. **Oráculo en vivo (remote debugger WS)** HECHO: `tools/ppsspp_ws.py` (`ws://127.0.0.1:<port>/debugger`;
   PPSSPP bindea puerto efímero → `lsof -p <pid>`; eventos JSON `memory.read`). Escenas
   **confirmadas en vivo** (ver `docs/03-scenes.md` §2.2): `4`=menú(hub), `6`=Editar,
   `7`=Master League, `8`=Partido, `14`=Entrenamiento. Overlays cargan en su `MWo3.load_addr`.
2. **Parser `MWo3` + loader de overlays**: gestor identificado y **tablas de runtime leídas en vivo**
   (`_DAT_08A07DF4=14` regiones, `_DAT_08A07DFC=38` recursos; `docs/05-overlays.md`). Los overlays
   se **copian a su `load_addr`** (región) y **no se reubican** (solo BSS + constructores). El
   `file_id` (`0x00040000|id`) resuelve contra `over.afs`. **No bloquea el port**: el loader es
   código recompilable que hace su propio parseo y solo usa `sceIo*` (HLE = servir `over.afs`).
3. **Transición menú → partido**: localizada. `4`(menú) → `5`(carga) → `8`(Partido);
   Entrenamiento → `14`; Master League → `7`; Editar → `6`. Carga vía `FUN_08879E40(id)`.

## 5c. Estado: Fase 2 (bring-up desktop) — ARRANCADA (2026-10-13)

Ver `docs/06-phase2-bringup.md`. Ya se recompila y **ejecuta**:

- `allegrexrecomp emit build/EBOOT.elf build/gen pes6` → `build/gen/` (42 MB C, 34k funciones).
- Host en `runtime/desktop/` (carga ELF → RAM emulada, init HLE, `module_start` con watchdog).
- Build: `cmake -S runtime/desktop -B runtime/desktop/build && cmake --build ... -j`.
- **Resultado (10 s):** `module_start → user_main → main` corren; SysMem asigna; llega al **GE**
  y envía display lists (solo setup, arg 0); **0 dispatch misses** (34582 fns registradas);
  6 accesos malos; **se bloquea en `sceKernelWaitSema`** (threading run-to-completion).
- Parches propios al toolkit (emitter label-range, extent=.text, seeds por inmediatos) en
  `tools/psprecomp-pes6.patch` (vendor/ es git-ignored → reaplicar con `git apply`).
- **Iteración 2:** HLE de display/`sceUmd*`/`sceIoDevctl`/InterruptManager añadido → **cero
  llamadas de firmware sin implementar** en el camino (`test_hle`: 126 NIDs OK). El bloqueo se
  localizó con `-DPES6_TRACE=ON`: el juego **hace spin en `sceKernelWaitSema`** (ciclo de 4 fns
  `0880CDC8→0882ABFC→0882CAA8→08998BBC`) esperando otro hilo.
- **Iteración 3 (2026-10-13):** **scheduler cooperativo de hilos** (`ucontext`; pila de host +
  `psp_cpu` por hilo; `psp_threadman_run()` tras `module_start`) + **I/O async** (`sceIo*Async`
  emulados como síncronos; el juego toma el fd del **resultado** de `WaitAsync` tras `OpenAsync`)
  + **dispositivo `disc0:` = ISO crudo** (el juego parsea ISO9660) + HLE `sceUtility*`/
  `sceKernelSetAlarm` + fix `sceIoGetstat`. Todos los NIDs OK (`test_hle`: 139; `ctest`: 10/10).
  Ahora el juego **abre el ISO, lee y parsea assets**, crea más hilos, y **crashea por recursión
  infinita** en un ciclo VFPU (`0x0880D7A4..D7DC`) al cargar assets. Diagnóstico posible con
  `-DPES6_TRACE=ON` + `sigaltstack` (el host reporta la traza en el crash).
- **Iteración 4 (2026-10-13, solo host):** (a) `-foptimize-sibling-calls` — un bucle que discovery
  partió en 8 funciones contiguas (`0x0880D7A4..D7DC`, memzero desenrollado con jump-table en
  `.data`) se compilaba como recursión mutua → desbordaba la pila; el flag la convierte en bucle.
  (b) `$k0`/`$k1` = página scratch (`0x087F0000`): el arranque hace `sw $s5,4($k0)` (kernel bajo
  en PSP); con `$k0=0` escribía en addr 4 (no mapeada). Eliminó el primer acceso malo. Ahora el
  juego pasa el bucle pero **acumula ~1M accesos malos** (memzero con **count inválido**) → SIGSEGV.

- **Iteración 5 (2026-10-13):** ver `docs/07-bringup-iter5.md` — fall-through perdido en el
  emitter (652 sitios; `malloc` devolvía `0x30`), ISO9660 en HLE, firmware faltante,
  `ALLEGREX_SEEDS`. Terminó en SIGSEGV dentro de `__sceSasCore`.
- **Iteración 6 (2026-10-13):** ese SIGSEGV era **desbordamiento de la pila del host**: un
  bucle guest partido en varios cuerpos se compilaba como recursión C y la pila host (contigua a
  la RAM guest) la pisaba. Arreglo de raíz en el **emisor** (`PSP_TAIL` = `musttail`, cuerpos
  `void(void)`, `psp_dispatch_tail`) + pilas host con página de guarda. Después, en cadena:
  reloj virtual + alarmas, `SleepThread/WakeupThread`, copia de args en `StartThread`, **entrega
  de callbacks** (el UMD callback arranca el cargador), paths `sce_lbn0x…_size0x…`,
  **LBN en `sceIoGetstat.st_private[0]`**, `FBP` relativo a VRAM. Detalle y tabla en `docs/06` §7.
  Resultado: boot completo, `bootset.ovl` cargado, salto a `0x08D18E68` (overlay sin recompilar).

### Siguiente de Fase 2/3
1. **Overlays (bloqueador)**: `emit` de cada `.ovl` (base = `load_addr`, prefijo de símbolos por
   overlay) + registro en dispatch al cargarse (hook en `sceKernelIcacheInvalidateAll`). Empezar
   por `bootset.ovl`. Ver `docs/06` §7b.
2. **GE 2D** (Fase 3): el rasterizador upstream es mínimo (sin texturas/blend/formatos 16 bpp).
3. **VFPU** pendiente: `vrot`, `vcrsp`, `vcmov`, `vf2id`, `vscl`.
4. Ventana/input reales (SDL) y pacing en tiempo real.

## 6. Comandos de reproducción (copiar/pegar)

### 6.1 Backbone (gate b) — ya hecho
```bash
cd third_party/psprecomp
cmake -S . -B build && cmake --build build -j
ctest --test-dir build      # 10/10 OK
```

### 6.2 Extraer + descifrar (Fase B) — ya hecho
```bash
cp "Pro Evolution Soccer 6 (Europe) (En,Fr,De,Es,It).iso" data/pes6.iso
AR=./third_party/psprecomp/build/tools/allegrexrecomp/allegrexrecomp
$AR info data/pes6.iso              # ULES00476, we10psp
mkdir -p data/extracted
$AR extract data/pes6.iso SYSDIR data/extracted
./vendor/pspdecrypt/pspdecrypt data/extracted/PSP_GAME_SYSDIR_EBOOT.BIN -o build/EBOOT.elf
$AR cover build/EBOOT.elf
```

### 6.3 Ghidra headless (Fase C) — ya hecho
```bash
export JAVA_HOME=/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home
GHIDRA_ABS="$(pwd)/vendor/ghidra"
PY="build/pyghidra_venv/bin/python -m pyghidra.ghidra_launch --install-dir $GHIDRA_ABS ghidra.app.util.headless.AnalyzeHeadless"

# import + analyse + NID resolution (una pasada)
$PY build/ghidra_proj PES6 -import build/EBOOT.elf -overwrite \
    -scriptPath tools/ghidra -postScript SonyPSPResolveNIDs.py -analysisTimeoutPerFile 3600

# exportar símbolos
$PY build/ghidra_proj PES6 -process EBOOT.elf \
    -scriptPath tools/ghidra -postScript ExportFunctions.py "$(pwd)/build/ghidra_symbols.txt"

# decompilar una función
$PY build/ghidra_proj PES6 -process EBOOT.elf \
    -scriptPath tools/ghidra -postScript DecompileAt.py 089943DC "$(pwd)/build/decomp_entry.c"
```

Reconstruir el venv PyGhidra si hace falta:
```bash
python3 -m venv build/pyghidra_venv
build/pyghidra_venv/bin/python -m pip install --no-index \
  -f vendor/ghidra/Ghidra/Features/PyGhidra/pypkg/dist pyghidra
```

Recompilar el decompilador nativo (si se re-extrae Ghidra):
```bash
cd vendor/ghidra/support/gradle
JAVA_HOME=/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home ./gradlew buildNatives
```

### 6.4 Fase 2 — recompilar y ejecutar (bring-up desktop) — ya hecho
```bash
# reaplicar parches al toolkit (vendor/ es git-ignored)
# (reconstruir el toolkit si hace falta)
cmake -S third_party/psprecomp -B third_party/psprecomp/build && cmake --build third_party/psprecomp/build -j

# emitir C del ELF y compilar el host (ALLEGREX_SEEDS: una dirección hex de función por línea;
# build/seeds_ghidra_ppsspp.txt = funciones de Ghidra + .sym de PPSSPP; sin él faltan entries de hilo)
ALLEGREX_SEEDS=build/seeds_ghidra_ppsspp.txt \
  ./third_party/psprecomp/build/tools/allegrexrecomp/allegrexrecomp emit build/EBOOT.elf build/gen pes6
cmake -S runtime/desktop -B runtime/desktop/build && cmake --build runtime/desktop/build -j

# ejecutar (watchdog; disc = data/pes6.iso; build/disc/… solo como fallback sin ISO)
./runtime/desktop/build/pes6 build/EBOOT.elf --seconds 10
#   instrumentar crashes/loops (directorio aparte para no recompilar 42 MB cada vez):
cmake -S runtime/desktop -B runtime/desktop/build-trace -DPES6_TRACE=ON && cmake --build runtime/desktop/build-trace -j
#   el toolkit se edita directamente en third_party/psprecomp (versionado)

# extraer overlays "MWo3" de over.afs (para la fase de overlays)
python3 tools/afs_overlays.py data/pes6.iso build/overlays
```

### 6.5 Oráculo PPSSPP en vivo (escenas/memoria)
```bash
# activar "Allow remote debugger" en PPSSPP; el puerto es efímero:
lsof -nP -iTCP -sTCP:LISTEN | grep PPSSPP     # p.ej. 53766
python3 tools/ppsspp_ws.py --port <PORT> read 089ecf88 16     # pila de escenas
python3 tools/ppsspp_ws.py --port <PORT> watch 089ecf88 4     # registrar cambios de estado
```

## 7. Cómo seguir

**Fase 1 (reconocimiento) prácticamente completa** — ver §5b y `docs/02–05`.
**Fase 2 (bring-up desktop) para el ELF** — ver §0 (snapshot), §5c y `docs/06`. Orden sugerido:

1. **Overlays (bloqueador actual):** recompilar `build/overlays/*.ovl` y registrarlos al cargarse
   (`docs/06` §7b, `docs/05-overlays.md`). Primer objetivo: que `0x08D18E68` (`bootset.ovl`) ejecute.
2. **GE 2D** (Fase 3) para dibujar title/menú; comparar capturas (`PES6_CAPTURE`) con PPSSPP.
3. **VFPU** pendiente (`vrot`, `vcrsp`, `vcmov`, `vf2id`, `vscl`).
4. Ventana + input (SDL) en desktop; después Fase 4 (NDK/Android).

**Método que funciona (no repetir errores):** ante un acceso malo, `lldb` con breakpoint en
`bad_access` y comparar `sp` del host con `psp_mem.ram`; ante un stall, mirar el volcado de hilos
del informe final y `PSP_HLE_TRACE`. Medir antes de teorizar.

Herramientas para consultar estructura del código: usar el **knowledge graph** (codebase-memory
MCP) sobre `third_party/psprecomp` cuando se navegue el toolkit. Para preguntas de RE concretas, los
helpers de `tools/ghidra/` (decompilar/xrefs) contra el proyecto Ghidra `build/ghidra_proj`.

## Notas de cada release (pedido del usuario, 9/12)

Cada publicación lista las mejoras de esa versión. El workflow App Release las saca de los **asuntos de
los commits** desde la release anterior (omite los que empiezan por `CI:` o `docs`). Escribe cada asunto
en español y entendible para quien juega.

## Versiones: alfa, beta y estable (actualizado 01/01/2027)

- Canales: **alfa** (APK de prueba manual, sin release ni tag; solo nombre `-alfa` en la APK y artifact de la corrida de Actions), **beta** (pre-release publicada) y **estable**.
- El canal alfa no entra en beta ni en la numeración de releases: alpha `1.1.111-alfa` no cuenta; al pasar a beta toma el mismo número (`v1.1.111-beta`) si no hubo releases entre medias. La app no ofrece canal alfa en Actualizar; `Updater.java` ordena alfa < beta < estable y `newest()` ignora tags alfa.
- Numeración desde la última estable: estable 1.1.0 → betas `1.1.1-beta`, `1.1.2-beta`… (tag, APK y app). Alfa usa el mismo número base que la próxima beta/estable y se descarga manualmente del artifact de App Release (`publicar` se ignora en alfa; nunca crea release).
- La **estable** toma el número de la última beta sin `-beta`; si hubo cambios desde ella, suma uno.
- En la app, Actualizar pregunta Estable o Beta solo la primera vez; luego, en Datos > Canal de actualización.
- Se lanza con App Release (`tipo` = alfa, beta o estable), solo cuando el usuario lo pida.

## Estadios de PS2 nativos (15/12)

- `runtime/common/ps2stad.c|h` lee el paquete de estadio de PS2 (texturas PS2 8/4 bits y
  modelos VIF de estadio) y lo convierte en memoria a `stad1_main.bin` de PSP usando la
  plantilla nativa 9583; `stadiums.c` lo usa para mods en formato PS2 y para los 8 estadios
  PS2 que trae el `0_text.afs` de PSP (`PS2 28 Kanji Dome` … `PS2 35 Ayase-Nakano`).
- Herramienta: `tools/ps2/ps2stad.c` (compilar con `runtime/common/ps2stad.c -lz -lm`).
  Verificado con `0_text.afs` PSP/PS2 reales: geometría (triángulos, cajas, área, giro)
  idéntica a la conversión Python de referencia. Detalle en `docs/54-estadios-ps2.md`.
- Pendiente: otros 28 estadios de la ISO PS2 (lectura directa del ISO/0_text.afs de PS2),
  clima noche/lluvia/nieve en el selector y probar en el teléfono.

## Menú Datos > Conversión (15/12, noche)

- `runtime/common/assetconv.c|h`: trabajos por pasos con progreso para caras/pelos PC,
  balones PC y los 36 estadios PS2 (lee `0_text.afs` o ISO PS2; tabla de grupos de
  `SLES_543.62` en `0x398F00 & 0xFFFF`; plantilla 9583 de la ISO de PSP vía
  `PES6_DISC_ISO`). Salida de estadios en `<salida>/stadiums/PS2 NN Nombre/1_day_fine/`.
- `launcher.c|h`: en Datos, una sola fila **Conversión** (sustituye a Caras de PC y
  Balones de PC) abre la pantalla con selector de tipo, entrada/salida con navegador de
  carpetas nativo, botón Convertir y barra de progreso. `docs/55-menu-conversion.md`.
- Nou Camp (`PS2 02 Catalonia Stadium`, entrada PS2 7609) convertido y dejado en
  `/storage/emulated/0/PES6Recomp/mods/stadiums/PS2 02 Catalonia Stadium/1_day_fine/stad1_main.bin`
  (303 104 B) para la prueba.

## Estadios PS2 directos de la ISO (15/12, noche)

- `stadiums.c` detecta la ISO/`0_text.afs` PS2 (`PES6_PS2_ISO` o `/storage/emulated/0/ROMs/ps2`)
  y lista los 36 estadios (`PS2 00`…`35`); `serve()` lee el grupo de la ISO y convierte en memoria
  a `9583` con template del disco PSP (sin archivos convertidos en `mods/stadiums`). Respaldo: los
  8 del `0_text.afs` de PSP. Nou Camp (grupo 7601/modelo 7609) verificado idéntico al convertido
  (SHA-256 `2288e74c701987f8181bd3a8930568d2c6f8c661cb2c61ee9e397bcf4ae874af`).
- La conversion completa de 36 desde ISO tarda unos 33 s en el teléfono; 35/36 caben en memoria
  (falla `PS2 27 Nangsoh Stadium`). El archivo convertido de prueba se retiró de `mods/stadiums`.

## Fase 0 assets nativos P6PAK (15/12, noche)

- Nuevo formato nativo `P6PAK` (`runtime/common/p6pak.c|h`, `docs/56-formato-p6pak.md`):
  indice propio + P6M2 (malla con secciones/materiales) + P6TX (textura indexada); lectura
  con CRC y validacion; el runtime no lee AFS/VIF de PS2.
- Importador `tools/ps2/p6_import.py` (AFS/ISO PS2 -> P6PAK): estadios completos (modelo,
  texturas, publico, vallas). Probado con Nou Camp (47 entradas, 3 026 900 B, 7925 v / 4258 t).
- Siguiente: cuerpos con huesos/pesos y animaciones (P6SK/P6AN), integrar el lector en el
  runtime y dibujar P6M2 en el GE nativo.

## Fase 1 assets nativos (15/12, noche)

- `runtime/common/assets.c|h`: banco `assets/*.p6pak` con `pes6_assets_init` (Android y
  desktop), búsqueda/lectura por id, carga de mallas P6M2 y texturas P6TX + decodificación
  RGBA `0xAABBGGRR`; CRC verificado en `p6pak.c`. `pick_root` crea `assets/`.
- Probado: pack Nou Camp (47 entradas), malla principal 7925 v / 4258 t / 183 secciones,
  textura 0x2710 256x256 decodifica. Dejado en
  `/storage/emulated/0/PES6Recomp/assets/stadiums.p6pak`. Doc `docs/57-assets-nativos.md`.
- Siguiente: Fase 2, dibujar P6M2/P6TX en el GE nativo.

## Fase 2 escena nativa P6PAK en la GE (15/12, noche)

- `runtime/common/p6mesh.c|h`: puente `P6PAK -> pes6_ge_mesh`; agrupa secciones P6M2 por
  textura, decodifica P6TX y omite grupos sin textura. `pes6_ge_mesh.col` para el color
  horneado de P6M2; `ge.c` añade `pes6_ge_set_scene` y `scene_mesh_draw` (camara dominante
  view*world, mundo identidad, UV directas, profundidad, texto/GL/Vulkan via mesh_draw).
- `stadiums.c`: si `assets` tiene `P6PAK_ID_MESH(ps2idx,8)`, el estadio PS2 se dibuja
  nativo sin conversion PS2->PSP (restaura 9583 original y pide `pes6_p6mesh_select`);
  `PES6_P6_NATIVE=0` vuelve al camino PSP. Se omite la geometria estatica del juego con
  la misma matriz world para no duplicar el estadio. `p6pak_read` con `pread` (seguro
  entre hilos). Doc `docs/58-escena-nativa.md`.
- Probado en host con Nou Camp: 47 entradas -> 84 mallas, 7767 tris, 32 texturas; falta
  prueba en dispositivo (seleccionar PS2 02 y entrar a partido) y texturas de publico/vallas.

## Eliminada la conversion de estadios a PSP (15/12, noche)

- Borrados `runtime/common/ps2stad.c|h` y `tools/ps2/ps2stad.c`; fuera de CMake Android/desktop.
- `assetconv.c|h` y el menu `Datos > Conversion` ya solo convierten caras/pelos y balones de PC;
  eliminado `PES6_CONV_PS2STAD` y todo el lector ISO/AFS de PS2 del runtime.
- `stadiums.c` simplificado: mods PSP de `mods/stadiums` y estadios nativos P6PAK presentes en
  `assets/`; ya no lee ISO/AFS de PS2 ni la plantilla 9583. Doc `docs/54` y `docs/58` actualizados.
- CI: `emulador.yml` genera `data/stadiums.p6pak` (Nou Camp) desde `Ps2/0_text.afs` y
  `tools/ci/emu_run.sh` lo sube a `assets/` con `last.txt` para probar el estadio nativo.

## Arreglo pool de descriptores Vulkan (16/12)

- Síntoma: tras entrar/salir de varios modos (previa de balones, partido, Editar) el texto
  salía como rectángulos negros y desaparecían menús/fondos.
- Causa: `G.dpool` en `ge_vk.c` se creaba sin `VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT`;
  `vkFreeDescriptorSets` no devolvía los 16 sets de cada textura expulsada y al agotarse los
  16 512 sets (`ge_vk: out of descriptor sets`) todo dibujaba con la textura blanca dummy.
  Confirmado en `pes6.log`: `[load] 3578 textures`, `tex +12756/-12756` y el aviso de out of sets.
- Arreglo: `dpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT`. Doc `docs/43-vulkan.md`.

## Liga Máster: desarrollo en el DATA.BIN y menú de guardado (16/12)

- `ml_dev.c`: el estado de desarrollo (registros, historia semanal, filas del último partido con
  nota y puntos) se guarda comprimido con zlib en un pie `MLD7` dentro del `DATA.BIN` de la Liga
  Máster (`0xC3C00` B de base); ya no se crean `ml_dev.bin` ni `ml_hist.bin`. Los antiguos se leen
  una vez y se borran al migrar. `ml_curves.bin` sigue en la raíz.
- `psprecomp` `misc.c`/`hle.h`: gancho `psp_savedata_notify` tras cargar/guardar/borrar savedata.
  `ml_dev_game.c` lo registra: lee/escribe el pie, limpia estado al cargar otra partida, reaplica
  habilidades al entrar en la ML y restaura los resultados del último partido (pestaña Resultados).
- `savemenu.c` + `main.c` (`save_menu_draw`): menú de carga/guardado con el negro/dorado, letra
  Montserrat, iconos de botones y tamaños del menú previo (`ov_ui_text`), píldora dorada de
  selección del menú principal en la lista y ayudas contextuales al pie del mismo tamaño. Doc `docs/50`.

## Estadio nativo en emulador CI (16/12)

- Probado en `emulador.yml` (run 49741480933): `assets/stadiums.p6pak` de Nou Camp generado en
  CI, `last.txt` selecciona `PS2 02 Catalonia Stadium`, el GE dibuja campo/jugadores/estadio
  nativo a ~30 fps en escena 8.
- Fixes importantes: omitir modelo 0 = cielo (textura 0x2718) en `p6_import.py`/`p6mesh.c`;
  `scene_mesh_draw` con `GEQUAL` y `tex_alpha=1`; ocultar estadio PSP por `VTYPE 0x19E` (no por
  matriz world, que cambia cada cuadro con la cámara); omitir texturas de solo máscara negra
  (0x2724/0x273e) y poner color blanco a vértices de luz 0.
- Pendiente: texturas de público/vallas ausentes en el `0_text.afs` de PS2, cielo nativo y
  blending alfa para sombras. Debug temporal retirado.

## Herramientas de modelos P6M: análisis Etapa 1 (16/12)

- Documentado en `docs/59-herramientas-modelos-p6m.md`: arquitectura nativa Android + GE
  (`ge.c`/`ge_gl.c`/`ge_vk.c`), formatos reales existentes (`P6M1` rígido + `P6MF` morphs;
  `P6M2`/`P6TX` en `P6PAK`; cuerpos PS2 VIF con rig 19+tabla2; sin formato de clip P6AN ni
  `P6M3`), límites reales del GE y propuesta por etapas (visor software integrado en
  `launcher.c`, modelo canónico, importadores glTF/GLB/OBJ, conversión a P6M1/P6M2, validador
  PASS/WARNING/FAIL, comparador, informe y compatibilidad honesta con PES 6).
- Sin cambios de código del juego en la Etapa 1; siguiente: Etapa 2 (importación y visor 3D).

## Decisión formato único P6M (16/12)

- El usuario fijó un único formato de modelo **P6M** (sin P6M1/P6M2 como formatos paralelos) y
  morphs dentro de P6M. Actualizado `docs/59-herramientas-modelos-p6m.md` §7 con propuesta
  P6M v1: contenedor con bloques GEOM/MATL/TEX/MORPH/SKEL/SKIN/ANIM, adaptador directo a
  `pes6_ge_mesh`, perfiles de destino cara/pelo/balón/estadio/cuerpo y migración solo lectora
  de P6M1/P6M2/P6MF. Herramientas/visor/validador/comparador usan P6M como único destino.

## P6M Etapa 2: formato unico, importadores y visor (16/12)

- Implementado `runtime/common/p6m.c|h` (P6M v1 con bloques GEOM/MATL/TEX/MORPH/SKEL/ANIM),
  `p6m_import.c` (P6M, P6M1+P6MF, OBJ, glTF2/GLB; FBX pendiente), `p6m_view.c|h` (render
  software orbital con texturas/wire/normales/esqueleto/skin/anim/UV) y CLI `tools/p6m/p6m.c`
  (`info`, `convert`, `render`). Añadido `pes6_png_load_mem` en `png.c|h`.
- Página nueva `Datos > Modelos 3D` en `runtime/common/launcher.c` con explorador de
  `mods/models`, visor, arrastre para rotar, botones Vista/Modo/Panel/Anim/Zoom/Convertir;
  CMake Android/desktop actualizado. Probado en host OBJ, glTF, GLB con textura y P6M1+P6MF;
  doc `docs/60-p6m-etapa2.md`. Siguiente: Etapa 3 (perfiles de conversión a P6M, migración
  P6M2, FBX) y después validador/comparador/informe.

## Exportador P6M2/PS2 VIF a OBJ/GLB (16/12)

- Nueva herramienta `tools/ps2/p6_export.py` (`pack` P6PAK/P6M2 y `ps2` AFS/ISO VIF ->
  `.glb` o `.obj`+`.mtl`+PNG, `--stadium`, `--slot 8|all`, `--no-sky`): exporta geometría sin
  transformar y texturas P6TX decodificadas; en `ps2` separa grupos `main_modelNN`.
- Probado Catalonia Stadium (estadio 2): P6M2 y original PS2 dan 4 227 triángulos y el mismo
  conjunto de triángulos por posiciones (4 217 claves únicas, 0 diferencias) y mismo bbox de
  geometría usada; el pack antiguo tenía vértices de cielo no referenciados en el buffer.
  Archivos de inspección en `assets/p6m_debug/` (no versionados). Doc `docs/61-exportar-p6m2-obj-glb.md`.
- `p6_import.py`: `skip_sky` como parámetro explícito de `mesh_from_models` para no omitir
  modelos 0 al exportar modelos individuales.

## LOD de cuerpos PS2: QEM en mundo (16/12)

- Herramienta `tools/ps2/lod_decimate.py`: decima el PS2 bloque 0 por piezas
  (`nodo, categoría`) con QEM en mundo, tiras VIF con ventana deslizante como
  `ps2body.c`, separación de islas no-manifold, cuádricas por área de cara y
  contorno, mínimo por pieza y error de superficie por muestreo; saca OBJ en pose
  de reposo + informe. Objetivo por triángulos, ratio o `ref-afs/ref-entry/
  ref-factor` (1,0–1,2× PSP bloque 1).
- Resultados con objetivo 1,20× PSP: 996 → 2 017 triángulos (45,8 % menos, error
  medio 0,28 % diag, máx 1,87 %, 72/72 piezas); 1187 → 2 125 triángulos (33,7 %
  menos, error medio 0,25 %, máx 1,36 %, 57/57 piezas). Previa en
  `build/lod_test/preview_body996.png` y `preview_body1187.png`. Doc
  `docs/63-lod-ps2.md`. Pendiente: islas UV y probar en el juego.
- `--vif-out FILE` escribe un bloque VIF PS2 reducido cargable por `vif.c`/`ps2body.c`
  (cabecera original, trozos por pieza, bone_list compacta, pesos 12 bits, índices
  ADC; cuerpo 996: 74 trozos/148 080 B, 1187: 59 trozos/124 784 B). Probado ida y
  vuelta con `test_vif` y decodificador Python; falta probar en el juego real.
- `--preview-cats` filtra la previa/error por categorías visibles (`ps2vis`): el VIF
  trae variantes excluyentes (pantaloneta, piernas, 4 botines 49-52) y mostrarlas
  todas deforma la silueta. El VIF exportado conserva todas las variantes.
- `p6m_view.c`: corregido el centrado (promedio por eje) y el modo sólido sin textura
  (ahora aplica `base_color` e iluminación).

## VIF → P6M1, Etapa 1 (16/12)

- Herramienta nueva `tools/ps2/vif_to_p6m1.py`: `hexdump` (offset + 16 B/fila + ASCII)
  y `analyze` (parser VIF1 con STCYCL/OFFSET/BASE/ITOP/STMOD/MSCAL/MSCNT/STMASK/
  STROW/STCOL/MPG/UNPACK, resumen por trozo, OBJ opcional con filtro `--obj-cats`).
  No escribe P6M1 aún (Etapa 3): P6M1 según `docs/49` + `mesh.h|c` es cabecera 16 B
  `"P6M1", v1, nv, nt` + vértices 32 B (x,y,z,u,v,nx,ny,nz) + triángulos 12 B u32,
  rígido, sin jerarquía/huesos/material/textura; textura PNG/PAM externa y P6MF
  morf aparte. Ambigüedades/cola/endianness/escala marcadas `TODO: VERIFICAR`.
- Probado con `body0996_orig.vif` (1 585 v / 1 689 tri filtrados, bbox correcto) y con
  `body0996.vif` reducido; doc `docs/65-vif-a-p6m1-etapa1.md`.

## VIF → P6M1, Etapa 2 (16/12)

- `tools/ps2/vif_to_p6m1.py analyze --obj` ya reconstruye geometría completa: grupos,
  VU1/STCYCL, vértices pos/normal/UV, pesos y skinning de reposo tabla 1/2, tiras ADC con
  paridad global, degenerados omitidos; OBJ con `v/vt/vn/f` y filtro `--obj-cats`.
- Validaciones: índices en rango, `v==vt==vn`, estructura VIF inconsistente lanza error y
  `triangulos crudos == exportados + degenerados`. NOP con `cmd=0` (p. ej. `0x00000061`)
  se reporta como NOP: `body0996_orig.vif` da 87 trozos, 4 373 comandos, 0 desconocidos,
  3 820 v / 3 833 tri (4 529 crudos - 696 degenerados; filtrado visible 1 585 v / 1 689 tri);
  `body0996.vif` reducido 2 229 v / 2 017 tri. Doc `docs/66-vif-a-p6m1-etapa2.md`.
- Etapa 3 completada abajo; quedan `TODO: VERIFICAR` en el GE (escala/ejes, signo de
  normal, winding y V de UV); P6M1 es rígido (pierde huesos/animación/material).

## VIF → P6M1, Etapa 3 (16/12)

- `tools/ps2/vif_to_p6m1.py analyze --p6m1 SALIDA.mesh [--cats ...]` escribe P6M1 binario
  solo con campos documentados: cabecera 16 B `"P6M1" v1 nverts ntris`, `nverts*32 B`
  (`x,y,z,u,v,nx,ny,nz` f32 LE), `ntris*12 B` (`a,b,c` u32 LE), sin cola; `--cats` es el
  filtro común (`--obj-cats` alias). Pose de reposo con skinning, UV PS2 crudas sin
  invertir, winding de tira conservado (triángulos impares intercambiados), degenerados
  omitidos; asserts de conteos/tamaño/índices/finitez, normales unitarias y lectura
  estricta byte a byte tras escribir.
- Probado con `body0996_orig.vif`: filtrado visible **1 585 v / 1 689 tri / 71 004 B**
  (`16+1585*32+1689*12`), índices 0..1584, normal f32 err 3.87e-8; completo 3 820 v /
  3 833 tri / 168 252 B; reducido 2 229 v / 2 017 tri / 95 548 B. Los tres cargan con
  `runtime/common/mesh.c` (`pes6_mesh_load`, `bad_idx=0`) y con lector Python estricto;
  `preview_malla.py` dibuja el `.mesh`. Doc `docs/67-vif-a-p6m1-etapa3.md`.
- `TODO: VERIFICAR` en el GE: ejes/escala (P6M1 sin transformación), signo de normal
  (`ps2body.c` niega la PS2), winding/culling y V de UV. P6M1 rígido: pierde huesos,
  jerarquía, animación y materiales; textura externa PNG/PAM.

## GS dump de jugadores PS2 (16/12)

- `tools/ps2/gsdump_inspect.py tex DUMP --tbp HEX --out PNG` extrae texturas de la VRAM
  del dump (PSMT8/PSMT4, CLUT; VRAM = `state_start + state_size - 4 MB`).
- Dump de ARMSX2 (SLES-54362): 4 frames 640x480, 236 grupos, 32 239 vértices; jugadores
  repartidos en grupos por pieza. Texturas identificadas: 0x2740 kit portero 512x256,
  0x2E60 kit campo rojo-blanco 256x128, 0x2DC0 kit amarillo/azul, 0x39C0 piel con CLUT
  por jugador, 0x3A60 cabeza/cara/pelo con CLUT por jugador, 0x2020 botas. Detalle en
  `docs/64-gs-dump-jugadores.md`. El dump no trae modelo en reposo, VIF, huesos ni pesos
  (solo vértices ya transformados a pantalla + texturas/estado GS).

## Carga directa del estadio PSP (16/12)

- Investigación en `Yotakon/PES-PSP` rama `pes6-kitserver` (`docs/estadios.md`): el juego
  PS6 PSP carga el estadio desde la entrada 55 (`0_text.afs`, paquete con 9581-9584, 9024,
  9025, 9051) o, si la 55 es ceros, desde la 9583 suelta; tabla `0x089B1754`, selector
  `0x08854404`/getter `0x088543DC`, loaders `0x08838354`/`0x08838668`/`0x0883878C` ->
  `0x0882A970` callback `0x08838BB4`.
- Nuevo `tools/ps2/estadio/` (copia adaptada de pes6-kitserver: VIF PS2->GPU PSP, texturas
  4 bits, público 14-17, vallas 21/7, clima PS2, luz horneada) y `tools/ps2/psp_stadium.py`
  (`build --ps2-afs ... --psp-template ISO|0_text.afs-PSP --ko 7609 --output ...`; plantilla
  mínima con 9581/9583; presupuesto 1 235 000 B descomp. / 300 000 B archivo). Nou Camp:
  público 2,1,1,1, vallas, 282 624 B, 1 110 512 B descomp.
- `p6_import.py stadiums --psp-template` añade al P6PAK la entrada tipo 6 `P6PAK_STAD`
  (`(6<<24)|(estadio<<8)|0`). `stadiums.c` la sirve como 9583 suelta con la 55 a ceros;
  `ge.c` ya no oculta primitivas `VTYPE 0x19E`; sin overlay P6M en la GE. Doc
  `docs/65-carga-directa-estadio-psp.md`.

## Prueba CI de carga directa del estadio (17/12)

- Run `49950515024` en `main` (`bd1def8`): `emulador.yml` genero el pack de 53 entradas
  (40 P6TX, 12 P6M2, 1 P6PAK_STAD 282624 B) con `--psp-template fork/data/pes6.iso`.
  Log: `[assets] 1 pack(s), 53 entradas`, `[stadiums] PS2 02 Catalonia Stadium`, sin
  `[p6mesh]` ni errores; escena 8 ~22-35 fps (SwiftShader). Capturas `t0180`..`t0360`
  muestran el estadio convertido cargado directamente (gradas con publico, cubierta,
  vallas, cielo). Pack de `/storage/emulated/0/PES6Recomp/assets/stadiums.p6pak`
  actualizado a 53 entradas. Doc `docs/65-carga-directa-estadio-psp.md`.

## Formato unico P6M: spec consolidada, validador y morphs (16/12)

- **Spec unica:** `docs/P6M_FORMAT.md` define P6M v1 con perfiles `SIMPLE` (pieza rigida
  ligera: GEOM de 1 seccion + MATL/TEX/MORPH/META opcionales, sin SKEL/pesos/ANIM) y `FULL`
  (multiples secciones/trozos `node/cat`, materiales, texturas, morphs, esqueleto, skin y
  animaciones). Cabecera `"P6M "` con `flags` derivados (`RIGID/SKINNED/MULTI_PART/TEXTURED/
  MORPH/ANIM/OPTIMIZED`), indice de bloques 32 B alineado a 16 B con CRC32 y bloque opcional
  `META` (`"MET1"`, perfil, `opt_flags`, `source[128]`). Todos los layouts reales coinciden
  con `runtime/common/p6m.c|h`; los pendientes con binarios reales van como `TODO: VERIFICAR`.
- **Estructura canonica y escritor unico:** `p6m_model` en `runtime/common/p6m.h|c` (pos/nrm/
  uv/rgba/joints/weights/idx/secciones, materiales, texturas, morphs, huesos, anims, flags,
  perfil y metadatos de origen/optimizacion). Anadido `p6m_model_infer_profile/flags`, bloque
  `META` y arreglo del hueco de indice del escritor (antes `4+ntex`, ahora `7+ntex`).
- **Morphs/blendshapes (`MOR2`):** bloque `MORPH` extendido (lector acepta `MOR1` legado):
  cada canal lleva `name[32]`, `count`, `flags` (`POS/NRM/UV`), `weight` inicial 0..1 y
  deltas dispersos de posicion + normales/UVs opcionales respecto a la malla base `GEOM`.
  Importador P6M1+P6MF los migra como `gesture_N` (peso 0). Validador comprueba flags, peso
  0..1, `count<=nv`, `vidx<nv` sin duplicados, arrays y finitud de deltas.
- **Importadores modulares:** `runtime/common/p6m_import.h|c` expone `p6m_importers()`,
  `p6m_format_detect`, `p6m_format_by_name`, `p6m_import_file_as` y `p6m_import_file`;
  formatos `p6m`, `p6m1`(+P6MF), `p6m2` (P6PAK, nuevo), `obj`, `gltf/glb`; `fbx` reservado.
  Todos traducen a `p6m_model` antes del escritor unico.
- **Herramientas (`tools/p6m/`):** CLI `p6m` con `validate` (conteos, bbox min/max/tam,
  rango de indices, degenerados, pesos/huesos, secciones, materiales, morphs, esqueleto,
  anims, flags y perfil PASS/WARN/FAIL; `--obj`), `hexdump` (offset+16 bytes+ASCII a archivo,
  por defecto `tmp/p6m_hexdump.txt`), `obj`, `convert` (valida antes de escribir; `--profile`,
  `--format`), `info` y `render`. Prueba reproducible: `sh tools/p6m/p6m_test.sh` (P6M1 real
  `build/ronaldinho/ronaldinho.mesh`, P6M2 sintetico, P6M1+P6MF -> MOR2; PASS).
- **Compilar CLI:** `cc -std=c11 -O2 -Iruntime/common -o tmp/p6m tools/p6m/p6m.c
  tools/p6m/p6m_validate.c runtime/common/p6m.c runtime/common/p6m_import.c
  runtime/common/p6m_view.c runtime/common/png.c -lm -lz`.
- **Falta verificar con archivos reales:** adaptador P6M -> `pes6_ge_mesh` (ejes/escala,
  signo de normal, winding, V de UV por destino), correspondencia SKEL/SKIN con el rig PES 6
  (`RIG_STRUCT 0x089AFF10`), `ANIM` en motor, TEX indexado 4/8 nativo, enlace de texturas
  P6TX al importar P6M2/P6PAK, morph targets de glTF y compilacion Android con los cambios.

## P6M Paso 1: solo P6M en nucleo y conversores (16/12)

- **Regla:** desde el Paso 1 solo se escribe **P6M** (`.p6m`). P6M1/P6MF/P6M2/P6PAK/P6TX
  quedan solo como **lectores de migracion**; sus escritores retirados. Doc `docs/68-p6m-
  paso1-unificacion.md`; spec `docs/P6M_FORMAT.md`.
- **Nucleo C:** `runtime/common/p6m_import.c|h` anade importador `p6pak` (P6M2 + sus P6TX
  fmt 4/8 embebidas como `TEX` RGBA8 y `MATL.tex` enlazado), `p6m_import_file_entry(...)`,
  `--entry ID` en el CLI `tools/p6m/p6m.c` (`p6m convert PACK.p6pak OUT.p6m --entry ID`) y
  normalizacion de pesos P6M2 (255 rigido -> 0; activos suman 128).
- **Python:** `tools/p6m/p6m_lib.py` lee/escribe P6M v1 completo (GEOM/MATL/TEX/MORPH/MOR2/
  SKEL/ANIM/META, CRC32, relectura); lo usan todos los conversores.
- **Conversores a `.p6m`:** `tools/ps2/p6_import.py stadiums FUENTE DIR` escribe
  `stadium_XX_slotNN.p6m` con texturas embebidas y `--psp-template` aparte
  `stadium_XX_stad1_main.bin` (ya no P6PAK/P6M2/P6TX); `tools/ps2/p6tool.py p6m` (antes
  p6m2); `tools/ps2/vif_to_p6m.py` (antes `vif_to_p6m1.py`, `--p6m`); `p6_export.py` lee
  P6M (`p6m`/`ps2` → OBJ/GLB); `p6_verify.py` compara P6M vs PS2. En la app,
  `runtime/common/pcface.c` emite `.p6m` con atlas embebido + 15 morphs, `pcball.c` emite
  `.p6m` con TEX opcional del PNG del mapa y `assetconv.c` reescribe `map.txt` a `.p6m`.
  Tambien emiten P6M los scripts de `tools/cara/` (`pc_face.py`, `fmdl_face.py`,
  `fmdl_pelo.py`, `ps2face_a_p6m1.py`, `psp_a_2021.py`; este ultimo lee P6M y P6M1 legado).
- **Pruebas reales:** `p6_import.py` Nou Camp slot 8 → 7 844 v / 4 227 tri / 181 sec /
  31 mat / 30 tex, 2 241 120 B, `p6m validate` PASS y `p6_verify` PASS con WARN (falta ID
  PS2 2752); slot 11 3 350 v / 1 595 tri / 2 tex. `p6m convert` pack real (`--entry
  0x02000208`) PASS; `p6tool.py p6m` entrada 7609 real PASS; `vif_to_p6m` body0996.vif
  PASS; `pcface.c` `pc_face.bin` → 15 morphs/1 tex PASS; `pcball.c` fixture sintetico PASS.
  `sh tools/p6m/p6m_test.sh DIR` PASS (anade P6PAK sintetico fmt4/fmt8 y P6M con SKEL/ANIM/
  MORPH/TEX).
- **Pendiente Paso 2:** runtime Android aun lee P6M1/P6M2/P6PAK/P6TX/PNG externos
  (`mesh.c`, `ball3d.c`, `assets.c`, `p6mesh.c`, `faces.c`, `balls.c`); adaptar P6M →
  `pes6_ge_mesh`/GE (materiales, alfa, luz horneada, skin, morphs), conectar el directorio
  P6M de assets/emulador y retirar lectores heredados; glTF skin/morph targets pendientes
  y rig PS2 `TODO: VERIFICAR`.

## P6M Paso 2: runtime nativo de caras/balones y conversion de balones por mapa (16/12)

- **Caras/pelos P6M:** `runtime/common/mesh.c` carga `.p6m` con `p6m_model_load` (vertices
  x,y,z,u,v,nx,ny,nz, indices, MORPH `gesture_*`, `part`, TEX embebida -> `tex_px` 0xAABBGGRR
  con tope 512) y mantiene P6M1+PNG/PAM como migracion. `mesh.c`/`faces.c` escanean `.p6m` y
  `.mesh`, `map.txt` admite `.p6m`, pelo `<nombre>_pelo.p6m` / `hair/<id>.p6m`, y
  `mesh_hair_ready` acepta textura embebida. Doc `docs/69-p6m-paso2-runtime.md`.
- **Balones P6M:** `runtime/common/balls.c` acepta modelo `.p6m` en `balls/map.txt` (stand-in
  balon 0 del juego + hook GE), con **excepcion solo-balones**: si el mapa nombra un PNG
  externo legible, sustituye a la textura embebida (mas resolucion o cambiar textura sin
  cambiar modelo); si no, usa la embebida y sintetiza con `pes6_balltex_from_px()` la textura
  del AFS del juego. `ball3d.c` dibuja la previa P6M con textura externa o embebida.
- **Conversion por mapa:** Datos > Conversion > Balones PC (`assetconv.c`+`pcball.c`) lee
  `balls/map.txt` si existe, y por cada linea `"nombre","modelo","textura"` genera
  `<salida>/<balls>/mdl/<nombre del selector>.p6m` con su textura embebida. Si varios balones
  comparten modelo, el original (`.bin` o `.p6m`) no se borra: se crea otro P6M con la misma
  geometria y su textura; si el modelo ya es `.p6m`, se copia con la textura nueva. El
  `map.txt` de salida apunta a `mdl/<nombre>.p6m` y deja `@N` igual. Probado en host: 3
  balones (2 comparten `.bin` con PNG distintos, 1 `.p6m` + PNG) -> 3/3 P6M validos, mapa
  reescrito y originales intactos.
- **Pendiente:** adaptar `p6mesh.c`/`assets.c`/GE al banco de estadios P6M y skinning/SKEL/
  ANIM de cuerpos; regenerar pack/estadio PSP con `estadio_gpu.py` corregido (alfa V4-8); los
  lectores P6PAK/P6TX/P6M2/P6M1 siguen como legado de migracion.

## P6M Paso 2: estadios P6M nativos en runtime y CI (16/12)

- `runtime/common/assets.c|h` ahora indexa `stadium_XX_slotNN.p6m` de
  `<raiz>/assets/stadiums`, `<raiz>/assets` o `PES6_ASSETS` (carpeta o archivo); ya no lee
  P6PAK/P6M2/P6TX en runtime.
- `runtime/common/p6mesh.c` carga cada estadio con `p6m_file_load` (GEOM+MATL+TEX embebidos),
  agrupa por material, omite overlays/cielo `2718`/mascaras negras, convierte RGBA8 a
  `0xAABBGGRR`, usa `rgba` horneado y heuristica de alfa/blend; `ge.c` vuelve a ocultar las
  primitivas estaticas `VTYPE 0x19E` cuando la escena P6M esta activa. `stadiums.c` lista los
  `PS2 NN` con slot 8 y al elegirlos restaura el 9583 del juego + `pes6_p6mesh_select`.
- CI: `emulador.yml` genera `fork/data/stadiums_p6m` (`p6_import.py stadiums ... --stadium 2`,
  sin `--psp-template`) y `tools/ci/emu_run.sh` lo sube a `<raiz>/assets/stadiums/`; Android
  crea `assets/stadiums` en `pick_root`. Probado en host con harness sintetico (2 secciones,
  cielo omitido, textura embebida OK). Doc `docs/69-p6m-paso2-runtime.md`.
- Pendiente: prueba real en emulador/telefono del estadio P6M (y claros/axiales), copiar el
  estadio real a `assets/stadiums/` del telefono, y mapeo `SKEL`/pesos/`ANIM` de cuerpos P6M
  al rig PS2 (`TODO: VERIFICAR`).
- **Prueba real del estadio P6M (ISO PS2 ES):** `p6_import.py stadiums ... --stadium 2` -> 12 `.p6m` (slot 8 7 844 v / 4 227 tri / 181 sec / 31 mat / 30 tex; 6.9 MB); `p6m validate slot08` PASS (0 degenerados); harness host `assets.c`+`p6mesh.c` con `PES6_ASSETS`: indexa 12 mallas y carga estadio 2 = 31 mallas / 348 secciones / 4 960 triangulos / 31 texturas. Falta solo la prueba en emulador/telefono.
- **CI del estadio P6M (run 49979507592, verde):** log Android: `[assets] 12 malla(s) P6M de
  estadio`, `[stadiums] PS2 02 Catalonia Stadium (nativo P6M estadio 2)`, `[p6mesh] estadio
  2: 31 mallas, 348 secciones, 4960 triangulos, 31 texturas`, `estadio nativo 2 activo`;
  escena 8 a 28,7 fps en SwiftShader, partido en captura `t0150`. Doc `docs/69`.
- **Limpieza del triangulo suelto del Nou Camp (17/12):** el punto gris del centro del
  campo en la captura CI era un triangulo aislado del VIF PS2 (model 13/chunk 10, tex
  `0x2733`). `tools/ps2/p6_import.py` ahora omite por defecto triangulos sueltos (componente
  de 1 tri) lejos de su chunk y dentro del centro del campo (`--keep-isolated` los conserva):
  slot 08 queda en 7 841 v / 4 226 tri, `p6m validate` PASS y `p6_verify` PASS con WARNING
  (solo falta 0x2752). Doc `docs/69`.

- **P6M lotes fijos en Vulkan (17/12):** `p6mesh.c` agrupa secciones por textura+estado (no solo
  material), comparte texturas/hash una vez por archivo y ordena lotes por estado; cada lote
  lleva `uid` unico. `ge.c`/`ge_vk.c` reutilizan la ruta de mallas fijas en modo 1 (matriz de
  camara en el bloque, `vkCmdDrawIndexed` indexado, sin transformar/subir vertices por cuadro);
  atlas P6M usa `tex_hash` sin rehash. Flags `PES6_P6M_BATCH=0` y `PES6_P6M_FIXED=0`; log cada
  5 s `[p6m] ms/cuadro CPU escena, fijas GPU reutilizadas/nuevas, fallback CPU (flag/xf/buffer/
  otros) y binds VK`. Doc `docs/70-p6m-lotes-fijos-vulkan.md`. Host: sintaxis `ge.c` OK
  (VK/GL/software), harness ASAN estadio 2 = 31 mallas/200 secciones usadas/4 960 tri/31 tex.
  Pendiente: prueba A/B real en emulador/telefono con `[p6m]`.
- **CI limpia tras quitar el triangulo suelto (run 49990922110, verde):** `[p6mesh] estadio 2:
  31 mallas, 200 secciones, 4959 triangulos, 31 texturas` (4960 -> 4959), escena 8 a 39-57 fps
  (SwiftShader); captura `t0120` del saque inicial sin el trozo gris del centro. El run
  49989011700 fue verde pero la app quedo en segundo plano (captura no valida). Doc `docs/69`.

- **P6M Paso 2 — SKEL/pesos de cuerpos VIF + retirada P6PAK runtime (17/12):**
  `tools/ps2/vif_to_p6m.py analyze --p6m` emite por defecto P6M FULL con `SKEL` (tabla 1
  19 huesos + tabla 2 N, TRS local verificado contra reposo, `inv_bind`=inversa del reposo) y
  pesos por vertice top-4 normalizados a 128; `--no-rig` conserva el P6M simple horneado.
  Eliminados `runtime/common/p6pak.c|h` y de CMake (el lector P6PAK/P6M2/P6TX de migracion
  sigue en `p6m_import.c`). Pruebas reales: `body0996.vif` = 2 229 v/2 017 tri/46 huesos
  PASS full (4 influencias, error FK 3,6e-7), `body0996_orig.vif --cats ...` = 1 585 v/
  1 689 tri/46 huesos PASS; render con SKEL en reposo vs `--no-rig` idéntico píxel a píxel;
  `--mode skeleton` OK. Doc `docs/71-p6m-paso2-skel-cuerpos.md`. Pre-release lanzada:
  `v1.1.38-beta` (workflow App Release run 50061044085, APK + símbolos).

- **P6M Paso 2 — glTF/GLB con skin/morphs/anim (17/12):** `runtime/common/p6m_import.c`
  importa `skins` (joints+inverseBindMatrices -> `SKEL`, orden topologico, TRS local),
  `JOINTS_0`/`WEIGHTS_0` por primitiva (remapeo a hueso global, fusion y u8 suma 128,
  transformación de nodo ignorada en skinned segun glTF), `targets` POSITION/NORMAL densos
  -> `MORPH` disperso con peso de `node.weights`/`mesh.weights`, y `animations`
  translation/rotation/scale LINEAR/STEP -> `ANIM`. `build` conserva joints/weights y
  `build_finish` conserva huesos/anims/morphs. `tools/p6m/p6m_test.sh` incluye GLB
  sintetico con 2 huesos, skin, morph, anim y nodo trasladado (bbox sin traslacion) ->
  convierte/valida PASS (huesos 2, anim 1, morph 1, pesos suma 128) y renderiza animado;
  GLB estatico de 12 681 v/4 227 tri PASS. Limites TODO: JOINTS_1+, sparse, CUBICSPLINE,
  TANGENT/morphs UV, mapeo glTF->rig PS2 y prueba skinned real en dispositivo. Doc
  `docs/72-p6m-gltf-skin-morph-anim.md`; `docs/P6M_FORMAT.md` actualizado.
- **Cesped P6M real con luz/sombra y capas de sombra (17/12):** `p6_import.py` corregido: `STMASK`
  son 8 B (no 20) y se lee `UNPACK V1-16` que da a cada vertice su direccion en la tabla `V4-8`
  (color por vertice x2, no media gris por trozo). `p6mesh.c` vuelve a dibujar las capas `flags=1`
  de sombra/decal con mezcla alfa (0x2717 y otras) y deja de blanquear colores negros; la mascara
  negra 0x2724 se sigue omitiendo (daba rejilla oscura sobre el cesped). Estadio 2 = 38 mallas,
  215 secciones, 5233 tris, 35 texturas; `p6m validate` y `p6_verify` PASS (WARN 0x2752).
  Umbral de suelo `p6mesh.c` 2.0 u para que 0x2717 (y=-0.625) entre como ground_decal. Doc `docs/69`.

- **P6M Paso 2 — VIF completo por secciones PS2 y `mesh.c` con lector unico (17/12):**
  `tools/ps2/vif_to_p6m.py` guarda `(node_id,cat)` por triángulo y emite una sección por
  nodo/categoría PS2 (body0996 72 secciones, orig --cats 22; validate full PASS, render
  idéntico al aplanado; `--no-rig` multi-sección usa FULL). `runtime/common/mesh.c` elimina
  el parser P6M1 directo (`read_all`/`load_morph`) y carga con `p6m_import_file` (P6M o
  P6M1 .mesh + .morf migrado); harness host `.mesh+.morf` vs `.p6m`: nv/nt/vértices/índices/
  15 gestos/part idénticos, compila -Wall -Wextra. Doc `docs/71`.
- **CI del cesped con color por vertice (run 50069382856, verde):** `[p6mesh] estadio 2: 37
  mallas, 214 secciones, 5119 triangulos, 34 texturas`; capturas `t0140/t0160/t0180` sin la
  rejilla de 0x2724 y con bandas de siega suaves (brillo 95..137, referencia PS2 100..136).
- **Ocultar estadio PSP completo (17/12):** el ocultado de `ge.c` pasa de `VTYPE==0x19E` a
  `(VTYPE & 0x1FF) == 0x19E` y sin exigir `!f.wt`: cubre 0x19E/0x459E/0xC59E/0x1059E/
  0x1C59E/0x1459E/0x859E del estadio PSP, que se estaban dibujando sobre el P6M (flicker);
  jugadores/balon usan 0x122. `p6mesh` admite escena WIRELESS (15). Doc `docs/69`.
- **9583 minimo para P6M (17/12):** `stadiums.c` genera un 9583 con bloques 0/1/2 (texturas
  y 27 modelos PSP) vacios manteniendo ranuras y copiando bloques 3/4 (clima/camara) del
  9583 original via `psp_io_disc_read`; lo sirve como 9583 suelto con la 55 a ceros, evitando
  cargar/descomprimir ~710 KB y las texturas/modelos del estadio PSP. `ge.c` conserva el
  ocultado de VTYPE 0x19E solo como respaldo si falla el minimo. Log `[stadiums] 9583 minimo
  listo`. Doc `docs/69`.

- **P6M Paso 2 — glTF completo y runtime sin lectores P6M1 directos (17/12):**
  `p6m_import.c` admite accessors `sparse`, `JOINTS_1`/`WEIGHTS_1` (fusion, top-4, u8/128) y
  animaciones `CUBICSPLINE` resampleadas por Hermite a 30 Hz conservando duracion; nuevo
  `p6m_import_mem()` para importar desde memoria P6M/P6M1. `ball3d.c` elimina
  `parse_p6m1`/`is_p6m1` y usa `p6m_import_mem` para vista previa/PC mesh/`is_pc`; todos
  los lectores de modelos runtime pasan por `p6m_import`. `tools/p6m/p6m_test.sh` ahora
  prueba GLB con sparse count=1, JOINTS_1 con 0.5+0.5 (64/64), CUBICSPLINE -> 31 claves/1 s
  y render animado: PASS. `ball3d.c` compila -Wall -Wextra. Docs `docs/71` y `docs/72`
  actualizados.

- **P6M Paso 2 — adaptador runtime p6mbody + fix CUBICSPLINE (17/12):** nuevo
  `runtime/common/p6mbody.c|h` (en CMake Android/desktop) carga P6M/P6M1 con
  `p6m_import_file`, construye `pes6_ge_mesh` por `node/cat` con lotes de <=8 huesos y
  pesos u8/128, y evalúa pose con el SKEL/ANIM del propio P6M (`glob*inv_bind`, sin rig
  PSP; jerarquía por padres en cualquier orden, fallback peso hueso 0). Host: body0996
  orig = 4 243 v/3 833 tri/15 lotes, pesos 128, rest_err 4,66e-10; glb sintético 2
  huesos/anim mueve root a (0,0,2) en t=1. Corregido bug de stride en CUBICSPLINE de
  `p6m_import.c` (buffer resampleado stride 4 vs vc=3; test comprueba valor final 2).
  Doc `docs/73-p6mbody-runtime.md`. Pendiente: enganchar a ps2body cuando se carguen
  animaciones PS2.
- **TEXFUNC capturado y siega (17/12):** tras el 9583 minimo, `scene_mesh_draw` heredaba
  `C_TEXFUNC` del primer primitivo de `g_ov.cmd` y el cesped salia plano/amarillento sin
  lineas; ahora fija `C_TEXFUNC=0x100` (modulate+alfa), sin dither/mascaras. `p6mesh.c`
  tinta la textura 0x2710 al verde de referencia y anyade un overlay sintetico de 20 bandas
  de siega (alfa 46 en impares, UV por X del campo) antes de sombra 0x2717 y lineas 0x2711.
  Doc `docs/69`.

- **PES6 PS2 animaciones -> P6M ANIM completas (17/12):** nueva herramienta
  `tools/ps2/pes6_anim_to_p6m.py` (`scan` / `add`) lee hojas PES6 tipo2 (`0x20011119`,
  fotograma 164 B = cuat roiz 4i16 + pos raiz 3f + 18 cuats 4i16, cola N pares) de
  `0_text.afs` y las añade al `ANIM` de un cuerpo P6M con 20 canales (raiz T y huesos 0..18
  R), TODOS los N fotogramas a 30 Hz y duracion max_time sin reducir. Raiz convierte Y
  (`pos y -> -y`; cuaternion `-x,y,-z,w`); hijos locales directos contra SKEL.
  Probado real `ps2_0_text.afs` entrada66: 364 fotogramas/12.10 s, `body0996_orig_full.p6m`
  -> 376 KB, validate full PASS, p6mbody mueve huesos t=0 vs t=6 (`diff=23.1`), render
  animado OK. `pes4` tipo1 se rechaza con error claro. Doc
  `docs/74-pes6-anim-ps2-p6m.md`. Pendiente: mapear entrada/hoja a accion del juego y
  enganchar al partido; confirmar pivote/escala en dispositivo.
- **VIF PS2 -> P6M validaciones estrictas (17/12):** `tools/ps2/vif_to_p6m.py` valida
  ADC al desempaquetar indices (`V3/V4-16`, bit 15, cortes/paridad; rechaza UNPACK raros
  en zona de indices y formatos V*-5/no soportados), bbox raw/mundo y escala exacta int16
  con `round()` sin desbordes, layout P6M con `struct` `<` (hdr 16 B, TOC 32 B, bloques
  16 B, GEO1 stride 48 B, indices u32, secciones 32 B, CRC32) y anade `--debug-obj
  [PREFIJO]` (exporta `PREFIJO_vif.obj` y `PREFIJO_p6m.obj`, informa NaN/inf/indices
  fuera de rango, bbox, int16 y diffs; requiere `--p6m`). Probado real body0996_orig
  (3820 v/3833 tri/1059 tiras/2961 cortes), body1187 y `--cats`: caras coinciden,
  max|dpos|=3.05e-05, NaN=0, desbordes=0, validate full PASS. Doc `docs/75`.
- **Cuerpo VIF PS2: tabla 2 sin `/2048` (17/12):** la traslación local de tabla 2 de
  `body0996`/`body1187` ya va en unidades del modelo: `local_j * T1[padre]` coincide con una
  matriz de tabla 1 (err máx 4,74e-4); dividir `/2048` (como estaba en `vif_to_p6m.py`,
  `lod_decimate.py` y `runtime/common/ps2body.c`) deformaba hombros, pantaloneta y botas
  (tacos a y -128, bbox 900 u). Quitado en los tres; ahora LOD 0 bloque 0 de body0996:
  bbox y -18,0..673,8, 3 820 v/3 833 tri (visible filtrado 1 585 v/1 689 tri), validate full
  PASS, render con SKEL en reposo == `--no-rig` (el visor no era el fallo). Previa 800x800
  en `tmp/modelo_previa_0996.png` y `/storage/emulated/0/Download/modelo_previa_0996.png`.
  Doc `docs/76-vif-tabla2-sin-2048.md`; nota corregida en `docs/48`.
- **Camara P6M con 9583 minimo (17/12):** sin el estadio PSP, `g_ov` se llenaba con las
  matrices locales de balon/sombras (`n=8`) y el estadio salia con camara equivocada (campo
  plano con costura). `ge.c` usa ahora `camera_view` `0x089D66D0` (12 valores al formato 4x3
  de `sceGuSetMatrix(GU_VIEW)`) y `cmd`/`proj` del ultimo primitivo 3D (`g_fb`), dejando
  `g_ov`/`V*W` de respaldo. CI 50125395560 verde: cesped, bandas de siega, lineas 0x2711,
  sombra 0x2717 y gradas visibles en `t0160`/`t0180`/`t0200`; doc `docs/69`.
- **Runtime ps2body: restaurar `/2048` en tabla 2 y ocultar manos rigidas (17/12):** en
  `runtime/common/ps2body.c` el rig vivo `0x089AFF10` tiene la lineal de T1 ~2048x respecto a
  la traslacion (vertice `/32768`); `local_j(tr/2048) * T1_vivo[padre] = T1_vivo[frame]`, asi
  que el `/2048` SI va en runtime (solo sobraba en el conversor/preview con T1 raw y `pos/16`).
  Tambien se corrigen las manos: por defecto `hands_on()` activa las deformables del juego
  (5451) y `hook()` oculta las piezas rigidas cats 1/2/53 (`*mesh=NULL`, `bits &= ~KEEP_GAME`);
  con `PES6_GAME_HANDS=1` se dejan las del juego. Doc `docs/77`, notas corregidas en
  `docs/76` y `docs/48`. Pendiente confirmar en partido/CI.
- **Runtime ps2body: manos propias del modelo PS2, sin deformables PSP (17/12):** se eliminan
  `hands_on`/`state_near_hook`/`hand_select_hook` (la entrada 5451 de la PSP queda apagada por
  sus banderas originales). `parts_hook` añade a `bits` las manos del modelo (nodo 0x65 cats
  2/42; presentes en los 149 cuerpos 996-1144) y en `hook` se añaden guante+puño (nodo 0x7b
  cats 1/53) si se dibuja ese nodo; se ocultan las mallas fijas de mano de la PSP (primitivas
  node 0x65 cats 41-50 -> `*mesh=NULL`). Desaparece `KEEP_GAME`/máscara. Sintaxis OK; pendiente
  confirmar en partido/CI. Doc `docs/77` y nota en `docs/48` actualizados.
- **Sombras dinámicas PS2 en runtime (17/12):** nuevo `runtime/common/shadows.c|h` (CMake
  desktop/Android, `pes6_shadows_init()` en ambos hosts) replica el pase `g033` de `docs/66`:
  4 proyecciones por jugador (plantilla 18 v/24 tri, 3 anillos, altura 650 u, orientada por
  `facing`) y 4 discos de balón (r=30 u); alfa PS2 10/5/0 por altura × factor por profundidad
  (`4400/depth`, 0.75..2.3) ×255/128; `PES6_SHADOWS=0` apaga, `PES6_SHADOW_LOG=1` registra.
  `ge.c` extrae `overlay_pts_draw()` y añade `pes6_ge_set_shadow()`: se dibuja tras la escena
  P6M y antes del clima con z-test GEQUAL sin escribir Z y blend source-over (negro =
  multiplicativo); `OVERLAY_MAX=8192`. Host: 6456 v/2152 tri, alfa y bbox correctos; sintaxis
  OK. Pendiente confirmar visualmente en partido/CI. Doc `docs/78-sombras-ps2-runtime.md`.
- **P6M manos deformables/guante de portero (17/12):** herramienta nueva
  `tools/ps2/pes6_hand_preview.py` lee la entrada PSP 5451 (4 bloques: 0/1 manos, 2/3
  guante; 1 hueso, vtype 0x1122, 9 morphs; indices por tiras PRIM tipo 4) y monta las
  deformables sobre un cuerpo P6M LOD 0 PS2 (`tmp/lod0_vis.p6m`) en `t1_17`/`t1_18`
  quitando las rigidas cats 1/2/42/53. Jugador = 1 931 v/1 600 tri, portero = 1 784 v/
  1 518 tri, validate full PASS; previas 800x800 copiadas a
  `/storage/emulated/0/Download/preview_jugador_mano_deformable.png` y
  `preview_portero_guante_deformable.png`. Doc `docs/78`; pendiente integrar seleccion
  por defecto y morphs en runtime P6M.
- **Redes/vallas/hueco P6M (17/12):** `ge.c` dibuja la escena P6M al inicio del 3D (las
  redes transparentes del juego ya no quedan tapadas por el cesped) y deja sombras
  dinamicas/clima en `overlay_draw`; el 9583 minimo conserva `0x2716`, modelos 24/25,
  `0x274e`/`0x274f`, `0x2750` y `0x27d8`; `p6mesh.c` sintetiza vallas `0x283c..0x286a` y
  publico `0x27d8/0x27d9` y carga muros de slots 0 y 4 (hueco de grada tapado). CI
  50145536300 verde: `61 mallas, 399 secciones, 7056 triangulos, 58 texturas`; orientacion
  normal correcta (sombra `0x2717` a la derecha con jugador 1 local a la izquierda); la vista
  amplia de saque es la camara de la porteria contraria, no un espejo. Doc `docs/69`.
- **Sombras PS2 runtime: escala corregida (17/12):** la beta v1.1.39-beta mostró manchas que se
  movían por toda la pantalla porque `shadows.c` usaba `chara->pos`/`ball->pos` en unidades de
  lógica (campo x ±13465) como si fueran mundo P6M/GE (campo x ±2693, factor exacto 0.2) y una
  plantilla de 650 u cuando el jugador mundo mide ~86 u. Corregido: `LOGIC_TO_WORLD=0.2`,
  `SHADOW_H=86`, anillos estrechos 4/5,5/3 u, `BALL_R=6.4`, `LIGHT_DIR` ~0,85..1,0 H en 4
  cuadrantes y factor `3300/depth`; harness world bbox del jugador en (-400,400) = x ±50,
  z ±45. Documento `docs/78` actualizado con el análisis Ghidra (`0x2d8bd0..d80` capas con
  ZTEST ALWAYS + `FUN_001d3260`; `game.ovl` 0x1d3340/1d34d0/1d2a30 en menús/previa).
- **Orientacion P6M corregida (17/12):** el modelo de estadio de PS2 estaba girado
  180 respecto al mundo PSP; `scene_mesh_draw` aplica rotacion 180 sobre Y
  (`S.world`: x->-x, z->-z). CI 50201920584 verde: cubierta en la derecha como la
  referencia PS2, sombra `0x2717` a la derecha, cesped/lineas/redes/vallas OK
  (`61 mallas, 399 secciones, 7056 triangulos, 58 texturas`). Doc `docs/69`.
- **Vallas P6M encima de la base (17/12):** las vallas sinteticas `0x283c..0x286a`
  quedaban coplanares bajo el material base `0x271b` (128x128) y se tapaban; ahora la
  textura sintetica es 256x32 y se ordena despues, visible en todo el perimetro y al fondo
  (CI 50207249497 verde, `t0260`/`t0280`). Doc `docs/69`.
- **Sombras PS2 runtime: matriz de nodo y orden correcto (18/12):** `shadows.c` usa la matriz del
  nodo (`node+0x50`, traslación 12..14 y ejes xz) por jugador: medido mundo=(+2641.8,0,0) para
  lógica=(-13209,0,0), o sea **x mundo=-0.2·x lógica, z mundo=+0.2·z lógica**; el balón usa las
  escalas efectivas aprendidas. `ge.c` dibuja `g_shadow` dentro de `draw_prim` tras
  `scene_mesh_draw` y antes de jugadores/redes, con `ztest=0` (`ZTST=ALWAYS` como `g033`),
  `zwrite=0` y blend; `g_shadow_drawn` se reinicia en el clear. Verificado CI run 50210011245:
  capturas `t0200/t0220` con sombras bajo jugadores/balón sin manchas erráticas; log `[shadows]`
  cada 10 s. Ghidra: `0x2d8bd0..d80` capas con `FUN_001cebf0`+`FUN_001d3260`; `game.ovl`
  `0x1d3340/1d34d0/1d2a30` son menús/previa; la plantilla de 18 v/4 copias no es CPU de ELF.
- **Camisa Auto y suciedad PES 6 (17/12):** `FUN_088490C8(chara_obj, param_2)` cambia las
  categorías de camisa llamando a `08827324` sobre `state[cat]` (`0x13/0x14`, `0x0F/0x1D`,
  0x0B/0x1A) cuando el contador float `0x090D92B0 + equipo*0x90 + idx*8` (calculado en
  `0905EB20`/`0905EF68` y reseteado en `0905F01C/F048`) llega a >=3; NO toca `chara_obj+0x201`
  (solo valor inicial desde `ficha+0x1D bit7`). Implementado: `pes6_ps2vis_live()` en
  `ps2vis.c|h`, lectura en vivo del estado en `ps2body.c` (`hook`/`lookup_bits`) y
  `pes6_p6mbody_mesh_live()` en `p6mbody.c|h`; `vif_to_p6m.py --p6m` añade siempre ambas
  variantes de camisa aunque se use `--cats`. `tmp/lod0_both.p6m` (3 820 v/3 833 tri, 72 sec,
  validate PASS), `tmp/lod0_vis_both.p6m` (1 678 v/1 797 tri, 27 sec, PASS), harness
  `p6mbody_mesh_live` PASS (52/40 vs 50/39), previa
  `/storage/emulated/0/Download/preview_camisa_recogida_vs_suelta.png`. Suciedad: PES 6 PSP/PS2
  no la trae (quitada ya en WE10/PES6 PS2). Doc `docs/79`; falta prueba en partido real.
- **Logos propios: contenedor `assets/logos.p6pak` + PNG por mod (18/12):** nuevo
  `runtime/common/logos.c|h` (`pes6_logos_init(mods,id,root)` en `version.c` tras
  `pes6_afs_mods_load`). Formato P6PAK v1 (`docs/56`) en `<raiz>/assets/logos.p6pak` con dos
  entradas `type=5 CREST`: id 2350 = `.flg` 64×64 y id 2347 = `.flg` 32×32 completos
  (banderas 0–114 + escudos 115–285; grupo «otros» intacto); CRC32 validado y aplicado tal
  cual con `pes6_afs_slot_data` (nuevo en `afs_mods.c`: miembro o extent virtual + ITOC).
  `PES6_LOGOS=0` apaga; `PES6_LOGOS=<ruta>` fuerza `.p6pak` o carpeta de PNGs. Además se
  mantiene `mods/<id>/logos/<id>.png` (o `mods/logos`): decodifica con `png.c`, cuantiza
  banderas+escudos juntos a la paleta compartida de ≤255 colores (median cut 5 bits, alfa
  binaria <128), recompone bancos en memoria sobre base contenedor/
  `afs/0_text.afs/<slot>.bin`/disco. Parches: `PATCH_LOGOS`/`"replaces":["logos"]` en
  `patch.c|h`, validación `<id>.png` PNG 8..1024, zip a lo bruto con `logos/`;
  `tools/android_build.sh` copia `logos/`. Herramientas: `tools/logos_pack.py` (`from-iso`,
  `unpack`, `set`, `pack --base`, `info`) y `tools/logos_extract.py`. **Edición determinista
  sin re-cuantizar el banco (18/12):** `set`/`pack`/editor conservan streams zlib y entradas
  de paleta usadas por logos ajenos byte a byte; insertan el logo nuevo con coincidencias
  exactas RGBA y huecos libres, conservando alfa por entrada (`.flg` byte 0..128 → alfa
  2*a; sin umbral), y si la paleta está llena (32×32 usa las 255) solo mapean los píxeles del
  logo sustituido a la entrada RGBA más cercana. Probado London FC (escudo id 120) con
  `/storage/emulated/0/Chelsea_FC_{64,32}.png`: 64×64 exacto píxel a píxel, 32×32 con 14
  pares aproximados y 0 bytes de paleta tocados, 285 logos restantes idénticos stream+RGBA;
  contenedor generado en `/storage/emulated/0/PES6Recomp/assets/logos.p6pak` (296 128 B) y
  aplicado por el harness. `tools/logos_test.sh` ISO real: PASS (from-iso exacto, set/pack
  deterministas, round-trip, alfa suave, CRC malo rechazado, importador). `docs/80`. **Probado
  en el juego (emulador Android, run 50244353863):** workflow `emulador.yml` con `logos_b64`
  (Chelsea 64/32), `logo_id=120`, `home_slot=5`; `pes6.log`: `[logos] 0 PNG(s), container
  /storage/emulated/0/PES6Recomp/assets/logos.p6pak: 2 bank(s) applied`; capturas
  `capturas-emulador-main/cam_1.0`: `t0075.png` Select Team HOME London FC con el escudo nuevo
  en cabecera y rejilla, `t0120.png` marcador 0-0 con el escudo nuevo. Editor en PES Logo
  Maker (`PES-LOGO-MAKER`, pestaña Logos P6PAK): mismo algoritmo en Kotlin (`LogosP6Pak.kt`,
  salida byte a byte igual a `logos_pack.py set`), alfa suave y PNG 32×32 opcional; APK
  1.8.2 publicado con Actions (run 50254153073, 54s; versionCode 10802): release
  `pes-logo-maker-v1.8.2` (la 1.5.3 no instalaba sobre la 1.8.1 por versionCode menor).
- **Variantes P6M lluvia/nieve y cielo nativo (18/12):** `p6_import.py --variant V`
  (0 dia despejado, 1 lluvia, 2 nieve; sufijo `_vV` salvo v0), `p6_verify`/`p6_export`
  aceptan `--variant`; se conserva el modelo 0 de cielo (`0x2718`) en slot 8 y
  `p6mesh.c`/`ge.c` lo dibujan primero con `sky=1` sin z-test ni z-write (fondo) para que
  no tape la estructura. `weather.c` expone `pes6_weather_kind()` y `p6mesh.c` carga la
  variante 1/2 segun lluvia/nieve con respaldo a v0; `emulador.yml` genera v0/v1/v2 y
  admite input `clima`. `p6_verify` PASS en v0/v1/v2 (WARN solo texturas ausentes PS2).
  CI verde: lluvia `50227851939` (`v1 66 mallas/7256 tri`), nieve `50227859255`
  (`v2 70 mallas/7398 tri`), largo `50229552109` (`t0260`/`t0280` cielo gris nuboso
  correcto en plano amplio). Doc `docs/69`.
- **Lluvia de verano (18/12, politica corregida 19/12):** el volcado GS de PS2
  `lluvia dia verano.gs.zst` confirma lluvia diurna en verano con la misma variante PS2
  `day_rain` (v1) y cielo nuboso. En amistoso `weather.c` ya no inventa "cubierto" ni
  velo: verano despejado/lluvia, invierno despejado/lluvia/nieve (uniforme), sin tocar
  `CFG_SEASON`; `P6M` usa v1 con lluvia (kind 1) y v2 con nieve (kind 2). El cesped
  `0x2710` usa la paleta de estación en despejado (verano -5/+5/0, invierno +10/-5/+10) y
  la de lluvia (-10/-10/0) en ambas estaciones; la nieve
  arranca con los copos ya activos (0x1843C0) y el modo de lluvia es rand(3)!=0. Las
  salpicaduras y el vaho ya son 1:1 PS2 (19/12): tira de 14 vertices/12 triangulos y
  disparadores 0x99F490/0x99FAF0/0x99FC30 con textura 0x2B01; vaho 0x2b82b0/0x2b8430/
  0x2b7f40 con captura de huesos 12/13/16 en `model_render`, textura 0x26F2/CLUT 0x3cec,
  5 quads, RNG PS2 y exclusiones de motions. `tools/weather_test.c` PASS; falta replay y
  verificación visual. Docs `docs/52`, `docs/69`.
- **Camara P6M, cache de texturas GPU y CI Vulkan (18/12):** la vista P6M se captura en
  el hilo del juego con el hook `camera_set_view` (`0x0880C988`) solo cuando `camera_apply`
  (`RA=0x08839240`) la aplica (`ge.c` `main_camera_view`), porque `S.view` es identidad y
  leer `0x089D66D0` desde el hilo GE competia con pases temporales (frames oscuros/detras
  del estadio). El cache de texturas Vulkan/GL incluye el puntero `repl` en hash/comparacion
  (34 texturas 128x128 y 15 de 64x64 colisionaban y se resubian cada cuadro: 16 ms CPU
  escena); `xf_block_new` modo 1 solo compara 236..252 floats. `emulador.yml` admite input
  `graficos` (`gl|vk`). CI `50252232015` (GL, `e5aab3e`, lluvia): 66 mallas/7256 tri, escena
  8 a 29-30 fps y capturas `t0160`/`t0180` correctas sin frames oscuros. Doc `docs/69`.
- **CI final vallas/red/paneles PSP (run `50270184624`, `71bb6dc`, Vulkan lluvia):**
  `9583 minimo 28672 B (bloques 0 y 2 vacios)`, `estadio 2 v1: 63 mallas/406 secciones/
  7256 tri/60 texturas`, `[p6m] 0.02-0.04 ms/cuadro CPU escena (64 mallas, 7762 tris)`.
  Capturas `t0300`/`t0360`: red blanca, vallas con anuncios reales, sin panel gris PSP en
  el extremo; `t0480` amplia correcta. Doc `docs/69`.
- **Camara al extremo de la cancha (18/12):** los modelos 24/25 del bloque 2 del 9583
  minimo (paneles grises de esquina con textura PSP `0x2716`, UV 0.75..1 x 0..0.25) no eran
  redes: eran partes del estadio PSP visibles al llevar la camara al extremo. `serve_minimal`
  deja bloques 0 y 2 vacios y solo conserva el bloque 1 (0x274e, 0x274f red blanca,
  0x2750, 0x27d8). Doc `docs/69`.
- **Red/banderin/nieve segun GS dump y savestates PS2 (18/12):** las mallas dinamicas
  usan `0x274f` y `0x274e` (red, 2 capas) y `0x2750` (banderin rojo/azul de origen); las
  paletas de red/segunda capa se multiplican por clima con factores fijos exactos
  `(canal*k)>>8`: dia `(250,240,240)`, lluvia `(200,200,200)`, noche `(180,180,170)`,
  nieve `(40,120,60)`. `stadiums.c` rearma el 9583 minimo con las tres texturas PS2
  exactas generadas por `tools/ps2/stadium_psp_tex.py` (`stadiums_ps2tex.h`; ranura 42
  pasa a 8 bits) y `weather.c` llama a `pes6_stadiums_set_weather` en `scene3d_set_flags`;
  la red queda de un color (no dos) y verde en nieve. Doc `docs/69`.
- **Tinte de red en GE (18/12):** la reconstruccion del 9583 al conocer el clima puede llegar
  tarde (el juego puede haber leido el 9583 antes de `scene3d_set_flags`). `stadiums.c` registra
  `stadiums_swap` (`pes6_ge_add_tex_swap`) que identifica las texturas PS2 de red `0x274f`
  (64x64) y `0x274e` (128x128) por su **canal alfa** (silueta; el tinte no lo cambia) con cache
  por nombre FNV, y devuelve los texeles lineales tintados con `S.weather` (factores exactos).
  El RGB exacto no vale como firma porque hay copias con paletas propias (mismo alfa, RGB
  distinto); el banderin `0x2750` ya es rojo/azul. Doc `docs/69`.
- **Color del cesped desde GS dump (18/12):** el dump day (`tmp/gs_day/...080319.png`)
  da cesped soleado ~108/128/78 y zonas oscuras/sombra ~103/122/75; tinte `0x2710` =
  236/258/245 (base clara) y mascara de siega alfa **12** (~4.7 %), banda oscura ~102/122/76.
  Interpretacion GS: VRAM v9 en `state_start+425` (no `state_size-4MB`, que desplaza 84 B) y
  la paleta de `0x2710` en VRAM = paleta ISO + ajuste aditivo por variante: day `(-5,+5,0)`,
  rain `(-10,-10,0)`, night `(+5,+20,0)`; el P6M ya lleva los colores de vertice `V4-8`
  horneados. Doc `docs/69`.
- **Pantallas animadas, cesped mas suave y mips de red (18/12):** `0x2752` (pantallas
  `x=+-5785.6`) se conserva con TEX provisional 256x144 y `p6mesh.c` (`ad_screen`) dibuja
  un marcador animado (KONAMI, equipos, goles, reloj, GOAL!) 4 veces/s. Cesped: bandas
  oscuras alfa 16 (antes 46) y tinte `0x2710` 238/254/240 (~0.92). `stadiums_net.h` incluye
  los mips 32..1 (0x1a40 B, RGBA premultiplicado) para que la red PS2 se vea igual de lejos.
  Doc `docs/69`.
- **Vallas animadas y mipmaps P6M (18/12; corregido 19/12):** los paneles `flag!=0` del
  banco de vallas PS2 (22 en Nou Camp) usan la TEX completa 256x128 con `uv_scale=(1,0.25)`
  y `uv_offset=(0,fase)`: `FUN_001897f0` cuenta un periodo de **18 s** (0x438 VBlanks a
  60 Hz, 900 si `FUN_001cdaa0()!=0` a 50 Hz) y mueve +0.005 durante **50 VBlanks**
  (~0,833 s a 60 Hz); el primer cambio es tras 18 s de fila 0 y el offset crece, así que el
  anuncio nuevo entra por el borde inferior y sale por el superior. `p6mesh.c` ya usa
  18 s / 50/60 s y fase estática inicial (antes 21,6 s / 1 s y transición al cargar).
  Verificado con el vídeo PS2 `1000185165.mp4`: ROK→EOS/Canon a ~4,5–5,3 s y
  EOS/Canon→pesclub.es a ~22,4–23,2 s (18 s entre inicios, ~0,83 s de deslizamiento desde
  abajo); harness host: panel animado 56 tri, filas 0→1→2 con V creciente. Los 36 P6M del
  teléfono eran viejos (slot 09 sin 22 materiales animados): regenerados y copiados a
  `/storage/emulated/0/PES6Recomp/assets/stadiums/`. `mesh_draw` activa cadena de mips en
  GPU para mallas P6M (`nmip=16` sobre `t->repl` con `pes6_ge_mip_chain`), eliminando el
  moire de las sillas `0x2732` y el parpadeo negro de rejas al extremo de la cancha.
  `p6_verify` Nou Camp slot9/10 PASS; harness host 60 mallas/7087 tri/1 malla animada
  56 tri. Doc `docs/69`.
- **Red PS2 real (18/12):** la red PSP `0x274f` es hexagonal azul/blanca; no se ve asi en el
  estadio PS2. `runtime/common/stadiums_net.h` incrusta la conversion a PSP 8 bits 64x64 de la
  `0x274f` real de PS2 (malla cuadrada blanca/gris, alfa 204, 95 colores) y `stadiums.c`
  sustituye la ranura 43 del bloque 1 del 9583 minimo (`set_ps2_net_texture`). Doc `docs/69`.
- **Red de porteria blanca (18/12):** el 9583 minimo conservaba la textura PSP `0x274f`
  (ranura 43 bloque 1) azul/blanca; `stadiums.c` `whiten_net_texture()` pone su paleta RGBA
  a blanco uniforme `(220,220,220)` conservando alfa (ala 0 a negro). Doc `docs/69`.
- **Vallas PS2 con anuncios promocionales reales (18/12):** las vallas base+10 referencian
  los ids `0x283c..0x286a`, que el juego crea desde el banco `0x398e90` (tabla de 25
  entradas; `FUN_002d2f90` por estadio; defecto indice 0x11 -> entrada 6924): bloque 0 =
  texturas 256x128 `0x28a0..` (4 filas de anuncios) y bloque 1 = 47 entradas de 4 B
  `(textura, fila, flag, 0xFF)` -> recorte 256x32 por material. `tools/ps2/p6_import.py`
  (`adboard_pack_index`/`adboard_textures`, dedup de TEX por md5+bytes) ya los embebe en
  slots 9/10; `p6_verify.py`/`p6_export.py` los incluyen. Nou Camp v0/v1/v2 regenerados:
  slot9 50/50 tex (`p6_verify` PASS con WARNING solo por publico 0x2752/0x27d8/0x2774..),
  host 59 mallas/401 secciones/7087 tri; 36 P6M copiados a
  `/storage/emulated/0/PES6Recomp/assets/stadiums/`. Doc `docs/69`.
- **Vallas fuera del modelo del estadio (18/12):** en PS2 las vallas viven en el paquete
  separado `base+10` (slots 9/10); sus 47 materiales `0x283c..0x286a` no tienen textura en
  el disco PS2 y el GS no los dibuja. `p6mesh.c` elimina las texturas sinteticas 256x32 de
  vallas y omite esas secciones (`tex=-1`), conservando las vallas reales de slots 9/10
  (`0x271b`, `0x272f`, `0x274e`, `0x2717`) y la textura sintetica de publico 0x27d8/0x27d9.
  Harness host estadio 2 v0: 62 -> 54 mallas, 7087 -> 6981 tri, 59 -> 51 tex, 0 vallas
  sinteticas. Doc `docs/69`.
- **Sombras PS2: descartado el paquete del estadio (18/12):** revisado Nou Camp
  (6 variantes 7601..7670; modelos públicos/principal/base+9/vallas/extras, bloque 3 de
  partículas/cielo/luces y bloque 4 de cámaras; bancos 6913..6940/9465): ningún chunk o
  tabla cruda contiene la plantilla de 18 v/28 t (46 aristas/8 de borde) ni listas VIF de
  36/84 índices; los únicos cortes int16 10/5/3 en `b3/c0` son coincidencia dentro de los
  cuádruplos de lluvia/nieve. El blob de 416 B tiene 3 luces únicas de día y 6 de noche,
  pero no reproduce la relación afín de las 4 copias de `g033` (error ~0,36). La plantilla
  sigue en `.text`/datos de SLES/game.ovl o se genera. Doc `docs/66`.
- **Sombras PS2: tres formas y atlas 0x0081 (18/12):** `S_TEXT.AFS` no tiene máscara
  de sombra (392 TXS/1240 widgets + 29 entradas `00060100` de tablas de texto); la
  máscara está en `0_TEXT.AFS`, textura **`0x0081`** (entrada 5451, 128x128 4bpp, RGB
  0/alfa 0..100), atlas con `sombra` diagonal (1..42,1..42), `sombra de punto` redonda
  (70..121,6..57) y `sombra de estrella` X (17..110,65..126). `0x26f2` no es la de
  partida y `0x2717` es la sombra del techo del estadio. Dumps: día `g035` = silueta
  única 262 tri/144 pos (jugador) + 156/80 (balón), `TME=0`, alfa 1..22; noche `g033`
  = estrella 4x18v/28t; lluvia `g037` = 3 quads texturados bajo Lehmann (alfa 62),
  balón (55) y jugador lejano (9) con `TBP=0x3a40` = `0x0081` (PRIM=0x74, TME=1, IIP=0,
  ZTST=ALWAYS); día/noche tienen quads texturados `g036` (1, alfa34) y `g034` (2,
  24/11). UV exactas (`S/Q,T/Q`, Q en `RGBAQ`): `g036` día = `sombra`
  (u0..0.5,v0..0.5); `g034` noche = `sombra de estrella` (u0.15..0.85,v0.5..1);
  `g037` lluvia = `sombra de punto` (u0.5..1,v0..0.5). Las pasadas geométricas
  `g035`/`g033` coexisten con los quads; relación exacta pendiente en el motor.
  `gsdump_inspect.py` corregido (`_unswizzle4` PSMT4 real, CLUT PSMCT32
  intercalada, ST y división S/Q); nueva `tools/ps2/pes6_shadow_masks.py` extrae
  el atlas. Se retiraron los modos aproximados `sun/star/point` con discos
  radiales/direcciones inventadas de `shadows.c`: no usar aproximaciones; falta
  el pase texturado exacto y los datos exactos de las pasadas geométricas.
  El mismo id `0x81` existe también en `psp_0_text.afs` (entrada 5584, alfa PSP
  0..200, layout PSP): asset compartido; la copia verificada contra el GS dump es
  la de `ps2_0_text.afs` (entrada 5451). Doc `docs/66`.
- **Nieve, savestate/dump y vaho (18/12):** añadidos `Nieve.p2s`, `Nieve.gs.zip`
  y savestates de dia/noche/lluvia (extraidos en `tmp/opencode/ps2states/...` y
  `gs_nieve`, no al repo). En el GS dump de nieve (repeticion con Henry) el vaho
  es el grupo `g081`: 5 quads (20 verts, `UV 0..1`) con `PRIM=0x7D` (fan, IIP/TME/
  FGE/ABE=1), `ALPHA=0x44`, `ZTST=GEQUAL`, `TBP=0x2a80`/`CBP=0x3cec`/PSMT4 32x32,
  color `(128,128,128)`, alfas 19/16/11/6/1 y centros (134.7,227.8)..(71.6,238.8).
  Los texels son la textura **`0x26f2`** de `0_text.afs` entrada 5445 (blob
  radial blanco 32x32; cabecera en `Nieve` eeMemory `0x01d12540`); la CLUT del draw
  usa la paleta compartida de `0x2742` (`0x3cec`, grises/marrones 0..54 alfa 0x80).
  Extraible con `gsdump_inspect.py tex ... --tbp 0x2a80 --cbp 0x3cec --psm 20
  --width 32 --height 32`; preview en `tmp/opencode/snow_breath_tex.png`. Implementado en
  runtime 1:1 (`weather.c`, `weather_ps2_data.h`, `ge.c` overlay texturado): emisor
  `0x2b82b0/0x2b8430/0x2b86f0`, draw `0x2b7f40`, captura de huesos 12/13/16 en
  `model_render` (`faces.c`), textura/CLUT, 5 quads y alfas 19/16/11/6/1; `weather_test`
  PASS. Corregido después (19/12) con `anim+0x2c` en el disparador de pies, nieve en coordenadas
  lógicas PS2 con origen/paralaje exactos y quads texturados `0x2B01` (UV `0x397110`, tamaños
  12/14/16/18, RNG PS2); CI `Emulador` lluvia/nieve verde (runs `50481143968`/`50481153839`).
  Doc `docs/52`.
- **Texturas de nieve en el campo (19/12, GS dump `Nieve.gs.zip`):** el campo de PS2
  (`SLES-54362`) usa la base `0x2710` (CLUT invierno +10/-5/+10 ya aplicada) y encima,
  en orden de trozo y con `ABE=1 src-over`, `ATST GREATER 0`, `ZTST ALWAYS`, cuatro capas
  de nieve del paquete v2 (`day_snow`, grupo 7627): `0x273d` (polvo fino, 52 tri),
  `0x2712` (polvo blanco alfa 0..98, 24 tri, chunks 14+19), `0x2713` (cubierta gris/blanca
  opaca, alfa 255, 64 tri, chunks 15+16) y `0x273c` (franja exterior blanco-azulada alfa
  2..254, 94 tri de campo + 8 de cubierta a y=-102). El port las ocultaba/mezclaba mal:
  `p6mesh.c` no las marcaba `blend/ground_decal`, las ordenaba antes del césped (128x128 vs
  256x256) y `0x273c` se agrupaba con el trozo de cubierta. Arreglado en
  `runtime/common/p6mesh.c` + `ge.h` (`pes6_ge_mesh.layer`): separación plano/cubierta para
  las 4 capas, `ground_decal` sin z-test/z-write, `blend` por `alpha_any` de textura
  (0x2713 queda opaca) y orden de capas de suelo del slot 8 por orden de trozo P6M (bandas
  de siega `layer=0`, resto de slots `layer=1000`). Host real v2: 68 mallas/413 secciones/
  7398 tri; capas de nieve en orden 0x273d→0x2712→0x2713→0x273c. Doc `docs/52`.

- **Tiras azul-gris del modelo; publico si (19/12):** las tiras son el material
  `tex_1002b03` (549 tri en el paquete auxiliar PS2 `base+9`/slot 11 con UV en las filas
  gris/azul de la paleta 16x16 compartida + 10 tri en el principal), no parte del estadio;
  los GS de PS2 no dibujan esas UV constantes. El publico `0x27d8/0x27d9` del slot 11 si
  forma parte y se conserva: `p6mesh.c` carga `{8,11,9,10,0,4}`, mantiene
  `synth_texture()`/blend para ese publico y omite **solo** las secciones `tex_1002b03`.
  Host Nou Camp: 58 mallas / 385 secciones / 6532 tri / 55 tex (antes 60/402/7091), publico
  presente y vallas animadas intactas (56 tri). Doc `docs/69`. Las lineas blancas del campo
  nevado eran de un build anterior a `de54cf3`; las capas 0x2712/0x2713/0x273c/0x273d ya van
  como ground_decal sin z-test y en orden PS2 (0x2713 opaca al final), sin z-fight con el
  cesped.
- **Visibilidad del estadio P6M como el juego PSP (19/12):** `p6mesh.c` engancha
  `0882E000` (`stadium_slot_subvis`) y `0882E1A4` (`stadium_slots_reset`) para copiar los
  flags de subnodo/categoria (inicialmente 1; E1A4 reinicia) y lee cada cuadro el byte +81
  vivo de la tabla de 27 ranuras en `*(0x089F5F6C)`; `scene_mesh_draw` salta las mallas con
  `hidden`. Asi el P6M aplica exactamente las mismas ocultaciones que la logica PSP original
  (sin condiciones replicadas). `tools/ps2/p6_import.py` guarda ahora en cada seccion P6M
  `node`=ranura PSP 0..26 (base+8 conserva la ranura del bloque 2; publico base+0..7 ->
  14..17; base+9 por lado -> 14..17; vallas base+10 0/1 -> 21/7) y `cat`=categoria +0x43;
  `p6_export.py` usa el mismo mapeo. Prueba host nueva `tools/p6mesh_test.c` (PASS con Nou
  Camp real, 129 mallas/385 secciones/6532 tri/55 tex; `PES6_STADIUM_VIS=1` log opcional);
  `p6_verify` v0/v1/v2 PASS con warning solo por texturas ausentes. 36 P6M regenerados en
  `/storage/emulated/0/PES6Recomp/assets/stadiums/`; falta APK nueva para probar en el
  dispositivo. Detalle en `docs/69-p6m-paso2-runtime.md`, "Visibilidad exacta del estadio PSP
  en P6M".
- **Estadio en P6PAK v1 (19/12):** `p6_import.py stadiums ... SALIDA.p6pak` empaqueta
  entradas `type=2 MESH` con payload P6M (`id=(2<<24)|(variant<<16)|(stadium<<8)|slot`,
  CRC32, alineación 16 B); `p6_import.py inspect` lo resume. `assets.c` indexa
  `assets/stadiums.p6pak` (prioridad sobre `.p6m` sueltos) guardando offset/tamaño/CRC y
  `p6mesh.c` carga la entrada en memoria con `p6m_model_load()` y CRC. `tools/p6mesh_test.c`
  PASS con carpeta y con `tmp/stadium_02.p6pak`. Workflow Emulador y `emu_run.sh` generan y
  suben `data/stadiums.p6pak`; entrada `visibilidad=1` añade `PES6_STADIUM_VIS=1`. Doc
  `docs/56`, `docs/69`.
- **CI emulador P6PAK/visibilidad OK (19/12):** corrida `50486721496` (commit `4c1576e`,
  `clima=snow`, `camaras=1.3`, `espera=240`, `visibilidad=1`, éxito 13m31s) cargó
  `assets/stadiums.p6pak` (36 entradas, 24 635 008 B, un push) y logueó `[assets] P6PAK
  ... 36 malla(s)`; estadio v2 `140 mallas, 397 secciones, 6843 tris, 63 texturas` y 20
  cambios de visibilidad (`mallas ocultas` 9..120 de 141). Rendimiento escena 8 frente a
  corrida previa `50481153839` (mismo clima/cámara): fps medio 39.19 vs 38.84, mediana
  38.2 vs 38.2, espera 12.66 vs 14.12 ms/cuadro, GE 70.0% vs 74.9%, RSS 214 vs 208 MB: sin
  pérdida medible. Artefactos descargados en `tmp/ci_new`/`tmp/ci_prev`; `stadiums.p6pak`
  copiado a `/storage/emulated/0/PES6Recomp/assets/stadiums.p6pak`.
- **Kanji Dome (estadio 28) probado con el convertidor (19/12):** `p6_import.py` v0/v1/v2
  36 `.p6m` + `tmp/kanji.p6pak` (36 entradas, 22 743 792 B; caso borde sin ranura 0 cielo,
  slots `[1,4,5,6,8,9,10,11,12,13,22,23,24,25,26]`). `p6_verify` 12/12 slots OK en v0/v1/v2
  (solo warnings de texturas dinámicas ausentes); P6PAK byte a byte igual a los `.p6m`;
  `tools/p6mesh_test.c` admite estadio opcional y PASS con Kanji loose y P6PAK (121 mallas/
  418 secciones/8245 tri/53 tex). 36 `.p6m` copiados a
  `/storage/emulated/0/PES6Recomp/assets/stadiums/` (72 con Nou Camp). Doc `docs/69`.
- **Cuerpos P6M nativos (19/12/2026):** el runtime ya no lee `.vif` ni modelos PC/P6M1/P6M2
  para cuerpos. `runtime/common/p6mbody.c|h` es el único modulo: escanea
  `<raiz>/assets/bodies/body0996..1144.p6m`, carga bajo demanda con `p6m_file_load()` y
  sustituye el cuerpo PSP en el GE usando la pose del rig vivo `0x089AFF10`. Eliminados
  `ps2body.c|h`, `vifmods.c|h`, `vif.c|h` (movido el lector VIF a `tools/vif/vif.c|h`),
  `ps2body_ids.h` (ahora `body_ids.h`), `PES6_PS2BODY` y sus dependencias de CMake/kits/CI.
  - Pose exacta: huesos P6M `t1_00..t1_18` desde T1 viva; `t2_NN` con local del `SKEL`
    (traslacion `/2048`) compuesta sobre su padre; skin `S = (M_vivo * S_in) * invBind`,
    `S_in=diag(1/2048,1/2048,1/2048,1)` (en reposo da la escala global del juego, `cI`).
    Normales P6M negadas al GE, UV crudas `/4096`, `game_uv=1`, lotes <=8 huesos, `uid`
    estable y buffers fijos GPU; variantes `(modelo,node,cat_bits)` cacheadas. Sin `ANIM`
    embebido en partido; los `ANIM` P6M siguen disponibles para el visor.
  - Herramientas: `tools/ps2/bodies_p6m.py AFS SALIDA_DIR` convierte las 149 entradas PS2
    (bloque 0 LOD 0) a P6M FULL con SKEL/pesos/secciones y valida layout/CRC/relectura
    (`--help`); `tools/p6mbody_test.c` prueba host con rig sintetico de reposo y pose rígida
    global. CI Emulador genera los 149 cuerpos y `emu_run.sh` los sube a `assets/bodies/`.
  - Fix tras primera CI (`07a9d2a`, crash GE con >4 variantes): `mesh.batch` apunta a
    `gb[]` dentro de `body_var`; al hacer `realloc(b->vars)` se recompone en todas las
    variantes existentes. `p6mbody_test` crea >4 variantes y reutiliza la malla completa;
    PASS con ASAN.
  - Prueba real con `0_text.afs` PS2: **149/149** cuerpos `body0996..1144.p6m` generados
    y `p6m validate --profile full` PASS (3 con WARN de triangulos degenerados del VIF:
    1047/1101/1117); `p6mbody_test` **149/149 PASS**, error max ~8e-6. Los modelos
    especiales 1116/1117/1118 (24/29/38 huesos) tienen t1 17/18 con matriz cero sin pesos:
    el conversor usa identidad para ese hueso y rechaza pesos a huesos degenerados.
    Falta corrida Emulador/dispositivo con todos los cuerpos. Doc
    `docs/81-p6mbody-nativo.md`.

- **Sombras runtime retiradas (19/12/2026):** eliminada la implementación a medias de sombras
  en tiempo real (`runtime/common/shadows.c|h`, `PES6_SHADOWS`, `pes6_shadows_init`,
  `pes6_ge_set_shadow` y el callback `g_shadow` en `ge.c/h`/`main.c`/CMake). El port conserva
  solo la textura de sombra por defecto del juego PSP; `docs/78` y `docs/66` quedan como
  historial de la investigación PS2.

- **Kits licenciados de PS2 en `assets/kits.p6pak` y modelo del kit en cuerpos P6M
  (19/12/2026):** nuevas herramientas `tools/kits_ps2_pack.py` (`match`/`build`/`verify`/
  `inspect`) y tabla `tools/data/kits_ps2_psp.txt`. Datos reales: `0_text.afs` PS2 tiene 114
  equipos con entradas K (`5473+12*team+3*slot`), 113 completos emparejados por imagen con
  PSP (452 kits); imagenes PSMT8 512x256/256x128/64x128 con paleta CSM1, sin configuracion
  propia (esta en KITINFO); `kits.p6pak` P6PAK v1 `type=7 KIT` con payload P6TX fmt=8 zlib y
  `id=(7<<24)|(psp_team<<12)|(slot<<4)|part`, 1131 entradas, 44 004 281 B (~42 MiB) y un
  solo archivo en `assets/` sin carpeta; `verify` PASS 452/1131 texturas identicas a PS2.
  Runtime: `kits.c` se inicializa siempre (salvo `PES6_KITS=0`), guarda el modelo del kit
  (`KITINFO +0x3C` o `config.txt`) por bind y ordena PNG de `mods/<id>/uni` > PAK PS2 >
  textura PSP (con HD 512x256), sin tocar numeros/fuentes; `pes6_kits_bound_model()` da el
  modelo a `p6mbody.c`, que elige `body{996+model}.p6m` (respaldo por hash `body_ids.h`) y
  usa siempre UV de PS2 tambien en equipos sin licencia (option file real: 204 equipos
  activos / 816 kits, `model` 0..148, 110 distintos; Arsenal `pa`=71, London FC=0). Clave de
  reutilizacion por cuadro incluye el modelo. Pruebas host: `tools/kits_test.c` (Arsenal PAK
  512x256 HD + modelo 71/72, London FC sin PAK conserva textura del juego con modelo 0,
  `config.txt model=5` enlaza 5 y escribe KITINFO; stubs de kserv/io virtual) y
  `tools/p6mbody_test.c` 149/149 PASS con stub de `pes6_kits_bound_model`. CI Emulador
  genera `data/kits.p6pak` y `emu_run.sh` lo sube a `assets/kits.p6pak`. Doc
  `docs/82-kits-ps2-p6pak.md`; docs/45, 56, 81 actualizados. Pendiente: corrida CI/telefono.

- **Kanji Dome: variantes noche, alfa/blend GS y texturas públicas (19/12/2026):**
  GS de Kanji noche (entrada PS2 6982 = v3 `night_fine`): se extrajo de las transferencias
  GIF que el juego sube cada textura+CLUT; todas las texturas de estadio van con `ABE=1`,
  `ALPHA=0x44` source-over, `ATST=GREATER ref 0`, `TCC=1`, `TFX=0`, `ZMSK=0`. Texturas con
  alfa parcial (`0x272b/0x272f/0x2731` 38/52, `0x2714/0x2715`) salían opacas -> banda
  verde/teal y rayas marrones; `p6mesh.c` marca `partial` y mezcla (`ge.c/h`:
  `blend_zwrite` conserva Z en blends normales). Estados GS por ranura fija: ranura 1 es
  fondo/cubierta (`ATST=NEVER/AFail FB_ONLY`, `ZTST=ALWAYS` sin Z: `sky=1`, se dibuja tras
  el cielo `sky=2`); ranura 22 son focos/halo `0x274d/0x2736` (`ATST=NEVER/AFail RGB_ONLY`,
  `ZTST=ALWAYS`, `FGE=0`: `ground_decal=1, layer=2000`, último sin profundidad; antes sólo
  asomaban puntos/halo azul). `gsdump_inspect.py` `_unswizzle8` corregido al layout PSMT8
  real de la GS (ventana 128x64; 0 diffs con `0x2711`). Variantes noche 3..5: el juego PSP
  elige `tabla[2*clima+noche]` (`0x088543E8`, tabla `0x089B1754`); noche = byte
  `0x089F5F76` (nuevo `pes6_weather_night()`); `p6mesh.c` usa variante `clima+3*noche` y
  precarga las 3 del día/noche actual. Retirados el ajuste aditivo hardcodeado de CLUT
  `0x2710` (era de Nou Camp; Kanji noche tiene la paleta base exacta) y el overlay
  sintético de siega; queda textura+V4-8 reales (y recorte Z del césped / `0x274e` decal).
  `p6_import.py` resuelve públicas `0x2774..0x277a` (banco 6913 por nodo) y
  `0x27d8..0x27da` (banner 9464/0x16e) con materiales por `(tex_id,node)`; `p6_export` y
  `p6_verify` usan el mismo resolvedor (`p6_verify` Kanji v0/v3/v5 PASS, WARN sólo 0x2752).
  Público por defecto nivel 3 (`PES6_STADIUM_CROWD=0..3`). Assets: Kanji 72 `.p6m` v0..v5
  y `stadiums.p6pak` Nou Camp 72 entradas (57 261 008 B, SHA-256 `be24c485...`) copiados a
  `/storage/emulated/0/PES6Recomp/assets/`. `p6mesh_test` PASS día/noche Kanji y Nou Camp
  (`PES6_TEST_NIGHT=1`). Doc `docs/69` y corrección en `docs/52`. Pendiente: niebla PS2
  por vértice, CLUT dinámica de `0x2724` (se omite) y APK nueva para probar en teléfono.

- **Cabezas P6M: PES 6 PC cara+pelo en un P6M y `assets/heads` (19/12/2026):**
  `tools/cara/pc_face.py CARA.bin SALIDA.p6m [--pelo PELO.bin]` lee ambos `.bin` y escribe un
  P6M FULL con materiales `cara` (0x9001) y `pelo` (0x9002), texturas embebidas, 15 morphs y
  `part[3]`; suelda duplicados exactos pos+UV dentro de cada malla (Adebayor 514->244 v / 336
  tri, pelo 246/290; `p6m validate --profile full` PASS). PES 2021 ya suelda cara+cuero
  cabelludo en `cara` y empaqueta todo en un P6M; ambos destinos pasan a
  `assets/heads/<id>.p6m`. `runtime/common/mesh.c`: `fill_pieza_pack` conserva `part[3]` en
  `PK_CARA` y `pes6_mesh_scan_native()` escanea solo `<root>/assets/heads` (ya no
  `assets/{faces,hair,mouth,eyes,eyeline,eyelash,eyeocclusion}`); mods Kitserver `mods/faces`
  y `mods/hair` siguen. Prueba host con pack PES 6 PC y Valderrama PASS. Requiere APK nueva y
  mover los assets instalados de `assets/faces/` a `assets/heads/`. Docs 49 y 69.

- **Normales autoradas FMDL en caras/pelo P6M; se retira unlit (19/12/2026):** se revirtió el
  flag `MATL.flags bit0` y su uso en runtime/convertidores/visor: GE y `p6m_view` vuelven a
  iluminar normal. `fmdl_face.fmdl_normales()` y `fmdl_pelo.fmdl(..., con_normales=True)` leen
  las normales reales `use=2` (half4) del FMDL. `fmdl_cabeza.py` las lleva al espacio del cuerpo
  con la inversa traspuesta exacta de la escala + giro de cabeceo, interpola en `recorta` y solo
  recalcula las normales geométricas de los triángulos tocados por `alinea_cuello_al_aro`; la
  solapa copia la normal del borde; `bloque()` no promedia normales. `p6m_a_runtime.py` conserva
  normales al espacio de cara y suelda solo duplicados exactos pos+UV+normal. Pruebas:
  `tmp/test_norm/1475.p6m` 6 924 v/9 917 tri y `3915.p6m` 6 467/10 419,
  `p6m validate --profile full` PASS 0 avisos; host OK; `fmdl_pelo.py` PASS con normales
  autoradas. Regenerar `assets/heads/*.p6m`; sin cambios de luces GE. Docs 49/69.

- **Cuerpos P6M de PES 6 PC (20/12/2026):** los kits GDB de `mods/uni` son de PC y no
  casan con el UV del cuerpo PS2/PSP. Nuevo `tools/ps2/bodies_p6m_pc.py` (con `--help`) lee
  las entradas `996..1144` de `0_text.afs` de PES 6 PC (LOD 0, magia `20050420`), escribe
  P6M FULL con geometria/UV/pesos/normales/grupos PC, traduce las puertas de visibilidad PC
  a categorias PS2/PSP (`GATE_TO_CAT`, medidas emparejando los 149 PC con los 149 PS2) y
  copia los 19 huesos `t1_00..t1_18` de una plantilla P6M (los padres PC coinciden).
  Normales PC: vector float normalizado por su longitud y pasado a `(-nx,-ny,+nz)/|n|`
  (el factor ~8 del PC es escala de almacenamiento); si la cruda es cero se calcula de los
  triangulos incidentes (suma de areas, cross normalizado, invertida a la convencion P6M
  interior), y los triangulos de area exactamente nula (placeholders colapsados de
  1116/1117/1118) se descartan: no hay vector fijo inventado. Posicion `(x,y,-z)`, winding
  P6M invertido. Datos reales: 149/149 convertidos desde
  `/storage/emulated/0/PES6 PC/dat/0_text.afs`; `p6mbody_test` **PASS 149/149** (error max
  8e-6); `body0996` PC = 3614 v / 3700 tri / 75 secciones /
  19 huesos / 223 440 B. Copiados los 149 P6M PC a
  `/storage/emulated/0/PES6Recomp/assets/bodies/` (33 MB, sustituyen a los PS2). Doc
  `docs/83-cuerpos-p6m-pc.md`. Pendiente: prueba visual en partido.

- **Kits PC de todos los equipos del juego en `assets/kits.p6pak` (20/12/2026):** solo UV de
  PC. La lista canonica es la tabla de equipos del EBOOT (`0x089AA89C`, 277 ids con kit
  `0..276`), volcada por `tools/pes6_team_table.py` a `tools/data/pes6_teams.txt`; un
  `GDB/uni/map.txt` **no** define los equipos del juego (se filtra contra esa tabla y se
  informan los que falten). Nuevo `tools/kits_pc_pack.py` (`build`/`verify`/`inspect`/
  `coverage`; `--gdb` repetible): PAK P6PAK v1 con tipos nuevos `8 KIT_PNG` (PNG exacto o
  normalizado sin perdida desde PNG entrelazado/BMP: kit parte 0 y guantes `64x128` parte 2),
  `9 KIT_CFG` (`config.txt` del kit) y `10 KIT_ASSET` (fuente, numeros, paletas
  shirt/shorts, mascara, overlay). Con `GDB.zip` real: 221/277 equipos (todos los `0..203` y
  extra `204..220`; 882 ranuras, 207/214 sin `gb`), 4720 entradas, 153 166 719 B, `verify`
  PASS; faltan los 56 ids `221..276` (ML/All-Stars/selecciones/hidden: no hay kit PC en la
  fuente, no se inventa). `kits.c` lee esos tipos (`pak_load_data`, `pak_part_image`,
  `kit_cfg_load`/`kit_model`/`db_apply`/`numbers_load`/`font_image`/`num_palette_pak`/
  `parts_load`), mantiene prioridad `mods/<id>/uni` > PAK PC > textura del juego, y conserva
  el `type=7` PS2 legado solo como lectura. `png.c` anade `pes6_png_load_indexed_mem`.
  **Letras grises de Arsenal corregidas:** la hoja de fuente original PSP/PS2 usa el indice
  14 = gris 191 de relleno; el `font.png` PC de Arsenal tiene blanco 255 y ahora va en el PAK
  (`KIT_ASSET` 0) -> `kits_test` reconstruye la hoja de fuente con relleno `ffffff`, y los
  numeros con su PNG/paletas. `tools/kits_test.c` captura las hojas virtuales y las decodifica
  (numeros 16x8 swizzle, fuente lineal). CI Emulador descarga `kits.p6pak` y `bodies.tar.gz`
  (149 P6M PC) de la release `pc-data` (ya no genera cuerpos/kits PS2). Doc
  `docs/84-kits-pc-p6pak.md`; docs/82 marcado como legado. Pendiente: probar en dispositivo
  con APK nueva (la antigua no entiende los tipos 8/9/10).

- **Tono de piel PES 6 en el convertidor de caras (20/12/2026):** nuevo `tools/cara/tono_piel.py`
  (cabecera/`--help`) recolorea SOLO la piel de `face_bsm_alp` con máscara HSV determinista
  (conserva labios, pelo, ojos, cejas, barba y detalles finos byte a byte; alfa intacto).
  Tonos de referencia medidos con esa máscara y k-means k=4 sobre las 1047 texturas de cara
  32×64 por defecto de `0_text.afs` PES 6 PSP: 0 blanca (192,137,120), 1 trigueña
  (179,127,101), 2 morena (131,91,66), 3 negra (83,61,47). Integrado como `--piel-tono 0..3`
  en `fmdl_cabeza.py`, `pes2021_a_p6m.py` y `pes2021_a_cara.py` (sin flag no cambia nada).
  Prueba real: atlas de `1044.p6m` en los 4 tonos (mediana = objetivo, 269280 px no piel
  idénticos) y `pes2021_a_cara.py --piel-tono 1` con `mod_134845` (5 149 v/7 975 tri, 6 mat/
  6 tex/15 morphs, `p6m validate --profile full` PASS; solo cambia la textura de piel).
  Doc `docs/49-mallas-p6m1.md`. Sin cambios de runtime/APK.


- **Conversor de caras PES 2019/2020/2021 en el menu (20/12/2026):** `Datos > Conversion`
  incorpora el tipo **Caras PES 19/20/21** (`PES6_CONV_PES2021`) con filas de color **Tono
  de piel** (Original, 0..3) y **Color de ojos** (00..10; defecto 01 marron), con
  `pes6_conv_start(type,in,out,skin_tone,eye_color,...)`. Implementacion nativa C en
  `runtime/common/pes2021face.c`, `pes2021_fmdl.c/h`, `pes2021_ftex.c/h` y
  `pes2021_morphs.h` (generado por `tools/cara/morph_tabla_c.py`), con `third_party/bcdec`
  para BC7: FMDL/FPK/CPK/CRILAYLA, FTEX DXT1/DXT5/BC7, face_diff, rig/pesos, corte de
  Nico, auto-ajuste al aro (misma funcion/limites que Python), solapa, morphs, soldadura,
  color de iris y tono de piel selectivo. Entrada: carpeta de mod extraido o carpeta con
  subcarpetas-mod (el nombre debe llevar el id PES 6); dt00 se busca en `PES6_DT00`,
  entrada, Descargas y `PES6Recomp`. `CMakeLists` Android/desktop actualizados. Prueba
  host `tools/pes2021face_test.c`: mod 134845 (PES 2020 DP5 y PES 2021 DP2) ->
  5101 v / 7984 tri / 6 mat / 6 tex / 15 morphs, `p6m validate --profile full` PASS 0
  avisos, `hueco_max 0.0000 u`, textura de piel identica a Python con tono 1; `assetconv`
  host 1/1 ok -> `134845.p6m`. Docs 49/55. Requiere APK nueva; no probado en telefono.

## Fintas de PES 2021: ya investigadas (22/12)

No volver a descompilar: `docs/87-fintas-pes2021.md` (cómo arma cada finta: comando, variante por
habilidad, clase de velocidad, sector, ritmo) y tablas en `docs/data/` (regenerables con
`tools/pes2021_fintas.py`). Botones y toques del balón en `docs/data/` (tools/pes2021_fintas_mando.py). Balón entre toques y lectura del mando: docs/87 §12.1, §13 y §13.1 (lo no verificado).

Aprendido (22/12):
- El balón de PES 2021 no lleva velocidad fija por toque: va de su posición actual + (`balón[toque+1]` −
  `balón[toque]`) en los cuadros que faltan; el último toque añade factor de fuerza y azar (docs/87 §12.1).
- El doble toque desplaza el balón 163 cm (en carrera) y 170 cm (salto seco) entre sus dos toques, a escala 1.
- `halt_baddata` en Ghidra = código en `.impdata` sin importar; se lee añadiendo esa zona (docs/87 §14.1).

## Estadio de PES 6 PC: público, pantalla y vallas (24/12, sin commit)

- Detalle en `docs/88-estadio-pc-publico.md`: fuentes PC, banco de público `P6CR` v2, composición
  por colores de equipo, ganchos nuevos, orden de dibujo y pendientes.
- Probado solo en el port de escritorio (Nou Camp). El conversor de PC sigue fuera del repo.
- `0x2774..0x2778` ignoran a propósito la ocultación por subnodo (pedido del usuario).

## Conversor nativo de caras PES 2019/2020/2021: cierre sin dt00 (25/12/2026)

- Causa: `m_skin`/`m_lash` se inicializaban despues de los primeros `goto done` de
  `pes6_pes2021face_convert_mod` (`runtime/common/pes2021face.c`); si fallaba la carga
  (p. ej. falta `dt00_x64.cpk`), el cleanup liberaba punteros indeterminados y cerraba la app.
- Arreglo: declararlos a NULL antes del primer `goto`. Ahora devuelve error y la app sigue.
- Interfaz: `Datos > Conversión > Caras PES 19/20/21` tiene fila **dt00_x64.cpk** con
  navegador de archivos `.cpk`; si falta, Convertir abre el selector en Descargas. El archivo
  elegido se pasa a `pes6_conv_start` y se fija `PES6_DT00`.
- Prueba ASAN con Ronaldinho 134845 DP2 de Descargas: sin dt00 error limpio; con los datos
  comunes de PES 2021 inyectados -> 4969 v/7769 tri/6 mat/15 morphs, `p6m validate --profile full` PASS. Falta APK.

## Tela en GPU por lotes (25/12/2026)

- Causa de los bajones con la tela en Vulkan (`pes6.log` Adreno 650): un dispatch por jugador,
  pase y subpaso (484/cuadro normal; 14 520 en un settle de reinicio). Al perder un vblank
  los subpasos se doblan y el registro extra en el hilo GE realimenta el cuadro a 30 fps.
- Arreglo: tabla de trabajos por tela en la arena del frame y un dispatch por pase con rejilla
  `(elementos/64, trabajos)`; `cloth.comp` lee la entrada con el índice de workgroup Y. Mismo
  orden de pases, relojes y valores; 24 dispatches/cuadro normal y 662 en un settle de 60.
- Verificado: `glslangValidator` OK y `ge.c` con Vulkan pasa sintaxis (CI); pendiente APK y prueba en dispositivo.

## Tirones de ~800 ms en menús y partido (25/12/2026)

- Log Adreno 650: `[slow]` de 576–1238 ms con `waiting for GE` ~800 ms y `GE thread busy` bajo,
  cada ~300 presents también en menús. Causa: `ge_vk: memory` llamaba a `vkGetPipelineCacheData`
  en el hilo GE cada 300 cuadros; también `vk_cache_save` y el append de `.keys` escribían en el
  hilo GE. En Adreno esa consulta al driver bloquea cientos de ms.
- Arreglo `runtime/common/ge_vk.c`: caché binario precargado en el hilo principal al arrancar,
  sin consulta al driver en `ge_vk: memory`, sin guardado binario en caliente y `.keys` escrito
  por un hilo aparte desde memoria. Verificado sintaxis Vulkan; falta APK.


## Vulkan headless de escritorio (25/12/2026)

- `runtime/desktop` compila con `-DPES6_VULKAN=ON` el rasterizador Vulkan sin ventana
  (`PES6_HAVE_GL`, `PES6_USE_VK`, `PES6_VK_HEADLESS`; shaders SPIR-V con `glslc` o
  `glslangValidator` y `tools/spv2c.py`). Sin SDL2 el host usa los stubs de `window.h`.
- `PES6_GPU=1` (o `--gpu` sin `--window`) enciende `ge_vk.c` sin swapchain;
  `pes6_ge_gl_present` espera a la cola y avanza `G.fidx`. `PES6_VK_LIB=/system/lib64/libvulkan.so`
  carga el Vulkan de Android desde Termux (Adreno 650). `psp_display_on_vblank` y
  `psp_display_on_flip` (en el hilo del juego) drenan callbacks, miden y presentan cada
  fotograma; `pes6_ge_pump` entrega callbacks del hilo GE.
- Variables: `PES6_GE_SCALE`, `PES6_WIDE=<ancho/alto>`, `PES6_REALTIME=1`,
  `PES6_BENCH_VBLANK=V`/`PES6_BENCH_SPLIT=S`, `PES6_GE_ASYNC=0`; siguen valiendo `PES6_INPUT`,
  `PES6_CAPTURE_AT`/`PES6_CAPTURE`, `PES6_STOP_AT`, `PES6_GPU_FINISH`, `PES6_GL_TIMING` y
  `PES6_SLOW_LOG`. Detalle y comandos en `docs/43-vulkan.md` ("Vulkan sin ventana en escritorio").

## Fintas: croqueta normal e interrupción por la CPU (25–26/12/2026)

- Croquetas normal, inversa y diagonal: el primer toque rueda con `flick_roll` al último key y el cuerpo retrocede
  0,35 m entre ambos (el balón cruza por delante de las botas, no entre las piernas; en la diagonal ese primer vuelo
  va con `+0x67 = pasos` para que el propio cuerpo no lo corte). El segundo toque ya no busca destino: al cumplirse
  `flick_dt_met` se aplica `flick_kick` con la velocidad horizontal real del pie (`flick_track_feet` /
  `pes6_chara_feet`) y la velocidad del toque ligero nativo con la velocidad media del clip (`flick_clip_speed`),
  `+0x67 = 10` pasos, salida con el rumbo del golpe y `n1`/`sprint` para el regate. Diagonal usa `from = 10` como la
  normal. Salto conserva su toque anterior. Detalle en `docs/87` («Croquetas normal, inversa y diagonal: segundo
  toque físico del pie»).
- Interrupción: `flick_watch` suelta al jugador si `PES6_LAST_TOUCH`/`PES6_BALL_OWNER` pasan a otro. Normal e
  inversa dejan el balón libre entre los dos toques; tras el segundo golpe la protección dura solo 10 pasos para que
  la bota que golpea no lo alcance; el rival lo puede robar después (visto: jugador 22, tipo 10, en `v872`). El
  sombrero sujeta el balón con la posición, no con la protección.
- Verificado en headless de escritorio sin cuerpos P6M (`PES6_IO_ROOT=tmp/flick_io_np6m`, Barcelona-Athletic,
  `8@755`): normal/inversa segundo toque en cuadro 33 (6,53 m/s), diagonal en cuadro 42 (5,91 m/s), regate de salida
  4,94 m/s (20/20/22 pasos). Previa solo de las tres con zoom: `/storage/emulated/0/Download/previa_croquetas_v3.mp4`
  (copia `tmp/preview/previa_croquetas_v3.mp4`, 5,75 s, 960×540, 60 fps). El stick derecho se da relativo a la mirada
  del jugador (`+0x26`), no a la pantalla. Falta prueba en dispositivo.

## Física de camisetas retirada (29/12/2026)

Pedido del usuario: ya no se utiliza. Se borraron `p6mcloth.c/.h`, `cloth_vk.h`, `cloth.comp`, sus
pruebas, la opción del menú y los enlaces de descriptor que usaba. No reintroducirla; las secciones
anteriores sobre tela (y docs/86) quedan como registro.

## Requisitos actuales y manifiesto Android (31/12/2026)

- La APK Android usa **siempre Vulkan 1.1** (`PES6_USE_VK`, `runtime/common/ge_vk.c` pide
  `VK_API_VERSION_1_1`); no hay backend OpenGL en Android. El manifiesto declara
  `minSdkVersion 29` (Android 10), `targetSdkVersion 34` y
  `android.hardware.vulkan.version = 0x401000` (Vulkan 1.1.0); se quitó `glEsVersion` obligatorio.
- Requisitos de uso y compilación en `README.md`, `docs/14-android.md` y `docs/35-apk-iso.md`;
  `tools/android_build.sh`, `tools/android-termux.cmake`, `runtime/android/CMakeLists.txt` y
  `.github/workflows/vulkan-check.yml` compilan contra API 29. Ya no existe la variable `VULKAN`
  del script de build (antes se documentaba en `docs/43`).

## Recorte del plano cercano en Vulkan (31/12/2026)

- `gl_ClipDistance` en `ge.vert` hacia caer el driver Vulkan de Mali (`libGLES_mali.so`,
  `cmpbe_v2_compile_multiple_shaders`, SIGSEGV en `vkCreateGraphicsPipelines`). Ahora `p.z + p.w` va
  como varying `v_clip` a `ge.frag`, que descarta con `discard` solo en la variante `PROG_CLIP`
  (constante de especializacion `CLIP_NEAR`) de los dibujos que cruzan el plano cercano. Detalle en
  `docs/43-vulkan.md`.

## Fintas SkillClipSpec y controlador híbrido (31/12/2026)

- Pipeline nuevo: `tools/fintas_skill.py` (`bake`/`validate`/`audit`, `--help`) hornea y valida manifiestos SkillClipSpec por clip desde los `.mot/.root/.ball/.foot` privados; 14 manifiestos reales en `tools/data/fintas_skill/`, reporte en `build/fintaskill/metrics.{json,csv}`. Guía: `docs/feints-calibration.md`; auditoría/resultados: `docs/95-fintas-skillclip.md`.
- Runtime: `runtime/common/skillclip.h|.c` (carga JSON, curvas de contacto `0->1->0`, `maxSnapDistance` con steering correctivo, `playRate` acotado, `footLocks`, release impulso/spin). `rules.c` lo activa solo si existe `assets/animations/feints/skillclips/<id>.json` o `PES6_SKILLCLIPS`; `PES6_SKILL=0` lo apaga. El overlay de debug es el dedicado `runtime/common/skillclip_debug.h|.c` (se registra directo en el GE); `weather.c` **no** interviene en fintas. CMake desktop/Android incluye `skillclip.c` y `skillclip_debug.c`.
- Prueba host: `bash tools/fintas_skill_test.sh` (valida golden, compila `tools/skillclip_test.c` con gcc y prueba los 14 manifiestos: PASS; sin clips privados también pasa). Clasificación corregida el 01/01/2027 (ver sección siguiente): golden familia `arcoiris` (`arcoiris`, `arcoiris_parado`, `arcoiris_flick`); problemáticos REJECT: `doble_toque`, `tunel_*`, `control_*`, `sombrero_recibido`, `arcoiris_atras`. Sin APK ni prueba en partido en esta sesión.

## Overlay de fintas independiente de weather (01/01/2027)

- **Regla permanente:** `weather.c` no se usa nunca para fintas (ni overlay ni captura de pies);
  el overlay dedicado es `skillclip_debug.c` y la captura de tobillos es `chara_feet.c`.
- `runtime/common/skillclip_debug.h|.c`: estado y dibujo del overlay de debug de fintas
  (trayectoria, balón, destino, impulso y `footLock`) salen de `skillclip.c` y ya no pasan
  por `weather.c`; se autorregistran en el GE con `pes6_ge_add_overlay` solo cuando
  `rules.c` los activa con `PES6_SKILL_DEBUG=1` y manifiesto cargado.
- `runtime/common/ge.h|ge.c`: `pes6_ge_set_overlay` sigue siendo el overlay base (clima) y
  se añaden `pes6_ge_add_overlay`/`pes6_ge_remove_overlay` (hasta `PES6_GE_OVERLAY_SLOTS`=4
  extras independientes) con colector común y `OVERLAY_MAX` 8192→16384. `ge_rec.c` envuelve
  el colector agregado en un bloque `'O'` y al reproducir deja `rep_overlay` como base sin
  extras. `weather.c` queda sin include ni llamada a fintas.
- CMake desktop/Android añade `skillclip_debug.c`; `tools/fintas_skill_test.sh` sigue
  pasando en host y `.github/workflows/fintas-skill.yml` comprueba la sintaxis de
  `skillclip_debug.c` con y sin `PES6_SKILL_NO_GE`. Compilación de escritorio/Android y
  prueba en dispositivo pendientes de CI/APK.

## Fintas: .mot verificado y malla real de bota (01/01/2027)

- `tools/fintas_skill.py` deja de inferir el `.mot`: lee el descriptor PES 6 PS2 tipo 2
  verificado (u32 en `+0x18` → bloque `0x20011119`, flags `0x20000002`, `max_time` f32,
  tabla `u32 N` + pares tiempo/offset; la entrada `j` da el tiempo de la clave `j+1`, clave
  0 en t=0 y centinela 0 al final; 164 B/clave) y valida magia, flags, contigüidad de
  claves, offsets, tiempos crecientes, `max_time == última clave` y centinela. Corrige la
  lectura anterior, que desplazaba los tiempos una clave y descartaba la última.
- La puntera ya no es una esfera alrededor de `t1_12/t1_13`: `read_foot_mesh()` extrae del
  P6M los triángulos de bota rígidos a esos huesos (peso 128, un único hueso), los posa con
  el cuaternión global del pie y mide la distancia exacta punto-triángulo (Ericson) a la
  superficie del balón menos su radio; el suelo del modelo es la Y mínima del P6M en reposo.
- Manifiestos y métricas regenerados: golden `arcoiris`/`arcoiris_parado`/`arcoiris_flick`
  sin REJECT (WARN por hueco 0,076–0,099 m); `doble_toque` y `arcoiris_atras` pasan a
  REJECT por hueco 0,106/0,108 m; `fintas_skill_test.sh` valida la familia arcoiris como
  golden y re-hornea `arcoiris_parado`/`arcoiris_flick` con el decodificador estricto.
  Siguen pendientes: contactos con rivales en el horneador y prueba en dispositivo.
- Docs: `docs/95-fintas-skillclip.md` §2/§4/riesgos y `docs/feints-calibration.md`.

## Fintas: huecos de auditoria cerrados (01/01/2027)

- Baker: `exitVelocityError` ya no es constante 0.02; compara `|impulse|` contra `footSpeed` en
  `exit_touch` (`0.0000-0.0008`); `validate` lo recalcula desde `contacts[]`. Manifiestos
  regenerados solo en esa metrica. `skillclip_limit_target` ignora entradas no finitas y no
  toca el destino fuera de ventana.
- Pruebas: `tools/skillclip_test.c` cubre NaN/Inf, Δp/Δv por tick con playRate acotado,
  steering por `maxSnapDistance`, residual nulo tras la ventana, release acotado y residual
  de `footLock` simulado; `tools/fintas_skill_test.sh` imprime baseline->newFootSlipXZ/Y y
  falla si empeora (CI `.github/workflows/fintas-skill.yml` ya lo ejecuta).
- Auditoria exit_touch/flick_blend_to: SkillClipSpec no deriva velocidad de hueso por frame;
  release usa impulso/spin horneados, playRate acotado 0.85-1.15 y `flick_clip_speed`/`flick_root`
  limitan ticks e indice; no hay camino de spikes por frame drops. Detalle en docs/95 §8.

## Diagnóstico de avisos repetidos de p6mbody e inner (01/01/2027)

- `[inner] camiseta/piel/sin color/puestos/sin jugador` se imprimía cada 10 s con todos los
  contadores a 0 porque solo se comprobaba `pes6_inner_any()` (hay ids en `config/inner.txt`), no
  que alguno de esos jugadores se hubiera dibujado en la ventana. Ahora solo se imprime si algún
  contador es distinto de cero; los ceros significan que ningún jugador con inner está en la escena.
- `[p6mbody] bloque ... otro cuerpo en la misma memoria` no es una colisión de punteros: la firma
  de vértices del trozo cambió en la misma dirección y tamaño (`range.sig`), o sea el juego
  reasignó ese trozo a otro cuerpo; el runtime reinicia los candidatos del bloque una vez por
  vblank y lo reidentifica (`identify`). El aviso por trozo se sustituye por una línea agregada
  cada 10 s (`trozos reasignados a otro cuerpo: N (ultimo bloque/trozo)`), junto al recuento
  `bloques reusados por otro cuerpo`.
- Sin compilación local (regla del proyecto): pendiente de CI/APK para ver las trazas limpias.
