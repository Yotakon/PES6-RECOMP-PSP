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
