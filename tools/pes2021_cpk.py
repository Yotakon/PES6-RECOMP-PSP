#!/usr/bin/env python3
"""Lee y extrae ficheros de un CPK de PES 2021 (CRI FileMajik, PC).

Formato: cabecera "CPK " + tabla @UTF cifrada (XOR de cpktools: c=0x5f, m=0x15;
se descifra por XOR acumulado) en 0x10 -> CpkHeader con TocOffset/ContentOffset;
la TOC va en TocOffset+0x10 (tambien @UTF cifrada) con DirName/FileName/FileSize/
FileOffset/ExtractSize. Los FileOffset son relativos a min(ContentOffset, TocOffset)
(0x800 en dt00_x64.cpk). Las entradas de texto se extraen tal cual; CRILAYLA y el envoltorio QWESYS+zlib se descomprimen.
Probado con datos reales: dt00_x64.cpk -> oral_bsm.ftex (512x512 DXT1, 77648 B),
oral_nrm/srm/trm.ftex y la lista completa de la tabla comun (556 ficheros).

  pes2021_cpk.py list dt00_x64.cpk [--grep TEXTO]
  pes2021_cpk.py extract dt00_x64.cpk DIR_SALIDA [--grep TEXTO] [--name NOMBRE]
"""
import argparse
import os
import struct
import sys
import zlib

COLT = {0x0b: "data", 0x0a: "str", 0x08: "f", 0x06: "Q", 0x05: "l",
        0x04: "L", 0x03: "h", 0x02: "H", 0x01: "b", 0x00: "B"}


def _chiper(data):
    c, m = 0x5f, 0x15
    out = bytearray(len(data))
    for i, x in enumerate(data):
        out[i] = x ^ (c & 0xFF)
        c = (c * m) & 0xFF
    return bytes(out)


def crilayla(src):
    """Descomprime una entrada CRILAYLA del CPK (dt00_x64.cpk de PES 2020)."""
    import struct
    usize, hoff = struct.unpack_from("<II", src, 8)
    out = bytearray(usize + 0x100)
    out[:0x100] = src[hoff + 0x10:hoff + 0x110]
    st = {"pos": len(src) - 0x100 - 1, "pool": 0, "left": 0}

    def bits(n):
        v = 0
        while n:
            if st["left"] == 0:
                st["pool"] = src[st["pos"]]
                st["left"] = 8
                st["pos"] -= 1
            k = min(st["left"], n)
            v = (v << k) | ((st["pool"] >> (st["left"] - k)) & ((1 << k) - 1))
            st["left"] -= k
            n -= k
        return v

    end = 0x100 + usize - 1
    done = 0
    while done < usize:
        if bits(1):
            ref = end - done + bits(13) + 3
            length = 3
            for lvl in (2, 3, 5, 8):
                x = bits(lvl)
                length += x
                if x != (1 << lvl) - 1:
                    break
            else:
                while True:
                    x = bits(8)
                    length += x
                    if x != 255:
                        break
            for _ in range(length):
                out[end - done] = out[ref]
                ref -= 1
                done += 1
        else:
            out[end - done] = bits(8)
            done += 1
    return bytes(out)


def parse_utf(data, off):
    raw = data[off:off + 8]
    if raw[:4] == b"\x1f\x9e\xf3\xf5":
        hdr = _chiper(raw)
        size8 = struct.unpack(">I", hdr[4:8])[0]
        raw = _chiper(data[off:off + 8 + size8])
    else:
        size8 = struct.unpack(">I", raw[4:8])[0]
        raw = data[off:off + 8 + size8]
    if raw[:4] != b"@UTF":
        raise SystemExit("no @UTF en 0x%x: %r" % (off, raw[:4]))
    content = raw[8:]
    rows_off, str_off, _data_off, tname_off, ncols, row_width, nrows = \
        struct.unpack(">LLLLHHL", content[:0x18])

    def getstr(o):
        end = content.index(b"\x00", str_off + o)
        return content[str_off + o:end].decode("utf-8", "replace")

    pos = 0x18
    cols = []
    for _ in range(ncols):
        typeid, noff = struct.unpack_from(">BL", content, pos)
        pos += 5
        name = getstr(noff)
        storage, typ = typeid & 0xF0, typeid & 0x0F
        const = None
        if storage == 0x30:
            if typ == 0x0a:
                const = getstr(struct.unpack_from(">L", content, pos)[0])
                pos += 4
            elif typ == 0x0b:
                const = struct.unpack_from(">II", content, pos)
                pos += 8
            else:
                f = ">" + COLT[typ]
                const = struct.unpack_from(f, content, pos)[0]
                pos += struct.calcsize(f)
        cols.append((name, storage, typ, const))
    rows = []
    pos = rows_off
    for _ in range(nrows):
        start = pos
        row = {}
        for name, storage, typ, const in cols:
            if storage == 0x30:
                row[name] = const
            elif storage == 0x10:
                row[name] = 0
            elif storage == 0x50:
                if typ == 0x0a:
                    o = struct.unpack_from(">L", content, pos)[0]
                    pos += 4
                    row[name] = getstr(o)
                elif typ == 0x0b:
                    row[name] = struct.unpack_from(">II", content, pos)
                    pos += 8
                else:
                    f = ">" + COLT[typ]
                    row[name] = struct.unpack_from(f, content, pos)[0]
                    pos += struct.calcsize(f)
        if pos - start != row_width:
            raise SystemExit("fila UTF de tamano inesperado (%d != %d)" % (pos - start, row_width))
        rows.append(row)
    return rows


def read_cpk(path):
    d = open(path, "rb").read()
    if d[:4] != b"CPK ":
        raise SystemExit("no es CPK: %r" % d[:4])
    hdr = parse_utf(d, 0x10)[0]
    toc = parse_utf(d, hdr["TocOffset"] + 0x10)
    add = min(hdr["ContentOffset"], hdr["TocOffset"])
    return d, hdr, toc, add


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for nm, h in (("list", "lista el contenido del CPK"),
                  ("extract", "extrae ficheros del CPK")):
        p = sub.add_parser(nm, help=h)
        p.add_argument("cpk", help="CPK de PES 2021 (p.ej. dt00_x64.cpk)")
        if nm == "extract":
            p.add_argument("salida", help="carpeta de salida")
        p.add_argument("--grep", default="", help="filtra por texto en ruta/nombre (sin mayusculas)")
        p.add_argument("--name", action="append", default=[],
                       help="nombre de fichero exacto (repetible; solo extract)")
    a = ap.parse_args()
    d, hdr, rows, add = read_cpk(a.cpk)
    grep = a.grep.lower()
    n = 0
    for r in rows:
        path = os.path.join(r.get("DirName", ""), r.get("FileName", "")).replace("\\", "/")
        if grep and grep not in path.lower():
            continue
        if a.name and r.get("FileName", "") not in a.name and path not in a.name:
            continue
        off = add + int(r["FileOffset"])
        sz = int(r["FileSize"])
        ext = int(r.get("ExtractSize", sz))
        if a.cmd == "list":
            print("%-8d %-62s off=0x%x size=%d extract=%d" % (int(r.get("ID", 0)), path, off, sz, ext))
        else:
            dst = os.path.join(a.salida, path.lstrip("/"))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            data = d[off:off + sz]
            if data[:8] == b"CRILAYLA":
                data = crilayla(data)
            elif len(data) >= 16 and data[2:8] == b"QWESYS":
                # Envoltorio QWESYS (p.ej. dt18 constant_match.bin): cabecera 16 B
                # (ff 10 "QWESYS", u32 tam_comp, u32 tam_sin_comprimir) + zlib.
                csize, usize = struct.unpack_from("<II", data, 8)
                out = zlib.decompress(data[16:])
                if len(out) != usize or csize != len(data) - 16:
                    raise SystemExit("%s: QWESYS inconsistente (%d/%d, %d/%d)" %
                                     (dst, len(out), usize, len(data) - 16, csize))
                data = out
            open(dst, "wb").write(data)
            print("%s: %d B (offset 0x%x, extract %d)" % (dst, len(data), off, ext))
        n += 1
    if a.cmd == "list":
        print("%d fichero(s) de %d en %s" % (n, len(rows), a.cpk))
    elif n == 0:
        raise SystemExit("ningun fichero coincide")
    return 0


if __name__ == "__main__":
    sys.exit(main())
