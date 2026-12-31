#!/bin/bash
# Prueba host de texturas de botines (docs/90): boots_pack.py y el importador nativo del
# launcher (boots_import.c), boots.c y png.c. Genera un GDB/boots sintetico, empaqueta
# assets/boots.p6pak de las dos formas y comprueba asignaciones y swaps 256x128 / 64x32.
# Escribe solo build/bootstest/.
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
cat "$T/inspect.log"
grep -q "jugador(es)" "$T/inspect.log"
grep -q "2 jugador(es)" "$T/inspect.log"

# Importador nativo del launcher (C): mismo GDB -> otro PAK, y se prueba boots.c con ambos.
gcc -O1 -Wall -Wextra -Werror -I"$ROOT/runtime/common" -I"$ROOT/third_party/psprecomp/include" \
    "$ROOT/tools/boots_import_test.c" "$ROOT/runtime/common/boots_import.c" \
    "$ROOT/runtime/common/playerlist.c" "$ROOT/runtime/common/confdir.c" "$ROOT/runtime/common/png.c" \
    -lz -lm -o "$T/boots_import_test"
"$T/boots_import_test" "$T/gdb/boots" "$T/root/assets/boots_c.p6pak" 1 2 0
python3 "$ROOT/tools/boots_pack.py" inspect "$T/root/assets/boots_c.p6pak" | tee "$T/inspect_c.log"
grep -q "2 jugador(es)" "$T/inspect_c.log"

gcc -O1 -Wall -Wextra -Werror -I"$ROOT/runtime/common" -I"$ROOT/third_party/psprecomp/include" \
    "$ROOT/tools/boots_test.c" "$ROOT/runtime/common/boots.c" "$ROOT/runtime/common/png.c" \
    -lz -lm -o "$T/boots_test"
PES6_BOOTS_PAK="$T/root/assets/boots.p6pak" "$T/boots_test" "$T/root/assets/boots.p6pak" 0xFFBA3412
PES6_BOOTS_PAK="$T/root/assets/boots_c.p6pak" "$T/boots_test" "$T/root/assets/boots_c.p6pak" 0xFFBA3412

# Mas de 512 botines distintos: cada jugador con el suyo.
mkdir -p "$T/many/boots"
python3 - "$T/many/boots" <<'PY'
import os, sys
from PIL import Image
d = sys.argv[1]
with open(os.path.join(d, "map.txt"), "w") as f:
    for i in range(1, 701):
        Image.new("RGBA", (170, 256), (i & 255, i >> 8, 7, 255)).save(os.path.join(d, f"{i}.png"))
        f.write(f'{i},"{i}.png"\n')
PY
python3 "$ROOT/tools/boots_pack.py" build "$T/many.p6pak" --gdb "$T/many/boots" > "$T/many.log"
"$T/boots_test" "$T/many.p6pak" 0xFF0702BC 700 700
"$T/boots_import_test" "$T/many/boots" "$T/many_c.p6pak" 700 700 0
"$T/boots_test" "$T/many_c.p6pak" 0xFF0702BC 700 700
echo "PASS"
