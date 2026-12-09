#!/usr/bin/env python3
"""Hornea el logo del menú en runtime/common/ui_logo.h (RGBA, alfa premultiplicado, 480 px de ancho).
Uso: tools/make_ui_logo.py <logo.png> [salida.h]"""
import sys
from PIL import Image
src = sys.argv[1]
out = sys.argv[2] if len(sys.argv) > 2 else "runtime/common/ui_logo.h"
im = Image.open(src).convert("RGBA")
im = im.crop(im.getbbox())
W = 480
H = round(im.height * W / im.width)
im = im.resize((W, H), Image.LANCZOS)
b = bytearray()
for r, g, bl, a in im.convert("RGBA").get_flattened_data() if hasattr(im, "get_flattened_data") else im.getdata():
    b += bytes((r * a // 255, g * a // 255, bl * a // 255, a))
with open(out, "w") as f:
    f.write("/* generado por tools/make_ui_logo.py: logo del menú, RGBA premultiplicado */\n")
    f.write("#define UI_LOGO_W %d\n#define UI_LOGO_H %d\n" % (W, H))
    f.write("static const unsigned char UI_LOGO[] =\n")   # cadena literal: el compilador la lee mucho mas barato que 400 mil numeros
    for i in range(0, len(b), 32):
        f.write('    "' + "".join("\\%03o" % x for x in b[i:i + 32]) + '"\n')
    f.write(";\n")
