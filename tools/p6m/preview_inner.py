#!/usr/bin/env python3
"""Prepara un cuerpo P6M para previsualizar el inner (mangas interiores) de forma visible.

Uso:
  preview_inner.py CUERPO.p6m SALIDA.p6m [--color RRGGBB] [--kit PNG] [--gloves] [--help]

Copia el cuerpo y, si trae inner (nodo 0x65 cats 54/55), oculta la piel y las variantes
de manga que lo taparian (deja la manga corta exterior 0x68 cats 3/31 y las manos) y
pinta las piezas del inner (54/55/56) con la textura de arrugas de PES 2021
(`runtime/common/inner_shade.h`) tintada con el color de la manga. Con `--kit PNG`
(p. ej. un kit PNG de `kits.p6pak`) aplica ademas la textura real al nodo 0x68 y deja
solo las categorias visibles de un jugador de campo (mismo calculo que
`runtime/common/ps2vis.c`), con el color del inner tomado de la manga (como
`pes6_inner_dominant`). `--gloves` pone los guantes de frio de jugador de campo (nodo
0x7b cats 1/53, exclusivos del jugador; el portero usa el guante de portero deformable
de la entrada 5451) y oculta las manos. Sin `--gloves` deja la mano estatica del P6M solo
como referencia: en el juego el jugador de campo sin frio usa la mano deformable (5451
bloques 0/1). No modifica el archivo de entrada.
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


def vis_field_player():
    """Categorias visibles de un jugador de campo por defecto (pes6_ps2vis, role 0, o/p a 0)."""
    v = 0
    def show(c): nonlocal v; v |= 1 << c
    show(0)
    # manga corta: SHOW(3) + SHOW(31), munecas 34/35, cuello 40
    show(3); show(31); show(34); show(35); show(40)
    # camisa recogida (19), piernas 12, calcetines 5, cinta 21, pantalon 17
    show(19); show(12); show(5); show(21); show(17)
    # manos propias del modelo (BARE_HAND_CATS) y botas (PES6_STUDS=4 -> cat 52 + cat 0 base)
    show(2); show(42)
    return v


def kit_texels_shade(rgb, shade):
    r0, g0, b0 = (int(round(x * 255)) for x in rgb[:3])
    px = bytearray()
    for q in shade:
        px += bytes((min(255, r0 * q // 160), min(255, g0 * q // 160),
                     min(255, b0 * q // 160), 255))
    return bytes(px)


def sleeve_color_kit(kit, m):
    """Color dominante de la textura del kit en los triangulos de manga (0x68 cats 3/31)."""
    w, h = kit[0], kit[1]
    px = kit[2]
    V, I = m["vertices"], m["indices"]
    counts = {}
    sums = {}
    for sec in m["sections"]:
        if sec["node"] != 0x68 or sec["cat"] not in (3, 4, 31, 32, 33):
            continue
        ids = I[sec["first_index"]:sec["first_index"] + sec["index_count"]]
        for t in range(0, len(ids), 3):
            pts = [V[ids[t + k]][2] for k in range(3)]
            u = (pts[0][0] + pts[1][0] + pts[2][0]) / 3.0
            vv = (pts[0][1] + pts[1][1] + pts[2][1]) / 3.0
            x = int(u * w) % w
            y = int(vv * h) % h
            o = (y * w + x) * 4
            r, g, b = px[o], px[o + 1], px[o + 2]
            bkey = (r >> 4) | ((g >> 4) << 4) | ((b >> 4) << 8)
            counts[bkey] = counts.get(bkey, 0) + 1
            s = sums.setdefault(bkey, [0, 0, 0, 0])
            s[0] += r; s[1] += g; s[2] += b; s[3] += 1
    if not counts:
        return (0.75, 0.75, 0.75, 1.0)
    best = max(counts, key=counts.get)
    r, g, b, n = sums[best]
    return (r / n / 255.0, g / n / 255.0, b / n / 255.0, 1.0)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cuerpo", help="P6M FULL del cuerpo (p. ej. assets/bodies/body0996.p6m)")
    ap.add_argument("salida", help="P6M de previa de salida")
    ap.add_argument("--color", default=None, help="color RGB hexadecimal del inner (defecto e03030; con --kit, el de la manga)")
    ap.add_argument("--kit", default=None, help="PNG del kit (p. ej. all.png de kits.p6pak) para texturizar la previa")
    ap.add_argument("--gloves", action="store_true", help="guantes de frio de jugador de campo (nodo 0x7b cats 1/53); oculta manos")
    a = ap.parse_args()
    if a.color is not None:
        c = a.color.lstrip("#")
        if len(c) != 6:
            ap.error("--color espera RRGGBB")
        rgb = tuple(int(c[i:i + 2], 16) / 255.0 for i in (0, 2, 4)) + (1.0,)
    else:
        rgb = (0.88, 0.19, 0.19, 1.0)

    m = P.read_p6m_file(a.cuerpo)
    kit_png = None
    if a.kit:
        from PIL import Image
        kim = Image.open(a.kit).convert("RGBA")
        kit_png = (kim.width, kim.height, kim.tobytes())
        if a.color is None:
            rgb = sleeve_color_kit(kit_png, m)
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

    def clip_abs(ids, keep_le):
        """Recorta cada triangulo a |x| <= CUT (keep_le) o |x| >= CUT, como inner.c."""
        out = []
        for t in range(0, len(ids), 3):
            poly = [ids[t], ids[t + 1], ids[t + 2]]
            res = []
            for k in range(3):
                a, b = poly[k], poly[(k + 1) % 3]
                xi, xj = abs(V[a][0][0]), abs(V[b][0][0])
                ina = xi <= CUT if keep_le else xi >= CUT
                inb = xj <= CUT if keep_le else xj >= CUT
                if ina:
                    res.append(a)
                if ina != inb and xi != CUT and xj != CUT:
                    nv = len(V)
                    V.append(mixv(a, b, (CUT - xi) / (xj - xi)))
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

    mats = [P.mat_default()]
    mats[0]["base_color"] = (0.85, 0.88, 0.93, 1.0)
    skin_mat = len(mats)
    mats.append(P.mat_default(name="skin", base_color=(0.84, 0.65, 0.50, 1.0)))
    textures = []
    tex = None
    shade_path = os.path.normpath(os.path.join(HERE, "..", "..", "runtime", "common", "inner_shade.h"))
    if os.path.exists(shade_path):
        txt = open(shade_path).read()
        nums = [int(x) for x in re.findall(r"\b\d+\b", txt.split("{", 1)[1].rsplit("}", 1)[0])]
        if len(nums) == 256 * 128:
            tex = dict(w=256, h=128, rgba=kit_texels_shade(rgb, nums))
    if tex is not None:
        textures.append(tex)
        mats.append(P.mat_default(name="inner", tex=len(textures) - 1, base_color=(1.0, 1.0, 1.0, 1.0)))
    else:
        mats.append(P.mat_default(name="inner", base_color=rgb))
    mi = len(mats) - 1
    ki = -1
    if kit_png is not None:
        textures.append(dict(w=kit_png[0], h=kit_png[1], rgba=kit_png[2]))
        mats.append(P.mat_default(name="kit", tex=len(textures) - 1, base_color=(1.0, 1.0, 1.0, 1.0), atest=0))
        ki = len(mats) - 1
    mats.append(P.mat_default(name="boots", base_color=(0.28, 0.28, 0.30, 1.0)))
    bi = len(mats) - 1
    mats.append(P.mat_default(name="glove", base_color=(0.06, 0.06, 0.07, 1.0)))
    gi = len(mats) - 1
    bits = vis_field_player() if kit_png is not None else None

    keep = []
    hidden = 0
    for s in secs:
        k = s["first_index"]
        n = s["index_count"]
        ids = I[k:k + n]
        p = V[ids[0]][0]
        if s["node"] == 0x65 and s["cat"] in (3, 31, 34, 35, 54, 55):
            continue                              # se reemplazan por las piezas recortadas
        if bits is not None:
            nd, ct = s["node"], s["cat"]
            if nd == 0x65 and 41 <= ct <= 50:
                hidden += 1
                continue                          # mallas fijas de mano de la PSP
            if nd == 0x70:
                s = dict(s, mat=bi)
                if ct in (0, 52):
                    keep.append(s)
                continue
            if nd == 0x65 and a.gloves and ct in (2, 42):
                hidden += 1
                continue                          # manos desnudas: las tapa el guante
            if nd == 0x7b:
                if a.gloves and ct in (1, 53):
                    keep.append(dict(s, mat=gi))
                continue
            if nd in (0x6a, 0x6e, 0x71, 0x79, 0x7b, 0x7c, 0x41a):
                hidden += 1
                continue                          # numero/escudo/guante: usan otra textura
            if not ((bits >> ct) & 1):
                hidden += 1
                continue
            if nd == 0x68:
                s = dict(s, mat=ki)
            elif nd == 0x65 and ct not in (54, 55):
                s = dict(s, mat=skin_mat)
            keep.append(s)
            continue
        # guantes de frio (nodo 0x7b cats 1/53) y sin manos desnudas
        if a.gloves and s["node"] == 0x7b:
            if s["cat"] in (1, 53):
                keep.append(dict(s, mat=gi))
            continue
        if a.gloves and s["node"] == 0x65 and s["cat"] in (2, 42):
            continue
        # oculta variantes de manga/brazo que taparian el inner; deja manga corta 0x68 3/31
        pp = np.array([V[i][0] for i in ids], float)
        arm = pp[:, 1].min() < 645 and pp[:, 1].max() > 555 and (pp[:, 0].max() > 150 or pp[:, 0].min() < -150)
        is_short = s["node"] == 0x68 and s["cat"] in (3, 31)
        is_hand = ((s["node"] == 0x65 and s["cat"] in (2, 42, 36, 37)) or s["node"] == 0x71)
        if arm and not is_short and not is_hand:
            hidden += 1
            continue
        if s["node"] == 0x65:
            s = dict(s, mat=skin_mat)
        keep.append(s)

    # inner: |x| <= CUT (corte de la muneca); piel de muneca 34/35 -> 56 con |x| >= CUT
    in_tris = []
    sk_tris = []
    for s in inner_secs:
        ids = I[s["first_index"]:s["first_index"] + s["index_count"]]
        in_tris += clip_abs(ids, True)
    for s in secs:
        if s["node"] == 0x65 and s["cat"] in (34, 35):
            ids = I[s["first_index"]:s["first_index"] + s["index_count"]]
            sk_tris += clip_abs(ids, False)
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
    m["textures"] = textures
    P.write_p6m(a.salida, m)
    print("previa: %s -> %s (%d piezas inner, corte |x|<=%.0f, %d secciones de brazo ocultas)" %
          (a.cuerpo, a.salida, len(inner_secs), CUT, hidden + 4))


if __name__ == "__main__":
    main()
