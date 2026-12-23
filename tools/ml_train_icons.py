#!/usr/bin/env python3
"""PES6PORT — own 16x16 gold icons for the Master League training categories (docs/50).

The 12 categories follow PS2 masterleague.ovl table 0xB7D4E0 (0 Descanso, 1 Disparo,
2 Regate, 3 Pase, 4 Defensa, 5 Tiro libre, 6 Cabezazo, 7 Estabilidad, 8 Velocidad,
9 Resistencia, 10 Portero, 11 Trabajo en equipo).  The bitmaps live in
runtime/common/ml_train_icons.h and are drawn by ml_drawer.c with overlay rectangles.

    tools/ml_train_icons.py --write       regenerate runtime/common/ml_train_icons.h
    tools/ml_train_icons.py --check       fail if the checked-in header differs
    tools/ml_train_icons.py --preview P   render the 12 icons as a PNG sheet (needs PIL)
    tools/ml_train_icons.py --ascii       print the bitmaps to stdout
"""
import argparse
import os
import sys

S = 16
ICON_NAMES = [
    "Descanso", "Disparo", "Regate", "Pase", "Defensa", "Tiro libre",
    "Cabezazo", "Estabilidad", "Velocidad", "Resistencia", "Portero", "Trabajo en equipo",
]
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEADER = os.path.join(ROOT, "runtime", "common", "ml_train_icons.h")


def shapes():
    """Each icon is a list of (op, mask-function) combined with OR (or 'not' for erasing)."""
    import numpy as np
    xs = (np.arange(S * 4) + 0.5) / 4.0
    ys = (np.arange(S * 4) + 0.5) / 4.0
    X, Y = np.meshgrid(xs, ys)

    def disc(cx, cy, r):
        return (X - cx) ** 2 + (Y - cy) ** 2 <= r * r

    def ring(cx, cy, r, t):
        return np.abs(np.hypot(X - cx, Y - cy) - r) <= t / 2.0

    def seg(pts, w):
        m = np.zeros_like(X, dtype=bool)
        for (ax, ay), (bx, by) in zip(pts, pts[1:]):
            dx, dy = bx - ax, by - ay
            L = dx * dx + dy * dy
            t = np.clip(((X - ax) * dx + (Y - ay) * dy) / L, 0.0, 1.0) if L else 0.0
            m |= np.hypot(X - (ax + dx * t), Y - (ay + dy * t)) <= w / 2.0
        return m

    def poly(pts):
        inside = np.zeros_like(X, dtype=bool)
        for (x1, y1), (x2, y2) in zip(pts, pts[1:] + pts[:1]):
            cond = ((y1 > Y) != (y2 > Y)) & (X < (x2 - x1) * (Y - y1) / (y2 - y1 + 1e-12) + x1)
            inside ^= cond
        return inside

    def out(parts):
        m = np.zeros_like(X, dtype=bool)
        for p in parts:
            m |= p
        # 4x4 coverage per pixel, threshold keeps a readable 16px gold glyph
        cov = m.reshape(S, 4, S, 4).mean(axis=(1, 3))
        return ["".join("#" if cov[y, x] > 0.40 else "." for x in range(S)) for y in range(S)]

    return {
        0: out([disc(8, 8, 6.5) & ~disc(11, 7, 5.5),
                seg([(11, 3), (14, 3), (11, 6), (14, 6)], 1.2)]),
        1: out([ring(10, 8, 4.2, 1.6),
                seg([(10, 5), (12, 8), (10, 11), (8, 9), (10, 5)], 1.1),
                seg([(2, 6), (5, 6)], 1.3), seg([(1, 9), (4, 9)], 1.3),
                seg([(2, 12), (5, 12)], 1.3)]),
        2: out([seg([(2, 13), (5, 10), (4, 7), (7, 4), (9, 7), (7, 10)], 1.3),
                disc(5.5, 11.5, 1.2), ring(11.5, 11, 3.2, 1.4)]),
        3: out([ring(4, 12, 2.6, 1.3), ring(12, 4, 2.6, 1.3),
                seg([(5.8, 10.2), (10.2, 5.8)], 1.4),
                seg([(8, 5), (10.5, 5), (10.5, 7.5)], 1.2)]),
        4: out([seg([(8, 1.5), (13.5, 4), (13.5, 8.5), (11.5, 12.5), (8, 15),
                     (4.5, 12.5), (2.5, 8.5), (2.5, 4), (8, 1.5)], 1.4),
                seg([(5, 8), (7.2, 10.3), (11.5, 5.5)], 1.8)]),
        5: out([seg([(2.5, 13.5), (13.5, 13.5)], 1.3),
                seg([(3, 13), (3, 9.5), (6, 9.5), (6, 13)], 1.2),
                seg([(6, 13), (6, 9.5), (9, 9.5), (9, 13)], 1.2),
                seg([(9, 13), (9, 9.5), (12, 9.5), (12, 13)], 1.2),
                seg([(2, 8.5), (3.5, 4.5), (6.5, 2.5), (9.5, 2.5), (12.5, 4.5), (14, 7.5)], 1.3),
                disc(13.5, 8.5, 2.0)]),
        6: out([ring(7.5, 10.5, 3.0, 1.4), seg([(7.5, 13.5), (7.5, 15)], 1.3),
                seg([(3, 14), (5, 12)], 1.1), seg([(12, 14), (10, 12)], 1.1),
                ring(11.5, 3.8, 2.5, 1.3), seg([(8, 5), (9.5, 5)], 1.0)]),
        7: out([seg([(8, 2), (8, 14)], 1.3), seg([(4.5, 14.5), (11.5, 14.5)], 1.4),
                seg([(2, 5), (14, 5)], 1.3),
                seg([(2, 5), (1, 10), (5, 10), (2, 5)], 1.1),
                seg([(14, 5), (11, 10), (15, 10), (14, 5)], 1.1)]),
        8: out([poly([(9.5, 1), (4, 8.5), (8, 8.5), (6, 15), (13, 7), (9, 7)]),
                seg([(1.5, 4), (3.5, 4)], 1.1), seg([(1, 8), (3, 8)], 1.1),
                seg([(1.5, 12), (3.5, 12)], 1.1)]),
        9: out([seg([(1.5, 4.5), (12.5, 4.5), (12.5, 11.5), (1.5, 11.5), (1.5, 4.5)], 1.4),
                seg([(13.5, 7), (14.5, 7), (14.5, 9), (13.5, 9)], 1.5),
                seg([(4, 6.5), (4, 9.5)], 1.8), seg([(7, 6.5), (7, 9.5)], 1.8),
                seg([(10, 6.5), (10, 9.5)], 1.8)]),
        10: out([seg([(3, 14), (2, 8), (4, 4), (6, 5), (7, 2), (9, 3), (10, 2),
                      (12, 4), (12, 9), (10, 12), (8, 14), (3, 14)], 1.2),
                 disc(12.5, 12, 2.0), seg([(5, 8), (6, 11)], 1.0), seg([(8, 8), (9, 11)], 1.0)]),
        11: out([ring(8, 4, 2.6, 1.3), ring(3.5, 12, 2.6, 1.3), ring(12.5, 12, 2.6, 1.3),
                 seg([(6.2, 6.2), (4.8, 9.4)], 1.1), seg([(9.8, 6.2), (11.2, 9.4)], 1.1),
                 seg([(6, 12), (10, 12)], 1.1)]),
    }


def bitmaps():
    s = shapes()
    return [s[i] for i in range(len(ICON_NAMES))]


def header_text():
    bm = bitmaps()
    lines = [
        "/* PES6PORT — own 16x16 gold icons for the 12 Master League training categories",
        " * (PS2 masterleague.ovl 0xB7D4E0 order; docs/50). Generated by tools/ml_train_icons.py. */",
        "#ifndef PES6_ML_TRAIN_ICONS_H",
        "#define PES6_ML_TRAIN_ICONS_H",
        "",
        "#define ML_TRAIN_ICON_SIZE 16",
        "#define ML_TRAIN_ICON_COUNT 12",
        "",
        "static const char *const ML_TRAIN_ICON[ML_TRAIN_ICON_COUNT][ML_TRAIN_ICON_SIZE] = {",
    ]
    for i, rows in enumerate(bm):
        lines.append("    { /* %d %s */" % (i, ICON_NAMES[i]))
        for j, row in enumerate(rows):
            assert len(row) == S and set(row) <= set(".#"), (i, j, row)
            lines.append('        "%s"%s' % (row, "," if j + 1 < S else ""))
        lines.append("    }%s" % ("," if i + 1 < len(bm) else ""))
    lines += ["};", "", "#endif", ""]
    return "\n".join(lines)


def render_preview(path, scale=12):
    try:
        from PIL import Image, ImageDraw
    except Exception as e:
        sys.exit("preview needs PIL: %s" % e)
    bm = bitmaps()
    pad = 10
    cell = S * scale
    w = len(bm) * (cell + pad) + pad
    h = cell + 42
    im = Image.new("RGB", (w, h), (14, 13, 10))
    d = ImageDraw.Draw(im)
    gold = (250, 230, 40)
    for i, rows in enumerate(bm):
        x0 = pad + i * (cell + pad)
        y0 = 10
        for y, row in enumerate(rows):
            for x, ch in enumerate(row):
                if ch == "#":
                    d.rectangle([x0 + x * scale, y0 + y * scale,
                                 x0 + (x + 1) * scale - 1, y0 + (y + 1) * scale - 1], fill=gold)
        d.text((x0, y0 + cell + 8), "%d %s" % (i, ICON_NAMES[i]), fill=(235, 225, 190))
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    im.save(path)
    print("preview %s (%dx%d)" % (path, w, h))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--write", action="store_true", help="regenerate runtime/common/ml_train_icons.h")
    g.add_argument("--check", action="store_true", help="verify the checked-in header matches the shapes")
    g.add_argument("--ascii", action="store_true", help="print the 12 bitmaps")
    g.add_argument("--preview", metavar="PNG", help="render the icon sheet to a PNG")
    args = ap.parse_args()
    if args.write:
        open(HEADER, "w").write(header_text())
        print("wrote", HEADER)
    elif args.check:
        want = header_text()
        got = open(HEADER).read() if os.path.exists(HEADER) else ""
        if got != want:
            sys.exit("ml_train_icons.h is out of date; run tools/ml_train_icons.py --write")
        print("ml_train_icons.h: OK")
    elif args.ascii:
        for i, rows in enumerate(bitmaps()):
            print("--- %d %s" % (i, ICON_NAMES[i]))
            print("\n".join(rows))
    elif args.preview:
        render_preview(args.preview)


if __name__ == "__main__":
    main()
