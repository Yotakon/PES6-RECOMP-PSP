#!/usr/bin/env python3
"""Cara (y pelo) de PES 6 PC (.bin de Kitserver) -> un unico P6M de cabeza.

El .bin de PC ya esta en el espacio de la cara del juego (x adelante, y abajo, z lateral) y en
unidades de 1/16 de las int16 del GE, asi que solo hay que multiplicar por 16 y sacar la textura
(paleta de 256 + indices). Cara y pelo se leen con el mismo contenedor y se sueldan en un unico
P6M FULL (materiales `cara` y `pelo`, secciones 0x9001/0x9002, texturas embebidas, 15 gestos y
part[3] de la cara); destino `assets/heads/<id>.p6m`. El pelo es opcional; si no se pasa --pelo,
se escribe solo la cara. Ya no se escriben P6M1/P6MF.

  pc_face.py CARA.bin SALIDA.p6m [--pelo PELO.bin] [--atlas PREVIA.png]

La geometria, los gestos y las texturas son los de PC (la malla de mas detalle);
ojos, cuencas y boca se pintan con las texturas del juego (la logica del conversor de Xbox: cada
pieza conserva sus UV de plantilla). Con --ojos-propios la malla va entera, con los ojos de la foto.
Los vertices duplicados con la misma posicion y UV de cada malla se sueldan (sin mover triangulos
ni cambiar part[3]). Ver tools/pes6_looks.py (pc_model) para el lector de previa del pelo.
"""
import argparse
import os
import struct
import sys
import zlib

import numpy as np

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402


def pc_strips_meta(m, ib, cnt):
    """Tiras de la malla con los datos de su grupo (indices, vertices, triangulos) y sus triangulos."""
    k = struct.unpack_from("<H", m, ib)[0]
    ix = struct.unpack_from("<%dH" % k, m, ib + 2)
    tabla, vb = struct.unpack_from("<II", m, 0x18)[0], struct.unpack_from("<I", m, 0x10)[0]
    hdr_end = struct.unpack_from("<I", m, 4)[0]
    if hdr_end > len(m) or hdr_end > vb or tabla >= hdr_end:
        hdr_end = vb
    # Grupos de vertices: 07 <m> + 4 u16 (total_tlist, vert_start, total_verts, total_f). La
    # segunda byte no siempre es 05 y el encabezado puede contener falsos 07 05 en otros datos:
    # se elige el marcador cuyas sumas coinciden con k y cuyos indices caen en su rango.
    hdr = m[tabla:hdr_end]
    grupos = []
    cands = sorted({hdr[j + 1] for j in range(len(hdr) - 9) if hdr[j] == 0x07 and hdr[j + 1]})
    for cand in cands:
        marker = bytes((0x07, cand))
        gs = []
        tvsum = 0
        dentro = True
        pos = 0
        sumtl = 0
        while True:
            f = hdr.find(marker, pos)
            if f < 0 or f + 10 > len(hdr):
                break
            tl, vsr, tv, tf = struct.unpack_from("<4H", hdr, f + 2)
            if 0 < tl <= k and 0 < tv <= cnt and vsr + tv <= cnt:
                if any(ix[i] < vsr or ix[i] >= vsr + tv for i in range(sumtl, min(sumtl + tl, k))):
                    dentro = False
                gs.append((tl, tv, tf))
                sumtl += tl
                tvsum += tv
            pos = f + 2
        if gs and sumtl == k and (tvsum == cnt or dentro):
            grupos = gs
            break
    if not grupos or sum(g[0] for g in grupos) != k:
        grupos = [(k, cnt, max(1, k - 2))]
    total = 0
    salida = []
    for tl, tv, tf in grupos:
        s = ix[total:total + tl]
        total += tl
        tris = [(s[i], s[i + 1], s[i + 2]) if i % 2 == 0 else (s[i + 1], s[i], s[i + 2])
                for i in range(tl - 2) if len(set(s[i:i + 3])) == 3 and max(s[i:i + 3]) < cnt]
        salida.append((tl, tv, tf, tris))
    return salida


def pc_strips(m, ib, cnt):
    return [g[3] for g in pc_strips_meta(m, ib, cnt)]


def clasificar_tiras(meta, es_cara=True):
    """(ojos, parpados, boca, cabezas) por recuento del grupo; las caras PC cambian el orden de
    las tiras y las de 511 vertices parten la cabeza en dos. El pelo no se clasifica."""
    if not es_cara:
        return None
    ojos = parpados = boca = None
    cabezas = []
    for g in meta:
        tl, tv, tf, tris = g
        if tf > 60 or (tf >= 40 and tv < 90):
            cabezas.append(tris)
        elif tf >= 30:
            parpados = tris
        elif tf >= 9:
            ojos = tris
        else:
            boca = tris
    if ojos is None or parpados is None or boca is None or not cabezas:
        return None
    return ojos, parpados, boca, cabezas


def piezas(P, meta, es_cara=True):
    """Reparte los triangulos en el orden de la malla: cabeza (atlas de la cara), ojos,
    cuencas con orejas y boca (textura que el juego pone a esa pieza). Devuelve (triangulos, (ojos, cuencas, boca))."""
    cl = clasificar_tiras(meta, es_cara)
    if cl is None:
        return [t for g in meta for t in g[3]], (0, 0, 0)
    ojos, parpados, boca, cabezas = cl
    # la tira de parpados trae tambien las orejas, y sus UV son las de la textura del juego (las mismas
    # que las del trozo 81 de la PSP), no las de la foto: van juntas con las cuencas
    return [t for s in cabezas for t in s] + ojos + parpados + boca, (len(ojos), len(parpados), len(boca))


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


def pc_face(path, ojos_propios=False, borde=False, cerrar=True):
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
    meta = pc_strips_meta(m, ib, cnt)
    gestos = pc_morphs(path)
    es_cara = bool(gestos)
    cl = clasificar_tiras(meta, es_cara)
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
    png = os.path.splitext(path)[0] + ".png"    # el PNG del mismo nombre sustituye a la textura
    if os.path.isfile(png):
        from PIL import Image
        im = Image.open(png).convert("RGBA")
        if max(im.size) > 512:
            im = im.resize((im.width * 512 // max(im.size), im.height * 512 // max(im.size)), Image.BOX)
        tex = np.array(im, np.uint8)
    if ojos_propios:
        V[:, 6:8] = pintar_ojos(V[:, :3] * 16, V[:, 6:8], cl)
    elif cl is not None and es_cara:     # solo caras: los dientes de la textura del juego
        boca_psp(V, cl[2])
    if cerrar and es_cara:
        cerrar_boca(V, gestos)
    if borde:
        todos = [t for g in meta for t in g[3]]
        print("borde: %d de 20 puntos ajustados" % ajustar_borde(V, todos))
    T, n_piezas = piezas(V[:, :3] * 16, meta, es_cara)
    return V, np.array(T, np.uint32), tex, n_piezas


# la boca se pinta con la textura del juego: las UV de PC son las de PSP salvo las cuatro de los
# dientes, que la PSP tiene en otro sitio (UV de PC -> UV de PSP, medido en las caras 2024 y 2500)
_DIENTES = [((.7856, .884), (.6328125, .671875)), ((.8336, .884), (.71875, .671875)),
            ((.7872, .9592), (.64453125, .828125)), ((.8376, .9592), (.71484375, .828125))]


def boca_psp(V, tira):
    ids = sorted({v for t in tira for v in t})
    uv = V[ids, 6:8].copy()
    for pc, psp in _DIENTES:
        for v, q in zip(ids, uv):
            if abs(q - pc).max() <= 1.5 / 256:
                V[v, 6:8] = psp


# la cara de PC trae los labios algo separados en reposo y las de PSP cerrados; los pesos de los gestos
# del juego parten de la boca cerrada. Se cierra con el propio gesto 1 (mandibula) de la cara.
# par de labios (arriba, abajo) segun la numeracion de cada malla (511/513/514/515 vertices)
_LABIOS = ((372, 441), (335, 359), (415, 443), (419, 310), (370, 457), (372, 450), (370, 423), (370, 449))
_MANDIBULA = 1


def cerrar_boca(V, gestos):
    if _MANDIBULA not in gestos:
        return 0.0
    iv, dv = gestos[_MANDIBULA]
    d = np.zeros((len(V), 3))
    d[list(iv)] = dv
    for u, l in _LABIOS:
        if max(u, l) >= len(V) or d[u, 1] >= -0.3 or d[l, 1] <= 4.0 or \
                abs(V[u, 0] - V[l, 0]) >= 2.0 or abs(V[u, 2] - V[l, 2]) >= 1.5:
            continue
        hueco, abre = V[l, 1] - V[u, 1], d[l, 1] - d[u, 1]
        if hueco <= 0 or hueco >= 200.0:
            return 0.0
        V[:, :3] -= d * (hueco / abre)
        return float(hueco / abre)
    return 0.0


# los gestos de boca van al 50 % de los de PC: la apertura elegida en el juego (Falcao: 45 unidades)
_GESTOS_BOCA, _BOCA = (0, 1, 2, 3, 4, 5, 6, 14), 0.5


def suavizar_boca(V, gestos):
    return {g: (iv, [tuple(c * _BOCA for c in x) for x in dv] if g in _GESTOS_BOCA else dv)
            for g, (iv, dv) in gestos.items()}


def pintar_ojos(P, UV, cl):
    """El globo del ojo de PC cae en un rincon sin ojo del atlas. La foto de la cara si los trae
    pintados, siempre en el mismo sitio de la plantilla de PC: el globo pasa a mostrar ese recorte.
    No usa texturas del juego."""
    if cl is None:
        return UV
    ojos, parpados, _boca, _cabezas = cl
    # el globo y, delante de el, el trozo de parpados a la altura del ojo (en el juego lleva una
    # textura con hueco): los dos muestran el mismo recorte, o el parpado tapa el iris
    alto = min(P[v, 1] for t in ojos for v in t), max(P[v, 1] for t in ojos for v in t)
    lids = [t for t in parpados if all(alto[0] - 20 <= P[v, 1] <= alto[1] + 20 and abs(P[v, 2]) < 330 for v in t)]
    globo = sorted({v for t in ojos + lids for v in t})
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
    if base + 4 + 12 * 15 > len(m):
        return {}
    # El contador u32(base) viene corrupto en algunos .bin del GDB (Cech, Scholes, Howard,
    # GrayMichael, StubbsAlan: 0 o basura de float); las 15 cabeceras de base+4 son validas.
    if struct.unpack_from("<I", m, base)[0] != 15:
        visto = set()
        for k in range(15):
            g, num, iv, dv = struct.unpack_from("<HHII", m, base + 4 + 12 * k)
            if (g >= 15 or g in visto or base + iv + 2 * num > len(m) or
                    base + dv + 12 * num > len(m)):
                return {}
            visto.add(g)
        if len(visto) != 15:
            return {}
    out = {}
    for k in range(15):
        g, num, iv, dv = struct.unpack_from("<HHII", m, base + 4 + 12 * k)
        out[g] = (struct.unpack_from("<%dH" % num, m, base + iv),
                  [struct.unpack_from("<3f", m, base + dv + 12 * j) for j in range(num)])
    return out


def suelda(V, T, morphs=None):
    """Suelda vertices duplicados con la misma posicion y UV exactas dentro de una malla.

    Conserva el orden de los triangulos (part[3] no cambia) y los morfos se remapean al
    vertice soldado; los desplazamientos de copias coincidentes son iguales en las caras PC.
    Devuelve (V2, T2, mapa_viejo_a_nuevo, morphs2, n_soldados)."""
    canon, orden = {}, []
    mapa = np.zeros(len(V), np.int64)
    for i in range(len(V)):
        key = (float(V[i, 0]), float(V[i, 1]), float(V[i, 2]),
               float(V[i, 6]), float(V[i, 7]))
        j = canon.get(key)
        if j is None:
            j = len(orden)
            canon[key] = j
            orden.append(i)
        mapa[i] = j
    T2 = []
    for t in T:
        a, b, c = (int(mapa[int(x)]) for x in t)
        if a == b or b == c or a == c:
            continue                    # no ocurre en las caras PC reales; si ocurre, se avisa
        T2.append((a, b, c))
    if len(T2) != len(T):
        raise SystemExit("soldadura: %d triangulos degenerados (part[3] cambiaria)" %
                         (len(T) - len(T2)))
    V2 = V[orden].copy()
    M2 = None
    if morphs:
        M2 = {}
        for g, (iv, dv) in morphs.items():
            acc = {}
            for k, v in enumerate(iv):
                j = int(mapa[int(v)])
                d = np.asarray(dv[k], float)
                if j not in acc or np.linalg.norm(d) > np.linalg.norm(acc[j]):
                    acc[j] = d
            ids = sorted(acc)
            M2[g] = (ids, [tuple(acc[j]) for j in ids])
    return V2, np.asarray(T2, np.uint32), mapa, M2, len(V) - len(V2)


def atlas_tex(tex, escala, atlas=None):
    """Textura del .bin ampliada (tope 512) como bloque TEX P6M."""
    if tex is None:
        return None
    from PIL import Image
    im = Image.fromarray(tex)
    k = min(escala, 512 // max(im.size))
    if k > 1:                       # el .bin no trae mas detalle: esto solo suaviza
        im = im.resize((im.width * k, im.height * k), Image.LANCZOS)
    if atlas:
        im.save(atlas, "PNG")
        print("%s: %dx%d" % (atlas, im.width, im.height))
    return dict(w=im.width, h=im.height, rgba=im.tobytes())


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cara", help="cara PES 6 PC (.bin de Kitserver)")
    ap.add_argument("salida", help="salida .p6m (assets/heads/<id>.p6m)")
    ap.add_argument("--pelo", help="pelo PES 6 PC (.bin de Kitserver); se suelda en el mismo P6M")
    ap.add_argument("--atlas", help="PNG opcional de previa del atlas de la cara")
    ap.add_argument("--atlas-pelo", help="PNG opcional de previa del atlas del pelo")
    ap.add_argument("--unit", type=float, default=16.0, help="unidades de PC por unidad int16 (16 medido)")
    ap.add_argument("--ojos-propios", action="store_true", help="sin las texturas del juego: ojos pintados de la foto")
    ap.add_argument("--escala", type=int, default=4, help="ampliacion del atlas (tope 512)")
    ap.add_argument("--pelo-atest", type=int, default=128, help="alpha-test GEQUAL del pelo (128 como pcface.c)")
    ap.add_argument("--borde", action="store_true", help="ajusta el contorno a la union con la cabeza")
    ap.add_argument("--boca-pc", action="store_true", help="deja los labios separados como en el .bin")
    ap.add_argument("--sin-part3", action="store_true",
                    help="no escribe MOR2.part[3] (P6M normal, sin ranuras del juego)")
    ap.add_argument("--sin-pelo-p6m1", action="store_true",
                    help="no activa MATL.flags HAIR_P6M1 (pelo P6M normal, no dos pasadas)")
    a = ap.parse_args()
    V, T, tex, n_piezas = pc_face(a.cara, a.ojos_propios, a.borde, not a.boca_pc)
    morphs = suavizar_boca(V, pc_morphs(a.cara))
    V, T, _mapa, morphs, soldados = suelda(V, T, morphs)
    P = V[:, :3] * a.unit
    N = V[:, 3:6] / np.maximum(np.linalg.norm(V[:, 3:6], axis=1), 1e-9)[:, None]
    UV = V[:, 6:8].copy()
    verts = [(tuple(P[i]), tuple(N[i]), tuple(UV[i])) for i in range(len(P))]
    idx = [int(x) for t in T for x in t]
    textures, mats, sections = [], [], []
    mat = P6M.mat_default("cara", tex=-1)
    tface = atlas_tex(tex, a.escala, a.atlas)
    if tface is not None:
        mat["tex"] = 0
        textures.append(tface)
    mats.append(mat)
    sections.append(P6M.section_default(node=0x9001, mat=0, first_index=0, index_count=len(idx)))
    nh, th, th_chans = 0, 0, 0
    if a.pelo:
        H, TH, texh, _np = pc_face(a.pelo, False, False, False)
        H, TH, _mh, _no, soldados_h = suelda(H, TH, None)
        PH = H[:, :3] * a.unit
        NH = H[:, 3:6] / np.maximum(np.linalg.norm(H[:, 3:6], axis=1), 1e-9)[:, None]
        UVH = H[:, 6:8].copy()
        off = len(verts)
        verts.extend((tuple(PH[i]), tuple(NH[i]), tuple(UVH[i])) for i in range(len(PH)))
        idx_h = [int(x) + off for t in TH for x in t]
        mh = P6M.mat_default("pelo", tex=-1, atest=1, atest_func=7,
                            atest_ref=max(0, min(255, int(a.pelo_atest))),
                            atest_mask=0xFF, blend=0 if a.sin_pelo_p6m1 else 1)
        if not a.sin_pelo_p6m1:
            mh["flags"] |= P6M.MATF_HAIR_P6M1
        the = atlas_tex(texh, a.escala, a.atlas_pelo)
        if the is not None:
            mh["tex"] = len(textures)
            textures.append(the)
        mi = len(mats)
        mats.append(mh)
        sections.append(P6M.section_default(node=0x9002, mat=mi, first_index=len(idx),
                                            index_count=len(idx_h)))
        idx.extend(idx_h)
        nh, th = len(PH), len(TH)
        th_chans = 0
        print("pelo: %d vertices (%d soldados), %d triangulos" % (nh, soldados_h, th))
    chans, part = [], [0, 0, 0]
    if morphs:
        for g in range(15):
            iv, dv = morphs.get(g, ((), ()))
            chans.append(dict(name="gesture_%d" % g, count=len(iv), flags=P6M.MORPH_POS,
                              weight=0.0, vidx=[int(v) for v in iv],
                              dv=[c * a.unit for delta in dv for c in delta]))
        if not a.ojos_propios and not a.sin_part3:
            part = [int(x) for x in n_piezas]
    model = dict(vertices=verts, indices=idx, sections=sections,
                 materials=mats, textures=textures, morphs=chans, part=part,
                 profile=P6M.PROFILE_FULL if a.pelo else P6M.PROFILE_SIMPLE,
                 source="pc_face:%s%s" % (a.cara, ("+%s" % a.pelo) if a.pelo else ""))
    blob = P6M.write_p6m(a.salida, model)
    print("%s: %d vertices (%d soldados), %d triangulos, %d gestos, %d material(es), "
          "%d textura(s), %d B" % (a.salida, len(verts), soldados, len(idx) // 3, len(chans),
                                   len(mats), len(textures), len(blob)))


if __name__ == "__main__":
    main()
