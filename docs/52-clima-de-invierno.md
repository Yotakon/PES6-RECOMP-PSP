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
- **Lógica exacta en Ghidra (`SLES_543.62`, 18/12):** el draw es **`FUN_002b7f40`**;
  recorre las 0x17 charas (`base 0x58e5b0`, stride `0x240`), toma
  `p = *(chara+0x230)` y exige `p!=0`, flags `*(*(chara+4)+0xb)!=0`,
  `*(*(int**)(chara+4)+1)==2` y `*(*(int**)(chara+4)+3)==0`. Fija estado
  `FUN_001cecc0(0xa0e8)`, `FUN_001ceb90()`, `FUN_001cec60(DAT_003ac140=0x44)`,
  `FUN_001cec30()`, `FUN_001ceab0()`, `FUN_001cea60(0x26f2)` y color global
  `0x3e75e8` (`ff ff ff AA`; el byte +3 en `0x3e75eb` es el alfa). Para cada
  chara con `age = fRam003e9d40 - p[0]` y cada `i=0..4`:
  `t = age - 5*i`; alfa = `floor(2*t)` si `t<20`, si no `floor(80-2*t)` (activo
  sólo con resultado >=0, es decir `0<=t<=40`); semitamaño =
  `min(10.0, 0.5*(5+t))`; `travel = (1 - 0.995^(age+1))/0.005`; posición =
  `p[0x10..0x12] + p[0x50+i*0x10] * travel`; ángulo =
  `age * ROT[i] + p[0xA0+i*0x10/4]`, con `ROT` en `0x3ac1b0` =
  `{-0.02, 0.02, 0.01, -0.03, 0.02}`; llama a `FUN_001d3650(0x3ac180)` (quad
  billboard texturado de `0x26f2`, semitamaño/rotación/posición y color/alfa).
  `FUN_0011d670` es `powf` (`FUN_00119b38`: log/exp). Comprobado con el savestate
  `vaho.p2s`: chara 11 (Henry) → `p=0x01ea67a0`, `p[0]=552.0`, tiempo global
  `576.0` (`age=24`), base `(-1850.80,-78.98,-679.50)`, 5 vectores de velocidad
  en `p+0x50` y 5 ángulos iniciales en `p+0xA0`. En el GS dump `g081` (age=21,
  `t=21,16,11,6,1`) los alfas GS 19/16/11/6/1 coinciden exactamente con
  `floor(alpha)/2` (rango 0..128). Falta sólo localizar en Ghidra la función que
  inicializa/actualiza `ptr+0` (inicio/ciclo), los 5 vectores y ángulos, y la
  posición de la boca (`p[0x10..0x12]`); el dibujo ya es exacto.
- **Emisor/actualizador exacto (Ghidra, 18/12):**
  - **`FUN_002b82b0`** recorre las 23 charas (`0x58e5b0`, stride `0x240`), exige
    `piVar1=*(chara+4)`, `*(piVar1+0xb)!=0`, `iVar2=*piVar1`,
    `*(byte*)(iVar2+1)==2` y `*(int*)(*(int*)(iVar2+0x10)+0x18)!=0`. Si
    `*(chara+0x230)==0`, crea el estado con **`FUN_002b86f0`** salvo que se
    cumpla alguna de las condiciones de exclusión (flags `iVar2+3`,
    `iVar2+0x1ba`, tabla `DAT_003e74cc`+id*4+0x178c con `2 < (byte[+0xd]>>1) < 0x18`,
    o `FUN_00140ff0(*(iVar3+8))` con `f[0]<0.15 && f[2]<0.55 && f[3]<0.59`);
    después llama a **`FUN_002b8430`**.
  - **`FUN_002b86f0`** reserva `0xc0` B; con la matriz de cabeza de
    `FUN_00103bb8`/`FUN_00141000` calcula la posición de la boca con la constante
    `_DAT_003ac120 = (50.0, -10.0, 0.0, 1.0)` (se guarda al final en
    `p+0x40`/floats `0x10..0x13`) y la dirección base con
    `_DAT_003ac150 = (5.0, 0.0, 0.0, 0.0)`. Copia la dirección a los 5 vectores
    (`floats 0x14..0x27`); para `i=0..4` los escala por `(5-i)/5`, suma a cada
    x/y/z un uniforme `[0, 0.1)` (`FUN_00151cf0(0.1)`), y guarda en
    `floats[0x28+i]` un ángulo uniforme `[0, 2π)` (`FUN_00151cf0(0x40c90fdb)`).
    Fija `p[0] = tiempo global (0x3e9d40)` y `p[1] = 100.0` (0x42c80000).
  - **`FUN_002b8430`** (cada frame): `age = 0x3e9d40 - p[0]`; si `age<0` o
    `age>160` libera `p` y pone `chara+0x230=0`. Con `age<20` recalcula la
    posición de boca desde el hueso de cabeza (constante `50,-10,0,1`) en
    `floats[0x10..0x13]` y la copia a `floats[0xc..0xf]`. Con `age>=20`: si
    `age < p[1]` captura una nueva posición en `floats[8..0xb]` y fija
    `p[1]=age`; interpola/extrapola `floats[0x10]` entre `floats[0xc]`,
    `floats[0x8]` y `floats[0x4]` con
    `pow(0.95, age-20+1)` y `(0.95 - pow)/0.050000012 / p[1]`; después suma
    `_DAT_003ac130 = (0.1, 0.0, 0.0, 0.0) * age`. `FUN_00151cf0(max)` es un
    uniforme `[0,max)` con LCG (`DAT_00376a98`).
