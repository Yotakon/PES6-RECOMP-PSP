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
    V = [tuple(v) for v in m["vertices"]]
    I = list(m["indices"])
    secs = m["sections"]
    CUT = 298.0                                  # INNER_CUFF de runtime/common/inner.h
    inner_secs = [s for s in secs if s["node"] == 0x65 and s["cat"] in (54, 55)]
    if not inner_secs:
        sys.exit("%s: sin piezas inner 54/55 en el nodo 0x65" % a.cuerpo)

    def mixv(a, b, t):
        va, vb = V[a], V[b]
        def lerp(x, y):
            if isinstance(x, (tuple, list)):
                return tuple(lerp(u, w) for u, w in zip(x, y))
            return x + (y - x) * t
        pos = tuple(lerp(va[0][k], vb[0][k]) for k in range(3))
        nrm = tuple(lerp(va[1][k], vb[1][k]) for k in range(3))
        uv = tuple(lerp(va[2][k], vb[2][k]) for k in range(2))
        rgba = tuple(int(round(lerp(va[3][k], vb[3][k]))) for k in range(4))
        return (pos, nrm, uv, rgba, va[4], va[5])

    def clip_side(ids, axis, sign, limit, keep_le):
        # polygon clip de cada triangulo contra axis*sign <= limit (keep_le) o >=
        out = []
        for t in range(0, len(ids), 3):
            poly = [ids[t], ids[t + 1], ids[t + 2]]
            res = []
            for k in range(len(poly)):
                a, b = poly[k], poly[(k + 1) % len(poly)]
                da = V[a][0][axis] * sign
                db = V[b][0][axis] * sign
                ina = da <= limit if keep_le else da >= limit
                inb = db <= limit if keep_le else db >= limit
                if ina:
                    res.append(a)
                if ina != inb:
                    den = db - da
                    tpar = (limit - da) / den if abs(den) > 1e-9 else 0.0
                    nv = len(V)
                    V.append(mixv(a, b, tpar))
                    res.append(nv)
            if len(res) < 3:
                continue
            for k in range(1, len(res) - 1):
                out += [res[0], res[k], res[k + 1]]
        return out

    def make_section(src, triangles, node, cat, mat):
        first = len(I)
        base = len(V)
        # remapea ids locales a globales (ids ya son globales; se anaden a I directamente)
        I.extend(triangles)
        return dict(src, node=node, cat=cat, mat=mat,
                    first_index=first, index_count=len(triangles))

    mats = list(m.get("materials", []))
    if not mats:
        mats.append(P.mat_default())
    for s in mats:
        s["base_color"] = (0.85, 0.88, 0.93, 1.0)
    skin_mat = len(mats)
    mats.append(P.mat_default(name="skin", base_color=(0.84, 0.65, 0.50, 1.0)))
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
    for s in secs:
        k = s["first_index"]
        n = s["index_count"]
        ids = I[k:k + n]
        p = V[ids[0]][0]
        if s["node"] == 0x65 and s["cat"] in (3, 31, 34, 35, 54, 55):
            continue                              # se reemplazan por las piezas recortadas
        # oculta variantes de manga/brazo que taparian el inner; deja manga corta 0x68 3/31
        pp = np.array([V[i][0] for i in ids], float)
        arm = pp[:, 1].min() < 645 and pp[:, 1].max() > 555 and (pp[:, 0].max() > 150 or pp[:, 0].min() < -150)
        is_short = s["node"] == 0x68 and s["cat"] in (3, 31)
        is_hand = ((s["node"] == 0x65 and s["cat"] in (2, 42, 36, 37)) or s["node"] == 0x71)
        if arm and not is_short and not is_hand:
            hidden += 1
            continue
        keep.append(s)

    # inner: |x| <= CUT (corte de la muneca); piel de muneca 34/35 -> 56 con |x| >= CUT
    in_tris = []
    sk_tris = []
    for s in inner_secs:
        ids = I[s["first_index"]:s["first_index"] + s["index_count"]]
        ta = clip_side(ids, 0, 1, CUT, True)
        tb = clip_side(ids, 0, -1, CUT, True)
        in_tris += ta + tb
    for s in secs:
        if s["node"] == 0x65 and s["cat"] in (34, 35):
            ids = I[s["first_index"]:s["first_index"] + s["index_count"]]
            ta = clip_side(ids, 0, 1, CUT, False)
            tb = clip_side(ids, 0, -1, CUT, False)
            sk_tris += ta + tb
    # nota: los vertices nuevos se añaden a V pero I se reconstruye desde keep; hay que
    # conservar los indices originales de las secciones que no cambian.
    newI = []
    newsecs = []
    for s in keep:
        st = len(newI)
        newI.extend(I[s["first_index"]:s["first_index"] + s["index_count"]])
        newsecs.append(dict(s, first_index=st))
    if sk_tris:
        st = len(newI)
        newI.extend(sk_tris)
        newsecs.append(dict(inner_secs[0], node=0x65, cat=56, mat=skin_mat,
                            first_index=st, index_count=len(sk_tris)))
    st = len(newI)
    newI.extend(in_tris)
    newsecs.append(dict(inner_secs[0], node=0x65, cat=54, mat=mi,
                        first_index=st, index_count=len(in_tris)))
    m["vertices"], m["indices"], m["sections"], m["materials"] = V, newI, newsecs, mats
    P.write_p6m(a.salida, m)
    print("previa: %s -> %s (%d piezas inner, corte |x|<=%.0f, %d secciones de brazo ocultas)" %
          (a.cuerpo, a.salida, len(inner_secs), CUT, hidden + 4))


if __name__ == "__main__":
    main()
