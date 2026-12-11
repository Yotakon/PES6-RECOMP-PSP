#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, kitserver11/tools/pes6_port/pes6_models.py (GPL-3). Copia para el port nativo de PES 6
# (repo Yotakon/PES6-RECOMP-PSP, rama uv-ps2-nodos). No se modifica el original.
"""Modelos de cuerpo/camiseta de PES 6 en 0_text.afs (PSP y PS2): listar y leer sus trozos de geometria.

Estado: LECTOR PARCIAL. Lee la estructura de cada modelo y los vertices en bruto (posiciones int16, pesos, UV);
NO compone el esqueleto, asi que las posiciones no son todavia las del cuerpo en pose. Ver docs/formato-pes6-psp.md,
seccion "Modelos de cuerpo en 0_text.afs".

Resumen del formato (PSP, comprobado en los 193 modelos 1128-1320, 0 errores de tamano):
  entrada = envoltura 00 06 01 00 + zlib -> contenedor {n=5, 8, offsets[5]} -> 5 bloques "03 00 FF FF".
  Bloque: cabecera de 0x80 bytes, +0x0C n.o de matrices de la tabla 1 (19, desde 0x80), +0x14 n.o de la tabla 2
  (desde +0x1C), +0x24 inicio de los trozos, +0x2C tamano total. Cada trozo: u32 tamano, +0x10 n.o de vertices,
  +0x2C VERTEXTYPE de la GPU, lista de comandos desde +0xB0 (BASE, BONEN/CALL de matrices, VTYPE, ORIGIN, VADDR,
  PRIM, OFFSET, RET) y los vertices justo despues del RET.
  Direccion de matriz (CALL a): k = a / 0x40; k < 19 -> bloque[0x80 + 0x40 k]; si no -> bloque[0x5C0 + 0x40 (k - 19)].

Uso:
  pes6_models.py map   0_text.afs 1129 1320      agrupa las entradas por contenido de cada bloque (duplicados)
  pes6_models.py list  0_text.afs 1162 [BLOQUE]  trozos de un modelo: vertices, VERTEXTYPE, tiras, matrices
  pes6_models.py check 0_text.afs 1129 1320      comprueba que todos los trozos cuadran con su tamano
  pes6_models.py boots 0_text.afs 1129 1277      localiza el trozo de los botines de cada modelo y agrupa sus variantes

El trozo de botin es el que tiene en +0x34 el indice del nodo 0x70 de la lista de ids (+0x38/+0x3C del bloque); sus UV
ocupan el primer tercio de la textura de botin (u de 0 a 0,33, v de 0 a 1).
"""
import argparse
import hashlib
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pes6_afs  # noqa: E402

WRAPS = (b"\x00\x06\x01\x00", b"\x00\x0e\x01\x00", b"\x00\x04\x01\x00", b"\x00\x01\x01\x00", b"\x00\x00\x01\x00")


def read_entry(f, ents, i):
    off, size = ents[i]
    f.seek(off)
    return f.read(size)


def unwrap(raw):
    """Envoltura con zlib -> datos, o None si no es zlib normal (p. ej. las entradas con compresion sin identificar)."""
    if len(raw) < 0x20 or raw[:4] not in WRAPS:
        return None
    comp, orig = struct.unpack_from("<II", raw, 4)
    try:
        d = zlib.decompressobj().decompress(raw[0x20:0x20 + comp])
    except zlib.error:
        return None
    return d if len(d) == orig else None


def parts(d):
    """Contenedor {n, 8, offsets[n]} -> lista de bloques."""
    n, eight = struct.unpack_from("<II", d, 0)
    if eight != 8 or n > 4096:
        return None
    offs = list(struct.unpack_from("<%dI" % n, d, 8)) + [len(d)]
    return [d[offs[k]:offs[k + 1]] for k in range(n)]


def vtype_layout(vt):
    """(tamano, {campo: (desplazamiento, formato[, n])}) de un VERTEXTYPE de la GPU de la PSP."""
    tt, ct, nt, pt, wt = vt & 3, (vt >> 2) & 7, (vt >> 5) & 3, (vt >> 7) & 3, (vt >> 9) & 3
    nw = ((vt >> 14) & 7) + 1 if wt else 0
    sizes = {0: 1, 1: 1, 2: 2, 3: 4}
    off, o = 0, {}

    def align(a):
        nonlocal off
        off = (off + a - 1) & ~(a - 1)
    if wt:
        align(sizes[wt]); o["w"] = (off, wt, nw); off += sizes[wt] * nw
    if tt:
        align(sizes[tt]); o["t"] = (off, tt); off += 2 * sizes[tt]
    if ct:
        csz = 4 if ct == 7 else 2
        align(csz); o["c"] = (off, ct); off += csz
    if nt:
        align(sizes[nt]); o["n"] = (off, nt); off += 3 * sizes[nt]
    if pt:
        align(sizes[pt]); o["p"] = (off, pt); off += 3 * sizes[pt]
    mx = max(sizes[x] for x in (wt, tt, nt, pt))
    if ct:
        mx = max(mx, 4 if ct == 7 else 2)
    align(mx)
    return off, o


def read_vertex(m, p, o):
    v = {}
    if "p" in o:
        off, pt = o["p"]
        v["p"] = (tuple(x / 32768.0 for x in struct.unpack_from("<hhh", m, p + off)) if pt == 2 else
                  tuple(x / 128.0 for x in struct.unpack_from("<bbb", m, p + off)) if pt == 1 else
                  struct.unpack_from("<fff", m, p + off))
    if "w" in o:
        off, wt, nw = o["w"]
        v["w"] = ([x / 32768.0 for x in struct.unpack_from("<%dH" % nw, m, p + off)] if wt == 2 else
                  [x / 128.0 for x in struct.unpack_from("<%dB" % nw, m, p + off)] if wt == 1 else
                  list(struct.unpack_from("<%df" % nw, m, p + off)))
    if "n" in o:
        off, nt = o["n"]
        v["n"] = (tuple(x / 127.0 for x in struct.unpack_from("<bbb", m, p + off)) if nt == 1 else
                  tuple(x / 32767.0 for x in struct.unpack_from("<hhh", m, p + off)) if nt == 2 else
                  struct.unpack_from("<fff", m, p + off))
    if "t" in o:
        off, tt = o["t"]
        v["t"] = (tuple(x / 32768.0 for x in struct.unpack_from("<HH", m, p + off)) if tt == 2 else
                  tuple(x / 128.0 for x in struct.unpack_from("<BB", m, p + off)) if tt == 1 else
                  struct.unpack_from("<ff", m, p + off))
    return v


def matrix_offset(a):
    k = a // 0x40
    return 0x80 + 0x40 * k if k < 19 else 0x5C0 + 0x40 * (k - 19)


def parse_chunks(m):
    """Trozos de un bloque de modelo: dict(off, size, nverts, vtype, vsz, vdata, bonecalls, strips[(tipo, [vertices])])."""
    first = struct.unpack_from("<I", m, 0x24)[0]
    total = struct.unpack_from("<I", m, 0x2C)[0]
    chunks, c = [], first
    while c + 0xB0 < len(m):
        size = struct.unpack_from("<I", m, c)[0]
        if size == 0 or c + size > len(m) + 16:
            break
        ch = dict(off=c, size=size, nverts=struct.unpack_from("<I", m, c + 0x10)[0], vtype=0, bonecalls=[],
                  strips=[])
        start = struct.unpack_from("<I", m, c + 0x30)[0]
        p, org, vaddr, prims = c + (start if 0x80 <= start <= 0xB0 and start % 4 == 0 else 0xB0), 0, 0, []
        while p + 4 <= len(m):
            w = struct.unpack_from("<I", m, p)[0]
            cmd, a = w >> 24, w & 0xFFFFFF
            if cmd == 0x0A:
                ch["bonecalls"].append(a)
            elif cmd == 0x12:
                ch["vtype"] = a
            elif cmd == 0x14:
                org = p
            elif cmd == 0x01:
                vaddr = a
            elif cmd == 0x04:
                prims.append(((a >> 16) & 7, a & 0xFFFF))
            elif cmd == 0x0B:
                break
            p += 4
        vsz, lay = vtype_layout(ch["vtype"])
        q = org + vaddr
        ch["vsz"], ch["vdata"] = vsz, q
        for t, n in prims:
            st = []
            for _ in range(n):
                st.append(read_vertex(m, q, lay))
                q += vsz
            ch["strips"].append((t, st))
        chunks.append(ch)
        c += size
        if c >= total:
            break
    return chunks


def chunk_ok(ch):
    """El final de los vertices cae en los ultimos 16 bytes del trozo (relleno de alineacion)."""
    return 0 <= ch["off"] + ch["size"] - (ch["vdata"] + ch["nverts"] * ch["vsz"]) < 16


def load_model(f, ents, i):
    d = unwrap(read_entry(f, ents, i))
    return parts(d) if d else None


def uv_box(c):
    us, vs = [], []
    for t, st in c["strips"]:
        for v in st:
            if "t" in v:
                us.append((v["t"][0] * 32768 - 0x8000) / 4096.0)
                vs.append((v["t"][1] * 32768 - 0x8000) / 4096.0)
    return (min(us), max(us), min(vs), max(vs)) if us else None


def node_ids(m):
    """Lista de ids de nodo del bloque (cuenta en +0x38, desplazamiento en +0x3C)."""
    n, off = struct.unpack_from("<II", m, 0x38)
    return list(struct.unpack_from("<%dI" % n, m, off))


def boot_chunks(m, chunks):
    """Trozos que usan el nodo 0x70, que es el que desplaza las UV del panel de la textura de botin (el juego lo hace en
    0x08843308 con 0x08828E84(estado, 0x70); el campo +0x34 de cada trozo es el indice de su nodo en node_ids)."""
    ids = node_ids(m)
    if 0x70 not in ids:
        return []
    ix = ids.index(0x70)
    return [k for k, c in enumerate(chunks) if struct.unpack_from("<I", m, c["off"] + 0x34)[0] == ix]


def cmd_boots(a):
    groups = {}
    with open(a.afs, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        for i in range(a.first, a.last + 1):
            bl = load_model(f, ents, i)
            if not bl:
                continue
            for b in (1, 2, 3, 4):
                m = bl[b]
                chs = parse_chunks(m)
                for k in boot_chunks(m, chs):
                    c = chs[k]
                    key = (b, c["nverts"], hashlib.md5(m[c["off"] + 0xB0:c["off"] + c["size"]]).hexdigest()[:8])
                    groups.setdefault(key, []).append((i - a.first, k))
    for (b, nv, h), v in sorted(groups.items()):
        print("bloque %d, %d vertices, geometria %s: %d entradas (indice relativo %s) trozo n.o %s" % (
            b, nv, h, len(v), [x[0] for x in v[:10]], sorted(set(x[1] for x in v))))


def cmd_map(a):
    with open(a.afs, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        groups = {}
        for i in range(a.first, a.last + 1):
            bl = load_model(f, ents, i)
            if not bl:
                print("%d: no es un modelo con zlib" % i)
                continue
            for b, blk in enumerate(bl):
                groups.setdefault(b, {}).setdefault(hashlib.md5(blk).hexdigest(), []).append(i)
    for b in sorted(groups):
        g = groups[b]
        print("bloque %d: %d versiones distintas" % (b, len(g)))
        for h, v in sorted(g.items(), key=lambda kv: -len(kv[1]))[:a.top]:
            print("   %3d entradas: %s%s" % (len(v), v[:12], " ..." if len(v) > 12 else ""))


def cmd_list(a):
    with open(a.afs, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        bl = load_model(f, ents, a.entry)
    if not bl:
        sys.exit("la entrada %d no es un modelo con zlib" % a.entry)
    for b, m in enumerate(bl):
        if a.block is not None and b != a.block:
            continue
        try:
            chs = parse_chunks(m)
        except struct.error as e:
            print("bloque %d (%d bytes): no se pudo leer (%s)" % (b, len(m), e))
            continue
        print("bloque %d (%d bytes): %d trozos" % (b, len(m), len(chs)))
        for k, c in enumerate(chs):
            print("  %2d off=0x%X vertices=%d VERTEXTYPE=0x%X tam_vertice=%d tiras=%s matrices=%s%s" % (
                k, c["off"], c["nverts"], c["vtype"], c["vsz"], [len(s) for _, s in c["strips"]],
                ["0x%X" % x for x in c["bonecalls"]], "" if chunk_ok(c) else "  <-- NO CUADRA"))


def cmd_check(a):
    bad = total = 0
    with open(a.afs, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        for i in range(a.first, a.last + 1):
            bl = load_model(f, ents, i)
            if not bl:
                continue
            for b, m in enumerate(bl):
                try:
                    for c in parse_chunks(m):
                        total += 1
                        if not chunk_ok(c):
                            bad += 1
                            print("entrada %d bloque %d trozo 0x%X no cuadra" % (i, b, c["off"]))
                except struct.error:
                    print("entrada %d bloque %d: no es un bloque de trozos" % (i, b))
    print("%d trozos, %d que no cuadran" % (total, bad))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("map"); p.add_argument("afs"); p.add_argument("first", type=int); p.add_argument("last", type=int)
    p.add_argument("--top", type=int, default=6); p.set_defaults(fn=cmd_map)
    p = sub.add_parser("list"); p.add_argument("afs"); p.add_argument("entry", type=int)
    p.add_argument("block", type=int, nargs="?"); p.set_defaults(fn=cmd_list)
    p = sub.add_parser("boots"); p.add_argument("afs"); p.add_argument("first", type=int)
    p.add_argument("last", type=int); p.set_defaults(fn=cmd_boots)
    p = sub.add_parser("check"); p.add_argument("afs"); p.add_argument("first", type=int)
    p.add_argument("last", type=int); p.set_defaults(fn=cmd_check)
    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
