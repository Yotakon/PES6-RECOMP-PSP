# 69 — P6M Paso 2: runtime nativo de caras y balones + conversión de balones por mapa (16/12/2026)

Avance del Paso 2 de P6M en el runtime Android. En esta entrega se migran al consumo nativo P6M
las **caras/pelos** y los **balones**, y el menú Datos > Conversión de balones pasa a leer
`balls/map.txt`. Quedan para la siguiente entrega de la fase el adaptador P6M→GE de estadios
(`p6mesh.c`/`assets.c`) y el skinning/SKEL/ANIM de cuerpos P6M.

## Caras y pelos P6M (`mesh.c`, `faces.c`)

- `pes6_mesh_load()` detecta la firma `"P6M "` y carga con `p6m_model_load()`: rellena `v`
  (`x,y,z,u,v,nx,ny,nz`), índices, `morph` (canales `gesture_0..14`), `part[3]` y la textura
  embebida `TEX` del material (`tex_px/tex_w/tex_h`, RGBA8 de P6M → `0xAABBGGRR` con tope 512).
- `pes6_mesh_scan()` acepta `.p6m` además de `.mesh` (P6M1 legado) en `faces/`, `hair/` y
  versiones; `map.txt` acepta líneas `.p6m`; `<nombre>_pelo.p6m` y `hair/<id>.p6m` enlazan el
  pelo igual que antes. `faces.c::mesh_hair_ready()` reconoce la textura embebida sin PNG/PAM.
- Los P6M1 legados siguen cargando con su PNG/PAM (`pes6_mesh_texture()` como respaldo) para
  migración; el conversor del menú y `tools/cara/` ya generan `.p6m`.

## Balones P6M y mapa (`balls.c`, `ball3d.c`, `balltex.c`)

- `balls.c` acepta modelos `.p6m` en `map.txt`; el motor del juego usa su balón 0 como
  stand-in y la GE sustituye las tiras con el P6M (mismo hook `ball_hook` que los `.bin` PC).
- La **textura externa PNG del mapa es opcional y solo para balones**: si el `map.txt` la
  nombra y se puede leer, sustituye a la textura embebida en el P6M/GE (permite textura de
  mayor resolución o cambiar la textura sin tocar el modelo); si no existe, se usa la
  embebida. Para el AFS del juego, si no hay PNG externo se sintetiza la textura de balón
  256×256 desde la embebida con `pes6_balltex_from_px()` (`balltex.c`).
- La previa 3D (`ball3d.c`) reconoce `"P6M "` y usa la textura embebida si no hay PNG
  externo; si hay PNG externo, manda el externo.
- Los modelos `.bin` de Ballserver siguen convirtiéndose igual; los balones `@N` del juego
  no tienen archivo que convertir.

## Conversión de balones por mapa (`pcball.c`, `assetconv.c`)

- Con `balls/map.txt` presente, Datos > Conversión > **Balones PC** ya no convierte `.bin`
  sueltos por nombre de modelo: recorre el mapa (`nombre","modelo","textura`), resuelve modelo
  y textura relativos a `balls/`, y genera **un `.p6m` por balón** en
  `<salida>/<balls>/mdl/<nombre_del_selector>.p6m` con la textura de ese balón embebida.
- Si dos balones comparten modelo, el modelo original (`mdl/foo.bin` o `mdl/foo.p6m`) **no se
  toca ni borra**: se crea un P6M por balón (misma geometría, su propia textura) con su nombre
  del selector. Si el modelo del mapa ya es `.p6m`, se copia con la textura nueva (cambiar
  textura sin cambiar modelo).
- El `map.txt` de salida conserva el nombre visible y la textura, y cambia el campo modelo a
  `mdl/<nombre_del_selector>.p6m`; las líneas `@N` se dejan tal cual. La barra de progreso
  cuenta las entradas convertibles del mapa.
- Prueba host con mapa de 3 balones (`Pelota A/B` mismo `.bin` con dos PNG distintos y
  `Pelota C` con `.p6m` + PNG): salen `Pelota A.p6m`, `Pelota B.p6m`, `Pelota C.p6m` (3/3,
  0 fallos), `map.txt` reescrito, originales intactos y los tres validados por `p6m validate`.

## Pruebas y estado

- Compilados con host `cc` todos los objetos tocados (`mesh.c`, `faces.c`, `balls.c`,
  `ball3d.c`, `balltex.c`, `pcball.c`, `assetconv.c`, `p6m.c`, `p6m_import.c`, `p6m_view.c`,
  `png.c`) con includes de `third_party/psprecomp`.
- `pes6_mesh_load()` con `face_pc.p6m` (cara PC del Paso 1): 1 094 v, 2 033 tri, textura
  embebida 256×512 y morphs cargados.
- **Pendiente de esta fase:** adaptar `p6mesh.c`/`assets.c`/GE al banco de estadios P6M y
  skinning/SKEL/ANIM de cuerpos; regenerar el pack/estadio PSP con el fix de alfa `V4-8`;
  `P6PAK/P6TX/P6M2/P6M1` siguen como lectores legados hasta terminar la migración.

## Estadios P6M nativos y CI (continuación Paso 2)

- **Indice de assets (`runtime/common/assets.c|h`):** reescrito para escanear
  `<raiz>/assets/stadiums` (y `<raiz>/assets`) o `PES6_ASSETS` (carpeta o `.p6m` suelto)
  buscando `stadium_XX_slotNN.p6m`; API `pes6_assets_find(stadium,slot)`,
  `pes6_assets_has_stadium`, `pes6_assets_count/at`. Se retiro del runtime la lectura de
  P6PAK/P6M2/P6TX (`p6pak.c` queda solo como codigo de migracion/CLI).
- **Puente P6M -> GE (`p6mesh.c`):** carga cada `.p6m` de estadio con `p6m_file_load`
  (GEOM+MATL+TEX embebidos), agrupa secciones por material, omite overlays (`section.flags`)
  y texturas de cielo (`2718`) / mascaras negras o alfa<=8, convierte RGBA8 -> texels
  `0xAABBGGRR`, usa color/luz horneada `rgba` del vertice, TEX embebida como `pes6_ge_mesh.px`,
  conserva heuristicas de alfa (atest/blend/line/ground_decal/bilinear) y aplica `mat.blend`.
  `ge.c` vuelve a ocultar las primitivas estaticas del estadio del juego (`VTYPE 0x19E`)
  cuando la malla P6M de escena esta activa.
- **Selector (`stadiums.c`):** los estadios `PS2 NN` se listan si existe `slot 8` P6M; al
  seleccionarlos restaura el 9583 del juego, llama a `pes6_p6mesh_select(ps2idx)` y guarda
  `last.txt`. Los mods PSP `stad1_main.bin` siguen por su camino (9583 suelto + paquete 55 a
  ceros).
- **CI/emulador:** `emulador.yml` genera `fork/data/stadiums_p6m` con
  `p6_import.py stadiums ... --stadium 2` (sin `--psp-template`); `tools/ci/emu_run.sh` lo
  sube a `<raiz>/assets/stadiums/` junto a `mods/stadiums/last.txt`. Android crea
  `assets/stadiums` al arrancar (`pick_root`).
- **Prueba host:** harness con `assets.c`+`p6mesh.c`+`p6m.c` sobre
  `tmp/assets/stadiums/stadium_02_slot08.p6m` sintetico (2 secciones, rojo + cielo 2718):
  escaneo 1 malla, carga 1 grupo, 1 triangulo, textura `FF0000FF`, cielo omitido.
- **Prueba real (ISO PS2 ES):** `p6_import.py stadiums "/storage/emulated/0/ROMs/ps2/Pro Evolution Soccer 6 (Spain).iso" DIR --stadium 2` genero 12 `.p6m` (slot 8: 7 844 v / 4 227 tri / 181 secciones / 31 mat / 30 tex, 2 241 120 B; slots 0..11, 6.9 MB totales). `p6m validate stadium_02_slot08.p6m`: PASS, bbox -6081.25..6081.25 / -3020.75..7.31 / -4398.62..5434.37, 0 degenerados. Harness host con `assets.c`+`p6mesh.c`+`p6m.c` y `PES6_ASSETS=DIR`: 12 mallas P6M indexadas; estadio 2 carga 31 mallas, 348 secciones, 4 960 triangulos y 31 texturas.
- **Pendiente:** probar el estadio P6M nativo en emulador/telefono (claros/axiales y
  omision de `VTYPE 0x19E`), regenerar/copiar estadios P6M reales a `assets/stadiums/` en el
  telefono, y el mapeo `SKEL`/pesos/`ANIM` de cuerpos P6M al rig PS2 (`TODO: VERIFICAR`).

- **Prueba CI (run 49979507592):** `Emulador` en `main` (x86_64, Vulkan, camara 1.0,
  150 s) termino en verde. `pes6.log`: `[assets] 12 malla(s) P6M de estadio en
  /storage/emulated/0/PES6Recomp/assets/stadiums`, `[stadiums] PS2 02 Catalonia Stadium
  (nativo P6M estadio 2)`, `[p6mesh] estadio 2: 31 mallas, 348 secciones, 4960 triangulos,
  31 texturas`, `[p6mesh] estadio nativo 2 activo`; escena 8 a 28,7 fps (SwiftShader), sin
  errores de P6M. Capturas `t0030..t0150.png` (partido en `t0150`).

## Limpieza de triangulo suelto en el centro del campo (17/12)

- **Artefacto visto en CI:** pequena pieza gris/clara sobre el cesped junto al circulo
  central en `t0150` del run 49979507592.
- **Causa:** triangulo aislado de 1 tri (tira ADC independiente `(10,6,14)`) en el modelo
  PS2 del Nou Camp `model 13 / chunk 10`, textura `0x2733`, con vertices P6M
  `(28.6,-46.5,-0.4) (10.1,-46.5,-28.2) (40.1,-24.4,-28.2)`; su UV cae en una zona blanca
  semitransparente de la textura. No era un fallo del adaptador P6M ni del parser VIF.
- **Arreglo:** `tools/ps2/p6_import.py` (`drop_isolated_triangles`) omite por defecto los
  triangulos de componente unica (sin vertices compartidos con otro triangulo del chunk)
  que estan lejos del resto de su chunk (>16000 unidades crudas) y dentro del centro del
  campo (<8192 unidades del origen); `--keep-isolated` los conserva. Log:
  `slot 08: omitidos 1 triangulo(s) suelto(s) aislados`.
- **Resultado:** `stadium_02_slot08.p6m` pasa de 7 844 v / 4 227 tri a 7 841 v / 4 226 tri;
  `p6m validate` PASS (0 degenerados, bbox identico), `p6_verify.py` PASS con WARNING de
  siempre (falta 0x2752); 0 triangulos elevados dentro del campo.

- **Prueba CI tras la limpieza (run 49990922110, verde):** `pes6.log`: `[p6mesh] estadio 2:
  31 mallas, 200 secciones, 4959 triangulos, 31 texturas` (antes 4960; 1 triangulo suelto
  omitido), `estadio nativo 2 activo`, escena 8 entre 39 y 57 fps en SwiftShader. Captura
  `t0120.png` (saque inicial 00:00) limpia: ya no aparece el trozo gris junto al circulo
  central. (El run previo 49989011700 termino verde pero la app quedo pausada en segundo
  plano; captura no valida.)

## Cesped con luz/sombra y capas de sombra PS2 (17/12)

- **Causa del cesped plano:** el parser VIF de estadios (`tools/ps2/p6_import.py`) saltaba mal la orden
  `STMASK` (0x20): la trataba como `STROW`/`STCOL` (20 B en vez de 8 B), se desalineaba y no leia la
  orden `UNPACK V1-16` que asigna a cada vertice su entrada de la tabla de colores `V4-8` (indice de
  direccion VU en la tabla). Ademas `decode_stadium_chunk` promediaba toda la tabla `V4-8` en un solo
  color gris por trozo, perdiendo la iluminacion horneada por vertice.
- **Arreglo en `p6_import.py`:** `STMASK` consume 8 B; se leen `UNPACK V1-16` (punteros por vertice a
  la tabla `V4-8`) y se reconstruye el `rgba` por vertice (canales x2, como el resto de PS2->P6M). El
  cesped recupera los degradados/bandas de siega y las sombras horneadas de PS2; el resto de trozos
  tambien.
- **Capas de sombra/decales (`flags=1`, V4-8 negro con alfa):** ya no se omiten en `p6mesh.c`; se
  dibujan con mezcla alfa source-over y sin escritura de Z (`blend`/`ground_decal` tambien si algun
  vertice tiene alfa<255), y se deja de blanquear colores de vertice negros. Entran las sombras
  reales (mascara blanca 0x2717 y otras); la textura 0x2724 (RGB negro, patron de rejilla) se sigue
  omitiendo con `rx_texture_black` porque no es la sombra horneada del estadio.
- **Verificado en host:** `stadium_02_slot08.p6m` 7 841 v / 4 226 tri (PASS, `p6_verify` PASS con
  WARNING de 0x2752); cesped con 12/4/14/18 colores por trozo (rango 0..255) en vez de 1 gris.
- **Sombra 0x2717:** sus triangulos tienen y=0/-0.625; el umbral de suelo de `p6mesh.c` pasa de 0.02
  a 2.0 unidades para que el grupo se dibuje como `ground_decal` (ZTST=ALWAYS, sin z-test) con
  mezcla alfa, igual que en PS2, y se vea la sombra horneada grande del estadio.

- **CI tras el arreglo (run 50069382856, verde):** `[p6mesh] estadio 2: 37 mallas, 214
  secciones, 5119 triangulos, 34 texturas` (sin 0x2724); capturas `t0140`/`t0160`/`t0180`:
  cesped con bandas de siega suaves y sin la rejilla oscura; el brillo del campo queda en el
  rango de la referencia PS2 (aprox. 95..137 vs 100..136).

## Ocultar todas las variantes del estadio PSP (17/12)

- **Sintoma:** el estadio de la PSP seguia dibujandose encima del P6M; las texturas
  parpadeaban por z-fighting entre ambos modelos.
- **Causa:** el ocultado comparaba `VTYPE == 0x19E`, pero los trozos del estadio de la PSP
  usan varias VERTEXTYPE con los mismos bits bajos: `0x19E` (228 trozos), `0x459E` (32),
  `0xC59E` (14), `0x1059E` (6), `0x1C59E` (5), `0x1459E` (3), `0x859E` (2) (entradas
  9581-9584). Las variantes con pesos (`f.wt`) tambien se colaban por el filtro `!f.wt`.
- **Arreglo (`ge.c`):** se ocultan todas las primitivas con `(VTYPE & 0x1FF) == 0x19E`
  cuando la escena P6M esta activa, sin excluir `f.wt`; cuerpos/jugadores/balon usan
  `0x122` (bits bajos distintos) y no se tocan. `p6mesh.c` admite tambien escena 15
  (WIRELESS).
- **Copia local de assets:** 12 `.p6m` actualizados en
  `/storage/emulated/0/PES6Recomp/assets/stadiums/` (`stadium_02_slot08.p6m` SHA-256
  `07a73781e48e3593f67aac9c28f703614fa8ade811e490b6f962a619c50218f4`); probar con APK que
  incluya este `ge.c`.

## 9583 minimo para estadios nativos P6M (17/12)

- **Objetivo:** que el juego no cargue el estadio PSP por defecto (texturas + 17 modelos,
  ~710 KB descomprimidos en los bloques 0/1/2) cuando hay un estadio nativo P6M activo.
- **Formato 9583 (PSP):** cabecera 0x20 + contenedor `{5, 8, offs[5]}`; bloques 0..3
  comprimidos con zlib (`00 06 01 00` + comprimido/descomprimido) y bloque 4 crudo.
  Bloques 0/1 = texturas (12/59 ranuras), bloque 2 = 27 modelos; bloques 3/4 = datos de
  clima/luz/camara/colision. El loader `0x08838BE8` descomprime los 5 bloques; los
  consumidores `0x0881FBC8` (texturas) y `0x0882E1A4` (modelos) saltan las ranuras NULL.
- **`stadiums.c`:** en el primer estadio nativo genera `9583` minimo leyendo el 9583 original
  del disco (`psp_io_disc_read` de `0_text.afs`, entrada 9583): bloques 0/1/2 con el mismo
  numero de ranuras pero todas vacias (zlib minimo), bloques 3/4 copiados tal cual. Lo sirve
  en la ranura virtual 81, sirve la 55 a ceros y apunta la tabla `0x089B1754` a 9583.
  Log esperado: `[stadiums] 9583 minimo listo: 8192 bytes` y `[stadiums] ... (nativo P6M
  estadio 2, 9583 minimo)`. Si falla, usa el 9583 original y `ge.c` oculta sus primitivas
  como respaldo.

## Arreglo del TEXFUNC capturado y bandas de siega (17/12)

- **Regresion tras el 9583 minimo:** al no dibujarse el estadio PSP, `g_ov.cmd` (capturado en
  el primer primitivo estatico) traia otro `C_TEXFUNC`; `scene_mesh_draw` no lo reseteaba y
  el cesped salia plano/amarillento y las lineas/sombras transparentes (capturas CI del run
  50079371487). `ge.c` fija ahora `C_TEXFUNC=0x100` (modulate + alfa textura),
  `C_DITHERENABLE=0` y mascaras 0, y deja `c.tex_func=0`.
- **Bandas de siega y tono del cesped (`p6mesh.c`):** la textura 0x2710 se tinta al verde de
  la referencia dia despejado (R*258/256, G*276/256, B*261/256; media iluminada ~106/124/77);
  sobre la malla del cesped se anyade un overlay sintetico con la misma geometria, UV en U
  segun la X del campo y textura 256x8 con 20 bandas alternas (negro alfa 46 en las impares,
  ~18% de oscurecimiento), ordenado antes de sombra/lineas (`line_layer=-1`,
  `ground_decal=1`). La sombra del techo 0x2717 y las lineas 0x2711 se dibujan encima como
  antes. Doc `docs/62` confirma que 0x2717 es la mascara alfa de sombra del techo.

## Camara real del juego para la escena P6M con 9583 minimo (17/12)

- **Sintoma:** con el 9583 minimo el cesped P6M se cargaba (`37 mallas, 35 texturas`) pero
  en partido se veia el campo base liso/oliva con una costura, sin lineas ni sombra.
- **Causa:** con el 9583 original las primitivas estaticas del estadio PSP dominaban `g_ov` y
  su `V*W` coincidia con la camara; sin esos modelos `g_ov` se llenaba (n=8) con las matrices
  locales de balon/sombras/marcadores (`VTYPE 0x122`, `0x183`) y `scene_mesh_draw` dibujaba
  el estadio con una camara totalmente distinta a la del juego. La vista real esta en
  `0x089D66D0` (`camera_view`, float[16]): en las primeras tomas coincidia exacto con el
  `V*W` de `g_ov`; en partido diferian (p. ej. `cam(-41,-28,2661)` vs `ram(934,-171,3155)`).
- **Arreglo (`ge.c`):** `camera_ram_view()` lee `0x089D66D0` y empaqueta los 12 valores que
  pasa `sceGuSetMatrix(GU_VIEW)` (indices `0,1,2,4,5,6,8,9,10,12,13,14`) al formato 4x3 de
  la GE; `overlay_draw` usa esa camara (y `cmd`/`proj` del ultimo primitivo 3D en perspectiva,
  `g_fb`, actualizado aunque tenga huesos) y deja `g_ov`/`V*W` como respaldo si la vista no es
  valida. Se reinicia `g_ov`/`g_fb` en cada borrado o cambio de cuadro.
- **Verificado en CI (run 50125395560, verde):** `[p6mesh] estadio 2: 37 mallas, 214
  secciones, 5119 triangulos, 35 texturas`; capturas `t0160`/`t0180`/`t0200`: cesped P6M con
  textura, bandas de siega, lineas `0x2711`, sombra del techo `0x2717` y gradas. El overlay
  de siega esta como malla 31 del set (38 mallas, `256x8`, `blend=1`, `ground_decal=1`,
  `line_layer=-1`, alfa 46 en bandas impares).

## Redes, vallas, publico y muros: cierre del estadio P6M (17/12)

- **Redes visibles:** el 9583 minimo conserva ademas `0x2716` (bloque 0 ranura 6), los modelos
  de red 24/25 (bloque 2) y `0x274e`/`0x274f` (bloque 1 ranuras 42/43); `0x2750` es el
  banderin de corner (comprobado con la textura PSP) y `0x27d8` el publico. Las redes del
  juego se dibujaban antes de `overlay_draw` y el cesped P6M (transparente la red, con
  escritura de profundidad el cesped) las tapaba: `ge.c` dibuja ahora la escena P6M al
  empezar el 3D (`draw_prim`, primer primitivo en perspectiva del cuadro) y deja solo sombras
  dinamicas y clima en `overlay_draw`. Capturas `t0180`/`t0200` del run 50139130659 muestran
  la red en la porteria.
- **Vallas y hueco detras:** `p6mesh.c` sintetiza texturas para los materiales de valla
  `0x283c..0x286a` (8 variantes compartidas) y para el publico `0x27d8/0x27d9` (ruido oscuro
  con alfa, `blend`); se cargan tambien los muros/estructuras de los paquetes de publico
  (slots 0 y 4, 1..3 y 5..7 repiten estructura y su publico no tiene textura). El hueco
  blanco de la grada baja desaparece y las vallas se ven en el borde del campo
  (`t0260` del run 50145536300, CI verde: `61 mallas, 399 secciones, 7056 triangulos,
  58 texturas`).
- **Orientacion/camara (corregido despues, ver seccion siguiente):** se creyo que la
  diferencia de lado del detalle superior era solo la camara de saque; al comparar con la
  referencia PS2 se confirmo que el modelo P6M estaba girado 180 grados respecto al mundo
  de la PSP y `scene_mesh_draw` aplica ahora esa rotacion.

## Correccion de orientacion: giro de 180 grados del estadio P6M (17/12)

- **Sintoma:** al comparar con la referencia PS2 de dia, la cubierta superior del
  estadio salia en el lado contrario (izquierda en vez de derecha) y la sombra `0x2717`
  tambien quedaba en el lado opuesto; el modelo P6M de PS2 estaba girado 180 grados
  respecto al mundo/camara de la PSP (el campo y las lineas son simetricos y no lo
  delataban).
- **Arreglo (`ge.c`):** `scene_mesh_draw` aplica a la escena P6M la rotacion de 180
  sobre Y como matriz de mundo (`S.world`: x->-x, y->y, z->-z) antes de dibujar; el
  campo, lineas, redes, vallas y sombra siguen alineados con jugadores/balon.
- **Verificado en CI (run 50201920584, verde):** captura `t0260` (camara amplia de
  saque) muestra la cubierta oscura en la parte superior derecha como la referencia
  PS2 y la sombra `0x2717` en el lado derecho (`p10` de verde del cesped baja a 69);
  `t0160`/`t0180` mantienen cesped, lineas, redes y vallas. Log `[p6mesh] estadio 2:
  61 mallas, 399 secciones, 7056 triangulos, 58 texturas`.

- **Vallas del fondo tapadas por la textura base (17/12):** las vallas sinteticas
  `0x283c..0x286a` estaban en el mismo plano que la malla base de vallas del slot 9
  (material `0x271b`, 128x128); `mesh_cmp` ordena por tamano y la base se dibujaba despues,
  tapandolas. La textura sintetica de valla pasa a 256x32 para ordenarse despues de la
  base y verse encima en todo el perimetro; CI 50207249497 (verde) muestra las vallas
  publicitarias tambien en el fondo (`t0260`/`t0280`) con `61 mallas, 399 secciones,
  7056 triangulos, 58 texturas`.

## Variantes de dia lluvia y nieve con cielo nativo P6M (18/12)

- **Variantes PS2:** cada estadio tiene 6 grupos en `SLES_543.62` (`PS2_GROUP[s*6+v]`):
  0 dia despejado, 1 dia lluvia, 2 dia nieve, 3 noche despejado, 4 noche lluvia,
  5 noche nieve. `tools/ps2/p6_import.py` acepta `--variant V` repetible y escribe
  `stadium_XX_slotNN.p6m` para la 0 y `stadium_XX_vV_slotNN.p6m` para las demas;
  `p6_verify.py` y `p6_export.py` aceptan `--variant`. Comprobadas Nou Camp 0, 1 y 2
  contra el VIF PS2: `p6_verify` PASS con WARNING (solo faltan texturas ausentes en el
  disco PS2: `0x2752` y publico/vallas `0x27d8/0x283c..`); slot 8: v0 4257 tri/31 tex,
  v1 4414 tri/33 tex, v2 4432 tri/36 tex.
- **Cielo nativo (`0x2718`):** antes se omitia el modelo 0 del paquete PS2 y se veia el
  cielo claro de la PSP. `p6_import.py` conserva ahora ese modelo en la malla principal
  (slot 8) con su textura de cielo de la variante: dia despejado azul claro
  (`~195/195/214`) y lluvia/nieve gris nuboso (`~145/150/147`). `p6mesh.c` carga el
  material `0x2718` con `pes6_ge_mesh.sky=1` y lo ordena primero; `ge.c` lo dibuja como
  fondo antes del resto de la escena, sin z-test ni escritura de profundidad, para que
  gradas, techo, jugadores, redes y vallas lo tapen en vez de quedar ocultos por la caja
  de cielo.
- **Seleccion por clima:** `weather.c` expone `pes6_weather_kind()` (0 despejado,
  1 lluvia, 2 nieve). `assets.c` indexa `variant` en
  `pes6_assets_find_variant(stadium,variant,slot)` y `p6mesh.c` recarga la escena con la
  variante 1 (lluvia) o 2 (nieve) del clima del partido; si el archivo de esa variante
  no existe, cada slot cae a la variante 0. En partido de dia lluvia/nieve se ven asi
  el cielo gris, los modelos de lluvia/nieve de PS2 (slot 8) y las texturas del campo
  correspondientes, manteniendo la orientacion de 180 grados y las vallas sinteticas.
- **CI (verde):**
  - run `50227851939` (`PES6_WEATHER=rain`): log `[weather] ... rain, heavy`,
    `[p6mesh] estadio 2 v1: 66 mallas, 406 secciones, 7256 triangulos, 63 texturas`,
    `estadio nativo 2 activo (variante 1)`; capturas `t0140..t0180` con lluvia.
  - run `50227859255` (`PES6_WEATHER=snow`): log `[weather] ... snow, heavy`,
    `[p6mesh] estadio 2 v2: 70 mallas, 413 secciones, 7398 triangulos, 67 texturas`,
    `estadio nativo 2 activo (variante 2)`; capturas `t0120..t0180` con el manto de
    nieve `0x2713`/`0x2712`, lineas y copos.
  - run `50229552109` (280 s, `PES6_WEATHER=rain`, commit `52fe64b`): capturas
    `t0260`/`t0280` (camara amplia 07:24) muestran el cielo nuboso gris del cielo PS2
    `0x2718` sobre la cubierta y el marcador, con la cubierta a la derecha como la
    referencia PS2 y cesped/vallas/redes correctos. `emulador.yml` genera las variantes
    0, 1 y 2 y admite el input `clima` para forzar `PES6_WEATHER` en CI.

- **Lluvia de verano (18/12):** el volcado GS de PS2 `lluvia dia verano.gs.zst` tiene
  el mismo cielo nuboso y variante `day_rain` (v1) que el dia lluvioso de invierno; no
  hay variante de estadio por estacion. `weather.c` tira clima en ambas estaciones:
  verano despejado/lluvia, invierno despejado/lluvia/nieve (sin "cubierto" ni velo), y
  `p6mesh.c` elige `v1` con lluvia (`pes6_weather_kind()==1`) y `v2` con nieve (`==2`).
  El cesped `0x2710` recibe el ajuste aditivo exacto de CLUT PS2 por clima (-5/+5/0,
  -10/-10/0, +10/-5/+10 en R/G/B). Doc `docs/52`.

## Camara P6M, cache de texturas y CI Vulkan (18/12)

- **Video del usuario (`screen-20261218-015409.mp4`):** frames oscuros con el estadio P6M
  visto desde otra camara (detras del estadio) y ~30 fps; log `[p6m] 16.59 ms/cuadro CPU
  escena`, `63 draws P6M, 62 set, 57 vbuf, 44 push, 40 binds pipeline`.
- **Causa camara:** `render_frame_begin` (`0x088165CC`) envia proyeccion + vista identidad
  (`0x089AFD20`), asi que `S.view` no contiene la vista real; `camera_ram_view()` leia
  `0x089D66D0` (`camera_view`) desde el hilo GE mientras el hilo del juego lo reescribe en
  pases temporales (camara detras del estadio / frames oscuros). Cambiar a `S.view` provoco
  la regresion de CI `50249363876` (nubes + gradas).
- **Arreglo camara (`ge.c`, `pes6_hooks.h`):** nuevo hook `camera_set_view` (`0x0880C988`).
  Cuando `camera_apply` (`RA=0x08839240`) llama a `camera_set_view(a0)`, se copia la matriz
  float[16] a `g_main_view` en el hilo del juego; `main_camera_view()` empaqueta los 12
  indices de `scapeGuSetMatrix(GU_VIEW)` (`0,1,2,4,5,6,8,9,10,12,13,14`) al formato 4x3 de la
  GE. Escena P6M, sombras dinamicas y overlay usan esa vista (respaldo `g_ov`/`V*W`);
  `g_fb.view` se elimino.
- **Causa rendimiento:** el cache de texturas GPU (`gl_texture` en `ge_vk.c` y `ge_gl.c`)
  indexaba por direccion+paleta+tamano+formato pero no por `repl` (puntero a los texels de
  la malla): las 34 texturas P6M de 128x128 y 15 de 64x64 colisionaban en la misma cubeta y
  se expulsaban/re-subian cada cuadro (16 ms de CPU). Ahora el hash y la comparacion incluyen
  `repl`; `xf_block_new` en modo 1 solo compara 236..252 floats para compartir el bloque de
  camara entre mallas P6M.
- **CI:** `emulador.yml` admite input `graficos` (`gl|vk`; `tools/ci/emu_run.sh` escribe
  `gfx=...` en `settings.txt`) y el motor Vulkan se prueba con `vulkan=1`. Run
  `50252232015` (`PES6_WEATHER=rain`, GL, commit `e5aab3e`): `[p6mesh] estadio 2 v1: 66
  mallas, 406 secciones, 7256 triangulos, 63 texturas`; escena 8 a 29-30 fps en SwiftShader
  y capturas `t0160`/`t0180` con jugador, cesped, area, vallas y porteria correctos (sin
  frames oscuros). Run `50254311097` (Vulkan) con 180 s solo llego a menus (SwiftShader
  ~25 fps en menu); relanzado con 480 s para medir `[p6m]` tras el fix de cache.

- **CI Vulkan `50256172045` (commit `0833e0e`, `graficos=vk`, `vulkan=1`, lluvia, 480 s):**
  `[p6m] ruta GPU fija activa`, `[p6m] 0.04-0.08 ms/cuadro CPU escena (67 mallas,
  7762 tris); fijas GPU 10117 reutilizadas, 0 nuevas; fallback CPU: flag 0, xf 0, buffer 0,
  otros 0; VK: 67 draws P6M, 67 cmds, 17 binds pipeline, 64 set, 23 push, 1 vbuf, 3 vp/sc/bc`
  (antes del fix de cache: 16.59 ms/cuadro CPU escena y ~40 binds de pipeline). Capturas:
  `t0300`/`t0360` (03:25/06:27, juego en curso con cesped, lineas, jugadores y sombras) y
  `t0480` (07:24, plano amplio con cielo gris de lluvia, cubierta, gradas, videomarcador,
  vallas y banquillo). En SwiftShader Vulkan el FPS es 14-25 (GPU software, no CPU: el
  CPU de escena es 0.04 ms); en dispositivo el motor por defecto es Vulkan.

## Vallas: no se sintetizan dentro del estadio (18/12)

- **Correccion:** en PS2 las vallas no estan en el modelo del estadio (`base+8`), sino en
  el paquete separado `base+10` (`FUN_001ce760`), exportado a los slots 9/10; sus 47
  materiales `0x283c..0x286a` no tienen textura en el disco PS2 y el GS original no los
  dibuja. `p6mesh.c` ya no inventa texturas sinteticas 256x32 para `0x283c..0x286a`: los
  materiales sin TEX quedan con `tex=-1` y sus secciones se omiten; se conservan las vallas
  reales de los slots 9/10 con sus texturas existentes (`0x271b`, `0x272f`, `0x274e`,
  `0x2717`). La textura sintetica de publico `0x27d8/0x27d9` se mantiene.
- **Prueba host (`tmp/test_vallas.c`, `PES6_ASSETS=tmp/p6m_v`):** estadio 2 variante 0 pasa
  de 62 mallas / 7087 tri / 59 tex a **54 mallas / 6981 tri / 51 tex**; 0 mallas con la
  textura sintetica de valla 256x32. `cc -fsyntax-only` de `p6mesh.c` OK.

## Vallas PS2: texturas promocionales reales (18/12)

- **Correccion de la seccion anterior:** las vallas si tienen anuncios promocionales; no
  estan en el modelo base+8 sino en el banco de vallas de `0_text.afs`. La tabla
  `0x398e90` (25 entradas, `valor & 0xFFFF`) y `FUN_002d2f90` eligen el banco por estadio
  (por defecto indice `0x11` -> tabla[17] = entrada **6924** para Catalonia/Camp Nou;
  `0x01`->5, `0x06`/`0x0c`->7, `0x0b`->6, `0x0d`->8, `0x11`->0x17).
- **Formato del banco:** bloque 0 zlib -> contenedor de texturas 256x128 (`0x28a0..`,
  4 filas de 32 px con los anuncios: ROK/EOS 350D Canon, pesclub.es, KONAMI, ...); bloque 1
  zlib -> `byte0=0, byte1=47`, y 47 entradas de 4 B `(indice_textura, fila 0..3, flag,
  0xFF)`. `FUN_001896d0`/`FUN_00189900` de `SLES_543.62` crean las 47 texturas
  `0x283c..0x286a` que referencia el modelo base+10 (slots 9/10) como la fila `fila` de la
  textura `0x28a0+indice` (256x32); no son 47 IDs sueltos del disco.
- **Importador (`p6_import.py`):** nuevas `ADBOARD_PACK`, `adboard_pack_index(stadium)` y
  `adboard_textures(src, stadium)` que devuelven `0x283c..` -> (256,32,RGBA). `stadiums`
  las anade al mapa de texturas del estadio; `p6_verify.py`/`p6_export.py` usan
  `shared_textures(src, stadium=...)`. `model_from_geom` deduplica TEX identicas por
  contenido (md5+bytes), asi los 47 paneles comparten 4-8 texturas.
- **Prueba Nou Camp (`tmp/p6m_vallas`, v0/v1/v2):** slot 9 = 1011 v / 517 tri / 61
  secciones / 8 texturas (50/50 referencias embebidas), slot 10 = 122 v / 71 tri / 2 tex
  (2/2); `p6_verify ... --slot all` **PASS con WARNING** (solo faltan 0x2752/0x27d8/
  0x2774.. de publico, ya ausentes en el disco PS2). `p6_import.py` valida texturas
  promocionales y el harness host carga estadio 2 v0 = 59 mallas / 356 secciones / 7087
  tri con los anuncios reales. Los 36 P6M nuevos se copiaron a
  `/storage/emulated/0/PES6Recomp/assets/stadiums/` (slot09 SHA-256 empieza `1bc047cd`).

## Red de porteria blanca/gris (18/12)

- **Sintoma:** la red del estadio salia blanco/azul (patron hexagonal azul de la textura PSP
  `0x274f`, ranura 43 del bloque 1 del 9583 minimo). El estadio PS2 usa red blanca/gris.
- **Arreglo (`stadiums.c`):** `whiten_net_texture()` sobre el bloque 1 construido por
  `make_keep_sub()`: localiza la ranura 43, comprueba cabecera PSP (`0x29857294`, 8 bits) y
  pone la paleta RGBA a blanco uniforme `(220,220,220)` conservando el alfa (entradas con
  alfa 0 a negro). El resto de texturas conservadas (0x2716 modelos 24/25, 0x274e, 0x2750,
  0x27d8) no cambian.

## Camara en el extremo de la cancha: modelos 24/25 de la PSP (18/12)

- **Sintoma:** en el video `screen-20261218-041008.mp4`, al llevar la camara al extremo/corner
  de la cancha aparece un panel/estructura gris del estadio por defecto de la PSP, ademas
  de la valla de fondo negra (sin texturas promocionales) y la red azul/blanca.
- **Causa:** el 9583 minimo conservaba los modelos 24/25 del bloque 2 y la textura `0x2716`
  (bloque 0 slot 6) creyendolos redes/banderines. Son dos paneles grises (8 vertices cada
  uno, VERTEXTYPE 0x19E, UV 0.75..1.0 x 0.0..0.25 de `0x2716`) en las esquinas
  (`x=-3143.9,z=-1433..-2150` y `x=2359..3174,z=2118.4`) del estadio PSP; la red y el
  banderin los dibuja el codigo del juego con `0x274f`/`0x2750`.
- **Arreglo (`stadiums.c` `serve_minimal`):** bloques 0 y 2 vacios (`make_empty_sub`); se
  eliminan los modelos 24/25 y `0x2716`. Se conserva solo el bloque 1 con 42..44 y 58
  (`0x274e`, `0x274f` red pasada a blanco uniforme 220, `0x2750` banderin, `0x27d8`).

- **Correccion:** `whiten_net_texture()` sigue sobre el bloque 1; la textura `0x2716` y los
  modelos 24/25 ya no se conservan (bloques 0 y 2 vacios), asi que `0x274f` es la unica
  textura de red que queda en el 9583 minimo.

## Correccion: extension ".p6m" en mesh.c (18/12/2026)

- **Sintoma**: al poner `faces/valderrama.p6m` y `hair/valderrama_pelo.p6m` en
  `/storage/emulated/0/PES6Recomp/mods/` con el mapa `1475,"valderrama.p6m"`, el juego no los
  cargaba: el `pes6.log` solo listaba `falcao.mesh` y nunca intentaba abrir los `.p6m`.
- **Causa**: `runtime/common/mesh.c` comparaba sufijos con `strlen - 5` contra `".p6m"`, pero
  `".p6m"` mide 4 caracteres (`".mesh"` mide 5). En `scan_dir` (`valderrama.p6m` -> sufijo
  `a.p6m`), en `scan_map_file` (`1475,"valderrama.p6m"`), en la deteccion de `<id>.p6m` y en
  el enlace `<nombre>_pelo.p6m` nunca casaba `.p6m`; los unicos ficheros que funcionaban eran
  los `.mesh` legados.
- **Arreglo**: helpers `termina_con(s, ext)` y `ext_malla(s)` (`.p6m` o `.mesh`) usados en
  `pes6_mesh_load`, `scan_map_file`, `scan_dir` y el enlace `<nombre>_pelo`: el sufijo `_pelo`
  se quita al stem conservando la extension real (4 o 5 letras).
- **Verificado en host con los ficheros reales del dispositivo** (`pes6_mesh_scan` sobre
  `/storage/emulated/0/PES6Recomp/mods`): carga `faces/valderrama.p6m` 2 285 v / 4 160 tri
  (textura embebida 1024->512), `hair/valderrama_pelo.p6m` 3 672 v / 4 182 tri (alpha=1),
  asigna id 1475 por `map.txt` a ambos, enlaza `hair/valderrama_pelo.p6m ->
  faces/valderrama.p6m` y `pes6_mesh_for_player(1475)` devuelve cara y pelo. Hace falta una
  APK nueva con `mesh.c` corregido para probar en el dispositivo.

## Carga nativa de caras, pelo y balon (18/12/2026)

- **Mismo patron que los estadios nativos (`assets/stadiums/`)**: caras, pelo y balones se cargan
  desde la carpeta nativa `<raiz>/assets/`, sin `mods/` ni `map.txt` externo:
  - `<raiz>/assets/faces/<id>.p6m` (`id` de jugador, p. ej. `1475.p6m`);
  - `<raiz>/assets/hair/<id>.p6m` (mismo `id` que la cara; se enlaza solo por id);
  - `<raiz>/assets/balls/<nombre>.p6m` (entra en la lista del selector de balon delante de los
    mods heredados; el P6M es autosuficiente, sin textura externa).
- **`runtime/common/mesh.c`**: nueva `pes6_mesh_scan_native(root)` que escanea
  `assets/faces` y `assets/hair` (solo nombres `<id>.p6m`/`.mesh` con id numerico; el pelo se
  marca `is_hair/alpha=1`). `pes6_mesh_for_player(id)` devuelve la cara nativa y enlaza su pelo
  por id; las entradas nativas van antes que los mods heredados (`mods/faces/*` +
  `map.txt`). `faces.c` y los `main.c` de Android/escritorio llaman a la carga nativa
  (`pes6_mesh_scan_native(root)`); en Android se llama con `dir` (raiz compartida) antes de
  `pes6_mesh_scan(mods)`.
- **`runtime/common/balls.c`**: `scan_native()` lee `<raiz>/assets/balls/*.p6m` (orden alfabetico,
  nombre = stem del fichero), los anade como balones nativos (`game_model=-1`,
  `texture=""`, P6M autosuficiente) antes de leer el `mods/balls/map.txt` heredado. Si no hay
  mapa pero hay balones nativos, el inicializador sigue funcionando; el `serve()`/hook GE/
  selector existentes dibujan el P6M sin cambios.
- **Instalado para la prueba de Adebayor** en `/storage/emulated/0/PES6Recomp/assets/`:
  `faces/1475.p6m` (2 285 v / 4 160 tri) y `hair/1475.p6m` (3 672 v / 4 182 tri); se quitaron las
  lineas 1475 de `mods/faces/map.txt` y `mods/hair/map.txt` y los ficheros de `mods/`.
- **Verificado en host** (`pes6_mesh_scan_native` + `pes6_mesh_scan` sobre la raiz real):
  `[mesh] assets nativos: 1 cara(s) y 1 pelo(s)`; `assets/faces/1475.p6m` 2285 v / 4160 tri y
  `assets/hair/1475.p6m` 3672 v / 4182 tri con id 1475; pelo enlazado
  `assets/hair/1475.p6m -> assets/faces/1475.p6m`; `pes6_mesh_for_player(1475)` devuelve ambos.
  `cc -fsyntax-only` OK en `mesh.c`, `faces.c`, `balls.c`, `desktop/main.c`.

- **CI Vulkan final (run `50270184624`, commit `71bb6dc`, lluvia, `graficos=vk`):** `[stadiums]
  9583 minimo listo: 28672 bytes (bloques 0 y 2 vacios...)`; `[p6mesh] estadio 2 v1: 63
  mallas, 406 secciones, 7256 triangulos, 60 texturas`; `[p6m] 0.02-0.04 ms/cuadro CPU
  escena (64 mallas, 7762 tris)`, 9600 mallas fijas reutilizadas, 0 fallback. Capturas:
  `t0300` y `t0360` muestran la red del arco **blanca/gris** (sin azul), los paneles
  promocionales de valla en la banda (ROK/...) y ningun panel gris PSP en el extremo;
  `t0480` (plano amplio, cielo nuboso) mantiene gradas, cubierta, videomarcador y cesped.

- **Red PS2 real (18/12):** la red PSP recoloreada seguia siendo hexagonal; el usuario indica
  que no se ve asi. Se sustituye la textura `0x274f` por la conversion a PSP 8 bits 64x64 de
  la textura PS2 real `0x274f` (128x128 -> 64x64 conservando pixel de mayor alfa por bloque
  2x2, 95 colores, alfa 204): malla **cuadrada** blanca/gris semitransparente
  (`stadiums_net.h`, 0x1440 bytes = cabecera 0x40 + paleta 0x400 + indices swizzle 0x1000).
  `stadiums.c` copia el bloque en la ranura 43 del bloque 1 del 9583 minimo.

## Vallas animadas, mipmaps P6M y sillas (18/12)

- **Vallas del fondo animadas:** en el bloque mapa del banco PS2 (`adboard_pack`), las
  entradas con `flag != 0` (22 paneles en Nou Camp: 11 + 11) usan la textura completa
  256x128 y una ventana V de 0.25 que avanza una fila con `fRam005200e4`
  (`FUN_001897f0`: +0.005 por cuadro durante **50 VBlanks**; el contador de periodo
  `sRam005200e0` es 0x438=1080 a 60 Hz o 900 si `FUN_001cdaa0()!=0`, es decir **18 s
  exactos** en ambos modos, y el primer cambio ocurre tras 18 s de fila 0; el offset
  crece y desliza el anuncio nuevo desde abajo, entrando por el borde inferior de la
  valla y saliendo el viejo por el superior; `SLES_543.62`).
  `p6_import.py` (`adboard_pack_info`) escribe esos materiales con `uv_scale=(1,0.25)` y
  `uv_offset=(0,row*0.25)` y la TEX completa; los `flag=0` siguen con recorte estatico
  256x32. `p6mesh.c` agrupa los animados por (textura, fase) (`ad_anim`, `ad_phase`,
  `ad_ov`), actualiza `ad_ov` por reloj en `scene_cb`; `ge.c` `mesh_draw` aplica
  `sv=0.25, ov=ad_ov` y los saca de la ruta de buffers fijos GPU (solo ~56 tri).
  **Verificado 19/12 con el vídeo de PS2 `1000185165.mp4`:** primer cambio ROK→EOS/Canon
  a ~4,5–5,3 s y segundo EOS/Canon→pesclub.es a ~22,4–23,2 s (separación 18,0 s,
  transición ~0,83 s), con el anuncio nuevo apareciendo por el borde inferior de la valla;
  las 4 filas de la TEX 256x128 son ROK, EOS/Canon, pesclub.es y KONAMI. Un fallo real en
  el teléfono era que sus 36 P6M de `assets/stadiums` eran del 18/12 04:31 (antes de
  `adboard_pack_info`): slot 09 sin `uv_scale=(1,0.25)` ni TEX 256x128 (22 materiales
  animados → 0). Regenerados los 36 con el `p6_import.py` actual y copiados a
  `/storage/emulated/0/PES6Recomp/assets/stadiums/`.
- **Mipmaps P6M en GPU:** `mesh_draw` pide `nmip=16` para mallas P6M con `uid` en GL/Vulkan;
  `gl_texture` (`ge_vk.c`/`ge_gl.c`) genera la cadena completa con `pes6_ge_mip_chain` para
  texturas de reemplazo (`t->repl`) y el sampler queda trilineal. Sin mipmaps, el patron
  de sillas `0x2732` hacia moire diagonal ("estirado") y las rejas/alpha palpitan en negro
  al alejarse la camara (extremo de la cancha). El rasterizador software no cambia.
- **Prueba importador Nou Camp:** `p6_verify` slot 9/10 **PASS**; slot 9 = 8 texturas
  (3 base + 256x128 animada + 4 filas 256x32), 22 materiales animados fase 0.0; harness host
  `tmp/test_anim`: 60 mallas, 401 secciones, 7087 tri, 1 malla animada de 56 tri.

## Pantallas gigantes, cesped PS2 y mips de la red (18/12)

- **Pantallas del estadio (`0x2752`):** la textura PS2 `0x2751` es un atlas 256x256 de 4
  imagenes (Recepción, KONAMI, tablas, GOAL) y el material `0x2752` (dos pantallas
  `x=+-5785.6`, `y=-1992.8..-1701.5`) no tiene TEX en el disco PS2 porque el juego la
  genera en runtime. `p6_import.py` deja una TEX provisional 256x144 opaca para conservar
  la geometria; `p6mesh.c` (`ad_screen`) redibuja el buffer 4 veces/s con un marcador
  animado (paneles verdes KONAMI, nombres de equipo de la tabla `0x089AA89C`, marcador de
  `pes6_team_goals`, reloj real y barra en movimiento; destello `GOAL!` al cambiar el
  marcador) y cambia `tex_hash` para re-subir la textura P6M.
- **Cesped mas suave (color PS2):** `add_grass_stripes` baja el alfa de las bandas
  oscuras de 46 a 16 (~6 %) y el tinte de `0x2710` pasa de 258/276/261 a 238/254/240
  (~0.92 del fondo claro) para que linea oscura y clara no salgan tan intensas.
- **Red a distancia:** la ranura 43 de la textura `0x274f` de PSP tiene cadena de mips en
  los 0x600 B finales; al sustituirla por la red PS2 habia que regenerar tambien los mips.
  `stadiums_net.h` ahora incrusta 0x1a40 B completos (cabecera+paleta+swizzle 0x1000 +
  mips 32..1 en 0x5f0 filtrados en RGBA premultiplicado), para que de lejos se vea la
  misma red cuadrada blanca.

- **Color del cesped desde el GS dump day (18/12):** el dump `tmp/gs_day/...080319.png` de
  Nou Camp dia despejado da en el cesped **soleado** ~108/128/78 y en las zonas oscuras/sombra
  ~103/122/75 (mediana global 103/122/75, casi sin bandas marcadas). Se fija el tinte de
  `0x2710` en 236/258/245 (base clara ~108/128/78) y la mascara de siega en alfa 12 (~4.7 %):
  banda oscura ~102/122/76, practicamente el tono oscuro del GS. El cesped de noche del dump
  `20261216` es mas oscuro (~79..82/93..101/56..57) por la luz horneada del modelo.
- **Como interpreta el GS la textura del cesped (18/12):** el dump v9 guarda la VRAM de 4 MB
  en `state_start + 425` (cabecera de 425 B; `state_size - 4 MB = 509` incluye 84 B de cola,
  por lo que la lectura anterior con `state_size - 4MB` estaba desplazada 84 B y daba paletas
  marrones falsas). La paleta de `0x2710` en VRAM (CBP `0x3df4`, 16 colores, orden CSM1/CT32)
  no es la del ISO: la PS2 le aplica un ajuste aditivo por variante antes de modularla con
  el color de vertice. Comparada con la paleta base del paquete: dia despejado `(-5,+5,0)`,
  dia lluvia `(-10,-10,0)`, noche `(+5,+20,0)` en R,G,B (constante en los 16 colores). La
  modulacion GS es textura x color de vertice / 128 (la textura `0x2710` es 4-bit con alfa
  1.0); los colores de vertice de `V4-8` ya van horneados en el P6M.

### Pelo: atest del material P6M y reduccion de textura que conserva alfa (18/12/2026)

- `pes6_mesh` (`mesh.h`) incorpora `atest_ref` y `blend`; `fill_from_p6m` los lee del material
  P6M cuyo `TEX` se usa (nuevo o via seccion) y `faces_mesh` los pasa a `pes6_ge_mesh` para
  cara y pelo. Asi el pelo usa GEQUAL 64 (su material P6M) en lugar del umbral por defecto
  0x80 que descartaba la mayoria de mechones.
- `texture_cap` (1024->512) hace media de RGB ponderada por alfa y toma el **alfa maximo**
  del bloque: conserva las hebras finas del pelo al pasar a 512; antes el muestreo nearest
  dejaba el pelo semitransparente y apagado. El cuero cabelludo (malla 0 `fox_skin_mat`)
  permanece en la piel de la cara para cubrir el cuello trasero.
- Cara/pelo nativos actualizados en `assets/faces/1475.p6m` (2 366 v / 4 420 tri, incluye
  pieza 0 completa cara+cuello+pecho y cuero cabelludo) y `assets/hair/1475.p6m` (3 672 v /
  4 182 tri, `atest_ref=64`), enlazados por id 1475. Verificado en host con
  `pes6_mesh_scan_native`+`pes6_mesh_scan`: face atest_ref=128, hair atest_ref=64, blend=0.

### Ojo PES 2021 fiel a la pieza 0 y pelo P6M a un solo pase (18/12/2026)

- **Ojo propio**: la pieza 0 de `face_high.fmdl` ya se carga completa en el modelo de cara
  (2366 v / 4420 tri en runtime, incluye el ovalo de ojo de 58 v / 92 tri con sus UVs
  originales en `face_bsm_alp`). No se anaden ojos sinteticos, no se usa
  `eye_sclera_bsm.ftex` (ningun material del FMDL la referencia), no se remapean UVs ni se
  espeja/empaqueta nada; se revirtio la separacion heuristica de la pieza `ojo`.
- **`ge.c` `mesh_draw`**: si la malla P6M tiene `m->atest_ref` propio distinto de 0 (pelo
  con GEQUAL 64), se dibuja en **un solo pase** y se respeta ese umbral. El doble pase
  (`0xE0` y `0x04`+blend) solo se aplica al pelo heredado con `atest_ref == 0` (P6M1/mods),
  que era para quien se escribio y sobreescribia el 64 del pelo P6M.

### Gestos del juego en la cara PES 2021: 15 morphs desde el rig (18/12/2026)

- `mesh.c` ya cargaba `m->morph` desde `P6M MORPH` y `faces.c` pasaba `g.morph = m->morph`;
  el `ge.c` (un solo pase con `atest_ref` propio para el pelo) aplica los 15 pesos de
  `model_morph` a las mallas de cara con morphs. No hay cambio de runtime pendiente.
- `assets/faces/1475.p6m` se regenero con los 15 gestos (`gesture_0..14`, ancho 15, max
  delta 132.94 u en G0 boca) horneados por `fmdl_cabeza.py` + `p6m_a_runtime.py` desde los
  huesos/pesos del FMDL (`morph_rig.py`, `gestos_pes6.json`). La boca (G0-7,14), ojos/
  parpados (G8 cara de parpados y G9-13 orbicularis/brow) y cejas (G9-13) se mueven con los
  pesos que envia el juego; la cabeza ya sigue la matriz del nodo del juego al dibujarse en
  su primitiva. Cargado en host: cara `morph=yes max=132.94`, pelo `morph=NO`.
- Previa con los gestos: `/storage/emulated/0/Download/valderrama_gestos_pes2021.png`.

### Boca/dientes nativos: assets/mouth/<id>.p6m (18/12/2026)

- `mesh.c` (`pes6_mesh_scan_native`) escanea tambien `<root>/assets/mouth/<id>.p6m`, marca
  `is_mouth` y lo enlaza como `face->mouth` por id (misma raiz faces/mouth). `mesh.h` anade
  `is_mouth`/`mouth`; `pes6_mesh_for_player` y el enlace de pelo excluyen `is_mouth`.
- `faces.c` monta un tercer `pes6_ge_mesh gm` con la textura/morphs de la boca y lo cuelga
  de la cadena `g.hair` (`gh.hair=&gm` si hay pelo; `g.hair=&gm` si no), que `ge.c` ya
  dibuja recursivamente tras la cara con la misma matriz y los mismos pesos de gestos. La
  boca es opaca, con su textura `oral_bsm.ftex` 512x512 en `TEX` del P6M.
- Assets instalados: `assets/faces/1475.p6m` (2366 v / 4420 tri / 15 morphs),
  `assets/hair/1475.p6m` (3672 v / 4182 tri), `assets/mouth/1475.p6m` (325 v / 530 tri /
  9 morphs, textura 512x512). Host `test_mesh_morph`: cara max 132.94, boca max 74.03,
  `mouth` enlazado. Pendiente: APK con el runtime nuevo y prueba en juego.

### Ojos comunes: assets/eyes/<id>.p6m (18/12/2026)

- `mesh.c` escanea `<root>/assets/eyes/<id>.p6m` (kind 3 -> `is_eyes`) y lo enlaza a la cara
  del mismo id con `same_root("/faces/","/eyes/")`; `pes6_mesh_for_player`, pelo y boca
  excluyen `is_eyes`. `faces.c` encadena un cuarto `pes6_ge_mesh gy` detras de boca/pelo con
  su textura (`eye_sclera_bsm`, 256x256) y sus morphs (0 en eye_new). `ge.c` ya dibuja la
  cadena recursivamente con la misma matriz y pesos de gestos.
- Assets instalados: `assets/eyes/1475.p6m` (386 v / 736 tri, 1 textura 256x256, material
  ojos) junto a `faces/1475.p6m`, `mouth/1475.p6m`, `hair/1475.p6m`. Host: `eyes` enlazado,
  `morph=NO`; previa con ojos+ dientes en `/storage/emulated/0/Download/valderrama_gestos_pes2021.png`.

### Ajuste de ojos con face_diff y boca en unidades PES 6 (18/12/2026)

- `assets/eyes/1475.p6m` se regenero con la transformacion de `face_diff.bin` de Valderrama
  (escala 1.08 + offsets eyeL/eyeR; centro L (0.0313,1.7038,0.1491), R
  (-0.0297,1.7044,0.1480) en crudo). La plantilla adjunta con ojos en y=-18.30 queda
  detectada como oculta y no anade globos.
- `assets/faces/1475.p6m` (15 morphs, max 117.71 u) y `assets/mouth/1475.p6m` (9 morphs,
  max 65.54 u) usan los gestos PES 6 en unidades absolutas (x16 PC = int16 cara PES 6) en vez
  de reescalados por altura; los dientes siguen a `skf_jaw`/`sk_head` segun sus pesos.
  Sin cambios de runtime: la APK `db84f62` carga estos assets tal cual.

### Piezas del ojo nativas en runtime: eyeline, pestañas y oclusion (18/12/2026)

- Nuevos assets nativos por id: `assets/eyeline/<id>.p6m`, `assets/eyelash/<id>.p6m` y
  `assets/eyeocclusion/<id>.p6m` (ademas de faces/hair/mouth/eyes). `mesh.h` añade flags
  `is_eyeline`/`is_eyelash`/`is_eyeoccl` y punteros `eyeline`/`eyelash`/`eyeoccl` en la cara;
  `mesh.c` (`pes6_mesh_scan_native`) escanea las tres carpetas, las enlaza por id/raiz como
  ya hacia mouth/eyes y las excluye de `pes6_mesh_for_player`/pelo con `es_cara_base()`.
- `faces.c` (`faces_mesh`) encadena tras los globos oculares: **oclusion -> eyeline ->
  pestañas** (cada una con su TEX, atest_ref y blend P6M; oclusion con blend alfa, pestañas
  con atest_ref 32, eyeline opaca) y sus morphs de parpado (`g_morph_w` llega a toda la
  cadena por `mesh_draw` recursivo). `faces_mesh` cierra la cadena y `gy` ahora enlaza
  `gy.hair` con las piezas.
- Host `test_mesh_details` con `tmp/testroot` (assets copiados): enlaza cara 2366 v/4420 tri
  (15 morphs max 117.71), boca 325/530 (9, 65.54), ojos 386/736 (0 morphs), y las tres
  piezas: eyeline 104/124 (6 gestos, max 37.84, TEX 1x1), pestañas 134/104 (10 gestos, max
  37.84, TEX 512x256, atest_ref 32), oclusion 40/46 (6 gestos, max 37.84, TEX 128x64,
  blend=1). `p6m validate --profile simple` PASS en todos.
- Instalados en `/storage/emulated/0/PES6Recomp/assets/{faces,hair,mouth,eyes,eyeline,eyelash,eyeocclusion}/1475.p6m`.
  La APK `db84f62` solo conoce faces/hair/mouth/eyes; la APK nueva que carga las tres piezas
  se compilo por CI en la rama `build-eyedet-cd5ab2d` (`app-release.yml`, `publicar=0`,
  run 50432463300, verde) y quedo en
  `/storage/emulated/0/Download/PES6-fix-p6m/PES6-Recomp-1.1.44-beta/PES6-Recomp-1.1.44-beta.apk`
  (SHA-256 `657bf4d7d152e61a8cc0cde80707e0ebb49faec7e333fed2fc17b71328c74ef9`).

### Color del iris con eye_color_sub de dt00 (18/12/2026)

- `eye_sclera_bsm.ftex` del mod trae esclera + iris **neutro** (gris/oliva) + pupila; el color
  real del iris en PES 2021 es la segunda textura del material `pes3DDF_Eye` de
  `eye_new.fmdl`, `Base_Tex2_SRGB = eye_color_sub_XX.ftex` de dt00 (00 darkbrown, 01 brown,
  ... 10 violet; enum Iris color de la ficha PES 2021 0..10, defecto 1). El FMDL comun trae
  por defecto `eye_color_sub_00_darkbrown` (negro/marron muy oscuro).
- El runtime P6M dibuja un solo TEX por globo, asi que se compone en `fmdl_cabeza.py`
  (`coloriza_ojos`): sobre `eye_sclera_bsm` se sustituye el disco central del iris
  (r 0..0.53 del semiancho, fundido 0.45..0.53) por `eye_color_sub` (mismas UV/centro,
  pupila negra coincidente; el resto de esclera/venas queda intacto). Opciones nuevas:
  `fmdl_cabeza.py --ojos-color PNG`, `pes2021_a_p6m.py --ojos-color-ftex/--ojos-color-png`.
  Primero se probo `00_darkbrown` y el usuario pidio el marron sin oscurecerlo mas: se
  regenero con `eye_color_sub_01_brown.ftex` extraido de dt00 (28 688 B, DXT1 256x256) y se
  mantiene el color exacto de `color_sub` (la imagen final coincide con el compuesto de
  referencia, diferencia media 0.1/255). `assets/eyes/1475.p6m` actualizado (386 v/736 tri,
  0 morphs, 256x256, PASS simple) y copiado a
  `/storage/emulated/0/PES6Recomp/assets/eyes/1475.p6m`; no cambia el runtime (la APK del
  run 50432463300 ya carga el TEX nuevo).
- Previa actualizada en `/storage/emulated/0/Download/valderrama_gestos_pes2021.png`:
  reposo / G0 boca / G8 parpados; iris marron (`01_brown`) sin oscurecer la textura.

### Vuelta al recorte de cuello por curva de Nico (18/12/2026)

- El cuello/pecho de PES 2021 no se puede implementar sobre el cuerpo PS2; se restaura como
  modo por defecto el recorte que ya funcionaba: `fmdl_cabeza.py` recorta la piel (pieza 2,
  pieza 0 y cuero cabelludo `hair0`) por la curva de Nico (`y_corte_nico(z)`), conserva el
  ovalo de la cuenca, elimina cuello/pecho de PES 2021 y alinea el borde del corte con el aro
  del cuerpo PS2 (`alinea_cuello_al_aro`). `--sin-corte` deja el modo unificado antiguo
  (pieza 0 completa y sustitucion de la seccion 0x65 cat 0 del cuerpo); `--corte-nico` se
  acepta por compatibilidad. Defaults de ese modo: `SXZ_DEF=0.94`, `OX/OZ=1.0/5.0`,
  `DOWN=8` (igual que la version previa al cuello unificado).
- Corregido el corte con morphs: al recortar se crean vertices de interseccion nuevos; ahora
  `recorta`/`compacta` interpolan y compactan tambien la matriz de pesos `W`, de modo que
  los morphs de piel y cuero cabelludo son validos tras el corte (antes `Wp[usados]` fallaba
  con indice 1788 fuera de rango). Resultado con ojos
  (`eye_sclera` + `eye_color_sub_01_brown`), boca, eyeline, pestañas y oclusion:
  `val_cabeza.p6m` 6946 v / 9882 tri, 7 materiales, 7 texturas, 15 morphs, PASS simple;
  `cara` runtime 2285 v / 4160 tri / 15 morphs (max 117.71), `pelo` 3672/4182, `boca`
  325/530 (9 morphs, 65.54), `ojos` 386/736 (0), `eyeline` 104/124 (6), `pestanas`
  134/104 (10), `oclusion` 40/46 (6), todos PASS simple; host `test_mesh_details` enlaza
  las 7 piezas y `player 1475` correcto.
- Assets actualizados en
  `/storage/emulated/0/PES6Recomp/assets/{faces,hair,mouth,eyes,eyeline,eyelash,eyeocclusion}/1475.p6m`
  (cara nueva 4 542 880 B, coords con sxz 0.94) y previa
  `/storage/emulated/0/Download/valderrama_gestos_pes2021.png`. Sin cambios de runtime: la
  APK del run 50432463300 carga los assets nuevos tal cual.

### Cuello frontal sin estirar: cara adelantada, sin ajuste radial (18/12/2026)

- El ajuste `alinea_cuello_al_aro` estiraba los vertices del borde frontal (hasta 4.59 u:
  z -4, y -2) para llevarlos al aro, alargando el cuello delante. Se desactiva por defecto:
  la cara se adelanta con `OZ_DEF=1.0` (antes 5.0), manteniendo `SXZ_DEF=0.94`, `OX=1.0`,
  `DOWN=8`; el corte natural por curva de Nico queda al mismo nivel que el aro del cuerpo
  PS2 sin deformar la malla. Comparado con el cuerpo (`shirt_tucked.p6m`, frente/3/4/lateral):
  el borde frontal de la piel y el cuello del cuerpo coinciden sin hueco de camiseta y sin
  estiramiento; `--ajuste-cuello` recupera el ajuste radial legado y `--sin-ajuste-cuello`
  se acepta por compatibilidad.
- `val_cabeza.p6m`: 6950 v / 9890 tri, 7 mat / 7 tex / 15 morphs, PASS full; runtime
  `cara` 2289 v / 4168 tri / 15 morphs (max 117.71), PASS simple; resto de piezas sin
  cambios (todas PASS). Assets copiados a `/storage/emulated/0/PES6Recomp/assets/...` y previa
  con cuerpo en `/storage/emulated/0/Download/valderrama_previa.png` (frente, 3/4 y lateral
  con pelo y detalle de cuello sin pelo). Sin cambios de runtime/APK.

### Pelo sin cuero cabelludo auxiliar y cuello recortado a --down 16 (18/12/2026)

- **Trasera del modelo:** se elimina de la cara la malla 0 de `hair_high.fmdl`
  (`fox_skin_mat`, cuero cabelludo auxiliar, 341 v) que se habia anadido a la piel de la
  cara para tapar la nuca y deformaba la forma trasera del cuello (z hasta +46,8, x +-42,9).
  `fmdl_cabeza.py` ahora omite esa malla (junto con las 2 del choker) y solo importa el pelo
  rizado `fox_hair_mat`; la piel de la cara es solo pieza 2 + pieza 0 recortada (ovalo de
  cuenca). La vista trasera con pelo queda limpia, sin la protuberancia de piel.
- **Recorte del cuello:** `DOWN_DEF=16.0` por defecto (antes 8; `--down 8/12` siguen
  disponibles), con `OX=1.0`, `OZ=1.0`, `SXZ=0.94` y corte por curva de Nico sin ajuste
  radial (sin estirar el cuello frontal). `val_cabeza.p6m`: 6571 v / 9308 tri, 7 mat /
  7 tex / 15 morphs; runtime `cara`: 1910 v / 3586 tri / 15 morphs (bbox y -1064..247),
  PASS simple; boca, ojos, pelo, eyeline, pestañas y oclusion PASS simple.
- Assets actualizados en `/storage/emulated/0/PES6Recomp/assets/.../1475.p6m` y previa con
  cuerpo en `/storage/emulated/0/Download/valderrama_previa.png` (frente, tres cuartos,
  lateral y espalda con pelo, con la trasera ya sin la pieza anadida). La APK del run
  50432463300 ya carga estos assets; no hace falta recompilar.

### Cabeza atras (OZ=5) y alineacion uniforme al cuello (18/12/2026)

- La cara vuelve a ir hacia atras: `OZ_DEF=5.0` (antes 1.0), con `OX=1.0`, `SXZ=0.94`,
  `DOWN=16`. El borde del corte se alinea de forma uniforme con el aro del cuerpo mediante
  `alinea_cuello_al_aro`, ahora activo por defecto; con down 16 y oz 5 el desplazamiento es
  pequeno (155 vertices, max 2.89 u) y la pieza frontal del cuello ya no sobresale delante
  del cuello del cuerpo. `--sin-ajuste-cuello` lo desactiva; `--ajuste-cuello` es alias de
  compatibilidad.
- `val_cabeza.p6m`: 6560 v / 9288 tri, 7 mat / 7 tex / 15 morphs; runtime `cara`: 1899 v /
  3566 tri / 15 morphs, bbox x -91..869, y -1064..219, PASS simple; boca, ojos, pelo,
  eyeline, pestañas y oclusion PASS simple. Assets actualizados en
  `/storage/emulated/0/PES6Recomp/assets/.../1475.p6m` y previa sin pelo en
  `/storage/emulated/0/Download/valderrama_previa.png` (frente, tres cuartos, lateral y
  espalda) con la cara atras y la union al cuello uniforme. La APK del run 50432463300 ya
  carga estos assets.


## Red, banderin y nieve segun el GS dump/savestates PS2 (18/12)

- **Texturas usadas por el juego PS2:** el dump GS y los savestates PS2 confirman que las
  mallas dinamicas usan `0x274f` (red; 8 bits 128x128, malla cuadrada) y `0x274e`
  (segunda textura de la pasada de red; 8 bits 128x128); el banderin usa `0x2750`
  (4 bits 32x32) y las pantallas `0x2751`. La red de la PSP original (ranura 42/43 del
  bloque 1 del 9583) tenia otra textura/paleta: al sustituir solo `0x274f` la red salia
  con dos colores (la otra capa seguia con la textura PSP).
- **Como aplica el juego PS2 las paletas:** al dibujar la red (funcion `FUN_0018d640` de
  `SLES_543.62`) el juego sube las paletas de `0x274f`/`0x274e` con factores fijos por
  clima, identicos en los recursos `0x2a94`/`0x2a95` de los savestates (`eeMemory.bin`)
  y en el GS dump: dia despejado `(250,240,240)/256`, lluvia `(200,200,200)/256`, noche
  `(180,180,170)/256` y nieve `(40,120,60)/256` (canal * factor >> 8, alfa sin tocar).
  El banderin `0x2750` no se tinta por clima: sus colores de origen ya son rojo/azul.
- **Runtime (`stadiums.c`):** `PES6_PS2_NET_TEX` (0x274f 64x64 8 bits con mips 32..4,
  paleta exacta del PS2), `PES6_PS2_NET2_TEX` (0x274e 128x128 8 bits) y
  `PES6_PS2_FLAG_TEX` (0x2750 32x32 4 bits) se generan con `tools/ps2/stadium_psp_tex.py`
  (`runtime/common/stadiums_ps2tex.h`). `make_keep_sub` rearma el bloque 1 del 9583
  minimo sustituyendo las ranuras 42/43/44 (42 pasa a 8 bits 0x4440 B) y
  `serve_minimal` aplica a la paleta el tinte del clima; `weather.c` avisa con
  `pes6_stadiums_set_weather(kind)` desde `scene3d_set_flags` (antes de que el juego
  abra el 9583) y se rehace el contenido virtual con el mismo tamano. En nieve la red
  queda verde, en lluvia gris oscura, en dia claro blanco/gris calido, y el banderin
  rojo/azul en todos. `stadiums_net.h` anterior (paleta cuantizada a 25 grises) queda
  sustituido por la generacion exacta desde el ISO.

- **Ajuste comprobado en CI (`50438855995`, nieve):** `weather.c` decide nieve y reconstruye el
  9583 minimo con clima 2 (`[stadiums] ... clima 2`), pero el juego puede haber leido el 9583
  antes de `scene3d_set_flags` (la red seguia con la paleta clara). Para no depender del orden se
  registra `stadiums_swap` en el GE (`pes6_ge_add_tex_swap`): identifica las dos texturas de red
  PS2 (`0x274f` 64x64 y `0x274e` 128x128) por su **canal alfa** (la silueta de la malla, que el
  tinte de clima no cambia) comparando los texeles base con cache por nombre FNV, y devuelve los
  texeles lineales de la paleta del clima actual (`S.weather`) con los mismos factores exactos.
  La comparacion por RGB exacto no servia porque el juego dibuja copias con paletas propias
  (RGB distinto, alfa identico); con alfa se sustituyen todas. Asi la red sale verde en nieve
  aunque el 9583 se preparara antes de conocer el clima; el banderin ya es rojo/azul en la
  textura base.

### Ojos sin oclusion, pelo sin iluminar y boca con los pesos del juego (18/12/2026)

- **Ojos:** se elimina la pieza de oclusion (`assets/eyeocclusion/1475.p6m` ya no existe) y
  `pes2021_a_p6m.py` deja de buscarla/incluirla por defecto (solo `--oclusion-png`/
  `--oclusion-ftex` explicitos). Se mantienen `eyeline` y `eyelash` con sus texturas
  reales, atest y morphs de parpado; el iris `eye_color_sub_01_brown` se ve con su color
  real sobre `eye_sclera_bsm`. Assets regenerados: `faces/1475.p6m` 1899 v / 3566 tri
  (15 morphs, PASS simple), `hair` 3672/4182 (0, PASS), `mouth` 325/530 (9 gestos,
  PASS), `eyes` 386/736 (0, PASS), `eyeline` 104/124 (6, PASS), `eyelash` 134/104 (10,
  PASS); `val_cabeza.p6m` 6520 v / 9242 tri / 6 material / 6 textura / 15 morphs.
- **Pelo:** nuevo campo `unlit` en `pes6_ge_mesh` (`runtime/common/ge.h`). `faces.c` lo
  activa en la malla de pelo (`gh.unlit=1`, sin tocar UV/alpha-test 64/blend) y
  `mesh_draw` (`runtime/common/ge.c`) pone `sh.lit=0` y `sh.ambient=0xFFFFFFFF`, de modo
  que el pelo se dibuja con el color exacto de su atlas (el GE lo atenuaba ~0.75: textura
  opaca ~172,140,100 y en partido ~130,105,74). El resto de mallas (cara, ojos, boca,
  pestañas, linea, cuerpo) sigue iluminado igual. Cambio de runtime: requiere APK nueva.
- **Boca:** sin cambios de codigo: `faces_model_morph` (`faces.c`) lee los 15 pesos float de
  `*(instancia+0x18)` cuando `model+0x4C==15` y los encola con `pes6_ge_morph_weight` antes
  de que `model_render`/`model_render_attached` envie la lista GE; `mesh_draw` suma
  `peso*delta` a cara y boca encadenada (`gm.morph`, gestos 0..7 y 14: superiores fijos a
  `sk_head`, inferiores/lengua a `skf_jaw`). Para ver en partido si el juego envia pesos no
  nulos en una escena concreta, `PES6_FACE_LOG=1` en `env.txt` registra `[faces] gestos`
  cada 64 llamadas (sin log no escribe en almacenamiento).

### Normales hacia fuera en las piezas runtime (19/12/2026)

- La conversion cuerpo->cara de `p6m_a_runtime.py` (`x=-Bz*16, y=-By*16, z=Bx*16`) es una
  reflexion (det -1): al mantener el winding del FMDL las normales calculadas por
  `normales(P,I)` apuntaban hacia dentro. En partido eso dejaba la cara solo con luz
  ambiente (~0.55 del color de textura, cara ~(91,65,49) frente a textura ~(170,131,99)) y
  parecia una sombra; el pelo no se notaba porque ya es `unlit`.
- `p6m_a_runtime.py` invierte ahora el winding de cada triangulo en la conversion
  (`I = I[:, [0,2,1]]`) antes de calcular normales. Piezas runtime regeneradas e instaladas
  en `/storage/emulated/0/PES6Recomp/assets/{faces,hair,mouth,eyes,eyeline,eyelash}/1475.p6m`
  (todas PASS simple); las normales miran hacia fuera (cara dot medio +225.9, 85 % +; ojos
  +75.7; boca +22.2; eyeline +38.5). Solo cambian assets: la APK 1.1.45-beta instalada ya
  los usa; no hace falta recompilar.

### Un archivo de cara con todas las piezas: `assets/faces/<id>.p6m` P6M FULL (19/12/2026)

- **Formato:** `p6m_a_runtime.py --pack CARA.p6m` (admite `cara`/`pelo` opcionales y
  `--pack` sin salidas separadas) fusiona las piezas en un P6M FULL de una cara: una
  sección por pieza, material con el nombre de la pieza, textura embebida y parámetros
  de alfa/blend propios, y los 15 gestos `gesture_*` con índices globales. Prueba real
  Valderrama: 6520 v / 9242 tri / 6 secciones / 6 materiales / 6 texturas / 15 morphs,
  `p6m validate --profile full` PASS.
- **Cargador (`runtime/common/mesh.c`):** en `assets/faces`, un P6M con varios materiales
  de pieza (`cara`, `pelo`, `boca`, `ojos`, `eyeline`, `pestanas`, `oclusion`) se carga
  con `add_face_pack`/`fill_pieza_pack`: cada pieza se compacta, se le asignan sus
  banderas (`is_hair`/`is_mouth`/`is_eyes`/`is_eyeline`/`is_eyelash`/`is_eyeoccl`), su
  `atest_ref`/`blend`, su textura embebida y sus morphs filtrados a sus vértices; luego se
  enlaza en los punteros de la cara base. Las carpetas `hair/mouth/eyes/...` se siguen
  aceptando para caras antiguas; si la cara base ya trae pieza del pack no se sobrescribe.
  Log: `[mesh] <ruta>: pack de cara id <id> (<nv> v/<nt> t; piezas encadenadas)`.
- **Host y assets:** `tmp/testroot_pack` con solo `assets/faces/1475.p6m` (pack): cara
  1899/3566 morph max 117.71 atest 128, pelo 3672/4182 atest 64, boca 325/530 max 65.54,
  ojos 386/736, eyeline 104/124 max 37.84, pestañas 134/104 atest 32 max 37.84, oclusión
  NULL; `pes6_mesh_for_player(1475)` enlaza las 6 piezas al mismo archivo. El pack final
  (10 883 680 B) sustituye a los 6 archivos sueltos en
  `/storage/emulated/0/PES6Recomp/assets/faces/1475.p6m` y se borran los de las carpetas
  de piezas. El cambio de `mesh.c` exige APK nueva.

### Conversor estandar PES 2019/2020/2021 con rutas guardadas (19/12/2026)

- Nuevo `tools/cara/pes2021_a_cara.py` como entrada estandar para mods PES 2019/2020/2021
  (misma estructura FMDL/FTEX + `face_diff.bin` FACE v5): valida el tipo de cara y llama a
  `pes2021_a_p6m.py` y `p6m_a_runtime.py --pack`, dejando un solo `assets/faces/<id>.p6m`.
- Pide `dt00_x64.cpk` si no se pasa `--dt00`, y guarda la ruta en
  `~/.config/pes6-recomp/caras_pes2021.json` (`PES6_CARA_CONFIG` la cambia); extrae los
  comunes de PES 2021 a `~/.cache/pes6-recomp/pes2021_comun/<sha1>/` (eye_new, mouth,
  oral_bsm, face_eyelash_alp, cm_eyes0_def_bsm, eye_color_sub_00..10) una sola vez. Si el
  mod no trae `face_diff.bin` o `eye_sclera_bsm.ftex`, los pide por consola y recuerda la
  ruta por id/mod (`sin` omite ojos; `dt00` usa `cm_eyes0_def_bsm.ftex`; color de iris
  siempre explicito `--ojos-color` o elegido de una lista). `--sin-prompt` falla claro para
  automatizacion. Si el mod no trae `oral.fmdl`, usa `mouth.fmdl` comun de dt00.
- Probado con Valderrama y dt00 real: pack 6520 v / 9242 tri / 6 materiales / 6 texturas /
  15 morphs, 10 883 680 B; probados los avisos/prompts de dt00, face_diff y eye_sclera, el
  rechazo de carpetas que no son cara PES 2019-2021 y `--sin-prompt`. Solo herramienta:
  no requiere APK nueva.

### Piezas de cara por nombre de material; prueba con Falcao 2012 (19/12/2026)

- `fmdl_cabeza.py` deja de usar indices fijos de malla en `face_high.fmdl`: clasifica piel
  (`fox_skin_mat`; mayor malla = cabeza, otra = cuello), eyeline, pestañas y oclusion por
  material, y omite auxiliares (`collar_ao`). En `hair_high.fmdl` conserva `hair` y omite
  `skin/scalp/shell/head/goggle/frame/boots/collar` y desconocidos. Hacia falta porque
  Falcao trae 4 = `fox_eyelash_mat`, 5 = `collar_ao` (antes se colaba como pestañas) y
  `fox_head_shell_mat` en el pelo.
- `Falcao_2012_for_PES_2021_PC.zip` convertido con el conversor estandar:
  `pes2021_a_cara.py tmp/falcao2021 --id 3915 --ojos-color 1` (sin `eye_sclera_bsm` ni
  `oral.fmdl` en el zip: se eligio `dt00` -> `cm_eyes0_def_bsm.ftex` + color `01_brown` y
  boca comun `mouth.fmdl`). Resultado: 4960 v / 7710 tri / 6 materiales / 6 texturas /
  15 morphs PASS full; instalado en `/storage/emulated/0/PES6Recomp/assets/faces/3915.p6m`.
  Valderrama regenerado con el mismo codigo da su pack identico byte a byte en
  vertices/indices/secciones/texturas/morphs. Solo cambia la herramienta: la APK
  `1.1.46-beta` ya lo carga.

### Alfa de piel de `face_bsm_alp` y previa de Falcao (19/12/2026)

- Algunos mods PES 2019-2021 (Falcao 2012) guardan la piel con alfa 0 en
  `face_bsm_alp.ftex` y 255 solo en el pelo pintado; el alpha-test del visor/runtime borraba
  toda la cara. `fmdl_cabeza.py` pone alfa 255 a la textura de piel (RGB intacto) antes de
  embeberla; `assets/faces/3915.p6m` reinstalado (mismos 4960 v / 7710 tri). La previa
  correcta en espacio del cuerpo esta en `/storage/emulated/0/Download/falcao_previa.png`.
  Valderrama ya tenia alfa 255 en la piel, no cambia.

### Caras/pelo/ojos propios en Entrenamiento (19/12/2026)

- `runtime/common/faces.c` restringia las caras propias a partido/WIRELESS
  (`PES6_SCENE_MATCH`/`PES6_SCENE_WIRELESS`) en `faces_swap`, `hide_game_hair`, la precarga
  y `faces_mesh`; la escena 14 de Entrenamiento quedaba fuera. Se anade `escena_cara(sc)`
  con `PES6_SCENE_TRAINING` y se usa en esos cuatro sitios, de modo que el asset
  `assets/faces/<id>.p6m` (p.ej. 3915 de Rajika Rudea) se carga igual en entrenamiento.
  Requiere APK nueva.

### Falcao: casquete de pelo, pelo iluminado y pitch de cara 2021 (19/12/2026)

- `fmdl_cabeza.py` incluye `fox_head_shell_mat` como parte del pelo (casquete interior de
  Falcao: el pelo pasa de 2077 a 3159 v y tapa los huecos por los que se veia a traves) y
  aplica un giro rigido de cabeceo por defecto `--pitch 8.0` alrededor del pivote de la
  cabeza (medido ~7,9° contra la cara canonica PES 6 PC) a posiciones y deltas de morphs;
  `--pitch 0` recupera la orientacion anterior.
- `runtime/common/faces.c` deja el pelo con `gh.unlit=0`: se ilumina como la cara y su color
  coincide con el pelo pintado de `face_bsm_alp` (antes el `unlit` lo dejaba mas claro que
  esa zona oscura). Requiere APK nueva.
- Assets regenerados e instalados: `/storage/emulated/0/PES6Recomp/assets/faces/3915.p6m`
  (6045 v / 9693 tri / 6 mat / 6 tex / 15 morphs PASS full) y `1475.p6m` (6537 v / 9270 tri
  PASS full). Previa de Falcao en `/storage/emulated/0/Download/falcao_previa.png`.

### Cuero cabelludo incluido en las caras convertidas (19/12/2026)

- `fmdl_cabeza.py` deja de omitir `fox_skin_mat` de `hair_high.fmdl`: se anade como pieza
  `cuero` de tipo piel (material `cara`, atlas `face_bsm_alp`, sin alpha-test de pelo, sin
  morphs propios) con el mismo giro `--pitch 8` y corte que la cara. Falcao conserva ademas
  `fox_head_shell_mat` como casquete de pelo; ambos cierran la trasera del craneo.
- Assets regenerados con `pes2021_a_cara.py` e instalados: `assets/faces/1475.p6m`
  6879 v / 9760 tri (10909184 B) y `assets/faces/3915.p6m` 6391 v / 10201 tri (11678688 B),
  6 materiales, 6 texturas, 15 morphs, PASS full. Previas en
  `Download/valderrama_previa.png` y `Download/falcao_previa.png`. Sin cambios de runtime:
  no hace falta APK nueva.

### Ajuste por cara de pitch y costuras de piel (19/12/2026)

- El giro `--pitch 8` aplicado a todas las caras hacia mirar hacia arriba a Valderrama (su
  modelo ya estaba al frente con pitch 0) y se veia como regresion; Falcao con 8 queda bien.
  `pes2021_a_cara.py` guarda/recuerda el pitch por id/mod (`--pitch 0` en 1475) y
  `pes2021_a_p6m.py` lo pasa a `fmdl_cabeza.py` (el forwarding faltaba).
- `p6m_a_runtime.py` unifica las normales de los vertices duplicados en las costuras de la
  seccion de piel (misma posicion+UV entre cara y cuero cabelludo, sin promediar pliegues
  opuestos): esto quita las pequenas lineas de luz/sombra de la union en Falcao (dot minimo
  de copias 0,389 -> 1,0; Valderrama 0,643 -> 1,0). Sin cambios de runtime de juego.
- Assets instalados: `/storage/emulated/0/PES6Recomp/assets/faces/1475.p6m` 6863 v / 9744 tri
  (10906176 B, PASS full) y `3915.p6m` 6391 v / 10201 tri (11678688 B, PASS full). Previas
  actualizadas en `Download/valderrama_previa.png` y `Download/falcao_previa.png`. No hace
  falta APK nueva.



## Tiras azul-gris sobre las gradas: solo se omite el material 0x2b03; el publico se conserva (19/12)

- **Sintoma:** en la repeticion/partido aparecian tiras solidas azul-gris cruzando las gradas.
  No son parte del estadio: son 549 triangulos finos del paquete auxiliar PS2 `base+9`
  (slot 11), material `tex_1002b03`, con UV en las filas gris `(102,102,102)` y azul
  `(86,126,167)` de la textura compartida 16x16 `0x2b03` (`v=0.062`/`0.188`), mas 10
  triangulos del mismo material en el modelo principal. El **publico si forma parte** del
  estadio: los modelos auxiliares `base+9` (slot 11) con `0x27d8`/`0x27d9` (770+156
  triangulos de gradas, texturas dinamicas PS2 ausentes en disco) se siguen cargando y
  sintetizando como ruido con blend.
- **Evidencia PS2:** los GS dumps de `SLES-54362` (dia, noche, lluvia y nieve) no dibujan
  ningun grupo con esas UV constantes ni con textura 16x16; el material `0x2b03` de
  `base+9`/principal es un juego de tiras solidas de grada que no se renderiza en partido.
- **Arreglo (`runtime/common/p6mesh.c`):** se restaura la carga del slot 11 en
  `{8, 11, 9, 10, 0, 4}` y `synth_texture()`/la sustitucion de publico `0x27d8`/`0x27d9`
  (como antes), y en `add_mesh` se omiten **solo** las secciones cuyo material sea
  `tex_1002b03` (en cualquier slot). Las vallas `0x283c..0x286a` sin TEX siguen omitiendose;
  el publico y las vallas animadas del slot 9 no cambian.
- **Prueba host (P6M Nou Camp real):** antes 60 mallas / 402 secciones / 7091 tri; ahora
  **58 mallas / 385 secciones / 6532 triangulos / 55 texturas** (se van 2 mallas, 17
  secciones y 559 tri de `0x2b03`: 549 de slot 11 + 10 de slot 08). El publico sintetico
  (0x27d8/0x27d9) sigue presente y la malla animada de vallas (56 tri) con su ciclo 18 s
  queda intacta.
- **Nota sobre las lineas blancas de la nieve:** la captura que las mostraba era de un build
  anterior al arreglo de capas de nieve `de54cf3`. En el runtime actual las capas
  `0x2712/0x2713/0x273c/0x273d` van como `ground_decal` sin z-test y en orden de trozo PS2,
  con `0x2713` opaca despues de las de mezcla; ya no escriben profundidad antes del cesped
  ni z-fightean con el.

### Ajuste automatico del aro del cuello y soldadura de piel (19/12/2026)

- `fmdl_cabeza.py` incorpora un ajuste global automatico (`auto_ajuste_cuello`) que, para
  cualquier cara, elige `down`, `escala-xz`, `ox` y `oz` dentro de un entorno acotado de los
  valores canonicos minimizando el error RMS del contorno de corte natural frente al aro
  del cuerpo antes de la mezcla local; `--sin-auto-ajuste` recupera el ajuste manual. El
  pitch queda fuera (orientacion por cara). Verificacion anadida: borde exacto al poligono
  del aro (`hueco_max 0.0000 u`, 1440/1440 angulos) y desplazamiento maximo de la mezcla.
- `p6m_a_runtime.py` suelda los vertices duplicados de la piel (cara/cuero/restos) en una
  sola malla continua conservando y fusionando los morphs, elimina triangulos colapsados
  de area nula y deja PASS full sin avisos. `pes2021_a_cara.py` muestra las lineas de
  `auto-ajuste`, `ajuste del cuello`, `verificacion` y `costuras de piel`.
- Assets instalados: `/storage/emulated/0/PES6Recomp/assets/faces/1475.p6m` 6724 v / 9736
  tri (10893936 B, pitch 0) y `3915.p6m` 6256 v / 10195 tri (11665424 B, pitch 8), 6
  materiales / 6 texturas / 15 morphs, PASS full. Previas actualizadas en
  `Download/valderrama_previa.png` y `Download/falcao_previa.png`; sin cambios de runtime.

## Visibilidad exacta del estadio PSP en P6M (19/12/2026)

- **Síntoma pendiente:** al llevar la cámara a la banda, el estadio P6M del Nou Camp se
  dibujaba entero; en el juego original la lógica de cámara del estadio normal oculta
  gradas/estructura/detalles/vallas cercanas para no tapar la vista. No se inventan umbrales:
  se replica el estado real de la tabla de 27 ranuras del juego.
- **Mecanismo original (EBOOT):** `FUN_0888a7ac` ejecuta la visibilidad por cuadro sobre la
  tabla de 27 entradas de 96 B en `*(0x089F5F6C)`. Byte `+81` = ranura visible
  (`0882E0B0(idx,val)`, `0882E078(idx,count,val)`, copia `0882E040(dst,src)` de las gradas
  8..11 a 14..17); `0882E000(slot,sub,val)` escribe el flag de subnodo/categoría en el array
  de estado mediante `08815F6C(state,sub,val)`. El renderer (`0882DC24`) salta la ranura si
  `0882E634` da 0 (`modelo != NULL && +81 != 0`) y cada trozo si `08815F7C(state, chunk+0x43)`
  da 0: **el índice de subnodo es la categoría +0x43**. `0882E1A4` inicializa la tabla
  (`+81=1`, flags de categoría a 1 en `08814D84`).
- **Por qué no bastaba el 9583 mínimo:** con los modelos PSP a cero, `0882E0B0/E078/E040`
  sí escriben `+81` en la tabla viva, pero `0882E000` ve `entry->modelo == 0` y se salta la
  escritura de subnodos. Además el importador P6M anterior perdía la ranura del bloque 2 y
  ponía `node = ranura de archivo` (8/11/0/4/9/10) en todas las secciones.
- **Conversor (`tools/ps2/p6_import.py`):** ahora cada sección lleva `node` = ranura PSP
  0..26 y `cat` = categoría +0x43. `package_occupied_slots(raw)` recupera la ranura del
  bloque 2 de base+8 (0,1,4,5,6,8..13,23,24,26 en Nou Camp; misma ranura que usa
  `estadio_armar.py`); `public_model_slots` mapea base+0..3 (modelo 0) -> 14 y base+4..7
  (modelos 0/1/2) -> 15/16/17; `public_slot_for_bbox` asigna los trozos de base+9 (público
  de gradas superiores, casi todo oeste en Nou Camp) a 14..17 por el lado de su caja
  (este x>0=14, oeste x<0=15, sur z>0=16, norte z<0=17); base+10 modelo 0/1 -> 21
  (vallas)/7 (carteles). `p6_export.py` usa el mismo mapeo. En Nou Camp: slot08 nodos
  `[0,1,4,5,6,8,9,10,11,12,13,23,24,26]`, slot00 -> 14, slot04 -> `[15,16,17]`,
  slot09 -> 21, slot10 -> 7, slot11 -> `[15,16]`.
- **Runtime (`runtime/common/p6mesh.c`, `ge.c/h`, `pes6_hooks.h`):** nuevos hooks
  `stadium_slot_subvis` (`0882E000`) y `stadium_slots_reset` (`0882E1A4`). El hook de E000
  copia `(slot, sub, val)` a `g_stad_subvis[27][96]` y llama al original; E1A4 reinicia los
  flags a 1 y llama al original. Cada cuadro `scene_cb` lee el byte `+81` vivo de la tabla
  del juego (puntero `*(0x089F5F6C)`) y aplica ranura && subnodo a cada malla P6M; las
  secciones se agrupan también por `(node,cat)` y `pes6_ge_mesh` lleva `vis_slot/vis_cat/
  hidden`. `scene_mesh_draw` salta las mallas `hidden`. No se reproduce ninguna condición de
  cámara en C: la fuente es la propia tabla/llamadas del juego. `PES6_STADIUM_VIS=1` registra
  el máscara de ranuras visible y mallas ocultas cuando cambia.
- **Prueba host (`tools/p6mesh_test.c`):** con los P6M reales de Nou Camp (`tmp/assets_vis`,
  36 ficheros v0/v1/v2), 129 mallas / 385 secciones / 6 532 triángulos / 55 texturas. Verifica
  tabla inicial sin ocultas, ranura 13 oculta solo slot 13, E000 oculta slot 1 sub4 y slot 6
  sub1 sin tocar sub0, E1A4 reinicia subnodos, slots 0 (cielo) y 12 (pantalla) siguen la
  tabla, y un estado de cámara junto a banda (slots 8..11,23..26 ocultos + subnodos 1..4/7/21)
  deja cesped visible y oculta gradas/estructura/detalles (54/130 mallas ocultas). **PASS**.
  `p6_verify.py` v0/v1/v2 Nou Camp: PASS con WARNING solo por texturas dinámicas PS2 ausentes
  (`0x2752/0x27d8/0x27d9/0x2774..`), geometria/UV/normal/textura idénticas; `cc -fsyntax-only`
  de `p6mesh.c` y `ge.c` OK. Los 36 P6M nuevos están copiados a
  `/storage/emulated/0/PES6Recomp/assets/stadiums/`; para el dispositivo hace falta APK
  nueva que incluya los hooks y el runtime.


## Estadio P6M empaquetado en P6PAK (contenedor v1) y prueba CI (19/12/2026)

- **Contenedor:** `tools/ps2/p6_import.py stadiums FUENTE SALIDA.p6pak ...` escribe un
  P6PAK v1 (`"P6PK"`, cabecera 16 B, `n×32 B` con CRC32 y payloads alineados a 16 B) con
  entradas `type=2 MESH`: id `(2<<24)|(variant<<16)|(stadium<<8)|slot` (variante 0
  conserva la convención antigua), payload P6M completo. `inspect` valida CRC y resume
  estadio/variante/ranura y contadores P6M. Empaquetado Nou Camp v0/v1/v2: 36 entradas,
  24 635 008 B, reescritura determinista y payloads idénticos byte a byte a los `.p6m`
  sueltos.
- **Runtime:** `runtime/common/assets.c|h` indexa `assets/stadiums.p6pak` (o
  `PES6_ASSETS=...p6pak`) leyendo solo cabecera+índice, con prioridad sobre los `.p6m`
  sueltos de `assets/stadiums`; cada `pes6_p6m_asset` guarda offset/tamaño/CRC del
  contenedor. `p6mesh.c` lee la entrada por offset, verifica CRC32 y llama a
  `p6m_model_load()` en memoria; los `.p6m` sueltos siguen funcionando. Host
  `tools/p6mesh_test.c` PASS con directorio y con `tmp/stadium_02.p6pak` (129 mallas /
  385 secciones / 6 532 triángulos / 55 texturas) y registra `[assets] P6PAK ...`.
- **CI Emulador:** `.github/workflows/emulador.yml` genera `data/stadiums.p6pak` y
  `tools/ci/emu_run.sh` lo sube a `assets/stadiums.p6pak` (con `STADIUM_VIS=1` opcional
  añade `PES6_STADIUM_VIS=1` para registrar ocultaciones).
- **Resultado CI Emulador (`50486721496`, commit `4c1576e`, éxito 13m31s):** entradas
  `camaras=1.3`, `vulkan=1`, `espera=240`, `intervalo=30`, `clima=snow`, `visibilidad=1`.
  El APK cargó **un único `stadiums.p6pak`** (24 635 008 B, push 0.14 s) y el log muestra
  `[assets] P6PAK /storage/emulated/0/PES6Recomp/assets/stadiums.p6pak: 36 malla(s) P6M
  de estadio` y `[assets] 36 malla(s) P6M de estadio ... (con P6PAK)`. Estadio en partido:
  `[p6mesh] estadio 2 v2: 140 mallas, 397 secciones, 6843 triangulos, 63 texturas` (antes
  67 mallas al no separar por ranura/subnodo; mismos trozos/triángulos/texturas). La
  visibilidad se movió 20 veces durante la captura: p. ej. ranuras visibles `3E1F7FF`
  (25/141 mallas ocultas), `23D04F2` (98/141), `03C00F2` (120/141), `6FF7DF3` (61/141).
- **Comparación de rendimiento (mismo clima nieve y cámara 1.3):** corrida previa
  `50481153839` (`2c6711a`, 27 muestras en escena 8, fps medio 38.84 / mediana 38.2,
  espera media 14.12 ms/cuadro, GE 74.9%, RSS 208 MB) frente a la nueva (25 muestras,
  fps medio 39.19 / mediana 38.2, espera 12.66 ms/cuadro, GE 70.0%, RSS 214 MB): sin
  pérdida medible por el contenedor ni por la visibilidad (diferencia dentro del ruido del
  emulador; mediana idéntica). Capturas nuevas en el artefacto de la corrida; las viejas
  (`tmp/ci_prev`) y nuevas (`tmp/ci_new`) tienen los 8 frames `t0030..t0240` de 640x320.

### Cuello: minimax sobre toda la piel y labio interno oculto (19/12/2026)

- `auto_ajuste_cuello` incluye ahora todas las piezas de piel (cara + cuero, 360 grados) y
  optimiza `max + 0.5*rms` del contorno contra el aro; Valderrama rms 1.07 u / max 1.87 y
  desplazamiento 1.93 u; Falcao rms 1.06 u / max 1.81 y desplazamiento 1.86 u.
- Se anade una pieza `solapa` de piel oculta dentro del cuello PS2 (3.5 u abajo, 2.5 u
  adentro, misma textura/UV soldada al borde): no modifica la silueta, y cubre cualquier
  linea subpixel si aparece. Se puede desactivar con `--sin-solapa-cuello`.
- Assets instalados y revisados: `1475.p6m` 6803 v / 9917 tri (10900000 B, SHA-256
  `b17a2b7e...`) y `3915.p6m` 6345 v / 10419 tri (11672528 B, SHA-256 `34d7dc23...`),
  6 materiales / 6 texturas / 15 morphs, PASS full 0 avisos. Previas y perfil sin pelo
  actualizados en Download. Solo assets/herramientas: sin cambios de runtime.


### Convertidor P6M/P6PAK probado con Kanji Dome (estadio 28, 19/12/2026)

- **Conversión:** `p6_import.py stadiums ... tmp/kanji_p6m --stadium 28 --variant 0 --variant 1
  --variant 2` generó 36 `.p6m` (12 ranuras × 3 variantes; v0 44 659 v / 23 090 tri, v1/v2
  44 257 v / 22 706 tri) y `tmp/kanji.p6pak` (36 entradas `type=2 MESH`, 22 743 792 B,
  ids `02001Cxx/02011Cxx/02021Cxx`). **Caso borde del mapeo:** el paquete principal de
  Kanji no tiene ranura 0 (cielo): ocupa `[1,4,5,6,8,9,10,11,12,13,22,23,24,25,26]`
  (15 modelos, con ranura 22 y sin 0); `package_occupied_slots` los alineó todos y cada
  sección quedó con su ranura PSP (`slot08`, `slot11`→15, público `00..07`→14..17,
  vallas `09..10`→21/7).
- **Validación:** `p6_verify.py` v0/v1/v2 `--slot all`: **12/12 ranuras OK** por variante
  (misma geometría/UV/normal/textura que el VIF PS2; solo WARNING de texturas dinámicas
  ausentes `0x2774/75/78/7a/27d8/27d9`). Los 36 payloads del P6PAK son idénticos byte a
  byte a los `.p6m` sueltos y CRC OK (`p6_import.py inspect`: 36 entradas). Export GLB:
  29 491 v / 15 493 tri / 80 grupos / 35 texturas.
- **Runtime host:** `tools/p6mesh_test.c` admite ahora un estadio opcional (`... DIR|PAK
  [ESTADIO]`, por defecto 2=Nou Camp) y pruebas genéricas de ranura/subnodo para otros;
  con Kanji 28 PASS tanto con `tmp/kanji_p6m` como con `tmp/kanji.p6pak`: **121 mallas /
  418 secciones / 8 245 triángulos / 53 texturas** (`[assets] P6PAK ... 36 malla(s)`).
  Los 36 `.p6m` de Kanji quedaron copiados en
  `/storage/emulated/0/PES6Recomp/assets/stadiums/` (72 ficheros con Nou Camp) para
  probar en el dispositivo.


### Mirada de ojos P6M con la matriz UV del juego (19/12/2026)

- **Original PSP:** `0x088E2A7C` orienta la cabeza (hueso 16; la cara/pelo P6M ya la siguen
  con las matrices del juego) y guarda el angulo en `anim+0x1C/+0x20`. `0x088E4B3C` recorre
  los 23 personajes (`0x08A2BDD0`), lee `anim=*(chara+4)` y `obj=*(anim)`, y si
  `obj`, `obj+3==0`, `*(uint8_t*)(obj+0x1BA)<=0` y `obj+0x28`, escribe en la matriz UV de
  ojos `m[12] = -0.03125 * *(float*)(anim+0x20)` y
  `m[13] = -0.03125 * *(float*)(anim+0x24)` (`0xBD000000 = -0.03125f`). El puntero
  `obj+0x28` es el slot 1 del array de matrices UV de la instancia de la cabeza: el trozo
  de ojos (`+0x34=1`) lo selecciona en `0x08817034`, que fija
  `TexScale=(8*m[0], 8*m[5])` y `TexOffset=(-8*m[0]+m[12], -8*m[5]+m[13])`; las UV crudas
  del juego (`1+u/8`) quedan finales en `u'=m[0]*u+m[12]`, `v'=m[5]*v+m[13]`. Si alguna
  condicion falla no se limpia la matriz: conserva el ultimo valor.
- **En vivo (`PPSSPPHeadless`, partido):** las 23 matrices tienen `m[0]=m[5]=1`; por
  ejemplo el personaje 1 tenia `m[12]=-0.0176`, `m[13]=-0.0063`, y el resto `0` (la
  persistencia coincide con el codigo). No se reimplementan condiciones ni temporizacion.
- **Runtime:** `faces.c` (`faces_model_render`) guarda el indice de personaje que coincide
  con el nodo y lee `m[0], m[5], m[12], m[13]` en `obj+0x28`, pasandolos por la cola del
  GE (`pes6_ge_face_eye_uv`). `faces_mesh` aplica esos cuatro floats solo a la pieza P6M
  `ojos` (`gy.eye_uv=1`) y `ge.c` calcula las UV finales `m0*u+m12`, `m5*v+m13` antes de
  cancelar la escala/desplazamiento vigentes del juego, de modo que `vertex_transform`
  acaba con esas UV exactas. La pieza `ojos` queda excluida de la ruta de buffers fijos
  del P6M (`m->eye_uv`) para que actualice sus UV cada cuadro; al empezar modelo/sin matriz
  la transformacion es identidad y el resto de piezas no cambia. Compilados
  `faces.c.o` y `ge.c.o` con `ninja` sin errores. Pendiente de APK nueva por CI y prueba de
  Valderrama/Falcao en partido.


### Kanji Dome / precisión P6M con el GS real (19/12/2026)

- **`gsdump_inspect.py`:** corregido `_unswizzle8` al layout PSMT8 real de la GS (página
  128x64, tablas bloque/columna/byte); antes aplicaba el layout de fichero y las texturas
  PSMT8 de los dumps salían desplazadas. Validado contra `0x2711` del dump (0 bytes de
  diferencia) y con las transferencias GIF (cada `IMAGE` de textura va seguida de su
  `CLUT`; los payloads de píxeles/paleta son lineales y coinciden byte a byte con el
  paquete PS2). El único CLUT que el juego modifica al subir en Kanji noche es `0x2724`
  (alfa bajo 9..19; el runtime lo sigue omitiendo por máscara negra).
- **Estados GS reales de los materiales del estadio:** todas las texturas usan
  `ABE=1`, `ALPHA=0x44` (source-over), `ATST=GREATER ref 0` (descarta alfa 0), `TCC=1`,
  `TFX=0`, `ZBUF.ZMSK=0` (escriben Z). Por tanto cualquier texel con alfa parcial 1..254
  se mezcla; `p6mesh.c` calcula `partial` por textura y marca `m->blend`. Antes
  `0x272b/0x272f/0x2731` (alfa 38/52) y `0x2714/0x2715` (desgaste) se dibujaban opacos:
  salían la banda verde/teal del techo y rayas marrones en el campo. `ground_decal` usa
  `partial` para las capas planas del campo; `ge.c` conserva la escritura Z en blends
  normales con `pes6_ge_mesh.blend_zwrite` (solo cielo/fondo/decales/halo la omiten).
- **Estados por ranura fija (dumps SLES-543.62):**
  - ranura 0 (`0x2718`, cielo): se dibuja primero sin prueba ni escritura de Z (`sky=2`);
  - ranura 1 (fondo/cubierta; modelo 0 de Kanji): GS `ATST=NEVER + AFail FB_ONLY`,
    `ZTST=ALWAYS` sin escribir Z; se dibuja tras el cielo sin profundidad (`sky=1`; antes
    escribía Z y tapaba focos/interiores);
  - ranura 22 (focos/halo `0x274d`/`0x2736`, sólo estadios cubiertos: Kanji, Delle Alpi,
    Occhio Del Mar): GS `ATST=NEVER + AFail RGB_ONLY`, `ZTST=ALWAYS`, `FGE=0`; se dibuja
    al final, sin z-test ni z-write (`ground_decal=1, layer=2000`). Antes respetaba el
    z-buffer y sólo asomaban puntos y el halo azul; ahora salen los halos/focos de noche
    como en PS2.
- **Variantes de noche (3..5):** el juego PSP elige estadio/entrada con
  `0x088543E8`: `tabla[2*clima + noche]` en `0x089B1754` (`9581..9584`); el byte de noche
  es **`0x089F5F76`** (comprobado en el C generado del ELF). Nuevo `pes6_weather_night()`;
  `p6mesh.c` elige variante `clima + 3*noche` (0/1/2 día, 3/4/5 noche) y la precarga en
  segundo plano carga las 3 de clima del día/noche actual (clave con variante+noche,
  público y estación). Kanji v3 noche tiene 6608 tri en slot 8 (frente a 6992 de día),
  el modelo de focos `0x274d` baja de 558 a 174 tri y `0x2731` es otra textura; el vídeo
  del teléfono cargaba la variante 0 en un partido de noche.
- **Césped:** retirados el ajuste aditivo hardcodeado de la CLUT de `0x2710` y el overlay
  sintético de bandas de siega. El offset `(-5,+5,0)` etc. era el de Nou Camp y no es
  global: el GS de Kanji noche (entrada PS2 6982) tiene la paleta base exacta del paquete
  (`181,187,174...`); el P6M usa la textura y los colores V4-8 originales. El recorte Z del
  césped `[-2066,2090]` y `0x274e` como `ground_decal` se conservan para evitar las líneas
  azules de las gradas `0x2732` en las esquinas.
- **Texturas públicas y público:** `p6_import.py` resuelve ya `0x2774..0x277a` con el
  banco PS2 `6913` (patrón + paleta por ranura según `FUN_0018a210`) y
  `0x27d8/0x27d9/0x27da` con la textura horneada PSP/PS2 `9464` (`0x16e`), agrupando
  materiales por `(tex_id, nodo)`; `p6_export.py` y `p6_verify.py` usan el mismo
  resolvedor. `p6_verify.py` deja de marcar FAIL por variantes por nodo y warning por ids
  públicos resueltos: Kanji v0/v3/v5 **PASS con WARNING** solo por `0x2752` (pantalla
  dinámica). El nivel de público por defecto es 3 (lleno, slots `crowd` y `4+crowd`);
  `PES6_STADIUM_CROWD=0..3` elige otro. La precarga deja las 3 variantes listas en hilo
  aparte (~15 ms de carga P6M en host; `[precargado]` al entrar).
- **Assets/pruebas:** `tmp/kanji_final` 72 `.p6m` (v0..v5, 52 MB) verificados y copiados a
  `/storage/emulated/0/PES6Recomp/assets/stadiums/`; `stadiums.p6pak` regenerado con
  Nou Camp v0..v5 (72 entradas, 57 261 008 B, SHA-256 `be24c485...`) en
  `/storage/emulated/0/PES6Recomp/assets/stadiums.p6pak`. `p6mesh_test` PASS con Kanji
  día/noche (`145 mallas/717 sec/14467 tri/59 tex` día y `145/713/14083/59` noche) y Nou
  Camp pack día/noche; `PES6_TEST_NIGHT=1` activa el byte `0x089F5F76` para probar 3..5 (tambien en el runtime, `weather.c`, desde docs/92).
  Pendiente: niebla PS2 por vértice en P6M y la CLUT dinámica de `0x2724` (se omite); el
  APK del teléfono necesita nueva compilación para usar noche/blend/precarga.

### PES 6 PC: cara + pelo en un P6M y carga nativa desde `assets/heads` (19/12/2026)

- **`tools/cara/pc_face.py --pelo`:** genera un solo P6M FULL de cabeza con `cara` + `pelo`
  (soldando duplicados por posicion+UV dentro de cada malla) para `assets/heads/<id>.p6m`; ver
  `docs/49`. PES 2021 conserva el mismo esquema de un P6M por cabeza (cara + cuero cabelludo
  soldados en `cara` y resto de piezas como secciones/materiales del pack).
- **`runtime/common/mesh.c`:** `fill_pieza_pack` copia `pm->part[3]` a la pieza `PK_CARA` (los
  ojos/cuencas/boca de PES 6 PC necesitan esos rangos de triangulos para usar las texturas del
  juego). `pes6_mesh_scan_native(root)` escanea unicamente `<root>/assets/heads/<id>.p6m`; un P6M
  multi-material se reparte en `add_face_pack` y uno de un solo material se carga como cara base.
  Log: `[mesh] assets nativos: N cabeza(s) en <root>/assets/heads`.
- **Prueba host:** `assets/heads/1475.p6m` con el pack PES 6 PC real (cara 244/336 morph max
  87.09, pelo 246/290 atest 128) y con el pack PES 2021 de Valderrama (cara 2182/4241 morph max
  117.71, pelo 3672/4182 atest 64, boca 325/530 max 65.54, ojos 386/736, eyeline 104/124 max
  37.84, pestañas 134/104 atest 32): enlazados por id y `pes6_mesh_for_player()` devuelve la
  cabeza completa. Requiere APK nueva para usar `assets/heads`; mover los archivos existentes de
  `assets/faces/` a `assets/heads/` (los de `assets/hair/`, `mouth/`, etc. ya van dentro del pack).

### Normales autoradas FMDL en P6M y vuelta a la iluminación GE (19/12/2026)

- **Sin `unlit`:** se revirtió el flag `MATL.flags bit0` en `p6m_a_runtime.py`, `pc_face.py`,
  `pcface.c`, `mesh.c`/`faces.c` y `p6m_view.c`; el GE y el visor aplican su iluminación normal
  (`sh.lit`/`light_vertex`) a cara y pelo.
- **Normales:** `fmdl_face.fmdl_normales()` y `fmdl_pelo.fmdl(..., con_normales=True)` leen las
  normales autoradas `use=2` (half4) del FMDL; `fmdl_cabeza.py` las transforma con la inversa
  traspuesta exacta de la escala + giro de cabeceo, interpola las del corte y solo recalcula la
  normal geométrica en los triángulos deformados por `alinea_cuello_al_aro`; `bloque()` ya no
  promedia normales entre piezas. `p6m_a_runtime.py` conserva las normales al pasar a espacio de
  cara y suelda solo duplicados exactos de posición+UV+normal.
- **Validación:** regenerados `tmp/test_norm/1475.p6m` (6 924 v / 9 917 tri, 10 910 656 B) y
  `3915.p6m` (6 467 v / 10 419 tri, 11 683 552 B), `p6m validate --profile full` PASS 0 avisos;
  host `test_mesh_pack` carga cara 2 303 v / 4 241 tri y resto de piezas sin errores; normales
  unitarias y dot medio con triángulo 0.97. Sin cambios de runtime; sustituir los
  `assets/heads/*.p6m` por los regenerados.

### Conversor de estadios: UV con signo y sin filtro de triángulos (21/12/2026)

- **UV con signo:** `decode_stadium_chunk` leía las UV `V2-16` siempre sin signo. El VIF extiende el
  signo cuando `USN=0` (3 016 de 482 903 órdenes tienen `USN=1`, el resto `USN=0`): 8 410 triángulos
  de 22 estadios mezclaban UV negativas y positivas y quedaban con la textura repetida ~16 veces
  (p. ej. 15,7 → 0,3 repeticiones). Ahora se lee `<2h` con `USN=0` y `<2H` con `USN=1`.
  `p6_verify` pasa de FAIL a PASS en los estadios afectados (p. ej. 21 y 29).
- **Sin filtro de triángulos:** `drop_isolated_triangles` borraba 18 triángulos reales del VIF
  (estadios 2, 18 y 35; p. ej. el del centro del campo del Nou Camp, textura `0x2733`). El filtro
  sigue activo por defecto (decisión del usuario, 21/12); `--keep-isolated` conserva todo el VIF.
- **Auditoría (216 combinaciones, 36 estadios × 6 variantes):** `p6_verify --slot all` PASS en todas;
  colores y normales por vértice exactos (0 vértices sin color ni normal; ningún color > 128).
- **Texturas aún ausentes del disco PS2 (sin inventarlas):** `0x4266`/`0x4267` (dinámicas, 18 y 12
  estadios), `0x2717` (sombra del techo; estadios 2 y 12, variantes sin ella en su grupo),
  `0x2745` (estadio 32, noche con lluvia o nieve), id `0x0000` (estadio 29, 64 triángulos,
  UV 0, sin textura). `0x2752` sigue siendo la pantalla gigante dinámica.

## Público animado (21/12/2026)

- El EBOOT PSP conserva la máquina de secuencias de PS2 (misma tabla de ánimo de 96×2 y las mismas 14
  secuencias): `0x0893ACCC` calcula el cuadro de cada tribuna y `0x08831E20` lo escribe en
  `0x089F60EC+tribuna`. PSP ya no lo enlaza a ninguna textura.
- PS2 (`0x18a380`): `0x2774/0x2775` = tribunas 0/1; `0x2776/0x2777` = tribunas 2/3; cuadro = `0x2905+n`.
- Banco: byte `0x089F5F77` (PS2 `0x51ff47`): 0 = entrada 6913, 1 = 6914.
- Conversor: dos entradas P6PAK `type=11` (una por banco) con los 32 cuadros y las 8 paletas. Los P6PAK
  anteriores siguen funcionando, sin animación.
- Runtime: `p6mesh.c` cambia la textura según el cuadro; `PES6_CROWD_LOG=1` registra los cambios.
- Probado en un partido (Nou Camp, sin ventana, banco 6913). Sin probar: banco 6914, Android y GPU.

El indice 255 (fondo) de los cuadros 0x2905..0x2924 se convierte con alfa 0, como en 0x2904
del mismo banco. Las paletas 0x2928..0x292f lo guardan como negro opaco y se veia como
parches negros en las gradas. No se ha localizado en SLES_543.62 el paso que lo hace
transparente.

El runtime lee todos los `.p6pak` de `assets/stadiums/` (p. ej. `stadium_00.p6pak` ..
`stadium_35.p6pak`); no hace falta unirlos en `stadiums.p6pak`.

## Franjas del césped (0x2724)

- PS2 `SLES_543.62` 0x19E5C0/0x19E670 reescribe cada cuadro las alfas de la paleta de 0x2724:
  índices 1..5 = `lo + trunc((hi-lo)*|x|)`, 6..10 = `lo + trunc((hi-lo)*|z|)` (x, z: dirección de
  la cámara), 11..15 = `trunc((s0+s1)*0.9)` (máx. 255); alfa final `(alfa_archivo*s)>>8`.
- `lo`/`hi`: bloque 3 del paquete base+8, `h = u32(0x18)`, registro `h + u32(h)`; bytes +29/+28,
  o +39/+38 si la estación (`0x51FF47`, PSP `0x089F5F77`) no es 0.
- Comprobado contra dos estados guardados (Nou Camp, día y noche): las 16 alfas coinciden.
- P6M: textura con R = grupo, G = lo, B = hi, A = alfa del archivo; color de vértice R,G = límites
  de la otra estación. `p6mesh.c` recalcula la textura cuando cambian los niveles. Sustituye la
  omisión anterior de 0x2724 descrita arriba. Requiere reconvertir los paquetes.

## Ajuste de paleta del suelo (verano e invierno)

- `SLES_543.62` 0x19E500 suma r,g,b (s16, recortado a 0..255) a la paleta de `0x2710`; 0x19E450
  escala la alfa de `0x2716`/`0x2717` con `(alfa*byte)>>8`. Valores en el registro del suelo
  (+20, o +30 con la estación `0x51FF47` != 0), propios de cada estadio y variante.
- Comprobado en la VRAM de dos estados guardados (Nou Camp día y noche): las 16 entradas
  ajustadas de `0x2710` están presentes y ninguna de las del archivo.
- El convertidor los guarda en el nombre del material (`_p` + 8 hex verano + 8 hex invierno) y
  `p6mesh.c` los aplica al cargar.
- Pendiente: en la prueba de escritorio el césped sigue ~15-20 % más claro que la captura PS2 y
  con más grano; causa sin demostrar (hace falta un GS dump del mismo plano).

### Caras PES 6 PC: troceo por `part[3]` en el runtime P6M (01/01/2027)

- **Problema:** al retirar el camino P6M1 (`b9e0d58`) se dejaron de leer `pes6_mesh.part[3]` y
  `pes6_ge_mesh.part[3]`, y `ge.c` dejo de dibujar la cabeza P6M por ranuras (0 cabeza, 1 ojos,
  2 cuencas/orejas, 3 boca). Los P6M de PES 6 PC (`pc_face.py` / `pcface.c`) siguen guardando
  `part[3]` y usan las texturas del juego para ojos, cuencas y boca, asi que esas piezas salian
  con el atlas de la cara (UV de plantilla) en vez de con la textura del juego: la conversion a
  P6M no se veia como la antigua a P6M1.
- **Arreglo (solo caras PES 6 PC):** `MOR2.part[3]` se lee de forma nativa: si suma > 0,
  `mesh.c` (`aplicar_compat_p6m`) copia `part[3]`/`part3_on` sin necesitar `MATL.flags`; el
  unico flag opcional es `P6M_MATF_HAIR_P6M1` (`0x200`) para el pelo. `faces.c` pasa `part` a
  `pes6_ge_mesh.part` si `part3_on`; `ge.c` trocea `mesh_draw(..., slot)` y dibuja cada ranura
  (`by_part`) con la textura/UV del juego en 1-3 y el atlas en 0; `g_face_done` se reinicia al
  empezar cada cabeza y se guarda en `ge_rec.c`. Sin `part[3]` (PES 2021 y packs) no cambia nada.
- **Opciones activables:** `pcface.c` centraliza `pes6_pcface_opciones()`:
  `PES6_PCFACE_PART3` (escribe o pone a 0 `MOR2.part[3]`), `PES6_PCFACE_HAIR_P6M1` y
  `PES6_PCFACE_MAP_MERGE` activas por defecto; en `env.txt` `PES6_PCFACE_PART3=0`,
  `PES6_PCFACE_PELO_P6M1=0` o `PES6_PCFACE_FUSION=0` las apagan y dejan el P6M normal. En
  Python: `pc_face.py --sin-part3` / `--sin-pelo-p6m1`.
- **Conversion de caras PC:** `pc_face.py` y `pcface.c` clasifican las tiras por sus recuentos
  de grupo (cabeza en 1 o 2 tiras, ojos 12, parpados 52, boca 8) en vez de por posicion; los
  `.bin` de 511 vertices (cabeza en dos tiras, p. ej. Djemba-Djemba) y los de orden
  cabeza-primero (Gresko, Teale, Radzinski) ya dan `part[3]=(12,52,8)`. El pelo no se reordena
  ni se trocea.
- **Contador de gestos corrupto en 5 caras del GDB (01/01/2027):** `Cech`, `Scholes`, `Howard`,
  `GrayMichael` y `StubbsAlan` (faces/EPL) tienen el u32 del contador de gestos en `base` con
  valor 0 o basura (p. ej. `0xB5A00000`), pero las 15 cabeceras de gesto de `base+4` son
  validas. Al exigir `==15` se tomaban por pelo (sin gestos): no se clasificaban las tiras,
  `part[3]=0` y la cara entera salia con el atlas (ojos/boca muestreando la zona de barba del
  atlas: cara sin ojos). `pc_morphs` y `pc_load` aceptan ahora el bloque si las 15 cabeceras
  validan (ids 0..14 unicos y offsets dentro del bloque). Cech y Scholes ya dan 15 gestos,
  `part[3]=(12,52,8)`, `cara`+`pelo`; probado con el conversor C real. Barrido de las 443 caras
  de faces/EPL: 438 legibles dan 15 gestos y `part[3]=(12,52,8)`; solo 5 `.bin` estan truncados
  (Finnan, Luque, RoseniorLiam, Walker, WalkerJames).
- **Prueba headless de Rooney (160):** con `10.p6m` = 160.p6m del GDB y la apariencia de 160 en
  el jugador 10 (cara tipo 1 especial), Editar jugador muestra a Rooney con ojos, boca y su pelo
  corto del P6M; sin malla de barba ni ojos ausentes (`shot_s6_003150.ppm`).

### Pelo PES 6 PC como P6M1 y fusion cara+pelo con map.txt (01/01/2027)

- **Pelo:** la pieza `pelo` de una cabeza con `part[3]` (o con `P6M_MATF_HAIR_P6M1`) fuerza en
  `faces.c` `atest_ref=0` y `blend=1`, y `ge.c` hace dos pasadas (`0xE0` solido con Z y `0x04`
  mezclado sin Z) como P6M1; el pelo P6M de PES 2021 conserva su `atest_ref`/`blend` (un pase).
  El conversor de la app convierte tambien el pelo suelto como material `pelo` (`0x9002`).
- **Visor:** `p6m_view.c` lee `MOR2.part[3]` nativo y proyecta los vertices de ojos/parpados/boca
  sobre la piel de la cabeza para tomar la UV de la foto del atlas; asi muestra los ojos y la
  boca pintados en vez de dejarlos sin ojos, sin flags ni texturas externas. El pelo con
  `P6M_MATF_HAIR_P6M1` se dibuja en dos pasadas como en `ge.c` (`0xE0` solido con Z y `0x04`
  mezclado sin escribir Z). El visor usa interpolacion bilineal con el RGB ponderado por alfa
  (sin halo blanco de los texeles transparentes de la paleta PS2) y luz Gouraud por vertice en
  vez de plana por triangulo; a 1800 px la cara y el pelo ya no salen facetados ni a bloques.
- **Sin sesgo de profundidad en el pelo (descartado):** se probo acercar la pasada mezclada un
  3 % (`d <= zb*1.03` en el visor y `cz += 0.03*P[14]` en `ge.c`), pero tapaba una cuna de piel
  en la parte alta de la frente de Rooney 160 que es frente real (la linea del pelo); se
  revirtio en ambos. El pelo se queda con la prueba de profundidad normal.
- **Mapa UV revisado (Rooney, 01/01/2027):** wireframe sobre las texturas reales: la cara mapea
  la cabeza (tira roja) sobre la foto (ojos/nariz/boca en su sitio) y ojos/parpados/boca a las
  plantillas de la textura del juego (recuadros abajo a la derecha); el pelo mapea las 4 tiras:
  tira 3 (51 tri) al bloque grande izquierdo, tira 1 (147 tri) al bloque superior derecho, y
  tiras 0 (46 tri) y 2 (34 tri) a la tira vertical derecha (tira 2 con v 0.99..1.97 por
  repeticion). Todo cae sobre texeles opacos de pelo; el resto es alfa 0 de la paleta. El
  bloque 1 de 114 v del `.bin` de cara es la malla base de baja densidad (sin gestos), no una
  pieza de frente; ni el juego ni el script de Blender la usan.
- **Ocultar el pelo de PSP en partido:** `hide_game_hair()` prueba primero `F.hair_id`
  (`obj+0x34`, el que ya funcionaba en Editar) y despues `pes6_kserv_hair(id)`; antes en
  partido solo usaba el segundo y, si devolvia 0 o un id que no coincidia con el modelo
  colgado, el pelo de PSP quedaba visible sobre el pelo P6M del jugador.
- **Fusion por mapas:** `assetconv.c` empareja el `map.txt` de caras con el de pelo hermano
  (`faces/map.txt` + `hair/map.txt`) o con el subdirectorio `hair` de la carpeta de entrada
  (tambien si se elige directamente `faces` o una raiz con `map.txt` y `hair/map.txt`), sin
  distinguir mayusculas/minusculas, y emite un unico `<id>.p6m` por jugador con `cara`+`pelo`.
  Si el jugador no tiene linea en `hair/map.txt` (o el pelo no se lee), se convierte **solo la
  cara** (`solo cara` / `solo cara (pelo no leido)`), sin material `pelo`.
- **Cara sola:** `pcface.c` (`write_p6m`) escribe siempre el material de la cara como `cara` en
  el nodo `0x9001`, tambien cuando no hay pelo; antes la cara sola salia como `default` en el
  nodo 8, que el visor no reconocia como cabeza. Conserva los 15 gestos y `MOR2.part[3]`.
  Probado con el conversor real sobre un GDB reducido: 1496 (con linea en `hair/map.txt`) da
  `cara`+`pelo` y 9999 (sin linea de pelo) da solo `cara` (`0x9001`, `part=[12,52,8]`).
- **Pelo danado en el GDB de Descargas (01/01/2027):** en `Download/GDB/hair/EPL/` los pelos de
  `AngelJuanPablo.bin` (id 1496), `Henri Camara.bin` y `SibierskiAntoineH.bin` traen la misma
  textura 128x64 (`4f6a052e...`): un atlas con ojo/piel, no pelo; su mip 64x32
  (`50634c91...`, tambien en `TealeGary.bin`) si es pelo oscuro. No es detectable por el
  formato (los `.bin` de pelo no traen nombre ni bandera de textura) y 1496 si figura en
  `hair/map.txt` (linea 1184); para dejarle solo la cara hay que quitar su linea del mapa o
  ignorar ese pelo en la conversion. El resto de `.bin` de pelo (384 pares) son normales.
- **Prueba headless de cara sola:** con `10.p6m` = cara sola de 1496 (material `cara`, sin
  `pelo`) y la apariencia de 1496 copiada al jugador 10 del save, la pantalla Editar jugador >
  Cabeza muestra la cara con ojos y boca y el pelo del juego (el stock de la ficha: melena
  oscura con cinta, `Straight 1`), sin el atlas beige del `.bin` de pelo. Captura en
  `shot_s6_003150.ppm` (300 s de reloj emulado, host headless).
