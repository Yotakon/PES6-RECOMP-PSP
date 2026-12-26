# 66 — Luces y sombras de PES 6 PS2 (16/12/2026)

> **Actualización (26/12/2026):** la geometría, el rig y las luces exactas están en
> `docs/91-sombras-ps2-datos-exactos.md` (recurso 5316, bloques LOD 0/1/2, cadenas DMA y
> fórmula de las 4 luces nocturnas). Lo de abajo queda como historial de la investigación.

Investigación del sistema de sombras/luces de PES 6 PS2 (`SLES-543.62`) con el GS
dump real de Nou Camp de noche (`dump.gs`, 4 frames) y la captura de referencia
(`Pro Evolution Soccer 6_SLES-54362_20261216152423.png`), el ejecutable PS2, el
overlay `game.ovl` de `over_PS2.afs` y el runtime nativo (`runtime/common/ge*.c`).

## Herramientas

- `tools/ps2/gsdump_inspect.py` (`info`/`draws`/`tex`) y
  **`tools/ps2/gsdump_shadows.py`** (nueva): `frames` compara los frames del dump;
  `scan` lista grupos oscuros con estado GS y alfas; `group --group 33` reconstruye
  triángulos con la regla ADC+paridad, separa componentes conexas y saca PNGs;
  `lights --group 33` factoriza copias de una misma plantilla (alturas relativas y
  desplazamientos en pantalla por foco).
- `tools/ps2/gsdump_shadows.py` usa solo la biblioteca estándar y reutiliza el
  lector GIF/GS de `gsdump_inspect.py`. Probado con el dump real:
  `frames`, `scan`, `group --group 33`, `lights --group 33`.
- Nota de parseo: en los grupos texturados con `STQ` la UV real es `S/Q,T/Q` (los
  campos `ST` en crudo van multiplicados por Q); `gsdump_inspect.py` todavía muestra
  S,T sin dividir por Q, pero para sombras (sin textura) no afecta.
- Ghidra: proyecto `build/ghidra_sles_r5900` (`SLES_543.62`), proyecto nuevo
  `build/ghidra_ps2_game` (`game.ovl` de `over_PS2.afs`, base `0x0099C000`, 4 272
  funciones; código hasta `0xD11740`, datos `0x1CE00`), y proyecto PSP
  `build/ghidra_proj` para comparar con las sombras de la versión PSP.
- Extracción de datos PS2: `tools/ps2/pes6_afs.py`, `tools/ps2/p6_import.py`,
  `tools/ps2/estadio/*`; `over_PS2.afs` con `tools/ps2/ps2_overlays.py` (extraído
  `game.ovl` a temporales).

## Evidencia del GS dump

### Frames

- 4 frames de 640x480, 236 grupos y 32 239 vértices cada uno; los tamaños de los
  grupos y sus estados/colores/bbox son iguales. No son bytes idénticos: `field`
  alterna 0/1/0/1 y 118 grupos tienen vértices distintos (diferencias de 1..25
  unidades GS = 1/16..25/16 px; en `g033` 30..122 vértices con delta máximo 1/16 px).
  Es la misma escena quieta con microvariación de cámara/animación entre campos.
- `g033` existe en los 4 frames con n=1984, ADC=1136, mismos 12 valores de color y
  misma bbox.

### `g033`: pasada de sombras (un solo draw para todos los objetos)

Estado GS (`tools/ps2/gsdump_shadows.py scan` / `group --group 33`):

- `PRIM=0x6C`: triangle strip (tipo 4), `IIP=1`, `TME=0` (sin textura), `FGE=1`
  (fog activo), `ABE=1` (blending activo), `FST=0`, `CTXT=0`.
- `TEST`: `ATE=0` (sin alpha test), `ZTE=1`, `ZTST=ALWAYS` (sin z-test;
  valor compuesto 0x31000), `AFTER` sin escritura de color por alpha.
- `ALPHA=0x44`: `(Cs-Cd)*As/128+Cd` con `Cs=RGB(0,0,0)` en todos los vértices →
  el color de destino se multiplica por `(1 - As/128)`: es una sombra negra
  multiplicativa; `As` va en 0..128 (0x80 = 100%).
- `ZBUF`: 16 bits (`zpsm=0xA`, `zbp=0xC0`), `zmsk=0` (escritura de Z activada).
- `FOG`: `F=0xf9` (249) constante en todos los vértices de `g033`.
- Bbox en pantalla: x −100.9..354.2, y 306.7..507.5; z GS 6415..11806 para la
  sombra grande, 2190..2643 para las lejanas y 5564..5898 para el balón (coherente
  con el plano del césped en profundidad).
- Colores de vértice: RGB=0, alfas por vértice {0,4,5,8,9,10,16,17,18,19,20,22};
  sin textura (`TEX0` no se usa).

Topología (regla del GS: un vértice con ADC=1 **no** hace drawing kick del
triángulo que acaba en él pero entra en la cola de la tira; con ADC=0 se dibuja
`(j-2,j-1,j)` y si `j` es impar se intercambian b/c por la paridad de la tira):

- 1984 vértices, 1136 con ADC=1 → **848 triángulos** exactos y **6 componentes
  conexas** por coordenadas:
  1. **c0: 624 triángulos**, 317 posiciones únicas, bbox (201.4..230.3,
     377.1..384.1), z 5564..5898, alfas 16..19. Es el **balón**: coincide con
     `g101` (320 vértices, 156 triángulos tras ADC) y son **4 copias de su malla**
     (4 × 156 = 624; además 4 bloques de 55 tiras, exactamente las 55 tiras de
     `g101`). El balón usa su malla real proyectada al suelo.
  2. **c1: 112 triángulos**, 67 posiciones únicas, bbox (−100.9..254.9,
     394.9..507.5), z 6415..11806, alfas 0,8,9,10,20,22. Centro de la estrella
     alrededor de (97,415), que coincide con las botas de **Lehmann** (`g103`
     cuerpo x87..110/y229..408, `g105`/`g108` botas y409..423). Son **4 copias ×
     28 triángulos** (bloques de 20 tiras contiguas s220..s299).
  3. **c2..c5: 4 componentes de 28 triángulos cada una** (18 posiciones únicas
     cada una, malla idéntica), bbox conjunta 256..354 × 306.7..316.1, z 2190..2643,
     alfas 0,4,5,10. Centro en (≈293,310), que coincide con las botas de `g118`
     (x287..301, y306..310) del jugador central `g115`/`g116`. Cada componente es
     **una copia** de la misma plantilla de 28 triángulos/18 vértices proyectada en
     una dirección distinta: entre las 4 forman una **estrella/X de 4 brazos**.
- No es un blob radial ni una silueta única: para cada jugador hay **4
  proyecciones distintas** de una plantilla fija de 18 vértices/28 triángulos; para
  el balón, 4 proyecciones de su malla de 156 triángulos. El orden en el stream GS
  es por foco (cada copia tiene las mismas 20/55 tiras y el mismo patrón ADC).
- Topología de la plantilla de jugador (28 triángulos, 18 vértices): dos huecos
  cuadriláteros en los pies (vértices 1-9-14-15 y 5-7-16-17, 8 aristas de borde en
  total, χ=0 → tubo/esfera con 2 agujeros), 10 vértices a altura ~0 (8 en los pies
  + 2 a h≈0.05), 5 a h≈0.48..0.56 y 3 a h≈0.97..1.0; es un **maniquí humanoide de
  baja poligonización**, no la malla real del jugador. La misma topología y
  geometría relativa aparecen en Lehmann y en el jugador de campo.
- Altura relativa y alfa base por vértice de la plantilla (factorización con
  `tools/ps2/gsdump_shadows.py lights --group 33`): h≈0 → alfa 10 (Lehmann 22),
  h≈0.05 → alfa 10/9 (Lehmann 20), h≈0.48..0.56 → alfa 5/4 (Lehmann 10/9/8),
  h≈0.97..1 → alfa 0. El alfa por vértice depende de la altura en la plantilla y de
  un factor por objeto relacionado con la distancia a cámara (jugador lejano:
  máximo 10; balón: 16..19; Lehmann: 20/22). El factor se aplica antes del redondeo
  a entero (los valores de Lehmann no son 2.2× exactos de los del lejano por el
  redondeo de la función por altura).
- Desplazamientos en pantalla de las 3 copias respecto a la 0 (por unidad de
  altura, en el plano del suelo y aproximación afín local): copia1 ≈ (+24.2,+7.1),
  copia2 ≈ (−67.5,+1.4), copia3 ≈ (−49.5,+8.8) px; la copia 0 está desplazada al
  otro lado (la plantilla centrada en los pies implicaría ≈(+35,−3) px). Son 4
  direcciones de foco repartidas en los 4 cuadrantes (dos hacia +x y dos hacia −x,
  con componente +z/−z), típicas de 4 torres de focos.
- Sólo llevan sombra en `g033` el balón, Lehmann y el jugador central (los tres
  más cercanos a cámara); los jugadores del fondo (y≈270) no tienen copias en
  `g033` (posible LOD/corte por distancia).
- `scan` no encuentra otra pasada de sombras sin textura: hay grupos negros
  pequeños/degenerados o texturados (`g001` clear 512×512, `g018/028/032/084/100/218/221`
  en un punto, `g029/030/031` texturados) pero ninguno con esta geometría y alfa.
  En los frames 1..3 no aparece ningún grupo nuevo equivalente.

Contraste con la captura: la captura (1920x1080, 16:9) muestra a Lehmann a la
izquierda con una **sombra en estrella/X** sobre el césped (varios brazos que se
cruzan en sus pies) y sombras suaves bajo jugadores lejanos; cualitativamente es
exactamente la unión de 4 siluetas alargadas proyectadas de la plantilla, no una
mancha redonda. La captura no es pixel-idéntica al dump (distinta relación de
aspecto/encuadre y quizá otro instante), por lo que no se midió posición exacta.

## Binario PS2 (`SLES-543.62` y `game.ovl`)

### Datos de luces del estadio: bloque de 416 B (clima/ambiente)

Los paquetes de modelo de estadio PS2 (entrada `base+8`, p. ej. 7609 día / 7646
noche de Nou Camp) llevan en el bloque 3, última ranura, un **blob de 416 B**
(`0x1a0`) por variante de clima; la plantilla PSP 9583 lleva otro blob de 416 B
con el mismo layout (por eso `tools/ps2/estadio/estadio_params.py` lo sustituye).
Layout observado (little-endian, `s16` con signo):

- `+0x00`: cabecera `u32 offsets = {0x10, 0x48, 0xF0, 0}` (3 secciones:
  `+0x10` longitud 0x38; `+0x48` longitud 0xa8; `+0xF0` longitud 0xb0).
- Sección A (`+0x10..0x48`): flags de clima/partículas y colores de cielo/niebla
  (p. ej. night clear: `b4 b4 aa` = 180,180,170 repetido; day clear:
  `fa f0 f0` = 250,240,240). Bytes `+0x13`/`+0x12` distinguen variantes.
- Secciones B (`+0x48`) y C (`+0xF0`): estructura repetida:
  - `+0x00` u32 flag (0 día, 3 noche);
  - `+0x04` `s16 ambient[3]` = (10,10,10) y 2 B de relleno;
  - 3 registros de 16 B: `u32 id (1..3), s16 v[3], s16 rgb[3]`;
  - `+0x3C` otro `s16 ambient2[3]` = (10,10,10) y relleno;
  - 3 registros de 16 B más;
  - `+0x74` bytes empaquetados (p. ej. `20 2a 2a 2f 00 02 00 0f ...`);
  - `+0x8C` (offsets `0xD4..0xEC` del blob): 7 floats de ambiente/escena.
- Valores medidos (Nou Camp):
  - day clear (7609): grupo1 `[(640,500,-600),(100,80,80)], [(55,65,65),(20,30,20)],
    [(-260,200,-50),(40,40,40)]`; grupo2 `[(640,500,-600),(30,30,30)],
    [(56,60,63),(25,30,25)], [(-260,200,-50),(30,30,30)]`; floats
    `(100, 0, 0.17, 0.20, 2.5, 0.22, 1.5)`.
  - night clear (7646): grupo1 `[(140,720,-150),(60,65,90)], [(67,76,80),(30,33,15)],
    [(210,230,-120),(70,70,70)]`; grupo2 `[(640,500,-600),(30,30,30)],
    [(56,60,63),(25,30,25)], [(-260,200,-50),(30,30,30)]`; floats
    `(80, 0, 0.15, 0.0, 2.5, 0.25, 1.1)`.
  - La sección C repite B con 6 bytes distintos en los colores de las luces 1/2 y
    8 ceros al final. Son **3 luces direccionales por juego** (dirección/posición
    `v[3]` + color `rgb[3]`) más ambiente; la versión día/noche cambia el primer
    juego y los floats de ambiente. No se ha podido asignar aún cada juego al
    sombreado de modelos frente a focos de sombra (los 4 focos de sombra del GS no
    están en este blob como 4 registros: o se derivan de estos 3 + una luz fija, o
    viven en otra tabla del ejecutable).

### API de estado/dibujo GS en `SLES_543.62`

Funciones verificadas por decompilación/desensamblado (Ghidra, proyecto
`build/ghidra_sles_r5900`):

- Contexto de paquetes GS en `0x0052ab10`; buffer actual `uRam0052ab30`.
- Estado GS cacheado en BSS (direcciones globales de Ghidra, gp-relativas):
  `uRam0052aaf0` = TEST, `uRam0052aaf8` = ALPHA, `uRam0052ab00/01/02` = FBA y
  flags/modo de proyección, `uRam0052ab38/40/48` = contexto de textura/paleta.
- `FUN_001ceb90` (`0x001ceb90`): estado base de escena:
  `TEST = 0x50003` (ATE=1, ATST=ALWAYS, ZTE=1, ZTST=GEQUAL), `ALPHA = 0x44`
  (source-over `(Cs-Cd)*As/128+Cd`), `FBA=0`, `FOGCOL=0`, flags 0.
- `FUN_001ceab0` (`0x001ceab0`): vuelca el estado a GS escribiendo por
  `FUN_001038e8(ctx, reg, valor)` los registros **0x47 TEST, 0x42 ALPHA, 0x4A FBA,
  0x3D FOGCOL** (más `FUN_001036f0`/`FUN_00103778`/`FUN_00103790`/`FUN_00103748`
  de construcción/kick del paquete). Es la evidencia de que el juego usa
  `ALPHA=0x44` y `TEST` en todas las pasadas 3D.
- `FUN_001cebf0` (`0x001cebf0`): pone **ZTE=1 y ZTST=ALWAYS** en TEST:
  `TEST = ((TEST & 0xFFF8FFFF) | 0x30000) & 0xFFFFC000 | 0x1001` (limpia bits
  16..18 y fuerzas 1/ALWAYS; deja ATE/AFAIL=1). Es el estado que encaja con las
  capas de suelo/sombra del GS (`ZTST=ALWAYS`).
- `FUN_001cec30` (`0x001cec30`): `TEST = (TEST & ~0x3FFF) | 0x1001` (limpia los
  campos de alpha test y conserva profundidad).
- `FUN_001cec60` (`0x001cec60`): fija `ALPHA` (uRam0052aaf8) desde argumento;
  `FUN_001cebd0`/`FUN_001cebe0` fijan flags/modo (`uRam0052ab02`/`01`).
- `FUN_001cecc0` (`0x001cecc0`) reserva/inicia el paquete (`uRam0052ab30`) para
  `FUN_001cec70` que lo lanza; `FUN_001ce940/001cea10/001cea60` fijan la textura/
  paleta.
- `FUN_001d3260` (`0x001d3260`): convierte la **lista de comandos interna** de PES
  a paquetes GS; `FUN_001d3090` calcula su tamaño. Despacha opcodes 0x1B3/0x1A3/
  0x193/0x183/0x73/0x63/0x53/0x52/0x43/0x42/0x34/0x33/0x24/0x23/0x14/0x13/0x12/
  0x4/0x3/0x2, con versión stub (baja a `FUN_001cf...`/`FUN_001d...`).
- `FUN_001ced30/001cedc0` y `FUN_001d4260`: emiten primitivas con color por
  vértice; `FUN_001d4450/001d3ff0`: billboard/quad; `FUN_001d4c20`: rechazo por
  clipping. En `FUN_001cedc0`/`FUN_001d4260` el alfa del vértice se pasa a GS
  como `A >> 1` (con `0xFF -> 0x80`), confirmando que en GS el alfa útil es 0..128
  (coherente con `g033`).
- Llamadores usados como referencia de la arquitectura: `FUN_00184f10` (lluvia),
  `FUN_00184200` (nieve), `FUN_0018d640` (malla/textura 0x274e/0x274f),
  `FUN_0017b2c0` (efectos de escena) y la larga lista de funciones 0x18..0x19
  que pasan por `FUN_001ceb90`/`FUN_001cebf0`/`FUN_001d3260`.

**Límite encontrado:** la función exacta que construye la geometría de `g033`
(4 proyecciones de la plantilla de 18 vértices / malla del balón con alfa por
altura) no está entre los llamadores anteriores de la API de sprites/partículas.
El render de modelos de PS2 usa el microprograma de VU1/skinning, que no está en
`SLES_543.62` ni en `over_PS2.afs` (sólo está el kernel de unpack VIF1 en el ELF,
ver `docs/48-vif-carga.md`); `game.ovl` se importó en Ghidra
(`build/ghidra_ps2_game`, base `0x0099C000`, 4 272 funciones; código
`0x3756C0` B, datos `0x1CE00` B) y sus llamadas externas al ELF quedan sin
referencia resuelta en el import raw. Queda pendiente para la siguiente sesión:
volcar los 16 KiB de micro del VU1 y la RAM del partido en ARMSX2, localizar el
microprograma/draw de sombras y las 4 direcciones de foco (buscar en el buffer de
VU1 la escritura de `XYZF2` con `RGBAQ` negro y alfa 0..22), y confirmar si la
plantilla de 18 vértices está en memoria/VU1 o se genera desde huesos. Datos
útiles ya preparados para esa búsqueda: `tools/ps2/gsdump_shadows.py lights`
devuelve las alturas y direcciones en pantalla, y el blob de 416 B da las tres
luces de escena.

## Runtime nativo actual (`runtime/common/ge.c`, `ge_gl.c`, `ge_vk.c`)

- `ge.c` ya implementa iluminación por vértice estilo GE/PSP:
  - `vshared_lights()` lee hasta **4 luces** (`C_LIGHTENABLE0..3`,
    `C_LIGHTTYPE`, `C_LIGHTPOS`, `C_LIGHTATT`, `C_LIGHTAMB/DIFF`) y material
    (`C_MATEMISSIVE`, `C_AMBIENT`, `C_MATAMBIENT`, `C_MATDIFFUSE`,
    `C_MATUPDATE`, `C_MATALPHA`, `C_REVNORMAL`).
  - `light_vertex()` calcula emisiva + ambiente + difusa (direccional/punto con
    atenuación; **sin specular ni spot**), con normal transformada por `S.world`
    y blending por huesos.
  - Niebla lineal por Z de vista (`fog_z`, `fog_end`, `fog_scale`).
  - La ruta GPU (Vulkan `xf_block_new` + shader de bloques de 1 KB) replica luces,
    material y niebla; GL/software usan `light_vertex` en CPU.
- Mallas de estadio P6M2 (`p6mesh.c`/`mesh_draw`):
  - Se dibujan con `C_LIGHTING=0`: el color por vértice es el V4-8 PS2 horneado
    (gris x2) y la textura P6TX.
  - `mesh_draw` soporta `atest_ref=1`, `bilinear=1`, `blend` (source-over
    `SRC_ALPHA/INV_SRC_ALPHA`, sin escritura Z), `ground_decal` (sin z-test) y
    `ground_decal`/`line_layer`.
  - `p6_import.py` marca como `flags=1` y `p6mesh.c` omite secciones con V4-8
    negro o alfa 0 (sombras/decales del estadio) y `black_overlay()` salta
    texturas de solo alfa/casi transparente. No hay pase de sombras dinámico.
- `overlay_draw()` (`pes6_ge_set_overlay`, usado por `weather.c`) dibuja geometría
  3D propia **después de la escena y antes del HUD**, con `ztest GEQUAL`,
  `zwrite=0`, `blend` source-over, `fog=0`, sin textura; soporta CPU/GL/Vulkan
  con el mismo pipeline. `weather.c` sólo dibuja lluvia/nieve/nublado.
- `FOGCOL`/`FGE` de PS2: en el dump `g033` lleva `FGE=1` y `F=249` constante; el
  runtime sólo aplica niebla cuando el juego activa `C_FOGENABLE`/`FOGCOLOR`.

## Diseño propuesto para replicar las sombras PS2

1. **Fuentes de sombra**: recoger por cuadro los transformadores de mundo de los
   jugadores (matriz de mundo / huesos que ya usa `ge.c` en `model_render` y
   `ps2body.c`; el objeto balón ya se identifica en `balls.c`/`ball3d.c`). Para
   cada objeto: posición del pie (traslación de mundo/bone raíz), altura de la
   plantilla y LOD visible.
2. **Plantilla**: usar la plantilla de 18 vértices/28 triángulos observada en GS
   (dos huecos de pie, 3 niveles de altura) o, como primera aproximación, un prisma
   vertical de 8 caras; el balón puede usar la malla de balón actual (`ball3d.c`,
   156 triángulos). Guardar la plantilla como tabla estática en `ge.c`/nuevo
   `shadows.c` (alturas normalizadas 0..1 y alfa base 0..10; dos huecos de pie).
3. **Proyección**: por objeto, 4 focos direccionales. Proyectar cada vértice al
   plano del césped `y=0` (`p' = (x - y*dx/dy, 0, z - y*dz/dy)` o matriz de
   proyección 4×3 que anula Y y desplaza X/Z proporcional a Y), generar 4 copias
   (una por foco), con la misma topología de tiras/ADC que la plantilla. El
   alfa por vértice = `base(h) * factor(distancia)` con `base(h)` ≈
   `round(10*(1-h))` y factor por distancia al estilo PS2 (lejano ~1, cerca ~2,2),
   saturando a 22 en 0..128; convertir a PSP `A = round(A_ps2*255/128)` (≈2×)
   porque `ge.c` mezcla con /255 (`blend_factor` 2/3) y la PS2 mezcla con /128.
4. **Estado GE**: `c.textured=0`, `c.ate`/`c.atest=0`, `c.lit=0`, `c.fog=0`,
   `c.gouraud=1`, `c.blend=1` con `blend_eq=0, blend_a=2, blend_b=3`
   (SRC_ALPHA/INV_SRC_ALPHA), `c.zwrite=0`; `c.ztest` según orden:
   - ideal PS2: dibujar **después del césped/estadio y antes de los jugadores**
     con `ztest` desactivado (`ZTST=ALWAYS`, como `FUN_001cebf0`/`g033`) para que
     los jugadores tapen la sombra por orden de dibujo; o
   - con el gancho actual `pes6_ge_set_overlay` (después de jugadores), usar
     `ztest=1 GEQUAL` contra el z-buffer del césped y un bias mínimo, sin escribir
     Z (`zwrite=0`), para que los píxeles tapados por jugadores se descarten.
   El rasterizador software (`draw_triangle`/`fragment`) y los shaders GL/VK ya
   soportan color por vértice RGBA interpolado y blending; no hace falta shader
   nuevo si se emiten como triángulos con `v_col`.
5. **Integración**: añadir callback `pes6_ge_set_shadow(fn)` (o reutilizar el
   `overlay` con un segundo callback antes/después de escena) que reciba la
   matriz de vista/cámara y el z-buffer actual, y llame a un `shadow_draw()` que
   use `vertex_transform`/`draw_triangle` en CPU o el mismo camino de GL/VK.
   Mantener el `overlay` de clima separado para no mezclar su cámara. Para P6M2 ya
   se omiten las sombras/decales del estadio; el pase dinámico sólo añade las
   sombras de balón/jugadores (que el estadio nativo no trae).
6. **Pruebas**: (a) dump/regresión software con `PES6_GE_DEBUG` comparando
   estados `blend=1 ztest=0`; (b) escena de partido con Lehmann: 4 brazos en
   estrella bajo los pies y sombra bajo el balón; (c) GL y Vulkan (shader de
   bloques) con el mismo resultado; (d) medir coste (2 objetos × 4 × 28 + balón ×
   4 × 156 ≈ 848 triángulos, igual que PS2).

## Triángulo negro del campo en el estadio convertido

Sí tiene relación con las capas de sombra/decal del estadio. En la conversión
directa PS2→PSP (`tools/ps2/estadio/estadio_armar.py` + `psp_stadium.py`), los
trozos del estadio pasan por `estadio_gpu.color_luz()` cuando `PES6_LUZ=1`. Esa
función leía la tabla V4-8 de PS2 (`RR GG BB AA`, con `0x80` = opaco) y devolvía
`0xFF000000 | g*0x010101`: **ignoraba el alfa y forzaba A=0xFF**, y convertía a
gris sólo el canal R. En Nou Camp (ko 7609) eso convierte capas negras
translúcidas/invisibles en triángulos negros opacos, por ejemplo:

- slot 6, chunk 13: textura `0x2742`, 4 índices/2 triángulos, bbox
  x 2944..3021, y=0, z −1792..−1152, V4-8 `(0,0,0,0)` → antes `0xFF000000`
  (negro opaco), ahora `0x00000000` (invisible);
- slot 6, chunk 10: textura `0x2735`, V4-8 `(0,0,0,0)/(0,0,0,32)` → ahora
  `0x20000000`; chunk 17 textura `0x2717` (`0/64`) → `0x40000000`; slot 1
  chunk 30 textura `0x2717` (`0/64`) → `0x40000000`.
- En cambio los trozos normales con V4-8 `... ,128` siguen saliendo ~opacos
  (`min(255,2*128)=255`).

Corrección aplicada en `tools/ps2/estadio/estadio_gpu.py::color_luz`: conserva
los 4 canales medios de V4-8 escalados ×2 (`A<<24 | B<<16 | G<<8 | R`), igual que
la textura (`min(255,a*2)`). Es un cambio compatible con los trozos opacos
actuales (mismo color cuando R=G=B y A=128) y evita el triángulo negro de las
capas de sombra/decal; no se regeneró ni sustituyó el pack del dispositivo.
Alternativa si el renderer PSP no mezclara alfa en alguna capa: pasar a
`estadio_armar.py --omitir` las texturas de máscara puras (`0x2717`, `0x2724`,
`0x2735`, `0x2742`) en `psp_stadium.py`, pero la corrección de alfa es preferible
porque conserva las sombras/líneas del estadio.

## Comprobación en el paquete del estadio (18/12/2026)

Se revisó Nou Camp (`PS2 02 Catalonia Stadium`) para ver si la plantilla de 18
vértices/28 triángulos o las 4 proyecciones vivían en el estadio:

- **Paquete principal** (`base+8`: 7609 día despejado / 7646 noche despejada, y
  las 6 variantes 7601..7670): públicos `base+0..7`, modelos del bloque 2 (15
  ranuras), paquete auxiliar `base+9`, vallas `base+10` y extras 7612..7615.
  Ningún chunk contiene 18 posiciones únicas/28 triángulos con la topología del GS
  (46 aristas, 8 de borde). Los bancos compartidos 6913..6940 y 9465 solo tienen
  texturas.
- **Bloque 3 (datos crudos, 5 sub-bloques):** `c0` (13008 B) y `c1` (2000 B) son
  datos de partículas de lluvia/nieve (`FUN_001884a0(0/2)` → `FUN_00187bb0`
  reorienta cuádruplos); `c2` (7216 B) y `c3` (27200 B) son tablas de cielo/
  efectos (`FUN_001870f0`/`FUN_001894a0`); `c4` (416 B) es el blob de clima/luces
  (`FUN_00188a60`). **Bloque 4:** dos sub-bloques de secuencias/cámara de
  introducción (`FUN_0019f4d0`/`FUN_0019f650`). El barrido de listas de índices
  VIF de 36/84 entradas y de tablas 18×3 da 0 coincidencias con la plantilla; los
  dos cortes int16 con conteos 10/5/3 en `c0` son coincidencias dentro de los
  cuádruplos de partículas.
- **Luces:** el blob de 416 B lleva dos grupos de 3 registros de luz (día: 3
  direcciones únicas; noche: 6). Proyectar esos vectores no reproduce la relación
  afín entre las 4 copias de `g033` (error relativo mínimo ~0,36 frente a ~0,0 de
  un ajuste exacto), así que las 4 proyecciones de la sombra no salen directamente
  de esos registros.

Conclusión: la plantilla de 18 v/28 t no está almacenada en el paquete del estadio
de Nou Camp; debe seguir en código/datos del motor (`SLES`/`game.ovl`) o generarse
en tiempo de ejecución.

## Tres formas de sombra y máscara alfa 0x0081 (18/12/2026)

Revisión de `S_TEXT.AFS` y `0_TEXT.AFS` tras confirmar el usuario que hay tres
formas (`sombra`, `sombra de estrella`, `sombra de punto`) y que la de punto está
en lluvia:

- **`S_TEXT.AFS` no contiene la máscara de sombra.** Sus 421 entradas son 392
  packs TXS (1240 widgets; 1235 imágenes decodificadas con `pes2_tex.py`) y 29
  entradas `00060100` que son **tablas de textos**, no imágenes ni mallas
  (`Campeón`, `Esperar`, `Cargando`, `RC`, `LM`, `AO`, `PIER`, `Juan Carlos
  Rivero`, `Iñaki Cano`). Las únicas máscaras de solo alfa son emblemas/logos UI
  y los patrones de camiseta `uni_gk_shirts_00..07` / `uni_pl_shirts_00..07`
  (entradas 15, 125 y 126, 256x256, blanco con alfa disperso).
- **`0_TEXT.AFS`:** barrido de 14414 registros de textura (776 IDs únicos en
  paquetes normales); las máscaras de solo alfa incluyen el techo de estadio
  `0x2717` (128x128 8bpp, RGB 0, alfa 0..128), `0x2724`, `0x273e`, `0x2744/45`,
  `0x2748..4b`, `0x2af8..fe`. La máscara de las sombras de punto es
  **`0x0081`** (entrada **5451**, 128x128 4bpp, 16 colores RGB negro con alfa
  0..100): un atlas con las **tres formas**:
  - `sombra` (esquina sup. izq., píxeles 1..42,1..42): silueta alargada en
    diagonal;
  - `sombra de punto` (esquina sup. der., 70..121,6..57): mancha redonda suave;
  - `sombra de estrella` (mitad inferior, 17..110,65..126): X de 4 brazos.
  `0x26f2` (32x32 radial blanco de la entrada 5445) no es la máscara del pase de
  partida. El atlas se decodifica con el layout PSMT4 real de la GS y la CLUT
  intercalada PSMCT32; con el layout `Swizzle4to32` antiguo salía ruido de bandas.
  **También existe el mismo recurso en `psp_0_text.afs`** (id `0x81`, entrada
  5584, misma cabecera 128x128 4bpp, paleta de alfa PSP 0..200 y texeles en
  layout PSP; es un asset compartido PS2/PSP). La copia extraída y verificada
  aquí es la **PS2** (`ps2_0_text.afs`, entrada 5451) y coincide con la VRAM del
  GS dump PS2 en `g037`. **Mismo atlas, uso distinto:** la PSP lo usa como la
  textura simple de sombra bajo el jugador; la PS2 solo lo usa en los quads
  texturados de punto/contacto (`g036`/`g034`/`g037`, `TME=1`, `ZTST=ALWAYS`,
  alfa bajo), mientras las sombras principales de día/noche son geometría sin
  textura (`g035` silueta 262 tri/144 posiciones; `g033` estrella 4×18v/28t).
  Por eso el runtime PS2 no debe usar el atlas como sombra única.
- **Dump de día (`tmp/gs_day`, frame 0, `g035`):** una sola silueta por objeto
  (sin 4 copias): jugador 262 triángulos/144 posiciones únicas (alfa 1..22,
  caja -136.6..129.5, 362.1..460.2 px, z 7323..12690) y balón 156 triángulos/80
  posiciones (alfa 21, caja 206.1..220.5, 332.6..336.8). Estado `PRIM=0x6C`
  (`ptype=4, IIP=1, TME=0, FGE=1, ABE=1`), `TEST ZTE=1 ZTST=ALWAYS ATE=0`,
  `ALPHA=0x44` (negro multiplicativo), `FOG F=249`, sin textura.
- **Dump de noche (`build/gs_dump_20261216`, `g033`):** estrella confirmada, 4
  copias de la plantilla 18 v/28 t por jugador (112 triángulos en Lehmann) y 4
  copias de la malla del balón (624 triángulos), mismo estado sin textura.
- **Dump de lluvia (`tmp/gs_lluvia_verano`, `g037`):** el pase de punto es un
  grupo **texturado** (`PRIM=0x74`: `ptype=4, IIP=0, TME=1, FGE=1, ABE=1`,
  `ALPHA=0x44`, `ZTST=ALWAYS`, `ZTE=1`) con `TBP=0x3a40`, `PSM=PSMT4 128x128`,
  `CBP=0x3f70`, `CSM=0`, `CSA=0`. Decodificado con la VRAM del estado, la
  textura es exactamente `0x0081` (los mismos 16 niveles de alfa que la paleta del
  archivo); sus 3 quads visibles están bajo Lehmann (alfa 62), el balón (alfa
  55) y un jugador lejano (alfa 9), con color de vértice `(128,128,128)` y
  varios quads degenerados en el mismo punto. No hay grupo sin textura tipo
  `g033`/`g035` en lluvia: lluvia/nublado usa punto.
- **Quads texturados en día/noche (UV exactas, 18/12):** el mismo estado y
  textura de `g037` aparece en día `g036` (1 quad, alfa 34, caja
  1.2..222.5,343.6..406.9) y noche `g034` (2 quads, alfa 24/11, cajas
  -3.9..176.4,393.6..447.6 y 264.4..325.9,307.1..312.9). La UV real de la GS es
  `S/Q,T/Q` (la Q va en la parte alta de `RGBAQ`; el parser ya la divide):
  - `g036` (día): `u=0..0.5, v=0..0.5` → **máscara `sombra`** del atlas.
  - `g034` (noche): `u=0.15..0.85, v=0.5..1` → **máscara `sombra de estrella`**.
  - `g037` (lluvia): `u=0.5..1, v=0..0.5` → **máscara `sombra de punto`**.
  No son "blobs de contacto" genéricos: el día y la noche usan máscaras
  distintas del atlas; las pasadas geométricas sin textura `g035`/`g033`
  también están presentes en sus dumps, y su relación exacta con estas
  máscaras (quién las usa y cuándo) queda pendiente de revertir en el motor.
- **Herramientas:** `tools/ps2/gsdump_inspect.py` corregido: `_unswizzle4` usa
  el layout PSMT4 real, `cmd_tex` lee la CLUT intercalada PSMCT32 con
  `_clut_rgba`, el parser actualiza `ST` y divide `S/Q,T/Q` con la Q de `RGBAQ`.
  Nueva `tools/ps2/pes6_shadow_masks.py`: lista la entrada, extrae `0x0081` de
  `ps2_0_text.afs` y escribe `shadow_atlas.png`, `sombra.png`,
  `sombra_punto.png` y `sombra_estrella.png` (probada con el AFS real:
  128x128, alfa 0..200). **El runtime no debe aproximar estas sombras:** los
  modos `sun`/`star`/`point` con discos radiales/direcciones inventadas que se
  probaron en `shadows.c` se retiraron; falta implementar el pase texturado
  exacto con `0x0081` y extraer del motor los datos exactos de las pasadas
  geométricas.
