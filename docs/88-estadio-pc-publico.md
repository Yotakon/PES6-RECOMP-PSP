# 88 — Estadio de PES 6 PC en el port (Nou Camp): público, pantalla y vallas

Estado al 2026-12-24: **sin commit**, sobre `1a5376d`. Probado solo en el port de escritorio,
no en teléfono. Solo el Nou Camp (estadio 2).

## 1. Fuentes de datos (PC)

`0_text.afs` de PC usa los mismos índices que el de PS2.

| Dato | Entrada |
|---|---|
| Base del estadio | tabla `0xd44970[estadio*6 + noche*3 + clima]`; Nou Camp: 7601 |
| Público, lado A (ranura 14) | base + ba9 (0..3) |
| Público, lado B (ranuras 15, 16, 17) | base + 4 + ba8 |
| Modelos principales | base + 8 |
| Vallas | base + 10 |
| Bancos de público | 6913 / 6914 |
| Textura `0x2b03` (16x16) | 6940 |

`PES6.exe` (sha256 `9d147ab95397cdc4152fe22eeefb8d71b379578686fe8579cc8c913483a75689`) trae
SecuROM; no se toca. Las funciones de público y estadio usadas aquí están fuera de la zona cifrada.

## 2. Conversión

Los scripts de PC **no están en el repositorio**: están en la carpeta de trabajo `scratch/pc/`
de la sesión.

- `pcst.py`: lee el AFS y el modelo PC (firma `0x20040520`): texturas, búferes de vértices,
  índices y comandos (2 = textura, 4 = búfer, 7 = tira, 8 = lista, 10 = subnodo).
- `full_pc.py`: redirige las 11 entradas del estadio a 7601.. y convierte la geometría al
  formato de `tools/ps2/p6_import.py` (normal con Y invertida, `cat = subnodo - 1`).
- `run_pc.py`: genera `stadium_02.p6pak` con las 6 variantes, el banco de público v2 y `0x2b03`.

## 3. Banco de público `P6CR` versión 2

En orden:

1. Cabecera de 16 bytes: `"P6CR"`, versión 2, 32 cuadros, 256x64, primera paleta `0x2928`, 8.
2. 12 paletas de 1024 bytes: `0x2928..0x292f`, plantillas `0x2925`, `0x2926`, `0x2927`, y la de `0x2b03`.
3. 32 cuadros `0x2905..0x2924` (256x64, 8 bits).
4. Segunda capa `0x2930` y `0x2931` (64x64).
5. Píxeles de `0x2b03` (16x16).

El port sigue leyendo la versión 1 (paquetes de PS2) como antes.

## 4. Runtime (`runtime/common/`)

### 4.1 Color del público (`p6mesh.c`)

`crowd_compose()` reproduce `FUN_008971a0` y `FUN_00897300` de PC: 8 paletas según el color de
cada equipo y el nivel de hinchada (ajuste `00d3a9a0`, reparto `00d3a958`).

- Color de equipo: PSP `0x089F5F73/74`. Nivel: `0x089F5F7B/7C`.
- Se recompone cuando cambian (`crowd_teams_update()`).

### 4.2 Capas

| Textura | Qué es | Paleta / cuadro |
|---|---|---|
| `0x2774..0x2777` | público de pie, animado | compuesta, cuadro según el juego |
| `0x2778` | público de pie, fijo | compuesta |
| `0x2779`, `0x277a` | capa plana, patrón fijo `0x2930/1` | ranuras 14..17 → paletas 3, 1, 7, 5 (`00897c50`) |
| `0x2b03` | franjas de grada con colores de equipo | solo con banco v2 |

### 4.3 Visibilidad

- Gancho nuevo `stadium_vis_restore` (`0x0882DD84`): el juego vuelve a mostrar todo en cada
  cuadro antes de ocultar según la cámara. El port solo copiaba las ocultaciones, así que el
  público quedaba oculto para siempre. Afecta también a los estadios PS2.
- **Diferencia con el original, pedida por el usuario:** `0x2774..0x2778` ignoran la ocultación
  por subnodo (`009647a0` en PC, igual en PSP, lo apaga en algunas cámaras). La ocultación por
  ranura se respeta.
- Las vallas (assets 9 y 10) no se ocultan.

### 4.4 Orden de dibujo

Con banco v2, las mallas con mezcla se dibujan en orden de ranura (`layer = ranura + 1`). Antes,
el cerco (ranura 24) se dibujaba primero, escribía profundidad y tapaba al público de pie
(ranuras 14..17).

### 4.5 Pantalla gigante

- La anima el juego: gancho `stadium_screen_step` (`0x08831648`), atlas `0x2751`, ranuras 2 y 12.
- Ventana UV y fundido leídos de `0x089F60DC..E8` (`screen_update()`).
- `ge.c`/`ge.h`: campos nuevos `ad_su`, `ad_ou`, `ad_sv`.
- Se quitó el marcador dibujado por el port; `0x2752` no se dibuja.

## 5. Comprobaciones

- Repetición (cuadro 2990): el público de pie se ve en la tribuna izquierda y las del fondo.
- Los cuadros del público cambian (53 cambios registrados en una repetición, `PES6_CROWD_LOG=1`).
- El paquete PS2 salió idéntico píxel a píxel con la composición de PC y con el público
  siempre encendido. El cambio de orden de dibujo está condicionado al banco v2 y no se volvió
  a comparar.

## 6. Pendiente

- Probar en teléfono y medir el coste de CPU del público.
- Meter los scripts de PC en el repositorio.
- Pancartas por equipo (`0x27d8/9/a`), banco de vallas según tipo de partido y local,
  animación de redes y luces.
- Los otros 35 estadios siguen con la conversión anterior.
- Los colores del público en paquetes PS2 siguen mal (no se tocaron).
