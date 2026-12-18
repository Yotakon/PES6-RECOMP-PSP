#!/usr/bin/env python3
"""Cabeza completa de PES 2021 (cara + cuello + ojos + pelo) -> P6M.

La cara de PES 2021 (face_high.fmdl) no es una cabeza cerrada: la pieza 2 (cara/cabeza) es una
mascara abierta por detras y el cuello/pecho esta en la pieza 0. Por eso aqui se juntan:
  - pieza 2: cara/cabeza (textura de piel)
  - componente mayor de la pieza 0: cuello + pecho (la otra componente es el ovalo de la cuenca)
  - ojos: discos de 16 segmentos en las cuencas (esclera BC7; ver ftex_png.py)
  - hair_high.fmdl: las 4 mallas del pelo (tapan la parte trasera de la cabeza; atlas con alfa)
y, si se pide, se recorta la cabeza completa por un plano horizontal (--corte-y) y se fusiona
con un cuerpo P6M (--cuerpo) para comprobar el encaje en el cuello.

Coordenadas de salida: espacio del cuerpo PS2 (x lateral, y arriba, z delante), escala 1/16
(las int16 de la cara a unidades del cuerpo). El ajuste vertical por defecto coloca la
coronilla a la altura de la cara de Nico Paz PC sobre el hueso de la cabeza del cuerpo
(t1_16; 82,81 unidades sobre su origen en reposo). Con --cuerpo se lee la traslacion en Y de
ese hueso del propio SKEL; las vertices de la cabeza se ponderan al hueso (128).

  fmdl_cabeza.py FACE_HIGH.fmdl HAIR_HIGH.fmdl SALIDA.p6m \\
      --piel cara.png --ojos ojos.png --pelo-png pelo.png \\
      [--corte-y Y] [--corte-pelo] [--cuerpo CUERPO.p6m] [--offset x,y,z] [--sin-pelo]

Las texturas se sacan con tools/cara/ftex_png.py:
  ftex_png.py face_bsm_alp.ftex cara.png
  ftex_png.py eye_sclera_bsm.ftex ojos.png      # BC7/DX10 (no DXT5)
  ftex_png.py hair_parts_bsm_alp.ftex pelo.png

El recorte (--corte-y) se aplica en las coordenadas de salida (unidades del cuerpo, y >= Y),
con interpolacion de posicion y UV; el pelo solo se recorta con --corte-pelo.
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fmdl_face as F  # noqa: E402
sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

# Altura de la coronilla de la cara de referencia (Nico Paz PC, .bin) sobre el origen de la
# cara: bbox y -1325 (unidades int16, y hacia abajo) / 16 = 82,81 unidades del cuerpo.
CORONA_REF = 1325.0 / 16.0
# t1_16 en reposo del cuerpo LOD 0 0996 (por si se genera sin --cuerpo).
T1_16_Y_DEF = 670.576


def compacta(P, U, I):
    """Quita vertices sin usar y reindexa."""
    P = np.asarray(P, float)
    U = np.asarray(U, float)
    I = np.asarray(I, np.uint32).reshape(-1, 3)
    e = np.sort(I.ravel())
    uq, first = np.unique(e, return_index=True)       # ordenados
    # conservar el orden original de aparicion para no romper nada
    orden = np.argsort(first)
    usados = uq[orden]
    remap = np.full(len(P), -1, np.int64)
    remap[usados] = np.arange(len(usados))
    return P[usados], U[usados], remap[I].astype(np.uint32)


# El cuerpo PS2 mira hacia -Z (p. ej. las punteras de las botas van a z negativa) y su +X es la
# izquierda del jugador. La cara transformada de FMDL tiene +x delante, +y arriba y +z a la
# izquierda. El cambio es un giro propio (determinante +1): no se invierte el winding.
# z del origen de la cara para que el eje del cuello caiga sobre el cuello del cuerpo 0996.
OFFSET_Z_DEF = 10.5


def a_cuerpo(P, s, ox, oy, oz):
    """Cara FMDL transformada (x delante, y arriba, z lateral) -> espacio del cuerpo
    (x lateral, y arriba, z delante=-Z), escalada y desplazada."""
    return np.c_[P[:, 2] * s + ox, P[:, 1] * s + oy, -P[:, 0] * s + oz]


def normales(P, I):
    N = np.zeros_like(P)
    fn = np.cross(P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]])
    for k in range(3):
        np.add.at(N, I[:, k], fn)
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1.0
    return N / ln[:, None]


def recorta(P, U, I, yc):
    """Corta por y >= yc con interpolacion de posicion y UV. Devuelve (P, U, I, quitados)."""
    P = np.asarray(P, float)
    U = np.asarray(U, float)
    I = np.asarray(I, np.uint32).reshape(-1, 3)
    if yc is None:
        return P, U, I, 0
    V = [tuple(p) for p in P]
    VU = [tuple(u) for u in U]
    out = []
    quitados = 0
    for t in I:
        y = P[t, 1] >= yc
        n = int(y.sum())
        if n == 0:
            quitados += 1
            continue
        if n == 3:
            out.append(tuple(int(x) for x in t))
            continue
        poly = []
        for k in range(3):
            i, j = int(t[k]), int(t[(k + 1) % 3])
            if y[k]:
                poly.append(i)
            if y[k] != y[(k + 1) % 3]:
                al = (yc - P[i, 1]) / (P[j, 1] - P[i, 1])
                V.append(tuple(P[i] + (P[j] - P[i]) * al))
                VU.append(tuple(U[i] + (U[j] - U[i]) * al))
                poly.append(len(V) - 1)
        for k in range(1, len(poly) - 1):
            a, b, c = poly[0], poly[k], poly[k + 1]
            if a == b or b == c or a == c:
                continue
            out.append((a, b, c))
    if not out:
        return np.zeros((0, 3)), np.zeros((0, 2)), np.zeros((0, 3), np.uint32), quitados
    P2 = np.array(V, float)
    U2 = np.array(VU, float)
    I2 = np.array(out, np.uint32)
    return compacta(P2, U2, I2) + (quitados,)


def es_outward(P, I, centro):
    """True si, en conjunto, las caras miran hacia fuera del centro."""
    tri = P[I]
    fn = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
    c = tri.mean(1)
    return float((fn * (c - centro)).sum()) >= 0.0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cara", help="face_high.fmdl")
    ap.add_argument("pelo", help="hair_high.fmdl (o '-' para no poner pelo)")
    ap.add_argument("salida", help="salida .p6m")
    ap.add_argument("--piel", required=True, help="PNG de la piel (face_bsm_alp.ftex -> ftex_png.py)")
    ap.add_argument("--ojos", help="PNG de la esclera (eye_sclera_bsm.ftex -> ftex_png.py, BC7)")
    ap.add_argument("--pelo-png", help="PNG del pelo (hair_parts_bsm_alp.ftex -> ftex_png.py)")
    ap.add_argument("--sin-ojos", action="store_true", help="no poner discos de ojos")
    ap.add_argument("--sin-pelo", action="store_true", help="no incluir las mallas del pelo")
    ap.add_argument("--sin-cuello", action="store_true", help="no incluir el cuello (solo la pieza 2)")
    ap.add_argument("--ojos-r", type=float, default=1.08, help="radio horizontal del ojo (factor de r)")
    ap.add_argument("--ojos-rv", type=float, default=1.25, help="radio vertical del ojo (factor de r)")
    ap.add_argument("--ojos-dentro", type=float, default=0.10, help="cuanto se mete el ojo (factor de r)")
    ap.add_argument("--corte-y", type=float, default=None,
                    help="plano de corte en coordenadas del cuerpo: se conserva y >= Y (por defecto sin corte)")
    ap.add_argument("--corte-pelo", action="store_true", help="aplicar el corte tambien al pelo")
    ap.add_argument("--cuerpo", help="P6M FULL del cuerpo donde fusionar la cabeza (opcional)")
    ap.add_argument("--hueso", default="t1_16", help="hueso de la cabeza en el SKEL del cuerpo (t1_16)")
    ap.add_argument("--offset", default=None,
                    help="x,y,z del origen de la cara en el cuerpo (por defecto: 0, auto, 0)")
    ap.add_argument("--escala", type=float, default=1.0 / 16.0, help="escala cara -> cuerpo (1/16)")
    a = ap.parse_args()

    M = F.fmdl(a.cara)
    P2 = F.transforma(M[2][0])
    U2 = np.asarray(M[2][1], float)
    I2 = np.asarray(M[2][2], np.uint32)
    corona = float(P2[:, 1].max())
    piezas = [["cara", P2, U2, I2, "piel"]]

    if not a.sin_cuello:
        P0 = F.transforma(M[0][0])
        T0 = np.asarray(M[0][2], np.uint32)
        comps = F.componentes(P0, T0)
        keep = max(comps, key=len)              # cuello+pecho (la otra es el ovalo de la cuenca)
        sel = np.zeros(len(P0), bool)
        sel[keep] = True
        tri = T0[sel[T0].all(1)]
        piezas.append(["cuello", P0, np.asarray(M[0][1], float), tri, "piel"])
        print("cuello: componente de %d v / %d tri (pieza 0)" % (len(keep), len(tri)))

    if a.ojos and not a.sin_ojos:
        V, UV, tri = F.discos_ojos(P2, I2, rf=a.ojos_r, rv=a.ojos_rv, off=-a.ojos_dentro)
        piezas.append(["ojos", V, UV, tri, "ojos"])
        print("ojos: %d discos (%d v)" % (len(tri) // 16, len(V)))
    elif not a.sin_ojos:
        print("aviso: sin --ojos las cuencas quedan abiertas", file=sys.stderr)

    if a.pelo and a.pelo != "-" and not a.sin_pelo:
        H = F.fmdl(a.pelo)
        for k, (P, U, I, mat) in enumerate(H):
            if P is None:
                continue
            piezas.append(["pelo%d" % k, F.transforma(P), np.asarray(U, float),
                           np.asarray(I, np.uint32), "pelo"])
        print("pelo: %d mallas" % sum(1 for p in piezas if p[4] == "pelo"))

    # ---- ajuste en el espacio del cuerpo ----
    body = P6M.read_p6m_file(a.cuerpo) if a.cuerpo else None
    bone_idx = None
    if body is not None:
        nombres = [b.get("name", "") for b in body.get("bones", [])]
        if a.hueso not in nombres:
            sys.exit("no encuentro el hueso %s en %s (hay: %s)" % (
                a.hueso, a.cuerpo, ", ".join(nombres[:20])))
        bone_idx = nombres.index(a.hueso)
        inv = np.array(body["bones"][bone_idx]["inv_bind"], float).reshape(4, 4)   # fila: p' = p*M
        bind = np.linalg.inv(inv)
        ty_bone = float(bind[3, 1])
        tex_base = len(body.get("textures", []))
    else:
        ty_bone = T1_16_Y_DEF
        tex_base = 0
    oy = ty_bone + CORONA_REF - corona * a.escala
    if a.offset:
        ox, oy, oz = (float(x) for x in a.offset.split(","))
    else:
        ox, oz = 0.0, OFFSET_Z_DEF

    # ---- transformar, orientar y recortar ----
    todas = []
    for nombre, P, U, I, tipo in piezas:
        if len(I) == 0:
            continue
        Q = a_cuerpo(P, a.escala, ox, oy, oz)
        J = np.asarray(I, np.uint32).reshape(-1, 3)
        if a.corte_y is not None:
            if tipo != "pelo" or a.corte_pelo:
                Q, U, J, fuera = recorta(Q, U, J, a.corte_y)
                if fuera:
                    print("%s: %d triangulos bajo y=%.1f fuera" % (nombre, fuera, a.corte_y))
        Q, U, J = compacta(Q, U, J)
        todas.append([nombre, Q, U, J, tipo])

    # orientacion: las caras de piel deben mirar hacia fuera del centro de la cabeza
    centro = 0.5 * (P2.min(0) + P2.max(0))
    centro = a_cuerpo(centro[None, :], a.escala, ox, oy, oz)[0]
    if not es_outward(todas[0][1], todas[0][3], centro):
        print("orientacion: invierto el winding de la cabeza")
        for p in todas:
            p[3] = np.asarray(p[3], np.uint32).reshape(-1, 3)[:, [0, 2, 1]]

    # UVs: piel en 0..0.75 del atlas (384/512) y ojos en la esquina 0.75..1 (128/512)
    for p in todas:
        nombre, Q, U, J, tipo = p
        if tipo == "piel":
            p[2] = U * 0.75
        elif tipo == "ojos":
            p[2] = 0.75 + U * 0.25

    # ---- atlas ----
    from PIL import Image
    piel_im = Image.open(a.piel).convert("RGBA").resize((384, 384), Image.LANCZOS)
    atlas_piel = Image.new("RGBA", (512, 512))
    atlas_piel.paste(piel_im, (0, 0))
    if a.ojos and any(p[4] == "ojos" for p in todas):
        atl_ojos = Image.open(a.ojos).convert("RGBA").resize((128, 128), Image.LANCZOS)
        atlas_piel.paste(atl_ojos, (384, 384))
        print("atlas piel+ojos: 512x512 (piel 384, ojos 128 en 384,384)")
    else:
        print("atlas piel: 512x512 (piel 384 arriba-izquierda)")
    textures = [dict(w=512, h=512, rgba=atlas_piel.tobytes())]
    mats = [P6M.mat_default("cara", tex=tex_base)]
    hay_pelo = any(p[4] == "pelo" for p in todas)
    if hay_pelo:
        if a.pelo_png:
            pelo_im = Image.open(a.pelo_png).convert("RGBA")
            if max(pelo_im.size) > 512:
                pelo_im = pelo_im.resize((512, 512), Image.LANCZOS)
            textures.append(dict(w=pelo_im.width, h=pelo_im.height, rgba=pelo_im.tobytes()))
            print("atlas pelo: %dx%d" % (pelo_im.width, pelo_im.height))
            mats.append(P6M.mat_default("pelo", tex=tex_base + 1))
        else:
            print("aviso: sin --pelo-png el pelo sale sin textura", file=sys.stderr)
            mats.append(P6M.mat_default("pelo", tex=-1))
    mat_piel, mat_pelo = 0, 1

    # ---- juntar secciones: piel (+ojos) por un lado, pelo por otro ----
    def bloque(tipos):
        Vs, Us, Is, Ns = [], [], [], []
        off = 0
        for nombre, Q, U, J, tipo in todas:
            if (tipo == "pelo") != (tipos == "pelo"):
                continue
            Vs.append(Q)
            Us.append(U)
            Is.append(J + off)
            Ns.append(normales(Q, J))
            off += len(Q)
        if not Vs:
            return None
        return np.vstack(Vs), np.vstack(Us), np.vstack(Is), np.vstack(Ns)

    bpiel = bloque("piel")
    bpelo = bloque("pelo")

    nmat0 = len(body.get("materials", [])) if body is not None else 0
    bloques = [(b, mat + nmat0, node) for b, mat, node in
               ((bpiel, mat_piel, 0x9001), (bpelo, mat_pelo, 0x9002)) if b is not None]

    if body is not None:
        model = body
        idx = [int(x) for x in model["indices"]]
        for (Q, U, Ib, Nb), mat, node in bloques:
            base = len(model["vertices"])
            for k in range(len(Q)):
                model["vertices"].append((tuple(Q[k]), tuple(Nb[k]), tuple(U[k]),
                                          (255, 255, 255, 255),
                                          (bone_idx, 0, 0, 0), (128, 0, 0, 0)))
            first = len(idx)
            idx.extend(int(x) + base for x in Ib.ravel())
            model["sections"].append(P6M.section_default(node=node, cat=0, mat=mat,
                                                         first_index=first,
                                                         index_count=int(Ib.size)))
        model["indices"] = idx
        model["materials"] = list(model.get("materials", [])) + mats
        model["textures"] = list(model.get("textures", [])) + textures
        model["profile"] = P6M.PROFILE_FULL
        model["source"] = os.path.basename(a.salida)
    else:
        idx, sections = [], []
        vlist, ulist, nlist = [], [], []
        first = basev = 0
        for (Q, U, Ib, Nb), mat, node in bloques:
            vlist.append(Q); ulist.append(U); nlist.append(Nb)
            idx.extend(int(x) + basev for x in Ib.ravel())
            sections.append(P6M.section_default(node=node, cat=0, mat=mat,
                                                first_index=first, index_count=int(Ib.size)))
            first += int(Ib.size)
            basev += len(Q)
        vcat, ucat, ncat = np.vstack(vlist), np.vstack(ulist), np.vstack(nlist)
        verts = [(tuple(vcat[i]), tuple(ncat[i]), tuple(ucat[i]), (255, 255, 255, 255),
                  (0, 0, 0, 0), (0, 0, 0, 0)) for i in range(len(vcat))]
        model = dict(vertices=verts, indices=idx, sections=sections,
                     materials=mats, textures=textures,
                     profile=P6M.PROFILE_FULL, source=os.path.basename(a.salida))

    blob = P6M.write_p6m(a.salida, model)
    print("%s: %d vertices, %d triangulos, %d secciones, %d material(es), %d textura(s), %d B" % (
        a.salida, len(model["vertices"]), len(model["indices"]) // 3, len(model["sections"]),
        len(model["materials"]), len(model["textures"]), len(blob)))
    print("  ajuste: escala %.5f  offset (%.3f, %.3f, %.3f)  corte-y %s  hueso %s" % (
        a.escala, ox, oy, oz, "-" if a.corte_y is None else "%.2f" % a.corte_y,
        a.hueso if body is not None else "-"))


if __name__ == "__main__":
    main()
