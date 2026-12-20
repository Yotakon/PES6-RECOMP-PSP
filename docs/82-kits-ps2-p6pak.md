# 82 — Kits licenciados de PS2 en `assets/kits.p6pak` y modelo del kit en los cuerpos P6M (19/12/2026)

> **20/12/2026:** el PAK vigente es solo de **PC** (docs/84, tipos 8/9/10: PNG de kit, guantes,
> `config.txt`, numeros/fuentes/paletas/overlay). Las entradas `type=7 KIT` PS2 de este doc se
> conservan solo como compatibilidad de lectura en `kits.c`; ya no se generan en CI ni se usan
> con los cuerpos PC.

## Qué se ha encontrado en los datos reales

- En `0_text.afs` de PES 6 PS2 los kits con licencia son entradas **K** en
  `5473 + 12*equipo_ps2 + 3*ranura` (ranuras `ga`, `gb`, `pa`, `pb`). Hay **114 equipos**
  con hueco (`0..113`), pero el equipo `113` solo tiene la ranura `ga`; los 113 restantes
  (`0..112`) tienen las cuatro ranuras = **452 kits**.
- Cada entrada K es el mismo formato que en PSP (cabecera `00 06 01 00`, clave XOR en
  `+0x10..0x1F`, zlib, contenedor `n` imagenes) pero sus imagenes son **PSMT8 PS2**
  (`fmt=0x13`, indices lineales, paleta CSM1) de **512×256** (tarde), **256×128** (lejos) y
  **64×128** (guantes, solo porteros; 227 kits con las tres imagenes y 226 con dos). No hay
  ningun dato de configuracion dentro del kit: solo texturas.
- El orden de equipos de PS2 **no** es el de PSP. `kits_ps2_pack.py match` empareja cada
  equipo PS2 por la imagen de sus kits `pa`/`pb` con su equipo PSP (miniatura RGB 32×16; la
  distancia maxima es 5,83 y todos los segundos candidatos quedan a mas de 20). Las 113
  parejas son unicas y coinciden con el `match` ya conocido de `PES6-PSP`; la tabla queda en
  `tools/data/kits_ps2_psp.txt`. La mayoria de los equipos PSP emparejados son los `0..203`
  del option file real (106 de 113; el resto son equipos extra `270..276`).
- La paleta PS2 tiene alfa de GS: `0x80` es opaco. Se convierte a RGBA con
  `min(255, (a*255 + 64)/128)`, de modo que `0x80 -> 255`; el resto de valores sigue la misma
  escala (comprobado contra la textura PSP equivalente: el RGB baja a 256×128 coincide y el
  alfa de PSP es el mismo escalado).
- **Configuracion adicional:** no existe un archivo de configuracion de kit en PS2. El
  `model` (`+0x3C` del KITINFO), `collar`, colores, ubicaciones de nombre, dorsal y escudo
  siguen en la base de equipos en RAM (`0x0992E310` selecciones / `0x09933B10` clubes), que
  el juego carga de la entrada 51/option file y que `kits.c` ya lee/escribe. Los numeros y
  fuentes son entradas aparte (`+1`/`+2` de cada ranura), no forman parte de estas texturas.
  En mods, `mods/<id>/uni/map.txt` + `<carpeta>/<ranura>/config.txt` sigue mandando sobre el
  kit base (modelo, cuello, colores, numeros, fuente, partes, mascara y overlay).
- El option file real (`tmp/mspes6/.../DATA.BIN`, 204 equipos activos × 4 kits = 816
  registros) guarda `model` en `0..148`: 110 modelos distintos usados, ninguno fuera de rango;
  por ejemplo Arsenal `pa` = 71 (y `gb/pb` = 72), London FC = 0. El modelo `< 149` es exactamente una de las 149
  entradas de cuerpo PS2 `996..1144` convertidas a P6M.

## Formato de `assets/kits.p6pak`

Un unico archivo **P6PAK v1** (`P6PK`, docs/56) directamente en `<raiz>/assets/`, sin
carpeta dedicada. Entradas **`type=7 KIT`**:

- `id = (7 << 24) | (equipo_psp << 12) | (ranura << 4) | parte`
  - `equipo_psp`: 0..276 (id de equipo del juego PSP, ya emparejado).
  - `ranura`: 0..3 = `ga`, `gb`, `pa`, `pb`.
  - `parte`: 0 = tarde (512×256), 1 = lejos (256×128), 2 = guantes (64×128).
- Payload: P6TX `fmt=8` (cabecera 32 B, paleta RGBA de 256, indices lineales de `w*h`),
  comprimido con zlib. `flags bit0 = 1`; `reserved` del indice = tamano descomprimido;
  `crc32` sobre los bytes guardados. `version = 1`.
- El PAK de los datos reales tiene **1131 entradas** (452 tarde + 452 lejos + 227 guantes),
  43 958 836 B de payload comprimido (77 109 600 B P6TX sin comprimir) y ocupa
  **44 004 281 B** (~42 MiB, nivel zlib 9).
- El runtime abre el indice al arrancar (no carga las texturas) y descomprime una parte
  solo la primera vez que se enlaza en un kit del partido; la guarda en su `kit` como hacia
  con el PNG. La textura de tarde 512×256 se ofrece ademas como HD al camino GPU
  (`pes6_ge_swap_hd`), igual que un PNG 512×256 de Kitserver; la de lejos usa la imagen
  nativa 256×128 como HD para el bind 128×64.
- `PES6_KITS_PAK=<archivo>` permite forzar otro PAK. Si no existe o una entrada falla, el
  kit de ese equipo/ranura se queda con la textura del juego (no se rompe nada).

## Herramienta

`tools/kits_ps2_pack.py` (solo stdlib; lectura de AFS con `tools/ps2/pes6_afs.py`):

```bash
python3 tools/kits_ps2_pack.py match  <0_text.afs PS2> <0_text.afs PSP>   # regenera tools/data/kits_ps2_psp.txt
python3 tools/kits_ps2_pack.py build  <0_text.afs PS2> assets/kits.p6pak
python3 tools/kits_ps2_pack.py verify assets/kits.p6pak <0_text.afs PS2>
python3 tools/kits_ps2_pack.py inspect assets/kits.p6pak
```

Probado con los AFS reales de `tmp/ps2_dl/0_text.afs` y `tmp/psp_dl/0_text.afs`:
`match` 113/113 coinciden con el match anterior de PES-PSP; `inspect` 1131 entradas KIT,
equipos PSP 4..276, ranuras `ga=337, gb=339, pa=229, pb=226`, partes
`tarde=452, lejos=452, guantes=227` (los equipos 274..276 tienen la misma distribucion
anomala de imagenes que en PSP: `pa` con 3 y `ga` con 2/3; se conservan tal cual);
`verify` PASS: **452 kits / 1131 texturas P6TX identicas byte a byte (RGBA escalado) a las
entradas K de PS2**. Generar el PAK tarda ~5 s; verificarlo ~19 s en Python.

## Runtime: `kits.c`, modelo del kit y cuerpos P6M

- **Kits base y sobrescrituras PNG:** `kits.c` se inicializa siempre (salvo `PES6_KITS=0`),
  con o sin `mods/uni/map.txt`, y sigue identificando `(equipo, ranura)` por la paleta de la
  textura enlazada (`palette_ref`/`palette_owner`). Al pedir una textura de kit:
  1. si el equipo/ranura tiene PNG en `mods/<id>/uni` (o `mods/uni`), se usa el PNG del mod
     con la logica Kitserver 6 ya existente (partes, mascara, overlay, numeros, fuente,
     paletas `num-pal`, HD);
  2. si no hay PNG de mod, se usa la textura del PAK PS2 de ese equipo/ranura/parte;
  3. si tampoco hay (equipos sin licencia en PS2, o sin PAK), se devuelve NULL y el GE deja
     la textura del juego PSP tal cual.
  Un `config.txt` de mod sin imagen (o con imagen) sigue escribiendo el KITINFO desde la
  escena 4/5; si solo hay config, la textura de kit sale del PAK PS2.
- **Modelo del kit para el cuerpo P6M:** `kits_swap` guarda, por cada textura de kit
  enlazada, su modelo (`kit_model()`: `model` de `config.txt` si esta, si no el byte `+0x3C`
  del KITINFO de la base de RAM) y `pes6_kits_bound_model(texaddr)` se lo da a `p6mbody.c`.
  `p6mbody.c` elige `body{996+model}.p6m` cuando el modelo esta en `0..148` y hay asset; el
  hash de `body_ids.h` (que colapsa los cuerpos PSP duplicados) queda solo como respaldo.
  Esto aplica **tambien a los equipos sin licencia** (p. ej. London FC, model 0): usan el
  cuerpo PS2 y **siempre el mapa UV de PS2** del VIF, nunca el UV/atlas de la PSP. Se ha
  validado con el option file real: los 204 equipos activos (816 kits) tienen `model` 0..148 y el
  cuerpo P6M corresponde al modelo que pide su kit.
- La clave de reutilizacion por cuadro de `p6mbody.c` incluye ya el modelo (antes solo
  `rig_h, node, bits`), para no saltar dos jugadores de modelos distintos con la misma pose.

## Pruebas host

- `tools/kits_test.c` (stubs de disco/ RAM; `PES6_IO_ROOT=<raiz con assets/kits.p6pak>`):
  - Arsenal 64 `pa` entrada 6380, KITINFO model 71: devuelve kit 256×128 con HD 512×256 del
    PAK (`PS2 512x256 (kits.p6pak)`), `pes6_kits_bound_model` = 71, lejos 128×64 ok, guantes
    en `ga` 64×128 ok.
  - London FC 69 `pb` entrada 6443 (sin entrada PS2 en el PAK): no sustituye la textura
    (`none (game texture)`) pero `pes6_kits_bound_model` = 0 (KITINFO), que es lo que usa el
    cuerpo P6M.
  - Arsenal con `config.txt model=5` y sin PNG: usa la textura del PAK, escribe `kitType=1,
    model=5` en el KITINFO y el modelo enlazado es 5.
- `tools/p6mbody_test.c`: 149/149 cuerpos PASS (error max 8e-6) tras anadir el stub de
  `pes6_kits_bound_model` para la prueba host.
- `tools/kits_ps2_pack.py verify`: PASS 452/1131 texturas identicas a PS2.

## CI y pendiente

- `.github/workflows/emulador.yml` genera `kits.p6pak` desde el `0_text.afs` PS2 y
  `tools/ci/emu_run.sh` lo sube a `<raiz>/assets/kits.p6pak` (sin carpeta dedicada).
- Pendiente: corrida real de CI Emulador / telefono con `kits.p6pak` y cuerpos P6M, y
  comprobar en pantalla un equipo licenciado (textura PS2 512×256) y uno sin licencia (modelo
  PS2 + textura PSP del juego).
