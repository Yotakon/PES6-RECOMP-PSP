# 55 — Menú Datos > Conversión (15/12/2026)

Las conversiones del port se unificaron en una sola pantalla nativa dentro del menú
previo: **Datos > Conversión** (`runtime/common/launcher.c`, `runtime/common/assetconv.c`).

## Pantalla

- Fila **Conversión**: selector de tipo (`Caras y pelos PC`, `Balones PC`, `Estadios PS2`).
- Fila **Entrada**: abre un navegador de carpetas propio (solo lectura del árbol de
  directorios) y devuelve la carpeta elegida.
- Fila **Salida**: igual, para la carpeta de salida (se crea al convertir).
- Botón **Convertir**: inicia el trabajo; mientras corre, la pantalla dibuja la barra
  de progreso (`procesados/total`, porcentaje y fallos) y un mensaje con el último
  archivo/estadio. El trabajo avanza por pasos en el bucle del menú (`assetconv.c`), sin
  bloquear la interfaz.

## Trabajos

- **Caras y pelos PC** (`PES6_CONV_PCFACE`): recorre la entrada, convierte cada `.bin`
  a `.mesh`/`.morf`/`.png` en la salida con la misma ruta relativa y copia los `map.txt`
  cambiando `.bin` por `.mesh` cuando corresponde.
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
