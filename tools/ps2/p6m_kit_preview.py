#!/usr/bin/env python3
"""Aplica la textura de un kit a un cuerpo P6M y escribe una copia texturada para previa.

Uso:
  p6m_kit_preview.py CUERPO.p6m KIT_IMG -o SALIDA.p6m [--cats 0,4,20] [--help]

La textura se embebe como bloque TEX del P6M y se enlaza en los materiales de kit
por defecto (camisa, cuello, camisa encajada, pantalon, pantalon .001, medias y
manga). Los materiales no texturados reciben un color plano para la previa:
piel (arm_mat*, thigh_mat, skin_dirt), camiseta interior (accessory) y botas
(basic_L_fx). Con --cats se dejan solo las secciones cuya categoria PES 6 este en
la lista (p. ej. 0,4,20 suelta manga larga; 0,3,20 suelta manga corta;
0,4,19 encajada manga larga; 0,3,19 encajada manga corta). El P6M de salida se
representa con: p6m render SALIDA.p6m previa.png --mode tex --view front
La textura de entrada puede ser PNG o JPEG (se pasa a RGBA8); no se modifica el
P6M de entrada. El kit del usuario para PES 2021 (4L4NK) casa directamente con
las UV de los FMDL PES 2021 sin transformar.
"""
import argparse
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "p6m")))
import p6m_lib as P6M          # noqa: E402

KIT_MATS = {
    "uni_shirts", "uni_collar", "uni_shirts.001",
    "uni_pants", "uni_pants.001", "uni_socks", "uni_sleeve",
}
SKIN_MATS = {"arm_mat", "arm_mat.001", "thigh_mat", "skin_dirt"}


def _color(s):
    if isinstance(s, (tuple, list)):
        return tuple(float(x) for x in s)
    s = str(s).lstrip("#")
    if len(s) == 6:
        return tuple(int(s[i:i + 2], 16) / 255.0 for i in (0, 2, 4)) + (1.0,)
    raise argparse.ArgumentTypeError("color esperado HEX de 6 digitos: %r" % s)


def main(argv=None):
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cuerpo", help="P6M FULL de cuerpo (p. ej. default_body_config.p6m)")
    ap.add_argument("kit", help="imagen del kit (PNG/JPEG; p. ej. kit PES 2021 4L4NK)")
    ap.add_argument("-o", "--salida", required=True, help="P6M de previa con textura embebida")
    ap.add_argument("--cats", default="",
                    help="categorias PES 6 visibles separadas por comas (p. ej. 0,4,20); "
                         "vacio = todas las secciones")
    ap.add_argument("--kit-mats", default=",".join(sorted(KIT_MATS)),
                    help="materiales que reciben la textura del kit")
    ap.add_argument("--accessory-png", default=None,
                    help="textura real de accesorios (accessory_bsm.ftex -> PNG con "
                         "ftex_png.py); se enlaza al material accessory en vez del color plano")
    ap.add_argument("--piel-color", type=_color, default=_color("f2b894"),
                    help="color de piel de previa en HEX (defecto f2b894)")
    ap.add_argument("--inner-color", type=_color, default=_color("dbe3ef"),
                    help="color de la camiseta/manga interior sin textura en HEX")
    ap.add_argument("--boots-color", type=_color, default=_color("1a1a1f"),
                    help="color de botas sin textura en HEX")
    ap.add_argument("--otro-color", type=_color, default=_color("cccccc"),
                    help="color de otros materiales sin textura en HEX")
    a = ap.parse_args(argv)

    M = P6M.read_p6m(open(a.cuerpo, "rb").read())
    kit = Image.open(a.kit).convert("RGBA")
    w, h = kit.size
    txs = [dict(w=w, h=h, rgba=kit.tobytes())]
    acc_idx = -1
    if a.accessory_png:
        acc = Image.open(a.accessory_png).convert("RGBA")
        aw, ah = acc.size
        acc_idx = len(txs)
        txs.append(dict(w=aw, h=ah, rgba=acc.tobytes()))
    M["textures"] = txs
    kit_mats = {x.strip() for x in a.kit_mats.split(",") if x.strip()}
    for mat in M["materials"]:
        nm = mat.get("name", "")
        if nm in kit_mats:
            mat["tex"] = 0
            mat["atest"] = 1
            mat["base_color"] = (1.0, 1.0, 1.0, 1.0)
        elif nm in SKIN_MATS:
            mat["tex"] = -1
            mat["base_color"] = tuple(a.piel_color)
        elif nm == "accessory" or nm.startswith("accessory"):
            if acc_idx >= 0:
                mat["tex"] = acc_idx
                mat["atest"] = 1
                mat["base_color"] = (1.0, 1.0, 1.0, 1.0)
            else:
                mat["tex"] = -1
                mat["base_color"] = tuple(a.inner_color)
        elif nm == "basic_L_fx":
            mat["tex"] = -1
            mat["base_color"] = tuple(a.boots_color)
        else:
            mat["tex"] = -1
            mat["base_color"] = tuple(a.otro_color)

    if a.cats:
        try:
            cats = {int(x, 0) for x in a.cats.split(",") if x.strip()}
        except ValueError:
            ap.error("--cats espera enteros separados por comas")
        idx = M["indices"]
        secs = [s for s in M["sections"] if int(s.get("cat", 0)) in cats]
        used = set()
        for s in secs:
            used.update(idx[s["first_index"]:s["first_index"] + s["index_count"]])
        used = sorted(used)
        remap = {v: i for i, v in enumerate(used)}
        verts = [M["vertices"][v] for v in used]
        indices, ns = [], []
        for s in secs:
            first = len(indices)
            for v in idx[s["first_index"]:s["first_index"] + s["index_count"]]:
                indices.append(remap[v])
            ns.append(dict(s, first_index=first, index_count=len(indices) - first))
        M["vertices"], M["indices"], M["sections"] = verts, indices, ns
    if not M["sections"] or not M["indices"]:
        raise SystemExit("sin secciones para las categorias %r" % a.cats)
    blob = P6M.write_p6m(a.salida, M)
    print("%s: %d secciones, %d v / %d tri, textura %dx%d, %d B" % (
        a.salida, len(M["sections"]), len(M["vertices"]),
        len(M["indices"]) // 3, w, h, len(blob)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
