# 84 — Kits PC para todos los equipos del juego en `assets/kits.p6pak` (20/12/2026)

## Decisión y fuentes

- **Solo UV de PC.** Los 149 cuerpos de `assets/bodies/` son P6M de PES 6 PC (docs/83) y los
  kits deben usar el formato/plantilla de PC. No se generan ni usan kits de UV PS2/PSP.
- **La lista de equipos es la del juego**, no la de un mod: tabla de 296 entradas de 16 B en
  `0x089AA89C` (docs/21 §2c). `tools/pes6_team_table.py` la vuelca del EBOOT descifrado y
  `tools/data/pes6_teams.txt` guarda los **277** ids con ranura de kit (`0..276`, con nombre y
  abreviatura). Los ids `277..295` son nombres internos (MyTeam/ML/editores).
- `GDB/uni/map.txt` **no es referencia absoluta**: puede tener equipos que no están en el juego
  y le faltan equipos del juego. `tools/kits_pc_pack.py` filtra el GDB contra la tabla del juego,
  ignora sus equipos ajenos e informa de los equipos del juego sin kit PC; no inventa texturas
  ni completa huecos con UV PS2/PSP. `--gdb` se puede repetir: la primera fuente que tenga un
  equipo/ranura gana.

Fuente PC usada en esta sesión: `/storage/emulated/0/GDB.zip` (`GDB/uni/map.txt` + carpetas de
equipos). Resultado con el generador actual:

| Dato | Valor |
|---|---|
| Equipos del juego con kit PC | **221/277** (todos los `0..203` activos y los extra `204..220`) |
| Ranuras con kit principal (`ga/gb/pa/pb`) | **882** (207 Guatemala y 214 China no tienen `gb` en el GDB) |
| Equipos del juego sin kit PC en la fuente | **56** (`221..276`: ML United, equipos ML/All-Stars/selecciones/hidden; `272 Canuch` está entre ellos) |
| Equipos del GDB ignorados por no estar en la tabla del juego | 0 con `GDB.zip` (el filtro funciona con mapas que sí traigan ids ajenos, p. ej. `MODS/GDB` hasta 349) |
| Entradas del PAK | **4720**: 882 `KIT_PNG` principales + 351 guantes + 882 `KIT_CFG` + 2605 `KIT_ASSET` (882 fuentes, 876 números, 835 paletas de pantalón, 11 overlay, 1 máscara) |
| Tamaño | **153 166 719 B** (~146 MiB), P6PAK v1 con las entradas nuevas sin zlib (los PNG ya van comprimidos) |
| Guantes | 351 de 440 ranuras de portero (`ga/gb`) con `all-gloves.png`/`shirt-gloves.png` `64×128`; las 89 sin guante en el GDB dejan los del juego |

Hay 2 `config.txt` sin kit (207/214 `gb`) y **25 paletas de pantalón, 6 números y 9 overlay**
cuyas rutas relativas del GDB apuntan a archivos que no existen en el propio GDB (p. ej.
`..\..\num-whiteblack.png` desde `EPL/Arsenal/pa` resuelve a `EPL/num-whiteblack.png` y el
archivo está en `EPL/Arsenal/`). Se tratan igual que el `mod_path` actual: se omiten y el juego
usa su hoja/color original; el generador los lista al construir.

## Formato del PAK (P6PAK v1, docs/82)

Se conserva la cabecera/índice P6PAK (`P6PK`, índice de 32 B por entrada, CRC32 sobre el payload).
Tipos de entrada (`eid >> 24`):

| Tipo | Id | Payload |
|---|---|---|
| 7 `KIT` (legado PS2) | `(7<<24)\|(equipo<<12)\|(ranura<<4)\|parte` | P6TX fmt=8 zlib (docs/82). Solo compatibilidad de lectura; no se genera. |
| 8 `KIT_PNG` (PC) | `(8<<24)\|(equipo<<12)\|(ranura<<4)\|parte` | Bytes PNG exactos: parte 0 kit (`shirt.png`/`all.png`), parte 2 guantes (`64×128`). La parte 1 (lejos) se obtiene rescalando la 0 en el runtime. |
| 9 `KIT_CFG` | `(9<<24)\|(equipo<<12)\|(ranura<<4)` | `config.txt` original del kit, tal cual; `kits.c` lo parsea con `cfg_line`. |
| 10 `KIT_ASSET` | `(10<<24)\|(equipo<<12)\|(ranura<<4)\|rol` | PNG de un recurso: 0 fuente (`font.png`), 1 números (`numbers`), 2 paleta `shirt.num-pal`, 3 paleta `shorts.num-pal.<ranura>`, 4 máscara, 5 overlay. |

Las entradas nuevas usan `flags=0`, `reserved=len(payload)` y CRC32 del payload. El generador
guarda el PNG **byte a byte** si `runtime/common/png.c` lo admite (8 bits, paleta >=1 bit, sin
entrelazar). Si el GDB trae un PNG entrelazado o de profundidad no soportada se reescribe sin
pérdida con Pillow (las paletas se guardan como PNG de paleta para conservar índices y alfa), y
si trae `.bmp` se convierte a PNG RGBA sin pérdida. Así entran, por ejemplo, los `all.bmp` de
North Korea y los `All-gloves.png` entrelazados de Croacia.

`tools/kits_pc_pack.py`:

```bash
python3 tools/kits_pc_pack.py coverage --gdb /storage/emulated/0/GDB.zip
python3 tools/kits_pc_pack.py build /ruta/kits.p6pak --gdb /storage/emulated/0/GDB.zip
python3 tools/kits_pc_pack.py verify /ruta/kits.p6pak --gdb /storage/emulated/0/GDB.zip
python3 tools/kits_pc_pack.py inspect /ruta/kits.p6pak
# pruebas rápidas de un subconjunto:
python3 tools/kits_pc_pack.py build /tmp/t.p6pak --gdb GDB.zip --teams 64,69
```

Probado con el GDB real: `verify` **PASS 4720 entradas** (payload idéntico a lo generado desde el
GDB, 1233 KIT_PNG, 882 CFG, 2605 ASSET); `inspect` comprueba CRC, cabeceras PNG, guantes `64×128`
y fuentes `256×64`. `build --strict` falla si falta algún equipo/ranura del juego.

## Runtime (`kits.c`, `png.c`)

- `pak_index_load` indexa los tipos 7/8/9/10; `pak_load_data` valida CRC y admite zlib opcional.
- `pak_part_image` intenta primero `KIT_PNG` (PNG de PC con `pes6_png_load_mem`) y si no existe
  cae al `KIT` legado P6TX. Para porteros (`ga/gb`) la parte 2 `64×128` se enlaza cuando el GE
  pide los guantes; sin parte 2 se queda la textura del juego.
- `kit_cfg_load` lee solo `KIT_CFG` del PAK (`assets/kits.p6pak` o `PES6_KITS_PAK`); ya no se
  lee `mods/<id>/uni/map.txt` ni PNG sueltos. `kit_model`, `db_apply`, `numbers_load`,
  `font_image`, `num_palette`, `parts_load` y `pes6_kits_minikit` usan la misma configuración y
  los recursos del PAK (`KIT_ASSET`), con prioridad **PAK PC > textura del juego**. Para cambiar
  un kit se modifica el p6pak (`kits_pc_pack.py build/set`); `PES6_KITS_PAK` permite otro archivo
  (pruebas/CI). `db_apply` solo escribe `KITINFO` si el PAK trae config de ese kit, de modo que
  los 56 equipos sin kit no se tocan.
- Números: se carga el PNG indexado exacto (`pes6_png_load_indexed_mem`, añadido a `png.c`) o se
  cuantiza a 4 bits igual que con un mod; `shirt.num-pal`/`shorts.num-pal.<ranura>` se aplican
  desde `KIT_ASSET` 2/3. Fuente: PNG del PAK → `256×64` → 4 bits con `sheet_quantize` y
  `sheet_point`, igual que un mod. Overlay/máscara del PAK se cargan en `parts_load`.
- **Corrección de las letras grises de Arsenal:** la hoja de fuente original de PSP/PS2 tiene el
  relleno de los glifos en el índice 14 = gris 191 (negro/alpha alrededor), y el PAK PS2 antiguo
  no traía fuentes; por eso el nombre salía gris. El `font.png` PC de Arsenal `pa/pb` tiene el
  relleno blanco `255` y ahora viaja en `KIT_ASSET` rol 0: el host test muestra
  `font: rebuilt 256x64 ok (brightest fill colour ffffff)` para 64 `pa` y `ga`/`gb`, y
  `f5f5f5` en el `pb` blanco de London FC. Los números llevan su PNG y sus paletas del PAK.

## Pruebas host y estado

`tools/kits_test.c` ahora guarda las entradas virtuales reconstruidas (`psp_io_disc_virtual` /
`pes6_kserv_toc_point`) y decodifica las hojas de números (swizzle 16×8) y fuente (lineal) para
comprobar color y tamaño sin el juego. Compilación y ejemplos con el `0_text.afs` de PSP real
(`/data/data/com.termux/files/home/pes6data/psp_0_text.afs`, offset 0):

```bash
cc -O1 -o /tmp/kits_test tools/kits_test.c runtime/common/kits.c runtime/common/png.c \
   -Iruntime/common -Ithird_party/psprecomp/include -lz
PES6_IO_ROOT=<raiz con assets/kits.p6pak> /tmp/kits_test <psp_0_text.afs> 0 <tam> <mods> 64 2
# (el directorio <mods> se mantiene en la firma pero ya no se leen PNG ni uni/map.txt)
```

- Arsenal 64 `pa` y `ga`: kit PC 512×256 con HD, lejos 128×64, `ga` guantes 64×128, modelo 0 del
  config (KITINFO 0), números y fuente reconstruidos, relleno de fuente `ffffff`.
- London FC/Chelsea 69 `pa` (no licenciado): kit PC y **modelo 114** del config aplicado al
  `KITINFO`; fuente reconstruida.
- Croacia 3 `ga`: guantes entrelazados normalizados cargan 64×128; sin errores de PNG.
- North Korea 218 `pa`: kit desde `all.bmp` convertido; `pes6_kits_bound_model` devuelve el modelo
  del config (8); para ids >=204 el `KITPACKINFO` de RAM no existe (`team_db` solo 0..203), así
  que el test no debe comparar contra el byte de RAM.
- PAK PS2 legado (type 7) y mods/uni con PNG/config siguen funcionando; la prueba de mods
  (`uni/Arsenal`, entrada 6380) sigue dando kit 512×256 HD y fuente `ffffff`.
- **Pendiente:** prueba visual en dispositivo/emulador con la APK nueva y el PAK PC; el APK
  antiguo no entiende los tipos 8/9/10 y no debe usarse con este PAK.

## CI y publicación

`GDB.zip` no está en el runner. El PAK PC y los 149 cuerpos P6M PC de `assets/bodies/` se
publican como assets de la release `pc-data` de este repo (`kits.p6pak`, `bodies.tar.gz`) y
`.github/workflows/emulador.yml` los descarga; ya no genera `kits.p6pak` ni cuerpos desde el
`0_text.afs` PS2 (el AFS PS2 solo queda para las mallas de estadio). `tools/ci/emu_run.sh`
sigue subiendo `data/kits.p6pak` a `<raiz>/assets/kits.p6pak`.
