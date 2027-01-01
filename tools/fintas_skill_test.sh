#!/bin/bash
# Prueba del pipeline de fintas SkillClipSpec (docs/feints-calibration.md):
#  1) valida los manifiestos reales versionados en tools/data/fintas_skill (sin clips privados)
#  2) compila y ejecuta tools/skillclip_test.c contra runtime/common/skillclip.c
#  3) si existe el directorio privado de feints, re-hornea en build/fintaskill y compara
#     que los manifiestos versionados siguen siendo validos.
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T="$ROOT/build/fintaskill_test"
rm -rf "$T"
mkdir -p "$T"
MAN="$ROOT/tools/data/fintas_skill"
python3 "$ROOT/tools/fintas_skill.py" validate "$MAN" --thresholds --report "$T/validate" > "$T/validate.log" || true
grep -E "^(OK|WARN|REJECT)" "$T/validate.log" | head -30
for f in validate.json validate.csv; do
    if [ ! -s "$T/validate/$f" ]; then echo "FAIL: falta $T/validate/$f"; exit 1; fi
done
if grep -q "^REJECT" "$T/validate.log"; then
    echo "AVISO: hay clips problemáticos marcados REJECT (esperado: tunel/control/sombrero/arcoiris_atras/doble_toque)"
fi
# los golden (familia arcoiris) deben validar sin REJECT
for g in arcoiris arcoiris_parado arcoiris_flick; do
    if ! grep -qE "^(OK|WARN) +$g$" "$T/validate.log"; then
        echo "FAIL: golden $g no valida"; cat "$T/validate.log"; exit 1
    fi
done
# Reporte comparativo baselineFootSlipXZ/Y -> newFootSlipXZ/Y de todos los manifiestos.
python3 - "$MAN" > "$T/slip_compare.txt" <<'PY'
import glob, json, math, os, sys
man = sys.argv[1]
bad = 0
rows = []
for p in sorted(glob.glob(os.path.join(man, "*.json"))):
    s = json.load(open(p, encoding="utf-8"))
    m = s.get("metrics", {})
    vals = [m.get(k, 0.0) for k in ("baselineFootSlipXZ", "newFootSlipXZ",
                                     "baselineFootSlipY", "newFootSlipY", "exitVelocityError")]
    if not all(isinstance(v, (int, float)) and math.isfinite(float(v)) for v in vals):
        print("FAIL %s metricas no finitas" % s.get("id", p)); bad = 1; continue
    bxz, nxz, by, ny, ex = map(float, vals)
    red = (nxz <= bxz + 1e-4 and ny <= by + 1e-4 and ex <= 0.05)
    print("%-24s slipXZ %.4f -> %.4f  slipY %.4f -> %.4f  exitErr %.4f  %s"
          % (s.get("id", os.path.basename(p)[:-5]), bxz, nxz, by, ny, ex, "OK" if red else "FAIL"))
    if not red: bad = 1
    rows.append(s.get("id"))
print("SLIP %s: %d manifiestos, %d fallos" % ("PASS" if not bad else "FAIL", len(rows), bad))
sys.exit(1 if bad else 0)
PY
cat "$T/slip_compare.txt"
gcc -O1 -Wall -Wextra -Werror -DPES6_SKILL_NO_GE -I"$ROOT/runtime/common" \
    "$ROOT/tools/skillclip_test.c" "$ROOT/runtime/common/skillclip.c" -lm -o "$T/skillclip_test"
"$T/skillclip_test" "$MAN"
# overlay de debug: sintaxis con y sin GE (desactivado en release salvo PES6_SKILL_DEBUG=1)
gcc -fsyntax-only -std=gnu11 -Wall -Wextra -Werror -DPES6_SKILL_NO_GE -I"$ROOT/runtime/common" "$ROOT/runtime/common/skillclip_debug.c"
gcc -fsyntax-only -std=gnu11 -Wall -Wextra -Werror -I"$ROOT/runtime/common" "$ROOT/runtime/common/skillclip_debug.c"
FEINTS="${PES6_SKILL_FEINTS:-/storage/emulated/0/PES6Recomp/assets/animations/feints}"
if [ -f "$FEINTS/arcoiris_flick.mot" ] && [ -f /storage/emulated/0/PES6Recomp/assets/bodies/body0996.p6m ]; then
    python3 "$ROOT/tools/fintas_skill.py" bake --feints "$FEINTS" --out "$T/manifests" --report "$T" --only arcoiris_parado --only arcoiris_flick || true
    for f in metrics.json metrics.csv frames.csv; do
        if [ ! -s "$T/$f" ]; then echo "FAIL: falta reporte $T/$f"; exit 1; fi
    done
    for m in arcoiris_parado arcoiris_flick; do
        if ! diff -q "$T/manifests/$m.json" "$MAN/$m.json" >/dev/null; then
            echo "FAIL: $m re-horneado difiere del versionado"; diff -u "$MAN/$m.json" "$T/manifests/$m.json" | head -20; exit 1
        fi
    done
    "$T/skillclip_test" "$T/manifests"
fi
echo "PASS"
