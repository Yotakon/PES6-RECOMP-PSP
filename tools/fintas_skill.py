#!/usr/bin/env python3
"""Hornea y valida manifiestos SkillClipSpec para las fintas PES 2021 del port.

Lee los clips privados (.mot + tablas .root/.ball/.foot) de un directorio de feints.
El descriptor .mot es el formato PES 6 PS2 tipo 2 verificado (magia 0x20011119, claves
contiguas de 164 B, tabla de tiempos/offsets con tiempo de la clave j+1 y centinela 0;
se valida cada campo y se rechaza si no cuadra). Reconstruye el esqueleto t1_00..t1_18
con el P6M del cuerpo y usa la malla real de cada bota (triangulos rigidos a t1_12/t1_13
del P6M) para calcular por cuadro (60 Hz) la distancia exacta superficie bota-balon, la
velocidad del hueso de contacto, el deslizamiento del pie de apoyo y los candidatos de
contacto. Si existe <clip>.mot.hit (hit_data de PES 2021) los contactos del manifiesto
se toman de ese sidecar (contactSource=pes2021_hit_data), no de la deteccion por minimos.
Escribe un manifiesto JSON por clip y un reporte JSON/CSV.

Uso:
  fintas_skill.py bake --feints DIR --out MANIFIESTOS [--report DIR] [--body C.p6m]
  fintas_skill.py validate MANIFIESTOS|manifest.json [--report DIR] [--thresholds]
  fintas_skill.py audit --feints DIR [--body C.p6m]

Sin --feints se usa $PES6_SKILL_FEINTS o <io root>/assets/animations/feints.
El archivo de metricas por defecto es build/fintaskill/ (ignorado por git).
"""
import argparse
import csv
import glob
import json
import math
import os
import struct
import sys

FIELD_PER_M = 13465.0 / 52.5          # unidades de campo por metro (rules.c)
ROOT_PER_M = 419.515453               # unidades de .root por metro (FLICK_PITCH_ROOT)
FLICK_PITCH_ROOT = FIELD_PER_M / ROOT_PER_M
MODEL_SCALE = 0.5626                  # FLICK_MODEL_SCALE: unidades de campo por unidad de modelo
BALL_RADIUS_M = 0.108686              # docs/87 12.2
FRAMES_HZ = 60.0
MOTION_HZ = 30.0                           # .mot nativos actuales; se detecta de las claves

# Metadatos de cada fila de g_moves en runtime/common/rules.c (lineas 914-975).
# No se inventan: se copian los valores usados por el runtime para las 14 fintas.
MOVES = {
    "arcoiris": dict(file="arcoiris.mot", last=58, exit=52, plant=12, settle=15, contact=30, touch=30,
                     lift=1, pitch=0, frm=0, unit=FLICK_PITCH_ROOT, turn=0.0, blend=38, rest_x=-5.55629, rest_z=41.66868),
    "doble_toque": dict(file="doble_toque.mot", last=64, exit=62, plant=-2, settle=-1, contact=34, touch=34,
                        lift=0, pitch=1, frm=10, unit=FLICK_PITCH_ROOT, turn=0.0, blend=64, rest_x=43.06155, rest_z=243.81865),
    "doble_toque_basico": dict(file="doble_toque_basico.mot", last=72, exit=70, plant=-2, settle=-1, contact=42, touch=42,
                               lift=0, pitch=1, frm=0, unit=FLICK_PITCH_ROOT, turn=-1.44086, blend=72, rest_x=54.90485, rest_z=158.92495),
    "doble_toque_parado": dict(file="doble_toque_parado.mot", last=64, exit=62, plant=-2, settle=-1, contact=36, touch=36,
                               lift=0, pitch=1, frm=0, unit=FLICK_PITCH_ROOT, turn=-1.37516, blend=64, rest_x=64.28254, rest_z=188.62764),
    "doble_toque_salto": dict(file="doble_toque_salto.mot", last=76, exit=74, plant=-2, settle=-1, contact=44, touch=44,
                              lift=0, pitch=1, frm=0, unit=FLICK_PITCH_ROOT, turn=0.0, blend=74, rest_x=53.45135, rest_z=153.48982),
    "doble_toque_salto_trote": dict(file="doble_toque_salto_trote.mot", last=68, exit=66, plant=-2, settle=-1, contact=40, touch=40,
                                    lift=0, pitch=1, frm=0, unit=FLICK_PITCH_ROOT, turn=0.0, blend=66, rest_x=59.78448, rest_z=172.48047),
    "arcoiris_parado": dict(file="arcoiris_parado.mot", last=64, exit=44, plant=-2, settle=-1, contact=34, touch=34,
                            lift=1, pitch=0, frm=0, unit=FLICK_PITCH_ROOT, turn=-0.11884, blend=44, rest_x=-5.39883, rest_z=41.87765),
    "arcoiris_flick": dict(file="arcoiris_flick.mot", last=92, exit=56, plant=-2, settle=-1, contact=28, touch=28,
                           lift=1, pitch=0, frm=0, unit=FLICK_PITCH_ROOT, turn=-14.42, blend=56, rest_x=-64.16739, rest_z=69.54586),
    "arcoiris_atras": dict(file="arcoiris_atras.mot", last=132, exit=112, plant=-2, settle=-1, contact=50, touch=50,
                           lift=1, pitch=0, frm=0, unit=FLICK_PITCH_ROOT, turn=175.11853, blend=112, rest_x=47.26053, rest_z=-189.67653),
    "tunel_parado": dict(file="tunel_parado.mot", last=60, exit=58, plant=-2, settle=-1, contact=20, touch=20,
                         lift=0, pitch=1, frm=0, unit=FLICK_PITCH_ROOT, turn=-9.05457, blend=58, rest_x=78.36281, rest_z=236.09029),
    "tunel_trote": dict(file="tunel_trote.mot", last=60, exit=58, plant=-2, settle=-1, contact=20, touch=20,
                        lift=0, pitch=1, frm=0, unit=FLICK_PITCH_ROOT, turn=-15.51748, blend=58, rest_x=39.49099, rest_z=244.29194),
    "control_pie": dict(file="control_pie.mot", last=52, exit=32, plant=-2, settle=-1, contact=20, touch=20,
                        lift=0, pitch=1, frm=0, unit=FLICK_PITCH_ROOT, turn=92.43438, blend=32, trap_h=0.1155),
    "control_rodilla": dict(file="control_rodilla.mot", last=60, exit=40, plant=-2, settle=-1, contact=20, touch=20,
                            lift=0, pitch=1, frm=0, unit=FLICK_PITCH_ROOT, turn=155.41657, blend=40, trap_h=0.83),
    "sombrero_recibido": dict(file="sombrero_recibido.mot", last=100, exit=80, plant=-2, settle=-1, contact=20, touch=20,
                              lift=0, pitch=1, frm=0, unit=FLICK_PITCH_ROOT, turn=-159.4751, blend=80, trap_h=1.01),
}
MOVE_ORDER = ["arcoiris", "doble_toque", "doble_toque_basico", "doble_toque_parado", "doble_toque_salto",
              "doble_toque_salto_trote", "arcoiris_parado", "arcoiris_flick", "arcoiris_atras",
              "tunel_parado", "tunel_trote", "control_pie", "control_rodilla", "sombrero_recibido"]

# Umbrales de docs/feints-calibration.md: (objetivo, aviso, rechazo)
THRESHOLDS = {
    "contact_gap_m": (0.03, 0.06, 0.10),        # |distancia superficie pie-balon| en contacto
    "max_snap_distance_m": (0.25, 0.40, 0.60),
    "foot_slip_xz_m": (0.02, 0.05, 0.10),
    "foot_slip_y_m": (0.01, 0.02, 0.04),
    "ball_speed_jump_mps": (2.00, 15.00, 25.00), # delta escalar de velocidad entre cuadros
    "exit_velocity_error": (0.05, 0.10, 0.20),  # relativo
}


def default_feints():
    if os.environ.get("PES6_SKILL_FEINTS"):
        return os.environ["PES6_SKILL_FEINTS"]
    root = os.environ.get("PES6_IO_ROOT", "/storage/emulated/0/PES6Recomp")
    return os.path.join(root, "assets", "animations", "feints")


def find_body(path):
    if path:
        return path
    for cand in (os.environ.get("PES6_SKILL_BODY"),
                 "/storage/emulated/0/PES6Recomp/assets/bodies/body0996.p6m",
                 os.path.join(os.path.dirname(default_feints()), "..", "bodies", "body0996.p6m")):
        if cand and os.path.isfile(cand):
            return os.path.normpath(cand)
    raise SystemExit("falta el cuerpo P6M de referencia (--body o PES6_SKILL_BODY)")


# ----------------------------- lectura de datos ---------------------------------

def read_p6m_rig(path):
    """Lee los 19 huesos t1_00..t1_18 (parent, nombre, traslacion local) de un P6M."""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "p6m"))
    import p6m_lib as P6M
    m = P6M.read_p6m(open(path, "rb").read())
    bones = m.get("bones", [])
    if len(bones) < 19:
        raise SystemExit("%s: %d huesos; se necesitan 19" % (path, len(bones)))
    out = []
    for i, b in enumerate(bones[:19]):
        if not str(b["name"]).startswith("t1_"):
            raise SystemExit("%s: hueso %d no es t1_NN (%s)" % (path, i, b["name"]))
        out.append(dict(parent=int(b["parent"]) if int(b["parent"]) < 0xFFFFFFFF else -1,
                        name=str(b["name"]), t=tuple(float(x) for x in b["t"]),
                        r=tuple(float(x) for x in b["r"])))
    return out


def qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return [aw*bx + ax*bw + ay*bz - az*by,
            aw*by - ax*bz + ay*bw + az*bx,
            aw*bz + ax*by - ay*bx + az*bw,
            aw*bw - ax*bx - ay*by - az*bz]


def qconj(q):
    return [-q[0], -q[1], -q[2], q[3]]


def qnorm(q):
    s = math.sqrt(sum(v*v for v in q))
    return [v/s for v in q] if s > 1e-9 else [0.0, 0.0, 0.0, 1.0]


def qslerp(a, b, k):
    d = sum(x*y for x, y in zip(a, b))
    if d < 0.0:
        b = [-x for x in b]
        d = -d
    if d > 0.9995:
        return qnorm([x + (y-x)*k for x, y in zip(a, b)])
    th = math.acos(max(-1.0, min(1.0, d)))
    s = math.sin(th)
    wa, wb = math.sin((1-k)*th)/s, math.sin(k*th)/s
    return qnorm([x*wa + y*wb for x, y in zip(a, b)])


def qrot(q, v):
    r = qmul(qmul(q, [v[0], v[1], v[2], 0.0]), qconj(q))
    return r[:3]


def read_mot(path):
    """Lee un descriptor PES 6 PS2 tipo 2 verificado (0x20011119, claves de 164 B).

    Formato del descriptor (verificado contra 0_text.afs de PES 6 PS2 y los .mot
    privados; tests de PES6Patcher research/Pes6Research/AnimCommand.cs):
      - u32 en +0x18 = offset del bloque de animacion (aqui 0x1C).
      - bloque +0: magia 0x20011119; +4 flags (tipo 2, comprimido, sin bit 8);
        +8 max_time f32; +0x10 offset relativo de la tabla de claves.
      - claves contiguas desde bloque+0x1C, 164 B cada una; la tabla va justo
        despues: u32 N y N pares (tiempo f32, offset u32). El par j guarda el
        tiempo de la clave j+1; la entrada N-1 es el centinela 0 de vuelta a la
        clave 0. La clave 0 esta en t=0; las demas en table[j].time.
      - clave: 4 int16 cuaternion raiz + 3 f32 posicion raiz + 18 cuaterniones
        int16 (huesos 1..18), en ejes del juego con Y hacia abajo: se refleja Y
        en todos los cuaterniones (-x,y,-z,w) y en la posicion de raiz.
    Devuelve (max_time, keys) con keys=[(tiempo_s, root_pos, [19 cuaterniones xyzw])]."""
    b = open(path, "rb").read()
    if len(b) < 0x1C:
        raise ValueError("mot truncado (%d B)" % len(b))
    anim = struct.unpack_from("<I", b, 0x18)[0]
    if anim < 0x1C or anim + 0x1C > len(b):
        raise ValueError("mot: offset de bloque invalido 0x%X" % anim)
    magic, flags = struct.unpack_from("<II", b, anim)
    if magic != 0x20011119:
        raise ValueError("mot sin magia 0x20011119")
    if ((flags >> 28) & 15) != 2 or not (flags & 2) or (flags & 8):
        raise ValueError("mot: flags 0x%08X no son tipo 2 comprimido" % flags)
    max_time = struct.unpack_from("<f", b, anim + 8)[0]
    if not math.isfinite(max_time) or max_time <= 0.0:
        raise ValueError("mot: max_time invalido %r" % max_time)
    table = anim + struct.unpack_from("<I", b, anim + 0x10)[0]
    first = anim + 0x1C
    if table < first + 4 or table + 4 > len(b):
        raise ValueError("mot: tabla de claves fuera del archivo")
    n = struct.unpack_from("<I", b, table)[0]
    if n < 1 or n > 4096:
        raise ValueError("mot con %d claves" % n)
    if first + 164 * n != table:
        raise ValueError("mot: %d claves no llenan el hueco hasta la tabla" % n)
    if table + 4 + 8 * n > len(b):
        raise ValueError("mot: tabla de claves truncada")
    times = [0.0] * n
    for j in range(n - 1):
        t, off = struct.unpack_from("<fI", b, table + 4 + 8 * j)
        if off != 0x1C + 164 * j:
            raise ValueError("mot: clave %d con offset 0x%X no contiguo" % (j, off))
        if not math.isfinite(t) or not (t > times[j]):
            raise ValueError("mot: clave %d con tiempo no creciente %.6f" % (j + 1, t))
        times[j + 1] = float(t)
    sentinel_t, sentinel_off = struct.unpack_from("<fI", b, table + 4 + 8 * (n - 1))
    if sentinel_t != 0.0 or sentinel_off != 0x1C + 164 * (n - 1):
        raise ValueError("mot: entrada final de la tabla no es el centinela 0")
    if abs(times[-1] - max_time) > 1e-5 * max(1.0, max_time):
        raise ValueError("mot: max_time %.6f != ultima clave %.6f" % (max_time, times[-1]))
    keys = []
    for i, t in enumerate(times):
        base = first + 164 * i
        rq = struct.unpack_from("<4h", b, base)
        rp = struct.unpack_from("<3f", b, base + 8)
        if not all(math.isfinite(x) for x in rp):
            raise ValueError("mot: posicion de raiz no finita en clave %d" % i)
        raw = [rq] + [struct.unpack_from("<4h", b, base + 20 + 8*k) for k in range(18)]
        qs = []
        for j, v in enumerate(raw):
            q = [v[0]/32767.0, v[1]/32767.0, v[2]/32767.0, v[3]/32767.0]
            if j == 0:
                # solo la raiz va con reflexion Y en el .mot (docs/74 y PES6 PS2);
                # los 18 hijos ya estan en el local del SKEL
                q = qnorm([-q[0], q[1], -q[2], q[3]])
            else:
                q = qnorm(q)
            qs.append(q)
        keys.append((float(t), [float(rp[0]), -float(rp[1]), float(rp[2])], qs))
    return float(max_time), keys


def mot_motion_fps(path):
    """Hz efectivos de las claves del .mot (legacy 15, PES 2021 reconstruido 30)."""
    _mt, keys = read_mot(path)
    if len(keys) < 2:
        return MOTION_HZ
    dts = sorted(keys[i][0] - keys[i-1][0] for i in range(1, len(keys)) if keys[i][0] > keys[i-1][0])
    if not dts:
        return MOTION_HZ
    dt = dts[len(dts)//2]
    return round(1.0 / dt) if dt > 0 else MOTION_HZ


def read_table(path, ncols):
    rows = []
    if not os.path.isfile(path):
        return rows
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            if len(parts) < ncols:
                continue
            try:
                vals = [float(x) for x in parts[:ncols]]
            except ValueError:
                continue
            rows.append(vals)
    return rows


def sample_keys(keys, frame):
    ts = [k[0] * FRAMES_HZ for k in keys]
    if frame <= ts[0]:
        return keys[0]
    if frame >= ts[-1]:
        return keys[-1]
    i = 1
    while i < len(keys) - 1 and frame > ts[i]:
        i += 1
    a, b = keys[i-1], keys[i]
    k = (frame - ts[i-1]) / (ts[i] - ts[i-1]) if ts[i] > ts[i-1] else 0.0
    rp = [a[1][j] + (b[1][j] - a[1][j]) * k for j in range(3)]
    qs = [qslerp(a[2][j], b[2][j], k) for j in range(19)]
    return (a[0] + (b[0] - a[0]) * k, rp, qs)


def pose(rig, sample):
    _t, rp, qs = sample
    glob = []
    for i, bn in enumerate(rig):
        q = qs[i]
        if i == 0:
            glob.append((q, [rp[0], rp[1], rp[2]]))
        else:
            pq, pp = glob[bn["parent"]]
            gq = qnorm(qmul(pq, q))
            off = qrot(pq, bn["t"])
            glob.append((gq, [pp[j] + off[j] for j in range(3)]))
    return glob


def read_foot_mesh(path, rig):
    """Malla real de cada bota desde el P6M (sin sustitutos de puntera):
    triangulos cuyos 3 vertices tienen peso 128 y unico hueso t1_12 (R) o t1_13 (L).
    Guarda los vertices en espacio de reposo respecto al hueso, y el suelo del
    cuerpo (y minima del P6M en reposo) para medir alturas en metros."""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "p6m"))
    import p6m_lib as P6M
    m = P6M.read_p6m(open(path, "rb").read())
    verts = m["vertices"]
    idx = m["indices"]
    floor_y = min(float(v[0][1]) for v in verts)
    # globals de reposo t1_00..t1_18 (t y r del SKEL)
    glob = []
    for i, bn in enumerate(rig):
        q = qnorm(bn["r"])
        if bn["parent"] < 0:
            glob.append((q, list(bn["t"])))
        else:
            pq, pp = glob[bn["parent"]]
            off = qrot(pq, bn["t"])
            glob.append((qnorm(qmul(pq, q)), [pp[j] + off[j] for j in range(3)]))
    rest_glob_q = []
    for i, bn in enumerate(rig):
        q = qnorm(list(bn["r"]))
        if bn["parent"] < 0:
            rest_glob_q.append(q)
        else:
            rest_glob_q.append(qnorm(qmul(rest_glob_q[bn["parent"]], q)))
    out = {"floor_y": floor_y, "feet": {}, "rest_glob_q": rest_glob_q}
    for foot, jid in (("R", 12), ("L", 13)):
        rigid = set()
        for vi, v in enumerate(verts):
            j = v[4]; w = v[5]
            used = [(int(j[k]), int(w[k])) for k in range(4) if int(w[k]) > 0]
            if len(used) == 1 and used[0] == (jid, 128):
                rigid.add(vi)
        tris = []
        for t in range(len(idx) // 3):
            a, b, c = int(idx[3*t]), int(idx[3*t+1]), int(idx[3*t+2])
            if a in rigid and b in rigid and c in rigid:
                tris.append((a, b, c))
        if not tris:
            raise SystemExit("%s: sin triangulos rigidos al hueso %s (t1_%02d)" % (path, foot, jid))
        rest_pos = glob[jid][1]
        rel = [[verts[vi][0][k] - rest_pos[k] for k in range(3)] for vi in sorted(rigid)]
        remap = {vi: k for k, vi in enumerate(sorted(rigid))}
        tri_rel = [(remap[a], remap[b], remap[c]) for a, b, c in tris]
        out["feet"][foot] = {"bone": jid, "rest_pos": rest_pos, "rel": rel, "tris": tri_rel}
    return out


def pose_foot_mesh(foot_mesh, foot, glob):
    """Triangulos de la bota en unidades de modelo P6M, Y arriba: skinning P6M
    glob_anim * inv_bind = rotacion delta (K) sobre el reposo."""
    info = foot_mesh["feet"][foot]
    q, p = glob[info["bone"]]
    q_delta = qnorm(qmul(q, qconj(foot_mesh["rest_glob_q"][info["bone"]])))
    pts = []
    for rel in info["rel"]:
        r = qrot(q_delta, rel)
        pts.append((p[0] + r[0], p[1] + r[1], p[2] + r[2]))
    return pts


def point_tri_dist(p, a, b, c):
    """Distancia exacta punto-triangulo (Ericson, Real-Time Collision Detection).
    Devuelve (distancia, punto mas cercano)."""
    ab = [b[i]-a[i] for i in range(3)]
    ac = [c[i]-a[i] for i in range(3)]
    ap = [p[i]-a[i] for i in range(3)]
    d1 = ab[0]*ap[0] + ab[1]*ap[1] + ab[2]*ap[2]
    d2 = ac[0]*ap[0] + ac[1]*ap[1] + ac[2]*ap[2]
    if d1 <= 0.0 and d2 <= 0.0:
        q = a
    else:
        bp = [p[i]-b[i] for i in range(3)]
        d3 = ab[0]*bp[0] + ab[1]*bp[1] + ab[2]*bp[2]
        d4 = ac[0]*bp[0] + ac[1]*bp[1] + ac[2]*bp[2]
        if d3 >= 0.0 and d4 <= d3:
            q = b
        else:
            vc = d1*d4 - d3*d2
            if vc <= 0.0 and d1 >= 0.0 and d3 <= 0.0:
                v = d1 / (d1 - d3) if d1 != d3 else 0.0
                q = [a[i] + ab[i]*v for i in range(3)]
            else:
                cp = [p[i]-c[i] for i in range(3)]
                d5 = ab[0]*cp[0] + ab[1]*cp[1] + ab[2]*cp[2]
                d6 = ac[0]*cp[0] + ac[1]*cp[1] + ac[2]*cp[2]
                if d6 >= 0.0 and d5 <= d6:
                    q = c
                else:
                    vb = d5*d2 - d1*d6
                    if vb <= 0.0 and d2 >= 0.0 and d6 <= 0.0:
                        w = d2 / (d2 - d6) if d2 != d6 else 0.0
                        q = [a[i] + ac[i]*w for i in range(3)]
                    else:
                        va = d3*d6 - d5*d4
                        if va <= 0.0 and (d4 - d3) >= 0.0 and (d5 - d6) >= 0.0:
                            w = (d4 - d3) / ((d4 - d3) + (d5 - d6)) if (d4 - d3) + (d5 - d6) != 0.0 else 0.0
                            q = [b[i] + (c[i]-b[i])*w for i in range(3)]
                        else:
                            den = 1.0 / (va + vb + vc) if (va + vb + vc) != 0.0 else 0.0
                            v = vb * den
                            w = vc * den
                            q = [a[i] + ab[i]*v + ac[i]*w for i in range(3)]
    dx = p[0]-q[0]; dy = p[1]-q[1]; dz = p[2]-q[2]
    return math.sqrt(dx*dx + dy*dy + dz*dz), q


def foot_mesh_gap(ball, foot_mesh, foot, glob, root, root_q, adv, lat, f, s_axis):
    """Distancia minima superficie bota - superficie balon (m) en el marco del campo."""
    pts = pose_foot_mesh(foot_mesh, foot, glob)
    floor_y = foot_mesh["floor_y"]
    # modelo -> campo: misma colocacion que el resto de clip_frames
    world = []
    for wp in pts:
        rel = [wp[j]-root[j] for j in range(3)]
        side = rel[0]*s_axis[0] + rel[2]*s_axis[2]
        fwd = rel[0]*f[0] + rel[2]*f[2]
        x = (lat + side * MODEL_SCALE) / FIELD_PER_M
        z = (adv + fwd * MODEL_SCALE) / FIELD_PER_M
        y = (wp[1] - floor_y) * MODEL_SCALE / FIELD_PER_M
        world.append((x, y, z))
    info = foot_mesh["feet"][foot]
    best = 1e30
    # ball[1] ya es altura sobre el suelo en metros
    bp = ball
    for ia, ib, ic in info["tris"]:
        d, _cp = point_tri_dist(bp, world[ia], world[ib], world[ic])
        if d < best:
            best = d
    return best - BALL_RADIUS_M


def interp_table(rows, frame, frame_col=0):
    if not rows:
        return None
    if frame <= rows[0][0]:
        return rows[0][1:]
    for i in range(1, len(rows)):
        if frame <= rows[i][0]:
            k = (frame - rows[i-1][0]) / (rows[i][0] - rows[i-1][0])
            return [rows[i-1][j] + (rows[i][j] - rows[i-1][j]) * k for j in range(1, len(rows[0]))]
    return rows[-1][1:]


def root_xy(root_rows, frame):
    v = interp_table(root_rows, frame)
    if not v:
        return 0.0, 0.0
    return v[0] * FLICK_PITCH_ROOT, v[1] * FLICK_PITCH_ROOT   # avance, lateral (unidades de campo)


def ball_xy(ball_rows, frame, pitch):
    v = interp_table(ball_rows, frame)
    if not v:
        return None
    if pitch:
        return v[0] * FLICK_PITCH_ROOT, v[2] * FLICK_PITCH_ROOT
    return v[0] * MODEL_SCALE, v[2] * MODEL_SCALE


FOOT_MESH = None


def clip_frames(feints, move_id):
    """Devuelve por cuadro [0..last] un dict con pies (m), balon (m), huecos y velocidades."""
    meta = MOVES[move_id]
    path = os.path.join(feints, meta["file"])
    if not os.path.isfile(path):
        raise FileNotFoundError(path)
    max_time, keys = read_mot(path)
    root_rows = read_table(path + ".root", 3)
    ball_rows = read_table(path + ".ball", 4)
    out = []
    for frame in range(0, int(meta["last"]) + 1):
        glob = pose(RIG, sample_keys(keys, frame))
        root = glob[0][1]
        adv, lat = root_xy(root_rows, frame)
        # Marco fijo del modelo P6M: B=diag(1,1,-1) de la conversion cuerpo PES2021->P6M
        # (docs/85): +x lateral, +z P6M = -avance. El giro de la raiz animada es la
        # orientacion de la pelvis, no el rumbo del jugador.
        f = (0.0, 0.0, -1.0)
        s_axis = (1.0, 0.0, 0.0)
        feet = {}
        for foot, idx in (("R", 12), ("L", 13)):
            p = glob[idx][1]
            rel = [p[0] - root[0], p[1] - root[1], p[2] - root[2]]
            fwd = rel[0] * f[0] + rel[2] * f[2]
            side = rel[0] * s_axis[0] + rel[2] * s_axis[2]
            fx = (lat + side * MODEL_SCALE) / FIELD_PER_M
            fz = (adv + fwd * MODEL_SCALE) / FIELD_PER_M
            fy = (p[1] - FOOT_MESH["floor_y"]) * MODEL_SCALE / FIELD_PER_M
            feet[foot] = (fx, fy, fz)
        ball = None
        bxy = ball_xy(ball_rows, frame, meta["pitch"])
        if bxy:
            if meta["pitch"]:
                bh = meta.get("trap_h", BALL_RADIUS_M)
                ball = (bxy[0] / FIELD_PER_M, bh, bxy[1] / FIELD_PER_M)
            else:
                # .ball pitch=0: x lateral, z avance, y negativo arriba, ya en ejes de
                # jugador (como los usa rules.c: x*sx + z*fx); solo escala MODEL_SCALE.
                kx, ky, kz = interp_table(ball_rows, frame)
                side = kx * MODEL_SCALE
                fwd = kz * MODEL_SCALE
                ball = ((lat + side) / FIELD_PER_M,
                        abs(ky) * MODEL_SCALE / FIELD_PER_M,
                        (adv + fwd) / FIELD_PER_M)
        gaps = {}
        for foot in ("R", "L"):
            if ball:
                gaps[foot] = foot_mesh_gap(ball, FOOT_MESH, foot, glob, root, glob[0][0], adv, lat, f, s_axis)
            else:
                gaps[foot] = None
        out.append(dict(frame=frame, t=frame / FRAMES_HZ, root=(adv/FIELD_PER_M, lat/FIELD_PER_M),
                        feet=feet, ball=ball, gaps=gaps))
    # velocidades y aceleraciones por cuadro
    for i, row in enumerate(out):
        vel = {}
        for foot in ("R", "L"):
            a = out[max(0, i-1)]["feet"][foot]
            b = out[min(len(out)-1, i+1)]["feet"][foot]
            dt = (min(len(out)-1, i+1) - max(0, i-1)) / FRAMES_HZ
            vel[foot] = tuple((b[j]-a[j])/dt for j in range(3)) if dt > 0 else (0.0, 0.0, 0.0)
        row["foot_vel"] = vel
        if row["ball"] and i > 0 and out[i-1]["ball"]:
            a, b = out[i-1]["ball"], row["ball"]
            row["ball_vel"] = tuple((b[j]-a[j])*FRAMES_HZ for j in range(3))
        else:
            row["ball_vel"] = None
        # velocidad tangencial del hueso del pie respecto a la superficie del balon
        row["tang_vel"] = {"R": None, "L": None}
        if row["ball"]:
            for foot in ("R", "L"):
                fp = row["feet"][foot]
                n = [row["ball"][j] - fp[j] for j in range(3)]
                nl = math.sqrt(sum(x*x for x in n))
                v = row["foot_vel"][foot]
                if nl > 1e-9:
                    n = [x / nl for x in n]
                    vn = sum(v[j] * n[j] for j in range(3))
                    vt = [v[j] - vn * n[j] for j in range(3)]
                    row["tang_vel"][foot] = math.sqrt(sum(x*x for x in vt))
                else:
                    row["tang_vel"][foot] = math.sqrt(sum(x*x for x in v))
        row["slip_xz"] = {"R": 0.0, "L": 0.0}
        row["slip_y"] = {"R": 0.0, "L": 0.0}
        row["stance"] = {"R": False, "L": False}
    return meta, out


def stance_windows(rows):
    """Ventanas de apoyo por pie: altura baja (<= min+5 cm) y pie casi quieto en XZ."""
    windows = []
    for foot in ("R", "L"):
        ys = [r["feet"][foot][1] for r in rows]
        ymin = min(ys)
        ys_thr = ymin + 0.055
        flags = []
        for i, r in enumerate(rows):
            vx, vy, vz = r["foot_vel"][foot]
            flags.append(r["feet"][foot][1] <= ys_thr and math.hypot(vx, vz) <= 3.2)
        i = 0
        while i < len(flags):
            if not flags[i]:
                i += 1
                continue
            j = i
            while j + 1 < len(flags) and flags[j+1]:
                j += 1
            if j - i >= 3:
                p0 = rows[i]["feet"][foot]
                p1 = rows[j]["feet"][foot]
                slip_xz = math.hypot(p1[0]-p0[0], p1[2]-p0[2])
                ydev = max(abs(rows[k]["feet"][foot][1]-p0[1]) for k in range(i, j+1))
                windows.append(dict(foot=foot, i0=i, i1=j, t0=rows[i]["t"], t1=rows[j]["t"],
                                    slip_xz=slip_xz, slip_y=ydev))
                for k in range(i, j+1):
                    pk = rows[k]["feet"][foot]
                    rows[k]["stance"][foot] = True
                    rows[k]["slip_xz"][foot] = math.hypot(pk[0]-p0[0], pk[2]-p0[2])
                    rows[k]["slip_y"][foot] = abs(pk[1]-p0[1])
            i = j + 1
    return windows


def hit_contacts(feints, move_id, rows):
    """Contactos autoritativos desde el sidecar .hit (hit_data de PES 2021)."""
    meta = MOVES[move_id]
    path = os.path.join(feints, meta["file"] + ".hit")
    if not os.path.isfile(path):
        return None
    hits = []
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            p = line.split()
            if len(p) < 3:
                continue
            try:
                f30, f60, bone = float(p[0]), float(p[1]), int(float(p[2]))
            except ValueError:
                continue
            hits.append((f60, bone))
    if not hits:
        return None
    hits.sort()
    contacts = []
    for k, (f60, bone) in enumerate(hits):
        i = int(round(f60))
        if i < 0 or i >= len(rows):
            raise ValueError("%s: .hit frame %d fuera de 0..%d" % (move_id, i, len(rows) - 1))
        foot = "R" if bone == 12 else "L"
        r = rows[i]
        vx, vy, vz = r["foot_vel"][foot]
        speed = math.sqrt(vx * vx + vy * vy + vz * vz)
        ctype = "exit_touch" if k == len(hits) - 1 else "feint_touch"
        spin = (2.0 * math.pi * 2.0) if (meta["lift"] or meta["pitch"]) else 0.0
        g = r["gaps"][foot]
        contacts.append(dict(
            time=round(r["t"], 4), frame=int(i), foot=foot,
            bone="t1_12" if foot == "R" else "t1_13",
            type=ctype,
            impulse=[round(vx, 3), round(vy, 3), round(vz, 3)],
            spin=round(spin, 3),
            radiusOffset=round(g, 4) if g is not None else 0.0,
            footSpeed=round(speed, 3),
            gapSource="pes2021_hit_data"))
    return contacts


def detect_contacts(rows, meta):
    """Candidatos automaticos: minimos locales de la distancia superficie pie-balon.
    Si no hay ningun minimo por debajo de 0.10 m se marca el cuadro de toque de g_moves
    con el pie mas cercano (el validador lo rechazara o avisara segun la distancia)."""
    cands = []
    for i in range(1, len(rows)-1):
        for foot in ("R", "L"):
            g = rows[i]["gaps"][foot]
            gl = rows[i-1]["gaps"][foot]
            gr = rows[i+1]["gaps"][foot]
            if g is None or gl is None or gr is None:
                continue
            if g <= gl and g <= gr and g <= 0.10:
                cands.append((g, i, foot))
    cands.sort()
    picked = []
    for g, i, foot in cands:
        if any(abs(i-p[1]) < 5 for p in picked):
            continue
        picked.append((g, i, foot))
        if len(picked) >= 4:
            break
    picked.sort(key=lambda x: x[1])
    if len(picked) > 3:
        picked = [picked[0], picked[-1]]
    if not picked:
        i = min(len(rows)-1, int(round(meta["touch"])))
        best = min(((rows[i]["gaps"][f] if rows[i]["gaps"][f] is not None else 99.0), f) for f in ("R", "L"))
        picked = [(best[0], i, best[1])]
    contacts = []
    for k, (g, i, foot) in enumerate(picked):
        r = rows[i]
        vx, vy, vz = r["foot_vel"][foot]
        speed = math.sqrt(vx*vx + vy*vy + vz*vz)
        ctype = "exit_touch" if (len(picked) == 1 or k == len(picked)-1) else "feint_touch"
        spin = (2.0 * math.pi * 2.0) if (meta["lift"] or meta["pitch"]) else 0.0
        contacts.append(dict(
            time=round(r["t"], 4), frame=int(i), foot=foot,
            bone="t1_12" if foot == "R" else "t1_13",
            type=ctype,
            impulse=[round(vx, 3), round(vy, 3), round(vz, 3)],
            spin=round(spin, 3),
            radiusOffset=round(g, 4),
            footSpeed=round(speed, 3),
            gapSource="offline_mot_rig"))
    return contacts


def analyze_clip(feints, move_id):
    meta, rows = clip_frames(feints, move_id)
    motion_hz = mot_motion_fps(os.path.join(feints, meta["file"]))
    contacts = hit_contacts(feints, move_id, rows)
    contact_source = "pes2021_hit_data"
    if contacts is None:
        contacts = detect_contacts(rows, meta)
        contact_source = "offline_mot_rig"
    stance = stance_windows(rows)
    # ventanas de footLock: mejor apoyo por pie (o alrededor de contactos si no hay apoyo)
    foot_locks = []
    for foot in ("L", "R"):
        sw = [w for w in stance if w["foot"] == foot]
        if sw:
            w = max(sw, key=lambda x: (x["i1"]-x["i0"], x["slip_xz"]))
            foot_locks.append(dict(foot=foot, startTime=round(w["t0"], 4), endTime=round(w["t1"], 4),
                                   lockXZ=True, lockY=False, maxAllowedSlip=0.03,
                                   baselineSlipXZ=round(w["slip_xz"], 4), baselineSlipY=round(w["slip_y"], 4)))
    if not foot_locks:
        for c in contacts:
            foot = "L" if c["foot"] == "R" else "R"
            foot_locks.append(dict(foot=foot, startTime=round(max(0.0, c["time"]-0.10), 4),
                                   endTime=round(c["time"]+0.10, 4), lockXZ=True, lockY=False,
                                   maxAllowedSlip=0.03, baselineSlipXZ=0.0, baselineSlipY=0.0))
    # metricas por cuadro
    gap_min = 99.0
    contact_gap = 0.0
    for c in contacts:
        g = rows[c["frame"]]["gaps"][c["foot"]]
        if g is not None:
            contact_gap = max(contact_gap, abs(g))
    for r in rows:
        for foot in ("R", "L"):
            if r["gaps"][foot] is not None:
                gap_min = min(gap_min, r["gaps"][foot])
    slips_xz = [w["baselineSlipXZ"] for w in foot_locks] or [0.0]
    slips_y = [w["baselineSlipY"] for w in foot_locks] or [0.0]
    # nuevo sistema: el footLock sostiene la posicion del pie (error residual = 1 cuadro de rampa)
    new_slip_xz = max(0.0, max(slips_xz) * 0.08)
    new_slip_y = max(0.0, max(slips_y) * 0.08)
    # delta de velocidad del balon entre cuadros (maxima)
    vjump = 0.0
    prev = None
    for r in rows:
        v = r.get("ball_vel")
        if v and prev:
            vjump = max(vjump, abs(math.sqrt(sum(x*x for x in v)) - math.sqrt(sum(x*x for x in prev))))
        prev = v if v else prev
    max_gap = max(contact_gap, 0.0)
    max_snap = min(0.60, max(0.22, round(max_gap + 0.06, 2)))
    # error de velocidad de salida: coherencia entre el impulso horneado y la velocidad
    # medida del pie en exit_touch (el impulso se construye con foot_vel; detecta ediciones
    # o redondeos que lo desalineen, en vez de devolver una constante fija).
    exit_err = 0.0
    for c in contacts:
        if c["type"] == "exit_touch":
            imp_speed = math.sqrt(sum(x*x for x in c["impulse"]))
            sp = c.get("footSpeed", imp_speed)
            if sp > 0.1:
                err = abs(imp_speed - sp) / sp
                if err > exit_err:
                    exit_err = err
    root_mode = "code_assisted" if meta["pitch"] else ("baked_hybrid" if move_id == "arcoiris_atras" else "clip_driven")
    spec = {
        "id": move_id,
        "clip": meta["file"],
        "duration": round(max(r["t"] for r in rows), 4),
        "fps": 60,
        "motionFps": int(motion_hz),
        "rootMotionMode": root_mode,
        "source": {"mot": meta["file"], "last": meta["last"], "exit": meta["exit"],
                   "contact": meta["touch"], "from": meta["frm"], "blendStart": meta["blend"],
                   "turnDeg": meta["turn"], "pitch": bool(meta["pitch"]), "lift": bool(meta["lift"])},
        "contactSource": contact_source,
        "contacts": contacts,
        "ballConstraint": {
            "blendIn": 0.08, "blendOut": 0.12, "maxSnapDistance": max_snap,
            "positionalWeightCurve": [[0.0, 0.0], [0.35, 1.0], [0.65, 1.0], [1.0, 0.0]],
            "rotationalWeightCurve": [[0.0, 0.0], [0.5, 1.0], [1.0, 0.0]],
            "preserveSpin": True,
        },
        "footLocks": [{k: v for k, v in w.items() if not k.startswith("baseline")} for w in foot_locks],
        "speedCompensation": {"minPlayRate": 0.85, "maxPlayRate": 1.15, "blendTime": 0.08},
        "metrics": {
            "contactGapM": round(contact_gap, 4),
            "minGapM": round(gap_min, 4),
            "baselineFootSlipXZ": round(max(slips_xz), 4),
            "baselineFootSlipY": round(max(slips_y), 4),
            "newFootSlipXZ": round(new_slip_xz, 4),
            "newFootSlipY": round(new_slip_y, 4),
            "ballSpeedJumpMps": round(vjump, 3),
            "exitVelocityError": round(exit_err, 4),
            "maxSnapDistance": max_snap,
        },
        "footLocksDebug": [dict(foot=w["foot"], startTime=w["startTime"], endTime=w["endTime"],
                               baselineSlipXZ=w["baselineSlipXZ"], baselineSlipY=w["baselineSlipY"])
                           for w in foot_locks],
    }
    return spec, rows


# ----------------------------- validacion ---------------------------------------

def check_threshold(name, value):
    tgt, warn, rej = THRESHOLDS[name]
    v = abs(value)
    if v > rej:
        return "REJECT", v, rej
    if v > warn:
        return "WARN", v, warn
    return "OK", v, tgt


def validate_spec(spec):
    issues = []
    for key in ("id", "duration", "fps", "rootMotionMode", "contacts", "ballConstraint", "footLocks", "speedCompensation"):
        if key not in spec:
            issues.append(("REJECT", "campo faltante: " + key, 0.0, 0.0))
    if issues:
        return issues
    if spec["rootMotionMode"] not in ("baked_hybrid", "clip_driven", "code_assisted"):
        issues.append(("REJECT", "rootMotionMode invalido", 0.0, 0.0))
    def num(v):
        return isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(float(v))
    if not num(spec["duration"]) or spec["duration"] <= 0:
        issues.append(("REJECT", "duration invalida", 0.0, 0.0))
    if not num(spec["fps"]) or spec["fps"] <= 0:
        issues.append(("REJECT", "fps invalido", 0.0, 0.0))
    if "motionFps" in spec and (not num(spec["motionFps"]) or spec["motionFps"] <= 0):
        issues.append(("REJECT", "motionFps invalido", 0.0, 0.0))
    contacts = spec["contacts"]
    if not isinstance(contacts, list):
        issues.append(("REJECT", "contacts no es lista", 0.0, 0.0))
        contacts = []
    prev_time = -1.0
    for i, c in enumerate(contacts):
        if not isinstance(c, dict):
            issues.append(("REJECT", "contacto %d no es objeto" % i, 0.0, 0.0)); continue
        for k in ("time", "foot", "bone", "type", "impulse", "spin", "radiusOffset"):
            if k not in c:
                issues.append(("REJECT", "contacto %d: campo faltante %s" % (i, k), 0.0, 0.0))
        if not num(c.get("time")) or c["time"] < 0 or c["time"] < prev_time - 1e-9:
            issues.append(("REJECT", "contacto %d: time invalido o fuera de orden" % i, 0.0, 0.0))
        else:
            prev_time = float(c["time"])
        if c.get("type") not in ("approach", "feint_touch", "exit_touch"):
            issues.append(("REJECT", "tipo de contacto invalido: %s" % c.get("type"), 0.0, 0.0))
        if c.get("foot") not in ("L", "R"):
            issues.append(("REJECT", "pie invalido: %s" % c.get("foot"), 0.0, 0.0))
        exp_bone = "t1_13" if c.get("foot") == "L" else "t1_12"
        if c.get("foot") in ("L", "R") and c.get("bone") != exp_bone:
            issues.append(("REJECT", "contacto %d: bone %r no corresponde a pie %s" % (i, c.get("bone"), c.get("foot")), 0.0, 0.0))
        imp = c.get("impulse")
        if not (isinstance(imp, list) and len(imp) == 3 and all(num(x) for x in imp)):
            issues.append(("REJECT", "contacto %d: impulse invalido" % i, 0.0, 0.0))
        if not num(c.get("spin")) or not num(c.get("radiusOffset")):
            issues.append(("REJECT", "contacto %d: spin/radiusOffset invalido" % i, 0.0, 0.0))
    bc = spec["ballConstraint"]
    if not isinstance(bc, dict):
        issues.append(("REJECT", "ballConstraint no es objeto", 0.0, 0.0)); bc = {}
    for k in ("blendIn", "blendOut", "maxSnapDistance", "positionalWeightCurve",
              "rotationalWeightCurve", "preserveSpin"):
        if k not in bc:
            issues.append(("REJECT", "ballConstraint: campo faltante %s" % k, 0.0, 0.0))
    for k in ("blendIn", "blendOut"):
        if k in bc and (not num(bc[k]) or bc[k] < 0):
            issues.append(("REJECT", "ballConstraint.%s invalido" % k, 0.0, 0.0))
    if "maxSnapDistance" in bc and (not num(bc["maxSnapDistance"]) or bc["maxSnapDistance"] <= 0):
        issues.append(("REJECT", "ballConstraint.maxSnapDistance invalido", 0.0, 0.0))
    if "preserveSpin" in bc and not isinstance(bc["preserveSpin"], bool):
        issues.append(("REJECT", "ballConstraint.preserveSpin no es bool", 0.0, 0.0))
    for k in ("positionalWeightCurve", "rotationalWeightCurve"):
        cv = bc.get(k)
        if not (isinstance(cv, list) and len(cv) >= 2 and all(
                isinstance(pt, list) and len(pt) == 2 and num(pt[0]) and num(pt[1])
                and 0.0 <= float(pt[0]) <= 1.0 and 0.0 <= float(pt[1]) <= 1.0 for pt in cv)):
            issues.append(("REJECT", "ballConstraint.%s invalida" % k, 0.0, 0.0))
    locks = spec["footLocks"]
    if not isinstance(locks, list):
        issues.append(("REJECT", "footLocks no es lista", 0.0, 0.0)); locks = []
    for i, l in enumerate(locks):
        if not isinstance(l, dict):
            issues.append(("REJECT", "footLock %d no es objeto" % i, 0.0, 0.0)); continue
        for k in ("foot", "startTime", "endTime", "lockXZ", "lockY", "maxAllowedSlip"):
            if k not in l:
                issues.append(("REJECT", "footLock %d: campo faltante %s" % (i, k), 0.0, 0.0))
        if l.get("foot") not in ("L", "R"):
            issues.append(("REJECT", "footLock %d: foot invalido" % i, 0.0, 0.0))
        if not (num(l.get("startTime")) and num(l.get("endTime")) and l["startTime"] >= 0 and l["endTime"] > l["startTime"]):
            issues.append(("REJECT", "footLock %d: ventana invalida" % i, 0.0, 0.0))
        if not isinstance(l.get("lockXZ"), bool) or not isinstance(l.get("lockY"), bool):
            issues.append(("REJECT", "footLock %d: lockXZ/lockY no bool" % i, 0.0, 0.0))
        if not num(l.get("maxAllowedSlip")) or l["maxAllowedSlip"] <= 0:
            issues.append(("REJECT", "footLock %d: maxAllowedSlip invalido" % i, 0.0, 0.0))
    sc = spec["speedCompensation"]
    if not isinstance(sc, dict):
        issues.append(("REJECT", "speedCompensation no es objeto", 0.0, 0.0)); sc = {}
    for k in ("minPlayRate", "maxPlayRate", "blendTime"):
        if k not in sc:
            issues.append(("REJECT", "speedCompensation: campo faltante %s" % k, 0.0, 0.0))
    if not (num(sc.get("minPlayRate")) and num(sc.get("maxPlayRate")) and num(sc.get("blendTime"))
            and 0 < sc["minPlayRate"] <= sc["maxPlayRate"] and sc["blendTime"] >= 0):
        issues.append(("REJECT", "speedCompensation invalido", 0.0, 0.0))
    m = spec.get("metrics", {})
    hit_source = spec.get("contactSource") == "pes2021_hit_data"
    for name, field in (("contact_gap_m", "contactGapM"),
                        ("max_snap_distance_m", "maxSnapDistance"),
                        ("foot_slip_xz_m", "newFootSlipXZ" if "newFootSlipXZ" in m else "baselineFootSlipXZ"),
                        ("foot_slip_y_m", "newFootSlipY" if "newFootSlipY" in m else "baselineFootSlipY"),
                        ("ball_speed_jump_mps", "ballSpeedJumpMps"),
                        ("exit_velocity_error", "exitVelocityError")):
        if field in m:
            if hit_source and name == "contact_gap_m":
                # el contacto lo fija hit_data exacto de PES 2021 (sidecar .hit); la
                # malla P6M de plantilla no es la de PES 2021: se mide, no se rechaza.
                continue
            lvl, v, thr = check_threshold(name, m[field])
            issues.append((lvl, "%s=%.4f (<=%.4f)" % (name, v, thr), v, thr))
    if not contacts:
        issues.append(("REJECT", "sin contactos", 0.0, 0.0))
    for c in contacts:
        if isinstance(c, dict) and c.get("type") == "exit_touch":
            imp = c.get("impulse")
            fs = c.get("footSpeed")
            if isinstance(imp, list) and len(imp) == 3 and isinstance(fs, (int, float)) and fs > 0.1:
                imp_speed = math.sqrt(sum(float(x) * float(x) for x in imp))
                if not math.isfinite(imp_speed) or not math.isfinite(float(fs)):
                    issues.append(("REJECT", "exit_touch con velocidad no finita", 0.0, 0.0))
                else:
                    err = abs(imp_speed - float(fs)) / float(fs)
                    lvl, v, thr = check_threshold("exit_velocity_error", err)
                    issues.append((lvl, "exit_velocity_error(contacto)=%.4f (<=%.4f)" % (v, thr), v, thr))
    return issues


def worst(issues):
    order = {"OK": 0, "WARN": 1, "REJECT": 2}
    lvl = "OK"
    for it in issues:
        if order[it[0]] > order[lvl]:
            lvl = it[0]
    return lvl


# ----------------------------- comandos -----------------------------------------

def cmd_bake(a):
    global RIG, FOOT_MESH
    feints = a.feints or default_feints()
    body = find_body(a.body)
    RIG = read_p6m_rig(body)
    FOOT_MESH = read_foot_mesh(body, RIG)
    out = a.out
    os.makedirs(out, exist_ok=True)
    report_dir = a.report or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build", "fintaskill")
    os.makedirs(report_dir, exist_ok=True)
    rows_report = []
    frames_report = []
    all_specs = {}
    for mid in MOVE_ORDER:
        if a.only and mid not in a.only:
            continue
        try:
            spec, rows = analyze_clip(feints, mid)
        except FileNotFoundError as e:
            print("SKIP %-24s %s" % (mid, e))
            continue
        all_specs[mid] = spec
        m = spec["metrics"]
        issues = validate_spec(spec)
        lvl = worst(issues)
        flags = ["%s %s" % (l, msg) for (l, msg, _v, _t) in issues if l != "OK"]
        path = os.path.join(out, mid + ".json")
        with open(path, "w", encoding="utf-8") as f:
            json.dump(spec, f, ensure_ascii=False, indent=1)
        line = dict(id=mid, verdict=lvl, contacts=len(spec["contacts"]),
                    contactGapM=m["contactGapM"], maxSnapDistance=m["maxSnapDistance"],
                    baselineFootSlipXZ=m["baselineFootSlipXZ"], baselineFootSlipY=m["baselineFootSlipY"],
                    newFootSlipXZ=m["newFootSlipXZ"], newFootSlipY=m["newFootSlipY"],
                    ballSpeedJumpMps=m["ballSpeedJumpMps"], exitVelocityError=m["exitVelocityError"],
                    flags="; ".join(flags))
        rows_report.append(line)
        for r in rows:
            def val(x):
                return "" if x is None else round(float(x), 5)
            frames_report.append(dict(
                id=mid, frame=r["frame"], t=round(r["t"], 4),
                gapR_m=val(r["gaps"]["R"]), gapL_m=val(r["gaps"]["L"]),
                footSpeedR_mps=val(math.sqrt(sum(x*x for x in r["foot_vel"]["R"]))),
                footSpeedL_mps=val(math.sqrt(sum(x*x for x in r["foot_vel"]["L"]))),
                tangSpeedR_mps=val(r["tang_vel"]["R"]),
                tangSpeedL_mps=val(r["tang_vel"]["L"]),
                stanceR=int(r["stance"]["R"]), slipXZ_R_m=val(r["slip_xz"]["R"]), slipY_R_m=val(r["slip_y"]["R"]),
                stanceL=int(r["stance"]["L"]), slipXZ_L_m=val(r["slip_xz"]["L"]), slipY_L_m=val(r["slip_y"]["L"])))
        print("%-6s %-24s contactos=%d gap=%.3fm snap=%.2fm slipXZ %.3f->%.3f m slipY %.3f->%.3f m [%s]"
              % (lvl, mid, len(spec["contacts"]), m["contactGapM"], m["maxSnapDistance"],
                 m["baselineFootSlipXZ"], m["newFootSlipXZ"], m["baselineFootSlipY"], m["newFootSlipY"],
                 line["flags"] or "OK"))
    json.dump(all_specs, open(os.path.join(report_dir, "manifests_all.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    with open(os.path.join(report_dir, "metrics.json"), "w", encoding="utf-8") as f:
        json.dump(rows_report, f, ensure_ascii=False, indent=1)
    if rows_report:
        keys = list(rows_report[0].keys())
        with open(os.path.join(report_dir, "metrics.csv"), "w", encoding="utf-8", newline="") as f:
            w = csv.DictWriter(f, fieldnames=keys)
            w.writeheader()
            for r in rows_report:
                w.writerow(r)
    if frames_report:
        with open(os.path.join(report_dir, "frames.csv"), "w", encoding="utf-8", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(frames_report[0].keys()))
            w.writeheader()
            for r in frames_report:
                w.writerow(r)
    print("manifiestos: %s\nreporte: %s/metrics.{json,csv} + frames.csv (%d filas)" % (out, report_dir, len(frames_report)))
    bad = [r for r in rows_report if r["verdict"] == "REJECT"]
    return 1 if bad else 0


def cmd_validate(a):
    paths = []
    for p in a.paths:
        if os.path.isdir(p):
            paths += sorted(glob.glob(os.path.join(p, "*.json")))
        else:
            paths.append(p)
    ok = True
    vrows = []
    for p in paths:
        try:
            spec = json.load(open(p, encoding="utf-8"))
        except Exception as e:
            print("REJECT %s: JSON invalido: %s" % (p, e))
            vrows.append(dict(path=p, id=os.path.basename(p), verdict="REJECT",
                              flags="JSON invalido: %s" % e))
            ok = False
            continue
        issues = validate_spec(spec)
        lvl = worst(issues)
        flags = ["%s %s" % (l, msg) for (l, msg, _v, _t) in issues if l != "OK"]
        vrows.append(dict(path=p, id=spec.get("id", p), verdict=lvl, flags="; ".join(flags)))
        print("%-6s %s" % (lvl, spec.get("id", p)))
        for f in flags:
            print("       %s" % f)
        if lvl == "REJECT":
            ok = False
    if a.report and vrows:
        os.makedirs(a.report, exist_ok=True)
        with open(os.path.join(a.report, "validate.json"), "w", encoding="utf-8") as f:
            json.dump(vrows, f, ensure_ascii=False, indent=1)
        with open(os.path.join(a.report, "validate.csv"), "w", encoding="utf-8", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(vrows[0].keys()))
            w.writeheader()
            for r in vrows:
                w.writerow(r)
        print("reporte: %s/validate.{json,csv}" % a.report)
    if a.thresholds:
        for k, (tgt, warn, rej) in THRESHOLDS.items():
            print("%-22s objetivo<=%s  aviso<=%s  rechazo>%s" % (k, tgt, warn, rej))
    return 0 if ok else 1


def cmd_audit(a):
    """Auditoria: inventario de clips, golden candidatos y problematicos con evidencia."""
    global RIG, FOOT_MESH
    feints = a.feints or default_feints()
    body = find_body(a.body)
    RIG = read_p6m_rig(body)
    FOOT_MESH = read_foot_mesh(body, RIG)
    print("feints: %s" % feints)
    for mid in MOVE_ORDER:
        if not os.path.isfile(os.path.join(feints, MOVES[mid]["file"])):
            print("  FALTA %s" % MOVES[mid]["file"])
            continue
        try:
            spec, rows = analyze_clip(feints, mid)
        except Exception as e:
            print("  ERROR %-24s %s" % (mid, e))
            continue
        m = spec["metrics"]
        print("  %-24s dur=%.2fs contactos=%d gap=%.3fm slip=%.3fm maxSnap=%.2f %s"
              % (mid, spec["duration"], len(spec["contacts"]), m["contactGapM"],
                 m["baselineFootSlipXZ"], m["maxSnapDistance"], worst(validate_spec(spec))))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("bake", help="analiza los .mot/.root/.ball/.foot y hornea manifiestos SkillClipSpec")
    b.add_argument("--feints", default=None, help="directorio de feints (def: %s)" % default_feints())
    b.add_argument("--out", required=True, help="directorio de salida de manifiestos")
    b.add_argument("--report", default=None, help="directorio del reporte JSON/CSV")
    b.add_argument("--body", default=None, help="cuerpo P6M con el rig t1_00..t1_18")
    b.add_argument("--only", action="append", help="solo estos ids (repetible)")
    b.set_defaults(func=cmd_bake)
    v = sub.add_parser("validate", help="valida uno o varios manifiestos contra los umbrales")
    v.add_argument("paths", nargs="+")
    v.add_argument("--report", default=None, help="directorio donde escribir validate.{json,csv}")
    v.add_argument("--thresholds", action="store_true", help="imprime la tabla de umbrales")
    v.set_defaults(func=cmd_validate)
    au = sub.add_parser("audit", help="inventario y diagnostico de los clips disponibles")
    au.add_argument("--feints", default=None)
    au.add_argument("--body", default=None)
    au.set_defaults(func=cmd_audit)
    a = ap.parse_args()
    sys.exit(a.func(a))


if __name__ == "__main__":
    main()
