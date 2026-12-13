#!/usr/bin/env python3
"""Busca microcodigo de VU (VU0/VU1) dentro de un ELF, un AFS de PS2 o un ISO.

No hace falta emulador: recorre los datos tal cual (y descomprime las entradas de AFS
que llevan la cabecera zlib `00 06 01 00` / `00 00 01 00`, como las de PES 6) y busca
dos firmas del microcodigo:

  * `XGKICK` en la palabra lower: `(w & 0x800007FC) == 0x800007FC` (MicroL index 64 =
    LowerOP, T3_00[0x1F]) — el kernel de skinning/dibujo siempre lo lleva.
  * densidad de `NOP` del upper (`0x000002FF`) por ventana de 4 KiB.

Uso:
  vu_find.py <fichero> [--afs] [--window 0x1000] [--min-nop 32] [--iso]
  vu_find.py <fichero> --dump 0xOFF:LEN:salida.bin

Con `--afs` recorre cada entrada del AFS (descomprimiendo si hace falta).
"""
import argparse
import struct
import sys
import zlib

SECTOR = 2048
NOP_UPPER = 0x000002FF
XGKICK_MASK = 0x800007FC


def afs_entries(f):
    """Lista de (offset, tamano) de un AFS (formato AFS o tabla de sectores)."""
    f.seek(0)
    head = f.read(8)
    if head[:4] == b"AFS\0":
        count = struct.unpack_from("<I", head, 4)[0]
        raw = f.read(8 * count)
        return [struct.unpack_from("<II", raw, 8 * i) for i in range(count)]
    first = struct.unpack_from("<I", head, 0)[0]
    f.seek(0)
    raw = f.read(first * SECTOR)
    out = []
    for i in range(len(raw) // 8):
        s, c = struct.unpack_from("<II", raw, 8 * i)
        if s == 0 and c == 0:
            break
        out.append((s * SECTOR, c * SECTOR))
    return out


def unwrap(data):
    """Descomprime la envoltura de entrada de PES (cabecera + zlib)."""
    if len(data) > 0x20 and data[0] == 0 and data[2] == 1 and data[3] == 0:
        comp, orig = struct.unpack_from("<II", data, 4)
        if comp and orig and 0x20 + comp <= len(data) and orig <= (16 << 20):
            try:
                out = zlib.decompress(data[0x20:0x20 + comp])
                if len(out) == orig:
                    return out
            except zlib.error:
                pass
    return data


def scan_blob(tag, data, win, min_nop):
    hits = []
    n = len(data)
    for off in range(0, n - 8, 8):
        lo = struct.unpack_from("<I", data, off)[0]
        if (lo & XGKICK_MASK) == XGKICK_MASK:
            hits.append((off, "XGKICK"))
    # ventanas con muchos NOP en el upper
    nops = []
    for off in range(0, max(1, n - win), win):
        seg = data[off:off + win]
        c = sum(1 for i in range(0, len(seg) - 8, 8)
                if struct.unpack_from("<I", seg, i + 4)[0] == NOP_UPPER)
        if c >= min_nop:
            nops.append((off, c))
    if hits or nops:
        print("%-28s %8d B  XGKICK %d  NOP-win %d" % (tag, n, len(hits), len(nops)))
        for off, kind in hits[:6]:
            print("    %s en 0x%06X" % (kind, off))
        for off, c in nops[:4]:
            print("    NOP x%d en 0x%06X" % (c, off))
    return len(hits), len(nops)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file")
    ap.add_argument("--afs", action="store_true", help="recorrer las entradas del AFS")
    ap.add_argument("--window", default=0x1000, type=lambda s: int(s, 0))
    ap.add_argument("--min-nop", default=32, type=int)
    ap.add_argument("--dump", help="OFF:LEN:SALIDA (bytes tal cual del fichero)")
    a = ap.parse_args()

    if a.dump:
        off, ln, out = a.dump.split(":")
        off, ln = int(off, 0), int(ln, 0)
        with open(a.file, "rb") as f:
            f.seek(off)
            d = f.read(ln)
        open(out, "wb").write(d)
        print("%s: %d bytes" % (out, len(d)))
        return 0

    with open(a.file, "rb") as f:
        if not a.afs:
            data = f.read()
            scan_blob(a.file, data, a.window, a.min_nop)
            return 0
        ents = afs_entries(f)
        print("%s: %d entradas" % (a.file, len(ents)))
        total = 0
        for i, (off, size) in enumerate(ents):
            if not size:
                continue
            f.seek(off)
            blob = unwrap(f.read(size))
            h, _ = scan_blob("entrada %d (0x%X)" % (i, off), blob, a.window, a.min_nop)
            total += h
        print("XGKICK totales:", total)
    return 0


if __name__ == "__main__":
    sys.exit(main())
