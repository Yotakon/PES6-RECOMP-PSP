#!/usr/bin/env python3
"""Cara de PES 2021 -> malla del port PES6-RECOMP-PSP (sin limites de PSP).

Junta la cabeza (malla 2), los ojos (4), parpados/cejas (1,3,5,6) y los dientes
de oral.fmdl en un solo contenedor rigido al hueso de la cabeza, con las UV del
atlas de 2021; escribe tambien el atlas en PAM (RGBA, lo que lee el port).

Uso:
  fmdl_mesh.py FACE_HIGH.fmdl ORAL.fmdl ATLAS.png SALIDA.mesh [--sin-dientes]

Contenedor (little endian, "P6M1"):
  char magic[4] = "P6M1"
  u32 version = 1
  u32 nverts, u32 ntris
  vertice (32 B): f32 x,y,z,u,v,nx,ny,nz
  triangulo (12 B): u32 a,b,c
  (todo rigido al hueso de la cabeza; sin pesos)

Coordenadas: FMDL (x lateral, y arriba, z delante) -> cara del juego
(x delante, y arriba, z lateral) con la escala/centro medidos para PES 6.
Salida .pam: el atlas tal cual (RGBA).

Necesita numpy. Detalle: docs/49-cara-2021-pes6.md.
"""
import argparse
import struct
import sys

import numpy as np

ESCALA = 7032.7
CENTRO = (-349.9, -12315.3, -31.6)


def fmdl(path):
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
    return np.c_[P[:, 2], P[:, 1], P[:, 0]] * ESCALA + np.array(CENTRO, float)


def normales(P, F):
    n = np.zeros_like(P)
    fn = np.cross(P[F[:, 1]] - P[F[:, 0]], P[F[:, 2]] - P[F[:, 0]])
    for k in range(3):
        np.add.at(n, F[:, k], fn)
    l = np.linalg.norm(n, axis=1)
    l[l == 0] = 1
    return n / l[:, None]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("face")
    ap.add_argument("oral")
    ap.add_argument("atlas")
    ap.add_argument("salida")
    ap.add_argument("--sin-dientes", action="store_true")
    ap.add_argument("--solo-cabeza", action="store_true",
                    help="solo la malla 2 (cabeza); deja ojos/cejas del juego")
    a = ap.parse_args()

    mallas = fmdl(a.face)
    usadas = [2, 1, 3, 5, 6] if a.solo_cabeza else [2, 4, 1, 3, 5, 6]
    Ps, Us, Fs, off = [], [], [], 0
    for i in usadas:
        P, U, I, mat = mallas[i]
        if P is None or U is None:
            print("aviso: malla", i, "sin posicion/UV, se omite")
            continue
        Q = transforma(P)
        Ps.append(Q)
        Us.append(U[I])
        Fs.append(I + off)
        off += len(Q)
    if not a.sin_dientes:
        Po, Uo, Io, mat = fmdl(a.oral)[0]
        Q = transforma(Po)
        Ps.append(Q)
        Us.append(Uo[Io])
        Fs.append(Io + off)
    P = np.vstack(Ps)
    F = np.vstack(Fs)
    UV = np.vstack(Us)
    # soldar por posicion redondeada
    key, inv = np.unique(np.round(P).astype(np.int64), axis=0, return_inverse=True)
    inv = inv.ravel()
    F = inv[F]
    ok = (F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 0] != F[:, 2])
    F = F[ok]
    UVf = np.zeros((len(key), 2))
    for t, uvt in zip(F, UV[ok]):
        for k in range(3):
            UVf[t[k]] = uvt[k]
    P = key.astype(np.float64)
    # cerrar las cuencas de los ojos (el globo de 2021 es un billboard degenerado):
    # abanico al centro del borde, con la UV media (sale el ojo pintado del atlas)
    E = {}
    for t in F:
        for k in range(3):
            e = tuple(sorted((int(t[k]), int(t[(k + 1) % 3]))))
            E[e] = E.get(e, 0) + 1
    bnd = {e for e, n in E.items() if n == 1}
    ady = {}
    for ea, eb in bnd:
        ady.setdefault(ea, []).append(eb)
        ady.setdefault(eb, []).append(ea)
    usados = set()
    loops = []
    for va in ady:
        if va in usados:
            continue
        loop, prev, cur = [va], None, va
        usados.add(va)
        while True:
            nxt = [x for x in ady.get(cur, []) if x != prev and x not in usados]
            if not nxt:
                break
            prev, cur = cur, nxt[0]
            loop.append(cur)
            usados.add(cur)
        loops.append(loop)
    nuevos = []
    for loop in loops:
        if len(loop) < 5:
            continue
        c = P[loop].mean(0)
        if not (-950 < c[1] < -250 and 80 < abs(c[2]) < 520):
            continue                      # solo cuencas de ojos; no cuello/nuca
        uv = UVf[loop].mean(0)
        ci = len(P)
        P = np.vstack([P, c])
        UVf = np.vstack([UVf, uv])
        for k in range(len(loop)):
            nuevos.append([ci, loop[k], loop[(k + 1) % len(loop)]])
    if nuevos:
        F = np.vstack([F, np.array(nuevos)])
        print("cuencas cerradas:", len(nuevos), "triangulos")
    N = normales(P, F)
    with open(a.salida, "wb") as o:
        o.write(b"P6M1" + struct.pack("<III", 1, len(P), len(F)))
        for i in range(len(P)):
            o.write(struct.pack("<8f", *P[i], *UVf[i], *N[i]))
        for t in F:
            o.write(struct.pack("<3I", *t))
    print("%s: %d vertices, %d triangulos" % (a.salida, len(P), len(F)))

    # atlas -> PAM RGBA (lo que lee el port)
    from PIL import Image
    im = Image.open(a.atlas).convert("RGBA")
    pam = a.salida.rsplit(".", 1)[0] + ".pam"
    with open(pam, "wb") as o:
        o.write(("P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n" %
                 (im.width, im.height)).encode())
        o.write(im.tobytes())
    print("%s: %dx%d" % (pam, im.width, im.height))


if __name__ == "__main__":
    main()
