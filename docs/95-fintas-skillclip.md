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
- Contradicción 30/60 Hz resuelta (01/01/2027): los datos crudos de PES 2021
  (`docs/data/pes2021_fintas_balon.json`: `cuadro`, `cuadros`, `blend_start`) están a 30 Hz;
  el runtime (`g_moves`: `last`, `exit`, `contact`, `touch`, `blend`), las tablas privadas
  `.root/.ball/.foot` y los manifiestos SkillClipSpec están a 60 Hz (factor 2). Las claves
  `.mot` van a 30 Hz en segundos (`motionFps=30`; densas, desde el 01/01/2027). docs/87 queda etiquetado por unidad y con
  el título corregido a `# 87`; el horneador usa los cuadros de `g_moves` (60 Hz) y detecta
  los toques por mínimos locales de distancia pie-balón.
  Las tablas `.mot/.root/.ball/.foot` son privadas (no están en el repo; se leen de
  `/storage/emulated/0/PES6Recomp/assets/animations/feints`).

## 2. Inventario y auditoría (datos reales, 14 clips)

Golden (familia arcoiris, sin `REJECT`): `arcoiris` (2 contactos, hueco 0,076 m),
`arcoiris_parado` (2 contactos, hueco 0,099 m) y `arcoiris_flick` (3 contactos, hueco
0,093 m). Los tres quedan en WARN por el hueco de la malla real de bota P6M, no por
decodificación. Problemáticos con `REJECT` por hueco > 0,10 m: `doble_toque` (0,106 m),
`arcoiris_atras` (0,108 m), `tunel_parado`, `tunel_trote`, `control_pie`,
`control_rodilla` y `sombrero_recibido`; estos cinco últimos tienen una sola clave `.ball`
(el destino del toque, no la trayectoria por cuadro). Evidencia: `build/fintaskill/metrics.csv`
y `python3 tools/fintas_skill.py audit`.

Formato `.mot` verificado y estricto: descriptor PES 6 PS2 tipo 2, u32 en `+0x18` con el
offset del bloque, magia `0x20011119` en el bloque, `flags=0x20000002`, `max_time` f32 en
`+8`, offset de la tabla en `+0x10`; claves contiguas de 164 B desde el bloque `+0x1C`
(4 int16 raíz + 3 f32 posición + 18 cuaterniones int16), tabla `u32 N` + N pares
`(tiempo f32, offset u32)`: la entrada `j` da el tiempo de la clave `j+1`, la clave 0 está
en `t=0` y la última entrada es el centinela `0.0`. El horneador valida magia, flags,
contigüidad, offsets, tiempos crecientes, `max_time == última clave` y centinela; si algo
no cuadra lanza error y no hornea. Base: formato leído en `PES6Patcher/research/Pes6Research/
AnimCommand.cs` y comprobado contra `0_text.afs` de PES 6 PS2 y los 14 `.mot` privados.
Cuaterniones (x,y,z,w) con reflexión Y en todos los huesos y Y de raíz negada; esqueleto
`t1_00..t1_18` de `assets/bodies/body0996.p6m`; unidades de modelo a campo con
`FLICK_MODEL_SCALE=0.5626` y `13465/52.5` unidades de campo/m; radio del balón 0,108686 m.
La puntera ya no se sustituye por una esfera en el tobillo: el horneador lee del P6M los
triángulos de bota rígidos a `t1_12`/`t1_13` (peso 128, un único hueso), los posa con el
cuaternión global del pie y calcula la distancia exacta punto-triángulo a la superficie del
balón (algoritmo de Ericson), restando el radio del balón.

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
- `runtime/common/weather.c`: solo clima; **nunca** se usa para fintas (ni overlay ni captura de pies).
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
| arcoiris | 0,076 | 0,000 | 0,000 | 0,000→0,000 | WARN |
| arcoiris_parado | 0,099 | 0,379 | 0,030 | 0,045→0,004 | WARN |
| arcoiris_flick | 0,093 | 0,512 | 0,041 | 0,046→0,004 | WARN |
| doble_toque | 0,106 | 0,000 | 0,000 | 0,000→0,000 | REJECT |
| doble_toque_basico | 0,099 | 0,667 | 0,053 | 0,042→0,003 | WARN |
| doble_toque_parado | 0,045 | 0,133 | 0,011 | 0,021→0,002 | OK |
| doble_toque_salto | 0,017 | 0,792 | 0,063 | 0,028→0,002 | WARN |
| doble_toque_salto_trote | 0,098 | 0,115 | 0,009 | 0,029→0,002 | WARN |
| arcoiris_atras | 0,108 | 0,231 | 0,018 | 0,041→0,003 | REJECT |
| tunel_parado | 0,573 | 0,373 | 0,030 | 0,026→0,002 | REJECT |
| tunel_trote | 0,488 | 0,000 | 0,000 | 0,000→0,000 | REJECT |
| control_pie | 0,415 | 0,241 | 0,019 | 0,052→0,004 | REJECT |
| control_rodilla | 0,266 | 0,380 | 0,030 | 0,043→0,004 | REJECT |
| sombrero_recibido | 0,382 | 0,111 | 0,009 | 0,046→0,004 | REJECT |

Estas métricas son con la tabla de tiempos corregida (clave 0 en t=0 y última clave
incluida) y la malla real de bota; sustituyen a las anteriores, que usaban la tabla
desplazada una clave y una holgura esférica de tobillo.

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

Riesgos/limitaciones: ya no hay decodificación `.mot` inferida (formato PES 6 PS2 tipo 2
verificado y validado) ni puntera esférica (malla real de bota P6M, distancia exacta
punto-triángulo); siguen sin modelarse los contactos con rivales en el horneador y falta la
prueba en dispositivo Android (el overlay solo se dibuja con debug activo).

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

## 7. Auditoría reproducible del pipeline de fintas (01/01/2027)

- `python3 tools/fintas_skill.py audit` con los clips privados en
  `/storage/emulated/0/PES6Recomp/assets/animations/feints` y
  `body0996.p6m` reproduce la tabla de §4; `bake` a un directorio temporal genera los 14
  manifiestos byte a byte idénticos a `tools/data/fintas_skill/*.json`.
- `validate --thresholds`: golden sin `REJECT` (`arcoiris` WARN 0,076 m, `arcoiris_parado`
  WARN 0,099 m, `arcoiris_flick` WARN 0,093 m); `OK` solo `doble_toque_parado` (0,045 m,
  slip XZ 0,133→0,011 m); `REJECT` en `arcoiris_atras`, `doble_toque`, `tunel_*`,
  `control_*` y `sombrero_recibido`.
- Hallazgo de auditoría: `analyze_clip()` fijaba `exitVelocityError = 0.02` si había un
  `exit_touch` con velocidad de pie > 0,1 m/s (constante, no comparaba nada);
  `newFootSlipXZ/Y` es la proyección determinista `baseline * 0.08`, no una medición del
  runtime. Corregido el baker: `exitVelocityError` compara ahora `|impulso|` contra
  `footSpeed` del contacto de salida (`0.0000–0.0008` en los 14 clips) y `validate` lo
  recalcula también desde `contacts[]`. Los 14 manifiestos solo cambian en esa métrica.

## 8. Cierre de huecos de la auditoría (01/01/2027)

- `runtime/common/skillclip.c`: `skillclip_limit_target()` rechaza entradas no finitas y
  devuelve peso 0 sin tocar el destino fuera de la ventana (sin residual de snap al salir).
- Auditoría `exit_touch`/`flick_blend_to`: el runtime no deriva velocidad del pie por frame
  para SkillClipSpec; `skillclip_release()` usa el `impulse`/`spin` horneados (acotados por
  `weight` 0..1), así que un frame drop o cambio de `playRate` no genera spikes. El ritmo se
  acota con `skillclip_clamp_play_rate` (`0.85–1.15`); `flick_clip_speed()` usa `fmaxf(1.0f,
  …)` y `flick_root()` acota el índice de frame. `g_flick.foot_vx/vz` son campos heredados
  sin uso. El baker calcula la velocidad del pie a 60 Hz fijos por diferencia central.
- `tools/skillclip_test.c`: añade ausencia de NaN/Inf, cota de Δp y Δv por tick simulando el
  acoplamiento a 60 Hz con `minPlayRate`/`1.0`/`maxPlayRate`, degradación a steering cuando
  `dist > maxSnapDistance`, destino intacto tras la última ventana, `impulse`/`spin` acotados
  y simulación de `footLock` con residual XZ medido (reduce siempre respecto al baseline).
- `tools/fintas_skill_test.sh`: imprime la tabla comparativa
  `baselineFootSlipXZ/Y -> newFootSlipXZ/Y` (y `exitVelocityError`) de los 14 manifiestos y
  falla si empeora o no es finita; `.github/workflows/fintas-skill.yml` ya ejecuta este script.

## 9. Esquema SkillClipSpec validado (01/01/2027)

- Formato JSON por clip en `tools/data/fintas_skill/<id>.json` (14 manifiestos) y cargador en
  `runtime/common/skillclip.c|h`. Campos obligatorios: `id`, `duration`, `fps`, `rootMotionMode`
  (`baked_hybrid|clip_driven|code_assisted`), `contacts[]` (`time`, `foot` L/R, `bone`
  `t1_12`/`t1_13`, `type` `approach|feint_touch|exit_touch`, `impulse[3]`, `spin`,
  `radiusOffset`), `ballConstraint` (`blendIn`, `blendOut`, `maxSnapDistance`,
  `positionalWeightCurve`, `rotationalWeightCurve`, `preserveSpin`), `footLocks[]` (`foot`,
  `startTime`, `endTime`, `lockXZ`, `lockY`, `maxAllowedSlip`) y `speedCompensation`
  (`minPlayRate`, `maxPlayRate`, `blendTime`). Extras horneados: `motionFps` (30), `source`, `contactSource`,
  `metrics`, `footSpeed`/`frame`/`gapSource` y `footLocksDebug`; `contactSource` (`pes2021_hit_data`
u `offline_mot_rig`) indica si los contactos vienen del sidecar `.hit`.
- `tools/fintas_skill.py validate` valida ahora el esquema completo: tipos, finitud, contactos
  en orden y coherencia pie-hueso, curvas en [0,1], ventanas de `footLocks`, rangos de
  `speedCompensation`/`ballConstraint` y coherencia de `exitVelocityError`; los 14
  manifiestos pasan el esquema (los `REJECT` restantes son de métricas, no de formato).

## 10. Baker y validador: reporte por cuadro y flags (01/01/2027)

- `tools/fintas_skill.py bake` escribe en `--report`: `metrics.json/csv` (una fila por clip con
  veredicto, metricas y `flags` con los avisos/rechazos concretos), `manifests_all.json` y
  `frames.csv` por cuadro a 60 Hz (`gapR_m/gapL_m` distancia minima superficie bota-balon con
  radio de balon 0,108686 m, `footSpeed*`, `tangSpeed*` componente tangencial del hueso del
  pie respecto al balon, `stance*` y `slipXZ_*`/`slipY_*` del pie de apoyo).
- `validate --report DIR` escribe `validate.json/csv` (path, id, verdict, flags); antes
  aceptaba `--report` pero no lo usaba. `tools/fintas_skill_test.sh` comprueba ambos reportes,
  `frames.csv` en el rehorneado privado y que los manifiestos re-horneados no cambian.
- Los 14 manifiestos versionados no cambian con el nuevo reporte (solo se anaden salidas de
  diagnostico); `bash tools/fintas_skill_test.sh` PASS.

## 11. Controlador híbrido: acoplamiento ponderado y release acotado (01/01/2027)

- `skillclip_limit_target()` aplica el peso de contacto `0->1->0` (`blendIn`/`blendOut` y curva
  posicional) escalando la correccion del destino; si el destino supera `maxSnapDistance` se
  limita a esa distancia y se marca `steered=1` (steering correctivo), y fuera de la ventana
  devuelve peso 0 sin tocar `tx/tz` (sin residual de snap). `flick_roll()` en `rules.c` usa ya
  ese destino ponderado en el primer toque de la croqueta.
- `skillclip_release()` solo entrega impulso/spin al cruzar `exit_touch` (ventana
  `+/-blendOut`); en el toque coincide con el manifiesto y fuera devuelve 0 (antes devolvia el
  impulso mas cercano en cualquier instante). En el juego real el toque final sigue usando las
  formulas nativas de PES 2021 (`flick_last_touch`/`flick_dt_touch`/`flick_send`/`flick_spin`),
  con el mismo giro de 2 vueltas/s que el manifiesto (`12.566 rad/s`); el release del manifiesto
  se usa en el overlay de debug y en las pruebas.
- Fases en runtime: aproximacion por el clip/raiz y `flick_roll` sin teletransportar el balon;
  ventana de contacto con peso, `maxSnapDistance` y `footLock` (anclaje de raiz en
  `feint_state_hook`); salida con `flick_blend_to(FLICK_RUN_MOTION, 8)` hacia la locomocion base
  y `playRate` acotado en `flick_rate()` y `an+0x28` (`0.85-1.15`).
- Pruebas anadidas en `tools/skillclip_test.c`: el borde de ventana escala el destino por el
  peso, release exacto en `exit_touch` y release nulo fuera de su ventana. `bash
  tools/fintas_skill_test.sh` PASS (14 manifiestos, 0 fallos; manifiestos sin cambios).

## 12. Debug visual y cierre de regresion (01/01/2027)

- Overlay `skillclip_debug.c` (solo con `PES6_SKILL_DEBUG=1` y manifiesto activo): trayectoria
  esperada y destino (amarillo), balon real (verde), vector de impulso cian que solo aparece en
  la ventana de `exit_touch` (release acotado), y marca de `footLock` dibujada solo con lock
  activo: verde si el residual de raiz queda dentro de `maxAllowedSlip`, rojo si lo supera
  (antes el rojo indicaba simplemente ausencia de lock).
- `rules.c` guarda el residual de raiz antes de aplicar el anclaje (`g_skill_slip`) para el
  color de la marca; `tools/fintas_skill_test.sh` comprueba tambien la sintaxis de
  `skillclip_debug.c` con y sin GE, que cubre NaN/Inf, Δp/Δv, `maxSnapDistance`, peso de
  ventana, release en `exit_touch` y reduccion de footSlip. `bash tools/fintas_skill_test.sh`
  PASS (14 manifiestos, 0 fallos) y `gcc -fsyntax-only` OK en ambos modos.
- Guia `docs/feints-calibration.md` actualizada (horneado, ajuste de campos, umbrales y debug).
  Pendiente de dispositivo/APK (CI); el overlay y las pruebas estaticas no requieren cambios
  en los manifiestos versionados.

## 13. Corrección del footLock tras la prueba alfa (01/01/2027)

- El anclaje anterior en `rules.c` sustituía la posición de raíz por el ancla durante la
  ventana `footLock` y al salir volvía a la trayectoria del clip: el jugador se congelaba y
  saltaba a la salida (visible como transporte/patinaje y contactos perdidos en todos los
  clips; solo el sombrero atrás disimulaba parte por su vuelo). El `footLock` no usaba la
  pose del tobillo.
- Ahora se lee el tobillo dibujado (`flick_ankles`/`pes6_chara_feet`: `t1_12` R, `t1_13` L),
  se fija su ancla mundial al abrir cada ventana y se corrige la raíz por realimentación
  (error del cuadro anterior * peso de rampa, tope 0,25 m/cuadro). El desplazamiento
  acumulado (`g_skill_off_x/z`) se mantiene al cerrar la ventana, así la raíz continúa
  continua; sin pose de tobillos no se aplica anclaje. Con `PES6_SKILL_DEBUG=1` se registra
  `[skill] footLock R/L inicio|fin` y la marca de color usa el residual real frente a
  `maxAllowedSlip`. El overlay deja de dibujar el destino antiguo (0,0) en clips `lift`.
- `bash tools/fintas_skill_test.sh` PASS (14 manifiestos, 0 fallos; sin cambios en manifiestos).
  Pendiente nueva APK alfa para comprobar en dispositivo.

## 14. Regresión detectada en la segunda alfa (01/01/2027)

- Log de dispositivo (`pes6.log` 08:01): el `footLock` con realimentación de tobillo
  desplazaba la raíz de forma persistente y desalineaba al jugador del balón:
  `doble_toque_parado` pasó de `touch roll 1.72 m in 14 steps speed 8649` a `1.74 m in 7 steps
  speed 16819`; `arcoiris_atras` terminaba el `footLock R` en f30 con el balón aún lejos del
  pie y `arcoiris` movía el balón con la raíz corregida. Además ningún clip emitió
  `[skill] steering` (las ventanas de `contacts[]` no coinciden con los frames de toque/hop).
- Para recuperar el comportamiento base verificado se separa el modo seguro: por defecto
  (`PES6_SKILL_APPLY` sin definir o `0`) el manifiesto se carga, el overlay y los avisos
  `[skill] footLock/steering` funcionan, pero **no** se modifica la raíz ni el destino del
  balón. Con `PES6_SKILL_APPLY=1` se aplican `skillclip_limit_target` y la corrección de
  footLock (aún pendiente de alinear `contacts[]`/ventanas con el runtime).
- Pendiente tras la nueva alfa: alinear `contacts[]` (sobre todo `exit_touch` en
  `arcoiris_atras`/croquetas) con los frames reales de `launch`/`hop`, y rediseñar el
  `footLock` para que la corrección no desplace al jugador respecto al toque. No se tocan los
  manifiestos en este cambio.

## 15. Traza prelaunch de arcoiris (01/01/2027)

- Instrumentacion solo de observacion en `feint_state_hook()` (`runtime/common/rules.c`):
  anillo de los 3 cuadros previos al `launch` para `arcoiris.mot`, `arcoiris_parado.mot`,
  `arcoiris_flick` y `arcoiris_atras`; al llegar al launch se vuelcan justo antes de
  `[flick] launch ...` con: `f`, `snap_dist` (delta XZ del balon en m), `dx/dz/dy`,
  `root_delta` (desplazamiento XZ de la raiz en m), `attach` (`owner==who && !launched`),
  `ball_written` (si `flick_hold` cambio la posicion del balon ese cuadro), `clip_hold`,
  `owner`, `last_touch`, `b62`, `b67`, `hopped`, `grip` y `footLock` (`L/R`, `w`, `slip`,
  `max`, `apply`). No modifica el juego; `apply=0/1` refleja `PES6_SKILL_APPLY`.

## 16. Croqueta con suela: precision del arrastre (01/01/2027)

- El log con `PES6_SKILL_APPLY=1` mostro que `doble_toque_salto` (parado) hacia el
  `footLock` R/L en f1-12/1-23, solapado con el paso al balon (`steps to the ball 0.34 m`) y
  con `flick_sole`, y luego `touch roll 1.00 m in 16 steps`: la raiz se movia mientras la
  suela copiaba la pose retrasada del pie (`pes6_chara_feet`), dejando el balon despegado.
- Cambios: (1) el `footLock` solo se aplica con `g_flick.launched` (nunca antes del toque,
  donde pelea con `wx/wz` y `flick_sole`); (2) `flick_sole` extrapola el tobillo un cuadro
  (2*pose - pose anterior cuando el salto de frame < 3) antes de fijar agarre/offset y
  escribe el balon con esa pose; (3) en `frame == touch` la suela actualiza el balon antes
  de `flick_dt_touch` y no cae al `flick_roll` de 0 pasos; si la suela suelta antes de
  `touch`, sigue el `flick_roll` normal hasta el segundo toque. Con `PES6_SKILL_DEBUG=1` se
  registra `[skill] sole f=... grip=... extrap=... ahead=... ox/oz=... ball=... foot=...`.
- `bash tools/fintas_skill_test.sh` PASS (manifiestos sin cambios). Pendiente nueva alfa.
- Segunda salvaguarda (misma sesion): `flick_sole` no fija agarre hasta que la bota esta a
  <= DT_HIT_REACH+4 cm del balon (si esta lejos, espera sin moverlo; evita pegar el balon a
  distancia y que el lanzamiento salga de pierna/espalda); log `[skill] sole ... espera` y
  `[skill] launch_dt ball/root/target/dist` con `PES6_SKILL_DEBUG=1`.

## 17. Captura de tobillos fuera de weather (01/01/2027)

- `runtime/common/chara_feet.c|h`: `pes6_chara_feet_capture(node, instance, matrix)` captura
  `node_matrix * BONE12/13` de la instancia en escenas de campo y `pes6_chara_feet()` entrega
  las matrices en mundo PSP. `faces.c` la llama junto a `weather_model_render`; `rules.c` usa
  `chara_feet.h`. `weather.c|h` queda solo para clima (boca/pies de vaho y salpicaduras desde
  RIG_STRUCT). CMake desktop/Android y `.github/workflows/fintas-skill.yml` actualizados.

## 18. Regla: weather nunca para fintas (01/01/2027)

- El overlay de debug de fintas es exclusivamente `runtime/common/skillclip_debug.c` (se
  registra/desregistra en el GE con `pes6_ge_add_overlay`/`pes6_ge_remove_overlay` solo con
  `PES6_SKILL_DEBUG=1` y manifiesto activo). La captura de tobillos es `chara_feet.c`.
  `weather.c|h` queda reservado al clima (lluvia/nieve/vaho/salpicaduras) y no debe incluir
  ni dibujar nada de fintas.

## 19. Sidecar .hit de hit_data PES 2021 y contacto por hueso (01/01/2027)

- `tools/fintas_hit.py` genera `<clip>.mot.hit` desde `docs/data/pes2021_fintas_balon.json`
  (11 clips): columnas `frame_30 frame_60 bone_id ox_m oy_m oz_m root_fin_x_m root_fin_z_m`
  con `bone_id` 12 (`sk_foot_r`->t1_12) o 13 (`sk_foot_l`->t1_13) y `desde_hueso` en metros.
  El lector antiguo `.mot.ball` sigue siendo el respaldo si falta `.hit`.
- `rules.c` carga `.hit` en `flick_motion_load` y, para arcoiris normal/parado/flick (no
  sombrero), coloca el balon con `flick_hit_at`/`flick_hit_lerp`: tobillo vivo de
  `chara_feet` + rotacion de columnas de la matriz * offset local (`desde_hueso`) desde el
  primer toque hasta el launch; evita la clave `.ball` absoluta dentro del torso. Traza
  `[skill] hit_place` con `PES6_SKILL_DEBUG=1`.
- Sidecars generados con `python3 tools/fintas_hit.py --out <dir feints> --validate` y
  copiados a `/storage/emulated/0/PES6Recomp/assets/animations/feints/`; `bash
  tools/fintas_skill_test.sh` PASS (no toca manifiestos SkillClipSpec). Validacion visual
  pendiente en la nueva alfa.

## 20. Variantes: croqueta simplificada; arcoiris restaurado (01/01/2027)

- Croqueta con salto: se retira el cambio a `doble_toque_salto_trote.mot` por velocidad > 8.8 km/h;
  L2 usa siempre `doble_toque_salto.mot` (parado o en movimiento). Motivo: en movimiento el clip
  de trote rompia la animacion/toque. Los archivos privados y tablas quedan en disco, sin usar.
- Arcoiris: se RESTAURA `arcoiris_flick` (Tecnica >= 90, parado, frente) tras comprobar en los
  datos de PES 2021 (`/storage/emulated/0/pes21`) que normal y especial son clips distintos:
  1141 `feint_heellift_0_3_000` (32 frames 30 Hz, 64 a 60 Hz, `blend_start` 22, root_pos_blend
  (9.5981, 164.778) cm) y 1183 `feint_rainbowflick_0_3_000_y0_ver20` (46 frames, 92 a 60 Hz,
  `blend_start` 28, root_pos_blend (-113.33, 112.74) cm; toques 10/12/14 todos `sk_foot_r`).
  `flick_variant()` vuelve a devolver `FLICK_ARCOIRIS_FLICK` con `tec >= SOMBRERO_SPECIAL`.

## 21. Corroboracion contra PES 2021 (/storage/emulated/0/pes21, 01/01/2027)

Fuentes: `PES2021.exe`, `dt13_all.cpk` (Animetable.bin, Animation.bin, HitData.bin,
anim_infos.json, body_anime_file2.mtar, body_anim_skel.ask, body_render_skel.ask, body_skel.frig)
y `dt18_all.cpk` (constant_match.bin), extraidos en carpeta temporal con `tools/pes2021_cpk.py`.

- Tablas y datos de mando/balon: regenerados con `tools/pes2021_fintas.py` y
  `tools/pes2021_fintas_mando.py` -> `pes2021_fintas.json`, `pes2021_fintas_tablas.md`,
  `pes2021_fintas_mando.json/.md` y `pes2021_fintas_balon.json` IDENTICOS byte a byte a
  `docs/data/`. `constant_match.bin` de dt18 viene en envoltorio QWESYS+zlib; `pes2021_cpk.py`
  ahora lo descomprime (cabecera 16 B: `ff 10 QWESYS`, tam_comp, tam_sin_comprimir, zlib).
- Seleccion arcoiris (tabla tipo->grupo del exe + Animetable.bin): mando 0x1A -> tipos
  0x5B/0x5C; tipo 0x5B/5C clase 0 sectores 8/9 -> anim 1141 `feint_heellift_0_3_000` (espejo
  0/1); tipo 0x7F/0x80 clase 0 -> anim 1183 `feint_rainbowflick_0_3_000_y0_ver20`; clases 1/2
  -> grupo 1088/1087 -> anim 989 `feintrun_heellift_3_3_000`; sectores 0/17 -> anim 4004
  `feint_sombreroflick_meialua_0_3_180_y0_instep_ver23`.
- Metadatos de arcoiris frente a anim_infos.json (identicos a `g_moves`): heellift end_frame 32
  (`last` 64), blend_start 22 (`blend`/`exit` 44), end_move_angle -0.11884, toques 10/12/17
  (60 Hz 20/24/34) huesos `sk_foot_r`,`sk_foot_r`,`sk_foot_l`; rainbowflick end 46 (92),
  blend 28 (56), end_move_angle +14.42221, toques 10/12/14 (20/24/28) todos `sk_foot_r`;
  feintrun_heellift end 29 (58), blend 19 (38), end_move_angle +0.57154 (el port usa turn 0),
  toques 10/15 (20/30) `sk_foot_r`. `.hit` regenerados con `fintas_hit.py` coinciden con
  `build/fintas_hit/` y con los del dispositivo para los 4 arcoiris.
- Decodificador gani del exe (Ghidra): `0x1423ba9d0` decodifica rotacion 12/20 bits con
  denominador `(1<<bits)-1` (no `1<<bits`), componentes `a,b`, `c=1-a-b`, normalizacion,
  signos y `sin/cos` de `fraccion*pi/2`; `0x1423ba740/0x1423ba170` decodifica traslacion como
  half-float IEEE a float32; `0x1406e8790` y `0x1406b5c20` multiplican las muestras de
  posicion por 0.01. Comparado con pes-gani: error maximo de rotacion 0.17 (media 0.04) deg en
  los 620/875 canales de heellift/rainbowflick -> la precision de rotacion de pes-gani es
  valida; solo falta usar `(1<<bits)-1` para ser exacto.
- Discrepancias detectadas (pendientes de resolver, NO tocadas en los datos privados):
  1. `pes-gani` escala la traslacion raiz como raw*0.01 m; `root_pos_blend` de PES 2021 y las
     tablas `.root` del port son raw*0.78 cm (factor 1.2818, constante en 25 animaciones
     probadas; el `.root` coincide con `root_pos_blend` en blend_start). El factor 0.78 no se
     ha localizado aun en el codigo del exe; hay que confirmar la escala real del motor.
  2. Los `.mot` privados de arcoiris no reproducen el retarget documentado
     (`pes2021_anim_to_p6m.py`) a partir de los gani exportados: diferencias de 5-15 deg por
     hueso que varian con el cuadro (hasta ~27 deg en flick), y estan muestreados a 15 Hz
     (17/24 claves) frente a claves por cuadro a 30 Hz (33/47). El origen de esos `.mot` no
     esta en el repo; hay que regenerarlos/verificarlos antes de darlos por buenos.
  3. `contacts[]` de los manifiestos horneados con `offline_mot_rig` no coinciden con
     `hit_data` de PES 2021: arcoiris (10,32 vs 20,30), arcoiris_parado (12,33 vs 20,24,34),
     arcoiris_flick (22,29,40 vs 20,24,28), arcoiris_atras (4,30 vs 30,50). Los `.hit` si
     coinciden; los manifiestos no se han re-horneado.


## 22. Reconstruccion exacta de las 14 fintas desde PES 2021 (01/01/2027)

- Herramientas nuevas: `tools/ps2/pes2021_gani.py` (lector .mtar/.gani propio con las formulas de
  PES2021.exe sacadas con Ghidra: rotacion a `bits` con denominador `(1<<bits)-1`, traslacion
  half/128, claves dispersas con slerp/lineal; `list`, `export`, `selftest`) y
  `tools/ps2/feints_build.py` (retarget P6M y generacion de `.mot`, `.root`, `.ball`, `.hit`,
  `.foot`; `--help`). Validacion cruzada de rotacion contra pes-gani: media 0.0386 grados, max
  0.1339 grados; traslacion raiz identica a `100/128` de pes-gani.
- `.mot`: PES 6 PS2 tipo 2 a **30 Hz nativo**, claves densas de 164 B `0..end_frame` (30/33/...
  hasta 67 claves), raiz con reflexion Y en cuaternion y posicion, hijos sin reflexion, raiz
  horizontal a cero (va en `.root`), vertical y balanceo de cadera del retarget; continuidad de
  signo de cuaterniones por hueso. Runtime: `g_moves[].last` = `frames*2`, `flick_pose_build`
  usa `keys = last/2+1` y `kept[80][20]`, `root[80]` con tope 80, y `rest_x/rest_z` exactos de
  `metas.json` (hasta 67 claves/raiz; antes 40/20 y last/4).
- `.root`: `root.pos` de PES 2021 x/z en unidades `419.515453/m` a 60 Hz (paso 2), identico a las
  tablas que coincidian con `root_pos_blend`. `.ball`: pitch=0 relativo a la raiz en metros x
  `419.515453` (x lateral, z avance, y=-altura); pitch=1 absoluto de `hit_data.ball_pos` en cm x
  `4.19515453` para x/z e `y=-altura` (doble toque 11.55 cm; control_pie 11.55 cm; control_rodilla
  83 cm y sombrero_recibido 101 cm por regla del usuario).
- `.hit`: ya NO se copia `desde_hueso` crudo. `hit_data` cumple `woff = D21 @ B_T @ desde_hueso`
  (PES 2021, m) y en P6M el eje de campo es `Mf=diag(1,1,-1)` sobre el modelo, con hueso global
  `M6 = K @ R_bind`; se escribe `o_local = M6^T @ Mf @ woff` en el marco local del hueso
  t1_12/t1_13 (metros), que es el que muestrean las columnas de `chara_feet` en `flick_hit_at`.
  Comprobado `foot_world + woff == ball_pos` con error maximo 3.8 mm (precision de los floats de
  `hit_data`). `control_rodilla` (toque con hueso 4, rodilla) no escribe linea `.hit` para que el
  runtime no lo trate como tobillo.
- `.foot`: generado para los 4 clips pitch=0 (arcoiris, arcoiris_parado, arcoiris_flick,
  arcoiris_atras) con el tobillo de apoyo del retarget relativo a la raiz en unidades de modelo,
  cada 2 cuadros 60 Hz hasta el primer toque (11/11/11/16 filas).
- Manifiestos: `tools/fintas_skill.py bake` toma los contactos del `.hit` cuando existe
  (`contactSource=pes2021_hit_data`): cuadros, pie, hueso, impulso y `radiusOffset` medidos, con
  `motionFps=30`. `validate_spec` sigue midiendo `contactGapM` pero no aplica el umbral de malla
  P6M cuando el contacto viene de `hit_data` (la malla de plantilla P6M no es la de PES 2021; se
  conserva el valor medido: arcoiris 0.115 m, etc.). Para traps, la altura del balon en el
  horneado offline usa la regla (83/101 cm), lo que da sombrero_recibido 0.024 m. Siguen en OK
  los golden arcoiris/arcoiris_parado/arcoiris_flick; solo control_rodilla queda REJECT (contacto
  de rodilla contra pie). `bash tools/fintas_skill_test.sh` PASS (14 manifiestos, 0 fallos;
  re-horneado de arcoiris_parado/flick identico al versionado).
- Dispositivo: respaldo completo de la carpeta anterior en
  `/data/data/com.termux/files/usr/tmp/opencode/fintas_backup_pre_pes2021_20270101` (fuera del repo; incluye el
  `doble_toque_45.mot` obsoleto), y sustitucion de
  `/storage/emulated/0/PES6Recomp/assets/animations/feints/` por los 14 juegos `.mot/.root/.ball/
  .hit` + 4 `.foot` + `skillclips/` con los 14 manifiestos. Sin compatibilidad con los `.mot`
  privados antiguos (hijos con otra convencion y 15 Hz); `fintas_skill.py` ahora lee la reflexion
  Y solo en la raiz y aplica skinning real `q_anim * inv(q_rest)` a la malla de la bota.
- Pendiente: prueba visual en dispositivo con `PES6_SKILL_APPLY=0` y `PES6_SKILL_DEBUG=1`
  (`[skill] hit_place`, alturas de traps y croquetas) y nueva alfa CI.


## 23. Anclaje al suelo de las 14 fintas (01/01/2027)

- Sintoma en dispositivo: en `arcoiris.mot` el jugador queda sentado en el aire. Causa: el
  clip PES 2021 `feintrun_heellift_3_3_000` no trae elevacion vertical de raiz (`jump_data`
  vacio; `sk_root_hip.pos.y` max 0.0065 m): pliega ambas piernas y deja los pies a ~0.65-0.75 m
  del suelo con la pelvis a ~1.1 m. `feint_rainbowflick` y `feint_heellift` tienen el mismo
  sindrome (pies a 0.7-0.8 m).
- Regla del usuario (01/01/2027): **anclar al suelo**, sin salto artificial, en **todas** las
  fintas; calculado desde `min_y` de los pies. `tools/ps2/feints_build.py` evalua por cuadro la
  malla real de las botas P6M (`fintas_skill.read_foot_mesh`/`pose_foot_mesh`) y desplaza solo la
  raiz en Y para que el vertice mas bajo de R/L quede en `floor_y` (el suelo del P6M en reposo).
  El anclaje se aplica a los 14 clips; maximo desplazamiento: arcoiris_parado 25.45 u, tunel_parado
  21.21 u, arcoiris_flick 19.24 u, tunel_trote 16.09 u, arcoiris 14.65 u (modelo; 0.0021936 m/u).
- Elevacion del balon: las claves `.ball` pitch=0 son alturas absolutas del runtime y no cambian;
  las pitch=1 (traps) tampoco. En `.hit`, `woff` de cada toque suma en vertical la bajada de la
  raiz (`drops[f30] * FLICK_MODEL_SCALE / FIELD_PER_M`) antes de `o = Ranim^T @ diag(1,1,-1) @ woff`,
  de modo que el balon conserva su altura elevada en el toque/launch final y no baja con el
  jugador. El `.foot` no cambia (solo side/fwd).
- Manifiestos re-horneados: contactos siguen de `hit_data`; `contactGapM` medido cambia
  (arcoiris 0.483 m, arcoiris_parado 0.303 m, arcoiris_flick 0.358 m) porque el balon queda arriba
  y el pie en el suelo; `maxSnapDistance` sube a 0.54/0.36/0.42 m (WARN en arcoiris y flick,
  golden siguen sin REJECT). `bash tools/fintas_skill_test.sh` PASS. `.mot/.root/.ball/.hit/.foot`
  y `skillclips/` sustituidos en el dispositivo.
- Pendiente: confirmar en dispositivo con nueva alfa que desaparece el flotado y que el balon
  conserva la elevacion del toque/launch.


## 24. Correccion bake-time de la pista raiz (01/01/2027)

- El anclaje por cuadro de §23 bajaba la raiz en cada fotograma y colapsaba el clip
  (arcoiris quedo en Y 248..441, sentado/arrastrado). Se sustituye por un **offset
  vertical uniforme por clip** en `tools/ps2/mot_root_fix.py`:
  `Y_final(t) = Y_new(t) + (y_ref_target - y_ref_new)`. `y_ref_new` es el punto mas bajo
  de la malla real de las botas R/L (`t1_12`/`t1_13` del P6M) en los cuadros de apoyo
  (`min_y <= min + 0.055 m`, misma banda que `stance_windows`); `y_ref_target` es
  `floor_y` del P6M en reposo. Conserva caidas, barridas y lanzamientos; no se copia la
  raiz de los `.mot` antiguos. Sin malla de botas: fallback a `frame0` o percentil sobre
  la Y de raiz y a la raiz en reposo del esqueleto como objetivo.
- X/Z separado de Y con modos por clip/ID en `tools/data/fintas_root_modes.json`:
  `auto_delta` (offset horizontal constante hasta la raiz en reposo del esqueleto o
  `xzTarget`, conservando el desplazamiento interno), `locked_zero` (X=Z=0 en todas las
  claves) y `legacy_ref` (offset constante hasta `legacyRef` explicito). Las 14 fintas
  usan `locked_zero`: el desplazamiento horizontal lo manda `.root`/capsula en
  `runtime/common/rules.c` (`flick_root`/`flick_travel`), evitando doble traslacion y
  pista de hielo. `feints_build.py` escribe `rootfix_report.json`/`.csv` con delta Y,
  contactos, distancia minima/maxima al suelo y outliers (umbral 0.03 m); el reporte
  independiente es `python3 tools/ps2/mot_root_fix.py report --feints DIR --body P6M`.
- Resultado en las 14 fintas: delta Y uniforme +0.0246..+0.0693 m (todas suben al estar
  los pies bajo `floor_y`); raices finales en el espacio elevado (arcoiris Y 383..487,
  arcoiris_flick 370..535), `contactMinGapM=0`, `contactMaxGapM` 0.027..0.055 m; solo
  `control_rodilla` queda OK sin outliers y el resto WARN por apoyo flotante >3 cm en
  algun cuadro de la banda. `.hit` compensa el offset uniforme (`-deltaY * MODEL_SCALE /
  FIELD_PER_M`) para mantener la altura del balon. Manifiestos re-horneados: contactGapM
  arcoiris 0.095 m (antes 0.483), arcoiris_parado 0.031, arcoiris_flick 0.013, snap 0.22 m;
  `control_rodilla` sigue REJECT; `bash tools/fintas_skill_test.sh` PASS (14/14).
  Headless (`hl15`, arcoiris en carrera): Eto'o de pie durante la finta (790/794/802),
  sin postura sentada; `hit_place` del toque conserva la altura. Dispositivo actualizado
  con los 14 juegos y manifiestos; respaldo original intacto.


## 25. Sistema de pista raiz aplicado a los .mot antiguos (01/01/2027)

- Peticion del usuario: la animacion de correr posterior debe ser la del juego; volver a los
  `.mot` antiguos y aplicarles el sistema de §24 en lugar de los reconstruidos 30 Hz.
- `tools/ps2/mot_root_fix.py` admite ya `.mot` legacy (`apply --legacy`): lector estricto con
  **reflexion Y en los 19 huesos** (convencion de los antiguos, docs §1/§21), claves 15 Hz
  conservadas, y escritura que parchea **solo** la posicion de raiz de cada clave (header,
  tiempos, tabla y cuaterniones de raiz/hijos quedan byte a byte iguales). `read_mot_keys`/
  `patch_mot_root` son las funciones nuevas; `apply` copia opcionalmente sidecars
  (`--copy-sidecars`).
- Metadatos nuevos `tools/data/fintas_root_modes_legacy.json`: las 14 usan `legacy_ref` en
  X/Z con el pivote explicito de cada clip (`x=0`; `z=-44` en la familia arcoiris,
  `z=33.5/34` en el resto), y `yRefTarget=rest_floor`, `referenceStat=min`, `contactBandM=0.055`,
  `outlierThresholdM=0.03`. El pivote antiguo no se mueve; no se copia la raiz de ningun clip.
- Resultado del lote antiguo (respaldo `fintas_backup_pre_pes2021_20270101`, 14 `.mot`):
  delta Y uniforme `+0.0555..+0.1512 m` (todos suben porque en la geometria legacy los pies
  quedaban 5,5-15,1 cm por debajo de `floor_y`), `contactMinGapM=0`,
  `contactMaxGapM=0.0357..0.0549 m`, outliers 2-10; `control_pie` +0.0787 m, `arcoiris`
  +0.1036 m, `arcoiris_flick` +0.1512 m. Reporte:
  `/data/data/com.termux/files/usr/tmp/opencode/oldfeints_rootfix/rootfix_report.{json,csv}`.
- Dispositivo: se sustituyen solo los 14 `.mot` por los antiguos con raiz corregida; los
  sidecars `.root/.ball/.hit/.foot` y `skillclips/` siguen siendo los de PES 2021. Headless
  `hl16` (arcoiris en carrera): el clip antiguo se carga y dispara (`hit_place` f=20..30,
  `launch f 796`), con capturas 770/780/790/794/798/802. Respaldo original intacto.


## 26. .mot nuevos con la raiz de los antiguos (01/01/2027)

- Peticion del usuario: usar las animaciones nuevas (30 Hz, PES 2021) con la **posicion de raiz
  de los .mot antiguos**, que es la que las deja correctamente posicionadas; la animacion se
  ajusta a esas coordenadas y la raiz no es la causa del deslizamiento.
- Nuevo subcomando `tools/ps2/mot_root_fix.py legacy-root --new NEW --old OLD --out DST`:
  lee el `.mot` nuevo (rotaciones/tiempos 30 Hz intactos) y el antiguo, muestrea la posicion
  de raiz antigua (`x,y,z` de modelo) al mismo tiempo `t` de cada clave nueva con interpolacion
  lineal (fuera de rango mantiene el primer/ultimo valor, sin extrapolar) y parchea **solo** la
  posicion de raiz. La orientacion de raiz y los 18 hijos nuevos no se tocan; header, tiempos y
  tabla del nuevo se conservan byte a byte. `replace_root_with_old`/`_sample_root_position`
  implementan el calculo; `--copy-sidecars` copia los sidecars nuevos.
- Lote de los 14 clips: raiz X=0, Z antiguo conservado (`-44` en la familia arcoiris,
  `+33.5/+34` en el resto), Y antigua completa (arcoiris 361.6..492.8, doble_toque
  341.8..449.1). Geometria resultante con rotaciones nuevas: hueco de pies mediano
  -0.048..+0.006 m (`arcoiris` +0.006, `doble_toque` -0.004, `arcoiris_parado` 0.000);
  minimos -0.083..-0.018 m, maximos hasta +0.600 m en el vuelo de `arcoiris_flick`.
  Reporte: `/data/data/com.termux/files/usr/tmp/opencode/newfeints_oldroot/legacyroot_report.{json,csv}`.
- Dispositivo: solo se sustituyen los 14 `.mot` por los hibridos; `.root/.ball/.hit/.foot` y
  `skillclips/` siguen los nuevos de PES 2021. Headless `hl17` (arcoiris en carrera): carga,
  dispara (`hit_place` f=20..31, `launch f 796`) y capturas 770/780/790/794/798/802.


## 27. Motor SkillClipSpec con los .mot antiguos (01/01/2027)

- Decision del usuario: el motor **SkillClipSpec se conserva**; solo se usan los **`.mot`
  antiguos** (legacy 15 Hz), sin rehacerlos, y se ajustan. No se elimina `skillclip.c|h`,
  `skillclip_debug.c|h`, sus manifiestos, CMake ni el CI.
- `runtime/common/rules.c` mantiene la integracion SkillClipSpec y vuelve a la medida de los
  `.mot` antiguos: `flick_pose_build` cuenta claves a 15 Hz (`last / 4 + 1`), y `g_moves`
  recupera los `last` y `rest_x/rest_z` legacy (arcoiris 58, doble_toque 64, ..., control_pie
  34, ...); los arrays `root[80]`/`kept[80]` se conservan para los sidecars actuales.
- Se mantienen los demas añadidos: captura de tobillos `chara_feet.c|h`; sidecar `.hit` y
  contacto por hueso vivo (`flick_hit_at`/`flick_hit_lerp`); espera/extrapolacion de
  `flick_sole`; toque fisico de croquetas; `arcoiris_flick` restaurado; croqueta con salto sin
  `_trote`; herramientas `tools/fintas_skill.py`, `tools/ps2/mot_root_fix.py` (`--legacy`),
  `feints_build.py` y `pes2021_gani.py`.
- Dispositivo pendiente: restaurar los 14 `.mot` antiguos desde
  `fintas_backup_pre_pes2021_20270101`, ajustar raiz si procede y rehornear/ajustar
  manifiestos y `.hit` para esos clips antes de probar en partido.

## 28. .mot legacy convertidos a 30 Hz nativo y manifiestos regenerados (01/01/2027)

- `tools/ps2/mot_hz30.py convert --feints SRC --out DST`: lee los `.mot` legacy 15 Hz
  (reflexion Y en los 19 huesos), conserva la posicion de raiz/mundo **original** (sin aplicar
  el offset vertical de `mot_root_fix`, que subia al jugador sobre el cesped) y el final de
  `.root`, y escribe claves densas a **30 Hz** conservando la convencion legacy que el
  runtime decodifica sin deformar el modelo (reflexion Y en los 19 huesos; cambiar solo la
  raiz deformaba la malla). Conserva la duracion jugable (`last/60`): el
  max_time del `.mot` limitado por el final de `.mot.root`. `check` valida fps/claves.
- `runtime/common/rules.c` vuelve al modo 30 Hz: `flick_pose_build` cuenta `last / 2 + 1`
  claves y `g_moves[].last` queda en la duracion real de cada clip convertido (`arcoiris` 58,
  `doble_toque` 64, `doble_toque_basico` 72, `doble_toque_parado` 64, `doble_toque_salto` 76,
  `doble_toque_salto_trote` 68, `arcoiris_parado` 64, `arcoiris_flick` 92, `arcoiris_atras`
  132, `tunel_parado/trote` 60, `control_pie` 52, `control_rodilla` 60,
  `sombrero_recibido` 100). `control_pie`/`control_rodilla`/`sombrero_recibido` recuperan su
  longitud completa (antes 34/42/82 cortaban la animacion antes de terminar).
- `tools/fintas_skill.py`: `MOVES.last` alineado con esos valores y `MOTION_HZ=30`
  (ademas se detecta de las claves). Manifiestos re-horneados en `tools/data/fintas_skill/`
  y `feints/skillclips/`; `bash tools/fintas_skill_test.sh` PASS (14 manifiestos, 0 fallos).
- Metricas 30 Hz (contactGapM / baselineXZ -> newXZ / baselineY -> newY):
  golden `arcoiris` 0.676 m / 0.000->0.000 / 0.000->0.000 WARN;
  `arcoiris_parado` 0.965 m / 0.450->0.036 / 0.045->0.004 WARN;
  `arcoiris_flick` 0.589 m / 0.465->0.037 / 0.046->0.004 WARN.
  Problematicos: `control_pie` 0.785 m / 0.239->0.019 REJECT;
  `control_rodilla` 0.720 m / 0.237->0.019 REJECT;
  `sombrero_recibido` 0.926 m / 0.180->0.014 REJECT;
  `tunel_trote` 0.272 m / 0.000->0.000 OK; resto WARN por `maxSnapDistance`.
  `doble_toque_basico` queda OK (gap 0.317 m, snap 0.38).
- Los traps sin `.hit` (`control_pie`, `control_rodilla`, `sombrero_recibido`) siguen en
  deteccion offline y marcan REJECT por gap de malla P6M de plantilla; su animacion ya dura
  el clip completo a 30 Hz.
