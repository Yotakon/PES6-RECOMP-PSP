#!/usr/bin/env python3
"""Convierte piezas del cuerpo por defecto de PES 2021 (FMDL + body.skl) a P6M,
usando como base el cuerpo P6M de PES 6 PC (assets/bodies/bodyNNNN.p6m).

Uso:
  bodies_p6m_pes2021.py --skl BODY.SKL --template BODY_PC.p6m \
      [-o SALIDA.p6m] FMDL...

  FMDL...        uno o varios .fmdl (p. ej. arm.fmdl hand_l.fmdl ...), o carpetas
                 (se buscan .fmdl recursivamente).
  --skl          body.skl por defecto de PES 2021 (common_package.fpk). Contiene
                 los 175 huesos con su matriz global de reposo 3x4 exacta.
  --template     P6M de cuerpo PES 6 PC (p. ej. assets/bodies/body0996.p6m): de el
                 se copia el SKEL t1_00..t1_18 (reposo y inv_bind) como destino.

Datos exactos usados (sin ajustes ni valores inventados):
  - body.skl: cabecera 3 u32 (12, n=175, 56); n registros de 56 B:
    u32 nameOffset, i32 parent, 12 float = matriz 3x4 fila-mayor (R y traslacion
    en la ultima columna); despues tabla de nombres NUL. Se valida que cada R
    sea ortonormal de det=+1.
  - FMDL: posicion use=0, normal use=2 (half4), UV use=8, pesos use=1/7 (via
    fmdl_face.py), triangulos con el winding original (la transformacion de
    reposo es una rotacion * escala positiva, conserva orientacion).
  - Correspondencia primaria exacta (nombres de body.skl -> t1 de PES 6 PC):
      sk_belly->t1_00, dsk_hip->t1_01, sk_thigh_r/l->t1_02/03,
      sk_leg_r/l->t1_04/05, sk_chest->t1_06, sk_shoulder_r/l->t1_07/08,
      sk_upperarm_r/l->t1_09/10, sk_neck->t1_11, sk_foot_r/l->t1_12/13,
      sk_forearm_r/l->t1_14/15, sk_head->t1_16, sk_hand_r/l->t1_17/18.
    Los dedos skh_* y la cara skf_* se colapsan al hueso que los posee (mano o
    cabeza); los huesos dinamicos dsk_* se colapsan al hueso primario que dicta
    su nombre (tabla explicita mas abajo).
  - Transformacion geometrica exacta por hueso destino j:
      1) reflexion de profundidad B = diag(1,1,-1): el modelo PES 2021 mira a
         +z y el cuerpo PES 6 PC a -z (se invierte tambien el winding).
      2) pivote q_j (PES 2021, reflejado) -> pivote p_j de t1_j (PES 6 PC).
      3) eje u_j = direccion exacta hueso PES 2021 (pivote -> hijo, o columna
         x de la matriz de reposo en mano/pie; reflejada en z) y eje v_j del
         PES 6 PC (pivote t1 -> hijo, o columna x en mano/pie).
      4) giro minimo exacto R_j (Rodrigues) que lleva u_j a v_j.
      5) escala sx_j en el eje u_j y s0 en el plano perpendicular, con
         s0 = pivote y de sk_neck PES 2021 / pivote y de t1_11 PES 6 PC, y
         sx_j = |v_j| / |u_j| en cadenas con hijo (escala axial exacta para
         que el hueso hijo caiga en su pivote t1); en pelvis, mano, pie y
         cabeza sx_j = s0.
    La normal sigue la inversa traspuesta exacta de esa transformacion.
    Los pesos por vertice se fusionan por hueso destino (top-4, suma 128).
    La asignacion de secciones a categorias de visibilidad PES 6 no se deduce
    del FMDL: todas salen con --node/--cat (0x65/0 por defecto).

Opciones:
  -o/--salida FILE   P6M de salida (por defecto tmp/body_pes2021_default.p6m)
  --node N           nodo P6M de las secciones (por defecto 0x65)
  --cat N            categoria P6M (por defecto 0)
  --skip-material P  omite mallas cuyo material empiece por P (repetible)
  --list             lista las mallas que se usarian y sale
  --verbose          detalle por pieza/malla
  --no-reverse       no invierte el winding (por defecto se invierte por el
                     reflejo z -> -z)
"""
import argparse
import fnmatch
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "p6m")))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "cara")))
import p6m_lib as P6M          # noqa: E402
import fmdl_face as FMDL       # noqa: E402

BODY_T1 = ["t1_%02d" % i for i in range(19)]

# Correspondencia exacta de huesos primarios PES 2021 (body.skl) -> t1 PES 6 PC.
PRIMARY = {
    "sk_belly": 0, "dsk_hip": 1,
    "sk_thigh_r": 2, "sk_thigh_l": 3,
    "sk_leg_r": 4, "sk_leg_l": 5,
    "sk_chest": 6,
    "sk_shoulder_r": 7, "sk_shoulder_l": 8,
    "sk_upperarm_r": 9, "sk_upperarm_l": 10,
    "sk_neck": 11,
    "sk_foot_r": 12, "sk_foot_l": 13,
    "sk_forearm_r": 14, "sk_forearm_l": 15,
    "sk_head": 16,
    "sk_hand_r": 17, "sk_hand_l": 18,
}
# Ejes exactos por t1. Cada entrada: (origen PES2021, extremo PES2021,
# origen t1, extremo t1, escala axial). El vector reflejado en z del modelo
# PES2021 se alinea al vector del PES 6 PC con el giro minimo.
# Para hojas (mano, pie, cabeza) se usan los pivotes padre->hijo; para mano y
# pie el eje local x de la matriz de reposo (columna 0) es el eje del hueso.
AXIS = {
    0: ("sk_belly", "sk_chest", 0, 6, True),
    1: ("dsk_hip", "sk_belly", 1, 6, False),
    2: ("sk_thigh_r", "sk_leg_r", 2, 4, True),
    3: ("sk_thigh_l", "sk_leg_l", 3, 5, True),
    4: ("sk_leg_r", "sk_foot_r", 4, 12, True),
    5: ("sk_leg_l", "sk_foot_l", 5, 13, True),
    6: ("sk_chest", "sk_neck", 6, 11, True),
    7: ("sk_shoulder_r", "sk_upperarm_r", 7, 9, True),
    8: ("sk_shoulder_l", "sk_upperarm_l", 8, 10, True),
    9: ("sk_upperarm_r", "sk_forearm_r", 9, 14, True),
    10: ("sk_upperarm_l", "sk_forearm_l", 10, 15, True),
    11: ("sk_chest", "sk_neck", 6, 11, True),
    12: (None, None, 12, None, False),      # pie r: eje local x
    13: (None, None, 13, None, False),      # pie l: eje local x
    14: ("sk_forearm_r", "sk_hand_r", 14, 17, True),
    15: ("sk_forearm_l", "sk_hand_l", 15, 18, True),
    16: ("sk_neck", "sk_head", 11, 16, False),  # cabeza: eje cuello->cabeza
    17: (None, None, 17, None, False),      # mano r: eje local x
    18: (None, None, 18, None, False),      # mano l: eje local x
}

# Huesos dinamicos dsk_* (raiz en body.skl) -> t1. Se clasifican por nombre;
# _l/_r se resuelven al lado +x/-x del t1 correspondiente.
DSK_SIDE = {
    "hip": ("thigh",), "hem": ("thigh",), "pants": ("pelvis",),
    "deltoid": ("upperarm",), "elbow": ("forearm",),
    "foot": ("foot",), "toe": ("foot",),
    "forearm": ("forearm",), "forearm_t": ("forearm",),
    "knee": ("shin",), "kneeback": ("shin",), "leg": ("shin",),
    "pants_l": ("pelvis",),
    "sleeve": ("upperarm",), "upperarm": ("upperarm",),
    "upperarm_long": ("upperarm",), "upperarm_skin": ("upperarm",),
    "upperarm_skin_t": ("upperarm",),
    "wrist": ("hand",),
    "thigh": ("thigh",), "thighmain": ("thigh",),
    "clavicle": ("clavicle",), "collar": ("neck",),
    "pectoralis": ("chest",), "scapula": ("chest",),
    "sternum": ("chest",), "trapezius": ("chest",),
    "underarm": ("chest",), "underarm_ba": ("chest",),
    "back": ("belly",), "belly": ("belly",), "belly_scale": ("belly",),
    "belly_ba": ("belly",), "belly_f": ("belly",), "belly_o": ("belly",),
    "scm": ("chest",), "neckback": ("neck",),
    "ear": ("head",), "ear_b": ("head",), "ear_t": ("head",),
    "earlobe": ("head",), "hair": ("head",),
    "pos_belly": ("belly",), "pos_belly_ba": ("belly",),
    "pos_belly_f": ("belly",), "pos_belly_o": ("belly",),
    "pos_pants": ("pelvis",), "pos_thigh": ("thigh",),
    "pos_pectoralis": ("chest",), "pos_scapula": ("chest",),
    "pos_hem_i": ("pelvis",),
    "hem_ba": ("thigh",), "hem_f": ("thigh",), "hem_i": ("thigh",),
    "hem_o": ("thigh",), "hem_ba_fake": ("thigh",),
    "hem_f_fake": ("thigh",), "hem_i_fake": ("thigh",),
    "hem_o_fake": ("thigh",),
    "sleeve_01": ("upperarm",), "sleeve_02": ("upperarm",),
    "sleeve_03": ("upperarm",), "sleeve_04": ("upperarm",),
    "sleeve_05": ("upperarm",), "sleeve_06": ("upperarm",),
}
SIDE_BONE = {
    "thigh": (3, 2), "shin": (5, 4), "foot": (13, 12),
    "clavicle": (8, 7), "upperarm": (10, 9), "forearm": (15, 14),
    "hand": (18, 17),
}


def parse_skl(path):
    """Lee body.skl: devuelve (names, parents, W21[4x4 column-vector])."""
    d = open(path, "rb").read()
    if len(d) < 12:
        raise ValueError("SKL demasiado corto")
    magic, n, rs = struct.unpack_from("<3I", d, 0)
    if magic != 12 or rs != 56 or 12 + n * rs > len(d):
        raise ValueError("SKL: cabecera inesperada (%d, %d, %d)" % (magic, n, rs))
    name_off = 12 + n * rs
    names = []
    p = name_off
    while p < len(d):
        e = d.find(b"\0", p)
        if e < 0:
            e = len(d)
        if e == p:
            break
        names.append(d[p:e].decode("latin-1"))
        p = e + 1
    out_names, parents, W = [], [], []
    for i in range(n):
        o = 12 + i * rs
        no, par = struct.unpack_from("<Ii", d, o)
        if no < name_off or no >= len(d):
            raise ValueError("SKL: nameOffset %d fuera de la tabla" % no)
        e = d.find(b"\0", no)
        nm = d[no:e].decode("latin-1")
        vals = struct.unpack_from("<12f", d, o + 8)
        M = np.eye(4, dtype=np.float64)
        M[0, :] = vals[0:4]
        M[1, :] = vals[4:8]
        M[2, :] = vals[8:12]
        R = M[:3, :3]
        if abs(np.linalg.det(R) - 1.0) > 2e-3 or \
                np.abs(R @ R.T - np.eye(3)).max() > 2e-3:
            raise ValueError("SKL: hueso %s con rotacion no ortonormal" % nm)
        out_names.append(nm)
        parents.append(par)
        W.append(M)
    if len(out_names) != n:
        raise ValueError("SKL: %d nombres para %d huesos" % (len(out_names), n))
    return out_names, parents, W


def template_bones(path):
    """SKEL t1_00..t1_18 y matrices globales de reposo del P6M PC."""
    M = P6M.read_p6m(open(path, "rb").read())
    by = {b.get("name"): b for b in M.get("bones", [])}
    out, G = [], []
    for nm in BODY_T1:
        if nm not in by:
            raise ValueError("plantilla %s sin %s" % (path, nm))
        b = dict(by[nm])
        out.append(b)
        ib = np.array(b["inv_bind"], dtype=np.float64).reshape(4, 4).T
        G.append(np.linalg.inv(ib))
    src = str(M.get("source", ""))
    if "PC" not in src.upper():
        raise ValueError("la plantilla %s no es de cuerpo PES 6 PC (META.source=%r)" %
                         (path, src[:60]))
    return out, G


def bone_t1(nm):
    """Hueso PES 2021 (body.skl, mano o cara) -> t1 (0..18)."""
    if nm in PRIMARY:
        return PRIMARY[nm]
    if nm.startswith("skh_"):
        if nm.endswith("_l"):
            return 18
        if nm.endswith("_r"):
            return 17
        raise ValueError("hueso de dedo sin lado: %s" % nm)
    if nm.startswith("skf_"):
        return 16
    if nm.startswith("tip_dsk_pos_sleeve_") or nm.startswith("tip_dsk_sleeve_") \
            or nm.startswith("pos_arm_target_"):
        if nm.endswith("_l"):
            return SIDE_BONE["upperarm"][0]
        if nm.endswith("_r"):
            return SIDE_BONE["upperarm"][1]
        raise ValueError("hueso de manga sin lado: %s" % nm)
    if nm.startswith("tip_dsk_toe_"):
        if nm.endswith("_l"):
            return SIDE_BONE["foot"][0]
        if nm.endswith("_r"):
            return SIDE_BONE["foot"][1]
        raise ValueError("hueso de puntera sin lado: %s" % nm)
    if nm.startswith("sk_cloth_") or nm.startswith("sk_flag") or nm == "tip_sk_flag_close":
        return 6
    if nm.startswith("dsk_"):
        base = nm[4:]
        side = None
        if base.endswith("_l"):
            side = 0; base = base[:-2]
        elif base.endswith("_r"):
            side = 1; base = base[:-2]
        key = base
        if key not in DSK_SIDE:
            parts = base.rsplit("_", 1)
            if len(parts) == 2 and parts[1].isdigit():
                key = parts[0]
        if key not in DSK_SIDE and base.startswith("pos_") and base[4:] in DSK_SIDE:
            key = base[4:]
        if key not in DSK_SIDE:
            raise ValueError("hueso dinamico sin mapeo: %s" % nm)
        cat = DSK_SIDE[key][0]
        if cat == "pelvis":
            return 1
        if cat == "belly":
            return 0
        if cat == "chest":
            return 6
        if cat == "neck":
            return 11
        if cat == "head":
            return 16
        if side is None:
            raise ValueError("hueso %s necesita lado para mapear a %s" % (nm, cat))
        return SIDE_BONE[cat][side]
    raise ValueError("hueso sin mapeo a t1: %s" % nm)


def bone_map(skl_names):
    """Mapa indice body.skl -> t1 (0..18)."""
    return {i: bone_t1(nm) for i, nm in enumerate(skl_names)}


def _rot_min(u, v):
    """Giro minimo exacto (Rodrigues) que lleva el unitario u a v."""
    u = u / np.linalg.norm(u)
    v = v / np.linalg.norm(v)
    c = float(np.dot(u, v))
    w = np.cross(u, v)
    s = float(np.linalg.norm(w))
    if s < 1e-12:
        if c > 0:
            return np.eye(3)
        # 180 grados: eje perpendicular determinista
        a = np.array([1.0, 0, 0]) if abs(u[0]) < 0.9 else np.array([0, 1.0, 0])
        k = np.cross(u, a)
        k /= np.linalg.norm(k)
        return 2.0 * np.outer(k, k) - np.eye(3)
    K = np.array([[0, -w[2], w[1]], [w[2], 0, -w[0]], [-w[1], w[0], 0]])
    return np.eye(3) + K + K @ K * ((1.0 - c) / (s * s))


def build_transforms(skl_names, W21, skl_map, tbones, G6):
    """Transformaciones exactas por t1: (pivote fuente, pivote PES6, u, R,
    sx, s0). La posicion se obtiene reflejando z, escalando sx en el eje u y
    s0 en el plano transversal, y girando R (u -> eje PES6)."""
    p21 = {nm: W21[i][:3, 3] for i, nm in enumerate(skl_names)}
    R21 = {nm: W21[i][:3, :3] for i, nm in enumerate(skl_names)}
    B = np.diag([1.0, 1.0, -1.0])       # PES 2021 +z delante -> PES 6 -z
    p6 = [G[:3, 3] for G in G6]
    R6 = [G[:3, :3] for G in G6]
    s0 = float(p6[11][1] / p21["sk_neck"][1])
    src_of = {v: k for k, v in PRIMARY.items()}
    T = {}
    sx = [s0] * 19
    for j in range(19):
        a_nm, b_nm, ja, jb, axial = AXIS[j]
        src = "sk_head" if j == 16 else src_of[j]
        if a_nm is not None:
            va = p21[b_nm] - p21[a_nm]
            u = B @ va
            v = p6[jb] - p6[ja]
            sx[j] = float(np.linalg.norm(v) / np.linalg.norm(u)) if axial else s0
        elif j in (12, 13):
            # pie: eje local x de la matriz de reposo reflejada -> t1
            u = B @ R21[src][:, 0]
            v = R6[j][:, 0]
            sx[j] = s0
        elif j in (17, 18):
            u = B @ R21[src][:, 0]
            v = R6[j][:, 0]
            sx[j] = s0
        else:
            raise ValueError("eje sin definir para t1_%02d" % j)
        u = u / np.linalg.norm(u)
        R = _rot_min(u, v)
        T[j] = dict(q=B @ p21[src], p=p6[j], u=u, R=R, sx=sx[j], s0=s0)
    return T, s0, sx, B


def apply_bone(Tj, P_ref):
    """P_ref ya reflejado en z: alinea/escala respecto al pivote."""
    d = P_ref - Tj["q"]
    par = d @ Tj["u"]
    perp = d - np.outer(par, Tj["u"])
    d2 = perp * Tj["s0"] + np.outer(par * Tj["sx"], Tj["u"])
    return (d2 @ Tj["R"].T) + Tj["p"]


def apply_bone_nrm(Tj, N_ref):
    par = N_ref @ Tj["u"]
    perp = N_ref - np.outer(par, Tj["u"])
    n2 = perp / Tj["s0"] + np.outer(par / Tj["sx"], Tj["u"])
    out = n2 @ Tj["R"].T
    ln = np.linalg.norm(out, axis=1)
    good = ln > 1e-12
    out[good] /= ln[good, None]
    out[~good] = 0.0
    return out


def process_fmdl(path, skl_names, skl_map, T, B, args):
    bones, W = FMDL.rig(path)
    mats = FMDL.materiales(path)
    meshes = FMDL.fmdl_normales(path)
    # indice de hueso local FMDL -> t1 (mano/cara tienen sus propios .skl;
    # sus huesos se colapsan al hueso que los posee, no necesitan body.skl).
    local_t1 = [bone_t1(b["name"]) for b in bones]
    verts, idx, secs = [], [], []
    nsel = 0
    for k, (P, U, I, mat, N) in enumerate(meshes):
        mname = mats[mat] if mat < len(mats) else "mat%d" % mat
        if args.sin_cuello and mname == "uni_collar":
            continue
        if args.skip_material and any(mname.startswith(x) for x in args.skip_material):
            continue
        if args.skip_material_exact and mname in args.skip_material_exact:
            continue
        skip_this = False
        apath = os.path.abspath(path)
        for pat in args.skip_material_pieza:
            if ":" not in pat:
                continue
            glob, m = pat.rsplit(":", 1)
            if mname == m and (fnmatch.fnmatch(apath, glob) or
                               fnmatch.fnmatch(os.path.basename(apath), glob)):
                skip_this = True
                break
        if skip_this:
            continue
        if P is None or U is None or N is None or I is None or len(P) == 0:
            raise ValueError("malla %d sin atributos completos" % k)
        if len(P) < 3 or len(I) < 3:
            continue
        nv = len(P)
        Wk = np.asarray(W[k], dtype=np.float64)
        if Wk.shape != (nv, len(bones)):
            raise ValueError("pesos con forma %s, esperaba (%d,%d)" %
                             (Wk.shape, nv, len(bones)))
        # pesos por destino t1
        WT = np.zeros((nv, 19), dtype=np.float64)
        for bi in range(len(bones)):
            col = Wk[:, bi]
            if np.any(col > 0):
                tj = local_t1[bi]
                WT[:, tj] += col
        sums = WT.sum(1)
        zero = sums <= 1e-12
        if np.any(zero):
            raise ValueError("malla %d: %d vertice(s) sin pesos" % (k, int(zero.sum())))
        WT /= sums[:, None]
        order = np.argsort(-WT, axis=1)[:, :4]
        topw = np.take_along_axis(WT, order, axis=1)
        topw /= topw.sum(1, keepdims=True)
        w8 = np.rint(topw * 128.0).astype(np.int32)
        w8[np.arange(nv), w8.argmax(1)] += 128 - w8.sum(1)
        # transformar posiciones y normales: reflejo z + escala por eje + giro minimo
        if args.original:
            Pout = np.asarray(P, dtype=np.float64).copy()
            Nout = np.asarray(N, dtype=np.float64).copy()
        else:
            Pref = P @ B.T
            Nref = N @ B.T
            Pout = np.zeros((nv, 3), dtype=np.float64)
            Nout = np.zeros((nv, 3), dtype=np.float64)
            for tj in range(19):
                wt = WT[:, tj]
                if not np.any(wt > 0):
                    continue
                tp = apply_bone(T[tj], Pref)
                tn = apply_bone_nrm(T[tj], Nref)
                Pout += tp * wt[:, None]
                Nout += tn * wt[:, None]
        ln = np.linalg.norm(Nout, axis=1)
        good = ln > 1e-12
        Nout[good] /= ln[good, None]
        Nout[~good] = 0.0
        voff = len(verts)
        for v in range(nv):
            if args.original:
                js = (0, 0, 0, 0)
                ws = (0, 0, 0, 0)
            else:
                js = tuple(int(x) for x in order[v])
                ws = tuple(int(x) for x in w8[v])
            verts.append(((float(Pout[v, 0]), float(Pout[v, 1]), float(Pout[v, 2])),
                          (float(Nout[v, 0]), float(Nout[v, 1]), float(Nout[v, 2])),
                          (float(U[v, 0]), float(U[v, 1])),
                          (255, 255, 255, 255), js, ws))
        tris = np.asarray(I, dtype=np.int64)
        if not args.no_reverse and not args.original:
            tris = tris[:, [0, 2, 1]]
        first = len(idx)
        idx.extend((tris.reshape(-1) + voff).astype(int).tolist())
        secs.append(dict(node=args.node, cat=args.cat, mat=mat,
                         first_index=first, index_count=len(idx) - first))
        nsel += 1
        if args.verbose:
            print("  %s [mesh %d] %d v / %d tri / mat %s" %
                  (os.path.basename(path), k, nv, len(tris), mname))
    return verts, idx, secs, mats, nsel


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("fmdl", nargs="*", help="FMDL(s) o carpeta(s) de entrada")
    ap.add_argument("--skl", required=True, help="body.skl por defecto de PES 2021")
    ap.add_argument("--template", required=True, help="P6M de cuerpo PES 6 PC (t1)")
    ap.add_argument("-o", "--salida", default="tmp/body_pes2021_default.p6m")
    ap.add_argument("--node", type=lambda s: int(s, 0), default=0x65)
    ap.add_argument("--cat", type=lambda s: int(s, 0), default=0)
    ap.add_argument("--sin-banda", "--sin-cuello", dest="sin_cuello",
                    action="store_true",
                    help="sin banda de cuello para el frio: omite la malla/material uni_collar")
    ap.add_argument("--skip-material", action="append", default=[])
    ap.add_argument("--skip-material-exact", action="append", default=[],
                    help="omite mallas cuyo material sea exactamente este nombre")
    ap.add_argument("--skip-material-pieza", action="append", default=[],
                    help="GLOB:MAT omite el material exacto MAT solo en FMDL que case GLOB "
                         "(repetible)")
    ap.add_argument("--no-reverse", action="store_true",
                    help="no invertir winding (por defecto se invierte por el reflejo z)")
    ap.add_argument("--original", action="store_true",
                    help="previa sin retarget: guarda la geometria PES 2021 tal cual "
                         "(coordenadas/orientacion originales, sin SKEL ni pesos)")
    ap.add_argument("--copiar-boots", action="store_true",
                    help="anadir las secciones de botas (nodo 0x70) del P6M PC de plantilla, "
                         "porque PES 2021 no trae malla de botas en common_package")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    a = ap.parse_args(argv)

    try:
        skl_names, _skl_parents, W21 = parse_skl(a.skl)
        skl_map = bone_map(skl_names)
        tbones, G6 = template_bones(a.template)
        T, s0, sx, B = build_transforms(skl_names, W21, skl_map, tbones, G6)
    except (ValueError, OSError) as ex:
        ap.error(str(ex))
    files = []
    for p in a.fmdl:
        if os.path.isdir(p):
            for dp, ds, fs in os.walk(p):
                ds.sort()
                for fn in sorted(fs):
                    if fn.lower().endswith(".fmdl"):
                        files.append(os.path.join(dp, fn))
        elif os.path.isfile(p):
            files.append(p)
        else:
            ap.error("no existe: %s" % p)
    if not files:
        ap.error("sin FMDL de entrada")

    allv, alli, alls, allm = [], [], [], []
    mat_global = {}
    for f in files:
        try:
            if a.list:
                ms = FMDL.fmdl_normales(f)
                mats = FMDL.materiales(f)
                print("%s: %s" % (f, [(len(P), len(I) // 3) for P, U, I, m, N in ms]))
                continue
            v, ix, s, mats, ns = process_fmdl(f, skl_names, skl_map, T, B, a)
        except Exception as ex:
            raise SystemExit("%s: %s" % (f, ex))
        off = len(allv)
        prev_i = len(alli)
        allv.extend(v)
        alli.extend(x + off for x in ix)
        for sc in s:
            name = mats[sc["mat"]] if sc["mat"] < len(mats) else "mat%d" % sc["mat"]
            if name not in mat_global:
                mat_global[name] = len(allm)
                allm.append(P6M.mat_default(name=name[:31]))
            sc = dict(sc)
            sc["mat"] = mat_global[name]
            sc["first_index"] += prev_i
            alls.append(sc)
    if a.list:
        print("scale s0=%.6f  sx=%s" % (s0, ",".join("%d:%.4f" % (i, x) for i, x in enumerate(sx) if i < 19)))
        return 0
    if not allv or not alli:
        raise SystemExit("sin geometria")
    if a.original:
        # previa fiel al FMDL original: P6M SIMPLE sin SKEL/pesos, winding original
        model = dict(vertices=allv, indices=alli, sections=alls,
                     materials=allm, textures=[], bones=[],
                     profile=P6M.PROFILE_FULL,
                     source="PES 2021 original FMDL (sin retarget, coordenadas PES 2021)")
        blob = P6M.write_p6m(a.salida, model)
        print("%s: ORIGINAL %d pieza(s), %d v / %d tri / %d B (sin retarget)" % (
            a.salida, len(files), len(allv), len(alli) // 3, len(blob)))
        return 0
    if a.copiar_boots:
        TM = P6M.read_p6m(open(a.template, "rb").read())
        tv = TM.get("vertices", [])
        ti = TM.get("indices", [])
        tsecs = [s for s in TM.get("sections", []) if int(s.get("node", 0)) == 0x70]
        if not tsecs:
            raise SystemExit("la plantilla no tiene secciones de botas (nodo 0x70)")
        # materiales de la plantilla (suelen ser 1); se anaden si faltan
        for mat in TM.get("materials", []):
            nm = mat.get("name", "default")
            if nm not in mat_global:
                mat_global[nm] = len(allm)
                allm.append(dict(mat))
        used = {}
        for sc in tsecs:
            first = int(sc["first_index"])
            cnt = int(sc["index_count"])
            tris = ti[first:first + cnt]
            if not tris:
                continue
            old = {}
            local_idx = []
            for vi in tris:
                if vi not in old:
                    old[vi] = len(allv) + len(local_idx)
                    local_idx.append(vi)
            base = len(allv)
            vmap = {k: base + n for n, k in enumerate(local_idx)}
            allv.extend(tv[vi] for vi in local_idx)
            first_new = len(alli)
            alli.extend(vmap[vi] for vi in tris)
            tmat = int(sc.get("mat", 0))
            tname = (TM.get("materials", [])[tmat].get("name", "default")
                     if tmat < len(TM.get("materials", [])) else "default")
            alls.append(dict(node=int(sc.get("node", 0x70)),
                             cat=int(sc.get("cat", 0)),
                             mat=mat_global.get(tname, 0),
                             first_index=first_new,
                             index_count=len(tris)))
    model = dict(vertices=allv, indices=alli, sections=alls,
                 materials=allm, textures=[], bones=tbones,
                 profile=P6M.PROFILE_FULL,
                 source=("PES 2021 default FMDL (%d piece(s)) -> P6M; base PES 6 PC template; "
                         "body.skl exacto" % len(files))[:127])
    os.makedirs(os.path.dirname(os.path.abspath(a.salida)) or ".", exist_ok=True)
    blob = P6M.write_p6m(a.salida, model)
    chk = P6M.read_p6m(blob)
    if len(chk["vertices"]) != len(allv) or len(chk["indices"]) != len(alli):
        raise SystemExit("relectura P6M inconsistente")
    print("%s: %d pieza(s), %d v / %d tri / %d secciones / %d material(es) / %d B "
          "(s0=%.4f, template=%s)" % (a.salida, len(files), len(allv), len(alli) // 3,
                                      len(alls), len(allm), len(blob), s0, a.template))
    return 0


if __name__ == "__main__":
    sys.exit(main())
