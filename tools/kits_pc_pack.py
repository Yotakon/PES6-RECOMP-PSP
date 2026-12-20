#!/usr/bin/env python3
"""Genera `assets/kits.p6pak` con kits de PES 6 PC (solo UV de PC) para los equipos del juego.

La lista canonica de equipos es la tabla del juego (`tools/data/pes6_teams.txt`,
ids 0..276), no el `map.txt` de un GDB.  Un GDB/uni de PC es solo una fuente de kits:
se filtran sus equipos contra esa lista (se ignoran los que no existan en el juego) y
los equipos del juego que falten se informan, sin inventar texturas ni usar UV PS2/PSP.

Formato P6PAK v1 (docs/82) con entradas nuevas (todas flags=0, payload exacto y CRC32):

  type 7 KIT        legado PS2 (P6TX); se sigue leyendo en kits.c, no se genera aqui.
  type 8 KIT_PNG    id = (8<<24) | (equipo<<12) | (ranura<<4) | parte
                    parte 0 = kit PC (shirt.png/all.png), 2 = guantes (64x128). Bytes PNG.
  type 9 KIT_CFG    id = (9<<24) | (equipo<<12) | (ranura<<4)
                    config.txt original del kit, tal cual (kits.c lo parsea igual que un mod).
  type 10 KIT_ASSET id = (10<<24) | (equipo<<12) | (ranura<<4) | rol
                    rol 0 fuente (font.png), 1 numeros (numbers), 2 paleta shirt,
                    3 paleta shorts, 4 mascara, 5 overlay. Bytes PNG.

Comandos:
  build   SALIDA.p6pak --gdb FUENTE [--gdb FUENTE ...] [--teams-file FICHERO]
          [--teams 64,69] [--quiet] [--strict]
  verify  PAK --gdb FUENTE [...] [--teams-file FICHERO] [--teams ...]
  inspect PAK
  coverage --gdb FUENTE [...] [--teams-file FICHERO]

`--gdb` acepta un GDB.zip (con GDB/uni/map.txt o uni/map.txt) o una carpeta con
uni/map.txt.  Se puede repetir: la primera fuente que tenga un equipo/ranura gana.
"""
import argparse
import io
import os
import posixpath
import re
import struct
import sys
import zipfile

try:
    from PIL import Image
except ImportError:  # pragma: no cover
    Image = None

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from kits_ps2_pack import read_p6pak, write_p6pak, entry_texture, split_kit_id  # noqa: E402

TYPE_KIT = 7
TYPE_KIT_PNG = 8
TYPE_KIT_CFG = 9
TYPE_KIT_ASSET = 10

SLOTS = ("ga", "gb", "pa", "pb")
PARTS = (0, 2)                 # 0 kit principal, 2 guantes (1 lejos se obtiene al vuelo)
ASSET_NAMES = ("font", "numbers", "shirt_pal", "shorts_pal", "mask", "overlay")
(ROLE_FONT, ROLE_NUMBERS, ROLE_SHIRT_PAL, ROLE_SHORTS_PAL, ROLE_MASK, ROLE_OVERLAY) = range(6)

DEFAULT_TEAMS = os.path.join(ROOT, "tools", "data", "pes6_teams.txt")
PNG_SIG = b"\x89PNG\r\n\x1a\n"


def read_teams(path):
    """Canonical game teams: [(id, abbr, name)] from tools/data/pes6_teams.txt."""
    out = []
    seen = set()
    with open(path, encoding="utf-8") as f:
        for lineno, line in enumerate(f, 1):
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            m = re.match(r"(\d+)\s+(\S+)\s+(.*)$", line)
            if not m:
                raise SystemExit("%s:%d: linea sin id/abrev/nombre" % (path, lineno))
            tid = int(m.group(1))
            if tid in seen:
                raise SystemExit("%s:%d: equipo %d duplicado" % (path, lineno, tid))
            if not (0 <= tid <= 276):
                raise SystemExit("%s:%d: id de equipo fuera de 0..276" % (path, lineno))
            seen.add(tid)
            out.append((tid, m.group(2), m.group(3).strip()))
    out.sort()
    if [x[0] for x in out] != list(range(277)):
        miss = [i for i in range(277) if i not in seen]
        raise SystemExit("%s: faltan ids de la tabla del juego: %s" % (path, miss[:20]))
    return out


def trim_value(v):
    v = v.strip(" \t\r\n")
    if v.startswith('"'):
        end = v.find('"', 1)
        if end > 0:
            return v[1:end]
    return v


def parse_cfg(text, kitname):
    """Mismas claves que cfg_line() de kits.c; guarda el ultimo valor de cada una."""
    d = {}
    for raw in text.splitlines():
        line = raw.split("#", 1)[0]
        if "=" not in line:
            continue
        k, v = line.split("=", 1)
        k = k.strip()
        if not k:
            continue
        v = trim_value(v)
        if not v:
            continue
        d[k] = v
        if k.startswith("shorts.num-pal.") and k[len("shorts.num-pal."):] == kitname:
            d["shorts.num-pal"] = v
    return d


def resolve_rel(slot_dir, rel):
    """Ruta relativa al directorio de la ranura (como mod_path de kits.c), dentro de uni/."""
    rel = rel.replace("\\", "/")
    base = slot_dir.rstrip("/")
    if rel.startswith("/"):
        rel = rel.lstrip("/")
    p = posixpath.normpath(base + "/" + rel)
    if p == "." or p.startswith("../") or p == "..":
        return None
    return p


class Source:
    """GDB/uni de PC: un zip o una carpeta con map.txt + carpetas de kits."""

    def __init__(self, path):
        self.path = path
        self.is_zip = zipfile.is_zipfile(path)
        self.zip = None
        self.lower = {}
        if os.path.isdir(path):
            root = path
            if not os.path.isfile(os.path.join(root, "map.txt")):
                for cand in ("uni", "GDB/uni", "GDB"):
                    if os.path.isfile(os.path.join(root, cand, "map.txt")):
                        root = os.path.join(root, cand)
                        break
            self.root = root
            for base, _dirs, files in os.walk(root):
                for n in files:
                    rel = os.path.relpath(os.path.join(base, n), root).replace(os.sep, "/")
                    self.lower[rel.lower()] = rel
        elif self.is_zip:
            self.zip = zipfile.ZipFile(path)
            names = self.zip.namelist()
            prefix = None
            for cand in ("GDB/uni/", "uni/"):
                if cand + "map.txt" in names:
                    prefix = cand
                    break
            if prefix is None:
                # aceptar mayusculas/minusculas en el prefijo
                for n in names:
                    ln = n.lower()
                    if ln.endswith("/uni/map.txt"):
                        prefix = n[:-len("map.txt")]
                        break
                    if ln == "uni/map.txt":
                        prefix = n[:-len("map.txt")]
                        break
            if prefix is None:
                raise SystemExit("%s: no tiene uni/map.txt" % path)
            self.prefix = prefix
            self.prefix_l = prefix.lower()
            for n in names:
                if not n.startswith(prefix) or n.endswith("/"):
                    continue
                rel = n[len(prefix):]
                self.lower[rel.lower()] = rel
        else:
            raise SystemExit("%s: no es un zip ni una carpeta" % path)
        self.map = self._read_map()

    def _read_map(self):
        txt = self.read("map.txt").decode("latin-1", "replace")
        out = {}
        for lineno, line in enumerate(txt.splitlines(), 1):
            line = line.split("#", 1)[0].strip()
            if not line or not line[0].isdigit():
                continue
            m = re.match(r"(\d+)\s*,\s*\"?([^\"]+)\"?", line)
            if not m:
                continue
            tid = int(m.group(1))
            folder = m.group(2).strip().replace("\\", "/").rstrip("/")
            if tid in out:
                raise SystemExit("%s:%d: equipo %d duplicado en map.txt" % (self.path, lineno, tid))
            out[tid] = folder
        return out

    def exists(self, rel):
        return rel.lower() in self.lower

    def actual(self, rel):
        return self.lower.get(rel.lower())

    def read(self, rel):
        a = self.actual(rel)
        if a is None:
            raise KeyError(rel)
        if self.zip is not None:
            return self.zip.read(self.prefix + a)
        return open(os.path.join(self.root, a), "rb").read()


def png_supported(data):
    """Lo que acepta el decodificador PNG de runtime/common/png.c: 8 bits (o paleta >=1 bit),
    8-bit grey/RGB/palette/RGBA, sin entrelazar."""
    if len(data) < 33 or data[:8] != PNG_SIG:
        return False
    depth, ctype, _comp, _filt, interlace = data[24], data[25], data[26], data[27], data[28]
    if ctype not in (0, 2, 3, 4, 6) or interlace != 0:
        return False
    return depth == 8 or (ctype == 3 and depth >= 1)


def file_png(src, rel, notes, what):
    """Lee una imagen del GDB. PNG soportado por png.c: bytes exactos. PNG entrelazado o
    de profundidad no soportada y BMP: se reescribe sin perdida a PNG 8 bits sin entrelazar
    (las paletas se guardan como PNG de paleta para no cambiar su indice/alfa)."""
    p = src.actual(rel)
    if p is None:
        return None, None
    data = src.read(rel)
    if data[:8] == PNG_SIG:
        if png_supported(data):
            return p, data
        if Image is None:
            raise SystemExit("se necesita Pillow para convertir %s" % rel)
        im = Image.open(io.BytesIO(data))
        out = io.BytesIO()
        if im.mode == "P":
            im.save(out, format="PNG")
        else:
            im.convert("RGBA").save(out, format="PNG")
        notes.append("normalizado PNG (entrelazado/profundidad): %s" % p)
        return p, out.getvalue()
    if p.lower().endswith(".bmp"):
        if Image is None:
            raise SystemExit("se necesita Pillow para convertir %s" % rel)
        im = Image.open(io.BytesIO(data)).convert("RGBA")
        out = io.BytesIO()
        im.save(out, format="PNG")
        notes.append("convertido BMP->PNG: %s" % p)
        return p, out.getvalue()
    raise SystemExit("%s: %s no es PNG ni BMP" % (what, p))


def find_first(src, candidates, notes, what):
    for rel in candidates:
        for ext in (".png", ".bmp"):
            cand = rel + ext
            if src.exists(cand):
                return file_png(src, cand, notes, what)
    return None, None


def collect_team_slot(src, team, sl, slot, folder, notes, missing):
    """Devuelve {clave: payload} y cfg para un equipo/ranura (sl = 0..3)."""
    base = "%s/%s" % (folder, slot)
    cfg_rel = base + "/config.txt"
    cfg_text = None
    cfg = {}
    if src.exists(cfg_rel):
        cfg_text = src.read(cfg_rel)
        cfg = parse_cfg(cfg_text.decode("latin-1", "replace"), slot)
    else:
        missing["cfg"].append((team, slot))

    out = {}
    shirt_folder = cfg.get("shirt.folder", "").replace("\\", "/").strip("/")
    kit_base = base + ("/" + shirt_folder if shirt_folder else "")
    _p, png = find_first(src, [kit_base + "/shirt", kit_base + "/all"], notes,
                         "kit %d %s" % (team, slot))
    if png is None:
        missing["kit"].append((team, slot))
        return out, None
    out[(TYPE_KIT_PNG, team, sl, 0)] = png

    # guantes solo para porteros (ga/gb); los de campo no los pide el GE
    if sl < 2:
        _p, png = find_first(src, [base + "/shirt-gloves", base + "/all-gloves", base + "/gloves"],
                             notes, "guantes %d %s" % (team, slot))
        if png is not None:
            out[(TYPE_KIT_PNG, team, sl, 2)] = png
        else:
            missing["gloves"].append((team, slot))

    if cfg_text is None:
        return out, cfg

    out[(TYPE_KIT_CFG, team, sl, 0)] = cfg_text

    # fuente del nombre (letras)
    _p, png = find_first(src, [base + "/font", base + "/name", base + "/letters"], notes,
                         "fuente %d %s" % (team, slot))
    if png is not None:
        out[(TYPE_KIT_ASSET, team, sl, ROLE_FONT)] = png
    else:
        missing["font"].append((team, slot))

    def add_ref(role, rel, label, fallback_mask=False):
        if not rel:
            return
        path = resolve_rel(base, rel)
        if path is None or not src.exists(path):
            if fallback_mask:
                mp = resolve_rel("masks", rel)
                if mp is not None and src.exists(mp):
                    path = mp
                else:
                    missing[label].append((team, slot, rel))
                    return
            else:
                missing[label].append((team, slot, rel))
                return
        _p, png = file_png(src, path, notes, "%s %d %s" % (label, team, slot))
        if png is not None:
            out[(TYPE_KIT_ASSET, team, sl, role)] = png

    # numeros: config.txt -> ruta relativa; si no, numbers.png de la ranura
    if "numbers" in cfg:
        add_ref(ROLE_NUMBERS, cfg["numbers"], "numbers")
    else:
        _p, png = find_first(src, [base + "/numbers"], notes, "numbers %d %s" % (team, slot))
        if png is not None:
            out[(TYPE_KIT_ASSET, team, sl, ROLE_NUMBERS)] = png
        else:
            missing["numbers"].append((team, slot, "numbers.png"))

    if "shirt.num-pal" in cfg:
        add_ref(ROLE_SHIRT_PAL, cfg["shirt.num-pal"], "shirt_pal")
    if "shorts.num-pal" in cfg:
        add_ref(ROLE_SHORTS_PAL, cfg["shorts.num-pal"], "shorts_pal")
    if "mask" in cfg:
        add_ref(ROLE_MASK, cfg["mask"], "mask", fallback_mask=True)
    if "overlay" in cfg:
        add_ref(ROLE_OVERLAY, cfg["overlay"], "overlay")
    return out, cfg


def collect(sources, game_ids, selected=None, quiet=False):
    """Reune todas las entradas de todas las fuentes para los equipos del juego."""
    entries = {}
    covered_slots = set()          # (team, sl) ya con kit principal
    covered_teams = set()
    missing = {k: [] for k in ("kit", "cfg", "gloves", "font", "numbers", "shirt_pal",
                               "shorts_pal", "mask", "overlay")}
    notes = []
    ignored = set()
    active_ids = game_ids if selected is None else (game_ids & selected)
    for src in sources:
        for team, folder in sorted(src.map.items()):
            if team not in game_ids:
                ignored.add((team, folder))
                continue
            if team not in active_ids:
                continue
            for sl in range(4):
                if (team, sl) in covered_slots:
                    continue
                got, _cfg = collect_team_slot(src, team, sl, SLOTS[sl], folder, notes, missing)
                if not got:
                    continue
                entries.update(got)
                covered_slots.add((team, sl))
                covered_teams.add(team)
    missing_teams = sorted(active_ids - covered_teams)
    partial = [(t, [SLOTS[s] for s in range(4) if (t, s) not in covered_slots])
               for t in sorted(covered_teams)
               if any((t, s) not in covered_slots for s in range(4))]
    report = dict(teams=len(covered_teams), kits=len(covered_slots), entries=len(entries),
                  missing_teams=missing_teams, partial=partial, ignored=sorted(ignored),
                  missing=missing, notes=notes, sources=[s.path for s in sources])
    if not quiet:
        print("fuentes: %s" % ", ".join(report["sources"]))
        print("equipos del juego con kit: %d/%d; ranuras con kit: %d; entradas: %d" %
              (len(covered_teams), len(active_ids), len(covered_slots), len(entries)))
        if ignored:
            print("equipos del GDB que no existen en el juego (ignorados): %d %s" %
                  (len(ignored), [i[0] for i in sorted(ignored)][:30]))
        if partial:
            print("equipos del juego con ranuras sin kit: %s" % partial[:20])
        if missing_teams:
            print("equipos del juego sin kit PC en las fuentes: %d %s" %
                  (len(missing_teams), missing_teams[:40]))
        for k, v in sorted(missing.items()):
            if v and k not in ("kit",):
                print("falta %s: %d %s" % (k, len(v), v[:8]))
        if notes:
            print("notas: %d (%s)" % (len(notes), "; ".join(notes[:4])))
    return entries, report


def pak_id(kind, team, slot, role=0):
    return (kind << 24) | (team << 12) | (slot << 4) | role


def write_pak(path, entries):
    rows = []
    for (typ, team, slot, role), payload in entries.items():
        rows.append((pak_id(typ, team, slot, role), typ, 0, len(payload), payload))
    return write_p6pak(path, rows)


def split_entry_id(eid):
    typ = eid >> 24
    return typ, (eid >> 12) & 0xFFF, (eid >> 4) & 0xF, eid & 0xF


def decode_pak_image(ent):
    if ent["type"] == TYPE_KIT:
        w, h, pal, idx = entry_texture(ent)
        return w, h, "P6TX"
    if ent["type"] in (TYPE_KIT_PNG, TYPE_KIT_ASSET):
        b = ent["payload"]
        if len(b) < 33 or b[:8] != PNG_SIG:
            raise ValueError("entrada %08X no es PNG" % ent["id"])
        if Image is not None:
            im = Image.open(io.BytesIO(b))
            return im.size[0], im.size[1], im.mode
        w, h = struct.unpack(">II", b[16:24])
        return w, h, "?"
    if ent["type"] == TYPE_KIT_CFG:
        return 0, 0, "cfg"
    raise ValueError("tipo %d desconocido en %08X" % (ent["type"], ent["id"]))


def cmd_build(a):
    game = read_teams(a.teams_file)
    game_ids = {x[0] for x in game}
    selected = None
    if a.teams:
        selected = {int(x) for x in a.teams.split(",") if x.strip()}
        bad = sorted(selected - game_ids)
        if bad:
            raise SystemExit("equipos fuera de la tabla del juego: %s" % bad)
    sources = [Source(p) for p in a.gdb]
    entries, report = collect(sources, game_ids, selected=selected, quiet=a.quiet)
    if not entries:
        raise SystemExit("no hay ningun kit que escribir")
    total = write_pak(a.output, entries)
    print("escrito %s: %d bytes, %d entradas" % (a.output, total, len(entries)))
    if a.strict and (report["missing_teams"] or report["partial"]):
        raise SystemExit("--strict: faltan equipos o ranuras del juego")
    return 0


def cmd_verify(a):
    game = read_teams(a.teams_file)
    game_ids = {x[0] for x in game}
    selected = None
    if a.teams:
        selected = {int(x) for x in a.teams.split(",") if x.strip()}
    sources = [Source(p) for p in a.gdb]
    expected, _report = collect(sources, game_ids, selected=selected, quiet=True)
    ents = read_p6pak(a.pak)
    by_id = {}
    counts = {}
    for e in ents:
        if e["id"] in by_id:
            raise SystemExit("entrada duplicada %08X" % e["id"])
        by_id[e["id"]] = e
        counts[e["type"]] = counts.get(e["type"], 0) + 1
        typ, team, slot, role = split_entry_id(e["id"])
        if typ not in (TYPE_KIT, TYPE_KIT_PNG, TYPE_KIT_CFG, TYPE_KIT_ASSET):
            raise SystemExit("tipo desconocido %d en %08X" % (typ, e["id"]))
        if team not in game_ids or slot >= 4:
            raise SystemExit("entrada %08X no es de un equipo del juego" % e["id"])
        if typ == TYPE_KIT_PNG:
            if role not in (0, 1, 2):
                raise SystemExit("parte de kit invalida %d en %08X" % (role, e["id"]))
        elif typ == TYPE_KIT_CFG:
            if role != 0:
                raise SystemExit("rol no cero en CFG %08X" % e["id"])
        elif typ == TYPE_KIT_ASSET:
            if role >= len(ASSET_NAMES):
                raise SystemExit("rol de asset invalido %d en %08X" % (role, e["id"]))
        if e["flags"] & 1:
            raise SystemExit("entrada nueva %08X comprimida (no se espera)" % e["id"])
        if e["reserved"] != len(e["payload"]):
            raise SystemExit("reserved %d != payload %d en %08X" %
                             (e["reserved"], len(e["payload"]), e["id"]))
        if typ == TYPE_KIT_CFG:
            try:
                e["payload"].decode("latin-1")
            except Exception as ex:
                raise SystemExit("config ilegible %08X: %s" % (e["id"], ex))
        else:
            try:
                w, h, mode = decode_pak_image(e)
            except Exception as ex:
                raise SystemExit("imagen invalida %08X: %s" % (e["id"], ex))
            if typ == TYPE_KIT_PNG and role == 2 and (w, h) != (64, 128):
                raise SystemExit("guantes %08X miden %dx%d, esperado 64x128" % (e["id"], w, h))
            if typ == TYPE_KIT_ASSET and role == ROLE_FONT and (w, h) != (256, 64):
                raise SystemExit("fuente %08X mide %dx%d, esperado 256x64" % (e["id"], w, h))
    want = {pak_id(*k): v for k, v in expected.items()}
    if set(want) != set(by_id):
        only_pak = sorted(set(by_id) - set(want))
        only_src = sorted(set(want) - set(by_id))
        raise SystemExit("difieren las entradas: solo PAK %s; solo fuente %s" %
                         (["%08X" % x for x in only_pak[:10]], ["%08X" % x for x in only_src[:10]]))
    for eid, payload in want.items():
        if by_id[eid]["payload"] != payload:
            raise SystemExit("payload distinto en %08X" % eid)
    print("verify PASS: %d entradas (%d KIT_PNG, %d CFG, %d ASSET, %d KIT legado); "
          "payload identico a lo generado desde las fuentes PC (PNG exacto o normalizado sin "
          "perdida; BMP->PNG)" %
          (len(ents), counts.get(TYPE_KIT_PNG, 0), counts.get(TYPE_KIT_CFG, 0),
           counts.get(TYPE_KIT_ASSET, 0), counts.get(TYPE_KIT, 0)))
    return 0


def cmd_inspect(a):
    ents = read_p6pak(a.pak)
    counts = {}
    teams = set()
    slots = set()
    teams_with_kit = set()
    assets = {}
    parts = {}
    dims = {}
    for e in ents:
        typ, team, slot, role = split_entry_id(e["id"])
        counts[typ] = counts.get(typ, 0) + 1
        teams.add(team)
        slots.add(slot)
        if typ == TYPE_KIT_PNG:
            parts[role] = parts.get(role, 0) + 1
            if role == 0:
                teams_with_kit.add(team)
        elif typ == TYPE_KIT_ASSET:
            assets[role] = assets.get(role, 0) + 1
        w, h, mode = decode_pak_image(e)
        if typ in (TYPE_KIT_PNG, TYPE_KIT_ASSET):
            key = (typ, role, w, h)
            dims[key] = dims.get(key, 0) + 1
            if typ == TYPE_KIT_PNG and role == 2 and (w, h) != (64, 128):
                raise SystemExit("guantes %08X miden %dx%d" % (e["id"], w, h))
            if typ == TYPE_KIT_ASSET and role == ROLE_FONT and (w, h) != (256, 64):
                raise SystemExit("fuente %08X mide %dx%d" % (e["id"], w, h))
    print("P6PAK %s: %d entradas, %d bytes" % (a.pak, len(ents), os.path.getsize(a.pak)))
    print("  tipos: KIT(PS2)=%d KIT_PNG(PC)=%d CFG=%d ASSET=%d" %
          (counts.get(TYPE_KIT, 0), counts.get(TYPE_KIT_PNG, 0), counts.get(TYPE_KIT_CFG, 0),
           counts.get(TYPE_KIT_ASSET, 0)))
    print("  equipos con kit: %d (min %d, max %d); ranuras con kit: %d; partes: kit=%d guantes=%d" %
          (len(teams_with_kit), min(teams_with_kit) if teams_with_kit else -1,
           max(teams_with_kit) if teams_with_kit else -1,
           len({(split_entry_id(e["id"])[1], split_entry_id(e["id"])[2]) for e in ents
                if e["type"] == TYPE_KIT_PNG and split_entry_id(e["id"])[3] == 0}),
           parts.get(0, 0), parts.get(2, 0)))
    print("  assets: " + ", ".join("%s=%d" % (ASSET_NAMES[k], assets.get(k, 0))
                                    for k in sorted(assets)))
    print("  CRC y cabeceras: ok")
    return 0


def cmd_coverage(a):
    game = read_teams(a.teams_file)
    game_ids = {x[0] for x in game}
    names = {x[0]: x[2] for x in game}
    sources = [Source(p) for p in a.gdb]
    _entries, report = collect(sources, game_ids)
    print("cobertura: %d/%d equipos del juego con kit PC; %d ranuras" %
          (report["teams"], len(game_ids), report["kits"]))
    if report["partial"]:
        print("equipos con ranuras sin kit: " +
              ", ".join("%d %s (%s)" % (t, names.get(t, "?"), "/".join(s)) for t, s in report["partial"]))
    if report["missing_teams"]:
        print("equipos del juego sin kit PC: " +
              ", ".join("%d %s" % (t, names.get(t, "?")) for t in report["missing_teams"]))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)

    s = sp.add_parser("build", help="escribe el P6PAK de kits PC de los equipos del juego")
    s.add_argument("output", help="kits.p6pak de salida")
    s.add_argument("--gdb", action="append", required=True,
                   help="GDB.zip o carpeta GDB con uni/map.txt (se puede repetir)")
    s.add_argument("--teams-file", default=DEFAULT_TEAMS,
                   help="lista canonica del juego (por defecto tools/data/pes6_teams.txt)")
    s.add_argument("--teams", help="solo estos ids de equipo (p. ej. 64,69), util para pruebas")
    s.add_argument("--quiet", action="store_true", help="sin resumen")
    s.add_argument("--strict", action="store_true", help="falla si falta algun equipo del juego")

    s = sp.add_parser("verify", help="comprueba el PAK contra las fuentes PC byte a byte")
    s.add_argument("pak", help="kits.p6pak")
    s.add_argument("--gdb", action="append", required=True, help="GDB.zip o carpeta GDB")
    s.add_argument("--teams-file", default=DEFAULT_TEAMS, help="lista canonica del juego")
    s.add_argument("--teams", help="solo estos ids de equipo")

    s = sp.add_parser("inspect", help="resume tipos, equipos, ranuras y assets del PAK")
    s.add_argument("pak", help="kits.p6pak")

    s = sp.add_parser("coverage", help="informa equipos del juego cubiertos y faltantes")
    s.add_argument("--gdb", action="append", required=True, help="GDB.zip o carpeta GDB")
    s.add_argument("--teams-file", default=DEFAULT_TEAMS, help="lista canonica del juego")

    a = ap.parse_args(argv)
    if a.cmd == "build":
        return cmd_build(a)
    if a.cmd == "verify":
        return cmd_verify(a)
    if a.cmd == "inspect":
        return cmd_inspect(a)
    return cmd_coverage(a)


if __name__ == "__main__":
    raise SystemExit(main())
