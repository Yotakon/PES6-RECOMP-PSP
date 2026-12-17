#!/usr/bin/env python3
"""Importa animaciones de PES 6 PS2 (0_text.afs) a un modelo P6M, SIN recortar ni reducir.

Formato origen (docs de PES-PSP kitserver11/docs/pes6_animaciones_ps2.md y
mapa_0text_ps2.md, lector de Dmitri's PES 5/6 AFS Editor): cada hoja de animacion
contiene un bloque 0x20011119 con N fotogramas de 164 B:
  4 int16  cuaternion de raiz      (x,y,z,w)
  3 float32 posicion de raiz       (x, y, z; la y va negada en el fichero)
  18 x 4 int16 cuaterniones de huesos 1..18 (locales absolutos)
La tabla de la cola esta en offsetToAnim+offsetToKeyframes: u32 N + N pares
(tiempo f32, desplazamiento u32). La duracion es max_time (cabecera +8) y el paso
real es max_time/(N-1) (30 claves/s en los cuerpos PES 6).

Uso:
  pes6_anim_to_p6m.py scan 0_text.afs [--entry ID] [--json SALIDA.json]
  pes6_anim_to_p6m.py add CUERPO.p6m 0_text.afs SALIDA.p6m --entry 66[,67...]
                       [--child N] [--name NOMBRE] [--keep-y]

`add` incorpora TODOS los fotogramas (N claves completas por hueso, 0 reduccion) a
ANIM del P6M: canales de rotacion para los huesos 0..18 y traslacion de la raiz
(hueso 0); `--keep-y` no niega la Y de la posicion de raiz (por defecto se niega,
como espera el esqueleto del modelo). `--child N` elige la hoja N de cada entrada
(0 = primera); si no se da, se importan todas las hojas de animacion de la entrada.
"""
import argparse
import json
import math
import mmap
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

A = 0x20011119
C = 0x29843918
SIG_FOLDER = 0x00000600
SIG_CFOLDER = 0x00010600
SIG_CFILE = 0x00010000
SIG_TXS = 0x00000200
SIG_CTEX = 0x00010300
HEADER = 32
MASK = 0xFFFFFFFF
FRAME_BYTES = 164


def u32(b, o=0):
    return struct.unpack_from("<I", b, o)[0]


def salt_terms(variant, keys):
    k1, k2, k3, k4 = keys
    if variant == "v6":
        return ((32, (k4 + k3) & 769103276),
                (36, (k4 - k2) & 1565850744),
                (44, ((k2 & 4155881025) + k1) & MASK),
                (52, (k1 - (k3 & 2027225445)) & MASK))
    return ((32, (k4 + k3) & 587903998),
            (40, ((k2 & 4272503026) + k1) & MASK),
            (44, (k4 - k2) & 2316347002),
            (60, (k1 - (k3 & 933903343)) & MASK))


def apply_salt(buf, terms):
    b = bytearray(buf)
    for off, val in terms:
        if off + 4 <= len(b):
            struct.pack_into("<I", b, off, u32(b, off) ^ val)
    return bytes(b)


def decompress_payload(raw):
    if len(raw) < HEADER:
        return None
    csize = u32(raw, 4)
    if csize < 8 or HEADER + csize > len(raw):
        return None
    keys = struct.unpack_from("<4I", raw, 16)
    candidates = [("none", raw)]
    if any(keys):
        candidates.append(("v6", apply_salt(raw, salt_terms("v6", keys))))
        candidates.append(("v5", apply_salt(raw, salt_terms("v5", keys))))
    for variant, work in candidates:
        body = work[HEADER:HEADER + csize]
        if raw[2]:
            try:
                return variant, zlib.decompress(body)
            except zlib.error:
                continue
        return variant, body
    return None


def directory_children(payload):
    if len(payload) < 8:
        return []
    num, oo = struct.unpack_from("<II", payload, 0)
    if num == 0 or num > 8192 or oo < 8 or oo + 4 * num > len(payload):
        return []
    offs = [u32(payload, oo + 4 * i) for i in range(num)]
    nz = [o for o in offs if o]
    out = []
    for i, o in enumerate(nz):
        end = nz[i + 1] if i + 1 < len(nz) else len(payload)
        if o < len(payload):
            out.append((o, payload[o:end]))
    return out


def walk_leaves(data, depth=0, out=None):
    if out is None:
        out = []
    if len(out) >= 200000 or depth > 10 or len(data) < 4:
        out.append(("data", data))
        return out
    sig = u32(data)
    if sig in (SIG_TXS, SIG_CTEX):
        return out
    if sig in (SIG_FOLDER, SIG_CFOLDER, SIG_CFILE):
        got = decompress_payload(data)
        if got is None:
            out.append(("data", data))
            return out
        _, body = got
        if sig in (SIG_FOLDER, SIG_CFOLDER):
            for _, child in directory_children(body):
                walk_leaves(child, depth + 1, out)
        else:
            out.append(("cfile", body))
    else:
        out.append(("data", data))
    return out


def detect_variant(data):
    if len(data) >= 4 and u32(data) == A:
        return "pes4", 0, 0
    for name, a_at, c_at in (("pes6", 24, 22), ("pes5", 20, 18)):
        if len(data) < a_at + 2 or len(data) < c_at + 2:
            continue
        a = struct.unpack_from("<H", data, a_at)[0]
        c = struct.unpack_from("<H", data, c_at)[0]
        if a and a + 4 <= len(data) and u32(data, a) == A:
            return name, a, c
        if not a and c and c + 12 <= len(data):
            num, oo = struct.unpack_from("<II", data, c)
            if 1 <= num <= 64 and oo == 8:
                first = u32(data, c + 8)
                if c + first + 4 <= len(data) and u32(data, c + first) == C:
                    return name, None, c
    return None


def describe_leaf(data):
    d = detect_variant(data)
    if d is None:
        return None
    variant, ao, co = d
    a = {"variant": variant, "anim_offset": ao, "cluster_offset": co}
    if ao is None:
        a.update(kind="clusters-only")
        return a
    if ao + 20 > len(data):
        return None
    flags = u32(data, ao + 4)
    tt = (flags >> 28) & 15
    a.update(flags=flags, transform_type=tt, compressed=bool(flags & 2), looped=bool(flags & 1),
             max_time=struct.unpack_from("<f", data, ao + 8)[0])
    kf = u32(data, ao + 16)
    if ao + kf + 4 > len(data):
        a["kind"] = "truncated"
        return a
    count = u32(data, ao + kf)
    a["keyframes"] = count
    if 0 < count <= 100000:
        base = ao + kf - FRAME_BYTES * count
        if base >= ao + 28:
            a["frames_offset"] = base
            a["stride"] = FRAME_BYTES
            a["tails"] = []
            bad = 0
            for i in range(count):
                pos = ao + kf + 4 + 8 * i
                if pos + 8 > len(data):
                    bad += 1
                    break
                t, off = struct.unpack_from("<fI", data, pos)
                if i < count - 1:
                    if off != 0x1C + FRAME_BYTES * i:
                        bad += 1
                elif off != 0x1C + FRAME_BYTES * (count - 1):
                    bad += 1
                if not math.isfinite(t):
                    bad += 1
            a["tail_ok"] = (bad == 0)
            a["fps"] = (count - 1) / a["max_time"] if count > 1 and a["max_time"] > 0 else 0.0
            a["bones"] = 19
    if co:
        try:
            a["clusters"] = u32(data, co) if 0 < u32(data, co) <= 64 else 0
        except struct.error:
            a["clusters"] = 0
    return a


def entry_clips(mm, entry):
    count = u32(mm, 4)
    if entry < 0 or entry >= count:
        raise ValueError("entrada %d fuera de rango (0..%d)" % (entry, count - 1))
    off, size = struct.unpack_from("<II", mm, 8 + 8 * entry)
    if size < 4 or off + size > len(mm):
        raise ValueError("entrada %d vacia/fuera del AFS" % entry)
    data = mm[off:off + size]
    sig = u32(data)
    if sig in (SIG_FOLDER, SIG_CFOLDER):
        leaves = [leaf for _, leaf in walk_leaves(data)]
    else:
        leaves = [data]
    out = []
    child = 0
    for leaf in leaves:
        info = describe_leaf(leaf)
        if not info:
            continue
        info["entry"] = entry
        info["child"] = child
        info["leaf"] = leaf
        out.append(info)
        child += 1
    return out


def unit_quat(vals, scale=32767.0):
    q = [vals[0] / scale, vals[1] / scale, vals[2] / scale, vals[3] / scale]
    l = math.sqrt(sum(x * x for x in q))
    if l < 1e-9:
        return [0.0, 0.0, 0.0, 1.0]
    return [x / l for x in q]


def decode_anim(leaf, info, name, keep_y=False):
    """Decodifica TODOS los fotogramas de una hoja PES6 tipo2 a dict ANIM de p6m_lib."""
    if info.get("variant") != "pes6" or info.get("transform_type") != 2 or info.get("stride") != FRAME_BYTES:
        raise ValueError("solo se soporta variante PES6 tipo 2 stride 164 (es %s tipo %s stride %s)" % (
            info.get("variant"), info.get("transform_type"), info.get("stride")))
    if info.get("kind") or not info.get("tail_ok"):
        raise ValueError("hoja con cabecera/cola de fotogramas invalida")
    n = int(info["keyframes"])
    if n <= 0:
        raise ValueError("sin fotogramas")
    base = int(info["frames_offset"])
    ao = int(info["anim_offset"])
    kf = u32(leaf, ao + 16)
    if base < 0 or base + FRAME_BYTES * n > len(leaf):
        raise ValueError("fotogramas fuera de la hoja")
    duration = float(info["max_time"])
    if not math.isfinite(duration) or duration < 0:
        raise ValueError("max_time invalido")
    if n > 1 and duration > 0:
        step = duration / (n - 1)
    else:
        step = 0.0
    times = [i * step for i in range(n)]
    root_pos = []
    root_q = []
    bone_q = [[] for _ in range(18)]
    for fi in range(n):
        p = base + FRAME_BYTES * fi
        rp = struct.unpack_from("<3f", leaf, p + 8)
        if not all(math.isfinite(x) for x in rp):
            raise ValueError("posicion de raiz no finita en fotograma %d" % fi)
        root_pos.append((rp[0], rp[1] if keep_y else -rp[1], rp[2]))
        rq = unit_quat(struct.unpack_from("<4h", leaf, p))
        if not keep_y:
            # el mundo de la animacion PS2 tiene la Y invertida respecto al modelo:
            # reflexion en Y sobre la rotacion de raiz (conjugacion); hijos ya en local
            rq = [-rq[0], rq[1], -rq[2], rq[3]]
        root_q.append(rq)
        for j in range(18):
            bone_q[j].append(unit_quat(struct.unpack_from("<4h", leaf, p + 20 + 8 * j)))
    channels = [{
        "bone": 0, "path": 0, "nkeys": n, "times": times,
        "vals": [v for pos in root_pos for v in (pos[0], pos[1], pos[2], 1.0)],
    }, {
        "bone": 0, "path": 1, "nkeys": n, "times": times,
        "vals": [v for q in root_q for v in q],
    }]
    for j in range(18):
        channels.append({
            "bone": j + 1, "path": 1, "nkeys": n, "times": times,
            "vals": [v for q in bone_q[j] for v in q],
        })
    anim = {"name": name, "duration": duration, "fps": 30.0, "channels": channels}
    return anim


def cmd_scan(a):
    f = open(a.afs, "rb")
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    entries = [a.entry] if a.entry is not None else range(u32(mm, 4))
    res = []
    for e in entries:
        try:
            clips = entry_clips(mm, e)
        except Exception:
            continue
        for c in clips:
            if c.get("kind") or not c.get("keyframes"):
                continue
            item = {k: c[k] for k in ("entry", "child", "variant", "transform_type", "keyframes",
                                       "max_time", "fps", "bones", "clusters") if k in c}
            res.append(item)
    mm.close()
    for c in res[:a.limit] if a.limit else res:
        print("entrada %d hoja %d  %s tipo=%s  %d fotogramas  %.2f s  %.2f fps  huesos=%s" % (
            c["entry"], c["child"], c["variant"], c["transform_type"], c.get("keyframes", 0),
            c.get("max_time", 0), c.get("fps", 0), c.get("bones", "?")))
    if len(res) > (a.limit or len(res)):
        print("... (%d mas)" % (len(res) - a.limit))
    if a.json:
        json.dump(res, open(a.json, "w", encoding="utf-8"), indent=1)
        print("JSON: %s (%d animaciones)" % (a.json, len(res)))


def cmd_add(a):
    model = P6M.read_p6m_file(a.model)
    if len(model.get("bones", [])) < 19:
        sys.exit("el modelo %s tiene %d huesos; se necesitan al menos 19 (SKEL PS2)" % (
            a.model, len(model.get("bones", []))))
    entries = []
    for tok in a.entry:
        for part in str(tok).split(","):
            if part.strip():
                entries.append(int(part, 0))
    if not entries:
        sys.exit("falta --entry")
    f = open(a.afs, "rb")
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    selected = []
    for e in entries:
        clips = entry_clips(mm, e)
        for c in clips:
            if c.get("kind") or not c.get("keyframes"):
                continue
            if a.child is not None and c["child"] != a.child:
                continue
            selected.append(c)
    if not selected:
        sys.exit("no hay animaciones en las entradas indicadas")
    if a.name and len(selected) != 1:
        sys.exit("--name solo se puede usar cuando se importa una unica animacion")
    anims = model.setdefault("anims", [])
    added = []
    for c in selected:
        name = a.name if a.name else "ps2_e%d_%d" % (c["entry"], c["child"])
        anim = decode_anim(c["leaf"], c, name, keep_y=a.keep_y)
        # reemplaza si ya existe ese nombre
        for i, old in enumerate(anims):
            if old.get("name") == name:
                anims[i] = anim
                break
        else:
            anims.append(anim)
        added.append((name, anim["duration"], len(anim["channels"][0]["times"])))
    model["profile"] = P6M.PROFILE_FULL
    P6M.write_p6m(a.output, model)
    chk = P6M.read_p6m_file(a.output)
    byname = {x["name"]: x for x in chk.get("anims", [])}
    for name, dur, nk in added:
        x = byname.get(name)
        if not x or any(len(ch["times"]) != nk for ch in x["channels"]):
            sys.exit("verificacion fallo tras escribir %s" % name)
        print("P6M ANIM: %s  entrada=%s  %d fotogramas COMPLETOS  %.3f s  canales=%d" % (
            name, next(("e%d/%d" % (c["entry"], c["child"]) for c in selected
                        if (a.name if a.name else "ps2_e%d_%d" % (c["entry"], c["child"])) == name), "?"),
            nk, dur, len(x["channels"])))
    print("escrito %s: %d animaciones totales (%d nuevas/actualizadas)" % (
        a.output, len(chk.get("anims", [])), len(added)))
    mm.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("scan", help="lista animaciones PES6 PS2 de un AFS")
    s.add_argument("afs")
    s.add_argument("--entry", type=int, default=None)
    s.add_argument("--limit", type=int, default=40)
    s.add_argument("--json")
    s.set_defaults(fn=cmd_scan)
    s = sp.add_parser("add", help="anade animaciones PS2 completas a un P6M")
    s.add_argument("model")
    s.add_argument("afs")
    s.add_argument("output")
    s.add_argument("--entry", action="append", required=True, help="ID de entrada (repetible o con comas)")
    s.add_argument("--child", type=int, default=None, help="hoja de animacion N (0=primera)")
    s.add_argument("--name", default=None, help="nombre del clip (solo 1 animacion)")
    s.add_argument("--keep-y", action="store_true", help="no negar la Y de la posicion de raiz")
    s.set_defaults(fn=cmd_add)
    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
