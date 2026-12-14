#!/usr/bin/env python3
"""Dump the PS2 Master League development curves and emit C.

For the port use --export with PES6's masterleague.ovl (from OVER.AFS). The rest reads the
six curves of PES 2011's fantasista.ovl, which are PES6's first six.

The PS2 keeps the player growth in fantasista.ovl: six curves of 30 int16
entries, one per age 15..44, at virtual 0xBC5D40 (file offset 0x0A5540).
The values are hundredths of a stat point per age; negative is the decline
after the peak. Used by 0xB471E0 (sum between ages) and 0xB4C220 (a stat's
growth), applied by 0xB46FA0 (stat + growth/100, clamp 1..99).

    tools/ps2_ml_curves.py ~/ps2work/ps2_over/025.bin
    tools/ps2_ml_curves.py ~/ps2work/ps2_over/025.bin --check runtime/common/ml_dev.c

--check compares the overlay with the CURVE table already in ml_dev.c and
exits non-zero on any difference, so the port's table cannot drift.
"""
import argparse
import re
import struct
import sys

BASE = 0xB20800          # fantasista.ovl load address
TABLE = 0xBC5D40         # gp0xffff8cfc + 0x8c0 of the overlay's GP
CURVES = 6
AGES = 30
AGE_MIN = 15


def read_table(path):
    data = open(path, "rb").read()
    if data[:4] != b"MWo3":
        sys.exit(f"{path}: not a MWo3 overlay")
    _, base, _ = struct.unpack_from("<III", data, 4)
    off = TABLE - base
    if not 0 <= off < len(data) - CURVES * AGES * 2:
        sys.exit(f"{path}: base 0x{base:X} does not reach 0x{TABLE:X}")
    return [list(struct.unpack_from(f"<{AGES}h", data, off + c * AGES * 2))
            for c in range(CURVES)]


def export(overlay, out):
    """All 256 curves of PES6's masterleague.ovl, as the port reads them (ml_curves.bin)."""
    data = open(overlay, "rb").read()
    first = struct.pack("<14h", *[125] * 12, -250, -250)
    off = data.find(first)
    if data[:4] != b"MWo3" or off < 0 or off + 256 * AGES * 2 > len(data):
        sys.exit(f"{overlay}: not PES6's masterleague.ovl")
    open(out, "wb").write(data[off:off + 256 * AGES * 2])
    print(f"ok: {out}")


def table_from_c(path):
    src = open(path).read()
    block = src.split("static const int16_t CURVE")[1].split("};")[0]
    return [[int(x) for x in re.findall(r"-?\d+", row)]
            for row in re.findall(r"\{([^{}]*)\}", block)]


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("overlay", help="fantasista.ovl (0x2F, base 0xB20800)")
    ap.add_argument("--check", metavar="ML_DEV_C",
                    help="compare against the CURVE table of runtime/common/ml_dev.c")
    ap.add_argument("--c", action="store_true", help="print the C initialiser")
    ap.add_argument("--export", metavar="ML_CURVES_BIN",
                    help="write PES6's 256 curves (overlay = its masterleague.ovl)")
    a = ap.parse_args()

    if a.export:
        export(a.overlay, a.export)
        return 0

    curves = read_table(a.overlay)

    if a.check:
        have = table_from_c(a.check)
        if have != curves:
            for i, (x, y) in enumerate(zip(curves, have)):
                if x != y:
                    print(f"curva {i}: overlay {x}\n         {a.check} {y}")
            print("DIFERENTE")
            return 1
        print(f"ok: {CURVES}x{AGES} identicas al overlay")
        return 0

    if a.c:
        print("static const int16_t CURVE[PES6_ML_CURVES][PES6_ML_AGES] = {")
        for row in curves:
            for i in range(0, AGES, 16):
                chunk = ", ".join(str(v) for v in row[i:i + 16])
                print(("    { " if i == 0 else "      ") + chunk +
                      ("," if i + 16 < AGES else " },"))
        print("};")
        return 0

    for i, row in enumerate(curves):
        print(f"curva {i}: " + ", ".join(str(v) for v in row))
    print(f"\n(sumas: " + ", ".join(
        f"{c}={sum(r[:k])}" for c, r in enumerate(curves) for k in (1, AGES)) + ")")
    return 0


if __name__ == "__main__":
    sys.exit(main())
