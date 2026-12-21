# 85 — Cuerpo por defecto de PES 2021 -> P6M (base PES 6 PC)

Conversión del cuerpo por defecto de PES 2021 (`common_package.fpk` + kit
`uniform`) a P6M FULL usando como base el cuerpo **PES 6 PC**
(`assets/bodies/body0996.p6m`, no el de PS2). Sin aproximaciones: todas las
matrices y pivotes salen de `body.skl` y del P6M PC de plantilla.

## De dónde sale el modelo por defecto

El RAR `PES_2021_Body_Model_e_Custom_Player_v3.rar` solo trae piezas
personalizadas de 4 jugadores (Salah 57123, Silva 104226, Konsa 110794, Roque
151517); no es el modelo por defecto. El cuerpo por defecto de PES 2021 está en
el CPK base de PES 2021:

- `dt00_x64.cpk` -> `Asset/model/character/#Win/common_package.fpk`:
  - `/Assets/pes16/model/character/common/body.skl` (esqueleto, 12 560 B)
  - `inner.fmdl`, `arm.fmdl`, `arm_half.fmdl`, `hand_l/r.fmdl`,
    `thigh_*.fmdl`, `socks_*.fmdl`, `pants_*.fmdl`, `spats*.fmdl`,
    `taping.fmdl`, `tights_*.fmdl`, `wristtaping_l/r.fmdl`, `neck.fmdl`,
    `highneck.fmdl` (y variantes clásicas/cap/glove).
  - Los ficheros de 3 vértices/0 triángulos (`pants_in_sub`, `socks_short`,
    `thigh_short`, etc.) son placeholders vacíos.
- `4cc_04_fpc.cpk` -> `Asset/model/character/uniform/nocloth/#Win/`:
  `shirt_out.fmdl` y `pants_014.fmdl` (el resto son placeholders vacíos).

Extracción usada en local (ignorada por git, `tmp/pes2021_body/`):

```bash
python3 tools/pes2021_cpk.py extract "/storage/emulated/0/Download/dt00_x64 (1).cpk" tmp/pes2021_body/dt00 \
    --name "Asset/model/character/#Win/common_package.fpk"
python3 tools/pes2021_fpk.py extract tmp/pes2021_body/dt00/Asset/model/character/#Win/common_package.fpk \
    tmp/pes2021_body/default_common
python3 tools/pes2021_cpk.py extract "/storage/emulated/0/Download/4cc_04_fpc (1).cpk" tmp/pes2021_body/uniform1
```

## `body.skl`

Cabecera de 12 B: `u32 12`, `u32 n=175`, `u32 56`; después `n` registros de
56 B y al final (offset `12 + 56*n`) la tabla de nombres NUL.

- Registro: `u32 nameOffset`, `i32 parent`, `12 float` = matriz **3x4
  fila-mayor** con la rotacion (3x3) y la traslacion global de reposo en la
  ultima columna (`+0x08`, `+0x0C`, `+0x10`).
- Se valida que cada rotacion sea ortonormal de determinante +1.
- Incluye los huesos primarios `sk_*`, los dinamicos `dsk_*` (todos raiz,
  `parent=-1`) y helpers `pos_*`; los dedos `skh_*` y la cara `skf_*` estan en
  `hand_l/r.skl` y `face.skl`, no en `body.skl`.

## Conversion (`tools/ps2/bodies_p6m_pes2021.py`)

```bash
python3 tools/ps2/bodies_p6m_pes2021.py \
    --skl tmp/pes2021_body/default_common/body.skl \
    --template /storage/emulated/0/PES6Recomp/assets/bodies/body0996.p6m \
    -o tmp/pes2021_body/default_body.p6m \
    tmp/pes2021_body/default_common/arm.fmdl \
    tmp/pes2021_body/default_common/hand_l.fmdl \
    tmp/pes2021_body/default_common/hand_r.fmdl \
    tmp/pes2021_body/default_common/thigh_middle.fmdl \
    tmp/pes2021_body/default_common/socks_middle.fmdl \
    tmp/pes2021_body/uniform1/Asset/model/character/uniform/nocloth/#Win/shirt_out.fmdl \
    tmp/pes2021_body/uniform1/Asset/model/character/uniform/nocloth/#Win/pants_014.fmdl \
    "tmp/pes2021_body/PES 2021 Body Model e Custom Player v3/Vitor Roque/151517/nocloth/#Win/sleeve_long_001.fmdl" \
    "tmp/pes2021_body/PES 2021 Body Model e Custom Player v3/Mohamed Salah/57123/nocloth/#Win/bck/sleeve_long_001.fmdl" \
    --skip-material-pieza '*Mohamed Salah*sleeve_long_001.fmdl:uni_sleeve'
```

No se incluye `neck.fmdl`: su malla `skin_head` trae orejas/base de cabeza y
los modelos de cara del port ya las incluyen; ademas las caras P6M ya traen su
propio cuello/pecho. Tampoco se copian las botas de la plantilla PC: quedaban
mal situadas y de proporcion distinta al pie de PES 2021 (y
`common_package.fpk` no trae malla de botas, solo `boots.skl`/`BootsList.bin`).
La opcion `--copiar-boots` del conversor sigue disponible si se quiere añadir
el nodo `0x70` de la plantilla, pero no se usa en el cuerpo por defecto.

Mangas: los CPK descargados traen `sleeve_*` como placeholders vacios; el RAR
de jugadores personalizados si trae la manga larga exterior (Vitor Roque
`151517/nocloth/#Win/sleeve_long_001.fmdl`, 2 mallas `uni_sleeve`, x +-0.62)
y la manga interna (Salah `57123/nocloth/#Win/bck/sleeve_long_001.fmdl`, mesh 2
`uni_sleeve_inner`, 2 229 v / 3 238 tri; se descarta su media manga exterior
`uni_sleeve` con `--skip-material-pieza`). Ambas se convierten con el mismo
metodo exacto.

Pantaloneta: `dsk_hem_i_l/r` estaba mal llevado a pelvis (`t1_01`) y hundia la
entrepierna; su pivote en `body.skl` esta a y=0.793, en el borde de las perneras
como el resto de `dsk_hem_*`, y se mapea al muslo de su lado (`t1_03/02`),
igual que `dsk_hem_ba/f/o_*` y `dsk_hem_l/r`. Corregido en `DSK_SIDE`.

- **Correspondencia exacta** (`PRIMARY`): `sk_belly->t1_00`,
  `dsk_hip->t1_01`, `sk_thigh_r/l->t1_02/03`, `sk_leg_r/l->t1_04/05`,
  `sk_chest->t1_06`, `sk_shoulder_r/l->t1_07/08`,
  `sk_upperarm_r/l->t1_09/10`, `sk_neck->t1_11`, `sk_foot_r/l->t1_12/13`,
  `sk_forearm_r/l->t1_14/15`, `sk_head->t1_16`, `sk_hand_r/l->t1_17/18`.
- Dedos `skh_*` -> mano; cara `skf_*` -> cabeza; dinamicos `dsk_*` -> hueso
  primario que dicta su nombre (`DSK_SIDE`, p. ej. `dsk_hem_*_l -> muslo
  izquierdo`, `dsk_pectoralis_* -> pecho`, `dsk_wrist_* -> mano`); el objetivo
  PES 6 no tiene huesos de simulacion de tela.
- **Geometria** (por defecto forma global exacta; el retarget por hueso de
  abajo solo se activa con `--retarget-huesos` para pruebas de animacion):
  reflexion `B=diag(1,1,-1)` (PES 2021 +z delante -> PES 6 PC -z delante; se
  invierte el winding de triangulos), escala uniforme `s0=419.5150` y traslacion
  del pivote `sk_belly` al pivote `t1_00`; todos los huesos comparten la misma
  transformacion, conservando exactamente la silueta y simetria PES 2021.
  Con `--retarget-huesos` se usa ademas pivote PES 2021 -> pivote `t1` PC; eje
  `u` exacto hueso PES 2021 (pivote->hijo, o columna x de la matriz de reposo
  en mano/pie; reflejado en z), eje `v` del PES 6 PC, giro minimo exacto `R`
  (Rodrigues) `u->v`, escala `sx` en el eje y `s0` transversal:
  - `s0 = pivote y sk_neck PES 2021 / pivote y t1_11 PES 6 PC = 419.5150`.
  - `sx = |v| / |u|` en cadenas con hijo (hace caer cada hijo en su pivote
    `t1`); en pelvis, mano, pie y cabeza `sx = s0`.
  - normales por la inversa traspuesta exacta y normalizadas.
- Pesos FMDL (`use=1/7`, boneGroups) -> peso acumulado por `t1`, top-4,
  normalizado a 128. Posicion `use=0`, normal `use=2` (half4), UV `use=8`.
- Secciones: `--node`/`--cat` (por defecto `0x65/0`). La asignacion exacta a
  categorias de visibilidad PES 6 (camisa, manga, pantalon, medias...) no se
  deduce del FMDL; queda pendiente. No se embeben texturas (los FMDL referencian
  `.ftex/.tga`; el cuerpo por defecto usa las texturas comunes de `dt00`).

## Pruebas

- `default_body.p6m` (9 ficheros: arm, hand_l/r, thigh_middle, socks_middle,
  shirt_out, pants_014, manga larga exterior e interna; sin cuello/orejas ni
  botas): **16 048 v / 27 806 tri / 14 secciones / 10 materiales / 1 108 336 B**;
  `p6m validate --profile full` **PASS** (0 avisos).
- `p6mbody_test tmp/pes2021_body/default_body.p6m`: **PASS** (19 huesos,
  reposo 0.000008, pose 0.000008).
- Prueba de todas las piezas de cuerpo de `common_package` + `uniform1`:
  33 con geometria convierten sin error; las 3 restantes son placeholders
  vacios (`pants_in_sub`, `socks_short`, `thigh_short`).
- BBox resultante: x ±373.4, y 19.0..659.6, z -87.4..53.6 (sin botas ni
  cuello; el pie de PES 2021 acaba en y=19 y el cuello/orejas los aportan los
  modelos de cara P6M del port). La previa final
  `tmp/pes2021_body/default_body_front_close.png` muestra manga larga, manga
  interna y pantaloneta cerrada.
- Previa software: `tmp/p6m render tmp/pes2021_body/default_body.p6m
  tmp/pes2021_body/default_body_front.png --mode solid --view front` (la
  camara por defecto queda lejos; usar `--dist 1.1` para ver el cuerpo
  completo, p. ej. `tmp/pes2021_body/default_body_front_close.png`).

## Variantes de medias, cuello, banda de frio y accesorios

- **Camisa con cuello / sin cuello:** `shirt_out.fmdl` trae la malla
  `uni_collar` (492 v / 276 tri) que es el cuello de la camiseta; por defecto
  va incluida y `--sin-cuello` la omite. Generado
  `tmp/pes2021_body/default_body_sin_cuello.p6m` (15 556 v / 26 976 tri,
  `p6m validate` PASS). El RAR trae variantes de cuello
  `collar_001..131` y `901..913` (p. ej. `collar_105`, 463 v / 238 tri) que el
  conversor admite como FMDL adicional.
- **Banda de cuello para el frio:** es `highneck.fmdl` (accesorio por
  defecto, 204 v / 320 tri, y 1.39..1.60), no `uni_collar`. Variante generada:
  `tmp/pes2021_body/default_body_banda_frio.p6m` (10 piezas, 16 252 v /
  28 126 tri, `p6m validate` PASS).
- **Banda de capitan:** `cap_sleeve_short.fmdl` del `dt00_x64.cpk` antiguo
  (213 v / 314 tri, un solo brazo); `cap_sleeve_long.fmdl` y las variantes
  `*_tight` tambien convierten. Variante:
  `tmp/pes2021_body/default_body_banda_capitan.p6m` (16 261 v / 28 120 tri,
  PASS). El `dt00` nuevo (Data Pack) no trae `cap_sleeve_*`.
- **Medias, 3 tipos** (PES 6 tiene las 3 categorias: cats 5/6/7 en
  `ps2vis.c`, pendiente asignarlas a las secciones P6M): generadas con el
  mismo cuerpo, manga larga+interna:
  - `default_body_socks_long.p6m` (`socks_long.fmdl` por defecto, y .05..0.63):
    16 458 v / 28 574 tri, PASS.
  - `default_body_socks_middle.p6m` (`socks_middle.fmdl` por defecto, y
    .05..0.54; es `default_body.p6m`): 16 048 v / 27 806 tri, PASS.
  - `default_body_socks_short.p6m` (`socks_short.fmdl`; el de
    `common_package.fpk` es placeholder vacio de 3 v, se usa el del RAR
    `Bernardo Silva/104226/#Win/socks_short.fmdl`, 1 304 v/682 tri, y .05..0.49):
    15 912 v / 27 300 tri, PASS.
  `socks_noguard.fmdl` tambien convierte (misma altura que middle, 1 406 v).
- **Resto de accesorios disponibles en `common_package.fpk`:** `spats.fmdl`
  (polainas), `taping.fmdl` (vendas pies), `wristtaping_l/r.fmdl` (vendas
  munecas) y `glove_pl_short_l/r.fmdl` / `glove_pl_long_l/r.fmdl` (guantes de
  jugador). Variante con todo:
  `tmp/pes2021_body/default_body_accesorios.p6m` (17 piezas: banda frio +
  banda capitan + polainas + vendas + guantes, 21 667 v / 36 568 tri, PASS).
- **Guantes de portero:** no estan en `dt00_x64.cpk`; la comunidad los ubica en
  `dt33_g4.cpk` -> `Asset/model/character/glove/gNNN/#Win/glove.fpk`
  (extraible con `tools/pes2021_fpk.py` y convertible con
  `bodies_p6m_pes2021.py` cuando se aporte el CPK/FMDL).
- **DLC PES 2020 (`PES2020-DLC1.7z`, `dt80_100E_x64.cpk`)**: extraido a
  `tmp/pes2021_body/dlcs/dt80_100E_x64.cpk`. Contiene botines
  `Asset/model/character/boots/k4012|k4032|k5012|k5032/#Win/boots.fpk`
  (`boots_edit.fpk` y FTEX) y actualiza `common/character0/model/character/
  glove/GloveList.bin` (1572 B) y `common/etc/pesdb/Glove.bin`, pero **no**
  trae ningun `Asset/model/character/glove/gNNN/#Win/glove.fpk`.
- **Accesorios** (archivos por defecto de `common_package.fpk`):
  `spats.fmdl` (polaina), `taping.fmdl` (vendas en los pies),
  `wristtaping_l/r.fmdl` (vendas en las munecas), `glove_pl_short_l/r.fmdl`
  (guantes; existe tambien `glove_pl_long_l/r.fmdl` con puno largo).
  Generado `tmp/pes2021_body/default_body_accesorios.p6m`
  (15 piezas, 21 250 v / 35 934 tri, `p6m validate` PASS).
  En los CPK disponibles no hay una malla de guante de portero distinta:
  `GloveList.bin`/`Glove.bin` no referencian otro FMDL y en
  `common_package.fpk` solo estan `glove_pl_short/long` y
  `arm_glove`/`inner_glove` (mangas/brazos, no mano de portero).

## Previa del modelo original PES 2021 (sin retarget)

`bodies_p6m_pes2021.py --original` escribe un P6M de previa con la geometria
tal cual del FMDL (coordenadas/orientacion PES 2021, pose A, sin SKEL/pesos).
Como en PES 2021 el frente es +z, para verlo de frente en `p6m render` se usa
`--view back`:

```bash
python3 tools/ps2/bodies_p6m_pes2021.py --original \
  --skl tmp/pes2021_body/default_common/body.skl \
  --template /storage/emulated/0/PES6Recomp/assets/bodies/body0996.p6m \
  --skip-material-pieza '*Mohamed Salah*sleeve_long_001.fmdl:uni_sleeve' \
  -o tmp/pes2021_body/default_body_ronaldinho_original.p6m \
  <mismas piezas de cuerpo/manga> \
  "$M/fpk/face_high.fmdl" "$M/fpk/hair_high.fmdl" "$M/fpk/oral.fmdl"
tmp/p6m render tmp/pes2021_body/default_body_ronaldinho_original.p6m \
  tmp/pes2021_body/default_body_ronaldinho_original_frente.png \
  --mode solid --view back --size 700x900 --dist 1.1
```

Previa de frente: `default_body_ronaldinho_original_frente.png` (22 175 v /
37 464 tri, PASS; cabeza PES 2021 en su sitio original). El cuerpo solo:
`default_body_original_frente.png`.

## Cara de Ronaldinho sobre el cuerpo

```bash
C=~/.cache/pes6-recomp/pes2021_comun/2012ea3260675f80
M=/data/data/com.termux/files/usr/tmp/opencode/pes20src/mod_134845
python3 tools/cara/pes2021_a_p6m.py "$M" tmp/pes2021_body/ronaldinho_body.p6m \
  --cuerpo tmp/pes2021_body/default_body.p6m \
  --face-diff "$M/fpk/face_diff.bin" \
  --ojos-fmdl "$C/eye_new.fmdl" --ojos-ftex "$C/cm_eyes0_def_bsm.ftex" \
  --ojos-color-ftex "$C/eye_color_sub_01_brown.ftex" \
  --oral-fmdl "$M/fpk/oral.fmdl" --oral-ftex "$C/oral_bsm.ftex" \
  --pestanas-ftex "$C/face_eyelash_alp.ftex" --piel-tono 1
```

Resultado: `tmp/pes2021_body/ronaldinho_body.p6m` (21 322 v / 35 793 tri /
20 secciones, 6 texturas, `p6m validate` PASS con 12 triangulos degenerados
heredados de la cara; previa `ronaldinho_body_front.png`). Se eligio
`--piel-tono 1` (trigueno) como el preset oficial usado antes para 1044.
`fmdl_cabeza.py` conserva la normal autorada exacta cuando la normal
geometrica de un vertice recolculado es cero (triangulos degenerados), en vez
de escribir un vector nulo o inventado.

**Ajuste exacto cara-cuerpo PES 2021 (por que se veia piel sobre la camiseta):**
el flujo PSP de `fmdl_cabeza.py` coloca la cara con `sxz=0.94`, `pitch=8`,
`offset` calculado para el cuello de la plantilla PES 6, pero nuestro cuerpo
PES 2021 usa el retarget exacto de `bodies_p6m_pes2021.py` (s0=419.515,
`T[16]` con giro de -9.6832 grados sobre X). Con la pieza 0 completa esos
parametros dejaban el pecho/neck PES 2021 fuera de la camiseta (parche de piel).
Parametros exactos derivados de `T[16]` y de la formula de `a_cuerpo`:

```bash
python3 tools/cara/pes2021_a_p6m.py "$M" tmp/pes2021_body/ronaldinho_body_cuello_exacto.p6m \
  --cuerpo tmp/pes2021_body/default_body.p6m --sin-corte --sin-auto-ajuste \
  --escala-xz 0.9544328 --offset "1.8834,717.1798,2.6415" --pitch -9.6832 \
  --face-diff "$M/fpk/face_diff.bin" \
  --ojos-fmdl "$C/eye_new.fmdl" --ojos-ftex "$C/cm_eyes0_def_bsm.ftex" \
  --ojos-color-ftex "$C/eye_color_sub_01_brown.ftex" \
  --oral-fmdl "$M/fpk/oral.fmdl" --oral-ftex "$C/oral_bsm.ftex" \
  --pestanas-ftex "$C/face_eyelash_alp.ftex" --piel-tono 1
```

Resultado: `tmp/pes2021_body/ronaldinho_body_cuello_exacto.p6m` (21 245 v /
35 896 tri, 0 degenerados, `p6m validate` PASS 0 avisos; previa
`ronaldinho_body_cuello_exacto_front.png`), con la piel del cuello/pecho ya
dentro de la camiseta y el cuello asomando por la abertura.

**Animacion de la camiseta PES 2021:** los FMDL de camisa/manga traen huesos
dinamicos `dsk_*` (simulacion de tela) y no traen el clip de animacion; el
FMDL solo contiene la pose de reposo. El conversor colapsa esos huesos al
hueso primario (`DSK_SIDE`), asi que el resultado es estatico en reposo. El
desajuste anterior era de colocacion cara-cuerpo (arriba), no de la animacion
de tela; para reproducir la deformacion de tela haria falta el sistema de
simulacion/clips de PES 2021, que no viene en los FMDL.

**Ronaldinho con la pieza completa (cuello/pecho PES 2021, sin corte):** el
mismo comando con `--sin-corte` (down 16, sxz 0.94, ox 1.0, oz 5.0) genera
`tmp/pes2021_body/ronaldinho_body_cuello_completo.p6m`:
**21 245 v / 35 896 tri / 20 secciones / 16 materiales / 6 texturas / 15
morphs / 12 700 832 B**, bbox y 19.0..749.9; `p6m validate --profile full`
**PASS (0 fallos, 0 avisos, 0 degenerados)**; previa
`ronaldinho_body_cuello_completo_front.png`. La pieza 0 completa de PES 2021
(368 tri, cuello+pecho) se conserva entera y el cuerpo convertido no pierde
secciones: `fmdl_cabeza.py --sin-corte` solo elimina la seccion de cuello de
la plantilla PS2 (`node 0x65, cat 0, material default`), no las secciones
0x65/0 de nuestro cuerpo con materiales propios.

## Animaciones de cuerpo PES 2021 (`dt13_all.cpk`)

Localizado en `/storage/emulated/0/Download/dt13_all.cpk` (50 MB). Extraido con
`tools/pes2021_cpk.py` a `tmp/pes2021_body/dt13/`:

- `common/anime/FoxAnim/Body/body_anime_file0..9.mtar` (10 archivos, ~26 MB)
- `common/anime/FoxAnim/Body/CharacterAssets/{body_anim_skel.ask,
  body_high_skel.ask,body_render_skel.ask,body_skel.frig}`
- `common/anime/Mbinfo/json/anim_infos.json` (15.7 MB)

Formato: cada `.mtar` contiene clips `.gani` (huesos del rig PES 2021:
`sk_root_hip`, `dsk_hip`, `sk_thigh_l/r`, `sk_leg_l/r`, `sk_foot_l/r`,
`sk_belly`, `sk_chest`, `sk_neck`, `sk_head`, `sk_shoulder_l/r`,
`sk_upperarm_l/r`, `sk_forearm_l/r`, `sk_hand_l/r`). Lector de la comunidad:
`jhnzbdev/pes-gani` (clonado en `tmp/pes2021_body/pes-gani`, no versionado):

```bash
B=tmp/pes2021_body/dt13/common/anime/FoxAnim/Body
python3 tmp/pes2021_body/pes-gani/pes_gani/__main__.py list \
    "$B/body_anime_file6.mtar" --named-only --limit 25
python3 tmp/pes2021_body/pes-gani/pes_gani/__main__.py names \
    "$B/body_anime_file6.mtar" --verify
python3 tmp/pes2021_body/pes-gani/pes_gani/__main__.py export \
    "$B/body_anime_file0.mtar" --all \
    --skeleton "$B/CharacterAssets/body_anim_skel.ask" \
    --rig "$B/CharacterAssets/body_skel.frig" -o tmp/pes2021_body/anim_json_test
```

Verificado: `body_anime_file6.mtar` tiene 439 clips (426 con nombre);
`body_anime_file0.mtar` exporta 432 clips a JSON (p. ej.
`dm_oop_gk_idle_0_0_idle_walkCheer_03`: 122 frames, 30 fps, 20 huesos +
`sk_root_hip`, `root` con traslacion). En `anim_json_test/` quedan los JSON de
prueba. El `idle` base esta en `body_anime_file5.mtar` (`idle`, hash
1536971937, clip de 5040 B).

## Reimplementacion de la conversion teniendo en cuenta las animaciones (20/12/2026)

### Rig real PES 2021: ask T-pose, render ask y bind A-pose

- `body_anim_skel.ask`: 20 huesos (`sk_root_hip` + `dsk_hip`, piernas, columna,
  brazos), **reposo T-pose** con rotaciones locales identidad y traslaciones
  `pos` en coordenadas de mundo/padre (sin giro). Los canales `.gani` (JSON de
  `pes-gani`) son rotaciones locales **sobre este ask**: la pose mundial sale de
  componer `pos` + cuats locales en el orden del ask. Leer la pose usando las
  rotaciones locales de `body.skl` (A-pose, ejes de hueso) da brazos cruzados.
- `body_render_skel.ask`: los `rot` de cada registro son la **orientacion global
  T-pose** `B_T` del hueso (no local); `pos` son los offsets locales de la
  malla; su FK global coincide con `body_anim_skel` en T-pose salvo el origen y
  0.1306 u (colocacion de raiz). `body.skl` es el bind **A-pose** de la malla
  FMDL: mismos offsets locales, orientaciones globales `B_A` giradas en
  muslo (~7 grados) y brazo (~45 grados).
- El motor lleva la malla A-pose a la pose animada con
  `S_j = [D_j * B_T_j | t_anim_j] * inv(W_A_j)`, donde `D_j` es la rotacion
  mundial de la animacion relativa a T-pose.

### Retarget exacto a la malla ya convertida a P6

`bodies_p6m_pes2021.py` aplica a la malla A-pose el retarget por hueso
`F_j = R_j * B` (`B = diag(1,1,-1)`, `R_j` giro minimo de la direccion del
hueso A-pose a su pivote P6). Eso equivale a convertir la malla T-pose de PES
2021 con `Q_j = F_j * (B_T_j * B_A_j^T)^T = R_j * B * B_A_j * B_T_j^T`
(ortogonal, det -1 por la reflexion; conjuga rotaciones a rotaciones propias).
La animacion sobre el P6M se obtiene con:

```
K_j = Q_j * D_j * Q_j^T
M6_j = [K_j * W6_j_R | W6_j_t]
q_j = rot(inv(M6_padre) * M6_j)      (path=1, huesos t1_00..t1_18)
```

En `D_j = I` la malla queda exactamente en el reposo P6 (`K_j = I`). La raiz
(`path=0`, t1_00) traslada el pivote `sk_belly` con la parte lineal exacta de
`T_0` (reflejo, escala axial/transversal y `R_0`).

### Herramienta `tools/ps2/pes2021_anim_to_p6m.py`

```bash
C=tmp/pes2021_body/dt13/common/anime/FoxAnim/Body/CharacterAssets
B=tmp/pes2021_body/dt13/common/anime/FoxAnim/Body
# exportar un clip con pes-gani (ej. feint arcoiris de file2)
python3 tmp/pes2021_body/pes-gani/pes_gani/__main__.py export \
  "$B/body_anime_file2.mtar" --name feint_rainbowflick_0_3_000_y0_ver20 \
  --skeleton "$C/body_anim_skel.ask" --rig "$C/body_skel.frig" \
  -o tmp/pes2021_body/anim_clips
python3 tools/ps2/pes2021_anim_to_p6m.py \
  tmp/pes2021_body/default_body.p6m \
  tmp/pes2021_body/anim_clips/idle.json \
  tmp/pes2021_body/default_body_idle.p6m \
  --skl tmp/pes2021_body/default_common/body.skl \
  --template /storage/emulated/0/PES6Recomp/assets/bodies/body0996.p6m \
  --ask "$C/body_anim_skel.ask"
tmp/p6m render tmp/pes2021_body/default_body_idle.p6m out.png \
  --mode solid --view front --size 700x900 --dist 1.1 --anim 0 --time 0.0
```

Opciones: `--render-ask` (por defecto junto a `--ask`), `--name NOMBRE`
(por defecto el del JSON). Valida que el P6M tenga `t1_00..t1_18` en orden y
que el ask sea topologico; escribe `ANIM` con todos los fotogramas
(`frames+1` claves @ 30 fps, 20 canales) y revalida con `p6m validate`.

### Pruebas reales

- `default_body_idle.p6m` (`idle` de `body_anime_file5.mtar`, 42 frames /
  1.40 s, 20 canales): **1 125 952 B**, `p6m validate --profile full` **PASS**
  (0 fallos, 0 avisos), 19 huesos / 1 animacion. Previa en 3 fotogramas
  (`tmp/pes2021_body/idle_v3_grid.png`, render f0/f20/f40): postura natural
  con brazos bajos y ligeramente al frente, tronco y piernas como el idle
  original, sin pie desenganchado.
- Otros clips exportados y convertidos, todos `p6m validate` **PASS**:
  `idle_0_1_walk_000_relax` (77 frames), `dribblerun_2_0_f135_out_ver01`
  (27 frames), `feint_rainbowflick_0_3_000_y0_ver20` (46 frames, el arcoiris),
  `feint_scissorsin_0_3_000_out` (40 frames). Rejillas de 6 fotogramas en
  `tmp/pes2021_body/grid_*.png`; deforman de forma coherente (sprint, cambios
  de direccion, tijera y arcoiris) con la malla convertida.
- Errores descartados durante la verificacion: usar `body.skl` como rest de los
  canales cruza los brazos; usar solo `body_anim_skel` sin `body_render_skel`
  descuelga botines/pies; ignorar la diferencia A/T y la escala explicita en la
  raiz desplaza el cuerpo. La formula con `Q_j` y `T_0` los corrige sin ajustes.

## Bins de `PES2020PlayerEditorv1.7z` (descargas)

Extraidos a `tmp/pes2021_body/pes2020editor/`. Los `.bin` de `Data/.../pesdb`
llevan cabecera de 16 B `ff 10 81 57 45 53 59 53` + `u32 comprimido` +
`u32 original`, y desde `+0x10` un flujo **zlib**:

- `Player.bin`: 1 265 677 B -> 5 954 832 B; nombres/atributos de jugadores.
- `Boots.bin`: 951 B -> 11 248 B = 37 botas x 304 B (IDs de `Res/Boots.ini`
  0051..7021).
- `Glove.bin`: 481 B -> 2 652 B = 13 guantes x 204 B (IDs de `Res/Gloves.ini`
  001..901).
- `BootsList.bin` (dt33): 159 368 B; `GloveList.bin` (dt33): 3 776 B.
- `PlayerAppearance.bin`: 1 207 200 B (sin cabecera zlib; formato pendiente).

`Res/readme.txt` del editor solo documenta Player.bin: nombre, dorsal,
nacionalidad, altura, peso, posiciones, stats, skills, estilos COM y motions;
no menciona grosor de pierna/cintura. `BootsList/GloveList` de dt33 son las
listas de modelos; los FMDL de guantes de portero siguen en
`dt33_g4.cpk/Asset/model/character/glove/gNNN/#Win/glove.fpk`.

## Hombros y ajustes por jugador

- **Hombros bajos:** la plantilla PES 6 PC tiene el pivote de hombro
  (`t1_09/10`, y=602.72) 40.0 u por debajo del cuello (`t1_11`, y=642.72);
  PES 2021 tiene 0.0651 m (27.3 u a s0=419.5) entre `sk_upperarm` (1.4671) y
  `sk_neck` (1.5321). El retarget exacto lleva cada hueso a su pivote PES 6,
  por eso la linea de hombro queda mas baja que en PES 2021; no se corrige a
  mano porque seria inventar otra escala/pose.
- **Ajustes por jugador (grosor de pierna, cintura, etc.):** no estan en los
  FMDL (geometria/pesos) ni en `body.skl`; son datos de la base de apariencia
  de PES 2021 y el juego los aplica al esqueleto/malla en runtime. Los CPK
  descargados (`dt00_x64*.cpk`, `4cc_04_fpc*.cpk`) solo traen el cuerpo
  comun y `GloveList/BootsList`; no traen la tabla de apariencia por jugador.
  Ahora mismo el conversor usa solo el cuerpo comun por defecto; para leer
  grosor de pierna/cintura habria que incorporar esa base y la regla exacta
  con la que PES 2021 escala huesos/vertices (no se inventa).

## Hueco de hombro/axila (sleeves)

El torso `shirt_out.fmdl` de `4cc_04_fpc.cpk` es solo torso + cuello
(`x +-0.22`); el brazo `arm.fmdl` empieza en `x +-0.23`, por lo que queda un
hueco sin hombro/manga. En los CPK disponibles (`dt00_x64*.cpk` y
`4cc_04_fpc*.cpk`) los `sleeve_*` son placeholders de 1218 B (3 vertices,
0 triangulos). Se cerraron con las mangas reales del RAR (larga exterior de
Vitor Roque + interna de Salah, ver comando y pruebas arriba).

## Manos, camisa encajada y ajuste camisa/pantalon (20/12/2026)

### Manos: rig de dedos PES 2021 y pose horneada

- `dt13_all.cpk` trae el rig de manos: `common/anime/FoxAnim/Hand/
  CharacterAssets/{hand_anim_skel.ask, hand_render_skel.ask,
  pes_human_hand_141203.frig}` y 162 clips en `Hand/Animations/*.gani`
  (`normal.gani`, `relax.gani`, gestos). `hand_anim_skel.ask` es **version 2**
  (cabecera 16 B: `u32 2, u32 20, u32 0, u32 0`; 20 registros de 28 B
  `nameOff, parent, pos[3], pad`; tabla de 20 cuaterniones globales 16 B y
  nombres NUL). `frig` mapea 21 unidades / 23 canales a los 20 huesos `skh_*`.
- Los huesos de dedos de `hand_l/r.fmdl` usan el bind del ask en el frame local
  de `sk_hand_l/r` de `body.skl`: `p_fmdl = p_hand + R_hand * p_ask`
  (`hand_r` con espejo z en local). El hueso raiz del ask es `skh_hand_l`; los
  dedos son `skh_{thumb,index,middle,ring,pinky}_{mata,mcp,pip,dip}_l`.
- Nuevo `tools/ps2/pes2021_mano.py` (`--help`): lee ask v1/v2, `.frig` y `.gani`
  y da el cuaternion local por hueso (`--ask --frig --gani [--frame]`).
  Probado con `normal.gani`: 1 fotograma, 20 huesos con rotacion.
- `bodies_p6m_pes2021.py` admite `--manos-ask`, `--manos-frig`,
  `--manos-clip` y `--manos-frame`; hornea la pose de dedos en `hand_l/r.fmdl`
  antes del retarget (transformacion local por hueso de dedo; muñeca/antebrazo
  intactos). Verificado en ambos lados con `normal.gani`: desplazamiento local
  identico izquierda/derecha (max 0.0537 m, caja local
  `[-0.037,-0.048,-0.028]..[0.162,0.065,0.055]`), dedos relajados en vez de
  extendidos; previa `tmp/pes2021_body/handcrop_default_body_idle.png`.
  Al colapsar los dedos a `t1_17/18` no hay huesos de dedo animables en el rig
  PES 6 de 19 huesos; queda como pose natural fija (sin dedos rigidos abiertos).

### Camisa suelta / encajada y pantalon correcto

- Modelos PES 2021: `shirt_out.fmdl` (camisa suelta, con malla interior y
  `uni_collar`), `shirt_in.fmdl` (camisa encajada; mismo fichero en Salah 57123
  y Roque 151517, md5 `924d32dc...`, bbox y 1.0405..1.5484 m, material
  `uni_shirts.001`, 1242 v / 648 tri) y pantalones `common/pants_out_sub.fmdl`
  (camisa suelta, 790+336 v) / `pants_out_inner_sub.fmdl` (camisa encajada,
  mismas posiciones 790+336 v). **`pants_014.fmdl` de `4cc_04_fpc` atraviesa
  `shirt_out` ya en el modelo fuente A-pose** (parches verdes en cintura al
  renderizar solo esos FMDL); no es el pantalon que casa con `shirt_out` en el
  juego normal.
- Correccion en `bodies_p6m_pes2021.py`:
  - `t1_01` (cadera) comparte pivote con `t1_00` en la plantilla P6 PC, pero en
    `body.skl` `dsk_hip` y `sk_belly` estan separados 0.104 m; se usa la misma
    transformacion geometrica de `t1_00` para `t1_01` (antes los vertices de
    cadera se desplazaban 43 u respecto a barriga y abrian la ropa).
  - Ajuste de capas por trazado de rayos horizontales (sin simulacion runtime):
    - 384/804 vertices de `pants_out_sub` tapados por `shirt_out` copian los
      pesos t1 de la camisa (nunca salen a traves de la camisa suelta).
    - 167/1242 vertices de `shirt_in` tapados por el pantalon copian los pesos
      del pantalon (la camisa encajada no asoma por el pantalon).
    Desactivable con `--sin-ajuste-capas`.
  - Nueva opcion `--mat-nodo MATERIAL:NODO:CAT` (repetible) para categorias
    PES 6; camisa suelta/cuello -> nodo `0x68` cat `0x14` (20); camisa encajada
    -> nodo `0x68` cat `0x13` (19), las mismas categorias que alterna la
    visibilidad PES 6 (`ps2vis.c` / `docs/79`).
- Ficheros generados y validados (`p6m validate --profile full` PASS 0 avisos):
  - `tmp/pes2021_body/default_body.p6m` (= `default_body_untucked.p6m`):
    camisa suelta + `pants_out_sub`, 16 034 v / 27 792 tri / 14 secciones /
    11 materiales / 1 107 600 B. `p6mbody_test`: PASS 19 huesos, 16 229 v,
    3 lotes, error 0.000008.
  - `tmp/pes2021_body/default_body_tucked.p6m`: `shirt_in` +
    `pants_out_inner_sub`, 15 127 v / 26 022 tri / 11 secciones / 9 materiales /
    1 042 544 B, PASS.
  - `tmp/pes2021_body/default_body_ambas.p6m`: las dos camisas con sus
    categorias `0x13/0x14` (para runtime PES 6), 17 276 v / 29 736 tri /
    15 secciones / 12 materiales / 1 190 656 B, PASS.
  - `default_body_idle.p6m` (1 125 216 B), `default_body_tucked_idle.p6m`
    (1 060 160 B), walk 77 f y feint arcoiris 46 f: todos `p6m validate` PASS.
  - Previas sin atravesamientos: `tmp/pes2021_body/preview_untucked_tucked.png`
    (capas coloreadas, camisa suelta y encajada en reposo/idle),
    `final_grid_idle/walk/rainbow.png` y `handcrop_default_body_idle.png`.
- Cloth FX 1.1-rc (`Cloth_FX_1.1-rc.zip`): mod Sider 7 (Lua + DLL x86_64
  `cloth_fx.dll` + 235 `.clmesh`: 153 collar, 17 pants, shirt_in/out, mangas,
  sub-partes). Su logica de ajuste: camisa suelta por fuera del pantalon
  (el pantalon nunca sale a traves), camisa encajada dentro, pantalon ajustado
  a muslos, `cloth_thick=0.004 m`, `skin_front=0.024 m`, `neck_loose=0.002 m`,
  `collar_follow=1`, `shorts_whole=1`. Se aplica su logica de capas/ajuste al
  modelo convertido; la simulacion de tela del DLL no se porta, se replica en
  `tools/ps2/pes2021_cloth_preview.py` a partir de sus `.clmesh` y su `.ini`
  (ver seccion siguiente).


## Manga corta y animacion de camiseta con Cloth FX (20/12/2026)

### Modelo manga corta

- No hay manga corta real en `4cc_04_fpc` (placeholders de 1218 B); si en el
  RAR de jugadores: `Bernardo Silva/104226/nocloth/#Win/sleeve_short_001.fmdl`
  (665 v / 1110 tri, material `uni_sleeve`, ambas mangas en una malla; 002 y
  004 iguales en tamano) y `Vitor Roque/151517/nocloth/#Win/sleeve_short_001/002`.
- Generado `tmp/pes2021_body/default_body_manga_corta.p6m` cambiando
  `sleeve_long_001` por `Bernardo Silva/.../sleeve_short_001.fmdl`, con camisa
  suelta + `pants_out_sub`, pose de manos `normal.gani`, `uni_sleeve` en nodo
  `0x68` cat `0x03` y camisa en `0x68` cat `0x14`: **12 964 v / 22 972 tri /
  12 secciones / 10 materiales / 902 240 B**, `p6m validate --profile full`
  PASS 0 avisos. `manga_corta_idle.p6m` (idle embebido): 919 856 B, PASS.
  Previa en `tmp/pes2021_body/preview_manga_corta_idle.png`.

### `.clmesh` de Cloth FX (formato leido)

- Cabecera 0x24 B: `CLMESH2\0`, u32 nverts, nindices, nparts, 4 u32 extra.
- Bloque A: `nparts * 0x54` B; cada parte son 21 u32 con
  `(inicio_indices, n_indices, inicio_vertices, n_vertices, ...)` al principio.
- Bloque B: `nverts * 40` B (`pos3 f32, normal3 f32, 2 f32, uv2 f32`).
- Bloque C: `nindices * u16`; los indices de cada parte son **locales a la
  parte**: hay que sumar `inicio_vertices` de esa parte. Sin esa suma se
  conectaban vertices de torso y bajo (aristas de hasta 0.69 m); corregido,
  todas las aristas miden 0.004..0.047 m y coinciden con los triangulos FMDL
  (winding fuente invertido respecto a la normal, igual que en FMDL).
- Chunks finales: `VB1` (`nverts*32` B, normales/UV en half float), `ROOM`
  (`nverts*4` B float32: holgura de la prenda al cuerpo, 0.001..0.05 m) y `PCS`
  (12/36 B en cuello/mangas). Probado `shirt_out`: 1321 v / 2344 tri; tras
  soldar posiciones duplicadas quedan 1230 vertices y 3576 aristas.

### Herramienta `tools/ps2/pes2021_cloth_preview.py`

- Lee el P6M con ANIM, mapea los vertices del `.clmesh` a las secciones
  `uni_shirts` del P6M via `shirt_out.fmdl` (posiciones exactas), toma los
  parametros de `cloth-fx.ini` (`cloth_spring`, `cloth_damp`, `cloth_grav`,
  `cloth_range`, `cloth_thick`, `wind`, `wind_speed`, `wind_dir`) y simula
  PBD a 60 Hz en espacio P6: desplazamiento `q` relativo a la posicion
  conducida por el esqueleto, muelle/amortiguacion, gravedad, presion de
  viento sobre la normal (modos 1 brisa, 2 rafagas, 3 remolino), resortes de
  arista Gauss-Seidel, colision normal `q·N >= 0` (la superficie objetivo ya
  esta a la holgura `ROOM` del cuerpo) y tope `cloth_range=8 cm`; ancla
  hombros/cuello y sisa por posicion fuente (`y>1.35` o `|x|>0.17 & y>1.22`).
- Renderiza cada fotograma con `tmp/p6m` (normales suaves de la topologia P6M
  de camisa), y escribe `frame_XXX.png`, `montage.png` y `preview.gif`.
  Opciones `--wind-mode`, `--wind-speed`, `--wind-dir`, `--wind-drag`,
  `--gravity-scale`, `--iterations`, `--max-frames`, `--keep-p6m` (`--help`).
- Prueba con manga corta + `idle` (42 frames @ 30 fps, 1230 vertices, 3576
  aristas, 365 anclados), `--wind-mode 2 --wind-dir 60`:
  `tmp/pes2021_body/cloth_manga_corta/preview.gif` (1.1 MB) y
  `montage.png`; `q_max=20.77 u` (~5 cm) al final, camisa sin atravesar el
  pantalon y con ondulacion visible en bajo/laterales en los 42 fotogramas.
  La animacion de tela es una replica PBD de los datos/ajustes de Cloth FX
  para previa; el DLL x86_64 original no se ejecuta en el dispositivo.

## P6M unico por configuracion: camisas y mangas (20/12/2026)

- `bodies_p6m_pes2021.py` añade `--pieza-nodo GLOB:MATERIAL:NODO:CAT` (prioridad
  sobre `--mat-nodo`), necesario porque `sleeve_short` y `sleeve_long` usan el
  mismo material `uni_sleeve` y hay que separarlos por fichero.
- Generado `tmp/pes2021_body/default_body_config.p6m` con 12 piezas (incluye
  `inner.fmdl`, sin botas): **21 638 v / 37 414 tri / 18 secciones / 13 materiales /
  1 492 336 B**; `p6m validate --profile full` PASS 0 avisos; `p6mbody_test`
  PASS (19 huesos, error max 0.000008). Con las botas aplicadas el modelo final
  queda en 14 piezas / 23 992 v / 40 668 tri / 21 secciones / 14 materiales /
  1 644 560 B (ver seccion siguiente; incluye los dos pantalones con categoria
  de camisa suelta/encajada).
- Categorias PES 6 asignadas en nodo `0x68` (segun `ps2vis.c`):
  - camisa suelta `shirt_out` + cuello: cat `0x14` (20);
  - camisa encajada `shirt_in`: cat `0x13` (19);
  - manga corta `sleeve_short_001` (Bernardo Silva): cat `0x03` (3);
  - manga larga exterior `sleeve_long_001` (Vitor Roque): cat `0x04` (4);
  - manga interna `uni_sleeve_inner` (Salah): cat `0x04` (4), se muestra con
    la configuracion de manga larga (PES 6 no tiene bit separado de inners);
  - **camiseta interior `inner.fmdl`** (mallas `accessory` y `skin_dirt`, 3330 +
    3238 tri): nodo `0x68` cat `0x36` (**54**), identificador propio fuera de
    las categorias PES 6 `0..53`; asignado con
    `--pieza-nodo '*inner.fmdl:accessory:0x68:0x36'` y
    `--pieza-nodo '*inner.fmdl:skin_dirt:0x68:0x36'`. `pes6_ps2vis` no activa
    el bit 54, asi que queda oculta hasta que el runtime la pida (p. ej. un
    interruptor de camiseta interior); no se mezcla con `arm.fmdl` ni con las
    mangas.
- Comprobado el filtrado por bits que genera `pes6_ps2vis`:
  - corta+suelta: `uni_shirts` x2 + `uni_collar` + 1 `uni_sleeve` (corta);
  - larga+suelta: `uni_shirts` x2 + `uni_collar` + 2 `uni_sleeve` (larga) +
    `uni_sleeve_inner`;
  - corta+encajada: `uni_shirts.001` + 1 `uni_sleeve` (corta);
  - larga+encajada: `uni_shirts.001` + 2 `uni_sleeve` (larga) +
    `uni_sleeve_inner`.
- Los modelos separados (`default_body.p6m` larga suelta, `default_body_tucked.p6m`
  larga encajada, `default_body_manga_corta.p6m` corta suelta) siguen para
  previas directas; `default_body_config.p6m` es el que selecciona la
  configuracion en runtime segun la visibilidad PES 6.


## Camiseta interior (`inner.fmdl`) con categoria propia (20/12/2026)

- Anadida `inner.fmdl` (default_common) al P6M unico de configuracion en
  `tmp/pes2021_body/default_body_config.p6m` con las dos mallas del FMDL:
  `accessory` (1 797 v / 3 330 tri) y `skin_dirt` (1 900 v / 3 238 tri), ambas
  en nodo `0x68` cat `0x36` (54). Es un identificador distinto de las
  categorias PES 6 `0..53` usadas por `ps2vis.c`; el material `skin_dirt`
  comparte nombre con la seccion de suciedad del cuerpo, por lo que el
  identificador de la camiseta interior es node/cat `0x68/0x36`.
- El comando de generacion incluye `"$COMMON/inner.fmdl"` y las dos opciones
  `--pieza-nodo '*inner.fmdl:accessory:0x68:0x36'` y
  `--pieza-nodo '*inner.fmdl:skin_dirt:0x68:0x36'`; el resto de piezas y
  categorias no cambia. `p6m validate --profile full` PASS y `p6mbody_test`
  PASS (19 huesos, 21 957 v en lotes, error max 0.000008).
- `pes6_ps2vis` nunca pone el bit 54: la camiseta interior no se dibuja con los
  bits actuales del partido (queda disponible para activarla por separado en el
  runtime).


## Botas PES 2021 aplicadas al cuerpo (20/12/2026)

- Se extrajo `boots.fpk` de `dt80_100E_x64.cpk` (`k4012/#Win/`): contiene
  `boots.skl` (8 huesos: `sk_leg_l/r`, `sk_foot_l/r`, `dsk_toe_l/r`,
  `dsk_foot_l/r`) y `boots.fmdl` (2 mallas, material `basic_L_fx`: 1 520 v /
  1 978 tri y 44 v / 32 tri).
- `boots.fmdl` esta modelado en el espacio de reposo de **`boots.skl`** (pies
  en x ±0.0898), no en el de `body.skl` (pies en x ±0.1941). Por eso se añadió
  la opción `--pieza-skl GLOB:SKL` a `bodies_p6m_pes2021.py`: para cada hueso
  del FMDL hace `G_body * inv(G_src)` (posición y rotación de normales), pasa
  la malla a `body.skl` y aplica el retarget normal `T[t1]`.
- Generado de nuevo `tmp/pes2021_body/default_body_config.p6m` con
  `"$BOOT/boots.fmdl"`, `--pieza-skl '*boots_k4012_x/boots.fmdl:.../boots.skl'`
  y `--pieza-nodo '*boots.fmdl:basic_L_fx:0x70:0x0'`: **23 202 v / 39 424 tri
  / 20 secciones / 14 materiales / 1 591 680 B**; `p6m validate --profile full`
  PASS 0 avisos y `p6mbody_test` PASS (19 huesos, error max 0.000008).
- Las botas quedan en nodo `0x70` cat `0` (la categoria base que siempre activa
  `ps2vis`); al estar en el nodo `0x70`, el runtime las sustituye por la bota
  del cuerpo y conserva la textura de botas del juego. BBox P6M: x ±64.8,
  y -7.8..46.6, z -71.7..46.9 (encaja con las medias `socks_middle`, x ±68.7,
  y 19..214). Las categorias 49-52 de tipo de botin siguen sin usarse en este
  modelo unico; las texturas PES 2021 (`ek4012_c_L_bsm_alp.ftex` y mapas) no se
  embeben (el runtime P6M de cuerpos aun usa la textura de botas del juego).


## Cintura/cadera: pantalones por configuracion de camisa (20/12/2026)

- **Fallo detectado:** el P6M unico usaba `pants_out_sub` para las dos
  configuraciones de camisa. Al incluir `shirt_out` y `shirt_in` a la vez,
  `_preparar_capas` transferia los pesos de `shirt_out` a todos los pantalones
  (384 vertices del pantalon copiaban pesos de camisa), de modo que en la
  configuracion encajada (`shirt_in`) el pantalon conservaba pesos deformados
  de la camisa suelta y la cintura/cadera quedaba fuera de sitio; ademas el
  modelo no tenia el pantalon encajado `pants_out_inner_sub`.
- **Arreglo:** `_preparar_capas` empareja ahora `shirt_out` solo con
  `pants_out_sub` (384 vertices) y `shirt_in` con `pants_out_inner_sub`
  (167 vertices de camisa copian pesos del pantalon encajado). El P6M unico
  incluye los dos pantalones con la misma categoria que su camisa:
  `pants_out_sub` (2 mallas `uni_pants`/`uni_pants.001`) en nodo `0x65`
  cat `0x14` (suelta) y `pants_out_inner_sub` (`uni_pants`) en nodo `0x65`
  cat `0x13` (encajada); `p6mbody.c` elige el par correcto con los bits de
  visibilidad PES 6 (`suelta`: cat 0x14; `encajada`: cat 0x13).
- **Comprobacion de seleccion por bits** (4 configuraciones): suelta larga
  incluye `uni_shirts` x2 + `uni_collar` + `uni_pants`/`uni_pants.001` +
  2 `uni_sleeve` + `uni_sleeve_inner`; encajada larga incluye
  `uni_shirts.001` + `uni_pants` (inner_sub) + las mangas largas; las dos
  cortas cambian cat 0x04 por 0x03. `default_body_config.p6m` pasa a
  **23 992 v / 40 668 tri / 21 secciones / 14 materiales / 1 644 560 B**;
  `p6m validate --profile full` PASS 0 avisos y `p6mbody_test` PASS (19
  huesos, error max 0.000008).
- **Comparacion con el original y forma del tronco/cadera:** el retarget por
  hueso de `T0/T6/T11/T16` giraba el tronco 4,7..9,8 grados (los ejes de
  columna de PES 2021 y de la plantilla PES 6 no coinciden) y hacia sobresalir
  la barriga y deformar los gluteos. Corregido en `build_transforms`: los huesos
  de tronco, cadera, hombros, cuello y cabeza `t1_00, 01, 06, 07, 08, 11, 16`
  usan una unica transformacion global exacta (`escala s0 + reflexion z +
  traslacion del pivote sk_belly al t1_00`, sin giro por hueso), porque en
  PES 2021/PES 6 la pose de reposo del tronco es la misma (A/T solo cambia
  brazos y piernas); brazos y piernas conservan el retarget exacto por hueso
  y las botas su `boots.skl`. La silueta lateral de tronco/cadera/gluteos
  coincide ahora con el modelo PES 2021 original (`preview_pes2021_forma.png`);
  `p6m validate --profile full` PASS y `p6mbody_test` PASS (19 huesos, error
  max 0.000008). Para previas de una configuracion concreta hay que filtrar
  por categorias visibles (p. ej. `{0,4,20}` suelta o `{0,4,19}` encajada),
  porque `p6m render` dibuja todas las secciones del P6M.


## Forma global exacta, simetria y vista lateral (20/12/2026)

- **Fallo:** el retarget por hueso (`--retarget-huesos`) alineaba cada hueso
  A-pose con el pivote/orientacion T-pose de PES 6 PC; torso/cadera giraban
  4,7..9,8 grados y las piernas/pantalon se desplazaban en z/y, de modo que la
  vista lateral no era simetrica respecto al original PES 2021 (tronco o
  piernas desplazados) y la cintura/pantalon quedaba inclinada.
- **Arreglo:** `bodies_p6m_pes2021.py` usa por defecto para **todos** los huesos
  la transformacion global exacta `C(P) = ((P @ B.T) - q) * s0 + p`, con
  `B=diag(1,1,-1)`, `q = B @ sk_belly` (PES 2021) y `p = t1_00` (plantilla
  PES 6 PC), `s0 = 419.5150`: homotecia uniforme + reflexion z + traslacion,
  sin giros por hueso. El retarget por hueso queda como opcion
  `--retarget-huesos` solo para previas de animacion A/T.
- **Verificacion exacta:** siluetas de las piezas compactas (camisa, pantalon,
  muslo y medias) renderizadas a 800x1000 en `side`, `front` y `back`:
  original PES 2021 transformado por C vs convertido dan **IoU 1,000000 y
  0 pixeles XOR** en las seis comparaciones, para suelta y encajada. El perfil
  lateral queda vertical (tronco/cadera/gluteos/piernas sin desplazamiento).
- `default_body_config.p6m` regenerado con forma global exacta; `p6m validate
  --profile full` PASS 0 avisos.

## Inner normal de `dt00_x64` y manga corta (20/12/2026)

- **Inner correcto:** se usa el `inner.fmdl` de `dt00_x64`
  (`common_package.fpk`, el normal), no el `sleeve_long_001.fmdl` del RAR de
  Salah (`uni_sleeve_inner`, retirado). El `inner.fmdl` de `dt00_x64` mide en
  origen x +-0,621 y y 1,050..1,403 (el brazo `arm.fmdl` x +-0,604,
  y 1,074..1,403; muñeca `sk_hand` en 0,6035/1,0639): **llega a la muñeca**;
  en P6M (s0=419,515) caja x +-260,5, y 443,9..592,1 frente a la muñeca del
  brazo (x ~253,4, y ~453,7).
- El `inner.fmdl` trae dos mallas duplicadas (`accessory` y `skin_dirt`); se
  usa solo `accessory` (la capa de tela, sin z-fight con la piel) y se asigna
  a nodo `0x68` cat `0x03` (manga corta). En manga corta se ve el inner desde
  la manga hasta la muñeca; en manga larga la manga exterior lo cubre.
- **Sin piel atravesando mangas:** se retiran `arm.fmdl` (brazo desnudo) y la
  malla `skin_dirt` de `inner.fmdl`; con manga corta el inner cubre el brazo
  completo y con manga larga la manga exterior lo cubre (antes la piel de
  `arm.fmdl` asomaba en triangulos sobre la manga y sobre el inner).
- `default_body_config.p6m` actual: **12 piezas, 18 173 v / 31 046 tri /
  18 secciones / 13 materiales / 1 249 600 B** (`source` = forma global
  exacta); `p6m validate --profile full` PASS 0 avisos y `p6mbody_test` PASS
  (19 huesos, 4 lotes, reposo/pose 0.000008).

## Previa con kit London FC (20/12/2026)

- Nueva herramienta `tools/ps2/p6m_kit_preview.py` (`--help`): embebe una
  imagen de kit (PNG/JPEG, p. ej. 1568x1568 4L4NK) como bloque TEX del P6M, la
  enlaza a los materiales de kit (`uni_shirts`, `uni_collar`,
  `uni_shirts.001`, `uni_pants`, `uni_pants.001`, `uni_socks`, `uni_sleeve`),
  deja piel/inner/botas con color plano de previa y filtra por categorias
  (`--cats 0,4,20` larga suelta, `0,3,20` corta suelta, `0,4,19`/`0,3,19`
  encajadas). El kit 4L4NK de London FC casa directamente con las UV de los
  FMDL PES 2021 sin transformar (camiseta, pantalon, medias y mangas).
- Previa generada con el kit aportado por el usuario (`--mode tex`) y copiada a
  `/storage/emulated/0/Download/preview_pes2021_kit_london.png`: larga suelta
  frente/espalda/lateral, corta suelta frente/lateral (inner `dt00_x64` hasta
  la muneca) y corta encajada frente. Pies/botas e inner sin textura propia
  usan color plano de previa; la textura de piel y botas no viene en el kit.


## Mano separada en manga larga y textura real de accesorios (20/12/2026)

- **Causa de la mano separada:** el `sleeve_long_001.fmdl` de Vitor Roque trae dos
  mitades asimetricas: la malla `x<0` llega a `t=0.576` a lo largo del brazo (pasa
  la muñeca) pero la de `x>0` acaba en `t=0.521`, y la muneca de `hand_*.fmdl`
  empieza en `t=0.536` (hueco de 1,5 cm; al quitar `arm.fmdl` la mano queda
  separada en ese lado).
- **Arreglo exacto:** nueva opcion `--pieza-espejo GLOB:neg|pos` en
  `bodies_p6m_pes2021.py`: conserva la mitad indicada y sustituye la otra por su
  espejo exacto en x (`u -> 1-u`, huesos laterales t1 intercambiados
  `(2,3)(4,5)(7,8)(9,10)(12,13)(14,15)(17,18)` y winding invertido solo en la
  copia original por la reflexion z; la copia espejo va sin invertir). Para la
  manga larga: `--pieza-espejo '*Vitor Roque*sleeve_long_001.fmdl:neg'`.
  Verificado en la previa: ambas mangas simetricas y ambas manos unidas.
  `default_body_config.p6m`: **18 119 v / 31 046 tri / 18 secciones / 12 piezas**,
  `p6m validate --profile full` PASS 0 avisos y `p6mbody_test` PASS.
- **Accesorios con textura real:** extraida `accessory_bsm.ftex` de `dt00_x64.cpk`
  (`pes2021_cpk.py extract ... --grep accessory_bsm.ftex`) y decodificada con
  `tools/cara/ftex_png.py` a PNG 1024x1024 DXT1. `tools/ps2/p6m_kit_preview.py`
  anade `--accessory-png PNG`: embebe la textura como segundo bloque TEX y la
  enlaza al material `accessory` de `inner.fmdl` en vez del color plano
  (`dbe3ef`), dando el blanco/gris real de la tela con sus pliegues. Comando de
  la previa final:
  `p6m_kit_preview.py default_body_config.p6m kit_london.jpg -o kitprev_short.p6m --cats 0,3,20 --accessory-png accessory_bsm.png`
  (larga `--cats 0,4,20`; encajadas `0,4,19` y `0,3,19`); previa actualizada en
  `/storage/emulated/0/Download/preview_pes2021_kit_london.png`.

## Categorias de accesorios PES 2021 (20/12/2026)

Campos comprobados en `sub_088D992C` (EBOOT, Ghidra), que copia la ficha al objeto del jugador, y
nombrados con la tabla de PESEditor (byte del registro = direccion - `0x8A3011C`; lo confirman el
peso en `+0x59` y la muneca en `+0x62`).

| FMDL | nodo | cat | condicion |
|---|---|---|---|
| `hand_r.fmdl` / `hand_l.fmdl` | `0x65` | 42 / 2 | siempre |
| `wristtaping_r.fmdl` / `_l.fmdl` | `0x71` | 36 / 37 | munequera (`+0x62` bits 3-4, `o[0x208]`), manga corta, sin guantes |
| `highneck.fmdl` (banda de frio) | `0x71` | 16 | `+0x5D` bit 7 (`o[0x202]`) |
| `taping.fmdl` (tobillera) | `0x68` | 22 | `+0x68` bit 6 (`o[0x20A]`) |
| `spats.fmdl` / `spats_classic.fmdl` (polaina) | `0x71` | 13 | `+0x63` bit 7 (`o[0x206]`) |
| `glove_pl_*` | `0x7b` | 1 | los enciende el juego (frio y portero) |

**Polaina elegida (20/12/2026): `spats_classic.fmdl`** (no pasar a la vez `spats.fmdl`, comparten slot).

Los guantes van en el slot que el juego ya dibuja (frio y portero comparten nodo).
`--pieza-nodo` y `--mat-nodo` siguen teniendo prioridad. El `body.skl` de
`dt00_x64.cpk` trae `dsk_pos_N_wrist_*`, mapeados como la muneca.

Probado: `p6m validate --profile full` 0 avisos, `p6mbody_test` PASS. Sin probar en partido.

El brazalete (`cap_sleeve_*`) no sale de
estas categorias.

Pendiente:

- Cara PES 2021 con su cuello sobre estos cuerpos: `pes2021face.c` hoy ajusta el cuello al aro
  de la cabeza del juego.
- Animacion de camisetas: solo existe la previa (`pes2021_cloth_preview.py`); no esta en el runtime.

## Conversion nativa con el esqueleto de la ISO (20/12/2026)

`bodies_p6m_pes2021.py --iso "PES 6.iso"` sustituye a `--template`: lee la entrada 1129 de
`PSP_GAME/USRDIR/0_text.afs` (19 matrices de reposo de la tabla 1, vectores fila). La jerarquia t1
es una tabla fija del conversor. No usa ningun dato de PC ni de PS2.

Comparado con `--template body0996.p6m` (12 piezas): mismos indices, `inv_bind` identico, posiciones
con diferencia maxima 0,00006. `p6m validate --profile full` 0 avisos y `p6mbody_test` PASS.
`--copiar-boots` sigue necesitando `--template`.

## Brazos en la pose del esqueleto (20/12/2026)

La conversion por defecto dejaba brazos y manos en pose A (45 grados) sobre un esqueleto en pose T:
al animar se cruzaban dentro del cuerpo. Ahora los huesos t1 09/10, 14/15 y 17/18 se giran y
trasladan en cadena desde el hombro del esqueleto, con escala uniforme (sin estirar). Torso,
cadera, piernas y pies siguen con la forma global exacta.

Limite conocido: el antebrazo PES 2021 mide 121,7 y el de PSP 91,5, asi que la muneca de la malla
queda unas 27 unidades mas alla de la articulacion t1_17/18. `p6m validate` y `p6mbody_test` PASS.
Sin probar en partido.

## Muneca en el antebrazo de la malla (20/12/2026)

El conversor pone t1_17/18 en la muneca de la malla y marca el META.source con `[muneca-malla]`.
`p6mbody.c` (`wrist_fix`) coloca la mano de esos cuerpos con el movimiento del antebrazo y conserva
el giro de PSP; los cuerpos sin marca no cambian. Comprobado en host con el codo doblado 90 grados:
separacion 0. Pendiente en CI: saque de banda y atajada (el juego calcula el balon con la muneca de
PSP). Si falla, se acorta el antebrazo y se ajusta la UV de esa zona.

## Piernas sobre el esqueleto (conversion `--iso`, 21/12/2026)

La pose de PES 2021 abre las piernas unos 8 grados y los botines (dibujados por
el juego en el tobillo de PSP) quedaban sueltos. Cada pierna se gira entera
(muslo y pantorrilla juntos, escala uniforme) para que cadera -> tobillo apunte
al tobillo del esqueleto; la cadera no se mueve y el pie solo se traslada. El
tobillo de la malla queda 6,4 unidades por encima del de PSP (su pierna es mas
corta que esa distancia y no se estira).


## Mangas y pantalon originales (21/12/2026)

Origen: `dt35_g4.cpk` (`uniform/nocloth/#Win/`). El conversor reparte `sleeve_short_001` y
`sleeve_long_001` en el nodo `0x68` segun las categorias de `ps2vis.c`:

| manga | x>0 | x<0 |
|---|---|---|
| corta | 3 | 30 y 31 |
| larga | 4 | 32 y 33 |

El pantalon son dos piezas: `pants_014` (dt35, pernera) y `pants_out_sub` (cadera, camiseta por fuera).
El brazalete (`sleeve_*_cap_001`) sigue sin incluirse.

### Muslo bajo el pantalon y pose de manos en el cuerpo de prueba (21/12/2026)

- Los vertices del muslo cubiertos por el pantalon copian sus pesos (no atraviesan al doblar la cadera).
- El cuerpo debe convertirse con `--manos-ask/--manos-frig/--manos-clip normal.gani` (`dt13_all.cpk`);
  sin eso las manos quedan abiertas y rigidas. La pose es fija: el esqueleto de 19 huesos no anima dedos.

### Manos animadas del juego (`--manos-juego`, 21/12/2026)

- El conversor lleva brazo y antebrazo al largo exacto de los huesos PSP y marca `[manos-juego]`.
- `p6mbody.c` enciende las manos/guantes deformables de la PSP (ganchos `player_state_near` y
  `hand_select`) y no dibuja las manos ni el guante del P6M. Sustituye a `[muneca-malla]` en estos cuerpos.

### Botines con textura propia (21/12/2026)

- Origen `dt33_g4.cpk`: `boots/k0051` (`boots.fmdl`, `boots.skl`, `ek0051_c_L_bsm_alp.ftex` en mip 2, 256x128).
- Convertir con `--pieza-skl boots.fmdl:boots.skl` (sus pies estan a +-0,09 m; los de `body.skl` a +-0,194 m)
  y `--pieza-textura boots.fmdl:botin.png`. `p6mbody.c` usa la textura del P6M cuando todas las
  secciones del nodo comparten una; si no, la del juego.
- `--pieza-skl` solo traslada cada hueso (no usa los ejes de `body.skl`, que inclinaban la suela
  2,5 grados hacia afuera). El dedo usa el traslado del pie: cada botin conserva la forma original.
- Guantes PES 2021 (`glove/g*`) sin integrar: serian rigidos y taparian los animados del juego.
- Kits: el UV de PES 2021 es distinto al de PSP (por eso la camiseta sale a parches).

### Posturas aprobadas para las 9 formas de mano y guante (21/12/2026)

Forma de la entrada 5451 -> clip `FoxAnim/Hand/Animations/*.gani` (dt13_all), elegido por el usuario.

| forma | mano | guante |
|---|---|---|
| 0 | relax | trophy_sasae |
| 1 | nigiri | kp_nigiri |
| 2 | pointing_soft | open_full_half |
| 3 | fue | open_full_half |
| 4 | clap | open_full_half |
| 5 | gets2 | open_full_half |
| 6 | pointing | kp_hitosasiyubi |
| 7 | kp_good | open_full_half |
| 8 | soft_nigiri | open_full_half |

Con `t1_17` la geometria que corresponde a `hand_r.fmdl` es el bloque 1 de 5451 (no el 0).
### Integración de las 9 formas (21/12/2026)

- Conversor: `--formas-mano C0,...,C8` y `--formas-guante C0,...,C8` (clips `.gani` de la tabla,
  junto con `--manos-ask/frig/clip`). Guarda canales MORPH `hand_r_k`, `hand_l_k`, `glove_r_k`,
  `glove_l_k` (delta de posición y normal respecto a la forma 0). Con formas no se marca
  `[manos-juego]`.
- Pesos (EBOOT): `hand_select` `0x088485D4`; `regs = *(*(ent+0x10)+0x18)`; 9 floats en
  `*(*(regs+0x24)+0x18)` (hueso t1_17, categorías 41-45, `+0x43`=0x11 en el trozo) y
  `*(*(regs+0x40)+0x18)` (t1_18, 46-50, 0x12).
- Port (`p6mbody.c`): se leen por jugador (estado de dibujo) y `v = pose0 + Σ w_k (pose_k − pose0)`;
  las mallas de mano de la PSP no se encienden.
- Verificado en host: deformación exacta con pesos 1.0 y sin pesos = forma 0 (ASan/UBSan).
- Sin verificar en partido: que los pesos lleguen y que sumen 1 (el log imprime la suma); que la
  mano desnuda no atraviese el guante del portero.

## Torsión de la muñeca (huesos `giro_*`)

Con la mezcla lineal antebrazo/mano la muñeca se estrechaba al girar la mano (hasta 82 % de su
grosor en el saque de banda usado como prueba, con 72° de torsión).

- El conversor (`--manos-juego`) añade `giro_14_50`, `giro_14_100`, `giro_15_50`, `giro_15_100` y
  reparte en ellos el peso del antebrazo según la posición codo → muñeca.
- `p6mbody.c` calcula cada uno como antebrazo × 50 % o 100 % de la torsión de la mano.
- El reparto lineal es una decisión del port: el FMDL no trae la regla de sus huesos auxiliares.
- Corrige la torsión, no la flexión: en algunos fotogramas la muñeca queda en 84-89 %.

### Brazo, manga larga e inner (21/12/2026)

- `arm.fmdl` va solo con la manga corta (cats 3 y 30/31). `sleeve_long_001` trae su propia piel de
  muñeca (`arm_mat`), que pasa al nodo de piel `0x65` en las cats 4 y 32/33.
- `skin_dirt` (capa de suciedad) coincide con la superficie del brazo y del inner y, dibujada opaca,
  los atraviesa: el cuerpo se convierte con `--skip-material-exact skin_dirt`.
- `p6mbody.c` (`inner_cats`): con manga larga no se dibuja el inner; con la corta, el inner sustituye
  a la piel del brazo. Ninguna condición enciende todavía la cat 54.
- Verificado en host (`p6m validate` 0 avisos, `p6mbody_test` PASS y previa). Sin probar en partido.
