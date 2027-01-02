# Fintas: calibración y horneado de SkillClipSpec (guía práctica)

> **Nota (01/01/2027):** el motor SkillClipSpec se conserva; los `.mot` legacy con raiz
> corregida se convierten a 30 Hz nativo con `tools/ps2/mot_hz30.py` y los 14 manifiestos se
> rehornean a 30 Hz (`docs/95-fintas-skillclip.md` §28). El bake detecta `motionFps` de las
> claves del `.mot`.

Referencias: `docs/87-fintas-pes2021.md` (reglas PES 2021 y errores ya cometidos),
`docs/95-fintas-skillclip.md` (auditoría y arquitectura), `runtime/common/rules.c`
(`g_moves`, toques), `runtime/common/skillclip.c|h` (controlador) y `tools/fintas_skill.py`
(horneador/validador).

## 1. Hornear una finta nueva desde cero

1. Copia el clip privado a `<io root>/assets/animations/feints/` con su `.mot` y sus tablas
   `.root`, `.ball` (y `.foot` si existe). El id debe coincidir con una fila de `g_moves`
   (`runtime/common/rules.c`) y con `MOVE_ORDER`/`MOVES` de `tools/fintas_skill.py`; si es un
   move nuevo, añádelo a `g_moves`, a `k_skill_ids` y a `MOVES`.
2. Hornea y valida:
   ```sh
   python3 tools/fintas_skill.py bake --out build/fintaskill/manifests --report build/fintaskill
   python3 tools/fintas_skill.py validate build/fintaskill/manifests/<id>.json --thresholds
   python3 tools/ps2/mot_root_fix.py report --feints <dir> --body <body.p6m> --out build/rootfix
   python3 tools/ps2/mot_root_fix.py apply --legacy --feints <backup> --out <dst> --body <body.p6m> --modes tools/data/fintas_root_modes_legacy.json
   python3 tools/ps2/mot_root_fix.py legacy-root --new <new_mots> --old <backup> --out <dst> --body <body.p6m>
   ```
3. Copia el manifiesto al runtime (solo si se quiere activar en juego):
   ```sh
   mkdir -p /storage/emulated/0/<app>/assets/animations/feints/skillclips
   cp build/fintaskill/manifests/<id>.json /storage/emulated/0/<app>/assets/animations/feints/skillclips/
   ```
   Sondeo/rollback: `PES6_SKILL=0` desactiva todo el sistema; `PES6_SKILL_DEBUG=1` enciende
   el overlay 3D y los avisos `[skill]`; `PES6_SKILLCLIPS=DIR` carga manifiestos de otra carpeta;
   `PES6_SKILL_APPLY=1` aplica al movimiento el `footLock` y el límite de destino (por defecto
   solo se cargan el manifiesto, el overlay y los avisos; ver docs/95 §14).
4. Prueba host reproducible (no requiere los clips privados; valida los 14 manifiestos
   versionados en `tools/data/fintas_skill/`, imprime la comparativa
   `baselineFootSlipXZ/Y -> newFootSlipXZ/Y` y compila `skillclip_test`):
   ```sh
   bash tools/fintas_skill_test.sh
   ```
   `skillclip_test` comprueba además NaN/Inf, cotas de Δp/Δv por tick a 60 Hz con
   `minPlayRate`/`1.0`/`maxPlayRate`, degradación a steering con `maxSnapDistance` y que
   fuera de la ventana de contacto el destino no se modifica (sin snap residual).
   `exitVelocityError` compara el impulso de salida con `footSpeed` (antes era una constante),
   el peso de borde de ventana escala el destino y el release solo actua en `exit_touch`; el
   script tambien genera `frames.csv` (gap, velocidad tangencial, slip por cuadro) y comprueba
   la sintaxis de `skillclip_debug.c` con y sin GE.
5. Receta rápida (<2 min) para un clip nuevo ya copiado en `<io root>`: ajustar su fila en
   `g_moves` y `MOVES`; `python3 tools/fintas_skill.py bake --only <id> --out build/fintaskill/manifests --report build/fintaskill`;
   `python3 tools/fintas_skill.py validate build/fintaskill/manifests/<id>.json --thresholds`;
   copiar el JSON a `feints/skillclips/` y ejecutar `bash tools/fintas_skill_test.sh`.

## 2. Ajustar `contacts`, `ballConstraint`, `footLocks` y `speedCompensation`

- **`contacts`**: `time` en segundos (cuadro/60), `foot` L/R, `bone` `t1_12`/`t1_13`,
  `type` `feint_touch`/`exit_touch` (y `approach` si se modela la carrera previa),
  `impulse` vector m/s del pie en el toque, `spin` rad/s, `radiusOffset` hueco medido
  entre la malla real de la bota P6M (triángulos rígidos a `t1_12`/`t1_13`) y la superficie
  del balón (el `.mot` se decodifica con el formato PES 6 PS2 tipo 2 validado, 30 Hz
  nativo; `mot_hz30.py` convierte cualquier legacy 15 Hz preservando raiz/mundo).
  Los `.mot` de las fintas se anclan al suelo por cuadro (min_y de la malla de botas P6M en
  `floor_y`, sin salto artificial); `.ball` conserva alturas y `.hit` compensa en vertical la
  bajada de la raiz en los toques.
  Si existe `<clip>.mot.hit` (hit_data de PES 2021), los contactos se toman de ese sidecar
  (`contactSource=pes2021_hit_data`) en sus cuadros/pies exactos; si no, el horneador detecta
  mínimos locales de la distancia superficie pie-balón. Con contactos `pes2021_hit_data`,
  `contactGapM` se mide pero no se rechaza por el umbral de malla P6M (la malla de plantilla no
  es la de PES 2021); el caso de trap usa la altura de regla del balón (83/101 cm).
- **`ballConstraint`**: `blendIn`/`blendOut` en segundos alrededor de cada contacto;
  `maxSnapDistance` en metros (el runtime limita el destino a esa distancia: si el desfase es
  mayor, degrada a steering correctivo y lo registra con `PES6_SKILL_DEBUG=1`);
  `positionalWeightCurve`/`rotationalWeightCurve` son listas `[u,peso]` (0..1) evaluadas con
  suavizado; el peso `0->1->0` escala la correccion del destino (en el pico no cambia, en los
  bordes tiende a 0) y `preserveSpin` conserva el giro del toque. El release de `exit_touch`
  solo actua dentro de `+/-blendOut`.
- **`footLocks`**: ventana `startTime`/`endTime` del pie de apoyo, `lockXZ`, `lockY` y
  `maxAllowedSlip`. El runtime ancla el tobillo dibujado (`pes6_chara_feet`, `t1_12` R /
  `t1_13` L) y corrige la raíz con realimentación por la pose anterior (rampa de 0,05 s,
  tope de 0,25 m por cuadro); el desplazamiento acumulado se conserva al cerrar la ventana
  para no teletransportar. Si el pie patina más de `maxAllowedSlip` en el reporte, amplía o
  desplaza la ventana, o corrige el clip.
- **`speedCompensation`**: `minPlayRate`/`maxPlayRate` acotan `ritmo` en `flick_rate()` y en
  `an+0x28`; `blendTime` suaviza el cambio. No subas el damping global del balón ni fuerces
  `ball.position = foot` (prohibido por las reglas del repo).
- **Debug overlay** (`PES6_SKILL_DEBUG=1`): dedicado y nunca pasado por `weather.c`
  (`runtime/common/skillclip_debug.c`, registrado directamente en el GE solo con manifiesto
  activo). Verde = balón real; amarillo = destino/esperado; línea amarilla = trayectoria
  esperada; cian = vector de impulso solo en la ventana de `exit_touch`; cuadrado del pie de
  apoyo: verde = footLock activo con slip residual <= `maxAllowedSlip`, rojo = slip por encima
  del límite; sin marca si no hay footLock activo.

## 3. Umbrales de error (docs/95 y `tools/fintas_skill.py`)

| Métrica | Objetivo | Aviso | Rechazo | Acción |
|---|---:|---:|---:|---|
| Distancia mínima superficie pie-balón en contacto (`contact_gap_m`) | ≤ 0,03 m | ≤ 0,06 m | > 0,10 m | Re-hornear con otra muestra; si persiste, rechazar clip |
| `maxSnapDistance` | ≤ 0,25 m | ≤ 0,40 m | > 0,60 m | Editar manifiesto o rechazar |
| `footSlip` XZ del pie de apoyo (nuevo sistema) | ≤ 0,02 m | ≤ 0,05 m | > 0,10 m | Editar `footLocks`; si el origen patina, rechazar clip |
| `footSlip` Y del pie de apoyo (nuevo sistema) | ≤ 0,01 m | ≤ 0,02 m | > 0,04 m | Activar `lockY` o rechazar clip |
| Delta escalar de velocidad del balón por cuadro (`ball_speed_jump_mps`) | ≤ 2,0 m/s | ≤ 15,0 m/s | > 25,0 m/s | Revisar claves `.ball`/toque; re-hornear o rechazar |
| Error de velocidad de salida en `exit_touch` (`exit_velocity_error`) | ≤ 5 % | ≤ 10 % | > 20 % | Ajustar `impulse`/`spin`; re-hornear si el toque está mal |

- **Re-hornear** cuando falla la geometría del contacto, la trayectoria `.ball` o el
  deslizamiento del clip en bruto (`baselineFootSlipXZ/Y` altos junto a `contactGapM`).
- **Editar manifiesto** cuando el clip es bueno pero la ventana (`blendIn/out`), el límite
  (`maxSnapDistance`) o la ventana de `footLocks` está mal y el overlay/validador lo señala.
- **Rechazar el clip de origen** si tras re-hornear sigue con `contactGapM > 0,10 m`,
  `footSlip` de origen incompatible con su `maxAllowedSlip` o un salto en el balón (`delta` brusco)
  que no se explica por la tabla de toques.

## 4. Formato SkillClipSpec (resumen)

`id`, `clip`, `duration`, `fps`, `motionFps`, `rootMotionMode`
(`baked_hybrid|clip_driven|code_assisted`), `contacts[]` (`{time, foot, bone, type, impulse,
spin, radiusOffset, footSpeed}`), `ballConstraint` (`{blendIn, blendOut, maxSnapDistance,
positionalWeightCurve, rotationalWeightCurve, preserveSpin}`), `footLocks[]` (`{foot,
startTime, endTime, lockXZ, lockY, maxAllowedSlip}`), `speedCompensation` (`{minPlayRate,
maxPlayRate, blendTime}`) y `metrics` horneadas (`contactGapM`, `baselineFootSlipXZ/Y`,
`newFootSlipXZ/Y`, `ballSpeedJumpMps`, `exitVelocityError`, `maxSnapDistance`). Los
manifiestos reales de los 14 clips están en `tools/data/fintas_skill/`.
