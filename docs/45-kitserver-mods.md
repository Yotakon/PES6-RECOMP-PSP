# 45 — Mods al estilo Kitserver 6 (sin GDB)

Fuente de la lógica: rama `pes6-kitserver` de `Yotakon/PES-PSP` (`pes6-kitserver/src/main.c`, `README.md`,
`docs/formato-pes6-psp.md`, `docs/minikits-kitserver-pc.md`). La estructura sigue Kitserver 6 de PC, sin el nivel `GDB`.

## Carpetas (raíz `/sdcard/PES6Recomp`)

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
