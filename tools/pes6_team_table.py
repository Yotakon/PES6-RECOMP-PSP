#!/usr/bin/env python3
"""Dump the team table of PES 6 PSP (ULES00476) from the decrypted EBOOT ELF.

`0x089AA89C` holds 296 records of 16 bytes (docs/21 §2c): u32 name pointer, u32
abbreviation pointer, two u16 values and a u32 of flags.  Records `0..276` are the
teams with a kit slot in `0_text.afs` (`5606 + 12*id + 3*slot`); the rest are
internal names (MyTeam, HisTeam, ML helpers, ...).  The default output is the
canonical list used by `tools/kits_pc_pack.py`, which must not take a mod's
`uni/map.txt` as the list of game teams.

    bash tools/decrypt_eboot.sh ULES00476.iso EBOOT.elf
    python3 tools/pes6_team_table.py EBOOT.elf tools/data/pes6_teams.txt
"""
import argparse
import struct
import sys

TEAM_TABLE = 0x089AA89C
TEAM_COUNT = 296
TEAM_SIZE = 16


def load_segments(d):
    if d[:4] != b"\x7fELF":
        raise ValueError("no es un ELF descifrado (falta 7f 45 4c 46)")
    e_phoff = struct.unpack_from("<I", d, 28)[0]
    e_phentsize, e_phnum = struct.unpack_from("<HH", d, 42)
    segs = []
    for i in range(e_phnum):
        p_type, p_offset, p_vaddr, _paddr, p_filesz, p_memsz, _flags, _align = struct.unpack_from(
            "<IIIIIIII", d, e_phoff + i * e_phentsize)
        if p_type == 1:
            segs.append((p_vaddr, p_offset, p_filesz, p_memsz))
    return segs


def read_at(d, segs, addr, n):
    for vaddr, off, filesz, _memsz in segs:
        if vaddr <= addr and addr + n <= vaddr + filesz:
            o = off + (addr - vaddr)
            return d[o:o + n]
    return None


def cstr(d, segs, addr):
    if not addr:
        return ""
    for vaddr, off, filesz, _memsz in segs:
        if vaddr <= addr < vaddr + filesz:
            o = off + (addr - vaddr)
            end = d.find(b"\0", o, off + filesz)
            if end < 0:
                end = off + filesz
            return d[o:end].decode("latin-1", "replace")
    return ""


def rows(d, limit):
    segs = load_segments(d)
    out = []
    for i in range(min(TEAM_COUNT, limit + 1)):
        b = read_at(d, segs, TEAM_TABLE + i * TEAM_SIZE, TEAM_SIZE)
        if not b or len(b) != TEAM_SIZE:
            raise ValueError("tabla de equipos fuera del ELF en el indice %d" % i)
        namep, abbrp = struct.unpack_from("<II", b, 0)
        out.append((i, cstr(d, segs, abbrp), cstr(d, segs, namep)))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("elf", help="EBOOT ELF descifrado (tools/decrypt_eboot.sh)")
    ap.add_argument("output", nargs="?", default="-", help="archivo de salida (por defecto stdout)")
    ap.add_argument("--max", type=int, default=276,
                    help="ultimo indice de equipo con kit (por defecto 276)")
    a = ap.parse_args(argv)
    if a.max < 0 or a.max >= TEAM_COUNT:
        ap.error("--max fuera de 0..%d" % (TEAM_COUNT - 1))
    d = open(a.elf, "rb").read()
    r = rows(d, a.max)
    lines = [
        "# Equipos de PES 6 PSP (ULES00476): tabla 0x089AA89C (296 x 16 B, docs/21 §2c).",
        "# Generado por tools/pes6_team_table.py desde el EBOOT descifrado.",
        "# id  abrev  nombre",
    ]
    for i, abbr, name in r:
        lines.append("%3d  %-4s  %s" % (i, abbr, name))
    text = "\n".join(lines) + "\n"
    if a.output == "-":
        sys.stdout.write(text)
    else:
        open(a.output, "w", encoding="utf-8").write(text)
        print("[team_table] %d equipos -> %s" % (len(r), a.output))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
