#!/usr/bin/env python3
"""Extrae de un cuerpo P6M una pieza (nodo/categoria PS2) a un P6M simple con textura.

Sirve p.ej. para sacar la pieza de cuello/pecho del cuerpo PS2 (nodo 0x65, cat 0) y
compararla con la pieza de cuello/pecho de un modelo PES 2021, o para texturizarla:

  pieza_cuerpo.py CUERPO.p6m SALIDA.p6m --node 0x65 --cat 0 [--textura PNG] [--uv-normaliza]

- `--node` admite hex (0x65) o decimal; `--cat` puede ser un valor o lista separada por comas
  (p.ej. 0,40); sin `--cat` salen todas las categorias del nodo.
- `--textura PNG` embebe la imagen como material/textura unica; `--uv-normaliza` lleva las
  UVs de la pieza a 0..1 para ver la textura entera sobre ella (comodo en comparativas).
- Escribe P6M SIMPLE (1 seccion, 1 material) con las normales originales del cuerpo.
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402


def parse_int(x):
    return int(str(x), 0)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("entrada", help="P6M del cuerpo (p.ej. tmp/shirt_tucked.p6m)")
    ap.add_argument("salida", help="P6M simple de salida")
    ap.add_argument("--node", default="0x65", help="id de nodo (hex o decimal; 0x65 = cuello/pecho PS2)")
    ap.add_argument("--cat", default="0", help="categoria o lista separada por comas (0 = cuello/pecho)")
    ap.add_argument("--textura", help="PNG a embeber como textura de la pieza")
    ap.add_argument("--uv-normaliza", action="store_true",
                    help="normalizar las UVs de la pieza a 0..1 (para aplicar la textura entera)")
    a = ap.parse_args()
    m = P6M.read_p6m_file(a.entrada)
    node = parse_int(a.node)
    cats = None if str(a.cat).strip() == "*" else {parse_int(x) for x in str(a.cat).split(",") if x.strip()}
    secs = [s for s in m.get("sections", [])
            if int(s.get("node", -1)) == node and (cats is None or int(s.get("cat", 0)) in cats)]
    if not secs:
        sys.exit("no encuentro secciones node=0x%x cat=%s en %s" % (node, a.cat, a.entrada))
    idx = m["indices"]
    V = m["vertices"]
    pos, nrm, uv, tris = [], [], [], []
    seen = {}
    for s in secs:
        a0 = int(s.get("first_index", 0))
        n = int(s.get("index_count", 0))
        for t in idx[a0:a0 + n]:
            if t not in seen:
                seen[t] = len(pos)
                pos.append(V[t][0])
                nrm.append(V[t][1])
                uv.append(V[t][2])
            off = seen[t]
            tris.append(off)
    P = np.array(pos, float)
    N = np.array(nrm, float)
    U = np.array(uv, float)
    I = np.array(tris, np.uint32).reshape(-1, 3)
    if len(I) == 0:
        sys.exit("la pieza no tiene triangulos")
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1.0
    N = N / ln[:, None]
    if a.uv_normaliza:
        lo = U.min(0)
        rg = np.where(U.max(0) - lo > 1e-9, U.max(0) - lo, 1.0)
        U = (U - lo) / rg
    textures, mats = [], []
    if a.textura:
        from PIL import Image
        im = Image.open(a.textura).convert("RGBA")
        textures.append(dict(w=im.width, h=im.height, rgba=im.tobytes()))
        mats.append(P6M.mat_default("pieza", tex=0, atest=0, blend=0))
    else:
        mats.append(P6M.mat_default("pieza", tex=-1, atest=0, blend=0,
                                    base_color=(0.75, 0.62, 0.55, 1.0)))
    verts = [(tuple(P[k]), tuple(N[k]), tuple(U[k]), (255, 255, 255, 255),
              (0, 0, 0, 0), (0, 0, 0, 0)) for k in range(len(P))]
    model = dict(vertices=verts, indices=[int(x) for x in I.ravel()],
                 sections=[P6M.section_default(node=node, cat=int(secs[0].get("cat", 0)), mat=0,
                                               first_index=0, index_count=int(I.size))],
                 materials=mats, textures=textures, bones=[], anims=[], morphs=[],
                 profile=P6M.PROFILE_SIMPLE, source="pieza_cuerpo:%s" % os.path.basename(a.entrada))
    blob = P6M.write_p6m(a.salida, model)
    print("%s: node 0x%x cat %s -> %d verts, %d tri, %d secciones de origen, %d B" % (
        a.salida, node, a.cat, len(P), len(I), len(secs), len(blob)))
    print("  bbox x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f" % (
        P[:, 0].min(), P[:, 0].max(), P[:, 1].min(), P[:, 1].max(), P[:, 2].min(), P[:, 2].max()))


if __name__ == "__main__":
    main()
