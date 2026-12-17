# 65 — Carga directa del estadio de PSP (16/12/2026)

Sustituye la escena nativa P6PAK en la GE (que superponía las mallas P6M2 al estadio
base de PSP y ocultaba sus primitivas `VTYPE 0x19E`) por la **carga directa del estadio
convertido**: el motor del juego lee un `stad1_main.bin` de PSP y lo dibuja con su
renderer normal, sin ocultar nada.

## Dónde carga el juego el estadio base

Investigación de `Yotakon/PES-PSP`, rama `pes6-kitserver`, `docs/estadios.md`:

- `0x08854404` elige la entrada del estadio: `tabla[2 * byte[0x089F5F78] + noche]`, con
  `tabla = 0x089B1754 = {9581, 9582, 9583, 9584}`. El resultado se guarda en `0x089FFAE8`
  y lo devuelve `0x088543DC`.
- Tres cargadores (`0x08838354`, `0x08838668`, `0x0883878C`) llaman a `0x0882A970`
  (callback `0x08838BB4`).
- En la escena 4 el juego lee las entradas 52-56 de `0_text.afs`; la **55** es un paquete
  de 835 584 B con copias de 9581-9584, 9024, 9025 y 9051. Si la 55 es inválida (ceros),
  el juego descarta el paquete y lee la **9583 suelta** del AFS. Ese es el mecanismo que ya
  usan los mods PSP de `stadiums.c`.
- Un estadio convertido se sirve como entrada 9583 suelta (con la 55 a ceros y la tabla
  apuntando a 9583), y el juego lo carga y dibuja directamente.

## Conversión PS2 -> PSP

`tools/ps2/estadio/` es la copia adaptada de las herramientas de `pes6-kitserver`
(`estadio_vif.py`, `estadio_gpu.py`, `estadio_tex.py`, `estadio_psp.py`,
`estadio_armar.py`, `estadio_params.py` y sus auxiliares `pes6_*`).

`tools/ps2/psp_stadium.py`:

```
psp_stadium.py build --ps2-afs 0_text.afs-PS2 --psp-template ULES00476.iso|0_text.afs-PSP \
                     --ko 7609 --output stad1_main.bin
```

- Extrae 9581 y 9583 del `0_text.afs` de PSP (o de la ISO) a una plantilla mínima.
- `--ko` es la entrada del modelo PS2: `tabla_PS2[6*estadio] + 8` (Nou Camp: 7601 + 8 =
  7609).
- Convierte todas las ranuras PS2 ocupadas del bloque 2: campo `4@330`, capa `5@1400`,
  resto de geometría VIF -> listas de GPU PSP, texturas PS2 a 4 bits con swizzle/mipmaps,
  público en las ranuras 14-17, vallas en 21/7, luz horneada por trozo y bloque de clima
  PS2. Quita de la plantilla las gradas PSP 14-17 que se solaparían.
- Presupuesto: <= 1 235 000 B descomprimidos y <= 300 000 B de archivo. Prueba primero con
  vallas y nivel de público 3,3,3,3 -> 0,0,0,0; si no cabe, quita vallas y repite.
- Nou Camp (ko 7609): `publico=2,1,1,1`, vallas, 1 110 512 B descomprimidos, 282 624 B.

`p6_import.py stadiums ... --psp-template FUENTE` embebe el `stad1_main.bin` convertido en
el P6PAK como entrada de tipo `6` (`P6PAK_STAD`) con id
`P6PAK_ID_STAD(estadio, 0) = (6<<24)|(estadio<<8)`.

## Runtime

- `runtime/common/p6pak.h`: tipo `P6PAK_STAD = 6`.
- `runtime/common/assets.h`: `P6PAK_ID_STAD(stadium, variant)`.
- `runtime/common/stadiums.c`: los estadios PS2 del selector se listan si el P6PAK trae
  `P6PAK_ID_STAD(s, 0)`; `serve()` lo lee y lo publica en su ranura virtual; al aplicarlo se
  fuerza la tabla a 9583 y el paquete 55 a ceros (modo 9583 suelta), igual que un mod PSP.
  No se llama a `pes6_p6mesh_select`.
- `runtime/common/ge.c`: eliminado el ocultado de primitivas `VTYPE 0x19E`; el estadio base
  ya no se oculta porque el que carga el motor es el convertido.

## Prueba CI del estadio directo (17/12/2026, run 49950515024)

- `emulador.yml` en `main` (commit `bd1def8`) genero el P6PAK de Nou Camp con
  `p6_import.py stadiums ... --psp-template fork/data/pes6.iso`: **53 entradas** (40 P6TX,
  12 P6M2, 1 P6PAK_STAD de 282 624 B).
- `pes6.log`: `[assets] 1 pack(s), 53 entradas`, `[stadiums] PS2 02 Catalonia Stadium`;
  **sin** lineas `[p6mesh]` (no hay overlay P6M ni ocultado de primitivas) y sin errores.
  Escena 8 a ~22-35 fps en SwiftShader; partido y menus completos sin cierres.
- Capturas `t0180`-`t0360`: el partido carga el estadio convertido directamente (gradas con
  publico, cubierta, vallas, cielo y cesped del modelo PS2), no el estadio base de PSP.
  El pack de `assets/` ya tiene 53 entradas; queda pendiente solo liberar la beta.
