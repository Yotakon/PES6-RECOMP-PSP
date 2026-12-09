#!/usr/bin/env python3
"""Hornea la imagen de fondo del menú en runtime/common/ui_bg.h (RGB565, 640x360).
Uso: tools/make_ui_bg.py <imagen> [salida.h]"""
import sys
from PIL import Image
src = sys.argv[1]
out = sys.argv[2] if len(sys.argv) > 2 else "runtime/common/ui_bg.h"
W, H = 640, 360
im = Image.open(src).convert("RGB").resize((W, H), Image.LANCZOS)
b = bytearray()
for r, g, bl in im.getdata():
    v = ((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3)
    b += bytes((v & 255, v >> 8))
with open(out, "w") as f:
    f.write("/* generado por tools/make_ui_bg.py: fondo del menú, RGB565 little-endian */\n")
    f.write("#define UI_BG_W %d\n#define UI_BG_H %d\n" % (W, H))
    f.write("static const unsigned char UI_BG[] =\n")   # cadena literal: el compilador la lee mucho mas barato que 400 mil numeros
    for i in range(0, len(b), 32):
        f.write('    "' + "".join("\\%03o" % x for x in b[i:i + 32]) + '"\n')
    f.write(";\n")
