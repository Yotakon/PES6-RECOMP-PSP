#!/usr/bin/env python3
"""Cara de PES 6 PC (.bin de Kitserver) -> malla P6M1 + atlas PNG para el port.

El .bin de PC ya esta en el espacio de la cara del juego (x adelante, y abajo, z lateral) y en
unidades de 1/16 de las int16 del GE, asi que solo hay que multiplicar por 16 y sacar la textura
(paleta de 256 + indices) a PNG.

  pc_face.py CARA.bin SALIDA.mesh [--atlas SALIDA.png]

El pelo de PC (hair/*.bin) se lee igual; ver tools/pes6_looks.py (pc_model).
"""
import argparse
import struct
import zlib

import numpy as np


def pc_face(path):
    """(vertices 8 floats, triangulos, textura RGBA o None) de una cara de PES 6 PC."""
    d = open(path, "rb").read()
    clen = struct.unpack_from("<I", d, 4)[0]
    z = zlib.decompress(d[32:32 + clen])
    n = struct.unpack_from("<I", z, 0)[0]
    offs = [struct.unpack_from("<I", z, 8 + 4 * k)[0] for k in range(n)] + [len(z)]
    m = z[offs[0]:offs[1]]
    vb, ib = struct.unpack_from("<II", m, 0x10)
    cnt, stride = struct.unpack_from("<HH", m, vb + 8)
    V = np.array([struct.unpack_from("<8f", m, vb + 16 + i * stride) for i in range(cnt)], float)
    k = struct.unpack_from("<H", m, ib)[0]
    ix = struct.unpack_from("<%dH" % k, m, ib + 2)
    T = [(ix[i], ix[i + 1], ix[i + 2]) if i % 2 == 0 else (ix[i + 1], ix[i], ix[i + 2])
         for i in range(k - 2) if len({ix[i], ix[i + 1], ix[i + 2]}) == 3 and max(ix[i:i + 3]) < cnt]
    tex = None
    for o in offs[1:-1]:
        t = z[o:]
        if t[:4] != b"\x94\x72\x85\x29":        # cabecera de imagen; no siempre es la parte 1
            continue
        px, pa, w, h = struct.unpack_from("<4H", t, 0x10)
        pal = [tuple(t[pa + 4 * i:pa + 4 * i + 4]) for i in range(256)]
        pal = [pal[(i & ~0x18) | (i & 8) << 1 | (i & 16) >> 1] for i in range(256)]
        tex = np.array([(r, g, b, min(255, a * 2)) for r, g, b, a in pal], np.uint8)[
            np.frombuffer(t[px:px + w * h], np.uint8)].reshape(h, w, 4)
        break
    return V, np.array(T, np.uint32), tex


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cara")
    ap.add_argument("salida")
    ap.add_argument("--atlas", help="PNG de salida del atlas")
    ap.add_argument("--unit", type=float, default=16.0, help="unidades de PC por unidad int16 (16 medido)")
    a = ap.parse_args()
    V, T, tex = pc_face(a.cara)
    P = V[:, :3] * a.unit
    N = V[:, 3:6] / np.maximum(np.linalg.norm(V[:, 3:6], axis=1), 1e-9)[:, None]
    UV = V[:, 6:8].copy()
    with open(a.salida, "wb") as o:
        o.write(b"P6M1" + struct.pack("<III", 1, len(P), len(T)))
        for i in range(len(P)):
            o.write(struct.pack("<8f", *P[i], *UV[i], *N[i]))
        for t in T:
            o.write(struct.pack("<3I", *t))
    print("%s: %d vertices, %d triangulos" % (a.salida, len(P), len(T)))
    if a.atlas:
        from PIL import Image
        im = Image.fromarray(tex if tex is not None else np.zeros((1, 1, 4), np.uint8))
        if max(im.size) > 512:
            im = im.resize((512, 512), Image.LANCZOS)
        im.save(a.atlas, "PNG")
        print("%s: %dx%d" % (a.atlas, im.width, im.height))


if __name__ == "__main__":
    main()
