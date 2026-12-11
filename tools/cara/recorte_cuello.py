#!/usr/bin/env python3
"""Recorta cabeza + cuello de una cara de PES 2021 por un plano de cuello.

Mejora sobre `portar_cara_2021.py`: en vez de recortar por el mentón con la
máscara de la cara, conserva la malla del cuello (malla 0 del FMDL) y corta por
un plano horizontal con **corte exacto de triángulos** (no se tiran triángulos
enteros: se parte la arista y se interpola la UV), así el borde queda recto.

Uso:
  recorte_cuello.py FACE_HIGH.fmdl SALIDA.obj [--corte-y -1500] [--sin-cabeza]
                    [--escala 7032.7] [--centro-x -349.9] [--centro-y -12315.3]

El plano es y = corte-y en coordenadas de la cara de PES 6 (+Y arriba, +X
delante). Imprime el anillo del corte (vértices, centro y radio) para ajustarlo
al cuello del cuerpo. La transformación por defecto (FMDL metros -> cara PES 6)
sale de las cajas de la cabeza de `face_high.fmdl` y de la entrada 2024 de
PES 6 PS2; se puede sobrescribir para otra cara.

Necesita numpy (para leer el FMDL). Formato y piezas: docs/49-cara-2021-pes6.md.
"""
import argparse
import math
import os
import struct
import sys

import numpy as np

# FMDL -> cara PES 6: x=lateral, y=arriba, z=delante -> x=delante, y=arriba, z=lateral
ESCALA = 7032.7
CENTRO = (-349.9, -12315.3, -31.6)


def fmdl(path):
    """Mallas del FMDL: lista de (P, U, I, material)."""
    d = open(path, "rb").read()
    desc = struct.unpack_from("<Q", d, 8)[0]
    n0, n1, o0, l0, o1 = struct.unpack_from("<IIIII", d, 32)
    S = {}
    for i in range(n0):
        t, c, o = struct.unpack_from("<HHI", d, desc + 8 * i)
        S[t] = (c, o0 + o)
    buf = None
    for i in range(n1):
        t, o, l = struct.unpack_from("<III", d, desc + 8 * n0 + 12 * i)
        if t == 2:
            buf = o1 + o
    bo = [struct.unpack_from("<III", d, S[14][1] + 16 * i) for i in range(S[14][0])]
    out = []
    for k in range(S[3][0]):
        p = S[3][1] + 48 * k
        mat = struct.unpack_from("<H", d, p + 4)[0]
        nv = struct.unpack_from("<H", d, p + 10)[0]
        first, nf = struct.unpack_from("<II", d, p + 16)
        nm, nvf, _, _, fm, fv = struct.unpack_from("<4B2H", d, S[9][1] + 8 * k)
        P = U = None
        for j in range(nm):
            bi, cnt, stride, typ, off = struct.unpack_from("<4BI", d, S[10][1] + 8 * (fm + j))
            for q in range(cnt):
                use, dt, vo = struct.unpack_from("<BBH", d, S[11][1] + 4 * fv)
                fv += 1
                base = buf + bo[bi][2] + off + vo
                if use in (0, 8):
                    code, ncomp = {1: ("<f4", 3), 6: ("<f2", 4), 7: ("<f2", 2)}[dt]
                    a = np.array([np.frombuffer(d, code, ncomp, base + stride * v) for v in range(nv)], float)
                    if use == 0:
                        P = a[:, :3]
                    else:
                        U = a[:, :2]
        fb = [b for b in bo if b[0] == 1][0]
        I = np.frombuffer(d, "<u2", nf, buf + fb[2] + 2 * first).reshape(-1, 3)
        out.append((P, U, I, mat))
    return out


def transforma(P, escala, centro):
    """FMDL (x lateral, y arriba, z delante) -> cara (x delante, y arriba, z lateral)."""
    return np.c_[P[:, 2], P[:, 1], P[:, 0]] * escala + np.array(centro, float)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("fmdl")
    ap.add_argument("salida")
    ap.add_argument("--corte-y", type=float, default=None,
                    help="plano del corte; por defecto borde de la cara (--rim-y) menos --solape")
    ap.add_argument("--rim-y", type=float, default=-1288.0,
                    help="borde inferior de la cabeza de PES 6 (entrada 2024: -1288)")
    ap.add_argument("--solape", type=float, default=12.0,
                    help="cuanto baja el corte por debajo del borde de la cara")
    ap.add_argument("--sin-cabeza", action="store_true", help="solo la malla del cuello (0)")
    ap.add_argument("--escala", type=float, default=ESCALA)
    ap.add_argument("--centro", default=",".join(str(x) for x in CENTRO))
    a = ap.parse_args()
    centro = [float(x) for x in a.centro.split(",")]
    if a.corte_y is None:
        a.corte_y = a.rim_y - a.solape
    print("corte y=%.1f (borde de la cara %.1f, solape %.1f)" % (a.corte_y, a.rim_y, a.solape))
    face = fmdl(a.fmdl)
    mallas = (0,) if a.sin_cabeza else (0, 2)
    Ps, Us, Fs, off = [], [], [], 0
    for i in mallas:
        P, U, I, mat = face[i]
        Q = transforma(P, a.escala, centro)
        Ps.append(Q)
        Us.append(U[I])
        Fs.append(I + off)
        off += len(Q)
    P = np.vstack(Ps)
    F = np.vstack(Fs)
    UV = np.vstack(Us)
    P, F = P.astype(float), F.astype(int)
    # soldar posiciones para que el corte no deje costuras
    key, inv = np.unique(np.round(P).astype(int), axis=0, return_inverse=True)
    P2 = key.astype(float)
    F2 = inv.ravel()[F]
    ok = (F2[:, 0] != F2[:, 1]) & (F2[:, 1] != F2[:, 2]) & (F2[:, 0] != F2[:, 2])
    print("antes del corte: %d vertices, %d triangulos" % (len(P2), int(ok.sum())))
    # recorte exacto: se hace por triángulos con UV por esquina
    F3, UV3 = F2[ok], UV[ok]
    # tabla de UV por vértice (la UV es única por posición en estas mallas)
    UVv = np.zeros((len(P2), 2))
    for t, uvt in zip(F3, UV3):
        for k in range(3):
            UVv[t[k]] = uvt[k]
    newP, newUV, newF = [], [], []
    for t in F3:
        ys = P2[t][:, 1]
        ins = ys >= a.corte_y
        n = int(ins.sum())
        if n == 0:
            continue
        if n == 3:
            base = len(newP)
            newP.extend([tuple(P2[i]) for i in t])
            newUV.extend([tuple(UVv[i]) for i in t])
            newF.append([base, base + 1, base + 2])
            continue
        # 1 o 2 dentro: se parte la arista que cruza; el polígono tiene 3 o 4
        poly, polyUV = [], []
        for k in range(3):
            i, j = int(t[k]), int(t[(k + 1) % 3])
            if ins[k]:
                poly.append(tuple(P2[i]))
                polyUV.append(tuple(UVv[i]))
            if ins[k] != ins[(k + 1) % 3]:
                yi, yj = ys[k], ys[(k + 1) % 3]
                u = (a.corte_y - yi) / (yj - yi) if abs(yj - yi) > 1e-9 else 0.0
                poly.append(tuple(P2[i] + (P2[j] - P2[i]) * u))
                polyUV.append(tuple(UVv[i] + (UVv[j] - UVv[i]) * u))
        base = len(newP)
        newP.extend(poly)
        newUV.extend(polyUV)
        for k in range(1, len(poly) - 1):
            newF.append([base, base + k, base + k + 1])
    print("despues del corte: %d vertices, %d triangulos" % (len(newP), len(newF)))
    ring = [p for p in newP if abs(p[1] - a.corte_y) < 1e-4]
    if ring:
        cx = sum(p[0] for p in ring) / len(ring)
        cz = sum(p[2] for p in ring) / len(ring)
        rs = [math.hypot(p[0] - cx, p[2] - cz) for p in ring]
        print("anillo del corte: %d vertices, centro (%.1f, %.1f), radio %.1f..%.1f (medio %.1f)" % (
            len(ring), cx, cz, min(rs), max(rs), sum(rs) / len(rs)))
    with open(a.salida, "w") as o:
        o.write("# recorte %s, corte y=%.1f\n" % (os.path.basename(a.fmdl), a.corte_y))
        for p, u in zip(newP, newUV):
            o.write("v %.4f %.4f %.4f\n" % p)
        for p, u in zip(newP, newUV):
            o.write("vt %.5f %.5f\n" % (u[0], 1.0 - u[1]))
        for t in newF:
            o.write("f %d/%d %d/%d %d/%d\n" % (t[0] + 1, t[0] + 1, t[1] + 1, t[1] + 1, t[2] + 1, t[2] + 1))
    print("escrito", a.salida)


if __name__ == "__main__":
    main()
