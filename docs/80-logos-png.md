# 80 — Logos propios: `assets/logos.p6pak` (P6PAK) y PNG por mod

El juego dibuja banderas y escudos desde los bancos `.flg` de `0_text.afs`:

| Ranura | Tamaño | Grupos |
|---|---|---|
| 2350 | 64×64 | 115 banderas (`0..114`) + 169 escudos (`115..285`, faltan 283 y 284) + 12 «otros» |
| 2347 | 32×32 | 115 banderas + 171 escudos (`115..285`) + 12 «otros» |

Cada banco es 8bpp indexado con **una paleta compartida entre banderas y escudos**: 256
entradas, índice 0 transparente → **255 colores opacos útiles** (cada banco tiene su propia
paleta). El `.flg` admite alfa por entrada de paleta; este pipeline usa transparencia binaria
(alfa < 128 → índice 0, el resto opaco con alfa 0x80).

## Contenedor propio: `assets/logos.p6pak`

`<raiz>/assets/logos.p6pak` (Android `/storage/emulated/0/PES6Recomp/assets/logos.p6pak`,
fallback `Android/data/com.pes6port/files/assets/`; escritorio
`$PES6_IO_ROOT/assets/logos.p6pak`, por defecto `build/assets/logos.p6pak`). Es un
**P6PAK v1** (`docs/56-formato-p6pak.md`): cabecera `"P6PK"` (version=1, n, reservado) e
índice de `n × 32 B` con CRC32. Lleva **dos entradas `type=5 CREST`** cuyo payload es el
`.flg` completo tal cual:

| id | Banco |
|---|---|
| 2350 | `.flg` 64×64 (banderas + escudos + otros) |
| 2347 | `.flg` 32×32 (banderas + escudos + otros) |

El runtime (`runtime/common/logos.c`) valida cabecera/CRC y aplica ambos bancos con
`pes6_afs_slot_data`; sin PNGs de por medio en el bucle de juego. `PES6_LOGOS=0` lo apaga;
`PES6_LOGOS=<ruta>` fuerza un `.p6pak` o una carpeta de PNGs concreta.

### Cambiar los logos fácilmente

```bash
# Crear el contenedor base desde tu ISO (bancos .flg originales, byte a byte)
python3 tools/logos_pack.py from-iso <ISO> assets/logos.p6pak

# Sacar los 286 logos a PNG editables (64×64; 283/284 salen 32×32)
python3 tools/logos_pack.py unpack assets/logos.p6pak logos_png

# Editar con cualquier editor los PNG que quieras (p. ej. logos_png/115.png)

# Rehacer el contenedor: los PNG presentes sustituyen, el resto conserva la base
python3 tools/logos_pack.py pack logos_png assets/logos.p6pak --base <ISO>

# Inspeccionar entradas y tamaños
python3 tools/logos_pack.py info assets/logos.p6pak
```

- `pack` acepta PNG RGBA/RGB/paleta/gris de 8 bits (sin entrelazar) de cualquier tamaño;
  lo recomendable es 64×64 (los 32×32 se derivan al vuelo; 283/284 solo existen en 32×32).
  `--base` puede ser el `.p6pak` anterior (por defecto si existe el de salida) o la ISO.
- Cada banco se cuantiza junto (banderas + escudos) a la paleta compartida de ≤255 colores
  por corte de mediana sobre histograma RGB de 5 bits; el grupo «otros» (12 logos, paleta
  propia) se conserva intacto de la base. Lo generado no se commitea (datos del juego).
- El contenedor pesa ~296 KB (frente a ~4,7 MB de RGBA sin cuantizar).

## PNG por parche (override opcional)

`mods/<id>/logos/<id>.png` (o `mods/logos/<id>.png` para el Original; id 0–114 banderas,
115–285 escudos) sigue funcionando como capa encima del contenedor/banco base del parche o
del disco: el runtime reconstruye los bancos en memoria y pisa los ids presentes.
`tools/logos_extract.py <ISO> <mod_dir> [--ids ...]` exporta PNGs a un parche y crea un
`mod.json` mínimo (`"replaces": ["logos"]`). Para editar los logos del contenedor global es
mejor `logos_pack.py`; el extractor por mod sirve para parches que quieran sus propios logos.

## Runtime y parches

- **`runtime/common/logos.c|h`**: `pes6_logos_init(mods_dir, id, root)`, llamada en
  `pes6_version_apply` tras `pes6_afs_mods_load`. Lee el contenedor y/o los PNG; si solo hay
  contenedor aplica sus `.flg` exactos (comprobando CRC), si hay PNG reconstruye con la
  paleta compartida (`bank_rebuild`: 5-bit histogram + median cut + zlib). El banco base es
  el contenedor, si no `mods/<id>/afs/0_text.afs/<slot>.bin`, si no el del disco.
- **`runtime/common/afs_mods.c|h`**: `pes6_afs_slot_data(archive, slot, data, len)` sirve
  los bytes en memoria (encima del miembro o en extent virtual reescribiendo el ITOC).
- **Validación de parches** (`patch.c|h`, `docs/38`): `PATCH_LOGOS`/`"replaces":["logos"]`,
  solo `<0..285>.png` PNG 8..1024 px; zip a lo bruto con carpeta `logos/`; `android_build.sh`
  copia `logos/`.
- CMake escritorio/Android incluyen `logos.c`.

## Pruebas

`tools/logos_test.sh` (con `ISO=<ruta>`; por defecto `data/pes6.iso`): PASS.

- Extrae los bancos reales 2347/2350 de la ISO y compila `tools/logos_host.c` + `logos.c` +
  `png.c` con stubs de disco.
- Mod PNG: 4 overrides (bandera 0, escudos 115/120 a 64/128, escudo 283 solo 32×32); valida
  bancos reconstruidos con `pes6_flg.py` (reconstrucción byte a byte, tamaños, overrides
  exactos, entrada intacta diff máx. 5).
- Contenedor: `from-iso` produce bancos idénticos a la ISO (`cmp`); `unpack`/`pack` con los
  PNG de prueba; el harness aplica el P6PAK solo y los overrides salen exactos; un CRC
  alterado se rechaza (`bad CRC`).
- `tools/logos_extract.py --ids ...` (tamaños y `mod.json`).
- `pes6patch` acepta `logos/` con `mod.json` y zip a lo bruto y rechaza `115.bmp`/`999.png`.

Editor: PES Logo Maker (repo `PES-LOGO-MAKER`, pestaña **Logos P6PAK**, commit `875e2da`)
abre `logos.p6pak`, muestra la rejilla de banderas/escudos, sustituye un logo con `LogoRenderer`
(64×64, transparencia binaria) y guarda el P6PAK con CRC; su core Kotlin se probó con el P6PAK
real de la ISO (lectura, sustitución del escudo 115, escritura y validación con el runtime).

Pendiente: prueba visual en el juego/dispositivo (Select Team, Strip Selection y marcador) y
compilar/probar el APK de PES Logo Maker en dispositivo.
