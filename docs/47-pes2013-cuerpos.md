# 47 — Cuerpos de PES 2013 PC: inventario de huesos y modelos ligeros

Objetivo: para el port nativo, saber **qué modelos KTMDL existen** en `dt0c.img` y
`dt09.img`, cuántos huesos tiene cada uno y si hay cuerpos humanos **por debajo de
19 huesos**. La documentación previa solo recogía 19, 21, 57 y 60.

Fuente (solo lectura): `/sdcard/MODS/Pro Evolution Soccer 2013/img/dt0c.img`
(6 874 entradas, 998 MB) y `dt09.img` (554 entradas, 708 MB). Los datos no se copian
al repo: se leen en el sitio.

## Método

1. `tools/pes2013/pes2013_img.py` (copia de `~/PES-PSP/kitserver11/tools/`) abre el
   AFS y la entrada WESYS (zlib).
2. `tools/pes2013/inventario.py` descomprime **solo hasta donde hace falta**: la
   cabecera del contenedor de trozos y la cabecera de cada trozo. Las entradas de
   textura (`WE00`/DDS) se descartan tras leer 8 bytes, sin descomprimir el DDS.
3. Por cada trozo `KTMDL`:

   | campo | offset |
   |---|---|
   | `boneCount` | +0x18 de la cabecera (0xC0 B) |
   | paquetes | +0x28/+0x2C, 0x60 B cada uno |
   | streams | +0x10/+0x14 del paquete, `streamInfo` 0x20 B |
   | vértices | `numVertex` +4 del `streamInfo`, `stride` +9, `tipo` +0x14 = 0 |
   | índices | stream de tipo 1; nº en +4, datos en `+i32(+0)` |
   | elementos | `elementCount` +0x0A, `elementOffset` +0x0C, 4 B cada uno |
   | pesos | semántica 0x20 (`BLENDWEIGHT`), ids 0x21 (`BLENDINDICES`) |

4. Pesos: los floats son los de `ids[1..]`; `ids[0]` recibe `1 − Σ` (modo `PRIMARY0`
   del importador de Blender). Sin `BLENDWEIGHT`, el vértice es rígido (1 influencia).
   El histograma cuenta influencias con peso > 1e-4.
5. Triángulos: tira/fan con reinicios `0xFFFF` (n−2 por tramo), lista n/3, quads ×2.
6. Un trozo defectuoso se anota y se sigue con el resto de la entrada y del IMG.
7. Barrido real con `taskset -c 0-3 nice -n 19` en segundo plano (~5 min, 0 errores).

Reproducir:

```bash
python3 tools/pes2013/inventario.py \
  --img "/sdcard/MODS/Pro Evolution Soccer 2013/img/dt0c.img" \
  --img "/sdcard/MODS/Pro Evolution Soccer 2013/img/dt09.img" \
  --tsv docs/pes2013/inventario.tsv --json docs/pes2013/inventario.json
python3 tools/pes2013/inventario.py --img ".../dt0c.img" --bones-max 18
```

Resultado del barrido: **8 505 trozos KTMDL** en 4 221 entradas (8 447 en `dt0c`,
58 en `dt09`); **4 076 con menos de 19 huesos** (47,9 %). Ninguno de ellos es un
cuerpo humano completo.

## Familias encontradas

| IMG | unnamed | huesos | trozos | entradas | vértices (min–med–max) | triáng. (med) | uso |
|---|---|---|---|---|---|---|---|
| dt0c | 1–128 | 57 | 256 | 128 | 596–11 207–16 616 | 27 849 | cuerpo con kit, LOD0/1 |
| dt0c | 1–129 | 19 | 129 | 129 | 2 133–6 736–7 127 | 16 557 | cuerpo LOD2 (familia A) |
| dt0c | 131–2130 | 29 | 4 000 | 2 000 | 719–729–769 | 1 688 | caras con rig (ojos, mandíbula) |
| dt0c | 4206–6205 | 3 | 4 000 | 2 000 | 135–402–905 | 1 114 | cabezas (2 LOD) |
| dt0c | 6206–6236 | 5 | 31 | 31 | 690–942–1 042 | 1 939 | botas/guantes |
| dt0c | 6256–6286 | 1 | 31 | 31 | 794–1 050–1 150 | 2 188 | botas/guantes estáticos |
| dt09 | 345–398 | 57 | 18 | 18 | 1 222–2 796–8 071 | 7 017 | cuerpos de staff (con kit) |
| dt09 | 357–382 | 60 | 4 | 4 | 2 141–2 378–2 604 | 5 975 | cuerpo completo (dedos), LOD0 |
| dt09 | 357–550 | 21 | 6 | 4 | 696–1 109–1 889 | 2 684 | entrenador/portero, LOD1/2 |
| dt09 | 361–367 | 19 | 10 | 5 | 696–2 131–5 341 | 5 738 | cuerpo LOD1/2 (familia A) |
| dt09 | 365–367 | 7 | 6 | 3 | 316–325–335 | 623 | calcetines |
| dt09 | 365–367 | 2 | 3 | 3 | 174 | 311 | calcetines LOD |
| dt09 | 112 | 8 | 1 | 1 | 381 | 676 | medalla |
| dt09 | 192 | 45 | 2 | 1 | 3 367–8 009 | 15 156 | personaje no jugador (`ch_*`, 1,30 m) |
| dt09 | 192 | 104 | 2 | 1 | 1 994–3 988 | 5 629 | bandera de *fair play* (tela) |
| dt09 | 192/280/281/282 | 1 | 4 | 4 | 0 | 0 | anclaje KTMDL sin paquetes |
| dt09 | 400 | 70 | 1 | 1 | 6 818 | 18 060 | mascota (`tankamanface`, 1,85 m) |
| dt09 | 282 | 80 | 1 | 1 | 3 646 | 7 176 | objeto de estadio (19×34 m) |

Los grupos con el mismo número de huesos comparten jerarquía. Los 57 de `dt0c`
(kit) y de `dt09` (staff) tienen **la misma tabla de padres** (los 19 primeros son
la familia A y luego añaden brazos/dedos: huesos 19–56). Los 60 y el 70 de `dt09`
comparten los **21 primeros** de la familia B; no son la misma tabla que los 57.

## Modelos con menos de 19 huesos

| IMG | unnamed | huesos | trozos | vértices | triáng. | qué es | evidencia |
|---|---|---|---|---|---|---|---|
| dt0c | 4206–6205 | 3 | 4 000 | 135–905 | 1 114 | cabeza/cara (2 LOD por entrada) | `head_occlusion.psd`, `h_arg0000.psd`, `f_arg0000.psd`, `Hair` |
| dt0c | 6206–6236 | 5 | 31 | 690–1 042 | 1 939 | botas/guantes | `ShoesGlove_A`, `ek0061_*` |
| dt0c | 6256–6286 | 1 | 31 | 794–1 150 | 2 188 | botas/guantes estáticos | ídem |
| dt09 | 365–367 | 7 | 6 | 316–335 | 623 | calcetines | `Socks_B`, `j_uni.psd` |
| dt09 | 365–367 | 2 | 3 | 174 | 311 | calcetines LOD | ídem |
| dt09 | 112 | 8 | 1 | 381 | 676 | medalla | `medal.psd`, `Medal` |
| dt09 | 192/280/281/282 | 1 | 4 | 0 | 0 | anclaje (KTMDL de solo esqueleto) | `boneCount=1`, `packetCount=0` |

**Ninguno es un cuerpo humano**: son piezas (cabeza, calzado, calcetín, medalla) y
anclajes. Los cuerpos reales empiezan en 19 huesos: 19 es el mínimo tanto para
jugadores de campo como para el entrenador (variante de `dt09` 361/362); los 21 son
la variante de staff/portero (rig B, p. ej. `548`/`550`, textura `staff_gk00a`).

## Los cuerpos conocidos (contexto)

| modelo | huesos | vértices | triángulos | pesos 1/2/3/4 | alto bbox |
|---|---|---|---|---|---|
| `dt0c::unnamed_1` chunk 0 (kit LOD0) | 57 | 15 748 | 42 328 | 2 566/4 425/6 450/2 307 | 1,566 m |
| `dt0c::unnamed_1` chunk 1 (kit LOD1) | 57 | 10 411 | 25 877 | 3 282/3 821/2 477/831 | 1,631 m |
| `dt0c::unnamed_1` chunk 2 (kit LOD2) | 19 | 6 736 | 16 557 | 2 733/3 284/711/8 | 1,804 m |
| `dt09::unnamed_357` chunk 0 (manager LOD0) | 60 | 2 604 | 6 446 | 597/1 397/381/229 | 1,627 m |
| `dt09::unnamed_357` chunk 1 (manager LOD1) | 21 | 1 109 | 2 684 | 604/393/100/12 | 1,804 m |
| `dt09::unnamed_357` chunk 2 (manager LOD2) | 21 | 696 | 1 512 | 387/246/59/4 | 1,804 m |
| `dt09::unnamed_365` chunk 0 (staff LOD0) | 57 | 7 835 | 19 805 | 1 886/3 262/2 447/240 | 1,588 m |
| `dt09::unnamed_365` chunk 1 (staff LOD1) | 19 | 5 341 | 12 102 | 2 029/2 631/674/7 | 1,804 m |
| `dt09::unnamed_365` chunk 2 (staff LOD2) | 19 | 2 131 | 5 738 | 962/807/352/10 | 1,804 m |
| `dt0c::unnamed_129` chunk 0 (único LOD) | 19 | 2 133 | 5 728 | 1 006/769/348/10 | 1,804 m |
| `dt09::unnamed_381` chunk 0 | 60 | 2 152 | 5 504 | 928/837/329/58 | 1,622 m |
| `dt09::unnamed_382` chunk 0 | 60 | 2 141 | 5 489 | 994/682/407/58 | 1,622 m |

Comprobado con `pes2013_esqueleto.py`: `dt0c::unnamed_129` chunk 0 y
`dt09::unnamed_365` chunk 2 tienen **la misma jerarquía de 19** que la familia A:

```
[-1, 0, 0, 0, 1, 2, 3, 4, 5, 6, 6, 6, 10, 11, 9, 12, 13, 15, 16]
```

y las mismas texturas (`unim.psd`, `uni_occlusion_d.psd`): son el mismo cuerpo LOD2.
Los 21 de `dt09` (entrenador, portero de staff) usan la jerarquía B.

## Comparación con PSP y PS2

| modelo | vértices | triángulos | huesos |
|---|---|---|---|
| PSP `1220` (cuerpo estándar) | 2 350 | 3 189 | 19 |
| PS2 `1187` LOD alto | 3 070 | 3 672 | 15 nodos |
| PES 2013 `dt0c::unnamed_129` / `dt09::unnamed_365` chunk 2 | 2 131–2 133 | 5 728–5 738 | 19 |
| PES 2013 `dt09::unnamed_365` chunk 1 (LOD1) | 5 341 | 12 102 | 19 |
| PES 2013 `dt0c::unnamed_1` chunk 2 (kit LOD2) | 6 736 | 16 557 | 19 |
| PES 2013 `dt09::unnamed_361/362` chunk 2 (entrenador) | 696 | 1 512 | 19 |
| PES 2013 `dt09::unnamed_357/358` chunk 2 (entrenador, rig B) | 696 | 1 512 | 21 |

## Conclusión

- La afirmación «hay varios modelos con menos de 19 huesos» es correcta en cuanto al
  recuento: **4 076 trozos** (casi la mitad del total). Pero **no son cuerpos**: son
  2 000 cabezas de 3 huesos (×2 LOD), 62 botas/guantes de 1 y 5 huesos, 3 pares de
  calcetines de 2 y 7 huesos, una medalla de 8 y 4 anclajes de 1 hueso sin malla.
- **El cuerpo de jugador más ligero es de 19 huesos**: `dt09::unnamed_365` chunk 2 (o su
  gemelo `dt0c::unnamed_129`, mismo rig y texturas), con **2 131–2 133 vértices y
  5 728–5 738 triángulos**. Frente al PSP `1220` (2 350 v / 3 189 t) baja un 9 % en
  vértices pero sube un 80 % en triángulos por cómo vienen empaquetadas las tiras.
- Si el criterio es el mínimo absoluto y sirve una figura vestida, el cuerpo de
  entrenador de 19 huesos (`dt09::unnamed_361/362` chunk 2) tiene **696 v / 1 512 t**,
  pero es un traje y no vale para jugadores de campo.
- **Recomendación para el port**: partir del cuerpo de 19 huesos de 2 131 v
  (`dt09::unnamed_365` chunk 2 / `dt0c::unnamed_129`), que encaja con los 4 378 clips
  de la familia A de `dt0e`; si el presupuesto de triángulos aprieta, reindexar las
  tiras para acercarlo a los ~3 000 del `1220`, o usar el LOD de entrenador solo para
  banquillo/cuerpo técnico. No hay ningún cuerpo nativo de 15–18 huesos: para bajar
  de 19 habría que fusionar huesos (p. ej. dedos o clavículas), lo que rompe la
  correspondencia con los clips de `dt0e` y obliga a retarget.

## Caveats de rig y UV

- **Dedos**: el rig de 19 no tiene huesos de dedos (manos de manopla); el de 60 sí.
  El de 19 es el que usan los clips de la familia A (4 378), así que es el que más
  animación reutiliza sin retarget.
- **Cabeza**: en el LOD de 2 131 v solo hay texturas `unim`/`uni_occlusion_d`; la
  cabeza va en la malla pero sin textura de cara propia (las caras de 3 huesos son
  piezas aparte). En el port hay que decidir si se pinta la cabeza con la textura del
  cuerpo o se acopla una cara de `dt0c` (4206+) con su propio hueso.
- **Pesos**: 45 % de los vértices son rígidos (1 influencia), 38 % de 2 y 16,5 % de
  3; solo un 0,5 % llega a 4. Un skinning de 2–3 influencias basta.
- **UV**: el KTMDL referencia las texturas por ID a bloques `WE00` de la misma
  entrada; hay que extraer UV0 y atlas propio (o cocer las texturas) antes de meterlo
  en el runtime del port.
- **Triángulos**: el conteo incluye la duplicación de las tiras; el número de
  triángulos únicos tras reindexar será menor.

## Reproducibilidad y procedencia

- `tools/pes2013/inventario.py` (nuevo).
- `tools/pes2013/pes2013_img.py`, `pes2013_mesh.py`, `pes2013_esqueleto.py`: copias
  de `~/PES-PSP/kitserver11/tools/` (repo `Yotakon/PES-PSP`), con cabecera de origen.
- `docs/pes2013/inventario.tsv`: todas las filas (8 505).
- `docs/pes2013/candidatos.tsv`: solo huesos < 19 (4 076).
- El `--json` equivalente (resumen + filas + errores) se regenera con el comando de
  arriba; no se versiona (3,4 MB y datos derivados).
