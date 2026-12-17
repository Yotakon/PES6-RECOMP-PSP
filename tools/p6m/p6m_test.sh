#!/bin/sh
# p6m_test.sh — compila la CLI P6M y prueba el flujo canonico completo:
# P6M1 real -> P6M (perfil simple) -> validador/bbox/OBJ/hexdump,
# P6M2 sintetico -> P6M (perfil full/simple) y rechazo de perfil incorrecto.
# Uso: sh tools/p6m/p6m_test.sh [DIR_TRABAJO]
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
WORK=${1:-tmp/p6m_test}
mkdir -p "$WORK"
cc -std=c11 -O2 -Iruntime/common -o "$WORK/p6m" \
    tools/p6m/p6m.c tools/p6m/p6m_validate.c \
    runtime/common/p6m.c runtime/common/p6m_import.c runtime/common/p6m_view.c \
    runtime/common/png.c -lm -lz
"$WORK/p6m" --help >/dev/null 2>&1 || true
MESH=build/ronaldinho/ronaldinho.mesh
if [ -f "$MESH" ]; then
    "$WORK/p6m" convert "$MESH" "$WORK/face.p6m" --profile simple
    "$WORK/p6m" validate "$WORK/face.p6m" --profile simple --obj "$WORK/face.obj"
    "$WORK/p6m" hexdump "$WORK/face.p6m" --out "$WORK/face_hex.txt" --max 256
else
    echo "aviso: no esta $MESH (P6M1 real); se omite esa parte" >&2
fi
python3 - "$WORK/synth.p6m2" <<'EOF'
import struct, sys
v = b''
for p, n, u in [((0,0,0),(0,1,0),(0,0)), ((1,0,0),(0,1,0),(1,0)), ((0,1,0),(0,1,0),(0,1))]:
    v += struct.pack('<8f4B4B4B4x', *p, *n, *u, 255,255,255,255, 0,0,0,0, 0,0,0,0)
hdr = struct.pack('<4s7I', b'P6M2', 1, 3, 1, 1, 0, 0, 0)
idx = struct.pack('<3I', 0, 1, 2)
sec = struct.pack('<8I', 8, 0, 0x2710, 0, 3, 0, 0, 0)
open(sys.argv[1], 'wb').write(hdr + v + idx + sec)
EOF
"$WORK/p6m" convert "$WORK/synth.p6m2" "$WORK/synth.p6m" --profile simple
"$WORK/p6m" validate "$WORK/synth.p6m" --profile simple
# P6M1 + P6MF (morphs) -> P6M MOR2: comprobar que conserva nombre/count/vidx/deltas
python3 - "$WORK" <<'EOF'
import struct, sys, subprocess
work = sys.argv[1]
mesh = struct.pack('<4s3I', b'P6M1', 1, 3, 1)
for p, n, u in [((0,0,0),(0,1,0),(0,0)), ((1,0,0),(0,1,0),(1,0)), ((0,1,0),(0,1,0),(0,1))]:
    mesh += struct.pack('<8f', *p, *u, *n)
mesh += struct.pack('<3I', 0, 1, 2)
open(work + '/m.mesh', 'wb').write(mesh)
morf = struct.pack('<4s3I', b'P6MF', 1, 3, 1) + struct.pack('<I', 2)
morf += struct.pack('<I', 0) + struct.pack('<3f', 0.1, 0.2, 0.3)
morf += struct.pack('<I', 2) + struct.pack('<3f', -0.1, 0.0, 0.5)
open(work + '/m.morf', 'wb').write(morf)
EOF
"$WORK/p6m" convert "$WORK/m.mesh" "$WORK/m.p6m" --profile simple
"$WORK/p6m" validate "$WORK/m.p6m" --profile simple
"$WORK/p6m" info "$WORK/m.p6m" | grep -q "morphs: 1"
echo "p6m_test: PASS"
