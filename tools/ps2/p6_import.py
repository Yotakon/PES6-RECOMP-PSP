#!/usr/bin/env python3
"""Importa modelos/texturas de estadios de PES 6 PS2 al formato nativo P6PAK (docs/56).

Uso:
  p6_import.py stadiums FUENTE SALIDA.p6pak [--stadium N ...] [--all]
  p6_import.py inspect PACK.p6pak

FUENTE puede ser 0_text.afs de PS2 (AFS\\0) o una ISO de PS2 (busca 0_TEXT.AFS).
Solo lee la fuente; escribe el pack nativo en SALIDA. El runtime del port solo lee
P6PAK (nunca AFS/VIF/zlib de PS2).

Formato P6PAK v1 (little-endian):
  cabecera 16 B: "P6PK" u32 version=1 u32 n u32 reservado
  indice n*32 B: id, type, flags, offset, size, crc32, version, reservado
  datos alineados a 16 B. Tipos: 1 textura P6TX, 2 malla P6M2.

P6M2: "P6M2" u32 ver=1 u32 nverts u32 ntris u32 nsec u32 flags u32 nbones u32 res
  vertices nverts*48 B: pos3f, normal3f, uv2f, rgba4B, joints4B, weights4B, pad4B
  indices ntris*3 u32
  secciones nsec*32 B: node, cat, tex_id, first_index, index_count, flags, src34, src40

P6TX: "P6TX" u32 ver=1 u32 w u32 h u32 fmt(4|8) u32 flags u32 npal u32 res
  paleta npal*4 B RGBA + indices lineales (fmt4: nibble bajo primero).
"""
import argparse
import os
import struct
import sys
import zlib

MAGIC_PAK = 0x4B503650   # "P6PK" little-endian
MAGIC_MESH = b"P6M2"
MAGIC_TEX = b"P6TX"
TYPE_TEX, TYPE_MESH = 1, 2
SECTOR = 2048

STAD_NAMES = [
    "Club House", "San Siro", "Catalonia Stadium", "Highbury", "Orange Arena", "Stade Louis II",
    "Old Trafford", "Nakhon Ratchasima", "Estadio Gran Chaco", "Cuito Cuanavale", "Amerigo Atlantis",
    "Delle Alpi", "Stadio Olimpico", "Stadio Ennio Tardini", "Red Cauldron", "Lutecia Park",
    "Massilia Stadium", "Santiago Bernabeu", "Borussia Stadion", "Stockholm Arena", "Magpie Park",
    "Rotterdam Stadion", "Blautraum Stadion", "Diamond Stadium", "Hauptstadtstadion", "Riazor",
    "Estadio Palo", "Nangsoh Stadium", "Kanji Dome", "Dietro Monte Stadium", "Porto Folio",
    "Queens land Park", "Haze Hills", "Kusunoki-Mihama Stadium", "Occhio Del Mar", "Ayase-Nakano Stadium",
]
# tabla de SLES_543.62 0x398F00 & 0xFFFF: 36 estadios x 6 variantes (0 = dia despejado)
PS2_GROUP = [
    7469, 7480, 7491, 7502, 7513, 7524, 7535, 7546, 7557, 7568, 7579, 7590,
    7601, 7616, 7627, 7638, 7649, 7660, 7671, 7682, 7693, 7704, 7715, 7726,
    7737, 7748, 7759, 7770, 7781, 7792, 7869, 7880, 7891, 7902, 7913, 7924,
    7935, 7946, 7957, 7968, 7979, 7990, 8001, 8012, 8023, 8034, 8045, 8056,
    8067, 8078, 8089, 8100, 8111, 8122, 8133, 8144, 8155, 8166, 8177, 8188,
    8199, 8210, 8221, 8232, 8243, 8254, 8265, 8276, 8287, 8298, 8309, 8320,
    8331, 8342, 8353, 8364, 8375, 8386, 8397, 8408, 8419, 8430, 8441, 8452,
    8529, 8540, 8551, 8562, 8573, 8584, 8595, 8606, 8617, 8628, 8639, 8650,
    8661, 8672, 8683, 8694, 8705, 8716, 8727, 8738, 8749, 8760, 8771, 8782,
    8793, 8804, 8815, 8826, 8837, 8848, 8859, 8870, 8881, 8892, 8903, 8914,
    8925, 8936, 8947, 8958, 8969, 8980, 8991, 9002, 9013, 9024, 9035, 9046,
    9057, 9068, 9079, 9090, 9101, 9112, 9123, 9134, 9145, 9156, 9167, 9178,
    9189, 9200, 9211, 9222, 9233, 9244, 9255, 9266, 9277, 9288, 9299, 9310,
    9321, 9332, 9343, 9354, 9365, 9376, 9387, 9398, 9409, 9420, 9431, 9442,
    6941, 6952, 6963, 6974, 6985, 6996, 7007, 7018, 7029, 7040, 7051, 7062,
    7073, 7084, 7095, 7106, 7117, 7128, 7139, 7150, 7161, 7172, 7183, 7194,
    7205, 7216, 7227, 7238, 7249, 7260, 7271, 7282, 7293, 7304, 7315, 7326,
    7337, 7348, 7359, 7370, 7381, 7392, 7403, 7414, 7425, 7436, 7447, 7458,
]


def u32(b, o=0):
    return struct.unpack_from("<I", b, o)[0]


class Ps2Source:
    """0_text.afs de PS2 o ISO PS2 (solo lectura)."""
    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        if path.lower().endswith(".iso"):
            self.base = self._iso_find_afs()
        else:
            self.base = 0
        self.f.seek(self.base)
        h = self.f.read(8)
        if h[:4] != b"AFS\0":
            raise ValueError("no es un 0_text.afs de PS2 (AFS\\0)")
        self.n = u32(h, 4)
        raw = self.f.read(8 * self.n)
        if len(raw) < 8 * self.n:
            raise ValueError("tabla AFS corta")
        self.ent = [struct.unpack_from("<II", raw, 8 * i) for i in range(self.n)]

    def _iso_read(self, pos, n):
        self.f.seek(pos)
        b = self.f.read(n)
        if len(b) != n:
            raise ValueError("lectura ISO corta")
        return b

    def _iso_dir(self, lba, size, name):
        want = name.upper()
        for sec in range(0, (size + SECTOR - 1) // SECTOR):
            b = self._iso_read((lba + sec) * SECTOR, SECTOR)
            o = 0
            while o < SECTOR and b[o]:
                rec = b[o:o + b[o]]
                nl = rec[32]
                nm = rec[33:33 + nl]
                if nm.endswith(b";1"):
                    nm = nm[:-2]
                if nm.decode("latin1").upper() == want:
                    return struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0]
                o += rec[0]
        raise ValueError("ISO: no encuentro %s" % name)

    def _iso_find_afs(self):
        pvd = self._iso_read(16 * SECTOR, SECTOR)
        if pvd[0] != 1 or pvd[1:6] != b"CD001":
            raise ValueError("no es una ISO9660")
        lba = struct.unpack_from("<I", pvd, 156 + 2)[0]
        size = struct.unpack_from("<I", pvd, 156 + 10)[0]
        try:
            lba, size = self._iso_dir(lba, size, "0_TEXT.AFS")
        except ValueError:
            lba, size = self._iso_dir(lba, size, "0_text.afs")
        return lba * SECTOR

    def entry(self, idx):
        if idx < 0 or idx >= self.n:
            raise IndexError(idx)
        off, size = self.ent[idx]
        if not size:
            return b""
        self.f.seek(self.base + off)
        d = self.f.read(size)
        if len(d) != size:
            raise ValueError("entrada %d corta" % idx)
        return d

    def close(self):
        self.f.close()


def parse_container(d):
    if len(d) < 8:
        return None
    n, eight = struct.unpack_from("<II", d, 0)
    if eight != 8 or n > 1024 or 8 + 4 * n > len(d):
        return None
    offs = list(struct.unpack_from("<%dI" % n, d, 8))
    nz = sorted(set(o for o in offs if o))
    if any(o < 8 + 4 * n or o >= len(d) for o in nz):
        return None
    out = []
    for o in offs:
        if not o:
            out.append(None)
            continue
        nxt = [q for q in nz if q > o]
        out.append(d[o:(nxt[0] if nxt else len(d))])
    return out


def unwrap(raw):
    if len(raw) < 0x20:
        return None
    comp, orig = struct.unpack_from("<II", raw, 4)
    if not orig or comp > len(raw) - 0x20:
        return None
    try:
        d = zlib.decompress(raw[0x20:0x20 + comp])
    except zlib.error:
        return None
    return d if len(d) == orig else None


def package_parts(raw):
    """Entrada 00060000 de estadio -> [bloque0..3 descomprimidos, bloque4 crudo]."""
    if len(raw) < 0x60 or raw[:4] != b"\x00\x06\x00\x00":
        return None
    used = u32(raw, 4)
    if used < 0x60 or used > len(raw):
        used = len(raw)
    c = raw[0x20:used]
    offs = list(struct.unpack_from("<5I", c, 8)) + [len(c)]
    bl = []
    for i in range(4):
        b = c[offs[i]:offs[i + 1]]
        d = unwrap(b)
        if d is None:
            return None
        bl.append(d)
    bl.append(c[offs[4]:])
    return bl


def models_from_package(raw):
    """Modelos del bloque 2 de un paquete de estadio (ranuras con 03 00 FF FF)."""
    bl = package_parts(raw)
    if not bl:
        return []
    slots = parse_container(bl[2])
    return [m for m in (slots or []) if m and m[:4] == b"\x03\x00\xff\xff"]


def models_from_public(raw):
    """Entrada 00060100 de publico -> lista de modelos (contenedor zlib)."""
    d = unwrap(raw)
    if not d:
        return []
    return [m for m in (parse_container(d) or []) if m and m[:4] == b"\x03\x00\xff\xff"]


def models_from_adboards(raw):
    """Entrada ko+10 (00060000): contenedor -> bloque zlib -> 3 modelos."""
    if len(raw) < 0x60 or raw[:4] != b"\x00\x06\x00\x00":
        return []
    used = u32(raw, 4)
    if used > len(raw):
        used = len(raw)
    c = raw[0x20:used]
    try:
        o0 = u32(c, 8)
        b = c[o0 + 0x20:]
        q = u32(b, 8)
        comp, orig = struct.unpack_from("<II", b, q + 4)
        r = zlib.decompress(b[q + 0x20:q + 0x20 + comp])
        if len(r) != orig:
            return []
        return [m for m in (parse_container(r) or []) if m and m[:4] == b"\x03\x00\xff\xff"]
    except Exception:
        return []


# ---- texturas PS2 -> P6TX ---------------------------------------------------
def ps2_texture_to_p6tx(t):
    if len(t) < 0x40 or t[:4] != b"\x94\x72\x85\x29":
        return None
    wh = u32(t, 0x14)
    w, h = wh & 0xFFFF, wh >> 16
    if not w or not h or w > 1024 or h > 1024:
        return None
    ident = u32(t, 0x0C)
    sz = u32(t, 8)
    if sz == 0x480 + w * h and len(t) >= sz:
        pal = bytearray()
        raw = t[0x80:0x480]
        for g in range(0, 256, 32):
            for i in range(32):
                j = i + 8 if 8 <= i < 16 else i - 8 if 16 <= i < 24 else i
                r, gg, b, a = raw[(g + j) * 4:(g + j) * 4 + 4]
                pal += bytes((r, gg, b, min(255, a * 2)))
        px = t[0x480:0x480 + w * h]
        hdr = MAGIC_TEX + struct.pack("<7I", 1, w, h, 8, 0, 256, 0)
        return hdr + bytes(pal) + px
    if sz == 0x80 + w * h // 2 and len(t) >= sz:
        pal = bytearray()
        for i in range(16):
            r, gg, b, a = t[0x40 + 4 * i:0x44 + 4 * i]
            pal += bytes((r, gg, b, min(255, a * 2)))
        px = t[0x80:0x80 + w * h // 2]
        hdr = MAGIC_TEX + struct.pack("<7I", 1, w, h, 4, 0, 16, 0)
        return hdr + bytes(pal) + px
    return None


def textures_from_package(raw):
    """id PS2 (0x2710...) -> bytes P6TX."""
    bl = package_parts(raw)
    out = {}
    if not bl:
        return out
    for bi in (0, 1):
        for sb in (parse_container(bl[bi]) or []):
            if not sb or sb[:4] != b"\x94\x72\x85\x29":
                continue
            ident = u32(sb, 0x0C)
            tx = ps2_texture_to_p6tx(sb)
            if tx is not None:
                out[ident] = tx
    return out


# ---- VIF de estadio -> malla P6M2 -------------------------------------------------
def vif_ops(m, start, end):
    out, p, cl, wl = [], start, 1, 1
    while p + 4 <= end:
        w = struct.unpack_from("<I", m, p)[0]
        cmd, num, imm = (w >> 24) & 0x7F, (w >> 16) & 0xFF, w & 0xFFFF
        if cmd >= 0x60:
            vn, bits = ((cmd >> 2) & 3) + 1, (32, 16, 8, 5)[cmd & 3]
            n = num or 256
            sz = ((bits * vn * n + 31) // 32) * 4
            if p + 4 + sz > end:
                break
            out.append(dict(addr=imm & 0x3FF, vn=vn, bits=bits, n=n, usn=(imm >> 14) & 1,
                            data=p + 4, cl=cl, wl=wl))
            p += 4 + sz
        elif cmd in (0x20, 0x30, 0x31):
            p += 20
        elif cmd in (0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                     0x10, 0x11, 0x13, 0x14, 0x15, 0x17):
            p += 4
        else:
            break
    return out


def decode_stadium_chunk(m, c, s):
    ops = vif_ops(m, c + 0xB0, c + s)
    ini = 100
    for o in ops:
        if o["addr"] == 0 and (o["vn"], o["bits"], o["n"]) == (4, 16, 2):
            ini = struct.unpack_from("<4H", m, o["data"] + 8)[2]
            break
    pos, nor, uv, idx, luz = {}, {}, {}, [], None
    for o in ops:
        d, a, n = o["data"], o["addr"], o["n"]
        if o["vn"] == 3 and o["bits"] == 32 and a >= 4 and n >= 1:
            for i in range(n):
                pos[a + 4 * i] = struct.unpack_from("<3i", m, d + 12 * i)
        elif o["vn"] == 3 and o["bits"] == 16 and a >= 4 and n >= 1:
            for i in range(n):
                nor[a + 4 * i] = struct.unpack_from("<3h", m, d + 6 * i)
        elif o["vn"] == 2 and o["bits"] == 16 and a >= 4 and n >= 1:
            for i in range(n):
                uv[a + 4 * i] = struct.unpack_from("<2H", m, d + 4 * i)
        elif o["vn"] == 4 and o["bits"] == 16 and o["usn"] == 1 and a != 0 and a >= ini:
            for i in range(n):
                for x in struct.unpack_from("<4H", m, d + 8 * i):
                    idx.append((x & 0x7FFF, x >> 15))
        elif o["vn"] == 4 and o["bits"] == 8 and n > 0 and luz is None:
            g = min(255, int(round(2 * sum(m[d + 4 * i] for i in range(n)) / n)))
            luz = (g, g, g, 255)
    # triangulos (regla ADC + paridad de tira)
    tris = []
    for j in range(2, len(idx)):
        if idx[j][1]:
            continue
        a, b, cc = idx[j - 2][0], idx[j - 1][0], idx[j][0]
        if a == b or b == cc or a == cc:
            continue
        if any(k not in pos or (k + 3) not in uv for k in (a, b, cc)):
            continue
        A, B, C = pos[a], pos[b], pos[cc]
        if A == B or B == C or A == C:
            continue
        u = tuple(B[i] - A[i] for i in range(3))
        v = tuple(C[i] - A[i] for i in range(3))
        cr = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        if cr == (0, 0, 0):
            continue
        if j & 1:
            b, cc = cc, b
        tris.append((a, b, cc))
    return pos, nor, uv, tris, luz


def mesh_from_models(models, stadium, slot, skip_sky=False):
    """Convierte modelos VIF de estadio a un unico P6M2."""
    verts, vert_map, indices, sections = [], {}, [], []
    def vert_id(key, rec):
        if key in vert_map:
            return vert_map[key]
        vert_map[key] = len(verts)
        verts.append(rec)
        return vert_map[key]
    for mi, m in enumerate(models):
        if len(m) < 0x40 or m[:4] != b"\x03\x00\xff\xff":
            continue
        if skip_sky and mi == 0:
            continue                        # modelo 0 = cielo (textura 0x2718), se dibuja aparte
        cnt, toff = struct.unpack_from("<II", m, 0x38)
        ids = list(struct.unpack_from("<%dI" % cnt, m, toff)) if 0 < cnt < 256 and toff + 4 * cnt <= len(m) else []
        co = u32(m, 0x24)
        ci = 0
        while co + 4 <= len(m):
            sz = u32(m, co)
            if not sz or co + sz > len(m):
                break
            pos, nor, uv, tris, luz = decode_stadium_chunk(m, co, sz)
            if tris:
                tex_idx = u32(m, co + 0x34)
                tex_id = ids[tex_idx] if tex_idx < len(ids) else 0
                first = len(indices)
                for a, b, cc in tris:
                    for k in (a, b, cc):
                        p = pos[k]
                        nrm = nor.get(k + 1, (0, 0, 0))
                        u_, v_ = uv[k + 3]
                        rec = struct.pack(
                            "<8f4B4B4B4B",
                            p[0] / 16.0, p[1] / 16.0, p[2] / 16.0,
                            nrm[0] / 4096.0, -nrm[1] / 4096.0, nrm[2] / 4096.0,
                            (u_ & 0xFFFF) / 4096.0, (v_ & 0xFFFF) / 4096.0,
                            *(luz or (255, 255, 255, 255)),
                            0, 0, 0, 0, 255, 0, 0, 0, 0, 0, 0, 0)
                        indices.append(vert_id((mi, ci, k), rec))
                sections.append(dict(node=slot, cat=m[co + 0x43], tex_id=(TYPE_TEX << 24) | tex_id,
                                     first=first, count=len(indices) - first,
                                     flags=0, src34=tex_idx, src40=u32(m, co + 0x40)))
            co += sz
            ci += 1
    if not indices:
        return None
    hdr = MAGIC_MESH + struct.pack("<7I", 1, len(verts), len(indices) // 3, len(sections), 0, 0, 0)
    out = bytearray(hdr)
    out += b"".join(verts)
    out += struct.pack("<%dI" % len(indices), *indices)
    for sec in sections:
        out += struct.pack("<8I", sec["node"], sec["cat"], sec["tex_id"], sec["first"], sec["count"],
                           sec["flags"], sec["src34"], sec["src40"])
    return bytes(out)


def build_pack(entries):
    """entries: lista (id, type, data). Devuelve bytes P6PAK."""
    n = len(entries)
    pos = 16 + 32 * n
    toc = bytearray()
    blobs = bytearray()
    for ident, typ, data in entries:
        pad = (-(pos + len(blobs))) % 16
        blobs += b"\0" * pad
        off = pos + len(blobs)
        crc = zlib.crc32(data) & 0xFFFFFFFF
        toc += struct.pack("<8I", ident, typ, 0, off, len(data), crc, 1, 0)
        blobs += data
    return struct.pack("<4s3I", b"P6PK", 1, n, 0) + bytes(toc) + bytes(blobs)


def import_stadiums(args):
    src = Ps2Source(args.source)
    entries = []
    tex_done = set()
    for s in args.stadiums:
        base = PS2_GROUP[s * 6]
        print("estadio %2d %-24s grupo %d" % (s, STAD_NAMES[s], base))
        # modelo principal (slot 8)
        raw = src.entry(base + 8)
        texs = textures_from_package(raw)
        for tid, tx in sorted(texs.items()):
            if tid not in tex_done:
                tex_done.add(tid)
                entries.append(((TYPE_TEX << 24) | tid, TYPE_TEX, tx))
        mesh = mesh_from_models(models_from_package(raw), s, 8, skip_sky=True)
        if mesh:
            entries.append(((TYPE_MESH << 24) | (s << 8) | 8, TYPE_MESH, mesh))
        # publico (slots 0..7) y vallas (slots 9,10)
        for slot in range(8):
            pub = models_from_public(src.entry(base + slot))
            mm = mesh_from_models(pub, s, slot) if pub else None
            if mm:
                entries.append(((TYPE_MESH << 24) | (s << 8) | slot, TYPE_MESH, mm))
        val = models_from_adboards(src.entry(base + 10))
        for i, m in enumerate(val[:2]):
            mm = mesh_from_models([m], s, 9 + i)
            if mm:
                entries.append(((TYPE_MESH << 24) | (s << 8) | 9 + i, TYPE_MESH, mm))
    src.close()
    pack = build_pack(entries)
    with open(args.output, "wb") as f:
        f.write(pack)
    print("escrito %s: %d entradas, %d bytes" % (args.output, len(entries), len(pack)))


def inspect(path):
    d = open(path, "rb").read()
    if len(d) < 16 or d[:4] != b"P6PK":
        sys.exit("no es P6PAK")
    ver, n, _ = struct.unpack_from("<3I", d, 4)
    print("P6PAK v%d, %d entradas, %d bytes" % (ver, n, len(d)))
    counts = {}
    for i in range(n):
        ident, typ, flags, off, size, crc, v, res = struct.unpack_from("<8I", d, 16 + 32 * i)
        bl = d[off:off + size]
        ok = (zlib.crc32(bl) & 0xFFFFFFFF) == crc
        info = ""
        if typ == TYPE_MESH and bl[:4] == MAGIC_MESH:
            nv, nt, ns = struct.unpack_from("<3I", bl, 8)
            info = "P6M2 nv=%d nt=%d ns=%d" % (nv, nt, ns)
        elif typ == TYPE_TEX and bl[:4] == MAGIC_TEX:
            w, h, fmt, fl, pal = struct.unpack_from("<5I", bl, 8)
            info = "P6TX %dx%d fmt=%d pal=%d" % (w, h, fmt, pal)
        counts[typ] = counts.get(typ, 0) + 1
        print("  id=%08X type=%d size=%6d crc=%s %s" % (ident, typ, size, "ok" if ok else "MAL", info))
    print("resumen:", counts)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("stadiums")
    s.add_argument("source")
    s.add_argument("output")
    s.add_argument("--stadium", type=int, action="append", default=[])
    s.add_argument("--all", action="store_true")
    s.set_defaults(fn=import_stadiums)
    s = sp.add_parser("inspect"); s.add_argument("pack"); s.set_defaults(fn=lambda a: inspect(a.pack))
    a = ap.parse_args()
    if a.cmd == "stadiums":
        a.stadiums = a.stadium or list(range(36))
    a.fn(a)


if __name__ == "__main__":
    main()
