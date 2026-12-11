#!/usr/bin/env python3
"""Rellena la cuenca del ojo de un .mesh P6M1 con un globo propio.

El FMDL de PES 2021 no trae globo ocular (la oclusion es un billboard). Aqui se
genera una esfera pequena en la cuenca, con una textura de ojo propia (esclera,
iris y pupila) metida en un hueco libre del atlas; queda todo en un solo .mesh y
un solo .png.

Uso:
  globos.py ENTRADA.mesh ATLAS.png [--centro 733,-357,188] [--radio 60]
             [--salida SALIDA.mesh]

El centro/radio salen del borde de la cuenca (loop de 22 vertices de la cabeza
de Valderrama). Para otra cara hay que medirlos.
"""
import argparse
import math
import struct
import sys

from PIL import Image, ImageDraw


def leer_mesh(path):
    d = open(path, "rb").read()
    magic, ver, nv, nt = struct.unpack_from("<4sIII", d, 0)
    if magic != b"P6M1":
        sys.exit("no es P6M1")
    V = []
    o = 16
    for i in range(nv):
        V.append(list(struct.unpack_from("<8f", d, o)))
        o += 32
    T = []
    for i in range(nt):
        T.append(list(struct.unpack_from("<3I", d, o)))
        o += 12
    return V, T


def leer_atlas(path):
    """Atlas del mesh: PNG (o el .pam de antes, por si acaso)."""
    if path.lower().endswith(".png"):
        return Image.open(path).convert("RGBA"), b""
    d = open(path, "rb").read()
    i = d.find(b"ENDHDR\n") + 7
    w = h = 0
    for line in d[:i].split(b"\n"):
        p = line.split()
        if len(p) == 2 and p[0] == b"WIDTH":
            w = int(p[1])
        if len(p) == 2 and p[0] == b"HEIGHT":
            h = int(p[1])
    return Image.frombytes("RGBA", (w, h), d[i:]), d[:i]


def hueco_libre(im, tris_uv, lado=128):
    """Hueco de lado x lado sin ningun triangulo de UV (las UV van en 0..1)."""
    w, h = im.width, im.height
    usado = [[False] * w for _ in range(h)]
    for uvs in tris_uv:
        xs = [int(u * (w - 1)) for u, v in uvs]
        ys = [int(v * (h - 1)) for u, v in uvs]
        for y in range(max(0, min(ys)), min(h - 1, max(ys)) + 1):
            for x in range(max(0, min(xs)), min(w - 1, max(xs)) + 1):
                usado[y][x] = True
    for y in range(4, h - lado - 4, 16):
        for x in range(4, w - lado - 4, 16):
            libre = True
            for yy in range(y, y + lado, 8):
                for xx in range(x, x + lado, 8):
                    if usado[yy][xx]:
                        libre = False
                        break
                if not libre:
                    break
            if libre:
                return x, y
    return None


def textura_ojo(lado=128):
    im = Image.new("RGBA", (lado, lado), (245, 242, 238, 255))
    dr = ImageDraw.Draw(im)
    c = lado // 2
    dr.ellipse((c - 42, c - 42, c + 42, c + 42), fill=(92, 74, 50, 255), outline=(40, 30, 20, 255))
    dr.ellipse((c - 16, c - 16, c + 16, c + 16), fill=(12, 10, 8, 255))
    dr.ellipse((c - 28, c - 30, c - 12, c - 16), fill=(230, 230, 230, 255))
    return im


def esfera(cx, cy, cz, r, u0, v0, ulado, lado=12):
    """Esfera UV con la textura del ojo proyectada desde delante (+X)."""
    V, T = [], []
    an, ri = 12, 8
    for k in range(ri + 1):
        th = math.pi * k / ri
        for j in range(an):
            ph = 2 * math.pi * j / an
            x = cx + r * math.cos(th)
            y = cy + r * math.sin(th) * math.cos(ph)
            z = cz + r * math.sin(th) * math.sin(ph)
            dy = (y - cy) / (2 * r)
            dz = (z - cz) / (2 * r)
            u = u0 + (0.5 + dz) * ulado
            v = v0 + (0.5 - dy) * ulado
            V.append([x, y, z, u, v, math.cos(th), math.sin(th) * math.cos(ph), math.sin(th) * math.sin(ph)])
    for k in range(ri):
        for j in range(an):
            a = k * an + j
            b = k * an + (j + 1) % an
            c = (k + 1) * an + j
            d = (k + 1) * an + (j + 1) % an
            T.append([a, c, b])
            T.append([b, c, d])
    return V, T


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mesh")
    ap.add_argument("atlas")
    ap.add_argument("--centro", default="733,-357,188")
    ap.add_argument("--radio", type=float, default=60.0)
    ap.add_argument("--salida", default=None)
    a = ap.parse_args()
    cx, cy, cz = [float(x) for x in a.centro.split(",")]
    V, T = leer_mesh(a.mesh)
    tris_uv = [[(V[i][3], V[i][4]) for i in t] for t in T]
    im, cabeza = leer_atlas(a.atlas)
    lado = 128
    hueco = hueco_libre(im, tris_uv, lado)
    if not hueco:
        sys.exit("no hay hueco libre de 128x128 en el atlas")
    hx, hy = hueco
    ojo = textura_ojo(lado)
    im.paste(ojo, (hx, hy))
    # esfera en la cuenca, un poco hacia dentro (-X) para que el iris se vea por el hueco
    r = a.radio
    CE, TE = esfera(cx + 10, cy, cz, r, hx / im.width, hy / im.height, lado / im.width)
    base = len(V)
    V += CE
    T += [[t[0] + base, t[1] + base, t[2] + base] for t in TE]
    salida = a.salida or a.mesh
    with open(salida, "wb") as o:
        o.write(b"P6M1" + struct.pack("<III", 1, len(V), len(T)))
        for v in V:
            o.write(struct.pack("<8f", *v))
        for t in T:
            o.write(struct.pack("<3I", *t))
    png = salida.rsplit(".", 1)[0] + ".png"
    im.save(png, "PNG")
    print("%s: +%d v +%d t (globo r=%.0f en %s); atlas con el ojo en %d,%d" % (
        salida, len(CE), len(TE), r, a.centro, hx, hy))


if __name__ == "__main__":
    main()
