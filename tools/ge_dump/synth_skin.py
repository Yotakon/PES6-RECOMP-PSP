#!/usr/bin/env python3
"""synth_skin.py <out.bin>: una escena con un triangulo CON HUESOS (dos, mezclados con pesos),
iluminado y con niebla, para probar la etapa 2 de la transformacion en la GPU (PES6_GPU_XFORM=2):
el rasterizador de software hace el skinning en la CPU y es la referencia del de Vulkan."""
import struct, sys
def f24(x): return struct.unpack("<I", struct.pack("<f", x))[0] >> 8
def regs(*pairs): return struct.pack("<%dI" % len(pairs), *[(op << 24) | (a & 0xFFFFFF) for op, a in pairs])
import math
_c, _s = math.cos(math.radians(25)), math.sin(math.radians(25))
world = [_c, 0, -_s, 0, 1, 0, _s, 0, _c, 0.05, -0.1, 0.2]
view  = [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 2]
proj  = (1.28, 0, 0, 0, 0, 1.7, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1)
# bone 0: identity; bone 1: 0.6 to the right
b0 = [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0]
b1 = [1, 0, 0, 0, 1, 0, 0, 0, 1, 0.6, 0, 0]
setup = [(0x9C, 0x044000), (0x9D, 0x040200), (0xD2, 1), (0x9E, 0x088000), (0x9F, 0x040200),
         (0xD4, 0), (0xD5, (271 << 10) | 479),
         (0x42, f24(240)), (0x43, f24(-136)), (0x44, f24(-32767)),
         (0x45, f24(2048)), (0x46, f24(2048)), (0x47, f24(32767)),
         (0x4C, (2048 - 240) * 16), (0x4D, (2048 - 136) * 16),
         (0x1E, 1), (0xB8, 0x0606), (0xC3, 3), (0xC2, 0x20000), (0xC6, 0x106), (0xC8, 0), (0x21, 1),
         (0xDF, 0x32), (0xC7, 0), (0xC9, 0x100),
         (0x48, f24(1)), (0x49, f24(1)), (0x4A, 0), (0x4B, 0),
         (0x1F, 1), (0xCD, f24(1.5)), (0xCE, f24(0.4)), (0xCF, 0x604020),
         (0x20, 1), (0xE2, 0x1D0C), (0xE3, 0xF3E2), (0xE4, 0x0C1D), (0xE5, 0xE2F3),
         (0x17, 1), (0x18, 1), (0x5F, 0), (0x63, f24(0.3)), (0x64, f24(0.4)), (0x65, f24(0.85)),
         (0x90, 0xCCCCCC), (0x5C, 0x727272), (0x5D, 0xFF), (0x55, 0xFFFFFF), (0x56, 0xFFFFFF), (0x58, 0xFF)]
# VTYPE: tc float2, nrm float3, pos float3, weights float x2
VT = 3 | (3 << 5) | (3 << 7) | (3 << 9) | (1 << 14)
setup += [(0x12, VT)]
for n, d, m in ((0x3A, 0x3B, world), (0x3C, 0x3D, view)):
    setup += [(n, 0)] + [(d, f24(v)) for v in m]
setup += [(0x3E, 0)] + [(0x3F, f24(v)) for v in proj]
setup += [(0x2A, 0)] + [(0x2B, f24(v)) for v in b0]            # bone 0
setup += [(0x2A, 12)] + [(0x2B, f24(v)) for v in b1]           # bone 1
# weights that survive the 8-bit trip exactly
w0, w1 = 51 / 255.0, 204 / 255.0
tri = [(-0.9, -0.9, 0.9), (0.9, -0.9, 0.9), (0.0, 0.9, -0.9)]
verts = b"".join(struct.pack("<10f", w0, w1, 0.5, 0.5, 0.0, 0.0, 1.0, x, y, z) for x, y, z in tri)
tex = b"".join(struct.pack("<I", 0xFFE0E0E0 if (x // 8 + y // 8) & 1 else 0xFF308040)
               for y in range(64) for x in range(64))
def level(n):
    w = 64 >> n
    return b"".join(struct.pack("<I", 0xFFE0E0E0 if ((x << n) // 8 + (y << n) // 8) & 1 else 0xFF308040)
                    for y in range(w) for x in range(w))
setup += [(0xA8, 64), (0xA9, 32), (0xAA, 16), (0xB9, 0x0505), (0xBA, 0x0404)]
blocks = [(1, regs(*setup)), (2, verts), (0x10, tex), (0x11, level(1)), (0x12, level(2)),
          (1, regs((0x04, (3 << 16) | 3))), (9, struct.pack("<3I", 0x04044000, 512, 1))]
cmds, buf = b"", b""
for t, d in blocks:
    cmds += struct.pack("<BII", t, len(d), len(buf)); buf += d
open(sys.argv[1], "wb").write(struct.pack("<II", len(cmds) // 9, len(buf)) + cmds + buf)
