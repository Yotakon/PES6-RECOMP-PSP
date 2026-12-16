# 54 — Estadios de PES 6 PS2 leídos de forma nativa (15/12/2026)

El port lee el formato de estadio de PS2 (paquete de 5 bloques con texturas PS2 y
modelos VIF) y lo convierte **en memoria** a una entrada de estadio de PSP
(`stad1_main.bin`), para que el juego lo dibuje con su motor de siempre. No hay
que convertir archivos con herramientas externas.

## Formato PS2 (comprobado con el `0_text.afs` de PS2 y su copia en el de PSP)

- Entrada del grupo de 11: `base = 6941 + 11*k` (PS2) = `9053 + 11*k` (PSP).
  `base+8` es el paquete del modelo (`6949 + 11k` / `9061 + 11k`), `base+0..7` el
  público (este en +0..3 y oeste/sur/norte en +4..7 por nivel) y `base+10` las
  vallas publicitarias.
- Paquete del modelo: cabecera `00 06 00 00`, contenedor `{5, 8, offsets[5]}`;
  bloques 0..3 con `00 06 01 00` + zlib, bloque 4 crudo. Cada bloque es un
  contenedor `{n, 8, offsets[n]}`: bloque 0/1 texturas (`94 72 85 29`), bloque 2
  los 15 modelos (ranuras 1,4,5,6,8..13,22..26), bloque 3 datos (última ranura:
  blob de clima de 416 B) y bloque 4 el resto.
- Texturas PS2: 8 bits (`cabecera 0x80 + paleta 256 RGBA + w*h` lineales, alpha
  0x80 = opaco y permutación de paleta en grupos de 32) o 4 bits (`cabecera 0x40 +
  paleta 16 RGBA + w*h/2` nibbles lineales).
- Modelos PS2: misma cabecera `03 00 FF FF` que los cuerpos, pero los trozos son
  VIF de estadio: `V3-32` posición (`/16` = unidades PSP), `V3-16` normal, `V2-16`
  UV (`0x8000 + u/v`), `V4-8` luz por trozo (media x2) y `V4-16` índices con ADC
  (bit 15 = no cierra triángulo; la tira sigue). El giro visible es el de la
  paridad de la tira de PS2; en campo (ranuras 1,4,5,6) se usa el giro del suelo.

## Implementación

- `runtime/common/ps2stad.c/h`: lector y conversor C nativo, portado de las
  herramientas de la rama `pes6-kitserver` (`estadio_vif.py`, `estadio_gpu.py`,
  `estadio_tex.py`, `estadio_armar.py`).
  - Modelos VIF -> trozos PSP (`VERTEXTYPE 0x019E`, lista de comandos GPU,
    tiras, subdivisión del campo `4@330` y capa `5@1400`, triangulación con ADC,
    giro, luz por trozo, `+0x64 = 0x60`).
  - Texturas PS2 8/4 bits -> PSP 4 bits (paleta de 16 colores por mediana,
    cuantización sin dithering, mipmaps en 64x64, swizzle 16x8).
  - Usa la plantilla nativa **9583** (bloques 3/4, red y texturas conservadas),
    remapea ids PS2 que chocan con texturas de la plantilla, poda las que no usa
    ningún modelo y sustituye el blob de clima de 416 B.
- `runtime/common/stadiums.c`:
  - Acepta `mods/stadiums/<nombre>/stad1_main.bin` (o `1_day_fine/`) en formato
    PSP **o PS2**; si es PS2 lo detecta y lo convierte al servir.
  - Añade al selector los 8 estadios de PS2 que ya trae el `0_text.afs` de PSP
    (`PS2 28 Kanji Dome` … `PS2 35 Ayase-Nakano Stadium`, entradas 9061+11k, día
    despejado), con público y vallas de su grupo y presupuesto de memoria
    (1 235 000 B descomprimidos, 360 000 B de archivo).
- `tools/ps2/ps2stad.c`: herramienta CLI (`--help`) para convertir/probar una
  entrada de `0_text.afs` (PSP o PS2) con plantilla y opciones `--publico`,
  `--vallas`, `--max-archivo`, `--max-memoria`.

## Pruebas hechas (15/12/2026)

Sobre `~/pes6data/psp_0_text.afs`, `~/pes6data/ps2_0_text.afs` (y la ISO del
teléfono: `Pro Evolution Soccer 6 (Spain).iso`, misma release):

- `ps2stad ... 9061 ... 9583 --publico ... 9053 2,2,2,1 --vallas ... 9063`:
  salida de 311 296 B, 1 228 272 B descomprimidos, 0,28 s.
- La misma conversión desde la entrada PS2 directa 6949 da un archivo idéntico
  byte a byte al de la copia PSP 9061.
- Verificación con las herramientas de referencia (`estadio_verificar_ps2.py`,
  `estadio_validar.py`): las 22 ranuras coinciden en triángulos, caja, área y
  giro; 0 degenerados, 0 NaN, 0 índices fuera. Tamaños de los 15 modelos y de
  los bloques 0/1/2/3 idénticos a la conversión Python de referencia.

## Pendiente

- (Resuelto) los 36 estadios se leen directamente de la ISO PS2; ver la sección final.
- Clima noche y variantes de lluvia/nieve en el selector (hay archivos PS2 para
  las 6 variantes de cada estadio).
- El cuantizador de texturas C no es PIL FASTOCTREE: las texturas comprimen algo
  peor (mismo tamaño descomprimido) y la fidelidad de color es aproximada.


## Carga directa desde la ISO PS2 (15/12/2026, noche)

- `stadiums.c` busca una fuente de PS2 al arrancar: `PES6_PS2_ISO` (archivo o carpeta) o, por
  defecto, `/storage/emulated/0/ROMs/ps2`; localiza `Pro Evolution Soccer 6 ... .iso` y lee
  `0_TEXT.AFS` de la ISO con `assetconv.c` (`pes6_ps2src_*`), solo en lectura.
- Si hay fuente PS2, el selector muestra los **36** estadios (`PS2 00 Club House` …
  `PS2 35 Ayase-Nakano Stadium`); al elegir uno se lee su grupo de la ISO, se convierte en
  memoria con la plantilla 9583 y se sirve como `9583`. No hace falta convertir ni copiar
  `stad1_main.bin` a `mods/stadiums/`.
- La tabla de grupos es `PS2_GROUP[estadio*6]` (día despejado), sacada de `SLES_543.62`
  `0x398F00 & 0xFFFF` (36 × 6 variantes). Comprobado con la ISO real del teléfono:
  `PES6_PS2_ISO`/carpeta `/storage/emulated/0/ROMs/ps2` → 35/36 estadios convierten dentro del
  presupuesto (falla `PS2 27 Nangsoh Stadium` por memoria); Nou Camp (`PS2 02 Catalonia
  Stadium`) sale idéntico al convertido a mano (SHA-256 `2288e74c...`).
- Si no hay ISO/AFS de PS2, se mantiene el respaldo de los 8 estadios PS2 que trae el
  `0_text.afs` de PSP.


## Nota (15/12/2026, noche): eliminada la conversion a PSP

- El runtime ya no convierte estadios PS2 a `stad1_main.bin` de PSP: se eliminaron
  `runtime/common/ps2stad.c|h`, `tools/ps2/ps2stad.c`, la opcion `Estadios PS2` del menu
  `Datos > Conversion` y el lector ISO/AFS de PS2 de `assetconv.c`.
- Los estadios se importan offline con `tools/ps2/p6_import.py` a packs `P6PAK` en `assets/`
  y el GE los dibuja de forma nativa (`p6mesh.c`, `docs/58-escena-nativa.md`). El selector
  muestra solo los estadios nativos presentes en `assets` (mas los mods PSP de `mods/stadiums`).
- `stadiums.c` ya no lee `PES6_PS2_ISO` ni la ISO de PS2 en tiempo de ejecucion.
