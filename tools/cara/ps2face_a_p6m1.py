#!/usr/bin/env python3
"""Cara (o pelo) de PES 2010 PS2 -> modelo P6M para el port.

  ps2face_a_p6m1.py 0_TEXT.AFS ENTRADA SALIDA.p6m [--bloque 0] [--png PREVIA.png]

- La entrada de PES 2010 PS2 es: u32 tamano, 20 bytes a cero y un flujo **zlib**; dentro, un contenedor
  de bloques (u32 n + offsets): bloque 0 = modelo de la cabeza (trozos VIF, el LOD alto), y una imagen
  `94 72 85 29` (paleta RGBA de 256 y pixeles PSMT8) que puede ir en el mismo bloque o en otro.
- El modelo se lee con `tools/ps2/pes6_ps2model.py` (mismo formato que los cuerpos de PES 6 PS2) y se
  escribe P6M (GEOM+MATL+TEX embebida+META); ya no se escriben P6M1 ni PNG por defecto.
- La textura se decodifica con `pes6_kbin.image_rgba` (PSMT8 + paleta) y se embebe como TEX;
  `--png` permite guardar ademas una previa PNG.
- El AFS puede ser un fichero suelto o el propio ISO: `--iso` lee el AFS del LBA que se indique.

Ejemplo (Ronaldinho de PES 2010 PS2, cara 1701 y pelo 4593):
  ps2face_a_p6m1.py "PES 2010 ....iso" 1701 ronaldinho.p6m --iso-lba 9192
  ps2face_a_p6m1.py "PES 2010 ....iso" 4593 ronaldinho_pelo.p6m --iso-lba 9192
"""
import argparse
import os
import struct
import sys
import zlib

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402
sys.path.insert(0, __file__.rsplit("/", 3)[0] + "/tools/ps2")
sys.path.insert(0, "/data/data/com.termux/files/home/PES-PSP/pes2011-ramdump/tools/kits/pes6")
import pes6_ps2model as P  # noqa: E402

try:
    import pes6_kbin as K
except Exception:                       # el decodificador de texturas es opcional
    K = None


def lee_entrada(path, idx, lba=None):
    f = open(path, "rb")
    if lba:
        f.seek(lba * 2048)
    h = f.read(16)
    if h[:4] != b"AFS\x00":
        sys.exit("%s: no es un AFS (usa --iso-lba)" % path)
    n = struct.unpack_from("<I", h, 4)[0]
    toc = f.read(n * 8)
    o, s = struct.unpack_from("<II", toc, 8 * idx)
    base = lba * 2048 if lba else 0
    f.seek(base + o + 8)
    d = f.read(s)
    f.close()
    return d


def descomprime(d):
    if d[:4] == b"\x00\x06\x01\x00":          # contenedor PSP: zlib en 0x20
        comp = struct.unpack_from("<I", d, 4)[0]
        try:
            return zlib.decompress(d[0x20:0x20 + comp])
        except Exception:
            return zlib.decompress(d[0x20:])
    if len(d) > 26 and d[24:26] in (b"\x78\xda", b"\x78\x9c", b"\x78\x01"):
        return zlib.decompress(d[24:])
    return d


def bloques(u):
    n = struct.unpack_from("<I", u, 0)[0]
    offs = [struct.unpack_from("<I", u, 8 + 4 * i)[0] for i in range(n)] + [len(u)]
    return [u[offs[i]:offs[i + 1]] for i in range(n)]


def modelo_p6m1(m, sin=()):
    V, UV, F = [], [], []
    for c, s in P.ps2_chunks(m):
        if c in sin:
            print("trozo %#x fuera" % c)
            continue
        mem, idx = P.chunk_mesh(m, c, s)
        vs = P.vertices(mem, idx)
        pos = {}
        for v in vs:
            if not v["p"]:
                continue
            pos[id(v)] = len(V)
            V.append(v["p"])
            t = v["t"] or (0, 0)
            UV.append((t[0] / 4096.0, t[1] / 4096.0))
        for run in P.triangle_runs(vs):
            for k in range(len(run) - 2):
                tri = [run[k], run[k + 1], run[k + 2]] if k % 2 == 0 else [run[k + 1], run[k], run[k + 2]]
                try:
                    F.append([pos[id(x)] for x in tri])
                except KeyError:
                    pass
    return np.array(V, float), np.array(UV, float), np.array(F, int)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", help="0_TEXT.AFS suelto o la ISO")
    ap.add_argument("entrada", type=int, help="-1 si el primer argumento es un .bin ya extraido")
    ap.add_argument("salida", help="salida .p6m")
    ap.add_argument("--iso-lba", type=int, help="LBA del 0_TEXT.AFS dentro de la ISO (PES 2010 PS2: 9192)")
    ap.add_argument("--bloque", type=int, default=0, help="bloque del modelo (0 = LOD alto)")
    ap.add_argument("--imagen", type=int, help="bloque de la textura (por defecto, se busca la firma)")
    ap.add_argument("--png", help="PNG opcional de previa (la textura siempre se embebe en el P6M)")
    ap.add_argument("--sin-trozo", action="append", default=[],
                    help="direccion (hex) de un trozo VIF que no se incluye, p.ej. 0x4b10")
    ap.add_argument("--rim", action="store_true",
                    help="encaja el borde en la plantilla FACE_RIM de PES 5 (lo que hace el conversor de Xbox)")
    ap.add_argument("--suaviza", type=int, default=0,
                    help="pasadas de suavizado (Laplaciano) para redondear la cara; 0 = tal cual")
    ap.add_argument("--alfa-binario", action="store_true",
                    help="deja el alfa a 0/255 (por defecto se conserva el de la paleta)")
    a = ap.parse_args()

    if a.entrada < 0:                    # un .bin ya extraido (contenedor PSP o entrada suelta)
        u = descomprime(open(a.afs, "rb").read())
    else:
        u = descomprime(lee_entrada(a.afs, a.entrada, a.iso_lba))
    bl = bloques(u)
    print("%d bloques: %s" % (len(bl), [len(b) for b in bl]))
    P3, T, F = modelo_p6m1(bl[a.bloque], {int(x, 16) for x in a.sin_trozo})
    esc = 1.0
    if a.rim:                            # plantilla del borde de PES 5 (x, y, z) en unidades /16
        half = [(4.1584, -19.04, 27.36), (4.9584, -46.4, 34.4), (6.0784, -61.6, 32.8),
                (7.3584, -36.8, 32.32), (10.4, 5.6, 20.0), (10.5584, -28.8, 30.56),
                (10.5584, -13.6, 28.16), (18.8784, -80.8, 10.4), (18.8784, -73.6, 23.68),
                (26.4771, 13.584, 7.2)]
        rim = np.array(half + [(x, y, -z) for x, y, z in half]) * 16.0
        if P3[:, 0].max() > 0:           # la plantilla va en unidades de PES 5: se lleva a esta cara
            esc = P3[:, 0].max() / max(rim[:, 0].max(), 1e-9)
            rim *= esc
            print("rim: plantilla escalada x%.2f (tolerancia %.1f)" % (esc, 16.0 * esc))
        n = 0
        for i in range(len(P3)):
            d = np.linalg.norm(rim - P3[i], axis=1)
            k = int(d.argmin())
            if d[k] < 16.0 * (esc if a.rim else 1.0):
                P3[i] = rim[k]
                n += 1
        print("rim: %d vertices encajados en la plantilla" % n)
    if a.suaviza > 0:                    # redondea la malla (el modelo de PS2 es de pocos vertices)
        nbr = [set() for _ in range(len(P3))]
        for t in F:
            for i in range(3):
                nbr[t[i]].add(t[(i + 1) % 3])
                nbr[t[(i + 1) % 3]].add(t[i])
        for _ in range(a.suaviza):
            Q = P3.copy()
            for i, ns in enumerate(nbr):
                if ns:
                    Q[i] = 0.5 * P3[i] + 0.5 * P3[list(ns)].mean(0)
            P3 = Q
    N = np.zeros_like(P3)
    fn = np.cross(P3[F[:, 1]] - P3[F[:, 0]], P3[F[:, 2]] - P3[F[:, 0]])
    for k in range(3):
        np.add.at(N, F[:, k], fn)
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1
    N /= ln[:, None]
    texs = []
    mat = P6M.mat_default("default", tex=-1)
    ib = a.imagen if a.imagen is not None else next((i for i, b in enumerate(bl) if b.find(b"\x94\x72\x85\x29") == 0), None)
    if ib is not None:
        if K is None:
            sys.exit("hace falta pes6_kbin.py (decodificador de texturas)")
        w, h, rgba = K.image_rgba(bl[ib])
        # el alfa se deja como viene (la paleta de PS2 trae 0x80 y 0 en el fondo); el corte lo hace
        # el alpha test del dibujo (GEQUAL 0x80)
        if a.alfa_binario:
            a2 = np.frombuffer(rgba, np.uint8).reshape(h, w, 4).copy()
            a2[..., 3] = np.where(a2[..., 3] > 0, 255, 0).astype(np.uint8)
            rgba = a2.tobytes()
        img = Image.frombytes("RGBA", (w, h), rgba)
        while max(img.size) < 256:
            img = img.resize((img.width * 2, img.height * 2), Image.LANCZOS)
        mat["tex"] = 0
        texs.append(dict(w=img.width, h=img.height, rgba=img.tobytes()))
        if a.png:
            img.save(a.png)
            print("%s: %dx%d" % (a.png, img.width, img.height))
    else:
        print("sin textura")
    verts = [(tuple(P3[i]), tuple(N[i]), tuple(T[i])) for i in range(len(P3))]
    idx = [int(x) for t in F for x in t]
    model = dict(vertices=verts, indices=idx,
                 sections=[P6M.section_default(node=8, mat=0, first_index=0, index_count=len(idx))],
                 materials=[mat], textures=texs,
                 profile=P6M.PROFILE_SIMPLE, source="ps2face:%s" % a.afs)
    blob = P6M.write_p6m(a.salida, model)
    print("%s: %d vertices, %d triangulos, y %.0f..%.0f, %d B" % (
        a.salida, len(P3), len(F), P3[:, 1].min(), P3[:, 1].max(), len(blob)))


if __name__ == "__main__":
    main()
