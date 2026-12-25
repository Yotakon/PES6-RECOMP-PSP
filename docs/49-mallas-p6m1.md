# 49 — Mallas P6M1 en el GE (caras y pelo de PES 2021 en el port)

Rama `vif-carga`. Carga y **sustitución en el dibujo** de las mallas del mod
(contenedor propio `P6M1`, ver la rama `cara-2021-pes6` y su `docs/49`).

## Qué hace

- `runtime/common/mesh.c|h` — al arrancar recorre `<mods>/faces/*.mesh` y
  `<mods>/<versión>/faces/*.mesh`, valida `P6M1` (u32 versión, vértices de 32 B
  `x,y,z,u,v,nx,ny,nz`, triángulos u32) y guarda el id del nombre (`1475.mesh`
  → jugador 1475; `*_pelo.mesh` → sin id propio).
- **`faces/map.txt`** (el mismo de Kitserver; toda la información va ahí):
  `<id jugador>,"archivo"`, una línea por jugador y tipo:
  - `.mesh` → malla P6M1 que sustituye la cabeza (este lector);
  - `.bin` → entrada de cara/pelo del juego (Kitserver);
  - `.png` / `.pam` → textura de cara de ese jugador (faces.c).

  Cada lector toma solo su extensión: las mallas P6M1 nunca se cargan como cara
  del juego (era el `indirect call to 0x00000000` al entrar al partido) y kserv
  ignora `.mesh/.png/.pam`. Ejemplo: `1475,"valderrama.mesh"` (Adebayor).
- La textura es un **PNG RGBA** del mismo nombre que el mesh
  (`valderrama.mesh` → `valderrama.png`), leído con `runtime/common/png.c`
  (zlib del port; 8 bits, sin entrelazar, tipos 0/2/3/4/6). Se reduce a 512 de
  lado como mucho (el camino GPU solo sube hasta 512). El `.pam` de antes se
  sigue leyendo como respaldo.
- `ge.c` §6b — `pes6_ge_set_mesh()` registra un gancho que, por cada primitiva
  texturizada, recibe la **dirección y tamaño de la textura** que el juego va a
  dibujar. Si devuelve una malla, el GE la dibuja en ese punto (con las matrices
  del juego: mundo, vista, proyección) y **oculta el resto de esa instancia**
  hasta el siguiente `model_render`.
- `faces.c` — usa el seguimiento de jugador que ya existía (`model_render` →
  personaje → ficha → id) y contesta con la malla del jugador cuando la
  primitiva enlaza exactamente las texels de su cara
  (`pes6_chara_face_texels`). No hace falta `faces/index.txt`: basta con que
  haya mallas cargadas.

## Escala: P6M1 está en unidades int16

La cara de PES 6 PSP (entrada 2024) tiene 152 vértices y va de y −40,4 a 6,8 en
unidades del `psp_malla` (`p * 1024`), es decir **int16 −1320..222**. La malla
2021 convertida (`fmdl_mesh.py`, `ESCALA 7032.7`) da **y −1290..216**: el mismo
espacio, en unidades int16. El GE decodifica posiciones int16 como
`valor / 32768`, así que el factor por defecto es **1/32768** (no 1/32: 1/32 era
la unidad del render de `psp_malla`, que multiplica por 1024).

`PES6_MESH_SCALE`, `PES6_MESH_OFF="x,y,z"`, `PES6_MESH_SWAP=1` (x<->z) y
`PES6_MESH_ROT="rx,ry,rz"` (grados) lo ajustan sin recompilar;
`PES6_MESH=0` apaga la sustitución y `PES6_MESH_LOG=1` saca por `pes6.log` la
caja de la malla, la escala y cuántas primitivas del juego se ocultaron.

## Cara de PES 2021 (FMDL) sin cuello (11/12/2026)

Herramienta: `tools/cara/fmdl_face.py FACE_HIGH.fmdl ORAL.fmdl SALIDA.mesh [--corte-y -1035]
[--sin-fondo] [--atlas ATLAS.png]`.

- **Piezas** de `face_high.fmdl` (medidas con el mod de Valderrama): 0 cuello/pecho **se
  descarta**, salvo su pieza de **fondo de cuenca** (58 v; es la que tapa el recorte del pómulo y
  la que hace que la cara se vea bien); 1/3/5 pestañas, cejas y párpados; 2 cabeza (1 788 v);
  6 fondo/oclusión (40 v, dos piezas). `oral.fmdl` (325 v) = dientes y boca interior.
- **Corte**: plano y = −1035 (unidades de la cara, 2 bajo el mentón como la cara de PES 6 PC),
  con **interpolación de UV**, anillo soldado y **relajado 6 pasadas**, y **tapa** en abanico.
  Resultado con Valderrama: **2 426 vértices y 4 395 triángulos** (sin cuello, cara cerrada).
- **Giro de cabeza**: la malla se dibuja con las matrices del juego en el gancho
  `model_render`, así que sigue al hueso de la cabeza sin código extra.
- **Ojos**: se usan los de **PES 6 PSP** (`--ojos <entrada 2024>`): 16 vértices en el trozo de
  0x1F60 (14 B; índices en las tiras 3+4+3+6), escalados y centrados en cada cuenca de la cabeza
  2021 (centro (733,−357,±188), radio 100; si solo hay un hueco se espeja), con las UV llevadas
  al trozo de atlas de los ojos. La malla 4 de 2021 (local al hueso, *half*) no se usa. Y la **animación** de
  cejas/ojos/boca: la cara de PES 6 tiene un solo hueso, así que hay que medir si el juego
  deforma vértices en RAM para replicarlo; si no, se mueven las piezas por estado del partido.
- Ojo con los números de la tabla de `docs/49-cara-2021-pes6.md` (rama `cara-2021-pes6`): su
  columna «triángulos» son **índices** (×3). Reales: 370, 34, 3 478, 90, 302, 104, 46 y 530.

## Estado

- Cabeza: hecha (se dibuja en el sitio de la cara del juego, con su atlas).
- Pelo: la malla se carga, pero **todavía no se sustituye**: hay que saber qué
  textura enlaza el modelo de pelo del jugador (entrada propia, 3537+ID) para
  reconocerlo; el log de la primera prueba lo dará.
- Materiales: un solo atlas por malla (el pelo lleva el suyo en `.pam`).

## Corrección de la cara 2021 (13/12/2026)

Primera prueba con Valderrama: la textura y la malla se veían mal. Causas y arreglos:

- **Piezas 1/3/5/6** (pómulo, cejas, pestañas, oclusión) **no usan el atlas de la piel**:
  son `eyeline_SG` (sin difusa), `fox_eyelash_mat` y `fox_eyeOcclusion_mat`. Metidas en el atlas
  de piel salían como solapas de piel sobre los ojos. Ahora solo se añaden con `--detalles`.
- **`oral.fmdl`** tiene su propia textura (`fox_oral_teeth_mat`): tampoco va con el atlas de la
  piel. Se pasa `-` salvo que se quiera convertir aparte.
- **Sin corte por defecto**: la cara de PES 6 PSP (entrada 2024) va de **y −1 320 a 222** y la de
  2021, con `ESCALA 7032.7`, de **−1 290 a 216** (mismo espacio). El corte `-1035` (pensado para
  la cara de PC) **cortaba el mentón**; ahora `--corte-y` es opcional.
- **`--sin-fondo`**: la pieza de fondo de cuenca es de la malla 0 (pecho, hasta y −2 551); sin
  corte no hace falta y dejaba púas bajo la barbilla.
- **Ojos**: los 16 vértices que saca `ojos_psp` de la entrada 2024 no forman la esfera
  (x 428..776, y −238..−74, z ±174). Con `--ojos-tex` y sin `--ojos` se generan **discos de 16
  segmentos** en cada cuenca, orientados hacia fuera, con la UV 0..1 del trozo de ojos.
- **Textura de ojos**: `eye_sclera_bsm.ftex` es **BC7** (DDS con cabecera `DX10`: formato en
  `+0x80`, datos en `+0x94`); decodificar con `decode_bc7`. Antes se decodificaba como BC1 y
  salía ruido.
- **Atlas**: 512×512 limpio, piel 384×384 arriba a la izquierda y ojos 128×128 en (384,384);
  las UV de la piel se escalan ×0.75 y las de los ojos van a 0.75..1.

Resultado con Valderrama: `valderrama.mesh` **1 819 vértices / 3 510 triángulos** (cabeza 1 788 +
2 discos de ojos) y `valderrama.png` 512. Se ve la cara completa (cejas, bigote, barbilla), sin
solapas ni mentón cortado. Falta el pelo (malla aparte, sin gancho todavía).

## Pelo 2021 junto a la cara (13/12/2026)

El pelo de PES 2021 es `hair_high.fmdl` (4 mallas, 7 222 v / 8 624 tri, `hair_parts_bsm_alp`
1024 DXT5 con alfa; se baja a 512). Herramienta: `tools/cara/fmdl_pelo.py`, que ya lo convertía.

- **Convención de nombre**: `<nombre>_pelo.mesh` (+ su `.png`) en la misma carpeta que
  `<nombre>.mesh`; `mesh.c` las enlaza al terminar el escaneo (no se buscan por id).
- **Dibujo**: `faces_mesh` devuelve la cara con `hair` apuntando a la malla del pelo y `ge.c`
  la dibuja **después**, con su atlas y con **alpha test forzado** (`GEQUAL 0x80`), porque las
  tarjetas del pelo llevan el corte en el alfa y la primitiva de la cara puede no tenerlo.
  `PES6_PELO=0` lo apaga para comparar.
- Resultado: `valderrama_pelo.mesh` (7 222 v) + `valderrama_pelo.png` (512). Falta verlo en el
  juego: el pelo son tarjetas planas y con blending del juego puede necesitar orden o dos pasadas.

### Orientación (13/12/2026)

En la primera prueba en el juego (Adebayor, APK de `6367c8a`) la cabeza salía **de cabeza**: el
espacio de la cara del juego va con **Y hacia abajo**, así que hay que **espejar Y** y encajar la
altura en la cara de PES 6 PSP, que va de **mentón +222 a coronilla −1 320**:

- `fmdl_face.py --alinea-psp`: `chin, crown = min/max(Y)`; `escala = 1542 / (crown - chin)`;
  `Y' = 222 - (Y - chin) * escala`, y `N.y = -N.y` (es un espejo).
- `fmdl_pelo.py --alinea FACE_HIGH.fmdl`: calcula el mismo `chin/crown/escala` con la malla de la
  cabeza y aplica la misma fórmula al pelo, para que vayan juntos.

Con Valderrama: escala Y 1.0239, cara **y −1320..222**, pelo **y −1958..459** (cuelga por debajo
de la barbilla). `valderrama.mesh` 1 819 v / 3 510 tri, `valderrama_pelo.mesh` 7 222 v / 8 624 tri.

### Los ojos del FMDL (13/12/2026)

La cara de 2021 trae los **párpados pintados cerrados** en `face_bsm_alp`; los ojos van aparte.
Qué hay en `face_high.fmdl` (medido, coordenadas de la cara):

| pieza | v | material | dónde | qué es |
|---|---|---|---|---|
| 0 | 237 | fox_skin_mat | y 1.388..1.705 | cuello/pecho |
| 1, 3 | 32, 72 | eyeline_SG | y 1.70, z 0.15 | línea húmeda del párpado (sin difusa: cubemap+máscara) |
| 2 | 1788 | fox_skin_mat | y 1.568..1.782 | cabeza |
| 4 | 184 | collar_ao | un punto (half, local al hueso) | AO del cuello; el parser no saca sus posiciones |
| 5 | 134 | fox_eyelash_mat | y 1.698..1.709 | pestañas |
| 6 | 40 | fox_eyeOcclusion_mat | y 1.700..1.708, z 0.152..0.163 | **dos tarjetas de oclusión**, no la esfera |

- Ningún material usa `eye_sclera_bsm`: esa textura es del **modelo de ojos compartido del juego**
  (no viene en el `.fpk` del mod), así que aquí no hay malla de globo ocular.
- Probado `--ojos-malla 6` (con `--ojos-centra`): con la sclera sale un ojo negro y otro pálido —
  son planos de oclusión, no la esfera. `--ojos-malla 5` son las pestañas.
- Los 16 vértices que se leían como «ojos» de la entrada 2024 de PSP (x 428..776, y −238..−74,
  z ±174) son la **boca/dientes** (esa es su altura y su UV 0.63..1 / 0.66..0.83 en la textura).
- Por eso los ojos se siguen poniendo como **discos de 16 segmentos** en las cuencas de la cabeza
  (`cuencas()`: los bucles de borde a la altura del ojo), con la sclera en el trozo 0.75..1 del
  atlas, `R = 0.90·r` y `0.12·r` por delante para que no se hundan en la cara.

### Hueco del ojo y el fallo del desplazamiento (13/12/2026)

- **Fallo**: en `discos_ojos` el parámetro `off` (cuánto se adelanta el ojo) se **sobrescribía**
  con el contador de vértices del bucle: el segundo ojo se iba a `c + n·(17·r)` ≈ **2 300
  unidades** del primero. Eso era el «ojo mal acomodado» del informe, no la posición.
- **Hueco** (`--ojo-hueco F`, por defecto 0): se quitan los triángulos de la cabeza que tocan una
  elipse en cada cuenca (0.45·F·r de alto, 0.75·F·r de ancho), como las caras de PSP, que tienen el
  ojo aparte. Con 0.9 se van **249 de 3 478** triángulos.
- **Ojo** (`--ojos-r`, `--ojos-rv`): disco **elíptico** (0.85·r × 0.55·r) con la sclera en el trozo
  0.75..1; queda dentro del hueco y el párpado pintado hace de borde. `--ojos-esfera` prueba un
  globo (peor: se ve como una bola y el iris se descentra).
- Datos en el teléfono: `valderrama.mesh` 1 750 v / 3 339 tri + `valderrama_pelo.mesh` 7 222 v.
  Falta verlo en el juego con la APK `PES6-test-d423a6b`.

**Ojos dentro de la cuenca (13/12/2026).** El ojo va **metido** (`--ojos-dentro 0.15·r`), no por
delante; el hueco de la cabeza es pequeño (0.34·F·r de alto, 0.56·F·r de ancho, F 0.7 → 56
triángulos fuera) y el disco es mayor (1.0·r × 0.65·r) para que lo tape y no se vea el interior de
la cabeza. Esos son ya los valores por defecto de `fmdl_face.py` con `--ojos-tex`.

**La cabeza 2021 ya tiene un hueco de ojo (13/12/2026).** Buscando los bucles de borde de la malla
aparece **un** hueco real (2 733, −357, +188, r 139, 22 vértices); el otro lado está cerrado. Por eso
solo se abre el hueco que falta: `--ojo-hueco` **no toca un ojo que ya tiene borde**
(`min dist(borde, centro) < 0.5·r`), y el ojo va **metido** 0.2·r, disco 1.05·r × 0.7·r. Así los dos
ojos quedan dentro de la cuenca, con el párpado pintado de borde y sin sobresalir.

Esto es además el camino para lo que pide el usuario (deformar la malla rígida de la cara de PSP
sobre la de Valderrama para saber dónde van los ojos): la referencia buena son los **huecos** de la
malla, que ya coinciden con los párpados pintados.

**El ojo ocupa solo el ojo pintado (13/12/2026).** `cuencas()` devuelve además las semi-extensions
del bucle del ojo: **dz 128, dy 47** (una rendija de 2,7:1). El disco se hace exactamente de ese
tamaño (0.98×) y se mete 0.1·r; la UV toma **una banda central** de la sclera (`v = 0.5 ± 0.5/asp`,
asp = R/Rv) para que el iris no salga aplastado. Así el ojo animado ocupa solo el hueco pintado,
ni un píxel más. Valores por defecto de `fmdl_face.py` con `--ojos-tex`.

**Sin recorte y ojo sobre la piel (13/12/2026).** El recorte sobraba: el ojo va **en la superficie**
(el x de la piel en la ventana del ojo, +4) y tapa el hueco que la malla ya trae; nada de cortar
(se quitó `--ojo-hueco` por defecto). El tamaño sale del bucle del ojo (**dz 128, dy 47**) por
1.08 × 1.25 para tapar el hueco irregular. Queda por afinar el lado sin hueco (el modelo no es
simétrico) y, si se quiere exacto, el warping de la malla rígida de PSP sobre la 2021 (hace falta
su malla con posiciones y UV, que el port puede volcar con `PES6_GE_UVDUMP`).

**Previa de la malla para elegir triángulos (13/12/2026).** `tools/cara/preview_malla.py CARA.mesh
SALIDA.png [--vista frente|lado|arriba] [--sin-numeros] [--ojos --lado 1|-1 --r N] [--zoom x0,y0,x1,y1]
[--lista out.csv]` dibuja la malla sin textura, sombreado plano y aristas, y numera los triángulos
(índice en el fichero). `--ojos` recorta y numera solo la zona de los ojos; `--lista` escribe
índice, centro y área. Con `--piezas 2,1` se junta la cabeza con la pieza 1 (pómulo) tal como viene.

**La pieza 0 y el óvalo de la cuenca (13/12/2026).** La malla 0 (cuello/pecho, 237 v) tiene **dos
componentes**: el pecho (179 v) y un **óvalo de 58 v en la cuenca de UN ojo** (x 580..794, y −419..−326,
z 70..326). Es la única forma de ojo que trae el modelo y está solo en un lado.

`--ojos-oval` lo usa para **los dos ojos**: copia el óvalo, lo centra en cada cuenca, espeja el del
otro lado (z, UV u y winding) y lo lleva al **x de la piel** de su ventana. Con la sclera en el trozo
0.75..1 del atlas quedan los dos ojos en su sitio, sin recortar nada. Datos en el teléfono:
`valderrama.mesh` 1 901 v / 3 662 tri.

**El hueco del ojo con la pieza 6 (13/12/2026).** La pieza 6 (`fox_eyeOcclusion_mat`, 40 v/46 tri) es
la **forma de la cuenca**: su silueta en (y,z), escalada, es el recorte de la cabeza (`--corte-p6 F`;
F=1 → 88 de 3 478 triángulos fuera). El óvalo que trae la malla 0 se une a la cara como ojo
(`--ojos-oval`, espejado al otro lado) y queda dentro del recorte. Datos en el teléfono:
`valderrama.mesh` 1 870 v / 3 574 tri.

**Sin ojos, con la cuenca abierta y el pómulo de la 0 (13/12/2026).** La cara va con la malla 0
(tal como viene: cuello/pecho + **pómulo de la cuenca**, 58 v), la cabeza recortada con la silueta
de la pieza 6 y **sin ojos** (para decidir su sitio): `1800 v / 3482 tri`.

**Referencia de la cara de PSP (entrada 2024, parseada con `tools/ps2/pes6_models.py`).** Cabeza:
y −1292..217, z ±550, x 0..939 (unidades int16). Hay un trozo de **17 vértices** a **x 537..627,
y −659..−539, z ±337** que es el candidato a ojos (par, simétrico). Frente a la cuenca de la 2021
(**y −357, z ±188**) los ojos de PSP salen **~240 más bajos y ~150 más separados**; con la cabeza
alineada (misma caja) eso es un 54 % desde la coronilla, que parece demasiado bajo para ojos:
falta confirmar qué trozo es (el de 16 vértices, y −7..−2, es la boca).

**Recorte simétrico, por lado, y pómulo en los dos ojos (13/12/2026).** El recorte se hace con **una
sola** tarjeta de la pieza 6 (la del ojo que ya trae hueco, 20 v), **espejada y centrada en cada
cuenca** (`--corte-p6 F`), porque las dos tarjetas del FMDL no son simétricas. `--corte-p6-lado
+1|-1` recorta solo un ojo (el otro ya tiene hueco: el borde de +188 tiene 22 vértices, el de −188
ninguno). `--pomulo` pone el fondo de cuenca de la malla 0 en **los dos** ojos (espejado). Para
quitar triángulos concretos: `--quita "i,j,k"` (los números de `preview_malla.py`).

**Quitados a mano los triángulos marcados (13/12/2026).** Lista aplicada con `--quita`:
`1157,1160,1161,1162,1168,1169,1188,1191,1192,1194,1234,1235,1270,1274,3474,3475` sobre
cabeza + pómulo (sin recorte automático). Solo queda abierto el ojo marcado; el otro conserva su
párpado y su hueco original. `1856 v / 3588 tri` sin pómulo, `1901 / 3646` con él (el que va al
teléfono).

**Deformar la cara rígida de PSP sobre la 2021 (idea, 13/12/2026).** La cara de PSP (entrada 2024)
ya está extraída con `tools/ps2/pes6_models.py`: **368 v / 344 tri**, posiciones en int16
(y −1310..327), UV 0..1,12 y su textura de **32×64**. Pasos para usarla como base y que se parezca
a Valderrama **sin mover los ojos**:

1. Alinear las dos cabezas (ya están casi en el mismo espacio: mentón/coronilla).
2. **Shrink-wrap con suavizado**: para cada vértice del PSP, punto más cercano en la cabeza 2021 y
   media con sus vecinos (varias pasadas) → la topología y los **huecos de los ojos se conservan**;
   solo se mueve la piel de alrededor.
3. **Transferir UV**: cada vértice del PSP toma la UV del vértice 2021 más cercano → la malla pasa a
   muestrear el atlas de Valderrama (piel, bigote, etc.).
4. Los ojos se quedan donde están los huecos del PSP (que ya son dos), y detrás se pone el globo.

Ventaja: topología de PSP (2 huecos, ~350 tri) con la forma y la textura de 2021.

**Primera prueba del warp PSP→2021 (13/12/2026).** `tools/cara/psp_a_2021.py PSP.mesh CABEZA.mesh
SALIDA.mesh [--rigido] [--iter N] [--mezcla F]`: escala por cajas (x1.09, y1.02, z1.06) y
shrink-wrap al vértice 2021 más cercano, suavizando con los vecinos (6 pasadas, error 70 unidades),
con transferencia de UV del vértice más cercano. Los **huecos de los ojos se conservan** (no se toca
la topología). Resultado: la forma sale, pero la UV transferida por vecino más cercano **mezcla
zonas del atlas** (parches) y el shrink-wrap ingenuo pliega la malla; hace falta correspondencia
por **puntos de referencia** (comisuras de ojos/boca, nariz, mentón) y RBF, no vecino más cercano.

## Cara de PES 2010 PS2 (13/12/2026)

`tools/cara/ps2face_a_p6m1.py ISO_0TEXT ENTRADA SALIDA.mesh [--iso-lba 9192]` convierte una cara
(o pelo) de **PES 2010 PS2** a P6M1 + PNG para el port:

- Entrada: **u32 tamaño + 20 bytes a cero + zlib** (no el `00 06 01 00` de la PSP); dentro, bloques
  (`u32 n` + offsets). Bloque 0 = **modelo** de la cabeza (trozos VIF, LOD alto), y la imagen
  `94 72 85 29` (**PSMT8**, paleta de 256) en otro bloque.
- El modelo se lee con `tools/ps2/pes6_ps2model.py` (mismo formato que los cuerpos de PES 6 PS2) y se
  escribe P6M1; los triángulos salen de `triangle_runs` con la paridad de tira.
- **Ronaldinho**: cara = entrada **1701** (536 v / 386 tri, textura 64×128), pelo = **4593**
  (340 v / 245 tri, texturas 128×64 y 64×32). En el 0_TEXT.AFS de PES 2010 PS2 la cara empieza en la
  entrada **1526** (24 B de cabecera + zlib) y el AFS está en el **LBA 9192** del ISO.
- El PNG del pelo **sale mal** (blanco con una cruz): su paleta trae el alfa a cero en el orden que
  usa `image_rgba`; queda por probar el orden ABGR y el CSM1 de 16 bits.

### Numeración de caras/pelos en PES 2010 PS2 (13/12/2026)

En el `0_TEXT.AFS` de PES 2010 PS2 las caras empiezan en la entrada **1526** y los pelos en la **4467**
(comprobado: 333 pelos seguidos desde 4467). El número de cara que se usa en los facepacks no es la
entrada del AFS: **slot = entrada_pelo − 4467 + 1** y la **cara = 1526 + slot − 1**. Para el pelo 4593
sale slot 127 → **cara 1652** (Ronaldinho, comprobado contra la textura).

**Cara 1700 y pelo 4641 (13/12/2026).** Con la numeración del AFS (caras desde 1526, pelos desde
4467), la cara **1700** (slot 175) son **540 v / 385 tri** y su pelo **4641** (mismo slot) **464 v /
348 tri** con textura **128×64** (sale bien: pelo oscuro rizado sobre negro; el alfa marca el corte).
Copiados como `ronaldinho.mesh|.png` y `ronaldinho_pelo.mesh|.png` en `mods/faces/` (mapa a 1475).

**Correspondencia pelo = cara + 2892.** Comprobado con las parejas del usuario: cara 1701 → pelo 4593,
cara 1700 → pelo 4592. El pelo 4592 son **468 v / 337 tri** y su textura 128×64 sale oscura (pelo
negro rizado; el alfa del fondo va a 0). Copiados como `ronaldinho.mesh|.png` y
`ronaldinho_pelo.mesh|.png` (mapa a 1475).

**Alfa de las texturas de PES 2010 PS2 (13/12/2026).** La paleta guarda el alfa a **0x80** (o 0 en el
fondo), así que el motor dibujaba la cara **translúcida**. `ps2face_a_p6m1.py` lo deja **binario**:
alfa > 0 → 255, fondo → 0. Con eso la cara sale opaca y el pelo recortado por su alfa.

**El .bin del repo es la misma cara 1700 (13/12/2026).** `Ronaldinho FACE PES 2010 PS2.bin` del repo
`Yotakon/PES-XBOX-face-converter` viene en contenedor **PSP** (`00 06 01 00` + zlib en 0x20) pero el
modelo dentro es **PS2 VIF**: se convierte igual (**540 v / 385 tri**), idéntico a la entrada 1700.
Los ojos y la boca son dos trozos de **20 vértices** dentro del bloque 0 (0x2e60 y 0x30c0) y van
incluidos en la malla; si en el juego no se ven, el siguiente paso es mirar el filtrado por hueso de
`Converter.kt` (`xbone`/`chunks.filter`) y la plantilla de UV de ojo que usa para Xbox.

**LOD y piezas ocultas de la cara 1700 (13/12/2026).** Bloque 0 (el que usa el conversor) = **540 v /
385 tri**; bloque 1 = 356 v / 273 tri → el 0 es el **mayor detalle**. El bloque 0 tiene **una sola
matriz** (identidad): la cara es rígida, y los trozos de **ojos (0x2e60) y boca (0x30c0), 20 vértices
cada uno**, son **piezas de morph** (el conversor de Xbox las separa por rangos de morph en
`Converter.kt`); en reposo quedan dentro de la cabeza y no se ven. La piel que se ve es el trozo de
la cabeza, con los ojos pintados cerrados, igual que en las caras de PES 6 PSP.

**Morphs de la cara 1700 (13/12/2026).** El modelo trae **15 morphs** (`+0x4C`), con
`morphBaseCount = 225` (`+0x44`) y la tabla de pares (cuenta, offset) en `+0x50`; cada entrada es
`(dx,dy,dz,base)` en s16 y el `morphRange` de cada trozo (`+0x90..+0x94`: base, dirección, cuenta)
dice qué vértice local corresponde a cada índice base. Aplicándolos se mueven mandíbula, boca y
párpados (probado: 15 morphs, 50–136 entradas). **Los ojos siguen cerrados** porque la textura los
pinta cerrados; para abrirlos habría que pintarlos (o usar una textura con los ojos abiertos).
El conversor de Xbox los conserva tal cual (`XboxModel.Morph`), por eso allí animan.

**"Cuadrada" (13/12/2026).** La malla de la cara 1700 es la de mayor detalle del fichero (540 v / 385
tri) y es la misma que dibuja la PS2; el aspecto anguloso es del propio modelo (borde de pocos
vértices). El conversor de Xbox lo disimula **encajando el borde** en la plantilla `FACE_RIM` de
PES 5 (`snapRim`, tolerancia 1.0) y con el sombreado de PES 5. Suavizar con Laplaciano (probado 2 y
4 pasadas) **hunde la cara**, así que no vale: el camino es el `snapRim` o dejarla tal cual.

**`--rim` implementado, pero la plantilla no encaja todavía (13/12/2026).** Se porta `snapRim` con los
20 puntos de `FACE_RIM` (10 espejados en z) y tolerancia 1.0·16. En la cara 1700 **no encaja ningún
vértice** (0 de 540): la plantilla va en **unidades y ejes de PES 5** (x pequeña, 4..26) y esta cara
usa x hasta 882 en el mismo espacio int16, así que hay que **alinear la plantilla con el borde real**
(ajuste de escala/rotación/traslación por mínimos cuadrados contra el bucle del contorno) antes de
encajar. Sin ese paso, el snap no hace nada.

**Trozos de la cara 1700 (13/12/2026).** Coloreados: `0x2e60` ojos (20 v), `0x30c0` boca (20 v),
`0x3320` **orejas** (92 v), `0x38d0` cara frontal (152 v), `0x41f0` laterales/nuca (164 v),
`0x4b10` **mandíbula/mentón (donde va la barba)** (92 v). Quitar `0x4b10` deja un **hueco** bajo la
boca, así que la barba que hay que quitar en el port no es esa malla: o es la textura (pintada) o la
pieza de pelo que se superpone. `--sin-trozo 0x4b10` queda disponible para probar.

**La barba es el trozo `0x4b10` (turquesa) — y es la mandíbula (13/12/2026).** En el bloque 0 la cara
está partida en frente (0x38d0), laterales (0x41f0) y **mandíbula+barba (0x4b10)**: quitar la barba
deja un **hueco** en el mentón porque no hay otra pieza debajo. El **bloque 1** (356 v / 273 tri) es
una cabeza **entera y sin esa capa de barba**: se ve cerrada y con los ojos/boca de la textura. Se
deja ese en el teléfono (`ronaldinho.mesh`) hasta decidir si se quiere el bloque 0 sin barba (habría
que cerrar el mentón).

**La barba está pintada en la textura (13/12/2026).** El trozo de la mandíbula (`0x4b10`) usa la
tira de UV `u 0.006..0.090, v 0.016..0.323`, que es **piel lisa** (comprobado al ampliarla): no lleva
una textura de barba aparte. La barba es la **sombra de barba pintada** alrededor de la boca/mentón
en la textura de la cara (64×128). Para quitarla hay que **repintar esa zona con piel siguiendo el
sombreado** (una máscara suave), no un rectángulo (la primera prueba quedó un parche).

**Quitado el trozo de la barba a petición (13/12/2026).** `--sin-trozo 0x4b10` deja **448 v / 320 tri**
(el trozo turquesa es una concha del mentón con su franja de UV propia). Está en el teléfono como
`ronaldinho.mesh`; si en el juego se ve el hueco del mentón, habrá que cerrarlo cosiendo el borde.

## Cara de PES 2011 PSP (13/12/2026)

La base de datos del juego (`tools/caras/base_jugadores.py`) da, por jugador, **tipo de cara, id_cara,
id_pelo y los archivos**: cara `E` → **1533 + id_cara**, pelo → **3600 + id_pelo** (o 5202).

- **Ronaldinho** (jugador 2780): cara `E`, **id_cara 64 → entrada 1597**; **id_pelo 64 → 3664**.
- La entrada 1597 descomprime a 23 584 B (**2 bloques**) con la textura en 15328: **128×128, fmt 8 (T4)**
  y **sin paleta utilizable** dentro (los 64 B tras la cabecera no son RGBA) → falta la paleta
  compartida para decodificarla.
- La **3664** (pelo) descomprime a 30 336 B y su textura es **T8 con paleta propia** (128×128): se
  decodifica bien con `pes6_kbin` y es el pelo rizado oscuro de Ronaldinho.

## Texturas T4 de las caras de PES 2011–2014 PSP: paleta y `bufw` (13/12/2026)

La entrada de la cara (p. ej. 1597 de PES 2011 PSP: 23 584 B en 2 bloques, textura en 15328) es
**128×128 T4** y no se deja ver porque falta la paleta. Lo que hay que probar, por orden:

- **La paleta de una T4 son 16 colores, no 256.** En PSP el CLUT se sube casi siempre como
  **RGBA5551 de 16 bits** (16 × 2 = **32 bytes**), y eso explica que «los 64 B tras la cabecera no
  sean RGBA»: leídos como 4 B por color salen colores basura. Leerlos como 16 entradas `u16`
  (`0x8000 | B<<10 | G<<5 | R`, alfa 1 bit) y expandir a RGBA. Si aun así sale mal, probar 32
  entradas de 16 bits (64 B) y 16 de 32 bits.
- **`bufw` es el ancho de fila en unidades de 16 bytes, no el ancho en texels.** Para una T4 de
  128 de ancho: 128/2 = 64 B por fila → `bufw = 4`. Si el juego guarda la textura con la fila
  rellenada a 128 B (por ejemplo por alineación a 256 de ancho), el `bufw` real es **8** y con 4 la
  imagen sale cortada en diagonal. Hay que dejar el parámetro y probar 4 y 8.
- **Swizzle.** El TEX0 del GE puede venir con el bit de swizzle (bloques 16×8); si la imagen sale
  «a cuadros», deshacerlo con ese patrón antes que nada.

Dónde está el valor de verdad: el **TEX0 que escribe el juego** al subir la cara (en el EBOOT o en
el overlay de edición). En el port se ve en el estado del GE (`st->bufw`, `fmt`, `swizzled` de
`runtime/common/ge.c`) —una línea de log por textura de cara lo da sin adivinar—; en PPSSPP, el
visor de texturas del depurador. Las herramientas de la comunidad que ya las abren son el «Face
viewer tool» de canapozzo88 (exporta DDS/PNG) y **`moth1995/PES_WE_11_14_OF_Editor`** (importa y
exporta caras/pelos .bin/.str de PS2 y PSP), y confirman que el contenedor de 2011–2014 lleva
**modelo + animación + textura**; en algunas versiones la textura va como **PNG** dentro del
contenedor, no como T4 cruda, así que conviene mirar la firma (`89 50 4E 47`) antes de pelearse con
el `bufw`.

Referencia de tamaños de la saga en PSP: WE 2008 PSP usa caras **32×64 T8** y **16×32 T8**; PES 2011
PSP ya **128×128 T4**; el pelo de 2011 va aparte y es **T8 con paleta propia** (128×128).

**`PES6_TEX_DUMP` también saca PNG (13/12/2026).** Cada textura nueva que ve el GE se vuelca como
`<16 hex>.pam` **y** `<16 hex>.png` (`pes6_png_save` en `png.c`: RGBA 8 bits, sin entrelazar, zlib).
Ventaja: el PNG sale **ya decodificado con el T4/T8, bufw, swizzle y CLUT del propio GE**, así que
sirve para ver el CLUT/bufw reales de una textura T4 (doc `kitserver11/docs/caras_2011_textura.md`).

## Gestos de la cara importada (13/12/2026)

Las caras de PSP, PS2 y PC traen los **mismos 15 morphs** (misma numeración y mismas unidades; en PC
×16). En PSP los aplica `0x088151A8` (modelo, instancia): pesos `float` en `*(instancia+0x18)`,
`+0x4C` del modelo dice cuántos. `docs/30` (skinning) se equivoca: el `vtype 0x1122` son índices de
16 bits, no pesos.

- `pc_face.py` escribe `<nombre>.morf` con los desplazamientos de la cara de PC (van detrás de los
  vértices: `u32 15` y por gesto `u16 id, u16 n, u32 índices, u32 deltas`).
- El port engancha `model_morph`, pasa los pesos al GE y suma `peso × delta` a la malla del mod.
  `PES6_MORPH=0` lo apaga. Sin `.morf` la cara queda rígida.

Comprobado con dos caras de PC: gestos leídos y lectura del `.morf`. **Falta verlo en el juego.**

**Ojos y boca.** PC y PSP reparten igual la zona de ojos y boca de la textura (u ≥ 0,62, v ≥ 0,64).
El `.bin` de PC solo trae piel ahí; el juego arma la suya con iris y dientes. `pc_face.py` marca esos
triángulos al final del `.morf` y el port los pinta con la textura del juego. Sin verificar en el
juego, ni si la mirada se mueve.

## Proceso: cara de PES 6 PC en el port (13/12/2026)

1. **Convertir** (necesita numpy y Pillow):
   `python3 tools/cara/pc_face.py CARA.bin ID.mesh --atlas ID.png` → `ID.mesh`, `ID.png`, `ID.morf`.
2. **Instalar:** los tres en `mods/faces/` (o nombre libre + línea `ID,"nombre.mesh"` en `map.txt`).
   El pelo va en `mods/hair/`: `ID.mesh` y `ID.png`, o línea `ID,"nombre.mesh"` en
   `hair/map.txt`. Solo se dibuja si el jugador tiene cara P6M1 en `faces/` de la misma versión.
   Sigue valiendo `ID_pelo.mesh` junto a la cara; si hay los dos, manda `hair/`.
3. **Probar** en un partido con una APK que incluya el cambio. `PES6_MESH_LOG=1` registra el dibujo.

**El `.bin` de PC** (tras 32 B, zlib; 3 partes): 0 = cabeza `0x20040520` (514 vértices de 32 B:
posición, normal, UV; índices en tira) con los 15 gestos detrás de los vértices; 1 = la misma cabeza
con 114 vértices (poco detalle, no se usa); 2 = imagen 64×128 con paleta y su mipmap. La imagen se
busca por su firma `94 72 85 29`: leer la parte 1 como textura daba basura.

**La cabeza son 4 tiras** (ojos, boca, párpados y orejas, resto): su número de índices está en la tabla
de la cabecera (palabra `0x0507` + cuenta). Leídas como una sola salían triángulos del ojo a la boca.

Geometría y gestos son los de PC. En ojos, cuencas y boca el `.bin` solo trae piel: el juego pinta
cada pieza de su cabeza con su propia textura y desplazamiento de UV (la mirada).

**La cabeza deformable de PSP** (bloque 0; la dibuja `0x08816CB8`/`0x08817034`) tiene 4 trozos, y el
`+0x34` de cada uno es su ranura: 0 cabeza, 1 ojos, 2 cuencas y orejas, 3 boca (ids 100, 102, 115,
118). La ranura elige textura (`0x088178F8`) y matriz de UV. Las UV coinciden con las de PC.

**En el port:** el gancho de los gestos anota el rango de cada trozo; al dibujar el GE uno de ellos,
pone en su lugar la pieza equivalente de la malla (`.morf`, bloque `PART`) con la textura y la
escala de UV vigentes. Las orejas van con la cabeza y el atlas de PC. Sin probar en partido.

**Por defecto** se escribe el bloque `PART` (la lógica de `Converter.kt`, rama `app-android` de
`PES-XBOX-face-converter`: piezas 102/115/118 con sus UV de plantilla y texturas del juego). El pelo
(`hair/`) se mezcla por alfa. `--ojos-propios` dibuja la malla entera con su atlas. Sin probar en partido.

La cabeza de PSP tiene 4 o 5 trozos (651 de las 1047 caras tienen 5): la pieza se reconoce por su id
(17 ojos, 81 cuencas, 16 boca, 83 segundo trozo de cara, el resto cabeza), no por su posicion.

Textura HD sobre la cara del juego: `faces/map.txt` con `ID,"nombre.bin"` y `faces/nombre.png`
(mas grande que 32x64). Con `ID,"nombre.mesh"` el PNG es el atlas de la malla.

**Conversión 1:1 (14/12/2026).** `pc_face.py` ya no ajusta las UV de los ojos: vértices, UV, triángulos y
gestos salen como en el `.bin`. El port aplica los pesos de los gestos sin recortarlos (antes 0..2).
Con `1 + uv/8` las UV del ojo de PC coinciden con las de PSP (caras 2024, 2100 y 2500); las de la boca
solo en parte. La causa de los ojos transparentes en partido sigue sin determinar.

**Dientes.** De las UV de la boca, cuatro (las de los dientes) están en otro sitio de la textura del
juego que en la de PC; `pc_face.py` las pasa a las de PSP. Geometría y gestos no cambian.

**Pelo con mezcla (14/12/2026).** El pelo P6M1 se dibuja en dos pasadas: alfa >= 0xE0 opaco con
profundidad, y el resto mezclado sin escribirla. Sin probar en partido.

**Forma original (14/12/2026).** Las mallas P6M1 igualan la escala de los tres ejes de la matriz del
mundo, para que el ancho y alto de cabeza de Editar no las deforme; si había estirón, el registro
dice `[mesh] el juego estira la cabeza`. Sin probar en partido.

**Pelo del juego (14/12/2026).** Con pelo P6M1 el pelo del juego no se dibuja: `faces.c` reconoce su
modelo comparándolo con la entrada `3537 + id` del disco y `ge.c` salta lo que salga de él. El registro
dice `[faces] pelo del juego oculto`. Sin probar en partido.

**Boca en reposo (14/12/2026).** Los gestos de PC miden lo mismo que los de PSP, pero PC trae los labios
separados (19 unidades) y PSP cerrados. `pc_face.py` cierra la pose con el gesto 1 de la propia cara
(`--boca-pc` la deja como el `.bin`). El registro apunta los pesos del juego: `[faces] gestos`.

**Pelo del juego, donde se dibuja (14/12/2026).** El pelo no pasa por `model_render`: cuelga del nodo del
jugador y lo dibuja `0x08816384` (bucle `0x08827124`, justo despues del cuerpo). Por eso la ocultacion no
actuaba. Enganchado como `model_render_attached`: se oculta alli, con el dueño ya conocido. El intento de
poner el peinado calvo se retiro (dejaba calvo al jugador en menus). Sin probar en partido.

**Orejas (14/12/2026).** Las UV de las orejas de PC (u 0,914–0,996, v 0,758–0,992) son las del trozo 81 de
la PSP: se pintan con la textura del juego, no con el atlas de la foto. `pc_face.py` las deja en la pieza
de cuencas. La amplitud de los gestos de boca de Falcao esta dentro de lo normal entre las 1048 caras de
PSP (gesto 0: 146 frente a una mediana de 156).

**Conversor en la app (14/12/2026).** Datos → Caras de PC convierte los `.bin` de PES 6 PC de `mods/faces`
y `mods/hair` (y de `mods/<version>/...`) en `.mesh`, `.morf` y `.png`, y cambia `.bin` por `.mesh` en
`map.txt` (`runtime/common/pcface.c`, la misma logica que `tools/cara/pc_face.py`). Probado en PC con la
cara y el pelo de Falcao; sin probar en el telefono.

**Apertura de la boca.** El conversor deja los gestos de boca (0-6 y 14) al 50 % de los de PC (Falcao abre
45 unidades en lo mas abierto; una cara PSP tipica, 74). Es la apertura que eligio el usuario.

**Orejas.** La pieza de cuencas lleva tambien las orejas. No se veian porque la cara del jugador de prueba
(Adebayor) usa para esa pieza el id 75 y no el 81 (solo la cara 3072 de 1048): se tomaba por la cabeza y se
ocultaba. El registro de partido confirmo que la pieza 2 no se dibujaba. Arreglado; sin probar en partido.

**Tirones con caras/pelo propios (14/12/2026).** Con Falcao instalado en `mods/faces` y `mods/hair`, el
juego daba tirones periodicos (~1,4 s) en partido aunque los fps seguian a 60: `faces_model_morph()`
escribia `[faces] gestos` en `pes6.log` (en `/sdcard`, con `_IOLBF`) cada 64 llamadas y hasta 80 lineas,
en el hilo del juego. Cada `write` a almacenamiento compartido bloquea el cuadro; se vio en el log de
las 15:10 (`worst` de 31-34 ms). Ahora ese registro y los de `modelo colgado` / `pelo del juego` solo
salen con `PES6_FACE_LOG`; `PES6_MESH_LOG` controla `el juego estira la cabeza`.

Ademas, al revisar el sistema de mods se corrigieron tres fallos de fondo:
- `mesh.c` tenia una cache fija de 32 texturas: con mas de 16 jugadores con cara+pelo (o varios
  partidos con caras distintas) las que no cabian se volvian a leer del PNG en cada dibujo (y se
  perdia la memoria). Ahora la lista crece y guarda tambien los fallos.
- `hide_game_hair()` recorria todas las mallas en cada `model_render` con `current < 0` y usaba solo
  8 firmas de pelo: con varios peinados distintos volvia a leer y descomprimir la entrada del ISO en
  pleno partido. Ahora solo mira al jugador actual, busca su malla directamente y la cache de firmas
  no tiene tope.
- Al entrar al partido, `preload_match()` (en el hilo del GE, via `pes6_ge_call`) carga las texturas
  PNG de caras/pelos/botines y las firmas de pelo de los 23 personajes: asi el primer plano de un
  jugador al girar la camara no lee del almacenamiento durante el juego.

Sin probar en el telefono todavia.

**Cara HD en la caché del GE (15/12/2026).** `faces_swap` devolvía para todas las caras HD el
mismo buffer `small[64*128]`; la caché de texturas de `ge_vk.c`/`ge_gl.c` lo identifica por el
puntero `repl` y el hash de la textura base, así que dos caras HD podían compartir entrada y
enseñar la cara de otro jugador según el orden de dibujado (al girar la cámara en repetición).
Ahora cada `face_tex` tiene su buffer pequeño y la caché incluye también el puntero `hd`; las
mallas P6M1 reinician `hashed/sample/clut_hash` al construir su textura sintética para que su
identidad sea la del atlas del mod.

**Conversor de caras PC: strips robustos y caras de 511 vértices (15/12/2026).** El log del
Retroid mostró que `Adebayor.bin` (511 v / 337 tri) se convertía sin las piezas: ojos, boca
(interior) y orejas salían con el atlas y la zona de barba opaca. `pcface.c`/`pc_face.py` buscaban
solo marcadores `07 05` en todo el bloque y no validaban el grupo: un falso `07 05` o un marcador
con otra segunda byte hacía `nl != 4` y caía a una sola tira. Ahora buscan `07 <m>` (cualquier
`m`) en el encabezado real (`end_of_header`) exigiendo `sum(total_tlist) == k` y
`sum(total_verts) == nv`, como el lector de wepes3d. Además los ajustes de boca ya no exigen
`nv == 514`: el cierre en reposo usa los mismos vértices de labios cuando existen (`nv > 441`) y
los gestos de boca (0–6 y 14) van siempre al 50 % (apertura 45 elegida para Falcao).

**Arreglo de pelo propio perdido en `main` (16/12/2026).** La beta con el arreglo
(`caras-ruta-unica`, run 49462310869) traía `5bc2e58`: con pelo P6M1, tras sustituir las cuatro
piezas de la cabeza, `g_mesh_skip = 1` ocultaba **todo** el resto del cuadro hasta el siguiente
`model_render` (césped, marcador…); si Falcao era el último jugador dibujado, la pantalla quedaba
congelada con el cuadro viejo. El arreglo quitaba ese activado en la ruta por piezas y hacía que
la ruta de malla entera solo ocultara las primitivas con la misma textura de cara (`g_mesh_tex`).
También se anuncian las piezas en `model_render_attached` (`face_parts`, como en `0c6dce3`) en
lugar de `model_morph`, que no siempre se llama. `main` nunca recibió esos commits de la rama;
repuestos ahora en `runtime/common/ge.c` y `runtime/common/faces.c`.

**Mixto cara propia + pelo normal del juego (16/12/2026).** Si un jugador tiene cara `.mesh` pero no
tiene pelo propio (ni `hair/<id>.mesh` ni `<nombre>_pelo.mesh`), la cara se dibuja con su malla y el
pelo del juego sigue saliendo: `hide_game_hair` solo oculta el pelo del juego cuando el jugador tiene
pelo propio *y* su textura existe (`mesh_hair_ready`). Un pelo del mapa sin PNG/PAM ya no deja calvo
al jugador; se queda el pelo normal.

## Cara 2021 completa (cara + cuello + pelo) y union al cuello del cuerpo PS2 (18/12/2026)

Se usan los datos de PES 2021 tal cual (sin ojos sinteticos ni deformar la cara). Herramientas
nuevas en `tools/cara/` (cabecera y `--help`, probadas con el mod de Valderrama):

- **`ftex_png.py F.ftex S.png [--mip N]`** — FTEX -> PNG. En la cabecera, `u32[0x08] =
  (ancho<<16)|formato` y `u32[0x0C]&0xFFFF = alto`. Formato **4 = DXT5/BC3** (bloques zlib de
  16 384 B, tile 128x128, mip base al final) y formato **11 = BC7U** (un flujo zlib por mip,
  crudo; se envuelve en DDS DX10 con `DXGI_FORMAT_BC7_UNORM=98` y lo lee Pillow >= 11).
  `eye_sclera_bsm.ftex` es BC7 256x256 (y `eye_occlusion` BC7 128x64): decodificarla como DXT5
  daba el mosaico de colores («textura mal implementada»); con BC7 coincide píxel a píxel con
  `eyes_raw.png`. Piel y pelo son DXT5 1024x1024.
- **`fmdl_cabeza.py FACE_HIGH.fmdl HAIR_HIGH.fmdl SALIDA.p6m --piel P --pelo-png H
  [--cuerpo CUERPO.p6m] [--corte-y Y | --sin-corte] [--corte-pelo] [--offset x,y,z]`**:
  - **Geometria PES 2021 completa y sin retoques**: pieza **2** (cara) + pieza **0 completa**
    (cuello/pecho de 179 v/278 tri **+ ovalo de la cuenca de 58 v/92 tri**) + las **4 mallas**
    del pelo. El ovalo de la pieza 0 es el parche PES 2021 de la cuenca del ojo (+188): al
    incluirlo se tapa el hueco de la pieza 2 con la propia textura de piel y los ojos quedan
    como en el modelo original (sin discos ni esferas sinteticas ni recortar parpados). Las
    piezas auxiliares 1/3/5/6 (eyeline_SG, pestañas, oclusion) no se añaden: sus texturas no
    vienen en el mod (cubemap/tga de la base) y con el ovalo la cuenca ya queda cerrada.
  - **Texturas tal cual**: piel = `face_bsm_alp` a 512 con las UVs originales sin escalar (ya no
    hay esquina de ojos ni factor 0.75); pelo = `hair_parts_bsm_alp` a 512 con alfa.
  - **Espacio del cuerpo PS2**: el cuerpo mira hacia **-Z** (punteras de las botas a -z; el
    `--view front`/yaw 0 del visor mira desde -Z) y su +X es la izquierda del jugador. La cara
    transformada de FMDL (+x delante, +y arriba, +z lateral) se pasa al espacio de la cara
    PSP/PES 6 (y hacia abajo: menton +222/coronilla -1320 -> `s = 1542/(coronilla-menton)`,
    `sy = s/16`) y de ahi al cuerpo con la **correspondencia canonica** verificada con Nico Paz
    PC sobre el hueso `t1_16`:
    `x_b = (z/16)*sxz + ox`, `y_b = (y - menton)*sy + (bind_y(t1_16) - 222/16) - down`,
    `z_b = -(x/16)*sxz + oz`, con `sxz = 0.94` (`--escala-xz`) para que el grosor del cuello
    coincida con el aro del corte de Nico Paz (x ±25,76).
    Con `--cuerpo` el origen del hueso (`bind[3]` de `t1_16`, p.ej. 670,576) se lee de su SKEL;
    sin el se usan los del cuerpo 0996. Para Valderrama: `ox = 1.0`, `oz = 5.0` (centran el
    cuello y llevan el borde delantero del corte a los puntos del aro del cuello bajo la
    barbilla, z=-25,716 / y=656,913). La bajada menton-cuello se elige con `--down N`
    (por defecto **8**; el usuario puede escoger **8 o 12**): `oy = -menton*sy + bind_y -
    222/16 - down`, con 8 -> `oy=731,259` (menton-cuello como una linea delgada) y 12 ->
    `oy=727,259`. `--offset x,y,z` sigue permitiendo fijar todo a mano.
  - **Corte al cuello con la curva de Nico Paz**: el bucle inferior de la cara de Nico Paz PC
    en el espacio canonico coincide **vertice a vertice** con el aro superior del cuello del
    cuerpo (`x ±25,75; y 673,76 en z 20,72..29,47; y 671,83 en z 4,22; y 665 en z -9,65`)
    mas dos puntos delante bajo la barbilla (`±7,2, 657, -25,8`). El corte por defecto usa esa
    misma curva `y_corte(z)` (puntos exactos: z -9,679 -> y 664,976; 4,240 -> 671,857;
    20,721 -> 673,776; 29,521 -> 673,776; delante prolonga la pendiente hasta la barbilla
    -25,716 -> 656,913 y mas alla) y conserva `y >= y_corte(z)` con interpolacion de posicion
    y UV: solo cae el cuello/busto, la cara queda intacta y el pelo no se recorta salvo
    `--corte-pelo`. No hay tapa ni se estira nada: el corte replica el borde de Nico Paz y
    con `ox=1.0, oz=5.0, sxz=0.94` el borde delantero del cuello de la cara coincide con el
    aro del cuello del cuerpo sin hueco. `--corte-y` hace un corte horizontal y
    `--sin-corte` deja la cabeza con busto.
  - **Mallas de `hair_high.fmdl` clasificadas por su material de instancia**
    (`fmdl_face.materiales`): malla 0 `fox_skin_mat` = cuero cabelludo, usa la textura de
    la cara (material de piel); malla 1 `fox_hair_mat` = pelo rizado con el atlas del pelo
    y alpha-test GEQUAL 64; mallas 2/3 `fox_goggle_frame_mat` = anillo/choker amarillo-rosa
    del cuello (plantilla de gafas reutilizada), que **se eliminan y no se importan**. Se
    descartan tambien los triangulos de area nula de la plantilla (tarjetas/mechones muertos
    del FMDL: ~2 087 tri del pelo y los restos colapsados de las gafas).
  - **`--cuerpo`**: fusiona con un P6M FULL (`tmp/shirt_tucked.p6m`, `tmp/lod0_both.p6m`...)
    conservando SKEL/ANIM; cabeza y pelo se ponderan 128 al hueso `t1_16`, se añaden
    materiales (cara, pelo, pestañas, eyeline, oclusion) y texturas embebidas y secciones
    con nodos sinteticos `0x9001` piel, `0x9002` pelo, `0x9003` pestañas, `0x9004` eyeline,
    `0x9005` oclusion (pendiente llevar las texturas P6M al `pes6_ge_mesh` de runtime para
    que el cuerpo+cabeza se dibuje junto en `p6mbody`).

**Medidas y validacion (mod de Valderrama, cuerpo 0996):**

- Default actual `--down 8`, con detalles del ojo y sin la cadena amarilla/rosa: cabeza
  sola `tmp/val_cabeza.p6m` **6 235 v / 8 616 tri**, 5 secciones, 5 materiales, 4 texturas,
  `p6m validate --profile full` **PASS** (0 fallos, 0 avisos). Fusionada con
  `tmp/shirt_tucked.p6m` -> `tmp/val_cuerpo.p6m`: **7 820 v / 10 305 tri**, 27 secciones,
  6 materiales, 4 texturas, FULL **PASS** (0 fallos, 0 avisos), bbox x ±379,2, y -16,7..785,0,
  z -82,3..74,5. Vistas frente, 3/4, lateral y espalda revisadas: el cuello de la cara cae
  sobre el aro del cuello del cuerpo sin hueco.
- La **cadena amarilla/rosa** del cuello ya no aparece: es la plantilla `fox_goggle_frame_mat`
  de las mallas 2/3 de `hair_high.fmdl`, eliminada de la importacion a peticion del usuario
  (18/12/2026). En la captura del autor `2022-05-29_19-15-066.png` se ve ese accesorio.
- La cabeza gris de Nico Paz boca abajo en el visor era porque las caras PC (`.bin`) tienen Y
  hacia abajo; el ajuste canonico de arriba pasa a Y arriba y frente hacia -Z.

Comandos de referencia (texturas y salidas en `build/`/`tmp/`, no versionadas):

```bash
D="build/valderrama2021/valderema by ALIREZA/2021/valderemabyALIREZA/sourceimages/#windx11"
F="build/valderrama2021/valderema by ALIREZA/2021/126299/#Win/face_fpk"
python3 tools/cara/ftex_png.py "$D/face_bsm_alp.ftex"        build/cara2021/tex_piel.png
python3 tools/cara/ftex_png.py "$D/hair_parts_bsm_alp.ftex"  build/cara2021/tex_pelo.png
python3 tools/cara/fmdl_cabeza.py "$F/face_high.fmdl" "$F/hair_high.fmdl" \
    tmp/val_cabeza_completa.p6m --piel build/cara2021/tex_piel.png \
    --pelo-png build/cara2021/tex_pelo.png --sin-corte
python3 tools/cara/fmdl_cabeza.py "$F/face_high.fmdl" "$F/hair_high.fmdl" \
    tmp/val_cuerpo.p6m --piel build/cara2021/tex_piel.png \
    --pelo-png build/cara2021/tex_pelo.png --cuerpo tmp/shirt_tucked.p6m
```

Previas en `/storage/emulated/0/Download/`: `valderrama_union_cuello.png` (union final
por defecto `--down 8`, sin cadena: frente, 3/4, lateral y espalda), `valderrama_pelo_preciso.png`
(cabeza sola), `valderrama_cuello_sin_cadena.png` (primer plano del cuello),
`valderrama_cabeza_completa.png`, `valderrama_guia_recorte.png` y
`valderrama_down8_vs_down12.png`.

## Pelo preciso: atlas 1024, alpha-test del material y visor (18/12/2026)

Dos causas del pelo pobre/apagado en las previas (aspecto de mechones sueltos y huecos):

- **Visor (`runtime/common/p6m_view.c`)**: el rasterizador escribia `zb[o] = d` **antes** de
  muestrear la textura; al descartar un texel transparente (`ta <= 8`) con `continue` ya habia
  tapado la profundidad, asi que las tarjetas transparentes de delante ocultaban todo el pelo de
  detras. Ademas ignoraba el `atest` del material (cortaba con umbral 8 y mezclaba siempre el
  alfa). Ahora:
  - antes de tocar el z-buffer se evalua el `alpha test` del material (`atest`, `atest_func`
    GE: 0 nunca, 1 siempre, 2 ==, 3 !=, 4 <, 5 <=, 6 >, 7 >=; `atest_ref`/`atest_mask`); un
    texel descartado **no** escribe zb;
  - material opaco con alpha-test (recorte de mechones): escribe zb y color opaco;
  - material con `blend`: mezcla alfa sobre el fondo sin escribir zb (como el GE en mallas
    extranjeras); material sin textura: color `base_color`.
  Compilado `tmp/p6m` y probado con `ron.p6m`, `stad.p6m`, `val_cabeza.p6m`; el pelo pasa de
  mechones dispersos a volumen rizado compacto como en la captura del mod.
- **Atlas del pelo y material (`tools/cara/fmdl_cabeza.py`)**:
  - el atlas `hair_parts_bsm_alp` se incrusta hasta **1024** (antes se reducia a 512 y los bordes
    alfa se emborronaban, dejando pelos finos semitransparentes); la piel tambien a 1024
    (`face_bsm_alp`, para el detalle fino del ojo pintado). El P6M con detalles ronda 10 MB.
  - `--pelo-atest N` (por defecto **64**, GEQUAL): probabilidades probadas 32/64/128 con atlas
    1024; 32 deja mas pelusa, 64 da rizos densos como la referencia, 128 algo mas recortado.
    El material `pelo` se escribe con `atest=1, atest_func=7 (GEQUAL), atest_ref=64, blend=0`.
    `mat_default` ya tenia `atest_ref=0x80` pero el visor lo ignoraba; el PDF/GE del runtime ya
    usaba el `atest` del material.
- Validacion actual (sin cadena y sin degenerados de plantilla): cabeza sola 6 235 v /
  8 616 tri y fusionada 7 820 v / 10 305 tri (`--down 8`), ambos FULL PASS (0 avisos). El
  pelo es la malla 1 completa (4 365 tri validos; los 2 087 tri de area nula del FMDL eran
  plantilla).
- Previas en `/storage/emulated/0/Download/`: `valderrama_pelo_preciso.png`,
  `valderrama_union_cuello.png` y `valderrama_cuello_sin_cadena.png` regeneradas con el pelo
  a 1024/atest 64, `--down 8` y sin la cadena amarilla/rosa.
- La cadena amarilla/rosa del cuello es el anillo/choker de las mallas 2/3 (`fox_goggle_frame_mat`),
  eliminada de la importacion (ver seccion siguiente).

## Importacion por defecto PES 2021 -> P6M (18/12/2026)

Desde ahora, la importacion por defecto (de momento) de un modelo de cara PES 2021 a P6M es
el importador completo `tools/cara/pes2021_a_p6m.py` (llama a `ftex_png.py` y
`fmdl_cabeza.py` con los valores por defecto ya fijados):

```bash
python3 tools/cara/pes2021_a_p6m.py CARPETA_DEL_MOD SALIDA.p6m
python3 tools/cara/pes2021_a_p6m.py CARPETA_DEL_MOD SALIDA.p6m --cuerpo CUERPO.p6m
# opcional: --down 12, --pelo-atest N, --sin-corte, --corte-y Y, --sin-pelo, --offset ...
```

- Busca recursivamente `face_high.fmdl`, `hair_high.fmdl`, `face_bsm_alp.ftex` y
  `hair_parts_bsm_alp.ftex` (si hay 2019 y 2021 elige `/2021/`; admite `--face`, `--hair`,
  `--piel-ftex`, `--pelo-ftex`, `--piel-png`, `--pelo-png`), decodifica los FTEX (DXT5 y BC7)
  en temporal y genera el P6M.
- **Defaults de la importacion**: todo PES 2021 tal cual (pieza 2 + pieza 0 completa, ovalo
  de la cuenca incluido; mallas del pelo clasificadas por material: cuero cabelludo con la
  piel de la cara, pelo rizado con alpha-test, y las mallas 2/3 del anillo/choker
  amarillo-rosa eliminadas; detalles del ojo eyeline 1/3, pestañas 5, oclusion 6 con
  `eye_occlusion_alp.ftex`; sin ojos sinteticos); piel a 1024 y pelo a 1024 con material
  alpha-test GEQUAL 64 (`--pelo-atest`, `blend=0`); corte al cuello replicando el borde de
  Nico Paz (curva exacta, sin tapa); ajuste canonico 1/16 + escala Y PSP sobre `t1_16` con
  `ox=1.0`, `oz=5.0`, `sxz=0.94`, `--down 8` por defecto (`--down 12` opcional); fusion
  opcional con el cuerpo (`--cuerpo`, hueso `t1_16`).
- Prueba real con el mod de Valderrama (`build/valderrama2021/valderema by ALIREZA`, elige
  2021): `tmp/val_cabeza.p6m` 6 235 v / 8 616 tri y `tmp/val_cuerpo.p6m` (con
  `tmp/shirt_tucked.p6m`) 7 820 v / 10 305 tri, ambos FULL PASS (0 avisos), identicos a la
  salida manual; P6M fusionado ~10 MB.
- `fmdl_face.py`, `fmdl_pelo.py` y `fmdl_cabeza.py` siguen disponibles para piezas sueltas
  y pruebas; sus cabeceras remiten a este importador por defecto.

## Cadena amarilla/rosa eliminada y que falta del pelo (18/12/2026)

- **Que era la cadena amarilla/rosa**: las mallas 2/3 de `hair_high.fmdl` usan el material
  `fox_goggle_frame_mat` (plantilla de gafas reutilizada por el mod) y forman el anillo/choker
  del cuello (6 tramos de 9x9 vertices mas 3 componentes colapsados). Se clasifican por el
  nombre de su material de instancia (`fmdl_face.materiales`) y **se eliminan de la
  importacion**: no se anaden al P6M, ni vertice, ni material, ni seccion.
- **Que falta del pelo**: nada de geometria valida; el FMDL solo tiene una malla de pelo real
  (malla 1 `fox_hair_mat`, 4 365 tri validos; se descartan 2 087 tri colapsados de plantilla)
  y una malla de cuero cabelludo (malla 0 `fox_skin_mat`), que ahora se pinta con la textura
  de la cara (`face_bsm_alp`) en vez del atlas del pelo. No se portan del shader de PES 2021
  la translucidez/anisotropia/cubemap del pelo ni su fisica; el alpha-test GEQUAL 64 del
  material `pelo` cubre el recorte de mechones.
- **`--down` por defecto 8**: el usuario pidio subir la cara a 8 (antes 12). Ajuste horizontal
  valido con 8: `ox=1.0, oz=5.0, sxz=0.94`. Verificado con el importador por defecto:
  `tmp/val_cabeza.p6m` 6 235 v / 8 616 tri PASS 0 avisos y `tmp/val_cuerpo.p6m` 7 820 v /
  10 305 tri PASS 0 avisos; previas regeneradas y copiadas a Download.

## Alineacion del cuello al aro del cuerpo (18/12/2026)

- **Problema**: con `--down 8` el corte de la piel de la cara cae en la curva `y_corte(z)`,
  pero esa curva no coincide con el aro real del cuello del cuerpo (bucle de 10 vertices de
  Nico Paz): el frente del cuello de PES 2021 es mas redondeado/retrasado que el aro del
  cuerpo (plano y mas ancho al frente), dejando una rendija/escalon en la union del cuello
  por toda la parte frontal (en el close-up se veia una linea azulada entre la piel y el
  cuello del cuerpo).
- **Arreglo (`alinea_cuello_al_aro` en `fmdl_cabeza.py`)**: en el corte por curva de Nico,
  se leen las aristas de contorno de la piel que caen sobre la curva de corte (cara, pieza 0
  y cuero cabelludo) y se construye una LUT circular de su radio/altura; se hace lo mismo con
  el poligono del aro del cuerpo `ARO_NICO` (los 10 vertices exactos). Cada vertice de piel
  en coordenadas cilindricas alrededor del eje del cuello se desplaza radial y verticalmente
  hacia el aro con peso 1 en el borde del corte y que se desvanece suavemente hasta 0 a
  `CUELLO_MEZCLA = 12` unidades por encima (`s = y - y_corte(z)`). El borde del corte queda
  exactamente sobre el aro en 3D en todo el frente y lados (mismo x, y, z), sin escalon ni
  hueco, y la cara no se toca. `--sin-ajuste-cuello` lo desactiva; con `--sin-corte` o
  `--corte-y` no se aplica.
- **Medido (Valderrama, `--down 8`)**: 210 vertices de piel ajustados, desplazamiento maximo
  4,59 u, 1372/1440 angulos con borde de corte (huecos solo en la trasera bajo el pelo). El
  borde de corte de la piel cae sobre `ARO_NICO` en todo el frente (`tmp/val_cabeza.p6m` y
  `tmp/val_cuerpo.p6m` siguen 6 235 v / 8 616 tri y 7 820 v / 10 305 tri, FULL PASS 0
  avisos). Previa `valderrama_cuello_alineado.png` en Download (primer plano del cuello).

## Prueba en runtime en Adebayor (`map.txt`) (18/12/2026)

- **Herramienta `tools/cara/p6m_a_runtime.py`**: pasa la cabeza P6M en espacio del cuerpo
  (`tmp/val_cabeza.p6m`) a los dos P6M de un solo material que consume el runtime:
  - `CARA.p6m`: secciones de piel (material `cara`) con la textura de piel embebida;
  - `PELO.p6m`: secciones de pelo (material `pelo`) con el atlas del pelo embebido.
  Las posiciones se convierten al espacio de la cara P6M1 del juego (x delante, y abajo,
  z lateral, unidades int16): `x = -Bz*16`, `y = (bind_y - By)*16`, `z = Bx*16`, con
  `bind_y = 670,576` (`--bind-y`); normales recalculadas en ese espacio. Omite con aviso las
  piezas auxiliares de un solo material del ojo (pestañas, eyeline, oclusion: el runtime
  dibuja una textura por malla de cara/pelo). Prueba real: cara 2 285 v / 4 160 tri /
  1024x1024, pelo 3 672 v / 4 182 tri / 1024x1024; `p6m validate --profile simple` PASS en
  ambos. Bbox en espacio de cara: cara x -813..869, y -1536..219, z -686..686 (el menton cae
  en y≈219, igual que la cara P6M1 de PC de referencia); pelo x -1192..822, y -1830..587.
- **Instalado para probar en Adebayor** en `/storage/emulated/0/PES6Recomp/mods/`:
  `faces/valderrama.p6m`, `hair/valderrama_pelo.p6m`; `faces/map.txt`:
  `1475,"valderrama.p6m"` y `hair/map.txt`: `1475,"valderrama_pelo.p6m"` (ID numerico 1475 =
  Adebayor, para no depender del nombre en el playerlist compilado de la APK).
  El runtime (APK con lector P6M) enlaza cara y pelo del mismo jugador por el mapa; el pelo
  propio oculta el pelo del juego.

- **No cargaba en la primera prueba (18/12/2026)**: el `pes6.log` solo listaba `falcao.mesh` y
  nunca abria los `.p6m`. Causa real: `runtime/common/mesh.c` comparaba sufijos con `n - 5`
  contra `".p6m"` (4 caracteres), asi que ignoraba todo `.p6m` en `scan_dir`, `map.txt`, la
  deteccion `<id>.p6m` y el enlace `_pelo.p6m`. Corregido con `ext_malla`/`termina_con` y
  verificado en host con los ficheros reales: cara 2 285 v / 4 160 tri y pelo 3 672 v /
  4 182 tri cargan con id 1475 y quedan enlazados. Los mapas usan ID numerico `1475`. Hace
  falta APK nueva con `mesh.c` corregido.

- **Carga nativa en `assets/` (18/12/2026)**: las caras/pelos ya no se cargan como mod desde
  `mods/faces/map.txt`: el runtime escanea `<raiz>/assets/faces/<id>.p6m` y
  `<raiz>/assets/hair/<id>.p6m` con `pes6_mesh_scan_native()` (patron de `assets/stadiums/`),
  enlaza el pelo por el mismo id y los carga antes que los mods heredados. Prueba de Adebayor:
  `assets/faces/1475.p6m`, `assets/hair/1475.p6m` (lineas 1475 borradas de los `map.txt` de mods).
  El balon sigue el mismo patron en `assets/balls/<nombre>.p6m` (`runtime/common/balls.c`).

## Ajuste natural cara+cuello unificados, pelo en runtime y extraccion de pieza (18/12/2026)

- **Defaults nuevos de `fmdl_cabeza.py` / `pes2021_a_p6m.py`**: `--down 16` (antes 8),
  `--escala-xz 1.10` (antes 0.94), `ox=1.0`, `oz=5.0`. **Por defecto ya no se recorta el
  cuello ni se deforma por vertices**: se usan la pieza 2 (cara) + pieza 0 completa
  (cuello/pecho, 179 v, con el pecho que queda dentro de la camiseta) + cuero cabelludo
  (malla 0 de `hair_high.fmdl`, textura de piel) + pelo con su forma original. El cuello de
  PES 2021 tapa al del cuerpo PS2 al superponerse (comprobado con la pieza de cuello/pecho
  del cuerpo en verde: con `sxz=1.10` desaparece por todo el frente; el resto queda bajo el
  pelo/camisa). `--corte-nico` y `alinea_cuello_al_aro` quedan como modo legado opcional.
- **Extraccion de la pieza analogada de nuestro cuerpo**: `tools/cara/pieza_cuerpo.py
  CUERPO.p6m SALIDA.p6m --node 0x65 --cat 0 [--textura PNG --uv-normaliza]` extrae la pieza
  de cuello/pecho del cuerpo PS2 (`tmp/shirt_tucked.p6m`: 45 v / 54 tri, bbox x ±40,4,
  y 626,4..673,8, z -25,7..35,9) a un P6M simple texturizado; prueba real PASS y previa
  `valderrama_comparativa_cuello_pecho.png` con PES 2021 (cara+cuello unidos) al lado.
- **Pelo en runtime (`mesh.h|c`, `faces.c`)**: `pes6_mesh` guarda `atest_ref` y `blend` del
  material P6M (antes se perdian y el pelo usaba 0x80=128 en vez del GEQUAL 64 de su
  material, recortando mas de la mitad de los mechones). La reduccion 1024->512 de
  `texture_cap` ahora es media de RGB ponderada por alfa + **alfa maximo** del bloque, en
  vez de muestreo *nearest* que hacia desaparecer las hebras finas; el pelo usa
  `atest_ref=64` y el cuero cabelludo sigue en la piel de la cara para tapar el cuello
  trasero. Con `--down 16` y `sxz=1.10` el cuello de PES 2021 cubre el del cuerpo y no
  quedan parches oscuros del cuello del jugador original.
- **Modelos finales**: `tmp/val_cabeza.p6m` 6 316 v / 8 876 tri PASS 0 avisos; runtime
  `assets/faces/1475.p6m` 2 366 v / 4 420 tri (piel a 1024->512 en runtime) y
  `assets/hair/1475.p6m` 3 672 v / 4 182 tri con `atest_ref=64`, enlazados por id 1475.
  Previas en Download: `valderrama_union_cuello.png` y
  `valderrama_comparativa_cuello_pecho.png`.

## Reemplazo de cuello/pecho PS2 por la pieza PES 2021 y ajuste bajo la camisa (18/12/2026)

- **Cara PES 2021 / solo PES 2021**: al fusionar con `--cuerpo`, la pieza 0 de PES 2021 (cuello +
  pecho, incluido el pecho que va debajo de la camisa) sustituye a la pieza equivalente del
  cuerpo PS2 (seccion nodo `0x65` cat `0`: cuello/pecho), porque la nuca quedaba mal cubierta
  con la pieza del cuerpo. El resto de caras (PES 6/PC) no usan este cambio.
- **Ajuste para no rozar la camisa**: `ajusta_pecho_bajo_camisa()` encoge suavemente la parte
  de la pieza 0 con y < 652 (hasta 16 % hacia el eje x=0,z=2 con rampa smoothstep de 90 u)
  mientras la zona visible del cuello/nuca queda intacta; asi el pecho de PES 2021 queda dentro
  de la camisa/cuello del cuerpo sin asomar.
- **Pruebas**: `tmp/val_cabeza.p6m` 6 316 v / 8 876 tri PASS 0 avisos; `--cuerpo
  tmp/shirt_tucked.p6m` quita la seccion 0x65 cat 0 ("cuerpo: pieza de cuello/pecho PS2 (0x65
  cat 0) sustituida por la de PES 2021") y valida PASS; runtime `assets/faces/1475.p6m`
  2 366 v / 4 420 tri actualizado y `assets/hair/1475.p6m` 3 672 v / 4 182 tri (`atest_ref=64`).
  Comparativas en Download: `valderrama_comparativa_pecho_pes6_pes2021.png` (PES 6 sin textura
  con cara+pelo PES 6 frente a PES 2021) y `valderrama_comparativa_pes6_reemplazo.png` (PES 6
  con la pieza cuello/pecho PES 2021 sustituyendo a la suya, nuca cubierta).

## Pieza de ojo propia de PES 2021: ya viene en la pieza 0, sin deformar (18/12/2026)

- **La pieza 0 de `face_high.fmdl` (malla 0, material `fox_skin_mat`) ya trae dos
  componentes**: cuello/pecho (179 v, 278 tri) y el **óvalo de ojo propio** (58 v, 92 tri,
  centrado en la cuenca derecha en `732.8, -357.4, 188.2`). El importador ya la cargaba
  entera (`pieza0`, material `piel`, UVs originales), asi que el ojo propio del modelo ya
  esta en `assets/faces/1475.p6m` con la textura de piel de PES 2021 (`face_bsm_alp`), que
  pinta el ojo en la región UV `0.553..0.662 x 0.372..0.413`.
- **`eye_sclera_bsm.ftex` no la referencia ningun material del FMDL** (solo existe como
  `sourceimages` del mod). No se remapea, no se normalizan UVs, no se espeja ni se
  empaqueta en atlas: cargar la pieza 0 tal cual es lo que hace el modelo.
- **Descartado y revertido**: separar la pieza 58 v como material `ojo`, normalizar sus
  UVs a 0..1, mapearla a `eye_sclera_bsm`, espejarla al otro ojo y empaquetar piel 768 +
  ojo 256 en un atlas 1024. Eran invenciones/heurísticas; el modelo ya trae su pieza
  colocada y mapeada. `p6m_a_runtime.py` vuelve a exportar solo los materiales `piel`/
  `cara` (que incluyen la pieza 0 completa) y `pelo` con un unico atlas 1024.

## Datos de animación en el FMDL de PES 2021 (18/12/2026)

- **FMDL (`face_high.fmdl`, `hair_high.fmdl`, `oral.fmdl`)**: no tiene morphs ni clips de
  animación (bloques 0..20, única extensión `vertex-loop-preservation`), pero **sí trae el
  rig facial con skinning**: 38 huesos en `face_high.fmdl` (`sk_chest`, `sk_neck`, `sk_head`,
  `dsk_*` y `skf_jaw`, `skf_eyelid_*`, `skf_brow_*`, `skf_nose*`, `skf_cheek*`,
  `skf_orbicularisoculi_*`, `skf_nasolabialfold_*`, `skf_lip_*`, `skf_doublechin`),
  39 en `hair_high.fmdl` (incluye `dsk_hair`) y 6 en `oral.fmdl`; **todos los vértices**
  de todas las mallas tienen pesos (`boneMapping`). El juego lee esos huesos+pesos y los
  posa en runtime.
- **Cara PES 6 PSP original**: 15 morphs (`+0x4C`, aplicados por `0x088151A8`, pesos en
  `instancia+0x18`) y piezas/ranuras (cabeza, ojos, cuencas/orejas, boca); tambien es dato
  del modelo que el juego lee. Los morphs de PS2/PC son los mismos 15.
- **Nuestro P6M de Valderrama**: `morphs: 0`, `huesos: 0`, `animaciones: 0`; el importador
  extrae solo posiciones/UV de la pose de reposo y descarta huesos, pesos y rig. No se
  inventan morphs: para que la cara se deforme habria que exportar el rig del FMDL
  (huesos+pesos) o un rig equivalente derivado de el.

## Morphs de los 15 gestos desde el rig del FMDL (18/12/2026)

- **Rig del FMDL parseado en repo:** `tools/cara/fmdl_face.py` `rig(path)` lee huesos (nombre,
  padre, pivot global del bloque 0), boneGroups (bloque 5) y los pesos de skinning
  `boneWeights`/`boneIndices` de cada malla (suman 1; comprobado identico a FmdlFile en las 7
  mallas de `face_high.fmdl`, 38 huesos). El importador ya no descarta el rig: lo usa para
  hornear los gestos.
- **`tools/cara/morph_rig.py` + `gestos_pes6.json`:** cada uno de los 15 gestos del juego
  (`gesture_0..14`) se convierte en traslaciones de los huesos de control del FMDL (boca:
  `skf_jaw`, `skf_lip_{t,b}_{l,c,r}`, `skf_lip_s_{l,r}`, `skf_lip_volume`, `skf_doublechin`,
  `skf_cheek_s_*`, `skf_nasolabialfold_t_*`; ojos/parpados: `skf_eyelid_{t,b}_{l,r}`,
  `skf_orbicularisoculi_b_*`, `skf_cheek_*`; cejas: `skf_brow_{i,o}_{l,r}`, `skf_glabella`;
  nariz: `skf_nose*`). Los deltas por vertice se obtienen por LBS con los pesos del propio
  FMDL (solo cabeza y el parche de ojo de 58 v; cuello/pecho y cuero cabelludo no se mueven).
  La direccion/amplitud de cada gesto se mide en una cara de referencia PES 6 PC (mismos 15
  indices que PSP/PS2/PC) por regiones de la cara y se normaliza por la altura; la tabla se
  regenera con `morph_rig.py tabla CARA_PC.bin SALIDA.json` y se consulta con `ver`.
- **`fmdl_cabeza.py` / `p6m_a_runtime.py`:** por defecto `fmdl_cabeza.py` hornea los 15
  canales `MORPH` (flag POS, `gesture_N`) en la seccion de piel y `p6m_a_runtime.py` los
  filtra a los vertices de la cara y convierte sus deltas al espacio de cara del juego
  (`x_rt=-Bz*16`, `y_rt=-By*16`, `z_rt=Bx*16`); el pelo sale sin morphs. `--sin-morphs` lo
  apaga. El ojo de 2021 es un parche de piel de 58 v pesado a parpados/orbicularis (no un
  globo aparte): G8 (parpadeo/mirada del original) mueve la zona de parpados con esos huesos.
- **Modelos y prueba host:** `tmp/val_cabeza.p6m` 6 316 v / 8 876 tri, 15 morphs, PASS full;
  `assets/faces/1475.p6m` 2 366 v / 4 420 tri, 15 morphs (`gesture_0` max delta 132.94 u),
  PASS simple; `assets/hair/1475.p6m` 3 672 v / 4 182 tri sin morphs. Cargador host
  (`mesh.c`, `test_mesh_morph`): cara `morph=yes`, pelo `morph=no`. El runtime ya aplicaba
  `m->morph` con los pesos de `model_morph` (la APK 1.1.44 no necesita recompilarse; basta
  el asset nuevo). Previa de los 12 estados en
  `/storage/emulated/0/Download/valderrama_gestos_pes2021.png`.

### Boca interior (oral.fmdl) del mod de Valderrama (18/12/2026)

- `face_fpk/oral.fmdl` (325 v / 530 tri, 1 malla, material `fox_oral_teeth_mat`, bbox raw
  x -0.038..0.046, y 1.626..1.672, z 0.109..0.174) son los dientes/boca interior. Rig:
  140 v a `sk_head` (dientes superiores), 185 v a `skf_jaw` (inferiores/lengua) y 5+5 a
  `skf_lip_s_l/r`; encaja con los huesos que ya mueven los gestos.
- **El mod no trae la textura `oral_bsm.tga` ni su `.ftex`** (no esta en `face.fpk` ni en
  `sourceimages` de 2021/2019). El importador actual (`fmdl_cabeza.py`) solo lee
  `face_high.fmdl` y `hair_high.fmdl`, no `oral.fmdl`; la boca abierta de las previas es
  la zona de boca/labios pintada en `face_bsm_alp` de la piel, no la malla oral real.
  Para anadir los dientes harian falta textura oral y soporte de segundo material/textura
  en el P6M de cara / runtime.

- **Otro mod PES 2021 (Maradona, `Maradona Face Pes 2021.rar`):** tampoco trae textura oral.
  `sourceimages/#windx11` solo tiene `face_bsm_alp/nrm/srm/trm`, `hair_parts_*`,
  `eye_occlusion_alp` y `arm_bsm.ftex`; su `face.fpk` solo contiene `face_diff.bin`,
  `face_high.fmdl` y `hair_high.fmdl` (ni siquiera incluye `oral.fmdl`). La textura oral
  no la distribuyen los mods de cara; debe venir de datos comunes del juego.

### Donde estan las texturas comunes de boca y ojos en PES 2021 (18/12/2026)

- **Boca/dientes (comun, no en los mods):** `Data/dt00_x64.cpk` ->
  `Asset/model/character/common/sourceimages/#windx11/oral_bsm.ftex` (y `oral_nrm.ftex`,
  `oral_srm.ftex`, `oral_trm.ftex`). Por eso los mods de cara (Valderrama, Maradona) solo
  traen `face_*`, `hair_parts_*`, `eye_*` y no `oral_bsm`.
- **Ojos movibles / boca comunes:** en el mismo `dt00_x64.cpk`,
  `Asset/model/character/#Win/common_package.fpk` contiene los modelos comunes
  `eye.fmdl`, `eye_new.fmdl`, `mouth.fmdl`, `facial.fmdl` y `face.skl`; en
  `Asset/model/character/common/sourceimages/#windx11/` estan las texturas comunes de ojo
  (`cm_eyes0_def_bsm`, `cm_eye1_lens_*`, `eye_catch_*`, `eye_color_sub_00..10_*`, etc.).
  `face_diff.bin` de cada cara guarda la posicion de `eyeL`/`mouth`.
- **Por cara:** `dt36_g4.cpk` (jugadores reales) trae en cada `sourceimages/#windx11/`
  `eye_sclera_bsm.ftex`, `eye_occlusion_alp.ftex`, `face_*` y `hair_parts_*`; `dt32_g4.cpk`
  tiene los modelos/texturas comunes de cara y pelo (incluidos peinados de Editar). Listas
  de ficheros de referencia (misma estructura 2018-2021): Rigged Wiki PES 2018/File List y
  PES2019 File List; lista de CPK de PES 2021 en pexusmods.net/cpklist; extraccion con
  CRI Packed File Maker / CpkFileBuilder y conversion FTEX<->DDS con Ftex Converter.
- **Datapacks (`download/dt80_XXXE_x64.cpk`):** no traen las texturas comunes de boca/ojos.
  Las listas de la comunidad los describen como caras y minicarass adicionales (cada cara con
  su `face.fpk` y `sourceimages`: `face_*`, `hair_parts_*`, a veces `eye_sclera_bsm.ftex` y
  `eye_occlusion_alp.ftex`) mas base de datos; `oral_bsm` y los modelos/texturas comunes de
  ojo (`common_package.fpk`, `common/sourceimages/#windx11`) siguen en `Data/dt00_x64.cpk`
  del juego base (y los genericos de cara/pelo en `Data/dt32_g4.cpk`).
- **PES 2016:** usa el formato antiguo (`.model/.xml/.mtl/.dds`, sin FMDL/FTEX). Las carpetas
  de cara de PES 2015/2016 llevan `eye.dds` (+normal/specular), `mouth.dds`
  (+normal/specular) y el modelo `oral_win32.model` para boca/dientes (herramientas de
  conversion mencionan `oral_win32.model`/`mouthHi.mtl`); no hay un `oral_bsm.ftex` comun
  como en 2018-2021. Sirven como textura DDS de boca/ojos de PES 2016, pero no son
  directamente compatibles con el FMDL/UVs de `oral.fmdl` de PES 2021.

## Dientes/boca interior (oral.fmdl) con textura de dt00 (18/12/2026)

- **dt00_x64.cpk del usuario:** nuevo `tools/pes2021_cpk.py` (cabecera/`--help`; UTF cifrada
  XOR de cpktools) lista y extrae el CPK real: 556 ficheros, `oral_bsm.ftex` en
  `off=0x1956800` (77 648 B) mas `oral_nrm/srm/trm.ftex`; probado tambien con
  `common_package.fpk` y las texturas comunes de ojo (`cm_eyes0_def_bsm`, `eye_color_sub_*`).
- **FTEX formato 2 = DXT1/BC1:** `tools/cara/ftex_png.py` ya lo decodifica (cadena de mips de
  menor a mayor; mip base = ultimos w*h/2 bytes, p. ej. `oral_bsm.ftex` 512x512 -> PNG de
  dientes/lengua correcto). Antes solo soportaba formato 4 (DXT5) y 11 (BC7).
- **Importacion:** `pes2021_a_p6m.py` busca `oral.fmdl` y `oral_bsm.ftex` (o `--oral-fmdl`,
  `--oral-ftex`, `--oral-png`, `--sin-oral`); `fmdl_cabeza.py --oral --oral-png` anade la
  malla oral (325 v / 530 tri, material `oral`, textura 512x512, nodo 0x9006) con sus pesos
  (`sk_head` dientes superiores, `skf_jaw` inferiores/lengua) y sus morphs (9 gestos con
  huesos activos, p. ej. max 74.03 u en boca). `val_cabeza.p6m`: 6 641 v / 9 406 tri /
  6 materiales / 5 texturas / 15 morphs PASS full. Previa actualizada:
  `/storage/emulated/0/Download/valderrama_gestos_pes2021.png` (G0/G1/G2/G4/G14 abren la
  boca con dientes reales, G8 cierra ojos).
- **Runtime:** `p6m_a_runtime.py --boca SALIDA` extrae los dientes a P6M simple (325 v /
  530 tri, 1 textura 512x512, 9 morphs PASS); se instala en
  `/storage/emulated/0/PES6Recomp/assets/mouth/1475.p6m`. `runtime/common/mesh.h|c` anade
  `pes6_mesh.mouth` y escanea/enlaza `assets/mouth/<id>.p6m` con la cara del mismo id;
  `faces.c` lo encadena tras pelo/cara (`gh.hair`/`g.hair`) con su textura y morphs (prueba
  host: cara `morph=yes max=132.94`, boca `morph=yes max=74.03`, enlazada). Hace falta APK
  nueva por el cambio de runtime.

### Que trae dt00 sobre el rostro: rig comun y ojos movibles, sin clips (18/12/2026)

- `common_package.fpk` (dt00) contiene: `face.skl` (49 huesos: sk_chest/neck/head,
  dsk_ear/hair/collar, skf_jaw, skf_brow_*, skf_eyelid_*, skf_eye_l/r, skf_nose*,
  skf_cheek*, skf_orbicularisoculi_*, skf_nasolabialfold_*, skf_lip_*, skf_doublechin);
  `facial.fmdl` (cara generica, 33 huesos, 4 mallas); `eye.fmdl` y `eye_new.fmdl`
  (386 v / 736 tri, 2 huesos `skf_eye_l`/`skf_eye_r`, ojos movibles comunes);
  `mouth.fmdl` (325 v / 530 tri, 6 huesos, misma malla que oral.fmdl del mod).
- No hay clips de animacion facial: ni los mods ni dt00 traen pistas de rostro; el rig
  (face.skl + huesos skf_* del FMDL con pesos) lo conduce el juego en runtime. Por eso
  nuestro P6M recibe los 15 pesos de `model_morph` para boca/parpados/cejas. Para ojos
  movibles reales habria que importar `eye_new.fmdl` con `skf_eye_l/r` y las texturas
  comunes `cm_eyes0_def_bsm`/`eye_color_sub_*` de dt00.

## Ojos comunes movibles (eye_new.fmdl) con eye_sclera del mod (18/12/2026)

- **Origen:** `dt00_x64.cpk` -> `common_package.fpk` -> `eye_new.fmdl` (extraido con
  `tools/pes2021_fpk.py`, probado tambien con face.fpk de Valderrama/Maradona). Es 1 malla de
  386 v / 736 tri, material `eye_mat`, huesos `skf_eye_l`/`skf_eye_r` (peso 1.0 cada ojo), con
  sus posiciones en el mismo espacio crudo PES2021 que `face_high.fmdl`; no se deforma ni se
  re-mapean UVs: se transforma igual que la cara. Textura: la del mod,
  `sourceimages/#windx11/eye_sclera_bsm.ftex` (BC7 256x256; mismo layout que
  `cm_eyes0_def_bsm.ftex` comune de dt00).
- **Importacion:** `pes2021_a_p6m.py --ojos-fmdl eye_new.fmdl` (busca
  `eye_sclera_bsm.ftex` o `--ojos-ftex/--ojos-png`, `--sin-ojos`); `fmdl_cabeza.py
  --ojos-fmdl --ojos-png` anade la pieza `ojos` (material `ojos`, textura 256x256, nodo
  0x9007). `tmp/val_cabeza.p6m`: 7 027 v / 10 142 tri, 7 materiales, 6 texturas, 15 morphs
  PASS full. `p6m_a_runtime.py --ojos` saca `tmp/valderrama_runtime_ojos.p6m`: 386 v / 736
  tri, 1 textura 256x256, 0 morphs (los 15 gestos de PES 6 no mueven el globo ocular; los
  parpados si cierran/tapan con G8 y gestos 9-13).
- **Runtime:** `mesh.h|c` anaden `is_eyes`/`eyes` y escanean/enlazan `assets/eyes/<id>.p6m`
  con la cara; `faces.c` encadena cara -> pelo -> boca -> ojos (`g.hair` recursivo de ge.c)
  con la textura propia de cada uno. Instalado en
  `/storage/emulated/0/PES6Recomp/assets/eyes/1475.p6m`; host (`test_mesh_morph`) enlaza
  `face`, `hair`, `mouth` y `eyes` (386 v / 736 tri). Previa actualizada:
  `/storage/emulated/0/Download/valderrama_gestos_pes2021.png`. Hace falta APK nueva.

## Ojos colocados con face_diff.bin y gestos en unidades PES 6 (18/12/2026)

- **face_diff.bin (FACE v5, 960 B):** `tools/cara/face_diff.py` (cabecera/`--help`) lee
  `eyes_size` en 0x08, `eyeR` en 0x150, `eyeL` en 0x160 y la boca por defecto en 0x3c. Los
  origenes por defecto de los globos en crudo (x lateral, y arriba, z delante) son los del
  addon PES_Face_Hair_Modifier: L `(0.02807705, 1.69668636, 0.1412101)` y R
  `(-0.02754705, 1.69682636, 0.1410031)` (coinciden con los centros de `eye_new.fmdl`).
  Transformacion por lado: `raw = origen + (P-origen)*eyes_size + (-pos[2], +pos[0], -pos[1])`.
  Comprobado con `face_diff.bin` de Valderrama (2021/2019): `eyes_size=1.08`, eyeL
  `(0.0071,-0.0079,-0.0032)` -> centro `(0.0313,1.7038,0.1491)`, eyeR
  `(0.0076,-0.0070,0.0022)` -> `(-0.0297,1.7044,0.1480)`; los ojos quedan delante/arriba y
  mas grandes, dentro de las cuencas (previa `valderrama_gestos_pes2021.png`).
- **Ojo del archivo adjunto:** el `face_diff.bin` subido (hash `41ff4d76...`) es una plantilla
  de ojos/mouth ocultos: `eyes_size=1.3`, eyeR/L con x=-19.9957/-19.9953 (centro y=-18.30,
  enterrado) y boca y=-20.0014. `face_diff.py info` lo marca `[OCULTO]`, y `fmdl_cabeza.py`
  con ese archivo no anade globos (no se inventa posicion). Para el modelo de Valderrama se
  usa el face_diff de su propia carpeta (ojos visibles).
- **Pipeline:** `pes2021_a_p6m.py` busca `face_diff.bin` (`--face-diff` explicito) y lo pasa a
  `fmdl_cabeza.py --face-diff`; los ojos comunes (`eye_new.fmdl` 386 v / 736 tri) se colocan
  con `face_diff.py aplica_ojos()` usando los huesos `skf_eye_l/r` de sus pesos (sin suponer
  lado por coordenada); si no hay face_diff no se colocan. `assets/eyes/1475.p6m` nuevo:
  bbox x 609.0..770.0, y -728.9..-535.6, z -354.3..324.6.
- **Movimiento de boca en unidades del juego:** `morph_rig.py` ya no normaliza por altura de
  la cara (ratio 1542/1365 = 1.13 heuristico) y guarda los deltas absolutos de PES 6 PC x16 =
  unidades int16 de cara PES 6 (las mismas en PSP/PS2/PC). `gestos_pes6.json` regenerado:
  `gesture_0` max 117.71 u (antes 132.94); boca runtime max 65.54 u (antes 74.03). Los dientes
  inferiores/lengua siguen a `skf_jaw` con los pesos de `mouth.fmdl`, los superiores a
  `sk_head` (fijo), y la piel de la boca usa los mismos huesos (movimiento coherente).
- **Estado:** solo cambian assets (no runtime): `assets/faces/1475.p6m` max 117.71, `mouth`
  65.54, `eyes` colocados con face_diff, `hair` igual. La APK `db84f62` ya los carga.

## Piezas del ojo del modelo (eyeline, pestañas, oclusion) (18/12/2026)

- **Faltaban en runtime las piezas 1/3/5/6 de `face_high.fmdl`** (estaban en
  `val_cabeza.p6m` pero `p6m_a_runtime.py` las omitia por ser de un solo material). Piezas
  reales del FMDL de Valderrama: 1/3 `eyeline_SG` (32/72 v; `pes3DDC_Wet`, sin difusa: solo
  cubemap `head_wet_cbm` de dt00), 5 `fox_eyelash_mat` (134 v; `fox3DDC_Blin`) y 6
  `fox_eyeOcclusion_mat` (40 v; `pes3DFW_EyeOcclusion`, UVs -1..0 -> +1). `alphaFlags` del
  FMDL: 81 Decal2 (eyeline), 112 Eyelash (pestañas/oclusion), 37 Glass OMBS (sombra de la
  oclusion); no son umbrales numericos de alpha-test.
- **Texturas reales, sin atlas procedural:** `face_eyelash_alp.ftex` esta en `dt00_x64.cpk`
  (`Asset/model/character/common/sourceimages/#windx11/`, off 0x1741800, 88 784 B) y es
  **DXT5 512x256** rectangular: 10 bloques zlib de 16 KiB, los **8 ultimos** son el mip base
  (8 tiles 128x128 llenan 512x256). `ftex_png.py` generalizado para DXT5 rectangular
  (`decodifica_dxt5(d, mip, w, h)`); decodifica exacto las pestañas superiores/inferiores.
  `eye_occlusion_alp.ftex` del mod es BC7 128x64 (RGB 0, alfa 106..255). Se quitan el atlas
  procedural de pestañas, el desplazamiento `--pestanas-dx` (ahora 0 por defecto: geometria
  original) y el escalado `--oclusion-alfa` (ahora 1.0: alfa original).
- **Morphs correctos por pieza:** antes los indices de morph se calculaban sobre las piezas
  con pesos pero se aplicaban al modelo concatenado; al anadir las piezas del ojo eso
  desalineaba los indices (los globos oculares recibian 10 morphs fantasma). Ahora cada
  pieza tiene su base absoluta en el modelo final; las piezas 1/3/5/6 usan sus pesos del rig
  (`skf_eyelid_t/b`, `orbicularisoculi`, `sk_head`, `cheek`). Resultado: ojos 0 morphs,
  eyeline 6 gestos (G8..G13, max 37.84 u), pestañas 10 gestos (134 v, max 37.84 u), oclusion
  6 gestos (40 v, max 37.84 u); en G8 (ojos cerrados) las tres piezas acompañan a los
  parpados.
- **`val_cabeza.p6m`:** 7 027 v / 10 142 tri, 7 materiales, 7 texturas (eyeline con TEX 1x1
  de color humedo oscuro porque su material no tiene difusa), 15 morphs, PASS simple.
  Exportados con `p6m_a_runtime.py --eyeline --pestanas --oclusion`: eyeline 104 v/124 tri
  (1x1), pestañas 134 v/104 tri (512x256, atest_ref 32), oclusion 40 v/46 tri (128x64,
  blend=1, atest_ref 1), todos PASS simple. Previa con las tres piezas y G8 en
  `tmp/prev_det_*.png` (ojos cerrados con pestañas/linea acompañando).

## Color del iris: eye_color_sub_XX de dt00 (18/12/2026)

- `eye_sclera_bsm.ftex` del mod no colorea el iris (iris neutro gris/oliva); `eye_new.fmdl`
  declara como `Base_Tex2_SRGB` `eye_color_sub_00_darkbrown.tga` (dt00). Extraido
  `eye_color_sub_00_darkbrown.ftex` (27 552 B, DXT1 256x256) y compuesto con
  `coloriza_ojos()` en `fmdl_cabeza.py --ojos-color`: se sustituye el disco del iris
  (r 0..0.53 del semiancho, fundido 0.45..0.53, mismo centro/UV) por el color de dt00,
  dejando esclera/venas y pupila del mod. `pes2021_a_p6m.py` acepta
  `--ojos-color-ftex/--ojos-color-png`. Resultado final con `eye_color_sub_01_brown.ftex`
  (28 688 B, DXT1 256x256, elegido por el usuario frente a 00_darkbrown): `assets/eyes/1475.p6m`
  256x256 con iris marron sin oscurecer, 386 v/736 tri, 0 morphs, PASS simple; misma previa
  en `/storage/emulated/0/Download/valderrama_gestos_pes2021.png`.
- Paleta PES 2021: 00 darkbrown ... 01 brown ... 10 violet; el enum Iris color de la ficha
  (offset 0x40:0, 0..10) tiene defecto 1 (brown). No hace falta recompilar APK.

## Recorte de cuello restaurado por defecto (18/12/2026)

- El cuello/pecho de PES 2021 no se implementa sobre el cuerpo PS2: `fmdl_cabeza.py` y
  `pes2021_a_p6m.py` vuelven a recortar por defecto la piel (pieza 2 + pieza 0 + `hair0`)
  por la curva de Nico (`y_corte_nico`) y alinear el borde al aro del cuerpo con
  `alinea_cuello_al_aro`, conservando el ovalo de ojo y descartando cuello/pecho de 2021;
  `--sin-corte` queda para el modo unificado antiguo y `--corte-nico` por compatibilidad.
  Defaults restaurados: `SXZ_DEF=0.94`, offset `1.0,731.259,5.0`, `--down 8`, `--escalado-xz`.
- `recorta`/`compacta` ahora interpolan y compactan tambien los pesos `W` (los vertices de
  corte nuevos heredan pesos interpolados), corrigiendo el `IndexError` de `W_morph` al
  cortar con morphs. Medido: cara 8 tri / pieza0 242 / hair0 42 fuera; ajuste de cuello 210
  vertices, max 4.59 u, 1372/1440 angulos; `val_cabeza.p6m` 6946 v / 9882 tri / 7 mat /
  7 tex / 15 morphs PASS; runtime `cara` 2285 v / 4160 tri PASS, resto de assets PASS.

## Ajuste final del cuello: sin estirar y con la cara adelantada (18/12/2026)

- `alinea_cuello_al_aro` deformaba el borde frontal hasta 4.59 u hacia delante/abajo y
  estiraba el cuello frontal. Ahora no se aplica por defecto: `OZ_DEF=1.0` (la cara va
  adelantada respecto a 5.0), `OX=1.0`, `SXZ=0.94`, `DOWN=8`; el corte natural por Nico
  queda al mismo nivel que el aro del cuello PS2, comprobado frente a
  `tmp/shirt_tucked.p6m` en frente/3/4/lateral. `--ajuste-cuello` reactiva el estirado
  radial legado; `--sin-ajuste-cuello` queda como alias de compatibilidad.
- Regenerado con todos los detalles (`val_cabeza.p6m` 6950 v / 9890 tri / 15 morphs PASS;
  runtime `cara` 2289 v / 4168 tri PASS; boca, ojos, pelo, eyeline, pestañas y oclusion PASS).
  Assets instalados en `PES6Recomp/assets/` y previa con cuerpo en
  `/storage/emulated/0/Download/valderrama_previa.png`.

## Trasera sin cuero cabelludo anadido y cuello a down 16 (18/12/2026)

- Eliminada de la piel de la cara la malla 0 de `hair_high.fmdl` (`fox_skin_mat`, cuero
  cabelludo auxiliar de 341 v) que se habia anadido para tapar la nuca; deformaba la forma
  trasera del modelo y no es parte de la cara. Se omite siempre en `fmdl_cabeza.py`; el
  pelo rizado (`fox_hair_mat`) sigue en `assets/hair/<id>.p6m`.
- `DOWN_DEF=16.0` por defecto (recorta el cuello visible; `--down 8/12` opcionales), con
  `OX=1.0, OZ=1.0, SXZ=0.94` y corte por curva de Nico sin ajuste radial.
  `val_cabeza.p6m`: 6571 v / 9308 tri / 15 morphs PASS; runtime `cara`: 1910 v / 3586 tri
  PASS, resto de assets PASS. Previa actualizada con frente, tres cuartos, lateral y
  espalda en `/storage/emulated/0/Download/valderrama_previa.png`.

## Cabeza hacia atras y alineacion uniforme al cuello (18/12/2026)

- Ajuste final: `OZ_DEF=5.0` (cara atras), `OX=1.0`, `SXZ=0.94`, `DOWN=16` y
  `alinea_cuello_al_aro` activo por defecto (155 v, max 2.89 u) para que el borde del corte
  siga el aro del cuerpo de forma uniforme y la pieza frontal del cuello no sobresalga;
  `--sin-ajuste-cuello` desactiva la alineacion, `--ajuste-cuello` queda por compatibilidad.
  `val_cabeza.p6m`: 6560 v / 9288 tri / 15 morphs; runtime `cara`: 1899 v / 3566 tri PASS,
  resto de assets PASS. Previa sin pelo actualizada en
  `/storage/emulated/0/Download/valderrama_previa.png`.

## Oclusion del ojo fuera y pelo sin iluminar (18/12/2026)

- **Oclusion del ojo:** la pieza 6 (`eye_occlusion_alp.ftex`, BC7 128x64, RGB 0 y alfa
  106..255, `blend=1`) tapaba el globo ocular con una capa oscura y en partido oscurecia el
  ojo entero (el iris `01_brown` se veia casi negro). `pes2021_a_p6m.py` ya no la incluye
  por defecto (solo con `--oclusion-png`/`--oclusion-ftex` explicitos) y se borro
  `assets/eyeocclusion/1475.p6m`. Se conservan `eyeline` (1/3) y `pestanas` (5) con sus
  texturas y morphs de parpado. `val_cabeza.p6m` regenerado sin oclusion: 6520 v / 9242 tri
  / 6 mat / 6 tex / 15 morphs; runtime `cara` 1899 v / 3566 tri (15 morphs), `boca` 325/530
  (9), `ojos` 386/736 (0), `pelo` 3672/4182 (0), `eyeline` 104/124 (6), `pestanas` 134/104
  (10), todos PASS simple. El ojo marron `01_brown` se ve con su color real.
- **Pelo sin iluminar:** la textura del pelo tiene RGB ~(172,140,100) en los texeles
  opacos; el GE aplicaba las luces del partido y multiplicaba el color por ~0.75 (captura
  del juego ~(130,105,74), igual que `p6m_view`). Se anade `int unlit` a `pes6_ge_mesh`
  (`ge.h`): `faces.c` lo activa solo en la pieza `gh` del pelo y `mesh_draw` (`ge.c`) pone
  `sh.lit=0` y color de vertice blanco (`sh.ambient=0xFFFFFFFF`) sin tocar UV, alpha-test
  (`atest_ref=64`) ni blending. El pelo sale con el color del atlas del autor.
- **Boca:** el runtime ya lee los 15 pesos float de `*(instancia+0x18)` en el gancho
  `model_morph` (`model+0x4C==15`) y los encola antes de la lista GE (`model_render`/
  `model_render_attached` llaman a `model_morph` antes de `dl_ring_submit`), y `mesh_draw`
  aplica `peso*delta` tanto a la cara (`g.morph`) como a la boca encadenada (`gm.morph`,
  9 gestos 0..7 y 14). En la previa G0/G1/G14 abren labios y dientes y G8 cierra parpados.
  Con `PES6_FACE_LOG=1` en `env.txt` el log escribe `[faces] gestos` cada 64 llamadas para
  ver los pesos que envia el juego en cada escena.
- **APK:** el pelo sin iluminar cambia `runtime/common/ge.c`/`ge.h`/`faces.c`: hace falta
  APK nueva; la APK del run `50432463300` ya carga los assets sin oclusion.

## Normales de las piezas runtime: reflexion de ejes (19/12/2026)

- **Cara apagada en partido:** la textura de piel tiene RGB medio ~(170,131,99), pero en la
  captura del juego la cara salia ~(91,65,49) (como una sombra uniforme) mientras el pelo
  sin iluminar ya se veia bien. La causa no era quitar luz: `convierte_cara_a_espacio_juego`
  (`x=-Bz*16, y=(bind_y-By)*16, z=Bx*16`) tiene determinante **-1** (reflexion), y
  `p6m_a_runtime.py` conservaba el orden de los triangulos del FMDL; el producto vectorial
  daba todas las normales hacia dentro (media Nx -0.41 en la cara, dot hacia fuera -225.9),
  asi que el GE solo sumaba el ambiente (~0.55) y el termino direccional quedaba a cero.
- **Arreglo:** `p6m_a_runtime.py` invierte el orden de los vertices de cada triangulo
  (`I = I[:, [0,2,1]]`) justo tras la conversion/antes de `normales(P,I)`, para todas las
  piezas runtime. Normales regeneradas hacia fuera (cara +0.41 Nx, dot +225.9, 85 % de
  vertices positivos; boca +22.2, ojos +75.7, eyeline +38.5). Sin cambios de runtime ni de
  la malla/UV/textura: solo se reescriben los P6M de `assets/` (cara, pelo, boca, ojos,
  eyeline, pestañas), todos PASS simple. La APK 1.1.45-beta del run 50442817587 ya los carga;
  no hace falta APK nueva.

## Un solo P6M por cara con todas las piezas (19/12/2026)

- **Empaquetado:** `p6m_a_runtime.py --pack SALIDA.p6m` une cara, pelo, boca, ojos, eyeline,
  pestañas y (si existe) oclusión en un único **P6M FULL** con 6 secciones/materiales
  (`cara` 0x9001, `pelo` 0x9002, `boca` 0x9006, `ojos` 0x9007, `eyeline` 0x9004,
  `pestanas` 0x9003, `oclusion` 0x9005), 6 texturas embebidas y 15 canales `gesture_*`
  fusionados con los índices de vértice desplazados. Cada material conserva su
  `atest/atest_func/atest_ref/atest_mask/blend`. Para Valderrama:
  `tmp/valderrama_face_pack.p6m` 6520 v / 9242 tri, 6 mat, 6 tex, 15 morphs, PASS full;
  pasa a ser el único archivo `assets/faces/1475.p6m` (se borran los 6 P6M de
  `hair/mouth/eyes/eyeline/eyelash`).
- **Runtime:** `mesh.c` reconoce un P6M de cara multi-material (`es_pack_cara`) en
  `assets/faces/<id>.p6m`; `fill_pieza_pack` extrae/compacta cada pieza por nombre de
  material, filtra sus morphs `gesture_*` y conserva su textura y flags, y `add_face_pack`
  enlaza las piezas en la cadena `hair/mouth/eyes/eyeline/eyelash/eyeoccl` de la cara base.
  El reparto antiguo por carpetas sigue funcionando; si hay pack, sus punteros no se
  sobrescriben (guardas `!mouth/eyes/...`). Prueba host con solo el pack en
  `assets/faces/1475.p6m`: 1 malla base con cara 1899/3566 (morph max 117.71), pelo
  3672/4182 (atest 64), boca 325/530 (65.54), ojos 386/736, eyeline 104/124 (37.84),
  pestañas 134/104 (atest 32, 37.84) y oclusión NULL. Cambio de runtime: requiere APK nueva.

## Conversor estandar de caras PES 2019/2020/2021 (19/12/2026)

- **Herramienta:** `tools/cara/pes2021_a_cara.py MOD --id 1475 --salida assets/faces/1475.p6m`
  (cabecera/`--help`; probada con el mod real de Valderrama y `dt00_x64.cpk`). Encadena
  `pes2021_a_p6m.py` + `fmdl_cabeza.py` + `p6m_a_runtime.py --pack` y escribe un unico
  P6M FULL validado (6520 v / 9242 tri / 6 materiales / 6 texturas / 15 morphs, 10 883 680 B
  para Valderrama). Solo acepta caras PES 2019/2020/2021: exige `face_high.fmdl` con firma
  FMDL, `face_bsm_alp.ftex` FTEX y `face_diff.bin` FACE v5; si no, se detiene con aviso.
- **Archivos que pide y guarda:** `dt00_x64.cpk` (con `--dt00` o por consola; ruta guardada
  en `$XDG_CONFIG_HOME/pes6-recomp/caras_pes2021.json` o `~/.config/...`, override
  `PES6_CARA_CONFIG`; `--cambiar-dt00` lo vuelve a pedir). De el extrae una vez a cache
  (`~/.cache/pes6-recomp/pes2021_comun/<sha1>/`) `eye_new.fmdl`, `mouth.fmdl`,
  `oral_bsm.ftex`, `face_eyelash_alp.ftex`, `cm_eyes0_def_bsm.ftex` y los 11
  `eye_color_sub_00..10_*.ftex`. Si al mod le falta `face_diff.bin`, lo pide (o `sin` para
  omitir ojos) y lo recuerda por id/mod; si falta `eye_sclera_bsm.ftex`, lo pide (o `dt00`
  para `cm_eyes0_def_bsm.ftex`, o `sin`). El color de iris (00..10) se pasa con
  `--ojos-color` o se elige en una lista; nunca se adivina. `--sin-prompt` falla indicando
  el flag que falta en vez de preguntar.
- **Pruebas:** Valderrama con `--dt00 /storage/emulated/0/Download/dt00_x64.cpk
  --ojos-color 1` -> pack identico al asset instalado; mod sin `face_diff.bin` -> pide la
  ruta y la guarda; mod sin `eye_sclera_bsm.ftex` -> pide `dt00`/archivo y usa
  `cm_eyes0_def_bsm.ftex`; `--sin-prompt` sin dt00 -> error claro; carpeta sin
  `face_high.fmdl` -> rechazada como cara PES 2019/2020/2021. Sin cambios de runtime/APK.

## Conversor estandar aplicado a Falcao 2012 y piezas por material (19/12/2026)

- **Prueba real con `Falcao_2012_for_PES_2021_PC.zip`:** el zip trae la cara dentro de
  `ID PLAYER/#Win/face.fpk` (`face_high.fmdl`, `hair_high.fmdl`, `face_diff.bin`) y las
  texturas en `falca/sourceimages/#windx11/`; no trae `eye_sclera_bsm.ftex` ni `oral.fmdl`.
  Con `pes2021_a_cara.py tmp/falcao2021 --id 3915 --ojos-color 1` se extrajo el FPK, se
  eligio `dt00` para `eye_sclera_bsm.ftex` (`cm_eyes0_def_bsm.ftex` + `eye_color_sub_01_brown`)
  y la boca comun `mouth.fmdl`, y salio un solo P6M FULL 4960 v / 7710 tri, 6 materiales
  (cara 1912/3544, pelo 2077/2672, boca 325/530, ojos 386/736, eyeline 100/124,
  pestañas 160/104), 6 texturas, 15 morphs, PASS full. Instalado en
  `/storage/emulated/0/PES6Recomp/assets/faces/3915.p6m` (id de Rajika Rudea/Falcao en
  `mods/playerlist.txt`).
- **Fallo de indices fijos corregido en `fmdl_cabeza.py`:** el mod de Falcao tiene las
  mallas de `face_high.fmdl` en otro orden (4 = `fox_eyelash_mat`, 5 = `collar_ao`, 6 =
  oclusion) y `hair_high.fmdl` trae `fox_head_shell_mat` (malla 2). Con los indices fijos
  antiguos la malla 5 (`collar_ao`, 184 v) se exportaba como pestañas. Ahora todas las
  piezas se clasifican por nombre de material: piel (fox_skin_mat; la de mas triangulos es
  la cabeza, la otra cuello/pieza 0), `eyeline` (todas sus mallas), `eyelash` (pestañas),
  `occlusion`; y en pelo se conserva `hair` y se omiten `skin/scalp/shell/head/goggle/
  frame/boots/collar` o materiales desconocidos. Valderrama sigue dando exactamente el
  mismo pack (vertices/indices/secciones/texturas/morphs identicos byte a byte) y Falcao
  ahora da pestañas 160/104 en la zona de los ojos (bbox y 549..681, z -330..307).

### Alfa de piel en Falcao 2012 y previa correcta (19/12/2026)

- El `face_bsm_alp.ftex` de Falcao 2012 trae **alfa 0 en la piel** y 255 solo en el pelo
  pintado del atlas (el material `fox_skin_mat` no recorta con ese alfa). Al hornear la
  textura con `atest_ref=128` la cara entera se descartaba y solo se veian ojos, boca,
  pestañas y pelo. `fmdl_cabeza.py` fuerza ahora alfa 255 en la textura de piel
  (`piel.putalpha(255)`) sin tocar RGB; la previa directa del P6M en espacio de cara se
  veia de cabeza/recortada porque el visor espera espacio del cuerpo: convirtiendo el pack
  a espacio del cuerpo y con `--view back` la previa correcta queda en
  `/storage/emulated/0/Download/falcao_previa.png` (frente, tres cuartos, lateral, espalda;
  cara visible, ojos marrones, pelo). `assets/faces/3915.p6m` regenerado e instalado.

### Caras propias tambien en Entrenamiento (19/12/2026)

- `faces.c` solo sustituia caras/pelo/ojos en `PES6_SCENE_MATCH` (8) y `PES6_SCENE_WIRELESS`
  (15); en Entrenamiento (escena 14) `faces_swap`, `hide_game_hair`, `faces_mesh` y la
  precarga salian sin hacer nada y se veia la cara por defecto. Nuevo `escena_cara(sc)`
  acepta tambien `PES6_SCENE_TRAINING` en los cuatro puntos (incluida la precarga al entrar).
  Cambio de runtime: requiere APK nueva.

### Pelo completo, color iluminado y cabeceo al frente (19/12/2026)

- **Pelo sin ver a traves:** Falcao trae en `hair_high.fmdl` la malla `fox_head_shell_mat`
  (1082 v / 1956 tri) que es el casquete interior de pelo; `fmdl_cabeza.py` la incluye ahora
  como `pelo` junto a `fox_hair_mat` (se siguen omitiendo `skin/scalp/shell` de cabeza,
  `goggle/frame/boots/collar` y desconocidos). Pack de Falcao: pelo 3159 v / 4628 tri
  (2077+1082), total 6045 v / 9693 tri, 15 morphs PASS full.
- **Color del pelo:** se quita el `unlit` del pelo en `faces.c` (`gh.unlit=0`); ahora se
  ilumina como la cara y coincide con el pelo pintado en `face_bsm_alp` (la banda oscura
  de la textura de la cara). Antes el `unlit` dejaba el pelo marron claro mientras el pelo
  pintado de la cara salia negro; era el color que el usuario señalaba como correcto.
- **Cara hacia al frente:** la malla PES 2021 viene unos **8°** cabeceada hacia abajo
  respecto a la cara canonica PES 6 PC (medido por ICP contra `mods/faces/falcao.mesh`:
  7,9° en la cara central). `fmdl_cabeza.py` aplica un giro rigido `--pitch 8.0` (por
  defecto) alrededor del pivote del hueso de la cabeza, y gira igual los deltas de los 15
  morphs; las animaciones del juego la orientan despues. `--pitch 0` lo deja como antes.
  Regenerados `assets/faces/3915.p6m` (11655984 B, 6045 v/9693 ti) y `assets/faces/1475.p6m`
  (10886880 B, 6537 v/9270 ti) con el conversor estandar; previa actualizada en
  `/storage/emulated/0/Download/falcao_previa.png`.
- **APK:** `gh.unlit=0` cambia `runtime/common/faces.c`: hace falta APK nueva.

### Cuero cabelludo (fox_skin_mat) incluido en Valderrama y Falcao (19/12/2026)

- `fmdl_cabeza.py` incluye ya `fox_skin_mat` de `hair_high.fmdl` (341 v / 572 tri): va como
  pieza de **piel** (`cuero`, material `cara`, textura `face_bsm_alp`, rigida con la cabeza,
  sin alpha-test de pelo) con la misma transformacion y pitch de 8° que la cara; cierra la
  parte superior/trasera del craneo que la mascara `face_high.fmdl` no trae. Se siguen
  omitiendo los marcos/choker `fox_goggle_frame_mat`.
- Regenerados con el conversor estandar `pes2021_a_cara.py` (ojos `01_brown`):
  `assets/faces/1475.p6m` 6879 v / 9760 tri, 6 mat / 6 tex / 15 morphs, 10909184 B PASS full;
  `assets/faces/3915.p6m` 6391 v / 10201 tri, 6 mat / 6 tex / 15 morphs, 11678688 B PASS
  full. Previa de Valderrama en `/storage/emulated/0/Download/valderrama_previa.png` y de
  Falcao en `/storage/emulated/0/Download/falcao_previa.png` (frente, tres cuartos, lateral
  y espalda, sin huecos en la nuca). Solo assets: la APK 1.1.46-beta instalada los carga.

### Valderrama a pitch 0 y normales uniformes en costuras de piel (19/12/2026)

- **Regresion de Valderrama:** el giro global `--pitch 8` (medido en Falcao) inclinaba hacia
  arriba la cara de Valderrama, que ya estaba bien al frente sin giro; Falcao lo necesita.
  `pes2021_a_cara.py` recuerda ahora el `pitch` por cara en su configuracion (`--pitch 0`
  guardado para 1475; 3915 sigue con el 8 por defecto) y `pes2021_a_p6m.py` reenvia `--pitch`
  a `fmdl_cabeza.py` (antes la opcion no llegaba y fallaba).
- **Costuras de piel (Falcao/Valderrama):** la cara y el cuero cabelludo comparten vertices
  duplicados con la misma posicion y UV, pero las normales se calculaban por pieza; en las
  costuras visibles del cuello/lado de Falcao la normal de copias entre piezas tenia dot
  minimo 0,389 y se veian lineas de luz. `p6m_a_runtime.py` promedia ahora las normales de
  copias coincidentes dentro de la seccion de piel (sin tocar pliegues de caras opuestas,
  dot < 0,25): dot minimo 1,0 en Falcao y Valderrama.
- **Assets regenerados e instalados con `pes2021_a_cara.py`:** `1475.p6m` (Valderrama, pitch 0)
  6863 v / 9744 tri / 6 mat / 6 tex / 15 morphs, 10906176 B, PASS full, SHA-256
  `2d1fbf95f6a2b67492508658ff4286684118229391b5b8750cdff3824ced42c9`; `3915.p6m` (Falcao,
  pitch 8) 6391 v / 10201 tri, 11678688 B, PASS full, SHA-256
  `aac39ed6fafb622d575c1a7ba89b79bb39336f52771475a45cb53ad17a16189c`. Previas actualizadas
  en `Download/valderrama_previa.png` y `Download/falcao_previa.png`. Solo assets: no hace
  falta APK nueva.

### Ajuste automatico del cuello y costuras de piel soldadas (19/12/2026)

- **Valderrama/Falcao:** el ajuste global `down/escala/offset` se busca ahora de forma
  automatica por cara (determinista, limites +-1 u / +-0.04 de escala / +-0.4 ox / +-1.5 oz)
  para que el contorno natural del corte (curva de Nico) coincida con el aro del cuerpo
  antes de la mezcla local; el pitch no se toca (sigue siendo orientacion por cara). Se
  anaden `--sin-auto-ajuste` en `fmdl_cabeza.py`/`pes2021_a_p6m.py`/`pes2021_a_cara.py`.
  Resultados: Valderrama rms 1.75->0.95 u (max 2.89->2.40), desplazamiento `alinea`
  2.89->2.44 u; Falcao rms 2.10->0.82 u (max 3.52->1.83), desplazamiento 3.52->2.24 u;
  1440/1440 angulos con borde de corte en ambos.
- **Costuras de piel:** `p6m_a_runtime.py` suelda los vertices duplicados (misma posicion y
  UV exactas) de cara + cuero cabelludo + restos del cuello en una sola malla, fusionando
  morphs por vertice; Valderrama pasa de varias piezas a 1 componente (2103 v / 4060 tri) y
  Falcao a 1 componente (2126 v / 4073 tri). Se descartan los triangulos colapsados sobre
  el aro (area nula) y el borde del corte se fija con exactitud al poligono del aro;
  `verificacion cuello: hueco_max 0.0000 u -> PASS` en ambos y `p6m validate --profile full`
  PASS sin avisos.
- **Assets regenerados e instalados con `pes2021_a_cara.py`:** `1475.p6m` (pitch 0)
  6724 v / 9736 tri / 6 mat / 6 tex / 15 morphs, 10893936 B; `3915.p6m` (pitch 8) 6256 v /
  10195 tri, 11665424 B. Previas actualizadas en `Download/valderrama_previa.png` y
  `Download/falcao_previa.png`. Solo assets/herramientas: no hace falta APK nueva.

### Ajuste minimax, labio interno de cuello y revision de Falcao (19/12/2026)

- **Problema visible en Valderrama:** el borde de piel y el aro del cuerpo se unian borde
  contra borde; con el cuello oscuro del cuerpo PS2 (Adebayor) y precision de rasterizado
  quedaba una linea/hueco subpixel bajo la barbilla. No se anade ninguna solapa visible.
- **Autoajuste:** `auto_ajuste_cuello` evalua ahora TODAS las piezas de piel (cara + cuero
  cabelludo, 360 grados) y minimiza `max + 0.5*rms` dentro de los mismos limites. Valderrama
  `down 15.77 sxz 0.919 ox 0.773 oz 6.500`: rms 1.65->1.07 u, max 2.89->1.87 u,
  desplazamiento `alinea` 2.89->1.93 u; Falcao `down 15.00 sxz 0.929 ox 1.400 oz 5.685`:
  rms 1.80->1.06 u, max 3.52->1.81 u, desplazamiento 3.52->1.86 u. `hueco_max 0.0000 u`
  (1440/1440 angulos) y PASS full en ambos.
- **Labio interno oculto:** `fmdl_cabeza.py` anade una pieza `solapa` de piel (misma textura
  y UV del borde) que baja 3.5 u y entra 2.5 u dentro del cuello PS2; sus vertices
  superiores se sueldan al borde de la piel. No cambia la silueta ni se ve en reposo; si
  surge una grieta subpixel por precision/animacion, detras aparece piel en vez de hueco.
  Valderrama 160 v / 174 tri, Falcao 186 v / 214 tri. Opcion `--sin-solapa-cuello`.
- **Falcao revisado:** sin linea visible y con el mismo labio interno preventivo; el
  autoajuste minimax tambien bajo su error (max 1.81 u, desplazamiento 1.86 u). Assets
  instalados: `1475.p6m` 6803 v / 9917 tri, 10900000 B, SHA-256 `b17a2b7e...`; `3915.p6m`
  6345 v / 10419 tri, 11672528 B, SHA-256 `34d7dc23...`, 6 mat / 6 tex / 15 morphs, PASS
  full 0 avisos. Previas actualizadas en `Download/valderrama_previa.png`,
  `Download/falcao_previa.png` y `Download/valderrama_perfil_sin_pelo.png` (sin pelo, con
  el labio oculto y sin cambio visible). Sin cambios de runtime: no hace falta APK nueva.

## PES 6 PC en una sola pieza (cara + pelo) y carpeta `assets/heads` (19/12/2026)

- **Herramienta:** `tools/cara/pc_face.py CARA.bin SALIDA.p6m [--pelo PELO.bin]` lee el pelo de
  PES 6 PC con el mismo contenedor que la cara y, si se pasa `--pelo`, escribe un unico **P6M
  FULL** con materiales `cara` (seccion `0x9001`) y `pelo` (seccion `0x9002`), cada uno con su
  textura embebida; `--pelo-atest` por defecto 128 (el mismo del conversor C). Destino:
  `assets/heads/<id>.p6m`. Sin `--pelo` se escribe solo la cara.
- **Soldadura:** dentro de cada malla se sueldan los vertices duplicados con la misma posicion y
  UV exactas, conservando el orden de triangulos y `part[3]`; los 15 gestos se remapean al vertice
  soldado. Cara de Adebayor: 514 -> 244 vertices, 336 triangulos, 0 degenerados; pelo: 246/290.
  Prueba real: `tmp/head_adebayor.p6m` 490 v / 626 tri / 2 secciones / 2 materiales / 2 texturas /
  15 morphs (`part[3]=(12,52,8)`), `p6m validate --profile full` PASS 0 avisos.
- **Cualquier origen:** PES 2021 ya suelda cara + cuero cabelludo en la seccion `cara`
  (`p6m_a_runtime.py`) y empaqueta pelo/boca/ojos/detalles en el mismo P6M FULL; PES 6 PC sigue la
  misma regla de una sola pieza por cabeza. La salida estandar de `pes2021_a_cara.py` y de
  `pc_face.py` pasa a ser `assets/heads/<id>.p6m`.
- **Carpeta nativa:** el runtime escanea solo `<raiz>/assets/heads/<id>.p6m` (ya no
  `assets/{faces,hair,mouth,eyes,eyeline,eyelash,eyeocclusion}`). Los mods Kitserver heredados
  (`mods/faces`, `mods/hair` con `map.txt`) se siguen aceptando. Los assets instalados hay que
  moverlos de `assets/faces/` a `assets/heads/`.

## Maradona joven de PES 2020 Data Pack 5.00 (19/12/2026)

- **Origen:** `PES-2020-Data-Pack-5.00_-_www.dekazeta.net.7z` -> `dt80_500E_x64.cpk`
  (PES 2020, 860 ficheros) -> `Asset/model/character/face/real/134860/` (cara oficial
  de Konami, no un mod: ID de la Iconic Moment de Maradona 1983; pesdb: `134860` =
  D. MARADONA). Contiene `#Win/face.fpk`
  (330 336 B: `face_diff.bin`, `face_high.fmdl`, `hair_high.fmdl`) y 9 FTEX en
  `sourceimages/#windx11/` (`face_bsm_alp/nrm/srm/trm`, `hair_parts_*`,
  `eye_occlusion_alp`); sin `oral.fmdl` ni `eye_sclera_bsm.ftex`.
- **FTEX PES 2020 (formato 11 BC7):** `ftex_png.py` acepta la cadena troceada en flujos
  zlib independientes (p. ej. `face_bsm_alp` 1024x1024: 21x65536 + 16384 + 4096 + 1024,
  de menor a mayor; el mip base son los ultimos 1 048 576 B y el mip k va justo antes de
  los k anteriores). La version inicial tomaba el principio del flujo y decodificaba
  bandas mezcladas (piel/pelo falsos); corregido: mip 0/1/2 dan 1024/512/256 limpios y la
  piel de `face_bsm_alp` tiene alfa 0 con RGB valido (el pelo pintado si trae alfa), que
  `fmdl_cabeza.py` ya fuerza a 255. Decodificados los 55 rostros del CPK sin errores.
- **Pelo PES 2020:** `hair_high.fmdl` de 134860 trae 5 mallas: `fox_skin_mat` (cuero),
  `fox_hair_mat` (1754 tri), `fox_head_shell_mat` x2 (20 y 1936 tri) y
  `fox_hair_decal_mat` (64 tri, UV 0.875..1). El `head_shell` grande es una copia de la
  superficie de la cara mapeada al atlas de pelo (504 tri en la boca) y el `hair_decal` es
  una capa de mechones sobre la cara; ambos se omiten en PES 2020 (cuando existe
  `hair_decal`), conservando `fox_hair_mat` + cuero. En PES 2021 (Falcao) el `head_shell`
  sigue siendo el casquete interior y se conserva (3915 sigue en 6 345 v / 10 419 tri).
- **Extraccion y P6M:** FPK extraido con `pes2021_fpk.py`; conversion con
  `pes2021_a_cara.py tmp/pes2020_dp5/maradona_mod --id 134860 --salida
  tmp/pes2020_dp5/maradona_mod/134860.p6m --ojos-sclera <cache>/cm_eyes0_def_bsm.ftex
  --ojos-color 00_darkbrown --sin-prompt` (dt00 ya configurado; iris oscuro explicito,
  pitch 8 por defecto). Resultado final: 5 233 v / 7 514 tri / 6 materiales (cara, pelo,
  boca, ojos, eyeline, pestanas) / 6 texturas / 15 morphs / 11 584 544 B, SHA-256
  `bb227580...`, `p6m validate --profile full` PASS (0 avisos); vista 4 angulos en
  `tmp/pes2020_dp5/maradona_mod/134860_vistas.png` (frente, 3/4, lateral, espalda; cara
  de Maradona joven con afro, sin mechones negros sobre mejillas/boca). Archivos de
  trabajo en `tmp/pes2020_dp5/`. Instalado para Malgani (ID 1436 de PES 6, segun
  `playerlist.txt`) como `assets/heads/1436.p6m` en `/storage/emulated/0/PES6Recomp/`.
  Regenerado luego con el dt00 base de PES 2021 de la raiz
  (`/storage/emulated/0/dt00_x64.cpk`, 421 935 528 B / 989 entradas, SHA-256
  `f3716827...`, identico al que trae `Post-Processing_Editor_v1.0_FL27.rar`; su
  `eye_new.fmdl` SHA-256 `5fbf0350...` frente a `bce9ec5d...` del dt00 adjunto de
  134 MB / 556 entradas SHA-256 `8028fcf8...`; `mouth.fmdl`, `oral_bsm.ftex`,
  `cm_eyes0_def_bsm.ftex` y `eye_color_sub_*` identicos): 5 377 v / 7 514 tri /
  11 597 616 B, SHA-256 `acf78d3e...`, `validate --profile full` PASS; instalado como
  `1436.p6m`.
- **Otros Iconic Moment con cara en el CPK (27 ademas de 134860):** 134450 P. Vieira,
  134451 P. Nedved, 134452 O. Kahn, 134453 R. Carlos, 134454 Cafu, 134464 A. Del Piero,
  134571 Fernando Torres, 134837 S. Ono, 134838 J. Inamoto, 134840 Park Ji-sung,
  134841 Casillas, 134842 E. Petit, 134843 P. Maldini, 134844 F. Totti, 134845
  Ronaldinho G., 134846 A. Recoba, 134847 J. Zanetti, 134848 G. Batistuta, 134849
  H. Nakata, 134851 F. Beckenbauer, 134852 K. Rummenigge, 134853 F. Baresi, 134854
  E. Cambiasso, 134857 Adriano, 134858 Iniesta, 134859 R. Pires, 134861 F. Ljungberg
  (IDs/nombres contrastados con pesdb.net PES 2020).
- **Iconic Moment consultados (ID / partido / temporada / edad en la carta):** Ronaldinho
  G. `134845` (08.03.2005, Barcelona-Chelsea, Champions 2004-05, 25 anos, 94 AMF);
  P. Maldini `134843` (18.05.1994, Milan-Barcelona final de Champions, 1993-94, 26 anos,
  91 CB); D. Forlan `3497` (01.03.2009, Atletico-Barcelona La Liga, 2008-09, 29 anos,
  90 CF). Los tres tienen carpeta `face/real/<id>` en el CPK (Forlan no es 134xxx).
- **Ronaldinho, Maldini y Forlan extraidos e instalados (19/12/2026):** conversion con
  `pes2021_a_cara.py` y `--ojos-color` explicito (corregido: Ronaldinho `01_brown`,
  Maldini `09_green` ojos verdes, Forlan `07_blue` ojos azules; antes se habian puesto
  marrones por error); los tres `p6m validate --profile full` PASS y previas en
  `tmp/pes2020_dp5/{ronaldinho,maldini,forlan}_mod/<id>_vistas.png` (Ronaldinho con
  coleta y cara limpia, Maldini pelo corto, Forlan pelo claro de 2009).
  - Ronaldinho G. (CPK `134845` -> PES 6 `1044`): 5 149 v / 7 975 tri, 11 591 168 B,
    SHA-256 `d52b17af...` (regenerado con `eye_new.fmdl` de PES 2020); instalado en
    `assets/heads/1044.p6m`. Incluye su `oral.fmdl` oficial y `oral_bsm.ftex` comun
    (identico en ambos dt00). El `dt00_x64.cpk` de la raiz
    `/storage/emulated/0/dt00_x64.cpk` (421 935 528 B, 989 entradas, SHA-256
    `f3716827...`) es el de PES 2021 que viene dentro de
    `Post-Processing_Editor_v1.0_FL27.rar` (ese rar solo trae ese dt00 y el modulo Lua
    de postprocesado: grano/dureza/color; no trae caras ni dientes). El dt00 adjunto de
    134 MB (556 entradas, SHA-256 `8028fcf8...`) es el de PES 2020 y no trae caras de
    jugador. Se anadio soporte CRILAYLA a `pes2021_cpk.py`/`pes2021_a_cara.py` y se
    regeneraron las 4 caras PES 2020 con el dt00 de PES 2021; solo cambia
    `eye_new.fmdl`, mientras `mouth.fmdl`, `oral_bsm.ftex`, `cm_eyes0_*` y
    `eye_color_sub_*` son identicos. El Data Pack 5.00 no trae textura oral propia.
    Verificacion exacta del modelo (sin heuristica): `face.fpk` solo contiene
    `face_diff.bin`, `face_high.fmdl`, `hair_high.fmdl` y `oral.fmdl`; `face_high`
    (7 mallas: piel/eyeline/collar_ao/occlusion/pestanas) y `hair_high` (4 mallas:
    cuero/pelo/hair_transfer/head_shell) no tienen dientes ni accesorio alternativo.
    `oral.fmdl` es 1 malla `MESH_oral` (325 v / 530 tri, `fox_oral_teeth_mat`) con 8
    componentes: 140 v con peso `sk_head` (136 puros + 4 mixtos `sk_head`/`skf_lip_s_l|r`)
    y 185 v con `skf_jaw` (177 puros + 8 mixtos `skf_jaw` con `skf_lip_s_l|r` o
    `skf_cheek_s_l|r`); ningun vertice mezcla `sk_head` con `skf_jaw` y los pesos uint8
    suman 255 (todos de 1 o 2 huesos).
    `1044.p6m` conserva los 325 v / 530 tri en `boca`; la expresion de la tarjeta no es
    una malla/accesorio del FPK,
    por lo que no se deforma el modelo a mano. En PES 2021 el editor interno tampoco
    tiene un ajuste independiente de dentadura: el detalle va integrado en el modelo
    facial (base de leyenda o mod de PC), sin parametro/accesorio extra que aplicar.
    Comprobado con PES 2021 Data Pack 2.0 (`Data Packs 1.00_7.00 PES21PC/
    dt80_200E_x64.cpk`, carpeta `face/real/134845`): su `face.fpk` es identico byte a
    byte al de PES 2020 DP5 (SHA-256 `36cd24c5...`, mismos `face_diff.bin`,
    `face_high.fmdl`, `hair_high.fmdl` y `oral.fmdl`); solo los FTEX van recomprimidos.
    Por tanto el modelo oficial de Ronaldinho (y sus dientes) es el mismo en 2020 y 2021.
    El otro Ronaldinho de PES 2021 (AC Milan, 28 anos, 28.09.2008, ID `141591`) esta en
    `dt80_400E_x64.cpk` (DP 4.0): su `face.fpk` (371 232 B) tiene `face_high.fmdl`
    (137 799 B) y `hair_high.fmdl` (213 697 B) distintos (cara/pelo de Milan), pero su
    `oral.fmdl` (18 447 B, SHA-256 `fcbec3fc...`) tiene las mismas posiciones y UVs que
    el de Barcelona (`hashP b681bc10...`, `hashU 7a765e49...`, distancia maxima 0.0,
    mismo bbox): la geometria de dientes es identica; solo cambia metadatos del fichero.
    Comprobado que la conversion no altera
    la posicion relativa entre dentaduras: en el `oral.fmdl` origen la superior
    (`sk_head`, comp. 105 v) ya llega a z=0.16889 y la inferior (`skf_jaw`, comp. 103 v)
    a z=0.16490 (0.00399 de saliente); en `1044.p6m` los componentes son 105 v con
    x_max=647.26 y 103 v con x_max=623.63, mismos 8 componentes y 325 v / 530 tri, con
    la misma transformacion rigida para todos los vertices.
  - **Re-verificacion directa del original PES 2021 (20/12/2026):** extraidos de nuevo
    `dt80_200E_x64.cpk` (DP2, `face/real/134845`) y `dt80_400E_x64.cpk` (DP4,
    `face/real/141591`) del RAR oficial de Data Packs: `face.fpk` de 134845 =
    `36cd24c5...` (341 424 B), identico byte a byte al de PES 2020 DP5
    (`dt80_500E_x64.cpk`, mismo SHA); contiene 4 ficheros `face_diff.bin`,
    `face_high.fmdl` (`1bcd81e6...`, 137 735 B), `hair_high.fmdl` (`257789c5...`,
    183 953 B) y `oral.fmdl` (`6998e894...`, 18 447 B). En PES 2021 no hay `.model`:
    los dientes son un FMDL aparte dentro del mismo `face.fpk`, con jerarquia local de
    6 huesos (todos sin padre en el FMDL): `sk_head`, `skf_jaw`, `skf_cheek_s_l/r` y
    `skf_lip_s_l/r`; `face_high`/`hair_high` no tienen material `fox_oral_teeth_mat` ni
    geometria de dientes. El FMDL no trae morph targets: la sobremordida esta en las
    posiciones de reposo (vertice `sk_head` z=0.168891 vs `skf_jaw` z=0.164910;
    0.003981 crudos = 28.00 u de cara, en `1044.p6m` x 647.27 vs 623.63) y los pesos
    deciden que vertices siguen a `skf_jaw` al animar la mandibula. `oral.fmdl` de
    141591 (SHA `fcbec3fc...`) tiene P/U/I y matriz de pesos identicos byte a byte a
    134845 (hashes `b681bc10...`/`7a765e49...`/`a8cfdf59...` y `7415f738...`); solo
    cambian metadatos. `1044.p6m` instalado coincide en geometria, indices, morphs y
    6 texturas con la conversion de PES 2020 DP5 + `eye_new.fmdl` de PES 2021 (solo
    difiere el campo `source` del contenedor); frente a PES 2021 DP2 la geometria es
    identica y solo cambian las texturas recomprimidas de piel (max 2) y pelo (max 36),
    no las de boca/ojos/pestanas.
  - **Ajuste de dientes de Ronaldinho como la tarjeta (20/12/2026):** en el render de
    `1044.p6m` los dientes superiores no llegaban al labio inferior y se veian las dos
    filas; la tarjeta muestra los superiores hasta el labio y los inferiores tapados.
    Se anade `--bajar-dientes-superiores U` y `--bajar-dientes-inferiores U` (unidades de
    cara del juego/P6M, + hacia abajo) en `fmdl_cabeza.py` y se propagan a
    `pes2021_a_p6m.py`/`pes2021_a_cara.py`: identifican los componentes conexos del
    `oral.fmdl` con peso medio `sk_head`>0.5 (el de mayor x delantera: 105 v, indices
    4250..4354 en el pack) y `skf_jaw`>0.5 (4 componentes: 175 v, indices 4185..4504), y
    trasladan sus posiciones en Y de cara; no tocan UV, normales, texturas ni morphs.
    **El convertidor aplica por defecto el preset oficial de Ronaldinho** (30 u en los
    superiores y 10 u en los inferiores) reconocido por SHA-256 exacto de
    `face_high.fmdl` + `oral.fmdl`:
    134845 (`1bcd81e6...` + `6998e894...`, identico en PES 2020 DP5 y PES 2021 DP2) y
    141591 Milan (`5dc3d1b1...` + `fcbec3fc...`, PES 2021 DP4); el resto de caras queda
    en 0 u. Los flags `--bajar-dientes-superiores/inferiores` siguen permitiendo
    sobrescribir el preset (0 lo desactiva). Generado sin flags con el mod PES 2020 DP5 +
    `eye_new.fmdl` PES 2021: `1044.p6m` 5 149 v / 7 975 tri, 11 591 168 B, SHA-256
    `01d59def...`, `p6m validate --profile full` PASS (0 avisos); respecto al original
    solo mueven +30 u los 105 v superiores y +10 u los 175 v inferiores (delta
    `(0,+Y,0)`); los inferiores quedan tapados por el labio inferior, apenas visibles.
    Instalado en `/storage/emulated/0/PES6Recomp/assets/heads/1044.p6m`.
  - P. Maldini (CPK `134843` -> PES 6 `2545`): 5 727 v / 8 728 tri, 11 627 520 B,
    SHA-256 `aca0a793...` (regenerado con PES 2020); instalado en `assets/heads/2545.p6m`.
  - D. Forlan (CPK `3497` -> PES 6 `1183`): 13 117 v / 21 429 tri, 12 132 720 B,
    SHA-256 `4ca5cb41...` (regenerado con PES 2020); instalado en `assets/heads/1183.p6m`.
- **Diferencia solo PES 2020 en el convertidor:** `fmdl_cabeza.py --pes2020` omite
  `fox_head_shell_mat` y `fox_hair_decal_mat` (capa de cara/mechones del pelo PES 2020);
  `pes2021_a_p6m.py` lo activa solo si el FTEX de piel es BC7 troceado
  (`ftex_png.es_bc7_troceado`, caras oficiales PES 2020: Maradona, Ronaldinho, Maldini,
  Forlan), no para PES 2021 (Falcao conserva su head_shell). `ftex_png.decodifica_bc7`
  acepta cadenas BC7 troceadas que terminan antes de 32x32 (64x64 o 4x4) buscando los
  niveles cuyo tamano suma el flujo (p. ej. Maldini `face_bsm_alp` 23 flujos).

## Normales autoradas del FMDL en caras y pelo P6M (19/12/2026)

- **Dato real:** el FMDL guarda normales por vértice en el atributo `use=2` (`dt=6`, half4 xyz;
  w=1; p. ej. cara de Valderrama 1 788 v con longitud 0.9997). `fmdl_face._fmdl(..., True)` /
  `fmdl_normales()` y `fmdl_pelo.fmdl(..., con_normales=True)` las leen; no se recalculan desde
  triángulos. Se retiró el parche `unlit` (`MATL.flags bit0`) de la cara y no se aplica al pelo:
  el GE y el visor vuelven a iluminar y sombrear como a las caras PSP.
- **Transformación exacta:** crudo `(x,y,z)` (sin permutar: `transforma()` y `a_cuerpo()` intercambian X/Z dos veces;
  corregido el 21/12/2026) con
  inversa traspuesta de `diag(sxz/16, sy, -sxz/16)`, normalización y giro rígido de cabeceo;
  después `p6m_a_runtime.py` aplica la reflexión cuerpo->cara `(-z,-y,x)`. En `recorta()` las
  normales nuevas se interpolan con el mismo factor `al` de posición/UV. En la deformación no
  rígida `alinea_cuello_al_aro` solo los triángulos tocados usan la normal geométrica exacta de
  la malla final (el resto conserva la autorada); la solapa oculta copia la normal del borde de
  piel. El soldado en `p6m_a_runtime.py` solo une duplicados exactos de posición+UV+normal (sin
  promediar normales): 103 v soldados en 1475 y 112 en 3915.
- **Pruebas:** `tmp/test_norm/1475.p6m` 6 924 v / 9 917 tri / 10 910 656 B y
  `tmp/test_norm/3915.p6m` 6 467 v / 10 419 tri / 11 683 552 B, ambos `p6m validate --profile
  full` PASS 0 avisos (flags de material 0, normales unitarias); carga host PASS y
  `fmdl_pelo.py` con normales autoradas PASS (warning de 2 112 triángulos degenerados de
  tarjetas de plantilla del FMDL). Los assets instalados deben regenerarse con
  `pes2021_a_cara.py`; no hay cambios de luces en el GE.

## Tono de piel PES 6 en el convertidor (20/12/2026)

**Retirado (22/12/2026):** la máscara HSV y los tonos por k-means eran una heurística. Se quitaron la opción del menú, `--piel-tono` y `tono_piel.py`; la piel conserva el color del mod. Lo que sigue es histórico.

- **Herramienta nueva:** `tools/cara/tono_piel.py` (cabecera/`--help`) aplica un tono de piel
  PES 6 a la textura de piel de una cara PES 2019/2020/2021, tocando **solo los texeles de
  piel**: pelo, ojos, cejas, labios, barba y detalles finos conservan su RGB byte a byte
  (donde la máscara de piel vale 0) y el alfa no cambia. Uso directo:
  `tono_piel.py ENTRADA.png SALIDA.png --tono {0,1,2,3} [--mascara MASCARA.png]`.
- **Integración:** `fmdl_cabeza.py`, `pes2021_a_p6m.py` y `pes2021_a_cara.py` aceptan
  `--piel-tono 0..3` (0 blanca, 1 trigueña, 2 morena, 3 negra; sin el flag la textura queda
  como antes). `fmdl_cabeza.py` lo aplica a la textura de piel ya reescalada a 1024 antes de
  embeberla en el P6M; `pes2021_a_cara.py` lo reenvía a `pes2021_a_p6m.py`.
- **Método determinista:** máscara continua en HSV calculada sobre la propia textura
  (similitud de hue circular con la mediana de piel — excluye labios rojos —, saturación
  relativa — excluye blanco/gris de ojos y brillos —, valor relativo — excluye pelo, cejas,
  barba y líneas oscuras). La mediana ponderada RGB de la piel (`peso > 0.5`) se lleva al
  tono elegido con una ganancia por canal; cada texel se multiplica por esa ganancia y se
  mezcla con la máscara suave, conservando el detalle y el sombreado local.
- **Tonos de referencia (mediana RGB de piel):** agrupando con k-means (k=4) las medianas de
  piel de las 1047 texturas de cara 32×64 por defecto de `0_text.afs` de PES 6 PSP, medidas
  con la misma máscara: **0 blanca (192,137,120), 1 trigueña (179,127,101), 2 morena
  (131,91,66), 3 negra (83,61,47)**. En la textura de Ronaldinho 1044 (PES 2020 oficial) la
  mediana de piel es (124,88,68): las ganancias son ×1.548/×1.557/×1.765 para tono 0,
  ×1.444/×1.443/×1.485 para tono 1, ×1.056/×1.034/×0.971 para tono 2 y
  ×0.669/×0.693/×0.691 para tono 3; el tono 2 es casi el propio de la textura PES 2020 de
  Ronaldinho y el tono 1 la aclara al nivel trigueño.
- **Pruebas con datos reales:** `tono_piel.py` sobre el atlas 1024×1024 extraído de
  `1044.p6m` en los cuatro tonos: mediana de piel resultante = objetivo en cada uno y
  269 280 texeles con máscara 0 idénticos byte a byte (con alfa sintético, alfa preservado).
  `pes2021_a_cara.py` con el mod real `mod_134845` y `--piel-tono 1`: 5 149 v / 7 975 tri,
  6 materiales (cara, pelo, boca, ojos, eyeline, pestanas), 6 texturas, 15 morphs,
  11 591 168 B; `p6m validate --profile full` **PASS** (0 fallos, 0 avisos); respecto al
  mismo pack sin tono solo cambia la textura de piel (761 261 px distintos) y las otras 5
  texturas son idénticas. No hay cambios de runtime/APK; solo assets al regenerar.

## Cabezas de `assets/heads` en el editor de jugadores (escena 6) (20/12/2026)

- **Contexto de `edit.ovl`:** el puntero de trabajo `0x09030388` (`edit.ovl` cargado en
  `load_addr + 0x80 = 0x08F1A080`) apunta al contexto `0x090571A8`. En `+0x70` lleva el puntero
  a la copia de `0x7C` bytes del registro `pes6_db_player` del jugador que se edita y en `+0xFA`
  el id `u16` del jugador en la base. La pantalla principal de edición (`0x8F4EF08`, estados
  0x0..0x2C) pasa esa copia a las vistas previas y `0x8F46090` la usa para la conversión de cara.
- **Cara especial → normal en el editor:** `0x8F46090` (estado 0, llamado desde el estado 0x21
  del padre) comprueba `db_player[0x66] & 3 == 1` (cara especial). Si se cumple, calcula un id de
  cara normal con las tablas de `0x9057140`/`0x9057150` y llama a `0x8F3DAE8`: copia los `0x24`
  bytes de aspecto (`db_player + 0x58`) a la ficha del chara **22** (`PES6_SHEETS` equipo 1,
  ranura 0x16), sobreescribe el id de cara (`ficha + 0x28`, bits 5..15) y el tipo de cara
  (`ficha + 0x2A`, bits 0..1) a **2 = normal**; después llama a `0x88D98C8` (chara 22),
  `0x883CDB4` y `0x883F034` para construir/cargar cara normal. Al volver al estado padre,
  `0x8F3E690` vuelve a copiar el aspecto del `db_player` (con la cara especial original) a los
  charas de las ranuras 0..2 y `0x8CEBEF8` recarga la cara especial. Es el ciclo que se observa
  al entrar y salir del editor.
- **Ranuras de vista previa:** `0x8F3F2A8` inicializa tres entradas de `0xC0` bytes en
  `0x90569B8` con los pares de charas `(1,2)`, `(12,13)` y `(3,4)` (`+4` y `+8`). `0x8F3E690`
  actualiza la apariencia del chara `+8` con `0x8CEC2B0`/`0x8CEC458` (copia exacta de los `0x24`
  bytes de `db_player + 0x58` a `ficha + 0x1C`, `0x88D98C8` y `0x8CEBEF8`) y guarda el registro
  en `+0x40`; `0x8F3F7F8` recrea el chara `+4` desde esa copia al salir de un submenú. El chara 22
  es el que usa la conversión de cara especial de `0x8F3DAE8` (su ficha deja de ser equipo 1,
  ranura 1: pasa a equipo 1, ranura 22).
- **Runtime (`runtime/common/faces.c`):** `editor_preview_id()` solo actúa en escena 6 y solo
  para los charas de las ranuras de vista previa `{1,2,3,4,12,13}` y el 22. Mientras la pantalla
  `0x8F4EF08` está activa (`u32[0x090571A0] != 0`, estado de Editar jugador), devuelve directamente
  `u16[ctx+0xFA]` sin mirar la ficha: la vista previa es el jugador editado en todos sus estados,
  aunque el juego esté cargando la cara especial/normal o la ficha aún no se haya copiado. Fuera
  de esa pantalla (otras vistas de Editar que reutilizan las ranuras) exige que los `0x24` bytes
  de aspecto de la ficha (`+0x1C..+0x3F`) coincidan con `db_player+0x58..0x7B` (en el chara 22 se
  ignoran solo `+0x0C..+0x0E`, id/tipo de cara que cambia `0x8F3DAE8`). Si el id tiene cara por
  assets (`faces/` o `assets/heads/<id>.p6m`), `model_render` fija `F.current = id` y marca
  `F.edit` en el trabajo encolado a la cola del GE; `escena_cara_flags()` permite la sustitución
  en escena 6 solo con esa marca. Si el id **no** tiene cara por assets no se usa ninguna cara
  vieja de la ficha: `current` queda `-1` y se ve la cara especial/normal del juego. En una
  cabeza P6M no se espera a que el builder tenga texeles: la malla se dibuja por las piezas de
  la cabeza del modelo. `hide_game_hair()` usa en escena 6 el id de pelo de `obj+0x34` del chara
  de vista previa (el que cargó `0x88D98C8`) en vez de la tabla de `kserv` del partido, y
  `preload_match()` no se dispara al entrar en Editar. Log opcional:
  `[faces] chara N: <id> (Editar) ...` con `PES6_FACE_LOG=1`.
- **Verificación estática:** `cc -std=gnu11 -fsyntax-only` sobre `runtime/common/faces.c` sin
  errores; falta la prueba en el juego (APK de CI / usuario).


## Conversor nativo PES 2019/2020/2021 en el menu (20/12/2026)

- **Menu Datos > Conversion > Caras PES 19/20/21** (`pes6_conv_start(..., skin_tone,
  eye_color)` en `assetconv.c/.h`, pantalla en `launcher.c/.h`): filas de **Tono de piel**
  (Original, 0 blanca, 1 triguena, 2 morena, 3 negra) y **Color de ojos** (00..10,
  `eye_color_sub_XX` de dt00; por defecto 01 marron). Entrada = carpeta de un mod
  descomprimido (o carpeta con subcarpetas-mod); `dt00_x64.cpk` se busca en `PES6_DT00`,
  en la entrada, en Descargas y en `PES6Recomp`. El id de salida (`<id>.p6m`) sale del
  ultimo grupo de digitos del nombre de la carpeta del mod. Requiere `.fpk`/zip ya
  extraido y APK nueva.
- **Implementacion C** (`runtime/common/pes2021face.c`, `pes2021_fmdl.c/h`,
  `pes2021_ftex.c/h`, `pes2021_morphs.h` generado por `tools/cara/morph_tabla_c.py`,
  y `third_party/bcdec/bcdec.h` para BC7): lectura FMDL/FPK/CPK/CRILAYLA, FTEX DXT1/DXT5/
  BC7, face_diff.bin, rig y pesos, corte de Nico, auto-ajuste al aro (misma funcion de
  error y limites; busqueda determinista + refinado), alineacion al aro, solapa interna,
  15 morphs del rig, soldadura de piel y espacio de cara del juego, coloriza_ojos y
  tono_piel. Materiales/texturas/orden y parametros alpha-test iguales al pack Python.
- **Pruebas reales (mod oficial 134845, PES 2020 DP5 y PES 2021 DP2):**
  `tools/pes2021face_test.c --piel 1 --ojos 1` -> P6M FULL **5101 v / 7984 tri / 6
  piezas / 6 materiales / 6 texturas / 15 morphs**, `p6m validate --profile full` PASS
  (0 avisos); `auto-ajuste cuello` down 15.00 sxz 0.917 ox 1.400 oz 6.500, rms
  3.21->2.15 u (max 5.88->3.94 u), `hueco_max 0.0000 u -> PASS`. Textura de piel
  identica pixel a pixel a la del convertidor Python con `--piel-tono 1`; el render del
  visor coincide con la referencia. Frente al pack Python (5149 v / 7975 tri) el soldado
  en float32 deja 5101 v / 7984 tri (diferencias de precision en costuras), ambos PASS y
  misma imagen. `assetconv` host con el mismo mod genera `134845.p6m` y termina `1/1 ok`;
  en modo carpeta padre con `1044/` genera `1044.p6m` PASS. `morph_tabla_c.py --check`
  al dia. Sin probar aun en APK/telefono.

### Cierre de la app al convertir sin dt00 (25/12/2026)

- **Sintoma:** en el telefono se cerraba la app entera al convertir Caras PES 19/20/21
  (p. ej. `Ronaldinho_Barcelona_134845_PES2021_DP2` en Descargas).
- **Causa:** en `pes6_pes2021face_convert_mod` (`runtime/common/pes2021face.c`), `m_skin`
  y `m_lash` se declaraban e inicializaban despues de las primeras salidas `goto done`
  (carga de dt00/FMDL/FTEX); al fallar la carga, el cleanup hacia `free()` de punteros
  indeterminados y abortaba el proceso nativo. En el telefono no habia `dt00_x64.cpk` en
  las rutas buscadas, asi que cualquier conversion caia en ese camino.
- **Arreglo:** declarar `m_skin` y `m_lash` a NULL antes del primer `goto`. Se añade además
  a la pantalla de Conversión la fila **dt00_x64.cpk** con selector de archivos `.cpk` (y al
  pulsar Convertir sin dt00 se abre el selector); el navegador de carpetas también sirve para
  archivos `.cpk`.
- **Prueba:** con ASAN y el mod real 134845 (PES 2021 DP2) sin dt00 -> error
  `falta dt00_x64.cpk...` y salida 1 sin crash; inyectando los datos comunes de PES 2021
  de la cache al harness -> 4969 v / 7769 tri / 6 piezas / 6 mat / 6 tex / 15 morphs,
  `p6m validate --profile full` PASS. Falta APK nueva para el telefono.


## Sin solapa interna y normales corregidas (21/12/2026)

- Se quita la solapa oculta del cuello (C y Python); el aro del cuello del cuerpo PC 996 es el mismo
  de 10 vertices que usa el corte.
- Las normales autoradas tenian X/Z cruzados respecto a los vertices (cara en C: coincidencia media
  con la geometria 0,29 -> 0,95). Hay que reconvertir las caras ya generadas.

## Mirada en los ojos de PES 2021 (21/12/2026)

- El juego mueve la mirada con la matriz UV `obj+0x28` (`0x088E4B3C`), calibrada para su ojo.
- Escala por ojo: densidad UV de la malla P6M (du/dz, dv/dy) / densidad del ojo que carga el
  propio juego para esa cabeza (`eye_ref_measure` en `ge.c`, ajuste lineal en `eye_uv.h`).
  En el primer cuadro de una cabeza todavia no hay medida y se aplica sin escalar.

## Centrado del iris (21/12/2026)

- Conversor C (`centra_iris`) y Python (`fmdl_cabeza.py`): la abertura visible de frente es el
  globo menos lo que tapan piel y eyeline (recorte exacto de poligonos); el centro del iris
  (uv 0.5, 0.5) se lleva al centro de su caja.
