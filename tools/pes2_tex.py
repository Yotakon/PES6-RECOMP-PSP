#!/usr/bin/env python3
"""Decode the PS2 PES textures inside S_TEXT.AFS / E_TEXT.AFS (the "TXS" widget packs) to PNG.

An entry of those AFS files is a pack of named widgets; each widget is a zlib'ed image in the
GS's own layout. This tool reads the pack, decompresses the widgets and unswizzles the texels
(PSMT8 / PSMT4, Sparky's tables from the PS2Linux "Texture Swizzling" note) through a 256 or 16
colour palette, which is what GGS and DKZ Studio show.

    tools/pes2_tex.py list  <s_text.afs> <entry>              names of the entry's widgets
    tools/pes2_tex.py png   <s_text.afs> <entry> <widget> <out.png> [options]
    tools/pes2_tex.py all   <s_text.afs> <entry> <outdir> [options]

Options: --csm1 (the palette in GS CSM1 order, default), --no-csm1, --flip (the GS stores images
bottom up), --raw (write the decompressed file, for a look at the header).

The image header of a widget is 0x80 bytes (magic 0x29 85 72 94); the palette follows it and the
texels after the palette. Its size fields: total length at +0x08, width u16 at +0x12, height u16
at +0x14; 4-bit images pack two texels a byte. See docs/51-texturas-ps2.md.
"""
import argparse
import os
import struct
import sys
import zlib

IMG_MAGIC = bytes.fromhex("94728529")


def afs_entries(path):
    d = open(path, "rb").read()
    if d[:4] == b"AFS\x00":                       # PS2: "AFS\0", little-endian count, pairs
        count = struct.unpack_from("<I", d, 4)[0]
        return d, [struct.unpack_from("<II", d, 8 + 8 * i) for i in range(count)]
    # PSP: a directory of (sector, units) pairs in 32 KB slots, the entries 0x800 apart
    table, slot, first = [], 0, None
    while True:
        block = d[slot * 0x8000:(slot + 1) * 0x8000]
        if len(block) < 8:
            break
        empty = True
        for i in range(0, len(block), 8):
            sec, n = struct.unpack_from("<II", block, i)
            if n == 0:
                continue
            empty = False
            if first is None:
                first = sec
            table.append((sec * 0x800, n * 0x800))
        if empty and slot > 0:
            break
        slot += 1
        if first is not None and slot * 0x8000 >= first * 0x800:
            break
    if not table:
        sys.exit(f"{path}: not an AFS")
    return d, table


def txs(pack):
    """A widget pack: names and the (compressed) file starts, relative to 0x20."""
    n, sep, poslist = struct.unpack_from("<3I", pack, 0x20)
    if sep != 0x10:
        raise ValueError("not a TXS pack (separator 0x%X)" % sep)
    namespos = struct.unpack_from("<%dI" % n, pack, 0x30)
    names = []
    for p in namespos:
        at = 0x20 + p
        names.append(pack[at:at + 16].split(b"\x00")[0].decode("latin-1"))
    files = struct.unpack_from("<%dI" % n, pack, 0x20 + poslist)
    return names, files


def widget(pack, files, i):
    at = 0x20 + files[i]
    total, comp, _ = struct.unpack_from("<3I", pack, at)
    blob = pack[at + 0x20:at + 0x20 + comp]
    return zlib.decompress(blob), total


def unswizzle8(buf, w, h):
    out = bytearray(w * h)
    for y in range(h):
        for x in range(w):
            block = (y & ~0xF) * w + (x & ~0xF) * 2
            swap = (((y + 2) >> 2) & 1) * 4
            posy = ((((y & ~3) >> 1) + (y & 1))) & 0x7
            column = posy * w * 2 + ((x + swap) & 0x7) * 4
            byte = ((y >> 1) & 1) + ((x >> 2) & 2)
            out[y * w + x] = buf[block + column + byte]
    return out


def unswizzle4(buf, w, h):
    out = bytearray(w * h)
    pages_h = (w + 127) // 128
    for y in range(h):
        for x in range(w):
            page = (y // 128) * pages_h + (x // 128)
            locx, locy = x & 0x7F, y & 0x7F
            block = ((locx & ~0x1F) >> 1) * h + (locy & ~0xF) * 2
            swap = (((y + 2) >> 2) & 1) * 4
            posy = ((((y & ~3) >> 1) + (y & 1))) & 0x7
            column = posy * h * 2 + ((x + swap) & 0x7) * 4
            byte = (x >> 3) & 3
            nib = (y >> 1) & 1
            v = buf[page * (w * h // 2) + block + column + byte]
            out[y * w + x] = (v >> (nib * 4)) & 0xF
    return out


def csm1(i):
    """The GS's CSM1 palette order: bits 3 and 4 of the index are swapped."""
    return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)


def png_write(path, w, h, rgba):
    raw = b"".join(b"\x00" + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 9)))
        f.write(chunk(b"IEND", b""))


def psp_unswizzle8(data, w, h):
    out = bytearray(w * h)
    i = 0
    for by in range(0, h, 8):
        for bx in range(0, w, 16):
            for y in range(8):
                o = (by + y) * w + bx
                out[o:o + 16] = data[i:i + 16]
                i += 16
    return out


def psp_unswizzle4(data, w, h):
    """16 bytes x 8 rows, low nibble first; 64-high images (fonts) are linear."""
    bw = w // 2
    if h != 64:
        sw = bytearray(bw * h)
        i = 0
        for by in range(0, h, 8):
            for bx in range(0, bw, 16):
                for y in range(8):
                    o = (by + y) * bw + bx
                    sw[o:o + 16] = data[i:i + 16]
                    i += 16
        data = sw
    out = bytearray(w * h)
    for k in range(w * h):
        b = data[k >> 1] if (k >> 1) < len(data) else 0
        out[k] = (b & 0xF) if not (k & 1) else (b >> 4)
    return out


def decode_psp(img, flip):
    """PES 6 PSP's widgets: the texels and the palette start where the header says, and the
    palette is 16 RGBA colours (4 B each), also for 8-bit indices."""
    tex_at = struct.unpack_from("<H", img, 0x10)[0]
    pal_at = struct.unpack_from("<H", img, 0x12)[0]
    w = struct.unpack_from("<H", img, 0x14)[0]
    h = struct.unpack_from("<H", img, 0x16)[0]
    if not (w and h and w <= 1024 and h <= 1024) or tex_at >= len(img):
        raise ValueError("PSP header out of range")
    tex = len(img) - tex_at
    if w * h == tex:
        fmt = 5
    elif w * h // 2 == tex:
        fmt = 4
    else:
        raise ValueError("PSP texels do not fit %dx%d" % (w, h))
    idx = psp_unswizzle4(img[tex_at:], w, h) if fmt == 4 else psp_unswizzle8(img[tex_at:], w, h)
    # The palette is 16 entries: 32 bits each when it is RGBA (64 B) or 16 bits when it is the
    # GS's RGBA5551 (32 B, which is what these widgets use: reading them as RGBA gives black).
    pal16 = img[pal_at:pal_at + 32]
    use5551 = len(pal16) == 32 and img[pal_at + 3] == 0 and img[pal_at + 7] == 0
    rgba = bytearray(w * h * 4)
    if fmt == 5 and tex_at - pal_at >= 1024:          # 8-bit: 256 RGBA colours, straight order
        for y in range(h):
            sy = h - 1 - y if flip else y
            for x in range(w):
                c = pal_at + idx[sy * w + x] * 4
                r, g, b, al = img[c:c + 4]
                rgba[(y * w + x) * 4:(y * w + x) * 4 + 4] = bytes((r, g, b, 255 if al == 0x80 else al))
        return w, h, rgba
    for y in range(h):
        sy = h - 1 - y if flip else y
        for x in range(w):
            i = idx[sy * w + x] & 0xF
            if use5551:
                v = struct.unpack_from("<H", pal16, i * 2)[0]
                r, g, b = (v & 0x1F) << 3, ((v >> 5) & 0x1F) << 3, ((v >> 10) & 0x1F) << 3
                a = 255 if v & 0x8000 else 0
            else:
                r, g, b, a = img[pal_at + i * 4:pal_at + i * 4 + 4]
                a = 255 if a == 0x80 else a
            rgba[(y * w + x) * 4:(y * w + x) * 4 + 4] = bytes((r, g, b, a))
    return w, h, rgba


def decode(img, use_csm1=True, flip=False, force_psp=False, bgr=False):
    """A decompressed widget -> (w, h, RGBA bytes)."""
    if img[:4] != IMG_MAGIC:
        raise ValueError("no 94 72 85 29 magic")
    total = struct.unpack_from("<I", img, 8)[0]
    w = struct.unpack_from("<H", img, 0x12)[0]
    h = struct.unpack_from("<H", img, 0x14)[0]
    if not (w and h and w <= 1024 and h <= 1024):
        raise ValueError("unexpected size %dx%d" % (w, h))
    # The palette is always the GS's 256 entries (1 KB), also for 4-bit images: the 16 the
    # texture uses are one of its 16 blocks (CSA). The texels take the rest.
    if force_psp:
        return decode_psp(img, flip)
    pal_at, ncolors, pal_len = 0x80, 256, 1024
    texels = total - pal_at - pal_len
    if w * h != texels and w * h // 2 != texels:
        return decode_psp(img, flip)                 # PES 6 PSP's own layout
    if w * h == texels:
        bpp = 8
    elif w * h // 2 == texels:
        bpp = 4
    else:
        raise ValueError("cannot fit %dx%d in %d bytes" % (w, h, total))
    pal = img[pal_at:pal_at + ncolors * 4]
    data = img[pal_at + pal_len:pal_at + pal_len + texels]
    idx = unswizzle4(data, w, h) if bpp == 4 else unswizzle8(data, w, h)
    rgba = bytearray(w * h * 4)
    for y in range(h):
        sy = h - 1 - y if flip else y
        for x in range(w):
            i = idx[sy * w + x]
            if use_csm1:
                i = csm1(i)
            if i >= ncolors:
                continue
            if bgr:
                b, g, r, a = pal[i * 4:i * 4 + 4]  # BGR+I: lo que usa GGS por defecto
            else:
                r, g, b, a = pal[i * 4:i * 4 + 4]  # modo PS2 puro: RGBA
            o = (y * w + x) * 4
            rgba[o] = r
            rgba[o + 1] = g
            rgba[o + 2] = b
            rgba[o + 3] = 255 if a == 0x80 else a          # the GS's 0x80 is opaque
    return w, h, rgba


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=("list", "png", "all"))
    ap.add_argument("afs")
    ap.add_argument("entry", type=int)
    ap.add_argument("rest", nargs="*")
    ap.add_argument("--no-csm1", action="store_true")
    ap.add_argument("--flip", action="store_true")
    ap.add_argument("--raw", action="store_true")
    ap.add_argument("--bgr", action="store_true", help="paleta BGR+I (GGS) en vez de RGBA, que es el modo de estas")
    ap.add_argument("--psp", action="store_true", help="forzar la cabecera de PSP (si el tamaño no cuadra)")
    a = ap.parse_args()

    data, table = afs_entries(a.afs)
    off, size = table[a.entry]
    names, files = txs(data[off:off + size])
    print("%s[%d]: %d widgets" % (os.path.basename(a.afs), a.entry, len(names)))
    if a.mode == "list":
        for i, n in enumerate(names):
            print("  %2d  %-20s" % (i, n))
        return 0

    if a.mode == "png":
        if len(a.rest) < 2:
            print(__doc__)
            return 2
        i, out = int(a.rest[0]), a.rest[1]
        img, _ = widget(data[off:off + size], files, i)
        if a.raw:
            open(out, "wb").write(img)
            print("  %d %s (raw %d bytes)" % (i, names[i], len(img)))
            return 0
        w, h, rgba = decode(img, not a.no_csm1, a.flip, a.psp, a.bgr)
        png_write(out, w, h, rgba)
        print("  %d %s -> %s (%dx%d)" % (i, names[i], out, w, h))
        return 0

    outdir = a.rest[0] if a.rest else "."
    os.makedirs(outdir, exist_ok=True)
    ok = 0
    for i, n in enumerate(names):
        try:
            img, _ = widget(data[off:off + size], files, i)
            if a.raw:
                open(os.path.join(outdir, "%02d_%s.raw" % (i, n)), "wb").write(img)
                ok += 1
                continue
            w, h, rgba = decode(img, not a.no_csm1, a.flip, a.psp, a.bgr)
            png_write(os.path.join(outdir, "%02d_%s.png" % (i, n)), w, h, rgba)
            ok += 1
        except Exception as ex:
            print("  %2d %-20s %s" % (i, n, ex))
    print("%d of %d -> %s" % (ok, len(names), outdir))
    return 0


if __name__ == "__main__":
    sys.exit(main())
