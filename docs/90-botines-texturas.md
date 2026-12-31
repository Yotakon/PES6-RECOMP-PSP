# 90 — Texturas de botines: `assets/boots.p6pak` (26/12/2026)

## Formato P6PAK v1

`<raiz>/assets/boots.p6pak` (o `PES6_BOOTS_PAK=<archivo>`) usa el contenedor P6PAK v1
(`docs/56-formato-p6pak.md`) con dos tipos nuevos, `flags=0`, payload exacto y CRC32:

| Tipo | ID | Payload |
|---|---|---|
| 13 `BOOT_TEX` | `(13 << 24) \| boot_id` | PNG RGBA **256x128** con el panel del botin repetido tres veces (izquierda/centro/derecha) |
| 14 `BOOT_MAP` | `(14 << 24) \| player_id` | `u32` little-endian con el `boot_id` asignado al jugador (0..8191) |

El runtime (`runtime/common/boots.c`) carga el indice, valida CRC y rangos, lee las texturas
bajo demanda (PNG en memoria -> RGBA 0xAABBGGRR; copia pequena 64x32 por promedio de area) y
resuelve `jugador -> textura`. `PES6_BOOTS=0` lo apaga.

## Integracion en el GE

- `faces.c` sigue al jugador que se dibuja e incluye `pes6_boots_prepare(jugador)` (que carga
  su textura y localiza las texturas de botin del juego en el hash de texturas `0x089E84B8`:
  ids `0x514..0x516` de 256x128 y `0x517..0x519` de 64x32, texeles en `objeto+0x40`).
- El indice de textura viaja por `pes6_ge_post(set_boot, ...)`; en cada bind de textura
  `faces_swap` llama a `pes6_boots_swap(boot, w, h, addr)` y, si la direccion es una de las
  seis de botin y el tamano coincide, devuelve los texeles del botin del jugador.
- Funciona tanto con el cuerpo P6M (`p6mbody.c`, nodo `0x70`) como con el cuerpo PSP: el
  cuerpo P6M usa la textura enlazada por el GE con sus UV de juego (`u` 0..0.33), y el swap
  sustituye exactamente esa textura. El puente del motor propio recibe la sustitucion porque
  `bridge_tex_snapshot` usa `c.tex.repl` establecido por el swap.
- La textura 256x128 tiene tres paneles iguales para que el tipo de botin / desplazamiento
  de UV del juego no deje de mostrar el botin personalizado. La copia 64x32 se usa en los
  jugadores lejanos.

## Launcher: Datos > Importar botines

En el launcher, **Datos** tiene la fila **Import boots / Importar botines** (page 9 de
`runtime/common/launcher.c`):

1. **GDB boots folder / Carpeta GDB/boots** abre el navegador de carpetas (modo 3:
   solo carpetas, con `map.txt`). Por defecto propone
   `/storage/emulated/0/PSP/PLUGINS/pes6_kitserver/GDB/boots` (o `PES6_BOOTS_GDB`).
   La lista es deslizable con el dedo (arrastre proporcional en `pes6_launcher_scroll`,
   acumulador `fb_drag` en `launcher.h`): al arrastrar 20 unidades de alto avanza una fila,
   acompaña la seleccion visible, muestra una barra lateral de posicion y oculta las carpetas
   ocultas (`.`), como `.nearby`/`.temp_*`. La rueda del raton en escritorio avanza una fila
   por muesca.
2. **Import / Importar** llama al importador nativo en C
   (`runtime/common/boots_import.c`, sin Python/Pillow): lee `map.txt`, resuelve nombres con
   `playerlist.c`, decodifica cada PNG con `png.c`, compone 256x128 con los tres paneles
   (misma formula que `boots_pack.py`) y escribe `<raiz>/assets/boots.p6pak` (temporal `.tmp`
   + `rename`). Muestra cuantas texturas y jugadores importo, y cuantos omitio.
3. La importacion se hace **antes** de iniciar el juego: Android inicializa `boots.c` despues
   del launcher y en escritorio `boots.c` se inicializa tras elegir version. El juego lee el
   PAK nuevo en la siguiente partida.

## Herramienta: `tools/boots_pack.py`

```bash
# GDB/boots real (carpeta o GDB.zip); los nombres del map.txt se resuelven con playerlist.txt
python3 tools/boots_pack.py build data/boots.p6pak \
    --gdb /storage/emulated/0/PSP/PLUGINS/pes6_kitserver/GDB/boots \
    --players /storage/emulated/0/PES6Recomp/config/playerlist.txt
python3 tools/boots_pack.py inspect data/boots.p6pak
```

- `build` lee `map.txt` (`<id o nombre>,"archivo.png"`, comentarios `#`), ignora archivos que
  falten avisando, deduplica texturas por archivo y **compone** cada PNG como hacia el antiguo
  `boots.c`: tamano de juego 256x128 con `k = clamp(h/128, 1, 4)`, `pw = 85*k`,
  `sw = (h*170+128)/256`, muestra entera a 3 paneles y reduccion por punto al tamano del
  juego. Acepta PNG 170x256 (Kitserver) o 256x256 (mapa PS2); rechaza imagenes menores.
- `inspect` revalida el P6PAK, comprueba que cada `BOOT_TEX` sea PNG 256x128 y que cada
  jugador apunte a una textura existente.

## Prueba

`tools/boots_test.sh` genera un GDB/boots sintetico (PNG solido + `map.txt`), construye el
P6PAK con `boots_pack.py` y tambien con el importador nativo (`tools/boots_import_test.c` +
`boots_import.c` + `playerlist.c` + `png.c`), compila `tools/boots_test.c` +
`runtime/common/boots.c` + `runtime/common/png.c` y comprueba en host ambos PAK:
- `pes6_boots_init` devuelve 2 jugadores y `prepare(7/8)` la misma textura, `prepare(9)` -1.
- Con una tabla hash de texturas simulada, `pes6_boots_swap` devuelve 256x128 para las
  direcciones de los ids 0x514..0x516 y 64x32 para 0x517..0x519, con todos los texeles del
  color esperado; rechaza tamanos cruzados.

La prueba se ejecuta en `.github/workflows/vulkan-check.yml`; la compilacion completa del host
la valida `Desktop Vulkan` y la del APK `App Release` (CMake incluye `boots.c`).

## Estado y limites

- Es sustitucion de **textura** de botin; la geometria sigue siendo la del cuerpo (PS2/P6M).
  El tipo de botin editado por el juego (`o[0x3e]`) no se toca; los tres paneles repiten el
  mismo botin para no depender de el.
- Si falta `assets/boots.p6pak` o no hay reglas, el juego conserva sus botines originales.
- Pendiente: prueba visual en partido real en telefono con un `boots.p6pak` generado del GDB
  del usuario (la prueba automatica solo cubre herramienta + swaps en host).

## Un botín por jugador (31/12/2026)

`boots.c` admite tantas texturas como jugadores (8192; antes 512) y un PAK de hasta 512 MB
(antes 64). Al arrancar solo lee el índice y el mapa; cada textura se lee la primera vez que
se dibuja a su jugador. `tools/boots_test.sh` prueba 700 botines distintos.
