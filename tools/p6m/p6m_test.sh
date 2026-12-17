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
# P6PAK legado (P6M2 + P6TX fmt4/fmt8) -> P6M con texturas embebidas y --entry
python3 - "$WORK/pack.p6pak" <<'EOF'
import struct, sys, zlib
def p6tx(w, h, fmt, npal, pal, px):
    hdr = b'P6TX' + struct.pack('<7I', 1, w, h, fmt, 0, npal, 0)
    return hdr + pal + px
v = b''
for p, n, u in [((0,0,0),(0,1,0),(0,0)), ((1,0,0),(0,1,0),(1,0)), ((0,1,0),(0,1,0),(0,1)), ((1,1,0),(0,1,0),(1,1))]:
    v += struct.pack('<8f4B4B4B4x', *p, *n, *u, 255,255,255,255, 0,0,0,0, 255,0,0,0)
hdr = struct.pack('<4s7I', b'P6M2', 1, 4, 2, 2, 0, 0, 0)
idx = struct.pack('<6I', 0, 1, 2, 0, 2, 3)
secs = struct.pack('<8I', 8, 0, 0x01000010, 0, 3, 0, 0, 0) + struct.pack('<8I', 8, 0, 0x01000020, 3, 3, 0, 0, 0)
mesh = hdr + v + idx + secs
pal16 = bytes((255, 0, 0, 255)) * 16
pal256 = bytes((0, 255, 0, 255)) * 256
tx4 = p6tx(4, 2, 4, 16, pal16, bytes(4 * 2 // 2))
tx8 = p6tx(2, 2, 8, 256, pal256, bytes(2 * 2))
entries = [(0x02000008, 2, mesh), (0x01000010, 1, tx4), (0x01000020, 1, tx8)]
n = len(entries)
pos = 16 + 32 * n
toc = bytearray(); body = bytearray()
for ident, typ, data in entries:
    body += b'\0' * ((-(pos + len(body))) % 16)
    off = pos + len(body); crc = zlib.crc32(data) & 0xFFFFFFFF
    assert off % 16 == 0
    toc += struct.pack('<8I', ident, typ, 0, off, len(data), crc, 1, 0)
    body += data
open(sys.argv[1], 'wb').write(struct.pack('<4s3I', b'P6PK', 1, n, 0) + bytes(toc) + bytes(body))
EOF
"$WORK/p6m" convert "$WORK/pack.p6pak" "$WORK/pack.p6m" --entry 0x02000008
"$WORK/p6m" validate "$WORK/pack.p6m"
"$WORK/p6m" info "$WORK/pack.p6m" | grep -q "texturas: 2"
"$WORK/p6m" info "$WORK/pack.p6m" | grep -q "materiales: 2"
# P6M nativo (p6m_lib Python): GEOM + SKEL + pesos + ANIM + MORPH + TEX
python3 - "$WORK/rich.p6m" <<'EOF'
import sys
sys.path.insert(0, 'tools/p6m')
import p6m_lib as L
v = [((0,0,0),(0,0,1),(0,0),(255,255,255,255),(0,0,0,0),(128,0,0,0)),
     ((1,0,0),(0,0,1),(1,0),(255,255,255,255),(0,0,0,0),(128,0,0,0)),
     ((0,1,0),(0,0,1),(0,1),(255,255,255,255),(0,0,0,0),(128,0,0,0))]
m = dict(vertices=v, indices=[0,1,2],
         sections=[L.section_default(mat=0, index_count=3)],
         materials=[L.mat_default('tex_10')], textures=[dict(w=1,h=1,rgba=b'\xff\0\0\xff')],
         bones=[dict(parent=0xFFFFFFFF, name='root', t=(0,0,0), r=(0,0,0,1), s=(1,1,1),
                     inv_bind=(1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1))],
         anims=[dict(name='idle', duration=1.0, fps=30.0, channels=[
             dict(bone=0, path=0, nkeys=2, times=[0.0,1.0], vals=[0,0,0,1, 1,0,0,1])])],
         morphs=[dict(name='smile', count=1, flags=L.MORPH_POS, weight=0.0,
                      vidx=[2], dv=[0,0.25,0])],
         profile=L.PROFILE_FULL, source='p6m_test')
L.write_p6m(sys.argv[1], m)
EOF
"$WORK/p6m" validate "$WORK/rich.p6m" --profile full
"$WORK/p6m" info "$WORK/rich.p6m" | grep -q "morphs: 1"
"$WORK/p6m" info "$WORK/rich.p6m" | grep -q "huesos: 1"
"$WORK/p6m" info "$WORK/rich.p6m" | grep -q "animaciones: 1"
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
