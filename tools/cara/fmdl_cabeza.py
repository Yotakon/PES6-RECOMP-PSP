#!/usr/bin/env python3
"""Cabeza completa de PES 2021 (cara + cuello + pelo) -> P6M, con union al cuello del cuerpo.

Se usan los datos de PES 2021 tal cual vienen en el mod, sin anadir ojos sinteticos ni
deformar la cara:
  - pieza 2 de face_high.fmdl: cara/cabeza (textura de piel, UVs originales)
  - pieza 0 completa: cuello/pecho (179 v) + ovalo de la cuenca del ojo (58 v; es el que
    tapa el hueco del ojo con la propia textura de PES 2021)
  - hair_high.fmdl: las 4 mallas del pelo con su atlas (tapan la trasera de la cabeza)
Las texturas se embeben tal cual (piel y pelo a 512 como mucho); no hay ojos inventados.

Espacio del cuerpo PS2: el cuerpo mira hacia -Z y su +X es la izquierda del jugador.
La cara 2021 (FMDL transformada: x delante, y arriba, z lateral) pasa al espacio de la
cara PSP/PES 6 (x delante, y abajo con menton +222 y coronilla -1320 -> escala Y
1542/(coronilla-menton)) y de ahi al cuerpo con la misma correspondencia que la cara de
Nico Paz PC sobre el hueso de la cabeza t1_16:
  y_cuerpo = (y - menton)*(1542/(coronilla-menton))/16 + (bind_y(t1_16) - 222/16)
  x_cuerpo =  z/16 + ox
  z_cuerpo = -x/16 + oz
El corte por defecto (--corte-nico) sigue la curva del borde inferior de la cara de Nico
Paz, que es el aro del cuello del cuerpo (x +-25,75; y 665..673,76 segun z) prolongado
hacia delante bajo la barbilla hasta y=657: se conserva y >= y_corte(z), de modo que la
cara queda intacta y solo se recorta el cuello/pecho por debajo de esa forma. El borde
del corte se cierra con una tapa de piel sobre la superficie de corte que cubre tambien
el aro del cuello del cuerpo (NICO_RIM), para que la union no quede abierta. El pelo no
se recorta salvo --corte-pelo.

  fmdl_cabeza.py FACE_HIGH.fmdl HAIR_HIGH.fmdl SALIDA.p6m \\
      --piel cara.png --pelo-png pelo.png \\
      [--cuerpo CUERPO.p6m] [--corte-y Y | --sin-corte] [--corte-pelo] \\
      [--offset x,y,z]

  fmdl_cabeza.py ... --cuerpo tmp/shirt_tucked.p6m   # fusiona con cuerpo (SKEL/ANIM)
      y pondera la cabeza y el pelo al hueso t1_16 (128); anade materiales/texturas.

Texturas desde el .ftex del mod (ver tools/cara/ftex_png.py):
  ftex_png.py face_bsm_alp.ftex cara.png
  ftex_png.py hair_parts_bsm_alp.ftex pelo.png
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fmdl_face as F  # noqa: E402
sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

# Borde inferior de la cara de Nico Paz PC (bucle del cuello) / aro del cuello del cuerpo
# 0996 en coordenadas del cuerpo: (z, y). Delante (z<-9,65) continua la recta del primer
# tramo hasta la barbilla (z=-25,8 -> y=657) y mas alla; detras es plano a 673,76.
CORTE_Z = (-9.65, 4.22, 20.72, 29.47)
CORTE_Y = (665.0, 671.83, 673.76, 673.76)
# Bucle completo del aro superior del cuello (cuerpo 0996, borde de la cara de Nico Paz):
# los 8 vertices del aro + los dos delante bajo la barbilla.
NICO_RIM = np.array([
    [-20.0, 665.0, -9.65], [-7.2, 657.0, -25.8], [7.2, 657.0, -25.8], [20.0, 665.0, -9.65],
    [25.75, 671.83, 4.22], [19.56, 673.76, 20.72], [9.5, 673.76, 29.47],
    [-9.5, 673.76, 29.47], [-19.56, 673.76, 20.72], [-25.75, 671.83, 4.22],
])

# Ajuste horizontal por defecto del mod de Valderrama: centra en x el borde del cuello y
# lleva su centro en z al del aro del cuello del cuerpo (z ~ 9,9). Se cambia con --offset.
OX_DEF = 0.7
OZ_DEF = 24.0
# t1_16 en reposo del cuerpo 0996 (si se genera sin --cuerpo).
BX_DEF, BY_DEF, BZ_DEF = -0.002, 670.576, 0.721


def y_corte_nico(z):
    """Altura del corte de Nico Paz (aro del cuello) para cada z del cuerpo."""
    z = np.asarray(z, float)
    pend0 = (CORTE_Y[1] - CORTE_Y[0]) / (CORTE_Z[1] - CORTE_Z[0])
    y = np.interp(z, CORTE_Z, CORTE_Y)
    y = np.where(z < CORTE_Z[0], CORTE_Y[0] + pend0 * (z - CORTE_Z[0]), y)
    return y


def compacta(P, U, I):
    """Quita vertices sin usar y reindexa."""
    P = np.asarray(P, float)
    U = np.asarray(U, float)
    I = np.asarray(I, np.uint32).reshape(-1, 3)
    e = np.sort(I.ravel())
    uq, first = np.unique(e, return_index=True)
    orden = np.argsort(first)
    usados = uq[orden]
    remap = np.full(len(P), -1, np.int64)
    remap[usados] = np.arange(len(usados))
    return P[usados], U[usados], remap[I].astype(np.uint32)


def invierte(I):
    return np.asarray(I, np.uint32).reshape(-1, 3)[:, [0, 2, 1]]


def normales(P, I):
    N = np.zeros_like(P)
    fn = np.cross(P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]])
    for k in range(3):
        np.add.at(N, I[:, k], fn)
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1.0
    return N / ln[:, None]


def es_outward(P, I, centro):
    tri = P[I]
    fn = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
    c = tri.mean(1)
    return float((fn * (c - centro)).sum()) >= 0.0


def recorta(P, U, I, corte=None, yc=None, ruta=''):
    """Recorta por la superficie y >= yc (si yc) o por la curva de corte (si corte).
    Interpola posicion y UV. Devuelve (P, U, I, quitados)."""
    P = np.asarray(P, float)
    U = np.asarray(U, float)
    I = np.asarray(I, np.uint32).reshape(-1, 3)
    if corte is None and yc is None:
        return P, U, I, 0
    s = (P[:, 1] - yc) if yc is not None else corte(P)
    V = [tuple(p) for p in P]
    VU = [tuple(u) for u in U]
    out = []
    quitados = 0
    for t in I:
        dentro = s[t] >= 0.0
        n = int(dentro.sum())
        if n == 0:
            quitados += 1
            continue
        if n == 3:
            out.append(tuple(int(x) for x in t))
            continue
        poly = []
        for k in range(3):
            i, j = int(t[k]), int(t[(k + 1) % 3])
            if dentro[k]:
                poly.append(i)
            if dentro[k] != dentro[(k + 1) % 3]:
                al = s[i] / (s[i] - s[j])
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


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cara", help="face_high.fmdl")
    ap.add_argument("pelo", help="hair_high.fmdl (o '-' para no poner pelo)")
    ap.add_argument("salida", help="salida .p6m")
    ap.add_argument("--piel", required=True, help="PNG de la piel (face_bsm_alp.ftex -> ftex_png.py)")
    ap.add_argument("--pelo-png", help="PNG del pelo (hair_parts_bsm_alp.ftex -> ftex_png.py)")
    ap.add_argument("--sin-pelo", action="store_true", help="no incluir las mallas del pelo")
    ap.add_argument("--sin-cuello", action="store_true", help="no incluir la pieza 0 (solo la pieza 2)")
    ap.add_argument("--corte-y", type=float, default=None,
                    help="corte horizontal y >= Y en coordenadas del cuerpo (sustituye a la curva de Nico)")
    ap.add_argument("--sin-corte", action="store_true", help="no recortar (cabeza completa con busto)")
    ap.add_argument("--corte-pelo", action="store_true", help="aplicar el corte tambien al pelo")
    ap.add_argument("--cuerpo", help="P6M FULL del cuerpo donde fusionar la cabeza (opcional)")
    ap.add_argument("--hueso", default="t1_16", help="hueso de la cabeza en el SKEL del cuerpo (t1_16)")
    ap.add_argument("--offset", default=None,
                    help="x,y,z en espacio del cuerpo (por defecto: %.2f, auto, %.2f)" % (OX_DEF, OZ_DEF))
    a = ap.parse_args()

    M = F.fmdl(a.cara)
    P2 = F.transforma(M[2][0])
    U2 = np.asarray(M[2][1], float)
    I2 = np.asarray(M[2][2], np.uint32)
    # UV de piel sana bajo la barbilla (para la tapa del cuello)
    uv_cap = np.asarray(U2[int(np.argmin(P2[:, 1] + 0.05 * np.abs(P2[:, 2])))], float).copy()
    chin, crown = float(P2[:, 1].min()), float(P2[:, 1].max())
    s_alinea = (222.0 + 1320.0) / (crown - chin) if crown > chin else 1.0
    sy = s_alinea / 16.0                      # menton/ coronilla PSP: 1542 unidades
    piezas = [["cara", P2, U2, I2, "piel"]]

    if not a.sin_cuello:
        P0 = F.transforma(M[0][0])
        U0 = np.asarray(M[0][1], float)
        T0 = np.asarray(M[0][2], np.uint32)
        comps = F.componentes(P0, T0)
        print("pieza 0: %d componentes (cuello/pecho + ovalo del ojo), %d tri" % (len(comps), len(T0)))
        piezas.append(["pieza0", P0, U0, T0, "piel"])

    if a.pelo and a.pelo != "-" and not a.sin_pelo:
        H = F.fmdl(a.pelo)
        for k, (P, U, I, mat) in enumerate(H):
            if P is None:
                continue
            piezas.append(["pelo%d" % k, F.transforma(P), np.asarray(U, float),
                           np.asarray(I, np.uint32), "pelo"])
        print("pelo: %d mallas" % sum(1 for p in piezas if p[4] == "pelo"))

    body = P6M.read_p6m_file(a.cuerpo) if a.cuerpo else None
    bone_idx = None
    if body is not None:
        nombres = [b.get("name", "") for b in body.get("bones", [])]
        if a.hueso not in nombres:
            sys.exit("no encuentro el hueso %s en %s (hay: %s)" % (
                a.hueso, a.cuerpo, ", ".join(nombres[:20])))
        bone_idx = nombres.index(a.hueso)
        inv = np.array(body["bones"][bone_idx]["inv_bind"], float).reshape(4, 4)
        bind = np.linalg.inv(inv)
        bx, by, bz = (float(x) for x in bind[3, :3])
        tex_base = len(body.get("textures", []))
    else:
        bx, bz, by = BX_DEF, BZ_DEF, BY_DEF
        tex_base = 0
    # y_cuerpo = y_up*sy + oy con la misma correspondencia que la cara PSP (menton +222)
    oy = -chin * sy + by - 222.0 / 16.0
    if a.offset:
        ox, oy, oz = (float(x) for x in a.offset.split(","))
    else:
        ox, oz = OX_DEF, OZ_DEF

    def a_cuerpo(P):
        return np.c_[P[:, 2] / 16.0 + ox, P[:, 1] * sy + oy, -P[:, 0] / 16.0 + oz]

    corte_curva = None
    if not a.sin_corte and a.corte_y is None:
        corte_curva = lambda P: P[:, 1] - y_corte_nico(P[:, 2])

    todas = []
    for nombre, P, U, I, tipo in piezas:
        if len(I) == 0:
            continue
        Q = a_cuerpo(P)
        J = np.asarray(I, np.uint32).reshape(-1, 3)
        if not a.sin_corte and a.corte_y is None and (tipo != "pelo" or a.corte_pelo):
            Q, U, J, fuera = recorta(Q, U, J, corte=corte_curva)
            if fuera:
                print("%s: %d triangulos fuera (corte de Nico)" % (nombre, fuera))
        elif a.corte_y is not None and (tipo != "pelo" or a.corte_pelo):
            Q, U, J, fuera = recorta(Q, U, J, yc=a.corte_y)
            if fuera:
                print("%s: %d triangulos bajo y=%.1f fuera" % (nombre, fuera, a.corte_y))
        Q, U, J = compacta(Q, U, J)
        todas.append([nombre, Q, U, J, tipo])

    # las caras de piel deben mirar hacia fuera del centro de la cabeza
    centro = 0.5 * (P2.min(0) + P2.max(0))
    centro = a_cuerpo(centro[None, :])[0]
    if not es_outward(todas[0][1], todas[0][3], centro):
        print("orientacion: invierto el winding de la cabeza")
        for p in todas:
            p[3] = invierte(p[3])

    # ---- tapa del cuello: cierra la abertura del corte ----
    # El borde recortado de la piel queda abierto; se cose con una tapa de piel sobre la
    # superficie de corte que cubre a la vez el borde de la cara y el aro del cuello del
    # cuerpo (NICO_RIM), para que la union no se vea hueca.
    if not a.sin_corte:
        def f_corte(Q):
            return Q[:, 1] - (a.corte_y if a.corte_y is not None else y_corte_nico(Q[:, 2]))
        bpts, buvs = [], []
        for nombre, Q, U, J, tipo in todas:
            if tipo != "piel":
                continue
            e = np.sort(np.concatenate([J[:, [0, 1]], J[:, [1, 2]], J[:, [2, 0]]]), axis=1)
            uq, cnt = np.unique(e, axis=0, return_counts=True)
            bd = uq[cnt == 1]
            if not len(bd):
                continue
            d = np.abs(f_corte(Q))
            near = d < 0.08
            on = bd[near[bd[:, 0]] & near[bd[:, 1]]]
            if len(on):
                vs = np.unique(on)
                bpts.append(Q[vs])
                buvs.append(U[vs])
        if bpts:
            bp = np.vstack(bpts)
            bu = np.vstack(buvs)
            pts2 = bp[:, [0, 2]].copy()
            if a.corte_y is None:
                pts2 = np.vstack([pts2, NICO_RIM[:, [0, 2]]])
            # envolvente convexa (x,z) -> triangulacion en abanico
            pts_s = sorted(map(tuple, np.round(pts2, 4)))
            def cr(o, a, b):
                return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
            lo = []
            for p_ in pts_s:
                while len(lo) >= 2 and cr(lo[-2], lo[-1], p_) <= 0:
                    lo.pop()
                lo.append(p_)
            up = []
            for p_ in reversed(pts_s):
                while len(up) >= 2 and cr(up[-2], up[-1], p_) <= 0:
                    up.pop()
                up.append(p_)
            hull = np.array(lo[:-1] + up[:-1], float)
            if len(hull) >= 3:
                cen2 = hull.mean(0)
                ycap = (lambda z: a.corte_y) if a.corte_y is not None else y_corte_nico
                # UV de piel bajo la barbilla (evita texturas oscuras del borde recortado)
                uv0 = uv_cap.copy()
                cp = [np.array([cen2[0], float(ycap(cen2[1])) + 0.06, cen2[1]])]
                cu = [uv0]
                for x_, z_ in hull:
                    cp.append(np.array([x_, float(ycap(z_)) + 0.06, z_]))
                    cu.append(uv0)
                ci = []
                nh = len(hull)
                for k in range(nh):
                    ci.append((0, 1 + k, 1 + (k + 1) % nh))
                cp = np.array(cp, float)
                cu = np.array(cu, float)
                ci = np.array(ci, np.uint32)
                # normal hacia arriba: el visor pinta la cara vista desde abajo con la luz
                # de arriba, asi la tapa se ve del tono de la piel y no como un hueco oscuro
                n0 = np.cross(cp[ci[0, 1]] - cp[ci[0, 0]], cp[ci[0, 2]] - cp[ci[0, 0]])
                if n0[1] < 0:
                    ci = ci[:, [0, 2, 1]]
                todas.append(["tapa_cuello", cp, cu, ci, "piel"])
                print("tapa de cuello: %d v / %d tri (cierra el corte)" % (len(cp), len(ci)))

    # atlas: texturas PES 2021 tal cual (piel a 512, UVs sin tocar)
    from PIL import Image
    piel = Image.open(a.piel).convert("RGBA")
    if max(piel.size) > 512:
        piel = piel.resize((512, 512), Image.LANCZOS)
    textures = [dict(w=piel.width, h=piel.height, rgba=piel.tobytes())]
    print("atlas piel: %dx%d" % (piel.width, piel.height))
    mats = [P6M.mat_default("cara", tex=tex_base)]
    hay_pelo = any(p[4] == "pelo" for p in todas)
    if hay_pelo:
        if a.pelo_png:
            pelo = Image.open(a.pelo_png).convert("RGBA")
            if max(pelo.size) > 512:
                pelo = pelo.resize((512, 512), Image.LANCZOS)
            textures.append(dict(w=pelo.width, h=pelo.height, rgba=pelo.tobytes()))
            print("atlas pelo: %dx%d" % (pelo.width, pelo.height))
            mats.append(P6M.mat_default("pelo", tex=tex_base + 1))
        else:
            print("aviso: sin --pelo-png el pelo sale sin textura", file=sys.stderr)
            mats.append(P6M.mat_default("pelo", tex=-1))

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
               ((bpiel, 0, 0x9001), (bpelo, 1, 0x9002)) if b is not None]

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
                     profile=P6M.PROFILE_FULL if len(sections) > 1 else P6M.PROFILE_SIMPLE,
                     source=os.path.basename(a.salida))

    blob = P6M.write_p6m(a.salida, model)
    print("%s: %d vertices, %d triangulos, %d secciones, %d material(es), %d textura(s), %d B" % (
        a.salida, len(model["vertices"]), len(model["indices"]) // 3, len(model["sections"]),
        len(model["materials"]), len(model["textures"]), len(blob)))
    print("  ajuste: sy %.6f (alinea PSP %.4f)  offset (%.3f, %.3f, %.3f)  corte: %s  hueso: %s" % (
        sy, s_alinea, ox, oy, oz,
        "no" if a.sin_corte else ("y=%.1f" % a.corte_y if a.corte_y is not None else "curva Nico"),
        a.hueso if body is not None else "-"))


if __name__ == "__main__":
    main()
