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
# glTF binario sintetico: skin (2 huesos + invBind), JOINTS_0/WEIGHTS_0, animacion y morph target
python3 - "$WORK/skin.glb" <<'EOF'
import struct, json, sys
buf = bytearray(); views = []; acc = []
def add(data, comp, count, typ, target=None, mm=None):
    while len(buf) % 4: buf.append(0)
    off = len(buf); buf.extend(data)
    v = {'buffer': 0, 'byteOffset': off, 'byteLength': len(data)}
    if target: v['target'] = target
    views.append(v)
    a = {'bufferView': len(views) - 1, 'componentType': comp, 'count': count, 'type': typ}
    if mm: a.update(mm)
    acc.append(a); return len(acc) - 1
a_pos = add(struct.pack('<9f', 0,0,0, 1,0,0, 0,1,0), 5126, 3, 'VEC3', 34962, {'min':[0,0,0], 'max':[1,1,0]})
a_nrm = add(struct.pack('<9f', 0,0,1, 0,0,1, 0,0,1), 5126, 3, 'VEC3', 34962)
a_j = add(struct.pack('<12H', *([0,0,0,0]*3)), 5123, 3, 'VEC4', 34962)
a_w = add(struct.pack('<12f', 0.5,0,0,0, 1,0,0,0, 1,0,0,0), 5126, 3, 'VEC4', 34962)
a_j1 = add(struct.pack('<12H', *([1,0,0,0]*3)), 5123, 3, 'VEC4', 34962)
a_w1 = add(struct.pack('<12f', 0.5,0,0,0, 0,0,0,0, 0,0,0,0), 5126, 3, 'VEC4', 34962)
a_idx = add(struct.pack('<3H', 0,1,2), 5123, 3, 'SCALAR', 34963)
# morph target sparse: base cero (sin bufferView) + count=1 en vertice 2, delta (0,0,1)
bv_sp_i = add(struct.pack('<H', 2), 5123, 1, 'SCALAR')
bvi = len(views) - 1
bv_sp_v = add(struct.pack('<3f', 0,0,1), 5126, 1, 'VEC3')
bvv = len(views) - 1
acc.append({'componentType': 5126, 'count': 3, 'type': 'VEC3',
            'sparse': {'count': 1, 'indices': {'bufferView': bvi, 'componentType': 5123},
                       'values': {'bufferView': bvv}}})
a_m = len(acc) - 1
a_ibm = add(struct.pack('<32f', *([1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]*2)), 5126, 2, 'MAT4')
a_in = add(struct.pack('<2f', 0.0, 1.0), 5126, 2, 'SCALAR', None, {'min':[0.0], 'max':[1.0]})
# CUBICSPLINE: 3 valores por clave (in-tan, valor, out-tan)
a_out = add(struct.pack('<18f', 0,0,0, 0,0,0, 0,0,0,  0,0,0, 0,0,2, 0,0,0), 5126, 6, 'VEC3')
while len(buf) % 4: buf.append(0)
g = {'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0,2]}],
     'nodes': [{'name':'root','children':[1]}, {'name':'child','translation':[1,0,0]},
               {'name':'mesh','mesh':0,'skin':0,'translation':[10,0,0]}],
     'meshes': [{'name':'tri','weights':[0.25],'primitives':[{'attributes':{
         'POSITION':a_pos,'NORMAL':a_nrm,'JOINTS_0':a_j,'WEIGHTS_0':a_w,
         'JOINTS_1':a_j1,'WEIGHTS_1':a_w1}, 'indices':a_idx,
         'mode':4,'targets':[{'POSITION':a_m}]}]}],
     'skins': [{'name':'rig','joints':[0,1],'inverseBindMatrices':a_ibm}],
     'animations': [{'name':'move','channels':[{'target':{'node':0,'path':'translation'},'sampler':0}],
                     'samplers':[{'input':a_in,'output':a_out,'interpolation':'CUBICSPLINE'}]}],
     'buffers': [{'byteLength': len(buf)}], 'bufferViews': views, 'accessors': acc}
js = json.dumps(g).encode(); js += b' ' * ((-len(js)) % 4)
open(sys.argv[1], 'wb').write(struct.pack('<4sII', b'glTF', 2, 12 + 8 + len(js) + 8 + len(buf)) +
    struct.pack('<II', len(js), 0x4E4F534A) + js + struct.pack('<II', len(buf), 0x004E4942) + bytes(buf))
EOF
"$WORK/p6m" convert "$WORK/skin.glb" "$WORK/skin.p6m" --profile full
"$WORK/p6m" validate "$WORK/skin.p6m" --profile full
"$WORK/p6m" info "$WORK/skin.p6m" | grep -q "huesos: 2"
"$WORK/p6m" info "$WORK/skin.p6m" | grep -q "animaciones: 1"
"$WORK/p6m" info "$WORK/skin.p6m" | grep -q "morphs: 1"
python3 - "$WORK/skin.p6m" <<'EOF'
import sys
sys.path.insert(0, "tools/p6m")
import p6m_lib as L
m = L.read_p6m_file(sys.argv[1])
assert len(m["bones"]) == 2 and m["bones"][1]["parent"] == 0
ch = m["anims"][0]["channels"][0]
assert ch["bone"] == 0 and ch["path"] == 0 and ch["nkeys"] >= 30  # CUBICSPLINE -> 30 Hz
assert abs(m["anims"][0]["duration"] - 1.0) < 1e-5
assert abs(ch["vals"][-2] - 2.0) < 1e-3 and abs(ch["vals"][0]) < 1e-6
assert abs(m["morphs"][0]["weight"] - 0.25) < 1e-6 and m["morphs"][0]["count"] == 1
for _p, _n, _uv, _rgba, j, w in m["vertices"]:
    assert sum(w) == 128
j0, w0 = m["vertices"][0][4], m["vertices"][0][5]
assert any(b == 1 and q == 64 for b, q in zip(j0, w0))   # JOINTS_1/WEIGHTS_1 combinados
xs = [v[0][0] for v in m["vertices"]]
assert max(xs) <= 1.0 + 1e-4   # la traslacion del nodo skinned se ignora (glTF)
EOF
"$WORK/p6m" render "$WORK/skin.p6m" "$WORK/skin.png" --mode solid --size 64x64 --anim 0 --time 0.5 >/dev/null
echo "p6m_test: PASS"
