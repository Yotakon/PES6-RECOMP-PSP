#!/usr/bin/env python3
"""Lector propio de animaciones .mtar/.gani de PES 2021 (decodificacion exacta del motor).

Formulas sacadas con Ghidra de PES2021.exe (documentadas en docs/95-fintas-skillclip.md §21):
  - rotacion (0x1423ba9d0): 3 campos de `bits` bits (12/20) + 3 bits de signo por clave.
    fraccion = raw / ((1<<bits)-1); eje = (a, b, 1-a-b) normalizado; angulo = frac0 * pi/2;
    q = (eje*sin(angulo) con signos, cos(angulo)).
  - traslacion (0x1423ba740/0x1423ba170): claves half-float (48 bits) + 1 byte de paso;
    la conversion del motor (0x1423ba170) da exactamente half / 128.0 (metros).
  - claves dispersas: el byte de paso es el salto de cuadros a la siguiente clave; las
    claves faltantes se interpolan (slerp en rotacion, lineal en traslacion).

Uso:
  pes2021_gani.py list MTAR [--grep TEXTO]
  pes2021_gani.py export MTAR --name CLIP --skeleton body_anim_skel.ask \
      --rig body_skel.frig --out CLIP.json [--dense]
  pes2021_gani.py selftest
"""
import argparse
import json
import math
import os
import struct
import sys

# StrCode32 de Fox Engine (CityHash64 con semillas; vectores: run_2_0=1914981404)
_M = 0xFFFFFFFFFFFFFFFF
_K0, _K1, _K2, _K3 = 0xc3a5c85c97cb3127, 0xb492b66fbe98f273, 0x9ae16a3b2f90404f, 0xc949d7c7509e6557


def _f64(s, i):
    return struct.unpack_from("<Q", s, i)[0]


def _f32(s, i):
    return struct.unpack_from("<I", s, i)[0]


def _rot(v, n):
    return v if n == 0 else ((v >> n) | (v << (64 - n))) & _M


def _rot1(v, n):
    return ((v >> n) | (v << (64 - n))) & _M


def _smix(v):
    return v ^ (v >> 47)


def _h16(u, v):
    km = 0x9ddfea08eb382d69
    a = ((u ^ v) * km) & _M
    a ^= a >> 47
    b = ((v ^ a) * km) & _M
    b ^= b >> 47
    return (b * km) & _M


def _l0_16(s, n):
    if n > 8:
        a = _f64(s, 0)
        b = _f64(s, n - 8)
        return _h16(a, _rot1((b + n) & _M, n)) ^ b
    if n >= 4:
        a = _f32(s, 0)
        return _h16((n + (a << 3)) & _M, _f32(s, n - 4))
    if n > 0:
        a, b, c = s[0], s[n >> 1], s[n - 1]
        y = (a + (b << 8)) & 0xFFFFFFFF
        z = (n + (c << 2)) & 0xFFFFFFFF
        return (_smix(((y * _K2) ^ (z * _K3)) & _M) * _K2) & _M
    return _K2


def _l17_32(s, n):
    a = (_f64(s, 0) * _K1) & _M
    b = _f64(s, 8)
    c = (_f64(s, n - 8) * _K2) & _M
    d = (_f64(s, n - 16) * _K0) & _M
    return _h16((_rot((a - b) & _M, 43) + _rot(c, 30) + d) & _M,
                (a + _rot(b ^ _K3, 20) - c + n) & _M)


def _l33_64(s, n):
    z = _f64(s, 24)
    a = (_f64(s, 0) + ((n + _f64(s, n - 16)) * _K0)) & _M
    b = _rot((a + z) & _M, 52)
    c = _rot(a, 37)
    a = (a + _f64(s, 8)) & _M
    c = (c + _rot(a, 7)) & _M
    a = (a + _f64(s, 16)) & _M
    vf = (a + z) & _M
    vs = (b + _rot(a, 31) + c) & _M
    a = (_f64(s, 16) + _f64(s, n - 32)) & _M
    z = _f64(s, n - 8)
    b = _rot((a + z) & _M, 52)
    c = _rot(a, 37)
    a = (a + _f64(s, n - 24)) & _M
    c = (c + _rot(a, 7)) & _M
    a = (a + _f64(s, n - 16)) & _M
    wf = (a + z) & _M
    ws = (b + _rot(a, 31) + c) & _M
    r = _smix(((vf + ws) * _K2 + (wf + vs) * _K0) & _M)
    return (_smix((r * _K0 + vs) & _M) * _K2) & _M


def _weak(s, i, a, b):
    w, x, y, z = _f64(s, i), _f64(s, i + 8), _f64(s, i + 16), _f64(s, i + 24)
    a = (a + w) & _M
    b = _rot((b + a + z) & _M, 21)
    c = a
    a = (a + x + y) & _M
    b = (b + _rot(a, 44)) & _M
    return (a + z) & _M, (b + c) & _M


def _city64(s):
    n = len(s)
    if n <= 16:
        return _l0_16(s, n)
    if n <= 32:
        return _l17_32(s, n)
    if n <= 64:
        return _l33_64(s, n)
    x = _f64(s, n - 40)
    y = (_f64(s, n - 16) + _f64(s, n - 56)) & _M
    z = _h16((_f64(s, n - 48) + n) & _M, _f64(s, n - 24))
    v = _weak(s, n - 64, n, z)
    w = _weak(s, n - 32, (y + _K1) & _M, x)
    x = (x * _K1 + _f64(s, 0)) & _M
    ln = (n - 1) & ~63
    i = 0
    while True:
        x = (_rot((x + y + v[0] + _f64(s, i + 8)) & _M, 37) * _K1) & _M
        y = (_rot((y + v[1] + _f64(s, i + 48)) & _M, 42) * _K1) & _M
        x ^= w[1]
        y = (y + v[0] + _f64(s, i + 40)) & _M
        z = (_rot((z + w[0]) & _M, 33) * _K1) & _M
        v = _weak(s, i, (v[1] * _K1) & _M, (x + w[0]) & _M)
        w = _weak(s, i + 32, (z + w[1]) & _M, (y + _f64(s, i + 16)) & _M)
        z, x = x, z
        i += 64
        ln -= 64
        if ln == 0:
            break
    return _h16((_h16(v[0], w[0]) + _smix(y) * _K1 + z) & _M,
                (_h16(v[1], w[1]) + x) & _M)


def _strcode32(text):
    b = text.encode()
    seed1 = ((b[0] << 16) + len(b)) if b else 0
    s = b + b"\0"
    seed2 = _h16((_city64(s) - _K2) & _M, seed1)
    return seed2 & 0xFFFFFFFF


# ------------------------------ contenedores ---------------------------------

def read_mtar(data):
    sig, count, nbones, nchan = struct.unpack_from("<IIHH", data, 0)
    ents = []
    for i in range(count):
        h, idx, addr, size = struct.unpack_from("<IiII", data, 0x20 + 16 * i)
        ents.append({"hash": h, "id": idx, "addr": addr, "size": size})
    return {"sig": sig, "count": count, "bones": nbones, "channels": nchan, "entries": ents}


def read_gani(g):
    sig, node_off, size = struct.unpack_from("<III", g, 0)
    if sig != 0x0BFCA2D2:
        raise ValueError("gani: firma 0x%08X" % sig)
    m = node_off + 0x70
    groups, nch, timebase, frames, unk = struct.unpack_from("<5I", g, m)
    if m + 20 + 4 * groups > len(g):
        raise ValueError("gani: cabecera de grupos fuera de rango")
    offs = struct.unpack_from("<%dI" % groups, g, m + 20)
    chans = []
    for o in offs:
        p = m + o
        if p + 8 > len(g):
            raise ValueError("gani: grupo fuera de rango")
        th = struct.unpack_from("<I", g, p)[0]
        n = g[p + 4]
        for c in range(n):
            q = p + 8 + 8 * c
            if q + 8 > len(g):
                raise ValueError("gani: canal fuera de rango")
            a, ix, tf, bs = struct.unpack_from("<IhBb", g, q)
            chans.append({"index": ix, "track": th, "flags": tf & 0xFF,
                          "bits": bs, "off": q + a})
    order = sorted(range(len(chans)), key=lambda i: chans[i]["off"])
    for k, i in enumerate(order):
        end = chans[order[k + 1]]["off"] if k + 1 < len(order) else len(g)
        chans[i]["size"] = end - chans[i]["off"]
    return {"frames": frames, "timebase": timebase, "unk": unk,
            "groups": groups, "channels": chans}


# ------------------------------ bitstream ------------------------------------

class Bits:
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


def half_engine(h):
    """Half-float de gani -> float como PES2021.exe 0x1423ba170 (half/128)."""
    u = h & 0xFFFF
    exp = u & 0x7C00
    if exp != 0:
        exp = ((exp + 0x1A400) * 0x2000) & 0xFFFFFFFF
    bits = (((u & 0x3FF) << 13) | exp | ((u & 0x8000) << 16)) & 0xFFFFFFFF
    return struct.unpack("<f", struct.pack("<I", bits))[0]


def decode_rot(data, bits):
    """Claves (frame, q[4]) de un canal de rotacion; q en convencion del gani."""
    B = Bits(data)
    keys = []
    f = 0
    full = 3 * bits + 3
    den = float((1 << bits) - 1)
    while B.n + full <= B.len:
        raw = [B.uint(bits), B.uint(bits), B.uint(bits)]
        sgn = [B.uint(1), B.uint(1), B.uint(1)]
        a = raw[1] / den
        b = raw[2] / den
        c = 1.0 - a - b
        n = math.sqrt(a * a + b * b + c * c)
        if n < 1e-12:
            n = 1.0
        ang = raw[0] / den * (math.pi / 2.0)
        s = math.sin(ang) / n
        x, y, z = a * s, b * s, c * s
        q = [-x if sgn[0] else x, -y if sgn[1] else y, -z if sgn[2] else z,
             math.cos(ang)]
        keys.append((f, q))
        if B.n + 8 > B.len:
            break
        st = B.uint(8)
        if st == 0:
            break
        f += st
    return keys


def decode_pos(data):
    """Claves (frame, v[3]) de un canal de traslacion (half-float /128)."""
    keys = []
    p = 0
    f = 0
    while p + 6 <= len(data):
        vals = [half_engine(struct.unpack_from("<H", data, p + 2 * i)[0]) for i in range(3)]
        keys.append((f, vals))
        p += 6
        if p >= len(data):
            break
        st = struct.unpack_from("<b", data, p)[0]
        p += 1
        if st <= 0:
            break
        f += st
    return keys


# ------------------------------ rig / huesos ---------------------------------

def read_ask(data):
    ver, count = struct.unpack_from("<ii", data, 0)
    if ver != 1:
        raise ValueError("ask v%d no soportada" % ver)
    bones = []
    p = 8
    for _ in range(count):
        no, par = struct.unpack_from("<ii", data, p + 4)
        pos = struct.unpack_from("<3f", data, p + 12)
        rot = struct.unpack_from("<4f", data, p + 28)
        s = p + 4 + no
        nm = data[s:data.index(b"\0", s)].decode("ascii", "replace")
        bones.append({"name": nm, "parent": par, "pos": list(pos), "rot": list(rot)})
        p += 44
    return bones


def read_frig(data):
    h = struct.unpack_from("<8I", data, 0)
    n_units, n_chan = h[3], h[4]
    offs = struct.unpack_from("<%dI" % n_units, data, 0x20)
    ends = list(offs[1:]) + [h[7]]
    units = []
    ch0 = 0
    for o, e in zip(offs, ends):
        u = struct.unpack_from("<%dH" % ((e - o) // 2), data, o)
        kind, _, nch, nb, pb, pu = u[:6]
        start = 8 if e - o == 32 else 24
        units.append({"kind": kind, "nch": nch, "bones": list(u[start:start + nb]), "ch0": ch0})
        ch0 += nch
    if ch0 != n_chan:
        raise ValueError("frig: canales %d != %d" % (ch0, n_chan))
    return units


def channel_map(units, channels):
    kinds = {c["index"]: ("pos" if c["bits"] == 16 else "rot") for c in channels}
    out = {}
    for u in units:
        chs = range(u["ch0"], u["ch0"] + u["nch"])
        rots = [c for c in chs if kinds.get(c) == "rot"]
        poss = [c for c in chs if kinds.get(c) == "pos"]
        if not u["bones"]:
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


def clip_sparse(g, cmap, names):
    G = read_gani(g)
    tracks = {}
    root = {}
    for c in G["channels"]:
        km = cmap.get(c["index"])
        if km is None or km[1] is None:
            continue
        kind, bone = km
        data = g[c["off"]:c["off"] + c["size"]]
        if kind == "pos":
            keys = [[f] + list(v) for f, v in decode_pos(data)]
        else:
            keys = [[f] + list(q) for f, q in decode_rot(data, c["bits"])]
        dst = root if bone == -1 else tracks.setdefault(names[bone], {})
        dst[kind] = keys
    return {"frames": G["frames"], "fps": 30.0, "duration": G["frames"] / 30.0,
            "root": root, "tracks": tracks}


def find_clip(mtar_path, name):
    data = open(mtar_path, "rb").read()
    m = read_mtar(data)
    h = _strcode32(name)
    for e in m["entries"]:
        if e["hash"] == h:
            return data[e["addr"]:e["addr"] + e["size"]], e
    raise SystemExit("clip %r no esta en %s" % (name, mtar_path))


# ------------------------------ muestreo -------------------------------------

def sample(keys, frame, rotation=False):
    if not keys:
        return None
    if frame <= keys[0][0]:
        v = list(keys[0][1:])
    elif frame >= keys[-1][0]:
        v = list(keys[-1][1:])
    else:
        v = None
        for a, b in zip(keys, keys[1:]):
            if a[0] <= frame <= b[0]:
                t = (frame - a[0]) / float(max(1, b[0] - a[0]))
                if rotation:
                    # slerp exacto
                    qa = a[1:5]
                    qb = b[1:5]
                    d = sum(x * y for x, y in zip(qa, qb))
                    if d < 0.0:
                        qb = [-x for x in qb]
                        d = -d
                    d = max(-1.0, min(1.0, d))
                    if d > 0.9995:
                        v = [qa[i] + (qb[i] - qa[i]) * t for i in range(4)]
                    else:
                        th = math.acos(d)
                        sn = math.sin(th)
                        wa = math.sin((1 - t) * th) / sn
                        wb = math.sin(t * th) / sn
                        v = [qa[i] * wa + qb[i] * wb for i in range(4)]
                else:
                    v = [a[i] + (b[i] - a[i]) * t for i in range(1, len(a))]
                break
        if v is None:
            v = list(keys[-1][1:])
    if rotation:
        n = math.sqrt(sum(x * x for x in v))
        if n > 1e-12:
            v = [x / n for x in v]
    return v


def cmd_list(a):
    data = open(a.mtar, "rb").read()
    m = read_mtar(data)
    print("mtar %s: %d clips" % (os.path.basename(a.mtar), m["count"]))
    for e in m["entries"]:
        if a.grep and a.grep.lower() not in str(e["id"]).lower():
            continue
        print("  id=%-6d hash=%-10d size=%d" % (e["id"], e["hash"], e["size"]))


def cmd_export(a):
    g, e = find_clip(a.mtar, a.name)
    skel = read_ask(open(a.skeleton, "rb").read())
    rig = read_frig(open(a.rig, "rb").read())
    names = [b["name"] for b in skel]
    G = read_gani(g)
    cmap = channel_map(rig, G["channels"])
    clip = clip_sparse(g, cmap, names)
    clip["name"] = a.name
    if a.dense:
        n = clip["frames"] + 1
        def dense(keys, rot):
            return [[f] + list(sample(keys, f, rot)) for f in range(n)] if keys else []
        for t in clip["tracks"].values():
            for k in list(t):
                t[k] = dense(t[k], k == "rot")
        for k in list(clip["root"]):
            clip["root"][k] = dense(clip["root"][k], k == "rot")
    with open(a.out, "w", encoding="utf-8") as fh:
        json.dump(clip, fh, separators=(",", ":"))
    print("OK %s: %d cuadros, %d huesos -> %s" % (a.name, clip["frames"], len(clip["tracks"]), a.out))


def cmd_selftest(a):
    # half->float del motor (Ghidra 0x1423ba170): 0x5c16 (261.5 half) -> 2.04296875
    assert abs(half_engine(0x5C16) - 2.04296875) < 1e-7
    assert abs(half_engine(0x494B) - 0.08270263671875) < 1e-7
    # rotacion 12 bits: raw=(den/2,0,0), signos=(0,1,0) -> q=(0,-sin45,0,cos45)
    bits = 12
    den = (1 << bits) - 1
    raw = [den // 2, 0, 0]
    sgn = [0, 0, 1]
    vals = []
    for v in raw:
        vals += [(v >> i) & 1 for i in range(bits)]
    vals += sgn
    vals += [0] * 8  # paso 0 (fin)
    data = bytearray((len(vals) + 7) // 8)
    for i, b in enumerate(vals):
        data[i >> 3] |= (b & 1) << (i & 7)
    k = decode_rot(bytes(data), bits)
    assert k and abs(k[0][1][0]) < 1e-6
    assert abs(k[0][1][2] + math.sin(math.pi / 4)) < 1e-3
    assert abs(k[0][1][3] - math.cos(math.pi / 4)) < 1e-3
    assert _strcode32("run_2_0") == 1914981404
    print("selftest OK")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("list")
    p.add_argument("mtar")
    p.add_argument("--grep", default="")
    p.set_defaults(func=cmd_list)
    p = sub.add_parser("export")
    p.add_argument("mtar")
    p.add_argument("--name", required=True)
    p.add_argument("--skeleton", required=True)
    p.add_argument("--rig", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--dense", action="store_true")
    p.set_defaults(func=cmd_export)
    p = sub.add_parser("selftest")
    p.set_defaults(func=cmd_selftest)
    a = ap.parse_args()
    return a.func(a) or 0


if __name__ == "__main__":
    sys.exit(main())
