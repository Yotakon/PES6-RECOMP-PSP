#!/usr/bin/env python3
"""Cara de PES 2021 (FMDL) -> modelo P6M para el port, sin pecho ni cuello.

Para la importacion por defecto de un modelo PES 2021 completo (cara+cuello+pelo, corte de
Nico Paz, pelo a 1024 y alpha-test) usar fmdl_cabeza.py o pes2021_a_p6m.py; este script
queda para piezas sueltas y pruebas (p.ej. solo cara, sin recorte o sin pelo).

Junta las piezas de la cara que van rigidas al hueso de la cabeza y descarta la malla 0
(pecho/cuello), salvo su pieza de fondo de cuenca, que es la que tapa el recorte del pomulo.
Corta por un plano bajo el menton con interpolacion de UV, relaja el anillo del corte y lo
tapa con un abanico, para que el borde quede limpio como en la cara de PES 6 PC.

  fmdl_face.py FACE_HIGH.fmdl ORAL.fmdl SALIDA.mesh [--corte-y -1035] [--sin-fondo] [--sin-oral]

Piezas (face_high.fmdl, medidas con el mod de Valderrama):
  0 cuello/pecho (se descarta) + fondo de cuenca (se conserva)
  1 parche de pomulo (se funde con la cabeza)   2 cabeza   3 cejas   5 pestanas/parpados
  4 ojos (formato *half*: se sustituyen por los de PES 6 PSP con --ojos)
  6 fondo/oclusion de la cuenca
oral.fmdl: dientes y boca interior.

Salida P6M v1 (docs/P6M_FORMAT.md): GEOM+MATL(+TEX embebida si se pasa --atlas)+META.
Unidades de la cara (int16 del GE). Ya no se escribe P6M1.
"""
import argparse
import math
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

ESCALA = 7032.7
CENTRO = (-349.9, -12315.3, -31.6)


def _fmdl(path, con_normales=False):
    """Mallas del FMDL: (P, U, I, material) o (P, U, I, material, N) con las normales
    autoradas use=2 (half4 xyz; w=1) tal cual vienen en el FMDL, sin recalcularlas."""
    d = open(path, "rb").read()
    desc = struct.unpack_from("<Q", d, 8)[0]
    n0, n1, o0, l0, o1 = struct.unpack_from("<IIIII", d, 32)
    S = {}
    for i in range(n0):
        t, c, o = struct.unpack_from("<HHI", d, desc + 8 * i)
        S[t] = (c, o0 + o)
    buf = None
    for i in range(n1):
        t, o, l = struct.unpack_from("<III", d, desc + 8 * n0 + 12 * i)
        if t == 2:
            buf = o1 + o
    bo = [struct.unpack_from("<III", d, S[14][1] + 16 * i) for i in range(S[14][0])]
    out = []
    for k in range(S[3][0]):
        p = S[3][1] + 48 * k
        mat = struct.unpack_from("<H", d, p + 4)[0]
        nv = struct.unpack_from("<H", d, p + 10)[0]
        first, nf = struct.unpack_from("<II", d, p + 16)
        nm, nvf, _, _, fm, fv = struct.unpack_from("<4B2H", d, S[9][1] + 8 * k)
        P = U = N = None
        for j in range(nm):
            bi, cnt, stride, typ, off = struct.unpack_from("<4BI", d, S[10][1] + 8 * (fm + j))
            for q in range(cnt):
                use, dt, vo = struct.unpack_from("<BBH", d, S[11][1] + 4 * fv)
                fv += 1
                base = buf + bo[bi][2] + off + vo
                if use in (0, 8) or (con_normales and use == 2):
                    code, ncomp = {1: ("<f4", 3), 6: ("<f2", 4), 7: ("<f2", 2)}[dt]
                    a = np.array([np.frombuffer(d, code, ncomp, base + stride * v) for v in range(nv)], float)
                    if use == 0:
                        P = a[:, :3]
                    elif use == 8:
                        U = a[:, :2]
                    else:
                        N = a[:, :3]
        if con_normales and N is None:
            raise SystemExit("FMDL %s malla %d sin normales autoradas (use=2)" % (path, k))
        fb = [b for b in bo if b[0] == 1][0]
        I = np.frombuffer(d, "<u2", nf, buf + fb[2] + 2 * first).reshape(-1, 3)
        out.append((P, U, I, mat, N) if con_normales else (P, U, I, mat))
    return out


def fmdl(path):
    """Mallas del FMDL: lista de (P, U, I, material)."""
    return _fmdl(path, False)


def fmdl_normales(path):
    """Como fmdl() pero incluye las normales autoradas use=2 de cada vertice: (P,U,I,mat,N)."""
    return _fmdl(path, True)


def materiales(path):
    """Nombres de las instancias de material del FMDL, en el mismo orden que el indice
    `material` que devuelve fmdl(). Sirve para clasificar las mallas de hair_high.fmdl
    (cuero cabelludo/pelo/anillo del cuello) sin depender del orden de las mallas."""
    d = open(path, "rb").read()
    desc = struct.unpack_from("<Q", d, 8)[0]
    n0, n1, o0, _l0, o1 = struct.unpack_from("<IIIII", d, 32)
    S = {}
    for i in range(n0):
        t, c, o = struct.unpack_from("<HHI", d, desc + 8 * i)
        S[t] = (c, o0 + o)
    B1 = {}
    for i in range(n1):
        t, o, l = struct.unpack_from("<III", d, desc + 8 * n0 + 12 * i)
        B1[t] = (o1 + o, l)
    strings = []
    if 12 in S:
        for i in range(S[12][0]):
            bid, length, off = struct.unpack_from("<HHI", d, S[12][1] + 8 * i)
            bo, _bl = B1[bid]
            strings.append(d[bo + off: bo + off + length].decode("utf-8", "replace"))
    nombres = []
    if 4 in S:
        for i in range(S[4][0]):
            name_id = struct.unpack_from("<H", d, S[4][1] + 16 * i)[0]
            nombres.append(strings[name_id] if name_id < len(strings) else "")
    return nombres


def rig(path):
    """Esqueleto y pesos de skinning del FMDL (PES 2021).

    Devuelve (bones, weights):
      bones: lista de dict(name, parent, pivot) con pivot global (x,y,z) en coordenadas
             crudas del FMDL (las mismas de fmdl()[k][0]);
      weights: lista por malla (mismo orden que fmdl()) de arrays (nv, nbones) float32,
               pesos normalizados a 1 (suma de los 4 slots uint8/255 de boneMapping).
    Los indices de hueso por vertice son indices globales del bloque de huesos (via
    boneGroups); no se pierde ningun slot valido > 0."""
    d = open(path, "rb").read()
    desc = struct.unpack_from("<Q", d, 8)[0]
    n0, n1, o0, _l0, o1 = struct.unpack_from("<IIIII", d, 32)
    S, B1 = {}, {}
    for i in range(n0):
        t, c, o = struct.unpack_from("<HHI", d, desc + 8 * i)
        S[t] = (c, o0 + o)
    for i in range(n1):
        t, o, l = struct.unpack_from("<III", d, desc + 8 * n0 + 12 * i)
        B1[t] = (o1 + o, l)
    strings = []
    if 12 in S:
        for i in range(S[12][0]):
            bid, length, off = struct.unpack_from("<HHI", d, S[12][1] + 8 * i)
            bo, _bl = B1[bid]
            strings.append(d[bo + off: bo + off + length].decode("utf-8", "replace"))
    bones = []
    if 0 in S:
        for i in range(S[0][0]):
            base = S[0][1] + 48 * i
            name_id, parent_id = struct.unpack_from("<Hh", d, base)
            px, py, pz = struct.unpack_from("<3f", d, base + 32)   # globalPosition xyz
            nm = strings[name_id] if name_id < len(strings) else "bone_%d" % i
            par = bones[parent_id]["name"] if 0 <= parent_id < len(bones) else None
            bones.append(dict(name=nm, parent=par, pivot=np.array([px, py, pz], np.float32)))
    nb = len(bones)
    groups = []
    if 5 in S:
        for i in range(S[5][0]):
            base = S[5][1] + 68 * i
            cnt = struct.unpack_from("<H", d, base + 2)[0]
            cnt = min(cnt, 32)
            groups.append(list(struct.unpack_from("<%dH" % cnt, d, base + 4)) if cnt else [])
    buf = B1[2][0] if 2 in B1 else 0
    bo = [struct.unpack_from("<III", d, S[14][1] + 16 * i) for i in range(S[14][0])] if 14 in S else []
    weights = []
    for k in range(S[3][0]):
        p = S[3][1] + 48 * k
        nv = struct.unpack_from("<H", d, p + 10)[0]
        bg_id = struct.unpack_from("<H", d, p + 6)[0]
        bg = groups[bg_id] if bg_id < len(groups) else []
        nm, nvf, _, _, fm, fv = struct.unpack_from("<4B2H", d, S[9][1] + 8 * k)
        ws = ind = None
        for j in range(nm):
            bi, cnt, stride, typ, off = struct.unpack_from("<4BI", d, S[10][1] + 8 * (fm + j))
            for q in range(cnt):
                use, dt, vo = struct.unpack_from("<BBH", d, S[11][1] + 4 * fv)
                fv += 1
                base = buf + bo[bi][2] + off + vo
                if use == 1:
                    ws = np.frombuffer(d, "<u1", 4 * nv, base).reshape(nv, 4) if stride == 4 else \
                         np.array([np.frombuffer(d, "<u1", 4, base + stride * v) for v in range(nv)], np.uint8)
                elif use == 7:
                    ind = np.frombuffer(d, "<u1", 4 * nv, base).reshape(nv, 4) if stride == 4 else \
                          np.array([np.frombuffer(d, "<u1", 4, base + stride * v) for v in range(nv)], np.uint8)
        W = np.zeros((nv, nb), np.float32)
        if ws is not None and ind is not None and bg:
            for v in range(nv):
                for s in range(4):
                    w = ws[v, s]
                    if not w:
                        continue
                    bi = int(ind[v, s])
                    if bi < len(bg) and bg[bi] < nb:
                        W[v, bg[bi]] += w / 255.0
        weights.append(W)
    return bones, weights


def transforma(P):
    """FMDL (x lateral, y arriba, z delante) -> cara del juego (x delante, y arriba, z lateral)."""
    return np.c_[P[:, 2], P[:, 1], P[:, 0]] * ESCALA + np.array(CENTRO, float)


def borde(Q, I):
    """Vertices del borde (aristas usadas una sola vez)."""
    e = np.sort(np.concatenate([I[:, [0, 1]], I[:, [1, 2]], I[:, [2, 0]]]), axis=1)
    uq, cnt = np.unique(e, axis=0, return_counts=True)
    return np.unique(uq[cnt == 1].ravel())


def componentes(Q, I):
    """Componentes conexas de la malla: lista de listas de indices de vertice."""
    par = list(range(len(Q)))

    def f(a):
        while par[a] != a:
            par[a] = par[par[a]]
            a = par[a]
        return a

    for t in I:
        for k in (1, 2):
            par[f(t[k])] = f(t[0])
    comp = {}
    for i in range(len(Q)):
        comp.setdefault(f(i), []).append(i)
    return list(comp.values())


def fondo_cuenca(M):
    """La pieza de la malla 0 que no es pecho/cuello: la que llega mas arriba (la cuenca)."""
    P0 = transforma(M[0][0])
    keep = max(componentes(P0, M[0][2]), key=lambda vs: P0[vs][:, 1].max())
    sel = np.zeros(len(P0), bool)
    sel[keep] = True
    tri = M[0][2][sel[M[0][2]].all(1)]
    return P0, M[0][1], tri, keep


def cuencas(Q, I):
    """Centros y radios de las cuencas de los ojos (bucles de borde a la altura del ojo)."""
    e = np.sort(np.concatenate([I[:, [0, 1]], I[:, [1, 2]], I[:, [2, 0]]]), axis=1)
    uq, cnt = np.unique(e, axis=0, return_counts=True)
    bd = uq[cnt == 1]
    par = list(range(len(Q)))

    def f(a):
        while par[a] != a:
            par[a] = par[par[a]]
            a = par[a]
        return a

    for x, y in bd:
        par[f(x)] = f(y)
    loops = {}
    for x, y in bd:
        loops.setdefault(f(x), set()).update([x, y])
    out = []
    for vs in loops.values():
        A = Q[list(vs)]
        c = A.mean(0)
        if 5 <= len(vs) <= 40 and -520 < c[1] < -240 and abs(c[2]) > 50:
            dz = float(A[:, 2].max() - A[:, 2].min()) * 0.5
            dy = float(A[:, 1].max() - A[:, 1].min()) * 0.5
            out.append((c, float(np.hypot(A[:, 2] - c[2], A[:, 1] - c[1]).max()), dz, dy))
    if len(out) == 1:                       # el otro lado no tiene hueco: se espeja
        c, r, dz, dy = out[0]
        out.append((np.array([c[0], c[1], -c[2]]), r, dz, dy))
    return out


def discos_ojos(Q, I, seg=16, rf=0.90, off=0.12, rv=0.55):
    """Ojos redondos (un abanico por cuenca) con la textura de ojos (esfera completa).

    La cara de PES 2021 trae los ojos en otro formato (half, local a un hueso) y los 16
    vertices de la cara de PES 6 PSP no son la esfera: es mas simple y mas fiable poner un
    disco en cada cuenca, orientado hacia fuera de la cabeza y con la UV 0..1 del trozo de
    ojos del atlas. Devuelve (V, UV, tri).
    """
    cs = cuencas(Q, I)
    if not cs:
        sys.exit("no encuentro las cuencas de los ojos")
    # centro de la cabeza: media de la caja de la malla (sin el cuello)
    cen0 = 0.5 * (Q.min(0) + Q.max(0))
    Vs, Us, Is, voff = [], [], [], 0
    for c, r, dz, dy in cs:
        n = c - cen0
        n[0] = max(n[0], 0.2 * np.linalg.norm(n))       # siempre hacia delante (+x)
        n /= np.linalg.norm(n)
        up = np.array([0.0, 1.0, 0.0])
        right = np.cross(up, n)
        if np.linalg.norm(right) < 1e-6:
            right = np.array([0.0, 0.0, 1.0])
        right /= np.linalg.norm(right)
        up = np.cross(n, right)
        up /= np.linalg.norm(up)
        R = dz * rf if dz > 0 else rf * r                # ancho y alto del ojo pintado
        Vv = dy * rv if dy > 0 else rv * r
        # la cara del ojo: el x de la superficie de la cabeza en esa ventana (los dos lados no son
        # simetricos; sin esto el ojo de un lado se queda detras de la piel)
        win = (np.abs(Q[:, 2] - c[2]) < 1.4 * max(dz, 1)) & (np.abs(Q[:, 1] - c[1]) < 2.0 * max(dy, 1)) & (Q[:, 0] > 0.4 * Q[:, 0].max())
        xsup = float(Q[win, 0].max()) if win.any() else c[0]
        p0 = np.array([xsup + 4.0, c[1], c[2]])
        V = [p0]
        UV = [(0.5, 0.5)]
        for k in range(seg):
            a = 2.0 * math.pi * k / seg
            d = math.cos(a) * right * R + math.sin(a) * up * Vv
            V.append(p0 + d)
            # el ojo visible es una rendija: se toma una banda de la textura para que el iris no se aplaste
            asp = max(R / max(Vv, 1e-6), 1.0)
            UV.append((0.5 + 0.5 * math.cos(a),
                       0.5 + 0.5 * math.sin(a) / asp))
        tri = []
        for k in range(seg):
            tri.append((0, 1 + k, 1 + (k + 1) % seg))
        Vs.append(np.array(V))
        Us.append(np.array(UV))
        Is.append(np.array(tri) + voff)
        voff += len(V)
    return np.vstack(Vs), np.vstack(Us), np.vstack(Is)


def esferas_ojos(Q, I, nlat=10, nlon=16, rf=0.95, atras=0.35):
    """Globos oculares: una esfera por cuenca, metida hacia dentro (atras*r) para que el
    parpado pintado la tape por el borde. La UV es la proyeccion frontal de la esfera sobre
    el trozo de ojos del atlas (el iris queda al frente)."""
    cs = cuencas(Q, I)
    if not cs:
        sys.exit("no encuentro las cuencas de los ojos")
    cen0 = 0.5 * (Q.min(0) + Q.max(0))
    Vs, Us, Is, voff = [], [], [], 0
    for c, r, dz, dy in cs:
        n = c - cen0
        n[0] = max(n[0], 0.2 * np.linalg.norm(n))
        n /= np.linalg.norm(n)
        up = np.array([0.0, 1.0, 0.0])
        right = np.cross(up, n)
        right /= np.linalg.norm(right)
        up = np.cross(n, right)
        up /= np.linalg.norm(up)
        R = rf * r
        esc = min(max(min(dz / R, dy / R), 0.25), 1.0) if dz > 0 else 1.0
        # el globo va detras del hueco: su polo delantero queda en la piel (los lados no son simetricos)
        win = (np.abs(Q[:, 2] - c[2]) < 1.4 * max(r, 1)) & (np.abs(Q[:, 1] - c[1]) < 1.0 * max(r, 1)) & (Q[:, 0] > 0.4 * Q[:, 0].max())
        xsup = float(Q[win, 0].max()) if win.any() else c[0]
        cen = np.array([xsup + 2.0 - R, c[1], c[2]])
        V, UV = [], []
        for i in range(1, nlat):
            th = math.pi * i / nlat                 # 0..pi desde el polo +n
            for j in range(nlon):
                ph = 2.0 * math.pi * j / nlon
                d = (math.sin(th) * math.cos(ph) * right + math.sin(th) * math.sin(ph) * up +
                     math.cos(th) * n)
                V.append(cen + R * d)
                a = math.sin(th) * math.cos(ph)
                b = math.sin(th) * math.sin(ph)
                # la parte del globo que se ve por el hueco ocupa toda la textura del ojo
                UV.append((min(max(0.5 + 0.40 * a / esc, 0.10), 0.90),
                           min(max(0.5 + 0.40 * b / esc, 0.10), 0.90)))
        top = len(V); V.append(cen + R * n); UV.append((0.5, 0.5))
        bot = len(V); V.append(cen - R * n); UV.append((0.5, 0.0))
        tri = []
        for i in range(nlat - 2):
            for j in range(nlon):
                a = i * nlon + j
                b = (i + 1) * nlon + j
                a2 = i * nlon + (j + 1) % nlon
                b2 = (i + 1) * nlon + (j + 1) % nlon
                tri.append((a, b, a2)); tri.append((a2, b, b2))
        for j in range(nlon):
            tri.append((top, (j + 1) % nlon, j))
            tri.append((bot, (nlat - 2) * nlon + j, (nlat - 2) * nlon + (j + 1) % nlon))
        Vs.append(np.array(V)); Us.append(np.array(UV)); Is.append(np.array(tri) + voff)
        voff += len(V)
    return np.vstack(Vs), np.vstack(Us), np.vstack(Is)


def ojos_psp(path, cuencas, uv_ref):
    """Los 16 vertices de ojos de una cara de PES 6 PSP, puestos en las cuencas del FMDL."""
    import zlib
    d = open(path, "rb").read()
    if d[:4] == b"\x00\x06\x01\x00":
        d = zlib.decompress(d[32:32 + struct.unpack_from("<I", d, 4)[0]])
    b = d[0x20:]                            # bloque 0: el modelo de la cara
    c = struct.unpack_from("<I", b, 0x24)[0]
    while c + 0xB0 < len(b):
        size = struct.unpack_from("<I", b, c)[0]
        if struct.unpack_from("<I", b, c + 0x10)[0] == 16:
            break
        if not size:
            sys.exit("no encuentro el trozo de ojos (16 vertices)")
        c += size
    start = struct.unpack_from("<I", b, c + 0x30)[0]
    p = c + (start if 0x80 <= start <= 0xB0 and start % 4 == 0 else 0xB0)
    org = vaddr = 0
    while p + 4 <= len(b):
        w = struct.unpack_from("<I", b, p)[0]
        cmd, arg = w >> 24, w & 0xFFFFFF
        if cmd == 0x14:
            org = p
        elif cmd == 0x01:
            vaddr = arg
        elif cmd == 0x0B:
            break
        p += 4
    vd = org + vaddr
    V, UV = [], []
    for i in range(16):
        tu, tv = struct.unpack_from("<HH", b, vd + 14 * i)
        x, y, z = struct.unpack_from("<3h", b, vd + 14 * i + 8)
        V.append((x, y, z))
        UV.append(((tu - 32768) / 4096.0, (tv - 32768) / 4096.0))
    V, UV = np.array(V, float), np.array(UV, float)
    idx = list(struct.unpack_from("<16H", b, vd + 16 * 14))
    tri, k = [], 0
    for n in (3, 4, 3, 6):
        st = idx[k:k + n]
        k += n
        for j in range(n - 2):
            tri.append((st[j], st[j + 1], st[j + 2]) if j % 2 == 0 else (st[j + 1], st[j], st[j + 2]))
    for (cen, rad), sgn in zip(cuencas, (1, -1)):
        g = [i for i in range(16) if (V[i, 2] > 0) == (sgn > 0)]
        A = V[g]
        cc = A.mean(0)
        r = max(np.hypot(A[:, 2] - cc[2], A[:, 1] - cc[1]).max(), 1)
        s = rad / r
        for i in g:
            V[i] = cen + (V[i] - cc) * s
    if uv_ref is not None:
        u0, u1 = UV[:, 0].min(), UV[:, 0].max()
        v0, v1 = UV[:, 1].min(), UV[:, 1].max()
        a0, a1 = uv_ref[:, 0].min(), uv_ref[:, 0].max()
        b0, b1 = uv_ref[:, 1].min(), uv_ref[:, 1].max()
        UV = np.c_[a0 + (UV[:, 0] - u0) / (u1 - u0) * (a1 - a0), b0 + (UV[:, 1] - v0) / (v1 - v0) * (b1 - b0)]
    return V, UV, np.array(tri)


def cara_pc(path):
    """Cara de PES 6 PC (.bin, Kitserver): vertices en unidades de PC (x adelante, y abajo, z lateral)."""
    import zlib
    d = open(path, "rb").read()
    clen = struct.unpack_from("<I", d, 4)[0]
    z = zlib.decompress(d[32:32 + clen])
    n = struct.unpack_from("<I", z, 0)[0]
    offs = [struct.unpack_from("<I", z, 8 + 4 * k)[0] for k in range(n)] + [len(z)]
    m = z[offs[0]:offs[1]]
    vb, ib = struct.unpack_from("<II", m, 0x10)
    cnt, stride = struct.unpack_from("<HH", m, vb + 8)
    V = np.array([struct.unpack_from("<3f", m, vb + 16 + i * stride) for i in range(cnt)], float)
    return V


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("fmdl", help="face_high.fmdl")
    ap.add_argument("oral", nargs="?", help="oral.fmdl (dientes); '-' para no incluirlo")
    ap.add_argument("salida", help="salida .p6m (P6M v1)")
    ap.add_argument("--corte-y", type=float, default=None,
                    help="plano del corte (unidades de la cara; por defecto no se corta)")
    ap.add_argument("--piezas", help="lista de piezas del FMDL a juntar (por defecto 2; p.ej. 2,1)")
    ap.add_argument("--quita", help="indices de triangulo a borrar (los de preview_malla.py), p.ej. \"1234,1235\"")
    ap.add_argument("--detalles", action="store_true",
                    help="incluye cejas/pestanas/parpados/oclusion (piezas 1/3/5/6; necesitan su "
                         "propia textura: con el atlas de la piel se ven mal)")
    ap.add_argument("--sin-fondo", action="store_true", help="no incluir el fondo de la cuenca")
    ap.add_argument("--corte-p6-lado", type=int, default=0, choices=(0, 1, -1),
                    help="recortar solo el ojo de un lado (+1/-1); 0 = los dos")
    ap.add_argument("--pomulo", action="store_true",
                    help="el fondo de cuenca de la malla 0 se pone en los DOS ojos (espejado)")
    ap.add_argument("--atlas", help="PNG del atlas (se embebe como TEX en el P6M, 512 de lado como mucho)")
    ap.add_argument("--ojos", help="entrada de cara de PES 6 PSP (0_text.afs) de donde salen los 16 vertices de ojos")
    ap.add_argument("--flip-y", action="store_true", help="invierte Y (el modelo del juego va con Y hacia abajo)")
    ap.add_argument("--ref", help="cara de PES 6 PC (.bin) de referencia: escala por su altura y alinea menton/nariz")
    ap.add_argument("--ref-unit", type=float, default=16.0, help="unidades de la cara de PC por unidad int16 (16 medido)")
    ap.add_argument("--ref-scale", type=float, default=0.0, help="escala propia (0 = la que da la altura de la referencia)")
    ap.add_argument("--ring", type=float, default=90.0, help="radio del anillo del cuello (int16; la cara de PC: 90; 0 = sin encoger)")
    ap.add_argument("--shift", default="0,0,0", help="desplazamiento final x,y,z en int16")
    ap.add_argument("--alinea-psp", action="store_true",
                    help="espeja Y y encaja la cara en el espacio de la cara de PES 6 PSP "
                         "(menton +222, coronilla -1320)")
    ap.add_argument("--ojos-tex", help="PNG de los ojos (sclera): se pega en la esquina 0.75..1 del atlas")
    ap.add_argument("--ojos-off", default="0,0,0",
                    help="desplazamiento de la malla de ojos (x,y,z en unidades de la cara)")
    ap.add_argument("--ojos-dentro", type=float, default=0.10,
                    help="cuanto se mete el ojo hacia dentro (factor de r; 0 = en el plano)")
    ap.add_argument("--corte-p6", type=float, default=0.0,
                    help="recorta la cabeza con la silueta de la pieza 6 (factor de escala de la "
                         "silueta; 0 = no). La pieza 6 es la oclusion del ojo y marca el hueco")
    ap.add_argument("--ojo-hueco", type=float, default=0.0,
                    help="abre un hueco en la cabeza en cada cuenca (factor del radio; 1.0 = el bucle). "
                         "Las caras de PSP tienen hueco en los ojos y los pinta la textura")
    ap.add_argument("--ojos-r", type=float, default=1.08, help="radio horizontal del ojo (factor de r)")
    ap.add_argument("--ojos-rv", type=float, default=1.25, help="radio vertical del ojo (factor de r)")
    ap.add_argument("--ojos-esfera", action="store_true", help="globo ocular (esfera) en vez del disco")
    ap.add_argument("--ojos-oval", action="store_true",
                    help="usa la pieza de la cuenca de la malla 0 (58 v, un ojo) para los dos ojos")
    ap.add_argument("--ojos-superficie", action="store_true",
                    help="lleva cada tarjeta de ojos al x de la piel (los dos lados no son simetricos)")
    ap.add_argument("--ojos-centra", action="store_true",
                    help="centra cada tarjeta de ojos en su cuenca (la del FMDL viene asimetrica)")
    ap.add_argument("--ojos-malla", type=int,
                    help="pieza del FMDL con la forma del ojo (p.ej. 6); su UV se normaliza al trozo de "
                         "ojos del atlas")
    a = ap.parse_args()
    M = fmdl(a.fmdl)
    piezas = ([int(x) for x in a.piezas.split(",")] if a.piezas else
              [2] + ([1, 3, 5, 6] if a.detalles else []))
    Ps, Us, Is, off = [], [], [], 0
    Q2 = transforma(M[2][0])
    b2 = Q2[borde(Q2, M[2][2])]
    I2 = M[2][2]
    if a.corte_p6 > 0:                   # la silueta de la pieza 6 (oclusion) es el hueco del ojo
        P6 = transforma(M[6][0])
        T6 = M[6][2]
        C6 = P6[T6].mean(1)
        cs6 = cuencas(transforma(M[2][0]), M[2][2])
        # una sola tarjeta (la del ojo que ya trae hueco), espejada y centrada en cada cuenca:
        # asi el recorte es simetrico (las dos tarjetas del FMDL no lo son)
        base = T6[C6[:, 2] > 0] if C6[:, 2].mean() >= 0 else T6[C6[:, 2] < 0]
        B = P6[base]
        Bc = B.mean(1)
        cB = Bc.mean(0)
        Ch = Q2[M[2][2]].mean(1)
        keep = np.ones(len(M[2][2]), bool)
        for cen, r, dz, dy in cs6:
            if a.corte_p6_lado and cen[2] * a.corte_p6_lado < 0:
                continue
            for t, tc in zip(B, Bc):
                Q = t - cB                          # forma centrada
                if cen[2] * cB[2] < 0:              # el otro lado: espejo en z
                    Q = Q * np.array([1.0, 1.0, -1.0])
                Q = Q * a.corte_p6 + np.array(cen[:3]) + (tc - cB) * 0.0
                a2, b2_, c2 = Q
                det = (b2_[1] - a2[1]) * (c2[2] - a2[2]) - (c2[1] - a2[1]) * (b2_[2] - a2[2])
                if abs(det) < 1e-9:
                    continue
                w0 = ((b2_[1] - Ch[:, 1]) * (c2[2] - Ch[:, 2]) - (c2[1] - Ch[:, 1]) * (b2_[2] - Ch[:, 2])) / det
                w1 = ((c2[1] - Ch[:, 1]) * (a2[2] - Ch[:, 2]) - (a2[1] - Ch[:, 1]) * (c2[2] - Ch[:, 2])) / det
                w2 = 1.0 - w0 - w1
                keep &= ~((w0 >= 0) & (w1 >= 0) & (w2 >= 0))
        I2 = M[2][2][keep]
        print("corte con la pieza 6 (simetrico): %d de %d triangulos fuera" % (len(M[2][2]) - len(I2), len(M[2][2])))
    if a.ojo_hueco > 0:                  # hueco en los ojos (la textura de PSP los pinta)
        cs2 = cuencas(Q2, M[2][2])
        I2t = M[2][2]
        keep = np.ones(len(I2t), bool)
        # los huecos que ya existen en la malla no se tocan (el ojo de un lado suele estar abierto)
        e2 = np.sort(np.concatenate([I2t[:, [0, 1]], I2t[:, [1, 2]], I2t[:, [2, 0]]]), axis=1)
        uq2, cn2 = np.unique(e2, axis=0, return_counts=True)
        bd2 = Q2[np.unique(uq2[cn2 == 1].ravel())] if len(uq2) else np.zeros((0, 3))
        for cen, r, dz, dy in cs2:
            if len(bd2) and np.min(np.linalg.norm(bd2 - cen, axis=1)) < 0.5 * r:
                print("ojo (%.0f, %.0f) ya tiene hueco" % (cen[1], cen[2]))
                continue
            dyv = (Q2[:, 1] - cen[1]) / (0.34 * a.ojo_hueco * r)
            dzv = (Q2[:, 2] - cen[2]) / (0.56 * a.ojo_hueco * r)
            inside = (dyv * dyv + dzv * dzv < 1.0) & (Q2[:, 0] > cen[0] - 2.0 * r)
            keep &= ~inside[I2t].any(1)     # fuera el triangulo si toca el hueco
        I2 = M[2][2][keep]
        print("huecos de ojos: %d de %d triangulos" % (len(M[2][2]) - len(I2), len(M[2][2])))
    for mi in piezas:
        Q = transforma(M[mi][0])
        if mi == 1:                        # parche de pomulo: se pega al borde de la cabeza
            for i in range(len(Q)):
                d = np.linalg.norm(b2 - Q[i], axis=1)
                j = int(d.argmin())
                if d[j] < 20.0:
                    Q[i] = b2[j]
        Ps.append(Q)
        Us.append(M[mi][1])
        Is.append((I2 if mi == 2 else M[mi][2]) + off)
        off += len(M[mi][0])
    if not a.sin_fondo:
        f = fondo_cuenca(M)
        if f is None:
            print("aviso: no hay pieza de fondo de cuenca", file=sys.stderr)
        elif a.pomulo:                   # el pomulo, en los dos ojos (el modelo solo lo trae en uno)
            P0, U0, tri, keep = f
            remap = {v: k for k, v in enumerate(keep)}
            T0 = np.array([[remap[i] for i in t] for t in tri])
            Q0c = P0[keep]                    # solo el pomulo, no el pecho
            U0c = np.array(U0, float)[keep]
            for cen, r, dz, dy in cuencas(transforma(M[2][0]), M[2][2]):
                Qc, Uc, Tc = Q0c.copy(), U0c.copy(), T0.copy()
                if Qc[:, 2].mean() * cen[2] < 0:
                    Qc[:, 2] = -Qc[:, 2]
                    Uc[:, 0] = 1.0 - Uc[:, 0]
                    Tc = Tc[:, [0, 2, 1]]
                Qc += (np.array(cen, float) - Qc.mean(0))
                Ps.append(Qc)
                Us.append(Uc)
                Is.append(Tc + off)
                off += len(Qc)
        else:
            P0, U0, tri, keep = f
            Ps.append(P0)
            Us.append(U0)
            Is.append(tri + off)
            off += len(P0)
    if a.oral and a.oral != "-":
        O = fmdl(a.oral)[0]
        Ps.append(transforma(O[0]))
        Us.append(O[1])
        Is.append(O[2] + off)
        off += len(O[0])
    n_ojos = 0
    if a.ojos:
        V, UV, tri = ojos_psp(a.ojos, cuencas(transforma(M[2][0]), M[2][2]), M[4][1])
        n_ojos = len(V)
        Ps.append(V)
        Us.append(UV)
        Is.append(tri + off)
        off += len(V)
    if a.ojos_oval:                      # la cuenca de la malla 0 (un ojo) vale para los dos
        Q0 = transforma(M[0][0])
        comps0 = componentes(Q0, M[0][2])
        keep = [c for c in comps0 if len(c) >= 20 and Q0[c][:, 1].min() > -700]
        cs0 = cuencas(transforma(M[2][0]), M[2][2])
        if not keep:
            sys.exit("no encuentro la pieza de cuenca en la malla 0")
        V0 = Q0[keep[0]]
        UV0 = np.array([M[0][1][i] for i in keep[0]], float)
        tri0 = [t for t in M[0][2] if all(i in set(keep[0]) for i in t)]
        remap = {v: k for k, v in enumerate(keep[0])}
        tri0 = np.array([[remap[i] for i in t] for t in tri0])
        lo, hi = UV0.min(0), UV0.max(0)
        UV0 = (UV0 - lo) / np.maximum(hi - lo, 1e-9)
        Vlist, Ulist, Ilist, off2 = [], [], [], 0
        cen0b = 0.5 * (Q0.min(0) + Q0.max(0))
        for cen, r, dz, dy in cs0:
            V, UVc, Tc = V0.copy(), UV0.copy(), tri0.copy()
            if V[:, 2].mean() * cen[2] < 0:          # el ojo del otro lado: espejo (y winding)
                V[:, 2] = -V[:, 2]
                UVc[:, 0] = 1.0 - UVc[:, 0]
                Tc = Tc[:, [0, 2, 1]]
            V += (np.array(cen, float) - V.mean(0))
            # al x de la piel en la ventana del ojo (los dos lados no son simetricos)
            Q2b = transforma(M[2][0])
            hw = 0.9 * (V[:, 2].max() - V[:, 2].min())
            hh = 1.5 * (V[:, 1].max() - V[:, 1].min())
            win = ((np.abs(Q2b[:, 1] - V[:, 1].mean()) < hh) &
                   (np.abs(Q2b[:, 2] - V[:, 2].mean()) < hw) & (Q2b[:, 0] > 0.4 * Q2b[:, 0].max()))
            if win.any():
                V[:, 0] += float(Q2b[win, 0].max()) + 3.0 - V[:, 0].mean()
            Vlist.append(V); Ulist.append(UVc); Ilist.append(Tc + off2); off2 += len(V)
        V = np.vstack(Vlist); UV = np.vstack(Ulist); tri = np.vstack(Ilist)
        n_ojos = len(V)
        Ps.append(V); Us.append(UV); Is.append(tri + off)
        off += len(V)
    elif a.ojos_malla is not None:         # la forma de ojo que trae el propio FMDL
        V = transforma(M[a.ojos_malla][0])
        ox, oy, oz = (float(v) for v in a.ojos_off.split(","))
        V += np.array([ox, oy, oz])
        if a.ojos_superficie:            # cada tarjeta al x de la piel en su ventana
            Q2b = transforma(M[2][0])
            for sgn in (1.0, -1.0):
                m = V[:, 2] * sgn > 0
                if not m.any():
                    continue
                yc, zc = V[m][:, 1].mean(), V[m][:, 2].mean()
                hw = 0.9 * (V[m][:, 2].max() - V[m][:, 2].min())
                hh = 1.5 * (V[m][:, 1].max() - V[m][:, 1].min())
                win = ((np.abs(Q2b[:, 1] - yc) < hh) & (np.abs(Q2b[:, 2] - zc) < hw) &
                       (Q2b[:, 0] > 0.4 * Q2b[:, 0].max()))
                if win.any():
                    V[m] += float(Q2b[win, 0].max()) + 3.0 - V[m][:, 0].mean()
        if a.ojos_centra:                # cada tarjeta, centrada en su cuenca
            cs = cuencas(transforma(M[2][0]), M[2][2])
            for sgn in (1.0, -1.0):
                m = V[:, 2] * sgn > 0
                if not m.any():
                    continue
                cand = [c for c, r, dz, dy in cs if c[2] * sgn > 0] or [c for c, r, dz, dy in cs]
                tgt = min(cand, key=lambda c: abs(c[2] - V[m][:, 2].mean()))
                V[m] += (tgt - V[m].mean(0))
                print("ojo %s centrado en (%.0f, %.0f, %.0f)" % ("+" if sgn > 0 else "-", tgt[0], tgt[1], tgt[2]))
        UV = np.array(M[a.ojos_malla][1], float)
        for sgn in (1.0, -1.0):          # cada ojo se normaliza por su lado (las dos tarjetas)
            m = V[:, 2] * sgn > 0
            if not m.any():
                continue
            lo, hi = UV[m].min(0), UV[m].max(0)
            UV[m] = (UV[m] - lo) / np.maximum(hi - lo, 1e-9)
        n_ojos = len(V)
        Ps.append(V)
        Us.append(UV)
        Is.append(M[a.ojos_malla][2] + off)
        off += len(V)
    elif a.ojos_esfera:                  # globo ocular (esfera)
        V, UV, tri = esferas_ojos(transforma(M[2][0]), M[2][2], rf=a.ojos_r)
        n_ojos = len(V)
        Ps.append(V)
        Us.append(UV)
        Is.append(tri + off)
        off += len(V)
    elif a.ojos_tex:                     # disco en la cuenca con la textura de la esfera
        V, UV, tri = discos_ojos(transforma(M[2][0]), M[2][2], rf=a.ojos_r, rv=a.ojos_rv,
                                 off=-a.ojos_dentro)
        n_ojos = len(V)
        Ps.append(V)
        Us.append(UV)
        Is.append(tri + off)
        off += len(V)
    P, UV, I = np.vstack(Ps), np.vstack(Us), np.vstack(Is)

    V, VU, F, key = [], [], [], {}

    def vid(p, u):
        k = (round(p[0], 1), round(p[1], 1), round(p[2], 1), round(u[0], 3), round(u[1], 3))
        if k not in key:
            key[k] = len(V)
            V.append(p)
            VU.append(u)
        return key[k]

    for t in I:
        if a.corte_y is None:               # sin corte: la cabeza entera (el cuello lo tapa el cuerpo)
            F.append([vid(P[i], UV[i]) for i in t])
            continue
        ys = P[t][:, 1]
        ins = ys >= a.corte_y
        n = int(ins.sum())
        if n == 0:
            continue
        if n == 3:
            F.append([vid(P[i], UV[i]) for i in t])
            continue
        poly, polyU = [], []
        for k in range(3):
            i, j = int(t[k]), int(t[(k + 1) % 3])
            if ins[k]:
                poly.append(P[i])
                polyU.append(UV[i])
            if ins[k] != ins[(k + 1) % 3]:
                u = (a.corte_y - ys[k]) / (ys[(k + 1) % 3] - ys[k])
                poly.append(P[i] + (P[j] - P[i]) * u)
                polyU.append(UV[i] + (UV[j] - UV[i]) * u)
        for k in range(1, len(poly) - 1):
            F.append([vid(poly[0], polyU[0]), vid(poly[k], polyU[k]), vid(poly[k + 1], polyU[k + 1])])
    V, VU, F = np.array(V), np.array(VU), np.array(F)
    if a.quita:                          # triangulos que se quitan a mano (cuenca del ojo, docs/49)
        q = {int(x) for x in a.quita.replace(" ", "").split(",") if x}
        keep = np.array([i not in q for i in range(len(F))])
        print("quito %d de %d triangulos" % (len(F) - int(keep.sum()), len(F)))
        F = F[keep]

    e = np.sort(np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]]), axis=1)
    uq, cnt = np.unique(e, axis=0, return_counts=True)
    ring = [] if a.corte_y is None else [i for i in np.unique(uq[cnt == 1].ravel()) if abs(V[i, 1] - a.corte_y) < 1e-3]
    for _ in range(6):
        nb = {i: [] for i in ring}
        for x, y in uq[cnt == 1]:
            if x in nb:
                nb[x].append(y)
            if y in nb:
                nb[y].append(x)
        for i in ring:
            if nb[i]:
                V[i] = 0.5 * V[i] + 0.25 * (V[nb[i][0]] + V[nb[i][1]])
    if ring and a.ring > 0:              # el cuello de la cara de PC es un agujero pequeno (r=90)
        cen0 = V[ring].mean(0)
        rr = np.hypot(V[ring][:, 0] - cen0[0], V[ring][:, 2] - cen0[2]).mean()
        if rr > 0:
            k = a.ring / rr
            V[ring, 0] = cen0[0] + (V[ring][:, 0] - cen0[0]) * k
            V[ring, 2] = cen0[2] + (V[ring][:, 2] - cen0[2]) * k
    if ring:
        cen = V[ring].mean(0)
        cuv = VU[ring].mean(0)
        ci = len(V)
        V = np.vstack([V, cen])
        VU = np.vstack([VU, cuv])
        ang = np.arctan2(V[ring][:, 2] - cen[2], V[ring][:, 0] - cen[0])
        order = np.array(ring)[np.argsort(ang)]
        for k in range(len(order)):
            F = np.vstack([F, [ci, order[(k + 1) % len(order)], order[k]]])

    N = np.zeros_like(V)
    fn = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    for k in range(3):
        np.add.at(N, F[:, k], fn)
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1
    N /= ln[:, None]

    if a.ojos_tex:                      # el atlas lleva los ojos en la esquina 0.75..1
        ne = n_ojos
        VU[:len(VU) - ne] *= 0.75
        if ne:
            VU[len(VU) - ne:] = 0.75 + VU[len(VU) - ne:] * 0.25
    sx, sy, sz = (float(v) for v in a.shift.split(","))
    V[:, 0] += sx
    V[:, 1] += sy
    V[:, 2] += sz
    if a.flip_y:                        # el espacio de la cara del juego tiene Y hacia abajo
        V[:, 1] = -V[:, 1]
        N[:, 1] = -N[:, 1]
    if a.alinea_psp:                    # espacio de la cara del juego: menton +222, coronilla -1320
        chin, crown = float(V[:, 1].min()), float(V[:, 1].max())
        s = (222.0 + 1320.0) / (crown - chin) if crown > chin else 1.0
        V[:, 1] = 222.0 - (V[:, 1] - chin) * s
        N[:, 1] = -N[:, 1]
        print("alineado a PSP: escala Y %.4f (menton 222, coronilla -1320)" % s)
    if a.ref:
        R = cara_pc(a.ref) * a.ref_unit  # unidades de PC -> int16 de la cara del juego
        rh = R[:, 1].max() - R[:, 1].min()
        oh = V[:, 1].max() - V[:, 1].min()
        s = a.ref_scale if a.ref_scale > 0 else (rh / oh if oh > 0 else 1.0)
        ao = np.array([V[:, 0].max(), V[:, 1].max(), 0.5 * (V[:, 2].min() + V[:, 2].max())])
        ar = np.array([R[:, 0].max(), R[:, 1].max(), 0.5 * (R[:, 2].min() + R[:, 2].max())])
        V = (V - ao) * s + ar
        print("referencia %s: escala %.4f, nariz %.0f menton %.0f" % (a.ref, s, ar[0], ar[1]))
    textures = []
    mat = P6M.mat_default("default", tex=-1)
    if a.atlas:
        from PIL import Image
        face = Image.open(a.atlas).convert("RGBA")
        if a.ojos_tex:
            # el atlas es 512: la piel en 0..0.75 y los ojos en el trozo 0.75..1
            im = Image.new("RGBA", (512, 512))
            im.paste(face.resize((384, 384), Image.LANCZOS), (0, 0))
            im.paste(Image.open(a.ojos_tex).convert("RGBA").resize((128, 128), Image.LANCZOS), (384, 384))
        else:
            im = face if max(face.size) <= 512 else face.resize((512, 512), Image.LANCZOS)
        mat["tex"] = 0
        textures.append(dict(w=im.width, h=im.height, rgba=im.tobytes()))
        print("atlas embebido: %dx%d" % (im.width, im.height))
    verts = [(tuple(V[i]), tuple(N[i]), tuple(VU[i])) for i in range(len(V))]
    idx = [int(x) for t in F for x in t]
    model = dict(vertices=verts, indices=idx,
                 sections=[P6M.section_default(node=8, mat=0, first_index=0, index_count=len(idx))],
                 materials=[mat], textures=textures,
                 profile=P6M.PROFILE_SIMPLE, source="fmdl_face:%s" % a.fmdl)
    blob = P6M.write_p6m(a.salida, model)
    print("%s: %d vertices, %d triangulos, %d B; corte %s, anillo %d" % (
        a.salida, len(V), len(F), len(blob),
        "no" if a.corte_y is None else "y=%.0f" % a.corte_y, len(ring)))


if __name__ == "__main__":
    main()
