# Arsenal PS2 — paquete de prueba (sin compilar)

Preparado en `pruebas/arsenal_ps2/`. No hay cambios de código ni build en este
paso: son los datos del partido de prueba con el cuerpo de PS2 y el kit de
Arsenal en layout PS2/PC (512x256, con letras y números).

## Texturas (`texturas/`)

Kit de Arsenal del GDB (layout PS2/PC, el mismo que usa el cuerpo de PS2):

| Carpeta | Qué es | Archivos |
|---|---|---|
| `pa/` | jugador, 1.ª equipación | `all.png` 512x256, `font.png` 256x64 (letras/números), `config.txt` |
| `pb/` | jugador, 2.ª equipación | ídem |
| `ga/` | portero, 1.ª | `all.png`, `font.png`, `all-gloves.png` (64x128), `config.txt` |
| `gb/` | portero, 2.ª | ídem |

`font.png` es la textura de letras y números del kit; `all.png` lleva la
camiseta, el pantalón y las medias en la disposición de PS2/PC.

## Modelos (`modelos/`)

| Archivo | Qué es |
|---|---|
| `body_m71.vif` | cuerpo PS2, modelo **71**, LOD alto (bloque 0, 129 936 B), tal cual del `0_text.afs` de PS2. Para el lector VIF del port. |
| `body_m72.vif` | lo mismo para el modelo **72**. |
| `1200.bin` | equivalente 1:1 para el plugin de PSP: entrada **1200** (modelo 71), UV de PS2 sin transferencia, solo bloque 1 (39 479 B). |
| `1201.bin` | equivalente para la entrada **1201** (modelo 72, 39 599 B). |

Validación del lector del port sobre los dos `.vif`:

```
bloque 129936 B, 11 nodos, 87 trozos, 366 grupos, 3820 vertices, 1055 rachas, 4622 triangulos
nweights: 0:108 2:164 4:73 6:21
```

(El 72 da 4 623 triángulos.) Coincide con el decodificador de Python
(`docs/48-vif-carga.md`).

## Pendiente

- Colocar los `.vif` como `mods/<id>/models/` para que el port los lea al
  arrancar (el lector ya está en la rama `vif-carga`; el dibujo, no).
- Asociar el kit del MOD (estas texturas) al cuerpo PS2 cuando se implemente la
  carga de kits; el modelo y la textura comparten la UV de PS2.
- Compilar y probar en el partido.
