#!/usr/bin/env python3
"""List or extract the entries of an .afs container inside a PSP ISO (PES 6, ULES00476).

    python3 tools/afs_dump.py list    <iso> <afs> [first [last]]
    python3 tools/afs_dump.py extract <iso> <afs> <index> <out>

<afs> is the file name as it appears in the ISO tree (e.g. 0_text.afs, over.afs) or a
suffix to match (USRDIR/0_TEXT.AFS). `list` prints index, size and the first bytes, and
for the texture entries it also decodes the little texture header PES 6 uses (magic and
the sizes of the image pack).

An .afs is a big-endian array: "AFS\\0", u32 count, then `count` pairs (u32 offset,
u32 size) counting from 0, and the data at those offsets (0x800-aligned).
"""
import os
import struct
import sys

SECTOR = 2048


def iso_files(iso):
    """Yield (name, lba, size) for the ISO9660 tree (recursive)."""
    def rd(off, n):
        iso.seek(off)
        return iso.read(n)

    def parse_dir(lba, size):
        data = rd(lba * SECTOR, size)
        i = 0
        while i < len(data):
            rec_len = data[i]
            if rec_len == 0:
                i = (i // SECTOR + 1) * SECTOR
                continue
            rec = data[i:i + rec_len]
            ext = struct.unpack_from("<I", rec, 2)[0]
            dsize = struct.unpack_from("<I", rec, 10)[0]
            namelen = rec[32]
            name = rec[33:33 + namelen].decode("latin-1")
            flags = rec[25]
            if name not in ("\x00", "\x01"):
                yield name, ext, dsize, flags
            i += rec_len

    pvd = rd(16 * SECTOR, SECTOR)
    root = pvd[156:190]
    stack = [(struct.unpack_from("<I", root, 2)[0], struct.unpack_from("<I", root, 10)[0], "")]
    while stack:
        lba, size, prefix = stack.pop()
        for name, ext, dsize, flags in parse_dir(lba, size):
            if name in (".", ".."):
                continue
            if flags & 2:
                stack.append((ext, dsize, prefix + name + "/"))
            else:
                yield prefix + name, ext, dsize


def find(iso, afs):
    want = afs.upper()
    for name, lba, size in iso_files(iso):
        up = name.upper()
        if up == want or up.endswith("/" + want) or up.endswith(want):
            return name, lba, size
    return None


def entries(iso, lba, size):
    base = lba * SECTOR
    iso.seek(base)
    head = iso.read(8)
    if head[:4] == b"AFS\x00":                       # standard container
        count = struct.unpack_from(">I", head, 4)[0]
        raw = iso.read(8 * count)
        out = []
        for i in range(count):
            off, sz = struct.unpack_from(">II", raw, 8 * i)
            out.append((off, sz))
        return count, out
    # PES 6 PSP: directory of (start sector, length) little-endian pairs, in 32 KB slots
    out = []
    slot = 0
    first = None
    while first is None or slot * 0x8000 < first * 0x800:
        iso.seek(base + slot * 0x8000)
        blk = iso.read(0x8000)
        if len(blk) < 8:
            break
        empty = True
        for i in range(0, len(blk), 8):
            s, n = struct.unpack_from("<II", blk, i)
            if n == 0:
                continue
            empty = False
            if first is None:
                first = s
            out.append((s * 0x800, n * 0x800))
        if empty and slot > 0:
            break
        slot += 1
        if slot > 64:
            break
    return len(out), out


def head_bytes(iso, lba, off, n=32):
    iso.seek(lba * SECTOR + off)
    return iso.read(n)


def main():
    if len(sys.argv) < 4:
        print(__doc__.strip())
        return 2
    mode, iso_path, afs = sys.argv[1], sys.argv[2], sys.argv[3]
    iso = open(iso_path, "rb")
    hit = find(iso, afs)
    if not hit:
        print("not found in the ISO: %s" % afs)
        return 1
    name, lba, size = hit
    count, table = entries(iso, lba, size)
    print("%s: %d entries, %d bytes" % (name, count, size))
    if mode == "list":
        first = int(sys.argv[4]) if len(sys.argv) > 4 else 0
        last = int(sys.argv[5]) if len(sys.argv) > 5 else min(first + 24, count - 1)
        for i in range(max(0, first), min(last, count - 1) + 1):
            off, sz = table[i]
            h = head_bytes(iso, lba, off, 16)
            print("%6d  %8d  %s" % (i, sz, h.hex(" ")))
        return 0
    if mode == "extract":
        if len(sys.argv) < 6:
            print(__doc__.strip())
            return 2
        idx, out = int(sys.argv[4]), sys.argv[5]
        off, sz = table[idx]
        iso.seek(lba * SECTOR + off)
        data = iso.read(sz)
        with open(out, "wb") as f:
            f.write(data)
        print("%d: %d bytes -> %s" % (idx, sz, out))
        return 0
    print(__doc__.strip())
    return 2


if __name__ == "__main__":
    sys.exit(main())
