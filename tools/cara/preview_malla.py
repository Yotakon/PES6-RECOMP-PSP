#!/usr/bin/env python3
"""Previa de una malla P6M1 sin textura, con los triangulos numerados, para elegir cuales quitar.

Uso:
  preview_malla.py CARA.mesh SALIDA.png [--vista frente|lado|arriba] [--zoom x0,y0,x1,y1]
                  [--ojos] [--todo] [--ancho N]

- Fondo claro, triangulos en gris (sombreado plano) y aristas.
- `--ojos`: numera solo los triangulos de la zona de los ojos (util para recortar la cuenca).
- `--todo`: numera todos (solo vale en mallas pequenas).
- Los numeros son el indice del triangulo en el orden del fichero (0-based), el que hay que
  borrar para abrir un hueco.
"""
import argparse
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont


def carga(path):
    d = open(path, "rb").read()
    if d[:4] != b"P6M1":
        sys.exit("%s: no es P6M1" % path)
    _ver, nv, nt = struct.unpack_from("<III", d, 4)
    v = np.frombuffer(d, dtype="<f4", count=nv * 8, offset=16).reshape(nv, 8)
    f = np.frombuffer(d, dtype="<u4", count=nt * 3, offset=16 + nv * 32).reshape(nt, 3)
    return v, f


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mesh")
    ap.add_argument("salida")
    ap.add_argument("--vista", choices=("frente", "lado", "arriba"), default="frente")
    ap.add_argument("--zoom", help="x0,y0,x1,y1 en pixeles de la imagen para recortar")
    ap.add_argument("--ojos", action="store_true", help="numera los triangulos de la zona de los ojos")
    ap.add_argument("--todo", action="store_true", help="numera todos los triangulos")
    ap.add_argument("--sin-numeros", action="store_true", help="sin numeros: solo la malla sombreada")
    ap.add_argument("--ancho", type=int, default=1400)
    ap.add_argument("--r", type=float, default=180.0, help="radio de la zona de ojos que se numera")
    ap.add_argument("--lado", type=int, default=0, choices=(0, 1, -1), help="ojo a numerar (+1/-1; 0 = los dos)")
    ap.add_argument("--lista", help="CSV de los triangulos numerados: indice,centro,area")
    a = ap.parse_args()
    V, F = carga(a.mesh)
    P = V[:, 0:3]
    if a.vista == "frente":
        h, v, dep = P[:, 2], P[:, 1], P[:, 0]
    elif a.vista == "lado":
        h, v, dep = P[:, 0], P[:, 1], P[:, 2]
    else:
        h, v, dep = P[:, 2], P[:, 0], P[:, 1]
    S = a.ancho
    k = (S - 20) / max(h.max() - h.min(), v.max() - v.min())
    sx = (h - h.min()) * k + 10
    sy = (v - v.min()) * k + 10
    H = int((v.max() - v.min()) * k + 20)

    # z-buffer por triangulo (pinta de atras a delante, sombreado plano)
    N = np.cross(P[F[:, 1]] - P[F[:, 0]], P[F[:, 2]] - P[F[:, 0]])
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1
    N = N / ln[:, None]
    L = np.array([0.4, 0.5, 0.75])
    L /= np.linalg.norm(L)
    order = np.argsort(dep[F].mean(1))
    img = Image.new("RGB", (S, H), (245, 245, 248))
    dr = ImageDraw.Draw(img)
    zoom = None
    if a.zoom:
        zoom = tuple(int(x) for x in a.zoom.split(","))
    elif a.ojos:                                 # recorte automatico de la zona de los ojos
        c = P[F].mean(1)
        m = (c[:, 0] > 400) & (np.abs(np.abs(c[:, 2]) - 188) < a.r) & (np.abs(c[:, 1] + 733) < a.r)
        if a.lado:
            m &= c[:, 2] * a.lado > 0
        if m.any():
            xs, ys = sx[F[m].ravel()], sy[F[m].ravel()]
            zoom = (max(0, int(xs.min()) - 30), max(0, int(ys.min()) - 30),
                    int(xs.max()) + 30, int(ys.max()) + 30)
    for ti in order:
        t = F[ti]
        xy = [(sx[i], sy[i]) for i in t]
        shade = int(150 + 90 * abs(float(np.dot(N[ti], L))))
        dr.polygon(xy, fill=(shade, shade, shade))
        dr.line(xy + [xy[0]], fill=(90, 90, 90), width=1)
    if zoom:                                    # recorta y amplia la zona
        img = img.crop(zoom)
        k2 = a.ancho / max(1, img.width)
        img = img.resize((int(img.width * k2), int(img.height * k2)), Image.LANCZOS)
        dr = ImageDraw.Draw(img)
        sx = (sx - zoom[0]) * k2
        sy = (sy - zoom[1]) * k2
    try:
        font = ImageFont.truetype("DejaVuSans-Bold.ttf", 13)
    except Exception:
        font = ImageFont.load_default()
    C = P[F].mean(1)
    lst = []
    for i, t in enumerate(F):
        if a.sin_numeros:
            break
        c = C[i]
        if a.ojos and not a.todo:
            if not (c[0] > 400 and abs(abs(c[2]) - 188) < a.r and abs(c[1] + 733) < a.r * 0.7):
                continue
            if a.lado and c[2] * a.lado <= 0:
                continue
        cx = (sx[t[0]] + sx[t[1]] + sx[t[2]]) / 3
        cy = (sy[t[0]] + sy[t[1]] + sy[t[2]]) / 3
        dr.text((cx - 6, cy - 6), str(i), fill=(200, 0, 0), font=font)
        if a.lista:
            ar = 0.5 * np.linalg.norm(np.cross(P[F[i, 1]] - P[F[i, 0]], P[F[i, 2]] - P[F[i, 0]]))
            lst.append((i, c, ar))
    img.save(a.salida)
    if a.lista:
        with open(a.lista, "w") as fh:
            fh.write("triangulo,x,y,z,area\n")
            for i, c, ar in lst:
                fh.write("%d,%.1f,%.1f,%.1f,%.1f\n" % (i, c[0], c[1], c[2], ar))
        print("%s: %d triangulos" % (a.lista, len(lst)))
    print("%s: %dx%d; %d triangulos" % (a.salida, img.width, img.height, len(F)))


if __name__ == "__main__":
    main()
