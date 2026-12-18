#!/usr/bin/env python3
"""Busca accesos directos de memoria MIPS a un rango de direcciones absolutas.

Escanea un binario MIPS32 little-endian siguiendo constantes formadas por
`lui` + `addiu`/`ori`/`addu`/`or` (propagacion lineal por registro, con
reinicio en llamadas `jal`).  Sirve para inventariar campos de estructuras
globales cuando el direccionamiento se calcula con constantes de 16 bits
p. ej. `0x55DE5D + slot*0x344 + team*0x6880` en PES 5 o
`0x8A3022D + slot*0x348 + team*0x6900` en PES 6.

No sustituye a Ghidra para casos con MMI/mult1, pero permite comprobar
rapidamente si una direccion concreta (p. ej. 0x55DE85) tiene referencias.

Uso:
  scan_mips_addr.py --file build/pes5_analysis/pes5_game.ovl \
      --base 0x8e9800 --start 0x55de5d --end 0x55de9f
  scan_mips_addr.py --file build/pes5_analysis/pes5_game.ovl \
      --base 0x8e9800 --start 0x55de85 --end 0x55de85
  scan_mips_addr.py --file SLES_535.44 --offset 0x800 --base 0x100000 \
      --start 0x55de85 --end 0x55de85

Salida TSV: pc, direccion, tipo (LD/ST), opcode, inmediato.
"""
import argparse
import struct
import sys


LOAD_OPS = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27}
STORE_OPS = {0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E}
MEM_OPS = LOAD_OPS | STORE_OPS
JAL = 3


def scan(data, base, start, end, stores_only=False):
    val = {}
    hits = []
    for off in range(0, len(data) - 3, 4):
        pc = base + off
        w = struct.unpack_from("<I", data, off)[0]
        op = w >> 26
        rs = (w >> 21) & 31
        rt = (w >> 16) & 31
        rd = (w >> 11) & 31
        imm = w & 0xFFFF
        funct = w & 0x3F

        if op == 0x0F:  # lui
            val[rt] = (imm << 16) & 0xFFFFFFFF
            continue
        if op in (0x09, 0x0D):  # addiu / ori
            s = imm if imm < 0x8000 else imm - 0x10000
            a = val.get(rs)
            if isinstance(a, int):
                if op == 0x09:
                    val[rt] = (a + s) & 0xFFFFFFFF
                else:
                    val[rt] = (a | imm) & 0xFFFFFFFF
            else:
                val.pop(rt, None)
            continue
        if op == 0 and funct in (0x21, 0x25):  # addu / or
            a = val.get(rs)
            b = val.get(rt)
            if isinstance(a, int) and isinstance(b, int):
                val[rd] = ((a + b) & 0xFFFFFFFF) if funct == 0x21 else (a | b)
            elif isinstance(a, int) and b is None:
                val[rd] = a
            elif isinstance(b, int) and a is None:
                val[rd] = b
            else:
                val.pop(rd, None)
            if rd == 0:
                val.pop(0, None)
            continue
        if op in MEM_OPS:
            a = val.get(rs)
            if isinstance(a, int):
                s = imm if imm < 0x8000 else imm - 0x10000
                addr = (a + s) & 0xFFFFFFFF
                is_store = op in STORE_OPS
                if start <= addr <= end and (is_store or not stores_only):
                    hits.append((pc, addr, "ST" if is_store else "LD", op, imm))
            if op in LOAD_OPS:
                val.pop(rt, None)
            continue
        if op == 0:
            if rd:
                val.pop(rd, None)
            continue
        if op == JAL:
            # Los helpers pueden destruir temporales; los salvados se conservan.
            for r in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25):
                val.pop(r, None)
            continue
        if op in (0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                  0x0A, 0x0B, 0x0C, 0x0E, 0x0F, 0x10, 0x11, 0x12,
                  0x13, 0x14, 0x15, 0x16, 0x17):
            continue
        val.pop(rt, None)
    return hits


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Escanea binario MIPS32 LE y lista accesos directos a [start,end].",
        epilog="Ejemplo: scan_mips_addr.py --file game.ovl --base 0x8e9800 "
               "--start 0x55de5d --end 0x55de9f")
    ap.add_argument("--file", required=True, help="binario/codigo a escanear")
    ap.add_argument("--offset", default="0", help="offset de archivo del inicio de codigo (hex)")
    ap.add_argument("--base", required=True, help="direccion virtual del byte indicado por --offset")
    ap.add_argument("--start", required=True, help="direccion absoluta inicial (hex)")
    ap.add_argument("--end", required=True, help="direccion absoluta final (hex)")
    ap.add_argument("--stores-only", action="store_true", help="solo escrituras (sb/sh/sw)")
    args = ap.parse_args(argv)
    base = int(args.base, 0)
    offset = int(args.offset, 0)
    start = int(args.start, 0)
    end = int(args.end, 0)
    with open(args.file, "rb") as fh:
        data = fh.read()[offset:]
    hits = scan(data, base, start, end, args.stores_only)
    for pc, addr, kind, op, imm in hits:
        print(f"{pc:08x}\t{addr:08x}\t{kind}\t0x{op:02x}\t0x{imm:04x}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
