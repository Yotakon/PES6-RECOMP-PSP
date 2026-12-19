# 52. Clima del partido (lluvia, nieve, nublado)

`runtime/common/weather.c`. La PSP guarda el clima (0x089F5F75: 0 despejado, 1 lluvia, 2 nieve) pero no
dibuja nada: aquí se dibuja lo de PS2 (SLES-54362: lluvia 0x184A60..0x185050, nieve 0x183F10..0x1845E0).

- **Amistoso en invierno**: nunca despejado. 15 % nublado; el resto, lluvia o nieve a partes iguales,
  fuerte o leve. Se aplica con el gancho `scene3d_set_flags` (0x088390A4): la carga del partido pone la
  configuración (0x08A2F3CF) a 0 después del menú.
- **Liga Máster**: se respeta lo que elija el juego; fuerte o leve al azar.
- **Dibujo**: tras la escena y antes del HUD (`pes6_ge_set_overlay`). La cámara es la matriz de la
  geometría fija (los modelos animados llegan ya en espacio de vista: y hacia abajo, z al frente).
- **Como PS2**: cajas, velocidades, cantidades (72 gotas, 42 copos), viento e intensidad. Leve: 16 copos
  (0x184530) y la lluvia variable de 0x185670 (de 72 a 0 y vuelta, una gota cada 61 pasos, cambia cada
  2 o 3 min). En PS2 esas dos las activa 0x2D70D0 cuando 0x592730 vale 3 (no identificado).
- **No es PS2**: la elección en amistoso (pedida: nunca despejado, 15 % nublado) y el velo del nublado;
  el copo es un hexágono suave en vez de su textura.
- **Falta**: salpicaduras. En PS2 no nacen de las gotas: game.ovl las crea en los pies de los jugadores
  y con el balón (llamada a 0x186470 en 0x99F8BC y 0x99FDD0, dibujo 0x18DB60). Tampoco estadio mojado
  o nevado ni vaho.
- **Pruebas**: `PES6_WEATHER=rain|rain_light|snow|snow_light|overcast` fuerza el invierno y el clima.

## Lluvia de verano (18/12)

- **Nuevo dato de PES 6 PS2:** el volcado GS `lluvia día verano.gs.zst` (ARMSX2,
  `SLES-54362`) confirma que en verano tambien hay partidos de dia con lluvia: cielo
  cubierto/gris, cesped normal y vallas/estructura del estadio igual que la variante
  PS2 1 (`day_rain`, la misma que se usa en invierno; no hay paquetes de estadio
  separados por estacion).
- **Runtime (`weather.c`):** en amistoso se tira el clima en ambas estaciones (la carga
  del partido sigue poniendo la configuracion a 0). Invierno: nunca despejado, 15 %
  cubierto y resto lluvia/nieve. Verano: 15 % cubierto, resto mitad despejado y mitad
  lluvia (sin nieve; `PES6_WEATHER=rain` sigue forzando lluvia para pruebas).
- **Estadio P6M:** `p6mesh.c` elige la variante 1 (`day_rain`, cielo nuboso `0x2718`)
  con lluvia o cubierto y la 2 (`day_snow`) con nieve, en cualquier estacion.
- **Prueba host:** harness con `weather.c` y 1000 tiradas por estacion: verano
  clear=419 / rain=422 / snow=0 / overcast=159; invierno clear=0 / rain=419 /
  snow=422 / overcast=159, con `CFG_WEATHER` coherente (0/1/2).

## Nieve, savestate/GS dump y vaho de la boca (18/12)

- **Datos nuevos:** `Nieve.p2s` (ARMSX2: entreno en pausa, Rosický, estadio nevado),
  `Nieve.gs.zip` (`20261218193201`, 4 frames, 105 grupos/13 022 vértices, repetición
  con Henry de cerca) y los savestates `despejado_dia.p2s`,
  `Noche_despejado.p2s` y `lluvia.p2s` para cruzar con los GS dumps. Extraídos en
  `/data/data/com.termux/files/usr/tmp/opencode/ps2states/{nieve,despejado_dia,Noche_despejado,lluvia}`
  y `.../gs_nieve`; `Screenshot.png` de `nieve` muestra el campo nevado en el entreno.
- **Vaho (GS dump de nieve, frame 0):** el grupo **`g081`** es el humo de la boca:
  `PRIM=0x7D` (`ptype=5` fan, `IIP=1, TME=1, FGE=1, ABE=1`), `ALPHA=0x44`
  (source-over), `ZTE=1 ZTST=GEQUAL` (2), `TBP=0x2a80`, `PSM=PSMT4 32x32`,
  `CBP=0x3cec`, `CSM=0 CSA=0`; 20 vértices = **5 quads** de 4 vértices con
  `UV 0..1`, color `(128,128,128)` y alfas **19, 16, 11, 6, 1** (cada quad con
  UV 0,0/1,0/1,1/0,1). Centros en pantalla (640x480): (134.7,227.8), (118.2,242.0),
  (100.5,240.5), (89.0,245.4), (71.6,238.8); tamaños crecientes al alejarse hacia la
  izquierda desde la boca. Los 4 frames tienen los mismos vértices (repetición).
- **Textura extraída:** el patrón de texels decodificado de `TBP=0x2a80` coincide
  con **`0x26f2`** de `0_text.afs` (entrada **5445**, 32x32 PSMT4, 4 bits, 16
  niveles de blanco/alfa): es el **blob radial suave**; `Nieve.p2s/eeMemory.bin`
  tiene su cabecera en `0x01d12540` (texels en `0x01d125c0`), prueba de que es el
  recurso cargado. La CLUT del draw en `CBP=0x3cec` apunta a la primer bloque de
  la paleta de `0x2742` (cabecera en `eeMemory 0x00db0b40`, paleta `0x00db0bc0`:
  grises/marrones 0..54 con alfa 0x80), por eso el vaho sale gris oscuro y
  translúcido sólo por el alfa de vértice 1..19. Se extrae con
  `gsdump_inspect.py tex Nieve.gs.zst --tbp 0x2a80 --cbp 0x3cec --psm 20 --width 32 --height 32 --out snow_breath_tex.png`
  (previsualización en `/data/data/com.termux/files/usr/tmp/opencode/snow_breath_tex.png`).
- **Pendiente exacto:** localizar en `SLES_543.62`/overlays la función que emite
  esos 5 quads (`g081`) en clima de nieve y sus parámetros de posición/velocidad;
  la nieve de partículas ya está en `weather.c` según las funciones
  `0x183F10/0x1845E0/0x184200` documentadas arriba. No se añadió dibujo de vaho al
  runtime todavía (sin aproximaciones).
- **RAM de `Nieve.p2s`:** el savestate trae `eeMemory.bin` (32 MB), `iopMemory.bin`
  (2 MB), `Scratchpad.bin`, `vu0/vu1Memory.bin`, microprogramas y `GS.bin` (4 MB).
  En `eeMemory` la tabla de recursos tiene la entrada de `0x26f2` en `0x00503948`
  (id `0x26f2` -> cabecera de imagen `0x01d12540`; entrada vecina `0x1f40` ->
  `0x01d120a0`), y la imagen/paleta están cargadas en `0x01d12540`/`0x01d12580`.
  No hay punteros a estructuras de partículas de vaho vivas porque el savestate es
  el entreno en pausa, no el frame de la repetición con Henry; la RAM sirve para la
  tabla de recursos, pero el emisor de los 5 quads sigue pendiente de localizar en
  código (`SLES`/overlays) o con un savestate del mismo frame del dump.
- **`vaho.p2s` (repeticion con Henry y vaho activo):** savestate de la misma
  secuencia de repeticion, con Henry de perfil y la nube delante de la boca; su
  `eeMemory.bin` mantiene la misma tabla de recursos (`0x00503948` id `0x26f2` ->
  `0x01d12540`). Confirma que la animacion es **progresiva**: los 5 quads de
  `g081` (alfas 19/16/11/6/1, centros que se alejan de la boca y tamanos
  crecientes) son etapas consecutivas del mismo penacho, no capas estaticas. Con
  este savestate y el GS dump se pueden extraer los structs activos/emisor exactos
  para implementar el vaho sin aproximaciones.
