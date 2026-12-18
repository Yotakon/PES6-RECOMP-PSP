#!/usr/bin/env python3
"""P6PAK container for flags/crests: pack/unpack editable PNGs and inspect (docs/80).

    python3 tools/logos_pack.py from-iso <ISO> <assets/logos.p6pak>
    python3 tools/logos_pack.py unpack <logos.p6pak> <png_dir> [--ids 0,115]
    python3 tools/logos_pack.py pack <png_dir> <logos.p6pak> [--base <p6pak|ISO>]
    python3 tools/logos_pack.py info <logos.p6pak>

The container is P6PAK v1 ("P6PK", docs/56) with two type=5 CREST entries:
id 2350 = the complete 64x64 .flg bank (flags 0..114 + crests 115..285) and
id 2347 = the 32x32 .flg bank; payload is the .flg file as the game uses it,
with CRC32 in the index.  The runtime (runtime/common/logos.c) lays both over
0_text.afs directly, no PNG needed in the game loop.

`unpack` writes RGBA PNGs named <id>.png (0..114 flags, 115..285 crests; 64x64,
or 32x32 for crests 283/284 that only exist in the 32x32 bank).  Edit them with
any editor and run `pack`; with --base (or if the output container already
exists) only the PNGs present replace their logos, the rest keep the base.
Each bank is quantised to the single shared 255-colour palette (+ transparent
index 0) that the PSP uses; alpha < 128 is transparent.
"""
import argparse
import os
import struct
import sys
import zlib

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pech_crests  # noqa: E402
import pes6_flg  # noqa: E402

BASE = 0x20
SLOTS = (2347, 2350)
CREST_TYPE = 5
MAX_ID = 285
QBITS = 5
QSIZE = 1 << (3 * QBITS)


def rd_banks_iso(iso):
    """The two PSP .flg banks as raw bytes from the ISO's 0_text.afs."""
    afs, _ = pech_crests.iso_file(iso, "PSP_GAME/USRDIR/0_text.afs")
    f = open(iso, "rb")
    out = {}
    for slot in SLOTS:
        f.seek(afs + slot * 0x8000)
        head = f.read(8)
        size = struct.unpack_from("<I", head, 4)[0] + BASE
        f.seek(afs + slot * 0x8000)
        out[slot] = f.read(size)
    f.close()
    return out


def p6pak_read(path):
    """{slot: .flg bytes} from the P6PAK container (CRC and index checked)."""
    d = open(path, "rb").read()
    if len(d) < 16 or d[:4] != b"P6PK":
        raise ValueError(f"{path}: not a P6PAK v1 container")
    version, n, _res = struct.unpack_from("<III", d, 4)
    if version != 1 or n > 256 or 16 + 32 * n > len(d):
        raise ValueError(f"{path}: bad P6PAK header/index")
    out = {}
    for i in range(n):
        eid, typ, _flags, off, size, crc, ver, _res = struct.unpack_from("<8I", d, 16 + 32 * i)
        if ver != 1 or off < 16 + 32 * n or off + size > len(d):
            raise ValueError(f"{path}: entry {eid} out of range")
        payload = d[off:off + size]
        if zlib.crc32(payload) & 0xFFFFFFFF != crc:
            raise ValueError(f"{path}: entry {eid} bad CRC")
        if typ == CREST_TYPE and eid in SLOTS:
            out[eid] = payload
    if not out:
        raise ValueError(f"{path}: no CREST entries 2347/2350")
    return out


def p6pak_write(path, banks):
    entries = sorted(banks)
    base_off = 16 + 32 * len(entries)
    items = []
    body = bytearray()
    pos = base_off
    for eid in entries:
        payload = banks[eid]
        pad = (-pos) & 15
        if pad:
            body += bytes(pad)
            pos += pad
        off = pos
        body += payload
        pos += len(payload)
        items.append((eid, CREST_TYPE, 0, off, len(payload), zlib.crc32(payload) & 0xFFFFFFFF, 1, 0))
    out = bytearray(struct.pack("<4sIII", b"P6PK", 1, len(items), 0))
    for item in items:
        out += struct.pack("<8I", *item)
    out += body
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    open(path, "wb").write(out)


def _parse_ids(text):
    if not text:
        return None
    return {int(x) for x in text.split(",") if x.strip()}


def _bank_images(bank):
    """[(logo id, RGBA Image)] for the flag (group 0) and crest (group 1) groups."""
    out = []
    for gi, offset in ((0, 0), (1, 115)):
        pal = bank.palette(gi)
        for eid, stream in bank.groups[gi]["ents"]:
            idx = zlib.decompress(stream)
            px = [pal[i] if i else (0, 0, 0, 0) for i in idx]
            im = Image.new("RGBA", (bank.w, bank.h))
            im.putdata(px)
            out.append((eid + offset, im))
    return out


def cmd_unpack(args):
    banks = p6pak_read(args.p6pak)
    want = _parse_ids(args.ids)
    imgs = {}
    # 32 first, then 64 overwrites the common ids (64x64 is the preferred resolution)
    for slot in sorted(banks):
        for logo_id, im in _bank_images(pes6_flg.Bank(banks[slot])):
            if want is None or logo_id in want:
                imgs[logo_id] = im
    os.makedirs(args.png_dir, exist_ok=True)
    for logo_id, im in sorted(imgs.items()):
        im.save(os.path.join(args.png_dir, f"{logo_id}.png"))
    print(f"logos_pack: {len(imgs)} PNG(s) in {args.png_dir}")


def _load_base(path):
    with open(path, "rb") as f:
        magic = f.read(4)
    return p6pak_read(path) if magic == b"P6PK" else rd_banks_iso(path)


def _entry_rgba(bank, gi, stream, w, h, palette=None):
    idx = zlib.decompress(stream)
    pal = palette or bank.palette(gi)
    out = bytearray(w * h * 4)
    for n, c in enumerate(idx):
        if c:
            r, g, b, a = pal[c]
            if a >= 128:
                o = 4 * n
                out[o] = r
                out[o + 1] = g
                out[o + 2] = b
                out[o + 3] = 255
    return bytes(out)


def _fit_rgba(img, w, h):
    if img.size != (w, h):
        img = img.resize((w, h), Image.Resampling.LANCZOS)
    return img.convert("RGBA").tobytes()


def _quantise(images):
    """Shared palette (<=255 opaque colours, 5-bit bins median cut) + bin -> index map."""
    bins = {}
    for data in images:
        for i in range(0, len(data), 4):
            if data[i + 3] < 128:
                continue
            r, g, b = data[i], data[i + 1], data[i + 2]
            k = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
            q = bins.get(k)
            if q is None:
                bins[k] = [1, r, g, b]
            else:
                q[0] += 1
                q[1] += r
                q[2] += g
                q[3] += b
    if not bins:
        return [], {}
    occ = list(bins.keys())
    mean = {k: (v[1] // v[0], v[2] // v[0], v[3] // v[0]) for k, v in bins.items()}
    boxes = [[0, len(occ)]]
    dead = set()
    while len(boxes) < 255:
        pick, ch, best = -1, 0, 0
        for bi, (lo, hi) in enumerate(boxes):
            if bi in dead or hi - lo < 2:
                continue
            lo_c = [255, 255, 255]
            hi_c = [0, 0, 0]
            for n in range(lo, hi):
                m = mean[occ[n]]
                for c in range(3):
                    if m[c] < lo_c[c]:
                        lo_c[c] = m[c]
                    if m[c] > hi_c[c]:
                        hi_c[c] = m[c]
            for c in range(3):
                span = hi_c[c] - lo_c[c]
                if span > best:
                    best, pick, ch = span, bi, c
        if pick < 0:
            break
        if best <= 0:
            dead.add(pick)
            continue
        lo, hi = boxes[pick]
        occ[lo:hi] = sorted(occ[lo:hi], key=lambda k: mean[k][ch])
        total = sum(bins[occ[n]][0] for n in range(lo, hi))
        acc, cut = 0, lo + 1
        for n in range(lo, hi - 1):
            acc += bins[occ[n]][0]
            cut = n + 1
            if acc * 2 >= total:
                break
        cut = min(max(cut, lo + 1), hi - 1)
        boxes[pick] = [lo, cut]
        boxes.append([cut, hi])
    pal = []
    bin_map = {}
    for bi, (lo, hi) in enumerate(boxes):
        n = r = g = b = 0
        for pos in range(lo, hi):
            k = occ[pos]
            v = bins[k]
            n += v[0]
            r += v[1]
            g += v[2]
            b += v[3]
            bin_map[k] = bi + 1
        nn = n or 1
        pal.append(((r + nn // 2) // nn, (g + nn // 2) // nn, (b + nn // 2) // nn))
    return pal, bin_map


def _map_image(data, bin_map):
    out = bytearray(len(data) // 4)
    oi = 0
    for i in range(0, len(data), 4):
        if data[i + 3] >= 128:
            k = ((data[i] >> 3) << 10) | ((data[i + 1] >> 3) << 5) | (data[i + 2] >> 3)
            out[oi] = bin_map.get(k, 0)
        oi += 1
    return bytes(out)


def _palette_raw(pal):
    raw = bytearray(1024)
    for i, (r, g, b) in enumerate(pal, 1):
        j = (i & ~0x18) | ((i & 8) << 1) | ((i & 16) >> 1)
        raw[4 * j:4 * j + 4] = bytes((r, g, b, 0x80))
    return bytes(raw)


def cmd_pack(args):
    pngs = {}
    for name in sorted(os.listdir(args.png_dir)):
        if not name.lower().endswith(".png"):
            continue
        stem = name[:-4]
        if not stem.isdigit():
            continue
        logo_id = int(stem)
        if 0 <= logo_id <= MAX_ID:
            with Image.open(os.path.join(args.png_dir, name)) as im:
                pngs[logo_id] = im.convert("RGBA")
    base_path = args.base
    if not base_path:
        if os.path.exists(args.out):
            base_path = args.out
        elif os.path.exists("data/pes6.iso"):
            base_path = "data/pes6.iso"
        else:
            sys.exit("logos_pack: no base; pass --base <logos.p6pak|ISO> or create the output first (from-iso)")
    banks = _load_base(base_path)
    for slot in SLOTS:
        bank = pes6_flg.Bank(banks[slot])
        entries = []
        for gi in (0, 1):
            for ei, e in enumerate(bank.groups[gi]["ents"]):
                logo_id = e[0] if gi == 0 else 115 + e[0]
                if logo_id in pngs:
                    data = _fit_rgba(pngs[logo_id], bank.w, bank.h)
                else:
                    data = _entry_rgba(bank, gi, e[1], bank.w, bank.h)
                entries.append((gi, ei, data))
                e[1] = b""                      # free old stream as we go
        pal, bin_map = _quantise([d for _, _, d in entries])
        for gi, ei, data in entries:
            bank.groups[gi]["ents"][ei][1] = zlib.compress(_map_image(data, bin_map), 9)
        pal_raw = _palette_raw(pal)
        bank.groups[0]["pal"] = pal_raw
        bank.groups[1]["pal"] = pal_raw
        banks[slot] = bank.build()
    p6pak_write(args.out, banks)
    print(f"logos_pack: {len(pngs)} PNG(s), container {args.out} "
          f"({os.path.getsize(args.out)} B)")


def cmd_from_iso(args):
    p6pak_write(args.out, rd_banks_iso(args.iso))
    print(f"logos_pack: container {args.out} ({os.path.getsize(args.out)} B) from {args.iso}")


def cmd_info(args):
    banks = p6pak_read(args.p6pak)
    print(f"P6PAK {args.p6pak}: {os.path.getsize(args.p6pak)} B")
    for slot in sorted(banks):
        b = pes6_flg.Bank(banks[slot])
        print(f"  CREST {slot}: {len(banks[slot])} B, {b.w}x{b.h}, "
              f"groups {[len(g['ents']) for g in b.groups]}, pal {[len(g['pal']) for g in b.groups]}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("from-iso", help="wrap the ISO's exact .flg banks in a P6PAK")
    p.add_argument("iso")
    p.add_argument("out")
    p.set_defaults(func=cmd_from_iso)
    p = sub.add_parser("unpack", help="write editable PNGs from a logos P6PAK")
    p.add_argument("p6pak")
    p.add_argument("png_dir")
    p.add_argument("--ids", help="comma-separated logo ids to export")
    p.set_defaults(func=cmd_unpack)
    p = sub.add_parser("pack", help="build a logos P6PAK from editable PNGs")
    p.add_argument("png_dir")
    p.add_argument("out")
    p.add_argument("--base", help="base P6PAK or ISO for logos not present as PNG "
                                 "(default: existing <out>, else data/pes6.iso)")
    p.set_defaults(func=cmd_pack)
    p = sub.add_parser("info", help="show the container's CREST entries")
    p.add_argument("p6pak")
    p.set_defaults(func=cmd_info)
    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
