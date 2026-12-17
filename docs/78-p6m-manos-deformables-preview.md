# 78 — Manos deformables y guante de portero sobre cuerpo P6M (previa) (17/12/2026)

Herramienta nueva: `tools/ps2/pes6_hand_preview.py`. Monta la mano deformable o el guante de
portero de PES 6 (PSP `0_text.afs` entrada **5451**, equivalente PS2 6246) sobre un cuerpo P6M
LOD 0 importado de PS2 (por defecto `tmp/lod0_vis.p6m` / `body0996_orig.vif`).

## Formato leido de la entrada 5451

- 4 bloques `03 00 FF FF` (contenedor PSP con zlib), **1 hueso** (matriz identidad en +0x80),
  `vtype 0x1122`, **9 morphs** por bloque:
  - bloques 0/1 = mano derecha/izquierda (128/148 vertices base); bloques 2/3 = guante de
    portero derecho/izquierdo (69/74 vertices base).
  - Cabecera: `+0x44` vertices base, `+0x48` offset de posiciones base (3 x s16), `+0x4C`
    numero de morphs (9), `+0x50` tabla de pares `(cuenta, offset)`; cada entrada de morph es
    8 B `(dx, dy, dz, indice_base)`.
  - Trozos: `+0x08` offset de vertices (14 B = uv 2 x u16 con bias 0x8000, normal 3 B + pad,
    posicion 3 x s16), `+0x0C` offset de indices u16, `+0x10` numero de indices, comandos
    desde `+0x30`; **PRIM (0x04) tipo 4 = triangle strip** (winding alterno, degenerados
    omitidos) y RET (0x0B). La suma de cuentas PRIM coincide con el numero de indices.
- Escala y encaje: posicion local `/16` y matriz de reposo del hueso de mano de la tabla 1
  del cuerpo (`t1_18` para +x/derecha, `t1_17` para -x/izquierda).
  - Manos: bbox mundo x `-366.5..366.5`, y `576.0..616.0`, z `-27.8..21.6` (encaja con las
    manos rigidas del cuerpo PS2 x `±307..366`, y `576..616`).
  - Guantes: bbox mundo x `-379.2..379.2`, y `588.8..624.8`, z `-39.2..25.9` (encaja con el
    guante rigido del cuerpo PS2).
- Se eliminan del cuerpo las secciones de manos/guante rigidas (`node 0x65/0x7b`, cats
  `1,2,42,53`) antes de anadir las deformables; los vertices de mano se asignan al hueso
  `t1_17`/`t1_18` con peso 128 (en reposo skin=identidad) y normales recalculadas por area.

## Uso y resultados

```
python3 tools/ps2/pes6_hand_preview.py --body tmp/lod0_vis.p6m \
    --out-prefix tmp/preview_handtool --p6m-render tmp/p6m
```

- `preview_handtool_player.p6m`: **1 931 v / 1 600 tri** (cuerpo 1 250 + manos 350);
  `p6m validate --profile full` **PASS** (46 huesos, 20 secciones).
- `preview_handtool_gk.p6m`: **1 784 v / 1 518 tri** (cuerpo 1 250 + guante 268);
  `p6m validate --profile full` **PASS**.
- Previas 800x800 frontales (solidas) en `tmp/preview_handtool_player.png` y
  `tmp/preview_handtool_gk.png`, copiadas a
  `/storage/emulated/0/Download/preview_jugador_mano_deformable.png` y
  `/storage/emulated/0/Download/preview_portero_guante_deformable.png`: se ven las manos con
  dedos separados y, en el portero, el guante deformable mas grande, sin piezas rigidas
  superpuestas.
- Pendiente: integrar en `p6mbody.c`/runtime P6M la seleccion por defecto de manos deformables
  (y guante si es portero) y los 9 morphs (animacion de dedos); de momento la previa usa la
  malla base en reposo, sin pesos de morph.

## Textura de guante y puño (17/12)

- `pes6_hand_preview.py` acepta `--texture PNG` y `--mode tex`: la seccion de guante/mano usa
  material propio (mat 1, TEX 0) con las UV originales de la entrada 5451; el cuerpo sigue sin
  textura. Los bloques 2/3 y su **puño** (parte del propio guante 5451, UV y 0.125..0.984,
  v 0.016..0.984) usan la textura de guante; no se reinyecta el cat 53 rigido del cuerpo.
- Prueba con textura 64x128 de guante: se ve blanca la palma y el dorso con la pieza
  dorada/negra en la muñeca (lado del puño), lo que confirma que la UV encaja sin voltear.
  La textura se aplica a la seccion 5451; `p6m validate --profile full` PASS.
- Previas: `/storage/emulated/0/Download/preview_portero_guante_textura.png` (4 paneles:
  frente/espalda de cada guante) y `preview_portero_guante_textura_cuerpo.png` (cuerpo entero).
