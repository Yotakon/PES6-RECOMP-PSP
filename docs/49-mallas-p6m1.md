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
