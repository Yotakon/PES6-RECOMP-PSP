# 52. Clima del partido (lluvia y nieve)

`runtime/common/weather.c`. La PSP guarda el clima (0x089F5F75: 0 despejado, 1 lluvia, 2 nieve) pero no
dibuja nada: aquí se dibuja lo de PS2 (SLES_543.62: lluvia 0x184A60..0x185050, nieve 0x183F10..0x1845E0,
salpicaduras 0x18E140/0x18DB60).

- **Amistoso**: verano, despejado o lluvia; invierno, despejado, lluvia o nieve (reparto uniforme entre
  los climas posibles). No existe el estado "cubierto" ni velo alguno. `CFG_SEASON` no se toca: un
  invierno despejado sigue siendo invierno para el juego (manga larga, temperatura...). Se aplica con el
  gancho `scene3d_set_flags` (0x088390A4): la carga del partido pone la configuración (0x08A2F3CF) a 0
  después del menú.
- **Liga Máster**: se respeta lo que elija el juego.
- **Dibujo**: tras la escena y antes del HUD (`pes6_ge_set_overlay`). La cámara es la vista de la escena
  (`main_camera_view`, hook `camera_set_view`); el overlay dibuja en espacio de mundo con la proyección
  del juego.
- **Pantalla ancha**: PS2 genera lluvia y nieve para 4:3. Con una cámara más ancha el mismo campo se
  repite a los lados (`wide_copies`), según la proporción de la proyección; simulación, tamaños y
  densidad no cambian.
- **Lluvia (1:1 PS2)**: 72 gotas en el mundo, cajas A (7000 delante, mitad 4000/3800/4000) y B (2000,
  1500/1300/1500) con `fwd.y` recortado a <=0; velocidad (8,160,8), cola (-9,-180,-9); `reset` nace en
  `[A - 2*mitad, A]` (0x184A60, fórmula original, no un error); modo variable/constante `rand(3) != 0`
  (2/3 variable, 1/3 constante 72) y rampa de 0x185670 (una gota más/menos cada 61 pasos, objetivo cada
  3600*(2..3) pasos). `PES6_WEATHER=rain` deja el modo constante para CI; `rain_light` fuerza el variable.
- **Nieve (1:1 PS2)**: 42 copos (16 con `snow_light`/0x184530), caja 1600x900x1600; al entrar al
  partido los 42 ya están activos desde el primer cuadro (0x1843C0; el retardo `rand(60)+1` de
  0x184570 es solo para reactivar/entrar por el otro camino), 4 vientos con y = 2.5/3.5/4.5/5.5 y
  x,z con el empuje lejos de 0 de 0x183F10, caída y wrap de 0x1845E0 (x resta 1600 si >1600, z
  vuelve a 0 si >1600), parallax por cámara
  `(offset_viejo - offset_nuevo) x (0.3, 0.6, 0.3)` con `offset = cam + 2200*adelante`, offsets -800/-300/-800
  y tope y=-900 (0x1845E0).
- **Salpicaduras (1:1 PS2)**: 12 ranuras; `0x18E140` crea la primera libre con vida 1, centro (x,0,z),
  dirección normalizada (vx,vy,vz) y 6 alturas `clamp(1 + vy + vx*hx + vz*hz, 0, 2) * escala * 50`
  (tabla hexagonal 0x3975D0); la vida baja `0.0614` por cuadro; `0x18DB60` dibuja con
  `grow = (1.4 - vida^2)*1.7`, radios `grow*(dir+hex)*100`, altura `-h*vida` y alfa `vida*230`
  (atenuado por altura <100). Solo con lluvia. Disparadores de `game.ovl`: pies `0x99F8FC` (cierre del
  ciclo de carrera, pie alterno, escala 0.2..1.5 según velocidad) y balón `0x99FE10` (centro pegado al
  césped, escala `sqrt(dx^2+4dy^2+dz^2)/51`, tope 1.8, curva 0.9*escala-(12-2dy)/15 bajo 12, descarte
  <0.3; rebote con inversión vertical). La coordenada del balón/jugador se lleva al mundo P6M con
  `x=-0.2*x_logica`, `z=+0.2*z_logica` (0.2 en radios/alturas).
- **Color de cancha por estación y lluvia (PS2)**: la textura de césped `0x2710` de todos los P6M trae
  la paleta base del paquete PS2. Los dumps de Nou Camp daban `(-5,+5,0)` de día, `(-10,-10,0)` de
  lluvia y `(+10,-5,+10)` de nieve/invierno, pero **son ajustes del CLUT de Nou Camp, no globales**:
  el GS real de Kanji Dome noche (entrada PS2 6982) tiene la paleta base exacta sin delta. Por eso el
  19/12/2026 se retiraron los deltas hardcodeados y el overlay sintético de siega de `p6mesh.c`; el
  cesped usa la textura y los colores V4-8 originales del P6M. Las variantes de noche 3..5 se eligen
  con `0x089F5F76` (`pes6_weather_night`). La red/banderín siguen los factores ya documentados en docs/69.
- **No es PS2 / pendiente**: el copo se dibuja como hexágono suave sin la textura PS2 0x2B01; el
  disparador de pies está adaptado al estado de animación/velocidad del jugador (el balón usa la escala
  exacta de 0x99FE10); no hay salpicaduras de gotas (PS2 no las hace nacer de las gotas), ni vaho, ni
  estadio mojado/nevado fuera de las variantes P6M.
- **Pruebas**: `PES6_WEATHER=clear|rain|rain_light|snow|snow_light` fuerza solo el clima (no la estación);
  valores desconocidos se rechazan con aviso. `tools/weather_test.c` comprueba política, forzado, nieve,
  lluvia, parallax, wrap y salpicaduras (comando de compilación en la cabecera).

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

## Implementación PS2 exacta de salpicaduras y vaho (19/12)

- **Datos embebidos:** `tools/ps2/weather_data.py` genera `runtime/common/weather_ps2_data.h`
  con los texels PSMT4 de `0x26f2` (32×32, entrada 5445) y su CLUT `0x3cec` del GS de nieve,
  los texels 64×32 superiores de `0x2b01` (entrada 6940) y su paleta, la tabla de seno
  `game.ovl 0xcb16c0`, las duraciones de animación `*(0x3e74cc)+0x2fd8` (1555) y el mapa de
  motions excluidos para el vaho (`0x2b82b0`). En PSP las paletas/alfa de vértice se
  normalizan de GS (0..128) a 0..255.
- **Overlay texturado (`ge.c`/`ge.h`, `pes6_ge_overlay_tex`):** triángulos con textura RGBA
  y UV propios durante el callback de clima, con el mismo world/cámara, `ztest GEQUAL`,
  `zwrite=0`, blend source-over y muestreo bilineal; el rasterizador software, GL y Vulkan
  lo consumen con el pipeline existente. El callback reutiliza un buffer de lotes.
- **Salpicaduras 1:1:** 12 ranuras `0x18E140` (centro `(x,0,z)`, vida 1, dirección
  normalizada, 6 alturas `clamp(1+dy+dx*hx+dz*hz,0,2)*escala*50`); vida `0.062`
  (`0x18E080`, `FUN_001cdaa0==0`). `0x18DB60` genera la **tira PRIM 0x73 de 14 vértices**
  (anillo exterior + interior al 23 %, copia del primer par al final) con UV estáticos
  `u=((i>>1)&1)*0.5`, `v=(i&1)*0.25`, textura `0x2b01`, color GS RGB `0x78` y alfa
  `((int)(vida*230)&0xff)` atenuado por `h<100`, dibujada como 12 triángulos.
  Coordenadas lógicas PS2 -> mundo PSP `(-0.2x, 0.2y, 0.2z)`.
- **Disparadores 1:1 (`0x99F490`, `0x99FAF0`, `0x99FC30`):** balón con previo guardado
  (`0x592380`) y actual `0x2871c0` (`cur.y>=-28`, `(int)dx²+(int)dz²!=0`, `cur.y>prev.y`,
  `dy2=2Δy`, escala `floor(sqrt(Δx²+dy2²+Δz²))/floor(sqrt(2700))`, tope 1.8, curva
  `0.9*s-(12-dy2)/15`, umbral 0.3, normalización 3D). Pies con paridad global
  (`uRam00591dc4&1 == i&1`), desplazamiento horizontal entero, flags `anim+0xB`/`obj+3`,
  `pb=*(anim+4)`, `pb[0]&1` o categoría 0..2 con `frame` en
  `[2*pb[1],2*pb[2]]` y `0x9b30b0(facing,heading)<9`; progreso `0x207920` (ventana
  `4800..5200` dentro de `200..9800`), RNG `0x151ea0(100)<0x42`, centro desplazado por
  `0xbbb990/bbb9c0(facing-0x8000,32)` y dirección `prev-cur` con escala
  `floor(sqrt(|prev-cur|²))/22` (0.2..1.5). Ramas especiales `anim+0x2d`/`pb[2]` con
  `0x207d80` y huesos 12/13 (categorías 3/4, 5/10). Posiciones previas por personaje y
  del balón se guardan al final de cada llamada. En vivo `pes6_chara.pos/facing/heading`
  coinciden con `0x270530/0x270500/0x2704D0`; falta portar las posiciones de replay de
  `game.ovl` (`0x9B3FE0/0x9B3FA0/0x9B3FC0`).
- **Vaho 1:1:** `faces.c` llama a `pes6_weather_model_render(node, inst, mtx)` en cada
  `model_render` y captura desde `instance+0x1c` las matrices 4x4 de huesos 12/13/16;
  combina `node*bone16` con `(50,-10,0,1)` para la boca y `node*bone12/13` para los pies
  (sección crítica seqlock atómica). `0x2b86f0/0x2b8430` recrean el estado por personaje:
  constantes PS2, 5 vectores `(5-i)/5*M*(5,0,0,0)+uniforme(0.1)`, ángulos `[0,2π)`,
  `age=time-start`, liberar fuera de `[0,160]`, recomputar boca con `age<20`, capturar
  `tcap`/interpolar con `pow(0.95, age-20+1)` y sumar `(0.1,0,0,0)*age`. Exclusiones
  `obj+3`, `obj+0x1ba`, motions del mapa embebido y umbral de proporciones. `0x2b7f40`
  dibuja 5 billboards por personaje con `textura 0x26f2`/CLUT `0x3cec`, `pow(0.995, age+1)`,
  `travel=(1-pow)/0.004999995`, alfa `2t`/`80-2t`, tamaño `min(10,0.5*(5+t))`,
  `ROT={-0.02,0.02,0.01,-0.03,0.02}` y color GS `(128,128,128)` + alfa de vértice. Se
  activa en invierno (`CFG_SEASON`, temperatura PS2 <=5) en partido.
- **Pruebas:** `tools/weather_test.c` ampliado con RAM de invitado simulada y captura del
  overlay texturado: valida tira/UV/colores de salpicadura, balón `0x99FC30`, disparador de
  pies `0x99F490`, captura de huesos y los 5 puffs/alfas de vaho; `PASS`. También se
  comprobó `-fsyntax-only` de `ge.c` y `faces.c` con `PES6_HAVE_GL`.
- **Pendiente:** posiciones de replay de `0x99F490`/`0x99FAF0`; verificación visual en
  partido/emulador; salpicaduras/huella de gotas no existen en PS2; estadio mojado/nevado
  fuera de las variantes P6M.
- **Corrección 27/12/2026 (captura de vaho en PSP):** `instance+0x1c` es el número de
  huesos (no un puntero al array); el rig vivo se lee de `RIG_STRUCT 0x089AFF10` (19
  matrices 4x4: pies 12/13, cabeza 16) y la captura se hace tras `model_render`. La
  exclusión por LOD usa `obj+0x1ba != 1` (en PSP el LOD cercano es 1; en PS2 era 0).
  `tools/weather_test.c` actualizado para usar 0x089AFF10 y LOD 1.

## Texturas de nieve en el campo desde el GS dump (19/12)

- **Evidencia (`Nieve.gs.zip`, frame 0, 105 grupos):** el GS de PS2 (`SLES-54362`)
  dibuja el campo con la textura base **`0x2710`** (grupo `g012`, `TBP=0x2b20`,
  PSMT4 256x256, `CBP=0x3df4`; sus texels coinciden exactamente con `0x2710` de
  `0_text.afs` y su CLUT en VRAM es la del paquete + `(+10,-5,+10)`, la misma del
  invierno/nieve). Sobre ella, y **después** de las líneas `0x2711` (`g013`),
  desgaste `0x2714` (`g014`/`g016`) y parche `0x2715` (`g015`), dibuja cuatro capas
  de nieve del modelo de campo del paquete PS2 `base+8` variante 2 (`day_snow`,
  grupo 7627):
  - **`0x273d` (`g017`, 52 tri, chunk 13):** textura 4-bit 128x128 de polvo blanco
    con alfa disperso (alfa 2..132); color de vértice GS `0x707478` con alfas
    `0x00/0x40/0x80` (P6M `0xE0E8F0` × alfa). MANCHA fina de nieve sobre el césped.
  - **`0x2712` (`g018`, 24 tri, chunks 14+19):** textura 4-bit 128x128 blanca con
    alfa 0..98 (P6M; raw 0..49), color de vértice GS `0x70747880` (P6M
    `0xE0E8F0FF`). Parches de nieve polvo repartidos por el campo.
  - **`0x2713` (`g019`, 64 tri, chunks 15+16):** textura 4-bit 128x128 gris/blanca
    con manchas de tierra (RGB medio 241, alfa **255**); color de vértice GS
    `0x58..0x70` × alfa `0x80` (P6M ×2). Cubre el césped de forma **opaca** en el
    borde/interior del campo.
  - **`0x273c` (`g020`, 94 tri de campo, chunks 17/18/25):** textura 4-bit 128x128
    blanco-azulada con alfa 2..254 (media 163), color de vértice gris; cubre la
    franja exterior del campo. El paquete trae además 8 tri de `0x273c` en el
    modelo 13 a `y=-102.4` (cubierta/grada), que van aparte.
  (Los grupos `g017`/`g020` tienen el TBP `0x20e0`/`0x2100` pisado en la VRAM final
  por una textura 8-bit posterior en el mismo TBP; se identifican por sus colores de
  vértice, conteo de triángulos y el material `0x273d`/`0x273c` del paquete v2.)
- **Estado GS de las capas de campo:** `g012`..`g020` usan `PRIM=0x7c` (triángulos),
  `IIP=1`, `TME=1`, `ABE=1`, `ALPHA=0x44` (source-over
  `(Cs-Cd)*As/128+Cd`), `TEST`: `ATE=1, ATST=GREATER, AREF=0` (descarta alfa 0),
  `ZTE=1, ZTST=ALWAYS` y `ZMSK=0`; `TEX1` lineal (mag/min), wrap repetir, `tcc=1`.
  La nieve de cubierta `0x273b`/`0x274d` del paquete v2 está en el modelo de gradas
  (`y -1123..-2573`), no en el plano del campo.
- **Fallo en el port:** `p6mesh.c` solo marcaba `blend`/`ground_decal` con umbrales
  `semi` (`max_a > 128 && opaque*2 < nz`), alfa de vértice o `line/overlay`:
  `0x2712` (alfa máx 98) y `0x2713` (alfa 255) quedaban opacas y no-decal, y
  `mesh_cmp` las ordenaba por `tw` (128x128 antes que el césped 256x256), por lo que
  el césped las tapaba al dibujarse después con `GEQUAL` en `y=0`; `0x273c` se
  agrupaba con su trozo de cubierta (`y=-102`) y dejaba de ser capa de suelo.
- **Arreglo (`p6mesh.c`/`ge.h`):** para `0x2712/0x2713/0x273c/0x273d` se separa el
  trozo plano (`|y|<=2`) del de cubierta, se marcan como `ground_decal` (sin z-test ni
  z-write, como `ZTST=ALWAYS` de PS2), se activa `blend` si la textura tiene algún
  texel con alfa <255 (`alpha_any`; `0x2713` queda opaca como en PS2) y se ordenan
  las capas de suelo del slot 8 por orden de grupo/trozo P6M (`pes6_ge_mesh.layer`,
  con las bandas de siega sintéticas en `layer=0`). El mismo orden deja líneas antes
  que desgaste/nieve, como el GS. Las capas de otros slots conservan su orden previo
  (`layer=1000`).
- **Verificación host (P6M v2 real de Nou Camp):** `[p6mesh] estadio 2 v2: 68 mallas,
  413 secciones, 7398 triángulos, 64 texturas`; el orden de capas de campo resultante
  es bandas de siega → `0x2717` → `0x2711` (272 tri) → `0x2714` (20) → `0x2715` (28)
  → `0x273d` (52) → `0x2712` (24) → `0x2713` (64, blend=0) → `0x273c` (94, blend=1),
  con las cuatro de nieve en `ground_decal=1/blend=1` (salvo `0x2713` opaca) tal
  como en el GS dump. Sin cambios de paleta: el tinte `(+10,-5,+10)` de `0x2710` ya
  coincidía con la CLUT del dump.

## Corrección de nieve 1:1 y activación de salpicaduras (19/12)

- **Disparadores de pies (`0x99F490`):** el ASM de `game.ovl` PAL carga `lbu 0x2c(anim)` (el decompilado
  mostraba `+0xb` por aritmética de puntero `int*`); con `anim+0x2c != 0` los pies vuelven a entrar en
  el camino PS2. Verificado en CI `Emulador` de lluvia (run `50481143968`): los contadores internos
  mostraron disparos de pies y balón y slots vivos dibujados durante el partido (p. ej. 377 vistos /
  188 paridad / 103 con desplazamiento / 35 `bVar4` / 2 disparos en una ventana de 120 cuadros, y
  ventanas con hasta 26 saltos; balón con impactos `0x99FC30`). El log temporal de diagnóstico se
  retiró después.
- **Nieve en coordenadas lógicas PS2:** `0x183F10`/`0x1845E0` trabajan en unidades lógicas
  (caja 1600×900×1600, velocidades 2.5..8, viento empujado lejos de 0 con `wx_randf(3)`), y el
  render PS2 `0x184200`/`0x1D3FF0` aplica el modo 2 (`x=-0.2x, y=0.2y, z=0.2z`). `snow_origin` usa
  el ojo/adelante de cámara convertidos a lógicas (`-5*c.pos.x`, `5*c.pos.y/z`; `-fwd.x`) antes de
  `ojo + 2200*adelante - (800,300,800)` y el tope `y<=-900`; el desplazamiento de paralaje
  `(origen_viejo-origen_nuevo)*(0.3,0.6,0.3)` se hace en lógicas. Esto reproduce el movimiento
  inverso al mover la cámara del video PS2 de referencia.
- **Dibujo exacto de nieve:** cada copo es un quad texturado `0x2B01` con UV de `DAT_00397110`
  (`u=0.9375..1`, `v=0..0.0625`; el índice impar voltea U), tamaño `(i&3)*2+12` lógico
  (×0.2 en vista), color crudo `200` → GS `100` → `0xC8`, y `0x1843C0`/`0x1845E0` usan el RNG PS2
  en el mismo orden (`y,x,z` al crear; `x,z` al reactivar). `weather_data.py` embebe la tira
  superior `128x8` (`WX_TEX_2B01_TOP8_IDX`).
- **Pruebas:** `tools/weather_test.c` valida caja lógica, textura/UV/color de los 42 quads de nieve,
  y sigue PASS. CI `Emulador` de nieve (run `50481153839`) y lluvia (`50481143968`) en verde;
  capturas de nieve muestran los copos texturados y el estadio nevado.
