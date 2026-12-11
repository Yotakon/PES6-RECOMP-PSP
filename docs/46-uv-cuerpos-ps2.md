# UV de los cuerpos PS2 de PES 6 frente al cuerpo PSP (2026-12-10)

Herramienta: `tools/ps2/uv_nodos.py` (rama `uv-ps2-nodos`). Mide, pieza a pieza `(nodo, categoría)`, si la UV
del cuerpo PS2 se puede llevar a la UV del cuerpo PSP con una **transformación afín por pieza** (traslación
de celdas, espejo u/v, intercambio de ejes) como alternativa al `transfer_uv` de
`kitserver11/tools/pes6_port/pes6_body_port.py` (punto más cercano sobre el triángulo de la malla PSP).

## Datos

| | PS2 | PSP |
|---|---|---|
| AFS | `~/ps2work/0_text.afs` | `~/pes6data/psp_0_text.afs` |
| Entrada | 1187 | 1220 |
| Bloque | 0 = LOD alto (67 trozos) | 1 = cuerpo LOD alto (73 trozos) |
| Piezas `(nodo, cat)` | 57 | 51 |
| Vértices (posiciones distintas) | 5 128 (2 305) | 2 157 (1 141) |
| Triángulos | 3 672 | 1 771 |
| Nodos | `65 68 6a 6b 6c 6d 6e 70 71 79 7b 7c 7d 82 41a` | `65 68 6a 6e 70 71 79 7b 7c 41a` |

El bloque 0 de la entrada PSP 1220 **no** es el cuerpo: tiene un solo trozo con el nodo `0x70` (8 posiciones,
UV 0..3 × 0..4). El cuerpo está en el bloque 1 (el `--psp-bloque` por defecto).

Unidades (las dos mallas en las mismas): PS2 `u = u16/4096`; PSP `u = (u16-0x8000)/4096`. **1,0 = una
repetición completa de la textura** (una celda de atlas). El error se da en unidades UV y en píxeles con una
textura de 512 (`--tex`, por defecto 512).

## Método

Por cada pieza se calculan caja UV, área UV (superficie de textura que usa, independiente del troceado de la
malla) y celda de atlas de la esquina de la caja. Después:

1. **Vértices comunes** (lo único que confirma la afin): vértices con la misma posición en bruto en la misma
   pieza (`int16` de PS2 == posición PSP redondeada a 1/32768). Con ≥ 3 pares se prueban las 8 variantes
   (espejo u/v × ejes normales/intercambiados), se estima la traslación con la mediana y se mide el error
   máximo y medio por vértice.
2. **Caja** (condición necesaria): una afin de ejes sin escala conserva ancho y alto de la caja, salvo
   intercambio de ejes. Si ninguna de las 8 variantes casa las cajas (±0,02), la afin queda **descartada**.
   Si casa, la traslación sale de las esquinas de las cajas (la pieza no queda confirmada; el modo es `caja`).
3. Clasificación: `identica` / `traslacion de celda` / `traslacion` / `espejo o giro` / `layout distinto` /
   `solo PS2` / `solo PSP`.

Las categorías de PS2 se traducen a las de PSP con el mapa ya comprobado en el conversor:
`40→39`, `41→40`, `53→1`.

## Resultado: 2 piezas afines de 11 compartidas

De las 57 piezas PS2, **46 no tienen pareja** `(nodo, cat)` en esta malla PSP (nodos `6b 6c 6d 7d 82` completos
y categorías que la PSP usa para otras variantes; p. ej. `0x65/2,4,5,9,22,23,25-30,32`). Otras 40 piezas de la
PSP no existen en PS2. Quedan **11 piezas compartidas** y solo **2 encajan con una afin**:

| pieza | nv/tri PS2 | nv/tri PSP | caja PS2 (u × v) | caja PSP (u × v) | área PS2 | área PSP | clase | modo | du, dv | error UV |
|---|---|---|---|---|---|---|---|---|---|---|
| `0x65/0` | 42/72 | 38/68 | 0,594..0,996 × 0,672..0,996 | 0,594..0,996 × 0,672..0,992 | 0,367 | 0,274 | **identica** | vértices | 0,00, 0,00 | **0,0000** (0 px) |
| `0x65/3` | 32/35 | 36/76 | 0,168..0,188 × 0,008..0,992 | 0,004..0,144 × 0,008..0,992 | 0,030 | 0,576 | layout distinto | — | — | — |
| `0x68/0` | 214/385 | 114/206 | 0,004..0,590 × 0,008..0,992 | 0,004..0,938 × 0,001..0,992 | 1,238 | 1,377 | layout distinto | — | — | — |
| `0x68/3` | 114/218 | 32/49 | 0,621..0,844 × 0,008..0,734 | 0,004..0,997 × 0,633..1,890 | 0,303 | 0,283 | layout distinto | — | — | — |
| `0x68/4` | 40/65 | 40/73 | 0,848..0,996 × 0,008..0,367 | 0,004..0,997 × 0,781..1,892 | 0,117 | 0,110 | layout distinto | — | — | — |
| `0x68/7` | 23/26 | 20/25 | 0,004..0,590 × 0,463..0,494 | 0,787..0,881 × 0,633..0,992 | 0,041 | 0,109 | layout distinto | — | — | — |
| `0x68/8` | 23/26 | 21/36 | 0,004..0,590 × 0,463..0,555 | 0,945..0,996 × 0,570..0,617 | 0,120 | 0,007 | layout distinto | — | — | — |
| `0x68/9` | 62/109 | 21/37 | 0,621..0,996 × 0,742..0,935 | 0,945..0,996 × 0,570..0,617 | 0,152 | 0,006 | layout distinto | — | — | — |
| `0x68/30` | 74/114 | 39/82 | 0,065..0,617 × 0,008..0,555 | 0,383..0,996 × 0,633..1,430 | 0,044 | 0,199 | layout distinto | — | — | — |
| `0x70/0` | 72/144 | 24/43 | 0,002..0,328 × 0,004..0,996 | 0,002..0,328 × 0,004..0,996 | 0,777 | 0,594 | **identica** | caja | 0,00, 0,00 | — |
| `0x7b/1` | 116/246 | 30/65 | 0,219..0,984 × 0,016..0,984 | 0,016..0,984 × 0,008..0,992 | 2,841 | 4,344 | layout distinto | — | — | — |

- `0x65/0` es la **única afin confirmada**: 10 vértices con la misma posición en bruto y UV idéntica, error
  máximo **0,0000** unidades UV (0 px). La convención de UV de los dos juegos coincide: no hay que invertir v.
- `0x70/0` (botín) tiene la caja idéntica y la misma celda, pero la malla PSP solo comparte 0 de las 72
  posiciones: compatible con afin, **no confirmada**. Su área difiere un 31 % (más detalle en PS2).
- `0x7b/1` es el caso típico de "misma pieza, otro desplegado": caja PS2 0,765 de ancho frente a 0,968 de la
  PSP; ninguna variante afín casa las cajas.
- **Ninguna pieza compartida cambia solo de celda**: las 11 están en la celda `(0,0)` en los dos juegos. En
  esta pareja PS2↔PSP no aparece ningún caso de "traslación de celdas" como el de las medias (`0x41a`) del
  conversor PS2→PES 2011; las diferencias son de *layout*, no de celda.

## Vértices comunes y error

Con esta pareja de cuerpos el solapamiento de posiciones es mínimo:

- `0x65/0`: 10 de 42 posiciones PS2 (7 con más de un vértice por costura de UV, resueltas por la pareja más
  cercana) → error 0,0000.
- Resto de piezas: 0 posiciones comunes. Probado contra **las 192 entradas de cuerpo de la PSP**
  (1129-1320, bloque 1): el máximo solapamiento global es **46 posiciones de 1 399** (entrada 1320), es decir,
  mallas distintas. Por eso el error UV solo se puede medir en `0x65/0`.

## Total de UV por nodo (por qué no vale "mover de celda")

| nodo | piezas PS2 | áreas PS2 | piezas PSP | áreas PSP | área PS2/PSP |
|---|---|---|---|---|---|
| `0x65` | 15 | 2,21 | 11 | 3,03 | 0,73 |
| `0x68` | 10 | 2,28 | 19 | 3,89 | 0,59 |
| `0x6a` | 1 | 19,28 | 4 | 4,79 | 4,02 |
| `0x6b` | 6 | 0,29 | 0 | — | — |
| `0x6c` | 2 | 0,01 | 0 | — | — |
| `0x6d` | 1 | 85,04 | 0 | — | — |
| `0x6e` | 2 | 155,76 | 2 | 3,00 | 51,91 |
| `0x70` | 2 | 0,89 | 1 | 0,59 | 1,50 |
| `0x71` | 5 | 0,01 | 4 | 0,03 | 0,32 |
| `0x79` | 1 | 23,70 | 3 | 3,57 | 6,63 |
| `0x7b` | 2 | 3,70 | 1 | 4,34 | 0,85 |
| `0x7c` | 4 | 2,23 | 3 | 1,18 | 1,90 |
| `0x7d` | 2 | 0,16 | 0 | — | — |
| `0x82` | 2 | 40,52 | 0 | — | — |
| `0x41a` | 2 | 9,73 | 3 | 4,47 | 2,18 |
| **total** | **57** | **345,81** | **51** | **28,89** | **11,97** |

El cuerpo PS2 usa **12 veces más superficie de textura** que el de PSP porque repite la textura (UV fuera de
0..1): `0x6e/13` ocupa −2,86..3,23 × −3,04..4,13 (área 79,4), `0x6d/15` área 85,0, `0x82/3` 21,5, `0x79/17`
23,7. En estas piezas la celda no significa nada (la textura se repite): basta normalizar la UV módulo 1, no
hay nada que trasladar.

## Estabilidad de las plantillas (por qué la pareja 1187↔1220 es representativa… con matices)

- PS2: las entradas **1185, 1186 y 1187** tienen las **57/57 cajas iguales**. La 1188 (otro tipo de cuerpo) ya
  difiere en 19 de 41 piezas. LOD alto vs LOD bajo de 1187: 34 de 45 cajas iguales; de las 11 restantes, 10
  difieren ≤ 0,07 y la camiseta `0x7b/1` difiere 0,203 (el LOD bajo se desplegó algo distinto).
- PSP: los cuerpos **no** comparten plantilla entre sí: 1220 vs 1200 difiere en 10 de 51 piezas; 1220 vs
  1250/1320 en 19 de 50; el LOD 1 vs LOD 2 de 1220 difiere en 13 de 25. Hay 192 cuerpos PSP y cada variante
  reasigna categorías.
- Comparado PS2 1187 contra **las 192 entradas de cuerpo PSP** (mismo bloque 1), el mejor caso casa solo
  **3 de 12** piezas comparables (`0x65/0` y `0x70/0` entre ellas). No existe un cuerpo PSP con la plantilla UV
  del PS2.
- **LOD bajo** (PS2 bloque 1 contra PSP bloque 2): 3 de 10 compartidas encajan solo por caja (2 `identica` y 1
  `espejo o giro`), ninguna confirmada por vértices. La camiseta `0x7b/1` del LOD bajo **sí** tiene la caja de
  la PSP (0,016..0,984 en los dos), mientras que la del LOD alto es más estrecha (0,219..0,984): el desplegado
  cambia entre LODs en PS2. Si el port puede mezclar LODs por pieza, el LOD bajo da más piezas afines.

## Conclusión operativa para el importador

1. **La afin por pieza no basta para el cuerpo.** Solo 2 de 11 piezas compartidas encajan (`0x65/0`,
   confirmada con vértices y error 0; `0x70/0`, solo por caja). Las otras 9 tienen otro desplegado (anchos de
   caja incompatibles con cualquier espejo/giro), y 46 piezas de PS2 ni siquiera existen en esta malla PSP.
2. **No hace falta tabla de traslación de celdas**: en esta pareja no hay ninguna pieza que cambie solo de
   celda. Las UV de PS2 ya están en la celda `(0,0)` como las de PSP; lo que cambia es el mapa dentro de la
   celda. Ojo: la celda no es el problema porque muchas piezas repiten la textura (UV fuera de 0..1).
3. **Regla práctica**:
   - Si el importador lleva también la **textura de cuerpo de PS2**, usar la UV de PS2 **tal cual** (convención
     idéntica a la PSP, sin invertir v) y no tocar nada.
   - Si tiene que usar la **textura de cuerpo de PSP**, la afin solo sirve para `0x65/0` y `0x70/0`; para el
     resto hay que replegar UV (el `transfer_uv` actual) o re-desplegar la pieza, y validar cada pieza con esta
     herramienta (caja y área) porque no hay correspondencia de vértices que lo garantice.
   - El **botín** (`0x70/0`) es el caso bueno: misma caja y misma celda en los dos juegos; la UV de PS2 se puede
     usar directamente.
4. **Elegir la variante PSP correcta antes de comparar**: los cuerpos PSP difieren entre sí en 10-19 piezas.
   Comparar todos los cuerpos PS2 contra la 1220 (o contra una plantilla fija) da falsos "layout distinto" en
   piezas que en otra variante sí casan. El importador tendría que emparejar cuerpo PS2 ↔ cuerpo PSP por
   variante, no por índice fijo.
5. Los nodos `0x6b 0x6c 0x6d 0x7d 0x82` (46 piezas, accesorios del LOD alto de PS2) **no existen** en el
   cuerpo PSP 1220: si el port los quiere, tienen que venir con la textura de PS2.

## Reproducción

```
python3 tools/ps2/uv_nodos.py                        # mapa completo (57 piezas)
python3 tools/ps2/uv_nodos.py --resumen              # recuentos y totales por nodo
python3 tools/ps2/uv_nodos.py --tsv medidas.tsv      # tabla TSV
python3 tools/ps2/uv_nodos.py --resumen --comparar-ps2 1186
python3 tools/ps2/uv_nodos.py --resumen --comparar-psp 1320
python3 tools/ps2/uv_nodos.py --bloque 1 --psp-bloque 2   # LOD bajos
```

La tabla medida de esta pareja queda en `tools/ps2/medidas_1187_1220.tsv`. Los lectores usados son copias con
cabecera de origen de `~/PES-PSP/kitserver11/tools/pes6_port/` (`pes6_afs.py`, `pes6_models.py`,
`pes6_ps2model.py`); no se ha modificado el original.

## Pendiente

- Comparar las **texturas** de cuerpo de PS2 y PSP (no se han localizado en `0_text.afs`; las 32 entradas
  `0x80000048` parecen plantillas de kit). Si fueran la misma imagen, el desplegado distinto seguiría siendo el
  problema, pero ayudaría a decidir entre "UV de PS2 + textura de PS2" y "replegar".
- Medir el error real del `transfer_uv` actual (distancia al triángulo PSP más cercano) por pieza, para tener
  una alternativa cuantificada cuando la afin no vale.
- Repetir con el cuerpo PS2 de LOD bajo y con los otros cuerpos PS2 (1188, 1184) si el port usa más de una
  variante.
