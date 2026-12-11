#!/usr/bin/env python3
"""One sheet with the KITINFO test's screenshots (tools/ci/kitinfo_run.sh), one row a variant.

    python3 tools/ci/kitinfo_sheet.py out/kit [--per 4] [--out out/kit/sheet.png]

Each row is the same instants of the match (the screenshots are taken at the same offsets after
launch), so rows can be compared side by side. It also prints, for each variant, the "[kits]" lines
of its pes6.log (which kit was read and what KITINFO was written).
"""
import argparse
import glob
import os
import sys

try:
    from PIL import Image, ImageDraw
except ImportError:
    sys.exit("needs Pillow (pip install pillow)")

THUMB_W = 480


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dir", help="out/kit of the CI run")
    ap.add_argument("--per", type=int, default=4, help="screenshots a variant (the last ones)")
    ap.add_argument("--out", help="sheet file (default <dir>/sheet.png)")
    a = ap.parse_args()

    variants = sorted(d for d in glob.glob(os.path.join(a.dir, "*")) if os.path.isdir(d))
    if not variants:
        sys.exit("no variant folders in %s" % a.dir)
    rows = []
    for v in variants:
        shots = sorted(glob.glob(os.path.join(v, "t*.png")))[-a.per:]
        if shots:
            rows.append((os.path.basename(v), shots))
    if not rows:
        sys.exit("no screenshots")

    cols = max(len(s) for _, s in rows)
    im0 = Image.open(rows[0][1][0])
    th = int(im0.height * THUMB_W / im0.width)
    label = 22
    sheet = Image.new("RGB", (THUMB_W * cols, (th + label) * len(rows)), (20, 20, 20))
    d = ImageDraw.Draw(sheet)
    for r, (name, shots) in enumerate(rows):
        y = r * (th + label)
        d.text((4, y + 6), "%s  (%d capturas)" % (name, len(shots)), fill=(255, 255, 255))
        for c, s in enumerate(shots):
            im = Image.open(s).convert("RGB").resize((THUMB_W, th))
            sheet.paste(im, (c * THUMB_W, y + label))
    out = a.out or os.path.join(a.dir, "sheet.png")
    sheet.save(out)
    print(out)

    for name, _ in rows:
        log = os.path.join(a.dir, name, "pes6.log")
        print("== %s" % name)
        try:
            with open(log, errors="replace") as f:
                for line in f:
                    if line.startswith("[kits]") or line.startswith("[png]"):
                        print("  " + line.rstrip())
        except OSError:
            print("  (sin pes6.log)")


if __name__ == "__main__":
    main()
