# 53. Cámara del partido de PES 6 PS2 (en curso)

Fuente: `SLES_543.62` (PES-PSP, rama `main`) y `OVER.AFS` de PS2 (release `2.0` de PES-PSP, `game.ovl` = entrada 9, base `0x930000`).
Ghidra 11.2 + extensión `ee-reloaded` (id de lenguaje en minúsculas: `r5900:LE:32:default`; el ELF se importa solo y `game.ovl` como binario en `0x930000`).

## Mapa PSP → PS2 (módulo de cámara genérico, está en el ELF)
| PSP (EBOOT) | PS2 (ELF) |
|---|---|
| `camera_update_matrices` 0x0880C9C8 | `0x0012A110` (proyección desde la focal) |
| `camera_set_view` 0x0880C988 | `0x0012A0D0` |
| `camera_set_fov` 0x0880C7BC | `0x00129EB0` (focal en `0x003FB0F0`) |
| `camera_apply` 0x088391EC | `0x001A3940` |
| `camera_build_view` 0x08839348 | `0x001A3AC0` (look-at) |
| `camera_update_orientation` | `0x001A3C90` |
| objeto de cámara `*0x089F62F4` | `*0x005203B4` (near, far, fov, viewport +0x10, vista +0x70) |
| ojo / objetivo 0x089F64E0 / F0 | `0x00520590` / `0x005205A0` |
| bloque proyección / vista | `0x003FB1B0` / `0x003FB230` (= PSP 0x089D6650 / 66D0, mismo desfase) |

Setters en el ELF: ojo `0x1A55F0` (x,y,z) y `0x1A5620` (ptr); objetivo `0x1A5520` y `0x1A5550`; distancia/focal `0x1A5670` (mín. 200); near/far `0x1A56D0` (mín. 1 y +100).

## Dónde se decide la cámara
- Cámaras de cinemática/repetición: ELF `0x1FD000–0x2B7E80` (~100 llamadores de los setters; nombres `Comn*` en strings).
- Cámara por defecto `0x272650`: near 50, far 16000, focal 1430, ojo (0, −10000, 5000), objetivo 0.
- Cámara del partido: máquina en `game.ovl` (p. ej. `0xB9F870`, estado en `0xCBCE2C/2D/2E`, ojo/objetivo guardados en `0xCBCE40…0xCBCE70`). Llamadores de los setters en `game.ovl`: `0xB9F8FC, 0xB9FBA4, 0xBA1474, 0xBB62F4, 0xBB6770, 0xBBC778, 0xBBCC98, 0xBBCF28, 0xBD1690, 0xC98A70`.

## Lo leído en `game.ovl` (11/12 noche)
- `0xB9F870` es el cuadro de la cámara: tipo en `0xCBCE2C` (0–16 y 0x11–0x13 son tipos con trayectoria), modo/fase en `0xCBCE2D/2E`, ojo propio en `0xCBCE40`, objetivo en `0xCBCE50/60`.
- Las trayectorias se evalúan con la función del ELF `0x1A4210` (spline) usando una tabla de punteros por tipo en `0xCBCFBC` (en BSS: la rellena el código al arrancar, no está en el overlay).
- Distancia del partido: `0x1A5670(clamp(k·f·0.2/11.2, 500, 3000))` con `f` suavizado `0.95·f + 0.05·g` y `g = 0xBB6B60(base)`; `g` mezcla `base` con 5 (fuera de campo) o entre 9 y 7 según `(x/13465)²` y `(y/8729)²` (13465 × 8729 = medio campo ×2 de la cancha PS2).
- Transiciones: mezcla `lerp(t)` con `t=(c/30)²`, ojo suavizado a 0,1 por cuadro (`0x3DCCCCCD`).
- Los tipos 0x11–0x13 usan la trayectoria; los demás, la función de ojo/objetivo por tipo (`0xBB70F0` no es esa: es de animación de jugador).

## Resultado de la búsqueda estática (15/12)
- La cámara de PS2 es **de datos**: cada tipo (`0xCBCE2C`) apunta a un «movimiento de cámara» (posición/rotación por cuadro, fov en `+0x60`, near/far en `+0x68/+0x6C`) que el ELF evalúa con `0x1A4210` (inicio de trayectoria `0x1A4740`). La tabla de punteros `0xCBCFBC` se rellena al cargar; el overlay solo la lee (`0xB9F784`, `0xBA0114`, `0xBA104C`).
- Los registros `Comn*` del ELF (0x3B9000–0x3BD000) solo los usan cinemáticas (tarjeta, córner, cambio…), no el partido.
- Para sacar los valores reales falta localizar los archivos de movimiento de cámara en `0_text.afs` de PS2 (release `Ps2` de PES-PSP) o el cargador que rellena `0xCBCFBC`.

## Movimientos de cámara en `0_text.afs` de PS2 (15/12)
- Entradas con zlib tras 24 B de cabecera; cada movimiento empieza con el magic `0x20011207` (+8 = duración en cuadros, `+0x10` tiempos de claves, `+0x14` máscara de canales). Entradas con movimientos: 65, 85–93, 210–211, 267–287, 325–326, 390–391, 394, 397, 407, 472–483, 609 (974 en total).
- Todos duran 98–1500 cuadros (240, 300, 360, 750…): son **cinemáticas** (gol, tarjeta, cambio, repetición), no la cámara de juego. Los tipos 0x11–0x13 de `0xCBCE2C` reciben su movimiento por mensaje (`0xBA16C0` escribe `0xCBD000/04/08`).
- La cámara de juego (tipos 0–16) se calcula en código de `game.ovl`; sigue sin leerse la función por tipo (la llamada `0xBB7100(tipo, 0xCBCE40)` del cambio de tipo en `0xB9F864`).

## Falta
Leer en `game.ovl` las tablas de distancia/altura/ángulo por tipo de cámara (Wide/Normal…), comprobar en PSP el equivalente (`game.ovl` PSP) y portarlo al gancho `camera_build_view` (`rules.c`) con la matriz de vista, no con la focal.
Scripts: `tools/ghidra/{LuiFind,Callers,DecompList,DecompCreate,FuncRange}.py`.

## Tipos de cámara PS2 medidos (estados ARMSX2, saque inicial, 2026-12-15)

Focal 1430, near 50, far 16000 en los cuatro. Ojo (x=0, y altura, z profundidad) / objetivo:

| Tipo | ojo y | ojo z | objetivo y |
|---|---|---|---|
| Corta | −2432 | 7417 | −142 |
| Intermedia | −3835 | 9439 | −128 |
| Larga | −5800 | 12426 | −100 |
| Amplia | −6735 | 15894 | −100 |

## Resuelto (15/12): los tipos PS2 ya están dentro del juego PSP
Hallado con PPSSPP headless (`--debugger`, punto de memoria sobre el ojo `0x089F64E0`): en partido lo escribe `0x0887D130` → `0x0887B160`, la **función de cámara de juego del EBOOT** (igual en PS2), que elige por el tipo `0x08A2FF4B` una fila de la tabla **`0x089C0E7C`** (0x12 B por tipo; shorts: `[0]` máx. desplazamiento, `[1]` objetivo y, `[3]` ojo y, `[4]` ojo z, `[5..6]` límites z, `[7]` límite x, `[8]` divisor x):

| Tipo | objetivo y | ojo y | ojo z |
|---|---|---|---|
| 0 Corta | −142 | −2432 | 7417 |
| 1 Intermedia | −128 | −3835 | 9439 |
| 2 Larga (por defecto PSP) | −100 | −5800 | 12426 |
| 3 Amplia | −100 | −6735 | 15894 |
| 4–8 | extras del juego (p. ej. 5: −3835/12907; 6–7: −4608/21376; 8: −2151/7417) | | |

Coincide con los estados de ARMSX2. Escribiendo `0x08A2FF4B` en vivo en PPSSPP el ojo pasó exacto a cada fila (focal 1430 en todos). El tipo viene de la opción guardada (bloque `*0x08A05A0C + 0x304 + 5`), que se copia a `0x08A2FF4B`/`0x089C7306` al empezar el partido. Los córners, tiros libres y saques de puerta usan la misma función (estados `0x08A2FF4A`, tipo), así que **su movimiento y distancia PS2 ya son los nativos del tipo**.

**Modo de cámara** (`pes6_camera_set_mode(1..)`, `PES6_CAM_MODE=corta|intermedia|larga|amplia|0..9`): solo escribe esa opción (y el tipo en curso si es 0–3); sin ganchos ni escalado, sin cortes. Sin modo, sigue el comportamiento anterior (`PES6_CAMERA`).

## Vista PS2: pantalla de cámara de 384 de alto (15/12)
Proyección: PS2 `tan(θv/2) = 192/f` (matriz `f·H/384`, de `0x00104398`), PSP `136/f` (`2f/272`) → la PSP ve **384/272 = 1,412 veces más cerca** (= focal ×0,708). Con el mismo `f`, escribir en la cámara del partido **alto 384 y ancho 384·aspecto** (`0x089D65A8/A4`, `0x089D68A2`=1) da el encuadre vertical PS2 y el ancho del teléfono (Hor+). Probado en PPSSPP (captura): el campo se aleja como en PS2 y el indicador, el marcador y el radar quedan intactos (se colocan con las matrices del juego). `pes6_widescreen_set_ps2_view()` lo activa con el modo de cámara; solo partido/entrenamiento.
**Cinemáticas y demás cámaras:** la PS2 proyecta toda cámara con la misma matriz (`focal·H/384`, sin distinguir escenas), así que la vista PS2 (alto 384) se aplica a todas las cámaras del partido y entrenamiento, sin ajustes por escena. Las focales de la PSP en cinemáticas ya van más cercanas que en PS2 por diseño; se sigue la lógica PS2.

## Pre-release de prueba: cámara PS2 nativa, sin correcciones externas (15/12)
Por defecto (sin variables de cámara) el port usa **solo** la vista PS2: alto de cámara 384 y ancho `384·aspecto` en partido y entrenamiento (`widescreen.c`), sin reconocimiento de escenas, sin rampa de altura, sin ganchos de distancia ni de focal (`camera_farther`, `camera_focal_*`, `camera_gate/phase` no se instalan). `PES6_CAM_MODE=game` (por defecto: la opción de cámara del propio juego) o `corta|intermedia|larga|amplia` (o 1–9) fuerza el tipo nativo. `PES6_CAMERA=<factor>` o `PES6_CAM_FOCAL=1` devuelven el comportamiento anterior; `PES6_CAM_ORIG=1` apaga todo. `PES6_CAM_LOG=1` registra ojo/objetivo/focal para medirlo.
Medido en PPSSPP (saque de puerta, mismo estado): ojo, objetivo y focal idénticos con y sin la vista PS2; solo cambia el ángulo.

## Indicador y nombres en la vista PS2

El juego coloca el indicador del jugador, su nombre y las pruebas de visibilidad con sus propias proyecciones de pantalla (`0x089D6650` y vista×proyección `0x089D6750`: columnas x/y = `f·x + 2048·w`, en píxeles de una pantalla de 272 de alto), que no dependen del ancho/alto de la cámara. La 3D sí divide por la pantalla de la cámara (alto 384), así que el indicador quedaba 384/272 = 1,41 veces más lejos del centro que el jugador. `camera_ps2_matrices` (rules.c, gancho de `camera_update_matrices`) escala la parte `f` de esas dos columnas por `272/alto` tras armarlas (el centro 2048 no cambia); `cull_factor` usa el ancho del cuadro (`ancho·272/alto`). Comprobado con la matriz volcada de PPSSPP (cociente 0,7083 en x e y); falta verlo en el teléfono.
