#!/usr/bin/env python3
"""Mod de prueba de KITINFO (docs/45, docs/84): kits en un P6PAK con las variantes de atributos.

    python3 tools/ci/kitinfo_mod.py <mod dir> <variant>

Escribe <mod dir>/{version.txt, kits.p6pak}. El p6pak (P6PAK v1) lleva para Arsenal (64) y
London FC (69), en sus cuatro ranuras, el kit sintetico (type 8 KIT_PNG), su config.txt (type 9
KIT_CFG), la fuente (type 10 asset rol 0) y los numeros (rol 1). No deja PNG sueltos: el runtime
solo lee assets/kits.p6pak. Las variantes cambian solo lo que mira la prueba:

    control   collar = 1                            (nada mas)
    modelo    model = 33, collar = 0                (control positivo: se aplica el KITINFO?)
    radar     collar = 1 (PES6_KIT_INFO anade radar.color=FF00FF: puntos del minimapa magenta)
    ubic-a    name top, logo top, number center, shorts left
    ubic-b    name bottom, logo bottom, number topright, shorts both
    ubic-off  name, logo, shirt number y shorts number off (desaparecen?)

La imagen del kit es la misma en todas las variantes, asi que cualquier diferencia en el partido
viene del KITINFO.
"""
import io
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from kits_ps2_pack import write_p6pak  # noqa: E402

try:
    from PIL import Image, ImageDraw
except ImportError:
    sys.exit("needs Pillow (pip install pillow)")

TEAMS = {64: "Arsenal", 69: "London FC"}
TYPE_KIT_PNG = 8
TYPE_KIT_CFG = 9
TYPE_KIT_ASSET = 10
ROLE_FONT = 0
ROLE_NUMBERS = 1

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


def png_bytes(im):
    b = io.BytesIO()
    im.save(b, "PNG")
    return b.getvalue()


def kit_image():
    """512x256 (tamano Kitserver) con las cuatro partes del layout del juego en colores planos:
    camiseta/mangas arriba, pantalon y medias abajo; una rejilla fina hace visible un desplazamiento."""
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
    return png_bytes(im)


def numbers_image():
    im = Image.new("RGBA", (256, 128), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for i in range(10):                                          # 0-9, two rows of five
        x, y = (i % 5) * 50, (i // 5) * 62
        d.rectangle([x + 4, y + 4, x + 46, y + 58], outline=(255, 255, 255, 255), width=6)
    return png_bytes(im)


def font_image():
    im = Image.new("RGBA", (256, 64), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for i in range(26):                                          # 26 letter boxes, A-Z
        x = (i % 13) * 19 + 3
        y = (i // 13) * 30 + 4
        d.rectangle([x, y, x + 13, y + 22], outline=(255, 255, 255, 255), width=3)
    return png_bytes(im)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__.strip())
    out, variant = sys.argv[1], sys.argv[2]
    if variant not in VARIANTS:
        sys.exit("unknown variant %s (one of %s)" % (variant, ", ".join(VARIANTS)))
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, "version.txt"), "w") as f:
        f.write("kitinfo %s\n" % variant)
    cfg = ("\n".join(VARIANTS[variant]) + "\n").encode("utf-8")
    kit, numbers, font = kit_image(), numbers_image(), font_image()
    rows = []
    for tid in TEAMS:
        for slot in range(4):
            rows.append(((TYPE_KIT_PNG << 24) | (tid << 12) | (slot << 4) | 0,
                         TYPE_KIT_PNG, 0, 0, kit))
            rows.append(((TYPE_KIT_CFG << 24) | (tid << 12) | (slot << 4),
                         TYPE_KIT_CFG, 0, 0, cfg))
            rows.append(((TYPE_KIT_ASSET << 24) | (tid << 12) | (slot << 4) | ROLE_FONT,
                         TYPE_KIT_ASSET, 0, 0, font))
            rows.append(((TYPE_KIT_ASSET << 24) | (tid << 12) | (slot << 4) | ROLE_NUMBERS,
                         TYPE_KIT_ASSET, 0, 0, numbers))
    write_p6pak(os.path.join(out, "kits.p6pak"), rows)
    print("%s: %s (kits.p6pak, %d entradas)" % (out, variant, len(rows)))


if __name__ == "__main__":
    main()
