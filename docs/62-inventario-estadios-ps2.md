# 62 — Inventario de estadios PS2 y texturas ausentes (16/12/2026)

Barrido completo de `~/pes6data/ps2_0_text.afs` (9806 entradas): se descomprimieron los
contenedores normales (`00060000`/`00060100` y variantes), las entradas K con clave XOR
(`+0x10..0x1F`, 1145 entradas descifradas, mayoría kits) y se leyeron las 421 entradas TXS
de `build/ps2/s_text.afs` (1240 imágenes). Se catalogaron 1446 IDs de textura PS2 en
paquetes normales (2829 contando los IDs locales de las K).

## Hallazgos

- **Entrada `base+9` ignorada por el importador.** El paquete de `base+9` (p. ej. 7610 en
  Nou Camp) no tiene el contenedor externo de 5 bloques del paquete principal: tiene 2
  bloques. `package_parts()` falla y `p6_import.py` no lee ni sus modelos ni sus texturas.
  En Nou Camp contiene 2 modelos (1595 triángulos) y 3 texturas (`0x276d`, `0x276e`,
  `0x276f`); los modelos referencian `0x27d8`, `0x27d9` y `0x2b03`.
- **Banco compartido en la entrada 6940.** Contiene 12 texturas (`0x2af8`..`0x2b03`,
  128×128/256×256) fuera del paquete principal de cada estadio. `0x2b03` la referencian
  modelos de Nou Camp (principal, `base+9` y público) y no se incluye en el P6PAK porque el
  importador solo mira las texturas de `base+8`.
- **Modelos extra `base+11..`.** Nou Camp es el único estadio con 4 entradas extra antes de
  la siguiente variante (7612..7615; 35 estadios usan 11 entradas por variante con saltos de
  11). 7612/7613 son contenedores vacíos; 7614/7615 traen 2 modelos de vallas alternativos
  (429+42 triángulos) que referencian `0x2745`, `0x2746` y `0x283c..0x286a`; tampoco se
  importan.
- **60 IDs referenciados ausentes en todo `0_text.afs`** (ni paquetes normales, ni K
  descifradas, ni imágenes TXS de `s_text.afs`):
  - público: `0x2774`..`0x277a` y `0x27d8`..`0x27da` (10 IDs);
  - vallas: `0x283c`..`0x286a` (47 IDs compartidos por los 36 estadios);
  - principal: `0x2752` (94 triángulos en total entre estadios que lo usan);
  - otros: `0x4266`, `0x4267` (referenciados en principal/público/extra de varios estadios).
  Los 36 estadios (variante día despejado) tienen entre 55 y 60 IDs ausentes; los
  triángulos afectados van de ~4 100 a ~18 200 por estadio (p. ej. Nou Camp: 16 737 contando
  público/vallas/base+9/extra). El runtime omite los grupos sin textura, así que ahora mismo
  se dibuja el estadio principal casi completo pero falta parte del público y casi todas
  las vallas.
- **Fondos/bancos ya localizados:** `0x2b03` está en la entrada 6940; el resto de IDs
  ausentes no aparecen en el disco PS2 (`0_text.afs`, `s_text.afs`, `over_PS2.afs`);
  queda por confirmar si el juego los genera en tiempo de ejecución o si están en otra
  fuente (ejecutable/overlay).

## Pendiente

1. Decidir cómo tratar público/vallas sin textura (placeholder documentado o excluirlas
   explícitamente); los 58 IDs no existen en el disco PS2 (salvo 0x4266/0x4267 dinámicas).
2. Cielo nativo (modelo 0, textura `0x2718`), mezcla alfa/sombras (`0x2724`/`0x273e` ya
   omitidas) y validación visual de los 36 estadios, no solo Nou Camp.
3. Prueba en emulador/dispositivo y decisión sobre la migración a P6M único.

## Búsqueda de texturas ausentes con Ghidra (16/12/2026)

Proyecto Ghidra `build/ghidra_sles_r5900` (`SLES_543.62`, R5900). Funciones relevantes:

- `FUN_001ce780` lee la tabla de grupos `0x398f00` (`u32` con base de entrada en los 16 bits
  bajos) y la guarda en `iGpffffa5c8`. A partir de ahí:
  `FUN_001ce770` = base+8 (paquete principal), `FUN_001ce760` = base+10 (vallas),
  `FUN_001ce700`/`FUN_001ce720` = publico, y **`FUN_001ce690` = base+9** (paquete auxiliar de
  2 bloques, cargado por `FUN_001a16f0` con callback `0x1a23e0`). Las entradas base+11..14
  de Nou Camp no las referencia ninguna función de carga del estadio (sobran respecto al
  formato de 11 entradas por variante); no se importan.
- **Bancos compartidos cargados al iniciar el estadio:** tablas `0x398e90` (entradas
  6915..6939), `0x399260` (6913/6914 y otras), y cargas directas de las entradas **6940**
  (`0x11b1c`, 12 texturas `0x2af8..0x2b03`) y **9465** (`0x124f9`, 7 mascaras 64×48
  `0x176..0x17c`). `0x2b03` y `0x28a1` son texturas de esos bancos que usan modelos de
  estadios y faltaban en el importador anterior.
- **Texturas dinamicas `0x4266`/`0x4267`:** `FUN_001a1b00`/`FUN_001a2070`/`FUN_001a11e0`
  crean en memoria dos texturas de 64×48 (`FUN_001515e0(0,0x4266,2,0x40,0x30)` y
  `0x4267`) y `FUN_001a2650` las construye a partir de las mascaras de la entrada 9465.
  No existen como archivo en el disco; se reportan como WARNING (dinamicas).
- Se agotaron las fuentes PS2: `0_text.afs` (paquetes normales, K con clave XOR ya
  descifradas y bancos), `s_text.afs` (1240 imagenes TXS), `over_PS2.afs`, `SLES_543.62`,
  `psp_0_text.afs` y `ps2work/0_text.afs`; `ps2_0_text.afs` coincide byte a byte (MD5
  `3b1de31d...`) con `0_TEXT.AFS` de la ISO. Los 60 IDs no existen como textura en disco;
  los modelos que los referencian se omiten en el runtime como ya hacia el motor al no
  encontrar textura. Solo `0x2b03`/`0x28a1` estaban en bancos compartidos y ya se incluyen.

## Importador mejorado y pruebas (16/12/2026)

Cambios en `tools/ps2/p6_import.py`:

- Parser generico `entry_tree()`: recorre paquetes `00060000` con **N bloques** (no fijos 5),
  contenedores anidados y envolturas zlib; soporta el paquete auxiliar base+9 (2 bloques) y
  el paquete de vallas (varios bloques/copias). `models_from_adboards()` deduplica modelos.
- `textures_from_package()` recorre todo el arbol; `shared_textures()` lee los bancos
  compartidos (6913..6940 y 9465). Se importan las texturas locales de base+8 y base+9 y las
  compartidas referenciadas por los modelos; se informa de las ausentes del disco.
- Nueva malla **slot 11** para los modelos auxiliares base+9 (Nou Camp: 1 595 tris) y
  texturas `0x276d..0x276f` + compartida `0x2b03`. `runtime/common/p6mesh.c` carga el slot 11
  y `tools/ps2/p6_export.py` lo soporta (`--slot 11`/`all`) y carga texturas del paquete
  principal aunque se exporte un unico slot.
- Herramienta nueva `tools/ps2/p6_verify.py verify PACK FUENTE --stadium N [--slot all]`:
  valida CRC P6PAK, compara por slot triangulos y multiconjunto por triangulo de
  (textura, posicion, normal, UV) y bbox contra el VIF PS2 original, y clasifica texturas
  faltantes en ERROR (existe en PS2 y falta en el pack) o WARNING (ausente en el disco PS2).

Resultados:

- `p6_import.py stadiums ... --stadium 2`: 52 entradas (40 P6TX + 12 P6M2); principal
  4 227 tris, slot 11 base+9 1 595 tris, publico 0..7, vallas 9/10; 58 IDs ausentes del
  disco reportados.
- `p6_verify.py verify ... --stadium 2 --slot all`: todos los slots **OK** (triangulos,
  textura, posicion, normal, UV y bbox identicos), 0 CRC malos, **PASS con WARNING** solo
  por texturas ausentes del disco. Probado tambien `--stadium 5` (Stade Louis II, usa
  `0x28a1`) y `--stadium 1` (San Siro, usa dinamica `0x4266/0x4267`): mismo resultado.
- Prueba de regresion: el pack viejo `test.p6pak` falla con `ERROR: texturas existentes en
  PS2 omitidas del pack: 2b03`; el nuevo lo pasa.
- Export GLB `--slot all --no-sky`: P6M2 y VIF PS2 dan 48 716 vertices, 24 834 triangulos,
  33 texturas y el mismo bbox; la geometria/UV/normal por triangulo coincide (la diferencia
  previa de 1 595 triangulos era el base+9 omitido). `cc -fsyntax-only` de `p6mesh.c`: OK.
- Pendiente: cielo nativo, los 58 IDs ausentes del disco (60 contando `0x4266`/`0x4267`
  dinamicas), validacion visual/emulador/dispositivo y migracion final a P6M unico.

## Artefactos del Nou Camp anterior y correccion (16/12/2026)

Los artefactos de las capturas (manchas blancas/negras y rectangulos opacos sobre el cesped)
eran capas de sombra/decal del propio modelo PS2: chunks con colores de vertice `V4-8`
negros con alfa (p. ej. texturas `0x2717`, `0x2724`, `0x2735`, `0x2737`, `0x2742`) o alfa 0,
ademas de texturas casi transparentes (`0x2736`, alfa 2) y la textura blanca de sombra. El
GE no mezcla alfa en las mallas de escena, asi que se dibujaban opacas (blanco o negro).

- `p6_import.py`: `decode_stadium_chunk()` lee tambien los colores `V4-8`; si todos son
  negros (RGB 0) o todas las alfas son 0, marca la seccion P6M2 con `flags = 1` (sombra o
  decal transparente). La geometria sigue completa para la verificacion contra el VIF.
- `p6mesh.c`: omite las secciones con `flags & 1`; amplia `black_overlay()` para saltar
  texturas casi transparentes (alfa maximo <= 8) ademas de las de paleta negra; y fija
  `atest_ref = 1` en las mallas de estadio para que las lineas de campo (`0x2711`, alfa
  36..64) y los recortes de publico no se descarten con el umbral 0x80.
- `ge.h`/`ge.c`: campo `atest_ref` en `pes6_ge_mesh`; `mesh_draw()` usa el umbral propio de
  la malla si lo trae (0 = 0x80 como antes).
- Pruebas: pack Nou Camp regenerado con el importador (52 entradas, 40 P6TX + 12 P6M2);
  `p6_verify.py` sigue dando **PASS con WARNING** (triangulos/UV/normal/textura/bbox
  identicos; 0 CRC malos); `cc -fsyntax-only` de `p6mesh.c` y `ge.c`: OK. El pack nuevo se
  dejo en `/storage/emulated/0/PES6Recomp/assets/stadiums.p6pak` para la prueba.
- **Prueba en emulador CI (16/12/2026, run `49863508320`, rama main):** `emulador.yml`
  genero `data/stadiums.p6pak` con el importador nuevo y lo cargo en el APK x86_64 (Vulkan
  SwiftShader). El log muestra `[assets] 1 pack(s), 52 entradas` y `[p6mesh] estadio 2: 76
  mallas, 1539 secciones, 7946 triangulos, 29 texturas`; escena 8 a ~29-38 fps (limitada
  por SwiftShader). Las 16 capturas (`t0015`..`t0240`) muestran menus, saque inicial, juego
  y vista del estadio desde la linea de meta sin manchas blancas/negras opacas ni
  rectangulos grises; lineas de campo, cesped, gradas, cubierta, marcador y vallas se ven
  correctamente. El fondo del menu (textura de vista del estadio) tambien sale limpio.
  Capturas en la rama `capturas-emulador-main` / artefacto `capturas-emulador` del run.
- **Lineas de campo incompletas (16/12/2026, corregido):** el atlas de lineas `0x2711` usa
  UV hasta 1.38/2.02 y el cesped `0x2710` hasta 8/7.7; al dibujar mallas P6M2 con textura
  de reemplazo se heredaba el `clamp_u/v` del estado GE, de modo que solo se veian los
  tramos con UV dentro de 0..1 (circulo central/linea media) y el resto clampaba a un borde
  transparente. `ge.c` (`mesh_draw`, textura de reemplazo) fija `clamp_u = clamp_v = 0`
  (repeticion) para UV directas de P6M2: afecta igual en software, GL y Vulkan.
- **Prueba CI tras el clamp (run `49876935478`):** `[p6mesh] estadio 2: 76 mallas, 1539
  secciones, 7946 triangulos, 29 texturas`; escena 8 a ~29-42 fps (SwiftShader). Capturas
  `t0150` y `t0180` muestran el circulo central, linea media, areas de penalti, lineas de
  banda/fondo y el cesped repetido completos, sin artefactos; el pack nuevo sigue en
  `/storage/emulated/0/PES6Recomp/assets/stadiums.p6pak`.

## GS dump real de PS2 y estado de las lineas (16/12/2026, noche)

- Captura de ARMSX2 (`SLES-54362`, PES6 PAL, estadio Nou Camp de noche): 4 frames de
  640x480, 236 grupos de vertices por frame. Herramienta nueva
  `tools/ps2/gsdump_inspect.py` (`info` / `draws`, soporta `.gs` y `.gs.zst`): decodifica
  cabecera, estado congelado, bloque de registros privados y paquetes GIF; resume
  PRIM/TEX0/TEX1/CLAMP/TEST/ALPHA/FRAME/ZBUF, color, ST y caja en pantalla por draw.
- **Lineas `0x2711`** (draw `g021`, TBP `0x2BE0`, CLUT `0x3DF8`, 128x128 PSMT8, 1066
  vertices): `PRIM=0x7C` (triangle strip, TME/ABE/FGE/IIP), `TEX0` TCC=1 TFX=0 CLD=1,
  `TEX1` LCM=1 MXL=0 **MMAG=1 MMIN=1 (bilineal)**, `CLAMP` repeat, `TEST` ATE=1
  ATST=GREATER AREF=0 AFAIL=KEEP ZTE=1 **ZTST=ALWAYS**, `ALPHA=0x44` (source-over
  `(Cs-Cd)*As/128+Cd`), color de vertice `0x80808070`. Los decales `0x2714` (TBP
  `0x2C20`, CLUT `0x3DFC`) y `0x2715` (TBP `0x2C60`, CLUT `0x3E00`) tienen el mismo
  estado: bilineal, ZTST=ALWAYS, ALPHA=0x44 y repeticion. La paleta `0x2711` tiene alfa
  crudo 18/26/32 (0..128) y el vertice alfa 112/128: por eso en PS2 las lineas son
  tenues y continuas, no blancas opacas.
- **Consecuencia en el runtime:** `ge.c`/`p6mesh.c` marcan las capas de suelo
  (lineas/desgaste, alfa real y `y=0`) como `ground_decal`: se dibujan con mezcla
  source-over, sin z-test ni escritura de profundidad (ZTST=ALWAYS), y todas las texturas
  P6M2 usan filtrado bilineal como el GS. Ademas GL y Vulkan pasan a profundidad de 16
  bits (como software/PS2) para eliminar el z-fighting de capas coplanares.
- **Texturas ausentes y publico:** el frame real de PS2 (variante noche) dibuja 14
  texturas de estadio del paquete (0x2710, 0x2711, 0x2714, 0x2715, 0x2718, 0x271b, 0x272f,
  0x2733, 0x2735, 0x273b, 0x2742, 0x274e, 0x274f, 0x2750); las 58 IDs ausentes del disco
  (publico 0x2774.., 0x27d8.., vallas 0x283c..) **no se dibujan** en el GS (sus secciones
  se omiten), y las texturas de `base+0..7` (publico) tampoco aparecen en los draws de
  estadio de ese frame. Sustituir
  esas IDs por texturas genericas (0x2737/0x2738/avisos) llenaba las gradas de superficies
  y geometria que la PS2 no muestra y hacia que el modelo no coincidiera con el estadio
  real; se retira el fallback y se dibujan solo los slots 8 (principal), 11 (base+9) y
  9/10 (vallas) con sus texturas existentes. El dump tambien confirma que 0x274f/0x2750
  (redes/banderines) los dibuja codigo del juego, no los modelos P6M2.
- Prueba CI del estado corregido: ver `docs/58-escena-nativa.md` / artefacto del run.
- **Prueba CI del estado corregido (run `49908553396`, main):** `[p6mesh] estadio 2: 31
  mallas, 348 secciones, 4960 triangulos, 28 texturas`; escena 8 a ~25-36 fps en
  SwiftShader. `t0150` (fondo de formacion) muestra gradas limpias con asientos azules y
  vallas KONAMI, sin las superficies ruidosas que metia el fallback; `t0180` muestra el
  circulo central y la linea media continuos y tenues, sin tramos cortados. El pack de
  `/storage/emulated/0/PES6Recomp/assets/stadiums.p6pak` no cambia (52 entradas, SHA-256
  `3c1e71e6...`).
