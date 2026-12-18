#!/usr/bin/env python3
"""P6PAK container for flags/crests: deterministic per-logo edit, unpack, inspect (docs/80).

    python3 tools/logos_pack.py from-iso <ISO> <assets/logos.p6pak>
    python3 tools/logos_pack.py unpack <logos.p6pak> <png_dir> [--ids 0,115]
    python3 tools/logos_pack.py set <logos.p6pak> <id> <logo64.png> [logo32.png] [--out <out.p6pak>]
    python3 tools/logos_pack.py pack <png_dir> <logos.p6pak> [--base <p6pak|ISO>]
    python3 tools/logos_pack.py info <logos.p6pak>

The container is P6PAK v1 ("P6PK", docs/56) with two type=5 CREST entries:
id 2350 = the complete 64x64 .flg bank (flags 0..114 + crests 115..285) and
id 2347 = the 32x32 .flg bank; payload is the .flg file as the game uses it,
with CRC32 in the index.  The runtime (runtime/common/logos.c) lays both over
0_text.afs directly, no PNG needed in the game loop.

Deterministic edit (no global re-quantisation):
  - The zlib streams of every logo not being replaced are kept byte a byte.
  - Palette entries used by those untouched logos stay frozen byte a byte (RGB
    and alpha; .flg stores alpha as 0..0x80, effective alpha = min(255, 2*a)).
  - The new logo is inserted with exact RGB+alpha matches against frozen entries,
    then into palette slots unused by any untouched logo; only those free slots
    are written.  If the shared palette is full (e.g. the 32x32 bank uses all
    255 slots), only the target logo's pixels are mapped deterministically to
    the nearest existing RGBA entry; no other logo or palette byte changes.
  - Alpha is preserved (soft edges from PES Logo Maker), never thresholded.

`unpack` writes RGBA PNGs: <id>.png (64x64, or 32x32 for crests 283/284 that
only exist in the 32x32 bank) and <id>_32.png for every logo in the 32x32 bank.
Edit them and run `pack`; untouched PNGs are skipped and only changed logos are
replaced deterministically.  `set` replaces one logo with explicit 64 and 32
PNGs (if logo32 is omitted, it is derived from logo64).
"""
import argparse
import os
import re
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


def _swizzle(i):
    return (i & ~0x18) | ((i & 8) << 1) | ((i & 16) >> 1)


def _pal_rgba(raw, idx):
    """Logical RGBA of palette entry `idx` (effective alpha = min(255, 2*raw_a))."""
    o = 4 * _swizzle(idx)
    return (raw[o], raw[o + 1], raw[o + 2], min(255, raw[o + 3] * 2))


def _pal_set_raw(raw, idx, r, g, b, raw_a):
    o = 4 * _swizzle(idx)
    raw[o:o + 4] = bytes((r, g, b, raw_a & 0xFF))


def _logo_id(gi, eid):
    return eid if gi == 0 else 115 + eid


def _logo_entries(bank, logo_id):
    out = []
    for gi in (0, 1):
        for ei, e in enumerate(bank.groups[gi]["ents"]):
            if _logo_id(gi, e[0]) == logo_id:
                out.append((gi, ei))
    return out


def _entry_image(bank, gi, stream):
    idx = zlib.decompress(stream)
    pal = bank.palette(gi)
    im = Image.new("RGBA", (bank.w, bank.h))
    im.putdata([pal[i] if i else (0, 0, 0, 0) for i in idx])
    return im


def _bank_images_map(bank):
    out = {}
    for gi in (0, 1):
        for e in bank.groups[gi]["ents"]:
            out[_logo_id(gi, e[0])] = _entry_image(bank, gi, e[1])
    return out


def _fit_png(img, w, h):
    img = img.convert("RGBA")
    if img.size != (w, h):
        img = img.resize((w, h), Image.Resampling.LANCZOS)
    return img


def _replace_in_bank(bank_bytes, logo_id, image):
    """Deterministic replacement of one logo in a .flg bank. Returns (new_bytes, stats)."""
    bank = pes6_flg.Bank(bank_bytes)
    w, h = bank.w, bank.h
    image = _fit_png(image, w, h)
    targets = _logo_entries(bank, logo_id)
    if not targets:
        raise ValueError(f"logo {logo_id} not in the {w}x{h} bank")
    target_set = set(targets)
    raw_pal = bytearray(bank.groups[0]["pal"])
    if len(raw_pal) < 1024 or bytes(bank.groups[0]["pal"]) != bytes(bank.groups[1]["pal"]):
        raise ValueError("unexpected .flg palette layout (groups 0/1 do not share a 1024-byte palette)")

    used_other = [False] * 256
    for gi in (0, 1):
        for ei, e in enumerate(bank.groups[gi]["ents"]):
            if (gi, ei) in target_set:
                continue
            for idx in zlib.decompress(e[1]):
                if idx:
                    used_other[idx] = True

    frozen_exact = {}
    for idx in range(1, 256):
        if used_other[idx]:
            frozen_exact.setdefault(_pal_rgba(raw_pal, idx), idx)

    pixels = list(image.get_flattened_data()) if hasattr(image, "get_flattened_data") else list(image.getdata())
    keys = set()
    for r, g, b, a in pixels:
        if a == 0:
            continue
        raw_a = min(128, max(1, (a + 1) // 2))
        eff_a = min(255, raw_a * 2)
        keys.add((r, g, b, eff_a))
    keys = sorted(keys)

    mapping = {}
    stats = {"reused": 0, "added": 0, "approximated": 0}
    free_idx = [i for i in range(1, 256) if not used_other[i]]
    free_pos = 0
    allocated = set()
    missing = []
    for key in keys:
        if key in frozen_exact:
            mapping[key] = frozen_exact[key]
            stats["reused"] += 1
        elif free_pos < len(free_idx):
            idx = free_idx[free_pos]
            free_pos += 1
            r, g, b, eff_a = key
            raw_a = min(128, (eff_a + 1) // 2)
            if eff_a == 255:
                raw_a = 128
            _pal_set_raw(raw_pal, idx, r, g, b, raw_a)
            mapping[key] = idx
            allocated.add(idx)
            stats["added"] += 1
        else:
            missing.append(key)
    if missing:
        available = sorted(set(i for i in range(1, 256) if used_other[i]) | allocated)
        pal_now = {i: _pal_rgba(raw_pal, i) for i in available}
        for key in missing:
            kr, kg, kb, ka = key
            best_idx, best_d = None, None
            for idx in available:
                pr, pg, pb, pa = pal_now[idx]
                d = (kr - pr) ** 2 + (kg - pg) ** 2 + (kb - pb) ** 2 + (ka - pa) ** 2
                if best_d is None or d < best_d:
                    best_d, best_idx = d, idx
            mapping[key] = best_idx
            stats["approximated"] += 1

    out_idx = bytearray(len(pixels))
    for n, (r, g, b, a) in enumerate(pixels):
        if a == 0:
            out_idx[n] = 0
        else:
            raw_a = min(128, max(1, (a + 1) // 2))
            key = (r, g, b, min(255, raw_a * 2))
            out_idx[n] = mapping[key]
    z = zlib.compress(bytes(out_idx), 9)
    for gi, ei in targets:
        bank.groups[gi]["ents"][ei][1] = z
    bank.groups[0]["pal"] = bytes(raw_pal)
    bank.groups[1]["pal"] = bytes(raw_pal)
    return bank.build(), stats


def _bank_has_logo(bank_bytes, logo_id):
    return bool(_logo_entries(pes6_flg.Bank(bank_bytes), logo_id))


def set_logo(banks, logo_id, img64=None, img32=None):
    """Deterministically replace logo_id in the banks given (2347 and/or 2350). Returns stats."""
    stats = {}
    if img64 is not None and 2350 in banks and _bank_has_logo(banks[2350], logo_id):
        banks[2350], stats[2350] = _replace_in_bank(banks[2350], logo_id, img64)
    if img32 is not None and 2347 in banks and _bank_has_logo(banks[2347], logo_id):
        banks[2347], stats[2347] = _replace_in_bank(banks[2347], logo_id, img32)
    if not stats:
        raise ValueError(f"logo {logo_id} not present in the container's banks")
    return stats


def cmd_unpack(args):
    banks = p6pak_read(args.p6pak)
    want = _parse_ids(args.ids)
    imgs64 = _bank_images_map(pes6_flg.Bank(banks[2350])) if 2350 in banks else {}
    imgs32 = _bank_images_map(pes6_flg.Bank(banks[2347])) if 2347 in banks else {}
    ids = sorted((set(imgs64) | set(imgs32)))
    os.makedirs(args.png_dir, exist_ok=True)
    n_main = n_32 = 0
    for logo_id in ids:
        if want is not None and logo_id not in want:
            continue
        if logo_id in imgs64:
            imgs64[logo_id].save(os.path.join(args.png_dir, f"{logo_id}.png"))
            n_main += 1
        else:
            imgs32[logo_id].save(os.path.join(args.png_dir, f"{logo_id}.png"))
            n_main += 1
        if logo_id in imgs32:
            imgs32[logo_id].save(os.path.join(args.png_dir, f"{logo_id}_32.png"))
            n_32 += 1
    print(f"logos_pack: {n_main} PNG(s) (+ {n_32} _32.png) in {args.png_dir}")


def _load_base(path):
    with open(path, "rb") as f:
        magic = f.read(4)
    return p6pak_read(path) if magic == b"P6PK" else rd_banks_iso(path)


def _rgba_bytes(img):
    return img.convert("RGBA").tobytes()


def cmd_pack(args):
    mains, p32 = {}, {}
    for name in sorted(os.listdir(args.png_dir)):
        m = re.fullmatch(r"(\d+)(_32)?\.png", name)
        if not m:
            continue
        logo_id = int(m.group(1))
        if 0 <= logo_id <= MAX_ID:
            with Image.open(os.path.join(args.png_dir, name)) as im:
                (p32 if m.group(2) else mains)[logo_id] = im.convert("RGBA")
    base_path = args.base
    if not base_path:
        if os.path.exists(args.out):
            base_path = args.out
        elif os.path.exists("data/pes6.iso"):
            base_path = "data/pes6.iso"
        else:
            sys.exit("logos_pack: no base; pass --base <logos.p6pak|ISO> or create the output first (from-iso)")
    banks = _load_base(base_path)
    imgs64 = _bank_images_map(pes6_flg.Bank(banks[2350])) if 2350 in banks else {}
    imgs32 = _bank_images_map(pes6_flg.Bank(banks[2347])) if 2347 in banks else {}
    total = {"reused": 0, "added": 0, "approximated": 0}
    changed = []
    for logo_id in sorted(set(mains) | set(p32)):
        new64 = new32 = None
        if logo_id in mains:
            img = _fit_png(mains[logo_id], 64, 64)
            if logo_id in imgs64:
                if _rgba_bytes(img) != _rgba_bytes(imgs64[logo_id]):
                    new64 = img
            elif logo_id in imgs32:
                img32 = _fit_png(mains[logo_id], 32, 32)
                if _rgba_bytes(img32) != _rgba_bytes(imgs32[logo_id]):
                    new32 = img32
        if logo_id in p32 and logo_id in imgs32:
            img = _fit_png(p32[logo_id], 32, 32)
            if _rgba_bytes(img) != _rgba_bytes(imgs32[logo_id]):
                new32 = img
        elif new64 is not None and logo_id in imgs32:
            img = _fit_png(new64, 32, 32)
            if _rgba_bytes(img) != _rgba_bytes(imgs32[logo_id]):
                new32 = img
        if new64 is None and new32 is None:
            continue
        if new64 is not None and 2350 in banks and _bank_has_logo(banks[2350], logo_id):
            banks[2350], st = _replace_in_bank(banks[2350], logo_id, new64)
            for k in total:
                total[k] += st[k]
            imgs64[logo_id] = new64
        if new32 is not None and 2347 in banks and _bank_has_logo(banks[2347], logo_id):
            banks[2347], st = _replace_in_bank(banks[2347], logo_id, new32)
            for k in total:
                total[k] += st[k]
            imgs32[logo_id] = new32
        changed.append(logo_id)
    p6pak_write(args.out, banks)
    print(f"logos_pack: {len(changed)} logo(s) changed {changed}, palette reused={total['reused']} "
          f"added={total['added']} approximated={total['approximated']} · {args.out} "
          f"({os.path.getsize(args.out)} B)")


def cmd_set(args):
    banks = p6pak_read(args.p6pak)
    with Image.open(args.png64) as im:
        img64 = im.convert("RGBA")
    if args.png32:
        with Image.open(args.png32) as im:
            img32 = im.convert("RGBA")
    else:
        img32 = _fit_png(img64, 32, 32)
    stats = set_logo(banks, args.id, img64, img32)
    out = args.out or args.p6pak
    p6pak_write(out, banks)
    desc = ", ".join(f"{slot}: reused={st['reused']} added={st['added']} approximated={st['approximated']}"
                     for slot, st in sorted(stats.items()))
    print(f"logos_pack: logo {args.id} set · {desc} · {out} ({os.path.getsize(out)} B)")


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
    p = sub.add_parser("unpack", help="write editable RGBA PNGs (<id>.png and <id>_32.png)")
    p.add_argument("p6pak")
    p.add_argument("png_dir")
    p.add_argument("--ids", help="comma-separated logo ids to export")
    p.set_defaults(func=cmd_unpack)
    p = sub.add_parser("set", help="deterministically replace one logo with 64/32 PNGs")
    p.add_argument("p6pak")
    p.add_argument("id", type=int)
    p.add_argument("png64")
    p.add_argument("png32", nargs="?")
    p.add_argument("--out", help="output P6PAK (default: overwrite <p6pak>)")
    p.set_defaults(func=cmd_set)
    p = sub.add_parser("pack", help="replace only the changed PNGs in <png_dir> (no global quantisation)")
    p.add_argument("png_dir")
    p.add_argument("out")
    p.add_argument("--base", help="base P6PAK or ISO (default: existing <out>, else data/pes6.iso)")
    p.set_defaults(func=cmd_pack)
    p = sub.add_parser("info", help="show the container's CREST entries")
    p.add_argument("p6pak")
    p.set_defaults(func=cmd_info)
    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
