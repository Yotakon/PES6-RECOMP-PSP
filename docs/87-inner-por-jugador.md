# Inner (manga interna) por jugador

- **Menú** (Android): en Editar jugador (pantalla `0x8F4EF08`, `pes6_edit_player()`) aparece el cajón
  de balones/estadios (misma pestaña, apertura con dedo o SELECT) con los apartados del jugador;
  hoy solo «Inner: Puesto / Sin inner». Nuevos apartados: otro valor `SEL_*` a partir de `SEL_INNER`.
- **Guardado**: `config/inner.txt` en la carpeta del juego (antes `inner.txt` en la raíz), un id de jugador por línea (`inner.[ch]`).
- **Dibujo**: en los cuerpos de PC, la piel del brazo (cats 3/31) y la muñeca (34/35) se cambian
  por las piezas 54 y 55 del P6M (`cuerpos_inner.zip`; sin ellas no se dibuja inner). Color: el más
  repetido de la textura de la camiseta en las mangas (4 bits por canal), sombreado con las
  arrugas de PES 2021 (`inner_shade.h`, 128x256, de `accessory_nrm`; luz fija).
- **Puño**: al cargar el cuerpo (`pes6_inner_prepare`) la pieza 55 se corta recta en |x| = 298 (el
  anillo más angosto de la muñeca), la piel desde ahí hasta la mano pasa a la categoría 56 y las
  piezas 54/55 reciben UV cilíndricas. Los P6M no cambian.
- Los cuerpos publicados (`pc-data`) aun no traen 54/55: `python3 tools/p6m/add_inner.py assets/bodies`.
- `pc-data` (20 dic) trae los huesos sin la paleta de PC y sale deforme: antes de `add_inner.py`, `python3 tools/p6m/fix_huesos.py assets/bodies`.


## Nota P6VK (26/12/2026)

- El puente P6VK (`render_bridge.c`, `body_from_captures`) aplica el split de piel/inner solo al
  nodo `0x65`; el nodo `0x68` mantiene 3/31/34/35 para que las mangas de la camiseta no
  desaparezcan. Detalle en docs/92.
