#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, kitserver11/tools/pes6_port/pes6_afs.py (GPL-3). Copia para el port nativo de PES 6
# (repo Yotakon/PES6-RECOMP-PSP, rama uv-ps2-nodos). No se modifica el original.
"""Herramientas para los AFS de PES 6 PSP.

PES 6 PSP usa dos variantes, y se detectan solas:
  - AFS estandar: cabecera "AFS\\0", contador y pares (offset, tamano) en bytes.
  - Tabla de sectores (p. ej. 0_text.afs): pares (sector, n.o de sectores) de
    4+4 bytes desde el inicio del archivo, con sectores de 2048 bytes.

Comandos:
  list     AFS [--types]          lista las entradas (indice, offset, tamano, firma)
  extract  AFS DIR [IDX ...]      extrae entradas a DIR/<indice>.bin (todas si no se indican)
  annotate AFS LOG [--lbn N] [--types]
                                  traduce las lecturas de kitserver.log a indices de entrada;
                                  con --types anade la firma y el tamano de cada entrada

Para reemplazar una entrada, copia el archivo a ms0:/PSP/PLUGINS/pes6_kitserver/afs/<nombre del afs sin .afs>/<indice>.bin
"""
import argparse
import os
import re
import struct
import sys
from collections import Counter

SECTOR = 2048
AFS_MAGIC = b"AFS\0"


def read_toc(f):
    """Devuelve (formato, lista de (offset, tamano) en bytes). Entradas vacias = (0, 0)."""
    f.seek(0)
    head = f.read(8)
    if len(head) < 8:
        sys.exit("archivo demasiado corto")
    if head[:4] == AFS_MAGIC:
        count = struct.unpack_from("<I", head, 4)[0]
        raw = f.read(8 * count)
        ents = [struct.unpack_from("<II", raw, 8 * i) for i in range(count)]
        return "AFS", ents
    first = struct.unpack_from("<I", head, 0)[0]
    f.seek(0)
    raw = f.read(first * SECTOR)
    ents = []
    for i in range(len(raw) // 8):
        s, c = struct.unpack_from("<II", raw, 8 * i)
        if s == 0 and c == 0:
            break
        ents.append((s * SECTOR, c * SECTOR))
    return "sectores", ents


def signature(f, off, size):
    f.seek(off)
    b = f.read(min(4, size))
    if len(b) == 4 and all(32 <= x < 127 for x in b):
        return b.decode("ascii")
    return b.hex()


def cmd_list(a):
    with open(a.afs, "rb") as f:
        fmt, ents = read_toc(f)
        print(f"# formato={fmt} entradas={len(ents)}")
        sigs = Counter()
        for i, (off, size) in enumerate(ents):
            sig = signature(f, off, size) if a.types or True else ""
            sigs[sig] += 1
            if not a.types:
                print(f"{i}\t0x{off:X}\t{size}\t{sig}")
        if a.types:
            for sig, n in sigs.most_common():
                print(f"{n}\t{sig}")


def cmd_extract(a):
    os.makedirs(a.dir, exist_ok=True)
    with open(a.afs, "rb") as f:
        fmt, ents = read_toc(f)
        wanted = [int(x) for x in a.idx] if a.idx else range(len(ents))
        n = 0
        for i in wanted:
            if i >= len(ents) or ents[i][1] == 0:
                print(f"entrada {i}: no existe", file=sys.stderr)
                continue
            off, size = ents[i]
            f.seek(off)
            data = f.read(size)
            with open(os.path.join(a.dir, f"{i}.bin"), "wb") as o:
                o.write(data)
            n += 1
        print(f"{n} entradas extraidas en {a.dir}")


LINE = re.compile(r"^(\d+) (READA?) fd=(\d+) (\S+).*? off=(0x[0-9A-Fa-f]+|\?) size=(0x[0-9A-Fa-f]+) ret=(-?\d+)")


def cmd_annotate(a):
    base = os.path.basename(a.afs).lower()
    name = base[:-4] if base.endswith(".afs") else base
    with open(a.afs, "rb") as f:
        fmt, ents = read_toc(f)
    starts = sorted((off, off + size, i) for i, (off, size) in enumerate(ents) if size)
    lbn = int(a.lbn, 0) if a.lbn else None
    if lbn is None:
        # el plugin escribe el LBN del AFS en la linea "AFS <nombre>" y en el STAT del archivo
        pats = [re.compile(r" AFS " + re.escape(name) + r" .*?lbn=(0x[0-9A-Fa-f]+)"),
                re.compile(r" STAT \S*[/:]" + re.escape(name) + r"\.afs .*?lbn=(0x[0-9A-Fa-f]+)")]
        for line in open(a.log, errors="replace"):
            for pat in pats:
                m = pat.search(line)
                if m:
                    lbn = int(m.group(1), 16)
                    break
            if lbn is not None:
                break

    def find(abs_off):
        lo, hi = 0, len(starts) - 1
        while lo <= hi:
            mid = (lo + hi) // 2
            s, e, i = starts[mid]
            if abs_off < s:
                hi = mid - 1
            elif abs_off >= e:
                lo = mid + 1
            else:
                return i, abs_off - s
        return None

    seen, order, hits = {}, [], 0
    for line in open(a.log, errors="replace"):
        m = LINE.match(line)
        if not m or m.group(5) == "?":
            continue
        path = m.group(4).lower()
        off = int(m.group(5), 16)
        size = int(m.group(6), 16)
        if path.endswith("/" + name + ".afs") or path.endswith(":" + name + ".afs"):
            abs_off = off
        else:
            lm = re.search(r"sce_lbn0x([0-9a-f]+)", path)
            if not lm or lbn is None:
                continue
            abs_off = (int(lm.group(1), 16) - lbn) * SECTOR + off
            if abs_off < 0:
                continue
        r = find(abs_off)
        if not r:
            continue
        idx, delta = r
        hits += 1
        print(f"{m.group(1)}\t{name} idx={idx} +0x{delta:X} size=0x{size:X}")
        if idx not in seen:
            seen[idx] = int(m.group(1))
            order.append(idx)
    print(f"# lecturas dentro de {name}: {hits}; entradas distintas: {len(order)}", file=sys.stderr)
    if lbn is None:
        print("# no se encontro el LBN del AFS en el log; usa --lbn para las lecturas sce_lbn", file=sys.stderr)
    if a.types:
        with open(a.afs, "rb") as f:
            for i in order:
                off, size = ents[i]
                print(f"# idx={i} firma={signature(f, off, size)} tamano=0x{size:X}", file=sys.stderr)
    else:
        print("# primer acceso (ms -> indice):", " ".join(f"{seen[i]}:{i}" for i in order[:60]), file=sys.stderr)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = p.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("list"); s.add_argument("afs"); s.add_argument("--types", action="store_true"); s.set_defaults(fn=cmd_list)
    s = sp.add_parser("extract"); s.add_argument("afs"); s.add_argument("dir"); s.add_argument("idx", nargs="*"); s.set_defaults(fn=cmd_extract)
    s = sp.add_parser("annotate"); s.add_argument("afs"); s.add_argument("log"); s.add_argument("--lbn"); s.add_argument("--types", action="store_true"); s.set_defaults(fn=cmd_annotate)
    a = p.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
