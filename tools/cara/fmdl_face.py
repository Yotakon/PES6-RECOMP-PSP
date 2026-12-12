#!/usr/bin/env python3
"""Cara de PES 2021 (FMDL) -> malla P6M1 para el port, sin pecho ni cuello.

Junta las piezas de la cara que van rigidas al hueso de la cabeza y descarta la malla 0
(pecho/cuello), salvo su pieza de fondo de cuenca, que es la que tapa el recorte del pomulo.
Corta por un plano bajo el menton con interpolacion de UV, relaja el anillo del corte y lo
tapa con un abanico, para que el borde quede limpio como en la cara de PES 6 PC.

  fmdl_face.py FACE_HIGH.fmdl ORAL.fmdl SALIDA.mesh [--corte-y -1035] [--sin-fondo] [--sin-oral]

Piezas (face_high.fmdl, medidas con el mod de Valderrama):
  0 cuello/pecho (se descarta) + fondo de cuenca (se conserva)
  1, 3, 5 pestanas, cejas y parpados   2 cabeza   4 ojos (formato *half*: no se leen aun)
  6 fondo/oclusion de la cuenca
oral.fmdl: dientes y boca interior.

Salida P6M1 (docs/49): "P6M1", u32 version, u32 nverts, u32 ntris; vertice de 32 B
(x,y,z,u,v,nx,ny,nz) y triangulo de 12 B. Unidades de la cara (int16 del GE).
"""
import argparse
import math
import struct
import sys

import numpy as np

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


def transforma(P):
    """FMDL (x lateral, y arriba, z delante) -> cara del juego (x delante, y arriba, z lateral)."""
    return np.c_[P[:, 2], P[:, 1], P[:, 0]] * ESCALA + np.array(CENTRO, float)


def componentes(Q, I):
    """Componentes conexas de la malla: lista de listas de indices de vertice."""
    par = list(range(len(Q)))

    def f(a):
        while par[a] != a:
            par[a] = par[par[a]]
            a = par[a]
        return a

    for t in I:
        for k in (1, 2):
            par[f(t[k])] = f(t[0])
    comp = {}
    for i in range(len(Q)):
        comp.setdefault(f(i), []).append(i)
    return list(comp.values())


def fondo_cuenca(M):
    """La pieza de la malla 0 que no es pecho/cuello: la que llega mas arriba (la cuenca)."""
    P0 = transforma(M[0][0])
    keep = max(componentes(P0, M[0][2]), key=lambda vs: P0[vs][:, 1].max())
    sel = np.zeros(len(P0), bool)
    sel[keep] = True
    tri = M[0][2][sel[M[0][2]].all(1)]
    return P0, M[0][1], tri, keep


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("fmdl", help="face_high.fmdl")
    ap.add_argument("oral", nargs="?", help="oral.fmdl (dientes); '-' para no incluirlo")
    ap.add_argument("salida", help="salida .mesh (P6M1)")
    ap.add_argument("--corte-y", type=float, default=-1035.0, help="plano del corte (unidades de la cara)")
    ap.add_argument("--sin-fondo", action="store_true", help="no incluir el fondo de la cuenca")
    ap.add_argument("--atlas", help="PNG del atlas (se copia a <salida>.png, 512 de lado como mucho)")
    a = ap.parse_args()
    M = fmdl(a.fmdl)
    piezas = [2, 1, 3, 5, 6]
    Ps, Us, Is, off = [], [], [], 0
    for mi in piezas:
        Ps.append(transforma(M[mi][0]))
        Us.append(M[mi][1])
        Is.append(M[mi][2] + off)
        off += len(M[mi][0])
    if not a.sin_fondo:
        f = fondo_cuenca(M)
        if f is None:
            print("aviso: no hay pieza de fondo de cuenca", file=sys.stderr)
        else:
            P0, U0, tri, keep = f
            Ps.append(P0)
            Us.append(U0)
            Is.append(tri + off)
            off += len(P0)
    if a.oral and a.oral != "-":
        O = fmdl(a.oral)[0]
        Ps.append(transforma(O[0]))
        Us.append(O[1])
        Is.append(O[2] + off)
        off += len(O[0])
    P, UV, I = np.vstack(Ps), np.vstack(Us), np.vstack(Is)

    V, VU, F, key = [], [], [], {}

    def vid(p, u):
        k = (round(p[0], 1), round(p[1], 1), round(p[2], 1), round(u[0], 3), round(u[1], 3))
        if k not in key:
            key[k] = len(V)
            V.append(p)
            VU.append(u)
        return key[k]

    for t in I:
        ys = P[t][:, 1]
        ins = ys >= a.corte_y
        n = int(ins.sum())
        if n == 0:
            continue
        if n == 3:
            F.append([vid(P[i], UV[i]) for i in t])
            continue
        poly, polyU = [], []
        for k in range(3):
            i, j = int(t[k]), int(t[(k + 1) % 3])
            if ins[k]:
                poly.append(P[i])
                polyU.append(UV[i])
            if ins[k] != ins[(k + 1) % 3]:
                u = (a.corte_y - ys[k]) / (ys[(k + 1) % 3] - ys[k])
                poly.append(P[i] + (P[j] - P[i]) * u)
                polyU.append(UV[i] + (UV[j] - UV[i]) * u)
        for k in range(1, len(poly) - 1):
            F.append([vid(poly[0], polyU[0]), vid(poly[k], polyU[k]), vid(poly[k + 1], polyU[k + 1])])
    V, VU, F = np.array(V), np.array(VU), np.array(F)

    e = np.sort(np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]]), axis=1)
    uq, cnt = np.unique(e, axis=0, return_counts=True)
    ring = [i for i in np.unique(uq[cnt == 1].ravel()) if abs(V[i, 1] - a.corte_y) < 1e-3]
    for _ in range(6):
        nb = {i: [] for i in ring}
        for x, y in uq[cnt == 1]:
            if x in nb:
                nb[x].append(y)
            if y in nb:
                nb[y].append(x)
        for i in ring:
            if nb[i]:
                V[i] = 0.5 * V[i] + 0.25 * (V[nb[i][0]] + V[nb[i][1]])
    if ring:
        cen = V[ring].mean(0)
        cuv = VU[ring].mean(0)
        ci = len(V)
        V = np.vstack([V, cen])
        VU = np.vstack([VU, cuv])
        ang = np.arctan2(V[ring][:, 2] - cen[2], V[ring][:, 0] - cen[0])
        order = np.array(ring)[np.argsort(ang)]
        for k in range(len(order)):
            F = np.vstack([F, [ci, order[(k + 1) % len(order)], order[k]]])

    N = np.zeros_like(V)
    fn = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    for k in range(3):
        np.add.at(N, F[:, k], fn)
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1
    N /= ln[:, None]

    with open(a.salida, "wb") as o:
        o.write(b"P6M1" + struct.pack("<III", 1, len(V), len(F)))
        for i in range(len(V)):
            o.write(struct.pack("<8f", *V[i], *VU[i], *N[i]))
        for t in F:
            o.write(struct.pack("<3I", *t))
    print("%s: %d vertices, %d triangulos; corte y=%.0f, anillo %d" % (a.salida, len(V), len(F), a.corte_y, len(ring)))
    if a.atlas:
        from PIL import Image
        im = Image.open(a.atlas).convert("RGBA")
        if max(im.size) > 512:
            im = im.resize((512, 512), Image.LANCZOS)
        png = a.salida.rsplit(".", 1)[0] + ".png"
        im.save(png, "PNG")
        print("%s: %dx%d" % (png, im.width, im.height))


if __name__ == "__main__":
    main()
