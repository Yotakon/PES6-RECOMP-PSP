#!/usr/bin/env python3
"""Cara de PES 6 PC (.bin de Kitserver) -> malla P6M1 + atlas PNG para el port.

El .bin de PC ya esta en el espacio de la cara del juego (x adelante, y abajo, z lateral) y en
unidades de 1/16 de las int16 del GE, asi que solo hay que multiplicar por 16 y sacar la textura
(paleta de 256 + indices) a PNG.

  pc_face.py CARA.bin SALIDA.mesh [--atlas SALIDA.png] [--ojos-juego]

Si la cara trae gestos escribe tambien SALIDA.morf; va junto al .mesh y con el mismo nombre.
Todo sale del .bin. Con --ojos-juego, ojos e interior de la boca se pintan con la textura de cara del
juego (iris y dientes), porque en esa zona el .bin solo trae piel.

El pelo de PC (hair/*.bin) se lee igual; ver tools/pes6_looks.py (pc_model).
"""
import argparse
import os
import struct
import zlib

import numpy as np


def pc_strips(m, ib, cnt):
    """Triangulos de la cara: son varias tiras seguidas (ojos, boca, parpados y orejas, cabeza), con
    su numero de indices en la tabla de la cabecera. Leidas como una sola salen triangulos de mas
    que cruzan de un ojo a la boca."""
    k = struct.unpack_from("<H", m, ib)[0]
    ix = struct.unpack_from("<%dH" % k, m, ib + 2)
    tabla, total = struct.unpack_from("<II", m, 0x18)[0], 0
    largos = []
    for o in range(tabla, struct.unpack_from("<I", m, 0x10)[0] - 1, 2):
        if struct.unpack_from("<H", m, o)[0] == 0x0507:          # orden de dibujo: 07 05, indices
            largos.append(struct.unpack_from("<H", m, o + 2)[0])
    if not largos or sum(largos) != k:
        largos = [k]
    T = []
    for n in largos:
        s = ix[total:total + n]
        total += n
        T += [(s[i], s[i + 1], s[i + 2]) if i % 2 == 0 else (s[i + 1], s[i], s[i + 2])
              for i in range(n - 2) if len(set(s[i:i + 3])) == 3 and max(s[i:i + 3]) < cnt]
    return T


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
    T = pc_strips(m, ib, cnt)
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


def pc_morphs(path):
    """Los 15 gestos de la cara de PC: {gesto: (vertices, desplazamientos)}; van detras de los vertices."""
    d = open(path, "rb").read()
    z = zlib.decompress(d[32:32 + struct.unpack_from("<I", d, 4)[0]])
    n = struct.unpack_from("<I", z, 0)[0]
    offs = [struct.unpack_from("<I", z, 8 + 4 * k)[0] for k in range(n)] + [len(z)]
    m = z[offs[0]:offs[1]]
    vb = struct.unpack_from("<I", m, 0x10)[0]
    cnt, stride = struct.unpack_from("<HH", m, vb + 8)
    base = vb + 16 + cnt * stride
    if base + 4 > len(m) or struct.unpack_from("<I", m, base)[0] != 15:
        return {}
    out = {}
    for k in range(15):
        g, num, iv, dv = struct.unpack_from("<HHII", m, base + 4 + 12 * k)
        out[g] = (struct.unpack_from("<%dH" % num, m, base + iv),
                  [struct.unpack_from("<3f", m, base + dv + 12 * j) for j in range(num)])
    return out


def game_texture_tris(P, UV, T):
    """Triangulos de ojos e interior de la boca. PC y PSP los reparten igual en la textura, asi que el
    port los pinta con la del juego, que lleva iris y dientes (la del .bin ahi solo tiene piel)."""
    ok = ((UV[:, 0] >= 0.62) & (UV[:, 1] >= 0.64) & (P[:, 0] >= 300) & (P[:, 0] <= 760)
          & (np.abs(P[:, 2]) <= 330) & (P[:, 1] >= -620) & (P[:, 1] <= 0))
    return [i for i, t in enumerate(T) if ok[t].all()]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cara")
    ap.add_argument("salida")
    ap.add_argument("--atlas", help="PNG de salida del atlas")
    ap.add_argument("--unit", type=float, default=16.0, help="unidades de PC por unidad int16 (16 medido)")
    ap.add_argument("--ojos-juego", action="store_true", help="ojos y boca con la textura del juego")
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
    morphs = pc_morphs(a.cara)
    if morphs:
        morf = os.path.splitext(a.salida)[0] + ".morf"
        with open(morf, "wb") as o:
            o.write(b"P6MF" + struct.pack("<III", 1, len(P), 15))
            for g in range(15):
                iv, dv = morphs.get(g, ((), ()))
                o.write(struct.pack("<I", len(iv)))
                for v, delta in zip(iv, dv):
                    o.write(struct.pack("<I3f", v, *(c * a.unit for c in delta)))
            propios = game_texture_tris(P, UV, T) if a.ojos_juego else []
            o.write(struct.pack("<I%dI" % len(propios), len(propios), *propios))
        print("%s: %d gestos, %d triangulos de ojos y boca" % (morf, len(morphs), len(propios)))
    if a.atlas:
        from PIL import Image
        im = Image.fromarray(tex if tex is not None else np.zeros((1, 1, 4), np.uint8))
        if max(im.size) > 512:
            im = im.resize((512, 512), Image.LANCZOS)
        im.save(a.atlas, "PNG")
        print("%s: %dx%d" % (a.atlas, im.width, im.height))


if __name__ == "__main__":
    main()
