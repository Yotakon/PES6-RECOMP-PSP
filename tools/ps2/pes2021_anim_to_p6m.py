#!/usr/bin/env python3
"""Adapta un clip de animacion PES 2021 (JSON de pes-gani, dt13) al P6M de un
cuerpo convertido (bodies_p6m_pes2021.py) y escribe el bloque ANIM.

Uso:
  pes2021_anim_to_p6m.py CUERPO.p6m CLIP.json SALIDA.p6m --skl body.skl
      --template BODY_PC.p6m [--ask body_anim_skel.ask]
      [--render-ask body_render_skel.ask] [--name NOMBRE]

  CUERPO.p6m     P6M del cuerpo con SKEL t1_00..t1_18 (salida del conversor)
  CLIP.json      clip exportado por pes-gani
  --skl          body.skl de PES 2021 (pivotes y frames de bind A-pose)
  --template     P6M de cuerpo PES 6 PC usado en la conversion (W6 y T)
  --ask          body_anim_skel.ask (reposo T-pose de los canales; por
                 defecto se busca junto a --skl)
  --render-ask   body_render_skel.ask (frames globales T-pose de cada hueso;
                 por defecto junto a --ask)
  --name         nombre del clip en P6M (por defecto el del JSON)

Datos exactos del rig PES 2021 (verificado con dt13_all.cpk):
  - Los canales .gani son rotaciones locales sobre body_anim_skel.ask, cuyo
    reposo son rotaciones identidad y traslaciones pos en T-pose.
  - body_render_skel.ask da la orientacion global T-pose B_T de cada hueso
    (los quats de ese .ask son la base de render/skinning, no rotaciones
    locales).
  - La malla FMDL esta en bind A-pose (body.skl, frames globales B_A). El
    motor la lleva a la pose animada con S_j = [D_j B_T | t_anim] * inv(W_A),
    donde D_j es la rotacion mundial de la animacion.
  - El conversor bodies_p6m_pes2021.py aplica a la malla A-pose el retarget
    por hueso F_j = R_j * B (B = diag(1,1,-1), R_j giro minimo de la
    direccion del hueso A-pose al pivote P6). Para reproducir la animacion
    sobre la malla ya convertida se usa:
        Q_j = F_j * (B_T_j * B_A_j^T)^T = R_j * B * B_A_j * B_T_j^T
        K_j = Q_j * D_j * Q_j^T
        M6_j = [K_j * W6_j_R | W6_j_t]
    y se escriben las rotaciones locales q_j = rot(inv(M6_padre) * M6_j)
    (cuaterniones, path=1) para todos los huesos t1_00..t1_18. En D_j=I
    (reposo de los canales) la malla queda en el reposo P6 sin deformarse.
  - La traslacion de raiz (path=0) lleva el desplazamiento del pivote
    sk_belly (t1_00) por la parte lineal exacta de T_0 (reflejo, escala
    axial/transversal y R_0).
"""
import argparse
import json
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "p6m")))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "cara")))
import p6m_lib as P6M          # noqa: E402
import bodies_p6m_pes2021 as B  # noqa: E402


def read_ask(path):
    """body_*_skel.ask -> [{name, parent, pos[3], rot[4] (xyzw)}] en orden."""
    d = open(path, "rb").read()
    if len(d) < 8:
        raise ValueError("%s: ASK demasiado corto" % path)
    ver, count = np.frombuffer(d[:8], dtype="<i4", count=2)
    if ver != 1 or count <= 0 or 8 + count * 44 > len(d):
        raise ValueError("%s: ASK cabecera inesperada (%d, %d)" % (path, ver, count))
    bones = []
    p = 8
    for _ in range(count):
        name_off, parent = np.frombuffer(d[p + 4:p + 12], dtype="<i4", count=2)
        px, py, pz, _pw = np.frombuffer(d[p + 12:p + 28], dtype="<f4", count=4)
        rx, ry, rz, rw = np.frombuffer(d[p + 28:p + 44], dtype="<f4", count=4)
        s = p + 4 + int(name_off)
        if s < 0 or s >= len(d):
            raise ValueError("%s: offset de nombre %d fuera de rango" % (path, s))
        e = d.index(b"\0", s)
        bones.append(dict(name=d[s:e].decode("ascii", "replace"),
                          parent=int(parent),
                          pos=np.array([px, py, pz], float),
                          rot=np.array([rx, ry, rz, rw], float)))
        p += 44
    return bones


def q_to_mat(q):
    x, y, z, w = [float(v) for v in q]
    n = math.sqrt(x*x + y*y + z*z + w*w)
    if n < 1e-12:
        return np.eye(3)
    x, y, z, w = x/n, y/n, z/n, w/n
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                     [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                     [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])


def mat_to_quat(R):
    tr = float(R[0, 0] + R[1, 1] + R[2, 2])
    if tr > 0:
        s = math.sqrt(tr + 1.0) * 2
        w = 0.25 * s
        x = (R[2, 1] - R[1, 2]) / s
        y = (R[0, 2] - R[2, 0]) / s
        z = (R[1, 0] - R[0, 1]) / s
    elif R[0, 0] > R[1, 1] and R[0, 0] > R[2, 2]:
        s = math.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2]) * 2
        w = (R[2, 1] - R[1, 2]) / s
        x = 0.25 * s
        y = (R[0, 1] + R[1, 0]) / s
        z = (R[0, 2] + R[2, 0]) / s
    elif R[1, 1] > R[2, 2]:
        s = math.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2]) * 2
        w = (R[0, 2] - R[2, 0]) / s
        x = (R[0, 1] + R[1, 0]) / s
        y = 0.25 * s
        z = (R[1, 2] + R[2, 1]) / s
    else:
        s = math.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1]) * 2
        w = (R[1, 0] - R[0, 1]) / s
        x = (R[0, 2] + R[2, 0]) / s
        y = (R[1, 2] + R[2, 1]) / s
        z = 0.25 * s
    q = np.array([x, y, z, w], float)
    q /= np.linalg.norm(q)
    return q


def _sample(keys, f, rotation=False):
    if not keys:
        return None
    if f <= keys[0][0]:
        v = list(keys[0][1:])
    elif f >= keys[-1][0]:
        v = list(keys[-1][1:])
    else:
        v = None
        for a, b in zip(keys, keys[1:]):
            if a[0] <= f <= b[0]:
                t = (f - a[0]) / float(max(1, b[0] - a[0]))
                v = [x + (y - x) * t for x, y in zip(a[1:], b[1:])]
                break
        if v is None:
            v = list(keys[-1][1:])
    if rotation:
        n = math.sqrt(sum(x*x for x in v))
        if n > 0:
            v = [x / n for x in v]
    return np.array(v, float)


def main(argv=None):
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cuerpo", help="P6M del cuerpo convertido (t1_00..t1_18)")
    ap.add_argument("clip", help="JSON exportado por pes-gani")
    ap.add_argument("salida", help="P6M de salida con ANIM")
    ap.add_argument("--skl", required=True, help="body.skl de PES 2021")
    ap.add_argument("--template", required=True, help="P6M de cuerpo PES 6 PC")
    ap.add_argument("--ask", default=None, help="body_anim_skel.ask")
    ap.add_argument("--render-ask", default=None, help="body_render_skel.ask")
    ap.add_argument("--name", default=None)
    a = ap.parse_args(argv)

    skl_names, _skl_parents, W21 = B.parse_skl(a.skl)
    skl_idx = {n: i for i, n in enumerate(skl_names)}
    tbones, G6 = B.template_bones(a.template)
    T, s0, _sx, Bm = B.build_transforms(skl_names, W21, None, tbones, G6)

    if a.ask:
        ask_path = a.ask
    else:
        cand = os.path.join(os.path.dirname(os.path.abspath(a.skl)),
                            "body_anim_skel.ask")
        if not os.path.exists(cand):
            ap.error("indica --ask (body_anim_skel.ask); no esta en %s" % cand)
        ask_path = cand
    render_path = a.render_ask or os.path.join(os.path.dirname(ask_path),
                                               "body_render_skel.ask")
    if not os.path.exists(ask_path):
        ap.error("no existe --ask: %s" % ask_path)
    if not os.path.exists(render_path):
        ap.error("no existe --render-ask: %s" % render_path)
    try:
        ask = read_ask(ask_path)
        render = {b["name"]: b for b in read_ask(render_path)}
    except (ValueError, OSError) as ex:
        ap.error(str(ex))
    for i, b in enumerate(ask):
        if b["parent"] >= i:
            ap.error("ask %s: padre %d no es anterior (%d)" %
                     (b["name"], b["parent"], i))
    ask_idx = {b["name"]: i for i, b in enumerate(ask)}

    # reposo T-pose de los canales: rotaciones identidad, traslaciones pos
    rest_ask = []
    for i, b in enumerate(ask):
        L = np.eye(4)
        L[:3, 3] = b["pos"]
        p = b["parent"]
        rest_ask.append(L if p < 0 else rest_ask[p] @ L)

    src_of = {v: k for k, v in B.PRIMARY.items()}
    src_ask = {}
    for j in range(19):
        nm = src_of[j]
        if nm not in ask_idx:
            ap.error("hueso fuente %s no esta en %s" % (nm, ask_path))
        src_ask[j] = ask_idx[nm]

    # Q_j = F_j * (B_T * B_A^T)^T, F_j = R_j * B (parte ortogonal del
    # retarget de la malla A-pose a P6); ver docstring.
    BT = {}
    for j in range(19):
        nm = src_of[j]
        if nm not in render:
            ap.error("hueso %s no esta en %s" % (nm, render_path))
        if nm not in skl_idx:
            ap.error("hueso %s no esta en %s" % (nm, a.skl))
        BT[j] = q_to_mat(render[nm]["rot"])
    Qmap = {}
    for j in range(19):
        nm = src_of[j]
        BA = W21[skl_idx[nm]][:3, :3]
        F = T[j]["R"] @ Bm
        Qmap[j] = F @ BA @ BT[j].T

    model = P6M.read_p6m(open(a.cuerpo, "rb").read())
    bones = model.get("bones", [])
    if len(bones) < 19:
        ap.error("%s: sin SKEL de 19 huesos t1_00..t1_18" % a.cuerpo)
    for j in range(19):
        if bones[j].get("name") != "t1_%02d" % j:
            ap.error("%s: hueso %d es %r, esperaba t1_%02d" %
                     (a.cuerpo, j, bones[j].get("name"), j))
    W6 = []
    for b in bones:
        ib = np.array(b["inv_bind"], float).reshape(4, 4).T
        W6.append(np.linalg.inv(ib))
    parents = [int(b["parent"]) for b in bones]

    clip = json.load(open(a.clip))
    frames = int(clip["frames"])
    fps = float(clip.get("fps", 30.0))
    if frames <= 0 or fps <= 0:
        ap.error("clip sin fotogramas/fps validos")
    rootq = clip.get("root", {}).get("rot", [])
    rootp = clip.get("root", {}).get("pos", [])
    tracks = clip.get("tracks", {})

    def src_pose(frame):
        glob = [None] * len(ask)
        qr = _sample(rootq, frame, True)
        pr = _sample(rootp, frame, False)
        Mroot = np.eye(4)
        if qr is not None:
            Mroot[:3, :3] = q_to_mat(qr)
        if pr is not None:
            Mroot[:3, 3] = pr
        for i, b in enumerate(ask):
            tr = tracks.get(b["name"], {})
            qa = _sample(tr.get("rot"), frame, True)
            Ranim = q_to_mat(qa) if qa is not None else np.eye(3)
            L = np.eye(4)
            L[:3, :3] = Ranim
            L[:3, 3] = b["pos"]
            if tr.get("pos"):
                pp = _sample(tr["pos"], frame, False)
                if pp is not None:
                    L[:3, 3] += pp
            p = b["parent"]
            G = L if p < 0 else glob[p] @ L
            glob[i] = G
        return [Mroot @ g for g in glob]

    root_src = src_ask[0]           # sk_belly
    root_rest_pos = rest_ask[root_src][:3, 3]
    root_t0 = np.array(bones[0].get("t", (0, 0, 0)), float)
    T0 = T[0]

    rot_keys = {j: [] for j in range(len(bones))}
    root_pos_keys = []
    prev_q = {}
    for f in range(frames + 1):
        P21 = src_pose(f)
        M6r = []
        for j in range(len(bones)):
            sa = src_ask[j]
            D21 = P21[sa] @ np.linalg.inv(rest_ask[sa])
            Q = Qmap[j]
            K = Q @ D21[:3, :3] @ Q.T
            M6r.append(K @ W6[j][:3, :3])
        # raiz: desplazamiento con la parte lineal exacta de T_0
        d0 = P21[root_src][:3, 3] - root_rest_pos
        pref = Bm @ d0
        ax = float(np.dot(pref, T0["u"]))
        perp = pref - ax * T0["u"]
        d0_p6 = T0["R"] @ (perp * T0["s0"] + T0["u"] * (ax * T0["sx"]))
        rpos = root_t0 + d0_p6
        for j in range(len(bones)):
            p = parents[j]
            if p < 0 or p >= len(bones):
                Lr = M6r[j]
            else:
                Lr = M6r[p].T @ M6r[j]
            q = mat_to_quat(Lr)
            if j in prev_q and float(np.dot(prev_q[j], q)) < 0:
                q = -q
            prev_q[j] = q
            rot_keys[j].append([float(f) / fps] + [float(x) for x in q])
            if j == 0:
                root_pos_keys.append([float(f) / fps] + [float(x) for x in rpos])

    chans = []
    for j in range(len(bones)):
        keys = rot_keys[j]
        chans.append(dict(bone=j, path=1, nkeys=len(keys),
                          times=[k[0] for k in keys],
                          vals=[v for k in keys for v in k[1:5]]))
    if any(np.linalg.norm(np.array(k[1:4]) - root_t0) > 1e-5
           for k in root_pos_keys):
        vals4 = []
        for k in root_pos_keys:
            vals4.extend([k[1], k[2], k[3], 0.0])
        chans.append(dict(bone=0, path=0, nkeys=len(root_pos_keys),
                          times=[k[0] for k in root_pos_keys], vals=vals4))
    name = (a.name or clip.get("name", "clip"))[:31]
    anim = dict(name=name, duration=frames / fps, fps=fps, channels=chans)
    model["anims"] = list(model.get("anims", [])) + [anim]
    model["source"] = (str(model.get("source", "")) + " + anim " + name)[:127]
    blob = P6M.write_p6m(a.salida, model)
    chk = P6M.read_p6m(blob)
    if len(chk["anims"]) != len(model["anims"]):
        raise SystemExit("relectura ANIM inconsistente")
    print("%s: ANIM %s (%d frames @ %.0f fps, %d canales) -> %s (%d B)" % (
        a.salida, name, frames, fps, len(chans), a.salida, len(blob)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
