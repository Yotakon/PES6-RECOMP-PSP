#!/usr/bin/env python3
"""Extrae los kits licenciados de PES 6 PS2 a `assets/kits.p6pak` (P6PAK v1, docs/82).

Los kits de 0_text.afs de PS2 son entradas K en `5473 + 12*equipo_ps2 + 3*ranura`
(GA, GB, PA, PB; cada una empaqueta imagenes PS2 PSMT8 512x256, 256x128 y, en porteros,
64x128). Solo existen para los equipos con licencia en PS2; el orden de equipos no es el
de PSP, asi que cada equipo PS2 se empareja por imagen con su equipo PSP y el PAK se
indexa por el id de PSP que usa el juego.

El PAK es P6PAK v1 (`P6PK`) con entradas `type=7 KIT`:
  id = (7 << 24) | (equipo_psp << 12) | (ranura << 4) | parte
       equipo_psp 0..276, ranura 0..3 = ga/gb/pa/pb, parte 0=tarde(512x256), 1=lejos(256x128),
       2=guantes(64x128). El payload es un P6TX fmt=8 (paleta RGBA de 256 + indices lineales),
       comprimido con zlib (`flags=1`), `crc32` sobre los bytes guardados y `reserved` =
       tamano descomprimido. `crc32` y `version=1` son los del indice comun de P6PAK.
La paleta PS2 se pasa de CSM1 a orden logico y el alfa 0x80 de la GS a 255 (escala
a*255/128, saturada a 255).

Comandos:
  match  PS2_AFS PSP_AFS [--out MAP.txt]
         empareja los equipos PS2 con los de PSP por la imagen de sus kits (miniaturas
         32x16 de las ranuras pa/pb) y escribe la tabla `ps2 psp dist`.
  build  PS2_AFS SALIDA.p6pak [--map MAP.txt] [--level 9]
         escribe el P6PAK con todos los kits de los equipos emparejados.
  verify PAK PS2_AFS [--map MAP.txt]
         relee el PAK y comprueba bit a bit cada imagen RGBA frente a la entrada K de PS2.
  inspect PAK
         resume cabeceras, entradas, CRC/P6TX y equipos/ranuras presentes.

El mapa por defecto es `tools/data/kits_ps2_psp.txt` (generado con `match` sobre los
0_text.afs reales de PSP y PS2). No se necesita ningun dato adicional por kit: la
configuracion (modelo, cuello, colores, dorsales) sigue en el KITINFO del juego o en
`uni/map.txt` + `config.txt` de Kitserver.
"""
import argparse
import os
import struct
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "ps2"))
import pes6_afs  # noqa: E402

SECTOR = 2048
PS2_BASE = 5473
PSP_BASE = 5606
SLOTS = 4
PARTS = (0, 1, 2)
PART_NAMES = ("tarde", "lejos", "guantes")
SLOT_NAMES = ("ga", "gb", "pa", "pb")
TYPE_KIT = 7
KIT_MAGIC = b"P6TX"
SIG_K = b"\x00\x06\x01\x00"
SIG_IMG = bytes.fromhex("94728529")
M32 = 0xFFFFFFFF
DEFAULT_MAP = os.path.join(ROOT, "tools", "data", "kits_ps2_psp.txt")


def u32(b, o=0):
    return struct.unpack_from("<I", b, o)[0]


def kit_id(team_psp, slot, part):
    if not (0 <= team_psp <= 0xFFFF and 0 <= slot < 4 and 0 <= part < 4):
        raise ValueError("id de kit fuera de rango: team=%r slot=%r part=%r" %
                         (team_psp, slot, part))
    return (TYPE_KIT << 24) | (team_psp << 12) | (slot << 4) | part


def split_kit_id(eid):
    if (eid >> 24) != TYPE_KIT:
        raise ValueError("id %08X no es KIT" % eid)
    return (eid >> 12) & 0xFFF, (eid >> 4) & 0xF, eid & 0xF


# ---- entradas K de 0_text.afs (mismo formato en PSP y PS2) -------------------
def is_k(entry):
    return len(entry) > 0x40 and entry[:4] == SIG_K and entry[0x10:0x20] != b"\0" * 16


def decode_k(entry):
    """Entrada K -> contenedor descomprimido (u32 n, u32 8, n offsets, imagenes)."""
    if not is_k(entry):
        raise ValueError("no es una entrada K")
    b = bytearray(entry)
    k10, k14, k18, k1c = struct.unpack_from("<4I", b, 0x10)
    masks = {
        0x20: ((k18 + k1c) & M32) & 0x2DD795AC,
        0x24: ((k1c - k14) & M32) & 0x5D54FC78,
        0x2C: ((k14 & 0xF7B5B641) + k10) & M32,
        0x34: (k10 - (k18 & 0x78D50165)) & M32,
    }
    for o, m in masks.items():
        struct.pack_into("<I", b, o, u32(b, o) ^ m)
    comp, orig = struct.unpack_from("<II", entry, 4)
    if comp > len(entry) - 0x20:
        raise ValueError("entrada K truncada")
    out = zlib.decompressobj().decompress(bytes(b[0x20:0x20 + comp]))
    if len(out) != orig:
        raise ValueError("tamano descomprimido %d, esperado %d" % (len(out), orig))
    return out


def split_images(container):
    n = u32(container, 0)
    if n == 0 or n > 8 or 8 + 4 * n > len(container):
        raise ValueError("contenedor de imagenes invalido")
    offs = list(struct.unpack_from("<%dI" % n, container, 8)) + [len(container)]
    return [container[offs[k]:offs[k + 1]] for k in range(n)]


def image_info(im):
    if len(im) < 0x40 or im[:4] != SIG_IMG:
        raise ValueError("imagen sin firma DEC_SIG_IMAGE")
    bits, pal, w, h = struct.unpack_from("<4H", im, 0x10)
    return {"id": u32(im, 12), "bits": bits, "pal": pal, "w": w, "h": h, "fmt": im[0x19]}


def decode_image(im):
    """Imagen de kit -> (w, h, palette RGBA logica, indices lineales).

    PS2 (fmt 0x13 = PSMT8): indices lineales, paleta CSM1 (los bits 3 y 4 del indice se
    intercambian) y alfa de GS 0x80 = opaco -> escala a*255/128 saturada a 255.
    PSP (fmt 5 = T8): indices con swizzle 16x8, paleta lineal ya RGBA.
    """
    info = image_info(im)
    w, h, fmt = info["w"], info["h"], info["fmt"]
    pal = im[info["pal"]:info["pal"] + 256 * 4]
    if len(pal) != 1024:
        raise ValueError("paleta de kit truncada")
    if fmt == 0x13:
        logical = []
        for k in range(256):
            rk = (k & 0xE7) | ((k & 8) << 1) | ((k & 16) >> 1)
            r, g, b, a = pal[4 * rk:4 * rk + 4]
            scaled = min(255, (a * 255 + 64) // 128)
            logical.append(bytes((r, g, b, scaled)))
        raw = im[info["bits"]:info["bits"] + w * h]
        if len(raw) != w * h:
            raise ValueError("texels PS2 truncados")
        idx = bytes(raw)
    elif fmt == 5:
        logical = [bytes(pal[4 * k:4 * k + 4]) for k in range(256)]
        raw = im[info["bits"]:info["bits"] + w * h]
        if len(raw) != w * h:
            raise ValueError("texels PSP truncados")
        idx = bytearray(w * h)
        i = 0
        for by in range(0, h, 8):
            for bx in range(0, w, 16):
                for y in range(8):
                    o = (by + y) * w + bx
                    idx[o:o + 16] = raw[i:i + 16]
                    i += 16
        idx = bytes(idx)
    else:
        raise ValueError("formato de textura de kit %d no soportado" % fmt)
    return w, h, logical, idx


def rgba_from_indexed(pal, idx):
    return b"".join(pal[k] for k in idx)


def load_afs(path):
    f = open(path, "rb")
    fmt, ents = pes6_afs.read_toc(f)
    return f, fmt, ents


def read_entry(f, ents, idx):
    if idx < 0 or idx >= len(ents):
        raise IndexError(idx)
    off, size = ents[idx]
    if not size:
        return b""
    f.seek(off)
    d = f.read(size)
    if len(d) != size:
        raise ValueError("entrada %d truncada" % idx)
    return d


# ---- P6PAK v1 ---------------------------------------------------------------
def p6tx_pack(w, h, palette, idx):
    if len(palette) != 256 or len(idx) != w * h:
        raise ValueError("P6TX: tamano de paleta/indices invalido")
    out = bytearray(struct.pack("<4sIIIIIII", KIT_MAGIC, 1, w, h, 8, 0, 256, 0))
    out += b"".join(palette)
    out += idx
    return bytes(out)


def p6tx_unpack(payload, expect=None):
    if len(payload) < 32 or payload[:4] != KIT_MAGIC:
        raise ValueError("payload sin cabecera P6TX")
    _magic, ver, w, h, fmt, flags, npal, _res = struct.unpack_from("<4sIIIIIII", payload, 0)
    if ver != 1 or fmt != 8 or npal != 256 or w > 1024 or h > 1024:
        raise ValueError("cabecera P6TX invalida (v=%d w=%d h=%d fmt=%d npal=%d)" %
                         (ver, w, h, fmt, npal))
    if flags != 0:
        raise ValueError("P6TX flags no soportados: %d" % flags)
    if len(payload) != 32 + 1024 + w * h:
        raise ValueError("tamano P6TX invalido: %d" % len(payload))
    pal = [payload[32 + 4 * k:32 + 4 * k + 4] for k in range(256)]
    idx = payload[32 + 1024:]
    if expect is not None and (w, h) != expect:
        raise ValueError("P6TX %dx%d, esperado %dx%d" % (w, h, expect[0], expect[1]))
    return w, h, pal, idx


def write_p6pak(path, entries):
    """entries = [(id, type, flags, reserved, stored_payload)] (ya comprimidos si flags=1)."""
    rows = sorted(entries, key=lambda e: e[0])
    seen = set()
    for e in rows:
        if e[0] in seen:
            raise ValueError("P6PAK: id duplicado %08X" % e[0])
        seen.add(e[0])
    base_off = 16 + 32 * len(rows)
    body = bytearray()
    pos = base_off
    index = []
    for eid, typ, flags, reserved, payload in rows:
        pad = (-pos) & 15
        if pad:
            body += b"\0" * pad
            pos += pad
        off = pos
        body += payload
        pos += len(payload)
        index.append((eid, typ, flags, off, len(payload),
                      zlib.crc32(payload) & 0xFFFFFFFF, 1, reserved))
    out = bytearray(struct.pack("<4sIII", b"P6PK", 1, len(index), 0))
    for row in index:
        out += struct.pack("<8I", *row)
    out += body
    parent = os.path.dirname(os.path.abspath(path))
    if parent:
        os.makedirs(parent, exist_ok=True)
    with open(path, "wb") as f:
        f.write(out)
    return len(out)


def read_p6pak(path, verbose=False):
    d = open(path, "rb").read()
    if len(d) < 16 or d[:4] != b"P6PK":
        raise ValueError("%s: no es un P6PAK v1 (falta P6PK)" % path)
    ver, n, _res = struct.unpack_from("<III", d, 4)
    idx_end = 16 + 32 * n
    if ver != 1 or idx_end > len(d):
        raise ValueError("%s: cabecera/indice P6PAK invalidos" % path)
    out = []
    for i in range(n):
        eid, typ, flags, off, size, crc, ev, reserved = struct.unpack_from("<8I", d, 16 + 32 * i)
        if ev != 1 or off < idx_end or off + size > len(d):
            raise ValueError("%s: entrada %08X fuera de rango" % (path, eid))
        payload = d[off:off + size]
        got = zlib.crc32(payload) & 0xFFFFFFFF
        if got != crc:
            raise ValueError("%s: entrada %08X CRC malo (%08X != %08X)" % (path, eid, got, crc))
        out.append(dict(id=eid, type=typ, flags=flags, offset=off, size=size,
                        crc=crc, reserved=reserved, payload=payload))
    return out


def entry_texture(ent):
    data = ent["payload"]
    if ent["type"] != TYPE_KIT:
        raise ValueError("entrada %08X no es KIT (tipo %d)" % (ent["id"], ent["type"]))
    if ent["flags"] & ~1:
        raise ValueError("entrada %08X flags no soportados: %d" % (ent["id"], ent["flags"]))
    if ent["flags"] & 1:
        if ent["reserved"] == 0 or ent["reserved"] > (8 << 20):
            raise ValueError("entrada %08X reserved invalido: %d" % (ent["id"], ent["reserved"]))
        data = zlib.decompress(data)
        if len(data) != ent["reserved"]:
            raise ValueError("entrada %08X descomprime %d, reserved dice %d" %
                             (ent["id"], len(data), ent["reserved"]))
    return p6tx_unpack(data)


# ---- mapa PS2 -> PSP ---------------------------------------------------------
def load_map(path):
    out = {}
    with open(path, encoding="utf-8") as f:
        for lineno, line in enumerate(f, 1):
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            cols = line.split()
            if len(cols) < 2:
                raise ValueError("%s:%d: se esperaban 'ps2 psp'" % (path, lineno))
            ps2, psp = int(cols[0]), int(cols[1])
            if not (0 <= ps2 < 144 and 0 <= psp < 277):
                raise ValueError("%s:%d: id fuera de rango" % (path, lineno))
            if ps2 in out:
                raise ValueError("%s:%d: equipo PS2 %d duplicado" % (path, lineno, ps2))
            out[ps2] = psp
    if not out:
        raise ValueError("%s: mapa vacio" % path)
    if len(set(out.values())) != len(out):
        raise ValueError("%s: dos equipos PS2 al mismo equipo PSP" % path)
    return out


def save_map(path, pairs):
    lines = [
        "# Equipos de kit de PES 6 PS2 (0_text.afs, base 5473) -> equipo PSP (ULES00476, base 5606).",
        "# Generado por tools/kits_ps2_pack.py match: las ranuras pa/pb de cada equipo PS2 se",
        "# emparejan por imagen con su equipo PSP (miniatura RGB 32x16; dist = diferencia media",
        "# de las dos ranuras, 0..255). El PAK se indexa por el id de PSP.",
        "# ps2 psp dist",
    ]
    for ps2, psp, dist in sorted(pairs):
        lines.append("%3d %3d %.2f" % (ps2, psp, dist))
    parent = os.path.dirname(os.path.abspath(path))
    if parent:
        os.makedirs(parent, exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


# ---- lectura de kits ---------------------------------------------------------
def team_kit_entry(team_ps2, slot):
    return PS2_BASE + 12 * team_ps2 + 3 * slot


def psp_team_kit_entry(team_psp, slot):
    return PSP_BASE + 12 * team_psp + 3 * slot


def decode_kit_entry(entry, where=""):
    container = decode_k(entry)
    images = split_images(container)
    out = []
    for k, im in enumerate(images):
        try:
            w, h, pal, idx = decode_image(im)
        except Exception as ex:
            raise ValueError("%s imagen %d: %s" % (where, k, ex))
        out.append((w, h, pal, idx))
    return out


def slot_part_image(images, slot, part):
    # K imagenes: 0 = principal; 1 = lejos; 2 = guantes (solo porteros)
    if part == 0:
        if len(images) < 1:
            raise ValueError("kit sin imagen principal")
        return images[0]
    if part == 1:
        if len(images) < 2:
            raise ValueError("kit sin imagen de lejos")
        return images[1]
    if len(images) < 3:
        return None
    return images[2]


def part_expect(slot, part):
    if part == 0:
        return (512, 256)
    if part == 1:
        return (256, 128)
    return (64, 128)


def check_ps2_kit_images(images, where):
    for k, (w, h, _pal, idx) in enumerate(images):
        part = k
        if part > 2:
            raise ValueError("%s: imagen extra %d" % (where, k))
        if part == 2 and len(images) < 3:
            continue
        exp = part_expect(0, part)
        if (w, h) != exp:
            raise ValueError("%s: imagen %d mide %dx%d, esperado %dx%d" %
                             (where, k, w, h, exp[0], exp[1]))
        if len(idx) != w * h:
            raise ValueError("%s: indices de imagen %d con tamano invalido" % (where, k))


def build_entries(ps2_f, ps2_ents, mapping, level=9):
    entries = []
    stats = dict(teams=0, kits=0, parts=0, raw=0, stored=0)
    for team_ps2 in range(144):
        if team_ps2 not in mapping:
            continue
        team_psp = mapping[team_ps2]
        team_ok = False
        for slot in range(SLOTS):
            idx = team_kit_entry(team_ps2, slot)
            if idx >= len(ps2_ents) or ps2_ents[idx][1] == 0:
                continue
            raw = read_entry(ps2_f, ps2_ents, idx)
            if not is_k(raw):
                continue
            where = "PS2 equipo %d ranura %s (entrada %d)" % (team_ps2, SLOT_NAMES[slot], idx)
            images = decode_kit_entry(raw, where)
            check_ps2_kit_images(images, where)
            team_ok = True
            stats["kits"] += 1
            for part in PARTS:
                got = slot_part_image(images, slot, part)
                if got is None:
                    continue
                w, h, pal, pi = got
                payload = p6tx_pack(w, h, pal, pi)
                stored = zlib.compress(payload, level)
                entries.append((kit_id(team_psp, slot, part), TYPE_KIT, 1, len(payload), stored))
                stats["parts"] += 1
                stats["raw"] += len(payload)
                stats["stored"] += len(stored)
        if team_ok:
            stats["teams"] += 1
    return entries, stats


# ---- miniaturas para emparejar ----------------------------------------------
def thumb_rgb(entry, slot=0, tw=32, th=16):
    """Miniatura RGB tw x th de la imagen principal de una entrada K (como pes6_kbin)."""
    container = decode_k(entry)
    images = split_images(container)
    if len(images) <= slot:
        raise ValueError("kit sin imagen %d" % slot)
    w, h, pal, idx = decode_image(images[slot])
    # RGBA de la imagen para muestrear celdas como la herramienta de PES-PSP
    rgba = b"".join(pal[k] for k in idx)
    bx, by = w // tw, h // th
    out = []
    for ty in range(th):
        for tx in range(tw):
            r = g = b = n = 0
            for dy in range(0, by, 2):
                for dx in range(0, bx, 2):
                    o = 4 * ((ty * by + dy) * w + tx * bx + dx)
                    r += rgba[o]; g += rgba[o + 1]; b += rgba[o + 2]; n += 1
            out += [r // n, g // n, b // n]
    return out


def cmd_match(a):
    ps2_f, _fmt2, ps2_ents = load_afs(a.ps2_afs)
    psp_f, _fmt1, psp_ents = load_afs(a.psp_afs)
    ps2_thumbs = {}
    for team in range(144):
        t = {}
        ok = True
        for slot in (2, 3):
            idx = team_kit_entry(team, slot)
            if idx >= len(ps2_ents) or ps2_ents[idx][1] == 0:
                ok = False
                break
            raw = read_entry(ps2_f, ps2_ents, idx)
            if not is_k(raw):
                ok = False
                break
            try:
                t[slot] = thumb_rgb(raw)
            except Exception:
                ok = False
                break
        if ok:
            ps2_thumbs[team] = t
    psp_thumbs = {}
    for team in range(277):
        t = {}
        ok = True
        for slot in (2, 3):
            idx = psp_team_kit_entry(team, slot)
            if idx >= len(psp_ents) or psp_ents[idx][1] == 0:
                ok = False
                break
            raw = read_entry(psp_f, psp_ents, idx)
            if not is_k(raw):
                ok = False
                break
            try:
                t[slot] = thumb_rgb(raw)
            except Exception:
                ok = False
                break
        if ok:
            psp_thumbs[team] = t
    if not ps2_thumbs:
        raise SystemExit("no hay equipos PS2 con kits pa/pb")
    pairs = []
    used = {}
    for team in sorted(ps2_thumbs):
        cand = []
        for psp in sorted(psp_thumbs):
            d = n = 0
            for slot in (2, 3):
                d += sum(abs(x - y) for x, y in zip(ps2_thumbs[team][slot], psp_thumbs[psp][slot]))
                n += len(ps2_thumbs[team][slot])
            cand.append((d / n, psp))
        cand.sort()
        best_d, best = cand[0]
        second_d = cand[1][0] if len(cand) > 1 else 999.0
        if second_d - best_d < 2.0:
            raise SystemExit("emparejamiento ambiguo para PS2 %d: PSP %d (%.2f) vs %d (%.2f)" %
                             (team, best, best_d, cand[1][1], second_d))
        if best in used:
            raise SystemExit("PSP %d asignado a PS2 %d y %d" % (best, used[best], team))
        used[best] = team
        pairs.append((team, best, best_d))
        print("PS2 %3d -> PSP %3d  dist %5.2f  (segundo %3d, %5.2f)" %
              (team, best, best_d, cand[1][1], second_d))
    out = a.out or DEFAULT_MAP
    save_map(out, pairs)
    print("%d equipos PS2 emparejados con equipos PSP -> %s" % (len(pairs), out))
    return 0


def cmd_build(a):
    mapping = load_map(a.map)
    ps2_f, _fmt, ps2_ents = load_afs(a.ps2_afs)
    entries, st = build_entries(ps2_f, ps2_ents, mapping, level=a.level)
    total = write_p6pak(a.output, entries)
    print("escrito %s: %d bytes, %d equipos, %d kits, %d texturas (P6TX sin comprimir %d B -> %d B)" %
          (a.output, total, st["teams"], st["kits"], st["parts"], st["raw"], st["stored"]))
    return 0


def cmd_verify(a):
    ent_by_id = {e["id"]: e for e in read_p6pak(a.pak)}
    mapping = load_map(a.map)
    ps2_f, _fmt, ps2_ents = load_afs(a.ps2_afs)
    n_kit = n_part = 0
    for team_ps2, team_psp in sorted(mapping.items()):
        for slot in range(SLOTS):
            idx = team_kit_entry(team_ps2, slot)
            if idx >= len(ps2_ents) or ps2_ents[idx][1] == 0:
                continue
            raw = read_entry(ps2_f, ps2_ents, idx)
            if not is_k(raw):
                continue
            where = "PS2 equipo %d ranura %s (entrada %d)" % (team_ps2, SLOT_NAMES[slot], idx)
            images = decode_kit_entry(raw, where)
            check_ps2_kit_images(images, where)
            n_kit += 1
            for part in PARTS:
                got = slot_part_image(images, slot, part)
                eid = kit_id(team_psp, slot, part)
                if got is None:
                    if eid in ent_by_id:
                        raise SystemExit("entrada %08X sobra: PS2 no tiene esa parte" % eid)
                    continue
                ent = ent_by_id.get(eid)
                if not ent:
                    raise SystemExit("falta entrada %08X (PS2 %d -> PSP %d %s %s)" %
                                     (eid, team_ps2, team_psp, SLOT_NAMES[slot], PART_NAMES[part]))
                w, h, pal, pi = entry_texture(ent)
                if (w, h) != (got[0], got[1]):
                    raise SystemExit("entrada %08X mide %dx%d, esperado %dx%d" %
                                     (eid, w, h, got[0], got[1]))
                want = rgba_from_indexed(got[2], got[3])
                have = rgba_from_indexed(pal, pi)
                if want != have:
                    raise SystemExit("entrada %08X no coincide con la imagen PS2" % eid)
                n_part += 1
    if n_part == 0:
        raise SystemExit("no se ha verificado ninguna textura")
    print("verify PASS: %d kits, %d texturas P6TX identicas a las entradas K de PS2" % (n_kit, n_part))
    return 0


def cmd_inspect(a):
    ents = read_p6pak(a.pak)
    kits = [e for e in ents if e["type"] == TYPE_KIT]
    teams = set()
    slots = {}
    parts = {}
    for e in kits:
        team, slot, part = split_kit_id(e["id"])
        w, h, pal, pi = entry_texture(e)
        exp = part_expect(0, part)
        if (w, h) != exp:
            raise SystemExit("entrada %08X: %dx%d, esperado %dx%d" % (e["id"], w, h, exp[0], exp[1]))
        if e["flags"] & 1 and e["reserved"] != 32 + 1024 + w * h:
            raise SystemExit("entrada %08X: reserved %d no cuadra con P6TX" % (e["id"], e["reserved"]))
        teams.add(team)
        slots[slot] = slots.get(slot, 0) + 1
        parts[part] = parts.get(part, 0) + 1
    print("P6PAK %s: %d entradas (%d KIT, %d otras)" % (a.pak, len(ents), len(kits), len(ents) - len(kits)))
    print("  equipos PSP: %d (min %d, max %d); ranuras: %s; partes: %s" %
          (len(teams), min(teams) if teams else -1, max(teams) if teams else -1,
           ", ".join("%s=%d" % (SLOT_NAMES[k], slots[k]) for k in sorted(slots)),
           ", ".join("%s=%d" % (PART_NAMES[k], parts[k]) for k in sorted(parts))))
    for e in ents[:4]:
        if e["type"] == TYPE_KIT:
            team, slot, part = split_kit_id(e["id"])
            w, h, _pal, _pi = entry_texture(e)
            print("  id=%08X PSP %3d %s %s %dx%d flags=%d size=%d raw=%d" %
                  (e["id"], team, SLOT_NAMES[slot], PART_NAMES[part], w, h,
                   e["flags"], e["size"], e["reserved"]))
    print("  CRC y cabeceras P6TX: ok")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)

    s = sp.add_parser("match", help="empareja equipos PS2 con PSP por la imagen de sus kits")
    s.add_argument("ps2_afs", help="0_text.afs de PES 6 PS2")
    s.add_argument("psp_afs", help="0_text.afs de PES 6 PSP (fichero extraido del ISO)")
    s.add_argument("--out", default=DEFAULT_MAP, help="tabla de salida (por defecto %s)" % DEFAULT_MAP)
    s.set_defaults(fn=cmd_match)

    s = sp.add_parser("build", help="genera el P6PAK de kits desde 0_text.afs de PS2")
    s.add_argument("ps2_afs", help="0_text.afs de PES 6 PS2")
    s.add_argument("output", help="fichero .p6pak de salida (assets/kits.p6pak)")
    s.add_argument("--map", default=DEFAULT_MAP, help="tabla PS2->PSP (por defecto %s)" % DEFAULT_MAP)
    s.add_argument("--level", type=int, default=9, help="nivel zlib (0..9, por defecto 9)")
    s.set_defaults(fn=cmd_build)

    s = sp.add_parser("verify", help="comprueba el PAK contra las entradas K reales de PS2")
    s.add_argument("pak")
    s.add_argument("ps2_afs")
    s.add_argument("--map", default=DEFAULT_MAP, help="tabla PS2->PSP (por defecto %s)" % DEFAULT_MAP)
    s.set_defaults(fn=cmd_verify)

    s = sp.add_parser("inspect", help="resume un kits.p6pak")
    s.add_argument("pak")
    s.set_defaults(fn=cmd_inspect)

    a = ap.parse_args(argv)
    if a.cmd == "build" and not (0 <= a.level <= 9):
        ap.error("--level debe estar entre 0 y 9")
    return a.fn(a)


if __name__ == "__main__":
    sys.exit(main())
