#!/usr/bin/env python3
"""Hornea la fuente del menu previo como campo de distancia (SDF) en runtime/common/ui_font.h.

Montserrat (SIL OFL 1.1, ver runtime/common/ui_font.OFL.txt), peso SemiBold. Un SDF permite dibujar
el mismo atlas a cualquier tamano, con grosor variable, contorno y brillo (launcher.c, text_draw).
  python3 tools/make_ui_font.py [ruta a Montserrat[wght].ttf]
"""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import distance_transform_edt

SRC = sys.argv[1] if len(sys.argv) > 1 else "/usr/share/fonts/truetype/google-fonts/ofl/montserrat/Montserrat[wght].ttf"
OUT = "runtime/common/ui_font.h"
EM = 40            # tamano base del atlas, en pixeles
HI = 4             # sobremuestreo al calcular la distancia
SPREAD = 6         # alcance del campo, en pixeles base
WEIGHT = 600
EXTRA = list("–—‘’“”•€")                          # puntuacion
CHARS = [chr(c) for c in range(32, 127)] + [chr(c) for c in range(0xA0, 0x180)] + EXTRA   # Latin-1 y Latin Extendido-A: tildes, ç, ć, č, ñ...

font = ImageFont.truetype(SRC, EM * HI)
font.set_variation_by_axes([WEIGHT])
asc, desc = font.getmetrics()
glyphs, data = [], bytearray()
from fontTools.ttLib import TTFont
cmap = TTFont(SRC).getBestCmap()
CHARS = [c for c in CHARS if ord(c) in cmap and c != "\u00ad"]
for ch in CHARS:
    adv = font.getlength(ch) / HI
    bbox = font.getbbox(ch, anchor="ls")           # relativo al origen en la linea base
    if ch == " " or bbox[2] <= bbox[0]:
        glyphs.append((ord(ch), 0, 0, 0, 0, adv, len(data)))
        continue
    x0 = int(np.floor(bbox[0] / HI)) - SPREAD
    y0 = int(np.floor(bbox[1] / HI)) - SPREAD
    x1 = int(np.ceil(bbox[2] / HI)) + SPREAD
    y1 = int(np.ceil(bbox[3] / HI)) + SPREAD
    w, h = x1 - x0, y1 - y0
    img = Image.new("L", (w * HI, h * HI), 0)
    ImageDraw.Draw(img).text((-x0 * HI, -y0 * HI), ch, font=font, fill=255, anchor="ls")
    a = np.asarray(img) >= 128
    d = distance_transform_edt(a) - distance_transform_edt(~a)      # + dentro, en pixeles hi-res
    d = d.reshape(h, HI, w, HI).mean(axis=(1, 3)) / HI               # a pixeles base
    v = np.clip(128 + d / SPREAD * 127, 0, 255).astype(np.uint8)
    glyphs.append((ord(ch), w, h, x0, y0, adv, len(data)))
    data += v.tobytes()

with open(OUT, "w") as f:
    f.write("/* Generado por tools/make_ui_font.py: no editar. Montserrat SemiBold (OFL), SDF de %dpx, alcance %d. */\n" % (EM, SPREAD))
    f.write("#define UI_FONT_EM %d\n#define UI_FONT_SPREAD %d\n#define UI_FONT_CAP %.3f\n" % (EM, SPREAD, 0.7 * EM))
    f.write("typedef struct { unsigned short code; unsigned char w, h; signed char ox, oy; float adv; unsigned off; } ui_glyph;\n")
    f.write("static const ui_glyph UI_GLYPHS[] = {\n")
    for g in glyphs:
        f.write("    { %d, %d, %d, %d, %d, %.3ff, %d },\n" % g)
    f.write("};\n#define UI_GLYPH_COUNT %d\nstatic const unsigned char UI_SDF[] =\n" % len(glyphs))
    for i in range(0, len(data), 32):
        f.write('    "' + "".join("\\%03o" % b for b in data[i:i + 32]) + '"\n')
    f.write(";\n")
print(len(glyphs), "glifos,", len(data), "bytes")
