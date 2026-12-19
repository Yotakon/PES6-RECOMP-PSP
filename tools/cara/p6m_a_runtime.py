#!/usr/bin/env python3
"""P6M de cabeza (espacio del cuerpo) -> cara y pelo P6M en espacio de cara del juego.

Convierte la salida de fmdl_cabeza.py / pes2021_a_p6m.py (coordenadas del cuerpo, con todas
las secciones/materiales juntos) en los P6M de un material que carga el runtime por separado:

  - CARA.p6m: solo las secciones de piel (material "cara"), con su textura embebida
    (una malla de un solo material, que es lo que consume mesh.c/faces.c por jugador);
  - PELO.p6m: solo las secciones de pelo (material "pelo"), con su atlas embebido y su
    alpha-test; va en assets/hair/<id>.p6m y el runtime lo dibuja con la cara del mismo id;
  - --boca: dientes/boca interior (oral.fmdl) -> assets/mouth/<id>.p6m;
  - --ojos: globos oculares (eye_new/eye.fmdl) -> assets/eyes/<id>.p6m;
  - --eyeline, --pestanas y --oclusion: piezas del ojo del FMDL -> assets/eyeline/<id>.p6m,
    assets/eyelash/<id>.p6m y assets/eyeocclusion/<id>.p6m, encadenadas tras los globos
    con sus morphs de parpado y su material/textura propios.

Las posiciones pasan del espacio del cuerpo al espacio de la cara P6M1 del juego
(x delante, y abajo, z lateral, unidades int16 del GE):
  x_cara = -(B_z)*16
  y_cara = (bind_y - B_y)*16
  z_cara = (B_x)*16
donde B es el vertice en el espacio del cuerpo y bind_y es la traslacion Y del hueso de la
cabeza t1_16 (670,576 en el cuerpo 0996). Es la inversa de la correspondencia canonica de
fmdl_cabeza.py (1/16 y el hueso de la cabeza), asi que al dibujarlo el juego con las
matrices de la cabeza queda sobre el cuello del cuerpo PS2 igual que en las previas.
Las normales se recalculan en el espacio de la cara.

Cada pieza auxiliar del ojo (eyeline, pestañas, oclusion) se exporta tambien a su propio P6M
simple de un material con --eyeline/--pestanas/--oclusion; el runtime las encadena con la cara
y los globos oculares (con sus morphs de parpados) sin mezclar materiales.

Uso tipico:
  python3 tools/cara/pes2021_a_p6m.py MOD tmp/val_cabeza.p6m --ojos-fmdl eye_new.fmdl \
      --pestanas-png face_eyelash_alp.png
  python3 tools/cara/p6m_a_runtime.py tmp/val_cabeza.p6m tmp/cara.p6m tmp/pelo.p6m \
      --boca tmp/boca.p6m --ojos tmp/ojos.p6m --eyeline tmp/eyeline.p6m \
      --pestanas tmp/pestanas.p6m --oclusion tmp/oclusion.p6m
  # cada salida va a <raiz>/assets/<faces|hair|mouth|eyes|eyeline|eyelash|eyeocclusion>/<id>.p6m
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

BIND_Y_DEF = 670.576


def normales(P, I):
    N = np.zeros_like(P)
    fn = np.cross(P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]])
    for k in range(3):
        np.add.at(N, I[:, k], fn)
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1.0
    return N / ln[:, None]


def convierte_cara_a_espacio_juego(B, bind_y):
    """B (N,3) espacio del cuerpo -> (N,3) espacio de cara P6M1 del juego (int16)."""
    B = np.asarray(B, float)
    x = -B[:, 2] * 16.0
    y = (bind_y - B[:, 1]) * 16.0
    z = B[:, 0] * 16.0
    return np.c_[x, y, z]


def exporta_p6m(m, nombre, salida, node, source, bind_y):
    """Extrae las secciones de un material del P6M de entrada y escribe un P6M simple."""
    mats = m.get("materials", [])
    secs = m.get("sections", [])
    nv_in = len(m["vertices"])
    idx_in = m.get("indices", [])
    sel = []
    for s in secs:
        mi = int(s.get("mat", 0))
        if mi >= len(mats):
            continue
        mn = str(mats[mi].get("name", "")).lower()
        if nombre == "cara" and (mn in ("cara", "piel") or "skin" in mn):
            sel.append(s)
        elif nombre in ("boca", "oral") and (mn in ("oral", "boca", "teeth") or
                                              "oral" in mn or "teeth" in mn):
            sel.append(s)
        elif nombre == "ojos" and (mn in ("ojos", "eyes", "eye") or
                                    ("eye" in mn and "eyeline" not in mn and "eyelash" not in mn)):
            sel.append(s)
        elif nombre == "eyeline" and mn in ("eyeline", "eyeline_sg"):
            sel.append(s)
        elif nombre == "pestanas" and (mn in ("pestanas", "eyelash", "eyelashes") or
                                        "eyelash" in mn):
            sel.append(s)
        elif nombre == "oclusion" and (mn in ("oclusion", "occlusion", "eyeocclusion") or
                                        "occlusion" in mn):
            sel.append(s)
        elif nombre == "pelo" and (mn in ("pelo", "hair") or "hair" in mn):
            sel.append(s)
    if not sel:
        return None
    used = {}
    pos, uv_in, tris = [], [], []
    for s in sel:
        a = int(s.get("first_index", 0))
        n = int(s.get("index_count", 0))
        for t in idx_in[a:a + n]:
            if t not in used:
                used[t] = len(pos)
                pos.append(list(m["vertices"][t][0]))
                uv_in.append(m["vertices"][t][2])
        off = len(tris)
        # reindexado por triangulo al vuelo
        for k in range(0, n, 3):
            tris.append((used[idx_in[a + k]], used[idx_in[a + k + 1]], used[idx_in[a + k + 2]]))
    P = convierte_cara_a_espacio_juego(np.array(pos, float), bind_y)
    I = np.array(tris, np.uint32).reshape(-1, 3)
    # La transformacion cuerpo->cara (x=-Bz, y=-By, z=Bx) es una reflexion (det -1):
    # hay que invertir el orden de los vertices de cada triangulo para que las normales
    # calculadas por producto vectorial apunten hacia fuera y reciban la luz del juego.
    I = I[:, [0, 2, 1]].copy()
    N = normales(P, I)
    mi = int(sel[0].get("mat", 0))
    mat = dict(mats[mi]) if mi < len(mats) else P6M.mat_default(nombre)
    mat["name"] = nombre
    tex_idx = int(mat.get("tex", -1))
    mats_out = [mat]
    tex_out = []
    if 0 <= tex_idx < len(m.get("textures", [])):
        t = m["textures"][tex_idx]
        tex_out = [dict(w=t["w"], h=t["h"], rgba=bytes(t["rgba"]))]
        mat["tex"] = 0
    else:
        mat["tex"] = -1
    # morphs: los canales gesture_* del P6M de entrada se filtran a los vertices de esta
    # cara/pelo y sus deltas pasan de espacio del cuerpo al de la cara del juego.
    morphs_out = []
    if m.get("morphs"):
        for c in m["morphs"]:
            vi = c.get("vidx", []) or []
            dv = np.asarray(c.get("dv", []), float).reshape(-1, 3)
            if len(vi) == 0 or len(vi) != len(dv):
                continue
            nvi, ndv = [], []
            for k, v in enumerate(vi):
                nv = used.get(int(v))
                if nv is None:
                    continue
                db = dv[k]
                # x_rt=-Bz*16, y_rt=(bind_y-By)*16, z_rt=Bx*16
                nvi.append(nv)
                ndv.extend((-db[2] * 16.0, -db[1] * 16.0, db[0] * 16.0))
            if nvi:
                morphs_out.append(dict(name=str(c.get("name", "gesture_%d" % len(morphs_out))),
                                       count=len(nvi), flags=P6M.MORPH_POS, weight=0.0,
                                       vidx=nvi, dv=[float(x) for x in ndv]))
    verts = [(tuple(P[k]), tuple(N[k]), tuple(uv_in[k]), (255, 255, 255, 255),
              (0, 0, 0, 0), (0, 0, 0, 0)) for k in range(len(P))]
    model = dict(vertices=verts, indices=[int(x) for x in I.ravel()],
                 sections=[P6M.section_default(node=node, cat=0, mat=0,
                                               first_index=0, index_count=int(I.size))],
                 materials=mats_out, textures=tex_out, bones=[], anims=[], morphs=morphs_out,
                 profile=P6M.PROFILE_SIMPLE, source="%s:%s" % (source, nombre))
    blob = P6M.write_p6m(salida, model)
    print("%s: %d vertices, %d triangulos, 1 material (%s), %d textura(s) %s, %d morph(s), %d B" % (
        salida, len(P), len(I), mat["name"], len(tex_out),
        ("%dx%d" % (tex_out[0]["w"], tex_out[0]["h"])) if tex_out else "(sin textura)",
        len(morphs_out), len(blob)))
    print("  bbox cara-juego: x %.1f..%.1f  y %.1f..%.1f  z %.1f..%.1f" % (
        P[:, 0].min(), P[:, 0].max(), P[:, 1].min(), P[:, 1].max(), P[:, 2].min(), P[:, 2].max()))
    return model


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("entrada", help="P6M de cabeza en espacio del cuerpo (fmdl_cabeza/pes2021_a_p6m)")
    ap.add_argument("cara", help="salida P6M de cara (piel) para faces/")
    ap.add_argument("pelo", help="salida P6M de pelo para hair/")
    ap.add_argument("--bind-y", type=float, default=BIND_Y_DEF,
                    help="traslacion Y del hueso de la cabeza t1_16 en el cuerpo (por defecto %.3f)" % BIND_Y_DEF)
    ap.add_argument("--boca", help="salida P6M de dientes/boca interior (si hay material oral)")
    ap.add_argument("--ojos", help="salida P6M de globos oculares (si hay material ojos/eye)")
    ap.add_argument("--eyeline", help="salida P6M de la linea de parpado (material eyeline)")
    ap.add_argument("--pestanas", help="salida P6M de pestañas (material pestanas)")
    ap.add_argument("--oclusion", help="salida P6M de oclusion del ojo (material oclusion)")
    ap.add_argument("--sin-pelo", action="store_true", help="no escribir el P6M de pelo")
    a = ap.parse_args()
    m = P6M.read_p6m_file(a.entrada)
    otros = []
    for x in m.get("materials", []):
        nm = str(x.get("name", "")).lower()
        apoyado = (nm in ("cara", "piel", "pelo", "oral", "boca", "teeth", "ojos", "eyes", "eye",
                          "eyeline", "eyeline_sg", "pestanas", "eyelash", "eyelashes",
                          "oclusion", "occlusion", "eyeocclusion")
                   or "skin" in nm or "hair" in nm or "oral" in nm or "teeth" in nm
                   or "eyelash" in nm or "occlusion" in nm
                   or ("eye" in nm and "eyeline" not in nm and "occlusion" not in nm))
        if not apoyado:
            otros.append(str(x.get("name", "")))
    if otros:
        print("aviso: se omiten las piezas de un solo material no soportadas por el runtime: %s" %
              ", ".join(otros), file=sys.stderr)
    src = str(m.get("source", os.path.basename(a.entrada)))
    if exporta_p6m(m, "cara", a.cara, 0x9001, src, a.bind_y) is None:
        sys.exit("no encuentro secciones de piel (material cara/piel) en %s" % a.entrada)
    if a.boca:
        if exporta_p6m(m, "boca", a.boca, 0x9006, src, a.bind_y) is None:
            sys.exit("no encuentro secciones de boca/oral (material oral) en %s" % a.entrada)
    elif any(str(x.get("name", "")).lower() in ("oral", "boca", "teeth") for x in m.get("materials", [])):
        print("aviso: la entrada trae material oral; pasa --boca SALIDA.p6m para escribir los dientes",
              file=sys.stderr)
    if a.ojos:
        if exporta_p6m(m, "ojos", a.ojos, 0x9007, src, a.bind_y) is None:
            sys.exit("no encuentro secciones de ojos (material ojos/eye) en %s" % a.entrada)
    elif any(str(x.get("name", "")).lower() in ("ojos", "eyes", "eye") for x in m.get("materials", [])):
        print("aviso: la entrada trae material ojos; pasa --ojos SALIDA.p6m", file=sys.stderr)
    for opt, clave, nodo, etq in (("eyeline", "eyeline", 0x9004, "eyeline"),
                                   ("pestanas", "pestanas", 0x9003, "pestañas"),
                                   ("oclusion", "oclusion", 0x9005, "oclusion")):
        salida = getattr(a, opt)
        if salida:
            if exporta_p6m(m, clave, salida, nodo, src, a.bind_y) is None:
                sys.exit("no encuentro secciones de %s (material %s) en %s" % (
                    etq, clave, a.entrada))
    if not a.sin_pelo and exporta_p6m(m, "pelo", a.pelo, 0x9002, src, a.bind_y) is None:
        print("aviso: no hay secciones de pelo en %s" % a.entrada, file=sys.stderr)


if __name__ == "__main__":
    main()
