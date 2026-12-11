# 45 — Mods al estilo Kitserver 6 (sin GDB)

Fuente de la lógica: rama `pes6-kitserver` de `Yotakon/PES-PSP` (`pes6-kitserver/src/main.c`, `README.md`,
`docs/formato-pes6-psp.md`, `docs/minikits-kitserver-pc.md`). La estructura sigue Kitserver 6 de PC, sin el nivel `GDB`.

## Carpetas (dentro de `/sdcard/PES6Recomp/mods/`)

| Carpeta | Contenido | Estado |
|---|---|---|
| `afs/0_text/<entrada>.bin` | reemplaza la entrada N de `0_text.afs` (AFS2FS; si es más larga se corta) | hecho (`afs_mods.c`) |
| `uni/map.txt` + `<carpeta>/{pa,pb,ga,gb}/all.png` | kits por PNG (entradas K = `5606 + 12*ID + 3*ranura`, 256x128 + 128x64) | pendiente |
| `faces/map.txt`, `hair/map.txt` | `<id jugador>,"archivo.bin"` (el pelo, 3.er campo = transparencia) | pendiente |
| `boots/map.txt` | `<id jugador>,"archivo.png"` | pendiente |
| `balls/map.txt`, `balls/mdl/` | `"nombre","modelo","textura.png"`; modelo solo si está en `mdl/`, si no `@N` (balón N del juego) | pendiente |
| `stadiums/` | carga de estadios (el plugin la tiene a medias: `docs/estadios.md`) | pendiente |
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

Volcado con `tools/afs_dump.py` sobre `ULES00476.iso` (0_text.afs = 11 922 miembros; el directorio
son pares little-endian de sector de 2 KB y longitud en sectores, en los primeros slots, sin magic).

**12 entradas por equipo**, en el mismo orden que el enum de Kitserver 6 PC (`FILES_PER_TEAM 12`):

| +0 | +1 | +2 | +3 | +4 | +5 | +6 | +7 | +8 | +9 | +10 | +11 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| GA_KIT | GA_NUM | GA_FONT | GB_KIT | GB_NUM | GB_FONT | PA_SHIRT | PA_NUM | PA_FONT | PB_SHIRT | PB_NUM | PB_FONT |

Base `5606 + 12*ID`. Medido en el equipo 0: kit 40960/38912/34816/30720 B; **números y fuentes son
4096 B** cada uno (32 B de cabecera + zlib; descomprime a 16 800 B, un `TEXIMGPACK` de 3 ficheros).
La cabecera del miembro: `00 06 01 00 | tamaño comprimido | tamaño descomprimido` (LE). Los kits
llevan mips en el mismo miembro; números/fuentes no.

Con eso, el soporte Kitserver completo en el port es: leer `uni/map.txt` + `config.txt`
(`numbers`, `font.png`, `shorts.num-pal.X`, colores, modelo, cuello...), convertir PNG -> ese
`TEXIMGPACK` de 4096 B (4 bits + paletas) en C, y servirlo como **entrada virtual del AFS** (el
mecanismo de `kserv.c` para caras/pelo), sin tocar el EBOOT. Falta por localizar la tabla de
*kit info* (modelo, cuello, colores) para escribirla como `kservWriteKitInfo`.

Herramienta: `python3 tools/afs_dump.py list <iso> 0_text.afs 5606 5617` y
`... extract <iso> 0_text.afs <entrada> <salida>`.
