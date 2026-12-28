#!/usr/bin/env python3
"""make_fixture.py — crea un P6M y un P6PAK de prueba para render_test (sin datos del juego).

Genera un cubo texturizado con una textura de cuadros de 8x8 (RGBA8 embebida en el P6M),
en formato P6M v1 y empaquetado en un P6PAK v1 con una entrada type=2 MESH. Sirve para
probar la cadena P6M/P6PAK -> motor Vulkan en CI sin usar assets de PC ni del juego.

Uso: make_fixture.py --p6m out.p6m --p6pak out.p6pak [--skinned out_skin.p6m]
                      [--morph out_morph.p6m] [--blend out_blend.p6m] [--anim out_anim.p6m]
                      [--head out_head.p6m]
"""
import argparse
import os
import struct
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools", "p6m"))
import p6m_lib  # noqa: E402


def checker(w=8, h=8, alpha=255):
    px = bytearray()
    for y in range(h):
        for x in range(w):
            if (x + y) & 1:
                px += bytes((235, 180, 40, alpha))
            else:
                px += bytes((40, 90, 180, alpha))
    return bytes(px), w, h


def cube_mesh():
    # Seis caras con normales y UVs propias; el motor dibuja sin culling.
    faces = [
        ((0, 0, 1), (-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)),
        ((0, 0, -1), (1, -1, -1), (-1, -1, -1), (-1, 1, -1), (1, 1, -1)),
        ((1, 0, 0), (1, -1, 1), (1, -1, -1), (1, 1, -1), (1, 1, 1)),
        ((-1, 0, 0), (-1, -1, -1), (-1, -1, 1), (-1, 1, 1), (-1, 1, -1)),
        ((0, 1, 0), (-1, 1, 1), (1, 1, 1), (1, 1, -1), (-1, 1, -1)),
        ((0, -1, 0), (-1, -1, -1), (1, -1, -1), (1, -1, 1), (-1, -1, 1)),
    ]
    uv = ((0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0))
    verts, idx = [], []
    for n, p0, p1, p2, p3 in faces:
        b = len(verts)
        for p, t in zip((p0, p1, p2, p3), uv):
            verts.append((tuple(float(x) * 0.8 for x in p), tuple(float(x) for x in n), t,
                          (255, 255, 255, 255), (0, 0, 0, 0), (0, 0, 0, 0)))
        idx += [b, b + 1, b + 2, b, b + 2, b + 3]
    return verts, idx


def build_model(skinned=False, blend=False):
    rgba, w, h = checker(alpha=128 if blend else 255)
    verts, idx = cube_mesh()
    if skinned:
        verts = [(p, n, uv, col, (0, 0, 0, 0), (128, 0, 0, 0)) for p, n, uv, col, _j, _w in verts]
    mat = p6m_lib.mat_default(name="checker", tex=0, atest=0)
    if blend:
        mat.update(blend=1, blend_a=2, blend_b=3, blend_eq=0)
    model = {
        "vertices": verts,
        "indices": idx,
        "sections": [p6m_lib.section_default(mat=0, first_index=0, index_count=len(idx))],
        "materials": [mat],
        "textures": [{"w": w, "h": h, "rgba": rgba}],
    }
    if skinned:
        model["bones"] = [{
            "parent": 0xFFFFFFFF, "name": "root",
            "t": (0.0, 0.0, 0.0), "r": (0.0, 0.0, 0.0, 1.0), "s": (1.0, 1.0, 1.0),
            "inv_bind": (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1),
        }]
    return model


def with_morph(model):
    nv = len(model["vertices"])
    dv = []
    for _ in range(nv):
        dv += [0.0, 0.0, 0.35]          # desplaza la malla en Z; la imagen debe cambiar
    model = dict(model)
    model["morphs"] = [{
        "name": "shift_z", "count": nv, "flags": p6m_lib.MORPH_POS, "weight": 0.0,
        "vidx": list(range(nv)), "dv": dv, "dnv": None, "duv": None,
    }]
    return model




def _add_box(verts, idx, c, h):
    """Caja axis-aligned (centro c, semiejes h) con UV 0..1 y normales hacia fuera."""
    cx, cy, cz = c
    hx, hy, hz = h
    corners = [
        (cx - hx, cy - hy, cz - hz), (cx + hx, cy - hy, cz - hz),
        (cx + hx, cy + hy, cz - hz), (cx - hx, cy + hy, cz - hz),
        (cx - hx, cy - hy, cz + hz), (cx + hx, cy - hy, cz + hz),
        (cx + hx, cy + hy, cz + hz), (cx - hx, cy + hy, cz + hz),
    ]
    faces = [
        ((0, 0, -1), 0, 1, 2, 3),
        ((0, 0, 1), 5, 4, 7, 6),
        ((-1, 0, 0), 4, 0, 3, 7),
        ((1, 0, 0), 1, 5, 6, 2),
        ((0, 1, 0), 3, 2, 6, 7),
        ((0, -1, 0), 4, 5, 1, 0),
    ]
    uv = ((0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0))
    for n, a, b, d, e in faces:
        base = len(verts)
        for k, t in zip((a, b, d, e), uv):
            verts.append((corners[k], n, t, (255, 255, 255, 255), (0, 0, 0, 0), (0, 0, 0, 0)))
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]


def build_head():
    """Cabeza P6M empaquetada (cara, pelo, boca, ojos, eyeline, pestanas) con morphs gesture_*."""
    verts, idx, mats, secs, texs = [], [], [], [], []
    pieces = [
        # nombre, color RGBA, atest_ref, cajas (centro, semiejes)
        ("cara", (222, 172, 132, 255), 128, [((0, 0, 0), (220, 300, 180))]),
        ("pelo", (70, 45, 35, 255), 64, [((0, 385, 0), (240, 85, 200)), ((0, 120, 200), (240, 260, 25))]),
        ("boca", (175, 45, 55, 255), 128, [((0, -190, -205), (95, 35, 20))]),
        ("ojos", (230, 235, 245, 255), 128, [((110, 80, -210), (50, 35, 18)), ((-110, 80, 210), (50, 35, 18))]),
        ("eyeline", (35, 28, 25, 255), 128, [((0, 135, -230), (175, 10, 12))]),
        ("pestanas", (25, 20, 18, 255), 32, [((0, 158, -238), (175, 9, 10))]),
    ]
    for name, rgba, aref, boxes in pieces:
        ti = len(texs)
        w = h = 8
        if name == "ojos":                    # textura con patron: la mirada (UV) cambia pixeles
            px = bytearray()
            for y in range(h):
                for x in range(w):
                    px += bytes((235, 245, 255, 255) if (x + y) & 1 else (40, 90, 200, 255))
            tdata = bytes(px)
        else:
            tdata = bytes(rgba) * (w * h)
        texs.append({"w": w, "h": h, "rgba": tdata})
        mi = len(mats)
        m = p6m_lib.mat_default(name=name, tex=ti, atest=1, atest_func=7, atest_ref=aref, atest_mask=255)
        mats.append(m)
        first = len(idx)
        for c, hh in boxes:
            _add_box(verts, idx, c, hh)
        secs.append(p6m_lib.section_default(node=0x9000 + mi, cat=0, mat=mi,
                                            first_index=first, index_count=len(idx) - first))
    # Un morph visible: sube la mitad superior de la cabeza (todos los gestos usan gesture_0).
    sel = [i for i, v in enumerate(verts) if v[0][1] > 50.0]
    dv = []
    for _ in sel:
        dv += [0.0, 220.0, 0.0]
    morphs = [{"name": "gesture_0", "count": len(sel), "flags": p6m_lib.MORPH_POS, "weight": 0.0,
               "vidx": sel, "dv": dv, "dnv": None, "duv": None}]
    return {"vertices": verts, "indices": idx, "sections": secs, "materials": mats,
            "textures": texs, "morphs": morphs, "part": [0, 0, 0], "profile": p6m_lib.PROFILE_FULL}


def pack_p6pak(blob, entry_id=0x02000200):
    # P6PAK v1: cabecera 16 B + indice 32 B + payload alineado a 16 B (empieza en 48).
    hdr = b"P6PK" + struct.pack("<III", 1, 1, 0)
    off = 16 + 32
    crc = zlib.crc32(blob) & 0xFFFFFFFF
    entry = struct.pack("<8I", entry_id, 2, 0, off, len(blob), crc, 1, 0)
    return hdr + entry + blob


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--p6m", help="archivo P6M de salida")
    ap.add_argument("--p6pak", help="archivo P6PAK de salida")
    ap.add_argument("--skinned", help="P6M de salida con un hueso y pesos (prueba de skinning)")
    ap.add_argument("--morph", help="P6M de salida con un morph de prueba")
    ap.add_argument("--blend", help="P6M de salida con material alfa y blending")
    ap.add_argument("--anim", help="P6M skinned de salida con una animacion de traslacion")
    ap.add_argument("--head", help="P6M de cabeza empaquetada (cara/pelo/boca/ojos/eyeline/pestanas + morphs)")
    a = ap.parse_args()
    if not a.p6m and not a.p6pak and not a.skinned and not a.morph and not a.blend and not a.anim and not a.head:
        ap.error("indica --p6m, --p6pak, --skinned, --morph, --blend, --anim y/o --head")
    blob = p6m_lib.pack_p6m(build_model(False))
    if a.p6m:
        open(a.p6m, "wb").write(blob)
        print("P6M:  %s (%d bytes)" % (a.p6m, len(blob)))
    if a.p6pak:
        pk = pack_p6pak(blob)
        open(a.p6pak, "wb").write(pk)
        print("P6PAK: %s (%d bytes, entrada 0x02000200)" % (a.p6pak, len(pk)))
    if a.skinned:
        sb = p6m_lib.pack_p6m(build_model(True))
        open(a.skinned, "wb").write(sb)
        print("P6M skinned: %s (%d bytes)" % (a.skinned, len(sb)))
    if a.morph:
        mb = p6m_lib.pack_p6m(with_morph(build_model(False)))
        open(a.morph, "wb").write(mb)
        print("P6M morph: %s (%d bytes)" % (a.morph, len(mb)))
    if a.blend:
        bb = p6m_lib.pack_p6m(build_model(False, True))
        open(a.blend, "wb").write(bb)
        print("P6M blend: %s (%d bytes)" % (a.blend, len(bb)))
    if a.head:
        hb = p6m_lib.pack_p6m(build_head())
        open(a.head, "wb").write(hb)
        print("P6M cabeza: %s (%d bytes)" % (a.head, len(hb)))
    if a.anim:
        am = build_model(True)
        am["anims"] = [{
            "name": "move_x", "duration": 1.0, "fps": 30.0,
            "channels": [{
                "bone": 0, "path": 0, "nkeys": 2,
                "times": [0.0, 1.0],
                "vals": [0.0, 0.0, 0.0, 0.0, 0.6, 0.0, 0.0, 0.0],
            }],
        }]
        ab = p6m_lib.pack_p6m(am)
        open(a.anim, "wb").write(ab)
        print("P6M anim: %s (%d bytes)" % (a.anim, len(ab)))


if __name__ == "__main__":
    main()
