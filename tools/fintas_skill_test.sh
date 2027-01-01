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
python3 "$ROOT/tools/fintas_skill.py" validate "$MAN" --thresholds > "$T/validate.log" || true
grep -E "^(OK|WARN|REJECT)" "$T/validate.log" | head -30
if grep -q "^REJECT" "$T/validate.log"; then
    echo "AVISO: hay clips problemáticos marcados REJECT (esperado: tunel/control/sombrero/arcoiris_atras/doble_toque)"
fi
# los golden (familia arcoiris) deben validar sin REJECT
for g in arcoiris arcoiris_parado arcoiris_flick; do
    if ! grep -qE "^(OK|WARN) +$g$" "$T/validate.log"; then
        echo "FAIL: golden $g no valida"; cat "$T/validate.log"; exit 1
    fi
done
gcc -O1 -Wall -Wextra -Werror -DPES6_SKILL_NO_GE -I"$ROOT/runtime/common" \
    "$ROOT/tools/skillclip_test.c" "$ROOT/runtime/common/skillclip.c" -lm -o "$T/skillclip_test"
"$T/skillclip_test" "$MAN"
FEINTS="${PES6_SKILL_FEINTS:-/storage/emulated/0/PES6Recomp/assets/animations/feints}"
if [ -f "$FEINTS/arcoiris_flick.mot" ] && [ -f /storage/emulated/0/PES6Recomp/assets/bodies/body0996.p6m ]; then
    python3 "$ROOT/tools/fintas_skill.py" bake --feints "$FEINTS" --out "$T/manifests" --report "$T" --only arcoiris_parado --only arcoiris_flick
    "$T/skillclip_test" "$T/manifests"
fi
echo "PASS"
