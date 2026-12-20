#!/usr/bin/env python3
"""Pelo de PES 2021 (hair_high.fmdl) -> modelo P6M para el port.

Para la importacion por defecto de un modelo PES 2021 completo usar fmdl_cabeza.py o
pes2021_a_p6m.py (pelo 1024, alpha-test GEQUAL 64, junto a cara+cuello); este script queda
para pruebas del pelo suelto.

Junta las cuatro mallas del FMDL del pelo (materiales 0-3, un solo atlas difuso) y escribe
P6M con sus UV; si se pasa --atlas (hair_parts_bsm_alp.ftex -> PNG, ver ftex_png.py) lo embebe
como TEX. Ya no se escribe P6M1 ni un PNG aparte.

  fmdl_pelo.py HAIR_HIGH.fmdl SALIDA.p6m [--atlas ATLAS.png]

El pelo se dibuja con la matriz del hueso de la cabeza, como la cara (docs/49). Los mechones
son tarjetas planas: el GE tiene que hacer alpha test con el alfa del atlas.
"""
import argparse
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

ESCALA = 7032.7
CENTRO = (-349.9, -12315.3, -31.6)


def fmdl(path, con_normales=False):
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
        P = U = N = None
        for j in range(nm):
            bi, cnt, stride, typ, off = struct.unpack_from("<4BI", d, S[10][1] + 8 * (fm + j))
            for q in range(cnt):
                use, dt, vo = struct.unpack_from("<BBH", d, S[11][1] + 4 * fv)
                fv += 1
                base = buf + bo[bi][2] + off + vo
                if use in (0, 8) or (con_normales and use == 2):
                    code, ncomp = {1: ("<f4", 3), 6: ("<f2", 4), 7: ("<f2", 2)}[dt]
                    a = np.array([np.frombuffer(d, code, ncomp, base + stride * v) for v in range(nv)], float)
                    if use == 0:
                        P = a[:, :3]
                    elif use == 8:
                        U = a[:, :2]
                    else:
                        N = a[:, :3]
        if con_normales and N is None:
            raise SystemExit("FMDL %s malla %d sin normales autoradas (use=2)" % (path, k))
        fb = [b for b in bo if b[0] == 1][0]
        I = np.frombuffer(d, "<u2", nf, buf + fb[2] + 2 * first).reshape(-1, 3)
        out.append((P, U, I, mat, N) if con_normales else (P, U, I, mat))
    return out


def transforma(P):
    return np.c_[P[:, 2], P[:, 1], P[:, 0]] * ESCALA + np.array(CENTRO, float)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("fmdl")
    ap.add_argument("salida", help="salida .p6m")
    ap.add_argument("--atlas", help="PNG del atlas a embeber como TEX")
    ap.add_argument("--alinea", help="face_high.fmdl: usa su menton/coronilla para el mismo "
                                     "espacio que la cara (menton +222, coronilla -1320)")
    a = ap.parse_args()
    M = fmdl(a.fmdl, con_normales=True)
    if a.alinea:                        # la cara manda: mismo espejo y escala que ella
        F = fmdl(a.alinea)
        Fy = transforma(F[2][0])[:, 1]
        chin, crown = float(Fy.min()), float(Fy.max())
        esc = (222.0 + 1320.0) / (crown - chin) if crown > chin else 1.0
    else:
        chin, crown, esc = None, None, 1.0
    Ps, Us, Is, Ns, off = [], [], [], [], 0
    for P, U, I, mat, Nraw in M:
        Q = transforma(P)
        Nf = np.column_stack([Nraw[:, 2], Nraw[:, 1], Nraw[:, 0]])
        if a.alinea:
            Q[:, 1] = 222.0 - (Q[:, 1] - chin) * esc
            Nf = Nf.copy(); Nf[:, 1] /= -esc
        ln = np.linalg.norm(Nf, axis=1)
        if not np.isfinite(ln).all() or (ln <= 0).any():
            raise SystemExit("normal autorada nula o no finita en pelo")
        Ps.append(Q)
        Us.append(U)
        Is.append(I + off)
        Ns.append(Nf / ln[:, None])
        off += len(P)
    P, UV, F, N = np.vstack(Ps), np.vstack(Us), np.vstack(Is), np.vstack(Ns)
    textures = []
    mat = P6M.mat_default("default", tex=-1)
    if a.atlas:
        from PIL import Image
        im = Image.open(a.atlas).convert("RGBA")
        if max(im.size) > 512:
            im = im.resize((512, 512), Image.LANCZOS)
        mat["tex"] = 0
        textures.append(dict(w=im.width, h=im.height, rgba=im.tobytes()))
        print("atlas embebido: %dx%d" % (im.width, im.height))
    verts = [(tuple(P[i]), tuple(N[i]), tuple(UV[i])) for i in range(len(P))]
    idx = [int(x) for t in F for x in t]
    model = dict(vertices=verts, indices=idx,
                 sections=[P6M.section_default(node=8, mat=0, first_index=0, index_count=len(idx))],
                 materials=[mat], textures=textures,
                 profile=P6M.PROFILE_SIMPLE, source="fmdl_pelo:%s" % a.fmdl)
    blob = P6M.write_p6m(a.salida, model)
    print("%s: %d vertices, %d triangulos, %d B" % (a.salida, len(P), len(F), len(blob)))


if __name__ == "__main__":
    main()
