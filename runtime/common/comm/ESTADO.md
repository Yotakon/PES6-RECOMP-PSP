# Comentarista PS2: estado verificado (2026-12-22)

## Origen del guion
`commentary.ps2` (versión `P2C3`) lo genera `pes6comm/tools/ps2re/ps2_commentary.py --ps2c --names` del repo PES-PSP a partir del DVD de
PES 6 PS2 (español): overlay `realconditionS.ovl` de `over.afs` (en PES-PSP: `over_PS2.afs`), listas cortas de `SLES_543.62` y formas del
nombre del miembro 6880 de `0_text.afs` (release `Ps2`). El audio es aparte (`s_sound.afs`, release `Sound`).
Regenerado el 2026-12-22: idéntico byte a byte al del plugin (SHA-256 `dc634a44…4c96`).

## Comprobado sobre el archivo
81 raíces, 2577 nodos, 9375 entradas y 6762 clips distintos alcanzables.

## Raíces (81)
- 63 tienen código en el plugin que las juega. Tener código no equivale a estar validada en partido ni a ser 1:1.
- 0 y 1: sin clips. 37: probabilidad 0.
- 38, 39, 51, 79: ningún evento del español apunta a ellas (tabla `0x3E1D70`). 59: solo el evento 187, sin llamadas en ejecutable ni overlays.
- 3 (277 clips): evento 92, lo lanza `enter.ovl` en `0x8F702C` (presentación). Sin portar; falta descompilar ese overlay.
- 13 (70 clips): evento 20, lo lanza `FUN_0032D340` (tabla de ids `0x3B7300`). Sin portar; falta leer sus bits.
- Otras 8 sin portar (455 clips), leídas en la decompilación:

| Raíz | Clips | Emisor | Datos que lee | Estado |
|---|---|---|---|---|
| 23 | 128 | 003198C0, 0031B070 | anillo de toques; estado 12/13 del jugador (00993990, 009938E0); lado de ataque (PSP 08A2BDE4) | portable; faltan gemelas PSP de 00992220, 00993990, 009938E0 |
| 43 | 41 | 00354E30 | 00CBCDB1, tipo de partido 00CBCDE1 (PSP 090BAC31); disparo en 00356E00 con 00CBBDE1, 00CBBDE3, 00CBD750 | portable; faltan gemelas de los bytes de fase |
| 44 | 18 | 00356A90 | lo de 43 más `003E9F90` (lo pone 43), lados, 00591E58/60 | portable tras 43 |
| 50 | 7 | 00345810 (creada en 00348E70) | copia del toque (tipo 3), posición, reloj (00993D80) | portable |
| 46 | 7 | 003554D0 | z de `[003E7574]+0x10`, jugador 00BEC520, 00C7CC60(1/2/5) | creada por turnos en 00356890 (tabla 003B7A70) |
| 71 | 3 | 00354940 | solo lanza el evento 55 | creada en 00354C00 (tabla 003B7A88) |
| 74 | 8 | 0033F6E0 | 00BC8D30, 0030F2B0 | paso del programa que recorre 0033FBD0 (tabla 003B74B0) |
| 72 | 243 | 00353BD0 (creada en 00354820) | unos 20 datos de la configuración del partido (00C228C0..00C226F0, 00591BC3..5) | portable en parte; la más costosa |

«Portable» significa que sus datos salen del juego o del propio módulo de comentarios; no hay gemela PSP confirmada de todos ni prueba en juego.
La raíz 35 usa el registro del último tiro (`005F1C80`), que construye `FUN_00336E10`: también se puede portar.

## Lo que falta en el recomp
1. Voz en el mezclador (`runtime/common/audio.c`).
2. Importar `s_sound.afs` y `commentary.ps2` desde los archivos del usuario.
3. Director una vez por paso lógico (30/s) y las raíces ya escritas.
4. Rehacer como el PS2 las que hoy son parciales o por hipótesis (5, 10, 11, 12, 14, 21, 25, 27, 28, 35, 47, 48, 56, 60, 63, 68, 75, 76, 77; según los
   documentos del plugin, sin reauditar).
5. Las 8 de la tabla y las raíces 3 y 13.
6. Registrar en partido qué raíz suena y compararlo con el PS2.

## Pendiente de investigar
Descompilar `enter.ovl` (raíz 3), leer los bits de `FUN_0032D340` (raíz 13) y emparejar en PSP los datos de la tabla.
No hace falta ningún archivo más del DVD.

## Ritmo del PS2 (revisar antes del director)

`DAT_00591BE4` (ticks por segundo) sale de la tabla `0x3C54C0` = {60, 50} según el modo de vídeo (`FUN_001f9080`, `FUN_001f9150`).
El plugin supone 30, que es el valor de la PSP (`{30, 25}`). Los retardos que el PS2 expresa en ticks fijos hay que convertirlos con
60, no con 30; falta comprobar en cada emisor con qué frecuencia corre.

## En el juego (2026-12-22)

El director y las raíces del plugin (0.34) corren una vez por vblank (`game.c`) si existen `PES6Recomp/assets/comm/s_sound.afs` y
`commentary.ps2`. Probado en escritorio (memoria simulada) y compilado en CI; **sin probar en partido**. Pendiente: retardos en ticks
contra los 60 del PS2, espera de 2 s de la presentación (viene del plugin), raíces parciales y sin código, y el grito de gol propio
del juego, que sigue sonando.

## 2026-12-22: solo guion PS2

Hecho: fuera los filtros y ajustes del plugin (nombres, saque de banda, falta, presentación, remate de cabeza, saque antes que tiro fallado, despeje); el grito espera a la fase 0x0C; calla el grito propio de la PSP; retardos a 60 ticks. Apagado por no estar comprobado: forma del córner (bits 3 a 7 y 11), bit 9 del saque de banda, bits 38 a 42 del portero, bits 31, 34, 49 y 186 de la raíz 35.

Falta: la espera de 2 s de la presentación (valor del PS2 sin medir); portar la raíz 3 (la 2 ya está; la 13 no suena en PS2) y rehacer las parciales; las condiciones apagadas; probar en el teléfono.

Corrección: los dos huecos de voz del PS2 (0x588DB4/B8) son doble búfer de un mismo canal (FUN_00252880: el segundo arranca cuando acaba el primero); no son dos comentaristas. Las raíces sin portar son casi todas de Rivero. Los clips de Iñaki pendientes están sobre todo en la raíz 35 (169 de 206; apagados el 49 y el 186, y sin portar 34 y 35 según FUN_00335CB0 / FUN_003362F0), 77, 76 y 68.

### Raíz 44 (tarjeta tras ventaja)
- Portada en `roots_r3.c` (`FUN_00356E00 → 356D30 → 356920 → 356A90`); ventaja pendiente en PSP `0x090BAC01`. Con prueba de escritorio; sin probar en partido.
- La raíz 43 no sale por esta rama en español (`FUN_00341910(1,5,10) == 0`); sale por la tarea de falta (ver "Raíz 43").

### Raíz 50 (tiro libre sacado)
- Portada en `roots_r3.c` (`FUN_00348E70 → FUN_00345810`); anillo copiado por `FUN_0031B900` = PSP `0x090B3CC8` desde `+4`. Prueba de escritorio; sin probar en partido (falta confirmar que en el primer paso tras el saque el anillo ya tiene el golpe).
- No portado: la segunda rama de `FUN_00345810` (`FUN_00343470`, toque de tipo 1 y subtipo 0xC cuando el guion no habla), que es otra raíz.

### Raíz 23 (hecha)
- La entrada: `FUN_00319D50 → FUN_00319BD0 → FUN_003198C0` (`roots_r1.c`). `FUN_00992220` y `FUN_00991F40` se llaman al propio juego (PSP `0x08DAFC60`, `0x08DAF978`).
- Silencios del PS2 incluidos: tarea de la raíz 19 viva, raíz 17 en los últimos 30 ticks, línea de tiro en los últimos 4.
- Se borra con el reloj parado, como en el PS2: `FUN_0031BBE0 → FUN_0031BB70` (`FUN_0030DBA0 == 0` → `FUN_003387E0(4)`); `FUN_00342250` la vuelve a crear.
- Como en el PS2, sigue corriendo 3 ticks con el reloj parado (contando el primero) y puede hablar en ellos.
- Comprobado: pruebas de escritorio y un partido simulado (habla; `bad mem` 0). Sin comprobar en el móvil.

### Regla: sin aproximaciones, heurísticas ni invenciones. Lo que aún no la cumple
- Raíz 44: puertas `FUN_0030DBA0` y `FUN_0030F050` portadas (PSP `FUN_08FD7D10`); el orden de pasos de `FUN_00356E00` no cambia el resultado. Sin probar en partido. Las 41 y 42 tienen las mismas puertas (`FUN_00344EA0`).
- Raíz 50: copia `FUN_0031B900` portada con sus puertas (tipo 0 y 0x10, segundo 4 seguido, falta pitada). Las banderas 0xF-0x14 solo están puestas entre periodos (`FUN_0033FF70` las pone, `FUN_0033FBD0` las borra). El instante de disparo no está medido en partido.
- Córner (`director.c`, umbrales `CV_*`): marcados en el código como HIPÓTESIS.
- Retardo de 2 s de la presentación: es del plugin, no medido en PS2.

### Auditoría raíz por raíz
- Verificado y corregido: tipo de falta `rec+0x28` (`FUN_00349350`, `FUN_00340590/003407B0/00340A20`), antes aproximado. Afecta a las raíces que usan el tipo (41, 42, 47, 48, 50). Prueba de escritorio; sin probar en partido.
- Silbato y registros de la falta: medido en PPSSPP (juego PSP, 1 falta): infractor y víctima válidos en el mismo vblank del silbato; `FUN_08FACF88` los copia con `FUN_08FAB7D8`. Se quitó la relectura posterior (en el PS2 `FUN_00349350` lee una sola vez).
- Raíz 35: bits 184/2/12 usan ahora el contador del PS2 (balón en juego, `FUN_003393E0`), no el cronómetro. 31, 34, 49 y 186 no se encienden (el PS2 no pone 186 en esta raíz; 31/34/49 sin portar). 168 y 15 apagados (ver Fase 0). Sin probar en partido.

## Cierre de la auditoría (2026-12-22)

Portado en esta pasada: puertas de las raíces 41, 42 y 44; copia del toque (raíz 50); primer minuto (raíz 35); córner en corto y momento de la raíz 55 (`FUN_00320680`, `FUN_003410E0`). Solo pruebas de escritorio, sin partido.

Segunda pasada (desde el anillo de toques): tiro (`FUN_00337FF0`, solo toque de tipo 3; los casos 6 y 10 callan), madera (`FUN_00337480`), intercepción (raíz 17), entrada (raíz 19) y recepción (raíz 9). El regate (raíz 20) queda apagado. Solo pruebas de escritorio.

Tercera pasada: poste o larguero con la posición del toque (`FUN_00336E10`); clase del tiro fallado comprobada en partido (la posición del balón coincide con `0x591E58`); bit 17 de la raíz 9 y sin filtro de voz propio.

## Fase 0 (2026-12-22): lo no comprobado se apaga o se hace exacto

Apagado hasta tener el dato exacto del PS2:

| Qué | Falta |
|---|---|
| Presentación (raíces 2 y 5) | quién la lanza en el PS2 y cuándo |
| Cómo fue el gol (bit 89) | `FUN_00325FC0`: campo `[equipo+0x12]` sin identificar |
| Madera, bit 4 | la trayectoria calculada (`FUN_00341880`) |
| Raíz 35, bits 168 y 15 | registro `0x5F1C80`; estructura de `FUN_003336F0` |
| Valores de reserva de saques (6 s, fase 14) y de fuera de juego (10 s) | eran del plugin |

Cambiado a dato del juego: la parada del portero (toques 7 y 9 del anillo); la tanda lee solo la entrada 0 del anillo (`FUN_0030FE30`); bits 414/415 solo con noche conocida (hoy nunca).

Verificado y se queda: raíces 78 y 80 (`FUN_0033FBD0` llama a `FUN_00350080(,2)` en el descanso).

Siguen hablando sin estar verificadas (Fase 2):

| Qué | Situación |
|---|---|
| Falta, saques, descanso y final | disparados por estado del juego, sin comparar con su emisor del PS2 |
| Nombre del receptor (raíz 9), bits 2 a 4 y 12 a 16 | atributos y estadísticas sin identificar en la PSP |
| Plazos de la tanda (`roots_r4.c`) | sin comparar con el PS2 |

## Raíz 72, cambios (parcial)
- Hecho (`roots_r1.c`, `root72_tick`): detección de la escena del cambio (FUN_08FE4210 = PS2 FUN_00BD9AA0 + indicador), frases de primer, segundo, doble, varios, último cambio, ambos equipos y lesión. Corta la voz antes (FUN_003332D0).
- Probado: test_root72, el árbol real y una partida simulada con un cambio hecho desde la pausa (bits 1,9,0x9D; clip 1727).
- Añadido: tarjetas, retiro, fichaje nuevo; con el equipo ganando, "defender la ventaja" y puesto del que entra (si ningún motivo de cambio es 1 a 3).
- Comprobado en partida simulada: registro 0x08A2F302 (entra, sale, motivo en +4) y bits 1,9,0x4C,0x9D. Tarjetas y ventaja solo con prueba unitaria y guion real.
- Panel del entrenador (FUN_00C7EF80): solo pone el bit 0 y con ese bit el árbol de la 72 no dice nada; no hace falta portarlo.
- Rendimiento (bit 0x70): portado para todos los puestos que salen (0 a 12) cuando el equipo no gana. En medios y delanteros falta el bit 0x77 (toques < DAT_00591BD0, valor sin resolver). Corregido ML_T_STOP: PS2 0xCB3410 = {0x0A,0x0B} es PSP 0x090B11E8 (0x090B11D8 es 0xCB3400 = {7,6}). La PSP sí graba el registro de jugadas (0x090BD2F0, número en 0x090C8512, datos en 0x090C2110), pero solo conserva 2 funciones de análisis (FUN_0905F068 = PS2 00C5CEB0, FUN_0905F2A0 = 00C5DB10); hay que traducir 00C5A7D0, 00C5B530, 00C5B3C0, 00C5B1F0, 00C5AF80, 00C5ADD0, 00C5ABB0, 00C5A9D0, sus filtros (0x36FE30 a 0x370320) y las estadísticas de FUN_002C2100.
- Cansancio (bits 0x68 a 0x6C): portado. Contador de tandas PS2 0xCCAEBC = PSP 0x090C872C (misma función gemela); motivo en registro +4 (0x08A2F302); tabla 0x3B7AA0. FUN_003414D0(2) = `r4_pick_side(2)`.
- Empate y derrota (bits 0x0A a 0x19, FUN_00352D20) y puesto del que entra (0x5A a 0x5E): portados. Probado con prueba unitaria y el guion real, no en partido.
- Sin portar: en eliminatoria a doble partido, FUN_00333EA0 mira el global cuando el partido va empatado (FUN_00292A30, FUN_002929C0, estructura 0x5A2330); no hay gemela PSP localizada.

- Partido simulado (escritorio, cambio forzado, 0-0): raíz 72 con bits 1,9,0x0A,0x0B,0x0D,0x21,0x4C,0x5E,0x73,0x7E,0x82,0x9D; clip 1727.

## Raíces 46 y 74

- **74 (portada)**: `FUN_0033F6E0`, evento 52, en el descanso (bandera 0x21), a los 90' con prórroga (0x23) y en el descanso de la prórroga (0x26). La bandera la pone `FUN_090071F0` (PSP) según el periodo, también en amistosos: la nota anterior que la daba por exclusiva de liga y copa era errónea. Bit 2 (clips 2140-2142, 30 % x 10 % del guion; ~0,3 % de los descansos medido con el motor). El bit 1 (lo más destacado) tiene 0 % en el guion.
- **46 (no suena en el PS2)**: `FUN_003554D0`, evento 70. Su árbol solo tiene hojas con los bits 0, 1 y 2; el emisor nunca pone el 0 ni el 2, y el 1 exige `DAT_005F1C51`, que su único escritor (`FUN_00335380`, una sola llamada) deja en 0. No se porta: callar es el comportamiento 1:1.

### Inventario para el rendimiento (2026-12-23)
- El decompilado de `ovl_ps2_game_decomp.c` y `ps2_decomp.c` está completo (no filtrar líneas al imprimir). Ghidra 12.2 pide JDK 25; Ghidra 11.4.2 (publicación oficial) corre con el JDK 21. Para el PS2, procesador `r5900:LE:32:default` de ghidra-emotionengine-reloaded v2.1.27 (copiar `data` y `Module.manifest` a `Ghidra/Extensions/ee` y compilar `r5900.slaspec` con `support/sleigh`). Con él, el hallazgo del titular sale igual.
- Análisis: 00C5A7D0, 00C5B530, 00C5B3C0, 00C5B1F0, 00C5AF80, 00C5ADD0, 00C5ABB0, 00C5A9D0, 00C5CEB0 (PSP 0905F068), 00C5DB10 (PSP 0905F2A0).
- Accesores: 00C13640, 00C135B0, 00C13390, 00C13400, 00C13110, 00C136E0, 00C137C0, 00C13740, 00C13080, 00C131A0, 00C12FD0; EBOOT 002C1BF0, 002C19F0, 002C1FD0, 002C1DD0, 002C18C0, 002C4960 (002C4A80, 002C4840), 002C4B50 (00C18DC0), 002C6130 (00C12BC0, 00C12A80, 00C12C80), predicados de 0x3DA3A0 y 0x3DA450.
- Filtros (desensamblados): 36FE30 y 36FFD0 área (003405E0); 36FE60 campo de ataque y +12 > 1450; 36FEC0 00340980 y +12 < 100, +16 == 0, byte +20 != 0x10; 36FF40 x > 6681 y |z| < 5672; 36FFA0 x < -5145; 370000 x < -6732.5; 3702E0 x < 9241 o +28 != 0.
- PSP: registro 0x090BD2F0 (PS2 0xCBFAA0), número 0x090C8512, datos 0x090C2110 (PS2 0xCC48C0); tabla de tipos 0x090B1218 (PS2 0xCB3450).
- `matchlog.c`: registro de jugadas, 0x370000, 0x36FFA0, filtro tipo 4 y toques; lo usa la raíz 72 para los que salen. Estadísticas +0x2C y +0x32 en PSP: mismas funciones gemelas (PSP FUN_09018DF8..09019178). Estadísticas: 0x090B1110 (0x090BB130), faltas en +0x38 (PSP FUN_09018D98). DAT_00591BD0 = PSP 0x08A2F3E8 (confirmado: el sorteo de ajustes escribe 0x591BCA/BD1 en PS2 y 0x08A2F3E2/E9 en PSP, desplazamiento 0x0849D818 a ambos lados). Valor sin resolver: 0 en el volcado PSP, ningún acceso estático en PSP y ningún store directo en PS2 (EBOOT ni overlay de partido). Los defensas no lo usan.
- Comprobado en el ensamblador (00C32A60, 002C4A80, 002C4960, 00C5AF80, 002C5D30): el titular sin evento 0x1D consulta la alineación en el registro 0; como los 0x1E van en otros registros, al menos a un equipo (en la PSP, a los dos) 00C5AF80 le da siempre falso. No ejecutado en PS2. 2C4960 lo usan también 00C5B1F0, 00C5B3C0, 00C5B930, 00C5B9F0, 00C5C070, 002C50F0 y 002C5310.

## Raíz 71 (jugadores calentando)
- Portada en `roots_r1.c` (`FUN_00354C00 → FUN_003549C0 → FUN_00354940`, evento 55). Condiciones: cambio pedido (`FUN_00310680`, `FUN_00C32210` = PSP `FUN_090383F0`), balón |x| < 7961 y |z| <= 8921, `0x08A2F730` = 32767 o |v| <= 7961, voz libre, minuto < 85. Una vez por tramo de juego; 20 %. El otro 80 % es el evento 139, sin raíz en español.
- Sin portar: en la competición 0x0E con el equipo 0x35 el PS2 mira además el banquillo (ahí la frase sale siempre si hay un jugador señalado).
- El indicador de partida en red del PS2 (`DAT_003E9DC0`, `netlib.ovl`) se toma como 0.
- Solo prueba de escritorio; sin probar en partido.

## Raíz 43 (falta pitada tras dar la ventaja)

Portada (`roots_r3.c`). `rec` es `0x5F2A84`; `rec+0x10` lo escribe `FUN_00355090` (rama del español) con `FUN_00B96680 != 0`
(`00CBCD90`, PSP `090BABE0`: ventaja en juego), y no lo repite en 20 s (`FUN_00355010`); `FUN_0031BC70` lo borra al parar.
Si `FUN_00349350` pita la falta con `60 < ticks < 240` de balón en juego desde esa marca, lanza `FUN_00356D60` en vez de la
raíz 40: corte de voz (`FUN_00333320(1)`) y evento 120 con los bits 0, 1, 6, 10 y 11 (hasta 3 s) o 12 (más de 3 s).
Con tarjeta (`00CBCDE1 > 2`) deja `DAT_003E9F90 = 1`: la siguiente tarjeta sale por la raíz 44 en vez de la 42, hasta que
la borra `FUN_00356D30` o empieza otro partido.

Diferencias: el port borra la marca al reanudarse el juego (el PS2 al parar, después de leerla) y mira la ventaja en cada
fotograma (el PS2, cada 2 a 5). Solo probada en escritorio.

## Presentación (raíces 2 y 3) y raíz 13

- Raíz 2 (saludo): portada. La lanza `enter.ovl` `FUN_008F7830` al arrancar la escena de entrada (bit 0xB de día, 0xC de noche). En la PSP la escena es la fase {0, 8} y la noche `0x089F5F76` (comprobado en escritorio: `raíz 2 (día) -> 2 líneas`; de noche y en el teléfono sin probar).
- Raíz 3 (frase del partido): sin portar. La lanza `FUN_008F6080` detrás de la 2. Su bit 0x51 es `modo == 6` de la ficha del partido del PS2 y no está comprobado qué modo tiene un amistoso; según eso cambia la frase. La raíz 5 sigue como estaba (solo segunda parte).
- Raíz 13 (evento 20): muda. `FUN_0032DE80` solo la crea si `0x5F2F58 != 0` y en el ejecutable y los overlays revisados solo se encontraron escrituras de cero (análisis estático).

## Raíz 35, bit 168 (frase genérica) y raíz 72 (toques)

- Bit 168: portado (`r2_shot_record_frame`). Es el estado (+9 del toque) guardado del último tiro != 0x10 (`FUN_00335600`, registro `0x5F1C80`); abre 17 frases genéricas al final del árbol. Los toques de tipo 6 y 10 entran en ese registro según la trayectoria (sin portar): tras uno queda apagado hasta el siguiente tiro. Cuándo el PS2 vuelve a poner el registro a cero (mensaje 2 de `FUN_00338360`) no está comprobado; no se borra durante el partido. Prueba de escritorio; sin probar en partido.
- Bit 15 de la raíz 35: sigue apagado (`FUN_003336F0`).
- Raíz 72, bit 0x77 (toques < `DAT_00591BD0`): sigue apagado. El ejecutable y los overlays solo leen ese byte a través de direcciones directas; no se encontró quién lo escribe.


## Estado al 2026-12-25 y pendiente

Hecho y en `main`: saludo de la entrada (raíz 2) y frase genérica de la raíz 35 (bit 168); CI de ambos en verde. Sin beta.

### Abierto: «saque de puerta» suena antes que en PS2 (reporte del usuario)

- Reproducido en escritorio llevando el balón tras la línea de fondo: `A_RESTART_READY` (PSP `0x08A2FEFD`) ya vale 1 en el
  fotograma del silbato; el clip 5023 (raíz 52) suena ahí y la escena del saque (fases 12, 13, 14) llega 129-136 vblanks
  (~2,3 s) después.
- PS2 (estático): `FUN_009B1DC0` toca el sonido 0x37 y llama a `FUN_00C00440(2, …)`, que pone `0x5926FD = 1`, en la misma
  rutina; la vigilancia `FUN_003208E0` crea la frase sin espera; la raíz 52 y la cola de voz no añaden retardo. El código
  no explica el retraso que el usuario oye en PS2.
- Falta: un video con audio de un saque de puerta en PS2 (desde antes de que salga el balón hasta que se saca) para medir
  silbato -> frase, o que el usuario diga en qué momento la oye. No se cambia el tiempo sin esa medida.
- Córner y banda usan la misma condición (`restart_tick`).

### Otros pendientes

- Raíz 3 (frase del partido): falta comprobar el modo de un amistoso (bit 0x51).
- Raíz 35, bit 15 (`FUN_003336F0`) y raíz 72, bit 0x77 (`DAT_00591BD0`, sin escritor localizado): apagados.
- Raíces parciales restantes (ver arriba).
- Sin probar en partido: raíces 71 y 43, bit 168, saludo de noche; nada de esta tanda probado en el teléfono.
- Tanda de penaltis: después del partido regular.
