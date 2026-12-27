# 45 — Mods al estilo Kitserver 6 (sin GDB)

Fuente de la lógica: rama `pes6-kitserver` de `Yotakon/PES-PSP` (`pes6-kitserver/src/main.c`, `README.md`,
`docs/formato-pes6-psp.md`, `docs/minikits-kitserver-pc.md`). La estructura sigue Kitserver 6 de PC, sin el nivel `GDB`.

> **26/12/2026 — solo assets en runtime:** el juego ya no carga PNG/PAM sueltos de `mods/`.
> Kits: `assets/kits.p6pak` (docs/82, docs/84; se edita el PAK con `kits_pc_pack.py` /
> `kits_ps2_pack.py`). Balones: `assets/balls/<nombre>.p6m`. Caras: `assets/heads/<id>.p6m`.
> Logos: `assets/logos.p6pak` (docs/80). Botines: `assets/boots.p6pak` (docs/90). Las tablas de abajo describen
> el diseño histórico; el estado vigente está en docs/89, "Solo archivos assets".

## Carpetas (dentro de `/sdcard/PES6Recomp/mods/`)

| Carpeta | Contenido | Estado |
|---|---|---|
| `afs/0_text/<entrada>.bin` | reemplaza la entrada N de `0_text.afs` (AFS2FS; si es más larga se corta) | hecho (`afs_mods.c`) |
| `uni/map.txt` + `<carpeta>/{pa,pb,ga,gb}/all.png` | kits por PNG (entradas K = `5606 + 12*ID + 3*ranura`, 256x128 + 128x64) | **hecho**: motor (`kits.c`) e importador (`uni/`, 11/12) |
| `faces/map.txt`, `hair/map.txt` | `<id jugador>,"archivo.bin"` (el pelo, 3.er campo = transparencia) | hecho (`kserv.c`, `faces.c`) |
| `boots/map.txt` | `<id jugador>,"archivo.png"` (170x256 o múltiplos como en PC, o mapa de PS2 256x256; los `.bin` del plugin no) | hecho (`boots.c`, sin probar en el juego) |
| `balls/map.txt`, `balls/mdl/` | `"nombre","modelo","textura.bin"`; modelo `@N` (el del juego) o un `.bin` de `mdl/` | **hecho** (`balls.c` + `tools/balls/pes6_balls.py`) |
| `stadiums/` | `stad1_main.bin` de PSP o **PS2** (conversión nativa en el port) y 8 estadios PS2 del disco | hecho (`stadiums.c`, `ps2stad.c`, `docs/54-estadios-ps2.md`; sin probar en el juego) |
| `skins/` | piel de cuerpo por jugador (tatuajes): `<id jugador>.png`; engancha `model_render` como `faces.c` | pendiente |

## Minikits de alta resolución

En la pantalla de uniformes se dibujan los polígonos 2D del minikit (plantillas de `docs/minikits-kitserver-pc.md`)
con el PNG original del kit, a la resolución de pantalla. El kit del partido sigue en 256x128 (límite del EBOOT).

## Orden

1. caras y pelo (índice de cara del jugador → entrada virtual)
2. kits por PNG (+ minikits HD)
3. botas, balones
4. skins por jugador (tatuajes), estadios

## Caras y pelo: lo que se sabe del plugin (para portarlo)

- Registro del jugador: `0x08A30158 + equipo*32*0x348 ...` (840 B por jugador); el ID real está en `slot+0x46` (u16).
  Lista de IDs: `0x08A2AA98` (`[equipo*32 + posición]`).
- Punto donde Kitserver/plugin cambia cara y pelo: `0x088D9B00` (`sb a1,0x33(s0)`, dentro de `sub_088D992C`, 1371 instr.).
  Destino = `s0`; tipo de cara `d+0x33` (0 creada, 1 especial, 2 normal), FaceID `d+0x40`, pelo `d+0x34`, piel `d[0x31]&3`.
- Índice de entrada de cara = base[piel] + FaceID, con base `{2535, 2897, 2464, 2417}`; pelo = `3537 + ID`.
  Para un jugador del mapa: tipo = 2 y FaceID/ID de pelo tales que el índice caiga en una entrada **virtual** (≥ 12288).
- Tablas por ID: `0x0883F690` (transparencia del pelo; llamada en `0x08842080`) y `0x0883F640` (tipo de cara; llamadas en
  `0x089363BC` y `0x089599FC`): con ID virtual hay que devolver 255 / tipo válido.
- Tabla del AFS en memoria: punteros en `0x089F5E28`; el plugin la copia con las entradas virtuales (LBN falsos desde
  `0x00A00000`) y sirve esos LBN con el `.bin` del mapa.
- Pendiente en la app: el gancho es a mitad de función (los de `pes6_hooks.h` son a la entrada); hace falta enganchar
  `sub_088D992C` y retocar el destino al volver, o ampliar el recompilador con ganchos en una dirección.

## Kits en `0_text.afs`: formato confirmado (10/12/2026)

Volcado con `tools/afs_dump.py` sobre `ULES00476.iso` (0_text.afs = 11 922 miembros, 673 185 792 B; el
directorio son pares little-endian de sector de 2 KB y longitud en sectores, en los primeros slots,
sin magic).

**12 entradas por equipo**, en el mismo orden que el enum de Kitserver 6 PC (`FILES_PER_TEAM 12`):

| +0 | +1 | +2 | +3 | +4 | +5 | +6 | +7 | +8 | +9 | +10 | +11 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| GA_KIT | GA_NUM | GA_FONT | GB_KIT | GB_NUM | GB_FONT | PA_SHIRT | PA_NUM | PA_FONT | PB_SHIRT | PB_NUM | PB_FONT |

Base `5606 + 12*ID`. Medido en el equipo 0: kit 40960/38912/34816/30720 B; **números y fuentes son
4096 B** cada uno. La cabecera del miembro es `00 06 01 00 | tamaño comprimido | tamaño descomprimido`
(LE) y un zlib en `+0x20`, **pero los kits no son zlib plano**: llevan la clave XOR en `+0x10..0x1F`
(entradas K; descifrado/encode verificado en `pes6_kbin.py` de PES-PSP,
`pes2011-ramdump/tools/kits/pes6/`). Números/fuentes tienen esa clave a cero (zlib plano).

El contenido descomprimido es un pack: `u32 n, u32 8, n x u32 offsets` (relleno hasta alinear el
primero a 16). Cada imagen empieza por la firma `94 72 85 29` (DEC_SIG_IMAGE) y su cabecera ocupa
64 B: `+0x08` tamaño (fin del nivel principal), `+0x0C` id, `+0x10` u16 inicio de píxeles, `+0x12`
u16 inicio de paleta, `+0x14` u16 ancho, `+0x16` u16 alto, `+0x19` formato (4 = T4, 5 = T8),
`+0x1A/+0x1B` = log2(ancho)/log2(alto) observados. La paleta son colores RGBA de 4 B.

- **Números** (p. ej. 5607): pack de 3 imágenes, 16 800 B. La 0 (id `0x1004`, 256x128, fmt 4) lleva
  paleta de **16 colores en `+64`** (64 B, no 32 colores) y píxeles en `+128`: 256*128/2 = 16 384 B
  a 4 bits, nibble bajo primero, **swizzle por bloques de 16 B x 8 filas** (el mismo de la GPU, con
  el ancho en bytes = 128). Son los dígitos 0-9 en dos filas. Las imágenes 1 y 2 (ids `0x1005/0x1006`)
  miden 128 B: cabecera de 64 B + paleta de 16 colores, **sin píxeles** (paletas alternativas de
  tinte, p. ej. para los números del pantalón; en el equipo 0 a veces una duplica a la principal).
- **Fuentes** (p. ej. 5608/5611): pack de 1 imagen (id `0x1007`, salvo la 5608 del equipo 0, id 0),
  256x64 fmt 4, paleta de 16 colores en `+64` (12 usados) y 8 192 B de píxeles en `+128`, **lineales**
  (nibble bajo primero, sin swizzle: es el abecedario A-Z y `.`). Ojo: números y fuentes **no** comparten
  orden de píxeles.
- **Kits**: imágenes fmt 5 (T8, paleta de 256 en `+64`, píxeles swizzle 16 px x 8 en `+1088`):
  256x128 principal, 128x64 de lejos y, en porteros, 64x128 de guantes; en las dos últimas el tamaño
  del pack incluye una cola de mip (2 048 B) que el campo de tamaño no cuenta.

Muestreado en los equipos 0, 1, 2, 50, 100, 200 y 204: los píxeles de números/fuentes son idénticos
en casi todos (solo cambian las paletas de tinte), salvo el equipo 100, cuya hoja de dígitos tiene
otro espaciado/estilo.

### Sin licencia también: el hueco del AFS es el ID de equipo (11/12/2026)

En Kitserver 6 PC solo los equipos licenciados tienen hueco (lista `LICENSED_LIST` del EXE), y por eso
su `setTeamKitInfo` mete el ID del equipo no licenciado en dos posiciones de esa lista mientras dura el
partido. **En la PSP ese límite no existe**: hay 12 entradas por cada ID 0-276, con o sin licencia.

Comprobado sobre la ISO real y el log de partida de una sesión anterior:

- El equipo 69 (London FC = Chelsea, `model = 0`, sin licencia) lee al cargar el partido sus propias
  entradas 6434-6436 (GA) y 6443-6445 (PB), igual que el Arsenal (licenciado) lee 6374-6376/6380-6382.
- Su kit de visitante (entrada **6443**, T8 256x128) decodificado es **camiseta blanca con paneles
  azules y pantalón azul**, exactamente la textura que se midió en la RAM del partido para `0xFA3`.
  Es decir, el juego dibuja la textura de la entrada **tal cual**, ya coloreada: para cambiar el kit
  de un equipo sin licencia no hay que «hacerlo licenciado» ni recolorear nada.
- `model` (+0x3C del KITINFO) no es una marca de licencia: elige la **disposición de la plantilla**
  (qué zona de la textura son mangas, espalda, pantalón y medias) que esperan las UV del modelo. Si el
  PNG nuevo usa otra plantilla hay que escribirlo, y es lo que hace el plugin de PES 6
  (`GDB/uni/<equipo>/<pa|pb|ga|gb>/config.txt`) en el `KITINFO` desde la escena 3.
- Con la entrada K descifrable y recifrable (`pes6_kbin.py`), la fila «reemplazar la entrada K del
  AFS: bloqueado» que había en el doc de PES 6 PSP queda resuelta.

**Estudio de referencia: el plugin `pes6_kitserver` de PSP (v0.15.0-alpha.20).** Ya lo tiene todo hecho y
probado en PPSSPP, y es la guía para el port: los kits se sirven **como entradas K completas** (las tres
imágenes: 0 = 256x128, 1 = 128x64 de lejos, 2 = guantes), reconstruidas desde el PNG y guardadas en
`cache/k<entrada>.bin`; el `model`/`collar`/capas/colores se escriben en el `KITINFO` de la base de
equipos desde `config.txt`; y los mini-kits de la pantalla de uniformes (v0.14.0) usan la misma textura
con la plantilla del `model`. Sustituir solo la imagen 0 dejaba el kit original de lejos (imagen 1), que
es justo por lo que se pasó a servir la K entera. Ese estudio está en `docs/formato-pes6-psp.md` del
plugin (rama `pes6-kitserver` de PES-PSP); la decodificación K está en `tools/pes6_kbin.py`.

La diferencia del port es solo el punto de entrega: el plugin corta la lectura del AFS con un gancho a
`sceIoRead`, y el port puede dejarla ya sustituida en el disco (AFS2FS), sin gancho ni PRX más grande,
porque la K reconstruida ocupa exactamente lo mismo que la original.

Con eso, el soporte Kitserver completo en el port es: leer `uni/map.txt` + `config.txt`, convertir
PNG -> entrada K del kit (T8, 256x128 + 128x64 con los mips del original) y -> packs de números y
fuente (4 bits, swizzle en números y lineal en fuentes), y escribirlos en
`mods/<id>/afs/0_text/<entrada>.bin`, que `pes6_afs_entries_load` superpone al disco: **sin tocar el
EBOOT y sin crecer el PRX**, para los 277 equipos. Los atributos (modelo, cuello, capas, colores,
posición de nombre/dorsal/escudo) son el `KITINFO` de 62 B por kit que el juego tiene en RAM
(`0x0992E310` selecciones / `0x09933B10` clubes, `model` en `+0x3C`), cargado de la entrada 51 y del
option file; se escriben por el save (lo que ya hace `tools/pech_look.py` con los colores) y, si hace
falta, reemplazando la entrada 51.

Herramientas: `python3 tools/afs_dump.py list <iso> 0_text.afs 5606 5617`,
`... extract <iso> 0_text.afs <entrada> <salida>`,
`... info <iso> 0_text.afs <entrada>` (campos de cada imagen del pack) y
`... png <iso> 0_text.afs <entrada> <salida.png> [--img N] [--lineal|--swizzle]`
(solo entradas de zlib plano; las K van con `pes6_kbin.py` de PES-PSP). Verificado con la ISO real:
5607 da los dígitos 0-9 legibles y 5611 el abecedario. `png` conserva el alfa de la paleta, que es la
máscara de los números. `where <iso> <afs>` da el desplazamiento y el tamaño del archivo en la imagen
(lo usa `tools/kits_test.c`).

## Kits nativos en el port, fase 1 (11/12/2026)

Implementado en `runtime/common/kits.c` (+ `png.c`): nada del juego se modifica, como en Kitserver.

**Lo que trae un mod** (`mods/<id>/uni/`, sin nivel `GDB`):

```
uni/map.txt                             <id de equipo>,"<carpeta>"
uni/<carpeta>/<ga|gb|pa|pb>/shirt.png   (o all.png; shirt tiene prioridad)
                            /config.txt  model, collar, radar.color, shorts.color,
                                         name.location, name.shape, *.number.location, logo.location
                            /*-gloves.png  guantes del portero (shirt-gloves.png / all-gloves.png)
```

El PNG puede ser de cualquier tamaño: 512×256 (el de Kitserver) se reduce por promedio de área a
256×128, y de ahí salen también el 128×64 de lejos y el 64×128 de guantes. 16 bits e imágenes
entrelazadas se rechazan (se guardan en 8 bits).

**Cómo entra el mod.** La carpeta es `uni/` (el nombre de Kitserver), también dentro de un parche:
el importador (`patch.c`, 11/12) acepta un zip con `uni/` o con `GDB/uni/` (o `kitserver/GDB/uni/`) y lo
guarda como `mods/<id>/uni/`; el resto del GDB (caras, pelo, botas: archivos de PC) se rechaza nombrando el
primer miembro que no sirve. `replaces` lo declara como `"uni"`. Fuera de la app, `tools/gdb_uni_import.py`
sigue sirviendo para convertir un GDB entero.

**Cómo llega al juego.** El port ve cada lectura del disco (`psp_io_disc_read_notify`, en
`hle/iofilemgr.c`) y resuelve a qué entrada de `0_text.afs` pertenece con su directorio
(`5606 + 12·ID + 3·ranura`). Con eso sabe `(equipo, ranura)` y recuerda la dirección de la textura
que el GE engancha después (256×128 kit, 128×64 lejos, 64×128 guantes), igual que `kservProcessKit`
mapea `decBuf → id`. `ge.c` admite ahora **varios** ganchos de textura (`pes6_ge_add_tex_swap`):
`faces.c` y `kits.c` conviven, el primero que devuelve texels gana.

**Atributos.** Al leer la primera entrada de un equipo se escribe su `KITPACKINFO` en la base de RAM
(`0x0992E310 + 352·ID` selecciones, `0x09933B10 + 544·(ID−64)` clubes; orden gkHome, plHome, gkAway,
plAway; 62 B por kit): `kitType = 1` (`+0x3A`), `model` (`+0x3C`), `collar` (`+0x2A`), `nameLocation`
(`+0x32`), `nameShape` (`+0x34`), `shirtNumberLocation` (`+0x36`), `shortsNumberLocation` (`+0x37`),
`logoLocation` (`+0x38`), y los colores con la fórmula de `SetKitInfo`:
`0x8000 | (r>>3) | (g>>3)<<5 | (b>>3)<<10` en `shirtColors[0]` (radar) y `shortsColors[0]`.

**Opciones.** `PES6_KITS=0` lo apaga; `PES6_KIT_LOG=1` escribe cada kit leído y cada imagen cargada.

**Prueba sin el juego** (`tools/kits_test.c`): simula la RAM del invitado, alimenta al módulo la
lectura real de una entrada de la ISO, pide la textura de 256×128 y comprueba el `KITINFO`. Con
London FC (69) y `pb`, entrada 6443: devuelve su kit de visitante y escribe `kitType=1, model=12,
radar=0x8019` (CE0005), `shorts=0xfc00` (0000FF) en `0x0993466A`.

Para llevar un GDB de Kitserver al mod (sin su nivel `GDB`), `python3 tools/gdb_uni_import.py
<patch>/GDB mods/<id> [--teams 64,69]`: copia `uni/map.txt` y las carpetas de los equipos con sus
imágenes y `config.txt`. Probado con el GDB real de 2 equipos (28 ficheros) y luego cargado por el
módulo (Arsenal `pa`: entrada 6380, kit y HD 512×256, fuente; `KITINFO` en `0x09933B4E`).

```bash
cc -O1 -o /tmp/kits_test tools/kits_test.c runtime/common/kits.c runtime/common/png.c \
   -Iruntime/common -Ithird_party/psprecomp/include -lz
read OFF SZ <<< "$(python3 tools/afs_dump.py where <iso> 0_text.afs)"
/tmp/kits_test <iso> $OFF $SZ <carpeta de mods> 69 3 salida.pam
```

**Números y fuente (hecho, 11/12/2026).** El port ve también las entradas `+1` (números) y `+2`
(fuente) de cada ranura y sustituye sus texturas:

- `numbers.png` (o el fichero que diga `numbers` en el `config.txt`, con rutas relativas como
  `..\num-whiteblack.png`) se lleva a 256×128 y se devuelve en el bind de **4 bits** de 256×128;
  la fuente (`font.png`, o `name.png`/`letters.png`) a 256×64. El kit y los números son ambos de
  256×128: los distingue el **formato** de la textura (`pes6_ge_tex_format`, 8 bits el kit, 4 los
  números).
- Números del pantalón, como Kitserver: al leer la entrada de números se decodifica el pack real y
  se guarda el índice de un dígito y su color en la paleta del juego; si el bind trae **otra**
  paleta (`pes6_ge_tex_clut`), es el del pantalón y los dígitos se tiñen con el color dominante de
  `shorts.num-pal[.<ranura>]`. Sin esa clave se quedan como el PNG.
- La referencia se guarda por equipo y ranura, así que los dos equipos de un partido no se pisan.

**Partes, máscara y overlay (hecho).** Como `mixKits` de Kitserver: si la carpeta del kit trae
`shorts.png` y/o `socks.png` (o los nombres de `shorts.folder`/`socks.folder`), se componen sobre la
camiseta copiando cada parte **solo donde la textura del juego marca la región**: azul (`0x0000FF`)
el pantalón, amarillo (`0xFFFF00`) las medias — los mismos marcadores que `applyKitMask` busca en la
paleta del molde. Un `mask = "archivo.png"` propio (en la carpeta del kit o en `uni/masks/`) sustituye
al del juego. `overlay = "archivo.png"` se mezcla encima con su alfa. `all.png` **no** es una parte
(es el kit entero y, como mucho, la máscara), igual que en PC.

**Kits HD (hecho, OpenGL y Vulkan).** Si el PNG es mayor que la textura del juego (512×256,
1024×512...), además de los 256×128 que pide el rasterizador de software se le ofrece a la GPU con
`pes6_ge_swap_hd`: las dos GPU dibujan la imagen a su tamaño muestreando 0..1, así que el kit sale a
la resolución del mod. Las dos reciben la **cadena de mips de la propia imagen** (`pes6_ge_mip_chain`,
promedio 2×2): los mips que trae el juego están calculados para 256×128 y no cuadran con 512×256 —en
OpenGL la textura quedaba incompleta y en Vulkan el nivel 0 y los mips se leían de búferes distintos.
Con partes mezcladas se compone a 256×128 (el HD no se compone).

**Mini-kits (14/12, `minikit.c`, solo Android).** Los polígonos 2D de Kitserver 6 dibujados desde el PNG
del mod a la resolución de la pantalla, encima de los del juego (pantalla PSP: x 44 y 391, y 142, 44×83).
El lado sale de los dos equipos del partido (`PES6_MATCH_TEAMS`, `0x08A2F3C8`: local izquierda, visitante
derecha; equipo 84 = AJ Auxerre, 85 = Girondins de Bordeaux en la prueba) y la combinación de uniformes
del selector (`0x08D01E10`: 0 = 1ª/1ª, 1 = 1ª/2ª, 2 = 2ª/1ª, 3 = 2ª/2ª; bit 0 = visitante, bit 1 = local):
1ª = `pa` (ranura 2), 2ª = `pb` (ranura 3). `PES6_MINIKITS=0` los apaga.

**La pantalla de uniformes (mapa de pantallas del juego, 14/12).** No es fiable la heurística de escena 4
con modelos o peinados cargados: Select Team, Strip Selection y General Settings comparten escena 4 y
carga. En la escena 4, **`0x089C1954` = número de pantalla** y **`0x08A10964` = subpantalla**:
Select Team `3/512`, **Strip Selection `31/0`**, General Settings `16/512` (medido con volcados y capturas
en PPSSPPHeadless; es la misma condición que usa el plugin `pes6_kits_server` en `uni_screen_now`).
En Liga Master la pantalla es la escena 7 con el mismo `31/0` (según el plugin; pendiente de medir aquí).
`pes6_menu_strip()` (`pes6_game.h`) es ahora la única puerta de mini-kits, previa del balón y selector;
`PES6_MINIKITS=0` y `PES6_BALL_PREVIEW=0` los apagan. **Probado en escritorio/PPSSPP:** estado de la
pantalla y variables; **falta la prueba en el teléfono**.

**Fase 2 (lo que queda).** Queda por medir en el juego el
momento del `KITINFO`: se escribe al leer la entrada del kit; si el motor ya copió el paquete antes,
habrá que adelantarlo a la escena 4/5.

## Balones: entradas 0-48 de `0_text.afs` (13/12/2026)

`balls/map.txt`, el `map.txt` del Ballserver de Kitserver 6: `"nombre","modelo","textura"` (`#` es
comentario). El **modelo** es `@N` (el modelo del balón N del juego, 0-23, sin archivo) o un `.bin` de
`balls/mdl/`; la **textura** es un `.bin` de `balls/` (el formato del juego, ver abajo).

**Disposición** (la de `bserv.h`: `NUM_BALL_FILES` 49, `NOT_A_BALL_FILE` 38), confirmada en la ISO
`ULES00476`:

| Balón | Modelo | Textura |
|---|---|---|
| 0-18 | entrada `2b` (par) | `2b+1` |
| — | la **38** no es un balón (`00 06 01 00`, otro contenido) | — |
| 19-23 | entrada impar (39, 41, 43, 45, 47) | par (40, 42, 44, 46, 48) |

24 balones. Modelos de 2 048 B en el AFS (1 024 de ellos la entrada 41) y 3 408-7 552 B
descomprimidos; texturas de 12 288 a 51 200 B en el AFS y **siempre 0x10440 B descomprimidas**.

**Formato de las entradas.** Contenedor de 0x20 bytes `00 00 01 00 | tamaño comprimido | tamaño
original | 20 bytes a cero` + zlib (la clave de los kits, `+0x10`, va a cero aquí):

- modelo: empieza por `03 00 FF FF` (lista de comandos de la GPU: `VERTEXTYPE` `0x000122`, 14 B por
  vértice, tiras de triángulos);
- textura: cabecera de 0x40 (`94 72 85 29…`, 256×256, 8 bits), paleta de 256 colores RGBA en `+0x40`
  y 65 536 índices en `+0x440` en **swizzle** de la GPU (bloques de 16×8); leídos en lineal salen
  desordenados.

**En el port** (`runtime/common/balls.c`):

- Lee `balls/map.txt` al arrancar y sirve **la primera línea para las 48 entradas** de balón (el port
  no tiene selector de balón: el balón del mod se dibuja sea cual sea el que pida el juego). Las
  demás líneas se cargan y se ignoran (queda en el log).
- La entrega es la de `afs_mods.c`: si el archivo cabe en el hueco del miembro se escribe en la
  imagen; si no, se sirve como *extent* virtual y se reescribe su entrada del ITOC (`docs/48`). El
  `@N` no copia nada: apunta el ITOC de cada modelo a los sectores del modelo del balón N del juego.
- Se aplica antes de que arranque el juego, así que la tabla que lee al cargar el partido ya está
  cambiada.

**La textura es siempre PNG** (`"nombre","modelo","textura.png"`), como el resto de los mods (kits,
caras). El port la convierte él mismo al arrancar, `runtime/common/balltex.c`:

- `png.c` la lee (8 bits o paleta, sin entrelazar); si no es 256×256, **bilineal** a 256×256 (no el
  vecino más próximo de `pes6_img_resize`, que con factores no enteros emborronaba);
- cuantiza a 256 colores: histograma de 5 bits por canal y **corte por mediana** hasta 256 cajas,
  con el color medio real de cada caja (exacto si la imagen ya tiene 256 colores o menos; medido
  contra una reducción bilineal de la misma imagen, error máximo 6 y medio 1,8 de 255);
- escribe el formato del juego: cabecera de 0x40, paleta RGBA de 256 y los índices en swizzle, y lo
  envuelve con **zlib nivel 9** en el contenedor de 0x20 bytes, relleno a sector;
- no hay que convertir nada antes de jugar: se cae un PNG en `balls/`, se nombra en el mapa y listo.
  Un `.bin` ya convertido (de cuando la herramienta lo hacía) se sigue sirviendo tal cual.

**Herramienta** `tools/balls/pes6_balls.py` (sin dependencias):

```
python3 tools/balls/pes6_balls.py list   ~/pes6data/ULES00476.iso
python3 tools/balls/pes6_balls.py export ~/pes6data/ULES00476.iso 3 balon3/    # PNG editable + modelo
python3 tools/balls/pes6_balls.py make --name "Mi balón" --png mi_balon.png --game-model 3 \
        --root /sdcard/PES6Recomp/mods --iso ~/pes6data/ULES00476.iso
python3 tools/balls/pes6_balls.py check un.bin --png salida.png
```

`make` copia el PNG a `balls/` y añade la línea al mapa con el `.png`; el port lo convierte al cargar
y la previa 3D lo usa tal cual (no hay nada que precalcular). `check` sigue sirviendo para mirar un
`.bin`: exportar el balón 3 del juego, envolverlo y volver a abrirlo da la textura **idéntica píxel a
píxel** (65 536/65 536) y 45 056 B, lo mismo que la original.

**Pendiente de probar en el juego** (prueba del usuario): que el balón del mod salga en el partido y
en las repeticiones; el menú de opciones puede enseñar el mismo balón en las 24 miniaturas, porque
todas las entradas sirven el mismo archivo.

### La previa: el balón en 3D, en tiempo real, en la pantalla de uniformes (13/12/2026)

Como el Ballserver de PC, el port enseña el balón del mod sobre la pantalla de uniformes, con su
nombre y **girando sobre su propio eje**, y lo dibuja **en 3D en cada cuadro**: no hay fotogramas
precalculados. El modelo sale del mapa (`@N`, el del juego, leído del disco; o el `.bin` de `mdl/`) y
la textura es el **PNG** de la carpeta, el mismo que se sirve al juego.

- `runtime/common/ball3d.c`: al arrancar descomprime el modelo (contenedor de 0x20 + zlib) y parsea
  su lista de comandos de la GPU (`VERTEXTYPE`, `ORIGIN`, `VADDR`, `PRIM`; tiras de triángulos) con
  el mismo reparto de campos que el lector de modelos de PSP; los UV del balón van de `0x8000` a
  `0x9000` sobre la textura completa, así que `U = (t − 1) × 8`, y las posiciones son int16 de −90 a
  90. El PNG se lee con `png.c` (a 256×256 si hace falta).
- Giro sobre el eje propio (una vuelta cada 4 s) e inclinación de 18° hacia el observador, z-buffer,
  una luz fija y la textura del PNG; sale una imagen RGBA de 256×256 con alfa fuera del balón, que el
  host dibuja a 46 px por lado a 272 líneas (o su tamaño real en pantalla). Se rinde 30 veces por
  segundo (basta para el giro y no gasta cuadros de partido) y el host la sube como textura del
  overlay: `ov_image_upload` en GL y `pes6_vk_overlay_image` en Vulkan.
- El host Android la sube como textura y la dibuja con el overlay (forma 22, segunda textura); el
  nombre sale en la fila BALON del selector, en la letra de FLOW (mayúsculas; los acentos pasan a
  su letra base).
- **Cuándo**: en la pantalla de uniformes, con el mapa de pantallas del juego: escena 4, `0x089C1954`
  = 31 y `0x08A10964` = 0 (`pes6_menu_strip()`). Antes se usaba la heurística de escena 4 + jugadores
  dibujados, que no se cumple en esta pantalla (no hay `model_render` ni bind de texturas de kit 3D:
  solo se dibujan los mini-kits 2D). `PES6_BALL_PREVIEW=1` la enseña en cualquier pantalla de la
  escena 4 y `=0` la apaga, para acotarla si aparece donde no debe.
- Los dos motores la dibujan: GL (segunda textura del overlay) y Vulkan (`pes6_vk_overlay_image`,
  la imagen entra en el cuadro que se está grabando, como las texturas del kit) con la forma 22 del
  shader del overlay.
- El modelo lo da el mapa: con `@N` se lee la entrada del balón N del disco (el mismo modelo que usa
  el juego); con un `.bin` de `mdl/`, ese archivo.

## Estadios

`mods/stadiums/<nombre>/stad1_main.bin` (o `<nombre>/1_day_fine/stad1_main.bin`): los estadios de
pes6-kitserver (PES-PSP) tal cual, o un paquete **PS2** (entrada 6949+11k / `stad1_main.bin` con
texturas PS2 y modelos VIF) que el port convierte en memoria con `ps2stad.c` (`docs/54`). Además
aparecen en el selector los 8 estadios PS2 que trae el `0_text.afs` de PSP (28–35). La elección se
guarda en `stadiums/last.txt`.

El juego lee el estadio al entrar en los menús, así que un cambio hecho en la pantalla de uniformes
vale desde la siguiente vez que carga los menús. Sustituye tanto el de día como el de noche.

## Selector de balón y estadio

En la pantalla de uniformes asoma abajo una barra negra entre los dos minikits: se desliza hacia
arriba para abrirla y hacia abajo para cerrarla (o SELECT, también en un mando). Cada línea de `balls/map.txt` es un balón; "JUEGO" deja el
original. El balón elegido se guarda en `balls/last.txt`.

## Paletas de dorsales y kits extra (14/12/2026)

- `shirt.num-pal` y `shorts.num-pal.<carpeta>`: la paleta del PNG indicado sustituye índice a índice la de
  los números (camiseta y pantalón), como en Kitserver 6. Exigen un `numbers` con paleta de 16 colores.
- Kits extra: carpetas `p...` (jugadores) y `g...` (porteros) además de `pa`, `pb`, `ga`, `gb`. Se eligen en
  el cajón de la pantalla de uniformes (una fila por equipo que los tenga); cambiar 1.º/2.º uniforme en el
  juego vuelve al kit normal. `description` es el nombre que muestra la fila.
- En escritorio, sin cajón: `PES6_KIT_EXTRA="84:px-test;84:g-test"`.

## playerlist.txt y registros (15/12/2026)

- `<raiz>/config/playerlist.txt` (se crea si falta; antes en `mods/playerlist.txt`): `ID : nombre` de los 4783 jugadores, como el de Kitserver. Sirve para saber el ID de un jugador.
- Los `map.txt` de caras, pelo (`.mesh`) y botines aceptan el nombre en vez del ID: `Henry,"henry.png"` (sin acentos ni mayúsculas, nombre exacto como en la lista; el primero con ese nombre gana).
- Ya no se crean `balls_log.txt` ni `kits_log.txt` (van a `pes6.log`) ni la carpeta `drivers`; los dos registros viejos y `drivers` vacía se borran al abrir.

**Balones con modelo de PC (15/12).** Los `.bin` de Ballserver (PES 6 PC: cabecera `20 05 04 20`, vértices de 8 floats
desde +0xA0 e índices en tira en el offset de +0x14) no los lee el juego (su modelo es una lista de comandos de GPU de
3-7 KB). El port los detecta (`ball3d.c`): la previa los dibuja tal cual y en el partido el juego carga el balón 0 como
sustituto y la GE reemplaza sus tiras por la malla de PC con el PNG a tamaño completo (`pes6_ge_set_ball`, `balls.c`).
Las tiras se reconocen por el hash de sus tres primeros vértices; la primera dibuja la malla y las demás se ocultan.
**Falta la prueba en el teléfono** (el emulador de CI no tiene mods).
Los balones también pueden ir como **P6M1** (`"nombre","modelo.mesh","textura.png"`: 32 B por vértice `x y z u v nx ny nz`, como las
caras; se reescala al radio del balón del juego). La fila «Balones de PC» de Datos (`pcball.c`) convierte los `.bin` de PC
nombrados en `balls/map.txt` a `balls/mdl/*.mesh` y reescribe el mapa; el `.bin` sigue valiendo sin convertir.

**Minikit del sistema oculto si el equipo tiene kit en `mods/uni` (16/12/2026).** En la pantalla de
uniformes el minikit propio del juego se oculta siempre que el equipo del lado tenga algún kit en
`mods/uni` (`pes6_kits_has_kit`: `pa`, `pb`, `ga` o `gb` con imagen), aunque la equipación elegida no
esté y se use la otra del equipo; si el equipo no tiene kit en `mods/uni`, se queda el minikit del
juego. En `main.c` los rectángulos de `pes6_ge_hide_2d` se activan también por `pes6_kits_has_kit`,
no solo cuando se pudo dibujar el minikit del mod.

## Kits licenciados de PS2 como base: `assets/kits.p6pak` (19/12/2026)

El PAK `assets/kits.p6pak` (P6PAK v1 `type=7 KIT`, docs/82) trae las texturas de los 113
equipos con licencia de PES 6 PS2 (452 kits, 1131 partes: tarde 512×256, lejos 256×128 y
guantes 64×128). Se indexa por equipo PSP (el orden de equipos PS2 es otro; la tabla
`tools/data/kits_ps2_psp.txt` se obtiene emparejando por imagen con `kits_ps2_pack.py
match`). El PAK va en un solo archivo directamente en `<raiz>/assets/`, sin carpeta propia.

`kits.c` se inicializa siempre (salvo `PES6_KITS=0`) y ordena las fuentes de una textura de
kit: **PNG de `mods/<id>/uni` (con su `config.txt` y logica Kitserver 6) > PAK PS2 > textura
del juego PSP**. Los equipos sin licencia en PS2 no tienen entrada en el PAK: si no hay PNG
de mod se quedan con la textura que trae la PSP (pero su cuerpo P6M usa el modelo del kit y
el UV de PS2, docs/82). Las texturas del PAK se descomprimen bajo demanda y la de 512×256 se
ofrece como HD a la GPU, igual que un PNG 512×256. Los numeros y fuentes siguen siendo las
entradas del juego o los PNG del mod (`numbers.png`/`font.png`), no estan en este PAK.

`tools/kits_ps2_pack.py` genera y verifica el PAK (`build`, `verify`, `inspect`, `match`);
la CI Emulador lo genera desde `0_text.afs` PS2 y `tools/ci/emu_run.sh` lo sube a
`assets/kits.p6pak`. Detalle de datos, formato y pruebas en `docs/82-kits-ps2-p6pak.md`.
