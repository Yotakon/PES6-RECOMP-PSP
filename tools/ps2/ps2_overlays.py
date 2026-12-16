#!/usr/bin/env python3
"""Lista y extrae overlays MWo3 de un over.afs de PS2 (PES 5 / PES 6, AFS estandar).

Uso:
    python3 tools/ps2/ps2_overlays.py list OVER.AFS
    python3 tools/ps2/ps2_overlays.py extract OVER.AFS DIR [game.ovl ...]
    python3 tools/ps2/ps2_overlays.py offset OVER.AFS game.ovl 0x008E9880

Cada entrada de OVER.AFS es un overlay MWo3: cabecera de 0x80 bytes (magic, id,
load_addr, code_size, data_size, bss_size, end0, end1 y nombre en +0x20) seguida de
code+data.  La imagen completa se importa en Ghidra como raw con base = load_addr
(el codigo empieza en load_addr + 0x80).  `offset` dice el offset de fichero de una
direccion virtual dentro del overlay extraido (util para leer tablas de datos).
"""
import argparse
import os
import struct
import sys

HDR = 0x80


def read_entries(path):
    with open(path, "rb") as f:
        head = f.read(8)
        if len(head) < 8 or head[:4] != b"AFS\0":
            sys.exit(f"{path}: no es un AFS estandar (AFS\\0)")
        count = struct.unpack_from("<I", head, 4)[0]
        ents = [struct.unpack("<II", f.read(8)) for _ in range(count)]
        out = []
        for idx, (off, size) in enumerate(ents):
            if off + HDR > os.path.getsize(path):
                continue
            f.seek(off)
            h = f.read(HDR)
            if h[:4] != b"MWo3":
                continue
            oid = struct.unpack_from("<I", h, 4)[0]
            load, code, data_size, bss, end0, end1 = struct.unpack_from("<IIIIII", h, 8)
            name = h[0x20:0x80].split(b"\0", 1)[0].decode("latin-1")
            out.append(dict(idx=idx, off=off, size=size, id=oid, name=name, load=load,
                            code=code, data=data_size, bss=bss, end0=end0, end1=end1))
        return out


def cmd_list(a):
    for e in read_entries(a.afs):
        print("%2d\t%-24s\tid=%02X\tload=0x%08X\tcode=0x%06X\tdata=0x%06X\tbss=0x%06X\tsize=%d" % (
            e["idx"], e["name"], e["id"], e["load"], e["code"], e["data"], e["bss"], e["size"]))


def cmd_extract(a):
    os.makedirs(a.dir, exist_ok=True)
    wanted = set(a.names)
    n = 0
    with open(a.afs, "rb") as f:
        for e in read_entries(a.afs):
            if wanted and e["name"] not in wanted:
                continue
            f.seek(e["off"])
            payload = f.read(e["size"])
            out = os.path.join(a.dir, e["name"])
            with open(out, "wb") as o:
                o.write(payload)
            print("%s -> %s (%d B)" % (e["name"], out, len(payload)))
            n += 1
    if wanted:
        missing = wanted - {e["name"] for e in read_entries(a.afs)}
        if missing:
            print("no encontrados: " + ", ".join(sorted(missing)), file=sys.stderr)
    print("extraidos %d overlays en %s" % (n, a.dir))


def cmd_offset(a):
    ents = read_entries(a.afs)
    e = next((x for x in ents if x["name"] == a.overlay), None)
    if e is None:
        sys.exit(f"{a.overlay}: overlay no encontrado en {a.afs}")
    addr = int(a.addr, 0)
    off = addr - e["load"]
    if not 0 <= off <= e["size"]:
        sys.exit(f"0x{addr:X} fuera de {e['name']} (load=0x{e['load']:08X}, size=0x{e['size']:X})")
    print("0x%08X -> offset 0x%X en %s (code empieza en 0x%08X)" % (
        addr, off, e["name"], e["load"] + HDR))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = p.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("list", help="lista overlays MWo3"); s.add_argument("afs"); s.set_defaults(fn=cmd_list)
    s = sp.add_parser("extract", help="extrae overlays completos"); s.add_argument("afs"); s.add_argument("dir")
    s.add_argument("names", nargs="*"); s.set_defaults(fn=cmd_extract)
    s = sp.add_parser("offset", help="direccion virtual -> offset del overlay")
    s.add_argument("afs"); s.add_argument("overlay"); s.add_argument("addr"); s.set_defaults(fn=cmd_offset)
    a = p.parse_args()
    a.fn(a)


if __name__ == "__main__":
    sys.exit(main())
