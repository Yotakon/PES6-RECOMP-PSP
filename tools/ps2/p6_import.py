#!/usr/bin/env python3
"""Importa modelos de estadios de PES 6 PS2 directamente a P6M (con texturas embebidas).

Uso:
  p6_import.py stadiums FUENTE SALIDA [--stadium N ...] [--variant V ...] [--all]
                 [--slots 8,11,...] [--psp-template ULES00476.iso|0_text.afs-PSP]
                 [--shadows-only]
  p6_import.py inspect ARCHIVO.p6m | ARCHIVO.p6pak

SALIDA es un directorio donde se escriben `stadium_XX_slotNN.p6m` (variante 0, dia
despejado) o `stadium_XX_vV_slotNN.p6m` (variantes 1..5), un unico .p6m si solo se genera
un modelo, o un unico .p6pak si acaba en `.p6pak` (contenedor P6PAK v1 `"P6PK"` con
entradas type=2 MESH: id `(2<<24)|(variant<<16)|(stadium<<8)|slot`, payload P6M completo,
CRC32 y alineacion 16 B; lo carga el runtime desde `assets/stadiums.p6pak`).
Variantes PS2: 0 dia despejado, 1 dia lluvia, 2 dia nieve, 3 noche despejado, 4 noche
lluvia, 5 noche nieve. Cada P6M embebe las texturas PS2 referenciadas (RGBA8 en TEX),
conserva secciones/luz horneada/ranuras e incluye el modelo 0 de cielo (textura 0x2718).

Con --psp-template ademas genera `stadium_XX_stad1_main.bin` (estadio PSP directo) aparte.
FUENTE puede ser 0_text.afs de PS2 (AFS\\0) o una ISO de PS2.
Ranuras de archivo: 8 principal (base+8), 11 auxiliares (base+9), 0..7 publico, 9..10 vallas
(base+10, paquete separado del modelo del estadio; las vallas 0x283c..0x286a sin textura
en PS2 quedan con tex=-1 y el runtime las omite, no se sintetizan).
En cada seccion P6M, node = ranura PSP 0..26 del modelo/trozo (base+8 conserva la ranura
del bloque 2; publico base+0..7 va a 14..17; base+9 va a 14..17 segun su lado; vallas base+10
modelo 0/1 -> 21/7) y cat = categoria +0x43 del trozo (subnodo de visibilidad PSP). El
runtime aplica la visibilidad exacta de la tabla de 27 ranuras del juego (docs/69).
"""
import argparse
import hashlib
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as L  # noqa: E402

TYPE_TEX, TYPE_MESH, TYPE_STAD = 1, 2, 6
TYPE_NET = 12              # redes y banderin PSP del estadio/variante (net_textures)
TYPE_CROWD = 11            # banco de cuadros del publico animado (crowd_bank)
TYPE_GRID = 13             # rejilla de cobertura de sombras PS2 (bloque 3 subbloque 2)
TYPE_BLOB = 14             # blob de clima/sombras PS2 (bloque 3 subbloque 4, 416 B)
SECTOR = 2048


# ---- contenedor P6PAK v1 ("P6PK", docs/56 y docs/80) --------------------------
def p6pak_mesh_id(stadium, variant, slot):
    """Id P6PAK de una malla P6M de estadio: type=2 MESH, variante/estadio/ranura.

    La variante 0 conserva la convencion antigua `(2<<24)|(stadium<<8)|slot`.
    """
    if not (0 <= stadium <= 255 and 0 <= variant <= 255 and 0 <= slot <= 255):
        raise ValueError("id P6PAK fuera de rango: stadium=%r variant=%r slot=%r" %
                         (stadium, variant, slot))
    return (TYPE_MESH << 24) | ((variant & 0xFF) << 16) | ((stadium & 0xFF) << 8) | (slot & 0xFF)


def write_p6pak(path, entries):
    """Escribe un P6PAK v1 determinista: `entries` = [(id, type, payload_bytes), ...].

    Cabecera 16 B (`"P6PK"`, version=1, n, reservado), indice n*32 B con CRC32 y payload
    alineado a 16 B, igual que `tools/logos_pack.py` / `runtime/common/logos.c`.
    """
    rows = []
    seen = set()
    for eid, typ, payload in entries:
        if eid in seen:
            raise ValueError("P6PAK: id duplicado %08X" % eid)
        seen.add(eid)
        rows.append((int(eid), int(typ), bytes(payload)))
    rows.sort(key=lambda r: r[0])
    base_off = 16 + 32 * len(rows)
    body = bytearray()
    pos = base_off
    items = []
    for eid, typ, payload in rows:
        pad = (-pos) & 15
        if pad:
            body += b"\0" * pad
            pos += pad
        off = pos
        body += payload
        pos += len(payload)
        items.append((eid, typ, 0, off, len(payload), zlib.crc32(payload) & 0xFFFFFFFF, 1, 0))
    out = bytearray(struct.pack("<4sIII", b"P6PK", 1, len(items), 0))
    for item in items:
        out += struct.pack("<8I", *item)
    out += body
    parent = os.path.dirname(os.path.abspath(path))
    if parent:
        os.makedirs(parent, exist_ok=True)
    with open(path, "wb") as f:
        f.write(out)
    return len(out)


def read_p6pak(path):
    """Lee y valida un P6PAK v1: lista de dicts {id,type,flags,offset,size,crc,payload}."""
    d = open(path, "rb").read()
    if len(d) < 16 or d[:4] != b"P6PK":
        raise ValueError("%s: no es un P6PAK v1" % path)
    ver, n, _res = struct.unpack_from("<III", d, 4)
    if ver != 1 or n > 4096 or 16 + 32 * n > len(d):
        raise ValueError("%s: cabecera/indice P6PAK invalidos" % path)
    idx_end = 16 + 32 * n
    out = []
    for i in range(n):
        eid, typ, flags, off, size, crc, ev, _res = struct.unpack_from("<8I", d, 16 + 32 * i)
        if ev != 1 or off < idx_end or off + size > len(d):
            raise ValueError("%s: entrada %08X fuera de rango" % (path, eid))
        payload = d[off:off + size]
        if zlib.crc32(payload) & 0xFFFFFFFF != crc:
            raise ValueError("%s: entrada %08X CRC malo" % (path, eid))
        out.append(dict(id=eid, type=typ, flags=flags, offset=off, size=size, crc=crc,
                        payload=payload))
    return out

STAD_NAMES = [
    "Club House", "San Siro", "Catalonia Stadium", "Highbury", "Orange Arena", "Stade Louis II",
    "Old Trafford", "Nakhon Ratchasima", "Estadio Gran Chaco", "Cuito Cuanavale", "Amerigo Atlantis",
    "Delle Alpi", "Stadio Olimpico", "Stadio Ennio Tardini", "Red Cauldron", "Lutecia Park",
    "Massilia Stadium", "Santiago Bernabeu", "Borussia Stadion", "Stockholm Arena", "Magpie Park",
    "Rotterdam Stadion", "Blautraum Stadion", "Diamond Stadium", "Hauptstadtstadion", "Riazor",
    "Estadio Palo", "Nangsoh Stadium", "Kanji Dome", "Dietro Monte Stadium", "Porto Folio",
    "Queens land Park", "Haze Hills", "Kusunoki-Mihama Stadium", "Occhio Del Mar", "Ayase-Nakano Stadium",
]
# tabla de SLES_543.62 0x398F00 & 0xFFFF: 36 estadios x 6 variantes
VARIANT_NAMES = ["day_fine", "day_rain", "day_snow", "night_fine", "night_rain", "night_snow"]
PS2_GROUP = [
    7469, 7480, 7491, 7502, 7513, 7524, 7535, 7546, 7557, 7568, 7579, 7590,
    7601, 7616, 7627, 7638, 7649, 7660, 7671, 7682, 7693, 7704, 7715, 7726,
    7737, 7748, 7759, 7770, 7781, 7792, 7869, 7880, 7891, 7902, 7913, 7924,
    7935, 7946, 7957, 7968, 7979, 7990, 8001, 8012, 8023, 8034, 8045, 8056,
    8067, 8078, 8089, 8100, 8111, 8122, 8133, 8144, 8155, 8166, 8177, 8188,
    8199, 8210, 8221, 8232, 8243, 8254, 8265, 8276, 8287, 8298, 8309, 8320,
    8331, 8342, 8353, 8364, 8375, 8386, 8397, 8408, 8419, 8430, 8441, 8452,
    8529, 8540, 8551, 8562, 8573, 8584, 8595, 8606, 8617, 8628, 8639, 8650,
    8661, 8672, 8683, 8694, 8705, 8716, 8727, 8738, 8749, 8760, 8771, 8782,
    8793, 8804, 8815, 8826, 8837, 8848, 8859, 8870, 8881, 8892, 8903, 8914,
    8925, 8936, 8947, 8958, 8969, 8980, 8991, 9002, 9013, 9024, 9035, 9046,
    9057, 9068, 9079, 9090, 9101, 9112, 9123, 9134, 9145, 9156, 9167, 9178,
    9189, 9200, 9211, 9222, 9233, 9244, 9255, 9266, 9277, 9288, 9299, 9310,
    9321, 9332, 9343, 9354, 9365, 9376, 9387, 9398, 9409, 9420, 9431, 9442,
    6941, 6952, 6963, 6974, 6985, 6996, 7007, 7018, 7029, 7040, 7051, 7062,
    7073, 7084, 7095, 7106, 7117, 7128, 7139, 7150, 7161, 7172, 7183, 7194,
    7205, 7216, 7227, 7238, 7249, 7260, 7271, 7282, 7293, 7304, 7315, 7326,
    7337, 7348, 7359, 7370, 7381, 7392, 7403, 7414, 7425, 7436, 7447, 7458,
]


def u32(b, o=0):
    return struct.unpack_from("<I", b, o)[0]


class Ps2Source:
    """0_text.afs de PS2 o ISO PS2 (solo lectura)."""
    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        if path.lower().endswith(".iso"):
            self.base = self._iso_find_afs()
        else:
            self.base = 0
        self.f.seek(self.base)
        h = self.f.read(8)
        if h[:4] != b"AFS\0":
            raise ValueError("no es un 0_text.afs de PS2 (AFS\\0)")
        self.n = u32(h, 4)
        raw = self.f.read(8 * self.n)
        if len(raw) < 8 * self.n:
            raise ValueError("tabla AFS corta")
        self.ent = [struct.unpack_from("<II", raw, 8 * i) for i in range(self.n)]

    def _iso_read(self, pos, n):
        self.f.seek(pos)
        b = self.f.read(n)
        if len(b) != n:
            raise ValueError("lectura ISO corta")
        return b

    def _iso_dir(self, lba, size, name):
        want = name.upper()
        for sec in range(0, (size + SECTOR - 1) // SECTOR):
            b = self._iso_read((lba + sec) * SECTOR, SECTOR)
            o = 0
            while o < SECTOR and b[o]:
                rec = b[o:o + b[o]]
                nl = rec[32]
                nm = rec[33:33 + nl]
                if nm.endswith(b";1"):
                    nm = nm[:-2]
                if nm.decode("latin1").upper() == want:
                    return struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0]
                o += rec[0]
        raise ValueError("ISO: no encuentro %s" % name)

    def _iso_find_afs(self):
        pvd = self._iso_read(16 * SECTOR, SECTOR)
        if pvd[0] != 1 or pvd[1:6] != b"CD001":
            raise ValueError("no es una ISO9660")
        lba = struct.unpack_from("<I", pvd, 156 + 2)[0]
        size = struct.unpack_from("<I", pvd, 156 + 10)[0]
        try:
            lba, size = self._iso_dir(lba, size, "0_TEXT.AFS")
        except ValueError:
            lba, size = self._iso_dir(lba, size, "0_text.afs")
        return lba * SECTOR

    def entry(self, idx):
        if idx < 0 or idx >= self.n:
            raise IndexError(idx)
        off, size = self.ent[idx]
        if not size:
            return b""
        self.f.seek(self.base + off)
        d = self.f.read(size)
        if len(d) != size:
            raise ValueError("entrada %d corta" % idx)
        return d

    def close(self):
        self.f.close()


def parse_container(d):
    if len(d) < 8:
        return None
    n, eight = struct.unpack_from("<II", d, 0)
    if eight != 8 or n > 1024 or 8 + 4 * n > len(d):
        return None
    offs = list(struct.unpack_from("<%dI" % n, d, 8))
    nz = sorted(set(o for o in offs if o))
    if any(o < 8 + 4 * n or o >= len(d) for o in nz):
        return None
    out = []
    for o in offs:
        if not o:
            out.append(None)
            continue
        nxt = [q for q in nz if q > o]
        out.append(d[o:(nxt[0] if nxt else len(d))])
    return out


def unwrap(raw):
    if len(raw) < 0x20:
        return None
    comp, orig = struct.unpack_from("<II", raw, 4)
    if not orig or comp > len(raw) - 0x20:
        return None
    try:
        d = zlib.decompress(raw[0x20:0x20 + comp])
    except zlib.error:
        return None
    return d if len(d) == orig else None


def _walk_ps2(blob, models, textures, depth=0):
    """Recorre paquetes PS2 (00060000 con N bloques), envolturas zlib y contenedores.

    El paquete principal tiene 5 bloques, pero el paquete auxiliar base+9 (dos bloques:
    modelos + texturas) y otros paquetes anidados usan el mismo contenedor con otro numero
    de bloques; aquí se sigue el arbol real en vez de asumir 5.
    """
    if not blob or len(blob) < 8 or depth > 12:
        return
    if len(blob) >= 0x20 and blob[2] == 1 and blob[3] == 0 and blob[:4] != b"\x00\x06\x00\x00":
        d = unwrap(blob)
        if d is not None:
            _walk_ps2(d, models, textures, depth + 1)
            return
    if blob[:4] == b"\x00\x06\x00\x00":
        sz = u32(blob, 4)
        if 0x20 <= sz <= len(blob) - 0x20:
            c = parse_container(blob[0x20:0x20 + sz])
            if c is not None:
                for bb in c:
                    if bb:
                        _walk_ps2(bb, models, textures, depth + 1)
                return
    c = parse_container(blob)
    if c is not None and any(c):
        for bb in c:
            if bb:
                _walk_ps2(bb, models, textures, depth + 1)
        return
    if blob[:4] == b"\x03\x00\xff\xff":
        models.append(blob)
    elif blob[:4] == b"\x94\x72\x85\x29":
        textures.append(blob)


def entry_tree(raw):
    """(modelos, texturas_raw) de una entrada PS2, en orden de aparicion."""
    models, textures = [], []
    _walk_ps2(raw, models, textures)
    return models, textures


def models_from_package(raw):
    """Modelos de un paquete de estadio (ranuras con 03 00 FF FF)."""
    models, _ = entry_tree(raw)
    return models


def models_from_public(raw):
    """Entrada 00060100 de publico -> lista de modelos (contenedor zlib)."""
    models, _ = entry_tree(raw)
    return models


def models_from_adboards(raw):
    """Entrada base+10 (00060000): modelos de vallas; quita copias identicas."""
    models, _ = entry_tree(raw)
    out = []
    for m in models:
        if m not in out:
            out.append(m)
    return out


def package_occupied_slots(raw):
    """Ranuras no vacias del bloque 2 de un paquete PS2 de estadio (base+8), en orden.

    El paquete principal es un contenedor de 5 bloques; el bloque 2 es {n, 8, offsets[n]}
    (zlib) con una ranura por modelo del estadio. p6_import pierde el indice al aplanar los
    modelos en `models_from_package`, asi que se recupera aqui para conservar en cada
    seccion P6M su ranura PSP destino (docs/69, visibility de estadio).
    """
    try:
        used = u32(raw, 4)
        c = raw[0x20:]
        if len(c) < 0x20 or u32(c, 0) != 5:
            return []
        offs = list(struct.unpack_from("<5I", c, 8))
        fin = used - 0x20 if used else len(c)
        if not (0x20 <= offs[2] < offs[3] <= fin <= len(c)):
            return []
        b = c[offs[2]:offs[3]]
        comp, orig = struct.unpack_from("<II", b, 4)
        dec = zlib.decompress(b[0x20:0x20 + comp])
        if orig and len(dec) != orig:
            return []
        n = u32(dec, 0)
        if n <= 0 or n > 256 or 8 + 4 * n > len(dec):
            return []
        so = struct.unpack_from("<%dI" % n, dec, 8)
        nz = sorted(set(o for o in so if o))
        return [i for i, o in enumerate(so) if o and
                min([q for q in nz if q > o] + [len(dec)]) > o]
    except Exception:
        return []


def public_model_slots(package_slot, nmodels):
    """Ranuras PSP 14..17 de los modelos de publico PS2 (base+0..7).

    `estadio_armar.py --publico`: base+0..3 (modelo 0) = grada este -> PSP 14;
    base+4..7 (modelos 0/1/2) = oeste/sur/norte -> PSP 15/16/17 (mismo orden que los
    modelos de la entrada PS2). Ranuras 14..17 son las gradas superiores de la PSP y su
    visibilidad la copia el juego desde 8..11 (FUN_0882e040).
    """
    if package_slot < 4:
        return [14] * nmodels
    sides = [15, 16, 17]
    return [sides[i] if i < len(sides) else sides[-1] for i in range(nmodels)]


def public_slot_for_bbox(xs, zs):
    """Ranura PSP 14..17 de un trozo de publico por su lado (convencion de estadio_armar):
    este x>0 -> 14, oeste x<0 -> 15, sur z>0 -> 16, norte z<0 -> 17.

    Se usa para el paquete auxiliar PS2 base+9 (publico de gradas superiores; sus modelos
    no vienen separados por lado como base+0..7): cada trozo va a la ranura del lado donde
    esta su caja. El eje dominante del centro de la caja decide el lado en esquinas.
    """
    cx = (min(xs) + max(xs)) * 0.5
    cz = (min(zs) + max(zs)) * 0.5
    if abs(cx) >= abs(cz):
        return 14 if cx >= 0 else 15
    return 16 if cz >= 0 else 17


# ---- texturas PS2 -> RGBA8 (se embeben en bloques TEX de P6M) ----------------
def ps2_texture_to_rgba(t):
    """Textura PS2 4/8 bits (cabecera 94 72 85 29) -> (w, h, bytes RGBA8 lineal)."""
    if len(t) < 0x40 or t[:4] != b"\x94\x72\x85\x29":
        return None
    wh = u32(t, 0x14)
    w, h = wh & 0xFFFF, wh >> 16
    if not w or not h or w > 1024 or h > 1024:
        return None
    sz = u32(t, 8)
    if sz == 0x480 + w * h and len(t) >= sz:
        pal = bytearray()
        raw = t[0x80:0x480]
        for g in range(0, 256, 32):
            for i in range(32):
                j = i + 8 if 8 <= i < 16 else i - 8 if 16 <= i < 24 else i
                r, gg, b, a = raw[(g + j) * 4:(g + j) * 4 + 4]
                pal += bytes((r, gg, b, min(255, a * 2)))
        px = t[0x480:0x480 + w * h]
        out = bytearray(w * h * 4)
        for i, ci in enumerate(px):
            out[4 * i:4 * i + 4] = pal[4 * ci:4 * ci + 4]
        return w, h, bytes(out)
    if sz == 0x80 + w * h // 2 and len(t) >= sz:
        pal = bytearray()
        for i in range(16):
            r, gg, b, a = t[0x40 + 4 * i:0x44 + 4 * i]
            pal += bytes((r, gg, b, min(255, a * 2)))
        px = t[0x80:0x80 + w * h // 2]
        out = bytearray(w * h * 4)
        for i in range(w * h):
            b = px[i >> 1]
            ci = (b >> 4) if (i & 1) else (b & 15)
            out[4 * i:4 * i + 4] = pal[4 * ci:4 * ci + 4]
        return w, h, bytes(out)
    return None


def _ps2_palette_rgba(t):
    """Paleta PS2 de 256 RGBA8 (en +0x80, con el intercambio de bloques 8..15/16..23)."""
    raw = t[0x80:0x480]
    pal = bytearray(1024)
    for g in range(0, 256, 32):
        for i in range(32):
            j = i + 8 if 8 <= i < 16 else i - 8 if 16 <= i < 24 else i
            r, gg, b, a = raw[(g + j) * 4:(g + j) * 4 + 4]
            pal[(g + i) * 4:(g + i) * 4 + 4] = bytes((r, gg, b, min(255, a * 2)))
    return bytes(pal)


def ps2_palette_only_rgba(t):
    """Textura PS2 solo-paleta (cabecera 0x80 + paleta 0x400, sin pixeles) -> 1024 B RGBA."""
    if len(t) < 0x480 or t[:4] != b"\x94\x72\x85\x29" or u32(t, 8) != 0x480:
        return None
    return _ps2_palette_rgba(t)


def ps2_crowd_palette(pal_rgba):
    """Paleta de los cuadros animados (0x2928..0x292f) con el indice 255 transparente.

    255 es el fondo de los cuadros 0x2905..0x2924. En 0x2904, del mismo banco, ese fondo
    tiene alfa 0; las paletas sueltas lo guardan como negro opaco. No se ha localizado en
    SLES_543.62 el paso que lo hace transparente."""
    return pal_rgba[:1023] + b"\x00" + pal_rgba[1024:]


def ps2_pixels_with_palette(t, pal_rgba):
    """Textura PS2 de 8 bits solo-pixeles (0x80 + w*h, sin paleta) con paleta externa -> RGBA."""
    if len(t) < 0x18 or t[:4] != b"\x94\x72\x85\x29" or pal_rgba is None:
        return None
    w, h = struct.unpack_from("<HH", t, 0x14)
    if not w or not h or w > 1024 or h > 1024:
        return None
    sz = u32(t, 8)
    if sz != 0x80 + w * h or len(t) < sz:
        return None
    px = t[0x80:sz]
    out = bytearray(w * h * 4)
    for i, ci in enumerate(px):
        out[4 * i:4 * i + 4] = pal_rgba[4 * ci:4 * ci + 4]
    return w, h, bytes(out)


# Franjas del cesped (textura 0x2724, modelo 3 de base+8). PS2 SLES_543.62 0x19E5C0/0x19E670
# reescribe cada cuadro las alfas de su paleta de 16 colores segun la direccion de la camara:
# indices 1..5 con lo+trunc(rango*|x|), 6..10 con lo+trunc(rango*|z|) y 11..15 con
# trunc((s0+s1)*0.9) (maximo 255); alfa final = (alfa del archivo * s) >> 8. lo/hi salen del
# bloque 3 del paquete (registro en +20; con la estacion 0x51FF47 != 0, en +30), bytes 9 y 8.
STRIPE_TEX = 0x2724


def stadium_shadow_data(raw):
    """(grid, blob) de la entrada base+8: bloque 3 subbloque 2 (rejilla de sombras) y
    subbloque 4 (blob de clima/luces, 416 B). La rejilla conserva el formato PS2
    desarrollado con la cabecera de 3 offsets (celdas, triangulos, vertices); los
    punteros de celda son offsets relativos al inicio del subbloque."""
    pkg = parse_container(raw[0x20:0x20 + u32(raw, 4)])
    block = unwrap(pkg[3])
    parts = parse_container(block)
    if not parts or len(parts) < 5 or parts[2] is None or parts[4] is None:
        raise ValueError("bloque 3 sin subbloques de rejilla/blob")
    sb = parts[2]
    if len(sb) < 0x0C:
        raise ValueError("rejilla de sombras corta")
    off0, off1, off2 = struct.unpack_from("<3I", sb, 0)
    if off0 != 0x0C or off1 < off0 + 900 * 8 or off2 < off1 or off2 > len(sb):
        raise ValueError("rejilla de sombras con offsets invalidos")
    max_list = off1
    max_tri = -1
    for i in range(900):
        cnt, val, ptr = struct.unpack_from("<hHI", sb, off0 + 8 * i)
        if cnt < 0 or cnt > 64:
            raise ValueError("rejilla: celda %d con %d triangulos" % (i, cnt))
        if cnt and (ptr < off0 + 900 * 8 or ptr + 2 * cnt > off1):
            raise ValueError("rejilla: puntero de celda %d fuera de rango" % i)
        if cnt:
            max_list = max(max_list, ptr + 2 * cnt)
            tris = struct.unpack_from("<%dH" % cnt, sb, ptr)
            max_tri = max(max_tri, max(tris))
    ntri = max_tri + 1
    if ntri > (off2 - off1) // 6:
        raise ValueError("rejilla: %d triangulos fuera de tabla" % ntri)
    max_vert = -1
    for t in range(ntri):
        a, b, c = struct.unpack_from("<3H", sb, off1 + 6 * t)
        max_vert = max(max_vert, a, b, c)
    if max_vert >= 0 and off2 + 6 * (max_vert + 1) > len(sb):
        raise ValueError("rejilla: vertices fuera del subbloque")
    end = max(off1, off2 + 6 * (max_vert + 1))
    end = min(len(sb), (end + 15) & ~15)
    grid = bytes(sb[:end])
    blob = bytes(parts[4])
    if len(blob) != 416:
        raise ValueError("blob de estadio: %d B (se esperaban 416)" % len(blob))
    return grid, blob


def stadium_ground_record(raw):
    """Bloque 3 de la entrada base+8 cruda: ajustes del suelo (+20 y, con la estacion
    0x51FF47 != 0, +30): s16 r, g, b; byte alfa; byte; hi; lo."""
    pkg = parse_container(raw[0x20:0x20 + u32(raw, 4)])
    block = unwrap(pkg[3])
    head = u32(block, 0x18)
    rec = head + u32(block, head)
    return block[rec + 20:rec + 30], block[rec + 30:rec + 40]


def grass_stripe_limits(raw):
    """(lo, hi, lo_estacion, hi_estacion) de las franjas."""
    a, b = stadium_ground_record(raw)
    return a[9], a[8], b[9], b[8]


def ground_palette_suffixes(raw):
    """Sufijos de nombre de material con los ajustes de paleta que el juego aplica al
    cargar (SLES_543.62 0x19E500: RGB de 0x2710 += r,g,b recortado a 0..255; 0x19E450:
    alfa de 0x2716 y 0x2717 = (alfa * byte) >> 8). `_p` + 4 bytes hex de verano + 4 de
    estacion: r,g,b (con signo) y 0 para 0x2710; 0,0,0 y alfa para 0x2716/0x2717."""
    rec = stadium_ground_record(raw)
    rgb, alpha = "", ""
    for r in rec:
        cr, cg, cb = struct.unpack_from("<hhh", r, 0)
        if not all(-128 <= c <= 127 for c in (cr, cg, cb)):
            sys.exit("p6_import: ajuste RGB del suelo fuera de -128..127")
        rgb += "%02x%02x%02xff" % (cr & 255, cg & 255, cb & 255)
        alpha += "000000%02x" % r[6]
    return {0x2710: "_p" + rgb, 0x2716: "_p" + alpha, 0x2717: "_p" + alpha}


def grass_stripe_texture(raw, lo, hi):
    """0x2724 sin hornear: R = grupo de la paleta (1..3; 0 = nada), G = lo, B = hi,
    A = alfa PS2 del archivo. El runtime calcula la alfa segun la camara."""
    for sb in entry_tree(raw)[1]:
        if u32(sb, 0x0C) != STRIPE_TEX:
            continue
        w, h = struct.unpack_from("<HH", sb, 0x14)
        if u32(sb, 8) != 0x80 + w * h // 2:
            sys.exit("p6_import: 0x2724 no es una textura de 4 bits")
        out = bytearray(w * h * 4)
        for i in range(w * h):
            b = sb[0x80 + (i >> 1)]
            ci = (b >> 4) if (i & 1) else (b & 15)
            out[4 * i:4 * i + 4] = bytes((ci // 5 + 1 if ci < 15 else 0, lo, hi, sb[0x40 + 4 * ci + 3]))
        return w, h, bytes(out)
    return None


def net_textures(raw):
    """Red 0x274f, red 0x274e y banderin 0x2750 de la entrada base+8, en el formato PSP que
    carga el juego (mismo generador que runtime/common/stadiums_ps2tex.h): 0x1a40 + 0x4440 +
    0x280 bytes. Cambian segun estadio y variante."""
    import stadium_psp_tex as T
    raws = entry_tree(raw)[1]
    out = (T.ps2_net_a_psp(T._find_texture(raws, T.NET_ID))[0]
           + T.ps2_8bit_a_psp(T._find_texture(raws, T.NET2_ID))[0]
           + T.ps2_4bit_a_psp(T._find_texture(raws, T.FLAG_ID))[0])
    if len(out) != 0x1a40 + 0x4440 + 0x280:
        sys.exit("p6_import: tamano de redes inesperado %d" % len(out))
    return bytes(out)


GRASS_TEX = 0x2710


def grass_level2_rgba(t):
    """Cesped 0x2710 como lo muestrea el PS2: sus dibujos llevan TEX1 LCM=1 K=2.0 MXL=3
    MMIN=4 (savestates), es decir, siempre el nivel 2 (64x64) con filtro bilineal. Los niveles
    van tras el nivel 0, con la misma paleta."""
    w, h = struct.unpack_from("<HH", t, 0x14)
    if (w, h, u32(t, 8)) != (256, 256, 0x80 + 256 * 256 // 2) or len(t) < 0x80 + 32768 + 8192 + 2048:
        sys.exit("p6_import: 0x2710 sin los niveles de detalle esperados")
    head = bytearray(t[:0x80])
    struct.pack_into("<I", head, 8, 0x80 + 2048)
    struct.pack_into("<HH", head, 0x14, 64, 64)
    off = 0x80 + 32768 + 8192
    return ps2_texture_to_rgba(bytes(head) + t[off:off + 2048])


def textures_from_package(raw):
    """id PS2 (0x2710...) -> (w, h, rgba8) (paquetes, contenedores y envolturas anidadas)."""
    _, raws = entry_tree(raw)
    out = {}
    for sb in raws:
        ident = u32(sb, 0x0C)
        tx = grass_level2_rgba(sb) if ident == GRASS_TEX else ps2_texture_to_rgba(sb)
        if tx is not None:
            out[ident] = tx
    return out


# Banques de publico del PS2: la entrada 6913 (o 6914 en clima frio) trae el patron de
# pixeles 0x2905/0x2930/0x2931 y las paletas sueltas 0x2928..0x292f (0x480 B, sin pixeles);
# el juego las combina segun la ranura por FUN_0018a210 de SLES_543.62:
#   0x2774+i (slots 15/17/16) -> 0x2905 + paleta 0x2928/0x292c/0x292e+i
#   0x2776+i (slot 14)        -> 0x2905 + paleta 0x292a+i
#   0x2779+i (slots 15/17/16/14) -> 0x2930+i + paleta 0x2929/0x292d/0x292f/0x292b
#   0x2778   (slots 14..17)   -> 0x2904 completa (paleta propia)
# FUN_0018a380 deja el patron inicial 0x2905 (indices de equipo a 0 en 0x520118..1b).
PUBLIC_BANK_ENTRY = 6913
PUBLIC_BANNER_ENTRY, PUBLIC_BANNER_TEX = 9464, 0x16E


def public_texture_mapping(node, tid):
    """(modo, A, B) del override PS2 exacto para textura publica `tid` en ranura `node`."""
    if node not in (14, 15, 16, 17):
        return None
    if tid == 0x2778:
        return ("full", 0x2904, 0x2904)
    if tid in (0x2774, 0x2775) and node in (15, 16, 17):
        i = tid - 0x2774
        return ("ab", 0x2905, {15: 0x2928, 16: 0x292E, 17: 0x292C}[node] + i)
    if tid in (0x2776, 0x2777) and node == 14:
        return ("ab", 0x2905, 0x292A + (tid - 0x2776))
    if tid in (0x2779, 0x277A):
        return ("ab", 0x2930 + (tid - 0x2779),
                {15: 0x2929, 17: 0x292D, 16: 0x292F, 14: 0x292B}[node])
    return None


CROWD_FRAMES = range(0x2905, 0x2925)      # 32 patrones de 256x64
CROWD_PALETTES = range(0x2928, 0x2930)    # las 8 que usan 0x2774..0x2777


def crowd_bank(src, raw_cache):
    """Entradas P6PAK con los cuadros del publico, una por banco (6913 y 6914).

    SLES_543.62 0x18a380 enlaza el cuadro 0x2905+n en cada tribuna; n lo calcula la maquina
    de secuencias 0x2d6b70, que el EBOOT PSP conserva. El banco lo elige el byte 0x51ff47
    (PSP 0x089F5F77). Payload: "P6CR", u16 version, cuadros, ancho, alto, primera paleta,
    num. paletas; paletas RGBA 1024 B; cuadros de indices de 8 bits.
    """
    entries = []
    for bank in (0, 1):
        raws = _raw_texture_map(src, raw_cache, PUBLIC_BANK_ENTRY + bank)
        out = bytearray(struct.pack("<4sHHHHHH", b"P6CR", 1, len(CROWD_FRAMES), 256, 64,
                                    CROWD_PALETTES[0], len(CROWD_PALETTES)))
        for pid in CROWD_PALETTES:
            pal = ps2_palette_only_rgba(raws[pid])
            if pal is None:
                sys.exit("p6_import: paleta de publico %04x invalida" % pid)
            out += ps2_crowd_palette(pal)
        for tid in CROWD_FRAMES:
            t = raws[tid]
            if struct.unpack_from("<HH", t, 0x14) != (256, 64) or u32(t, 8) != 0x80 + 256 * 64:
                sys.exit("p6_import: cuadro de publico %04x invalido" % tid)
            out += t[0x80:0x80 + 256 * 64]
        entries.append(((TYPE_CROWD << 24) | bank, TYPE_CROWD, bytes(out)))
    return entries


def _raw_texture_map(src, cache, entry_id):
    if entry_id not in cache:
        _, raws = entry_tree(src.entry(entry_id))
        cache[entry_id] = {u32(sb, 0x0C): sb for sb in raws}
    return cache[entry_id]


def public_textures(src, raw_cache, tx_cache):
    """Resolvedor exacto de texturas publicas ausentes en el paquete local.

    Devuelve fun(id, ranura) -> (tex|None, clave_variante). 0x2774..0x277a se componen del
    banco compartido 6913 (patron + paleta por ranura); 0x27d8/0x27d9/0x27da usan la textura
    horneada original de la PSP (9583 bloque 1 ranura 58, RGB identico a PS2 9464/0x16e),
    porque en PS2 son dinamicas por equipo y no existen como archivo fijo en el estadio.
    """
    def resolve(tid, node):
        if tid in (0x27D8, 0x27D9, 0x27DA):
            key = ("banner", tid)
            if key not in tx_cache:
                _, raws = entry_tree(src.entry(PUBLIC_BANNER_ENTRY))
                tx = None
                for sb in raws:
                    if u32(sb, 0x0C) == PUBLIC_BANNER_TEX:
                        tx = ps2_texture_to_rgba(sb)
                        break
                tx_cache[key] = (tx, None)
            return tx_cache[key]
        m = public_texture_mapping(node, tid)
        if m is None:
            return (None, None)
        key = (node, tid)
        if key in tx_cache:
            return tx_cache[key]
        raws = _raw_texture_map(src, raw_cache, PUBLIC_BANK_ENTRY)
        tx = None
        if m[0] == "full":
            raw = raws.get(m[1])
            if raw is not None:
                tx = ps2_texture_to_rgba(raw)
        else:
            pa, pb = raws.get(m[1]), raws.get(m[2])
            if pa is not None and pb is not None:
                pal = ps2_palette_only_rgba(pb)
                if m[1] == 0x2905 and pal is not None:
                    pal = ps2_crowd_palette(pal)
                tx = ps2_pixels_with_palette(pa, pal)
        tx_cache[key] = (tx, (node if tx is not None else None))
        return tx_cache[key]

    return resolve


# Bancos compartidos que el juego carga al iniciar el estadio (SLES_543.62:
# tablas 0x398e90/0x399260/0x3992b0 y carga directa de 0x1b1c=6940 y 0x24f9=9465).
SHARED_TEX_ENTRIES = list(range(6913, 6941)) + [9465]

# Tabla 0x398e90 (MIPS SLES_543.62, valores & 0xFFFF): indice de conjunto de vallas
# publicitarias (0..24) -> entrada de 0_text.afs. Cada entrada trae un bloque de texturas
# 256x128 (ids 0x28a0.., 4 filas de anuncios) y un bloque mapa de 47 paneles (b0=indice de
# textura, b1=fila 0..3, b2=flag). FUN_002d2f90 elige el indice segun el estadio; el caso
# por defecto (incluido Catalonia/Camp Nou, estadio 2) devuelve 0x11 -> tabla[17] = 6924.
ADBOARD_PACK = [
    6919, 6916, 6915, 6917, 6918, 6930, 6931, 6932, 6933, 6928,
    6937, 6938, 6939, 6925, 6921, 6922, 6923, 6924, 6929, 6920,
    6935, 6927, 6936, 6934, 6926,
]


def adboard_pack_index(stadium):
    """Indice 0..24 de vallas publicitarias (FUN_002d2f90 de SLES_543.62)."""
    if stadium == 0x11:
        return 0x17
    if stadium in (0x06, 0x0c):
        return 7
    if stadium == 0x0d:
        return 8
    if stadium == 0x0b:
        return 6
    if stadium == 0x01:
        return 5
    return 0x11


def adboard_textures(src, stadium):
    """id 0x283c..0x286a -> (256, 32, rgba8) de los anuncios promocionales PS2.

    Las vallas no estan en el modelo del estadio base+8: el modelo base+10 (slots 9/10)
    referencia 47 ids 0x283c.. que el juego crea a partir del banco de vallas (entrada
    ADBOARD_PACK[adboard_pack_index(estadio)]): cada panel toma una fila (0..3) de una
    textura 256x128 (0x28a0+indice) segun el bloque mapa (byte 1 = numero, luego 4 B por
    panel: indice, fila, flag, 0xFF)."""
    idx = adboard_pack_index(stadium)
    if idx < 0 or idx >= len(ADBOARD_PACK):
        return {}
    ei = ADBOARD_PACK[idx]
    if ei < 0 or ei >= src.n:
        return {}
    raw = src.entry(ei)
    if len(raw) < 0x28 or raw[:4] != b"\x00\x06\x00\x00":
        return {}
    sz = u32(raw, 4)
    c = parse_container(raw[0x20:0x20 + sz])
    if not c or len(c) < 2 or not c[0] or not c[1]:
        return {}
    b0 = unwrap(c[0])
    b1 = unwrap(c[1])
    if not b0 or not b1:
        return {}
    cont = parse_container(b0)
    if not cont:
        return {}
    texs = []
    for sb in cont:
        if sb and sb[:4] == b"\x94\x72\x85\x29":
            texs.append(ps2_texture_to_rgba(sb))
        else:
            texs.append(None)
    if len(b1) < 4:
        return {}
    cnt = b1[1]
    if cnt <= 0 or len(b1) < 4 + 4 * cnt:
        return {}
    out = {}
    for k in range(cnt):
        ti, row = b1[4 + 4 * k], b1[5 + 4 * k]
        tx = texs[ti] if 0 <= ti < len(texs) else None
        if not tx:
            continue
        w, h, rgba = tx
        rh = h // 4
        if rh <= 0 or w * rh * 4 > len(rgba):
            continue
        row &= 3
        out[0x283c + k] = (w, rh, rgba[row * rh * w * 4:(row + 1) * rh * w * 4])
    return out


def adboard_pack_info(src, stadium):
    """id -> (flag, row, (w, h, rgba8) textura fuente completa) del banco de vallas del estadio.

    El bloque mapa trae 4 B por panel: indice de textura, fila inicial, flag, 0xFF. Con flag!=0
    el juego desplaza la ventana vertical 0.25 (una fila) con el tiempo (FUN_001896d0/189900):
    esos paneles usan la textura completa 256x128 y fase row*0.25; los de flag=0 son estaticos."""
    idx = adboard_pack_index(stadium)
    out = {}
    if idx < 0 or idx >= len(ADBOARD_PACK):
        return out
    ei = ADBOARD_PACK[idx]
    if ei < 0 or ei >= src.n:
        return out
    raw = src.entry(ei)
    if len(raw) < 0x28 or raw[:4] != b"\x00\x06\x00\x00":
        return out
    sz = u32(raw, 4)
    c = parse_container(raw[0x20:0x20 + sz])
    if not c or len(c) < 2 or not c[0] or not c[1]:
        return out
    b0 = unwrap(c[0])
    b1 = unwrap(c[1])
    if not b0 or not b1:
        return out
    cont = parse_container(b0)
    if not cont:
        return out
    texs = []
    for sb in cont:
        if sb and sb[:4] == b"\x94\x72\x85\x29":
            texs.append(ps2_texture_to_rgba(sb))
        else:
            texs.append(None)
    if len(b1) < 4:
        return out
    cnt = b1[1]
    if cnt <= 0 or len(b1) < 4 + 4 * cnt:
        return out
    for k in range(cnt):
        ti, row, flag = b1[4 + 4 * k], b1[5 + 4 * k], b1[6 + 4 * k]
        if 0 <= ti < len(texs) and texs[ti]:
            out[0x283c + k] = (flag, row & 3, texs[ti])
    return out


def shared_textures(src, stadium=None):
    """id -> (w, h, rgba8) de los bancos compartidos de 0_text.afs; si se da `stadium`
    incluye ademas los anuncios promocionales de las vallas de ese estadio."""
    out = {}
    for ei in SHARED_TEX_ENTRIES:
        if 0 <= ei < src.n:
            for tid, tx in textures_from_package(src.entry(ei)).items():
                out.setdefault(tid, tx)
    if stadium is not None:
        out.update(adboard_textures(src, stadium))
    return out


# ---- VIF de estadio -> modelo P6M -------------------------------------------------
def vif_ops(m, start, end):
    out, p, cl, wl = [], start, 1, 1
    while p + 4 <= end:
        w = struct.unpack_from("<I", m, p)[0]
        cmd, num, imm = (w >> 24) & 0x7F, (w >> 16) & 0xFF, w & 0xFFFF
        if cmd >= 0x60:
            vn, bits = ((cmd >> 2) & 3) + 1, (32, 16, 8, 5)[cmd & 3]
            n = num or 256
            sz = ((bits * vn * n + 31) // 32) * 4
            if p + 4 + sz > end:
                break
            out.append(dict(addr=imm & 0x3FF, vn=vn, bits=bits, n=n, usn=(imm >> 14) & 1,
                            data=p + 4, cl=cl, wl=wl))
            p += 4 + sz
        elif cmd == 0x20:                  # STMASK: cmd + 32-bit mask (2 words)
            p += 8
        elif cmd in (0x30, 0x31):           # STROW/STCOL: cmd + 4 words
            p += 20
        elif cmd in (0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                     0x10, 0x11, 0x13, 0x14, 0x15, 0x17):
            p += 4
        else:
            break
    return out


def decode_stadium_chunk(m, c, s):
    ops = vif_ops(m, c + 0xB0, c + s)
    ini = 100
    for o in ops:
        if o["addr"] == 0 and (o["vn"], o["bits"], o["n"]) == (4, 16, 2):
            ini = struct.unpack_from("<4H", m, o["data"] + 8)[2]
            break
    pos, nor, uv, idx, luz = {}, {}, {}, [], None
    colors = []
    vorder, vptrs, ctab = [], [], {}
    for o in ops:
        d, a, n = o["data"], o["addr"], o["n"]
        if o["vn"] == 3 and o["bits"] == 32 and a >= 4 and n >= 1:
            for i in range(n):
                k = a + 4 * i
                pos[k] = struct.unpack_from("<3i", m, d + 12 * i)
                vorder.append(k)
        elif o["vn"] == 3 and o["bits"] == 16 and a >= 4 and n >= 1:
            for i in range(n):
                nor[a + 4 * i] = struct.unpack_from("<3h", m, d + 6 * i)
        elif o["vn"] == 2 and o["bits"] == 16 and a >= 4 and n >= 1:
            # USN=0: el VIF extiende el signo (UV negativas); USN=1: rellena con ceros
            fmt = "<2H" if o["usn"] else "<2h"
            for i in range(n):
                uv[a + 4 * i] = struct.unpack_from(fmt, m, d + 4 * i)
        elif o["vn"] == 1 and o["bits"] == 16 and n >= 1:
            # V1-16: direccion en la tabla V4-8 del color de cada vertice (mismo orden que V3-32)
            for i in range(n):
                vptrs.append(struct.unpack_from("<H", m, d + 2 * i)[0])
        elif o["vn"] == 4 and o["bits"] == 16 and o["usn"] == 1 and a != 0 and a >= ini:
            for i in range(n):
                for x in struct.unpack_from("<4H", m, d + 8 * i):
                    idx.append((x & 0x7FFF, x >> 15))
        elif o["vn"] == 4 and o["bits"] == 8 and n > 0:
            # Tabla V4-8 de colores: cada entrada ocupa una direccion VU (a + i)
            cols = [tuple(m[d + 4 * i:d + 4 * i + 4]) for i in range(n)]
            colors.extend(cols)
            for i, col in enumerate(cols):
                ctab[a + i] = col
    vcol = {}
    if len(vorder) == len(vptrs):
        for k, p in zip(vorder, vptrs):
            c = ctab.get(p)
            if c is not None:
                vcol[k] = (min(255, c[0] * 2), min(255, c[1] * 2), min(255, c[2] * 2),
                           min(255, c[3] * 2))
    used_cols = list(vcol.values()) or colors
    if used_cols:
        luz = tuple(min(255, int(round(sum(c[j] for c in used_cols) / len(used_cols))))
                    for j in range(4))
    # Sombras/decales del estadio (V4-8 RGBA): color negro con alfa, o alfa 0. Sin mezcla alfa
    # en el GE se dibujarian como manchas blancas/negras opacas; se marcan para omitirlas.
    overlay = False
    if colors:
        if all((c[0] | c[1] | c[2]) == 0 for c in colors):
            overlay = True
        elif all(c[3] == 0 for c in colors):
            overlay = True
    # triangulos (regla ADC + paridad de tira)
    tris = []
    for j in range(2, len(idx)):
        if idx[j][1]:
            continue
        a, b, cc = idx[j - 2][0], idx[j - 1][0], idx[j][0]
        if a == b or b == cc or a == cc:
            continue
        if any(k not in pos or (k + 3) not in uv for k in (a, b, cc)):
            continue
        A, B, C = pos[a], pos[b], pos[cc]
        if A == B or B == C or A == C:
            continue
        u = tuple(B[i] - A[i] for i in range(3))
        v = tuple(C[i] - A[i] for i in range(3))
        cr = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        if cr == (0, 0, 0):
            continue
        if j & 1:
            b, cc = cc, b
        tris.append((a, b, cc))
    return pos, nor, uv, tris, luz, overlay, vcol


# Un triangulo de un unico triangulo (componente de 1 tri por vertices compartidos) cuya
# distancia minima a cualquier otro triangulo del chunk supera este umbral (unidades PS2
# crudas, /16 = P6M; 16000 = ~1000 P6M ~ 20 m) y que cae dentro del centro del campo
# (todas sus coordenadas a menos de CENTER_DROP_RADIUS del origen) es un resto suelto del
# modelo (p. ej. el triangulo del centro del campo del Nou Camp en model 13/chunk 10,
# textura 0x2733). Se omite para no dibujarlo como mancha sobre el cesped.
ISOLATED_DROP_DIST = 16000.0
CENTER_DROP_RADIUS = 8192.0


def drop_isolated_triangles(tris, pos, max_dist=ISOLATED_DROP_DIST,
                            center_radius=CENTER_DROP_RADIUS):
    """Quita triangulos sueltos (componente de 1 tri) lejos de su chunk y en el centro."""
    if len(tris) < 2:
        return tris
    parent = list(range(len(tris)))
    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x
    def union(a, b):
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[rb] = ra
    by_vert = {}
    for i, t in enumerate(tris):
        for v in t:
            if v in by_vert:
                union(i, by_vert[v])
            else:
                by_vert[v] = i
    comp_size = {}
    for i in range(len(tris)):
        r = find(i)
        comp_size[r] = comp_size.get(r, 0) + 1
    keep = []
    lim2 = max_dist * max_dist
    crad2 = center_radius * center_radius
    for i, t in enumerate(tris):
        if comp_size[find(i)] != 1 or any(v not in pos for v in t):
            keep.append(t)
            continue
        in_center = all(pa[0] * pa[0] + pa[1] * pa[1] + pa[2] * pa[2] <= crad2
                        for pa in (pos[v] for v in t))
        if not in_center:
            keep.append(t)
            continue
        near = False
        for j, o in enumerate(tris):
            if i == j:
                continue
            for va in t:
                pa = pos.get(va)
                if pa is None:
                    continue
                for vb in o:
                    pb = pos.get(vb)
                    if pb is None:
                        continue
                    dx, dy, dz = pa[0] - pb[0], pa[1] - pb[1], pa[2] - pb[2]
                    if dx * dx + dy * dy + dz * dz <= lim2:
                        near = True
                        break
                if near:
                    break
            if near:
                break
        if near:
            keep.append(t)
    return keep


def geom_from_models(models, slot, skip_sky=False, drop_isolated=True,
                     model_slots=None, slot_for_chunk=None):
    """Reconstruye la geometria VIF de un estadio como datos canonicos P6M.

    Devuelve dict(vertices, indices, sections) con secciones que aun llevan `tex_id`
    (id PS2 completo (1<<24)|id); model_from_geom() las convierte a materiales/texturas.
    Con drop_isolated=True (por defecto) omite los triangulos sueltos del centro del campo
    (heuristica: 18 triangulos en los estadios 2, 18 y 35); False conserva todo el VIF.
    `model_slots` da la ranura PSP destino de cada modelo (por indice en `models`; por
    defecto `slot`), y `slot_for_chunk(tris, pos)` puede fijarla por trozo (base+9). Esa
    ranura va en `section.node`; `section.cat` es la categoria/subnodo del trozo (+0x43),
    que es justo lo que el juego PSP usa como indice de visibilidad (08816dc8 -> 08815f7c).
    """
    verts, vert_map, indices, sections = [], {}, [], []
    omitted = [0]
    def vert_id(key, rec):
        if key in vert_map:
            return vert_map[key]
        vert_map[key] = len(verts)
        verts.append(rec)
        return vert_map[key]
    for mi, m in enumerate(models):
        if len(m) < 0x40 or m[:4] != b"\x03\x00\xff\xff":
            continue
        if skip_sky and mi == 0:
            continue                        # modelo 0 = cielo (textura 0x2718), se dibuja aparte
        cnt, toff = struct.unpack_from("<II", m, 0x38)
        ids = list(struct.unpack_from("<%dI" % cnt, m, toff)) if 0 < cnt < 256 and toff + 4 * cnt <= len(m) else []
        co = u32(m, 0x24)
        ci = 0
        while co + 4 <= len(m):
            sz = u32(m, co)
            if not sz or co + sz > len(m):
                break
            pos, nor, uv, tris, luz, overlay, vcol = decode_stadium_chunk(m, co, sz)
            if tris:
                if drop_isolated:
                    n0 = len(tris)
                    tris = drop_isolated_triangles(tris, pos)
                    if len(tris) != n0:
                        omitted[0] += n0 - len(tris)
                tex_idx = u32(m, co + 0x34)
                tex_id = ids[tex_idx] if tex_idx < len(ids) else 0
                node = slot
                if model_slots is not None and mi < len(model_slots):
                    node = model_slots[mi]
                if slot_for_chunk is not None:
                    xs = [pos[k][0] for t in tris for k in t if k in pos]
                    zs = [pos[k][2] for t in tris for k in t if k in pos]
                    if xs and zs:
                        node = slot_for_chunk(xs, zs)
                first = len(indices)
                for a, b, cc in tris:
                    for k in (a, b, cc):
                        p = pos[k]
                        nrm = nor.get(k + 1, (0, 0, 0))
                        u_, v_ = uv[k + 3]
                        rec = (
                            (p[0] / 16.0, p[1] / 16.0, p[2] / 16.0),
                            (nrm[0] / 4096.0, -nrm[1] / 4096.0, nrm[2] / 4096.0),
                            (u_ / 4096.0, v_ / 4096.0),
                            vcol.get(k) or tuple(luz or (255, 255, 255, 255)),
                        )
                        indices.append(vert_id((mi, ci, k), rec))
                sections.append(dict(node=node, cat=m[co + 0x43], tex_id=(TYPE_TEX << 24) | tex_id,
                                     first_index=first, index_count=len(indices) - first,
                                     flags=(1 if overlay else 0), src34=tex_idx, src40=u32(m, co + 0x40)))
            co += sz
            ci += 1
    if not indices:
        return None
    if omitted[0]:
        print("  slot %02d: omitidos %d triangulo(s) suelto(s) aislados" % (slot, omitted[0]))
    return dict(vertices=verts, indices=indices, sections=sections)


def model_from_geom(geom, slot, texs, source="", anim_phases=None, tex_resolver=None,
                    pal_adjust=None):
    """Geometria de estadio + texturas PS2 -> modelo canonico P6M (dict de p6m_lib).

    anim_phases: {tid: row*0.25} de vallas animadas (flag!=0): el material lleva la textura
    completa 256x128 con uv_scale=(1, 0.25) y uv_offset=(0, fase) para que el runtime
    desplace la ventana V de una fila (0.25) con el tiempo.
    tex_resolver(id, ranura) -> (tex|None, clave): resuelve texturas ausentes del paquete
    local (publico por ranura, etc.); la clave separa materiales con la misma id PS2 pero
    distinta textura resuelta (misma ranura del P6M puede tener varias paletas)."""
    mats, mat_by_key, textures, sections = [], {}, [], []
    tex_by_content = {}
    for s in geom["sections"]:
        tid_full = s["tex_id"]
        tid = tid_full & 0x00FFFFFF
        tx = texs.get(tid)
        tag = None
        if tx is None and tex_resolver is not None:
            tx, tag = tex_resolver(tid, s["node"])
        key = (tid_full, tag)
        if key not in mat_by_key:
            mat = L.mat_default("tex_%x%s" % (tid_full, (pal_adjust or {}).get(tid, "")), tex=-1)
            mat["tex_id"] = tid
            phase = anim_phases.get(tid) if anim_phases else None
            if phase is not None:
                mat["uv_scale"] = (1.0, 0.25)
                mat["uv_offset"] = (0.0, float(phase))
            if tx is not None:
                w, h, rgba = tx
                ckey = (w, h, hashlib.md5(rgba).digest())
                ti = tex_by_content.get(ckey)
                if ti is None or textures[ti]["rgba"] != rgba:
                    ti = len(textures)
                    textures.append(dict(w=w, h=h, rgba=rgba, tex_id=tid))
                    tex_by_content[ckey] = ti
                mat["tex"] = ti
            mat_by_key[key] = len(mats)
            mats.append(mat)
        sections.append(L.section_default(
            node=s["node"], cat=s["cat"], mat=mat_by_key[key], first_index=s["first_index"],
            index_count=s["index_count"], flags=s["flags"], src34=s["src34"], src40=s["src40"]))
    if not mats:
        mats = [L.mat_default()]
    profile = L.PROFILE_FULL if len(sections) > 1 else L.PROFILE_SIMPLE
    return dict(vertices=geom["vertices"], indices=geom["indices"], sections=sections,
                materials=mats, textures=textures, profile=profile, source=source)

def stadium_filename(stadium, variant, slot):
    """Nombre de archivo P6M de un estadio: variante 0 sin sufijo, 1..5 con `_vV`."""
    if variant:
        return "stadium_%02d_v%d_slot%02d.p6m" % (stadium, variant, slot)
    return "stadium_%02d_slot%02d.p6m" % (stadium, slot)


def import_stadiums(args):
    src = Ps2Source(args.source)
    want_slots = set(args.slots) if args.slots else None
    drop_iso = not getattr(args, "keep_isolated", False)
    variants = getattr(args, "variants", None) or [0]
    for v in variants:
        if v < 0 or v >= len(VARIANT_NAMES):
            sys.exit("p6_import: variante %d fuera de rango (0..%d)" % (v, len(VARIANT_NAMES) - 1))
    if getattr(args, "shadows_only", False):
        if not args.output.lower().endswith(".p6pak"):
            sys.exit("p6_import: --shadows-only necesita una salida .p6pak")
        entries = []
        for v in variants:
            for s in args.stadiums:
                raw = src.entry(PS2_GROUP[s * 6 + v] + 8)
                grid, blob = stadium_shadow_data(raw)
                gid = (TYPE_GRID << 24) | (v << 16) | (s << 8)
                bid = (TYPE_BLOB << 24) | (v << 16) | (s << 8)
                entries.append((gid, TYPE_GRID, grid))
                entries.append((bid, TYPE_BLOB, blob))
                print("P6PAK id=%08X tipo GRID estadio=%d v%d: %d B" % (gid, s, v, len(grid)))
                print("P6PAK id=%08X tipo BLOB estadio=%d v%d: %d B" % (bid, s, v, len(blob)))
        src.close()
        total = write_p6pak(args.output, entries)
        print("escrito %s: %d bytes, %d entradas P6PAK (solo sombras GRID/BLOB)" % (args.output, total, len(entries)))
        return
    st_list = []
    ground_adjust = {}
    nets = {}
    grids = {}
    blobs = {}
    adboard_cache = {}
    adboard_anim_cache = {}
    raw_tex_cache = {}
    public_tx_cache = {}
    resolve_public = public_textures(src, raw_tex_cache, public_tx_cache)
    for v in variants:
        for s in args.stadiums:
            base = PS2_GROUP[s * 6 + v]
            print("estadio %2d %-24s variante %d %-10s grupo %d" % (
                s, STAD_NAMES[s], v, VARIANT_NAMES[v], base))
            raw = src.entry(base + 8)
            texs = textures_from_package(raw)
            ground_adjust[s, v] = ground_palette_suffixes(raw)
            if args.output.lower().endswith(".p6pak"):
                nets[s, v] = net_textures(raw)
                grids[s, v], blobs[s, v] = stadium_shadow_data(raw)
            if s not in adboard_cache:
                adboard_cache[s] = adboard_textures(src, s)
                anim = {}
                for tid, (flag, row, full) in adboard_pack_info(src, s).items():
                    if flag:
                        anim[tid] = (row * 0.25, full)
                adboard_anim_cache[s] = anim
            texs.update(adboard_cache[s])
            lo, hi, lo_w, hi_w = grass_stripe_limits(raw)
            stripes = grass_stripe_texture(raw, lo, hi)
            if stripes:
                texs[STRIPE_TEX] = stripes
            # Pantalla gigante dinamica PS2 (material 0x2752): textura provisional 256x144
            # que el runtime (p6mesh.c) rellena con el marcador; en PS2 no existe en disco.
            texs.setdefault(0x2752, (256, 144, bytes((8, 16, 32, 255)) * (256 * 144)))
            geoms = []
            if not want_slots or 8 in want_slots:
                # El modelo 0 es el cielo (textura 0x2718) y se conserva en la malla principal:
                # el runtime lo dibuja primero como fondo de la escena (sin profundidad).
                # Cada modelo PS2 conserva su ranura del bloque 2 como ranura PSP destino
                # (estadio_armar copia los modelos de base+8 a la misma ranura).
                m8 = models_from_package(raw)
                s8 = package_occupied_slots(raw)
                if len(s8) != len(m8):
                    s8 = list(range(len(m8)))
                geom = geom_from_models(m8, 8, skip_sky=False, drop_isolated=drop_iso,
                                        model_slots=s8)
                if geom:
                    # limites de la estacion en el color (RGB sin uso: la capa es negra)
                    for sec in geom["sections"]:
                        if sec["tex_id"] & 0x00FFFFFF != STRIPE_TEX:
                            continue
                        first, cnt = sec["first_index"], sec["index_count"]
                        for vi in set(geom["indices"][first:first + cnt]):
                            pos, nrm, uv, col = geom["vertices"][vi]
                            geom["vertices"][vi] = (pos, nrm, uv, (lo_w, hi_w, 0, col[3]))
                    geoms.append((8, geom))
            # base+9 es la escena de salida de los jugadores (ranuras 18..20): PS2 solo la
            # carga en la presentacion y el tunel; en partido esas ranuras estan vacias
            # (comprobado en memoria). No forma parte del estadio del partido; solo se
            # toman sus texturas.
            texs.update(textures_from_package(src.entry(base + 9)))
            for slot in range(8):
                if want_slots and slot not in want_slots:
                    continue
                pub = models_from_public(src.entry(base + slot))
                ps = public_model_slots(slot, len(pub))
                mm = geom_from_models(pub, slot, drop_isolated=drop_iso,
                                      model_slots=ps) if pub else None
                if mm:
                    geoms.append((slot, mm))
            if not want_slots or 9 in want_slots or 10 in want_slots:
                val = models_from_adboards(src.entry(base + 10))
                for i, m in enumerate(val[:2]):
                    slot = 9 + i
                    if want_slots and slot not in want_slots:
                        continue
                    # base+10: primer modelo = vallas -> PSP 21; segundo = carteles -> PSP 7
                    # (estadio_armar --vallas).
                    mm = geom_from_models([m], slot, drop_isolated=drop_iso,
                                          model_slots=[21 if slot == 9 else 7])
                    if mm:
                        geoms.append((slot, mm))
            refs = set()
            for _, geom in geoms:
                for sec in geom["sections"]:
                    refs.add(sec["tex_id"] & 0x00FFFFFF)
            st_list.append((s, v, texs, geoms, refs, dict(adboard_anim_cache[s])))
    needed = set()
    for _, _, texs, _, refs, _ in st_list:
        needed |= refs - set(texs)
    shared = shared_textures(src) if needed else {}

    models = []
    for s, v, texs, geoms, refs, anim_map in st_list:
        all_texs = dict(shared)
        all_texs.update(texs)
        missing = set()
        for _slot, geom in geoms:
            for sec in geom["sections"]:
                tid = sec["tex_id"] & 0x00FFFFFF
                if tid in all_texs:
                    continue
                tx, _tag = resolve_public(tid, sec["node"])
                if tx is None:
                    missing.add(tid)
        missing = sorted(missing)
        if missing:
            print("  estadio %d v%d: texturas referenciadas ausentes en PS2: %d ids (%s)%s" % (
                s, v, len(missing), ", ".join("%04x" % x for x in missing[:8]),
                " ..." if len(missing) > 8 else ""))
        model_texs = {t: all_texs[t] for t in refs if t in all_texs}
        anim_phases = {t: phase for t, (phase, full) in anim_map.items() if t in refs}
        for t, (phase, full) in anim_map.items():
            if t in refs:
                model_texs[t] = full
        for slot, geom in geoms:
            source = "%s stadium=%02d variant=%d slot=%02d" % (args.source, s, v, slot)
            model = model_from_geom(geom, slot, model_texs, source=source,
                                    anim_phases=anim_phases if slot in (9, 10) else None,
                                    tex_resolver=resolve_public, pal_adjust=ground_adjust[s, v])
            models.append((s, v, slot, model))
    crowd = crowd_bank(src, raw_tex_cache) if args.output.lower().endswith(".p6pak") else []
    src.close()
    out_low = args.output.lower()
    out_is_file = out_low.endswith(".p6m")
    out_is_p6pak = out_low.endswith(".p6pak")
    if out_is_file and len(models) != 1:
        sys.exit("p6_import: %s es un .p6m pero se generaron %d modelos; usa un directorio o .p6pak"
                 % (args.output, len(models)))
    if out_is_p6pak:
        entries = []
        for s, v, slot, model in models:
            blob = L.pack_p6m(model)
            L.read_p6m(blob)                  # relectura propia antes de empaquetar
            entries.append((p6pak_mesh_id(s, v, slot), TYPE_MESH, blob))
            print("P6PAK id=%08X estadio=%d v%d slot=%02d: %d bytes, %d v, %d tri, %d secciones, %d texturas" % (
                p6pak_mesh_id(s, v, slot), s, v, slot, len(blob), len(model["vertices"]),
                len(model["indices"]) // 3, len(model["sections"]), len(model["textures"])))
        for (s, v), blob in sorted(nets.items()):
            entries.append(((TYPE_NET << 24) | (v << 16) | (s << 8), TYPE_NET, blob))
        for (s, v), blob in sorted(grids.items()):
            entries.append(((TYPE_GRID << 24) | (v << 16) | (s << 8), TYPE_GRID, blob))
            print("P6PAK id=%08X tipo GRID estadio=%d v%d: %d B" %
                  ((TYPE_GRID << 24) | (v << 16) | (s << 8), s, v, len(blob)))
        for (s, v), blob in sorted(blobs.items()):
            entries.append(((TYPE_BLOB << 24) | (v << 16) | (s << 8), TYPE_BLOB, blob))
            print("P6PAK id=%08X tipo BLOB estadio=%d v%d: %d B" %
                  ((TYPE_BLOB << 24) | (v << 16) | (s << 8), s, v, len(blob)))
        entries += crowd
        total = write_p6pak(args.output, entries)
        print("escrito %s: %d bytes, %d entradas P6PAK" % (args.output, total, len(entries)))
    else:
        if not out_is_file:
            os.makedirs(args.output, exist_ok=True)
        for s, v, slot, model in models:
            out = args.output if out_is_file else os.path.join(args.output, stadium_filename(s, v, slot))
            blob = L.write_p6m(out, model)
            print("escrito %s: %d bytes, %d v, %d tri, %d secciones, %d texturas" % (
                out, len(blob), len(model["vertices"]), len(model["indices"]) // 3,
                len(model["sections"]), len(model["textures"])))
    if args.psp_template:
        import psp_stadium
        outdir = os.path.dirname(args.output) if (out_is_file or out_is_p6pak) else args.output
        if outdir:
            os.makedirs(outdir, exist_ok=True)
        for s, v, _, _, _ in st_list:
            if v:
                continue
            out = os.path.join(outdir, "stadium_%02d_stad1_main.bin" % s)
            try:
                psp_stadium.build_psp_stadium(args.source, args.psp_template,
                                              PS2_GROUP[s * 6] + 8, out, verbose=False)
            except Exception as e:
                sys.exit("p6_import: estadio %d: %s" % (s, e))
            print("  estadio PSP directo: %s (%d bytes)" % (out, os.path.getsize(out)))


def inspect(path):
    d = open(path, "rb").read()
    if d[:4] == b"P6M ":
        m = L.read_p6m(d)
        print("P6M: %s (%d bytes, %d vertices, %d triangulos, %d secciones, %d materiales, %d texturas)" % (
            path, len(d), len(m["vertices"]), len(m["indices"]) // 3, len(m["sections"]),
            len(m["materials"]), len(m["textures"])))
        for i, t in enumerate(m["materials"]):
            print("  material %d: %s tex=%d blend=%d" % (i, t["name"], t["tex"], t["blend"]))
        return
    if len(d) < 16 or d[:4] != b"P6PK":
        sys.exit("no es P6M ni P6PAK")
    try:
        rows = read_p6pak(path)
    except ValueError as e:
        sys.exit(str(e))
    ver, n, _ = struct.unpack_from("<3I", d, 4)
    print("P6PAK v%d: %s (%d entradas, %d bytes)" % (ver, path, n, len(d)))
    counts = {}
    for row in rows:
        ident, typ, size, bl = row["id"], row["type"], row["size"], row["payload"]
        info = ""
        if typ == TYPE_MESH and bl[:4] == b"P6M ":
            m = L.read_p6m(bl)
            st, var, sl = (ident >> 8) & 0xFF, (ident >> 16) & 0xFF, ident & 0xFF
            info = "P6M estadio=%d v%d slot=%02d nv=%d nt=%d ns=%d nmats=%d ntex=%d" % (
                st, var, sl, len(m["vertices"]), len(m["indices"]) // 3,
                len(m["sections"]), len(m["materials"]), len(m["textures"]))
        elif typ == TYPE_MESH and bl[:4] == b"P6M2":
            nv, nt, ns = struct.unpack_from("<3I", bl, 8)
            info = "P6M2 nv=%d nt=%d ns=%d" % (nv, nt, ns)
        elif typ == TYPE_TEX and bl[:4] == b"P6TX":
            w, h, fmt, fl, pal = struct.unpack_from("<5I", bl, 8)
            info = "P6TX %dx%d fmt=%d pal=%d" % (w, h, fmt, pal)
        elif typ == TYPE_STAD:
            info = "STAD PSP directo (%d bytes)" % len(bl)
        elif typ in (TYPE_GRID, TYPE_BLOB):
            info = "%s estadio=%d v%d (%d bytes)" % (
                "GRID" if typ == TYPE_GRID else "BLOB", (ident >> 8) & 0xFF,
                (ident >> 16) & 0xFF, len(bl))
        counts[typ] = counts.get(typ, 0) + 1
        print("  id=%08X type=%d size=%6d crc=ok %s" % (ident, typ, size, info))
    print("resumen:", counts)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("stadiums", help="convierte estadios PS2 a modelos .p6m/.p6pak con texturas embebidas")
    s.add_argument("source", help="0_text.afs de PS2 o ISO PS2")
    s.add_argument("output", help="directorio de salida, un unico .p6m, o un .p6pak (contenedor P6PAK v1)")
    s.add_argument("--stadium", type=int, action="append", default=[])
    s.add_argument("--variant", dest="variants", type=int, action="append", default=[],
                   help="variante PS2 a importar (0 dia despejado, 1 dia lluvia, 2 dia nieve, "
                        "3 noche despejado, 4 noche lluvia, 5 noche nieve); repetible; por defecto 0")
    s.add_argument("--all", action="store_true")
    s.add_argument("--slots", help="lista de ranuras separadas por comas (por defecto todas)")
    s.add_argument("--psp-template", help="0_text.afs de PSP o ISO de PSP para generar stad1_main.bin")
    s.add_argument("--keep-isolated", action="store_true",
                   help="conservar los triangulos sueltos del centro del campo (por defecto se omiten)")
    s.add_argument("--shadows-only", action="store_true",
                   help="solo GRID/BLOB (rejilla y blob de sombras PS2) en un .p6pak compacto, sin convertir modelos")
    s.set_defaults(fn=import_stadiums)
    s = sp.add_parser("inspect", help="resume un .p6m o un P6PAK (contenedor v1)")
    s.add_argument("pack")
    s.set_defaults(fn=lambda a: inspect(a.pack))
    a = ap.parse_args()
    if a.cmd == "stadiums":
        a.stadiums = a.stadium or list(range(36))
        a.slots = [int(x) for x in a.slots.replace(" ", "").split(",") if x] if a.slots else []
    a.fn(a)


if __name__ == "__main__":
    main()
