# 51 — Texturas de PS2 (S_TEXT.AFS / E_TEXT.AFS): packs TXS

Cómo sacar a PNG las imágenes de los menús del disco de PS2 sin usar Game Graphic Studio ni
volcar texturas en el emulador. Herramienta: `tools/pes2_tex.py`.

## El AFS y el pack

`S_TEXT.AFS` (PS2, PES 6 Spain: 24 770 560 B, LBA 224414) es un AFS normal —`"AFS\0"`, contador
**little-endian**, pares `(offset, tamaño)`— con **421 entradas**. Cada entrada es un pack **TXS**
(lo mismo que leen GGS y DKZ Studio; formato documentado en `lazanet/PES6-AFS-Tools`, GPLv3):

```
0x00  u32 magic, u32 largo (desde 0x20)
0x20  u32 n, u32 0x10 (separador), u32 poslist
0x30  u32 nombresPos[n]   nombre: 16 caracteres en 0x20 + nombresPos[i]
      u32 ficheros[n]     cabecera del fichero i en 0x20 + ficheros[i]
```

Cada fichero lleva 3 `u32` (total, comprimido, ?) y su **zlib en +0x20**. Al descomprimir sale una
imagen con la firma `94 72 85 29` y una cabecera de **0x80 bytes**:

| offset | qué |
|---|---|
| `+0x08` | largo total de la imagen (cabecera + paleta + texels) |
| `+0x12` (u16) | **ancho** |
| `+0x14` (u16) | **alto** |
| `+0x80` | **paleta**: siempre 256 entradas de 4 B (1 KB), también en las de 4 bits (usan uno de sus 16 bloques, CSA) |
| `+0x480` | **texels**: `total − 0x80 − 1024`; si son `w·h` es 8 bits (PSMT8), si `w·h/2` es 4 bits (PSMT4) |

Los texels van **swizzled** como los sube la GS. Se deshacen con las funciones de Sparky (nota
«Texture Swizzling» de PS2Linux, a partir del código de Victor Suba): para 8 bits

```
block  = (y & ~0xF)·w + (x & ~0xF)·2
swap   = (((y+2) >> 2) & 1)·4
posY   = ((((y & ~3) >> 1) + (y & 1))) & 7
column = posY·w·2 + ((x + swap) & 7)·4
byte   = ((y >> 1) & 1) + ((x >> 2) & 2)
texel  = swizzled[block + column + byte]
```

y para 4 bits, con páginas de 128×128, `block = ((x&~0x1F)>>1)·h + (y&~0xF)·2`, `byte = (x>>3)&3`
y el nibble `(y>>1)&1`. La paleta es **CSM1** (el índice cambia los bits 3 y 4 entre sí) y el alfa
`0x80` del GS es **opaco**.

## Uso

```
tools/pes2_tex.py list build/ps2/s_text.afs 298          # 52 widgets con nombre
tools/pes2_tex.py png  build/ps2/s_text.afs 298 34 ml_my11.png
tools/pes2_tex.py all  build/ps2/s_text.afs 298 salida/   # 48 de 52 salen; el resto son mallas
```

`--no-csm1` y `--flip` para los casos raros. En la entrada **298** (menú principal de la ML) salen
`ml_mainmenu01..03`, `ml_analysis_field`, `ml_my11`, `ml_training` y los escudos `emb_ml_*`; los
cuatro que no salen (`ml_parameter00`, entre ellos) no son imágenes: sus cabeceras no cuadran con
`0x80 + 1024 + texels`, son mallas 3D del menú.

Mapa del AFS (comunidad): 0001–0006 textos de menús, 0007 emblemas, 0008 logos, 0009 botas,
0015–0016 iconos, 0018–0124 minikits, 0128 símbolos de alineación, **0151 flechas de condición y
símbolos**, 0152–0153 fondos, 0285 análisis, 0298 menú principal/ML, 0356 menú principal, 0387
«PRESS START».

## El mismo banco en la PSP (13/12/2026)

El `s_text.afs` de **PES 6 PSP** (26 443 776 B, 396 entradas) es el mismo banco: AFS con
**directorio en slots de 32 KB** (pares `(sector, unidades)`, entradas cada 0x800) y entradas que
también son packs **TXS** con los mismos nombres (`common_wind`, `ml_mainmenu01..03`, `ml_my11`,
`ml_training`… y la **298** con 50 widgets, todos listables). `tools/pes2_tex.py` ya lee ese AFS.

La cabecera de la imagen **no es la del PS2**: los texels y la paleta empiezan donde dicen dos `u16`
en `+0x10` y `+0x12`, el ancho y el alto en `+0x14` y `+0x16`, y el tamaño cuadra (128×128 de 8 bits,
256×512 de 4 bits…). Falta dar con la **paleta** (16 colores de 4 B) y con el orden de los índices:
con lo probado hasta ahora salen en negro, así que el paso siguiente es leer una de esas paletas byte
a byte y compararla con la imagen que el juego dibuja (o con el volcado del GE, `PES6_TEX_DUMP`).

## Dónde está un decodificador (búsqueda del 13/12/2026)

- **`moth1995/PES_WE_11_14_OF_Editor`** (Python, GitHub): editor del archivo de opciones de PES/WE
  2011–2014 para PS2, PSP y 3DS, **con las configuraciones por juego** (`config/PSP/PES 2011 PSP.yaml`
  trae el mapa del OF: bloques, tamaños, plantillas). Su `editor/emblems.py` confirma cómo trata las
  imágenes PES: **indexadas, 4 bits (16 colores) y 8 bits (256)**, con paleta aparte — lo mismo que
  venimos viendo en las T4. No decodifica los widgets del `s_text`, pero es la referencia abierta más
  cercana y sirve para las caras y los escudos.
- **GGS (Game Graphic Studio) y DKZ Studio**: los que la comunidad usa de verdad para estas texturas
  (cierran el círculo con «interlace PS2/PSP/BGR+I»), pero son cerrados. El «Face viewer tool» de
  canapozzo88 hace lo mismo con las caras PSP.
- **El decodificador que ya tenemos:** el propio port. `runtime/common/ge.c` implementa el camino de
  texturas del GE de PSP entero (T4/T8, `bufw`, swizzle, CLUT) y el juego lo usa a diario; con
  `PES6_TEX_DUMP` vuelca a PAM exactamente lo que sube. Para fijar la paleta de los widgets del
  `s_text` de PSP, lo más corto es volcar una de esas imágenes desde el menú de la ML y compararla con
  lo que saca `tools/pes2_tex.py` (que ya lista los 50 widgets y acierta tamaños).

**Resuelto a medias y con el GE como referencia (13/12/2026).** Las cabeceras de los widgets del
`s_text` de PSP traen los texels en `+0x10` y la **paleta en `+0x12`** (aquí `0x440` y `0x40`), con
el tamaño en `+0x14/+0x16` (128×128). La paleta que funciona es de **16 colores en RGBA5551**
(32 B); leída como RGBA de 32 bits sale todo negro — que es justo lo que pasaba. `tools/pes2_tex.py`
ya decodifica así el widget `lc_icon_c` (PNG con contenido); falta contrastar los colores y el orden
de índices con una captura del juego.

**Los 50 widgets del menú de la ML de PSP salen ya completos (13/12/2026).** En la entrada 298 del
`s_text.afs` de PES 6 PSP, `tools/pes2_tex.py all` escribe los 50 PNG: `ml_mainmenu01..03`,
`ml_analysis_field`, `ml_my11`, `ml_training` y **`ml_parameter00`** (el más grande, 18 KB de PNG:
la pantalla de parámetros/desarrollo), más los escudos `emb_ml_*`. Son las texturas del propio juego
PSP que necesita la pantalla de experiencia, sin volcar nada en el emulador.
