#!/usr/bin/env python3
"""p6tool -- Etapa 1: inspector/extractor de P6PAK + hex dump formateado.

Documentacion de referencia (unica fuente de verdad):
  - docs/56-formato-p6pak.md : P6PAK v1, P6M2, P6TX (little-endian)
  - docs/65-carga-directa-estadio-psp.md : tipo 6 P6PAK_STAD (stad1_main.bin directo)

Uso:
  p6tool.py info PACK [--hexdump FILE] [--start OFF] [--length LEN]
  p6tool.py extract PACK OUTDIR [--entries 0,2,5] [--dump-bytes N]
  p6tool.py hexdump PACK OFFSET LENGTH [--out FILE]

Etapa 1 solo lee la cabecera y el indice P6PAK (campos documentados) y extrae los datos
tal cual. El contenido de cada entrada se identifica por su magic de 4 bytes; el analisis
VIF/P6M2 y la reconstruccion de geometria son las etapas 2-4.

Campos documentados en docs/56 para la cabecera (16 B) y cada entrada del indice (32 B):
  cabecera: "P6PK" (50 36 50 4B), u32 version=1, u32 n, u32 reservado.
  indice:   u32 id, type, flags, offset, size, crc32, version, reservado
  type:     1=P6TX(textura), 2=P6M2(malla), 3=animacion, 4=esqueleto, 5=escudo;
            docs/65 anade 6=P6PAK_STAD (stad1_main.bin directo de PSP).
  offset/size apuntan al pack; datos alineados a 16 B; crc32 (zlib) verificado al leer.

TODO: VERIFICAR (no documentado en docs/56):
  - significado de flags (cabecera de indice y P6M2/P6TX) y reservado;
  - valor esperado del campo `version` de cada entrada del indice (se muestra tal cual);
  - si el orden del indice o la alineacion 16 B son obligatorios o solo convencion.
"""
import argparse
import os
import struct
import sys
import zlib

MAGIC_PAK = b"P6PK"
TYPE_NAMES = {
    1: "P6TX (textura)",
    2: "P6M2 (malla)",
    3: "animacion",
    4: "esqueleto",
    5: "escudo",
    6: "P6PAK_STAD (estadio PSP directo, docs/65)",
}
TYPE_MAGIC = {1: b"P6TX", 2: b"P6M2"}


class P6PakError(Exception):
    pass


def hexdump(data, base=0, limit=None):
    """Devuelve lineas de hex dump: offset hex, 16 bytes/columna y ASCII imprimible."""
    if limit is not None:
        data = data[:limit]
    lines = []
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        hx = " ".join("%02x" % b for b in chunk)
        hx = hx.ljust(16 * 3 - 1)
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        lines.append("%08X  %s  |%s|" % (base + i, hx, asc))
    return "\n".join(lines)


def write_hexdump(path, data, base=0, limit=None, title=None):
    """Escribe el hex dump en `path` (si path es None, lo devuelve como texto)."""
    text = hexdump(data, base=base, limit=limit)
    if title:
        text = "; %s\n" % title + text
    if path is None:
        return text
    with open(path, "w", encoding="utf-8") as f:
        f.write(text + ("\n" if text else ""))
    return text


class Entry:
    __slots__ = ("index", "id", "type", "flags", "offset", "size", "crc32",
                 "version", "reserved", "calc_crc", "data")

    def __init__(self, index, fields):
        (self.id, self.type, self.flags, self.offset, self.size,
         self.crc32, self.version, self.reserved) = fields
        self.index = index
        self.calc_crc = None
        self.data = b""

    @property
    def crc_ok(self):
        return self.calc_crc is not None and self.calc_crc == self.crc32


class P6Pak:
    """Lector P6PAK v1 segun docs/56 (cabecera 16 B + indice n*32 B)."""

    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            self.raw = f.read()
        self.errors = []
        self.warnings = []
        self.header = {}
        self.entries = []
        self._parse()

    def _parse(self):
        d = self.raw
        if len(d) < 16:
            raise P6PakError("P6PAK corto: %d bytes (< cabecera de 16 B)" % len(d))
        magic, version, n, reserved = struct.unpack_from("<4s3I", d, 0)
        self.header = dict(magic=magic, version=version, n=n, reserved=reserved)
        if magic != MAGIC_PAK:
            self.errors.append("magic de cabecera %r != b'P6PK'" % (magic,))
        if version != 1:
            self.warnings.append("version de cabecera=%d (docs/56: 1)" % version)
        need = 16 + 32 * n
        if need > len(d):
            raise P6PakError("indice P6PAK fuera de rango: necesita %d B, archivo %d B" % (need, len(d)))
        for i in range(n):
            fields = struct.unpack_from("<8I", d, 16 + 32 * i)
            e = Entry(i, fields)
            if e.offset % 16 != 0:
                self.errors.append("entrada %d: offset 0x%X no alineado a 16 B (docs/56)" % (i, e.offset))
            if e.offset + e.size > len(d):
                self.errors.append("entrada %d: datos [0x%X..0x%X) fuera del archivo (%d B)" %
                                   (i, e.offset, e.offset + e.size, len(d)))
            else:
                e.data = d[e.offset:e.offset + e.size]
                e.calc_crc = zlib.crc32(e.data) & 0xFFFFFFFF
                if e.calc_crc != e.crc32:
                    self.errors.append("entrada %d: CRC32 0x%08X != calculado 0x%08X" %
                                       (i, e.crc32, e.calc_crc))
            self.entries.append(e)

    def entry(self, idx):
        if idx < 0 or idx >= len(self.entries):
            raise P6PakError("indice %d fuera de rango (0..%d)" % (idx, len(self.entries) - 1))
        return self.entries[idx]

    def head_bytes(self):
        """Cabecera + indice completos."""
        need = 16 + 32 * self.header["n"]
        return self.raw[:need]


def cmd_info(a):
    p = P6Pak(a.pack)
    h = p.header
    print("P6PAK: %s" % a.pack)
    print("  archivo: %d bytes" % len(p.raw))
    print("  cabecera: magic=%r version=%d n=%d reservado=0x%08X" %
          (h["magic"], h["version"], h["n"], h["reserved"]))
    if p.errors:
        print("  ERRORES estructurales/CRC: %d" % len(p.errors))
        for e in p.errors:
            print("    - " + e)
    if p.warnings:
        for w in p.warnings:
            print("  AVISO: " + w)
    print("  indice (%d entradas):" % len(p.entries))
    for e in p.entries:
        data = e.data
        magic = data[:4] if len(data) >= 4 else data
        extra = "magic=%r" % magic
        exp = TYPE_MAGIC.get(e.type)
        if exp is not None:
            extra += " %s" % ("OK" if magic == exp else "INESPERADO (se esperaba %r)" % exp)
        print("    [%3d] id=0x%08X type=%d %-34s flags=0x%08X off=0x%08X size=%d "
              "crc=0x%08X(%s) ver=%d res=0x%08X %s" %
              (e.index, e.id, e.type, TYPE_NAMES.get(e.type, "desconocido"),
               e.flags, e.offset, e.size, e.crc32,
               "OK" if e.crc_ok else "MAL", e.version, e.reserved, extra))
    if a.hexdump:
        start = a.start if a.start is not None else 0
        if start < 0 or start > len(p.raw):
            sys.exit("p6tool: --start fuera del archivo")
        length = a.length if a.length is not None else (len(p.raw) - start)
        if length < 0:
            sys.exit("p6tool: --length negativo")
        write_hexdump(a.hexdump, p.raw[start:start + length], base=start,
                      title="P6PAK %s offset=0x%X length=%d" % (os.path.basename(a.pack), start, length))
        print("  hexdump: %s (%d bytes desde 0x%X)" % (a.hexdump, min(length, len(p.raw) - start), start))
    if p.errors:
        return 1
    return 0


def cmd_extract(a):
    p = P6Pak(a.pack)
    os.makedirs(a.outdir, exist_ok=True)
    wanted = None
    if a.entries:
        wanted = []
        for x in a.entries.split(","):
            x = x.strip()
            if not x:
                continue
            n = int(x, 0)
            if n < 0 or n >= len(p.entries):
                sys.exit("p6tool: entrada %s fuera de rango (0..%d)" % (x, len(p.entries) - 1))
            wanted.append(n)
    # Hex dump de cabecera + indice para diagnosticar offsets/tablas.
    write_hexdump(os.path.join(a.outdir, "p6pak_head.hex.txt"), p.head_bytes(), base=0,
                  title="P6PAK cabecera (16 B) + indice (%d x 32 B)" % len(p.entries))
    if p.errors:
        write_hexdump(os.path.join(a.outdir, "p6pak_errores.hex.txt"), p.raw, base=0,
                      title="P6PAK completo (hay errores: ver info)")
    count = 0
    for e in p.entries:
        if wanted is not None and e.index not in wanted:
            continue
        name = "%03d_type%d_id%08X.bin" % (e.index, e.type, e.id)
        out = os.path.join(a.outdir, name)
        with open(out, "wb") as f:
            f.write(e.data)
        if a.dump_bytes:
            write_hexdump(out + ".hex.txt", e.data, base=0, limit=a.dump_bytes,
                          title="entrada %d id=0x%08X type=%d flags=0x%08X off=0x%X size=%d" %
                                (e.index, e.id, e.type, e.flags, e.offset, e.size))
        print("extraida %s (%d bytes, offset 0x%X, crc %s)" %
              (out, e.size, e.offset, "OK" if e.crc_ok else "MAL"))
        count += 1
    if p.errors:
        print("AVISO: %d errores estructurales/CRC en el P6PAK (ver info)" % len(p.errors))
        return 0  # extraer es diagnostico: deja los bytes tal cual aunque el indice/CRC falle
    print("extraidas %d entradas en %s" % (count, a.outdir))
    return 0


def cmd_hexdump(a):
    with open(a.pack, "rb") as f:
        f.seek(a.offset)
        data = f.read(a.length)
    if len(data) != a.length:
        sys.exit("p6tool: rango fuera del archivo (pedidos %d, leidos %d)" % (a.length, len(data)))
    text = write_hexdump(a.out, data, base=a.offset,
                         title="%s offset=0x%X length=%d" % (a.pack, a.offset, a.length))
    if a.out:
        print("hexdump %s: %d bytes desde 0x%X" % (a.out, len(data), a.offset))
    else:
        print(text)
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("info", help="resume cabecera, indice, CRC y errores del P6PAK")
    s.add_argument("pack")
    s.add_argument("--hexdump", metavar="FILE", help="escribe hex dump (por defecto del archivo completo, o de --start/--length)")
    s.add_argument("--start", type=lambda x: int(x, 0), default=None, help="offset inicial para --hexdump")
    s.add_argument("--length", type=lambda x: int(x, 0), default=None, help="bytes para --hexdump")
    s.set_defaults(fn=cmd_info)
    s = sp.add_parser("extract", help="extrae las entradas y genera hex dump de cabecera/indice")
    s.add_argument("pack")
    s.add_argument("outdir")
    s.add_argument("--entries", help="lista de indices (p. ej. 0,2,5); por defecto todas")
    s.add_argument("--dump-bytes", type=int, default=0, metavar="N", help="escribe <entrada>.hex.txt con los primeros N bytes")
    s.set_defaults(fn=cmd_extract)
    s = sp.add_parser("hexdump", help="hex dump de un rango de bytes del P6PAK")
    s.add_argument("pack")
    s.add_argument("offset", type=lambda x: int(x, 0))
    s.add_argument("length", type=lambda x: int(x, 0))
    s.add_argument("--out", "-o", help="archivo de salida (si falta, stdout)")
    s.set_defaults(fn=cmd_hexdump)
    a = ap.parse_args()
    sys.exit(a.fn(a))


if __name__ == "__main__":
    main()
