# 83 — Cuerpos P6M de PES 6 PC (20/12/2026)

Los kits GDB de `mods/uni` son texturas de **PES 6 PC**; su plantilla UV no coincide
necesariamente con la de los cuerpos PS2/PSP. Para que el cuerpo use la misma
geometria/UV que esos kits se convierten los cuerpos de PES 6 PC (`0_text.afs`,
entradas `996..1144` = modelos 0..148) a P6M nativo.

## Formato del cuerpo PC (`20050420`)

Cada entrada es un contenedor zlib con 5 partes (`20050420`): LOD 0..4; se toma la
parte 0 (LOD 0). Cabecera de 18 `u32`:

- `bone_off`, `material_off`, `material_id_off`, `vertex_off`, `index_off`,
  `command_off`, `shape_off`, `bounds_off`, `visibility_meta` (`+0x24` = `highest_gate`).
- **Huesos** (`bone_off`): 19 registros de 24 B: 3 floats de Euler + 3 floats de posicion
  (transformada de bind inversa) y tabla de padres `int16`; los 19 padres coinciden con
  `t1_00..t1_18` del P6M PS2.
- **Materiales** (`material_off`): 7 registros de estado de 24 B; **IDs de material**
  (`material_id_off`): 10 `u16` que son los nodos del cuerpo (`0x65`, `0x68`, `0x6a`,
  `0x6e`, `0x70`, `0x71`, `0x79`, `0x7b`, `0x7c`, `0x41a`).
- **Partes de vertices** (`vertex_off`): tabla de offsets; cada parte: `u16 vc`,
  `u8 stride`, `u8 usage`, `u32 shape_key`, y `vc` vertices. En los 149 cuerpos PES 6 PC
  solo hay strides **36** (hueso unico repetido en 4 B, normal en +16, UV en +28) y
  **40** (pesos 4 B en +12, huesos 4 B en +16, normal en +20, UV en +32); residuos:
  4965 partes de 40 y 777 de 36, huesos usados 0..18. Las normales PC son `float32×3`
  sin normalizar (casi todas ~8.0; algunas 8.1177; hay ceros en piezas sin geometria,
  p. ej. entradas 1040, 1096-1099 y 1116-1118); los pesos son bytes que suman 255.
- **Indices** (`index_off`): `u16 count` + `count` `u16` (en 996: 7521).
- **Comandos** (`command_off`): opcodes de 1 byte que fijan estado/material/parte/puerta
  (`0x01` estado, `0x02` material, `0x04` parte, `0x0a` puerta de visibilidad, `0x03`
  paleta de huesos...) y dibujan tiras/listas/abanicos (`0x07`/`0x08`/`0x09`). En los
  149 cuerpos PES 6 PC: 11044 tiras y 14 listas, puertas 0..54 (sin 1).

## Conversion a P6M (`tools/ps2/bodies_p6m_pc.py`)

```bash
python3 tools/ps2/bodies_p6m_pc.py '/storage/emulated/0/PES6 PC/dat/0_text.afs' DIR \
        --template /storage/emulated/0/PES6Recomp/assets/bodies/body0996.p6m
```

- Toma la parte 0 (LOD 0) de cada entrada `996..1144` y escribe `bodyNNNN.p6m` FULL.
- **Posicion** `(x, y, z_pc) -> (x, y, -z_pc)` (mismo espacio de reposo que los P6M PS2).
- **Normal** cruda: vector `float32` PC normalizado por su longitud y llevado a ejes P6M
  como `(-nx, -ny, +nz) / |n|` (direccion exacta; el factor ~8 del PC es solo escala). Si la
  normal cruda es cero, se calcula de los triangulos incidentes con la suma de sus areas
  (`cross` de aristas) normalizada, y se invierte para la convencion P6M (normal interior,
  opuesta al cross exterior). No se rellena con ningun vector fijo. Los triangulos de area
  exactamente nula (partes placeholder colapsadas de 1116/1117/1118) se descartan: no tienen
  area ni normal definible.
- **UV** `(u, v)` tal cual salen del PC (coinciden con las del P6M PS2 al emparejar
  vertices).
- **Triangulos**: tira PC con paridad de la comunidad (`(b,a,c)` en indices impares) y
  listas/abanicos; se invierte el winding para dejar la convencion P6M PS2
  (`cross(v1-v0, v2-v0)·normal < 0`).
- **Pesos**: se combinan huesos repetidos y se normalizan a 4 bytes que suman 128
  (el runtime ademas renormaliza si hace falta).
- **Visibilidad**: la puerta PC se traduce a la categoria PS2/PSP que ya usa
  `p6mbody.c` (`GATE_TO_CAT`, medida emparejando los grupos de los 149 cuerpos PC con
  las secciones de los 149 PS2 por nodo + triangulos + caja, y desambiguando gemelos
  por posicion/UV). La numeracion PC no coincide con la PS2: p. ej. puerta 0->0,
  2->1, 3->42, 4->31, 5->33, 32->3, 33->32, 43->2, 54->53.
- **Paleta de huesos PC (`0x03`)**: cada cuerpo trae un unico comando `0x03` con
  `u8 count=19` en `+2` y 19 bytes de paleta en `+3..+21` (relleno a 4 B); los
  149 cuerpos tienen una permutacion valida de `0..18` (21 permutaciones
  distintas entre modelos). Remapea el indice crudo de hueso de cada vertice
  PC al registro de la tabla de huesos PC. Ignorarla ligaba las manos a
  pierna/pie (p. ej. mano derecha cruda 5 -> registro 18).
- **Registros de hueso PC -> t1 de la plantilla**: de cada registro de 24 B se
  decodifica la inversa del bind `R = Rz(ez)*Ry(ey)*Rx(ex)`, `t = pos`, se
  calcula el reposo `-R^T*t` y se pasa a coordenadas P6M `(x, y, -z)` (la misma
  conversion que la malla). El orden PC tiene los lados izquierdo/derecho
  invertidos respecto a la plantilla P6M: se empareja cada registro con el hueso
  `t1` de igual reposo y se desempata por la jerarquia padre/hijo. El mapeo
  resultante en los cuerpos normales es el intercambio de pares laterales
  `(2,3)(4,5)(7,8)(9,10)(12,13)(14,15)(17,18)` (p. ej. registro PC 18 = mano
  derecha -> `t1_17`; registro 17 = izquierda -> `t1_18`). En los cuerpos
  especiales `1116..1118` (reposo escalado/desplazado) se usa el mismo criterio
  por signo de x y jerarquia, que produce el mismo mapeo unico.
- **SKEL**: se copian los 19 huesos `t1_00..t1_18` del P6M de plantilla (PS2 o PC); los
  padres PC deben coincidir con los de la plantilla.

## Pruebas y estado en dispositivo

- Generados **149/149** P6M desde `/storage/emulated/0/PES6 PC/dat/0_text.afs` (LOD 0)
  en `tmp/bodies_p6m_pc/`; `body0996.p6m` PC: 3614 v / 3700 tri / 75 secciones / 19 huesos
  / 223 440 B (frente a 3820 v / 3833 tri / 72 secciones / 46 huesos del PS2).
- Corregidas las manos: `body0996.p6m` pasa de tener las secciones `0x65` cat 42/2 (x
  negativo/positivo) ligadas a `t1_05`/`t1_13` (pierna/pie) a `t1_17`/`t1_18`; los 149
  cuerpos comprueban cat 42 -> `t1_17` y cat 2 -> `t1_18`.
- `p6m validate --profile full` sobre los 149: **PASS 149/149**; `p6mbody_test` sobre los
  149: **PASS 149/149**, error maximo `0.000008`.
- **Actualizados en el dispositivo (20/12/2026, 19:54):** a peticion del usuario se
  copiaron los 149 `body0996..1144.p6m` corregidos de `tmp/bodies_p6m_pc/` a
  `/storage/emulated/0/PES6Recomp/assets/bodies/`; verificacion md5 149/149 identica y
  `p6mbody_test` PASS (`body0996.p6m`, error max 0.000008). Sustituyen a los 149 PC
  antiguos de las 08:33 (paleta de huesos/huesos laterales sin remapear; causaban
  poligonos gigantes en partido). El APK no cambia: `p6mbody.c` carga cualquier P6M con
  `t1_00..t1_18`.
- Pendiente: prueba visual en partido con Arsenal/Chelsea (`mods/uni` PC) para confirmar
  que el kit PC encaja sobre el cuerpo PC.

## Reinstalacion en el dispositivo (26/12/2026)

- `assets/bodies` estaba vacio en `/storage/emulated/0/PES6Recomp`. Se copiaron los 149
  `body0996..1144.p6m` PC corregidos de `tmp/bodies_p6m_pc/` (SHA-1 coincide con los
  `bien` de `huesos_pc.json`) y se ejecuto `add_inner.py` sobre el destino: 146/149 con
  piezas 54/55 (1116/1117/1118 no tienen brazos), `body0996` queda en 3764 v / 77
  secciones. `p6m validate --profile full`: 149/149 PASS. Se dejo intacto `mods/bodies`
  (copia antigua) y `inner.txt` (jugador 195).

## Paquete `bodies.tar.gz` de `pc-data` (28/12/2026)

- El paquete publicado (20/12) es la version vieja: indices de hueso sin la paleta de PC
  (149/149 con el SHA-1 `mal` de `huesos_pc.json`). En partido deforma brazos y piernas.
- Correccion, en este orden, sobre una copia: `fix_huesos.py`, `add_inner.py`,
  `espejo_x.py` (en `tools/p6m/`). Comprobado en partido (GE software y P6VK).
- Pendiente: reemplazar el asset de la release (la usa el workflow Emulador).
