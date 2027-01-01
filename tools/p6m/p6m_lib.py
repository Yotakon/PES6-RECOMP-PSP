#!/usr/bin/env python3
"""p6m_lib -- lector/escritor Python del formato unico P6M v1 (docs/P6M_FORMAT.md).

Implementa el contenedor "P6M " con bloques GEOM/MATL/TEX/MORPH(MOR2)/SKEL/ANIM/META,
alineados a 16 B y con CRC32, identico al escritor C `runtime/common/p6m.c`. Lo usan
los conversores Python (p6_import, p6tool, p6_export, vif_to_p6m y tools/cara) para
emitir directamente .p6m; los formatos P6M1/P6M2/P6MF/P6PAK/P6TX quedan solo como
lectores de migracion.

Uso como herramienta:
  p6m_lib.py info ARCHIVO.p6m          resume bloques, conteos y perfil
  p6m_lib.py extract-tx ARCHIVO.p6m N  escribe textura N como PNG (debug)

API minima:
  write_p6m(path, model) / pack_p6m(model) -> bytes
  read_p6m(data) -> model
  decode_p6tx(blob) -> (w, h, rgba)
  make_geometry(...), mat_default(...), add_texture(...)

model (dict):
  vertices: lista de (pos3, nrm3, uv2, rgba4, joints4, weights4)
  indices: lista plana de u32 (3*triangulos)
  sections: lista de dict(node, cat, mat, first_index, index_count, flags, src34, src40)
  materials: lista de dict (ver mat_default)
  textures: lista de dict(w, h, rgba=bytes RGBA8 lineal)
  morphs: lista de dict(name, count, flags, weight, vidx, dv, dnv, duv)
  part: [ojos, cuencas, boca]
  bones: lista de dict(parent, name, t, r, s, inv_bind)
  anims: lista de dict(name, duration, fps, channels=[dict(bone, path, nkeys, times, vals)])
  flags, profile, opt_flags, source: metadatos opcionales.
"""
import argparse
import math
import struct
import sys
import zlib

MAGIC = b"P6M "
VERSION = 1
BLK_GEOM, BLK_MATL, BLK_TEX, BLK_MORPH, BLK_SKEL, BLK_ANIM, BLK_META = range(1, 8)
PROFILE_SIMPLE, PROFILE_FULL = 1, 2
HDR_RIGID, HDR_SKINNED, HDR_MULTI_PART = 1 << 0, 1 << 1, 1 << 2
HDR_TEXTURED, HDR_MORPH, HDR_ANIM, HDR_OPTIMIZED = 1 << 3, 1 << 4, 1 << 5, 1 << 6
MORPH_POS, MORPH_NRM, MORPH_UV = 1 << 0, 1 << 1, 1 << 2
MATF_PART3, MATF_HAIR_P6M1 = 1 << 8, 1 << 9


def _cstr(s, n):
    b = s.encode("latin-1", "replace")[:n - 1]
    return b + b"\0" * (n - len(b))


def _u32(v):
    return int(v) & 0xFFFFFFFF


def _f32(v):
    return float(v)


def _align16(b, base_len):
    pad = (-(base_len + len(b))) & 15
    if pad:
        b += b"\0" * pad
    return b


def mat_default(name="default", tex=-1, **kw):
    """Material P6M con los valores por defecto del GE (ver p6m_mat_default en C)."""
    m = dict(name=name, tex=tex, flags=0,
             atest=1, atest_func=7, atest_ref=0x80, atest_mask=0xFF,
             blend=0, blend_a=0, blend_b=0, blend_eq=0, cull=0,
             uv_scale=(1.0, 1.0), uv_offset=(0.0, 0.0),
             base_color=(1.0, 1.0, 1.0, 1.0))
    m.update(kw)
    return m


def norm_vertex(v):
    """Normaliza un vertice a (pos3, nrm3, uv2, rgba4, joints4, weights4)."""
    if isinstance(v, dict):
        p = v.get("pos", (0.0, 0.0, 0.0))
        n = v.get("nrm", v.get("normal", (0.0, 1.0, 0.0)))
        uv = v.get("uv", (0.0, 0.0))
        rgba = v.get("rgba", (255, 255, 255, 255))
        j = v.get("joints", (0, 0, 0, 0))
        w = v.get("weights", (0, 0, 0, 0))
        return (tuple(p)[:3], tuple(n)[:3], tuple(uv)[:2], tuple(rgba)[:4], tuple(j)[:4], tuple(w)[:4])
    if len(v) == 3:
        p, n, uv = v
        return (tuple(p)[:3], tuple(n)[:3], tuple(uv)[:2], (255, 255, 255, 255), (0, 0, 0, 0), (0, 0, 0, 0))
    if len(v) == 4:
        p, n, uv, rgba = v
        return (tuple(p)[:3], tuple(n)[:3], tuple(uv)[:2], tuple(rgba)[:4], (0, 0, 0, 0), (0, 0, 0, 0))
    if len(v) == 6:
        p, n, uv, rgba, j, w = v
        return (tuple(p)[:3], tuple(n)[:3], tuple(uv)[:2], tuple(rgba)[:4], tuple(j)[:4], tuple(w)[:4])
    raise ValueError("vertice con formato no soportado: %r" % (v,))


def section_default(node=8, cat=0, mat=0, first_index=0, index_count=0, **kw):
    s = dict(node=node, cat=cat, mat=mat, first_index=first_index,
             index_count=index_count, flags=0, src34=0, src40=0)
    s.update(kw)
    return s


def _has_skin(m):
    for v in m["vertices"]:
        _p, _n, _uv, _rgba, _j, w = norm_vertex(v)
        if any(int(x) for x in w):
            return True
    return False


def infer_flags(m):
    f = HDR_SKINNED if (m.get("bones") or _has_skin(m)) else HDR_RIGID
    if len(m["sections"]) > 1:
        f |= HDR_MULTI_PART
    if m.get("materials") or m.get("textures"):
        f |= HDR_TEXTURED
    if m.get("morphs"):
        f |= HDR_MORPH
    if m.get("anims"):
        f |= HDR_ANIM
    if m.get("opt_flags"):
        f |= HDR_OPTIMIZED
    return f


def infer_profile(m):
    full = bool(m.get("bones") or _has_skin(m) or m.get("anims") or len(m["sections"]) > 1)
    return PROFILE_FULL if full else PROFILE_SIMPLE


def _put_geom(m):
    verts = m["vertices"]
    idx = list(m["indices"])
    secs = m["sections"]
    nv, nt, ns = len(verts), len(idx) // 3, len(secs)
    if len(idx) % 3:
        raise ValueError("GEOM: indices no multiplo de 3")
    out = bytearray(b"GEO1" + struct.pack("<4I", nv, nt, ns, _u32(m.get("flags", 0))))
    for v in verts:
        p, n, uv, rgba, j, w = norm_vertex(v)
        vals = (float(p[0]), float(p[1]), float(p[2]),
                float(n[0]), float(n[1]), float(n[2]),
                float(uv[0]), float(uv[1]))
        if not all(math.isfinite(x) for x in vals):
            raise ValueError("GEOM: valor no finito en vertice")
        out += struct.pack("<8f4B4B4B4x", *vals,
                           *(int(x) & 255 for x in rgba),
                           *(int(x) & 255 for x in j),
                           *(int(x) & 255 for x in w))
    if any(not (0 <= int(i) < nv) for i in idx):
        raise ValueError("GEOM: indice fuera de rango")
    if idx:
        out += struct.pack("<%dI" % len(idx), *[int(i) for i in idx])
    for s in secs:
        out += struct.pack("<8I", _u32(s.get("node", 8)), _u32(s.get("cat", 0)),
                           _u32(s.get("mat", 0)), _u32(s.get("first_index", 0)),
                           _u32(s.get("index_count", 0)), _u32(s.get("flags", 0)),
                           _u32(s.get("src34", 0)), _u32(s.get("src40", 0)))
    return bytes(out)


def _put_matl(m):
    mats = m.get("materials", [])
    out = bytearray(b"MAT1" + struct.pack("<I", len(mats)))
    for x0 in mats:
        x = mat_default()
        x.update(x0)
        out += _cstr(str(x["name"]), 32)
        out += struct.pack("<iI", int(x["tex"]), _u32(x.get("flags", 0)))
        out += struct.pack("<9B3x", int(x["atest"]) & 255, int(x["atest_func"]) & 255,
                           int(x["atest_ref"]) & 255, int(x["atest_mask"]) & 255,
                           int(x["blend"]) & 255, int(x["blend_a"]) & 255,
                           int(x["blend_b"]) & 255, int(x["blend_eq"]) & 255,
                           int(x["cull"]) & 255)
        us, uo, bc = x["uv_scale"], x["uv_offset"], x["base_color"]
        out += struct.pack("<8f", float(us[0]), float(us[1]), float(uo[0]), float(uo[1]),
                           float(bc[0]), float(bc[1]), float(bc[2]), float(bc[3]))
    return bytes(out)


def _put_tex(t, tid):
    if isinstance(t, (tuple, list)):
        w, h, rgba = t[0], t[1], t[2]
    else:
        w, h, rgba = t["w"], t["h"], t["rgba"]
    fmt = 0
    if len(rgba) != w * h * 4:
        raise ValueError("TEX %d: se esperaban %d B RGBA y hay %d" % (tid, w * h * 4, len(rgba)))
    if w <= 0 or h <= 0 or w > 4096 or h > 4096:
        raise ValueError("TEX %d: tamano invalido %dx%d" % (tid, w, h))
    return bytearray(b"TEX1" + struct.pack("<6I", w, h, fmt, 0, 0, 0)) + bytes(rgba)


def _put_morph(m):
    chans = m.get("morphs", [])
    part = m.get("part", [0, 0, 0])
    out = bytearray(b"MOR2" + struct.pack("<6I", len(m["vertices"]), len(chans),
                                           _u32(part[0]), _u32(part[1]), _u32(part[2]), 0))
    for c0 in chans:
        c = dict(name="", count=0, flags=MORPH_POS, weight=0.0,
                 vidx=(), dv=(), dnv=(), duv=())
        c.update(c0)
        cnt = int(c["count"])
        flags = (_u32(c["flags"]) & (MORPH_POS | MORPH_NRM | MORPH_UV)) | MORPH_POS
        out += _cstr(str(c["name"]), 32) + struct.pack("<2If", cnt, flags, float(c["weight"]))
        vidx = c["vidx"]
        if len(vidx) != cnt:
            raise ValueError("MORPH %s: vidx %d != count %d" % (c["name"], len(vidx), cnt))
        dv = c["dv"]
        dnv = c["dnv"]
        duv = c["duv"]
        for k in range(cnt):
            v = int(vidx[k])
            if not (0 <= v < len(m["vertices"])):
                raise ValueError("MORPH %s: indice %d fuera" % (c["name"], v))
            out += struct.pack("<I3f", v, float(dv[3 * k]), float(dv[3 * k + 1]), float(dv[3 * k + 2]))
            if flags & MORPH_NRM:
                out += struct.pack("<3f", float(dnv[3 * k]), float(dnv[3 * k + 1]), float(dnv[3 * k + 2]))
            if flags & MORPH_UV:
                out += struct.pack("<2f", float(duv[2 * k]), float(duv[2 * k + 1]))
    return bytes(out)


def _put_skel(m):
    bones = m.get("bones", [])
    out = bytearray(b"SKL1" + struct.pack("<I", len(bones)))
    for b0 in bones:
        b = dict(parent=0xFFFFFFFF, name="", t=(0, 0, 0), r=(0, 0, 0, 1), s=(1, 1, 1),
                 inv_bind=(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1))
        b.update(b0)
        out += struct.pack("<I", _u32(b["parent"])) + b"\0\0\0\0" + _cstr(str(b["name"]), 32)
        out += struct.pack("<3f", *[float(x) for x in b["t"][:3]])
        out += struct.pack("<4f", *[float(x) for x in b["r"][:4]])
        out += struct.pack("<3f", *[float(x) for x in b["s"][:3]])
        out += struct.pack("<16f", *[float(x) for x in b["inv_bind"][:16]])
    return bytes(out)


def _put_anim(m):
    anims = m.get("anims", [])
    out = bytearray(b"ANM1" + struct.pack("<I", len(anims)))
    for a in anims:
        chs = a.get("channels", [])
        out += _cstr(str(a.get("name", "")), 32)
        out += struct.pack("<2fI", float(a.get("duration", 0.0)), float(a.get("fps", 30.0)), len(chs))
        for c in chs:
            times, vals = c["times"], c["vals"]
            nkeys = int(c.get("nkeys", len(times)))
            if len(times) != nkeys or len(vals) < 4 * nkeys:
                raise ValueError("ANIM: claves inconsistentes")
            out += struct.pack("<4I", _u32(c.get("bone", 0)), _u32(c.get("path", 0)), nkeys, 0)
            for j in range(nkeys):
                out += struct.pack("<5f", float(times[j]), *[float(x) for x in vals[4 * j:4 * j + 4]])
    return bytes(out)


def _put_meta(m):
    src = _cstr(str(m.get("source", "")), 128)
    prof = int(m.get("profile", 0)) or infer_profile(m)
    return bytearray(b"MET1" + struct.pack("<2I", prof, _u32(m.get("opt_flags", 0))) +
                     src + b"\0\0\0\0")


def pack_p6m(m):
    """Serializa el modelo dict a bytes P6M v1 (bloques + indice + CRC32)."""
    if "vertices" not in m or "indices" not in m or "sections" not in m:
        raise ValueError("modelo P6M incompleto (vertices/indices/sections)")
    blocks = []
    if m["vertices"]:
        blocks.append((BLK_GEOM, 0, _put_geom(m)))
    if m.get("materials"):
        blocks.append((BLK_MATL, 0, _put_matl(m)))
    for i, t in enumerate(m.get("textures", [])):
        blocks.append((BLK_TEX, i, _put_tex(t, i)))
    if m.get("morphs"):
        blocks.append((BLK_MORPH, 0, _put_morph(m)))
    if m.get("bones"):
        blocks.append((BLK_SKEL, 0, _put_skel(m)))
    if m.get("anims"):
        blocks.append((BLK_ANIM, 0, _put_anim(m)))
    if m.get("profile") or m.get("opt_flags") or m.get("source"):
        blocks.append((BLK_META, 0, _put_meta(m)))
    if not blocks:
        raise ValueError("modelo vacio")
    n = len(blocks)
    hdr_end = 16 + 32 * n
    body = bytearray()
    toc = []
    for typ, bid, payload in blocks:
        pad = (-(hdr_end + len(body))) & 15
        body += b"\0" * pad
        off = hdr_end + len(body)
        crc = zlib.crc32(payload) & 0xFFFFFFFF
        toc.append((typ, bid, 0, off, len(payload), crc))
        body += payload
    flags = infer_flags(m)
    out = bytearray(MAGIC + struct.pack("<3I", VERSION, n, flags))
    for typ, bid, fl, off, size, crc in toc:
        out += struct.pack("<8I", typ, bid, fl, off, size, crc, VERSION, 0)
    out += body
    return bytes(out)


def write_p6m(path, m):
    blob = pack_p6m(m)
    check = read_p6m(blob)  # relectura propia: falla antes de escribir si algo no cuadra
    if check["n_blocks"] != len(check["blocks"]):
        raise ValueError("P6M: relectura inconsistente")
    with open(path, "wb") as f:
        f.write(blob)
    return blob


def decode_p6tx(bl):
    """P6TX (P6PAK legado) -> (w, h, rgba bytes). Solo lectura/migracion."""
    if len(bl) < 32 or bl[:4] != b"P6TX":
        raise ValueError("no es P6TX")
    ver, w, h, fmt, flags, npal, res = struct.unpack_from("<7I", bl, 4)
    if ver != 1 or not w or not h or w > 4096 or h > 4096 or fmt not in (4, 8) or not (1 <= npal <= 256):
        raise ValueError("P6TX: cabecera invalida")
    pal = bl[32:32 + npal * 4]
    px = bl[32 + npal * 4:]
    need = (w * h // 2) if fmt == 4 else (w * h)
    if len(pal) < npal * 4 or len(px) < need:
        raise ValueError("P6TX: datos cortos")
    out = bytearray(w * h * 4)
    for i in range(w * h):
        if fmt == 4:
            b = px[i >> 1]
            ci = (b >> 4) if (i & 1) else (b & 15)
        else:
            ci = px[i]
        if ci >= npal:
            ci = 0
        out[4 * i:4 * i + 4] = pal[4 * ci:4 * ci + 4]
    return w, h, bytes(out)


def read_p6m(data):
    """Lee bytes P6M v1 a model dict (GEOM/MATL/TEX/MORPH/SKEL/ANIM/META)."""
    if len(data) < 16 or data[:4] != MAGIC:
        raise ValueError("P6M: cabecera invalida")
    ver, nb, flags = struct.unpack_from("<3I", data, 4)
    if ver != VERSION:
        raise ValueError("P6M: version %d" % ver)
    if nb > 1024 or 16 + 32 * nb > len(data):
        raise ValueError("P6M: indice invalido")
    m = dict(vertices=[], indices=[], sections=[], materials=[], textures=[],
             morphs=[], part=[0, 0, 0], bones=[], anims=[],
             flags=flags, profile=0, opt_flags=0, source="",
             blocks=[], hdr_flags=flags, n_blocks=nb)
    for i in range(nb):
        typ, bid, bfl, off, size, crc, bver, res = struct.unpack_from("<8I", data, 16 + 32 * i)
        if off + size > len(data):
            raise ValueError("P6M: bloque %d fuera del archivo" % i)
        payload = data[off:off + size]
        if crc and (zlib.crc32(payload) & 0xFFFFFFFF) != crc:
            raise ValueError("P6M: CRC del bloque %d" % typ)
        m["blocks"].append(dict(type=typ, id=bid, flags=bfl, offset=off, size=size, crc32=crc, version=bver))
        if typ == BLK_GEOM:
            if len(payload) < 20 or payload[:4] != b"GEO1":
                raise ValueError("GEOM: firma")
            nv, nt, ns, gfl = struct.unpack_from("<4I", payload, 4)
            need = 20 + nv * 48 + nt * 12 + ns * 32
            if need > len(payload):
                raise ValueError("GEOM: tamano")
            at = 20
            for _ in range(nv):
                vals = struct.unpack_from("<8f4B4B4B4x", payload, at)
                at += 48
                m["vertices"].append((vals[0:3], vals[3:6], vals[6:8], vals[8:12],
                                      vals[12:16], vals[16:20]))
            m["indices"] = list(struct.unpack_from("<%dI" % (nt * 3), payload, at)) if nt else []
            at += nt * 12
            if any(v >= nv for v in m["indices"]):
                raise ValueError("GEOM: indice fuera")
            for _ in range(ns):
                node, cat, mat, first, count, sfl, s34, s40 = struct.unpack_from("<8I", payload, at)
                at += 32
                m["sections"].append(dict(node=node, cat=cat, mat=mat, first_index=first,
                                          index_count=count, flags=sfl, src34=s34, src40=s40))
            m["flags"] = gfl
        elif typ == BLK_MATL:
            if len(payload) < 8 or payload[:4] != b"MAT1":
                raise ValueError("MATL: firma")
            nm = struct.unpack_from("<I", payload, 4)[0]
            if 8 + nm * 84 > len(payload):
                raise ValueError("MATL: tamano")
            at = 8
            for _ in range(nm):
                x = mat_default()
                x["name"] = payload[at:at + 32].split(b"\0", 1)[0].decode("latin-1", "replace")
                x["tex"], x["flags"] = struct.unpack_from("<iI", payload, at + 32)
                b = payload[at + 40:at + 49]
                (x["atest"], x["atest_func"], x["atest_ref"], x["atest_mask"],
                 x["blend"], x["blend_a"], x["blend_b"], x["blend_eq"], x["cull"]) = b
                f = struct.unpack_from("<8f", payload, at + 52)
                x["uv_scale"], x["uv_offset"], x["base_color"] = f[0:2], f[2:4], f[4:8]
                m["materials"].append(x)
                at += 84
        elif typ == BLK_TEX:
            if len(payload) < 28 or payload[:4] != b"TEX1":
                raise ValueError("TEX: firma")
            w, h, fmt, tfl, npal, res = struct.unpack_from("<6I", payload, 4)
            if fmt == 0:
                need = w * h * 4
                if 28 + need > len(payload):
                    raise ValueError("TEX: datos cortos")
                rgba = payload[28:28 + need]
            elif fmt in (4, 8):
                pal = payload[28:28 + npal * 4]
                px = payload[28 + npal * 4:]
                need = (w * h // 2) if fmt == 4 else w * h
                if fmt == 4:
                    need = w * h // 2
                out = bytearray(w * h * 4)
                for i in range(w * h):
                    if fmt == 4:
                        bb = px[i >> 1]
                        ci = (bb >> 4) if (i & 1) else (bb & 15)
                    else:
                        ci = px[i]
                    if ci >= npal:
                        ci = 0
                    out[4 * i:4 * i + 4] = pal[4 * ci:4 * ci + 4]
                rgba = bytes(out)
            else:
                raise ValueError("TEX: formato %d" % fmt)
            m["textures"].append(dict(w=w, h=h, rgba=rgba))
        elif typ == BLK_MORPH:
            if len(payload) < 28 or payload[:4] not in (b"MOR2", b"MOR1"):
                raise ValueError("MORPH: firma")
            mor2 = payload[:4] == b"MOR2"
            nv, nc, p0, p1, p2, res = struct.unpack_from("<6I", payload, 4)
            m["part"] = [p0, p1, p2]
            at = 28
            for _ in range(nc):
                name = payload[at:at + 32].split(b"\0", 1)[0].decode("latin-1", "replace")
                if mor2:
                    cnt, cfl, weight = struct.unpack_from("<2If", payload, at + 32)
                else:
                    cnt, cfl, weight = struct.unpack_from("<I", payload, at + 32)[0], MORPH_POS, 0.0
                at += 44 if mor2 else 40
                vidx, dv, dnv, duv = [], [], [], []
                for _k in range(cnt):
                    v = struct.unpack_from("<I", payload, at)[0]
                    at += 4
                    d = struct.unpack_from("<3f", payload, at)
                    at += 12
                    vidx.append(v)
                    dv.extend(d)
                    if cfl & MORPH_NRM:
                        dn = struct.unpack_from("<3f", payload, at)
                        at += 12
                        dnv.extend(dn)
                    if cfl & MORPH_UV:
                        du = struct.unpack_from("<2f", payload, at)
                        at += 8
                        duv.extend(du)
                m["morphs"].append(dict(name=name, count=cnt, flags=cfl, weight=weight,
                                        vidx=vidx, dv=dv, dnv=dnv, duv=duv))
        elif typ == BLK_SKEL:
            if len(payload) < 8 or payload[:4] != b"SKL1":
                raise ValueError("SKEL: firma")
            nbones = struct.unpack_from("<I", payload, 4)[0]
            at = 8
            for _ in range(nbones):
                parent, res = struct.unpack_from("<2I", payload, at)
                name = payload[at + 8:at + 40].split(b"\0", 1)[0].decode("latin-1", "replace")
                t = struct.unpack_from("<3f", payload, at + 40)
                r = struct.unpack_from("<4f", payload, at + 52)
                s = struct.unpack_from("<3f", payload, at + 68)
                inv = struct.unpack_from("<16f", payload, at + 80)
                at += 144
                m["bones"].append(dict(parent=parent, name=name, t=t, r=r, s=s, inv_bind=inv))
        elif typ == BLK_ANIM:
            if len(payload) < 8 or payload[:4] != b"ANM1":
                raise ValueError("ANIM: firma")
            na = struct.unpack_from("<I", payload, 4)[0]
            at = 8
            for _ in range(na):
                name = payload[at:at + 32].split(b"\0", 1)[0].decode("latin-1", "replace")
                dur, fps, nch = struct.unpack_from("<2fI", payload, at + 32)
                at += 44
                chs = []
                for _k in range(nch):
                    bone, path, nkeys, res = struct.unpack_from("<4I", payload, at)
                    at += 16
                    times, vals = [], []
                    for _j in range(nkeys):
                        tvals = struct.unpack_from("<5f", payload, at)
                        at += 20
                        times.append(tvals[0]); vals.extend(tvals[1:])
                    chs.append(dict(bone=bone, path=path, nkeys=nkeys, times=times, vals=vals))
                m["anims"].append(dict(name=name, duration=dur, fps=fps, channels=chs))
        elif typ == BLK_META:
            if len(payload) < 144 or payload[:4] != b"MET1":
                raise ValueError("META: firma/tamano")
            m["profile"], m["opt_flags"] = struct.unpack_from("<2I", payload, 4)
            m["source"] = payload[12:140].split(b"\0", 1)[0].decode("latin-1", "replace")
    return m


def read_p6m_file(path):
    return read_p6m(open(path, "rb").read())


def _png_bytes(rgba, w, h):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgba[y * w * 4:(y + 1) * w * 4]

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))


def cmd_info(a):
    m = read_p6m_file(a.file)
    print("P6M: %s (%d bloques, flags 0x%x, perfil %s)" % (
        a.file, m["n_blocks"], m["hdr_flags"],
        "full" if (m["profile"] or infer_profile(m)) == PROFILE_FULL else "simple"))
    print("  vertices=%d triangulos=%d secciones=%d materiales=%d texturas=%d morphs=%d huesos=%d anims=%d" % (
        len(m["vertices"]), len(m["indices"]) // 3, len(m["sections"]), len(m["materials"]),
        len(m["textures"]), len(m["morphs"]), len(m["bones"]), len(m["anims"])))
    for b in m["blocks"]:
        print("  bloque type=%d id=%d offset=%d size=%d crc=%08x" % (
            b["type"], b["id"], b["offset"], b["size"], b["crc32"]))
    for i, t in enumerate(m["materials"]):
        print("  material %d: %s tex=%d blend=%d" % (i, t["name"], t["tex"], t["blend"]))
    if a.tx is not None:
        t = m["textures"][a.tx]
        open(a.out, "wb").write(_png_bytes(t["rgba"], t["w"], t["h"]))
        print("  textura %d: %dx%d -> %s" % (a.tx, t["w"], t["h"], a.out))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("info", help="resume un P6M")
    s.add_argument("file")
    s.add_argument("--tx", type=int, default=None, help="indice de textura a extraer")
    s.add_argument("--out", default="textura.png", help="PNG de salida para --tx")
    s.set_defaults(fn=cmd_info)
    a = ap.parse_args()
    sys.exit(a.fn(a))


if __name__ == "__main__":
    main()
