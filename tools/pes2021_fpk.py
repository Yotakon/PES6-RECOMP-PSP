#!/usr/bin/env python3
"""Lista y extrae FPK ("foxfpk") de PES 2018-2021 (face.fpk, common_package.fpk...).

Formato verificado con datos reales (Valderrama face.fpk, Maradona face.fpk y
common_package.fpk de dt00_x64.cpk):
  - 0x00 "foxfpk\0"; 0x24 u32 numero de ficheros
  - 0x30: tabla de n entradas de 0x30 B: u64 offset, u64 tamano, u64 offset_nombre,
    u64 flags, 16 B MD5
  - los nombres (cadenas NUL) empiezan despues de la tabla; los datos van por offset.
El contenido FMDL/SKL se extrae tal cual (son FMDL "FMDL" o SKL con cabecera u32).

  pes2021_fpk.py list common_package.fpk [--grep TEXTO]
  pes2021_fpk.py extract common_package.fpk DIR_SALIDA [--name eye_new.fmdl ...]
"""
import argparse
import os
import struct
import sys


def entries(path):
    d = open(path, "rb").read()
    if d[:6] != b"foxfpk":
        raise SystemExit("no es FPK foxfpk: %r" % d[:8])
    n = struct.unpack_from("<I", d, 0x24)[0]
    out = []
    for i in range(n):
        off, size, no, flags = struct.unpack_from("<QQQQ", d, 0x30 + i * 0x30)
        if no >= len(d):
            continue
        end = d.find(b"\x00", no)
        name = d[no:end].decode("utf-8", "replace")
        out.append((name, off, size, flags, d[off:off + size]))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for nm in ("list", "extract"):
        p = sub.add_parser(nm)
        p.add_argument("fpk")
        if nm == "extract":
            p.add_argument("salida")
        p.add_argument("--grep", default="", help="filtra por texto (sin mayusculas)")
        p.add_argument("--name", action="append", default=[], help="nombre exacto (repetible)")
    a = ap.parse_args()
    grep = a.grep.lower()
    n = 0
    for name, off, size, flags, data in entries(a.fpk):
        if grep and grep not in name.lower():
            continue
        base = name.split("/")[-1]
        if a.name and base not in a.name and name not in a.name:
            continue
        if a.cmd == "list":
            print("%-56s off=0x%x size=%d flags=%d" % (name, off, size, flags))
        else:
            dst = os.path.join(a.salida, base)
            os.makedirs(os.path.dirname(dst) or ".", exist_ok=True)
            open(dst, "wb").write(data)
            print("%s: %d B (off 0x%x)" % (dst, len(data), off))
        n += 1
    if a.cmd == "list":
        print("%d fichero(s)" % n)
    elif not n:
        raise SystemExit("ningun fichero coincide")
    return 0


if __name__ == "__main__":
    sys.exit(main())
