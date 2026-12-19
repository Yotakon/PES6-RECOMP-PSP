#!/usr/bin/env python3
"""Verifica que los modelos P6M de estadio coinciden con el VIF PS2 original y que sus
texturas embebidas estan completas (o justifica las ausentes en el disco PS2).

Uso:
  p6_verify.py verify SALIDA_DIR|MODELO.p6m FUENTE(AFS/ISO) --stadium N [--variant V] [--slot 8|all]

SALIDA_DIR es el directorio creado por p6_import.py stadiums (contiene
stadium_XX_slotNN.p6m o stadium_XX_vV_slotNN.p6m); tambien acepta un unico .p6m.
--variant elige la variante PS2 (0 dia despejado, 1 dia lluvia, 2 dia nieve, 3..5 noche).
Por cada slot comprueba:
  - estructura P6M y CRC32 (p6m_lib);
  - mismo numero de triangulos y multiconjunto identico por triangulo de
    (material/textura, posicion, normal, UV) redondeados, y mismo bounding box;
  - materiales referenciados: textura embebida si existe en el disco PS2; FAIL si
    existe en el grupo/bancos PS2 y no se embebio, WARNING si el ID tampoco existe
    en PS2 (p. ej. dinamicas o ausentes documentadas en docs/62).
Devuelve 0 si no hay FAIL, 1 si hay diferencias.
"""
import argparse
import collections
import os
import sys

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as L  # noqa: E402
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p6_export as ex  # noqa: E402
import p6_import as imp  # noqa: E402

SLOTS_ALL = [8, 11, 0, 1, 2, 3, 4, 5, 6, 7, 9, 10]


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
    mats = set()
    used = set()
    for g in scene["groups"]:
        if g["faces"]:
            mats.add(g["tex"])
            for f in g["faces"]:
                used.update(f)
    if not used:
        return ntri, mats, None
    xs = [scene["verts"][i][0] for i in used]
    ys = [scene["verts"][i][1] for i in used]
    zs = [scene["verts"][i][2] for i in used]
    return ntri, mats, (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs))


def model_path_for(out, stadium, variant, slot, multi):
    if os.path.isdir(out):
        return os.path.join(out, imp.stadium_filename(stadium, variant, slot))
    return out if not multi else None


def verify_slot(out, source, stadium, slot, src_local_tex, src_shared_tex, single_file, variant=0,
                resolve_public=None):
    path = model_path_for(out, stadium, variant, slot, not single_file)
    if not path or not os.path.exists(path):
        return None
    model = L.read_p6m_file(path)
    # El modelo 0 de cielo (0x2718) va incluido en la malla principal desde las variantes 0/1/2.
    pack_scene = ex.load_p6m_scene(path, skip_sky=False, load_textures=False)
    ref_scene = ex.load_ps2_scene(source, stadium, [slot], skip_sky=False,
                                  load_textures=False, variant=variant)
    p_nt, p_mats, p_bbox = scene_stats(pack_scene)
    r_nt, r_mats, r_bbox = scene_stats(ref_scene)
    if r_nt == 0 and p_nt == 0:
        return dict(slot=slot, ok=True, skipped=True, errors=[], warnings=[], ref_tris=0, pack_tris=0)
    errors, warnings = [], []
    if p_nt != r_nt:
        errors.append("triangulos: PS2=%d P6M=%d" % (r_nt, p_nt))
    else:
        cp = tri_counter(pack_scene, False)
        cr = tri_counter(ref_scene, False)
        if cp != cr:
            errors.append("geometria/textura por triangulo difiere (PS2=%d claves, P6M=%d)" % (len(cr), len(cp)))
        ap = tri_counter(pack_scene, True)
        ar = tri_counter(ref_scene, True)
        if ap != ar:
            errors.append("posicion/normal/UV por triangulo difieren")
    if r_bbox is not None and p_bbox is not None:
        if any(abs(a - b) > 1e-3 for a, b in zip(r_bbox, p_bbox)):
            errors.append("bbox: PS2=%s P6M=%s" % (r_bbox, p_bbox))
    # texturas referenciadas por secciones -> material -> bloque TEX
    ref_tex = set()
    embedded_tex = set()
    absent = set()
    mats = model["materials"]
    texs = model["textures"]
    for sec in model["sections"]:
        mat = mats[sec["mat"]] if sec["mat"] < len(mats) else None
        if mat is None:
            continue
        tid = ex.material_tex_id(mat) & 0x00FFFFFF
        ref_tex.add(tid)
        has_tex = 0 <= mat["tex"] < len(texs)
        in_ps2 = tid in src_local_tex or tid in src_shared_tex
        resolved = None
        if not in_ps2 and resolve_public is not None:
            resolved, _tag = resolve_public(tid, sec.get("node", 0))
        if in_ps2 or resolved is not None:
            if has_tex:
                embedded_tex.add(tid)
            else:
                errors.append("textura %04x existe en PS2 y falta en P6M" % tid)
        elif not has_tex:
            absent.add(tid)
        # 0x2752 (pantalla dinamica) lleva TEX provisional en el P6M; no es un fallo.
    # Los ids dinamicos con TEX provisional (0x2752) siguen avisando como antes.
    dynamic = {t for t in ref_tex if t not in src_local_tex and t not in src_shared_tex and
               t not in embedded_tex and (resolve_public is None or resolve_public(t, 0)[0] is None)}
    absent_ps2 = sorted(dynamic | absent)
    if absent_ps2:
        warnings.append("texturas referenciadas ausentes tambien en PS2: %d (%s)" % (
            len(absent_ps2), ", ".join("%04x" % t for t in absent_ps2[:8]) +
            (" ..." if len(absent_ps2) > 8 else "")))
    return dict(slot=slot, ok=not errors, skipped=False, errors=errors, warnings=warnings,
                ref_tris=r_nt, pack_tris=p_nt, ref_tex=len(ref_tex),
                pack_tex=len(embedded_tex))


def cmd_verify(a):
    src = imp.Ps2Source(a.source)
    variant = getattr(a, "variant", 0)
    if variant < 0 or variant >= len(imp.VARIANT_NAMES):
        sys.exit("p6_verify: variante %d fuera de rango (0..%d)" % (variant, len(imp.VARIANT_NAMES) - 1))
    base = imp.PS2_GROUP[a.stadium * 6 + variant]
    local = {}
    for j in range(base, base + 11):
        if 0 <= j < src.n:
            local.update(imp.textures_from_package(src.entry(j)))
    slots = SLOTS_ALL if str(a.slot).lower() == "all" else [int(a.slot)]
    single = os.path.isfile(a.output)
    shared = imp.shared_textures(src, stadium=a.stadium)
    resolve_public = imp.public_textures(src, {}, {})
    # src sigue abierto: resolve_public lee los bancos compartidos al resolver ids publicos.
    nfail = 0
    nwarn = 0
    nok = 0
    for slot in slots:
        r = verify_slot(a.output, a.source, a.stadium, slot, local, shared, single, variant,
                        resolve_public=resolve_public)
        if r is None:
            print(" slot %2d: (sin .p6m en la salida)" % slot)
            continue
        if r.get("skipped"):
            print(" slot %2d: (vacio en PS2 y en P6M)" % slot)
            nok += 1
            continue
        st = "OK" if r["ok"] else "FAIL"
        print(" slot %2d: %s  tris PS2=%d P6M=%d  tex usadas=%d/%d embebidas" % (
            slot, st, r["ref_tris"], r["pack_tris"], r["pack_tex"], r["ref_tex"]))
        for e in r["errors"]:
            print("   ERROR: %s" % e)
        for w in r["warnings"]:
            print("   WARN:  %s" % w)
        if r["ok"]:
            nok += 1
        else:
            nfail += 1
        if r["warnings"]:
            nwarn += 1
    src.close()
    if nfail:
        print("RESULTADO: FAIL (%d slots con errores)" % nfail)
    elif nwarn:
        print("RESULTADO: PASS con WARNING (geometria/UV/normal/textura identicos; faltan texturas ausentes del disco PS2)")
    elif nok:
        print("RESULTADO: PASS")
    else:
        print("RESULTADO: FAIL (ningun modelo P6M encontrado en %s)" % a.output)
        return 1
    return 1 if nfail else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("verify")
    s.add_argument("output", help="directorio con stadium_XX_slotNN.p6m o un unico .p6m")
    s.add_argument("source", help="0_text.afs de PS2 o ISO PS2")
    s.add_argument("--stadium", type=int, required=True)
    s.add_argument("--variant", type=int, default=0,
                   help="variante PS2 (0 dia despejado, 1 dia lluvia, 2 dia nieve, 3..5 noche)")
    s.add_argument("--slot", default="all", help="8, 11, 0..10, o all")
    s.set_defaults(fn=cmd_verify)
    a = ap.parse_args()
    sys.exit(a.fn(a))


if __name__ == "__main__":
    main()
