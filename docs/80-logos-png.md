# 80 — Logos propios por PNG (escudos y banderas editables)

El juego dibuja banderas y escudos desde los bancos `.flg` de `0_text.afs`:

| Ranura | Tamaño | Grupos |
|---|---|---|
| 2350 | 64×64 | 115 banderas (`0..114`) + 169 escudos (`115..285`, faltan 283 y 284) + 12 «otros» |
| 2347 | 32×32 | 115 banderas + 171 escudos (`115..285`) + 12 «otros» |

Hasta ahora para cambiarlos había que generar un `.flg` binario con `tools/pech_crests.py` y
sustituir el miembro entero (`mods/<id>/afs/0_text.afs/2350.bin`). Ahora el runtime lee PNGs
directamente.

## Formato editable

```
mods/<id>/logos/<id>.png       (parche activo)
mods/logos/<id>.png            (Original, sin parche activo)
```

- `<id>` es el id de la tabla del juego: **0–114** banderas, **115–285** escudos
  (`115 + id de entrada del grupo 1`). Cualquier PNG RGBA/RGB/paleta/gris de 8 bits, sin
  entrelazar (el decodificador del port, `png.c`). Tamaño 8..1024; lo natural es 64×64
  (también 32/128/256/512 se reducen bien). El PNG de 32×32 del banco 2347 se deriva del mismo
  archivo (o se usa tal cual si mides 32×32).
- **Transparencia:** alfa < 128 → índice 0 transparente; alfa ≥ 128 → opaco.
- **Paleta compartida:** la PSP dibuja banderas y escudos con una sola paleta de 256 colores
  (índice 0 transparente + 255 colores opacos). El runtime junta todas las imágenes finales de
  ambos grupos (las del banco base y los PNG que sustituyen) y las cuantiza juntas por
  histograma RGB de 5 bits + *median cut* (`logos.c`). Las entradas no sustituidas se conservan
  con una diferencia mínima (probado con el banco real: diff máx. 5/255).
- El grupo «otros» (12 logos de competición) no se toca.
- Los PNG **pisan** al banco base. El banco base es el del parche si existe
  `mods/<id>/afs/0_text.afs/{2347,2350}.bin` (p. ej. el de PECH), y si no, el del disco.
- `PES6_LOGOS=0` desactiva la carga (control).

Ejemplo: cambiar solo el escudo del club con id 115 y una bandera:

```
mods/mis-logos/logos/115.png   (64×64)
mods/mis-logos/logos/0.png     (64×64)
```

## "Mis logos" desde el juego original

`tools/logos_extract.py <ISO> <mod dir> [--ids 0,115,120]` exporta los escudos/banderas de la
ISO a `<mod dir>/logos/<id>.png` (64×64, y 32×32 para 283/284 que faltan en el banco de 64) y
crea un `mod.json` mínimo (`"replaces": ["logos"]`) si el directorio es nuevo. Después se
editan los PNG con cualquier editor y se elige el parche en la pantalla Parches (o se deja en
`mods/logos/` para el Original).

## Runtime

- **`runtime/common/logos.c|h`**: `pes6_logos_init(mods_dir, id)`, llamado desde
  `pes6_version_apply` después de `pes6_afs_mods_load`. Lee los PNG de la carpeta `logos/`,
  parsea los `.flg` base (cabecera 0x20, tres grupos, zlib por entrada, paleta PS2 con grupos de
  8 intercambiados), reindexa todos los colores a la paleta nueva, recomprime cada entrada y
  reconstruye el banco. Sin PNGs válidos no hace nada.
- **`runtime/common/afs_mods.c|h`**: `pes6_afs_slot_data(archive, slot, data, len)` sirve los
  bytes en memoria: encima del miembro si caben, o los mueve a un *extent* virtual y reescribe
  su entrada ITOC si el banco creció (mismo mecanismo que los mods de `.afs`).
- CMake escritorio y Android incluyen `logos.c`; `tools/android_build.sh` incluye `logos/` en
  los parches preinstalados.

## Parches (`docs/38`)

- `mod.json`: `"replaces": ["logos"]` (bit `PATCH_LOGOS`).
- Validación (`patch.c`): solo archivos `<0..285>.png`, PNG con IHDR de 8..1024 px.
- ZIP a lo bruto: cualquier miembro bajo un segmento `logos/` (`logos/115.png` o dentro de la
  carpeta raíz del zip) se importa a `logos/`.
- Parches antiguos con solo `version.txt`: detectan `logos/` automáticamente.

## Pruebas

`tools/logos_test.sh` (con `ISO=<ruta>`; por defecto `data/pes6.iso`):

- Extrae los bancos reales 2347/2350 de la ISO y compila `tools/logos_host.c` +
  `logos.c` + `png.c`.
- Crea un mod de prueba con 4 PNG (bandera 0, escudos 115/120 a 64/128 y escudo 283 solo en
  32×32), ejecuta el harness y valida los bancos reconstruidos con `pes6_flg.py`:
  reconstrucción byte a byte, tamaño descomprimido, colores de los overrides y conservación de
  una entrada intacta (diff máx. 5).
- Prueba `tools/logos_extract.py --ids ...` (tamaños y `mod.json`).
- Compila `pes6patch` y verifica importación aceptada de `logos/` (con `mod.json` y zip a lo
  bruto) y rechazo de `115.bmp` / `999.png`.

Resultado: **PASS**.

Pendiente: prueba visual en el juego/dispositivo (Select Team, Strip Selection y marcador).
