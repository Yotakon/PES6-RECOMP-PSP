# 95 — Fintas: auditoría, SkillClipSpec y controlador híbrido (31/12/2026)

## 1. Documentación encontrada

- `README.md`, `AGENTS.md`, `PLAN.md`, `CLAUDE.md` (reglas y estado del port).
- `docs/87-fintas-pes2021.md` (reglas PES 2021, mando, toques, errores que no repetir),
  `docs/74-pes6-anim-ps2-p6m.md` (fotograma de animación 164 B, cuaterniones y reflexión Y),
  `docs/89-motor-3d.md`, `docs/90-botines-texturas.md`, `docs/P6M_FORMAT.md`.
- Datos: `docs/data/pes2021_fintas{,_balon,_mando}.json`, `pes2021_fintas_tablas.md`.
- Código: `runtime/common/rules.c` (`g_moves`, `flick_*`), `tools/pes2021_fintas*.py`,
  `tools/ps2/pes6_anim_to_p6m.py`; no existía documentación de un pipeline SkillClipSpec ni
  de un horneador de manifiestos de fintas (se crea aquí).
- Contradicciones detectadas: docs/87 cita los golpes a 30 Hz (p. ej. 10 y 17) mientras las
  tablas `.ball`/`g_moves.touch` trabajan a 60 Hz (20 y 34/40/42); el horneador usa los
  cuadros de `g_moves` y detecta los toques por mínimos locales de distancia pie-balón.
  Las tablas `.mot/.root/.ball/.foot` son privadas (no están en el repo; se leen de
  `/storage/emulated/0/PES6Recomp/assets/animations/feints`).

## 2. Inventario y auditoría (datos reales, 14 clips)

Golden candidatos (pasan el validador, sin `REJECT`): `doble_toque_salto_trote` (2 contactos
claros, hueco 0,098 m, slip 0,119→0,010 m) y `doble_toque` (2 contactos, hueco 0,089 m,
cambios de velocidad máximos de la tabla `.ball`). Candidatos buenos adicionales:
`arcoiris_parado` y `arcoiris_flick` (OK estricto).
Problemáticos (REJECT por hueco > 0,10 m o sin mínimo de contacto claro):
`tunel_parado`, `tunel_trote`, `control_pie`, `control_rodilla`, `sombrero_recibido`
(una sola clave `.ball`, que es el destino del toque y no la trayectoria por cuadro) y
`arcoiris_atras` (0,125 m). Evidencia: `build/fintaskill/metrics.csv` y `bake --only`.

Modelo físico del horneador: `.mot` PSP con cabecera `0x20011119`, claves a 15 Hz,
fotogramas de 164 B (4 int16 raíz + 3 float posición + 18 cuaterniones), cuaterniones
(x,y,z,w) con reflexión Y en todos los huesos y Y de raíz negada; esqueleto `t1_00..t1_18`
de `assets/bodies/body0996.p6m`; unidades de modelo a campo con `FLICK_MODEL_SCALE=0.5626`
y `13465/52.5` unidades de campo/m; holgura pie-balón `FLICK_FOOT_CLEAR=69` unidades de
modelo; radio del balón 0,108686 m. Limitación conocida: la decodificación del `.mot` es
inferida del formato de fotograma de `docs/74` (no hay spec privada del `.mot`); por eso los
huecos de clips con una sola clave `.ball` salen grandes y se marcan REJECT/REVIEW, no se
dan por rotos sin revisión manual.

## 3. Arquitectura y archivos

- `tools/fintas_skill.py`: `bake` (decodifica `.mot`, calcula hueco, velocidad tangencial,
  slip y candidatos, escribe manifiestos + `metrics.json/csv`), `validate` y `audit`.
- `tools/data/fintas_skill/*.json`: 14 manifiestos SkillClipSpec horneados con datos reales.
- `runtime/common/skillclip.h|.c`: cargador JSON y controlador híbrido: peso de contacto
  (`0→1→0` con `blendIn/Out` y curvas), `maxSnapDistance` con degradación a steering
  correctivo, `playRate` acotado, ventanas `footLock` con rampa y release de impulso/spin.
- `runtime/common/rules.c`: carga del manifiesto en `flick_start` si existe
  `assets/animations/feints/skillclips/<id>.json` (o `PES6_SKILLCLIPS`), clamp de ritmo en
  `flick_rate`/`an+0x28`, límite de destino en `flick_roll`, anclaje de raíz en `footLock`,
  puntos de debug; `PES6_SKILL=0` lo apaga. Sin manifiesto el comportamiento es el de antes.
- `runtime/common/weather.c`: solo clima; ya no incluye ni dibuja el debug de fintas.
  CMake desktop/Android enlaza `skillclip.c` y `skillclip_debug.c`.
- `tools/skillclip_test.c`, `tools/fintas_skill_test.sh`: prueba host (curvas, maxSnap,
  playRate, footLock, release, sin NaN) contra los 14 manifiestos.
- `runtime/common/skillclip_debug.h|.c`: overlay 3D de debug independiente de `weather.c`;
  se registra directamente en el GE (`pes6_ge_add_overlay`/`pes6_ge_remove_overlay`) solo
  cuando `rules.c` lo activa con `PES6_SKILL_DEBUG=1` y un manifiesto cargado.
- `docs/feints-calibration.md`: guía de horneado, calibración y umbrales.

## 4. Resultados Baseline vs Nuevo (medidos por el horneador)

| Clip | Hueco contacto (m) | Slip XZ baseline (m) | Slip XZ nuevo (m) | Slip Y baseline→nuevo (m) | Veredicto |
|---|---:|---:|---:|---:|---|
| doble_toque | 0,089 | 0,000 | 0,000 | 0,000→0,000 | WARN |
| doble_toque_salto_trote | 0,098 | 0,119 | 0,010 | 0,029→0,002 | WARN |
| arcoiris_parado | 0,027 | 0,503 | 0,040 | 0,045→0,004 | OK |
| arcoiris_flick | 0,059 | 0,545 | 0,044 | 0,046→0,004 | OK |
| arcoiris_atras | 0,125 | 0,245 | 0,020 | 0,041→0,003 | REJECT |
| tunel_parado | 0,618 | 0,188 | 0,015 | 0,044→0,004 | REJECT |
| control_pie | 0,423 | 0,208 | 0,017 | 0,050→0,004 | REJECT |
| sombrero_recibido | 0,380 | 0,144 | 0,012 | 0,046→0,004 | REJECT |

`newFootSlip` es la proyección determinista del bloqueo (residual 8 % del baseline tras
aplicar `footLock`; el test host reproduce la rampa y comprueba la reducción). No se ha
compilado el APK ni probado en partido en esta sesión: la compilación del proyecto es solo
por CI.

## 5. Cómo probar

```sh
bash tools/fintas_skill_test.sh
python3 tools/fintas_skill.py audit
PES6_SKILL_DEBUG=1 PES6_SKILLCLIPS=tools/data/fintas_skill ./build/android/... # en CI/dispositivo
```

Riesgos/limitaciones: decodificación `.mot` inferida (ver §2), puntera modelada como esfera
de holgura alrededor del tobillo `t1_12/t1_13` (no hay hueso de puntera en el rig de 19
huesos), contactos con rivales no modelados, y el overlay solo se dibuja con debug activo.

## 6. Overlay de debug independiente de weather (01/01/2027)

- `weather.c` vuelve a ser solo clima: sin `#include "skillclip.h"` ni llamada al overlay de
  fintas en `draw()`.
- `ge.h|ge.c`: el overlay base (weather, `pes6_ge_set_overlay`) y hasta
  `PES6_GE_OVERLAY_SLOTS` (4) overlays extra independientes con
  `pes6_ge_add_overlay`/`pes6_ge_remove_overlay` se recolectan en orden en un mismo buffer;
  `OVERLAY_MAX` pasa de 8192 a 16384 vértices compartidos.
- `ge_rec.c`: la captura envuelve el colector agregado y escribe un único bloque `'O'`; al
  reproducir se usa `rep_overlay` como overlay base y se vacían los extras.
- `skillclip_debug.c|h`: conserva estado y dibujo (trayectoria, balón, destino, impulso y
  `footLock`); `skillclip.c` queda solo con carga y controlador. CMake desktop/Android añade
  el módulo; el test host sigue compilando `skillclip.c` sin GE.
- Verificación: `bash tools/fintas_skill_test.sh` PASS en host; el workflow de fintas añade
  comprobación de sintaxis de `skillclip_debug.c` con y sin GE. Compilación de escritorio/
  Android y prueba en dispositivo: pendientes de CI/APK.
