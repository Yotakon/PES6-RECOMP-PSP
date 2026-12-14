#!/usr/bin/env python3
"""Cara de PES 6 PC (.bin de Kitserver) -> malla P6M1 + atlas PNG para el port.

El .bin de PC ya esta en el espacio de la cara del juego (x adelante, y abajo, z lateral) y en
unidades de 1/16 de las int16 del GE, asi que solo hay que multiplicar por 16 y sacar la textura
(paleta de 256 + indices) a PNG.

  pc_face.py CARA.bin SALIDA.mesh [--atlas SALIDA.png]

Si la cara trae gestos escribe tambien SALIDA.morf; va junto al .mesh y con el mismo nombre.
La geometria, los gestos y las texturas son los de PC (la malla de mas detalle); 
ojos, cuencas y boca se pintan con las texturas del juego (la logica del conversor de Xbox: cada pieza
conserva sus UV de plantilla). Con --ojos-propios la malla va entera, con los ojos de la foto.

El pelo de PC (hair/*.bin) se lee igual; ver tools/pes6_looks.py (pc_model).
"""
import argparse
import os
import struct
import zlib

import numpy as np


def pc_strips(m, ib, cnt):
    """Las tiras de la cara, cada una con sus triangulos: ojos, boca, parpados y orejas, cabeza. El
    numero de indices de cada una esta en la tabla de la cabecera. Leidas como una sola salen
    triangulos de mas que cruzan de un ojo a la boca."""
    k = struct.unpack_from("<H", m, ib)[0]
    ix = struct.unpack_from("<%dH" % k, m, ib + 2)
    tabla, total = struct.unpack_from("<II", m, 0x18)[0], 0
    largos = []
    for o in range(tabla, struct.unpack_from("<I", m, 0x10)[0] - 1, 2):
        if struct.unpack_from("<H", m, o)[0] == 0x0507:          # orden de dibujo: 07 05, indices
            largos.append(struct.unpack_from("<H", m, o + 2)[0])
    if not largos or sum(largos) != k:
        largos = [k]
    tiras = []
    for n in largos:
        s = ix[total:total + n]
        total += n
        tiras.append([(s[i], s[i + 1], s[i + 2]) if i % 2 == 0 else (s[i + 1], s[i], s[i + 2])
                      for i in range(n - 2) if len(set(s[i:i + 3])) == 3 and max(s[i:i + 3]) < cnt])
    return tiras


def piezas(P, tiras):
    """Reparte los triangulos en el orden de la malla: cabeza y orejas (atlas de la cara), ojos,
    cuencas y boca (textura que el juego pone a esa pieza). Devuelve (triangulos, (ojos, cuencas, boca))."""
    if len(tiras) != 4:
        return [t for s in tiras for t in s], (0, 0, 0)
    ojos, boca, parpados, cabeza = tiras
    orejas = [t for t in parpados if abs(P[list(t), 2]).mean() >= 420]
    cuencas = [t for t in parpados if t not in orejas]
    return cabeza + orejas + ojos + cuencas + boca, (len(ojos), len(cuencas), len(boca))


def pc_face(path, ojos_propios=False):
    """(vertices 8 floats, triangulos, textura RGBA o None) de una cara de PES 6 PC."""
    d = open(path, "rb").read()
    clen = struct.unpack_from("<I", d, 4)[0]
    z = zlib.decompress(d[32:32 + clen])
    n = struct.unpack_from("<I", z, 0)[0]
    offs = [struct.unpack_from("<I", z, 8 + 4 * k)[0] for k in range(n)] + [len(z)]
    m = z[offs[0]:offs[1]]
    vb, ib = struct.unpack_from("<II", m, 0x10)
    cnt, stride = struct.unpack_from("<HH", m, vb + 8)
    V = np.array([struct.unpack_from("<8f", m, vb + 16 + i * stride) for i in range(cnt)], float)
    tiras = pc_strips(m, ib, cnt)
    tex = None
    for o in offs[1:-1]:
        t = z[o:]
        if t[:4] != b"\x94\x72\x85\x29":        # cabecera de imagen; no siempre es la parte 1
            continue
        px, pa, w, h = struct.unpack_from("<4H", t, 0x10)
        pal = [tuple(t[pa + 4 * i:pa + 4 * i + 4]) for i in range(256)]
        pal = [pal[(i & ~0x18) | (i & 8) << 1 | (i & 16) >> 1] for i in range(256)]
        tex = np.array([(r, g, b, min(255, a * 2)) for r, g, b, a in pal], np.uint8)[
            np.frombuffer(t[px:px + w * h], np.uint8)].reshape(h, w, 4)
        break
    if ojos_propios:
        V[:, 6:8] = pintar_ojos(V[:, :3] * 16, V[:, 6:8], tiras)
    elif len(tiras) == 4:                       # UV exactas de la plantilla, como el conversor de Xbox
        ojo = sorted({v for t in tiras[0] for v in t})
        for k, plantilla in ((6, (.73438, .76172, .81641, .87109, .89844)), (7, (.78125, .875, .99219))):
            t = np.array(plantilla)
            cerca = t[np.abs(V[ojo, k][:, None] - t).argmin(1)]
            V[ojo, k] = np.where(np.abs(cerca - V[ojo, k]) <= 2 / 256, cerca, V[ojo, k])
    T, n_piezas = piezas(V[:, :3] * 16, tiras)
    return V, np.array(T, np.uint32), tex, n_piezas


def pintar_ojos(P, UV, tiras):
    """El globo del ojo de PC cae en un rincon sin ojo del atlas. La foto de la cara si los trae
    pintados, siempre en el mismo sitio de la plantilla de PC: el globo pasa a mostrar ese recorte.
    No usa texturas del juego."""
    if len(tiras) != 4:
        return UV
    # el globo y, delante de el, el trozo de parpados a la altura del ojo (en el juego lleva una
    # textura con hueco): los dos muestran el mismo recorte, o el parpado tapa el iris
    alto = min(P[v, 1] for t in tiras[0] for v in t), max(P[v, 1] for t in tiras[0] for v in t)
    lids = [t for t in tiras[2] if all(alto[0] - 20 <= P[v, 1] <= alto[1] + 20 and abs(P[v, 2]) < 330 for v in t)]
    globo = sorted({v for t in tiras[0] + lids for v in t})
    out = UV.copy()
    for lado, u in ((-1, 0.245), (1, 0.745)):
        ojo = [v for v in globo if P[v, 2] * lado > 0]
        if not ojo:
            continue
        lo, hi = P[ojo].min(0), P[ojo].max(0)
        zc, yc = (lo[2] + hi[2]) / 2, (lo[1] + hi[1]) / 2
        out[ojo, 0] = u + (P[ojo, 2] - zc) / max(hi[2] - lo[2], 1) * 0.20
        out[ojo, 1] = 0.388 + (P[ojo, 1] - yc) / max(hi[1] - lo[1], 1) * 0.055
    return out


def pc_morphs(path):
    """Los 15 gestos de la cara de PC: {gesto: (vertices, desplazamientos)}; van detras de los vertices."""
    d = open(path, "rb").read()
    z = zlib.decompress(d[32:32 + struct.unpack_from("<I", d, 4)[0]])
    n = struct.unpack_from("<I", z, 0)[0]
    offs = [struct.unpack_from("<I", z, 8 + 4 * k)[0] for k in range(n)] + [len(z)]
    m = z[offs[0]:offs[1]]
    vb = struct.unpack_from("<I", m, 0x10)[0]
    cnt, stride = struct.unpack_from("<HH", m, vb + 8)
    base = vb + 16 + cnt * stride
    if base + 4 > len(m) or struct.unpack_from("<I", m, base)[0] != 15:
        return {}
    out = {}
    for k in range(15):
        g, num, iv, dv = struct.unpack_from("<HHII", m, base + 4 + 12 * k)
        out[g] = (struct.unpack_from("<%dH" % num, m, base + iv),
                  [struct.unpack_from("<3f", m, base + dv + 12 * j) for j in range(num)])
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cara")
    ap.add_argument("salida")
    ap.add_argument("--atlas", help="PNG de salida del atlas")
    ap.add_argument("--unit", type=float, default=16.0, help="unidades de PC por unidad int16 (16 medido)")
    ap.add_argument("--ojos-propios", action="store_true", help="sin las texturas del juego: ojos pintados de la foto")
    ap.add_argument("--escala", type=int, default=4, help="ampliacion del atlas (tope 512)")
    a = ap.parse_args()
    V, T, tex, n_piezas = pc_face(a.cara, a.ojos_propios)
    P = V[:, :3] * a.unit
    N = V[:, 3:6] / np.maximum(np.linalg.norm(V[:, 3:6], axis=1), 1e-9)[:, None]
    UV = V[:, 6:8].copy()
    with open(a.salida, "wb") as o:
        o.write(b"P6M1" + struct.pack("<III", 1, len(P), len(T)))
        for i in range(len(P)):
            o.write(struct.pack("<8f", *P[i], *UV[i], *N[i]))
        for t in T:
            o.write(struct.pack("<3I", *t))
    print("%s: %d vertices, %d triangulos" % (a.salida, len(P), len(T)))
    morphs = pc_morphs(a.cara)
    if morphs:
        morf = os.path.splitext(a.salida)[0] + ".morf"
        with open(morf, "wb") as o:
            o.write(b"P6MF" + struct.pack("<III", 1, len(P), 15))
            for g in range(15):
                iv, dv = morphs.get(g, ((), ()))
                o.write(struct.pack("<I", len(iv)))
                for v, delta in zip(iv, dv):
                    o.write(struct.pack("<I3f", v, *(c * a.unit for c in delta)))
            if not a.ojos_propios:
                o.write(struct.pack("<I", 0) + b"PART" + struct.pack("<3I", *n_piezas))
        print("%s: %d gestos; triangulos de ojos, cuencas y boca: %d, %d, %d" % ((morf, len(morphs)) + n_piezas))
    if a.atlas:
        from PIL import Image
        im = Image.fromarray(tex if tex is not None else np.zeros((1, 1, 4), np.uint8))
        k = min(a.escala, 512 // max(im.size))
        if k > 1:                       # el .bin no trae mas detalle: esto solo suaviza
            im = im.resize((im.width * k, im.height * k), Image.LANCZOS)
        im.save(a.atlas, "PNG")
        print("%s: %dx%d" % (a.atlas, im.width, im.height))


if __name__ == "__main__":
    main()
