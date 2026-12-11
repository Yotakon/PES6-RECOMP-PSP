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
    ap.add_argument("--cuello-y", type=float, default=-1290.0,
                    help="altura del corte del cuello (con --solo-cabeza)")
    ap.add_argument("--cuello-radio", type=float, default=1000.0,
                    help="radio del corte circular del cuello (1000 = sin limite; manda el borde de la cabeza)")
    ap.add_argument("--solo-cabeza", action="store_true",
                    help="solo la malla 2 (cabeza); deja ojos/cejas del juego")
    a = ap.parse_args()

    mallas = fmdl(a.face)
    # las pestanas/lid van con OTRA textura (face_eyelash) y el contenedor admite
    # una sola; sin soporte multi-material se quedan fuera y no manchan el pomulo
    usadas = [0, 2] if a.solo_cabeza else [2, 4, 1, 3, 5, 6]
    Ps, Us, Fs, off = [], [], [], 0
    for i in usadas:
        P, U, I, mat = mallas[i]
        if P is None or U is None:
            print("aviso: malla", i, "sin posicion/UV, se omite")
            continue
        Q = transforma(P)
        T = I
        if a.solo_cabeza and i == 0:
            # de la malla de piel solo la cara y el cuello, con corte CIRCULAR
            # (radio alrededor del eje del cuello); el pecho/hombros fuera
            cen = Q[I].mean(1)
            rad = np.hypot(cen[:, 0], cen[:, 2])
            cara = cen[:, 1] > -1290          # cara: se queda entera
            cuello = (cen[:, 1] > a.cuello_y) & (rad < a.cuello_radio)   # cuello: tubo circular
            T = I[cara | cuello]
        Ps.append(Q)
        Us.append(U)
        Fs.append(T + off)
        off += len(Q)
    if not a.sin_dientes:
        Po, Uo, Io, mat = fmdl(a.oral)[0]
        Q = transforma(Po)
        Ps.append(Q)
        Us.append(Uo)
        Fs.append(Io + off)
    P = np.vstack(Ps)
    F = np.vstack(Fs)
    UV = np.vstack([U for U in Us])     # UV por vertice, como en el FMDL
    # reparto original: sin soldar ni recortar; cada malla conserva sus vertices
    ok = (F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 0] != F[:, 2])
    F = F[ok]
    # cerrar la cuenca del ojo en la cabeza (queda como piel; el globo va delante)
    E = {}
    for t in F:
        for k in range(3):
            e = tuple(sorted((int(t[k]), int(t[(k + 1) % 3]))))
            E[e] = E.get(e, 0) + 1
    ady = {}
    for ea, eb in ((a, b) for a, b in E if E[(a, b)] == 1):
        ady.setdefault(ea, []).append(eb)
        ady.setdefault(eb, []).append(ea)
    vistos = set()
    nuevos = []
    for va in ady:
        if va in vistos:
            continue
        loop, prev, cur = [va], None, va
        vistos.add(va)
        while True:
            nx = [x for x in ady.get(cur, []) if x != prev and x not in vistos]
            if not nx:
                break
            prev, cur = cur, nx[0]
            loop.append(cur)
            vistos.add(cur)
        if not (15 <= len(loop) <= 32):
            continue
        c = P[loop].mean(0)
        if not (-470 < c[1] < -280 and 60 < abs(c[2]) < 380):
            continue
        uv = UV[loop].mean(0)
        ci = len(P)
        P = np.vstack([P, c]);
        UV = np.vstack([UV, uv])
        for k in range(len(loop)):
            nuevos.append([ci, loop[k], loop[(k + 1) % len(loop)]])
    if nuevos:
        F = np.vstack([F, np.array(nuevos)])
        print("cuenca cerrada:", len(nuevos), "triangulos")
    N = normales(P, F)
    with open(a.salida, "wb") as o:
        o.write(b"P6M1" + struct.pack("<III", 1, len(P), len(F)))
        for i in range(len(P)):
            o.write(struct.pack("<8f", *P[i], *UV[i], *N[i]))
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
