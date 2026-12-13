#!/usr/bin/env python3
"""Match the functions of two recompiled PSP ELFs by their code (PES 6 vs PES 2010/2011).

The ports of this saga share most of their engine: the same routine is compiled at a
different address, sometimes moved inside .text, but its instructions are the same once
the addresses it branches to are ignored. This tool fingerprints every function of both
modules (the normalized instruction sequence) and reports which functions of A have an
exact twin in B, writing the mapping.

    tools/match_eboots.py build/EBOOT.elf build/gen/pes6_funcs.h \
                          ~/ps2work/EBOOT_2010.elf <gen2010>/pes2010_funcs.h \
                          [--tsv map.tsv] [--only 0x08F01234,...]

With the mapping an overlay of another build can call this port's engine: each address of
the other build becomes the one this port already recompiled. Functions with no twin are
the ones that have to be ported (or stubbed) by hand.
"""
import argparse
import struct
import sys


def load_text(path):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF":
        sys.exit(f"{path}: not an ELF")
    phoff = struct.unpack_from("<I", data, 28)[0]
    phentsize, phnum = struct.unpack_from("<HH", data, 42)
    segs = []
    for i in range(phnum):
        p_type, p_off, p_vaddr, _, p_filesz = struct.unpack_from("<IIIII", data, phoff + i * phentsize)
        if p_type == 1 and p_filesz:                     # PT_LOAD
            segs.append((p_vaddr, data[p_off:p_off + p_filesz]))
    return segs


def read_at(segs, addr, n):
    for vaddr, blob in segs:
        if vaddr <= addr < vaddr + len(blob):
            return blob[addr - vaddr:addr - vaddr + n]
    return b""


def funcs_from_header(path):
    out = []
    for line in open(path, "r", errors="replace"):
        i = line.find("psp_func_")
        if i < 0:
            continue
        j = i + len("psp_func_")
        try:
            out.append(int(line[j:j + 8], 16))
        except ValueError:
            continue
    return sorted(set(out))


def normalize(code):
    """The instructions, with what only depends on where things sit masked out."""
    n = len(code) // 4
    words = struct.unpack_from("<%dI" % n, code)
    out = []
    for w in words:
        op = w >> 26
        if op == 3:                                     # jal: the target moves
            out.append(0x0C000000)
        elif op in (1, 4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17):   # branches, beql/bnel, cop branches
            out.append(0x0C000000 | (((w >> 21) & 0x1F) << 21) | (((w >> 16) & 0x1F) << 16))
        else:
            out.append(w)
    return tuple(out)


def fingerprint(segs, addrs, limit=4096):
    """hash -> first address, per function extent (to the next entry point)."""
    idx = {}
    for k, a in enumerate(addrs):
        end = addrs[k + 1] if k + 1 < len(addrs) else a + 4096
        if end - a > limit:
            end = a + limit
        code = read_at(segs, a, end - a)
        if len(code) < 16:
            continue
        h = hash(normalize(code)) & 0xFFFFFFFFFFFF
        idx.setdefault(h, a)
    return idx


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("elf_a")
    ap.add_argument("hdr_a")
    ap.add_argument("elf_b")
    ap.add_argument("hdr_b")
    ap.add_argument("--tsv", help="write the mapping here (a, b, or - when there is no twin)")
    ap.add_argument("--only", help="comma separated addresses of A to report")
    a = ap.parse_args()

    segs_a, segs_b = load_text(a.elf_a), load_text(a.elf_b)
    addrs_a, addrs_b = funcs_from_header(a.hdr_a), funcs_from_header(a.hdr_b)
    fp_b = fingerprint(segs_b, addrs_b)
    fp_a = fingerprint(segs_a, addrs_a)
    print(f"{a.elf_a}: {len(addrs_a)} functions, {len(fp_a)} distinct fingerprints")
    print(f"{a.elf_b}: {len(addrs_b)} functions, {len(fp_b)} distinct fingerprints")

    only = {int(x, 16) for x in a.only.split(",")} if a.only else None
    hit = miss = 0
    rows = []
    for ad in addrs_a:
        end = ad + 4096
        k = addrs_a.index(ad)
        if k + 1 < len(addrs_a):
            end = min(end, addrs_a[k + 1])
        code = read_at(segs_a, ad, end - ad)
        if len(code) < 16:
            continue
        twin = fp_b.get(hash(normalize(code)) & 0xFFFFFFFFFFFF)
        if twin:
            hit += 1
        else:
            miss += 1
        rows.append((ad, twin))
        if only and ad in only:
            print(f"  {ad:08X} -> {twin:08X}" if twin else f"  {ad:08X} -> (no twin)")

    total = hit + miss
    print(f"with an identical twin in B: {hit}/{total} ({100.0 * hit / total:.1f}%)")
    if a.tsv:
        with open(a.tsv, "w") as f:
            f.write("a\tb\n")
            for ad, twin in rows:
                f.write(f"0x{ad:08X}\t{'0x%08X' % twin if twin else '-'}\n")
        print(f"mapping -> {a.tsv}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
