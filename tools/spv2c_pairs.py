#!/usr/bin/env python3
"""spv2c_pairs.py --out <cabecera.h> <nombre>=<archivo.spv> [...]
Convierte uno o varios binarios SPIR-V en arrays C `static const uint32_t <nombre>[]`
para los shaders del motor gráfico propio (runtime/render).
"""
import argparse
import struct
import sys


def arr(name, path):
    d = open(path, "rb").read()
    if len(d) % 4:
        raise SystemExit("%s: SPIR-V no alineado a 4 bytes" % path)
    w = struct.unpack("<%dI" % (len(d) // 4), d)
    body = ",".join("0x%08x" % x for x in w)
    return "static const uint32_t %s[%d] = {%s};\n" % (name, len(w), body)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True, help="cabecera C de salida")
    ap.add_argument("pairs", nargs="+", metavar="NOMBRE=SPV", help="array y binario SPIR-V")
    a = ap.parse_args()
    out = ["#include <stdint.h>\n"]
    for p in a.pairs:
        if "=" not in p:
            sys.exit("esperado NOMBRE=ARCHIVO.spv: %s" % p)
        name, path = p.split("=", 1)
        if not name or not name[0].isalpha() and name[0] != "_":
            sys.exit("nombre de array invalido: %s" % name)
        out.append(arr(name, path))
    with open(a.out, "w") as f:
        f.write("".join(out))


if __name__ == "__main__":
    main()
