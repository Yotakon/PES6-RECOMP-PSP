#!/usr/bin/env python3
"""Exporta un modelo P6M (o un estadio PS2 convertido al vuelo a P6M) a OBJ o GLB/glTF.

Uso:
  p6_export.py p6m MODELO.p6m SALIDA.{obj|glb} [--y-up] [--no-textures] [--runtime]
  p6_export.py ps2 FUENTE(AFS/ISO) SALIDA.{obj|glb} --stadium N [--variant V]
               [--slot 8|all|8,11,9,10] [--y-up] [--no-textures] [--no-sky] [--runtime]

El formato de salida se deduce de la extension (.glb = glTF 2.0 binario, .obj = OBJ + MTL + PNG).
Los datos P6M se exportan tal cual (sin transformar) por defecto; --y-up invierte Y y el orden
de caras para visores glTF/P6M. El comando `ps2` reconstruye primero los modelos P6M en memoria
con p6_import (mismo camino que la conversion a .p6m).
"""
import argparse
import json
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as L  # noqa: E402
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p6_import as imp  # noqa: E402


def png_bytes(rgba, w, h):
    """RGBA bytes -> PNG 8-bit RGBA (stdlib)."""
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgba[y * w * 4:(y + 1) * w * 4]

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))


def slot_list(slot):
    if isinstance(slot, list):
        return slot
    if isinstance(slot, str):
        if slot.lower() == "all":
            return [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]
        return [int(x) for x in slot.replace(" ", "").split(",") if x]
    return [int(slot)]


def flip_scene_y(scene):
    """Pasa de coordenadas de juego (Y negativa hacia arriba) a Y arriba de glTF/P6M."""
    scene["verts"] = [(v[0], -v[1], v[2], v[3], -v[4], v[5], v[6], v[7]) for v in scene["verts"]]
    for g in scene["groups"]:
        g["faces"] = [(a, c, b) for a, b, c in g["faces"]]


def material_tex_id(mat):
    """Recupera el id PS2 de textura del nombre convencional `tex_<id>` (MATL no guarda ID)."""
    if not mat:
        return 0
    name = mat.get("name", "")
    if name.startswith("tex_"):
        try:
            return int(name[4:], 16)
        except ValueError:
            pass
    return int(mat.get("tex_id", 0))


def scene_from_model(scene, model, name, skip_sky=False, load_textures=True, runtime=False):
    """Anade un modelo P6M (dict de p6m_lib) a la escena de exportacion."""
    base = len(scene["verts"])
    for v in model["vertices"]:
        p, n, uv = v[0], v[1], v[2]
        scene["verts"].append((p[0], p[1], p[2], n[0], n[1], n[2], uv[0], uv[1]))
    mats, texs = model["materials"], model["textures"]
    indices = model["indices"]
    groups = {}
    for sec in model["sections"]:
        mi = sec["mat"]
        mat = mats[mi] if mi < len(mats) else None
        tid = material_tex_id(mat) & 0x00FFFFFF
        if skip_sky and tid == 0x2718:
            continue
        if runtime and (sec["flags"] & 1):
            continue
        if runtime and (mat is None or mat["tex"] < 0 or mat["tex"] >= len(texs)):
            continue
        key = mi
        if key not in groups:
            groups[key] = {"name": "%s_%s" % (name, mat["name"] if mat else key), "tex": key, "faces": []}
        g = groups[key]
        first, count = sec["first_index"], sec["index_count"]
        for k in range(count // 3):
            off = first + 3 * k
            if off + 3 > len(indices):
                break
            g["faces"].append(tuple(base + indices[off + q] for q in range(3)))
    groups = {k: g for k, g in groups.items() if g["faces"]}
    if groups:
        scene["groups"].extend(groups.values())
        if load_textures:
            for mi, mat in enumerate(mats):
                ti = mat["tex"]
                if mi in groups and 0 <= ti < len(texs):
                    t = texs[ti]
                    scene["textures"][mi] = (t["w"], t["h"], t["rgba"])
        scene["parts"].append((name, groups))


def load_p6m_scene(path, skip_sky=False, load_textures=True, runtime=False):
    model = L.read_p6m_file(path)
    scene = {"verts": [], "groups": [], "textures": {}, "parts": []}
    scene_from_model(scene, model, os.path.basename(path), skip_sky, load_textures, runtime)
    return scene


def load_ps2_scene(source, stadium, slots, skip_sky=False, load_textures=True, runtime=False,
                   variant=0):
    src = imp.Ps2Source(source)
    base = imp.PS2_GROUP[stadium * 6 + variant]
    want = set(slots)
    raw_main = src.entry(base + 8)
    texs = imp.textures_from_package(raw_main)
    raw9 = src.entry(base + 9)
    texs.update(imp.textures_from_package(raw9))
    geoms = []
    if 8 in want:
        m8 = imp.models_from_package(raw_main)
        s8 = imp.package_occupied_slots(raw_main)
        if len(s8) != len(m8):
            s8 = list(range(len(m8)))
        g = imp.geom_from_models(m8, 8, skip_sky=skip_sky, model_slots=s8)
        if g:
            geoms.append((8, g))
    if 11 in want:
        g = imp.geom_from_models(imp.models_from_package(raw9), 11, skip_sky=skip_sky,
                                 slot_for_chunk=imp.public_slot_for_bbox)
        if g:
            geoms.append((11, g))
    for slot in range(8):
        if slot not in want:
            continue
        pub = imp.models_from_public(src.entry(base + slot))
        g = imp.geom_from_models(pub, slot, skip_sky=skip_sky,
                                 model_slots=imp.public_model_slots(slot, len(pub))) if pub else None
        if g:
            geoms.append((slot, g))
    if 9 in want or 10 in want:
        val = imp.models_from_adboards(src.entry(base + 10))
        for i, mod in enumerate(val[:2]):
            slot = 9 + i
            if slot not in want:
                continue
            g = imp.geom_from_models([mod], slot, skip_sky=skip_sky,
                                     model_slots=[21 if slot == 9 else 7])
            if g:
                geoms.append((slot, g))
    refs = {sec["tex_id"] & 0x00FFFFFF for _, g in geoms for sec in g["sections"]}
    if refs - set(texs):
        texs.update(imp.shared_textures(src, stadium=stadium))
    resolve_public = imp.public_textures(src, {}, {})
    scene = {"verts": [], "groups": [], "textures": {}, "parts": []}
    for slot, geom in geoms:
        model = imp.model_from_geom(geom, slot, {t: texs[t] for t in refs if t in texs},
                                    source="%s stadium=%02d slot=%02d" % (source, stadium, slot),
                                    tex_resolver=resolve_public)
        scene_from_model(scene, model, "slot%02d" % slot, skip_sky, load_textures, runtime)
    src.close()
    return scene


def prune_scene(scene):
    """Elimina vertices no referenciados y reindexa (para que visores encuadren por la forma real)."""
    used = set()
    for g in scene["groups"]:
        for f in g["faces"]:
            used.update(f)
    if not used:
        return
    order = sorted(used)
    remap = {old: new for new, old in enumerate(order)}
    scene["verts"] = [scene["verts"][i] for i in order]
    for g in scene["groups"]:
        g["faces"] = [tuple(remap[q] for q in f) for f in g["faces"]]


def write_glb(path, scene, name="stadium"):
    binbuf = bytearray()

    def add_view(data, target=None):
        while len(binbuf) % 4:
            binbuf.append(0)
        off = len(binbuf)
        binbuf.extend(data)
        bv = {"buffer": 0, "byteOffset": off, "byteLength": len(data)}
        if target is not None:
            bv["target"] = target
        views.append(bv)
        return len(views) - 1

    views = []
    accessors = []
    n = len(scene["verts"])
    if not n or not scene["groups"]:
        raise ValueError("escena vacia")
    pos = b"".join(struct.pack("<3f", *v[:3]) for v in scene["verts"])
    nrm = b"".join(struct.pack("<3f", *v[3:6]) for v in scene["verts"])
    uv = b"".join(struct.pack("<2f", *v[6:8]) for v in scene["verts"])
    pos_acc = len(accessors); accessors.append({"bufferView": add_view(pos, 34962), "componentType": 5126, "count": n, "type": "VEC3",
        "min": [min(v[0] for v in scene["verts"]), min(v[1] for v in scene["verts"]), min(v[2] for v in scene["verts"])],
        "max": [max(v[0] for v in scene["verts"]), max(v[1] for v in scene["verts"]), max(v[2] for v in scene["verts"])]})
    nrm_acc = len(accessors); accessors.append({"bufferView": add_view(nrm, 34962), "componentType": 5126, "count": n, "type": "VEC3"})
    uv_acc = len(accessors); accessors.append({"bufferView": add_view(uv, 34962), "componentType": 5126, "count": n, "type": "VEC2"})
    images = []; textures = []; materials = []
    tex_acc = {}
    for tid, img in scene["textures"].items():
        w, h, rgba = img
        png = png_bytes(rgba, w, h)
        bv = add_view(png)
        images.append({"bufferView": bv, "mimeType": "image/png", "name": "tex_%04x" % tid})
        textures.append({"source": len(images) - 1, "name": "tex_%04x" % tid})
        tex_acc[tid] = len(textures) - 1
    mat_acc = {}

    def get_mat(tid):
        if tid in mat_acc:
            return mat_acc[tid]
        t = tex_acc.get(tid)
        mat = {"name": "mat_%04x" % tid, "doubleSided": True,
               "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.8, 0.8, 1.0]}}
        if t is not None:
            mat["pbrMetallicRoughness"]["baseColorTexture"] = {"index": t}
            mat["alphaMode"] = "MASK"; mat["alphaCutoff"] = 0.05
        mat_acc[tid] = len(materials); materials.append(mat)
        return mat_acc[tid]

    prims = []
    for g in scene["groups"]:
        if not g["faces"]:
            continue
        faces = g["faces"]
        data = b"".join(struct.pack("<3I", *f) for f in faces)
        bv = add_view(data, 34963)
        acc = len(accessors)
        accessors.append({"bufferView": bv, "componentType": 5125, "count": len(faces) * 3, "type": "SCALAR"})
        prims.append({"attributes": {"POSITION": pos_acc, "NORMAL": nrm_acc, "TEXCOORD_0": uv_acc},
                      "indices": acc, "material": get_mat(g["tex"]), "mode": 4, "extras": {"name": g["name"]}})
    gltf = {
        "asset": {"version": "2.0", "generator": "PES6-RECOMP-PSP p6_export.py"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": name}],
        "meshes": [{"name": name, "primitives": prims}],
        "bufferViews": views, "accessors": accessors,
        "buffers": [{"byteLength": len(binbuf)}],
    }
    if images:
        gltf["images"] = images; gltf["textures"] = textures; gltf["materials"] = materials
    js = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    js += b" " * ((4 - len(js) % 4) % 4)
    binbuf += b"\0" * ((4 - len(binbuf) % 4) % 4)
    total = 12 + 8 + len(js) + 8 + len(binbuf)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<II", len(js), 0x4E4F534A)); f.write(js)
        f.write(struct.pack("<II", len(binbuf), 0x004E4942)); f.write(binbuf)


def write_obj(path, scene, name="stadium"):
    stem = os.path.splitext(path)[0]
    mtl_path = stem + ".mtl"
    used_mats = []
    seen = set()
    for g in scene["groups"]:
        if not g["faces"]:
            continue
        if g["tex"] not in seen:
            seen.add(g["tex"]); used_mats.append(g["tex"])
    mat_names = {}
    with open(mtl_path, "w") as mf:
        for tid in used_mats:
            mn = "mat_%04x" % tid
            mat_names[tid] = mn
            mf.write("newmtl %s\nKd 0.8 0.8 0.8\n" % mn)
            if tid in scene["textures"]:
                w, h, rgba = scene["textures"][tid]
                texpath = "%s_tex%04x.png" % (stem, tid)
                open(texpath, "wb").write(png_bytes(rgba, w, h))
                mf.write("map_Kd %s\n" % os.path.basename(texpath))
            mf.write("\n")
    with open(path, "w") as f:
        f.write("# %s\n" % name)
        f.write("mtllib %s\n" % os.path.basename(mtl_path))
        for v in scene["verts"]:
            f.write("v %.6f %.6f %.6f\n" % v[:3])
        for v in scene["verts"]:
            f.write("vt %.6f %.6f\n" % v[6:8])
        for v in scene["verts"]:
            f.write("vn %.6f %.6f %.6f\n" % v[3:6])
        cur = None
        for g in scene["groups"]:
            if not g["faces"]:
                continue
            mn = mat_names.get(g["tex"], "default")
            if mn != cur:
                f.write("g %s\nusemtl %s\n" % (g["name"], mn)); cur = mn
            for a, b, c in g["faces"]:
                f.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (a+1, a+1, a+1, b+1, b+1, b+1, c+1, c+1, c+1))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("p6m")
    s.add_argument("source")
    s.add_argument("output")
    s.add_argument("--no-sky", action="store_true")
    s.add_argument("--no-textures", action="store_true")
    s.add_argument("--y-up", action="store_true")
    s.add_argument("--runtime", action="store_true")
    s.set_defaults(fn=None)
    s = sp.add_parser("ps2")
    s.add_argument("source")
    s.add_argument("output")
    s.add_argument("--stadium", type=int, required=True)
    s.add_argument("--variant", type=int, default=0,
                   help="variante PS2 (0 dia despejado, 1 dia lluvia, 2 dia nieve, 3..5 noche)")
    s.add_argument("--slot", default="8", help="8 principal, 0..10, o all")
    s.add_argument("--no-sky", action="store_true")
    s.add_argument("--no-textures", action="store_true")
    s.add_argument("--y-up", action="store_true")
    s.add_argument("--runtime", action="store_true")
    s.set_defaults(fn=None)
    a = ap.parse_args()
    try:
        if a.cmd == "p6m":
            scene = load_p6m_scene(a.source, a.no_sky, runtime=a.runtime)
            name = "model"
        else:
            slots = slot_list(a.slot)
            scene = load_ps2_scene(a.source, a.stadium, slots, a.no_sky, runtime=a.runtime,
                                   variant=a.variant)
            name = "stadium_%02d" % a.stadium
    except Exception as e:
        sys.exit("p6_export: %s" % e)
    if not scene["verts"] or not scene["groups"]:
        sys.exit("p6_export: escena vacia")
    prune_scene(scene)
    if a.y_up:
        flip_scene_y(scene)
    if a.no_textures:
        scene["textures"] = {}
    if a.output.lower().endswith(".glb"):
        write_glb(a.output, scene, name)
    else:
        write_obj(a.output, scene, name)
    xs = [v[0] for v in scene["verts"]]; ys = [v[1] for v in scene["verts"]]; zs = [v[2] for v in scene["verts"]]
    nt = sum(len(g["faces"]) for g in scene["groups"])
    print("escrito %s: %d vertices, %d triangulos, %d grupos, %d texturas; bbox x %.1f..%.1f y %.1f..%.1f z %.1f..%.1f" %
          (a.output, len(scene["verts"]), nt, len(scene["groups"]), len(scene["textures"]),
           min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)))


if __name__ == "__main__":
    main()
