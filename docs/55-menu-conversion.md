# 55 — Menú Datos > Conversión (15/12/2026)

Las conversiones del port se unificaron en una sola pantalla nativa dentro del menú
previo: **Datos > Conversión** (`runtime/common/launcher.c`, `runtime/common/assetconv.c`).

## Pantalla

- Fila **Conversión**: selector de tipo (`Caras y pelos PC`, `Balones PC`, `Caras PES 19/20/21`).
  Con **Caras PES 19/20/21** aparecen las filas **dt00_x64.cpk** (archivo de datos comunes de
  PES 2021, elegido con el navegador de archivos `.cpk`; se rellena solo si está en `PES6_DT00`,
  la entrada, Descargas, `PES6Recomp` o la raíz) y **Color de ojos** (00..10, iris de
  `eye_color_sub_XX` de dt00; por defecto 01 marrón). El resto de tipos mantiene las
  cuatro filas de siempre.
- Fila **Entrada**: abre un navegador de carpetas propio (solo lectura del árbol de
  directorios) y devuelve la carpeta elegida.
- Fila **Salida**: igual, para la carpeta de salida (se crea al convertir).
- Botón **Convertir**: inicia el trabajo; si es Caras PES 19/20/21 y no hay `dt00_x64.cpk`,
  avisa y abre el selector de archivos `.cpk` en Descargas. Mientras corre, la pantalla dibuja
  la barra de progreso (`procesados/total`, porcentaje y fallos) y un mensaje con el último
  archivo/estadio. El trabajo avanza por pasos en el bucle del menú (`assetconv.c`), sin
  bloquear la interfaz.

## Trabajos

- **Caras y pelos PC** (`PES6_CONV_PCFACE`): recorre la entrada, convierte cada `.bin`
  a `.mesh`/`.morf`/`.png` en la salida con la misma ruta relativa y copia los `map.txt`
  cambiando `.bin` por `.mesh` cuando corresponde.
- **Caras PES 2019/2020/2021** (`PES6_CONV_PES2021`): conversor nativo en C
  (`runtime/common/pes2021face.c`, `pes2021_fmdl.c`, `pes2021_ftex.c`;
  `third_party/bcdec/bcdec.h` para BC7) del flujo `tools/cara/pes2021_a_cara.py`
  por defecto: FMDL de cara/pelo/boca/ojos, FTEX DXT1/DXT5/BC7, corte de Nico,
  auto-ajuste al aro del cuello, morphs del rig (15 gestos), soldadura
  de piel y color de iris (`eye_color_sub_XX`). La piel conserva el color del mod. La entrada es la carpeta de un
  mod descomprimido (`face_high.fmdl`, `hair_high.fmdl`, `oral.fmdl`, `face_diff.bin`,
  `sourceimages/*.ftex`) o una carpeta con subcarpetas-mod. `dt00_x64.cpk` se elige en la fila
  **dt00_x64.cpk** (o se busca en `PES6_DT00`, en la entrada, en Descargas, en `PES6Recomp` y
  en la raíz si la fila está vacía; de él salen `eye_new.fmdl`, `mouth.fmdl`, `oral_bsm.ftex`,
  `face_eyelash_alp.ftex`, `cm_eyes0_def_bsm.ftex` y `eye_color_sub_*`). El nombre del mod
  (o subcarpeta) debe llevar el **id de jugador de
  PES 6** (p. ej. carpeta `1044` -> `<salida>/1044.p6m`). Requiere extraer antes el
  `.fpk`/zip del mod; no se lee `face.fpk` directamente. Prueba host:
  `tools/pes2021face_test.c` (`--help`) sobre el mod oficial 134845 ->
  `p6m validate --profile full` PASS; `docs/49` §conversor nativo.
  Salida compatible: `assets/heads/<id>.p6m`.
- **Balones PC** (`PES6_CONV_PCBALL`): igual con `.bin` de modelos de balón; los `.bin`
  que no son de PC se omiten.
- **Estadios PS2** (`PES6_CONV_PS2STAD`): busca en la entrada un `0_text.afs` de PS2 o
  una ISO de PS2 (`0_TEXT.AFS`) y convierte los 36 estadios (variante día despejado) a
  formato PSP. Usa la tabla de grupos de `SLES_543.62` (`0x398F00 & 0xFFFF`), el público
  y las vallas del mismo grupo, y la plantilla nativa 9583 leída de la ISO de PSP
  (`PES6_DISC_ISO`, que el host Android exporta antes del menú). La salida es
  `<salida>/stadiums/PS2 NN Nombre/1_day_fine/stad1_main.bin` (o directamente si la
  carpeta de salida ya se llama `stadiums`).

## Nou Camp (Catalonia Stadium) de prueba

Para la prueba se convirtio desde la ISO/`0_text.afs` de PS2 (entrada modelo 7609,
grupo 7601, vallas 7611): 303 104 B, 21 ranuras, 0 degenerados/NaN/indices fuera;
triangulos, cajas y areas verificados contra la entrada PS2 7609. Despues se retiro el
archivo convertido de `mods/stadiums/`: ahora el port carga `PS2 02 Catalonia Stadium`
directamente de la ISO PS2 (ver `docs/54`).
