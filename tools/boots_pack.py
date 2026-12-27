#!/usr/bin/env python3
"""Empaqueta botines de Kitserver (GDB/boots) en `assets/boots.p6pak` (P6PAK v1, docs/90).

El runtime ya no carga PNG sueltos ni `mods/boots/map.txt`: lee este unico contenedor.
Formato (P6PAK v1, entradas nuevas, flags=0, CRC32):
  type 13 BOOT_TEX  id = (13 << 24) | boot_id
                    payload = PNG 256x128 RGBA con el panel del botin repetido tres veces
                    (el juego elige el panel con la escala/desplazamiento de UV del GE).
  type 14 BOOT_MAP  id = (14 << 24) | player_id
                    payload = u32 little-endian boot_id.

El PNG de origen (170x256 o multiplo como en Kitserver; 256x256 tambien vale) se compone
igual que hacia runtime/common/boots.c: se lleva a 256x128 (k hasta 4) y se copia el panel
tres veces.

Comandos:
  build   SALIDA.p6pak --gdb FUENTE [--players playerlist.txt]
          FUENTE es una carpeta con map.txt (o boots/map.txt) o un GDB.zip con GDB/boots/map.txt.
          --players resuelve nombres del mapa ("Henry,...") a IDs; sin el solo se aceptan IDs.
  inspect PAK
          resume texturas, asignaciones y valida el PNG (256x128).

Ejemplo con el GDB real del telefono:
  python3 tools/boots_pack.py build data/boots.p6pak \
      --gdb /storage/emulated/0/PSP/PLUGINS/pes6_kitserver/GDB/boots \
      --players /storage/emulated/0/PES6Recomp/config/playerlist.txt
  python3 tools/boots_pack.py inspect data/boots.p6pak
"""
import argparse
import io
import os
import re
import struct
import sys
import unicodedata
import zipfile

try:
    from PIL import Image
except ImportError:
    sys.exit("needs Pillow (pip install pillow)")

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kits_ps2_pack import read_p6pak, write_p6pak  # noqa: E402

TYPE_BOOT_TEX = 13
TYPE_BOOT_MAP = 14
PNG_SIG = b"\x89PNG\r\n\x1a\n"


def norm_name(s):
    s = unicodedata.normalize("NFKD", s)
    s = "".join(c for c in s if not unicodedata.combining(c))
    return re.sub(r"[^a-z0-9]", "", s.lower())


def read_playerlist(path):
    names = {}
    if not path:
        return names
    for line in open(path, encoding="utf-8", errors="replace"):
        line = line.strip().lstrip("\ufeff")
        if not line:
            continue
        m = re.match(r"(\d+)\s*:\s*(.+)", line)
        if m:
            names.setdefault(norm_name(m.group(2)), int(m.group(1)))
    return names


class GdbSource:
    """Carpeta o GDB.zip con un boots/map.txt (o map.txt en la raiz)."""
    def __init__(self, path):
        self.zip = None
        self.root = None
        self.names = {}
        if zipfile.is_zipfile(path):
            self.zip = zipfile.ZipFile(path)
            for n in self.zip.namelist():
                self.names[n.replace("\\", "/")] = n
            cands = [n for n in self.names if n.lower().endswith("boots/map.txt")]
            if not cands:
                cands = [n for n in self.names if n.lower() == "map.txt"]
            if not cands:
                raise SystemExit("%s: no contiene boots/map.txt" % path)
            self.map_path = sorted(cands)[0]
            self.prefix = self.map_path[:-len("map.txt")]
        else:
            root = path
            if not os.path.isfile(os.path.join(root, "map.txt")):
                alt = os.path.join(root, "boots", "map.txt")
                if os.path.isfile(alt):
                    root = os.path.join(root, "boots")
            if not os.path.isfile(os.path.join(root, "map.txt")):
                raise SystemExit("%s: no es carpeta con map.txt ni GDB.zip con boots/map.txt" % path)
            self.root = root
            self.map_path = "map.txt"
            self.prefix = ""

    def read(self, rel):
        rel = rel.replace("\\", "/").lstrip("/")
        if self.zip is not None:
            key = self.names.get(self.prefix + rel)
            if key is None:
                # mapas de Kitserver usan a veces carpeta Players/ con mayusculas distintas
                low = (self.prefix + rel).lower()
                for n, real in self.names.items():
                    if n.lower() == low:
                        key = real
                        break
            if key is None:
                raise FileNotFoundError(rel)
            return self.zip.read(key)
        p = os.path.join(self.root, *rel.split("/"))
        return open(p, "rb").read()

    def map_text(self):
        return self.read("map.txt").decode("utf-8-sig", "replace")

    def has(self, rel):
        try:
            self.read(rel)
            return True
        except (FileNotFoundError, OSError, KeyError):
            return False


def compose_boot(data):
    """PNG (170x256 o multiplo; tambien 256x256) -> PNG 256x128 RGBA con 3 paneles iguales.
    Misma geometria que el antiguo boots.c (y que shrink): k=clamp(h/128,1,4)."""
    try:
        im = Image.open(io.BytesIO(data)).convert("RGBA")
    except Exception as e:
        raise ValueError("PNG ilegible: %s" % e)
    w, h = im.size
    if h < 64 or w < h * 170 // 256:
        raise ValueError("imagen %dx%d demasiado pequena (minimo 170x256)" % (w, h))
    px = im.load()
    k = max(1, min(4, h // 128))
    pw = 85 * k
    sw = (h * 170 + 128) // 256
    cw, ch = 256 * k, 128 * k
    out = Image.new("RGBA", (256, 128))
    op = out.load()
    for y in range(128):
        cy = (2 * y + 1) * ch // (2 * 128)
        sy = (2 * cy + 1) * h // (2 * ch)
        for x in range(256):
            cx = (2 * x + 1) * cw // (2 * 256)
            u = cx % pw if cx < 3 * pw else pw - 1
            sx = (2 * u + 1) * sw // (2 * pw)
            op[x, y] = px[sx, sy]
    b = io.BytesIO()
    out.save(b, format="PNG")
    return b.getvalue()


def parse_map(text, src, names):
    """Devuelve [(player_id, filename)] en orden; el primero de cada jugador gana."""
    rules, seen = [], set()
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#") or line.startswith(";"):
            continue
        if "," not in line:
            continue
        a, b = line.split(",", 1)
        a = a.strip().strip('"')
        b = b.strip()
        if b.startswith('"'):
            b = b[1:].split('"', 1)[0]
        else:
            b = b.split(",", 1)[0].strip()
        if not a or not b:
            continue
        b = b.replace("\\", "/")
        if ".." in b.split("/"):
            print("aviso: ruta no permitida %r; linea ignorada" % b, file=sys.stderr)
            continue
        if re.fullmatch(r"\d+", a):
            pid = int(a)
        else:
            pid = names.get(norm_name(a), -1)
            if pid < 0:
                print("aviso: jugador %r sin ID (usa --players playerlist.txt); linea ignorada" % a,
                      file=sys.stderr)
                continue
        if not (0 < pid < 8192):
            print("aviso: id de jugador fuera de rango: %s" % a, file=sys.stderr)
            continue
        if pid in seen:
            print("aviso: jugador %d repetido; gana la primera linea" % pid, file=sys.stderr)
            continue
        seen.add(pid)
        rules.append((pid, b))
    return rules


def load_boot_png(src, rel, cache, notes):
    key = rel.replace("\\", "/")
    if key in cache:
        return cache[key]
    data = src.read(key)
    png = compose_boot(data)
    cache[key] = png
    notes.append(key)
    return png


def cmd_build(a):
    src = GdbSource(a.gdb)
    names = read_playerlist(a.players)
    rules = parse_map(src.map_text(), src, names)
    if not rules:
        raise SystemExit("el mapa no tiene jugadores con botin")
    notes, cache = [], {}
    used = {}
    rows = []
    skipped = 0
    # IDs de textura ordenados por nombre de archivo como en el mapa (determinista)
    files = sorted({f for _, f in rules}, key=lambda s: s.lower())
    for rel in files:
        if not src.has(rel):
            print("aviso: falta %s; se omite" % rel, file=sys.stderr)
            continue
        try:
            png = load_boot_png(src, rel, cache, notes)
        except Exception as e:
            print("aviso: %s: %s; se omite" % (rel, e), file=sys.stderr)
            continue
        bid = len(used) + 1
        used[rel] = bid
        rows.append(((TYPE_BOOT_TEX << 24) | bid, TYPE_BOOT_TEX, 0, 0, png))
    if not rows:
        raise SystemExit("no hay ninguna textura de botin utilizable")
    nmap = 0
    for pid, rel in rules:
        bid = used.get(rel)
        if bid is None:
            skipped += 1
            continue
        rows.append(((TYPE_BOOT_MAP << 24) | pid, TYPE_BOOT_MAP, 0, 0, struct.pack("<I", bid)))
        nmap += 1
    if not nmap:
        raise SystemExit("no queda ningun jugador con textura valida")
    nbytes = write_p6pak(a.output, rows)
    print("escrito %s: %d bytes, %d textura(s), %d jugador(es)%s" %
          (a.output, nbytes, len(rows) - nmap, nmap,
           " (%d lineas omitidas)" % skipped if skipped else ""))


def cmd_inspect(a):
    ents = read_p6pak(a.pak)
    tex = {}
    maps = []
    for e in ents:
        typ, eid = e["type"], e["id"]
        if typ == TYPE_BOOT_TEX:
            if (eid >> 24) != TYPE_BOOT_TEX or e["flags"]:
                raise SystemExit("entrada BOOT_TEX invalida: %08X" % eid)
            b = e["payload"]
            if not b.startswith(PNG_SIG):
                raise SystemExit("BOOT_TEX %08X no es PNG" % eid)
            im = Image.open(io.BytesIO(b))
            if im.size != (256, 128):
                raise SystemExit("BOOT_TEX %08X mide %dx%d (se esperaba 256x128)" % (eid, *im.size))
            tex[eid & 0xFFFFFF] = im.size
        elif typ == TYPE_BOOT_MAP:
            if (eid >> 24) != TYPE_BOOT_MAP or len(e["payload"]) != 4:
                raise SystemExit("entrada BOOT_MAP invalida: %08X" % eid)
            maps.append((eid & 0xFFFFFF, struct.unpack_from("<I", e["payload"])[0]))
        else:
            raise SystemExit("tipo de entrada inesperado: %d" % typ)
    for pid, bid in maps:
        if bid not in tex:
            raise SystemExit("jugador %d apunta a textura %u inexistente" % (pid, bid))
    print("P6PAK %s: %d textura(s) de botin 256x128, %d jugador(es)" % (a.pak, len(tex), len(maps)))
    for bid in sorted(tex):
        print("  boot %u: PNG 256x128" % bid)
    for pid, bid in sorted(maps):
        print("  jugador %d -> boot %u" % (pid, bid))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build", help="empaqueta un GDB/boots en SALIDA.p6pak")
    b.add_argument("output")
    b.add_argument("--gdb", required=True, help="carpeta boots/ o GDB.zip")
    b.add_argument("--players", help="playerlist.txt para resolver nombres del mapa")
    b.set_defaults(fn=cmd_build)
    i = sub.add_parser("inspect", help="valida y resume un boots.p6pak")
    i.add_argument("pak")
    i.set_defaults(fn=cmd_inspect)
    a = ap.parse_args()
    return a.fn(a) or 0


if __name__ == "__main__":
    sys.exit(main())
