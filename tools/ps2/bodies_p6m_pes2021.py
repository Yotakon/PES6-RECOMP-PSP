#!/usr/bin/env python3
"""Convierte piezas del cuerpo por defecto de PES 2021 (FMDL + body.skl) a P6M,
usando como base el cuerpo P6M de PES 6 PC (assets/bodies/bodyNNNN.p6m).

Uso:
  bodies_p6m_pes2021.py --skl BODY.SKL (--iso PES6_PSP.iso | --template BODY_PC.p6m) \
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
  - Transformacion geometrica exacta (por defecto, forma global):
      1) reflexion de profundidad B = diag(1,1,-1): el modelo PES 2021 mira a
         +z y el cuerpo PES 6 PC a -z (se invierte tambien el winding).
      2) la misma transformacion global para todos los huesos: reflexion z,
         escala uniforme s0 = pivote y de sk_neck PES 2021 / pivote y de
         t1_11 PES 6 PC (419.5150) y traslacion del pivote sk_belly (PES 2021,
         reflejado) al pivote t1_00 (PES 6 PC). No hay giros por hueso: la
         malla resultante es una homotecia+reflexion+traslacion exacta del
         FMDL original, asi que la vista lateral y la simetria coinciden
         exactamente con PES 2021 (tronco/cadera/gluteos/piernas/brazos).
    Con --retarget-huesos se aplica ademas el retarget por hueso A->T de
    PES 2021 a la plantilla P6 (giro minimo u_j->v_j y escala axial sx_j en
    cadenas con hijo); alinea el reposo A-pose al T-pose P6 pero deforma la
    silueta original (solo para pruebas de animacion).
    La normal sigue la inversa traspuesta exacta de la transformacion.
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
  --mat-nodo MAT:NODO:CAT  asigna nodo/categoria P6M a las secciones cuyo
                     material sea exactamente MAT (repetible; p. ej. para las
                     categorias PES 6 de camisa: 0x68/0x13 encajada y 0x68/0x14
                     suelta)
  --manos-ask / --manos-frig / --manos-clip
                     hornean en hand_l/r.fmdl una pose de dedos de PES 2021
                     (hand_anim_skel.ask v2 + pes_human_hand_141203.frig +
                     .gani, p. ej. normal.gani); --manos-frame elige fotograma
  --pieza-nodo GLOB:MAT:NODO:CAT  como --mat-nodo pero solo para FMDL que case GLOB
  --pieza-skl GLOB:SKL  para FMDL que case GLOB, sus vertices estan en el espacio de
                       reposo del esqueleto SKL (p. ej. boots.skl) y se llevan al de
                       body.skl por hueso antes de la transformacion (botas PES 2021)
  --pieza-espejo GLOB:neg|pos  sustituye la mitad contraria del FMDL por el espejo
                       exacto en x de la elegida (u->1-u, huesos laterales y winding)
  --sin-ajuste-capas  desactiva la transferencia de pesos entre capas de ropa
  --retarget-huesos   usa el retarget por hueso A->T (deforma la silueta);
                      por defecto se conserva la forma global exacta PES 2021

Conversión de ropa (logica de ajuste de Cloth FX, sin simulacion runtime):
  - La plantilla P6 PC tiene t1_01 (cadera) en el mismo pivote que t1_00; en
    body.skl dsk_hip y sk_belly estan separados 0.104 m. Con la transformacion
    global exacta todos los huesos comparten la misma transformacion y no hay
    desplazamiento entre cadera y barriga.
  - Por defecto se ajustan capas por trazado de rayos horizontales: vertices
    del pantalon tapados por la camisa suelta (shirt_out) copian los pesos de
    la camisa, y vertices de la camisa encajada (shirt_in) tapados por el
    pantalon encajado copian los pesos del pantalon. Los modelos de pantalon
    que casan son pants_out_sub.fmdl (camisa suelta) y
    pants_out_inner_sub.fmdl (camisa encajada); el pantalon encajado no recibe
    los pesos de shirt_out; pants_014.fmdl atraviesa shirt_out tambien en el
    modelo fuente.
"""
import argparse
import fnmatch
import math
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "p6m")))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "cara")))
import p6m_lib as P6M          # noqa: E402
import fmdl_face as FMDL       # noqa: E402
import pes2021_mano as MANO     # noqa: E402
import pes6_afs as PSPA         # noqa: E402
import pes6_models as PSPM      # noqa: E402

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


# Accesorios de common_package con nodo/categoria PES 6 comprobados contra los
# cuerpos PC (body0996: 0x71 cat 36 en la muneca x<0 = t1_17, 37 en x>0 = t1_18).
ACCESSORY_SLOTS = {
    # Manos desnudas: 0x65 cat 42 = t1_17, cat 2 = t1_18 (docs/83); con cat 0 se
    # dibujarian tambien bajo los guantes del juego.
    "hand_r.fmdl": (0x65, 42),
    "hand_l.fmdl": (0x65, 2),
    "wristtaping_r.fmdl": (0x71, 36),
    "wristtaping_l.fmdl": (0x71, 37),
    # Banda de frio (PES 2021 highneck): ficha +0x5D bit 7 -> o[0x202] -> cat 16.
    "highneck.fmdl": (0x71, 16),
    # Polaina bajo la pantaloneta: ficha +0x63 bit 7 -> o[0x206] -> cat 13 (12 = sin ella).
    "spats.fmdl": (0x71, 13),
    "spats_classic.fmdl": (0x71, 13),
    # Tobillera: ficha +0x68 bit 6 -> o[0x20A] -> cat 22 (21 = sin venda).
    "taping.fmdl": (0x68, 22),
    # Guantes: el juego los dibuja en el nodo 0x7b, cat 1 (frio y portero).
    "glove_r.fmdl": (0x7b, 1),   # guante de portero dt33 glove/g*
    "glove_l.fmdl": (0x7b, 1),
    "glove_pl_short_r.fmdl": (0x7b, 1),
    "glove_pl_short_l.fmdl": (0x7b, 1),
    "glove_pl_long_r.fmdl": (0x7b, 1),
    "glove_pl_long_l.fmdl": (0x7b, 1),
}


# Mangas de la camiseta (dt35_g4.cpk): cada malla trae los dos brazos y ningun
# triangulo cruza x=0. ps2vis.c enseña siempre la 3 (corta) o la 4 (larga) y
# ademas UNA de 30/31 (corta) o 32/33 (larga) segun o[0x207]. x>0 va en la fija y
# x<0 en las dos alternativas: asi cada caso dibuja un brazo de cada lado.
# (categorias para x>0, categorias para x<0)
# Botin (dt33_g4.cpk, boots/k*/#Win/boots.fpk): nodo de botas del juego.
BOOT_SLOTS = {"boots.fmdl": (0x70, 0)}


SLEEVE_SLOTS = {
    "sleeve_short_001.fmdl": ((3,), (30, 31)),
    "sleeve_long_001.fmdl": ((4,), (32, 33)),
}


def accessory_slot(path, node, cat):
    if os.path.basename(path).lower() in BOOT_SLOTS:
        return BOOT_SLOTS[os.path.basename(path).lower()]
    """(nodo, categoria) del accesorio por nombre de fichero; si no, los dados."""
    return ACCESSORY_SLOTS.get(os.path.basename(path).lower(), (node, cat))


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


# Jerarquia t1 del cuerpo PES 6 (padre de cada hueso; -1 = raiz).
T1_PARENT = (-1, 0, 1, 1, 2, 3, 0, 6, 6, 7, 8, 6, 4, 5, 9, 10, 11, 14, 15)
PSP_BODY_ENTRY = 1129     # modelo de cuerpo en 0_text.afs (PSP); tabla 1 = 19 matrices de reposo


def _iso_file(f, path):
    """(desplazamiento, tamano) en bytes de un fichero de un ISO9660."""
    f.seek(16 * 2048)
    rec = f.read(2048)[156:190]
    lba, size = struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0]
    for part in path.upper().split("/"):
        f.seek(lba * 2048)
        d, i = f.read(size), 0
        while i < len(d):
            n = d[i]
            if not n:
                i = (i // 2048 + 1) * 2048
                continue
            name = d[i + 33:i + 33 + d[i + 32]].decode("latin-1").split(";")[0]
            if name.upper() == part:
                lba, size = struct.unpack_from("<I", d, i + 2)[0], struct.unpack_from("<I", d, i + 10)[0]
                break
            i += n
        else:
            raise ValueError("el ISO no tiene %s" % path)
    return lba * 2048, size


def _quat(R):
    """Matriz de rotacion 3x3 (columnas) -> cuaternion (x, y, z, w)."""
    K = np.array([
        [R[0, 0] - R[1, 1] - R[2, 2], R[0, 1] + R[1, 0], R[0, 2] + R[2, 0], R[2, 1] - R[1, 2]],
        [R[0, 1] + R[1, 0], R[1, 1] - R[0, 0] - R[2, 2], R[1, 2] + R[2, 1], R[0, 2] - R[2, 0]],
        [R[0, 2] + R[2, 0], R[1, 2] + R[2, 1], R[2, 2] - R[0, 0] - R[1, 1], R[1, 0] - R[0, 1]],
        [R[2, 1] - R[1, 2], R[0, 2] - R[2, 0], R[1, 0] - R[0, 1], R[0, 0] + R[1, 1] + R[2, 2]]]) / 3.0
    w, v = np.linalg.eigh(K)
    q = v[:, np.argmax(w)]
    return tuple(float(x) for x in (q if q[3] >= 0 else -q))


def psp_bones(iso):
    """SKEL t1_00..t1_18 y matrices de reposo leidas del cuerpo de PSP del ISO propio."""
    with open(iso, "rb") as f:
        off, _ = _iso_file(f, "PSP_GAME/USRDIR/0_text.afs")

        class Sub:                       # vista del AFS dentro del ISO
            def seek(self, n): f.seek(off + n)
            def read(self, n): return f.read(n)

        _fmt, ents = PSPA.read_toc(Sub())
        eoff, esize = ents[PSP_BODY_ENTRY]
        f.seek(off + eoff)
        d = PSPM.unwrap(f.read(esize))
    blocks = PSPM.parts(d) if d else None
    if not blocks or struct.unpack_from("<I", blocks[0], 0x0C)[0] != 19:
        raise ValueError("entrada %d: no es el cuerpo de PSP de 19 huesos" % PSP_BODY_ENTRY)
    # PSP guarda vectores fila; G es la matriz de columnas equivalente.
    G = [np.frombuffer(blocks[0], "<f4", 16, 0x80 + 64 * i).reshape(4, 4).T.astype(np.float64)
         for i in range(19)]
    out = []
    for i, par in enumerate(T1_PARENT):
        L = G[i] if par < 0 else np.linalg.inv(G[par]) @ G[i]
        out.append(dict(name=BODY_T1[i], parent=0xFFFFFFFF if par < 0 else par,
                        t=tuple(float(x) for x in L[:3, 3]), r=_quat(L[:3, :3]), s=(1.0, 1.0, 1.0),
                        inv_bind=tuple(float(x) for x in np.linalg.inv(G[i]).T.flatten())))
    return out, G


def repartir_brazo(verts, idx, secs, mats, brazo):
    """Reparto como en los FMDL: arm.fmdl trae los dos brazos y va solo con la manga corta
    (x>0 en la categoria fija, x<0 en las alternativas, como la manga). La manga larga usa la
    piel de muñeca que ella misma trae (arm_mat de sleeve_long), que pasa al nodo de piel
    0x65. `brazo`: secciones de arm.fmdl."""
    der, izq = SLEEVE_SLOTS["sleeve_short_001.fmdl"]
    ids = {id(s) for s in brazo}
    out_i, out_s = [], []

    def poner(s, tris, **cambios):
        out_s.append(dict(s, first_index=len(out_i), index_count=len(tris), **cambios))
        out_i.extend(tris)

    for s in secs:
        r = idx[s["first_index"]:s["first_index"] + s["index_count"]]
        if id(s) in ids:
            t = [r[a:a + 3] for a in range(0, len(r), 3)]
            for positivo, cats in ((True, der), (False, izq)):
                lado = [v for k in t if (sum(verts[v][0][0] for v in k) > 0) == positivo for v in k]
                for c in cats:
                    if lado:
                        poner(s, lado, cat=c)
        elif s["node"] == 0x68 and mats[s["mat"]]["name"] == "arm_mat":
            poner(s, r, node=0x65)
        else:
            poner(s, r)
    return out_i, out_s


def giro_antebrazo(verts, bones):
    """Reparte la torsion de la muneca a lo largo del antebrazo con dos huesos por lado
    (giro_<t1>_<porcentaje>, al 50 % y 100 % del giro de la mano; ver p6mbody.c). El reparto
    lineal codo -> muneca es del port: el FMDL no trae la regla de sus huesos auxiliares."""
    IB = [np.array(b["inv_bind"], np.float64).reshape(4, 4).T for b in bones]
    verts = list(verts)
    for fore, hand in ((14, 17), (15, 18)):
        mano = np.linalg.inv(IB[hand])[:, 3]
        eje = (IB[fore] @ mano)[:3]
        largo = np.linalg.norm(eje)
        eje = eje / largo
        base = len(bones)
        for pct in (50, 100):
            bones.append(dict(name="giro_%d_%d" % (fore, pct), parent=fore, t=(0.0, 0.0, 0.0),
                              r=(0.0, 0.0, 0.0, 1.0), s=(1.0, 1.0, 1.0),
                              inv_bind=bones[fore]["inv_bind"]))
        for i, v in enumerate(verts):
            joints, weights = list(v[4]), [float(x) for x in v[5]]
            if not any(j == fore and w > 0 for j, w in zip(joints, weights)):
                continue
            x = float((IB[fore] @ np.array([*v[0], 1.0]))[:3] @ eje) / largo
            x = min(max(x, 0.0), 1.0)
            reparto = (((fore, 1 - 2 * x), (base, 2 * x)) if x <= 0.5
                       else ((base, 2 - 2 * x), (base + 1, 2 * x - 1)))
            acc = {}
            for j, w in zip(joints, weights):
                if w <= 0:
                    continue
                for j2, f in (reparto if j == fore else ((j, 1.0),)):
                    if f > 0:
                        acc[j2] = acc.get(j2, 0.0) + w * f
            top = sorted(acc.items(), key=lambda e: -e[1])[:4]
            total, orig = sum(w for _, w in top), sum(weights)
            ws = [w * orig / total for _, w in top]
            if all(isinstance(w, int) for w in v[5]):
                ws = [int(round(w)) for w in ws]
                ws[0] += int(orig) - sum(ws)
            pad = 4 - len(top)
            verts[i] = (*v[:4], type(v[4])([j for j, _ in top] + [0] * pad),
                        type(v[5])(ws + [0] * pad), *v[6:])
    return verts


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
        if key not in DSK_SIDE and base.startswith("pos_"):
            rest = base[4:]
            n, _, tail = rest.partition("_")     # dsk_pos_1_wrist_l (body.skl de dt00)
            if n.isdigit():
                rest = tail
            if rest in DSK_SIDE:
                key = rest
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


def build_transforms(skl_names, W21, skl_map, tbones, G6, forma_global=False,
                     brazo_psp=False):
    """Transformaciones exactas por t1: (pivote fuente, pivote PES6, u, R,
    sx, s0). La posicion se obtiene reflejando z, escalando sx en el eje u y
    s0 en el plano transversal, y girando R (u -> eje PES6).

    Con forma_global=True todos los huesos usan la misma transformacion global
    exacta (s0 + reflexion z + traslacion del pivote sk_belly al t1_00, sin
    giros por hueso): la malla conserva exactamente la forma del FMDL original
    (solo homotecia/reflexion/traslacion), sin inclinar tronco/cadera ni
    desplazar piernas o brazos en la vista lateral."""
    p21 = {nm: W21[i][:3, 3] for i, nm in enumerate(skl_names)}
    R21 = {nm: W21[i][:3, :3] for i, nm in enumerate(skl_names)}
    B = np.diag([1.0, 1.0, -1.0])       # PES 2021 +z delante -> PES 6 -z
    p6 = [G[:3, 3] for G in G6]
    R6 = [G[:3, :3] for G in G6]
    s0 = float(p6[11][1] / p21["sk_neck"][1])
    if forma_global:
        q = B @ p21["sk_belly"]
        p = p6[0]
        u0 = np.array([0.0, 0.0, 1.0])
        base = dict(q=q, p=p, u=u0, R=np.eye(3), sx=s0, s0=s0)
        T = {j: dict(q=q, p=p, u=u0, R=np.eye(3), sx=s0, s0=s0) for j in range(19)}
        # Brazos: pose A de PES 2021 -> pose T del esqueleto, solo con giro y traslado
        # (escala uniforme s0, sin estirar). Cadena hombro -> codo -> muneca: cada
        # pivote sale del anterior, asi las piezas siguen unidas.
        src_of = {v: k for k, v in PRIMARY.items()}
        for hombro, codo, mano_t1 in ((9, 14, 17), (10, 15, 18)):
            destino = p6[hombro]
            for j, hijo in ((hombro, codo), (codo, mano_t1), (mano_t1, None)):
                q_j = B @ p21[src_of[j]]
                if hijo is None:        # mano: eje local x de su matriz de reposo
                    u = B @ R21[src_of[j]][:, 0]
                    v = R6[j][:, 0]
                else:
                    u = B @ p21[src_of[hijo]] - q_j
                    v = p6[hijo] - p6[j]
                R = _rot_min(u / np.linalg.norm(u), v / np.linalg.norm(v))
                T[j] = dict(q=q_j, p=destino, u=u0, R=R, sx=s0, s0=s0)
                if hijo is not None:
                    seg = B @ p21[src_of[hijo]] - q_j
                    if brazo_psp:       # largo exacto del hueso PSP (solo en su eje)
                        T[j]["u"] = seg / np.linalg.norm(seg)
                        T[j]["sx"] = float(np.linalg.norm(v) / np.linalg.norm(seg))
                        print("brazo t1_%02d: malla %.1f -> esqueleto %.1f"
                              % (j, np.linalg.norm(seg) * s0, np.linalg.norm(v)))
                    destino = destino + R @ (seg * T[j]["sx"])
        # Piernas: un solo giro rigido por pierna (muslo y pantorrilla juntos, sin
        # estirar ni cambiar la rodilla) que apunta cadera -> tobillo de la malla al
        # tobillo del esqueleto, donde el juego pone los botines. La cadera no se
        # mueve y el pie solo se traslada, para que la suela siga plana.
        for muslo, pierna, pie in ((2, 4, 12), (3, 5, 13)):
            q_h, q_a = B @ p21[src_of[muslo]], B @ p21[src_of[pie]]
            cadera = p + (q_h - q) * s0
            u, v = q_a - q_h, p6[pie] - cadera
            R = _rot_min(u / np.linalg.norm(u), v / np.linalg.norm(v))
            for j in (muslo, pierna):
                destino = cadera + R @ ((B @ p21[src_of[j]] - q_h) * s0)
                T[j] = dict(q=B @ p21[src_of[j]], p=destino, u=u0, R=R, sx=s0, s0=s0)
            tobillo = cadera + R @ (u * s0)
            T[pie] = dict(q=q_a, p=tobillo, u=u0, R=np.eye(3), sx=s0, s0=s0)
            print("pierna t1_%02d: tobillo de la malla en %s, del esqueleto en %s"
                  % (pie, np.round(tobillo, 1), np.round(p6[pie], 1)))
        return T, s0, [s0] * 19, B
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
    # Torso, cadera, gluteos, hombros, cuello y cabeza: PES 2021 y PES 6 tienen
    # la misma pose de reposo en el tronco (A/T solo cambia brazos y piernas);
    # alinear el eje de cada hueso por separado (T0 4,7 grados, T6 9,8, T11 9,8,
    # T16 9,7) inclinaba el tronco, deformaba los gluteos y hacia sobresalir la
    # barriga. Se usa una unica transformacion global exacta (escala s0,
    # reflexion z y traslacion del pivote sk_belly al t1_00) para todos los
    # huesos del tronco/cadera/cuello/cabeza: conserva la forma original.
    base = dict(T[0])
    u0 = np.array([0.0, 0.0, 1.0])
    for j in (0, 1, 6, 7, 8, 11, 16):
        T[j] = dict(q=base["q"], p=base["p"], u=u0, R=np.eye(3),
                    sx=s0, s0=s0)
        sx[j] = s0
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




def reposo_original(T, Pref, Nref, huesos, pesos, Pout, Nout):
    """Malla de enlace (pose T) tal que, con los brazos en el angulo de la malla
    original, el hombro y la manga salgan con la forma original: se resuelve
    v = (suma w_j G_j)^-1 * objetivo por vertice, con los mismos 4 pesos que usa
    el juego. G_j es el giro del brazo T -> A alrededor de los pivotes PSP."""
    G = [np.eye(4) for _ in range(19)]
    for cadena in ((9, 14, 17), (10, 15, 18)):
        padre = np.eye(4)
        for j in cadena:
            R, p = T[j]["R"].T, T[j]["p"]
            q = padre[:3, :3] @ p + padre[:3, 3]     # articulacion ya posada
            G[j] = np.eye(4)
            G[j][:3, :3], G[j][:3, 3] = R, q - R @ p
            padre = G[j]
    G = np.array(G)
    brazo = np.isin(huesos, (9, 10, 14, 15, 17, 18)) & (pesos > 0)
    mov = brazo.any(1)
    if not mov.any():
        return Pout, Nout
    obj = np.zeros((len(Pref), 3))
    nobj = np.zeros((len(Pref), 3))
    for j in range(19):
        w = np.where(huesos == j, pesos, 0.0).sum(1)
        if not np.any(w > 0):
            continue
        # tronco y brazo superior: la malla original
        Tj = T[0] if j in (9, 10) else T[j]
        x = apply_bone(Tj, Pref)
        n = apply_bone_nrm(Tj, Nref)
        if j in (14, 15, 17, 18):
            x = x @ G[j][:3, :3].T + G[j][:3, 3]
            n = n @ G[j][:3, :3].T
        obj += x * w[:, None]
        nobj += n * w[:, None]
    M = np.einsum("vk,vkab->vab", pesos, G[huesos])
    Pn, Nn = Pout.copy(), Nout.copy()
    Pn[mov] = np.linalg.solve(M[mov, :3, :3], (obj - M[:, :3, 3])[mov, :, None])[:, :, 0]
    Nn[mov] = np.einsum("vab,va->vb", M[mov, :3, :3], nobj[mov])
    # antebrazo y mano se quedan como sin la opcion (evita quiebres en el codo);
    # en la union se reparte segun el peso que el propio vertice da al antebrazo
    wf = np.where(np.isin(huesos, (14, 15, 17, 18)), pesos, 0.0).sum(1)[:, None]
    Pn = Pn * (1.0 - wf) + Pout * wf
    Nn /= np.maximum(np.linalg.norm(Nn, axis=1, keepdims=True), 1e-12)
    No = Nout / np.maximum(np.linalg.norm(Nout, axis=1, keepdims=True), 1e-12)
    Nn = Nn * (1.0 - wf) + No * wf
    return Pn, Nn


def _cargar_pose_mano(args):
    """Carga la pose de dedos (gani) sobre hand_anim_skel.ask -> {hueso: D 4x4}."""
    if not (args.manos_ask or args.manos_frig or args.manos_clip):
        return None
    if not (args.manos_ask and args.manos_frig and args.manos_clip):
        raise ValueError("para la pose de manos hacen falta --manos-ask, --manos-frig y --manos-clip")
    ask = MANO.read_ask(args.manos_ask)
    rots = MANO.clip_rotations(args.manos_clip, args.manos_ask, args.manos_frig,
                              args.manos_frame)
    grest = MANO.rest_global(ask)
    gpose = MANO.pose_global(ask, rots)
    out = {}
    for i, b in enumerate(ask):
        out[b["name"]] = gpose[i] @ np.linalg.inv(grest[i])
    return out


def aplicar_pose_mano(P, N, bones, Wk, mano, W21, skl_idx):
    """Hornea la pose de dedos (hand_anim_skel.ask/gani) en la malla hand_l/r.fmdl.

    El bind de hand_l/r.fmdl es el reposo del ask de mano mapeado al frame global
    del hueso sk_hand_l/r de body.skl: p_fmdl = p_hand + R_hand * p_ask (y en la
    derecha, espejo z en el frame local de la mano). Se aplica el delta de cada
    hueso de dedo en ese frame local, manteniendo los pesos FMDL intactos.
    """
    if mano is None:
        return P, N
    names = [b["name"] for b in bones]
    has_l = any(n.startswith("skh_") and n.endswith("_l") for n in names)
    has_r = any(n.startswith("skh_") and n.endswith("_r") for n in names)
    if has_l == has_r:
        return P, N
    side = "l" if has_l else "r"
    hname = "sk_hand_" + side
    if hname not in skl_idx:
        return P, N
    hp = W21[skl_idx[hname]][:3, 3]
    Rh = W21[skl_idx[hname]][:3, :3]
    M = np.diag([1.0, 1.0, 1.0 if side == "l" else -1.0])
    P = np.asarray(P, dtype=np.float64)
    N = np.asarray(N, dtype=np.float64)
    l = (P - hp) @ Rh                 # (Rh^T (p - hp))^T por filas
    nl = N @ Rh
    out_l = np.zeros_like(l)
    out_n = np.zeros_like(nl)
    for bi, bn in enumerate(names):
        col = Wk[:, bi]
        if not np.any(col > 0):
            continue
        D = mano.get(bn)
        if D is None and side == "r" and bn.endswith("_r"):
            D = mano.get(bn[:-2] + "_l")
        if D is not None:
            Rloc = M @ D[:3, :3] @ M
            tloc = M @ D[:3, 3]
            out_l += (l @ Rloc.T + tloc) * col[:, None]
            out_n += (nl @ Rloc.T) * col[:, None]
        else:
            out_l += l * col[:, None]
            out_n += nl * col[:, None]
    P2 = hp + out_l @ Rh.T
    N2 = out_n @ Rh.T
    ln = np.linalg.norm(N2, axis=1)
    good = ln > 1e-12
    N2[good] /= ln[good, None]
    N2[~good] = 0.0
    return P2, N2


def _ray_cubierto(P_in, V_out, tris_out, y_filt=None):
    """Marca vertices de P_in dentro de la superficie exterior V_out/tris_out.

    Rayo horizontal desde el eje del torso (x=0, z=0.03) hacia cada vertex: si
    el rayo cruza la malla exterior mas alla del vertex, este queda dentro.
    Funciona con secciones horizontales abiertas (p. ej. cola delantera de la
    camisa) y con varias piezas concatenadas.
    """
    out = np.zeros(len(P_in), dtype=bool)
    V0 = V_out[tris_out[:, 0]]
    V1 = V_out[tris_out[:, 1]]
    V2 = V_out[tris_out[:, 2]]
    cx, cz = 0.0, 0.03
    for i, p in enumerate(P_in):
        if y_filt is not None and not y_filt(p):
            continue
        py = p[1]
        y0 = V0[:, 1] - py
        y1 = V1[:, 1] - py
        y2 = V2[:, 1] - py
        edges = [(V0, V1, y0, y1), (V1, V2, y1, y2), (V2, V0, y2, y0)]
        Q1 = np.zeros((len(tris_out), 3))
        Q2 = np.zeros((len(tris_out), 3))
        got1 = np.zeros(len(tris_out), dtype=bool)
        got2 = np.zeros(len(tris_out), dtype=bool)
        for A, B, ya, yb in edges:
            m = (ya > 0) != (yb > 0)
            if not m.any():
                continue
            t = np.where(m, ya / np.where(m, ya - yb, 1.0), 0.0)
            q = A + t[:, None] * (B - A)
            take = m & ~got1
            Q1[take] = q[take]
            got1 |= take
            take = m & ~take & ~got2
            Q2[take] = q[take]
            got2 |= take
        valid = got1 & got2
        if not valid.any():
            continue
        rlen = math.sqrt(p[0] * p[0] + (p[2] - cz) * (p[2] - cz))
        if rlen < 1e-9:
            continue
        dx = p[0] / rlen
        dz = (p[2] - cz) / rlen
        ax = Q1[valid, 0]
        az = Q1[valid, 2]
        ex = Q2[valid, 0] - ax
        ez = Q2[valid, 2] - az
        den = dx * ez - dz * ex
        ok = np.abs(den) > 1e-12
        qx = ax - cx
        qz = az - cz
        t = (qx * ez - qz * ex) / np.where(ok, den, 1.0)
        s = (qx * dz - qz * dx) / np.where(ok, den, 1.0)
        hit = ok & (t > 0) & (s >= -1e-6) & (s <= 1.0 + 1e-6)
        if hit.any() and float(t[hit].max()) > rlen:
            out[i] = True
    return out


def _pesos_t1_de_fmdl(bones, Wk, nv):
    """Convierte pesos FMDL (nv,nbones) a 19 huesos t1 normalizados."""
    WT = np.zeros((nv, 19), dtype=np.float64)
    for bi, b in enumerate(bones):
        col = Wk[:, bi]
        if np.any(col > 0):
            tj = bone_t1(b["name"])
            WT[:, tj] += col
    sums = WT.sum(1)
    zero = sums <= 1e-12
    if np.any(zero):
        raise ValueError("%d vertice(s) sin pesos" % int(zero.sum()))
    WT /= sums[:, None]
    return WT


def _nearest_vertex_idx(P, V):
    idx = np.zeros(len(P), dtype=int)
    for s in range(0, len(P), 64):
        e = min(len(P), s + 64)
        d2 = ((P[s:e, None, :] - V[None, :, :]) ** 2).sum(-1)
        idx[s:e] = np.argmin(d2, axis=1)
    return idx


def _preparar_capas(files, skl_names, skl_map, args):
    """Ajuste de capas de ropa (logica de Cloth FX, sin simulacion runtime):
       - pantalon oculto bajo camisa suelta copia pesos de la camisa (no la atraviesa);
       - camisa encajada oculta dentro del pantalon copia pesos del pantalon.
    Devuelve overrides {(ruta_abs, mesh_idx): (indices, pesos_t1)}.
    """
    if args.sin_ajuste_capas:
        return {}
    garments = {}
    cache = {}
    for f in files:
        base = os.path.basename(f).lower()
        kind = None
        if base.startswith("shirt_out"):
            kind = "shirt_out"
        elif base.startswith("shirt_in"):
            kind = "shirt_in"
        elif base.startswith("pants_") and base not in ("pants_in_sub.fmdl",):
            kind = "pants"
        elif base.startswith("thigh"):
            kind = "thigh"
        if kind is None:
            continue
        try:
            bones, Wk = FMDL.rig(f)
            mats = FMDL.materiales(f)
            ms = FMDL.fmdl_normales(f)
        except Exception:
            continue
        items = []
        for k, (P, U, I, mat, N) in enumerate(ms):
            if P is None or len(P) < 3 or I is None or len(I) < 3:
                continue
            mname = mats[mat] if mat < len(mats) else ""
            if kind == "shirt_out" and not (mname.startswith("uni_shirts") or
                                            mname.startswith("uni_shirt_tight")):
                continue
            if kind == "shirt_in" and not mname.startswith("uni_shirt"):
                continue
            if kind == "pants" and not mname.startswith("uni_pants"):
                continue
            if kind == "thigh" and not mname.startswith(("thigh", "skin")):
                continue
            WT = _pesos_t1_de_fmdl(bones, np.asarray(Wk[k], float), len(P))
            items.append(dict(path=f, k=k, mat=mname, P=np.asarray(P, float),
                              I=np.asarray(I, np.int64), N=np.asarray(N, float),
                              WT=WT))
        if items:
            garments.setdefault(kind, []).append((f, items))
    overrides = {}

    def _outer_surface(groups, exclude_path=None):
        Vs, Ts, Ws = [], [], []
        off = 0
        for f, items in groups:
            if exclude_path and os.path.abspath(f) == os.path.abspath(exclude_path):
                continue
            for it in items:
                Vs.append(it["P"])
                Ws.append(it["WT"])
                Ts.append(it["I"] + off)
                off += len(it["P"])
        if not Vs:
            return None
        return np.concatenate(Vs), np.concatenate(Ts), np.concatenate(Ws)

    def _transfer(inner_groups, outer_surf, y_filt=None):
        if outer_surf is None:
            return
        Vout, Tout, Wout = outer_surf
        for f, items in inner_groups:
            for it in items:
                mask = _ray_cubierto(it["P"], Vout, Tout, y_filt)
                if not mask.any():
                    continue
                idx = np.where(mask)[0]
                near = _nearest_vertex_idx(it["P"][idx], Vout)
                w = Wout[near].copy()
                key = (os.path.abspath(f), it["k"])
                prev = overrides.get(key)
                if prev is None:
                    overrides[key] = (idx, w)
                else:
                    old_idx, old_w = prev
                    all_idx = np.concatenate([old_idx, idx])
                    all_w = np.concatenate([old_w, w])
                    overrides[key] = (all_idx, all_w)

    # 1) camisa suelta (shirt_out) por fuera del pantalon: vertices del
    #    pantalon suelto (pants_out_sub) tapados por la camisa copian los pesos
    #    de la camisa. NO se tocan los del pantalon encajado
    #    (pants_out_inner_sub), que se usa con shirt_in.
    pants_all = garments.get("pants", [])
    pants_out = [(f, items) for f, items in pants_all
                 if "pants_out_inner_sub" not in os.path.basename(f).lower()]
    pants_in = [(f, items) for f, items in pants_all
                if "pants_out_inner_sub" in os.path.basename(f).lower()]
    if "shirt_out" in garments and pants_out:
        outer = _outer_surface(garments["shirt_out"])
        if outer is not None:
            ymin = outer[0][:, 1].min()
            _transfer(pants_out, outer, lambda p: p[1] >= ymin)
    # muslo dentro del pantalon: los vertices tapados copian sus pesos y se
    # mueven con la tela (no la atraviesan al doblar la cadera).
    if "thigh" in garments and pants_all:
        outer = _outer_surface(pants_out if pants_out else pants_all)
        if outer is not None:
            _transfer(garments["thigh"], outer, None)

    # 2) camisa encajada (shirt_in) por dentro del pantalon: vertices de la
    #    camisa tapados por el pantalon encajado (o por el que haya) copian
    #    los pesos del pantalon.
    if "shirt_in" in garments and pants_all:
        outer = _outer_surface(pants_in if pants_in else pants_all)
        if outer is not None:
            ymax = garments["shirt_in"][0][1][0]["P"][:, 1].min() + 0.15
            _transfer(garments["shirt_in"], outer, lambda p: p[1] <= ymax)
    return overrides


def _espejo_lado(path, args):
    """Devuelve 'neg'/'pos' si el FMDL casa --pieza-espejo, o None."""
    for glob, lado in getattr(args, "pieza_espejo", None) or []:
        if fnmatch.fnmatch(os.path.abspath(path), glob) or \
                fnmatch.fnmatch(os.path.basename(path), glob):
            return lado
    return None


def _fuente_skl_pieza(path, args):
    """Devuelve {hueso: matriz global 4x4} del esqueleto --pieza-skl que case, o None."""
    specs = getattr(args, "pieza_skl", None)
    if not specs:
        return None
    for glob, sklpath in specs:
        if glob == "":
            continue
        if fnmatch.fnmatch(os.path.abspath(path), glob) or \
                fnmatch.fnmatch(os.path.basename(path), glob):
            sn, _sp, SW = parse_skl(sklpath)
            return {n: SW[i] for i, n in enumerate(sn)}
    return None


def process_fmdl(path, skl_names, skl_map, T, B, args, mano=None,
                 W21=None, skl_idx=None, overrides=None):
    bones, W = FMDL.rig(path)
    mats = FMDL.materiales(path)
    meshes = FMDL.fmdl_normales(path)
    # indice de hueso local FMDL -> t1 (mano/cara tienen sus propios .skl;
    # sus huesos se colapsan al hueso que los posee, no necesitan body.skl).
    local_t1 = [bone_t1(b["name"]) for b in bones]
    verts, idx, secs = [], [], []
    nsel = 0
    espejo = _espejo_lado(path, args)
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
        copies = [False]
        if espejo is not None:
            xs = np.asarray(P, dtype=np.float64)[:, 0]
            lado = "neg" if xs.max() <= 1e-6 else ("pos" if xs.min() >= -1e-6 else None)
            if lado is None:
                raise ValueError("malla %d cruza x=0: no se puede espejar por lado" % k)
            if lado != espejo:
                continue
            copies = [False, True]
        srcW = _fuente_skl_pieza(path, args)
        if mano is not None and W21 is not None and skl_idx is not None:
            P, N = aplicar_pose_mano(P, N, bones, Wk, mano, W21, skl_idx)
        # pesos por destino t1 (luego se reemplaza un lado por el espejo exacto)
        WT = np.zeros((nv, 19), dtype=np.float64)
        for bi in range(len(bones)):
            col = Wk[:, bi]
            if np.any(col > 0):
                tj = local_t1[bi]
                WT[:, tj] += col
        if overrides:
            ov = overrides.get((os.path.abspath(path), k))
            if ov is not None:
                oi, ow = ov
                oi = np.asarray(oi, dtype=np.int64)
                ok = (oi >= 0) & (oi < nv)
                WT[oi[ok]] = ow[ok]
                if args.verbose:
                    print("  %s [mesh %d]: %d vertices ajustados por capas" %
                          (os.path.basename(path), k, int(ok.sum())))
        swap_t1 = {2: 3, 3: 2, 4: 5, 5: 4, 7: 8, 8: 7, 9: 10, 10: 9,
                   12: 13, 13: 12, 14: 15, 15: 14, 17: 18, 18: 17}
        for mirror in copies:
            Pc = np.asarray(P, dtype=np.float64).copy()
            Nc = np.asarray(N, dtype=np.float64).copy()
            Uc = np.asarray(U, dtype=np.float64).copy()
            WTc = WT.copy()
            if mirror:
                Pc[:, 0] *= -1.0
                Nc[:, 0] *= -1.0
                Uc[:, 0] = 1.0 - Uc[:, 0]
                for ja, jb in swap_t1.items():
                    if ja < jb:
                        WTc[:, [ja, jb]] = WTc[:, [jb, ja]]
            sums = WTc.sum(1)
            zero = sums <= 1e-12
            if np.any(zero):
                raise ValueError("malla %d: %d vertice(s) sin pesos" % (k, int(zero.sum())))
            WTc /= sums[:, None]
            order = np.argsort(-WTc, axis=1)[:, :4]
            topw = np.take_along_axis(WTc, order, axis=1)
            topw /= topw.sum(1, keepdims=True)
            w8 = np.rint(topw * 128.0).astype(np.int32)
            w8[np.arange(nv), w8.argmax(1)] += 128 - w8.sum(1)
            # transformar posiciones y normales: reflejo z + escala por eje + giro minimo
            if args.original:
                Pout = Pc.copy()
                Nout = Nc.copy()
            elif srcW is not None:
                Pout = np.zeros((nv, 3), dtype=np.float64)
                Nout = np.zeros((nv, 3), dtype=np.float64)
                for bi, b in enumerate(bones):
                    col = Wk[:, bi]
                    if not np.any(col > 0):
                        continue
                    nm = b["name"]
                    if nm not in srcW or nm not in skl_idx:
                        raise ValueError("hueso %s de %s sin esqueleto fuente/body" %
                                         (nm, os.path.basename(path)))
                    # Solo traslado: la pieza ya viene apoyada en su esqueleto; los
                    # ejes de body.skl (pose A) la inclinaban de lado.
                    # Botin: pie y dedo usan el traslado del pie, para no doblarlo
                    # (body.skl separa el dedo 8,5 mm de lado respecto a boots.skl).
                    ref = "sk_foot_" + nm[-1] if nm.startswith("dsk_toe_") else nm
                    Mrel = np.eye(4)
                    Mrel[:3, 3] = W21[skl_idx[ref]][:3, 3] - srcW[ref][:3, 3]
                    pb = Pc @ Mrel[:3, :3].T + Mrel[:3, 3]
                    nb = Nc @ Mrel[:3, :3].T
                    tj = local_t1[bi]
                    tp = apply_bone(T[tj], pb @ B.T)
                    tn = apply_bone_nrm(T[tj], nb @ B.T)
                    Pout += tp * col[:, None]
                    Nout += tn * col[:, None]
            else:
                Pref = Pc @ B.T
                Nref = Nc @ B.T
                Pout = np.zeros((nv, 3), dtype=np.float64)
                Nout = np.zeros((nv, 3), dtype=np.float64)
                for tj in range(19):
                    wt = WTc[:, tj]
                    if not np.any(wt > 0):
                        continue
                    tp = apply_bone(T[tj], Pref)
                    tn = apply_bone_nrm(T[tj], Nref)
                    Pout += tp * wt[:, None]
                    Nout += tn * wt[:, None]
            if args.reposo_original and not args.original and srcW is None and mname.startswith("uni_"):
                Pout, Nout = reposo_original(T, Pc @ B.T, Nc @ B.T, order,
                                             w8 / 128.0, Pout, Nout)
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
                              (float(Uc[v, 0]), float(Uc[v, 1])),
                              (255, 255, 255, 255), js, ws))
            tris = np.asarray(I, dtype=np.int64)
            if not args.no_reverse and not args.original and not mirror:
                tris = tris[:, [0, 2, 1]]
            first = len(idx)
            idx.extend((tris.reshape(-1) + voff).astype(int).tolist())
            node, cat = accessory_slot(path, args.node, args.cat)
            for spec in args.pieza_nodo:
                parts = spec.rsplit(":", 3)
                if len(parts) == 4 and mname == parts[1]:
                    gpat = parts[0]
                    if (fnmatch.fnmatch(os.path.abspath(path), gpat) or
                            fnmatch.fnmatch(os.path.basename(path), gpat)):
                        node, cat = int(parts[2], 0), int(parts[3], 0)
                        break
            else:
                for spec in args.mat_nodo:
                    if spec.rsplit(":", 2)[0] == mname:
                        node, cat = spec.rsplit(":", 2)[1:]
                        node, cat = int(node, 0), int(cat, 0)
                        break
            sleeve = SLEEVE_SLOTS.get(os.path.basename(path).lower())
            if sleeve:
                del idx[first:]
                cx = Pout[tris, 0].mean(axis=1)
                for cats, lado in zip(sleeve, (tris[cx > 0], tris[cx < 0])):
                    for c in cats:
                        if len(lado):
                            f0 = len(idx)
                            idx.extend((lado.reshape(-1) + voff).astype(int).tolist())
                            secs.append(dict(node=0x68, cat=c, mat=mat,
                                             first_index=f0, index_count=len(idx) - f0))
            else:
                secs.append(dict(node=node, cat=cat, mat=mat,
                                 first_index=first, index_count=len(idx) - first))
            nsel += 1
            if args.verbose:
                print("  %s [mesh %d%s] %d v / %d tri / mat %s" %
                      (os.path.basename(path), k, ", espejo x" if mirror else "",
                       nv, len(tris), mname))
    return verts, idx, secs, mats, nsel


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("fmdl", nargs="*", help="FMDL(s) o carpeta(s) de entrada")
    ap.add_argument("--skl", required=True, help="body.skl por defecto de PES 2021")
    src_sk = ap.add_mutually_exclusive_group(required=True)
    src_sk.add_argument("--iso", help="ISO de PES 6 PSP: esqueleto nativo (sin plantilla)")
    src_sk.add_argument("--template", help="P6M de cuerpo PES 6 PC (t1)")
    ap.add_argument("-o", "--salida", default="tmp/body_pes2021_default.p6m")
    ap.add_argument("--node", type=lambda s: int(s, 0), default=0x65)
    ap.add_argument("--cat", type=lambda s: int(s, 0), default=0)
    ap.add_argument("--mat-nodo", action="append", default=[],
                    help="MATERIAL:NODO:CAT asigna node/cat P6M a las secciones de "
                         "ese material exacto (repetible; para categorias PES 6)")
    ap.add_argument("--pieza-nodo", action="append", default=[],
                    help="GLOB:MATERIAL:NODO:CAT como --mat-nodo pero solo en los "
                         "FMDL cuyo ruta o nombre case GLOB (repetible; tiene prioridad)")
    ap.add_argument("--pieza-skl", dest="pieza_skl_raw", action="append", default=[],
                    help="GLOB:SKL: los FMDL que casen GLOB tienen sus vertices en el "
                         "espacio de reposo de SKL (p. ej. boots.skl) y se reasignan a "
                         "body.skl por hueso antes del retarget (repetible)")
    ap.add_argument("--pieza-espejo", action="append", default=[],
                    help="GLOB:neg|pos: usa solo la mitad del FMDL indicada y la "
                         "duplica reflejada en x (u->1-u, huesos laterales y winding "
                         "exactos) para sustituir la otra mitad (p. ej. manga larga "
                         "con un lado mas corto que deja la mano separada)")
    ap.add_argument("--sin-cuello", action="store_true",
                    help="camisa sin cuello: omite la malla/material uni_collar del shirt_out")
    ap.add_argument("--skip-material", action="append", default=[])
    ap.add_argument("--skip-material-exact", action="append", default=[],
                    help="omite mallas cuyo material sea exactamente este nombre")
    ap.add_argument("--skip-material-pieza", action="append", default=[],
                    help="GLOB:MAT omite el material exacto MAT solo en FMDL que case GLOB "
                         "(repetible)")
    ap.add_argument("--no-reverse", action="store_true",
                    help="no invertir winding (por defecto se invierte por el reflejo z)")
    ap.add_argument("--reposo-original", action="store_true",
                    help="hombro y manga con la forma original cuando el brazo "
                         "esta en el angulo de la malla PES 2021")
    ap.add_argument("--original", action="store_true",
                    help="previa sin retarget: guarda la geometria PES 2021 tal cual "
                         "(coordenadas/orientacion originales, sin SKEL ni pesos)")
    ap.add_argument("--retarget-huesos", action="store_true",
                    help="aplica el retarget por hueso (giro minimo A->T y escala axial) "
                         "en vez de la transformacion global exacta por defecto; el "
                         "retarget por hueso deforma la silueta original (solo para "
                         "pruebas de animacion A-pose->T-pose)")
    ap.add_argument("--copiar-boots", action="store_true",
                    help="anadir las secciones de botas (nodo 0x70) del P6M PC de plantilla, "
                         "porque PES 2021 no trae malla de botas en common_package")
    ap.add_argument("--manos-ask", default=None,
                    help="hand_anim_skel.ask (PES 2021) para hornear la pose de dedos")
    ap.add_argument("--manos-frig", default=None,
                    help="pes_human_hand_141203.frig")
    ap.add_argument("--manos-clip", default=None,
                    help="clip .gani de mano (p. ej. normal.gani)")
    ap.add_argument("--manos-frame", type=int, default=0,
                    help="fotograma del clip de mano (por defecto 0)")
    ap.add_argument("--pieza-textura", action="append", default=[], type=lambda s: s.split(":", 1),
                    metavar="GLOB:PNG", help="textura propia de la pieza (p. ej. boots.fmdl:botin.png)")
    ap.add_argument("--formas-mano", default=None, metavar="C0,...,C8",
                    help="clip .gani de cada una de las 9 formas de mano (se guardan como morphs)")
    ap.add_argument("--formas-guante", default=None, metavar="C0,...,C8",
                    help="igual para glove_r/l.fmdl")
    ap.add_argument("--manos-juego", action="store_true",
                    help="brazo y antebrazo al largo PSP y marca [manos-juego]: el runtime "
                         "usa las manos deformables animadas del juego")
    ap.add_argument("--sin-ajuste-capas", action="store_true",
                    help="no transferir pesos entre camisa y pantalon segun capas")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    a = ap.parse_args(argv)
    for spec in a.mat_nodo:
        parts = spec.rsplit(":", 2)
        if len(parts) != 3:
            ap.error("--mat-nodo espera MATERIAL:NODO:CAT: %r" % spec)
        try:
            int(parts[1], 0); int(parts[2], 0)
        except ValueError:
            ap.error("--mat-nodo con nodo/cat no numericos: %r" % spec)
    for spec in a.pieza_nodo:
        parts = spec.rsplit(":", 3)
        if len(parts) != 4:
            ap.error("--pieza-nodo espera GLOB:MATERIAL:NODO:CAT: %r" % spec)
        try:
            int(parts[2], 0); int(parts[3], 0)
        except ValueError:
            ap.error("--pieza-nodo con nodo/cat no numericos: %r" % spec)
    _esp = []
    for spec in a.pieza_espejo:
        if ":" not in spec:
            ap.error("--pieza-espejo espera GLOB:neg|pos: %r" % spec)
        glob, lado = spec.rsplit(":", 1)
        if lado not in ("neg", "pos"):
            ap.error("--pieza-espejo: lado debe ser neg o pos: %r" % spec)
        _esp.append((glob, lado))
    a.pieza_espejo = _esp
    a.pieza_skl = []
    try:
        skl_names, _skl_parents, W21 = parse_skl(a.skl)
        skl_map = bone_map(skl_names)
        if a.copiar_boots and not a.template:
            ap.error("--copiar-boots necesita --template")
        tbones, G6 = psp_bones(a.iso) if a.iso else template_bones(a.template)
        T, s0, sx, B = build_transforms(skl_names, W21, skl_map, tbones, G6,
                                        forma_global=not a.retarget_huesos,
                                        brazo_psp=a.manos_juego)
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
    for spec in a.pieza_skl_raw:
        if ":" not in spec:
            ap.error("--pieza-skl espera GLOB:SKL: %r" % spec)
        glob, sklpath = spec.rsplit(":", 1)
        if not os.path.isfile(sklpath):
            ap.error("--pieza-skl: no existe el esqueleto %s" % sklpath)
        a.pieza_skl.append((glob, sklpath))
    try:
        mano = _cargar_pose_mano(a)
    except (ValueError, OSError) as ex:
        ap.error(str(ex))
    skl_idx = {n: i for i, n in enumerate(skl_names)}
    overrides = {} if a.original else _preparar_capas(files, skl_names, skl_map, a)

    allv, alli, alls, allm, allt, allmo = [], [], [], [], [], []
    formas, brazo = {}, []
    for pref, lista in (("hand_", a.formas_mano), ("glove_", a.formas_guante)):
        if not lista:
            continue
        clips = lista.split(",")
        if len(clips) != 9 or not a.manos_clip:
            ap.error("--formas-*: 9 clips separados por coma, junto con --manos-ask/frig/clip")
        carpeta, poses = os.path.dirname(a.manos_clip), []
        for c in clips:
            a2 = argparse.Namespace(**vars(a))
            a2.manos_clip = os.path.join(carpeta, c + ".gani")
            poses.append(_cargar_pose_mano(a2))
        formas[pref] = poses
    mat_global = {}
    tex_de = {}
    for glob, png in a.pieza_textura or []:
        from PIL import Image
        im = Image.open(png).convert("RGBA")
        tex_de[glob] = len(allt)
        allt.append(dict(w=im.width, h=im.height, rgba=im.tobytes()))
    for f in files:
        try:
            if a.list:
                ms = FMDL.fmdl_normales(f)
                mats = FMDL.materiales(f)
                print("%s: %s" % (f, [(len(P), len(I) // 3) for P, U, I, m, N in ms]))
                continue
            nombre = os.path.basename(f).lower()
            poses = next((p for pref, p in formas.items() if nombre.startswith(pref)), None)
            v, ix, s, mats, ns = process_fmdl(
                f, skl_names, skl_map, T, B, a, mano=poses[0] if poses else mano, W21=W21,
                skl_idx=skl_idx, overrides=overrides)
            # 9 formas (las de la entrada 5451): forma 0 es la base, el resto van como delta
            for k, pose in enumerate(poses or ()):
                vk = process_fmdl(f, skl_names, skl_map, T, B, a, mano=pose, W21=W21,
                                  skl_idx=skl_idx, overrides=overrides)[0]
                if len(vk) != len(v):
                    raise ValueError("la forma %d cambia el numero de vertices" % k)
                allmo.append(dict(name="%s_%d" % (nombre[:-5], k), count=len(v),
                                  flags=P6M.MORPH_POS | P6M.MORPH_NRM,
                                  vidx=[len(allv) + i for i in range(len(v))],
                                  dv=[q[0][c] - p[0][c] for p, q in zip(v, vk) for c in range(3)],
                                  dnv=[q[1][c] - p[1][c] for p, q in zip(v, vk) for c in range(3)]))
        except Exception as ex:
            raise SystemExit("%s: %s" % (f, ex))
        off = len(allv)
        prev_i = len(alli)
        allv.extend(v)
        alli.extend(x + off for x in ix)
        for sc in s:
            name = mats[sc["mat"]] if sc["mat"] < len(mats) else "mat%d" % sc["mat"]
            tex = next((t for g, t in tex_de.items()
                        if fnmatch.fnmatch(os.path.basename(f), g)), -1)
            if (name, tex) not in mat_global:
                mat_global[name, tex] = len(allm)
                allm.append(P6M.mat_default(name=name[:31]))
                allm[-1]["tex"] = tex
            sc = dict(sc)
            sc["mat"] = mat_global[name, tex]
            sc["first_index"] += prev_i
            alls.append(sc)
            if nombre == "arm.fmdl":
                brazo.append(sc)
    munecas = not a.retarget_huesos and not a.original and not a.manos_juego
    if munecas:          # hueso de la mano en la muneca de la malla (ver WRIST_TAG en p6mbody.c)
        for j, ante in ((17, 14), (18, 15)):
            G = G6[j].copy()
            G[:3, 3] = T[j]["p"]
            L = np.linalg.inv(G6[ante]) @ G
            tbones[j] = dict(tbones[j], t=tuple(float(x) for x in L[:3, 3]),
                             inv_bind=tuple(float(x) for x in np.linalg.inv(G).T.flatten()))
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
    if brazo and any(os.path.basename(f).lower() == "sleeve_long_001.fmdl" for f in files):
        alli, alls = repartir_brazo(allv, alli, alls, allm, brazo)
    if a.manos_juego:
        tbones = list(tbones)
        allv = giro_antebrazo(allv, tbones)
    modo = "retarget por hueso A->T" if a.retarget_huesos else "forma global exacta"
    model = dict(vertices=allv, indices=alli, sections=alls,
                 materials=allm, textures=allt, bones=tbones, morphs=allmo,
                 profile=P6M.PROFILE_FULL,
                 source=((("[muneca-malla] " if munecas else "") + ("[manos-juego] " if a.manos_juego and not allmo else "") + "PES 2021 default FMDL (%d piece(s)) -> P6M; base %s; "
                          "body.skl %s" % (len(files), "PES 6 PSP ISO" if a.iso else "PES 6 PC template", modo))[:127]))
    os.makedirs(os.path.dirname(os.path.abspath(a.salida)) or ".", exist_ok=True)
    blob = P6M.write_p6m(a.salida, model)
    chk = P6M.read_p6m(blob)
    if len(chk["vertices"]) != len(allv) or len(chk["indices"]) != len(alli):
        raise SystemExit("relectura P6M inconsistente")
    print("%s: %d pieza(s), %d v / %d tri / %d secciones / %d material(es) / %d B "
          "(s0=%.4f, template=%s)" % (a.salida, len(files), len(allv), len(alli) // 3,
                                      len(alls), len(allm), len(blob), s0, a.iso or a.template))
    return 0


if __name__ == "__main__":
    sys.exit(main())
