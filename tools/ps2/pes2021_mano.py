#!/usr/bin/env python3
"""Rig de manos de PES 2021: lee hand_*_skel.ask (v1/v2), .frig y clips .gani.

Utilidades para el conversor bodies_p6m_pes2021.py (pose de dedos horneada en
las mallas hand_l/hand_r.fmdl). El .ask v2 (manos) tiene cabecera de 16 B:
u32 version=2, u32 n, u32 0, u32 0; despues n registros de 28 B
(nameOff u32, parent i32, pos 3f, pad u32) con nameOff relativo al campo, luego
n cuaterniones globales 4f (xyzw) y la tabla de nombres NUL.

Uso:
  pes2021_mano.py --ask ASK --frig FRIG --gani CLIP [--frame N]

Muestra el nombre de cada hueso y su cuaternion local en el fotograma pedido
(clips .gani suelen ser poses de 1 fotograma). Sin dependencias externas.
"""
import argparse
import math
import struct
import sys

import numpy as np


def read_ask(path):
    d = open(path, "rb").read()
    if len(d) < 8:
        raise ValueError("%s: ASK demasiado corto" % path)
    ver, count = struct.unpack_from("<II", d, 0)
    out = []
    if ver == 1:
        if 8 + 44 * count > len(d):
            raise ValueError("%s: ASK v1 truncado" % path)
        for i in range(count):
            o = 8 + 44 * i
            no, par = struct.unpack_from("<Ii", d, o + 4)
            pos = struct.unpack_from("<3f", d, o + 12)
            rot = struct.unpack_from("<4f", d, o + 28)
            s = o + 4 + no
            e = d.index(b"\0", s)
            out.append(dict(name=d[s:e].decode("ascii", "replace"), parent=par,
                            pos=np.array(pos, float), rot=np.array(rot, float)))
    elif ver == 2:
        rec0, quat0 = 16, 16 + 28 * count
        if quat0 + 16 * count > len(d):
            raise ValueError("%s: ASK v2 truncado" % path)
        for i in range(count):
            o = rec0 + 28 * i
            _u, no, par = struct.unpack_from("<IiI", d, o)
            if par >= 0x80000000:
                par -= 1 << 32
            pos = struct.unpack_from("<3f", d, o + 12)
            s = o + 4 + no
            e = d.index(b"\0", s)
            rot = struct.unpack_from("<4f", d, quat0 + 16 * i)
            out.append(dict(name=d[s:e].decode("ascii", "replace"), parent=par,
                            pos=np.array(pos, float), rot=np.array(rot, float)))
    else:
        raise ValueError("%s: version ASK %d no soportada" % (path, ver))
    return out


def q_to_mat(q):
    x, y, z, w = [float(v) for v in q]
    n = math.sqrt(x*x + y*y + z*z + w*w)
    if n < 1e-12:
        return np.eye(3)
    x, y, z, w = x/n, y/n, z/n, w/n
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                     [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                     [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])


class _Bits:
    def __init__(self, b):
        self.b = b
        self.n = 0
        self.len = len(b) * 8

    def uint(self, k):
        v = 0
        for i in range(k):
            v |= ((self.b[self.n >> 3] >> (self.n & 7)) & 1) << i
            self.n += 1
        return v


def _decode_rot(data, bits):
    B = _Bits(data)
    full = 3 * bits + 3
    keys = []
    f = 0
    while B.n + full <= B.len:
        frac = [B.uint(bits) / float(1 << bits) for _ in range(3)]
        sgn = [B.uint(1) for _ in range(3)]
        a, b = frac[1], frac[2]
        c = 1.0 - a - b
        nrm = math.sqrt(a*a + b*b + c*c)
        h = frac[0] * (math.pi / 2.0)
        s = math.sin(h) / nrm if nrm > 1e-9 else 0.0
        q = [a*s, b*s, c*s, math.cos(h)]
        q = [-q[k] if sgn[k] else q[k] for k in range(3)] + [q[3]]
        keys.append((f, q))
        if B.n + 8 > B.len:
            break
        st = B.uint(8)
        if st == 0:
            break
        f += st
    return keys


def read_gani(data):
    if len(data) < 12:
        raise ValueError("gani corto")
    _sig, node_off, _size = struct.unpack_from("<III", data, 0)
    m = node_off + 0x70
    groups, nch, _timebase, frames, _unk = struct.unpack_from("<5I", data, m)
    if m + 20 + 4 * groups > len(data):
        raise ValueError("gani: cabecera de grupos fuera de rango")
    offs = struct.unpack_from("<%dI" % groups, data, m + 20)
    chans = []
    for o in offs:
        p = m + o
        if p + 8 > len(data):
            raise ValueError("gani: grupo fuera de rango")
        n = data[p + 4]
        for c in range(n):
            q = p + 8 + 8 * c
            if q + 8 > len(data):
                raise ValueError("gani: canal fuera de rango")
            a, ix, _tf, bs = struct.unpack_from("<IhBb", data, q)
            chans.append(dict(index=int(ix), bits=int(bs), off=q + int(a)))
    order = sorted(range(len(chans)), key=lambda i: chans[i]["off"])
    for k, i in enumerate(order):
        end = chans[order[k + 1]]["off"] if k + 1 < len(order) else len(data)
        chans[i]["size"] = end - chans[i]["off"]
    return dict(frames=int(frames), channels=chans)


def read_frig(data):
    if len(data) < 32:
        raise ValueError("frig corto")
    h = struct.unpack_from("<8I", data, 0)
    nunits, nchan = h[3], h[4]
    if 0x20 + 4 * nunits > len(data):
        raise ValueError("frig: tabla de unidades fuera de rango")
    offs = struct.unpack_from("<%dI" % nunits, data, 0x20)
    ends = list(offs[1:]) + [h[7]]
    units, ch0 = [], 0
    for o, e in zip(offs, ends):
        if o < 0 or e > len(data) or e < o or (e - o) % 2:
            raise ValueError("frig: unidad fuera de rango")
        u = struct.unpack_from("<%dH" % ((e - o) // 2), data, o)
        kind, _, nch, nb, pb, pu = u[:6]
        start = 8 if e - o == 32 else 24
        bones = list(u[start:start + nb]) if e - o == 32 else list(u[start:start + nb])
        units.append(dict(kind=kind, nch=nch, nbones=nb,
                          bones=bones, ch0=ch0))
        ch0 += nch
    if ch0 != nchan:
        raise ValueError("frig: canales %d != %d" % (ch0, nchan))
    return units


def channel_map(units, channels):
    kinds = {c["index"]: ("pos" if c["bits"] == 16 else "rot") for c in channels}
    out = {}
    for u in units:
        chs = range(u["ch0"], u["ch0"] + u["nch"])
        rots = [c for c in chs if kinds.get(c) == "rot"]
        poss = [c for c in chs if kinds.get(c) == "pos"]
        if u["nbones"] == 0:
            for c in rots:
                out[c] = ("rot", -1)
            for c in poss:
                out[c] = ("pos", -1)
            continue
        for c, b in zip(rots, u["bones"]):
            out[c] = ("rot", b)
        for c in poss:
            out[c] = ("pos", u["bones"][0] if u["nch"] == 2 else None)
    return out


def clip_rotations(path, ask_path, frig_path, frame=0):
    """Devuelve {bone_name: matriz 3x3 local} en el fotograma `frame`."""
    ask = read_ask(ask_path)
    g = open(path, "rb").read()
    G = read_gani(g)
    units = read_frig(open(frig_path, "rb").read())
    cmap = channel_map(units, G["channels"])
    rots = {}
    for c in G["channels"]:
        km = cmap.get(c["index"])
        if km is None or km[0] != "rot" or km[1] is None:
            continue
        data = g[c["off"]:c["off"] + c["size"]]
        keys = _decode_rot(data, c["bits"])
        if not keys:
            continue
        # clave exacta o anterior mas cercana (poses de 1 fotograma)
        if frame <= keys[0][0]:
            q = keys[0][1]
        elif frame >= keys[-1][0]:
            q = keys[-1][1]
        else:
            q = keys[0][1]
            for f, qq in keys:
                if f <= frame:
                    q = qq
                else:
                    break
        if 0 <= km[1] < len(ask):
            rots[ask[km[1]]["name"]] = q_to_mat(q)
    return rots


def rest_global(ask):
    G = []
    for i, b in enumerate(ask):
        L = np.eye(4)
        L[:3, 3] = b["pos"]
        p = b["parent"]
        if p >= i:
            raise ValueError("ask %s: padre %d no es anterior" % (b["name"], p))
        G.append(L if p < 0 else G[p] @ L)
    return G


def pose_global(ask, rots, frame=0):
    """FK del ask con sus rotaciones locales (resto identidad) en reposo."""
    G = []
    for i, b in enumerate(ask):
        L = np.eye(4)
        L[:3, :3] = rots.get(b["name"], np.eye(3))
        L[:3, 3] = b["pos"]
        p = b["parent"]
        G.append(L if p < 0 else G[p] @ L)
    return G


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ask", required=True, help="hand_anim_skel.ask")
    ap.add_argument("--frig", required=True, help="pes_human_hand_141203.frig")
    ap.add_argument("--gani", required=True, help="clip .gani (p. ej. normal.gani)")
    ap.add_argument("--frame", type=int, default=0)
    a = ap.parse_args(argv)
    try:
        ask = read_ask(a.ask)
        rots = clip_rotations(a.gani, a.ask, a.frig, a.frame)
        g = read_gani(open(a.gani, "rb").read())
    except (ValueError, OSError) as ex:
        ap.error(str(ex))
    print("ask=%d huesos  gani frames=%d  huesos con rot=%d" %
          (len(ask), g["frames"], len(rots)))
    for b in ask:
        R = rots.get(b["name"])
        if R is None:
            print("  %-22s (sin canal)" % b["name"])
        else:
            q = np.array([R[2, 1] - R[1, 2], R[0, 2] - R[2, 0],
                          R[1, 0] - R[0, 1], 1.0 + np.trace(R)])
            # matriz->cuaternion xyzw
            tr = np.trace(R)
            if tr > 0:
                s = math.sqrt(tr + 1.0) * 2
                q = [(R[2, 1]-R[1, 2])/s, (R[0, 2]-R[2, 0])/s,
                     (R[1, 0]-R[0, 1])/s, 0.25*s]
            else:
                i = int(np.argmax(np.diag(R)))
                if i == 0:
                    s = math.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2]) * 2
                    q = [0.25*s, (R[0, 1]+R[1, 0])/s, (R[0, 2]+R[2, 0])/s,
                         (R[2, 1]-R[1, 2])/s]
                elif i == 1:
                    s = math.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2]) * 2
                    q = [(R[0, 1]+R[1, 0])/s, 0.25*s, (R[1, 2]+R[2, 1])/s,
                         (R[0, 2]-R[2, 0])/s]
                else:
                    s = math.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1]) * 2
                    q = [(R[0, 2]+R[2, 0])/s, (R[1, 2]+R[2, 1])/s, 0.25*s,
                         (R[1, 0]-R[0, 1])/s]
            print("  %-22s q=(%+.5f %+.5f %+.5f %+.5f)" %
                  (b["name"], q[0], q[1], q[2], q[3]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
