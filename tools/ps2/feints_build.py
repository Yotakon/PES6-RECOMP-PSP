#!/usr/bin/env python3
"""Reconstruye las 14 fintas del port desde datos de PES 2021 (gani + anim_infos).

Genera, para cada finta, en --out:
  <clip>.mot    PES 6 PS2 tipo 2, claves densas a 30 Hz (164 B), esqueleto t1_00..t1_18.
  <clip>.mot.root  Tabla de raiz (frame 60 Hz, avance, lateral) en unidades de .root (419.515453/m).
  <clip>.mot.ball  Claves de balon en el formato del runtime.
  <clip>.mot.hit   hit_data de PES 2021 convertido al marco local P6M del hueso
                   t1_12/13 (o_local = M6^T @ diag(1,1,-1) @ D21 @ B_T @ desde_hueso).
  <clip>.mot.foot  Tobillo de apoyo relativo a la raiz (solo pitch=0, cada 2 cuadros 60 Hz).

Convenciones exactas (docs/95 §21, formulas de PES2021.exe con Ghidra):
  - gani (tools/ps2/pes2021_gani.py): rotacion /(2^bits-1); traslacion half/128.
  - retarget P6M de tools/ps2/pes2021_anim_to_p6m.py (Q_j, W6, T0; s0=419.515453).
  - .mot: raiz con reflexion Y en el cuaternion y Y de posicion negada; hijos sin reflexion;
    la raiz horizontal NO va en .mot (va en .mot.root); la vertical y el balanceo de cadera si.
  - Las claves se guardan a 30 Hz (el .mot nativo de PES 6 son 30 claves/s).
  - Pista raiz: tools/ps2/mot_root_fix.py calcula un offset vertical uniforme por clip
    (Y_final(t)=Y_new(t)+y_ref_target-y_ref_new, con y_ref_new = punto mas bajo de las
    botas en cuadros de apoyo y y_ref_target = floor_y del P6M) y trata X/Z por modo
    explicito en tools/data/fintas_root_modes.json (locked_zero para las fintas, porque
    el desplazamiento horizontal lo manda .root/capsula). Conserva caidas, barridas y
    lanzamientos; el .hit compensa en vertical el offset para mantener la altura del
    balon en el toque. Se escribe rootfix_report.{json,csv} con la validacion por clip.

Uso:
  feints_build.py --dt13 DIR_DT13 --skl body.skl --body body0996.p6m --out DIR
                  [--root-modes tools/data/fintas_root_modes.json]
Donde DIR_DT13 es la extraccion de dt13_all.cpk (common/anime/FoxAnim/Body y
common/anime/Mbinfo/json/anim_infos.json).
"""
import argparse
import glob
import json
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "tools", "p6m"))
sys.path.insert(0, os.path.join(ROOT, "tools", "ps2"))
sys.path.insert(0, os.path.join(ROOT, "tools", "cara"))

import numpy as np  # noqa: E402
import p6m_lib as P6M  # noqa: E402
import bodies_p6m_pes2021 as B  # noqa: E402
import pes2021_gani as G  # noqa: E402
import fintas_skill as FS  # noqa: E402
import mot_root_fix as RF  # noqa: E402

S0 = 419.515453
ROOT_PER_M = 419.515453
MOT_HEADER = bytes.fromhex("1a00000552162a020000001c0000000000000000000000001c000000")

# id -> (clip PES 2021, pitch, altura trampa override en m o None)
MOVES = {
    "arcoiris": ("feintrun_heellift_3_3_000", 0, None),
    "doble_toque": ("feintrun_doubletouch_3_3_000_y0_in_in_ver21", 1, None),
    "doble_toque_basico": ("feint_doubletouch_0_3_000", 1, None),
    "doble_toque_parado": ("feint_doubletouch_0_3_000_y0_in_in_ver21", 1, None),
    "doble_toque_salto": ("feint_doubletouch_0_3_000_sole", 1, None),
    "doble_toque_salto_trote": ("feintrun_doubletouch_3_3_000_sole", 1, None),
    "arcoiris_parado": ("feint_heellift_0_3_000", 0, None),
    "arcoiris_flick": ("feint_rainbowflick_0_3_000_y0_ver20", 0, None),
    "arcoiris_atras": ("feint_sombreroflick_meialua_0_3_180_y0_instep_ver23", 0, None),
    "tunel_parado": ("feint_nutmeg_0_4_000", 1, None),
    "tunel_trote": ("feintrun_nutmeg_3_4_000", 1, None),
    "control_pie": ("feint_trap_lift_0_0_000_sidemid_y0_toe_ver13", 1, None),
    "control_rodilla": ("feint_trap_lift_0_0_000_y4_thigh_ver12", 1, 0.83),
    "sombrero_recibido": ("feint_chapeau_meialua_0_3_180_sidenear_y4_out_ver12", 1, 1.01),
}


def qmat(q):
    x, y, z, w = [float(v) for v in q]
    n = math.sqrt(x * x + y * y + z * z + w * w)
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def mat_to_quat(R):
    tr = float(R[0, 0] + R[1, 1] + R[2, 2])
    if tr > 0:
        s = math.sqrt(tr + 1.0) * 2
        w, x, y, z = 0.25 * s, (R[2, 1] - R[1, 2]) / s, (R[0, 2] - R[2, 0]) / s, (R[1, 0] - R[0, 1]) / s
    elif R[0, 0] > R[1, 1] and R[0, 0] > R[2, 2]:
        s = math.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2]) * 2
        w, x, y, z = (R[2, 1] - R[1, 2]) / s, 0.25 * s, (R[0, 1] + R[1, 0]) / s, (R[0, 2] + R[2, 0]) / s
    elif R[1, 1] > R[2, 2]:
        s = math.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2]) * 2
        w, x, y, z = (R[0, 2] - R[2, 0]) / s, (R[0, 1] + R[1, 0]) / s, 0.25 * s, (R[1, 2] + R[2, 1]) / s
    else:
        s = math.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1]) * 2
        w, x, y, z = (R[1, 0] - R[0, 1]) / s, (R[0, 2] + R[2, 0]) / s, (R[1, 2] + R[2, 1]) / s, 0.25 * s
    q = np.array([x, y, z, w], float)
    q /= np.linalg.norm(q)
    return q


def qmul4(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return [aw*bx + ax*bw + ay*bz - az*by,
            aw*by - ax*bz + ay*bw + az*bx,
            aw*bz + ax*by - ay*bx + az*bw,
            aw*bw - ax*bx - ay*by - az*bz]


def qconj4(q):
    return [-q[0], -q[1], -q[2], q[3]]


def qrot4(q, v):
    return qmul4(qmul4(q, [v[0], v[1], v[2], 0.0]), qconj4(q))[:3]


def fk_positions(rt, qs, rpos):
    glob = []
    for i, b in enumerate(rt.bones):
        q = qs[i]
        if i == 0:
            glob.append((q, [float(rpos[0]), float(rpos[1]), float(rpos[2])]))
        else:
            pq, pp = glob[rt.parents[i]]
            gg = qmul4(pq, q)
            n = math.sqrt(sum(v * v for v in gg))
            if n > 1e-12:
                gg = [v / n for v in gg]
            off = qrot4(pq, b["t"])
            glob.append((gg, [pp[j] + off[j] for j in range(3)]))
    return glob


def template_bones(path):
    M = P6M.read_p6m(open(path, "rb").read())
    by = {b.get("name"): b for b in M.get("bones", [])}
    out, G = [], []
    for nm in B.BODY_T1:
        if nm not in by:
            raise SystemExit("%s: falta %s" % (path, nm))
        b = dict(by[nm])
        out.append(b)
        ib = np.array(b["inv_bind"], dtype=np.float64).reshape(4, 4).T
        G.append(np.linalg.inv(ib))
    return out, G


class Retarget:
    def __init__(self, dt13, body_path, skl_path):
        self.dt13 = dt13
        self.body_dir = os.path.join(dt13, "common", "anime", "FoxAnim", "Body")
        self.assets = os.path.join(self.body_dir, "CharacterAssets")
        self.ask = G.read_ask(open(os.path.join(self.assets, "body_anim_skel.ask"), "rb").read())
        self.aidx = {b["name"]: i for i, b in enumerate(self.ask)}
        self.rest_ask = []
        for i, b in enumerate(self.ask):
            L = np.eye(4)
            L[:3, 3] = b["pos"]
            p = b["parent"]
            self.rest_ask.append(L if p < 0 else self.rest_ask[p] @ L)
        skl_names, _sp, W21 = B.parse_skl(skl_path)
        skl_idx = {n: i for i, n in enumerate(skl_names)}
        tb, G6 = template_bones(body_path)
        self.T, self.s0, self.sx, self.Bm = B.build_transforms(skl_names, W21, None, tb, G6)
        self.S0 = float(self.s0)
        render = {b["name"]: b for b in G.read_ask(open(os.path.join(self.assets, "body_render_skel.ask"), "rb").read())}
        src_of = {v: k for k, v in B.PRIMARY.items()}
        self.src_ask = {j: self.aidx[src_of[j]] for j in range(19)}
        self.Q = {}
        self.BT = {}
        for j in range(19):
            nm = src_of[j]
            BA = W21[skl_idx[nm]][:3, :3]
            BT = qmat(render[nm]["rot"])
            F = self.T[j]["R"] @ self.Bm
            self.Q[j] = F @ BA @ BT.T
            self.BT[j] = BT
        model = P6M.read_p6m(open(body_path, "rb").read())
        self.bones = model["bones"][:19]
        self.W6 = []
        for b in self.bones:
            ib = np.array(b["inv_bind"], dtype=np.float64).reshape(4, 4).T
            self.W6.append(np.linalg.inv(ib))
        self.parents = [int(b["parent"]) - (1 << 32) if int(b["parent"]) >= (1 << 31) else int(b["parent"])
                        for b in self.bones]
        self.root_src = self.src_ask[0]
        self.root_rest_pos = self.rest_ask[self.root_src][:3, 3]
        self.root_t0 = np.array(self.bones[0].get("t", (0, 0, 0)), float)
        self.T0 = self.T[0]
        # Malla real de las botas P6M para anclar la raiz al suelo (min_y de los pies).
        self.rig = FS.read_p6m_rig(body_path)
        self.foot_mesh = FS.read_foot_mesh(body_path, self.rig)
        self.floor_y = float(self.foot_mesh["floor_y"])

    def load_clip(self, name):
        for mtar in sorted(glob.glob(os.path.join(self.body_dir, "body_anime_file*.mtar"))):
            data = open(mtar, "rb").read()
            m = G.read_mtar(data)
            h = G._strcode32(name)
            for e in m["entries"]:
                if e["hash"] == h:
                    g = data[e["addr"]:e["addr"] + e["size"]]
                    Gclip = G.read_gani(g)
                    from_assets = G.channel_map(G.read_frig(open(os.path.join(self.assets, "body_skel.frig"), "rb").read()),
                                                Gclip["channels"])
                    names = [b["name"] for b in self.ask]
                    return G.clip_sparse(g, from_assets, names)
        raise SystemExit("clip %s no encontrado en %s" % (name, self.body_dir))

    def src_pose(self, clip, frame, root_xy_zero=False):
        tr_root = clip["root"]
        qr = G.sample(tr_root.get("rot", []), frame, True)
        pr = G.sample(tr_root.get("pos", []), frame, False)
        Mroot = np.eye(4)
        if qr is not None:
            Mroot[:3, :3] = qmat(qr)
        if pr is not None:
            Mroot[:3, 3] = [0.0 if root_xy_zero else pr[0], pr[1], 0.0 if root_xy_zero else pr[2]]
        glob = [None] * len(self.ask)
        for i, b in enumerate(self.ask):
            tr = clip["tracks"].get(b["name"], {})
            qa = G.sample(tr.get("rot", []), frame, True)
            R = qmat(qa) if qa is not None else np.eye(3)
            L = np.eye(4)
            L[:3, :3] = R
            L[:3, 3] = b["pos"]
            pp = G.sample(tr.get("pos", []), frame, False)
            if pp is not None:
                L[:3, 3] = L[:3, 3] + np.array(pp)
            p = b["parent"]
            glob[i] = L if p < 0 else glob[p] @ L
        return [Mroot @ g for g in glob]

    def frame_pose(self, clip, frame):
        P = self.src_pose(clip, frame, False)
        Pn = self.src_pose(clip, frame, True) if frame is not None else None
        M6 = []
        for j in range(19):
            sa = self.src_ask[j]
            D = P[sa][:3, :3] @ np.linalg.inv(self.rest_ask[sa][:3, :3])
            Q = self.Q[j]
            K = Q @ D @ Q.T
            M6.append(K @ self.W6[j][:3, :3])
        qs = []
        for j in range(19):
            p = self.parents[j]
            Lr = M6[j] if not (0 <= p < 19) else M6[p].T @ M6[j]
            qs.append([float(x) for x in mat_to_quat(Lr)])
        d0 = Pn[self.root_src][:3, 3] - self.root_rest_pos
        pref = self.Bm @ d0
        ax = float(np.dot(pref, self.T0["u"]))
        perp = pref - ax * self.T0["u"]
        d0p6 = self.T0["R"] @ (perp * self.T0["s0"] + self.T0["u"] * (ax * self.T0["sx"]))
        rpos = self.root_t0 + d0p6
        return qs, rpos, M6


class MotWriter:
    @staticmethod
    def write(path, fps_keys):
        """fps_keys: [(frame30, root_pos[3], [19 quats])]"""
        n = len(fps_keys)
        block_key0 = 0x1C
        table_rel = block_key0 + 164 * n
        max_time = fps_keys[-1][0] / 30.0
        out = bytearray(MOT_HEADER)
        block = bytearray()
        block += struct.pack("<III", 0x20011119, 0x20000002, 0)
        # rellenar max_time en +8
        block[8:12] = struct.pack("<f", max_time)
        block += struct.pack("<II", 1, table_rel)  # +0xc =1 (como los .mot verificados), +0x10 tabla
        block += b"\x00" * 8  # +0x14..+0x1b
        # claves
        for f30, rp, qs in fps_keys:
            def q16(q, refl):
                if refl:
                    q = [-q[0], q[1], -q[2], q[3]]
                vals = [max(-32767, min(32767, int(round(x * 32767.0)))) for x in q]
                return struct.pack("<4h", *vals)
            key = bytearray()
            key += q16(qs[0], True)
            key += struct.pack("<3f", float(rp[0]), -float(rp[1]), float(rp[2]))
            for j in range(1, 19):
                key += q16(qs[j], False)
            assert len(key) == 164
            block += key
        # tabla: u32 N + N pares (tiempo, offset); entrada j da tiempo de clave j+1, offset clave j
        block += struct.pack("<I", n)
        for j in range(n - 1):
            t = fps_keys[j + 1][0] / 30.0
            block += struct.pack("<fI", t, block_key0 + 164 * j)
        block += struct.pack("<fI", 0.0, block_key0 + 164 * (n - 1))
        open(path, "wb").write(bytes(out) + bytes(block))


def build_one(rt, mid, outdir, anim_infos, root_modes=None):
    src, pitch, trap_h = MOVES[mid]
    clip = rt.load_clip(src)
    info = anim_infos[src]
    frames = int(clip["frames"])
    if frames != int(info["end_frame"]):
        raise SystemExit("%s: gani %d frames != anim_infos end_frame %d" % (mid, frames, info["end_frame"]))
    keys = []
    m6_frames = []
    prev_q = {}
    for f in range(frames + 1):
        qs, rpos, M6 = rt.frame_pose(clip, f)
        for j in range(19):
            if j in prev_q and sum(prev_q[j][k] * qs[j][k] for k in range(4)) < 0.0:
                qs[j] = [-v for v in qs[j]]
            prev_q[j] = qs[j]
        keys.append((f, rpos, qs))
        m6_frames.append(M6)
    # Pista raiz bake-time: offset vertical uniforme por clip + modo X/Z explicito.
    cfg = RF.clip_config(root_modes or RF.load_metadata(), mid)
    keys, root_fix = RF.apply_root_fix(keys, rt.rig, rt.foot_mesh, cfg, clip_id=mid)
    MotWriter.write(os.path.join(outdir, mid + ".mot"), keys)
    # .root: raiz horizontal verdadera (x lateral, z avance) a 30 Hz
    rows = []
    for f in range(frames + 1):
        pr = G.sample(clip["root"].get("pos", []), f, False) or [0.0, 0.0, 0.0]
        rows.append((2 * f, pr[2] * ROOT_PER_M, pr[0] * ROOT_PER_M))
    with open(os.path.join(outdir, mid + ".mot.root"), "w") as fh:
        for fr, adv, lat in rows:
            fh.write("%g %.4f %.4f\n" % (fr, adv, lat))
    # .ball desde hit_data
    hits = info.get("hit_data", [])
    ball = []
    for h in hits:
        f60 = int(h["hit_frame"]) * 2
        bx, by, bz = (h["ball_pos_x"] / 100.0, h["ball_pos_y"] / 100.0, h["ball_pos_z"] / 100.0)
        if pitch == 0:
            pr = G.sample(clip["root"].get("pos", []), h["hit_frame"], False) or [0.0, 0.0, 0.0]
            rx, ry, rz = bx - pr[0], by, bz - pr[2]
            ball.append((f60, rx * rt.S0, -ry * rt.S0, rz * rt.S0))
        else:
            height = trap_h if trap_h is not None else by
            ball.append((f60, bx * rt.S0, -height * rt.S0, bz * rt.S0))
    with open(os.path.join(outdir, mid + ".mot.ball"), "w") as fh:
        for fr, x, y, z in ball:
            fh.write("%g %.4f %.4f %.4f\n" % (fr, x, y, z))
    # .foot (apoyo antes del primer toque, pitch=0): tobillo relativo a la raiz en
    # unidades de modelo P6M, cada 2 cuadros (60 Hz) hasta el primer toque.
    if pitch == 0 and hits:
        first = int(hits[0]["hit_frame"])
        first_bone = {6: 12, 3: 13}.get(hits[0]["hit_bone"], 12)
        support = 13 if first_bone == 12 else 12
        with open(os.path.join(outdir, mid + ".mot.foot"), "w") as fh:
            for f in range(0, first + 1):
                glob = fk_positions(rt, keys[f][2], keys[f][1])
                root = glob[0][1]
                p = glob[support][1]
                side = p[0] - root[0]
                fwd = -(p[2] - root[2])
                fh.write("%g %.2f %.2f\n" % (2 * f, side, fwd))
    # .hit: offset local P6M (marco del hueso t1_12/13) del hueco desde_hueso de PES 2021.
    # world_ball - bone = D21 @ B_T @ off (PES 2021, m); en P6M el eje de campo es
    # Mf=diag(1,1,-1) sobre el modelo y el hueso global es M6 = K @ R_bind:
    #   o_local = M6^T @ Mf @ (D21 @ B_T @ off)
    Mf = np.diag([1.0, 1.0, -1.0])
    names_bone = {6: 12, 3: 13}
    rf = info.get("root_pos_blend_x", 0.0) / 100.0, info.get("root_pos_blend_z", 0.0) / 100.0
    with open(os.path.join(outdir, mid + ".mot.hit"), "w") as fh:
        fh.write("# frame_30 frame_60 bone_id ox_m oy_m oz_m root_fin_x_m root_fin_z_m\n")
        for h in hits:
            bone = names_bone.get(h["hit_bone"])
            if bone is None:
                # toque con otro hueso (p.ej. rodilla/thigh en control_rodilla): no se
                # escribe para que el runtime no lo use como tobillo
                continue
            f30 = int(h["hit_frame"])
            P = rt.src_pose(clip, f30, False)
            sa = rt.src_ask[bone]
            D21 = P[sa] @ np.linalg.inv(rt.rest_ask[sa])
            off = np.array([h["hit_offset_x"], h["hit_offset_y"], h["hit_offset_z"]], float) / 100.0
            woff = D21[:3, :3] @ rt.BT[bone] @ off
            # el offset uniforme de raiz sube o baja el hueso; el balon conserva su
            # altura elevada en el toque/launch (se compensa en vertical, no en X/Z).
            drop_m = -root_fix["deltaY"] * FS.MODEL_SCALE / FS.FIELD_PER_M
            woff = woff + np.array([0.0, drop_m, 0.0])
            Ranim = m6_frames[f30][bone]
            o = Ranim.T @ Mf @ woff
            fh.write("%d %d %d %.5f %.5f %.5f %.5f %.5f\n" %
                     (f30, f30 * 2, bone, o[0], o[1], o[2], rf[0], rf[1]))
    # valores de rest (raiz desde el ultimo toque hasta blend_start), cm
    last_hit = int(hits[-1]["hit_frame"]) if hits else 0
    blend = int(info["blend_start"])
    def root_at(f):
        return G.sample(clip["root"].get("pos", []), f, False) or [0.0, 0.0, 0.0]
    a, b = root_at(last_hit), root_at(blend)
    rest_x = (b[0] - a[0]) * 100.0
    rest_z = (b[2] - a[2]) * 100.0
    return {"last": frames * 2, "rest_x": rest_x, "rest_z": rest_z,
            "blend": blend * 2, "frames": frames,
            "rootFix": {"xzMode": root_fix["xzMode"], "deltaY": root_fix["deltaY"],
                        "deltaYM": root_fix["deltaYM"], "yRefNewM": root_fix["yRefNewM"],
                        "contactFrames": len(root_fix["contactFrames"]),
                        "contactMinGapM": root_fix["contactMinGapM"],
                        "contactMaxGapM": root_fix["contactMaxGapM"],
                        "outlierCount": root_fix["outlierCount"],
                        "verdict": root_fix["verdict"]}}, root_fix


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dt13", required=True, help="extraccion de dt13_all.cpk")
    ap.add_argument("--skl", required=True, help="body.skl de PES 2021 (dt00 common_package.fpk)")
    ap.add_argument("--body", required=True, help="P6M plantilla (PES 6 PC, body0996.p6m)")
    ap.add_argument("--out", required=True, help="directorio de salida")
    ap.add_argument("--only", action="append", default=[])
    ap.add_argument("--root-modes", default=RF.DEFAULT_MODES_PATH,
                    help="metadatos de modos de pista raiz por clip/ID")
    ap.add_argument("--root-report", default=None,
                    help="directorio del reporte rootfix (def: --out)")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    ai = json.load(open(os.path.join(a.dt13, "common", "anime", "Mbinfo", "json", "anim_infos.json")))["animations"]
    anim_infos = {v["file_name"]: v for v in ai.values() if v.get("file_name")}
    rt = Retarget(a.dt13, a.body, a.skl)
    root_modes = RF.load_metadata(a.root_modes)
    metas = {}
    root_reports = []
    for mid in MOVES:
        if a.only and mid not in a.only:
            continue
        metas[mid], rep = build_one(rt, mid, a.out, anim_infos, root_modes)
        root_reports.append(rep)
        print("OK %-24s last=%3d rest_x=%8.2f rest_z=%8.2f  raiz: xz=%s dY=%+.4f m contactos=%d outliers=%d [%s]" %
              (mid, metas[mid]["last"], metas[mid]["rest_x"], metas[mid]["rest_z"],
               rep["xzMode"], rep["deltaYM"], len(rep["contactFrames"]),
               rep["outlierCount"], rep["verdict"]))
    json.dump(metas, open(os.path.join(a.out, "metas.json"), "w"), indent=1, sort_keys=True)
    if root_reports:
        RF.write_reports(a.root_report or a.out, root_reports)
    return 1 if any(r["verdict"] == "REJECT" for r in root_reports) else 0


if __name__ == "__main__":
    sys.exit(main())
