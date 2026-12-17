# 74 — Animaciones de PES 6 PS2 (`0_text.afs`) → P6M ANIM completas (17/12/2026)

Herramienta nueva: `tools/ps2/pes6_anim_to_p6m.py`. Importa los clips de animación de
PES 6 PS2 a un cuerpo `.p6m` con su esqueleto PS2 (`SKEL` t1_00..t1_18), conservando
**todos los fotogramas y la duración original** (sin pasar a 15 Hz, sin recortar claves).

## Formato PS2 usado (según PES-PSP `kitserver11/docs/pes6_animaciones_ps2.md`)

- Las animaciones están en `0_text.afs` en hojas de contenedores `0x600/0x10600/0x10000`
  (cifrado/sal v5/v6 y zlib); cada hoja trae `offsetToAnim` (u16 en `+24`) hacia el bloque
  `0x20011119` (PES 6). `pes6_anim_to_p6m.py scan` recorre el AFS y lista entrada, hoja,
  fotogramas, duración y fps.
- Bloque `0x20011119`: `flags` en `+4` (tipo `(flags>>28)&15` = 2, comprimido bit 1,
  loop bit 0), `max_time` float en `+8`, offset a la tabla de claves en `+16`.
  La tabla es `u32 N` (en `ao+kf`) seguida de `N` pares `(tiempo f32, desplazamiento u32)`;
  los fotogramas de 164 B van inmediatamente antes: `ao+kf - 164*N`.
- Fotograma (164 B): **4 int16 cuaternión de raíz** + **3 float32 posición de raíz** +
  **18 cuaterniones int16** (huesos 1..18, locales absolutos). En la animación PS2 la Y de
  la posición de raíz está negada respecto al modelo; la raíz también necesita la
  reflexión en Y de su cuaternión (`(-x, y, -z, w)`) porque su mundo usa Y invertida
  respecto al modelo P6M; los hijos ya están en locales que coinciden con el `SKEL`.
- Sólo se soportan las hojas PES6 `variant=pes6`, `transform_type=2`, `stride=164`
  (las 3 367 animaciones de cuerpo del AFS real; los bloques `pes4` tipo 1 se listan pero
  `add` los rechaza con error claro).

## Conversión a P6M ANIM

- `decode_anim()` emite 20 canales por clip: hueso 0 `path=0` traslación (`(x,-y,z)` de la
  raíz) y huesos 0..18 `path=1` rotación (cuaterniones unitarios; raíz con reflexión Y).
  Cada canal lleva **N claves** con tiempos `0 .. max_time` (`paso = max_time/(N-1)`,
  1/30 s en los cuerpos: 364 fotogramas = 12.10 s). No se muestrea, promedia ni omite
  ningún fotograma.
- `add CUERPO.p6m 0_text.afs SALIDA.p6m --entry 66[,67...] [--child N] [--name NOMBRE]`:
  lee el P6M con `p6m_lib`, exige ≥19 huesos, añade/reemplaza los clips en `ANIM`
  (`ps2_e<entrada>_<hoja>` por defecto), marca perfil `FULL`, escribe con `write_p6m`
  (CRC/alineación/relectura) y verifica tras releer que cada canal conserva N claves.
  `--keep-y` deja la Y y la raíz sin convertir (sólo diagnóstico).

## Pruebas reales

- `scan ps2_0_text.afs --entry 66`: `entrada 66 hoja 0 pes6 tipo=2 364 fotogramas 12.10 s
  30.00 fps huesos=19`.
- `add body_anim` sobre `body0996_orig_full.p6m` (`--entry 66 --name run_e66`):
  `P6M ANIM: run_e66 364 fotogramas COMPLETOS 12.100 s canales=20`; archivo 376 KB;
  `p6m validate --profile full` **PASS** (3 820 v / 3 833 tri / 46 huesos / 1 animación).
- `p6mbody` con el P6M animado: 46 huesos, 1 animación, 15 lotes; la matriz de hueso cambia
  entre `t=0` y `t=6` (`diff=23.1`, raíz `(-54.8, 5.3, 82.3)` → `(-51.0, 4.9, 79.4)` en
  el espacio de skin), y `p6m render --anim 0` dibuja fotogramas distintos.
- El modelo rest (sin anim) sigue validando PASS y renderizando igual; los canales
  coinciden con los huesos t1_00..t1_18 del `SKEL` PS2 (`body0996_orig_full`).

## Pendiente

- Mapear entrada/hoja de animación PS2 a la acción del juego (id de clip que pide cada
  escena/estado) y enganchar la selección al runtime de partido; de momento el visor y
  `p6mbody` pueden reproducir cualquier clip embebido por índice/tiempo.
- Confirmar en dispositivo que el pivote/orientación de raíz (reflexión Y) y la escala del
  cuerpo coinciden con el GE del juego (`TODO: VERIFICAR`).
