#!/usr/bin/env python3
"""Deforma una cara rigida de PES 6 PSP sobre una cabeza de PES 2021 sin mover los huecos de los ojos.

  psp_a_2021.py PSP_FACE.p6m CABEZA_2021.p6m SALIDA.p6m [--iter N] [--mezcla F] [--rigido]

- Lee P6M (y, por migracion, P6M1 .mesh) y escribe P6M v1; ya no escribe P6M1.
- La cabeza 2021 es la que manda: cada vertice del PSP se lleva al vertice mas cercano de la 2021,
  promediado con sus vecinos (varias pasadas) para que la piel no se arrugue.
- Los triangulos del PSP no cambian, asi que los **huecos de los ojos siguen donde estaban**.
- La UV de cada vertice pasa a ser la del vertice 2021 mas cercano: la malla muestrea el atlas de
  la cara 2021.
- `--rigido` solo ajusta escala/posicion por cajas (sin shrink-wrap), para comparar.
"""
import argparse
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402


def carga(path):
    d = open(path, "rb").read()
    if d[:4] == b"P6M ":
        m = P6M.read_p6m(d)
        v = np.array([list(x[0]) + list(x[2]) + list(x[1]) for x in m["vertices"]], dtype=np.float32)
        nt = len(m["indices"]) // 3
        f = np.array(m["indices"], dtype=np.uint32).reshape(nt, 3)
        return v, f
    if d[:4] != b"P6M1":
        sys.exit("%s: no es P6M ni P6M1 legado" % path)
    _v, nv, nt = struct.unpack_from("<III", d, 4)
    v = np.frombuffer(d, dtype="<f4", count=nv * 8, offset=16).reshape(nv, 8)
    f = np.frombuffer(d, dtype="<u4", count=nt * 3, offset=16 + nv * 32).reshape(nt, 3)
    return v, f


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("psp")
    ap.add_argument("cara")
    ap.add_argument("salida")
    ap.add_argument("--iter", type=int, default=6, help="pasadas del shrink-wrap")
    ap.add_argument("--mezcla", type=float, default=0.5, help="cuanto se acerca en cada pasada (0..1)")
    ap.add_argument("--rigido", action="store_true", help="solo escala/posicion por cajas")
    a = ap.parse_args()

    A, FA = carga(a.psp)          # cara de PSP (se deforma)
    B, FB = carga(a.cara)         # cabeza 2021 (manda)
    PA, PB = A[:, :3].astype(float), B[:, :3].astype(float)

    # 1) escala/posicion por cajas (las dos estan casi en el mismo espacio)
    la, lb = PA.max(0) - PA.min(0), PB.max(0) - PB.min(0)
    esc = np.where(la > 0, lb / np.maximum(la, 1e-9), 1.0)
    PA = (PA - PA.min(0)) * esc + PB.min(0)
    print("escala por cajas x %.3f y %.3f z %.3f" % tuple(esc))

    # vecinos del PSP (para suavizar)
    nbr = [[] for _ in range(len(PA))]
    for t in FA:
        for i in range(3):
            nbr[t[i]].append(t[(i + 1) % 3])
            nbr[t[(i + 1) % 3]].append(t[i])

    if not a.rigido:
        # 2) shrink-wrap: vertice mas cercano de la 2021, suavizado con los vecinos
        for it in range(a.iter):
            d2 = ((PA[:, None, :] - PB[None, :, :]) ** 2).sum(-1)
            near = PB[d2.argmin(1)]
            PA = PA * (1.0 - a.mezcla) + near * a.mezcla
            sm = PA.copy()
            for i, ns in enumerate(nbr):
                if ns:
                    sm[i] = 0.5 * PA[i] + 0.5 * PA[ns].mean(0)
            PA = sm
            err = np.sqrt(((PA - PB[((PA[:, None, :] - PB[None, :, :]) ** 2).sum(-1).argmin(1)]) ** 2).sum(1).mean())
            print("  pasada %d: distancia media a la cabeza %.1f" % (it + 1, err))

    # 3) UV: la del vertice 2021 mas cercano (la textura de Valderrama)
    d2 = ((PA[:, None, :] - PB[None, :, :]) ** 2).sum(-1)
    uv = B[d2.argmin(1)][:, 3:5]

    # 4) normales de la malla deformada
    P = PA
    N = np.zeros_like(P)
    fn = np.cross(P[FA[:, 1]] - P[FA[:, 0]], P[FA[:, 2]] - P[FA[:, 0]])
    for k in range(3):
        np.add.at(N, FA[:, k], fn)
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1
    N /= ln[:, None]

    verts = [(tuple(P[i]), tuple(N[i]), tuple(uv[i])) for i in range(len(P))]
    idx = [int(x) for t in FA for x in t]
    model = dict(vertices=verts, indices=idx,
                 sections=[P6M.section_default(node=8, mat=0, first_index=0, index_count=len(idx))],
                 materials=[P6M.mat_default()], textures=[],
                 profile=P6M.PROFILE_SIMPLE, source="psp_a_2021")
    blob = P6M.write_p6m(a.salida, model)
    print("%s: %d vertices, %d triangulos, %d B (huecos de PSP conservados)" % (
        a.salida, len(P), len(FA), len(blob)))


if __name__ == "__main__":
    main()
