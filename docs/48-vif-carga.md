# 48 — Modelos VIF de PS2 leídos al cargar (port)

> **Sustituido (19/12/2026):** el runtime ya no lee `.vif`; los cuerpos son P6M nativos en
> `assets/bodies` con la pose del rig vivo. Ver `docs/81-p6mbody-nativo.md`.

> **Portado a `main` el 11/12/2026** desde la rama `vif-carga`: `runtime/common/vif.c`, `vifmods.c`,
> `mesh.c|h`, `tools/ps2/`, `tools/vif/`. El lector C coincide con el de Python sobre el AFS de PS2 real
> (`ps2_0_text.afs`, entrada 996): **87 trozos, 365 grupos, 3820 vértices, 1059 rachas, 4529 triángulos**.
> Los loaders ya se llaman al arrancar (`pes6_vif_scan`, `pes6_mesh_scan`). Falta el dibujo: mapear las
> direcciones de matriz de la VU1 a los huesos del juego y sustituir la malla en el GE, y las texturas.

Rama `vif-carga`. Lector en C de los modelos de PS2 (cuerpos y piezas) que viajan
en los mods. **Estado: lee y valida al cargar; el dibujo (mapear huesos y
sustituir en el GE) es el paso siguiente.**

## Qué hace

- `runtime/common/vif.c` — decodifica un bloque `03 00 FF FF` de PS2: cadena VIF
  de cada trozo (UNPACK V4/V3/V2-16 con STCYCL), memoria de la VU1, grupos de
  vértices, tabla de índices con ADC y rachas de triángulos con la paridad global.
- `runtime/common/vifmods.c` — al arrancar recorre `<mods>/<id>/models/*.vif`
  (o `.bin`) y `PES6_VIF=<fichero>`; cada bloque se lee y se resume en el log
  (`[vif] ... trozos, grupos, vértices, triángulos, nodos`).
- `pes6_vif_load_entry` acepta también la **entrada tal cual del AFS de PS2**
  (envuelta zlib `00 0X 01 00` y contenedor de N bloques); `pes6_vif_load` toma
  ya un bloque `03 00 FF FF`. Bloque 0 = LOD alto.
- Los datos quedan en arrays del host: posición/normal/UV int16, pesos (2–4
  valores de 12 bits), y por grupo la lista de direcciones de matriz de la VU1.
  No se mapean huesos ni texturas: eso lo hará el consumidor.

## Formato (medido con `pes6_ps2model.py`)

- Bloque: `03 00 FF FF`, tabla de trozos en `+0x24`, nodos en `+0x38`/`+0x3C`.
- Trozo: cabecera `0xB0`; VIF desde `+0xB0`; nodo en `+0x34`, categoría en
  `+0x43`, nº de índices en `+0x10`.
- Grupo: `UNPACK V4-16` `(0,0,inicio,fin)` + `V4-16` con hasta 4 direcciones de
  matriz + `V2-16` `(vértices, 2×(huesos−1))`; huesos 1..4.
- Vértice: 4 quadwords — posición V3-16, normal V3-16, pesos (2–4 valores de 12
  bits que suman 4095; la ranura queda vacía si el grupo no tiene pesos) y UV
  V2-16 (4096 = 1,0; puede repetir textura).
- Índices: `UNPACK V4-16` con `cl=wl=1`; u16 = dirección en la VU1 y bit 15 ADC
  (1 = no dibuja el triángulo que acaba ahí).
- Rachas: bloques de ADC=0; cada una empieza dos índices antes y, si el arranque
  cae en índice impar, se repite el primero (paridad del GS).

## Validación

`tools/vif/test_vif.c` (clang, sin dependencias) compara con la referencia de
`tools/pes6_ps2model.py` sobre `ps2_0_text.afs`:

```
clang -O2 -Wall -Wextra -o test_vif tools/vif/test_vif.c runtime/common/vif.c
./test_vif bloque.bin [salida.obj]
```

| modelo (entrada 996+n) | trozos | grupos | vértices | rachas | triángulos | nweights |
|---|---|---|---|---|---|---|
| 0 | 87 | 365 | 3 820 | 1 059 | 4 529 | 0:104 2:168 4:74 6:19 |
| 33 | 87 | 363 | 3 848 | 1 061 | 4 627 | 0:108 2:163 4:71 6:21 |
| 71 | 87 | 366 | 3 820 | 1 055 | 4 622 | 0:108 2:164 4:73 6:21 |
| 100 | 82 | 342 | 3 756 | 1 038 | 4 423 | 0:105 2:154 4:66 6:17 |

Los cuatro coinciden exactamente con el decodificador de Python (grupos,
vértices distintos, rachas y triángulos), así que el lector C no reinterpreta:
solo traduce el VIF a arrays.

**Caras**: la cara de PS2 también es VIF. Entrada 2024 (3 bloques: cara, pelo y
textura): el bloque 0 da 6 trozos, 6 grupos, **372 vértices**, 63 rachas y
**376 triángulos** (nodos `0x64 0x66 0x73 0x76`, todos rígidos: `nweights=0`),
idéntico al decodificador de Python. El lector acepta la entrada comprimida del
AFS directamente.

## Pendiente

1. Mapear las direcciones de matriz del grupo a los huesos del rig del juego
   (tabla 1/tabla 2) y partir los trozos de más de 8 huesos.
2. Sustituir en el GE (`draw_prim`) cuando el kit del MOD declare el cuerpo PS2;
   sin esa referencia, la malla del juego se queda como está.
3. Texturas: PNG en layout PS2/PC desde el MOD (misma UV que el modelo).
4. Cara: mismas funciones si el modelo de cara de PS2 viene en el mismo
   contenedor VIF; si no, su lector propio.

## Estado del mapeo de huesos (11/12/2026)

Medido sobre `body0996.vif` (cuerpo PS2, 19 huesos, 27 pares):

- La cabecera trae el **esqueleto de reposo**: 19 matrices 4×4 desde `+0x80` (traslaciones 463,2 / ±37,6 /
  380,8) y la tabla de padres en `+0x10` (`FFFF, 0, 1, 1, 2, 3, 0, 6, …`).
- Los grupos del VIF dan **direcciones de la VU1** (196, 200, 208 … en un trozo; 436 en otro), y **cada
  trozo usa su propio tramo**: no hay una base común. El trozo no sube esas matrices (el lector solo
  guarda datos de 16 bits; las matrices son de 32), así que **las pone el juego al dibujar**.
- Por eso el índice de hueso no se puede deducir solo del fichero: dentro de un trozo, los huecos van
  `base + 4·i`, pero *qué* hueso es cada `i` depende del juego.
- Herramientas de diagnóstico añadidas: `PES6_VIF_OPS=1` (paquetes VIF de cada trozo) y `PES6_VIF_MATS=1`
  (contenido de la VU1 en el hueco del primer grupo), y `tools/vif/test_vif.c` para OBJ.

**Siguiente medida**: en un partido, registrar por primitiva el **nodo** del modelo y los huesos que usa
(el `VTYPE` del PSP los trae) para construir la tabla nodo → huesos; con ella, cada hueco del VIF de PS2
se asigna por nodo y orden. Alternativa directa: leer la VU1 que sube el juego (sonda `[skel]`/dbgmem).

## El rig es 4x3 (12/12/2026)

La sonda `[skel]` buscaba matrices **4x4** (64 B) y sólo encontraba tiradas de identidades con traslación 0.
El juego **anima y sube a la VU1 matrices 4x3** (12 floats: tres filas de rotación y la traslación en
9..11; el estado del GE las lee en `S.bone[b*12+9..11]`, y de ahí salen las traslaciones que imprime
`[bone]`: `(0.84 -30.16 2854.12)`…). Las 19 matrices de `+0x80` del modelo son 4x4 (reposo), pero lo que
se mueve es 4x3. La sonda busca ahora **las dos** e imprime `matrices 4x3 in a row at +0x…` con los sitios;
`tools/find_rig.py` hace lo mismo sobre un volcado de RAM (`--stride 48`, el del juego, u `64`).

## PPSSPPHeadless para ver el rig (12/12/2026)

El PPSSPPHeadless presta su depurador WebSocket (`--debugger-run PUERTO`): `memory.read/write`,
`input.buttons.press` (duración en cuadros emulados) y `game.state.save/load`. Nuevas herramientas:

- `tools/ppsspp_drive.py`: la escena (pila `0x089ECF88`), pulsar botones, volcar la RAM y el camino
  `match` (boot → título → menú → partido con el guion de referencia del port).
- `tools/ppsspp_ramdump.py`: volcado de la RAM por el depurador (32 MB, con progreso).
- `tools/find_rig.py`: busca la tirada de huesos en el volcado; `--save-dir` deja las matrices.

Medido en el build headless: la **intro (escena 2) no termina** (se queda ahí para siempre), así que se
salta escribiendo la pila de escenas (`memory.write_u32` en `0x089ECF88`: 2→3); el título pasa al menú
con ✕, pero el **menú se queda en el cuadro 1** sin avanzar (probado sin memstick). Falta llegar a un
partido: con el memstick del teléfono y/o dejando terminar la carga del boot-check, o con un estado
guardado por el usuario.

### Lo medido con el índice de pulsaciones (12/12/2026)

El repo `PES-PSP` ya tiene el índice para PPSSPPHeadless: `kitserver11/tools/pulsaciones_hasta_el_partido.txt`
y `docs/ppsspp_headless_navegacion.md` (máscaras de `sceCtrl`, tiempos emulados). Aplicado al PES 6:

- **Escena 1 → 2**: cruz (16384) a los ~10 s emulados (cuadro 600). START (8) también la pasa.
- **Escena 2 (intro/logos)**: no termina por sí sola; su subestado (`0x089ECF90`) avanza 1→3 y se queda.
  Escribir 5 ahí **sí la cierra** (escena 3) y una vez el menú llegó a avanzar de cuadro con eso.
- **Título (3)**: **START → menú (4)**; **cruz → demo (12)**, que es un partido de attract y corre.
- **Menú (4)**: con el subestado forzado a veces se queda en el cuadro 1 (le falta algo que la intro
  normal carga); otras veces avanza. La vía fiable sigue siendo el port.
- `game.speed.set` no basta con `percent`: el headless mantiene `fastForward` y gana; hay que mandar
  `fastForward: false` para que el tiempo emulado vaya al ritmo pedido (si no, corre ~7× y los tiempos
  de reloj de la prueba se comen el `--timeout-emulated`).

### Barrido de toda la RAM (12/12/2026)

Con `PES6_SKEL_LOG=1` la sonda hace además **un barrido completo de la RAM de usuario** en el primer
modelo: busca tiradas de matrices **4x3** y **4x4** en 1 MB a 1 MB y sólo imprime las que tienen al
menos 6 traslaciones distintas (`[skel] RAM43 …` / `[skel] RAM4x4 …`). El recuento de sitios ahora se
hace sobre la **mejor tirada** (antes usaba la última que hubiera visto). Es la forma de encontrar el
rig si no vive junto al modelo o a la instancia, que es lo que decía el log del 12/12: con los
barridos de 0x2000/0x3000 no aparece ninguna tirada 4x3.

### El mapeo de huesos, por la lista del trozo (12/12/2026)

El dato está en el propio modelo y en el fork `PES-PSP` (`kitserver11/tools/pes6_port/pes6_body_port.py`,
`pes6_boots_port.py`, y `docs/cuerpo_ps2_a_psp.md`): cada trozo guarda en **`+0x90`** su lista de huesos —
**`n1` índices de la tabla 1** (las **19 matrices animadas, idénticas en PS2 y PSP**) y **`n2` de la
tabla 2** (matrices locales; el juego compone la ranura `j` como `local_j × hueso padre` en `0x08815F8C`).
La ranura de una matriz de un grupo es **`(direccion - bone_base) / 4`**, con `bone_base` = el fin de la
cabecera raíz del trozo; esa ranura indexa la lista de `+0x90`. Ejemplo de `body0996`, primer trozo:
`t1:6,11,16 t2:10,11,12,13,20`.

El lector VIF del port ya guarda `n1`/`n2`/`bone_list` y la ranura de cada matriz del grupo (`vif.h`);
con `PES6_VIF_BONES=1` el log lo imprime (`[vifbones] trozo …`). Lo que falta para dibujar el cuerpo PS2
con la animación del juego es llevar esa lista a la matriz que el juego sube al GE para el trozo PSP del
mismo nodo/categoría (tabla 1 → índice directo; tabla 2 → hueso real de la tabla 1 con `real_bone`).

**Textura**: el cuerpo PS2 tiene **otro mapa UV** (y la forma y los huesos difieren algo), así que la
textura del kit de la PSP no lo cubre: hay que usar la textura de PS2/Kitserver (`ps2_0_text.afs` o
`mods/uni`), no la que el juego tiene puesta para el cuerpo PSP.

### Texturas de kit PSP y PS2: el mismo atlas (12/12/2026)

Comparadas las texturas de kit de PES 6 con `pes6_kbin.py` (PES-PSP): la de PS2 es **512×256** y la de
PSP **256×128**, es decir **el mismo atlas al doble**, y al bajar la de PS2 a 256×128 coincide con la de
PSP (diferencia media **1,5** en Arsenal, equipo 64 → PS2 11; **3,2** en Japón, 53 → PS2 8). Por eso el
cuerpo PS2 puede llevar la **textura del juego** (y el HD 2:1 de Kitserver, 1024×512). Los kits HD
cuadrados no se usan. La lista de equipos con su id y el del PS2 está en `mods/uni/equipos.txt`
(`tools/uni_equipos.py`); el orden de equipos del PS2 no es el de PSP y se empareja por imagen.

### El rig, localizado en el código (12/12/2026)

Sin sondas de memoria: el emisor de huesos del GE es **`sceGuBoneMatrix`** (`0x089862CC`; escribe
`0x2A` BONEMATRIXNUMBER y `0x2B` BONEMATRIXDATA). El bucle que sube los huesos está en `0x088233BC`
(dentro de la función de modelo que empieza sobre `0x08822A50`):

- número de huesos = `*(instancia + 0x1C)`;
- lista de índices u16 = `instancia + *(instancia + 0x20)`;
- matriz de cada hueso = **`*(*(0x089E3B2C)) + índice * 0x40`** → matrices **4x4** (de ahí salen los 12
  floats 4x3 que empaqueta el GE).

El global `0x089E3B2C` es el **objeto de animación/modelo del momento**; su primer puntero es el array de
las **19 matrices del rig**. Por eso el barrido de la RAM (`0x08800000-0x0A000000`) no lo encontraba:
el array puede estar en la **scratchpad**. La sonda `[skel] rig:` (con `PES6_SKEL_LOG=1`) imprime el
objeto, el array, el número de huesos, la lista de índices y las traslaciones.

Con esto: la interpolación a 60 fps de los huesos y el skinning de los cuerpos PS2 (tabla 1 = el array
del rig, en orden) ya tienen de dónde leer sin buscar a ciegas.

### La estructura del rig, ya decompilada (12/12/2026)

Con Ghidra en el teléfono (`build/ghidra_proj`, descompilador aarch64 propio) se confirmó el código:

- **`FUN_0882331c`** (el bucle 0x088233BC) sube los huesos de un modelo: la instancia lleva
  **`+0x1C` = huesos de tabla 1**, **`+0x24` = de tabla 2**, la lista de índices u16 de tabla 1 en
  `+ *(instancia+0x20)` y la de tabla 2 en `+ *(instancia+0x28)`. Las matrices son
  **`(*_DAT_089e3b2c)[0] + índice*0x40`** (tabla 1) y **`(*_DAT_089e3b2c)[1] + índice*0x40`** (tabla 2),
  o sea **4x4 de 64 B**. Hay un camino rápido para un solo hueso de tabla 1 (`FUN_089851f8(2, matriz)`).
- **`FUN_08815f8c`** compone la tabla 2: `matriz = local_j × (*_DAT_089e3b2c)[0][padre_j]`, con las
  matrices locales en `instancia + *(instancia+0x1C)` y los pares (marco, padre) s16 en
  `instancia + *(instancia+0x18)`.
- Por tanto **el rig (19 matrices animadas, 4x4) es `(*_DAT_089e3b2c)[0]`**, y la tabla 2 compuesta del
  PSP es `[1]`. Para el cuerpo PS2: los índices de **tabla 1** salen directos de `[0]`; los de **tabla 2**
  se componen como el juego (`local_j × [0][padre_j]`) usando las locales y los pares del modelo PS2.
  Para la interpolación a 60 fps: lerp/slerp de las 19 matrices de `[0]` entre los dos pasos de lógica.

## Las matrices del rig, confirmadas en el código (13/12/2026)

`FUN_089862cc` (`sceGuBoneMatrix` del juego) empaqueta la matriz `i` para el GE leyendo el 4x4 a
**paso 0x40** y enviando, en este orden, las **columnas 0..2 de las 4 filas** — con la traslación en
los elementos **12, 13, 14** (fila 4) y descartando la 4.ª componente de cada fila (3 bytes por
valor, `>> 8`). El GE la aplica como **vector fila**:

    x' = x*M[0]  + y*M[4]  + z*M[8]  + M[12]
    y' = x*M[1]  + y*M[5]  + z*M[9]  + M[13]
    z' = x*M[2]  + y*M[6]  + z*M[10] + M[14]

Antes el cuerpo PS2 aplicaba la matriz **traspuesta** (`M[1]`, `M[2]`…), de ahí la pose deformada.
`FUN_08815f8c` compone la tabla 2 con `local_j × tabla1[padre_j]`, el padre es el **segundo** s16 del
par (`+2`) y las locales van a paso 0x40: todo como lo hace `ps2body.c`.

El cuerpo PS2 ya sale en el **espacio del mundo** (las traslaciones del rig son la posición del
jugador), así que la malla se marca con `scale = 1.0` y `mesh_draw` no la vuelve a dividir por 32768;
las mallas de los mods siguen con la escala de siempre.

## Desensamblador de VU micro (13/12/2026)

`tools/vu/vudisasm.py` desensambla las instrucciones de 64 bits del VU (lower + upper)
con las tablas de PCSX2 (`DisVUmicro.h`, `DisVUops.h`): opcode, registros, máscaras
`xyzw`, inmediatos y sub-opcodes T3. Probado contra el único bloque de microcódigo del
ELF PS2 (`SLES_543.62`, ~`0x2BE000`–`0x2C4000`), que resulta ser el **kernel de unpack
de VIF1** (`XTOP`, `ILW`, `LQ`, `JALR`, `IBNE`, `upper` a `NOP`), no el de skinning.
El de skinning (19 matrices + `XGKICK`) no está en el ELF ni en `over_PS2.afs`: haría
falta un volcado de los 16 KiB de micro del VU1 (savestate de PCSX2). Ver
`tools/vu/README.md`.

## Dónde viven las tablas del rig (13/12/2026)

Las xrefs del global `_DAT_089e3b2c` en el EBOOT dan sólo dos escrituras:

- `FUN_0881631c` → `_DAT_089e3b2c = &DAT_089aff10` y rellena la estructura con punteros
  **fijos**: `[0] = 0x089E19C0` (tabla 1, 19 matrices 4x4), `[1] = 0x089DF9C0` (tabla 2
  compuesta) y `[2] = 0x089D79C0` (una tercera tabla).
- `FUN_08816310` → `_DAT_089e3b2c = 0` al terminar de dibujar.

Por eso en el dibujo el global vale 0 (`[ps2pose] anim 00000000`) pero las tablas siguen
siendo las del jugador que se está dibujando: `ps2body.c` lee la estructura
`0x089AFF10` y usa `[0]` como rig (y compone la tabla 2 con los pares del modelo PS2).
El hook en `FUN_0882331c` no hace falta (no se dispara en el dibujo de jugadores).

## Vía `.bin` (modelo PSP convertido), 13/12/2026

El conversor de `PES-PSP` (`kitserver11/tools/pes6_port/pes6_body_port.py`) sirve, pero el
bloque de nivel 0 convertido (157 KB) comprime a 60 876 B y **no cabe** en el hueco de la
entrada 1129 (47 104 B). Con `--complete --only-high` queda en **42 489 B** (bloque 1 =
169 904 B, LODs 2-4 vacíos) y sí cabe: se instala como miembro del AFS **por número de
slot**, no por entrada: `mods/<parche>/afs/0_text/3144.bin` (0x8000 = 32768; la entrada
1129 empieza en 103 022 592 → 3144), con un `mod.json` con `"replaces": ["afs"]`.

El lector del port exige que el fichero quepa en el hueco del miembro (no amplía la ITOC),
así que esta es la vía sin tocar el motor. Con `--only-high` los jugadores pueden
desaparecer a distancia (LODs vacíos).

## Pose de reposo verificada sin el juego (13/12/2026)

- Con `body0996` (rama `MODs`): `mundo = Σ w · (pos/16, 1) · M[ranura]`, con las 19 matrices de `+0x80` y la
  tabla 2 como `local × T1[padre]`, da un cuerpo completo en T. Lector, ranuras, pesos e índices están bien.
- `ps2body.c`: se quita la sustitución por la paleta GE de la primitiva PSP (sus ranuras no son las del trozo
  PS2) y se ocultan las variantes excluyentes (categorías 1, 39, 41, 43–48, 53 y nodo 0x7d).
- Sin probar en partido. Pendiente: capturar el rig en el hilo del juego (con el GE en su hilo, `0x089E19C0`
  puede ser ya de otro jugador; probar con `PES6_GE_ASYNC=0`), confirmar la escala `/32768` con las matrices
  del juego y leer la visibilidad por jugador (`0x08815F7C`).

### Primera prueba en partido (13/12/2026)

- Triángulos gigantes: la traslación local de la tabla 2 se sumaba sin escalar (ranura 3 a 29 957 unidades
  de su padre; correcto, 14,6). Se divide entre 2048. **ACLARADO (17/12/2026, `docs/76` y `docs/77`):** la tabla 2 del VIF ya está en unidades del modelo
  (`local_j × T1_raw[padre]` = `T1_raw[frame]`, error máx 4,7e-4): en el **conversor/preview** (T1 raw,
  `pos/16`) NO se divide `/2048`; dividirlo deformaba hombros, pantaloneta y botas. En el **runtime**
  `ps2body.c` el rig vivo `0x089AFF10` tiene la parte lineal de T1 escalada ~2048× respecto a la
  traslación (vértices `/32768`), así que allí el `/2048` de la traslación local SÍ es necesario para
  que `local_j × T1_vivo[padre] = T1_vivo[frame]`; se restauró en `docs/77`.
- Escala de juego medida con `PES6_PS2POSE`: filas de la matriz ≈ 263; hueso 6→11 = 14,6 (reposo 113,4,
  ×0,129 = 263×16/32768). El divisor `/32768` de los vértices es correcto.

- Segunda prueba: 1938 de 3820 vertices (rigidos, peso 0) caian en (0,0,0). Van al primer hueso de su grupo.

## Pose por jugador (14/12/2026)

- Video en el Retroid: un solo cuerpo en el centro y sin marcador. Causas probables: la pose se leia al dibujar (una
  memoria para todos) y la malla de mod ocultaba todo hasta el `model_render` siguiente.
- `ps2body.c`: copia del rig tras cada `model_render`; cada primitiva de kit con huesos busca su rig por las matrices
  que trae; gancho propio (`pes6_ge_set_body`) que solo omite las primitivas de cuerpo de ese jugador.
- Sin probar en partido. El log dice cada 10 s `cuerpos dibujados` y `primitivas sin pose`.

## Tiras de triángulos (14/12/2026)

- Primera prueba con pose por jugador: poses bien (0 sin pose), pero el cuerpo salía en astillas.
- Causa: `run_idx` son **tiras** y `ps2body.c` las tomaba como triángulos sueltos. Ahora se convierten a triángulos
  (sin los degenerados de la paridad). Comprobado en pose de reposo fuera del juego; sin probar en partido.

## Pieza a pieza (14/12/2026)

- Antes: todo el cuerpo con la textura del kit y con un filtro fijo de variantes.
- Ahora: gancho `body_chunk_draw` (`0x08817034`, llamado desde el bucle `0x08816CE4` solo para trozos visibles). La
  primitiva cuyo vértice cae en un trozo se cambia por los trozos PS2 del mismo nodo y categoría, con la textura, el
  desplazamiento de UV y el wrap del juego. Si la pieza PS2 no cubre los huesos de la del bloque 1, o es la categoría
  39 o mayor, se dibuja la del juego.
- Sin probar en partido.

## Cuerpo PS2 entero por jugador (sin probar en el juego)

Sustituye al «pieza a pieza»:

- Piezas: `ps2vis.c` transcribe la función de PS2 `0x002D0E20` (nivel 0); coincide con el ejecutable en 6000 objetos de aspecto aleatorios. Se calculan en el gancho `player_parts` (`0x08935CF0`).
- Modelo: hash de los vértices del cuerpo de PSP que el juego tiene en memoria (`ps2body_ids.h`, `tools/ps2body/ids.py`). En `ram_2.bin` da 71 (Arsenal) y 0 (London FC). Hacen falta los `body0996.vif`…`body1144.vif` en `mods/models/`.
- Botas: desde el 15/12/2026 se dibujan las del modelo PS2 (`PES6_GAME_BOOTS=1` devuelve las del juego); los tacos (categorías 49-52) usan la 52 (la que mejor coincide con la suela de la F50 Tunit; el valor de fábrica de PS2 es la 49, `0x1B42F0`, tabla `0x3B1170`); `PES6_STUDS=0..4` en env.txt lo cambia. Falta leer el tipo editado por botín (`o[0x3e]`).
- Manos y guante (17/12/2026, decisión final): se usan **las propias del modelo PS2** (LOD 0), no las deformables de la PSP (entrada 5451). `ps2body.c` añade a la máscara las manos del modelo (nodo `0x65` cats 2/42) y el guante (nodo `0x7b` cats 1/53), oculta las mallas fijas de mano de la PSP (nodo `0x65` cats 41-50) y ya no instala los ganchos `player_state_near`/`hand_select`: las banderas de las deformables se quedan a 0. Ver `docs/77-runtime-ps2body-tabla2-manos.md`. Nota histórica: los ganchos deformables (entrada 5451, `0x08840618`/`0x088485D4`) se probaron el 15/12 pero se retiraron al solaparse con las manos rígidas del modelo.
- Pendiente: probar en el dispositivo; manos deformables de PS2; animación a 30 claves/s. El PSP no lee `p[0xd]`, `o[515]` ni `o[516]`: esos accesorios dependen de que el juego rellene los bytes.

### Huesos en la GPU (sin probar en el juego)

La geometría de cada pieza se prepara **una vez**, en el espacio del modelo, partida en tramos de
ocho huesos como mucho; por jugador y cuadro solo se calculan las matrices. La mueve el mismo
shader que a los cuerpos del juego (`PES6_GPU_XFORM`, docs/43); sin él, la CPU.

Funciona con la GE en su hilo (segundo núcleo): el rig se captura al construir la lista y el
«ya dibujado» va por buffer de dibujo, no por vblank. **Quitar `PES6_GE_ASYNC=0` de `env.txt`.**

Comprobado fuera del juego con los 149 modelos y una pose al azar: mismos triángulos y la misma
forma que el cálculo anterior (salvo el redondeo de los pesos a 1/128).

### Mallas fijas en la GPU (sin probar en el juego)

Con los huesos en el shader, los vértices de cada tramo no cambian: en Vulkan se escriben **una vez**
en un buffer propio (`gl_fixed_add`, ge_vk.c) y cada cuadro solo se manda el dibujo con sus huesos.
En el Snapdragon 865, antes de esto, el partido iba a 20–30 fps con el hilo de dibujo al 66–80 %.
El log da `[ps2body] N ms por cuadro en el hilo de dibujo`.

### Reconocer al jugador (sin probar en el juego)

En el 865 los cuerpos costaban 14–28 ms por cuadro. La búsqueda del rig recorría los 64 guardados en
cada primitiva (13,5 µs en x86, unas 2000 por cuadro). Ahora basta un hueso igual; los bloques sin
modelo se descartan antes. Saltarse en el hilo del juego los trozos repetidos (1.1.5) hacía parpadear
los cuerpos (confirmado en el 865: con `PES6_PS2BODY_SKIP=0` no pasaba) y se quitó.

### Optimizacion de CPU con cuerpos PS2 (16/12/2026)

- **ge.c:** cuando una primitiva ya la sustituye una malla (`g_body`, cara/pelo), se salta el bucle que
  transformaba y skineaba sus vertices en CPU para descartarlos despues. Ahorra el trabajo de todos los
  trozos PSP reemplazados por piezas PS2.
- **ps2body.c:** el hook cachea en el hilo del GE el rango (`g_ver_range`), el modelo VIF del bloque
  (`g_ver_block`), las piezas del rig (`g_ver_who`/`g_ver_vis`) y las categorias `psp_cats` por version;
  solo entra al mutex al cambiar la tabla. Reutiliza el rig copiado si la version y los huesos de la
  primitiva siguen siendo los suyos, guarda el hash del rig al hacer `push_rig` (sin recalcularlo por
  primitiva) y consulta `bits` sin recorrer `g_who`/`g_vis` en cada llamada.
