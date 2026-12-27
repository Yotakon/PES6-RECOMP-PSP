# Inner (manga interna) por jugador

- **Menú** (Android): en Editar jugador (pantalla `0x8F4EF08`, `pes6_edit_player()`) aparece el cajón
  de balones/estadios (misma pestaña, apertura con dedo o SELECT) con los apartados del jugador;
  hoy solo «Inner: Puesto / Sin inner». Nuevos apartados: otro valor `SEL_*` a partir de `SEL_INNER`.
- **Guardado**: `config/inner.txt` en la carpeta del juego (antes `inner.txt` en la raíz), un id de jugador por línea (`inner.[ch]`).
- **Dibujo**: en los cuerpos P6M, la piel del brazo (cats 3/31) y la muñeca (34/35) se cambian
  por las piezas del inner (nodo 0x65 cat 54/55; sin ellas no se dibuja inner). Color: el más
  repetido de la textura de la camiseta en las mangas (4 bits por canal), sombreado con las
  arrugas de PES 2021 (`inner_shade.h`, 128x256, de `accessory_nrm`; luz fija).
- **Puño**: al cargar el cuerpo (`pes6_inner_prepare`) la pieza 55 se corta recta en |x| = 298 (el
  anillo más angosto de la muñeca), la piel desde ahí hasta la mano pasa a la categoría 56 y las
  piezas 54/55 reciben UV cilíndricas. Los P6M no cambian.
- Los cuerpos usados son los 149 convertidos desde PS2 (`tmp/bodies_p6m_ps2/`, ver docs/92).
  El inner se hace copiando la malla de piel del brazo (cats 3/31 -> 54 y 34/35 -> 55) con
  `tools/p6m/add_inner.py`: queda como una manga encima del brazo, con las UV cilindricas y la
  textura de arrugas; el runtime hace el corte en la muneca (|x| <= 298) y conserva la piel de
  la muneca en cat 56. 146/149 con inner (1116/1117/1118 sin brazos). Se probo a parte el
  `inner.fmdl` de PES 2021 retargetado y se descarto: queda desplazado ~7 u respecto al brazo
  PS2 y choca con la camisa. `tools/p6mbody_test.c` verifica la manga del nodo 0x68 (cats 3/31).


## Nota P6VK (26/12/2026)

- El puente P6VK (`render_bridge.c`, `body_from_captures`) aplica el split de piel/inner solo al
  nodo `0x65`; el nodo `0x68` mantiene 3/31/34/35 para que las mangas de la camiseta no
  desaparezcan. Detalle en docs/92.

- **Previa visible:** `python3 tools/p6m/preview_inner.py CUERPO.p6m SALIDA.p6m` oculta las
  secciones de brazo que taparian el inner y lo pinta en rojo; luego
  `p6m render SALIDA.p6m previa.png --mode solid --dist 0.8 --size 900x900`.
  `--gloves` añade el guante de frío estático del jugador de campo (nodo 0x7b cats 1/53, no
  el guante deformable del portero) y oculta la mano; sin `--gloves` la mano estática del
  P6M es solo referencia (en el juego el jugador sin frío usa la mano deformable 5451). El
  corte se hace a `|x|<=298` y la piel de muñeca a `|x|>=298` como en `pes6_inner_prepare`.
  Con `--kit PNG` (p. ej. un kit de `kits.p6pak`) aplica la textura real al nodo `0x68`,
  filtra las categorías visibles de un jugador de campo (`ps2vis.c`), toma el color del
  inner de la manga (`pes6_inner_dominant`) y conserva las arrugas de `inner_shade.h`;
  la previa texturizada de `body0996` con el kit de Arsenal se genera con
  `python3 tools/p6m/preview_inner.py tmp/bodies_p6m_ps2/body0996.p6m SALIDA.p6m --kit team64.png`
  y `p6m render ... --mode tex`.
