# 80 — Logos propios: `assets/logos.p6pak` (P6PAK) y PNG por mod

El juego dibuja banderas y escudos desde los bancos `.flg` de `0_text.afs`:

| Ranura | Tamaño | Grupos |
|---|---|---|
| 2350 | 64×64 | 115 banderas (`0..114`) + 169 escudos (`115..285`, faltan 283 y 284) + 12 «otros» |
| 2347 | 32×32 | 115 banderas + 171 escudos (`115..285`) + 12 «otros» |

Cada banco es 8bpp indexado con **una paleta compartida entre banderas y escudos**: 256
entradas, índice 0 transparente → **255 entradas RGBA útiles** (cada banco tiene su propia
paleta). El `.flg` admite **alfa por entrada de paleta** (byte 0..0x80; alfa efectivo =
`min(255, 2*byte)`), que se conserva: los logos de PES Logo Maker con bordes suavizados por
pasos de alfa se insertan con su alfa real, sin umbral ni recoloreo global. El banco de 32×32
usa las 255 entradas en el juego original; el de 64×64 usa 126 y deja 129 libres.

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

### Cambiar los logos fácilmente (sin tocar los demás)

```bash
# Crear el contenedor base desde tu ISO (bancos .flg originales, byte a byte)
python3 tools/logos_pack.py from-iso <ISO> assets/logos.p6pak

# Sacar los logos a PNG editables: <id>.png (64×64; 283/284 32×32) y <id>_32.png (banco 32×32)
python3 tools/logos_pack.py unpack assets/logos.p6pak logos_png

# Editar con cualquier editor los PNG que quieras y rehacer el contenedor:
# solo se sustituyen los PNG que cambiaron; los no tocados se omiten
python3 tools/logos_pack.py pack logos_png assets/logos.p6pak --base <ISO>

# O sustituir un logo directamente con sus dos PNG (64 y 32, salida del editor):
python3 tools/logos_pack.py set assets/logos.p6pak 120 Chelsea_FC_64.png Chelsea_FC_32.png --out assets/logos.p6pak

# Inspeccionar entradas y tamaños
python3 tools/logos_pack.py info assets/logos.p6pak
```

- **Sustitución determinista, sin re-cuantizar el banco:** los streams zlib de todos los logos
  no sustituidos se copian byte a byte y las entradas de paleta que usan quedan congeladas
  (RGB y alfa). El logo nuevo usa primero coincidencias exactas RGBA y luego solo huecos de
  paleta libres (en 64×64 hay 129). Si la paleta compartida está llena (32×32 usa las 255),
  únicamente los píxeles del logo sustituido se asignan a la entrada RGBA más cercana; ningún
  otro logo ni byte de su paleta cambia. Esto evita los colores raros/bordes verdes típicos de
  reescribir la paleta con GGS.
- `pack` acepta PNG RGBA/RGB/paleta/gris de 8 bits (sin entrelazar) de cualquier tamaño;
  64×64 es lo recomendable. Si se edita `<id>.png` sin `<id>_32.png`, el banco de 32×32
  conserva su imagen salvo que el PNG 32 se edite o se añada; al no existir `<id>_32.png` en
  la carpeta, se deriva del 64. El grupo «otros» (12 logos, paleta propia) no se toca.
- El alfa por entrada se guarda con la precisión del `.flg` (byte 0..128 → alfa efectivo
  par 0..254 o 255). Lo generado no se commitea (datos del juego). Contenedor ~296 KB.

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
  contenedor aplica sus `.flg` exactos (comprobando CRC), sin re-cuantizar ni tocar la paleta
  (así se conserva el alfa suave y los logos ajenos tal cual). Si hay PNG por mod, reconstruye
  con la paleta compartida (`bank_rebuild`: histograma 5 bits + median cut + zlib, transparencia
  binaria). El banco base es el contenedor, si no `mods/<id>/afs/0_text.afs/<slot>.bin`, si no
  el del disco.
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
- Contenedor: `from-iso` produce bancos idénticos a la ISO (`cmp`); `set` de un logo con PNG
  de alfa suave conserva los 285 logos restantes idénticos (streams/RGBA/paleta congelada) y
  el alfa; `pack` de todos los PNG sin cambios reproduce los bancos exactos; editar solo
  `116.png` cambia solo el 116 y conserva su alfa; un CRC alterado se rechaza (`bad CRC`).
- `tools/logos_extract.py --ids ...` (tamaños y `mod.json`).
- `pes6patch` acepta `logos/` con `mod.json` y zip a lo bruto y rechaza `115.bmp`/`999.png`.
- Edición determinista real probada con **London FC (club 5, escudo id 120)** y
  `/storage/emulated/0/Chelsea_FC_64.png` + `Chelsea_FC_32.png`: el 64×64 queda píxel a píxel
  igual a la fuente (105 entradas nuevas en huecos libres, dif 0), el 32×32 aproxima sus 14
  pares RGBA a la paleta llena sin cambiar la paleta (0 bytes de paleta tocados), y los 285
  logos restantes de ambos bancos conservan stream zlib y RGBA idénticos. Generado
  `/storage/emulated/0/PES6Recomp/assets/logos.p6pak` (296 128 B).
- **Verificado en el juego real (emulador Android, run 50244353863):** `emulador.yml` con
  `logos_b64` (los dos PNG de Chelsea), `logo_id=120`, `home_slot=5`; el log de la app trae
  `[logos] 0 PNG(s), container /storage/emulated/0/PES6Recomp/assets/logos.p6pak: 2 bank(s)
  applied`. Capturas en `capturas-emulador-main` (`cam_1.0/t0075.png`: Select Team con HOME
  **London FC** y el escudo nuevo en la rejilla y en la cabecera; `t0120.png`: marcador del
  partido con el escudo nuevo junto al 0-0). El escudo de 32×32 es el que se ve en el marcador.

Editor: PES Logo Maker (repo `PES-LOGO-MAKER`, pestaña **Logos P6PAK**) usa el mismo algoritmo
determinista en Kotlin (`LogosP6Pak.kt`): conserva streams/paleta de los demás, mantiene el alfa
suave de `LogoRenderer(..., softAlpha=true)`, admite imagen 32×32 opcional y su salida para
London FC es **byte a byte idéntica** a la de `tools/logos_pack.py set`. APK 1.8.2 compilado y
firmado por Actions (`apk.yml`, run 50254153073, 54s; versionCode 10802 > 10801 de la 1.8.1
instalada; release `pes-logo-maker-v1.8.2`):
https://github.com/Yotakon/PES-LOGO-MAKER/releases/tag/pes-logo-maker-v1.8.2.
