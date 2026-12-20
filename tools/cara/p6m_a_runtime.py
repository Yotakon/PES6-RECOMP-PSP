#!/usr/bin/env python3
"""P6M de cabeza (espacio del cuerpo) -> cara y pelo P6M en espacio de cara del juego.

Convierte la salida de fmdl_cabeza.py / pes2021_a_p6m.py (coordenadas del cuerpo, con todas
las secciones/materiales juntos) en los P6M de un material que carga el runtime por separado:

  - --pack CABEZA.p6m: un unico P6M FULL con todas las piezas (cara, pelo, boca, ojos,
    eyeline, pestanas, oclusion), que va en assets/heads/<id>.p6m; es la ruta estandar.
    Las piezas de piel (cara + cuero cabelludo/restos del cuello) se sueldan en una sola
    malla dentro de la seccion cara para cualquier modelo de origen.
  - CARA.p6m / PELO.p6m / --boca / --ojos / --eyeline / --pestanas / --oclusion: salidas
    sueltas heredadas para pruebas; cada una se puede empaquetar luego con --pack.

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

  # Un solo archivo por cara con todas las piezas (P6M FULL multi-material):
  python3 tools/cara/p6m_a_runtime.py tmp/val_cabeza.p6m --pack tmp/1475.p6m
  # va a <raiz>/assets/heads/<id>.p6m; el runtime separa las piezas por nombre de material
  # (cara, pelo, boca, ojos, eyeline, pestanas, oclusion) y las enlaza como antes.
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


def promedia_normales_union(P, U, N, dot_min=0.25):
    """Normales uniformes en las costuras de las piezas de piel (cara + cuero cabelludo).

    Las piezas comparten vertices duplicados con la misma posicion y UV pero se exportan en
    una sola seccion de piel; promediar sus normales evita lineas de luz/sombra en la union.
    No se tocan pliegues con caras opuestas (p. ej. copias del parpado dentro de la cara):
    si alguna pareja de copias tiene dot < dot_min se deja el grupo tal cual."""
    N = np.array(N, float, copy=True)
    clave = {}
    for i in range(len(P)):
        key = (round(float(P[i, 0]), 3), round(float(P[i, 1]), 3), round(float(P[i, 2]), 3),
               round(float(U[i, 0]), 4), round(float(U[i, 1]), 4))
        clave.setdefault(key, []).append(i)
    for ids in clave.values():
        if len(ids) < 2:
            continue
        ns = N[ids]
        if float((ns @ ns.T).min()) < dot_min:
            continue
        m = ns.mean(0)
        ln = float(np.linalg.norm(m))
        if ln < 1e-8:
            continue
        N[ids] = m / ln
    return N


def convierte_cara_a_espacio_juego(B, bind_y):
    """B (N,3) espacio del cuerpo -> (N,3) espacio de cara P6M1 del juego (int16)."""
    B = np.asarray(B, float)
    x = -B[:, 2] * 16.0
    y = (bind_y - B[:, 1]) * 16.0
    z = B[:, 0] * 16.0
    return np.c_[x, y, z]


def exporta_p6m(m, nombre, salida, node, source, bind_y, callar_si_no_salida=False):
    """Extrae las secciones de un material del P6M de entrada y escribe un P6M simple.
    Si salida es None solo devuelve el modelo (para empaquetarlo)."""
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
    pos, uv_in, nrm_in, tris = [], [], [], []
    for s in sel:
        a = int(s.get("first_index", 0))
        n = int(s.get("index_count", 0))
        for t in idx_in[a:a + n]:
            if t not in used:
                used[t] = len(pos)
                pos.append(list(m["vertices"][t][0]))
                uv_in.append(m["vertices"][t][2])
                nrm_in.append(list(m["vertices"][t][1]))
        off = len(tris)
        # reindexado por triangulo al vuelo
        for k in range(0, n, 3):
            tris.append((used[idx_in[a + k]], used[idx_in[a + k + 1]], used[idx_in[a + k + 2]]))
    # Las piezas de piel (cara, cuero cabelludo, restos del cuello) comparten vertices
    # duplicados con la misma posicion y UV en sus costuras. Soldarlos en una sola malla
    # continua evita cortes, grietas y saltos de normal en la union; los morphs se fusionan
    # por vertice conservando el desplazamiento de la copia que se mueve.
    weld_dup = 0
    if nombre == "cara":
        canon, new_pos, new_uv, new_nrm = {}, [], [], []
        loc_new = np.zeros(len(pos), np.int32)
        for li in range(len(pos)):
            # coincidencia exacta (los vertices duplicados vienen de las mismas
            # coordenadas/UV float32); no redondear para no soldar vertices vecinos
            # distintos y crear triangulos de area nula.
            key = (float(pos[li][0]), float(pos[li][1]), float(pos[li][2]),
                   float(uv_in[li][0]), float(uv_in[li][1]),
                   float(nrm_in[li][0]), float(nrm_in[li][1]), float(nrm_in[li][2]))
            j = canon.get(key)
            if j is None:
                j = len(new_pos)
                canon[key] = j
                new_pos.append(pos[li])
                new_uv.append(uv_in[li])
                new_nrm.append(nrm_in[li])
            loc_new[li] = j
        pa = np.asarray(new_pos, float)
        tris2 = []
        for ta, tb, tc in tris:
            na, nb, nc = int(loc_new[ta]), int(loc_new[tb]), int(loc_new[tc])
            if na == nb or nb == nc or na == nc:
                continue                    # triangulo degenerado al soldar
            ar = float(np.linalg.norm(np.cross(pa[nb] - pa[na], pa[nc] - pa[na])))
            if ar <= 1e-12:
                continue                    # triangulo colapsado sobre el aro (area nula)
            tris2.append((na, nb, nc))
        weld_dup = len(pos) - len(new_pos)
        # compactar vertices que hayan quedado sin triangulos tras soldar/descartar
        keep = sorted({i for ta, tb, tc in tris2 for i in (ta, tb, tc)})
        remap2 = {old: k for k, old in enumerate(keep)}
        pos_c = [new_pos[i] for i in keep]
        uv_c = [new_uv[i] for i in keep]
        nrm_c = [new_nrm[i] for i in keep]
        tris_c = [(remap2[ta], remap2[tb], remap2[tc]) for ta, tb, tc in tris2]
        if weld_dup:
            for old, loc in list(used.items()):
                nl = remap2.get(int(loc_new[loc]))
                if nl is None:
                    del used[old]           # solo estaba en un triangulo colapsado
                else:
                    used[old] = nl
        pos, uv_in, nrm_in, tris = pos_c, uv_c, nrm_c, tris_c
    P = convierte_cara_a_espacio_juego(np.array(pos, float), bind_y)
    I = np.array(tris, np.uint32).reshape(-1, 3)
    # La transformacion cuerpo->cara (x=-Bz, y=-By, z=Bx) es una reflexion (det -1):
    # hay que invertir el orden de los vertices de cada triangulo para que las normales
    # apunten hacia fuera y reciban la luz del juego.
    I = I[:, [0, 2, 1]].copy()
    Nb = np.asarray(nrm_in, float)
    N = np.column_stack([-Nb[:, 2], -Nb[:, 1], Nb[:, 0]])
    ln = np.linalg.norm(N, axis=1)
    if not np.isfinite(ln).all() or (ln <= 0).any():
        raise SystemExit("normales autoradas nulas o no finitas en %s" % source)
    N = N / ln[:, None]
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
            acc, orden = {}, []
            for k, v in enumerate(vi):
                nv = used.get(int(v))
                if nv is None:
                    continue
                db = dv[k]
                # x_rt=-Bz*16, y_rt=(bind_y-By)*16, z_rt=Bx*16
                d3 = np.array((-db[2] * 16.0, -db[1] * 16.0, db[0] * 16.0), float)
                if nv not in acc:
                    acc[nv] = d3
                    orden.append(nv)
                elif float(np.linalg.norm(d3)) > float(np.linalg.norm(acc[nv])):
                    acc[nv] = d3       # copia soldada: conserva el delta que se mueve
            nvi, ndv = [], []
            for nv in orden:
                if float(np.linalg.norm(acc[nv])) <= 1e-9:
                    continue
                nvi.append(nv)
                ndv.extend(float(x) for x in acc[nv])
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
    if weld_dup:
        print("  costuras de piel: %d vertices duplicados soldados (%d triangulos)" % (
            weld_dup, len(I)))
    if salida:
        blob = P6M.write_p6m(salida, model)
        print("%s: %d vertices, %d triangulos, 1 material (%s), %d textura(s) %s, %d morph(s), %d B" % (
            salida, len(P), len(I), mat["name"], len(tex_out),
            ("%dx%d" % (tex_out[0]["w"], tex_out[0]["h"])) if tex_out else "(sin textura)",
            len(morphs_out), len(blob)))
        print("  bbox cara-juego: x %.1f..%.1f  y %.1f..%.1f  z %.1f..%.1f" % (
            P[:, 0].min(), P[:, 0].max(), P[:, 1].min(), P[:, 1].max(), P[:, 2].min(), P[:, 2].max()))
    elif not callar_si_no_salida:
        print("  pieza %s: %d vertices, %d triangulos, %d morph(s)" % (
            nombre, len(P), len(I), len(morphs_out)))
    return model


def empaqueta_cara(piezas, salida, source):
    """Une los P6M simples de las piezas de una cara en un unico P6M FULL multi-material.

    Cada pieza conserva su seccion (node/cat), material (nombre y textura embebida) y
    parametros (atest/blend); los morphs gesture_* se fusionan con los indices de vertice
    desplazados. El runtime reconoce las piezas por el nombre del material.
    """
    verts, idxs, secs, mats, texs = [], [], [], [], []
    morfs, orden_m, resumen = {}, [], []
    for nombre, mp in piezas:
        bv, bi = len(verts), len(idxs)
        verts.extend(mp.get("vertices", []))
        idxs.extend(int(x) + bv for x in mp.get("indices", []))
        mp_mats = mp.get("materials", [])
        mat = dict(mp_mats[0]) if mp_mats else P6M.mat_default(nombre)
        mat["name"] = str(mat.get("name", nombre))
        tmap = {}
        for j, t in enumerate(mp.get("textures", [])):
            tmap[j] = len(texs)
            texs.append(dict(w=int(t["w"]), h=int(t["h"]), rgba=bytes(t["rgba"])))
        ti = int(mat.get("tex", -1))
        mat["tex"] = tmap.get(ti, -1)
        mi = len(mats)
        mats.append(mat)
        for s in mp.get("sections", []):
            s2 = dict(s)
            s2["first_index"] = bi + int(s.get("first_index", 0))
            s2["mat"] = mi
            secs.append(s2)
        for c in mp.get("morphs", []):
            cn = str(c.get("name", ""))
            dst = morfs.get(cn)
            if dst is None:
                dst = dict(name=cn, count=0, flags=int(c.get("flags", P6M.MORPH_POS)),
                           weight=0.0, vidx=[], dv=[])
                morfs[cn] = dst
                orden_m.append(cn)
            n = int(c.get("count", 0))
            vi = c.get("vidx", []) or []
            dv = c.get("dv", []) or []
            if len(vi) < n or len(dv) < 3 * n:
                continue
            dst["vidx"].extend(bv + int(v) for v in vi[:n])
            dst["dv"].extend(float(dv[3 * k + a]) for k in range(n) for a in range(3))
            dst["count"] += n
        resumen.append((nombre, len(mp.get("vertices", [])), len(mp.get("indices", [])) // 3,
                        mat.get("name", nombre)))
    model = dict(vertices=verts, indices=idxs, sections=secs, materials=mats, textures=texs,
                 bones=[], anims=[], morphs=[morfs[n] for n in orden_m], part=[0, 0, 0],
                 profile=P6M.PROFILE_FULL, source="%s:pack" % source)
    blob = P6M.write_p6m(salida, model)
    print("%s: pack de cara, %d vertices, %d triangulos, %d piezas (%s), %d material(es), "
          "%d textura(s), %d morph(s), %d B" % (
              salida, len(verts), len(idxs) // 3, len(piezas),
              ", ".join("%s %dv/%dt" % (nm, nv, nt) for nm, nv, nt, _ in resumen),
              len(mats), len(texs), len(orden_m), len(blob)))
    return model


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("entrada", help="P6M de cabeza en espacio del cuerpo (fmdl_cabeza/pes2021_a_p6m)")
    ap.add_argument("cara", nargs="?", help="salida P6M de cara (piel) para faces/ (opcional con --pack)")
    ap.add_argument("pelo", nargs="?", help="salida P6M de pelo para hair/ (opcional con --pack)")
    ap.add_argument("--pack", help="salida P6M FULL unico con todas las piezas de la cabeza (cara, "
                                  "pelo, boca, ojos, eyeline, pestanas, oclusion) para assets/heads/")
    ap.add_argument("--bind-y", type=float, default=BIND_Y_DEF,
                    help="traslacion Y del hueso de la cabeza t1_16 en el cuerpo (por defecto %.3f)" % BIND_Y_DEF)
    ap.add_argument("--boca", help="salida P6M de dientes/boca interior (si hay material oral)")
    ap.add_argument("--ojos", help="salida P6M de globos oculares (si hay material ojos/eye)")
    ap.add_argument("--eyeline", help="salida P6M de la linea de parpado (material eyeline)")
    ap.add_argument("--pestanas", help="salida P6M de pestañas (material pestanas)")
    ap.add_argument("--oclusion", help="salida P6M de oclusion del ojo (material oclusion)")
    ap.add_argument("--sin-pelo", action="store_true", help="no escribir el P6M de pelo")
    a = ap.parse_args()
    if not a.pack and not a.cara and not a.pelo:
        ap.error("indica al menos una salida (cara/pelo) o --pack SALIDA.p6m")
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
    piezas = []

    def pieza(clave, salida, nodo, etq, exigir_si_salida=True, omitir=False):
        if omitir or (not salida and not a.pack):
            return
        res = exporta_p6m(m, clave, salida, nodo, src, a.bind_y,
                          callar_si_no_salida=(not salida))
        if res is None:
            if salida and exigir_si_salida:
                sys.exit("no encuentro secciones de %s (material %s) en %s" % (etq, clave, a.entrada))
            if salida and not exigir_si_salida:
                print("aviso: no hay secciones de %s en %s" % (etq, a.entrada), file=sys.stderr)
            return
        if a.pack:
            piezas.append((clave, res))

    pieza("cara", a.cara, 0x9001, "piel/cara")
    if not a.sin_pelo:
        pieza("pelo", a.pelo, 0x9002, "pelo", exigir_si_salida=False)
    pieza("boca", a.boca, 0x9006, "boca/oral")
    pieza("ojos", a.ojos, 0x9007, "ojos")
    pieza("eyeline", a.eyeline, 0x9004, "eyeline")
    pieza("pestanas", a.pestanas, 0x9003, "pestañas")
    pieza("oclusion", a.oclusion, 0x9005, "oclusion")
    if a.pack:
        if not piezas or all(nm != "cara" for nm, _ in piezas):
            sys.exit("no encuentro secciones de piel (material cara/piel) para el pack")
        empaqueta_cara(piezas, a.pack, src)


if __name__ == "__main__":
    main()
