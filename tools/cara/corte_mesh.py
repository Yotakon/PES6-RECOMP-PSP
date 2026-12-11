#!/usr/bin/env python3
"""Corta un .mesh P6M1 por un plano horizontal (y) con aristas partidas.

Conserva la parte de arriba (y >= CORTE), parte los triángulos que cruzan con
UV interpolada y suelda los vértices del corte, así el borde queda limpio (sin
el zigzag de quitar triángulos enteros).

Uso: corte_mesh.py ENTRADA.mesh SALIDA.mesh --y -1290
"""
import argparse
import math
import struct
import sys


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("entrada")
    ap.add_argument("salida")
    ap.add_argument("--y", type=float, required=True)
    ap.add_argument("--abajo", action="store_true", help="conserva la parte de abajo")
    a = ap.parse_args()
    d = open(a.entrada, "rb").read()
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
    Y = a.y
    newV, newT, mapa = [], [], {}

    def idx(v):
        key = (round(v[0], 1), round(v[1], 1), round(v[2], 1), round(v[3], 3), round(v[4], 3))
        if key not in mapa:
            mapa[key] = len(newV)
            newV.append(v[:5] + [0.0, 0.0, 0.0])
        return mapa[key]

    for t in T:
        ys = [V[i][1] for i in t]
        ins = [(y >= Y) if not a.abajo else (y <= Y) for y in ys]
        n = sum(ins)
        if n == 0:
            continue
        if n == 3:
            newT.append([idx(V[i]) for i in t])
            continue
        poly = []
        for k in range(3):
            i, j = t[k], t[(k + 1) % 3]
            if ins[k]:
                poly.append(V[i])
            if ins[k] != ins[(k + 1) % 3]:
                u = (Y - ys[k]) / (ys[(k + 1) % 3] - ys[k])
                w = [V[i][m] + (V[j][m] - V[i][m]) * u for m in range(8)]
                w[1] = Y
                poly.append(w)
        ii = [idx(w) for w in poly]
        for k in range(1, len(ii) - 1):
            newT.append([ii[0], ii[k], ii[k + 1]])
    N = [[0.0, 0.0, 0.0] for _ in newV]
    for a0, b0, c0 in newT:
        ax, ay, az = (newV[b0][m] - newV[a0][m] for m in range(3))
        bx, by, bz = (newV[c0][m] - newV[a0][m] for m in range(3))
        nx, ny, nz = ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx
        for i in (a0, b0, c0):
            N[i][0] += nx
            N[i][1] += ny
            N[i][2] += nz
    for i, v in enumerate(newV):
        l = math.sqrt(N[i][0] ** 2 + N[i][1] ** 2 + N[i][2] ** 2) or 1.0
        v[5], v[6], v[7] = N[i][0] / l, N[i][1] / l, N[i][2] / l
    with open(a.salida, "wb") as o:
        o.write(b"P6M1" + struct.pack("<III", 1, len(newV), len(newT)))
        for v in newV:
            o.write(struct.pack("<8f", *v))
        for t in newT:
            o.write(struct.pack("<3I", *t))
    print("%s: %d v, %d t (corte y=%.1f%s)" % (a.salida, len(newV), len(newT), Y,
                                               " abajo" if a.abajo else ""))


if __name__ == "__main__":
    main()
