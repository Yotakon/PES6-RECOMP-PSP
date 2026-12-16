#!/usr/bin/env python3
"""Verifica que un P6PAK/P6M2 de estadio coincide con el VIF PS2 original y que sus
texturas estan completas (o justifica las ausentes en el disco PS2).

Uso:
  p6_verify.py verify PACK.p6pak FUENTE(AFS/ISO) --stadium N [--slot 8|all]

Por cada slot comprueba:
  - CRC/estructura P6PAK (todas las entradas);
  - mismo numero de triangulos y multiconjunto identico por triangulo de
    (textura, posicion, normal, UV) redondeados, y mismo bounding box;
  - texturas referenciadas presentes en el pack; si falta alguna, distingue
    FAIL (existe en el grupo/bancos PS2 y el pack no la trae) de WARNING
    (el ID no existe en el disco PS2; p. ej. 0x4266/0x4267 dinamicas o los
    60 IDs ausentes documentados en docs/62).
Devuelve 0 si no hay FAIL, 1 si hay diferencias.
"""
import argparse
import collections
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p6_import as imp  # noqa: E402
import p6_export as ex  # noqa: E402

SLOTS_ALL = [8, 11, 0, 1, 2, 3, 4, 5, 6, 7, 9, 10]


def check_pack_crc(path):
    d = open(path, "rb").read()
    if len(d) < 16 or d[:4] != b"P6PK":
        return False, "no es P6PAK"
    ver, n, _ = struct.unpack_from("<3I", d, 4)
    bad = 0
    for i in range(n):
        ident, typ, flags, off, size, crc, v, res = struct.unpack_from("<8I", d, 16 + 32 * i)
        if off + size > len(d) or (zlib.crc32(d[off:off + size]) & 0xFFFFFFFF) != crc:
            bad += 1
    return bad == 0, "%d entradas, %d CRC malos" % (n, bad)


def tri_counter(scene, full_attr=False):
    c = collections.Counter()
    verts = scene["verts"]
    for g in scene["groups"]:
        tex = g["tex"]
        for f in g["faces"]:
            if full_attr:
                key = tuple(sorted((
                    tuple(round(x, 2) for x in verts[i][:3]),
                    tuple(round(x, 3) for x in verts[i][3:6]),
                    tuple(round(x, 4) for x in verts[i][6:8]),
                ) for i in f))
            else:
                key = tuple(sorted(tuple(round(x, 2) for x in verts[i][:3]) for i in f))
            c[(tex, key)] += 1
    return c


def scene_stats(scene):
    ntri = sum(len(g["faces"]) for g in scene["groups"])
    texs = set()
    used = set()
    for g in scene["groups"]:
        if g["faces"]:
            texs.add(g["tex"])
            for f in g["faces"]:
                used.update(f)
    if not used:
        return ntri, texs, None
    xs = [scene["verts"][i][0] for i in used]
    ys = [scene["verts"][i][1] for i in used]
    zs = [scene["verts"][i][2] for i in used]
    return ntri, texs, (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs))


def verify_slot(pack, source, stadium, slot, src_local_tex, src_shared_tex):
    pack_scene = ex.load_pack_scene(pack, stadium, [slot], skip_sky=True, load_textures=False)
    ref_scene = ex.load_ps2_scene(source, stadium, [slot], skip_sky=True, load_textures=False)
    p_nt, p_tex, p_bbox = scene_stats(pack_scene)
    r_nt, r_tex, r_bbox = scene_stats(ref_scene)
    if r_nt == 0 and p_nt == 0:
        return dict(slot=slot, ok=True, skipped=True, errors=[], warnings=[],
                    ref_tris=0, pack_tris=0)
    errors, warnings = [], []
    if p_nt != r_nt:
        errors.append("triangulos: PS2=%d pack=%d" % (r_nt, p_nt))
    else:
        cp = tri_counter(pack_scene, False)
        cr = tri_counter(ref_scene, False)
        if cp != cr:
            errors.append("geometria/textura por triangulo difiere (PS2=%d claves, pack=%d)"
                          % (len(cr), len(cp)))
        ap = tri_counter(pack_scene, True)
        ar = tri_counter(ref_scene, True)
        if ap != ar:
            errors.append("posicion/normal/UV por triangulo difieren")
    if r_bbox is not None and p_bbox is not None:
        if any(abs(a - b) > 1e-3 for a, b in zip(r_bbox, p_bbox)):
            errors.append("bbox: PS2=%s pack=%s" % (r_bbox, p_bbox))
    # texturas del pack
    entries = ex.read_p6pak(pack)
    pack_tex = {ident & 0xFFFFFF for ident, (typ, _) in entries.items() if typ == ex.TYPE_TEX}
    missing = sorted(t for t in r_tex if t not in pack_tex)
    present_missing = [t for t in missing if t in src_local_tex or t in src_shared_tex]
    absent_ps2 = [t for t in missing if t not in src_local_tex and t not in src_shared_tex]
    if present_missing:
        errors.append("texturas existentes en PS2 omitidas del pack: %s"
                      % ", ".join("%04x" % t for t in present_missing))
    if absent_ps2:
        warnings.append("texturas referenciadas ausentes tambien en el disco PS2: %d (%s)" % (
            len(absent_ps2), ", ".join("%04x" % t for t in absent_ps2[:8]) +
            (" ..." if len(absent_ps2) > 8 else "")))
    # grupos que no se pueden dibujar en el runtime por falta de textura
    pack_missing_refs = sorted(t for t in r_tex if t not in pack_tex)
    return dict(slot=slot, ok=not errors, skipped=False, errors=errors, warnings=warnings,
                ref_tris=r_nt, pack_tris=p_nt, ref_tex=len(r_tex), pack_tex=len(pack_tex & r_tex),
                missing=pack_missing_refs)


def cmd_verify(a):
    okcrc, msg = check_pack_crc(a.pack)
    print("P6PAK: %s (%s)" % (a.pack, msg))
    if not okcrc:
        print("RESULTADO: FAIL")
        return 1
    stadium = a.stadium
    src = imp.Ps2Source(a.source)
    base = imp.PS2_GROUP[stadium * 6]
    local = set()
    for j in range(base, base + 11):
        if 0 <= j < src.n:
            local.update(imp.textures_from_package(src.entry(j)))
    shared = imp.shared_textures(src)
    src.close()
    slots = SLOTS_ALL if str(a.slot).lower() == "all" else [int(a.slot)]
    nfail = 0
    nwarn = 0
    for slot in slots:
        r = verify_slot(a.pack, a.source, stadium, slot, local, shared)
        if r.get("skipped"):
            print(" slot %2d: (vacio en PS2 y en el pack)" % slot)
            continue
        st = "OK" if r["ok"] else "FAIL"
        print(" slot %2d: %s  tris PS2=%d pack=%d  tex usadas=%d/%d en pack" % (
            slot, st, r["ref_tris"], r["pack_tris"], r["pack_tex"], r["ref_tex"]))
        for e in r["errors"]:
            print("   ERROR: %s" % e)
        for w in r["warnings"]:
            print("   WARN:  %s" % w)
        if not r["ok"]:
            nfail += 1
        if r["warnings"]:
            nwarn += 1
    if nfail:
        print("RESULTADO: FAIL (%d slots con errores)" % nfail)
    elif nwarn:
        print("RESULTADO: PASS con WARNING (geometria/UV/normal/textura identicos; faltan texturas ausentes del disco PS2)")
    else:
        print("RESULTADO: PASS")
    return 1 if nfail else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("verify")
    s.add_argument("pack")
    s.add_argument("source")
    s.add_argument("--stadium", type=int, required=True)
    s.add_argument("--slot", default="all", help="8, 11, 0..10, o all")
    s.set_defaults(fn=cmd_verify)
    a = ap.parse_args()
    sys.exit(a.fn(a))


if __name__ == "__main__":
    main()
