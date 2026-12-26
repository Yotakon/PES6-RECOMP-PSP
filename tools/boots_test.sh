#!/bin/bash
# Prueba host de texturas de botines (docs/90): boots_pack.py + boots.c + png.c.
# Genera un GDB/boots sintetico, empaqueta assets/boots.p6pak, compila boots_test y comprueba
# las asignaciones jugador->botin y los swaps 256x128 / 64x32. Escribe solo build/bootstest/.
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T="$ROOT/build/bootstest"
rm -rf "$T"
mkdir -p "$T/gdb/boots" "$T/root/assets"

python3 - "$T" <<'PY'
import os, sys
from PIL import Image
t = sys.argv[1]
# 256x256 solida (el generador tambien acepta 170x256): color R=0x12 G=0x34 B=0xBA
Image.new("RGBA", (256, 256), (0x12, 0x34, 0xBA, 255)).save(os.path.join(t, "gdb", "boots", "botin.png"))
open(os.path.join(t, "gdb", "boots", "map.txt"), "w").write('7,"botin.png"\n8,"botin.png"\n# comentario\n')
PY

python3 "$ROOT/tools/boots_pack.py" build "$T/root/assets/boots.p6pak" --gdb "$T/gdb/boots" > "$T/build.log"
cat "$T/build.log"
python3 "$ROOT/tools/boots_pack.py" inspect "$T/root/assets/boots.p6pak" > "$T/inspect.log"
grep -q "2 textura(s) de botin" "$T/inspect.log" || grep -q "1 textura(s) de botin" "$T/inspect.log"
grep -q "2 jugador(es)" "$T/inspect.log"

gcc -O1 -Wall -Wextra -Werror -I"$ROOT/runtime/common" -I"$ROOT/third_party/psprecomp/include" \
    "$ROOT/tools/boots_test.c" "$ROOT/runtime/common/boots.c" "$ROOT/runtime/common/png.c" \
    -lz -lm -o "$T/boots_test"
PES6_BOOTS_PAK="$T/root/assets/boots.p6pak" "$T/boots_test" "$T/root/assets/boots.p6pak" 0xFFBA3412
echo "PASS"
