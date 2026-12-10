#!/usr/bin/env python3
"""psnr.py <a> <b> [<a2> <b2> ...]: PSNR en dB de cada par de imagenes (recortadas a 480x272)."""
import math, sys
from PIL import Image, ImageChops
def load(p): return Image.open(p).convert("RGB").crop((0, 0, 480, 272))
for a, b in zip(sys.argv[1::2], sys.argv[2::2]):
    d = ImageChops.difference(load(a), load(b))
    se = sum(v * v * n for band in d.split() for v, n in enumerate(band.histogram()))
    mse = se / (3 * 480 * 272)
    print("%s vs %s: %.1f dB" % (a, b, 99 if mse == 0 else 10 * math.log10(65025 / mse)))
