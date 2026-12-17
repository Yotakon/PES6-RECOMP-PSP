#!/usr/bin/env python3
"""Exporta un estadio P6M2 (P6PAK) o el VIF original de PS2 a OBJ o GLB/glTF binario para ver su forma.

Uso:
  p6_export.py pack PACK.p6pak SALIDA.{obj|glb} --stadium N [--slot 8|all|8,11,9,10] [--y-up] [--no-sky] [--no-textures]
  p6_export.py ps2  FUENTE(AFS/ISO) SALIDA.{obj|glb} --stadium N [--slot 8|all|8,11,9,10] [--y-up] [--no-sky] [--no-textures]

El formato de salida se deduce de la extensión (.glb = glTF 2.0 binario, .obj = Wavefront OBJ + MTL + PNG).
Las coordenadas de P6M2 se exportan tal cual (sin transformar) por defecto para comparar con el original;
con --y-up se invierte Y (posicion y normal) y el orden de las caras para verlo derecho en visores glTF/P6M.
Con --slot 8 se exporta el modelo principal; 11 = modelos auxiliares base+9; all = todos los slots;
tambien acepta una lista separada por comas (p. ej. 8,11,9,10).
"""
import argparse
import json
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p6_import as imp  # noqa: E402

MAGIC_PAK_BYTES = b"P6PK"
TYPE_TEX, TYPE_MESH = 1, 2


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


def decode_p6tx(bl):
    if len(bl) < 32 or bl[:4] != b"P6TX":
        return None
    ver, w, h, fmt, flags, npal, res = struct.unpack_from("<7I", bl, 4)
    if not w or not h or w > 4096 or h > 4096 or fmt not in (4, 8):
        return None
    pal = bl[32:32 + npal * 4]
    px = bl[32 + npal * 4:]
    out = bytearray(w * h * 4)
    for i in range(w * h):
        if fmt == 4:
            b = px[i >> 1]
            ci = (b >> 4) if (i & 1) else (b & 15)
        else:
            ci = px[i] if i < len(px) else 0
        if ci >= npal:
            ci = 0
        out[4 * i:4 * i + 4] = pal[4 * ci:4 * ci + 4]
    return w, h, bytes(out)


def parse_p6m2(bl):
    """-> dict(verts=[(x,y,z,nx,ny,nz,u,v)], tris=[(a,b,c)], secs=[dict]); raises."""
    if len(bl) < 32 or bl[:4] != b"P6M2":
        raise ValueError("no es P6M2")
    ver, nv, nt, ns, flags, nbones, res = struct.unpack_from("<7I", bl, 4)
    need = 32 + nv * 48 + nt * 12 + ns * 32
    if need > len(bl):
        raise ValueError("P6M2 corto")
    at = 32
    verts = []
    for _ in range(nv):
        x, y, z, nx, ny, nz, u, v = struct.unpack_from("<8f", bl, at)
        verts.append((x, y, z, nx, ny, nz, u, v))
        at += 48
    idx = struct.unpack_from("<%dI" % (nt * 3), bl, at)
    at += nt * 12
    secs = []
    for _ in range(ns):
        node, cat, tex, first, count, fl, s34, s40 = struct.unpack_from("<8I", bl, at)
        secs.append(dict(node=node, cat=cat, tex=tex, first=first, count=count, flags=fl, src34=s34, src40=s40))
        at += 32
    return dict(verts=verts, tris=[(idx[3 * i], idx[3 * i + 1], idx[3 * i + 2]) for i in range(nt)], secs=secs)


def read_p6pak(path):
    d = open(path, "rb").read()
    if len(d) < 16 or d[:4] != MAGIC_PAK_BYTES:
        raise ValueError("no es P6PAK")
    ver, n, _ = struct.unpack_from("<3I", d, 4)
    entries = {}
    for i in range(n):
        ident, typ, flags, off, size, crc, v, res = struct.unpack_from("<8I", d, 16 + 32 * i)
        entries[ident] = (typ, d[off:off + size])
    return entries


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


def scene_add_mesh(scene, mesh, name, tex_map, skip_sky=False, runtime=False):
    """Añade un P6M2 parseado a la escena y agrupa sus triángulos por textura."""
    base = len(scene["verts"])
    scene["verts"].extend(mesh["verts"])
    groups = {}
    for s in mesh["secs"]:
        tex = s["tex"]
        tid = tex & 0xFFFFFF
        if skip_sky and tid == 0x2718:
            continue
        if runtime and (s["flags"] & 1):
            continue
        if runtime and tid not in tex_map:
            continue
        first, count = s["first"], s["count"]
        if first >= len(mesh["tris"]) * 3:
            continue
        ng = max(0, count // 3)
        g = groups.setdefault(tid, {"name": "%s_%04x" % (name, tid), "tex": tid, "faces": []})
        for k in range(ng):
            off = first + 3 * k
            if off + 3 > len(mesh["tris"]) * 3:
                break
            t = mesh["tris"][off // 3]
            g["faces"].append(tuple(base + q for q in t))
    if groups:
        scene["groups"].extend(groups.values())
        for tid, g in groups.items():
            if tid not in scene["textures"] and tid in tex_map:
                scene["textures"][tid] = tex_map[tid]
    scene["parts"].append((name, groups))


def load_pack_scene(pack, stadium, slots, skip_sky=False, load_textures=True, runtime=False):
    entries = read_p6pak(pack)
    scene = {"verts": [], "groups": [], "textures": {}, "parts": []}
    tex_map = {}
    if load_textures:
        for ident, (typ, bl) in entries.items():
            if typ == TYPE_TEX:
                img = decode_p6tx(bl)
                if img:
                    tex_map[ident & 0xFFFFFF] = img
    for slot in slots:
        ident = (TYPE_MESH << 24) | ((stadium & 0xFF) << 8) | (slot & 0xFF)
        if ident not in entries:
            continue
        typ, bl = entries[ident]
        if typ != TYPE_MESH:
            continue
        m = parse_p6m2(bl)
        scene_add_mesh(scene, m, "slot%02d" % slot, tex_map, skip_sky, runtime)
    return scene


def load_ps2_scene(source, stadium, slots, skip_sky=False, load_textures=True, runtime=False):
    src = imp.Ps2Source(source)
    base = imp.PS2_GROUP[stadium * 6]
    scene = {"verts": [], "groups": [], "textures": {}, "parts": []}
    tex_map = {}
    if load_textures:
        for shid, shtx in imp.shared_textures(src).items():
            img = decode_p6tx(shtx)
            if img:
                tex_map[shid & 0xFFFFFF] = img
    all_slots = slots if isinstance(slots, list) else slot_list(slots)
    # texturas del paquete principal (tambien las usan publico/vallas/base+9)
    raw_main = src.entry(base + 8)
    if load_textures:
        for ident, txbytes in imp.textures_from_package(raw_main).items():
            img = decode_p6tx(txbytes)
            if img:
                tex_map[ident & 0xFFFFFF] = img
    # raiz principal (slot 8)
    if 8 in all_slots:
        raw = raw_main
        # usar el mismo decodificador VIF->P6M2 pero conservando modelos como grupos
        models = imp.models_from_package(raw)
        if models:
            # separar por modelo original: reconstruimos un P6M2 por modelo
            for mi, mod in enumerate(models):
                if skip_sky and mi == 0:
                    continue
                p6 = imp.mesh_from_models([mod], stadium, 8)
                if not p6:
                    continue
                m = parse_p6m2(p6)
                scene_add_mesh(scene, m, "main_model%02d" % mi, tex_map, skip_sky, runtime)
    # modelos auxiliares base+9 (slot 11)
    if 11 in all_slots:
        raw = src.entry(base + 9)
        models = imp.models_from_package(raw)
        if load_textures:
            tx9 = imp.textures_from_package(raw)
            for ident, txbytes in tx9.items():
                img = decode_p6tx(txbytes)
                if img and (ident & 0xFFFFFF) not in tex_map:
                    tex_map[ident & 0xFFFFFF] = img
        for mi, mod in enumerate(models):
            p6 = imp.mesh_from_models([mod], stadium, 11)
            if not p6:
                continue
            m = parse_p6m2(p6)
            scene_add_mesh(scene, m, "extra9_model%02d" % mi, tex_map, skip_sky)
    # publico slots 0..7
    for slot in all_slots:
        if not (0 <= slot <= 7):
            continue
        raw = src.entry(base + slot)
        if not raw:
            continue
        models = imp.models_from_public(raw)
        if not models:
            continue
        p6 = imp.mesh_from_models(models, stadium, slot)
        if not p6:
            continue
        m = parse_p6m2(p6)
        scene_add_mesh(scene, m, "pub%02d" % slot, tex_map, skip_sky, runtime)
    # vallas: entrada base+10 -> modelos 0,1 a slots 9,10
    if 9 in all_slots or 10 in all_slots:
        raw = src.entry(base + 10)
        if raw:
            models = imp.models_from_adboards(raw)
            for i, mod in enumerate(models[:2]):
                slot = 9 + i
                if slot not in all_slots:
                    continue
                # vallas: usar todas las texturas del paquete principal si faltan
                p6 = imp.mesh_from_models([mod], stadium, slot)
                if p6:
                    m = parse_p6m2(p6)
                    scene_add_mesh(scene, m, "val%02d" % slot, tex_map, skip_sky, runtime)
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
    # interleave no: POSITION/NORMAL/TEXCOORD separados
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
    # texturas: PNG embebido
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
        if tid in mat_acc: return mat_acc[tid]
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
        if not g["faces"]: continue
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
    if images: gltf["images"] = images; gltf["textures"] = textures; gltf["materials"] = materials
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
        if not g["faces"]: continue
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
            if not g["faces"]: continue
            mn = mat_names.get(g["tex"], "default")
            if mn != cur:
                f.write("g %s\nusemtl %s\n" % (g["name"], mn)); cur = mn
            for a, b, c in g["faces"]:
                f.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (a+1, a+1, a+1, b+1, b+1, b+1, c+1, c+1, c+1))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    for nm in ("pack", "ps2"):
        s = sp.add_parser(nm)
        s.add_argument("source")
        s.add_argument("output")
        s.add_argument("--stadium", type=int, required=True)
        s.add_argument("--slot", default="8", help="8 principal, 0..10, o all")
        s.add_argument("--no-sky", action="store_true", help="omitir modelos con textura de cielo 0x2718")
        s.add_argument("--no-textures", action="store_true", help="exportar geometria sin texturas ni mapas")
        s.add_argument("--y-up", action="store_true", help="invertir Y (posicion/normal/caras) para el visor P6M/glTF")
        s.add_argument("--runtime", action="store_true", help="solo lo que dibuja el runtime (omite flags&1 y texturas ausentes)")
    a = ap.parse_args()
    slots = slot_list(a.slot)
    try:
        scene = (load_pack_scene(a.source, a.stadium, slots, a.no_sky, runtime=a.runtime) if a.cmd == "pack"
                 else load_ps2_scene(a.source, a.stadium, slots, a.no_sky, runtime=a.runtime))
    except Exception as e:
        sys.exit("p6_export: %s" % e)
    if not scene["verts"] or not scene["groups"]:
        sys.exit("p6_export: escena vacia (revisa estadio/slot)")
    prune_scene(scene)
    if a.y_up:
        flip_scene_y(scene)
    if a.no_textures:
        scene["textures"] = {}
    if a.output.lower().endswith(".glb"):
        write_glb(a.output, scene, "stadium_%02d" % a.stadium)
    else:
        write_obj(a.output, scene, "stadium_%02d" % a.stadium)
    xs = [v[0] for v in scene["verts"]]; ys = [v[1] for v in scene["verts"]]; zs = [v[2] for v in scene["verts"]]
    nt = sum(len(g["faces"]) for g in scene["groups"])
    print("escrito %s: %d vertices, %d triangulos, %d grupos, %d texturas; bbox x %.1f..%.1f y %.1f..%.1f z %.1f..%.1f" %
          (a.output, len(scene["verts"]), nt, len(scene["groups"]), len(scene["textures"]),
           min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)))


if __name__ == "__main__":
    main()
