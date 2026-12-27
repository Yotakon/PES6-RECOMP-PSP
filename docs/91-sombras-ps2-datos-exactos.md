# 91 — Sombras dinámicas PS2: recurso 5316, cadenas y luces exactas (26/12/2026)

Resuelve la geometría, el rig y las luces del pase de sombras de jugadores de PES 6 PS2
a partir de `ps2_0_text.afs` entrada **5316** y de los savestates PCSX2/ARMSX2.
Herramienta: `tools/ps2/pes6_ps2_shadows.py` (`blocks`, `state`, `export`; cabecera y `--help`).

## Recurso 5316 (`ps2_0_text.afs`)

Tres bloques de malla (`03 00 FF FF`, 64 B por matriz en `+0x80`):

| Bloque | Papel | Trozos | Triángulos válidos | Posiciones únicas | Matrices de hueso por copia |
|---|---|---:|---:|---:|---:|
| 0 | LOD 0 (cámara cercana / repetición) | 3 | 262 | 144 | 8, 10 y 6 |
| 1 | LOD 1 (partido diurno) | 1 | 114 | 62 | 6 |
| 2 | Noche (4 copias) | 1 | 28 | 18 | 4 |

- **Bloque 0:** matrices 0..14 = `t1_00, t1_01, t1_02, t1_03, t1_04, t1_05, t1_12,
  t1_13, t1_06, t1_07, t1_08, t1_09, t1_10, t1_14, t1_15` (identificadas contra las 19
  matrices de reposo de `body0996`); tabla 2 propia de 6 matrices locales, pares
  `(0,1),(1,2),(1,3),(2,3),(2,4),(3,5)`. Listas de huesos de los trozos (s16):
  - trozo 0: tabla1 `[0,1,2,3]` + tabla2 `[0,1,2,3]` (8 slots, 9 grupos con pesos);
  - trozo 1: tabla1 `[0,1,2,3,5]` + tabla2 `[0,1,2,3,5]` (10 slots, 10 grupos);
  - trozo 2: tabla1 `[2,3,4,5]` + tabla2 `[4,5]` (6 slots, 6 grupos).
  Los trozos 0 y 1 del VIF llevan 16 B de relleno al inicio; el tag DMA apunta a VIF+0x10
  y QWC baja en 2 (157/158 en lugar de 158/159). El trozo 2 empieza directo.
- **Bloque 1:** un trozo, 6 grupos con un solo hueso cada uno; lista `[0,1,2,3,4,5]` =
  `t1_00..t1_05`; 6 matrices por copia; caja de reposo `x -90.4..90.4, y 0..783.2,
  z -85.2..62.2`.
- **Bloque 2:** un trozo, 4 grupos de un hueso; lista `[0,1,4,5]` = `t1_00, t1_01,
  t1_04, t1_05`; 4 matrices por copia; caja de reposo `x -91.2..91.2, y 0..701.8,
  z -65.6..69.6`. Es la plantilla de 18 posiciones / 28 triángulos del dump nocturno.

## Cadenas de sombra en los savestates

Cada copia de sombra es una cadena DMA de 16 B por tag: tag de matriz de luz
(`id=3, qwc=4, addr=matriz`), VIF de relleno, tag de malla (`id=3, addr=VIF`) y tags de
matrices de hueso (`id=3, qwc=4`), tantos como slots tiene el trozo. En el estado:

| Savestate | Día/noche | Bloques referenciados | Copias válidas |
|---|---|---|---:|
| `despejado_dia.p2s` | día, partido | bloque 1 | 6 jugadores × 1 copia (6 huesos) |
| `Noche_despejado.p2s` | noche despejada | bloque 2 | 9 jugadores × 4 copias = 36 cadenas válidas |
| `SLES-54362 (2D2AF931).00.p2s` (subido) | día, repetición cercana | bloque 0 + bloque 1 | 1 jugador con bloque 0 (3 trozos) + 5 con bloque 1 |
| `SLES-54362 (2D2AF931).01.p2s` | menú/otra escena | ninguno | 0 |
| `lluvia.p2s`, `Nieve.p2s` | lluvia / nieve | ninguno | 0 (quads texturados `0x0081`) |

- En `Noche_despejado` hay 52 apariciones de la dirección VIF del bloque 2, pero solo 36
  forman cadenas completas con 4 matrices de hueso y luz; el resto son referencias
  sueltas o copias viejas incompletas en RAM. No contar las 52 como cadenas activas.
- En la repetición subida, el jugador de LOD 0 (profundidad de vista 772,25) usa los tres
  trozos del bloque 0; el jugador contiguo de LOD 1 está a profundidad 775,49 y usa el
  bloque 1. El umbral exacto de LOD no queda fijado con un solo caso; en partido diurno
  normal el bloque 1 es el usado en `despejado_dia`.

## Matriz de luz y proyección

La matriz de luz es la vista de cámara `V` con la fila 1 sustituida por
`Lx * fila0 + Lz * fila2` (filas 0, 2 y 3 idénticas a la vista; residuo máximo medido
`< 3.5e-8`). Con la convención fila-vector de PES (`p @ M[:3,:3] + M[3,:3]`) equivale a
proyectar al suelo `y=0`:

```
x' = x + y * Lx
y' = 0
z' = z + y * Lz
```

- **Día despejado:** una sola proyección con `L = (-1.28, +1.2)` en todas las cadenas
  (partido y repetición).
- **Noche despejada:** cuatro proyecciones por jugador, una por foco. Las parejas
  observadas en cada jugador son `Lx = sx - X/5120`, `Lz = sz - Z/5120` con
  `sx, sz ∈ {-1, +1}` y `(X, Z)` la posición de referencia del jugador en el mundo.
  Ejemplo exacto (jugador con `T=(561.7484, -57.8179, 364.9187)`):
  `Lx ∈ {+0.89028341, -1.10971628}`, `Lz ∈ {+0.92872670, -1.07127298}`; las diferencias
  por eje son exactamente 2.0. En otros jugadores el centro coincide con `-T/5120` a
  ~1e-8 cuando `T` es grande, y difiere hasta ~6 u cuando el hueso raíz animado no está
  en el ancla del nodo; falta confirmar `(X, Z)` contra la posición del nodo del
  savestate (no está en la cadena).
- El balón en los dumps nocturnos usa su malla real (156 triángulos / 80 posiciones),
  4 copias; no es el bloque 2.

## Exportación a P6M

`export` escribe `shadow_lod1.p6m` (86 v / 114 tri) y `shadow_lod2.p6m` (67 v / 28 tri)
en pose de reposo con el `SKEL` de `body0996` (19 huesos `t1_00..t1_18`), pesos rígidos
(u8 128) al hueso `t1` de cada grupo y normales geométricas normalizadas; el bloque 0 no
se exporta aún porque necesita su tabla 2 propia. Verificado con `p6m_lib.py`:
ambos releen como perfil `full`, 19 huesos, 1 sección, 1 material.

## Pendiente

1. Fórmula exacta de alfa por vértice del microcódigo VU1 (altura/profundidad; en GS el
   alfa va de 0 arriba a ~10 abajo en jugadores lejanos y ~22 en el cercano) y estado
   GS completo del pase (negro, `ALPHA=0x44`, `FGT`/`FGE`, `ZTST=ALWAYS`, `ZMSK=0`).
2. Confirmar el umbral exacto de LOD diurno (bloque 0 frente a 1) con más repeticiones o
   el código PS2; usar el nodo del jugador para `(X, Z)` nocturno.
3. Balón (malla real) y lluvia/nieve (quads con textura `0x0081`, UV exactas en
   `docs/66`); integrar el pase en el puente Vulkan y validar en CI/dispositivo.

## Pruebas de la herramienta

```
python3 tools/ps2/pes6_ps2_shadows.py blocks --raw tmp/entry5316.raw
python3 tools/ps2/pes6_ps2_shadows.py state <estado.p2s> --raw tmp/entry5316.raw
python3 tools/ps2/pes6_ps2_shadows.py export --raw tmp/entry5316.raw \
    --body-p6m tmp/bodies_p6m_pc/body0996.p6m tmp/shadow_export
```

Resultados: `blocks` lista los 3 bloques con huesos t1/t2 y 262/114/28 triángulos
válidos; `state` reproduce las filas de la tabla; `export` genera los dos P6M y
`p6m_lib.py info` confirma sus conteos.

## Alfa exacto del microcódigo VU1 (26/12/2026)

La subrutina VU1 en `0x00d6..0x011a` del microcódigo del savestate calcula el alfa
por vértice. `ITOF4`/`FTOI0` son in-place (campo `ft`), y las FMAC `ADDx..` usan
`ft` como escalar broadcast. Resultado:

```
Y_ps2 = (p_raw/16) @ columna_y(matriz_hueso) + T_y   (y negativa hacia arriba)
C     = qword 0x3ef (1007), cargado por un tag previo UNPACK V4-32 n=2 addr 0x3ee
alfa  = trunc( clamp(C.y + C.x * Y_ps2, C.z, C.w) ),  C.z=0, C.w=C.y
```

El tag `C` está en la cadena a `mesh_tag - 0x80` (luz en `-0x40`, malla en `0`), con
payload `(0,0,0,0)` a `0x3ee` y `C` a `0x3ef`:

- Día (bloque 1): `H=100`, `C.x = C.y/100`; `C.y` máximo `28.16` (`{0.2816,28.16,0,28.16}`).
- Noche (bloque 2): `H=80`, `C.x = C.y/80`; `C.y` máximo `32.0` (`{0.4,32,0,32}`).
- `C.y` varía por jugador/distancia (p. ej. replay día: 25.27, 22.93, 7.23, 3.00);
  la curva exacta de `C.y` con la profundidad queda pendiente de ajustar.
- Día despejado `L=(-1.28,+1.2)`; noche `Lx=sx-X/5120`, `Lz=sz-Z/5120` con
  `sx,sz=±1`, donde `(X,Z)` es la posición del jugador en el mundo.

## Cierre exacto (26/12/2026, tarde)

- **Alfa y C:** `C.y = 128*v114*v118`; `C.x = C.y/(H*k)` (`k=1` jugador, `k=4` balón),
  `C.z=0`, `C.w=C.y`. `v118` sale del blob del estadio (subbloque 4, base +0x48):
  `H` en +0x8c, valor cercano +0x94, umbral cercano +0x98, umbral lejano +0x9c, valor
  lejano +0xa0; interpolación lineal entre umbrales (día 0.17..0.22, d 0.2..2.5; noche
  0.15..0.25, d 0.0..2.5) con `d = view_z/focal`. Balón: `v118` fijo al valor cercano.
- **v114:** `clamp(1 - cobertura_rejilla(logic_x, logic_z), 0.3, 1.0)`; después, si
  `(2-d)*2 < 1` y `f26 < 1`, `v114 = max((2-d)*2, f26)` y luego `>= 0`. `f26` viene de
  `FUN_001afdd0`: ángulo `x = trunc(32768*asin(fwd_y_mundo)/pi)` y altura de cámara
  `y = trunc(-5*cam_y_mundo)` en unidades PS2; si `x >= -1849` y `y >= -1849`,
  `f26 = (-1350 - min(x,y))/500`, si no `f26=1`.
- **Rejilla exacta:** `FUN_00186fe0` (interior por tres productos cruzados `>= 0`) y
  `FUN_00186ce0` (peso interpolado por longitudes `|BC|,|Q-B|,|Q-A|,|P-A|`). El
  exportador `p6_import.py` mete la rejilla (type 13) y el blob (type 14) en P6PAK; el
  subbloque de rejilla se recorta a los datos referenciados (dia 8320 B, noche 7216 B).
- **Luces:** día `L=(-1.28,+1.2)`. Noche: la tabla de luces PS2 `0x511250` tiene 4
  entradas tipo 4 con vector `(±5120,-5120,±5120)`; `FUN_001044a0` construye
  `Lx = -(light_x-pos_x)/(light_y-pos_y)` con `dy=-5120`, es decir
  `Lx = sx - X/5120`, `Lz = sz - Z/5120` usando la posición de mundo del nodo (no el
  hueso raíz animado).
- **Bloque 0 exportado:** `pes6_ps2_shadows.py header` añade 258 vértices / 262 triángulos
  con hasta 4 influencias (local por hueso, hueso t1 global 0..18 y peso u8 0..128). Los
  slots de tabla 2 siguen al hueso padre de su par `(frame,padre)`; su deformación es la
  del padre. Datos en `runtime/common/ps2_shadow_data.h`.
- **Balón:** entrada PS2 **39** (156 tri / 80 posiciones; 39/43/47 comparten conteo y
  39 coincide con el dump); el header incluye `ps2_shadow_ball_local/idx`. Savestates:
  día C=(0.0544,21.76) = `Cy/(100*4)`; noche C=(0.24,19.2) = `Cy/80`; `Cy=128*v114*near`
  con `v114` por rejilla y `v118` fijo al valor cercano del blob. Alfas GS coherentes:
  día 21; noche 16..19.
- **Convención de signo:** el mundo P6VK tiene `y` positiva hacia arriba (cuerpo P6M
  0..673, campo en y=0); por tanto `Y_ps2 = -y_mundo`, `alfa = C.y - C.x*y_mundo` y la
  proyección es `x' = x - y*Lx`, `z' = z - y*Lz`. El punto de profundidad es el ancla del
  nodo + `0.512*altura_cm` (cabeza). La nota anterior de "signo invertido" era errónea.

## Mascara 0x81 y lluvia/nublado (27/12/2026)

- El atlas `0x0081` de PSP (entrada 5584, alfa exacto 128x128) se extrae con
  `pes6_shadow_masks.py --psp-entry 5584 --header runtime/common/shadow_mask_psp.h`.
- El puente ya genera esa mascara sin depender de una captura del GE replicando
  `render_pass_world` (`0x08826758`) y su lista de efectos `0x089ECFB0`; el detalle y la
  verificacion en partido de lluvia estan en `docs/92-motor-p6vk-sombras-clima.md`.
- `weather.c` lee ahora el rig vivo real de `0x089AFF10` (huesos 12/13/16) y usa el LOD
  cercano PSP (`obj+0x1ba == 1`) para el vaho.

- **Correccion de ejes P6VK (27/12/2026):** la convencion anterior daba por hecho que los
  ejes x,z de P6VK coincidian con los de PS2; no es asi: el estadio P6M de PS2 se dibuja
  con `stad_model = diag(-1,1,-1)` (giro 180 en Y) para casar con el mundo de los
  jugadores PSP/P6VK. Por tanto la luz diurna PS2 `L=(-1.28,+1.2)` se usa en P6VK como
  `(+1.28,-1.2)` (las sombras caian al lado contrario con el signo anterior). De noche
  las cuatro luces `sx - X/5120` con `sx,sz ∈ {-1,+1}` forman el mismo conjunto tras
  girar 180, asi que no cambian. Verificado en captura headless 8@490 (`cap_shadow_fix`).

- **Signo de y y alfa en P6VK (27/12/2026):** las matrices T1/W del mundo P6VK que usa
  `render_bridge` tienen la **y negativa hacia arriba** (pies ~0, cabeza ~-88; sombra
  `y` de `-88..+3`), igual que `Y_ps2` del VU. Por tanto `alfa = C.y + C.x*y` (no
  `C.y - C.x*y`, que daba alfa constante) y la proyeccion es `x' = x + y*Lx` con la
  `L=(-1.28,+1.2)` de PS2 (en el codigo puente, con `L_p6=(+1.28,-1.2)`,
  `dx = -y*Lx`). Ver captura `cap_shadow_fade` y docs/92. El 27/12 se probo el signo
  opuesto (`L_p6=(-1.28,+1.2)`): las sombras salian a la derecha-abajo
  (`cap_diag2.ppm`, anotado por el usuario como incorrecto) y se restauro
  `(+1.28,-1.2)`; en `cap_fix560.ppm` coinciden en direccion con la captura PS2.
