#!/usr/bin/env python3
"""synth.py <out.bin>: escena de prueba para ge_replay sin datos del juego: dos triangulos 3D con
textura de cuadros con mipmaps, niebla, una luz direccional, mezcla y dithering sobre 5551."""
import struct, sys
def f24(x): return struct.unpack("<I", struct.pack("<f", x))[0] >> 8
def regs(*pairs): return struct.pack("<%dI" % len(pairs), *[(op << 24) | (a & 0xFFFFFF) for op, a in pairs])
setup = [(0x9C, 0x044000), (0x9D, 0x040200), (0xD2, 1), (0x9E, 0x088000), (0x9F, 0x040200),
         (0xD4, 0), (0xD5, (271 << 10) | 479), (0x12, 0x1E3), (0x50, 1),
         (0x42, f24(240)), (0x43, f24(-136)), (0x44, f24(-32767)),
         (0x45, f24(2048)), (0x46, f24(2048)), (0x47, f24(32767)),
         (0x4C, (2048 - 240) * 16), (0x4D, (2048 - 136) * 16),
         (0x1E, 1), (0xB8, 0x0606), (0xC3, 3), (0xC2, 0x20000), (0xC6, 0x106), (0xC8, 0), (0x21, 1), (0xDF, 0x32), (0xC7, 0), (0xC9, 0x100),
         (0x48, f24(1)), (0x49, f24(1)), (0x4A, 0), (0x4B, 0),
         (0x1F, 1), (0xCD, f24(1.5)), (0xCE, f24(0.4)), (0xCF, 0x604020),
         (0x20, 1), (0xE2, 0x1D0C), (0xE3, 0xF3E2), (0xE4, 0x0C1D), (0xE5, 0xE2F3),
         (0x17, 1), (0x18, 1), (0x5F, 0), (0x63, f24(0.3)), (0x64, f24(0.4)), (0x65, f24(0.85)),
         (0x90, 0xCCCCCC), (0x5C, 0x727272), (0x5D, 0xFF), (0x55, 0xFFFFFF), (0x56, 0xFFFFFF), (0x58, 0xFF)]
ident = [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0]
for n, d in ((0x3A, 0x3B), (0x3C, 0x3D)):
    setup += [(n, 0)] + [(d, f24(v)) for v in ident]
setup += [(0x3E, 0)] + [(0x3F, f24(v)) for v in (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)]
quad = [(-0.9, -0.9, 0.9, 0.013, 0.011), (0.9, -0.9, 0.9, 8.03, 0.011), (0.9, 0.9, -0.9, 8.03, 8.041),
        (-0.9, -0.9, 0.9, 0.013, 0.011), (0.9, 0.9, -0.9, 8.03, 8.041), (-0.9, 0.9, -0.9, 0.013, 8.041)]
verts = b"".join(struct.pack("<8f", u, v, 0, 0, 1, x, y, z) for x, y, z, u, v in quad)
tex = b"".join(struct.pack("<I", 0xFFE0E0E0 if (x // 8 + y // 8) & 1 else 0xFF308040)
               for y in range(64) for x in range(64))
def level(n):               # los niveles menores, promediando el anterior (cuadros de 8, 4 y 2 texels)
    w = 64 >> n
    return b"".join(struct.pack("<I", 0xFFE0E0E0 if ((x << n) // 8 + (y << n) // 8) & 1 else 0xFF308040)
                    for y in range(w) for x in range(w))
setup += [(0xA8, 64), (0xA9, 32), (0xAA, 16), (0xB9, 0x0505), (0xBA, 0x0404)]   # antes de las texturas
blocks = [(1, regs(*setup)), (2, verts), (0x10, tex), (0x11, level(1)), (0x12, level(2)), (1, regs((0x04, (3 << 16) | 6))),
          (9, struct.pack("<3I", 0x04044000, 512, 1))]
cmds, buf = b"", b""
for t, d in blocks:
    cmds += struct.pack("<BII", t, len(d), len(buf)); buf += d
open(sys.argv[1], "wb").write(struct.pack("<II", len(cmds) // 9, len(buf)) + cmds + buf)
