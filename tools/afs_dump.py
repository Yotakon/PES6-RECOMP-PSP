#!/usr/bin/env python3
"""List or extract the entries of an .afs container inside a PSP ISO (PES 6, ULES00476).

    python3 tools/afs_dump.py list    <iso> <afs> [first [last]]
    python3 tools/afs_dump.py extract <iso> <afs> <index> <out>
    python3 tools/afs_dump.py where   <iso> <afs>        (image offset and size, for other tools)
    python3 tools/afs_dump.py info    <iso> <afs> <index>
    python3 tools/afs_dump.py png     <iso> <afs> <index> <out.png> [--img N] [--lineal|--swizzle]

`info`/`png` decode a plain-zlib texture entry (kit numbers/fonts of 0_text.afs:
32 B header `00 06 01 00` + zlib at +0x20 with the key at +0x10 zero) into its
image pack (u32 n, u32 8, n offsets; each image starts `94 72 85 29`). Encrypted
K kit entries (nonzero key at +0x10) are left to pes6_kbin.py in PES-PSP.
For 4-bit images the pixel order defaults to byte-swizzle (16 B x 8 rows blocks)
except 64-high images (fonts), which are linear; both pack low nibble first.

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
import zlib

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
            if ";" in name:                       # ISO 9660 version suffix ("S_TEXT.AFS;1", PS2 discs)
                name = name.split(";", 1)[0]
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


IMG_SIG = bytes.fromhex("94728529")


def entry_bytes(iso, lba, table, idx):
    off, sz = table[idx]
    iso.seek(lba * SECTOR + off)
    return iso.read(sz)


def plain_container(entry):
    """Texture entry -> decompressed image pack. Raises ValueError for K entries."""
    if entry[:4] != b"\x00\x06\x01\x00":
        raise ValueError("not a 00 06 01 00 texture entry")
    if entry[0x10:0x20] != b"\0" * 16:
        raise ValueError("encrypted K entry (nonzero key at +0x10); use pes6_kbin.py from PES-PSP")
    comp, orig = struct.unpack_from("<II", entry, 4)
    out = zlib.decompress(entry[0x20:0x20 + comp])
    if len(out) != orig:
        raise ValueError("decompressed %d bytes, header says %d" % (len(out), orig))
    return out


def split_container(container):
    n = struct.unpack_from("<I", container, 0)[0]
    offs = list(struct.unpack_from("<%dI" % n, container, 8)) + [len(container)]
    return [container[offs[k]:offs[k + 1]] for k in range(n)]


def image_info(im):
    if im[:4] != IMG_SIG:
        raise ValueError("image without the 94 72 85 29 signature")
    bits, pal, w, h = struct.unpack_from("<4H", im, 0x10)
    return {"size": struct.unpack_from("<I", im, 8)[0], "id": struct.unpack_from("<I", im, 12)[0],
            "bits": bits, "pal": pal, "w": w, "h": h, "fmt": im[0x19]}


def _unswizzle_bytes(data, bw, h):
    out = bytearray(bw * h)
    i = 0
    for by in range(0, h, 8):
        for bx in range(0, bw, 16):
            for y in range(8):
                o = (by + y) * bw + bx
                out[o:o + 16] = data[i:i + 16]
                i += 16
    return bytes(out)


def image_indices(im, info, lineal=None):
    """Pixel indices of a DEC image. 4-bit: low nibble first; swizzled by default
    except 64-high images (fonts are linear). 8-bit: 16x8 swizzle."""
    w, h, fmt = info["w"], info["h"], info["fmt"]
    if fmt == 4:
        px = im[info["bits"]:info["bits"] + w * h // 2]
        if lineal is None:
            lineal = (h == 64)
        if not lineal:
            px = _unswizzle_bytes(px, w // 2, h)
        out = bytearray()
        for b in px:
            out += bytes((b & 15, b >> 4))
        return bytes(out[:w * h])
    if fmt == 5:
        px = im[info["bits"]:info["bits"] + w * h]
        out = bytearray(w * h)
        i = 0
        for by in range(0, h, 8):
            for bx in range(0, w, 16):
                for y in range(8):
                    o = (by + y) * w + bx
                    out[o:o + 16] = px[i:i + 16]
                    i += 16
        return bytes(out)
    raise ValueError("unsupported texture format %d" % fmt)


def png_write(path, w, h, rgba):
    raw = b"".join(b"\x00" + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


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
    if mode == "where":
        print("%d %d" % (lba * SECTOR, size))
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
    if mode in ("info", "png"):
        if len(sys.argv) < (5 if mode == "info" else 6):
            print(__doc__.strip())
            return 2
        idx = int(sys.argv[4])
        try:
            container = plain_container(entry_bytes(iso, lba, table, idx))
            images = split_container(container)
            infos = [image_info(im) for im in images]
        except ValueError as ex:
            print("error: %s" % ex)
            return 1
        if mode == "info":
            print("%d: pack of %d bytes, %d images" % (idx, len(container), len(images)))
            for k, (im, i) in enumerate(zip(images, infos)):
                print("  img%d slice=%d sizefield=%d id=0x%04x bits@%d pal@%d %dx%d fmt=%d"
                      % (k, len(im), i["size"], i["id"], i["bits"], i["pal"], i["w"], i["h"], i["fmt"]))
            return 0
        out = sys.argv[5]
        imgno, lineal = 0, None
        args = sys.argv[6:]
        while args:
            a = args.pop(0)
            if a == "--img":
                imgno = int(args.pop(0))
            elif a == "--lineal":
                lineal = True
            elif a == "--swizzle":
                lineal = False
            else:
                print("unknown option %s" % a)
                return 2
        im, i = images[imgno], infos[imgno]
        if i["bits"] >= len(im):
            print("error: img%d is a palette-only stub (no pixels)" % imgno)
            return 1
        ncolors = 16 if i["fmt"] == 4 else 256
        pal = []
        for k in range(ncolors):
            c = im[i["pal"] + 4 * k:i["pal"] + 4 * k + 4]
            pal.append(bytes(c[:3]) + bytes([c[3] if len(c) == 4 else 255]))
        indices = image_indices(im, i, lineal)
        png_write(out, i["w"], i["h"], b"".join(pal[p] for p in indices))
        print("%d img%d: %dx%d fmt%d -> %s" % (idx, imgno, i["w"], i["h"], i["fmt"], out))
        return 0
    print(__doc__.strip())
    return 2


if __name__ == "__main__":
    sys.exit(main())
