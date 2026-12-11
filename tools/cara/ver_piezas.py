#!/usr/bin/env python3
"""Pinta las piezas de una cara de PES 6 (PS2) para ver que es cada nodo.

Uso:
  ver_piezas.py --afs ps2_0_text.afs --entry 2024 [--bloque 0] --out DIR
  ver_piezas.py --bin cara_bloque.bin --out DIR

Escribe frente.png (vista frontal), perfil.png y piezas.png (solo ojos, cejas y
orejas), y saca por consola nodo, vertices, triangulos y caja de cada trozo.
Colores: trozo 0 rojo, 1 verde, 2 azul, 3 amarillo, 4 magenta, 5 cian.

Necesita Pillow y los lectores de PES 6 PSP/PS2 del repo PES-PSP
(tools/pes6_port): se buscan en $PES6_PORT_TOOLS o en
~/PES-PSP/kitserver11/tools/pes6_port. Formato y piezas: docs/49-cara-2021-pes6.md.
"""
import argparse
import os
import struct
import sys

from PIL import Image, ImageDraw

PORT = os.environ.get("PES6_PORT_TOOLS", os.path.expanduser("~/PES-PSP/kitserver11/tools/pes6_port"))
sys.path.insert(0, PORT)
import pes6_afs          # noqa: E402
import pes6_models as pm  # noqa: E402
import pes6_ps2model as pp  # noqa: E402
import pes6_boots_port as bp  # noqa: E402

COLS = [(230, 60, 60), (60, 230, 60), (60, 120, 255), (240, 220, 60), (230, 60, 230), (60, 230, 230)]


def bloque_de(args):
    if args.bin:
        return open(args.bin, "rb").read()
    f = open(args.afs, "rb")
    _, ents = pes6_afs.read_toc(f)
    d = pm.unwrap(pm.read_entry(f, ents, args.entry))
    if not d:
        sys.exit("la entrada no es zlib")
    parts = pm.parts(d)
    if not parts or args.bloque >= len(parts):
        sys.exit("sin bloque %d" % args.bloque)
    return parts[args.bloque]


def piezas(blk):
    ids = pp.node_ids(blk)
    out = []
    for k, (c, s) in enumerate(pp.ps2_chunks(blk)):
        nid = ids[struct.unpack_from("<I", blk, c + 0x34)[0]]
        runs = bp.ps2_triangle_runs(blk, c, s)
        seen, P, T = {}, [], []
        for run in runs:
            for i in range(len(run) - 2):
                tri = []
                for v in (run[i], run[i + 1], run[i + 2]):
                    key = v["a"]
                    if key not in seen:
                        seen[key] = len(P)
                        P.append(v["p"])
                    tri.append(seen[key])
                T.append(tri)
        if P:
            out.append((k, nid, P, T))
            xs = [p[0] for p in P]; ys = [p[1] for p in P]; zs = [p[2] for p in P]
            print("trozo %d nodo 0x%X verts %d tris %d caja x[%d,%d] y[%d,%d] z[%d,%d]" % (
                k, nid, len(P), len(T), min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)))
    return out


def pinta(ps, which, path, cols=None):
    S, pad = 420, 25
    use = [p for p in ps if p[0] in which]
    if not use:
        return
    pts = [q for _k, _n, P, _T in use for q in P]
    xs = [p[2] for p in pts]; ys = [p[1] for p in pts]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    sc = min((S - 2 * pad) / max(1, x1 - x0), (S - 2 * pad) / max(1, y1 - y0))
    img = Image.new("RGB", (S, S), (25, 25, 40))
    dr = ImageDraw.Draw(img)
    tris = []
    for k, _n, P, T in use:
        col = (cols or {}).get(k, COLS[k % len(COLS)])
        for t in T:
            p = [P[i] for i in t]
            tris.append((sum(q[0] for q in p) / 3.0, p, col))
    tris.sort(key=lambda t: -t[0])
    for _z, p, col in tris:
        xy = [(pad + (q[2] - x0) * sc, S - pad - (q[1] - y0) * sc) for q in p]
        dr.polygon(xy, fill=col, outline=(0, 0, 0))
    img.save(path)
    print("escrito", path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--afs")
    ap.add_argument("--entry", type=int)
    ap.add_argument("--bloque", type=int, default=0)
    ap.add_argument("--bin")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    if not a.bin and not (a.afs and a.entry is not None):
        sys.exit("hace falta --bin o --afs/--entry")
    os.makedirs(a.out, exist_ok=True)
    ps = piezas(bloque_de(a))
    pinta(ps, {k for k, _n, _P, _T in ps}, os.path.join(a.out, "todas.png"))
    pinta(ps, {0, 1, 2}, os.path.join(a.out, "piezas.png"))


if __name__ == "__main__":
    main()
