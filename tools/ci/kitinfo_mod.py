#!/usr/bin/env python3
"""A test mod for the KITINFO experiment (docs/45): kits by PNG with the attributes of a variant.

    python3 tools/ci/kitinfo_mod.py <mod dir> <variant>

Writes <mod dir>/{version.txt, uni/map.txt, uni/<team>/{pa,pb,ga,gb}/{shirt.png,numbers.png,
font.png,config.txt}} for Arsenal (64) and London FC (69), with a plain, synthetic kit (no game
asset is shipped). The variants change only what the test looks at:

    control   collar = 1                            (nothing else)
    modelo    model = 33, collar = 0                (positive control: is the KITINFO applied?)
    radar     collar = 1 (PES6_KIT_INFO adds radar.color=FF00FF: the minimap dots go magenta)
    ubic-a    name top, logo top, number center, shorts left
    ubic-b    name bottom, logo bottom, number topright, shorts both
    ubic-off  name, logo, shirt number and shorts number off (do they disappear?)

The kit image is the same in every variant, so any difference in the match comes from the KITINFO.
"""
import os
import sys

try:
    from PIL import Image, ImageDraw
except ImportError:
    sys.exit("needs Pillow (pip install pillow)")

TEAMS = {64: "Arsenal", 69: "London FC"}
SLOTS = ("ga", "gb", "pa", "pb")

VARIANTS = {
    "control": ["collar = 1"],
    "modelo": ["model = 33", "collar = 0"],
    "radar": ["collar = 1"],
    "ubic-a": ["collar = 1", "name.location = top", "logo.location = top",
               "shirt.number.location = center", "shorts.number.location = left"],
    "ubic-b": ["collar = 1", "name.location = bottom", "logo.location = bottom",
               "shirt.number.location = topright", "shorts.number.location = both"],
    "ubic-off": ["collar = 1", "name.location = off", "logo.location = off",
                 "shirt.number.location = off", "shorts.number.location = off"],
}


def kit_image(path):
    """512x256 (the Kitserver size) with the four parts of the game's layout in flat colours:
    shirt / sleeves on top, shorts and socks below; a thin grid makes a shifted element visible."""
    im = Image.new("RGBA", (512, 256), (24, 96, 40, 255))
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, 255, 127], fill=(24, 96, 40, 255))        # shirt front
    d.rectangle([256, 0, 511, 127], fill=(16, 64, 28, 255))      # back / sleeves
    d.rectangle([0, 128, 255, 255], fill=(24, 24, 96, 255))      # shorts
    d.rectangle([256, 128, 511, 255], fill=(200, 200, 200, 255))  # socks
    for y in range(0, 256, 32):
        d.line([(0, y), (511, y)], fill=(255, 255, 255, 60))
    for x in range(0, 512, 32):
        d.line([(x, 0), (x, 255)], fill=(255, 255, 255, 60))
    im.save(path)


def numbers_image(path):
    im = Image.new("RGBA", (256, 128), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for i in range(10):                                          # 0-9, two rows of five
        x, y = (i % 5) * 50, (i // 5) * 62
        d.rectangle([x + 4, y + 4, x + 46, y + 58], outline=(255, 255, 255, 255), width=6)
    im.save(path)


def font_image(path):
    im = Image.new("RGBA", (256, 64), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for i in range(26):                                          # 26 letter boxes, A-Z
        x = (i % 13) * 19 + 3
        y = (i // 13) * 30 + 4
        d.rectangle([x, y, x + 13, y + 22], outline=(255, 255, 255, 255), width=3)
    im.save(path)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__.strip())
    out, variant = sys.argv[1], sys.argv[2]
    if variant not in VARIANTS:
        sys.exit("unknown variant %s (one of %s)" % (variant, ", ".join(VARIANTS)))
    os.makedirs(os.path.join(out, "uni"), exist_ok=True)
    with open(os.path.join(out, "version.txt"), "w") as f:
        f.write("kitinfo %s\n" % variant)
    with open(os.path.join(out, "uni", "map.txt"), "w") as f:
        for tid, folder in TEAMS.items():
            f.write('%d,"%s"\n' % (tid, folder))
    for folder in TEAMS.values():
        for slot in SLOTS:
            d = os.path.join(out, "uni", folder, slot)
            os.makedirs(d, exist_ok=True)
            kit_image(os.path.join(d, "shirt.png"))
            numbers_image(os.path.join(d, "numbers.png"))
            font_image(os.path.join(d, "font.png"))
            with open(os.path.join(d, "config.txt"), "w") as f:
                f.write("\n".join(VARIANTS[variant]) + "\n")
    print("%s: %s" % (out, variant))


if __name__ == "__main__":
    main()
