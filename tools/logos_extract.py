#!/usr/bin/env python3
"""Export the game's flags/crests (64x64/32x32) as editable PNGs for the runtime's logos/ folder.

    python3 tools/logos_extract.py <ISO> <mod dir> [--ids 0,115,120,...]

Reads 0_text.afs slots 2350 (64x64: flags 0..114, crests 115..285) and 2347 (32x32
fallback for the two crests missing in the 64x64 bank) and writes
<mod dir>/logos/<id>.png (RGBA, transparent background). The game loads those PNGs
directly (runtime/common/logos.c, docs/80): edit any file and restart; no .flg
conversion is needed. A minimal mod.json is created when <mod dir> is a new patch.
"""
import argparse
import json
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pech_crests  # noqa: E402
import pes6_flg  # noqa: E402
from PIL import Image  # noqa: E402

SLOT = 0x8000
AFS = "PSP_GAME/USRDIR/0_text.afs"


def read_bank(iso, slot):
    afs_off, _ = pech_crests.iso_file(iso, AFS)
    f = open(iso, "rb")
    f.seek(afs_off + slot * SLOT)
    head = f.read(8)
    size = struct.unpack_from("<I", head, 4)[0] + pes6_flg.BASE
    f.seek(afs_off + slot * SLOT)
    data = f.read(size)
    f.close()
    return pes6_flg.Bank(data)


def bank_logos(bank, crest_offset):
    """{logo id: RGBA PIL image} for the flag (group 0) and crest (group 1) groups."""
    out = {}
    for gi, offset in ((0, 0), (1, crest_offset)):
        for eid, stream in bank.groups[gi]["ents"]:
            logo_id = eid + offset
            idx = zlib.decompress(stream)
            px = pes6_flg.to_rgba(bank, gi, idx)
            img = Image.new("RGBA", (bank.w, bank.h))
            img.putdata(px)
            out[logo_id] = img
    return out


def parse_ids(text):
    if not text:
        return None
    ids = set()
    for part in text.split(","):
        part = part.strip()
        if part:
            ids.add(int(part))
    return ids


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("iso", help="PES6 PSP ISO (ULES00476)")
    ap.add_argument("mod_dir", help="patch/mod directory where logos/ will be written")
    ap.add_argument("--ids", help="comma-separated logo ids to export (default: all)")
    args = ap.parse_args()

    bank64 = read_bank(args.iso, 2350)
    bank32 = read_bank(args.iso, 2347)
    logos = bank_logos(bank64, 115)
    for logo_id, img in bank_logos(bank32, 115).items():
        logos.setdefault(logo_id, img)        # 32x32 fallback (crests 283/284)
    want = parse_ids(args.ids)
    if want is not None:
        missing = sorted(want - logos.keys())
        if missing:
            sys.exit(f"ids not in the game's banks: {missing}")
        logos = {k: v for k, v in logos.items() if k in want}

    out_dir = os.path.join(args.mod_dir, "logos")
    os.makedirs(out_dir, exist_ok=True)
    for logo_id, img in sorted(logos.items()):
        img.save(os.path.join(out_dir, f"{logo_id}.png"))

    meta = os.path.join(args.mod_dir, "mod.json")
    legacy = os.path.join(args.mod_dir, "version.txt")
    if not os.path.exists(meta) and not os.path.exists(legacy):
        name = os.path.basename(os.path.abspath(args.mod_dir)) or "Mis logos"
        mod_id = re.sub(r"[^a-z0-9_-]+", "-", name.lower()).strip("-") or "logos"
        if mod_id == "original":
            mod_id = "mis-logos"
        with open(meta, "w", encoding="utf-8") as f:
            json.dump({
                "format": 1, "id": mod_id, "name": "Mis logos",
                "description": "Escudos y banderas editables (PNG).",
                "base": "ULES00476", "replaces": ["logos"],
            }, f, ensure_ascii=False, indent=2)
            f.write("\n")
    print(f"logos: {len(logos)} PNG(s) in {out_dir}")


if __name__ == "__main__":
    main()
