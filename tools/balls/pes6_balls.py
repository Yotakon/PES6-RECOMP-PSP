#!/usr/bin/env python3
"""Balones de PES 6 PSP para los mods del port (docs/45): textures .bin del juego desde un PNG.

En 0_text.afs las entradas 0-48 son los balones, con la misma disposicion que BSERV de Kitserver 6
(NUM_BALL_FILES=49, NOT_A_BALL_FILE=38): para el balon b (0-18) la entrada 2b es el modelo y la 2b+1
la textura; la 38 no es un balon; desde la 39 el modelo es la entrada impar y la textura la par. Son
24 balones. Cada entrada es un contenedor de 0x20 bytes ("00 00 01 00" | tamano comprimido | tamano
original | 20 bytes a cero) con un flujo zlib detras:

  modelo  descomprimido 3 408-7 552 B, empieza por 03 00 FF FF (lista de comandos de la GPU)
  textura descomprimida 0x10440 B: cabecera de 0x40, paleta de 256 colores RGBA y 256x256 indices de
          8 bits en orden swizzle de la GPU (bloques de 16x8); en orden lineal salen desordenados

Comandos:
  list   ISO                             los 24 balones del juego (entradas, tamanos)
  export ISO BALON DIR                   el balon: DIR/balon<N>.png (textura editable) y DIR/balon<N>_modelo.bin
  make   --name N --png T.png [--model M.bin | --game-model N] --root MODS
                                         textura .bin (256x256), modelo a balls/mdl/ y linea en balls/map.txt
  build  --root MODS [--force] [--stored]
                                         convierte a .bin los PNG/BMP que nombre balls/map.txt
  check  TEX.bin [--png SALIDA]          comprueba una textura .bin y, si se pide, la dibuja
  preview --root MODS [--iso ISO]        previa del balon del mapa: frames girando sobre su eje (.pv)
          [--ball N] [--side 96] [--frames 32] [--out F.pv] [--sheet S.png]

ISO es la imagen del juego (ULES00476); el AFS se localiza dentro. MODS es la carpeta de mods del
juego (/sdcard/PES6Recomp/mods en el telefono), la que tiene faces/, hair/, uni/ y balls/.

Ejemplo (balon nuevo con el modelo del balon 3 del juego):
  python3 tools/balls/pes6_balls.py make --name "Mi balon" --png mi_balon.png --game-model 3 \\
          --root /sdcard/PES6Recomp/mods
  python3 tools/balls/pes6_balls.py build --root /sdcard/PES6Recomp/mods
  python3 tools/balls/pes6_balls.py preview --root /sdcard/PES6Recomp/mods --iso ~/pes6data/ULES00476.iso

La previa (.pv) son los fotogramas del balon girando sobre su propio eje, con su modelo y su textura,
como el Ballserver de Kitserver PC dibuja la previa en 3D. El port la dibuja en la pantalla de
uniformes ("Balon: <nombre>") y el balon da una vuelta cada 4 s.
"""
import argparse
import math
import os
import re
import struct
import sys
import zlib

try:
    import numpy as np
except ImportError:                 # solo hace falta para la previa
    np = None

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import afs_dump as A  # noqa: E402

BALL_ENTRIES = 49
NOT_A_BALL = 38
TEX_DEC = 0x10440
CONTAINER = 0x20
# Cabecera de las texturas de balon del juego (medida en la entrada 1 de 0_text.afs).
TEX_HEADER = bytes.fromhex(
    "9472852901000000400401008c000000400440000001000100050808010300010010000040000000000100010005000000000000000000000000000001000000"
)[:0x40]
NO_PADDING = 2048
TEX_MAX_ORIG = 51200        # la textura de balon mas grande del juego (entradas 46 y 48)
MDL_MAX_ORIG = 4096         # el modelo mas grande (entrada 41)


def ball_entries():
    """[(modelo, textura)] de los 24 balones del juego."""
    out = [(i, i + 1) for i in range(0, NOT_A_BALL, 2)]
    out += [(i, i + 1) for i in range(NOT_A_BALL + 1, BALL_ENTRIES, 2)]
    return out


def is_model(idx):
    return (idx < NOT_A_BALL and idx % 2 == 0) or (idx > NOT_A_BALL and idx % 2 == 1)


def game_model_entry(n):
    """Entrada del modelo del balon N (0-23) del juego."""
    return 2 * n if n < 19 else 39 + 2 * (n - 19)


class Afs:
    """0_text.afs dentro de la ISO del juego."""

    def __init__(self, iso_path, name="0_text.afs"):
        self.f = open(iso_path, "rb")
        hit = A.find(self.f, name)
        if not hit:
            raise ValueError("%s no tiene %s" % (iso_path, name))
        _n, self.lba, self.size = hit
        self.count, self.table = A.entries(self.f, self.lba, self.size)

    def read(self, idx):
        off, sz = self.table[idx]
        self.f.seek(self.lba * A.SECTOR + off)
        return self.f.read(sz)

    def close(self):
        self.f.close()


def unwrap(entry):
    """Contenedor de 0x20 bytes + zlib -> datos descomprimidos."""
    if len(entry) < CONTAINER + 4 or entry[:4] not in (b"\x00\x00\x01\x00", b"\x00\x06\x01\x00"):
        raise ValueError("no es una entrada de balon (falta 00 00 01 00)")
    comp, dec = struct.unpack_from("<II", entry, 4)
    out = zlib.decompressobj().decompress(entry[CONTAINER:CONTAINER + comp])
    if len(out) != dec:
        raise ValueError("tamano descomprimido %d, la cabecera dice %d" % (len(out), dec))
    return out


def stored_zlib(data):
    """zlib sin comprimir en bloques de 65 535 bytes."""
    out = bytearray(b"\x78\x01")
    pos = 0
    while True:
        chunk = data[pos:pos + 65535]
        pos += len(chunk)
        final = 1 if pos >= len(data) else 0
        out += struct.pack("<BHH", final, len(chunk), len(chunk) ^ 0xFFFF)
        out += chunk
        if final:
            break
    out += struct.pack(">I", zlib.adler32(data) & 0xFFFFFFFF)
    return bytes(out)


def wrap(data, stored=False):
    """Datos descomprimidos -> entrada del AFS (contenedor de 0x20 + zlib, relleno a sector)."""
    stream = stored_zlib(data) if stored else zlib.compress(data, 9)
    head = b"\x00\x00\x01\x00" + struct.pack("<II", len(stream), len(data)) + b"\x00" * 20
    blob = head + stream
    return blob + b"\x00" * ((-len(blob)) % NO_PADDING)


# ---------------------------------------------------------------- PNG (lectura y escritura minimas)
def png_write(path, w, h, rgb):
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def png_read(path):
    """(ancho, alto, RGB) de un PNG sin entrelazar: 8 bits gris/RGB/RGBA o paleta."""
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("%s no es un PNG" % path)
    pos, idat, plte = 8, b"", None
    w = h = depth = ctype = interlace = None
    while pos < len(data):
        ln, = struct.unpack_from(">I", data, pos)
        t = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if t == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif t == b"PLTE":
            plte = body
        elif t == b"IDAT":
            idat += body
        elif t == b"IEND":
            break
    if interlace:
        raise ValueError("PNG entrelazado: guardalo sin entrelazar")
    if not (ctype == 3 and depth <= 8) and (depth != 8 or ctype not in (0, 2, 4, 6)):
        raise ValueError("PNG no admitido (profundidad %d, tipo %d): usa 8 bits por canal o paleta" % (depth, ctype))
    chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    bits = depth * chans
    bpp = max(1, bits // 8)
    stride = (w * bits + 7) // 8
    raw = zlib.decompress(idat)
    rows, prev = [], bytearray(stride)
    p = 0
    for _ in range(h):
        ft = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        if ft == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif ft == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif ft == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        elif ft != 0:
            raise ValueError("filtro PNG desconocido")
        rows.append(line)
        prev = line
    rgb = bytearray()
    for line in rows:
        if ctype == 3:
            if plte is None:
                raise ValueError("PNG con paleta sin PLTE")
            mask = (1 << depth) - 1
            for x in range(w):
                bit = x * depth
                v = (line[bit >> 3] >> (8 - depth - (bit & 7))) & mask
                rgb += plte[3 * v:3 * v + 3]
        elif ctype == 0:
            for x in range(w):
                rgb += bytes((line[x],) * 3)
        elif ctype == 4:
            for x in range(w):
                rgb += bytes((line[2 * x],) * 3)
        elif ctype == 2:
            rgb += line
        else:
            for x in range(w):
                rgb += line[4 * x:4 * x + 3]
    return w, h, bytes(rgb)


def bmp_read(path):
    """BMP sin comprimir de 1/4/8/24/32 bits -> (ancho, alto, RGB)."""
    d = open(path, "rb").read()
    if d[:2] != b"BM":
        raise ValueError("%s no es un BMP" % path)
    off, hsz = struct.unpack_from("<II", d, 10)
    if hsz < 40:
        raise ValueError("BMP de cabecera antigua: guardalo como BMP de Windows")
    w, h, _planes, bpp, comp, _, _, _, ncol = struct.unpack_from("<iiHHIIiiI", d, 18)
    if comp not in (0, 3):
        raise ValueError("BMP comprimido (RLE): guardalo sin comprimir")
    top_down = h < 0
    h = abs(h)
    pal = []
    if bpp <= 8:
        n = ncol or (1 << bpp)
        pbase = 14 + hsz
        pal = [(d[pbase + 4 * i + 2], d[pbase + 4 * i + 1], d[pbase + 4 * i]) for i in range(n)]
    stride = ((w * bpp + 31) // 32) * 4
    rows = []
    for y in range(h):
        src = y if top_down else h - 1 - y
        line = d[off + src * stride:off + (src + 1) * stride]
        row = bytearray()
        for x in range(w):
            if bpp == 8:
                row += bytes(pal[line[x]])
            elif bpp == 4:
                v = line[x >> 1]
                row += bytes(pal[(v >> 4) if x % 2 == 0 else (v & 15)])
            elif bpp == 1:
                row += bytes(pal[(line[x >> 3] >> (7 - (x & 7))) & 1])
            elif bpp == 24:
                row += bytes((line[3 * x + 2], line[3 * x + 1], line[3 * x]))
            elif bpp == 32:
                row += bytes((line[4 * x + 2], line[4 * x + 1], line[4 * x]))
            else:
                raise ValueError("BMP de %d bits no admitido" % bpp)
        rows.append(bytes(row))
    return w, h, b"".join(rows)


def read_image(path):
    head = open(path, "rb").read(8)
    if head[:2] == b"BM":
        return bmp_read(path)
    if head == b"\x89PNG\r\n\x1a\n":
        return png_read(path)
    raise ValueError("%s: solo PNG y BMP (guarda la imagen en uno de esos formatos)" % path)


def resize(w, h, rgb, nw, nh):
    if (w, h) == (nw, nh):
        return rgb
    out = bytearray()
    for y in range(nh):
        fy = (y + 0.5) * h / nh - 0.5
        y0 = max(0, min(h - 1, int(fy // 1)))
        y1 = min(h - 1, y0 + 1)
        wy = min(1.0, max(0.0, fy - y0))
        for x in range(nw):
            fx = (x + 0.5) * w / nw - 0.5
            x0 = max(0, min(w - 1, int(fx // 1)))
            x1 = min(w - 1, x0 + 1)
            wx = min(1.0, max(0.0, fx - x0))
            for c in range(3):
                a = rgb[(y0 * w + x0) * 3 + c] * (1 - wx) + rgb[(y0 * w + x1) * 3 + c] * wx
                b = rgb[(y1 * w + x0) * 3 + c] * (1 - wx) + rgb[(y1 * w + x1) * 3 + c] * wx
                out.append(int(a * (1 - wy) + b * wy + 0.5))
    return bytes(out)


def quantize(rgb, limit=256):
    """RGB (n*3 bytes) -> (paleta de 256 colores, indices). Corte por mediana; exacto si hay <= limit."""
    counts = {}
    for i in range(0, len(rgb), 3):
        k = (rgb[i], rgb[i + 1], rgb[i + 2])
        counts[k] = counts.get(k, 0) + 1
    if len(counts) <= limit:
        pal = list(counts)
    else:
        def stats(items):
            best_ch, best_range = 0, -1
            for ch in range(3):
                lo = min(c[0][ch] for c in items)
                hi = max(c[0][ch] for c in items)
                if hi - lo > best_range:
                    best_ch, best_range = ch, hi - lo
            return best_range * sum(c[1] for c in items) ** 0.5, best_ch

        boxes = [(stats(list(counts.items()))) + (list(counts.items()),)]
        while len(boxes) < limit:
            boxes.sort(key=lambda b_: b_[0])
            sc, ch, items = boxes.pop()
            if len(items) < 2:
                boxes.append((-1, ch, items))
                break
            items = sorted(items, key=lambda c: c[0][ch])
            half, acc, cut = sum(c[1] for c in items) / 2.0, 0, 1
            for j, c in enumerate(items):
                acc += c[1]
                if acc >= half:
                    cut = min(max(j + 1, 1), len(items) - 1)
                    break
            for part in (items[:cut], items[cut:]):
                boxes.append(stats(part) + (part,))
        pal = []
        for _, _, items in boxes:
            tot = sum(c[1] for c in items)
            pal.append(tuple(int(sum(c[0][k] * c[1] for c in items) / tot + 0.5) for k in range(3)))
    exact = {c: n for n, c in enumerate(pal)}
    cache, idx = {}, bytearray()
    for i in range(0, len(rgb), 3):
        k = (rgb[i], rgb[i + 1], rgb[i + 2])
        j = exact.get(k)
        if j is None:
            j = cache.get(k)
            if j is None:
                j = min(range(len(pal)), key=lambda n: (pal[n][0] - k[0]) ** 2
                        + (pal[n][1] - k[1]) ** 2 + (pal[n][2] - k[2]) ** 2)
                cache[k] = j
        idx.append(j)
    pal += [(0, 0, 0)] * (256 - len(pal))
    return pal, bytes(idx)


def swizzle(lin, w=256, h=256):
    out = bytearray(w * h)
    i = 0
    for by in range(0, h, 8):
        for bx in range(0, w, 16):
            for y in range(8):
                o = (by + y) * w + bx
                out[i:i + 16] = lin[o:o + 16]
                i += 16
    return bytes(out)


def unswizzle(swz, w=256, h=256):
    out = bytearray(w * h)
    i = 0
    for by in range(0, h, 8):
        for bx in range(0, w, 16):
            for y in range(8):
                o = (by + y) * w + bx
                out[o:o + 16] = swz[i:i + 16]
                i += 16
    return bytes(out)


def tex_to_rgb(dec):
    if len(dec) != TEX_DEC:
        raise ValueError("textura de %d bytes (se esperaban %d)" % (len(dec), TEX_DEC))
    pal = [dec[0x40 + 4 * i:0x43 + 4 * i] for i in range(256)]
    return b"".join(pal[b] for b in unswizzle(dec[0x440:]))


def rgb_to_tex(rgb):
    pal, idx = quantize(rgb)
    out = bytearray(TEX_HEADER)
    for r, g, b in pal:
        out += bytes((r, g, b, 255))
    out += swizzle(idx)
    if len(out) != TEX_DEC:
        raise ValueError("textura de %d bytes (se esperaban %d)" % (len(out), TEX_DEC))
    return bytes(out)


# ---------------------------------------------------------------- comandos
def cmd_list(a):
    afs = Afs(a.iso)
    print("# balon  modelo(entrada,bytes)  textura(entrada,bytes)  descomprimido")
    for n, (m, t) in enumerate(ball_entries()):
        try:
            dm = len(unwrap(afs.read(m)))
            dt = len(unwrap(afs.read(t)))
            print("%6d  %5d %8d          %5d %8d       %5d/%d" % (n, m, afs.table[m][1], t, afs.table[t][1], dm, dt))
        except ValueError as ex:
            print("%6d  %5d %8d          %5d %8d       (%s)" % (n, m, afs.table[m][1], t, afs.table[t][1], ex))
    afs.close()
    print("%d balones (0-18: modelo 2b/textura 2b+1; 38 no es balon; 39-48: modelo impar)" % len(ball_entries()))


def cmd_export(a):
    pairs = ball_entries()
    if not 0 <= a.ball < len(pairs):
        sys.exit("el balon va de 0 a %d" % (len(pairs) - 1))
    m, t = pairs[a.ball]
    afs = Afs(a.iso)
    model = afs.read(m)
    tex = unwrap(afs.read(t))
    afs.close()
    os.makedirs(a.dir, exist_ok=True)
    png = os.path.join(a.dir, "balon%d.png" % a.ball)
    mdl = os.path.join(a.dir, "balon%d_modelo.bin" % a.ball)
    png_write(png, 256, 256, tex_to_rgb(tex))
    with open(mdl, "wb") as o:
        o.write(model)
    print("balon %d: entradas %d (modelo) y %d (textura) -> %s y %s" % (a.ball, m, t, png, mdl))


def safe_stem(name):
    s = re.sub(r"[^A-Za-z0-9_.-]+", "_", name).strip("._")
    return s or "balon"


def map_line_add(map_path, name, model, tex):
    line = '"%s","%s","%s"' % (name, model, tex)
    head = ('# Balones del port (Kitserver 6, docs/45)\n'
            '# "Nombre","modelo","textura"  -  modelo: @N (el del balon N del juego) o un .bin de balls/mdl/\n'
            '#                               textura: .bin de esta carpeta (tools/balls/pes6_balls.py build)\n'
            '# La primera linea es la que se aplica a todos los balones del juego.\n')
    old = open(map_path, encoding="utf-8", errors="replace").read() if os.path.exists(map_path) else head
    for l in old.splitlines():
        s = l.strip()
        if s.startswith('"%s",' % name):
            return False
    if old and not old.endswith("\n"):
        old += "\n"
    if not os.path.exists(map_path):
        old = head
    with open(map_path, "w", encoding="utf-8", newline="\n") as o:
        o.write(old + line + "\n")
    return True


def write_texture(png, out_bin, stored=False, quiet=False):
    w, h, rgb = read_image(png)
    if (w, h) != (256, 256):
        if not quiet:
            print("aviso: %s es de %dx%d; se ajusta a 256x256" % (os.path.basename(png), w, h))
        rgb = resize(w, h, rgb, 256, 256)
    tex = wrap(rgb_to_tex(rgb), stored=stored)
    if len(tex) > TEX_MAX_ORIG:
        print("aviso: la textura pesa %d bytes y la mayor del juego %d; si el juego se cuelga, simplifica la "
              "imagen (menos colores comprimen mejor)" % (len(tex), TEX_MAX_ORIG))
    with open(out_bin, "wb") as o:
        o.write(tex)
    return len(tex)


def cmd_make(a):
    balls = os.path.join(a.root, "balls")
    os.makedirs(os.path.join(balls, "mdl"), exist_ok=True)
    if a.model:
        data = open(a.model, "rb").read()
        try:                                    # acepta la entrada del AFS tal cual (con contenedor)
            unwrap(data)
        except (ValueError, zlib.error):
            data = wrap(data)                   # o el modelo descomprimido: se envuelve
            print("aviso: %s no era una entrada del AFS; se ha envuelto (zlib)" % a.model)
        model = os.path.basename(a.model)
        with open(os.path.join(balls, "mdl", model), "wb") as o:
            o.write(data)
        if len(data) > MDL_MAX_ORIG:
            print("aviso: el modelo pesa %d bytes y el mayor del juego %d" % (len(data), MDL_MAX_ORIG))
    elif a.game_model is not None:
        if not 0 <= a.game_model < len(ball_entries()):
            sys.exit("--game-model va de 0 a 23")
        model = "@%d" % a.game_model
    else:
        model = "@0"
    stem = re.sub(r"\.(png|bmp)$", "", a.file or safe_stem(a.name).lower(), flags=re.I)
    tex = stem + ".png"
    dst = os.path.join(balls, tex)
    if not (a.png.lower().endswith(".png") and os.path.abspath(a.png) == os.path.abspath(dst)):
        w, h, rgb = read_image(a.png)           # la textura del mapa es siempre PNG (el port lo convierte)
        if (w, h) != (256, 256):
            print("aviso: %s es de %dx%d; la previa se ajusta a 256x256" % (os.path.basename(a.png), w, h))
        png_write(dst, w, h, rgb)
    added = map_line_add(os.path.join(balls, "map.txt"), a.name, model, tex)
    print("textura %s" % dst)
    print("modelo  %s" % (model if model.startswith("@") else os.path.join(balls, "mdl", model)))
    print("map.txt %s" % ("linea anadida" if added else "ya habia un balon con ese nombre; no se toco"))
    if a.iso:
        make_preview(a.root, a.name, model, tex, a.iso, a.side, a.frames, None)
    else:
        print("previa  falta: python3 tools/balls/pes6_balls.py build --root %s --iso <ISO>" % a.root)


IMG_EXT = (".png", ".bmp")


def map_lines(root):
    """Las lineas del mapa: (nombre, modelo, textura)."""
    mp = os.path.join(root, "balls", "map.txt")
    out = []
    if not os.path.exists(mp):
        sys.exit("no existe %s" % mp)
    for line in open(mp, encoding="utf-8", errors="replace"):
        line = line.split("#", 1)[0]
        f = re.findall(r'"([^"]*)"', line)
        if len(f) >= 3:
            out.append((f[0], f[1], f[2].replace("\\", "/")))
    return out


def make_preview(root, name, model, tex, iso, side, frames, sheet):
    """La previa de un balon del mapa: <textura>.pv con los fotogramas girando."""
    if np is None:
        sys.exit("la previa necesita numpy (pkg install python-numpy)")
    m = _model_bytes(root, model, iso)
    rgb = _texture_rgb(root, tex, iso)
    tris = model_triangles(m)
    if not tris:
        sys.exit("%s: el modelo no tiene triangulos" % model)
    tex_px = np.frombuffer(rgb, dtype=np.uint8).reshape(256, 256, 3).astype(np.float32)
    fr = [_render_frame(tris, tex_px, side, 2.0 * math.pi * i / frames) for i in range(frames)]
    out = os.path.splitext(os.path.join(root, "balls", tex))[0] + ".pv"
    write_pv(out, fr, side)
    print("%-32s -> %s (%d fotogramas de %d, %d bytes)" % (name[:32], os.path.relpath(out, root), frames, side,
                                                         os.path.getsize(out)))
    if sheet:
        cols = min(len(fr), 8)
        rows = (len(fr) + cols - 1) // cols
        buf = bytearray(cols * side * rows * side * 3)
        for i, f in enumerate(fr):
            ox, oy = (i % cols) * side, (i // cols) * side
            for y in range(side):
                dst = (oy + y) * cols * side * 3 + ox * 3
                buf[dst:dst + side * 3] = bytes(b for p in f[y] for b in p[:3])
        png_write(sheet, cols * side, rows * side, bytes(buf))
        print("hoja de fotogramas -> %s" % sheet)
    return out


def cmd_build(a):
    """Genera la previa (.pv) de cada linea del mapa; se rehace si la textura es mas nueva."""
    done = skipped = 0
    for name, model, tex in map_lines(a.root):
        src = os.path.join(a.root, "balls", tex)
        if not os.path.exists(src):
            print("aviso: \"%s\": no existe %s" % (name, src))
            continue
        out = os.path.splitext(src)[0] + ".pv"
        if model.startswith("@") and not a.iso:
            print("aviso: \"%s\": el modelo es %s y falta --iso" % (name, model))
            continue
        if not a.force and os.path.exists(out) and os.path.getmtime(out) >= os.path.getmtime(src):
            skipped += 1
            continue
        make_preview(a.root, name, model, tex, a.iso, a.side, a.frames, None)
        done += 1
    print("%d previas hechas, %d al dia" % (done, skipped))


def cmd_check(a):
    data = open(a.bin, "rb").read()
    dec = unwrap(data)
    if len(dec) != TEX_DEC:
        sys.exit("%s: textura de %d bytes (se esperaban %d)" % (a.bin, len(dec), TEX_DEC))
    if dec[:4] != b"\x94\x72\x85\x29":
        sys.exit("%s: la textura no empieza por 94 72 85 29" % a.bin)
    stored = data[CONTAINER:CONTAINER + 2] == b"\x78\x01" and data[CONTAINER + 2] == 0
    print("%s: %d bytes, textura 256x256 de 8 bits correcta, zlib %s, relleno hasta sector %s"
          % (a.bin, len(data), "sin comprimir" if stored else "comprimido",
             "si" if len(data) % NO_PADDING == 0 else "NO"))
    if a.png:
        png_write(a.png, 256, 256, tex_to_rgb(dec))
        print("guardado en", a.png)


# ---------------------------------------------------------------- previa (el balon girando)
PV_MAGIC = b"PBA1"
PV_HEADER = 12
PV_TURN_MS = 4000          # una vuelta cada 4 s (ball_spin del plugin)


def _ps2_models():
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "ps2"))
    import pes6_models
    return pes6_models


def model_triangles(model):
    """Triangulos (a, b, c) del modelo de balon: sus PRIM de tipo 4 son tiras de triangulos."""
    pm = _ps2_models()
    out = []
    for ch in pm.parse_chunks(model):
        for t, st in ch["strips"]:
            if t == 4:
                for i in range(len(st) - 2):
                    a, b, c = st[i], st[i + 1], st[i + 2]
                    if i & 1:
                        a, b = b, a
                    out.append((a, b, c))
            elif t == 5:
                for i in range(1, len(st) - 1):
                    out.append((st[0], st[i], st[i + 1]))
            elif t == 7:
                for i in range(0, len(st) - 2, 3):
                    out.append((st[i], st[i + 1], st[i + 2]))
    return out


def _render_frame(tris, tex, side, angle, tilt=math.radians(18.0), ss=2):
    """Un fotograma RGBA de lado `side`: z-buffer, luz fija, supersampling ss x ss."""
    W = side * ss
    ca, sa = math.cos(angle), math.sin(angle)
    ct, st_ = math.cos(tilt), math.sin(tilt)

    def rot(p):
        x, y, z = p
        x, z = ca * x + sa * z, -sa * x + ca * z          # giro sobre el eje propio (Y)
        y, z = ct * y - st_ * z, st_ * y + ct * z         # inclinado hacia el observador
        return x, y, z

    col = np.zeros((W, W, 3), np.float32)
    dep = np.full((W, W), -1e9, np.float32)
    k, cx, cy = W / 210.0, W / 2.0, W / 2.0
    light = np.array([0.35, 0.55, 0.75])
    light /= np.linalg.norm(light)
    S = 32768.0
    for a, b, c in tris:
        P = [rot(tuple(v["p"][i] * S for i in range(3))) for v in (a, b, c)]
        N = [rot(v.get("n") or (0.0, 0.0, 1.0)) for v in (a, b, c)]
        UV = [((v["t"][0] - 1.0) * 8.0, (v["t"][1] - 1.0) * 8.0) for v in (a, b, c)]
        X = [cx + p[0] * k for p in P]
        Y = [cy - p[1] * k for p in P]
        x0 = max(0, int(min(X)))
        x1 = min(W - 1, int(max(X)) + 1)
        y0 = max(0, int(min(Y)))
        y1 = min(W - 1, int(max(Y)) + 1)
        if x1 < x0 or y1 < y0:
            continue
        den = (Y[1] - Y[2]) * (X[0] - X[2]) + (X[2] - X[1]) * (Y[0] - Y[2])
        if abs(den) < 1e-9:
            continue
        ys, xs = np.mgrid[y0:y1 + 1, x0:x1 + 1]
        w0 = ((Y[1] - Y[2]) * (xs - X[2]) + (X[2] - X[1]) * (ys - Y[2])) / den
        w1 = ((Y[2] - Y[0]) * (xs - X[2]) + (X[0] - X[2]) * (ys - Y[2])) / den
        w2 = 1.0 - w0 - w1
        m = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
        if not m.any():
            continue
        z = w0 * P[0][2] + w1 * P[1][2] + w2 * P[2][2]
        sub = dep[y0:y1 + 1, x0:x1 + 1]
        upd = m & (z > sub)
        if not upd.any():
            continue
        u = (w0 * UV[0][0] + w1 * UV[1][0] + w2 * UV[2][0]) % 1.0
        v = (w0 * UV[0][1] + w1 * UV[1][1] + w2 * UV[2][1]) % 1.0
        nx = w0 * N[0][0] + w1 * N[1][0] + w2 * N[2][0]
        ny = w0 * N[0][1] + w1 * N[1][1] + w2 * N[2][1]
        nz = w0 * N[0][2] + w1 * N[1][2] + w2 * N[2][2]
        lam = np.clip((nx * light[0] + ny * light[1] + nz * light[2])
                      / (np.sqrt(nx * nx + ny * ny + nz * nz) + 1e-9), 0.0, 1.0)
        shade = (0.30 + 0.78 * lam)[..., None]
        tx = np.clip((u * 256).astype(np.int32), 0, 255)
        ty = np.clip((v * 256).astype(np.int32), 0, 255)
        rgb = tex[ty, tx] * shade
        csub = col[y0:y1 + 1, x0:x1 + 1]
        csub[upd] = np.clip(rgb, 0, 255)[upd]
        col[y0:y1 + 1, x0:x1 + 1] = csub
        sub[upd] = z[upd]
        dep[y0:y1 + 1, x0:x1 + 1] = sub
    # 2x2 -> 1: color medio de las muestras cubiertas y alfa por cobertura
    cover = (dep > -1e8).astype(np.float32).reshape(side, ss, side, ss).sum(axis=(1, 3))
    acc = col.reshape(side, ss, side, ss, 3).sum(axis=(1, 3))
    out = np.zeros((side, side, 4), np.uint8)
    safe = np.maximum(cover, 1.0)[..., None]
    out[:, :, :3] = np.clip(acc / safe, 0, 255).astype(np.uint8)
    out[:, :, 3] = np.clip(cover * (255.0 / (ss * ss)), 0, 255).astype(np.uint8)
    return out


def write_pv(path, frames, side):
    with open(path, "wb") as f:
        f.write(PV_MAGIC + struct.pack("<HHHH", side, len(frames), PV_TURN_MS, 0))
        for fr in frames:
            f.write(fr.tobytes())


def read_pv(path):
    """(lado, fotogramas) de una previa, para comprobarla."""
    d = open(path, "rb").read()
    if d[:4] != PV_MAGIC:
        raise ValueError("%s no es una previa (falta PBA1)" % path)
    side, n, turn, _ = struct.unpack_from("<HHHH", d, 4)
    need = PV_HEADER + side * side * 4 * n
    if len(d) != need:
        raise ValueError("%s: %d bytes, se esperaban %d" % (path, len(d), need))
    return side, n


def _map_first(root):
    """La primera linea del mapa: (nombre, modelo, textura)."""
    mp = os.path.join(root, "balls", "map.txt")
    for line in open(mp, encoding="utf-8", errors="replace"):
        line = line.split("#", 1)[0]
        f = re.findall(r'"([^"]*)"', line)
        if len(f) >= 3:
            return f[0], f[1], f[2].replace("\\", "/")
    raise ValueError("%s no tiene ninguna linea usable" % mp)


def _model_bytes(root, model, iso):
    """Modelo descomprimido: de balls/mdl/ o, con @N, del balon N del juego."""
    if model.startswith("@"):
        if not iso:
            raise ValueError("el modelo es %s: hace falta --iso para leerlo del juego" % model)
        n = int(model[1:])
        if not 0 <= n < len(ball_entries()):
            raise ValueError("modelo %s: usa @0 a @23" % model)
        afs = Afs(iso)
        raw = afs.read(game_model_entry(n))
        afs.close()
        return unwrap(raw)
    path = os.path.join(root, "balls", "mdl", model.replace("\\", "/"))
    raw = open(path, "rb").read()
    try:
        return unwrap(raw)
    except (ValueError, zlib.error):
        return raw


def _texture_rgb(root, tex, iso):
    path = os.path.join(root, "balls", tex.replace("\\", "/"))
    if not os.path.exists(path):
        raise ValueError("no existe la textura %s" % path)
    if os.path.splitext(path)[1].lower() in IMG_EXT:
        return read_image(path)[2]
    return tex_to_rgb(unwrap(open(path, "rb").read()))


def cmd_preview(a):
    if a.ball is not None:
        if not a.iso:
            sys.exit("--ball necesita --iso")
        m, t = ball_entries()[a.ball]
        afs = Afs(a.iso)
        model = unwrap(afs.read(m))
        tex = tex_to_rgb(unwrap(afs.read(t)))
        afs.close()
        out = a.out or "balon%d.pv" % a.ball
        name = "balon %d" % a.ball
        if np is None:
            sys.exit("la previa necesita numpy (pkg install python-numpy)")
        tris = model_triangles(model)
        px = np.frombuffer(tex, dtype=np.uint8).reshape(256, 256, 3).astype(np.float32)
        fr = [_render_frame(tris, px, a.side, 2.0 * math.pi * i / a.frames) for i in range(a.frames)]
        write_pv(out, fr, a.side)
        print('"%s": %d triangulos, previa %dx%d de %d fotogramas -> %s (%d bytes)'
              % (name, len(tris), a.side, a.side, a.frames, out, os.path.getsize(out)))
        return
    if not a.root:
        sys.exit("preview necesita --root (o --ball N --iso ISO)")
    name, model, tex = map_lines(a.root)[0]
    make_preview(a.root, name, model, tex, a.iso, a.side, a.frames, a.sheet)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    p = sp.add_parser("list"); p.add_argument("iso"); p.set_defaults(fn=cmd_list)
    p = sp.add_parser("export")
    p.add_argument("iso"); p.add_argument("ball", type=int); p.add_argument("dir"); p.set_defaults(fn=cmd_export)
    p = sp.add_parser("make")
    p.add_argument("--name", required=True); p.add_argument("--png", required=True)
    p.add_argument("--model", help="modelo .bin (entrada del AFS o descomprimido) -> balls/mdl/")
    p.add_argument("--game-model", type=int, help="usar el modelo del balon N del juego (@N)")
    p.add_argument("--root", required=True, help="carpeta de mods (la que tiene balls/)")
    p.add_argument("--file", help="nombre del PNG de la textura (por defecto, el del nombre)")
    p.add_argument("--iso", help="ISO del juego: genera tambien la previa (.pv)")
    p.add_argument("--side", type=int, default=96)
    p.add_argument("--frames", type=int, default=32)
    p.add_argument("--stored", action="store_true", help="textura sin comprimir (66 KB)")
    p.set_defaults(fn=cmd_make)
    p = sp.add_parser("build")
    p.add_argument("--root", required=True)
    p.add_argument("--iso", help="ISO del juego (para los modelos @N)")
    p.add_argument("--force", action="store_true", help="rehace la previa aunque este al dia")
    p.add_argument("--side", type=int, default=96)
    p.add_argument("--frames", type=int, default=32)
    p.set_defaults(fn=cmd_build)
    p = sp.add_parser("check"); p.add_argument("bin"); p.add_argument("--png")
    p.set_defaults(fn=cmd_check)
    p = sp.add_parser("preview")
    p.add_argument("--root", help="carpeta de mods (la primera linea de balls/map.txt)")
    p.add_argument("--iso", help="ISO del juego (para el modelo @N)")
    p.add_argument("--ball", type=int, help="previa del balon N del juego, sin mapa")
    p.add_argument("--side", type=int, default=96)
    p.add_argument("--frames", type=int, default=32)
    p.add_argument("--out")
    p.add_argument("--sheet", help="PNG con todos los fotogramas, para mirarlos")
    p.set_defaults(fn=cmd_preview)
    a = ap.parse_args()
    try:
        a.fn(a)
    except (ValueError, OSError, zlib.error) as e:
        sys.exit("error: %s" % e)


if __name__ == "__main__":
    main()
