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


# los 20 puntos (x, y, z) en los que la cara se une a la cabeza en PES 5 y en la PSP, en unidades de PC
# (FACE_RIM del conversor de Xbox, Converter.kt)
_BORDE = [(4.1584, -19.04, 27.36), (4.9584, -46.4, 34.4), (6.0784, -61.6, 32.8), (7.3584, -36.8, 32.32),
          (10.4, 5.6, 20.0), (10.5584, -28.8, 30.56), (10.5584, -13.6, 28.16), (18.8784, -80.8, 10.4),
          (18.8784, -73.6, 23.68), (26.477, 13.584, 7.2)]
BORDE = np.array(_BORDE + [(x, y, -z) for x, y, z in _BORDE])


def ajustar_borde(V, T, alcance=14.0):
    """Lleva el contorno de la cara de PC a los puntos de union: a cada punto, el vertice de borde
    libre mas cercano (a menos de `alcance` unidades de PC). Devuelve cuantos puntos encajaron."""
    clave = [tuple(np.round(p * 16).astype(int)) for p in V[:, :3]]
    aristas = {}
    for t in T:
        for i in range(3):
            e = tuple(sorted((clave[t[i]], clave[t[(i + 1) % 3]])))
            if e[0] != e[1]:
                aristas[e] = aristas.get(e, 0) + 1
    libres = sorted({c for e, n in aristas.items() if n == 1 for c in e})
    pares = sorted((np.linalg.norm(np.array(c) / 16 - r), i, c) for i, r in enumerate(BORDE) for c in libres)
    hechos, usados = set(), set()
    for d, i, c in pares:
        if d <= alcance and i not in hechos and c not in usados:
            hechos.add(i)
            usados.add(c)
            for v, k in enumerate(clave):
                if k == c:
                    V[v, :3] = BORDE[i]
    return len(hechos)


def cerrar_boca(V, T):
    """Cierra la rendija de la boca en reposo: es el contorno libre pequeno, centrado y bajo la nariz.
    Sus puntos pasan a la altura media; los gestos la siguen abriendo desde ahi."""
    clave = [tuple(np.round(p * 16).astype(int)) for p in V[:, :3]]
    aristas = {}
    for t in T:
        for i in range(3):
            e = tuple(sorted((clave[t[i]], clave[t[(i + 1) % 3]])))
            if e[0] != e[1]:
                aristas[e] = aristas.get(e, 0) + 1
    vecinos = {}
    for (a, b), n in aristas.items():
        if n == 1:
            vecinos.setdefault(a, set()).add(b)
            vecinos.setdefault(b, set()).add(a)
    vistos = set()
    for inicio in vecinos:
        if inicio in vistos:
            continue
        lazo, pila = [], [inicio]
        vistos.add(inicio)
        while pila:
            c = pila.pop()
            lazo.append(c)
            for o in vecinos[c] - vistos:
                vistos.add(o)
                pila.append(o)
        P = np.array(lazo) / 16.0
        # en unidades de PC: y hacia abajo, x hacia delante. La rendija es el contorno centrado, bajo
        # la nariz, que llega mas adelante y casi no tiene altura
        if abs(P[:, 2].mean()) < 1 and np.abs(P[:, 2]).max() < 12 and P[:, 0].max() > 45 \
                and -16 < P[:, 1].mean() < 0 and np.ptp(P[:, 1]) < 2:
            y = P[:, 1].mean()
            puntos = set(lazo)
            for v, k in enumerate(clave):
                if k in puntos:
                    V[v, 1] = y
            return {v for v, k in enumerate(clave) if k in puntos}
    return set()


def unir_labios(im, UV, T, rendija):
    """La foto trae la linea negra entre los labios y el de arriba casi negro: el labio de arriba se
    rehace reflejando el de abajo (algo mas oscuro) y la union queda como una raya fina del mismo tono."""
    from PIL import Image, ImageDraw, ImageFilter
    mascara = Image.new("L", im.size, 0)
    dibujo = ImageDraw.Draw(mascara)
    R = np.array([UV[v] for v in rendija], float)
    u0, u1, v0 = R[:, 0].min(), R[:, 0].max(), float(np.median(R[:, 1]))
    for t in T:                                # solo los triangulos de los labios, no los de la mejilla
        P = np.array([UV[int(v)] for v in t], float)
        if any(int(v) in rendija for v in t) and P[:, 0].min() > u0 - 0.005 and P[:, 0].max() < u1 + 0.005 \
                and np.abs(P[:, 1] - v0).max() < 0.07:
            dibujo.polygon([(float(UV[v, 0]) * im.width, float(UV[v, 1]) * im.height) for v in t], fill=255)
    dentro = np.asarray(mascara) > 0
    m = np.asarray(mascara.filter(ImageFilter.GaussianBlur(im.width / 180.0)), float) / 255.0
    a = np.array(im.convert("RGBA"), float)
    raya = float(np.median([UV[v, 1] for v in rendija])) * im.height
    filas = np.nonzero(dentro.any(1))[0]
    salto = im.height / 90.0                    # lo que ocupa la linea negra por debajo de la union
    alto_a, alto_b = max(raya - filas[0], 1.0), max(filas[-1] - raya - salto, 1.0)
    out = a.copy()
    for y in range(filas[0], int(raya + salto) + 1):
        lejos = max(raya - y, 0.0)
        origen = int(round(raya + salto + lejos * min(alto_b / alto_a, 1.0) * 0.8))
        luz = 0.58 if lejos < salto * 0.4 else 0.74
        peso = m[y][:, None]
        out[y, :, :3] = a[y, :, :3] * (1 - peso) + a[min(origen, im.height - 1), :, :3] * luz * peso
    return Image.fromarray(out.round().astype(np.uint8), "RGBA")


def pc_face(path, ojos_propios=False, borde=False):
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
    if borde:
        todos = [t for s in tiras for t in s]
        print("borde: %d de 20 puntos ajustados" % ajustar_borde(V, todos))
    cerrados = cerrar_boca(V, [t for i, s in enumerate(tiras) if i != 1 for t in s])   # sin la pieza interior
    print("boca: %d vertices cerrados" % len(cerrados))
    T, n_piezas = piezas(V[:, :3] * 16, tiras)
    return V, np.array(T, np.uint32), tex, n_piezas, cerrados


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
    ap.add_argument("--borde", action="store_true", help="ajusta el contorno a la union con la cabeza")
    a = ap.parse_args()
    V, T, tex, n_piezas, cerrados = pc_face(a.cara, a.ojos_propios, a.borde)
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
        if cerrados:
            im = unir_labios(im, UV, T, cerrados)
        im.save(a.atlas, "PNG")
        print("%s: %dx%d" % (a.atlas, im.width, im.height))


if __name__ == "__main__":
    main()
