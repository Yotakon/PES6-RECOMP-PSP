#!/usr/bin/env python3
"""Prepara un cuerpo P6M para previsualizar el inner (mangas interiores) de forma visible.

Uso:
  preview_inner.py CUERPO.p6m SALIDA.p6m [--color RRGGBB] [--help]

Copia el cuerpo y, si trae inner (nodo 0x65 cats 54/55), oculta la piel y las variantes
de manga que lo taparian (deja la manga corta exterior 0x68 cats 3/31 y las manos) y
pinta las piezas del inner (54/55/56) con el color rojo y la textura de arrugas de
PES 2021 (`runtime/common/inner_shade.h`), como se ve la manga interior bajo una camiseta
de manga corta. No modifica el archivo de entrada.
Para la imagen:
  p6m render SALIDA.p6m previa.png --mode tex --dist 0.8 --size 900x900
"""
import argparse
import os
import re
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import numpy as np  # noqa: E402
import p6m_lib as P  # noqa: E402

INNER = (54, 55, 56)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cuerpo", help="P6M FULL del cuerpo (p. ej. assets/bodies/body0996.p6m)")
    ap.add_argument("salida", help="P6M de previa de salida")
    ap.add_argument("--color", default="e03030", help="color RGB hexadecimal del inner (defecto e03030)")
    a = ap.parse_args()
    c = a.color.lstrip("#")
    if len(c) != 6:
        ap.error("--color espera RRGGBB")
    rgb = tuple(int(c[i:i + 2], 16) / 255.0 for i in (0, 2, 4)) + (1.0,)

    m = P.read_p6m_file(a.cuerpo)
    V = np.array([v[0] for v in m["vertices"]], float)
    I = m["indices"]
    inner = [s for s in m["sections"] if s["node"] == 0x65 and s["cat"] in INNER[:2]]
    if not inner:
        sys.exit("%s: sin piezas inner 54/55 en el nodo 0x65" % a.cuerpo)
    mats = list(m.get("materials", []))
    if not mats:
        mats.append(P.mat_default())
    for s in mats:
        s["base_color"] = (0.85, 0.88, 0.93, 1.0)
    tex = None
    shade_path = os.path.normpath(os.path.join(HERE, "..", "..", "runtime", "common", "inner_shade.h"))
    if os.path.exists(shade_path):
        txt = open(shade_path).read()
        nums = [int(x) for x in re.findall(r"\b\d+\b", txt.split("{", 1)[1].rsplit("}", 1)[0])]
        if len(nums) == 256 * 128:
            px = bytearray()
            r0, g0, b0 = int(round(rgb[0] * 255)), int(round(rgb[1] * 255)), int(round(rgb[2] * 255))
            for q in nums:
                px += bytes((min(255, r0 * q // 160), min(255, g0 * q // 160),
                             min(255, b0 * q // 160), 255))
            tex = dict(w=256, h=128, rgba=bytes(px))
    if tex is not None:
        m["textures"] = [tex]
        mats.append(P.mat_default(name="inner", tex=0, base_color=(1.0, 1.0, 1.0, 1.0)))
    else:
        mats.append(P.mat_default(name="inner", base_color=rgb))
    mi = len(mats) - 1
    keep = []
    hidden = 0
    for s in m["sections"]:
        k = s["first_index"]
        n = s["index_count"]
        ids = I[k:k + n]
        p = V[ids]
        arm = p[:, 1].min() < 645 and p[:, 1].max() > 555 and (p[:, 0].max() > 150 or p[:, 0].min() < -150)
        is_inner = s["node"] == 0x65 and s["cat"] in INNER
        is_short_sleeve = s["node"] == 0x68 and s["cat"] in (3, 31)
        is_hand = ((s["node"] == 0x65 and s["cat"] in (2, 42, 36, 37)) or s["node"] == 0x71)
        if arm and not is_inner and not is_short_sleeve and not is_hand:
            hidden += 1
            continue
        if is_inner:
            s = dict(s, mat=mi)
        keep.append(s)
    m["sections"] = keep
    m["materials"] = mats
    P.write_p6m(a.salida, m)
    print("previa: %s -> %s (%d piezas inner resaltadas, %d secciones de brazo ocultas)" %
          (a.cuerpo, a.salida, len(inner), hidden))


if __name__ == "__main__":
    main()
