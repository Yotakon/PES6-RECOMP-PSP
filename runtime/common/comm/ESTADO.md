# Comentarista PS2: estado verificado (2026-12-22)

## Origen del guion
`commentary.ps2` (versión `P2C3`) lo genera `pes6comm/tools/ps2re/ps2_commentary.py --ps2c --names` del repo PES-PSP a partir del DVD de
PES 6 PS2 (español): overlay `realconditionS.ovl` de `over.afs`, listas cortas de `SLES_543.62` y formas del nombre del miembro 6880 de
`0_text.afs`. El audio es aparte (`s_sound.afs`). No se ha podido regenerar: esos tres archivos del DVD no están disponibles.

## Comprobado sobre el archivo
81 raíces, 2577 nodos, 9375 entradas y 6762 clips distintos alcanzables.

## Raíces (81)
- 63 tienen código en el plugin que las juega. Tener código no equivale a estar validada en partido ni a ser 1:1.
- 0 y 1: sin clips. 37: probabilidad 0.
- 38, 39, 51, 59, 79: sin emisor con id literal.
- 3 (277 clips) y 13 (70): sin emisor localizado. Posible: id calculado en `FUN_0032D340` (tabla `0x3B7300`, está en `SLES_543.62`).
- 8 sin portar (455 clips), leídas en la decompilación:

| Raíz | Clips | Emisor | Datos que lee | Estado |
|---|---|---|---|---|
| 23 | 128 | 003198C0, 0031B070 | anillo de toques; estado 12/13 del jugador (00993990, 009938E0); lado de ataque (PSP 08A2BDE4) | portable; faltan gemelas PSP de 00992220, 00993990, 009938E0 |
| 43 | 41 | 00354E30 | 00CBCDB1, tipo de partido 00CBCDE1 (PSP 090BAC31); disparo en 00356E00 con 00CBBDE1, 00CBBDE3, 00CBD750 | portable; faltan gemelas de los bytes de fase |
| 44 | 18 | 00356A90 | lo de 43 más `003E9F90` (lo pone 43), lados, 00591E58/60 | portable tras 43 |
| 50 | 7 | 00345810 (creada en 00348E70) | copia del toque (tipo 3), posición, reloj (00993D80) | portable |
| 46 | 7 | 003554D0 | z de `[003E7574]+0x10`, jugador 00BEC520, 00C7CC60(1/2/5) | creador sin localizar |
| 71 | 3 | 00354940 | solo lanza el evento 55 | creador sin localizar |
| 74 | 8 | 0033F6E0 | 00BC8D30, 0030F2B0 | creador sin localizar |
| 72 | 243 | 00353BD0 (creada en 00354820) | unos 20 datos de la configuración del partido (00C228C0..00C226F0, 00591BC3..5) | portable en parte; la más costosa |

«Portable» significa que sus datos salen del juego o del propio módulo de comentarios; no hay gemela PSP confirmada de todos ni prueba en juego.
La raíz 35 usa el registro del último tiro (`005F1C80`), que construye `FUN_00336E10`: también se puede portar.

## Lo que falta en el recomp
1. Voz en el mezclador (`runtime/common/audio.c`).
2. Importar `s_sound.afs` y `commentary.ps2` desde los archivos del usuario.
3. Director una vez por paso lógico (30/s) y las raíces ya escritas.
4. Rehacer como el PS2 las que hoy son parciales o por hipótesis (5, 10, 11, 12, 14, 21, 25, 27, 28, 35, 47, 48, 56, 60, 63, 68, 75, 76, 77; según los
   documentos del plugin, sin reauditar).
5. Las 8 de la tabla.
6. Registrar en partido qué raíz suena y compararlo con el PS2.

## Para cerrar lo pendiente
`SLES_543.62`, `over.afs` y `0_text.afs` del DVD: creadores de 46, 71 y 74, ids de `0x3B7300` (raíces 3 y 13) y regenerar el guion para compararlo.
