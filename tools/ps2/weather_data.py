#!/usr/bin/env python3
"""Genera runtime/common/weather_ps2_data.h a partir de los datos originales de PES 6 PS2.

Uso:
  python3 tools/ps2/weather_data.py --out runtime/common/weather_ps2_data.h \
      [--afs 0_text.afs] [--gs Nieve.gs.zst|Nieve.gs] [--ovl game.ovl] [--state eeMemory.bin]

Salidas: texels de 0x26f2 (32x32) y 0x2b01 (64x32, esquina superior izquierda), sus paletas
(la de 0x26f2 es la CLUT 0x3cec del GS dump; la de 0x2b01, la del recurso), la esquina superior 128x8
para la nieve (UV 0.9375..1, 0..0.0625), la tabla de seno
de game.ovl 0xcb16c0 y la tabla de duraciones de animacion de SLES (base+0x2fd8).
"""
import argparse, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p6_import as pi
import gsdump_inspect as gs


def find_tex(src, entry, ident):
    models, texs = pi.entry_tree(src.entry(entry))
    for t in texs:
        if struct.unpack_from('<I', t, 0xc)[0] == ident:
            return t
    raise SystemExit('textura %#x no esta en la entrada %d' % (ident, entry))


def texels4(t, w, h):
    raw = t[0x80:0x80 + w * h // 2]
    out = []
    for i in range(w * h):
        b = raw[i >> 1]
        out.append((b >> 4) & 15 if (i & 1) else b & 15)
    return out


def pack4(vals):
    out = bytearray()
    for i in range(0, len(vals), 2):
        a = vals[i] & 15
        b = vals[i + 1] & 15 if i + 1 < len(vals) else 0
        out.append(a | (b << 4))
    return out


def arr(name, typ, vals, per=16, fmt='%d'):
    lines = ['static const %s %s[%d] = {' % (typ, name, len(vals))]
    for i in range(0, len(vals), per):
        lines.append('    ' + ', '.join(fmt % v for v in vals[i:i + per]) + ',')
    lines.append('};')
    return '\n'.join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    home = os.path.expanduser('~')
    ap.add_argument('--afs', default=os.path.join(home, 'pes6data/ps2_0_text.afs'))
    ap.add_argument('--gs', default='/data/data/com.termux/files/usr/tmp/opencode/gs_nieve/'
                    'Pro Evolution Soccer 6_SLES-54362_20261218193201.gs.zst')
    ap.add_argument('--ovl', default='/data/data/com.termux/files/usr/tmp/opencode/spain_ovl/game.ovl')
    ap.add_argument('--state', default='/data/data/com.termux/files/usr/tmp/opencode/ps2states/lluvia/eeMemory.bin')
    ap.add_argument('--out', default='runtime/common/weather_ps2_data.h')
    a = ap.parse_args()

    src = pi.Ps2Source(a.afs)
    t26 = find_tex(src, 5445, 0x26f2)
    t2b = find_tex(src, 6940, 0x2b01)
    idx26 = texels4(t26, 32, 32)
    full2b = texels4(t2b, 128, 128)
    idx2b = [full2b[y * 128 + x] for y in range(32) for x in range(64)]
    top8 = [full2b[y * 128 + x] for y in range(8) for x in range(128)]

    # CLUT de 0x26f2 en el draw de vaho (GS dump de nieve, CBP 0x3cec).
    d = gs.load_dump(a.gs); hdr = gs.read_header(d, a.gs)
    vram = gs.vram_snapshot(d, hdr)
    pal26 = []
    for i in range(16):
        r, g, b, al = gs._clut_rgba(vram, 0x3cec, i, 4)
        pal26.append((r, g, b, min(255, al * 2)))
    # 0x2b01, tira superior 128x8 (esquinas de nieve: u 0.9375..1, v 0..0.0625).
    # paleta propia de 0x2b01 (4 bits, 16 entradas en 0x40..0x80; alfa 7 bits -> *2).
    pal2b = []
    for i in range(16):
        r, g, b, al = t2b[0x40 + 4 * i:0x44 + 4 * i]
        pal2b.append((r, g, b, min(255, al * 2)))

    o = open(a.ovl, 'rb').read()
    trig = list(struct.unpack_from('<512h', o, 0xcb16c0 - 0x930000))
    m = open(a.state, 'rb').read()
    base = struct.unpack_from('<I', m, 0x3e74cc)[0]
    frames = [struct.unpack_from('<I', m, base + 0x2fd8 + k * 4)[0] & 0xffff for k in range(1555)]
    # Exclusión de vaho por motion id: 0x2b82b0 mira el registro DAT+0x178c+id*4 y
    # excluye si es nulo o (byte[+0xD]>>1) está entre 3 y 23 (sin incluir 24).
    excl = []
    for k in range(1555):
        rec = struct.unpack_from('<I', m, base + 0x178c + k * 4)[0]
        bad = rec == 0
        if not bad and rec + 0xd < len(m):
            cat = m[rec + 0xd] >> 1
            bad = 2 < cat < 0x18
        excl.append(1 if bad else 0)
    excl_bits = bytearray((1555 + 7) // 8)
    for k, v in enumerate(excl):
        if v:
            excl_bits[k >> 3] |= 1 << (k & 7)

    with open(a.out, 'w') as f:
        f.write('/* Generado por tools/ps2/weather_data.py -- no editar a mano.\n'
                ' * Datos PS2 de PES 6 (SLES_543.62 / game.ovl / 0_text.afs / GS dump de nieve). */\n'
                '#ifndef WEATHER_PS2_DATA_H\n#define WEATHER_PS2_DATA_H\n#include <stdint.h>\n\n')
        f.write('/* Textura 0x26f2 (32x32 PSMT4) en la CLUT 0x3cec del GS de nieve. */\n')
        f.write(arr('WX_TEX_26F2_IDX', 'uint8_t', pack4(idx26), 24, '0x%02x') + '\n')
        f.write('static const uint32_t WX_TEX_26F2_PAL[16] = {\n')
        f.write('    ' + ', '.join('0x%08xu' % (r | g << 8 | b << 16 | al << 24) for r, g, b, al in pal26) + ',\n};\n\n')
        f.write('/* Textura 0x2b01, esquina 64x32 que usan las salpicaduras (UV 0..0.5,0..0.25). */\n')
        f.write(arr('WX_TEX_2B01_IDX', 'uint8_t', pack4(idx2b), 24, '0x%02x') + '\n')
        f.write('/* Textura 0x2b01, tira superior 128x8 que usa la nieve (UV 0.9375..1, 0..0.0625). */\n')
        f.write(arr('WX_TEX_2B01_TOP8_IDX', 'uint8_t', pack4(top8), 24, '0x%02x') + '\n')
        f.write('static const uint32_t WX_TEX_2B01_PAL[16] = {\n')
        f.write('    ' + ', '.join('0x%08xu' % (r | g << 8 | b << 16 | al << 24) for r, g, b, al in pal2b) + ',\n};\n\n')
        f.write('/* game.ovl 0xcb16c0: tabla de -4096*sin(2*pi*i/512). */\n')
        f.write(arr('WX_TRIG', 'int16_t', trig, 16) + '\n\n')
        f.write('/* SLES *(0x3e74cc)+0x2fd8: fin de animacion por motion id cuando pb[2]==0. */\n')
        f.write(arr('WX_MOTION_FRAMES', 'uint16_t', frames, 20) + '\n')
        f.write('/* Bit 1 por motion id: 0x2b82b0 no crea vaho para ese motion. */\n')
        f.write(arr('WX_MOTION_NO_BREATH', 'uint8_t', list(excl_bits), 24, '0x%02x') + '\n')
        f.write('\n#endif\n')
    print('escrito %s: 0x26f2 %d texels, 0x2b01 %d, trig %d, motions %d' %
          (a.out, len(idx26), len(idx2b), len(trig), len(frames)))


if __name__ == '__main__':
    main()
