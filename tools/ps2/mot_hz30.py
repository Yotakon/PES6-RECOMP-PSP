#!/usr/bin/env python3
"""Convierte .mot legacy (15 Hz, reflexion Y en los 19 huesos) a .mot PES6 30 Hz nativo.

Lee el .mot antiguo en espacio de modelo (read_mot_keys legacy=True), muestrea la
pose a 30 Hz densa (slerp de cuaterniones + interpolacion lineal de raiz) y escribe
el .mot conservando la convencion legacy de los 19 huesos (reflexion Y en todos),
que es la que el runtime decodifica sin deformar el modelo. Conserva la posicion
de raiz/mundo del clip de origen y su duracion
(max_time, limitada por el final de .root si existe o por --frames). No toca sidecars.

Uso:
  mot_hz30.py convert --feints SRC --out DST [--only ID ...] [--frames N]
  mot_hz30.py check --feints DIR
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
for p in (HERE, os.path.join(ROOT, "tools")):
    if p not in sys.path:
        sys.path.insert(0, p)

import fintas_skill as FS
import mot_root_fix as RF

MOT_HEADER = bytes.fromhex("1a00000552162a020000001c0000000000000000000000001c000000")
FPS = 30


def write_mot30(path, keys30):
    """keys30: [(frame30, root_model[3], [19 quats])] en espacio de modelo."""
    n = len(keys30)
    block_key0 = 0x1C
    table_rel = block_key0 + 164 * n
    max_time = keys30[-1][0] / float(FPS)
    out = bytearray(MOT_HEADER)
    block = bytearray()
    block += struct.pack("<III", 0x20011119, 0x20000002, 0)
    block[8:12] = struct.pack("<f", max_time)
    block += struct.pack("<II", 1, table_rel)
    block += b"\x00" * 8
    for _f30, rp, qs in keys30:
        def q16(q, refl):
            if refl:
                q = [-q[0], q[1], -q[2], q[3]]
            vals = [max(-32767, min(32767, int(round(x * 32767.0)))) for x in q]
            return struct.pack("<4h", *vals)
        key = bytearray()
        key += q16(qs[0], True)
        key += struct.pack("<3f", float(rp[0]), -float(rp[1]), float(rp[2]))
        for j in range(1, 19):
            key += q16(qs[j], True)   # convencion legacy: reflexion Y tambien en hijos
        assert len(key) == 164
        block += key
    block += struct.pack("<I", n)
    for j in range(n - 1):
        t = keys30[j + 1][0] / float(FPS)
        block += struct.pack("<fI", t, block_key0 + 164 * j)
    block += struct.pack("<fI", 0.0, block_key0 + 164 * (n - 1))
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    open(path, "wb").write(bytes(out) + bytes(block))


def sample_pose(keys, t):
    if t <= keys[0][0]:
        return [float(x) for x in keys[0][1]], list(keys[0][2])
    if t >= keys[-1][0]:
        return [float(x) for x in keys[-1][1]], list(keys[-1][2])
    lo, hi = 0, len(keys) - 1
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if keys[mid][0] <= t:
            lo = mid
        else:
            hi = mid
    t0, r0, q0 = keys[lo]
    t1, r1, q1 = keys[hi]
    k = (t - t0) / (t1 - t0) if t1 > t0 else 0.0
    rp = [r0[j] + (r1[j] - r0[j]) * k for j in range(3)]
    qs = [FS.qslerp(q0[j], q1[j], k) for j in range(19)]
    return rp, qs


def lock_root_yaw(keys):
    """Quita el giro vertical (yaw) de la raiz relativo a la primera clave, conservando
    pitch/roll: evita que la croqueta gire bruscamente al personaje en el port."""
    def qmul(a, b):
        ax, ay, az, aw = a; bx, by, bz, bw = b
        return [aw*bx + ax*bw + ay*bz - az*by,
                aw*by - ax*bz + ay*bw + az*bx,
                aw*bz + ax*by - ay*bx + az*bw,
                aw*bw - ax*bx - ay*by - az*bz]
    def qconj(q): return [-q[0], -q[1], -q[2], q[3]]
    if not keys:
        return keys
    q0 = keys[0][2][0]
    out = []
    for f, rp, qs in keys:
        q = FS.qnorm(qs[0])
        qrel = FS.qnorm(qmul(qconj(q0), q))
        tw = FS.qnorm([0.0, qrel[1], 0.0, qrel[3]])
        swing = FS.qnorm(qmul(qrel, qconj(tw)))
        qnew = FS.qnorm(qmul(q0, swing))
        qs = [qnew] + qs[1:]
        out.append((f, rp, qs))
    return out


def convert_one(src, dst, max_frames=None):
    max_time, keys = RF.read_mot_keys(src, legacy=True)
    frames = int(round(max_time * 60.0))
    root_path = src + ".root"
    if os.path.isfile(root_path):
        rows = FS.read_table(root_path, 3)
        if rows:
            frames = min(frames, int(round(rows[-1][0])))
    if max_frames is not None:
        frames = min(frames, int(max_frames))
    if frames % 2:
        frames -= 1
    n = frames // 2 + 1
    keys30 = []
    prev = [None] * 19
    for i in range(n):
        t = i / float(FPS)
        rp, qs = sample_pose(keys, t)
        for j in range(19):
            q = FS.qnorm(qs[j])
            if prev[j] is not None and sum(prev[j][c] * q[c] for c in range(4)) < 0.0:
                q = [-x for x in q]
            prev[j] = q
            qs[j] = q
        keys30.append((i, rp, qs))
    if os.path.basename(src).startswith("doble_toque"):
        keys30 = lock_root_yaw(keys30)
    write_mot30(dst, keys30)
    return max_time, frames, len(keys), n


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("convert")
    c.add_argument("--feints", required=True)
    c.add_argument("--out", required=True)
    c.add_argument("--only", action="append", default=[])
    c.add_argument("--frames", type=int, default=None)
    ch = sub.add_parser("check")
    ch.add_argument("--feints", required=True)
    a = ap.parse_args()
    if a.cmd == "convert":
        os.makedirs(a.out, exist_ok=True)
        ids = a.only or FS.MOVE_ORDER
        for mid in ids:
            meta = FS.MOVES[mid]
            src = os.path.join(a.feints, meta["file"])
            if not os.path.isfile(src):
                print("SKIP %-24s falta %s" % (mid, src))
                continue
            dst = os.path.join(a.out, meta["file"])
            mt, fr, oldn, newn = convert_one(src, dst, a.frames)
            print("OK   %-24s %.4fs -> %d frames (30 Hz, %d claves; antes %d)" %
                  (mid, fr / 60.0, fr, newn, oldn))
        return 0
    bad = 0
    for mid in FS.MOVE_ORDER:
        p = os.path.join(a.feints, FS.MOVES[mid]["file"])
        try:
            mt, keys = FS.read_mot(p)
            hz = FS.mot_motion_fps(p)
            ok = hz == 30 and abs(mt * FPS - round(mt * FPS)) < 1e-3
            print("%s %-24s fps=%s keys=%d max_time=%.4f" % ("OK  " if ok else "FAIL", mid, hz, len(keys), mt))
            if not ok:
                bad += 1
        except Exception as e:
            print("FAIL %-24s %s" % (mid, e)); bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
