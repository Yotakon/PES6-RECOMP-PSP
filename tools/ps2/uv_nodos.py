#!/usr/bin/env python3
"""Mapa UV por (nodo, categoria) de los cuerpos PS2 de PES 6 frente al cuerpo de PSP.

Motivo: los cuerpos PS2 y PSP estan partidos por nodo/categoria y cada pieza trae su propio mapa UV.
El conversor actual (`kitserver11/tools/pes6_port/pes6_body_port.py`, `transfer_uv`) reescribe la UV de
PS2 tomando el punto mas cercano sobre el triangulo de la malla PSP, lo que no es exacto. Aqui se mide
si basta una transformacion AFIN por pieza (traslacion de celdas + espejo u/v + intercambio de ejes)
para llevar la UV de PS2 a la celda del atlas que espera el juego, y donde no basta.

Unidades (las dos mallas en las mismas):
  PS2: UV u16 en el vertice, 4096 = 1,0            ->  u = u16 / 4096
  PSP: UV u16, convencion (u16 - 0x8000) / 4096    ->  u = (u16 - 0x8000) / 4096
  1,0 = una repeticion completa de la textura (una "celda" de atlas); las UV pueden salir de 0..1 y
  repetir la textura.

Medidas por pieza:
  caja        caja UV (u,v) de PS2 y de PSP en las mismas unidades.
  area        area UV cubierta por los triangulos (mide que trozo de textura usa la pieza).
  celda       celda de atlas de la esquina inferior de la caja (parte entera de u y v).
  vertices    pares de vertices con la MISMA POSICION en bruto dentro de la misma pieza (int16 de PS2
              == posicion PSP redondeada a 1/32768). Si hay >= 3 se ajustan las 8 variantes afines y se
              mide el error exacto (el unico caso en que la afin queda CONFIRMADA).

Clasificacion (por pieza):
  identica / traslacion de celda / traslacion / espejo o giro   la variante afin encaja
  layout distinto                                               ninguna variante encaja
  solo PS2 / solo PSP                                           la otra malla no tiene la pieza
La caja es condicion NECESARIA: una afin de ejes (sin escala) conserva el ancho y el alto de la caja
(salvo intercambio de ejes). Si las cajas no cuadran con ninguna variante, la afin queda descartada.

Uso:
  uv_nodos.py                                  mapa completo (rutas por defecto)
  uv_nodos.py --entry 1187 --bloque 0 --psp-entry 1220 --psp-bloque 1
  uv_nodos.py --tsv uv.tsv                     tabla para hoja de calculo
  uv_nodos.py --resumen                        solo recuentos y totales por nodo
"""
import argparse
import collections
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pes6_afs  # noqa: E402
import pes6_models as pm  # noqa: E402
import pes6_ps2model as pp  # noqa: E402

PS2_DEF = "~/ps2work/0_text.afs"
PSP_DEF = "~/pes6data/psp_0_text.afs"
# Equivalencia de categorias comprobada en el codigo de los dos juegos (ver pes6_body_port.py):
#   PS2 40/41 (cuello) -> PSP 39/40; PS2 53 (resto del guante) -> PSP 1.
PS2_TO_PSP_CAT = {40: 39, 41: 40, 53: 1}
TOL_CELDA = 0.02          # una traslacion es "de celda" si su distancia a un entero es menor que esto
TOL_CAJA = 0.02           # borde de caja que se considera igual
UMBRAL_AFIN = 1.5 / 512   # error UV maximo para dar una pieza por afin (1,5 px en una textura de 512)
TEX_DEF = 512


def uv_ps2(x):
    return x / 4096.0


def uv_psp(t):
    return (t[0] * 32768.0 - 0x8000) / 4096.0, (t[1] * 32768.0 - 0x8000) / 4096.0


def pos_psp(v):
    return tuple(int(round(x * 32768.0)) for x in v["p"])


def load(path, entry, block, quien):
    with open(os.path.expanduser(path), "rb") as f:
        _fmt, ents = pes6_afs.read_toc(f)
        bl = pm.load_model(f, ents, entry)
    if not bl:
        sys.exit("%s: la entrada %d no es un modelo zlib" % (quien, entry))
    if block >= len(bl):
        sys.exit("%s: la entrada %d solo tiene %d bloques" % (quien, entry, len(bl)))
    return bl[block]


def ps2_pieces(m):
    """{(nodo, cat): dict(verts {pos: [(u,v)]}, tris [(uv,uv,uv)], nchunks, chunks)}."""
    ids = pp.node_ids(m)
    out, fallos = {}, 0
    for k, (c, s) in enumerate(pp.ps2_chunks(m)):
        node = ids[struct.unpack_from("<I", m, c + 0x34)[0]]
        d = out.setdefault((node, m[c + 0x43]),
                           dict(verts=collections.defaultdict(list), tris=[], nchunks=0, chunks=[], nvt=0))
        d["nchunks"] += 1
        d["chunks"].append(k)
        try:
            mem, idx = pp.chunk_mesh(m, c, s)
            vs = pp.vertices(mem, idx)
            runs = pp.triangle_runs(vs)
        except (ValueError, struct.error):
            fallos += 1
            continue
        d["nvt"] += len(vs)
        for v in vs:
            if v["p"] is not None and v["t"] is not None:
                d["verts"][tuple(v["p"])].append((uv_ps2(v["t"][0]), uv_ps2(v["t"][1])))
        for r in runs:
            uv = [(uv_ps2(v["t"][0]), uv_ps2(v["t"][1])) for v in r if v["t"]]
            if len(uv) != len(r):
                continue
            for i in range(len(uv) - 2):
                d["tris"].append((uv[0], uv[i + 1], uv[i + 2]))
    return out, fallos


def psp_pieces(m):
    """Igual que ps2_pieces para el bloque de PSP (sin el VERTEXTYPE 0x122, que no es cuerpo)."""
    ids = pm.node_ids(m)
    out = {}
    for k, ch in enumerate(pm.parse_chunks(m)):
        if ch["vtype"] == 0x122:
            continue
        d = out.setdefault((ids[struct.unpack_from("<I", m, ch["off"] + 0x34)[0]], m[ch["off"] + 0x43]),
                           dict(verts=collections.defaultdict(list), tris=[], nchunks=0, chunks=[], nvt=0))
        d["nchunks"] += 1
        d["chunks"].append(k)
        for _t, st in ch["strips"]:
            d["nvt"] += len(st)
            ok = [v for v in st if "p" in v and "t" in v]
            for v in ok:
                d["verts"][pos_psp(v)].append(uv_psp(v["t"]))
            uv = [uv_psp(v["t"]) for v in ok]
            for i in range(len(uv) - 2):
                d["tris"].append((uv[0], uv[i + 1], uv[i + 2]))
    return out


def box(verts):
    us = [u for lst in verts.values() for u, _v in lst]
    vs = [v for lst in verts.values() for _u, v in lst]
    return (min(us), max(us), min(vs), max(vs)) if us else None


def area(tris):
    a = 0.0
    for p, q, r in tris:
        a += abs((q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])) * 0.5
    return a


# (signo de u, signo de v, intercambia ejes)
VARIANTS = [(1, 1, 0), (-1, 1, 0), (1, -1, 0), (-1, -1, 0),
            (1, 1, 1), (-1, 1, 1), (1, -1, 1), (-1, -1, 1)]


def aplica(var, u, v, du=0.0, dv=0.0):
    mu, mv, sw = var
    a, b = (v, u) if sw else (u, v)
    return mu * a + du, mv * b + dv


def nombre_var(var):
    mu, mv, sw = var
    s = ("u" if mu > 0 else "-u") + "," + ("v" if mv > 0 else "-v")
    return ("giro: " if sw else "") + s


def mediana(xs):
    xs = sorted(xs)
    n = len(xs)
    return xs[n // 2] if n % 2 else 0.5 * (xs[n // 2 - 1] + xs[n // 2])


def ajusta_vertices(pares):
    """Ajuste de las 8 variantes sobre pares (uv_ps2, uv_psp) -> (var, du, dv, err_max, err_med)."""
    mejor = None
    for var in VARIANTS:
        du = mediana([b[0] - aplica(var, *a)[0] for a, b in pares])
        dv = mediana([b[1] - aplica(var, *a)[1] for a, b in pares])
        errs = [max(abs(b[0] - aplica(var, *a, du, dv)[0]), abs(b[1] - aplica(var, *a, du, dv)[1]))
                for a, b in pares]
        rms = (sum(e * e for e in errs) / len(errs)) ** 0.5
        cand = (rms, var, du, dv, max(errs), sum(errs) / len(errs))
        if mejor is None or cand[:2] < mejor[:2]:
            mejor = cand
    return mejor[1], mejor[2], mejor[3], mejor[4], mejor[5]


def comunes(d2, d1):
    """Pares de UV de vertices con la misma posicion en bruto. Devuelve (pares, n_ambiguos)."""
    pares, amb = [], 0
    for pos, uvs2 in d2["verts"].items():
        uvs1 = d1["verts"].get(pos)
        if not uvs1:
            continue
        if len(uvs2) > 1 or len(uvs1) > 1:
            amb += 1
        mejor = None
        for a in uvs2:
            for b in uvs1:
                e = abs(a[0] - b[0]) + abs(a[1] - b[1])
                if mejor is None or e < mejor[0]:
                    mejor = (e, a, b)
        pares.append((mejor[1], mejor[2]))
    return pares, amb


def encaja_caja(b2, b1, tol=TOL_CAJA):
    """Mejor variante que casa las cajas (ancho/alto, con o sin intercambio de ejes)."""
    w2, h2 = b2[1] - b2[0], b2[3] - b2[2]
    mejor = None
    for var in VARIANTS:
        sw = var[2]
        w1, h1 = (b1[3] - b1[2], b1[1] - b1[0]) if sw else (b1[1] - b1[0], b1[3] - b1[2])
        e = max(abs(w2 - w1), abs(h2 - h1))
        if mejor is None or e < mejor[0]:
            mejor = (e, var)
    return mejor


def nombre_clase(var, du, dv):
    mu, mv, sw = var
    if not sw and mu > 0 and mv > 0:
        if abs(du) < TOL_CELDA and abs(dv) < TOL_CELDA:
            return "identica"
        if abs(du - round(du)) < TOL_CELDA and abs(dv - round(dv)) < TOL_CELDA:
            return "traslacion de celda"
        return "traslacion"
    return "espejo o giro"


def clasifica(d2, d1, umbral):
    f = dict(nv2=len(d2["verts"]), nt2=len(d2["tris"]), box2=box(d2["verts"]), area2=area(d2["tris"]),
             nchunks2=d2["nchunks"], nvt2=d2["nvt"], nvt1=0, nv1=0, nt1=0, box1=None, area1=0.0, ncom=0, amb=0,
             var=None, du=None, dv=None, emax=None, emed=None, dbox=None, clase="solo PS2", modo="-",
             celda2=None, celda1=None, delta_caja=None)
    if f["box2"]:
        f["celda2"] = (int(f["box2"][0] // 1), int(f["box2"][2] // 1))
    if not d1 or not d1["verts"] or not f["box2"]:
        return f
    b2, b1 = f["box2"], box(d1["verts"])
    f.update(nv1=len(d1["verts"]), nt1=len(d1["tris"]), nvt1=d1["nvt"], box1=b1, area1=area(d1["tris"]))
    f["celda1"] = (int(b1[0] // 1), int(b1[2] // 1))
    f["delta_caja"] = max(abs(x - y) for x, y in zip(b2, b1))

    pares, f["amb"] = comunes(d2, d1)
    f["ncom"] = len(pares)
    if len(pares) >= 3:
        var, du, dv, emax, emed = ajusta_vertices(pares)
        f.update(var=var, du=du, dv=dv, emax=emax, emed=emed, modo="vertices")
        f["clase"] = nombre_clase(var, du, dv) if emax <= umbral else "layout distinto"
        return f

    e, var = encaja_caja(b2, b1)
    if e > TOL_CAJA:
        f["clase"] = "layout distinto"
        f["dbox"] = e
        return f
    # caja compatible: traslacion = esquina de la caja de PS2 menos la de PSP (tras la variante)
    uu = [aplica(var, b1[0], b1[2])[0], aplica(var, b1[1], b1[2])[0],
          aplica(var, b1[0], b1[3])[0], aplica(var, b1[1], b1[3])[0]]
    vv = [aplica(var, b1[0], b1[2])[1], aplica(var, b1[1], b1[2])[1],
          aplica(var, b1[0], b1[3])[1], aplica(var, b1[1], b1[3])[1]]
    du, dv = b2[0] - min(uu), b2[2] - min(vv)
    f.update(var=var, du=du, dv=dv, dbox=e, modo="caja", clase=nombre_clase(var, du, dv))
    return f


def empareja(p2, p1):
    """[(clave PS2, pieza PS2, pieza PSP)] aplicando PS2_TO_PSP_CAT a las categorias de PS2."""
    filas = []
    for (node, cat), d2 in sorted(p2.items()):
        filas.append(((node, cat), d2, p1.get((node, PS2_TO_PSP_CAT.get(cat, cat)))))
    return filas


def compara(pa, pb, nombre, tol=TOL_CAJA):
    """Compara cajas UV por (nodo, categoria) entre dos mallas del mismo juego."""
    same, diff, ej = 0, 0, []
    for k in sorted(set(pa) & set(pb)):
        a, b = box(pa[k]["verts"]), box(pb[k]["verts"])
        if not a or not b:
            continue
        d = max(abs(x - y) for x, y in zip(a, b))
        if d <= tol:
            same += 1
        else:
            diff += 1
            if len(ej) < 8:
                ej.append((k, d))
    print("# %s: %d piezas comunes, %d cajas iguales, %d distintas%s" % (
        nombre, same + diff, same, diff,
        (" (p.ej. %s)" % ", ".join("0x%x/%d %.3f" % (k[0], k[1], d) for k, d in ej)) if ej else ""))


def fbox(b):
    return "%.3f..%.3f x %.3f..%.3f" % b if b else "-"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ps2", default=PS2_DEF, help="AFS de PS2 (%s)" % PS2_DEF)
    ap.add_argument("--psp", default=PSP_DEF, help="AFS de PSP (%s)" % PSP_DEF)
    ap.add_argument("--entry", type=int, default=1187, help="entrada del cuerpo en el AFS de PS2 (1187)")
    ap.add_argument("--psp-entry", type=int, default=1220, help="entrada del cuerpo en el AFS de PSP (1220)")
    ap.add_argument("--bloque", type=int, default=0, help="bloque de PS2: 0 = LOD alto, 1 = LOD bajo (0)")
    ap.add_argument("--psp-bloque", type=int, default=1,
                    help="bloque de PSP: 1 = cuerpo LOD alto; 0 = solo el botin; 2-4 = LOD bajos (1)")
    ap.add_argument("--tsv", help="escribe la tabla en TSV")
    ap.add_argument("--tex", type=int, default=TEX_DEF, help="ancho de textura para pasar el error a px (%d)" % TEX_DEF)
    ap.add_argument("--umbral", type=float, default=UMBRAL_AFIN,
                    help="error UV maximo para dar la pieza por afin con vertices comunes (1,5 px en 512)")
    ap.add_argument("--resumen", action="store_true", help="solo recuentos y totales por nodo")
    ap.add_argument("--comparar-ps2", type=int, metavar="ENTRADA",
                    help="compara las cajas UV por pieza con otra entrada de PS2 (mismo bloque)")
    ap.add_argument("--comparar-psp", type=int, metavar="ENTRADA",
                    help="compara las cajas UV por pieza con otra entrada de PSP (mismo bloque)")
    a = ap.parse_args()

    m2 = load(a.ps2, a.entry, a.bloque, "PS2")
    m1 = load(a.psp, a.psp_entry, a.psp_bloque, "PSP")
    p2, fallos = ps2_pieces(m2)
    p1 = psp_pieces(m1)

    filas = []
    for key, d2, d1 in empareja(p2, p1):
        f = clasifica(d2, d1, a.umbral)
        f["key"] = key
        filas.append(f)
    reclamadas = {(n, PS2_TO_PSP_CAT.get(c, c)) for n, c in p2}
    solo_psp = sorted(k for k in p1 if k not in reclamadas)

    if not a.resumen:
        print("# PS2 entrada %d bloque %d (%d piezas, %d trozos ilegibles) vs PSP entrada %d bloque %d (%d piezas)"
              % (a.entry, a.bloque, len(p2), fallos, a.psp_entry, a.psp_bloque, len(p1)))
        print("# UV: 1,0 = una repeticion de textura (PS2 u16/4096; PSP (u16-0x8000)/4096); area = UV cubierta")
        print("# modo vertices = afin CONFIRMADA sobre vertices con la misma posicion; caja = solo la caja encaja")
        print("%-11s %5s %5s %5s %5s  %-43s %-43s %7s %7s  %-19s %7s %7s %7s %10s" % (
            "pieza", "nv2", "nt2", "nv1", "nt1", "caja PS2", "caja PSP", "area2", "area1",
            "clase", "du", "dv", "err", "celdas"))
        for f in filas:
            node, cat = f["key"]
            err = "-"
            if f["emax"] is not None:
                err = "%.4f/%.4f" % (f["emed"], f["emax"])
            print("%-11s %5d %5d %5d %5d  %-43s %-43s %7.3f %7.3f  %-19s %7s %7s %7s %10s" % (
                "0x%x/%d" % (node, cat), f["nv2"], f["nt2"], f["nv1"], f["nt1"],
                fbox(f["box2"]), fbox(f["box1"]), f["area2"], f["area1"], f["clase"],
                "-" if f["du"] is None else "%+.2f" % f["du"],
                "-" if f["dv"] is None else "%+.2f" % f["dv"], err,
                "%s->%s" % (f["celda2"], f["celda1"]) if f["celda1"] else "%s" % (f["celda2"],)))
        if solo_psp:
            print("# solo en PSP (%d): %s" % (len(solo_psp), " ".join("0x%x/%d" % k for k in solo_psp)))

    cnt = collections.Counter(f["clase"] for f in filas)
    afin = sum(1 for f in filas if f["clase"] in ("identica", "traslacion de celda", "traslacion", "espejo o giro"))
    con_v = [f for f in filas if f["modo"] == "vertices"]
    con_c = [f for f in filas if f["modo"] == "caja"]
    compartidas = sum(1 for f in filas if f["nv1"])
    print("# mallas: PS2 %d piezas, %d vertices (%d posiciones distintas), %d triangulos; "
          "PSP %d piezas, %d vertices (%d posiciones distintas), %d triangulos" % (
              len(p2), sum(d["nvt"] for d in p2.values()), sum(len(d["verts"]) for d in p2.values()),
              sum(len(d["tris"]) for d in p2.values()),
              len(p1), sum(d["nvt"] for d in p1.values()), sum(len(d["verts"]) for d in p1.values()),
              sum(len(d["tris"]) for d in p1.values())))
    print("# resumen: %d piezas PS2, %d piezas PSP, %d compartidas por (nodo,categoria), %d solo PS2, %d solo PSP"
          % (len(filas), len(p1), compartidas, len(filas) - compartidas, len(solo_psp)))
    print("# afin: %d de %d compartidas (%d confirmadas por vertices, %d solo por caja); %d layout distinto"
          % (afin, compartidas, sum(1 for f in con_v if f["clase"] != "layout distinto"),
             sum(1 for f in con_c if f["clase"] != "layout distinto"), cnt["layout distinto"]))
    for k in ("identica", "traslacion de celda", "traslacion", "espejo o giro", "layout distinto", "solo PS2"):
        if cnt[k]:
            print("#   %-20s %d" % (k, cnt[k]))
    e = sorted(f["emax"] for f in filas if f["emax"] is not None)
    if e:
        print("# error UV en vertices comunes: %d pieza(s), mediana %.4f, max %.4f (%.1f px en %d)"
              % (len(e), mediana(e), e[-1], e[-1] * a.tex, a.tex))

    if a.comparar_ps2 is not None:
        x, _ = ps2_pieces(load(a.ps2, a.comparar_ps2, a.bloque, "PS2"))
        compara(p2, x, "PS2 %d vs %d (bloque %d)" % (a.entry, a.comparar_ps2, a.bloque))
    if a.comparar_psp is not None:
        x = psp_pieces(load(a.psp, a.comparar_psp, a.psp_bloque, "PSP"))
        compara(p1, x, "PSP %d vs %d (bloque %d)" % (a.psp_entry, a.comparar_psp, a.psp_bloque))

    # totales por nodo (area UV: indica cuanto trozo de textura usa cada nodo en cada juego)
    A, B = collections.defaultdict(float), collections.defaultdict(float)
    N, M = collections.Counter(), collections.Counter()
    for (node, cat), d in p2.items():
        A[node] += area(d["tris"])
        N[node] += 1
    for (node, cat), d in p1.items():
        B[node] += area(d["tris"])
        M[node] += 1
    print("# por nodo: piezas, vertices y area UV")
    print("#   %-6s %5s %6s %8s %5s %6s %8s %7s" % ("nodo", "npz2", "nvPS2", "areaPS2", "npsp", "nvPSP", "areaPSP",
                                                      "area2/1"))
    V2, V1 = collections.Counter(), collections.Counter()
    for (node, cat), d in p2.items():
        V2[node] += len(d["verts"])
    for (node, cat), d in p1.items():
        V1[node] += len(d["verts"])
    for n in sorted(set(A) | set(B)):
        print("#   0x%-4x %5d %6d %8.2f %5d %6d %8.2f %7s" % (
            n, N[n], V2[n], A[n], M[n], V1[n], B[n], "%.2f" % (A[n] / B[n]) if B[n] else "-"))
    print("#   TOTAL  %5d %6d %8.2f %5d %6d %8.2f %7.2f" % (
        sum(N.values()), sum(V2.values()), sum(A.values()), sum(M.values()), sum(V1.values()), sum(B.values()),
        sum(A.values()) / sum(B.values()) if sum(B.values()) else 0))

    if a.tsv:
        with open(a.tsv, "w") as o:
            o.write("nodo\tcat\tclase\tmodo\tnv_ps2\tnt_ps2\tnv_psp\tnt_psp\tcomun\tamb\tarea_ps2\tarea_psp\t"
                    "var\tdu\tdv\tdelta_caja\terr_med\terr_max\tcelda_ps2\tcelda_psp\n")
            for f in filas:
                node, cat = f["key"]
                o.write("%d\t%d\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%.5f\t%.5f\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n" % (
                    node, cat, f["clase"], f["modo"], f["nv2"], f["nt2"], f["nv1"], f["nt1"], f["ncom"], f["amb"],
                    f["area2"], f["area1"],
                    "" if f["var"] is None else nombre_var(f["var"]),
                    "" if f["du"] is None else "%.4f" % f["du"],
                    "" if f["dv"] is None else "%.4f" % f["dv"],
                    "" if f["delta_caja"] is None else "%.5f" % f["delta_caja"],
                    "" if f["emed"] is None else "%.5f" % f["emed"],
                    "" if f["emax"] is None else "%.5f" % f["emax"],
                    "%d,%d" % f["celda2"] if f["celda2"] else "",
                    "%d,%d" % f["celda1"] if f["celda1"] else ""))
        print("# TSV: %s" % a.tsv)


if __name__ == "__main__":
    main()
